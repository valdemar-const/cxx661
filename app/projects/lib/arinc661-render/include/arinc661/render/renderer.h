// The OpenGL 3.3 Core renderer of ARINC 661 layers. Uses the reentrant glad
// loader (every GL function is a member of GladGLContext), so several
// windows/contexts can each own their renderer. Text and pictures come in as
// RGBA bitmaps produced by the platform (TextRasterizer / ImageLoader are
// implemented by the GUI library), which keeps this layer toolkit-free.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include <glad/gl.h>

#include "arinc661/core/model.h"
#include "arinc661/core/runtime.h"
#include "arinc661/render/export.h"

namespace arinc661::render {

/// Straight (non-premultiplied) RGBA, 8 bits per channel, rows top to bottom.
struct ARINC661_RENDER_API Bitmap {
    int width{0};
    int height{0};
    std::vector<std::uint8_t> rgba;

    [[nodiscard]] bool empty() const { return width <= 0 || height <= 0 || rgba.empty(); }
};

/// Font request in platform terms (ARINC 661 fonts are indices into a table
/// configured on the server; the table maps them to platform fonts).
struct ARINC661_RENDER_API TextStyle {
    std::string family; // empty = platform default
    int pointSize{12};  // 0 = platform default
    bool bold{false};
    bool italic{false};

    [[nodiscard]] bool operator==(const TextStyle&) const = default;
};

/// Platform service: rasterizes text. Called from the render thread only.
class ARINC661_RENDER_API TextRasterizer {
public:
    virtual ~TextRasterizer() = default;
    [[nodiscard]] virtual Bitmap rasterize(std::string_view text, const TextStyle& style, const Color& color) = 0;
};

/// Platform service: decodes picture files (png, jpg, bmp ...) to RGBA.
class ARINC661_RENDER_API ImageLoader {
public:
    virtual ~ImageLoader() = default;
    [[nodiscard]] virtual Bitmap load(const std::filesystem::path& file) = 0;
};

struct ARINC661_RENDER_API RenderOptions {
    bool showGrid{false};      // 1000-unit grid of the layer (debugging aid)
    bool showWidgetFrames{false}; // outline of every widget
    Color gridColor{Color{60, 60, 60, 255}};
    Color background{Color::black};
    std::uint32_t highlightWidget{0}; // widget id to outline (selection in the tree)
    Color highlightColor{Color::yellow};
    bool pressedHighlight{true}; // draw pressed widgets with their "pressed" look
    float textScale{1.0F};       // multiplies the pixel height of the table fonts (off-screen captures at a given scale)
};

/// Where a layer is drawn on the canvas (pixels) and how the layer maps to it.
/// Where a layer is drawn on the canvas (pixels, origin top-left of the
/// window). `canvasHeight` is the height of the GL framebuffer, needed to
/// flip y for the GL viewport (origin bottom-left). `originX`/`originY` and
/// `unitsWidth`/`unitsHeight` name the part of the layer (in layer units) the
/// viewport shows; zeros mean the whole layer. An off-screen capture of a
/// rectangle at a given scale sets them (renderer units = pixels / scale).
struct ARINC661_RENDER_API LayerViewport {
    int x{0};
    int y{0};
    int width{0};
    int height{0};
    int canvasHeight{0};
    double originX{0.0};
    double originY{0.0};
    double unitsWidth{0.0};   // 0: layer.width
    double unitsHeight{0.0};  // 0: layer.height
    [[nodiscard]] bool empty() const { return width <= 0 || height <= 0; }
};

class RendererImpl;

/// Draws one CDS definition with OpenGL 3.3 Core.
class ARINC661_RENDER_API Renderer {
public:
    Renderer(const CdsDefinition& def, TextRasterizer& text, ImageLoader& images);
    ~Renderer();

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    /// Compiles the shaders and creates the GPU buffers. Must be called with
    /// the GL context current (after gladLoadGLContext()).
    bool initialize(GladGLContext& gl, std::string& error);
    /// Releases the GPU objects (context must be current).
    void shutdown(GladGLContext& gl);
    [[nodiscard]] bool isInitialized() const { return impl_ != nullptr; }

    /// Draws `layer` into `viewport` (pixels, origin top-left of the window).
    void renderLayer(GladGLContext& gl, const Layer& layer, const LayerViewport& viewport,
                     const CdsRuntime* runtime = nullptr, const RenderOptions& options = {});

    /// Layer units under a pixel of the viewport.
    static void pixelToLayer(const Layer& layer, const LayerViewport& viewport, int px, int py,
                                           double& x, double& y);

    /// Drops cached text textures (e.g. when fonts changed).
    void clearTextCache(GladGLContext& gl);

private:
    std::unique_ptr<RendererImpl> impl_;
};

} // namespace arinc661::render
