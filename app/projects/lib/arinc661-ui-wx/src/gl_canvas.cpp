#include "arinc661/wx/gl_canvas.h"

#include <glad/gl.h> // before any other GL header (wx includes <GL/gl.h> on X11)

#include <algorithm>
#include <cmath>

#include <wx/choicdlg.h>
#include <wx/dcbuffer.h>
#include <wx/defs.h>
#include <wx/dynlib.h>
#include <wx/image.h>
#include <wx/mstream.h>
#include <wx/textdlg.h>

#include "arinc661/core/logging.h"
#include "arinc661/core/runtime.h"
#include "arinc661/wx/panels.h"

namespace arinc661::wxui {

namespace {

std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::render);
}

/// Pixel format of the canvas: RGBA, double buffered (no tearing while the
/// pane is resized), 24-bit depth.
wxGLAttributes canvasAttributes()
{
    wxGLAttributes attrs;
    attrs.RGBA().DoubleBuffer().Depth(24).PlatformDefaults().EndList();
    return attrs;
}

/// glad loader backed by the wx context (wglGetProcAddress / glXGetProcAddressARB ...).
GLADapiproc loadGlFunction(const char* name)
{
    GLADapiproc proc = wxGLContext::GetProcAddress<GLADapiproc>(wxString::FromAscii(name));
#ifdef _WIN32
    if (proc == nullptr) {
        // wglGetProcAddress() need not answer for the entry points of OpenGL
        // 1.1 (glDrawArrays, glGetString ...): opengl32.dll exports them.
        // The loader of glad looks there too; here the same second step.
        static wxDynamicLibrary opengl("opengl32.dll", wxDL_VERBATIM);
        if (opengl.IsLoaded()) proc = reinterpret_cast<GLADapiproc>(opengl.RawGetSymbol(name));
    }
#else
    (void)name;
#endif
    return proc;
}

/// The strings of the context (GL_VERSION / GL_RENDERER) for the log.
std::string glString(unsigned int name)
{
    using GetString = const unsigned char*(APIENTRY*)(unsigned int);
    const auto getString = reinterpret_cast<GetString>(loadGlFunction("glGetString"));
    if (getString == nullptr) return "(glGetString is not available)";
    const unsigned char* text = getString(name);
    return text != nullptr ? std::string(reinterpret_cast<const char*>(text)) : std::string("(null)");
}

/// Entries of a string array parameter of a widget (EntryList, LabelStringArray ...).
std::vector<std::string> stringArray(const Widget& widget, const char* name)
{
    if (const Prop* p = widget.find(name)) {
        if (auto v = get_if<std::vector<std::string>>(&p->value)) return *v;
    }
    return {};
}

constexpr double kMinZoom = 0.1;
constexpr double kMaxZoom = 16.0;

} // namespace

wxBEGIN_EVENT_TABLE(LayerCanvas, wxGLCanvas)
    EVT_PAINT(LayerCanvas::onPaint)
    EVT_SIZE(LayerCanvas::onSize)
    EVT_ERASE_BACKGROUND(LayerCanvas::onEraseBackground)
    EVT_LEFT_DOWN(LayerCanvas::onMouse)
    EVT_LEFT_UP(LayerCanvas::onMouse)
    EVT_MIDDLE_DOWN(LayerCanvas::onMouse)
    EVT_MIDDLE_UP(LayerCanvas::onMouse)
    EVT_MOTION(LayerCanvas::onMouse)
    EVT_MOUSEWHEEL(LayerCanvas::onMouse)
    EVT_CONTEXT_MENU(LayerCanvas::onContextMenuEvent)
    EVT_MOUSE_CAPTURE_LOST(LayerCanvas::onCaptureLost)
    EVT_TIMER(wxID_ANY, LayerCanvas::onTimer)
wxEND_EVENT_TABLE()

LayerCanvas::LayerCanvas(wxWindow* parent, CdsDefinition& def, CdsRuntime* runtime, render::TextRasterizer& text,
                         render::ImageLoader& images, const Color& background)
    : wxGLCanvas(parent, canvasAttributes(), wxID_ANY, wxDefaultPosition, wxDefaultSize,
                  wxFULL_REPAINT_ON_RESIZE | wxWANTS_CHARS, "ARINC 661 display"),
      def_(def), runtime_(runtime), text_(text), images_(images), background_(background), timer_(this)
{
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(wxSize(FromDIP(200), FromDIP(200)));
    // OpenGL 3.3 Core profile, forward compatible (no deprecated entry points)
    wxGLContextAttrs contextAttributes;
    contextAttributes.CoreProfile().MajorVersion(3).MinorVersion(3).ForwardCompatible().PlatformDefaults().EndList();
    context_ = std::make_unique<wxGLContext>(this, nullptr, &contextAttributes);
}

LayerCanvas::~LayerCanvas()
{
    timer_.Stop();
    onFrame = nullptr;
    if (glReady_ && context_ != nullptr && context_->IsOK() && SetCurrent(*context_)) {
        renderer_->shutdown(glad_);
    }
    renderer_.reset();
    context_.reset();
    if (onDestroyed) onDestroyed(this);
}

void LayerCanvas::setLayers(std::vector<CanvasLayer> layers)
{
    layers_ = std::move(layers);
    requestRefresh();
}

void LayerCanvas::setDisplaySize(int width, int height)
{
    displayWidth_ = std::max(width, 0);
    displayHeight_ = std::max(height, 0);
    requestRefresh();
}

void LayerCanvas::setOptions(const render::RenderOptions& options)
{
    options_ = options;
    options_.background = background_;
    requestRefresh();
}

void LayerCanvas::setHighlight(std::uint32_t widgetId)
{
    highlight_ = widgetId;
    options_.highlightWidget = widgetId;
    requestRefresh();
}

void LayerCanvas::requestRefresh()
{
    dirty_ = true;
    if (!timer_.IsRunning()) {
        Refresh(false);
    }
}

void LayerCanvas::setAnimation(int fps)
{
    if (fps > 0) {
        timer_.Start(std::max(1000 / fps, 5), wxTIMER_CONTINUOUS);
    } else {
        timer_.Stop();
    }
}

bool LayerCanvas::ensureContext()
{
    if (context_ == nullptr || !context_->IsOK()) {
        return false;
    }
    SetCurrent(*context_);
    if (!glReady_) {
        const int version = gladLoadGLContext(&glad_, loadGlFunction);
        if (version == 0) {
            logger()->error("cannot load the OpenGL functions through the window context ({} | {})", glString(0x1F02 /* GL_VERSION */),
                            glString(0x1F01 /* GL_RENDERER */));
            return false;
        }
        logger()->info("OpenGL {}.{} loaded with glad (reentrant GladGLContext)", GLAD_VERSION_MAJOR(version),
                       GLAD_VERSION_MINOR(version));
        auto renderer = std::make_unique<render::Renderer>(def_, text_, images_);
        std::string error;
        if (!renderer->initialize(glad_, error)) {
            logger()->error("renderer initialisation failed: {}", error);
            return false;
        }
        renderer_ = std::move(renderer);
        glReady_ = true;
    }
    return true;
}

// ---------------------------------------------------------------------------
// geometry: units -> pixels
// ---------------------------------------------------------------------------

double LayerCanvas::scaleFor(const Layer& layer) const
{
    const wxSize size = GetClientSize();
    const int cw = std::max(size.GetWidth(), 1);
    const int ch = std::max(size.GetHeight(), 1);
    double scale = 1.0;
    if (displayWidth_ > 0 && displayHeight_ > 0) {
        // a display: it fits the pane, the layers follow
        scale = std::min(static_cast<double>(cw) / displayWidth_, static_cast<double>(ch) / displayHeight_);
    } else if (layer.width > 0 && layer.height > 0) {
        scale = std::min(static_cast<double>(cw) / layer.width, static_cast<double>(ch) / layer.height);
    }
    return scale * zoom_;
}

wxPoint LayerCanvas::originFor(const Layer& layer) const
{
    const wxSize size = GetClientSize();
    const double s = scaleFor(layer);
    int ox = 0;
    int oy = 0;
    if (displayWidth_ > 0 && displayHeight_ > 0) {
        ox = static_cast<int>((size.GetWidth() - displayWidth_ * s) / 2.0);
        oy = static_cast<int>((size.GetHeight() - displayHeight_ * s) / 2.0);
    } else {
        ox = static_cast<int>((size.GetWidth() - layer.width * s) / 2.0);
        oy = static_cast<int>((size.GetHeight() - layer.height * s) / 2.0);
    }
    return wxPoint(ox + pan_.x, oy + pan_.y);
}

wxRect LayerCanvas::layerRect(const Layer& layer) const
{
    const double s = scaleFor(layer);
    const wxPoint origin = originFor(layer);
    if (displayWidth_ > 0 && displayHeight_ > 0) {
        for (const CanvasLayer& entry : layers_) {
            if (entry.layer != &layer || entry.width <= 0 || entry.height <= 0) continue;
            return wxRect(origin.x + static_cast<int>(entry.x * s), origin.y + static_cast<int>(entry.y * s),
                          static_cast<int>(entry.width * s), static_cast<int>(entry.height * s));
        }
    }
    return wxRect(origin.x, origin.y, static_cast<int>(layer.width * s), static_cast<int>(layer.height * s));
}

render::LayerViewport LayerCanvas::viewportFor(const Layer& layer) const
{
    render::LayerViewport v;
    v.canvasHeight = std::max(GetClientSize().GetHeight(), 1);
    const wxRect rect = layerRect(layer);
    v.x = rect.GetX();
    v.y = rect.GetY();
    v.width = rect.GetWidth();
    v.height = rect.GetHeight();
    return v;
}

std::pair<double, double> LayerCanvas::layerUnitsAt(const Layer& layer, wxPoint px) const
{
    const wxRect rect = layerRect(layer);
    double x = 0.0;
    double y = 0.0;
    render::Renderer::pixelToLayer(layer, viewportFor(layer), px.x - rect.GetX(), px.y - rect.GetY(), x, y);
    return {x, y};
}

const Layer* LayerCanvas::layerAt(wxPoint px) const
{
    for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
        if (it->layer == nullptr || !it->layer->visible) continue;
        if (layerRect(*it->layer).Contains(px)) return it->layer;
    }
    return nullptr;
}

void LayerCanvas::setZoom(double zoom, const wxPoint* anchor)
{
    const double next = std::clamp(zoom, kMinZoom, kMaxZoom);
    if (anchor != nullptr && !layers_.empty() && next != zoom_) {
        // the layer point under the anchor stays under it
        const Layer& reference = *layers_.front().layer;
        const wxPoint fitted = originFor(reference) - pan_;
        const double k = next / zoom_;
        pan_.x = wxRound(anchor->x - fitted.x - (anchor->x - fitted.x - pan_.x) * k);
        pan_.y = wxRound(anchor->y - fitted.y - (anchor->y - fitted.y - pan_.y) * k);
    }
    zoom_ = next;
    requestRefresh();
}

void LayerCanvas::zoomToFit()
{
    zoom_ = 1.0;
    pan_ = wxPoint(0, 0);
    requestRefresh();
}

std::int64_t LayerCanvas::snap(std::int64_t value) const
{
    if (snapStep_ <= 0) return value;
    const std::int64_t half = snapStep_ / 2;
    return ((value + (value >= 0 ? half : -half)) / snapStep_) * snapStep_;
}

void LayerCanvas::nudgeHighlighted(std::int64_t dx, std::int64_t dy)
{
    if (highlight_ == 0 || runtime_ != nullptr) return;
    for (const CanvasLayer& entry : layers_) {
        if (entry.layer == nullptr) continue;
        Layer* layer = def_.findLayer(entry.layer->id);
        Widget* widget = layer != nullptr ? layer->findWidget(highlight_) : nullptr;
        if (widget == nullptr || widget->find("PosX") == nullptr || widget->find("PosY") == nullptr) continue;
        if (onDragStarted) onDragStarted(*layer, *widget);
        if (onDragged) onDragged(*layer, *widget, widget->posX() + dx, widget->posY() + dy);
        if (onDragEnded) onDragEnded(*layer, *widget);
        requestRefresh();
        return;
    }
}

// ---------------------------------------------------------------------------
// painting
// ---------------------------------------------------------------------------

void LayerCanvas::onSize(wxSizeEvent&)
{
    dirty_ = true;
}

void LayerCanvas::onTimer(wxTimerEvent&)
{
    if (runtime_ != nullptr) {
        const std::uint64_t revision = runtime_->revision();
        if (revision != lastRevision_) {
            lastRevision_ = revision;
            dirty_ = true;
        }
    }
    if (dirty_ || continuous_) {
        Refresh(false);
    }
}

bool LayerCanvas::drawFrame()
{
    if (!ensureContext()) {
        return false;
    }
    const wxSize size = GetClientSize();
    glad_.Disable(GL_SCISSOR_TEST);
    glad_.Viewport(0, 0, size.GetWidth(), size.GetHeight());
    const auto bg = background_.rgba();
    glad_.ClearColor(bg[0], bg[1], bg[2], 1.0F);
    glad_.Clear(GL_COLOR_BUFFER_BIT);
    for (const CanvasLayer& entry : layers_) {
        if (entry.layer == nullptr || !entry.layer->visible) continue;
        const render::LayerViewport viewport = viewportFor(*entry.layer);
        if (viewport.empty()) continue;
        glad_.Disable(GL_SCISSOR_TEST);
        renderer_->renderLayer(glad_, *entry.layer, viewport, runtime_, options_);
    }
    glad_.Disable(GL_SCISSOR_TEST);
    ++frames_;
    dirty_ = false;
    if (runtime_ != nullptr) lastRevision_ = runtime_->revision();
    if (onFrame) onFrame(frames_);
    return true;
}

void LayerCanvas::onPaint(wxPaintEvent&)
{
    wxPaintDC dc(this); // must be constructed first on all platforms
    if (!IsShownOnScreen()) return;
    if (drawFrame()) {
        SwapBuffers();
    }
}

// ---------------------------------------------------------------------------
// mouse
// ---------------------------------------------------------------------------

Widget* LayerCanvas::mutableWidgetAt(wxPoint px, Layer** layerOut)
{
    if (layerOut != nullptr) *layerOut = nullptr;
    const Layer* layer = layerAt(px);
    if (layer == nullptr) return nullptr;
    Layer* mutableLayer = def_.findLayer(layer->id);
    if (mutableLayer == nullptr) return nullptr;
    const auto [x, y] = layerUnitsAt(*layer, px);
    // in the editor every visible widget can be picked, disabled ones included
    const Widget* hit = hitTest(*layer, x, y, runtime_ != nullptr);
    if (hit == nullptr) return nullptr;
    if (layerOut != nullptr) *layerOut = mutableLayer;
    return mutableLayer->findWidget(hit->id);
}

void LayerCanvas::updateCursor(wxPoint px)
{
    if (runtime_ == nullptr) {
        // a movable widget under the pointer: hand; while dragging: sizing
        Layer* layer = nullptr;
        Widget* widget = mutableWidgetAt(px, &layer);
        const bool movable = widget != nullptr && widget->find("PosX") != nullptr && widget->find("PosY") != nullptr;
        SetCursor(wxStockCursor(movable ? wxCURSOR_HAND : wxCURSOR_ARROW));
        if (layer != nullptr && onCursorMoved) {
            const auto [x, y] = layerUnitsAt(*layer, px);
            onCursorMoved(layer, x, y);
        } else if (onCursorMoved) {
            onCursorMoved(nullptr, 0.0, 0.0);
        }
        return;
    }
    if (onCursorMoved) {
        if (const Layer* hit = layerAt(px); hit != nullptr) {
            const auto [x, y] = layerUnitsAt(*hit, px);
            onCursorMoved(hit, x, y);
        } else {
            onCursorMoved(nullptr, 0.0, 0.0);
        }
    }
}

void LayerCanvas::onMouse(wxMouseEvent& event)
{
    const wxPoint px = event.GetPosition();

    // --- the view: middle button drags the view, the wheel scrolls, Ctrl + wheel zooms ---
    if (event.ButtonDown(wxMOUSE_BTN_MIDDLE)) {
        panning_ = true;
        panStart_ = px;
        CaptureMouse();
        mouseCaptured_ = true;
        SetCursor(wxStockCursor(wxCURSOR_SIZING));
        return;
    }
    if (panning_ && event.Dragging()) {
        pan_ += px - panStart_;
        panStart_ = px;
        requestRefresh();
        return;
    }
    if (event.ButtonUp(wxMOUSE_BTN_MIDDLE)) {
        panning_ = false;
        if (mouseCaptured_) {
            ReleaseMouse();
            mouseCaptured_ = false;
        }
        SetCursor(wxStockCursor(wxCURSOR_ARROW));
        return;
    }
    if (event.GetWheelRotation() != 0) {
        const int delta = std::max(event.GetWheelDelta(), 1);
        int steps = event.GetWheelRotation() / delta;
        if (steps == 0) steps = event.GetWheelRotation() > 0 ? 1 : -1;
        if (event.ControlDown() || event.MetaDown()) {
            setZoom(zoom_ * std::pow(1.15, steps), &px);
        } else if (event.ShiftDown()) {
            pan_.x -= steps * FromDIP(60);
            requestRefresh();
        } else {
            pan_.y -= steps * FromDIP(60);
            requestRefresh();
        }
        return;
    }

    // --- the editor: pick, drag, context menu ---
    if (runtime_ == nullptr) {
        if (event.LeftDown()) {
            Layer* layer = nullptr;
            Widget* widget = mutableWidgetAt(px, &layer);
            if (layer != nullptr) {
                if (onWidgetClicked) onWidgetClicked(layer, widget);
                if (widget != nullptr && widget->find("PosX") != nullptr && widget->find("PosY") != nullptr) {
                    dragging_ = true;
                    dragNotified_ = false;
                    pressPoint_ = px;
                    dragOriginX_ = widget->posX();
                    dragOriginY_ = widget->posY();
                    dragLayer_ = layer;
                    dragWidget_ = widget;
                    CaptureMouse();
                    mouseCaptured_ = true;
                    SetCursor(wxStockCursor(wxCURSOR_SIZING));
                }
            } else if (onWidgetClicked) {
                onWidgetClicked(nullptr, nullptr); // outside every layer: the selection is cleared
            }
            return;
        }
        if (dragging_ && event.Dragging()) {
            const auto [x0, y0] = layerUnitsAt(*dragLayer_, pressPoint_);
            const auto [x1, y1] = layerUnitsAt(*dragLayer_, px);
            const std::int64_t nx = snap(dragOriginX_ + static_cast<std::int64_t>(std::llround(x1 - x0)));
            const std::int64_t ny = snap(dragOriginY_ + static_cast<std::int64_t>(std::llround(y1 - y0)));
            if (!dragNotified_) {
                dragNotified_ = true;
                if (onDragStarted) onDragStarted(*dragLayer_, *dragWidget_);
            }
            if (onDragged) onDragged(*dragLayer_, *dragWidget_, nx, ny);
            requestRefresh();
            return;
        }
        if (event.LeftUp() && dragging_) {
            dragging_ = false;
            if (dragNotified_ && dragWidget_ != nullptr && dragLayer_ != nullptr && onDragEnded) onDragEnded(*dragLayer_, *dragWidget_);
            dragLayer_ = nullptr;
            dragWidget_ = nullptr;
            if (mouseCaptured_) {
                ReleaseMouse();
                mouseCaptured_ = false;
            }
            SetCursor(wxStockCursor(wxCURSOR_ARROW));
            return;
        }
        if (event.Moving() || event.Dragging()) {
            updateCursor(px);
            event.Skip();
        }
        return;
    }

    // --- the server: the widgets react to the pointer ---
    if (event.LeftDown()) {
        handlePointer(event, CdsRuntime::PointerAction::Down);
    } else if (event.LeftUp()) {
        handlePointer(event, CdsRuntime::PointerAction::Up);
    } else if (event.Dragging() && mouseCaptured_) {
        handlePointer(event, CdsRuntime::PointerAction::Move);
    } else if (event.Moving()) {
        updateCursor(px);
        event.Skip();
    } else {
        event.Skip();
    }
}

void LayerCanvas::onContextMenuEvent(wxContextMenuEvent& event)
{
    if (runtime_ != nullptr || !onContextMenu) {
        event.Skip();
        return;
    }
    wxPoint screen = event.GetPosition(); // screen coordinates; (-1, -1) from the keyboard
    if (screen.x < 0 || screen.y < 0) screen = ClientToScreen(wxPoint(GetClientSize().GetWidth() / 2, GetClientSize().GetHeight() / 2));
    Layer* layer = nullptr;
    Widget* widget = mutableWidgetAt(ScreenToClient(screen), &layer);
    if (layer == nullptr) {
        event.Skip();
        return;
    }
    // the click also selects what it hits
    if (onWidgetClicked) onWidgetClicked(layer, widget);
    onContextMenu(layer, widget, screen);
}

void LayerCanvas::onCaptureLost(wxMouseCaptureLostEvent&)
{
    dragging_ = false;
    panning_ = false;
    mouseCaptured_ = false;
    dragLayer_ = nullptr;
    dragWidget_ = nullptr;
}

void LayerCanvas::handlePointer(wxMouseEvent& event, CdsRuntime::PointerAction action)
{
    const wxPoint px = event.GetPosition();
    int localX = 0;
    int localY = 0;
    const Layer* layer = layerAt(px);
    const Layer* hitLayer = layer;
    const Widget* hit = nullptr;
    if (layer != nullptr) {
        double x = 0.0;
        double y = 0.0;
        const wxRect rect = layerRect(*layer);
        render::Renderer::pixelToLayer(*layer, viewportFor(*layer), px.x - rect.GetX(), px.y - rect.GetY(), x, y);
        hit = hitTest(*layer, x, y);
    }
    if (action == CdsRuntime::PointerAction::Down && onWidgetClicked) {
        onWidgetClicked(hitLayer, hit);
    }
    if (runtime_ == nullptr || layer == nullptr) return;
    Layer* mutableLayer = def_.findLayer(layer->id);
    Widget* widget = hit != nullptr && mutableLayer != nullptr ? mutableLayer->findWidget(hit->id) : nullptr;

    if (action == CdsRuntime::PointerAction::Down) {
        mouseCaptured_ = true;
        CaptureMouse();
        if (widget == nullptr || !isInteractiveWidget(*widget)) return;
        if (widget->type.starts_with("A661_EDIT_BOX_") || widget->type.starts_with("A661_COMBO_BOX")) {
            pressWidgetId_ = widget->id; // opened on release
            runtime_->focusWidget(layer->id, widget->id);
            return;
        }
        runtime_->handlePointer(*mutableLayer, *widget, CdsRuntime::PointerAction::Down, 0.0, 0.0);
    } else if (action == CdsRuntime::PointerAction::Up) {
        const bool wasDragging = mouseCaptured_;
        mouseCaptured_ = false;
        if (HasCapture()) ReleaseMouse();
        if (widget == nullptr) {
            pressWidgetId_ = 0;
            return;
        }
        if (pressWidgetId_ == widget->id) {
            pressWidgetId_ = 0;
            editInline(*mutableLayer, *widget);
            requestRefresh();
            return;
        }
        if (!wasDragging || !isInteractiveWidget(*widget)) return;
        runtime_->handlePointer(*mutableLayer, *widget, CdsRuntime::PointerAction::Up, 0.0, 0.0);
    } else if (widget != nullptr && (widget->type == "A661_SLIDER" || widget->type == "A661_SCROLL_LIST")) {
        double x = 0.0;
        double y = 0.0;
        const wxRect rect = layerRect(*layer);
        render::Renderer::pixelToLayer(*layer, viewportFor(*layer), px.x - rect.GetX(), px.y - rect.GetY(), x, y);
        runtime_->dragValue(*mutableLayer, *widget, x, y);
    }
    requestRefresh();
}

void LayerCanvas::editInline(Layer& layer, Widget& widget)
{
    const wxString title = widgetName(widget);
    if (widget.type.starts_with("A661_COMBO_BOX")) {
        const std::vector<std::string> entries = stringArray(widget, "EntryList");
        if (entries.empty()) return;
        wxArrayString choices;
        for (const auto& e : entries) choices.Add(wxString::FromUTF8(e));
        wxSingleChoiceDialog dialog(this, "Select an entry", title, choices);
        const int selected = static_cast<int>(widget.integer("SelectedEntry", 0));
        dialog.SetSelection(selected >= 0 && selected < static_cast<int>(choices.size()) ? selected : 0);
        if (dialog.ShowModal() == wxID_OK) {
            runtime_->selectEntry(layer, widget, dialog.GetSelection());
        }
        return;
    }
    wxTextEntryDialog dialog(this, "New value", title, wxString::FromUTF8(widget.text("LabelString")));
    if (dialog.ShowModal() != wxID_OK) return;
    runtime_->commitText(layer, widget, dialog.GetValue().ToStdString());
}

int LayerCanvas::maxRenderSize()
{
    if (!ensureContext()) return 0;
    GLint size = 0;
    glad_.GetIntegerv(GL_MAX_RENDERBUFFER_SIZE, &size);
    return size > 0 ? static_cast<int>(size) : 4096;
}

wxImage LayerCanvas::renderOffScreen(int w, int h, const std::function<void()>& draw)
{
    wxImage image;
    if (!ensureContext() || w <= 0 || h <= 0) return image;
    // Draw into an off-screen framebuffer: the picture is then independent
    // of whether the window is covered or shown at all.
    GLuint framebuffer = 0;
    GLuint renderbuffer = 0;
    glad_.GenFramebuffers(1, &framebuffer);
    glad_.BindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glad_.GenRenderbuffers(1, &renderbuffer);
    glad_.BindRenderbuffer(GL_RENDERBUFFER, renderbuffer);
    glad_.RenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, w, h);
    glad_.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, renderbuffer);
    std::vector<unsigned char> rgba(static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4, 255);
    if (glad_.CheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE) {
        draw();
        glad_.PixelStorei(GL_PACK_ALIGNMENT, 1);
        glad_.ReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    } else {
        logger()->error("off-screen framebuffer incomplete ({} x {}); the picture may be blank", w, h);
        glad_.BindRenderbuffer(GL_RENDERBUFFER, 0);
        glad_.BindFramebuffer(GL_FRAMEBUFFER, 0);
        glad_.DeleteRenderbuffers(1, &renderbuffer);
        glad_.DeleteFramebuffers(1, &framebuffer);
        return image;
    }
    glad_.BindRenderbuffer(GL_RENDERBUFFER, 0);
    glad_.BindFramebuffer(GL_FRAMEBUFFER, 0);
    glad_.DeleteRenderbuffers(1, &renderbuffer);
    glad_.DeleteFramebuffers(1, &framebuffer);
    image.Create(w, h, false);
    unsigned char* rgb = image.GetData();
    // GL rows are bottom-up: flip into the image
    for (int y = 0; y < h; ++y) {
        const unsigned char* src = rgba.data() + static_cast<std::size_t>(h - 1 - y) * static_cast<std::size_t>(w) * 4;
        unsigned char* dst = rgb + static_cast<std::size_t>(y) * static_cast<std::size_t>(w) * 3;
        for (int x = 0; x < w; ++x) {
            dst[x * 3 + 0] = src[x * 4 + 0];
            dst[x * 3 + 1] = src[x * 4 + 1];
            dst[x * 3 + 2] = src[x * 4 + 2];
        }
    }
    return image;
}

wxImage LayerCanvas::captureImage()
{
    const wxSize size = GetClientSize();
    if (size.GetWidth() <= 0 || size.GetHeight() <= 0) return {};
    return renderOffScreen(size.GetWidth(), size.GetHeight(), [this] { drawFrame(); });
}

wxImage LayerCanvas::captureRegion(const Layer& layer, double x, double y, double w, double h, double scaleX, double scaleY, float textScale)
{
    if (w <= 0.0 || h <= 0.0 || scaleX <= 0.0 || scaleY <= 0.0) return {};
    // the picture is exactly the rectangle at the scale asked for (rounded to pixels)
    const int pw = std::max(1, static_cast<int>(std::llround(w * scaleX)));
    const int ph = std::max(1, static_cast<int>(std::llround(h * scaleY)));
    return renderOffScreen(pw, ph, [this, &layer, x, y, w, h, pw, ph, textScale] {
        if (renderer_ == nullptr) return;
        glad_.Disable(GL_SCISSOR_TEST);
        glad_.Viewport(0, 0, pw, ph);
        const auto bg = background_.rgba();
        glad_.ClearColor(bg[0], bg[1], bg[2], 1.0F);
        glad_.Clear(GL_COLOR_BUFFER_BIT);
        render::LayerViewport viewport;
        viewport.x = 0;
        viewport.y = 0;
        viewport.width = pw;
        viewport.height = ph;
        viewport.canvasHeight = ph;
        viewport.originX = x;
        viewport.originY = y;
        viewport.unitsWidth = w;
        viewport.unitsHeight = h;
        render::RenderOptions options = options_;
        options.highlightWidget = 0; // the selection of the tree is not part of the layer
        options.showGrid = false;
        options.textScale = textScale;
        renderer_->renderLayer(glad_, layer, viewport, nullptr, options);
        glad_.Disable(GL_SCISSOR_TEST);
    });
}

bool LayerCanvas::pictureToPng(std::string& png, int& width, int& height)
{
    wxImage image = captureImage();
    if (!image.IsOk()) return false;
    wxMemoryOutputStream stream;
    if (!image.SaveFile(stream, wxBITMAP_TYPE_PNG)) return false;
    const std::size_t size = static_cast<std::size_t>(stream.GetSize());
    png.resize(size);
    if (size > 0) stream.CopyTo(png.data(), size);
    width = image.GetWidth();
    height = image.GetHeight();
    return true;
}

bool LayerCanvas::savePicture(const std::filesystem::path& file)
{
    wxImage image = captureImage();
    if (!image.IsOk()) return false;
    std::error_code ec;
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
    return image.SaveFile(wxString::FromUTF8(file.string()), wxBITMAP_TYPE_PNG);
}

} // namespace arinc661::wxui
