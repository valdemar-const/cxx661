// The OpenGL window that shows the layers: a wxGLCanvas with an OpenGL 3.3
// Core context, the reentrant glad loader and the renderer.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include <glad/gl.h> // before <wx/glcanvas.h>: it includes the system GL headers

#include <wx/glcanvas.h>
#include <wx/timer.h>

#include "arinc661/core/runtime.h"
#include "arinc661/render/renderer.h"
#include "arinc661/wx/export.h"

namespace arinc661::wxui {

/// One layer on the canvas: where it is drawn (pixels, origin top-left).
struct ARINC661_UI_WX_API CanvasLayer {
    const Layer* layer{nullptr};
    int x{0};
    int y{0};
    int width{0}; // 0 = the layer fills the canvas (aspect ratio kept)
    int height{0};
};

/// Shows layers with OpenGL; forwards clicks to the runtime and reports the
/// widget under the cursor.
class ARINC661_UI_WX_API LayerCanvas final : public wxGLCanvas {
public:
    /// `runtime` may be null (editor preview: no interaction).
    LayerCanvas(wxWindow* parent, CdsDefinition& def, CdsRuntime* runtime, render::TextRasterizer& text,
                render::ImageLoader& images, const Color& background);
    ~LayerCanvas() override;

    void setLayers(std::vector<CanvasLayer> layers);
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
    /// Zoom of the layers that fill the canvas (1 = fitted).
    void setZoom(double zoom);
    [[nodiscard]] double zoom() const { return zoom_; }

    [[nodiscard]] std::uint64_t frameCount() const { return frames_; }
    /// Pixel size of the canvas.
    [[nodiscard]] wxSize canvasSize() const { return GetClientSize(); }
    /// Reads the canvas back as an image (draws a frame first).
    [[nodiscard]] wxImage captureImage();
    /// Writes the current picture (after a frame) to a PNG file.
    bool savePicture(const std::filesystem::path& file);
    /// Viewport (pixels, relative to the canvas) of the layer filling the canvas.
    [[nodiscard]] wxRect layerRect(const Layer& layer) const;

    /// A click on a widget (nullptr when the click hit no widget).
    std::function<void(const Layer& layer, const Widget* widget)> onWidgetClicked;
    /// Fired after each painted frame (screenshot logic).
    std::function<void(std::uint64_t frame)> onFrame;

private:
    void onPaint(wxPaintEvent&);
    void onSize(wxSizeEvent&);
    void onEraseBackground(wxEraseEvent&) {}
    void onMouse(wxMouseEvent&);
    void onTimer(wxTimerEvent&);
    bool ensureContext();
    /// Draws all layers; returns false when the GL context is not usable.
    bool drawFrame();
    [[nodiscard]] const Layer* layerAt(wxPoint px, int& localX, int& localY) const;
    [[nodiscard]] render::LayerViewport viewportFor(const Layer& layer) const;
    void handlePointer(wxMouseEvent& event, CdsRuntime::PointerAction action);
    void editInline(Layer& layer, Widget& widget);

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
    render::RenderOptions options_;
    std::uint32_t highlight_{0};
    bool dirty_{true};
    bool continuous_{false};
    bool mouseCaptured_{false};
    double zoom_{1.0};
    std::uint32_t pressWidgetId_{0}; // edit box / combo box waiting for its release click
    std::uint64_t frames_{0};
    std::uint64_t lastRevision_{0};
    wxTimer timer_;

    wxDECLARE_EVENT_TABLE();
};

} // namespace arinc661::wxui
