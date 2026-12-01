#include "arinc661/wx/gl_canvas.h"

#include <glad/gl.h> // before any other GL header (wx includes <GL/gl.h> on X11)

#include <algorithm>
#include <vector>

#include <wx/choicdlg.h>
#include <wx/dcbuffer.h>
#include <wx/defs.h>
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

/// Pixel format of the canvas: RGBA, double buffered, 24-bit depth.
wxGLAttributes canvasAttributes()
{
    wxGLAttributes attrs;
    attrs.RGBA().DoubleBuffer().Depth(24).PlatformDefaults().EndList();
    return attrs;
}

/// glad loader backed by the wx context (wglGetProcAddress / glXGetProcAddressARB ...).
GLADapiproc loadGlFunction(const char* name)
{
    return wxGLContext::GetProcAddress<GLADapiproc>(wxString::FromAscii(name));
}

/// Entries of a string array parameter of a widget (EntryList, LabelStringArray ...).
std::vector<std::string> stringArray(const Widget& widget, const char* name)
{
    if (const Prop* p = widget.find(name)) {
        if (auto v = get_if<std::vector<std::string>>(&p->value)) return *v;
    }
    return {};
}

} // namespace

wxBEGIN_EVENT_TABLE(LayerCanvas, wxGLCanvas)
    EVT_PAINT(LayerCanvas::onPaint)
    EVT_SIZE(LayerCanvas::onSize)
    EVT_ERASE_BACKGROUND(LayerCanvas::onEraseBackground)
    EVT_LEFT_DOWN(LayerCanvas::onMouse)
    EVT_LEFT_UP(LayerCanvas::onMouse)
    EVT_MOTION(LayerCanvas::onMouse)
    EVT_TIMER(wxID_ANY, LayerCanvas::onTimer)
wxEND_EVENT_TABLE()

LayerCanvas::LayerCanvas(wxWindow* parent, CdsDefinition& def, CdsRuntime* runtime, render::TextRasterizer& text,
                         render::ImageLoader& images, const Color& background)
    : wxGLCanvas(parent, canvasAttributes(), wxID_ANY, wxDefaultPosition, wxDefaultSize, wxFULL_REPAINT_ON_RESIZE,
                 "ARINC 661 display"),
      def_(def), runtime_(runtime), text_(text), images_(images), background_(background), timer_(this)
{
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetMinSize(wxSize(200, 200));
    // OpenGL 3.3 Core profile, forward compatible (no deprecated entry points)
    wxGLContextAttrs contextAttributes;
    contextAttributes.CoreProfile().MajorVersion(3).MinorVersion(3).ForwardCompatible().PlatformDefaults().EndList();
    context_ = std::make_unique<wxGLContext>(this, nullptr, &contextAttributes);
}

LayerCanvas::~LayerCanvas()
{
    timer_.Stop();
    if (glReady_ && context_ != nullptr && context_->IsOK() && SetCurrent(*context_)) {
        renderer_->shutdown(glad_);
    }
    renderer_.reset();
    context_.reset();
}

void LayerCanvas::setLayers(std::vector<CanvasLayer> layers)
{
    layers_ = std::move(layers);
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
            logger()->error("cannot load the OpenGL functions through the window context");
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

void LayerCanvas::setZoom(double zoom)
{
    zoom_ = std::clamp(zoom, 0.25, 8.0);
    requestRefresh();
}

wxRect LayerCanvas::layerRect(const Layer& layer) const
{
    const wxSize size = GetClientSize();
    wxRect rect(0, 0, size.GetWidth(), size.GetHeight());
    if (layer.width > 0 && layer.height > 0 && size.GetWidth() > 0 && size.GetHeight() > 0) {
        const double aspect = static_cast<double>(layer.width) / static_cast<double>(layer.height);
        int w = size.GetWidth();
        int h = static_cast<int>(static_cast<double>(w) / aspect);
        if (h > size.GetHeight()) {
            h = size.GetHeight();
            w = static_cast<int>(static_cast<double>(h) * aspect);
        }
        // zoomed layers grow around the centre of the canvas (the overflow is clipped)
        w = static_cast<int>(static_cast<double>(w) * zoom_);
        h = static_cast<int>(static_cast<double>(h) * zoom_);
        rect = wxRect((size.GetWidth() - w) / 2, (size.GetHeight() - h) / 2, w, h);
    }
    return rect;
}

render::LayerViewport LayerCanvas::viewportFor(const Layer& layer) const
{
    render::LayerViewport v;
    v.canvasHeight = std::max(GetClientSize().GetHeight(), 1);
    for (const CanvasLayer& entry : layers_) {
        if (entry.layer != &layer) continue;
        if (entry.width > 0 && entry.height > 0) {
            v.x = entry.x;
            v.y = entry.y;
            v.width = entry.width;
            v.height = entry.height;
            return v;
        }
        break;
    }
    const wxRect rect = layerRect(layer);
    v.x = rect.GetX();
    v.y = rect.GetY();
    v.width = rect.GetWidth();
    v.height = rect.GetHeight();
    return v;
}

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

const Layer* LayerCanvas::layerAt(wxPoint px, int& localX, int& localY) const
{
    for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
        if (it->layer == nullptr || !it->layer->visible) continue;
        const render::LayerViewport v = viewportFor(*it->layer);
        if (px.x >= v.x && px.y >= v.y && px.x < v.x + v.width && px.y < v.y + v.height) {
            localX = px.x - v.x;
            localY = px.y - v.y;
            return it->layer;
        }
    }
    return nullptr;
}

void LayerCanvas::onMouse(wxMouseEvent& event)
{
    if (event.LeftDown()) {
        handlePointer(event, CdsRuntime::PointerAction::Down);
    } else if (event.LeftUp()) {
        handlePointer(event, CdsRuntime::PointerAction::Up);
    } else if (event.Dragging() && mouseCaptured_) {
        handlePointer(event, CdsRuntime::PointerAction::Move);
    } else {
        event.Skip();
    }
}

void LayerCanvas::handlePointer(wxMouseEvent& event, CdsRuntime::PointerAction action)
{
    const wxPoint px = event.GetPosition();
    int localX = 0;
    int localY = 0;
    const Layer* layer = layerAt(px, localX, localY);
    const Layer* hitLayer = layer;
    const Widget* hit = nullptr;
    if (layer != nullptr) {
        double x = 0;
        double y = 0;
        render::Renderer::pixelToLayer(*layer, viewportFor(*layer), localX, localY, x, y);
        hit = hitTest(*layer, x, y);
    }
    if (action == CdsRuntime::PointerAction::Down && onWidgetClicked) {
        onWidgetClicked(*hitLayer, hit);
    }
    if (runtime_ == nullptr || layer == nullptr) return;
    Layer* mutableLayer = def_.findLayer(layer->id);
    Widget* widget = hit != nullptr && mutableLayer != nullptr ? mutableLayer->findWidget(hit->id) : nullptr;

    if (action == CdsRuntime::PointerAction::Down) {
        mouseCaptured_ = true;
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
        double x = 0;
        double y = 0;
        render::Renderer::pixelToLayer(*layer, viewportFor(*layer), localX, localY, x, y);
        runtime_->dragValue(*mutableLayer, *widget, x, y);
    }
    requestRefresh();
}

void LayerCanvas::editInline(Layer& layer, Widget& widget)
{
    const wxString title = widgetLabel(widget);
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

wxImage LayerCanvas::captureImage()
{
    wxImage image;
    if (!ensureContext()) return image;
    const wxSize size = GetClientSize();
    if (size.GetWidth() <= 0 || size.GetHeight() <= 0) return image;
    const int w = size.GetWidth();
    const int h = size.GetHeight();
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
        drawFrame();
        glad_.PixelStorei(GL_PACK_ALIGNMENT, 1);
        glad_.ReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    } else {
        logger()->error("off-screen framebuffer incomplete; screenshot may be blank");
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

bool LayerCanvas::savePicture(const std::filesystem::path& file)
{
    wxImage image = captureImage();
    if (!image.IsOk()) return false;
    std::error_code ec;
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
    return image.SaveFile(wxString::FromUTF8(file.string()), wxBITMAP_TYPE_PNG);
}

} // namespace arinc661::wxui
