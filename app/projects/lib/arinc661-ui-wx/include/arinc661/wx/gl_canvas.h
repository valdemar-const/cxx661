// The OpenGL window that shows the layers: a wxGLCanvas with an OpenGL 3.3
// Core context, the reentrant glad loader and the renderer. On the server
// it is a display (its size in 1/100 mm, the layers placed by the cockpit
// layout, everything scaled to the pane); in the editor it is the layer
// under edition with zoom, pan, drag of the widgets and a context menu.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include <glad/gl.h> // before <wx/glcanvas.h>: it includes the system GL headers

#include <wx/glcanvas.h>
#include <wx/timer.h>

#include "arinc661/core/runtime.h"
#include "arinc661/render/renderer.h"
#include "arinc661/wx/export.h"

namespace arinc661::wxui {

/// One layer on the canvas: where it is drawn, in 1/100 mm of the display
/// (a display size is set: the server) or of the layer itself (no display
/// size: the editor).
struct ARINC661_UI_WX_API CanvasLayer {
    const Layer* layer{nullptr};
    int x{0};
    int y{0};
    int width{0};  // 0 = the layer fills the canvas (aspect ratio kept)
    int height{0};
};

/// Shows layers with OpenGL; forwards clicks to the runtime (server) or to
/// the editor (selection, drag, context menu); reports the widget under
/// the cursor.
class ARINC661_UI_WX_API LayerCanvas final : public wxGLCanvas {
public:
    /// `runtime` may be null (editor preview: no interaction with the UA side).
    LayerCanvas(wxWindow* parent, CdsDefinition& def, CdsRuntime* runtime, render::TextRasterizer& text,
                render::ImageLoader& images, const Color& background);
    ~LayerCanvas() override;

    void setLayers(std::vector<CanvasLayer> layers);
    /// Size of the display in 1/100 mm (0, 0: none; the layers then fill the canvas).
    void setDisplaySize(int width, int height);
    void setOptions(const render::RenderOptions& options);
    [[nodiscard]] const render::RenderOptions& options() const { return options_; }
    void setHighlight(std::uint32_t widgetId);
    /// Marks all layers as needing a repaint (coalesced).
    void requestRefresh();
    /// Starts/stops a repaint timer (frames per second; 0 = stop). The timer
    /// repaints when something changed, or on every tick while
    /// `setContinuousRepaint(true)` (screenshot checks).
    void setAnimation(int fps);
    void setContinuousRepaint(bool continuous) { continuous_ = continuous; }

    // --- zoom and pan ---------------------------------------------------------
    /// Zoom around a client point (nullptr: the centre); 1 = fitted.
    void setZoom(double zoom, const wxPoint* anchor = nullptr);
    [[nodiscard]] double zoom() const { return zoom_; }
    /// Back to the fitted view (zoom 1, no pan).
    void zoomToFit();
    /// Grid the dragged widgets snap to (1/100 mm; 0 = no snap).
    void setSnapStep(std::int64_t units) { snapStep_ = units; }
    [[nodiscard]] std::int64_t snapStep() const { return snapStep_; }
    /// Moves the highlighted widget by `dx`/`dy` units (arrow keys).
    void nudgeHighlighted(std::int64_t dx, std::int64_t dy);

    [[nodiscard]] std::uint64_t frameCount() const { return frames_; }
    /// Pixel size of the canvas.
    [[nodiscard]] wxSize canvasSize() const { return GetClientSize(); }
    /// Reads the canvas back as an image (draws a frame first).
    [[nodiscard]] wxImage captureImage();
    /// Draws the part [x, y, w, h] of `layer` (layer units) into a picture of
    /// exactly w·scaleX x h·scaleY pixels (off screen, no grid, no selection):
    /// the screenshot command of the API. Fonts scale with the picture
    /// (textScale = pixels per unit / 0.0378, the 96 dpi size of 1/100 mm).
    [[nodiscard]] wxImage captureRegion(const Layer& layer, double x, double y, double w, double h, double scaleX, double scaleY,
                                        float textScale);
    /// Pixels per layer unit of the fitted view on the canvas (the "natural" scale of a screenshot).
    [[nodiscard]] double fitScale(const Layer& layer) const { return scaleFor(layer); }
    /// The largest side a renderbuffer may have (GL_MAX_RENDERBUFFER_SIZE); 0 without OpenGL.
    [[nodiscard]] int maxRenderSize();
    /// Writes the current picture (after a frame) to a PNG file.
    bool savePicture(const std::filesystem::path& file);
    /// The current picture as PNG bytes (the screenshot command of the API).
    bool pictureToPng(std::string& png, int& width, int& height);
    /// Viewport (pixels, relative to the canvas) of a layer.
    [[nodiscard]] wxRect layerRect(const Layer& layer) const;
    /// Layer units under a client point of the layer's rectangle.
    [[nodiscard]] std::pair<double, double> layerUnitsAt(const Layer& layer, wxPoint px) const;
    /// The layer under a client point (nullptr: none).
    [[nodiscard]] const Layer* layerAt(wxPoint px) const;

    // --- callbacks ------------------------------------------------------------
    /// A click on the canvas (editor): the widget under the pointer, the
    /// layer alone when the click hit no widget, nothing when it hit no layer
    /// (the editor clears its selection).
    std::function<void(const Layer*, const Widget*)> onWidgetClicked;
    /// Right click on the canvas: the editor opens its context menu (screen position).
    std::function<void(Layer* layer, Widget* widget, const wxPoint& screenPoint)> onContextMenu;
    /// A drag of a widget begins (the editor keeps an undo snapshot).
    std::function<void(Layer& layer, Widget& widget)> onDragStarted;
    /// A widget was dragged (or nudged) to a new position (1/100 mm).
    std::function<void(Layer& layer, Widget& widget, std::int64_t x, std::int64_t y)> onDragged;
    /// The drag (or the nudge) is over: the editor closes the history entry of the move.
    std::function<void(Layer& layer, Widget& widget)> onDragEnded;
    /// Fired after each painted frame (screenshot logic).
    std::function<void(std::uint64_t frame)> onFrame;
    /// The pointer moved: the layer under it (nullptr: outside) and the layer units.
    std::function<void(const Layer*, double, double)> onCursorMoved;
    /// Fired from the destructor (the frame drops the canvas from its list).
    std::function<void(LayerCanvas*)> onDestroyed;

private:
    void onPaint(wxPaintEvent&);
    void onSize(wxSizeEvent&);
    void onEraseBackground(wxEraseEvent&) {}
    void onMouse(wxMouseEvent&);
    void onContextMenuEvent(wxContextMenuEvent&);
    void onCaptureLost(wxMouseCaptureLostEvent&);
    void onTimer(wxTimerEvent&);
    bool ensureContext();
    /// Draws all layers; returns false when the GL context is not usable.
    bool drawFrame();
    /// Draws into an off-screen framebuffer of w x h pixels and reads it back
    /// (`draw` does the drawing with the framebuffer bound); an invalid image when it failed.
    [[nodiscard]] wxImage renderOffScreen(int w, int h, const std::function<void()>& draw);
    [[nodiscard]] render::LayerViewport viewportFor(const Layer& layer) const;
    [[nodiscard]] double scaleFor(const Layer& layer) const;
    [[nodiscard]] wxPoint originFor(const Layer& layer) const;
    /// The mutable widget under the cursor (editor), nullptr when none.
    Widget* mutableWidgetAt(wxPoint px, Layer** layerOut);
    void handlePointer(wxMouseEvent& event, CdsRuntime::PointerAction action);
    void editInline(Layer& layer, Widget& widget);
    std::int64_t snap(std::int64_t value) const;
    void updateCursor(wxPoint px);

    CdsDefinition& def_;
    CdsRuntime* runtime_;
    render::TextRasterizer& text_;
    render::ImageLoader& images_;
    Color background_;
    std::unique_ptr<wxGLContext> context_;
    GladGLContext glad_{};
    bool glReady_{false};
    std::unique_ptr<render::Renderer> renderer_;
    std::vector<CanvasLayer> layers_;
    int displayWidth_{0};
    int displayHeight_{0};
    render::RenderOptions options_;
    std::uint32_t highlight_{0};
    bool dirty_{true};
    bool continuous_{false};
    double zoom_{1.0};
    wxPoint pan_{0, 0};
    std::int64_t snapStep_{0};
    // pointer state
    bool dragging_{false};      // a widget is being moved
    bool panning_{false};       // the view is being moved (middle button)
    wxPoint pressPoint_{0, 0};  // client point where the drag started
    wxPoint panStart_{0, 0};
    std::int64_t dragOriginX_{0}; // position of the dragged widget at the press
    std::int64_t dragOriginY_{0};
    bool dragNotified_{false};
    Layer* dragLayer_{nullptr};
    Widget* dragWidget_{nullptr};
    bool mouseCaptured_{false};
    std::uint32_t pressWidgetId_{0}; // edit box / combo box waiting for its release click
    std::uint64_t frames_{0};
    std::uint64_t lastRevision_{0};
    wxTimer timer_;

    wxDECLARE_EVENT_TABLE();
};

} // namespace arinc661::wxui
