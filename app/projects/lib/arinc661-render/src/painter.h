// Internal: texture cache and the per-widget painting (layer units).
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "arinc661/render/renderer.h"
#include "shapes.h"

namespace arinc661::render {

/// A textured quad (text or picture), two triangles, drawn after the flat geometry.
struct Sprite {
    std::uint32_t texture{0};
    PointF pos[4]; // top-left, top-right, bottom-right, bottom-left
    PointF uv[4];
    Color tint;
};

/// Clipping rectangle in layer units (origin top-left).
struct ClipRect {
    float x{0};
    float y{0};
    float w{0};
    float h{0};

    [[nodiscard]] bool empty() const { return w <= 0 || h <= 0; }
};

/// GL textures of rasterized texts and loaded pictures.
class TextureCache {
public:
    struct Entry {
        std::uint32_t id{0};
        int width{0};
        int height{0};
    };

    ~TextureCache() = default;

    /// Returns the texture of a rasterized text; uploads `bitmap` when `key`
    /// is not cached yet. Returns {0,0,0} for empty bitmaps.
    Entry text(GladGLContext& gl, const std::string& key, const Bitmap& bitmap);
    /// Loads (once) and uploads a picture; a failed load is remembered as {0,0,0}.
    Entry image(GladGLContext& gl, const std::filesystem::path& file, ImageLoader& loader);
    /// Drops all text textures.
    void clearText(GladGLContext& gl);
    void destroy(GladGLContext& gl);

private:
    Entry upload(GladGLContext& gl, const Bitmap& bitmap);
    static void release(GladGLContext& gl, Entry& e);

    std::map<std::string, Entry> textures_;
    std::size_t textCount_{0};
};

/// Horizontal placement of a text inside its box.
enum class Align { Left, Center, Right };

/// Everything the widget painters need while a frame is being built.
struct PaintContext {
    PaintContext(const CdsDefinition& definition, TextRasterizer& textRasterizer, TextureCache& textureCache,
                 ImageLoader& imageLoader, const RenderOptions& renderOptions, const CdsRuntime* cdsRuntime,
                 const Layer& cdsLayer)
        : def(definition), text(textRasterizer), textures(textureCache), images(imageLoader),
          options(renderOptions), runtime(cdsRuntime), layer(cdsLayer)
    {
    }

    const CdsDefinition& def;
    TextRasterizer& text;
    TextureCache& textures;
    ImageLoader& images;
    const RenderOptions& options;
    const CdsRuntime* runtime;
    const Layer& layer;
    GladGLContext* gl{nullptr}; // context used for texture uploads during the frame
    float unitsPerPixel{1.0F}; // layer units per screen pixel
    MeshBuilder mesh;
    std::vector<Sprite> sprites;
    std::vector<ClipRect> clipStack;

    // provided by the renderer
    std::function<void()> flush;                    // draw what has been accumulated
    std::function<void(const ClipRect&)> applyClip; // set the scissor (layer units)

    // --- style helpers (the default look of the widget library) ---
    /// Colour of the widget's `ColorIndex` parameter (name or index); `fallback`
    /// when the widget has no such parameter.
    [[nodiscard]] Color colorOf(const Widget& widget, const Color& fallback) const;
    /// Colour of the widget's `FillIndex` parameter.
    [[nodiscard]] Color fillOf(const Widget& widget, const Color& fallback) const;
    /// Horizontal alignment of the widget's `Alignment` parameter.
    [[nodiscard]] static Align alignOf(const Widget& widget, Align fallback);

    /// Rasterizes `text` and queues it inside `rect` (x,y,w,h in layer units).
    /// Returns the drawn size (0,0 when nothing was drawn).
    PointF drawText(const std::string& text, const Color& color, float x, float y, float w, float h, Align alignment,
                    int fontIndex = -1, int rotation = 0);
    /// Queues a picture (fitted, aspect ratio kept, centred).
    void drawPicture(const Picture& picture, float x, float y, float w, float h);
    /// Pushes an intersected clip and applies it (flushes first).
    void pushClip(const ClipRect& rect);
    void popClip();
};

/// Draws a widget (and its children) with its top-left corner at origin + Pos.
void paintWidget(const Widget& widget, PaintContext& cx, float originX, float originY, bool radioLook = false);

/// Draws a vector symbol fitted into the rectangle.
void paintSymbol(const Symbol& symbol, PaintContext& cx, float x, float y, float w, float h, const Color& color,
                 int depth = 0);

/// ARINC 661 font index -> platform text style.
[[nodiscard]] TextStyle textStyleFor(const CdsDefinition& def, int fontIndex);

/// Resolves the PictureReference of a widget; nullptr when unknown or missing.
[[nodiscard]] const Picture* resolvePicture(const CdsDefinition& def, const Widget& widget);

/// Entries of a string array parameter (EntryList, LabelStringArray ...).
[[nodiscard]] std::vector<std::string> stringArray(const Widget& widget, std::string_view name);

/// Splits a multi-line text on line feeds (multi-line labels and edit boxes).
[[nodiscard]] std::vector<std::string> textLines(const std::string& text);

} // namespace arinc661::render
