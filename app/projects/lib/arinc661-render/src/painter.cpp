// Painting of the ARINC 661 widgets (Part 1, section 3) with flat geometry
// and rasterized text. All coordinates are layer units, origin top-left,
// children are positioned relative to their container.
#include "painter.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>
#include <optional>

#include "arinc661/core/runtime.h"

namespace arinc661::render {

namespace {

// The default look of the widget library ("DEFAULT" UI of the reference
// toolkit on Linux: the grey Swing Metal look and feel; a Definition File
// sets its colours through ColorIndex, the Look and Feel files are not read).
const Color kPanelFill{218, 218, 218, 255};
const Color kPanelEdge{150, 150, 150, 255};
const Color kControlFill{214, 214, 214, 255};
const Color kControlFillPressed{150, 150, 150, 255};
const Color kControlFillOn{150, 170, 200, 255};
const Color kLightEdge{255, 255, 255, 255};
const Color kDarkEdge{100, 100, 100, 255};
const Color kTrack{190, 190, 190, 255};
const Color kField{255, 255, 255, 255};
const Color kThumb{228, 228, 228, 255};
const Color kFocus{90, 140, 220, 255};
const Color kSelection{120, 160, 220, 255};
const Color kMapFill{225, 235, 225, 255};
const Color kText{0, 0, 0, 255}; // text without ColorIndex, check marks, arrows

constexpr float kLineWidth = 20.0F; // layer units (a layer is 10000 x 10000 units)
constexpr float kBorderWidth = 25.0F;

// ARINC 661 enumerator values (Part 1, 4.6) used by the painters.
constexpr std::int64_t alignLeft = 0x13;
constexpr std::int64_t alignRight = 0x14;
constexpr std::int64_t alignTopLeft = 0x34;
constexpr std::int64_t alignTopRight = 0x35;
constexpr std::int64_t alignBottomLeft = 0x31;
constexpr std::int64_t alignBottomRight = 0x32;
constexpr std::int64_t orientLeftToRight = 0x41;
constexpr std::int64_t orientRightToLeft = 0x42;
constexpr std::int64_t orientTopToBottom = 0x43;
constexpr std::int64_t scrollAbsent = 0x10;

float fl(std::int64_t v)
{
    return static_cast<float>(v);
}

/// Width of a line of the widget library: at least 1.5 pixels on screen.
float lineWidth(const PaintContext& cx)
{
    return std::max(kLineWidth, 1.5F * cx.unitsPerPixel);
}

struct Local {
    float x{0};
    float y{0};
    float w{0};
    float h{0};
};

Local localRect(const Widget& w, float originX, float originY)
{
    const Extent e = effectiveExtent(w);
    return {originX + fl(w.posX()), originY + fl(w.posY()), fl(e.w), fl(e.h)};
}

bool isPressed(const PaintContext& cx, const Widget& w)
{
    return cx.options.pressedHighlight && cx.runtime != nullptr && cx.runtime->isPressed(cx.layer, w.id);
}

bool isOn(const Widget& w, const char* name)
{
    return w.integer(name, 0) != 0;
}

bool hasFocus(const PaintContext& cx, const Widget& w)
{
    return cx.runtime != nullptr && cx.layer.focusWidget == static_cast<std::int64_t>(w.id) && w.isEnabled();
}

/// Raised / sunken 3D border.
void bevel(PaintContext& cx, const Local& r, bool sunken, const Color& light = kLightEdge, const Color& dark = kDarkEdge)
{
    const float t = std::min(kBorderWidth, std::min(r.w, r.h) / 4.0F);
    const Color& top = sunken ? dark : light;
    const Color& bottom = sunken ? light : dark;
    cx.mesh.rect(r.x, r.y, r.w, t, top);
    cx.mesh.rect(r.x, r.y, t, r.h, top);
    cx.mesh.rect(r.x, r.y + r.h - t, r.w, t, bottom);
    cx.mesh.rect(r.x + r.w - t, r.y, t, r.h, bottom);
}

void focusRing(PaintContext& cx, const Local& r)
{
    cx.mesh.rectOutline(r.x + kBorderWidth, r.y + kBorderWidth, r.w - 2 * kBorderWidth, r.h - 2 * kBorderWidth, 12.0F,
                        kFocus);
}

/// Text colour of a widget: its ColorIndex parameter, else `fallback`.
Color textColor(const PaintContext& cx, const Widget& w, const Color& fallback)
{
    return cx.colorOf(w, fallback);
}

/// Formats a numeric value with the format string of an edit box / readout
/// ("####.##", "###" ...); plain text when the format is not a digit pattern.
std::string formatNumeric(double value, const std::string& format)
{
    if (format.empty() || format.find('#') == std::string::npos) {
        std::string text = std::to_string(value);
        if (text.find('.') != std::string::npos) {
            while (!text.empty() && text.back() == '0') text.pop_back();
            if (!text.empty() && text.back() == '.') text.pop_back();
        }
        return text;
    }
    const std::size_t dot = format.find('.');
    const std::size_t decimals = dot == std::string::npos ? 0 : format.size() - dot - 1;
    const int before = static_cast<int>(std::count(format.begin(), format.begin() + static_cast<std::ptrdiff_t>(dot == std::string::npos ? format.size() : dot), '#'));
    std::string digits = std::to_string(value);
    const bool negative = !digits.empty() && digits[0] == '-';
    if (negative) digits.erase(digits.begin());
    std::string whole = digits.substr(0, digits.find('.'));
    std::string frac = digits.find('.') == std::string::npos ? std::string() : digits.substr(digits.find('.') + 1);
    whole.resize(static_cast<std::size_t>(std::max(before, 1)), ' ');
    while (frac.size() < decimals) frac.push_back('0');
    frac.resize(decimals);
    std::string out = whole;
    if (decimals > 0) out += "." + frac;
    if (negative) {
        const std::size_t first = out.find_first_not_of(' ');
        if (first != std::string::npos && first > 0) out[first - 1] = '-';
        else out = "-" + out;
    }
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// PaintContext helpers
// ---------------------------------------------------------------------------

TextStyle textStyleFor(const CdsDefinition& def, int fontIndex)
{
    TextStyle style;
    style.pointSize = 0; // 0 = sized by the widget box
    if (fontIndex >= 0) {
        if (const FontEntry* f = def.graphics.font(fontIndex); f != nullptr) {
            style.family = f->physicalName;
            style.bold = f->bold;
            style.italic = f->italic;
            style.pointSize = f->size;
        }
    }
    return style;
}

Color PaintContext::colorOf(const Widget& widget, const Color& fallback) const
{
    if (widget.find("ColorIndex") == nullptr) return fallback;
    const std::int64_t index = widget.integer("ColorIndex", def.graphics.defaultColorIndex);
    return def.graphics.colorValue(index);
}

Color PaintContext::fillOf(const Widget& widget, const Color& fallback) const
{
    if (widget.find("FillIndex") == nullptr) return fallback;
    return def.graphics.colorValue(widget.integer("FillIndex", def.graphics.defaultColorIndex));
}

Align PaintContext::alignOf(const Widget& widget, Align fallback)
{
    if (widget.find("Alignment") == nullptr) return fallback;
    switch (widget.integer("Alignment", -1)) {
    case alignLeft:
    case alignTopLeft:
    case alignBottomLeft:
        return Align::Left;
    case alignRight:
    case alignTopRight:
    case alignBottomRight:
        return Align::Right;
    case 0x15: // A661_CENTER
    case 0x30:
    case 0x33:
    case 0x11:
    case 0x12:
        return Align::Center;
    default:
        return fallback;
    }
}

std::vector<std::string> textLines(const std::string& text)
{
    std::vector<std::string> lines;
    std::string current;
    for (const char c : text) {
        if (c == '\n') {
            lines.push_back(current);
            current.clear();
        } else if (c != '\r') {
            current.push_back(c);
        }
    }
    lines.push_back(current);
    return lines;
}

std::vector<std::string> stringArray(const Widget& widget, std::string_view name)
{
    if (const Prop* p = widget.find(name)) {
        if (auto v = get_if<std::vector<std::string>>(&p->value)) return *v;
        if (auto s = get_if<std::string>(&p->value)) return textLines(*s);
        if (!trim(p->raw).empty()) return textLines(p->raw);
    }
    return {};
}

PointF PaintContext::drawText(const std::string& str, const Color& color, float x, float y, float w, float h,
                              Align alignment, int fontIndex, int rotation)
{
    if (str.empty() || w <= 0 || h <= 0 || gl == nullptr) return {};
    // On-screen size in pixels: the font of the table when it has one (points
    // at 96 dpi), else fitted to the box; never taller than the box. The
    // rasterizer takes the value as the pixel height of the font.
    const float boxPx = h / unitsPerPixel;
    int pixelHeight = 0;
    const float textScale = options.textScale > 0.0F ? options.textScale : 1.0F;
    TextStyle style = textStyleFor(def, fontIndex);
    if (style.pointSize > 0) pixelHeight = static_cast<int>(style.pointSize * 96 / 72 * textScale);
    if (pixelHeight <= 0 || pixelHeight > boxPx) pixelHeight = std::clamp(static_cast<int>(boxPx * 0.78F), 7, static_cast<int>(200.0F * std::max(1.0F, textScale)));
    style.pointSize = std::max(pixelHeight, 6);
    std::string key = "t:" + std::to_string(style.pointSize) + ":" + style.family + (style.bold ? "b" : "")
                      + (style.italic ? "i" : "") + ":" + color.toHex() + ":" + str;
    Bitmap bitmap = text.rasterize(str, style, color);
    if (bitmap.empty()) return {};
    // a capture at an explicit scale: the label also has to fit the width of
    // its box (the table fonts grow with the scale; a label wider than its
    // widget would cover its neighbours)
    if (options.textScale != 1.0F && bitmap.width > 0 && static_cast<float>(bitmap.width) > w / unitsPerPixel) {
        const int fitted = std::max(6, static_cast<int>(static_cast<float>(pixelHeight) * (w / unitsPerPixel) / static_cast<float>(bitmap.width)));
        if (fitted < pixelHeight) {
            style.pointSize = fitted;
            key = "t:" + std::to_string(fitted) + ":" + style.family + (style.bold ? "b" : "") + (style.italic ? "i" : "") + ":" + color.toHex() + ":" + str;
            bitmap = text.rasterize(str, style, color);
            if (bitmap.empty()) return {};
        }
    }
    const TextureCache::Entry entry = textures.text(*gl, key, bitmap);
    if (entry.id == 0) return {};
    const float bw = static_cast<float>(bitmap.width) * unitsPerPixel;
    const float bh = static_cast<float>(bitmap.height) * unitsPerPixel;
    float px = x;
    if (alignment == Align::Center) px = x + (w - bw) / 2.0F;
    if (alignment == Align::Right) px = x + (w - bw);
    const float py = y + (h - bh) / 2.0F;
    Sprite s;
    s.texture = entry.id;
    s.tint = Color::white;
    const PointF corners[4] = {{px, py}, {px + bw, py}, {px + bw, py + bh}, {px, py + bh}};
    const PointF uvs[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    // rotation (degrees, clockwise on screen) around the centre of the label box
    const float cxp = x + w / 2.0F;
    const float cyp = y + h / 2.0F;
    const float rad = static_cast<float>(rotation) * static_cast<float>(std::numbers::pi) / 180.0F;
    const float cosA = std::cos(rad);
    const float sinA = std::sin(rad);
    for (int i = 0; i < 4; ++i) {
        const float dx = corners[i].x - cxp;
        const float dy = corners[i].y - cyp;
        s.pos[i] = {cxp + dx * cosA - dy * sinA, cyp + dx * sinA + dy * cosA};
        s.uv[i] = uvs[i];
    }
    sprites.push_back(s);
    return {bw, bh};
}

void PaintContext::drawPicture(const Picture& picture, float x, float y, float w, float h)
{
    if (picture.path.empty() || w <= 0 || h <= 0 || gl == nullptr) return;
    const TextureCache::Entry entry = textures.image(*gl, picture.path, images);
    if (entry.id == 0 || entry.width <= 0 || entry.height <= 0) return;
    const float aspect = static_cast<float>(entry.width) / static_cast<float>(entry.height);
    float bw = w;
    float bh = w / aspect;
    if (iequals(picture.size, "stretched")) {
        bh = h;
    } else if (bh > h) {
        // "proportionate" (the default): keep the aspect ratio, centre inside
        bh = h;
        bw = h * aspect;
    }
    const float px = x + (w - bw) / 2.0F;
    const float py = y + (h - bh) / 2.0F;
    Sprite s;
    s.texture = entry.id;
    s.tint = Color::white;
    s.pos[0] = {px, py};
    s.pos[1] = {px + bw, py};
    s.pos[2] = {px + bw, py + bh};
    s.pos[3] = {px, py + bh};
    s.uv[0] = {0, 0};
    s.uv[1] = {1, 0};
    s.uv[2] = {1, 1};
    s.uv[3] = {0, 1};
    sprites.push_back(s);
}

void PaintContext::pushClip(const ClipRect& rect)
{
    flush();
    ClipRect c = rect;
    if (!clipStack.empty()) {
        const ClipRect& p = clipStack.back();
        const float x0 = std::max(c.x, p.x);
        const float y0 = std::max(c.y, p.y);
        const float x1 = std::min(c.x + c.w, p.x + p.w);
        const float y1 = std::min(c.y + c.h, p.y + p.h);
        c = ClipRect{x0, y0, std::max(0.0F, x1 - x0), std::max(0.0F, y1 - y0)};
    }
    clipStack.push_back(c);
    applyClip(c);
}

void PaintContext::popClip()
{
    flush();
    if (!clipStack.empty()) clipStack.pop_back();
    applyClip(clipStack.empty() ? ClipRect{} : clipStack.back());
}

// ---------------------------------------------------------------------------
// TextureCache
// ---------------------------------------------------------------------------

TextureCache::Entry TextureCache::upload(GladGLContext& gl, const Bitmap& bitmap)
{
    if (bitmap.empty()) return {};
    Entry e;
    e.width = bitmap.width;
    e.height = bitmap.height;
    gl.GenTextures(1, &e.id);
    gl.BindTexture(GL_TEXTURE_2D, e.id);
    gl.PixelStorei(GL_UNPACK_ALIGNMENT, 1);
    gl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, bitmap.width, bitmap.height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                  bitmap.rgba.data());
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    gl.BindTexture(GL_TEXTURE_2D, 0);
    return e;
}

void TextureCache::release(GladGLContext& gl, Entry& e)
{
    if (e.id != 0) {
        gl.DeleteTextures(1, &e.id);
        e.id = 0;
    }
}

TextureCache::Entry TextureCache::text(GladGLContext& gl, const std::string& key, const Bitmap& bitmap)
{
    auto it = textures_.find(key);
    if (it != textures_.end()) return it->second;
    // bound the cache: text changes with every value update
    if (textCount_ > 512) clearText(gl);
    Entry e = upload(gl, bitmap);
    textures_[key] = e;
    ++textCount_;
    return e;
}

TextureCache::Entry TextureCache::image(GladGLContext& gl, const std::filesystem::path& file, ImageLoader& loader)
{
    const std::string key = "p:" + file.string();
    auto it = textures_.find(key);
    if (it != textures_.end()) return it->second;
    Entry e = upload(gl, loader.load(file));
    textures_[key] = e;
    return e;
}

void TextureCache::clearText(GladGLContext& gl)
{
    for (auto it = textures_.begin(); it != textures_.end();) {
        if (it->first.starts_with("t:")) {
            release(gl, it->second);
            it = textures_.erase(it);
        } else {
            ++it;
        }
    }
    textCount_ = 0;
}

void TextureCache::destroy(GladGLContext& gl)
{
    for (auto& [key, e] : textures_) release(gl, e);
    textures_.clear();
    textCount_ = 0;
}

// ---------------------------------------------------------------------------
// symbols
// ---------------------------------------------------------------------------

namespace {

/// Value of a symbol command property as a number.
double num(const Prop* p, double fallback)
{
    if (p == nullptr) return fallback;
    if (auto i = get_if<std::int64_t>(&p->value)) return static_cast<double>(*i);
    if (auto d = get_if<double>(&p->value)) return *d;
    if (auto b = get_if<bool>(&p->value)) return *b ? 1.0 : 0.0;
    if (auto i = parseInteger(p->raw)) return static_cast<double>(*i);
    if (auto d = parseReal(p->raw)) return *d;
    return fallback;
}

bool flag(const Prop* p)
{
    if (p == nullptr) return false;
    if (auto b = get_if<bool>(&p->value)) return *b;
    return num(p, 0.0) != 0.0;
}

/// Colour of a ColorIndex property of a symbol command (index or name).
Color symbolColor(const PaintContext& cx, const Prop* p, const Color& fallback)
{
    if (p == nullptr) return fallback;
    if (auto s = get_if<std::string>(&p->value)) {
        if (auto index = cx.def.graphics.resolveColor(*s)) return cx.def.graphics.colorValue(*index);
        return fallback;
    }
    if (auto i = get_if<std::int64_t>(&p->value)) return cx.def.graphics.colorValue(*i);
    return fallback;
}

std::vector<PointF> symbolVertices(const Prop* p, float sx, float sy)
{
    std::vector<PointF> points;
    if (p == nullptr) return points;
    if (auto v = get_if<std::vector<std::int64_t>>(&p->value)) {
        for (std::size_t i = 0; i + 1 < v->size(); i += 2) {
            points.push_back({static_cast<float>((*v)[i]) * sx, static_cast<float>((*v)[i + 1]) * sy});
        }
    } else if (!trim(p->raw).empty()) {
        // "x,y x,y ..." or "x y, x y": every pair of numbers is a vertex
        std::vector<float> values;
        std::string token;
        const auto flushToken = [&] {
            if (!token.empty()) {
                if (auto v = parseReal(token)) values.push_back(static_cast<float>(*v));
                token.clear();
            }
        };
        for (const char c : p->raw) {
            if (std::isdigit(static_cast<unsigned char>(c)) || c == '-' || c == '+' || c == '.') token.push_back(c);
            else flushToken();
        }
        flushToken();
        for (std::size_t i = 0; i + 1 < values.size(); i += 2) points.push_back({values[i] * sx, values[i + 1] * sy});
    }
    return points;
}

/// Drawing state of a symbol representation (set by the SET_* commands).
struct SymbolState {
    Color color;
    int font{-1};
    float tx{0};
    float ty{0};
    float angle{0}; // degrees
    float scale{1};
    float cx{0};
    float cy{0};

    PointF map(float x, float y) const
    {
        const float dx = (x - cx) * scale;
        const float dy = (y - cy) * scale;
        const float rad = angle * static_cast<float>(std::numbers::pi) / 180.0F;
        return {cx + tx + dx * std::cos(rad) - dy * std::sin(rad), cy + ty + dx * std::sin(rad) + dy * std::cos(rad)};
    }
};

} // namespace

void paintSymbol(const Symbol& symbol, PaintContext& cx, float x, float y, float w, float h, const Color& color,
                 int depth)
{
    if (depth > 4) return;
    // symbol coordinates are 0..1000 in both directions
    const float sx = w / 1000.0F;
    const float sy = h / 1000.0F;
    SymbolState state;
    state.color = color;
    const auto pt = [&](const Prop* px, const Prop* py, float fx, float fy) {
        const PointF mapped = state.map(static_cast<float>(num(px, fx)) * sx, static_cast<float>(num(py, fy)) * sy);
        return PointF{x + mapped.x, y + mapped.y};
    };
    const auto len = [&](const Prop* p, float fallback) { return static_cast<float>(num(p, fallback)) * sx * state.scale; };

    for (const auto& cmd : symbol.standard) {
        const std::string_view t = cmd.type;
        const Prop* filled = cmd.find("Filled");
        const bool isFilled = flag(filled);
        if (t == "A661_SYMBOL_DEFN_SET_COLOR") {
            state.color = symbolColor(cx, cmd.find("ColorIndex"), state.color);
        } else if (t == "A661_SYMBOL_DEFN_SET_FONT") {
            state.font = static_cast<int>(num(cmd.find("Font"), -1.0));
        } else if (t == "A661_SYMBOL_DEFN_SET_TRANSLATION") {
            state.tx = static_cast<float>(num(cmd.find("TranslationX"), 0.0)) * sx;
            state.ty = static_cast<float>(num(cmd.find("TranslationY"), 0.0)) * sy;
        } else if (t == "A661_SYMBOL_DEFN_SET_SCALE") {
            state.scale = static_cast<float>(num(cmd.find("ScaleX"), 1.0));
            state.cx = static_cast<float>(num(cmd.find("CenterX"), 500.0)) * sx;
            state.cy = static_cast<float>(num(cmd.find("CenterY"), 500.0)) * sy;
        } else if (t == "A661_SYMBOL_DEFN_SET_ROTATION") {
            state.angle = static_cast<float>(num(cmd.find("RotationAngle"), 0.0));
            state.cx = static_cast<float>(num(cmd.find("CenterX"), 500.0)) * sx;
            state.cy = static_cast<float>(num(cmd.find("CenterY"), 500.0)) * sy;
        } else if (t == "A661_SYMBOL_DEFN_LINE") {
            const PointF a = pt(cmd.find("PosXStart"), cmd.find("PosYStart"), 0, 0);
            const PointF b = pt(cmd.find("PosXEnd"), cmd.find("PosYEnd"), 1000, 1000);
            cx.mesh.line(a.x, a.y, b.x, b.y, lineWidth(cx), state.color);
        } else if (t == "A661_SYMBOL_DEFN_LINE_POLAR") {
            const PointF a = pt(cmd.find("PosXStart"), cmd.find("PosYStart"), 500, 500);
            const float rad = static_cast<float>(num(cmd.find("RotationAngle"), 0.0)) * static_cast<float>(std::numbers::pi) / 180.0F;
            const float l = len(cmd.find("LineLength"), 500.0F);
            cx.mesh.line(a.x, a.y, a.x + l * std::cos(rad), a.y - l * std::sin(rad), lineWidth(cx), state.color);
        } else if (t == "A661_SYMBOL_DEFN_RECTANGLE") {
            const PointF a = pt(cmd.find("PosX"), cmd.find("PosY"), 0, 0);
            const PointF b = pt(cmd.find("SizeX"), cmd.find("SizeY"), 1000, 1000);
            const float x1 = std::min(a.x, b.x);
            const float y1 = std::min(a.y, b.y);
            const float x2 = std::max(a.x, b.x);
            const float y2 = std::max(a.y, b.y);
            if (isFilled) cx.mesh.rect(x1, y1, x2 - x1, y2 - y1, state.color);
            cx.mesh.rectOutline(x1, y1, x2 - x1, y2 - y1, lineWidth(cx), state.color);
        } else if (t == "A661_SYMBOL_DEFN_TRIANGLE") {
            PointF a = pt(cmd.find("PosX"), cmd.find("PosY"), 0, 1000);
            PointF b = pt(cmd.find("PosX2"), cmd.find("PosY2"), 500, 0);
            PointF c = pt(cmd.find("PosX3"), cmd.find("PosY3"), 1000, 1000);
            if (isFilled) cx.mesh.triangle(a, b, c, state.color);
            const PointF edges[3] = {a, b, c};
            cx.mesh.polyline(edges, true, lineWidth(cx), state.color);
        } else if (t == "A661_SYMBOL_DEFN_ARC_CIRCLE") {
            const PointF c = pt(cmd.find("PosX"), cmd.find("PosY"), 500, 500);
            const float r = len(cmd.find("Radius"), 500.0F);
            const float a0 = static_cast<float>(num(cmd.find("StartAngle"), 0.0));
            const float a1 = static_cast<float>(num(cmd.find("EndAngle"), 360.0));
            cx.mesh.arc(c.x, c.y, r, r, a0, a1, isFilled, isFilled, state.color, 48, lineWidth(cx));
        } else if (t == "A661_SYMBOL_DEFN_ARC_ELLIPSE") {
            const PointF c = pt(cmd.find("PosX"), cmd.find("PosY"), 500, 500);
            const float rx = len(cmd.find("SizeX"), 1000.0F) / 2.0F;
            const float ry = len(cmd.find("SizeY"), 1000.0F) / 2.0F;
            const float a0 = static_cast<float>(num(cmd.find("StartAngle"), 0.0));
            const float a1 = static_cast<float>(num(cmd.find("EndAngle"), 360.0));
            cx.mesh.arc(c.x, c.y, rx, ry, a0, a1, isFilled, isFilled, state.color, 48, lineWidth(cx));
        } else if (t == "A661_SYMBOL_DEFN_POLYLINE" || t == "A661_SYMBOL_DEFN_TRIANGLE_FAN" ||
                   t == "A661_SYMBOL_DEFN_TRIANGLE_STRIP") {
            std::vector<PointF> raw = symbolVertices(cmd.find("Vertices"), sx, sy);
            std::vector<PointF> points;
            for (const PointF& p : raw) {
                const PointF m = state.map(p.x, p.y);
                points.push_back({x + m.x, y + m.y});
            }
            const bool closed = t == "A661_SYMBOL_DEFN_POLYLINE" ? flag(cmd.find("Closed")) : isFilled;
            if (points.size() >= 3 && isFilled) cx.mesh.polygon(points, state.color);
            if (points.size() >= 2) cx.mesh.polyline(points, closed, lineWidth(cx), state.color);
        } else if (t == "A661_SYMBOL_DEFN_TEXT") {
            const PointF a = pt(cmd.find("PosX"), cmd.find("PosY"), 0, 0);
            const std::string text = cmd.find("StringText") != nullptr ? cmd.find("StringText")->raw : std::string();
            Align align = Align::Left;
            if (cmd.find("Alignment") != nullptr) {
                const std::int64_t v = static_cast<std::int64_t>(num(cmd.find("Alignment"), 0x13));
                align = v == alignRight ? Align::Right : v == 0x15 ? Align::Center : Align::Left;
            }
            cx.drawText(text, state.color, a.x - (align == Align::Center ? 1500.0F * sx : align == Align::Right ? 3000.0F * sx : 0.0F), a.y,
                        3000.0F * sx, 500.0F * sy, align, state.font);
        } else if (t == "A661_SYMBOL_DEFN_SYMBOL_REF") {
            const std::string name = cmd.find("SymbolReference") != nullptr ? cmd.find("SymbolReference")->raw : std::string();
            if (const Symbol* nested = cx.def.findSymbol(trim(name)); nested != nullptr && nested != &symbol) {
                const PointF a = pt(cmd.find("PosX"), cmd.find("PosY"), 0, 0);
                paintSymbol(*nested, cx, a.x, a.y, w, h, state.color, depth + 1);
            }
        }
    }
}

// ---------------------------------------------------------------------------
// widgets
// ---------------------------------------------------------------------------

namespace {

void panel(PaintContext& cx, const Widget& w, const Local& r, bool raised)
{
    if (raised) {
        // drop shadow, then the raised panel
        cx.mesh.rect(r.x + 40.0F, r.y + 40.0F, r.w, r.h, Color{0, 0, 0, 60});
        cx.mesh.rect(r.x, r.y, r.w, r.h, kPanelFill);
        bevel(cx, r, false);
        return;
    }
    cx.mesh.rect(r.x, r.y, r.w, r.h, kPanelFill);
    if (w.integer("StyleSet", 0) != 0 || w.type == "A661_SCROLL_PANEL" || w.type == "A661_MENU_BAR") {
        cx.mesh.rectOutline(r.x, r.y, r.w, r.h, 6.0F, kPanelEdge);
    }
}

void drawButtonLabel(PaintContext& cx, const Widget& w, const Local& r, const std::string& label, float leftInset,
                     float rightInset)
{
    const Color color = textColor(cx, w, kText);
    cx.drawText(label, color, r.x + leftInset + 60.0F, r.y, r.w - leftInset - rightInset - 120.0F, r.h,
                cx.alignOf(w, Align::Center));
}

/// Push/toggle/multi-state/picture buttons.
void button(PaintContext& cx, const Widget& w, const Local& r)
{
    const bool down = isPressed(cx, w);
    bool on = false;
    std::string label;
    if (w.type == "A661_TOGGLE_BUTTON" || w.type == "A661_PICTURE_TOGGLE_BUTTON") {
        on = isOn(w, "InnerState");
        label = on && w.boolean("AlternateFlag", false) ? w.text("AlternateString") : w.text("String");
        if (label.empty()) label = w.text("LabelString");
    } else if (w.type == "A661_MULTI_STATE_BUTTON") {
        const auto entries = stringArray(w, "LabelStringArray");
        const auto state = static_cast<std::size_t>(std::max<std::int64_t>(0, w.integer("ButtonState", 0)));
        label = state < entries.size() ? entries[state] : std::string();
    } else if (w.type == "A661_POP_UP_MENU_BUTTON") {
        label = w.text("LabelString");
    } else {
        label = w.text("LabelString");
    }
    cx.mesh.rect(r.x, r.y, r.w, r.h, on ? kControlFillOn : (down ? kControlFillPressed : kControlFill));
    bevel(cx, r, down);
    float leftInset = 0.0F;
    float rightInset = 0.0F;
    if (w.type.starts_with("A661_PICTURE_") || w.type == "A661_POP_UP_MENU_BUTTON") {
        if (const Picture* picture = cx.def.pictureFor(w); picture != nullptr) {
            const float side = std::max(r.h - 2 * kBorderWidth, 10.0F);
            const bool atRight = w.integer("PicturePosition", alignLeft) == alignRight;
            const float px = atRight ? r.x + r.w - side - kBorderWidth : r.x + kBorderWidth;
            cx.drawPicture(*picture, px, r.y + kBorderWidth, side, side);
            if (atRight) rightInset = side; else leftInset = side;
        }
    }
    if (w.type == "A661_POP_UP_MENU_BUTTON") {
        // arrow head on the right
        const float aw = std::min(r.h * 0.6F, r.w * 0.25F);
        cx.mesh.triangle({r.x + r.w - aw, r.y + r.h * 0.35F}, {r.x + r.w - aw * 0.3F, r.y + r.h * 0.35F},
                         {r.x + r.w - aw * 0.65F, r.y + r.h * 0.7F}, kText);
        rightInset = std::max(rightInset, aw);
    }
    if (!label.empty()) drawButtonLabel(cx, w, r, label, leftInset, rightInset);
    if (hasFocus(cx, w)) focusRing(cx, r);
}

void checkButton(PaintContext& cx, const Widget& w, const Local& r, bool radioLook)
{
    const bool down = isPressed(cx, w);
    const bool on = isOn(w, "CheckButtonState");
    const float side = std::min(r.h, r.w) * 0.8F;
    const bool atRight = w.integer("PicturePosition", alignLeft) == alignRight;
    const float bx = atRight ? r.x + r.w - side : r.x;
    const float by = r.y + (r.h - side) / 2.0F;
    if (radioLook) {
        cx.mesh.ellipse(bx + side / 2.0F, by + side / 2.0F, side / 2.0F, side / 2.0F, kControlFill);
        cx.mesh.ellipseOutline(bx + side / 2.0F, by + side / 2.0F, side / 2.0F, side / 2.0F, lineWidth(cx), kLightEdge);
        if (on) cx.mesh.ellipse(bx + side / 2.0F, by + side / 2.0F, side * 0.22F, side * 0.22F, textColor(cx, w, kText));
    } else {
        cx.mesh.rect(bx, by, side, side, down ? kControlFillPressed : kControlFill);
        bevel(cx, Local{bx, by, side, side}, false);
        if (on) {
            const float m = side * 0.25F;
            cx.mesh.line(bx + m, by + side * 0.5F, bx + side * 0.45F, by + side - m, side * 0.12F, kText);
            cx.mesh.line(bx + side * 0.45F, by + side - m, bx + side - m, by + m, side * 0.12F, kText);
        }
    }
    const std::string label = w.text("LabelString");
    if (!label.empty()) {
        const float tx = atRight ? r.x : r.x + side + 60.0F;
        const float tw = r.w - side - 120.0F;
        cx.drawText(label, textColor(cx, w, kText), tx, r.y, tw, r.h, atRight ? Align::Right : Align::Left);
    }
    if (hasFocus(cx, w)) {
        cx.mesh.rectOutline(r.x, r.y, r.w, r.h, 12.0F, kFocus);
    }
}

/// Orientation of a slider: horizontal?
bool isHorizontal(const Widget& w)
{
    const std::int64_t o = w.integer("Orientation", orientLeftToRight);
    return o == orientLeftToRight || o == orientRightToLeft;
}

void slider(PaintContext& cx, const Widget& w, const Local& r)
{
    const bool horizontal = isHorizontal(w);
    const double min = w.real("MinValue", 0.0);
    const double max = w.real("MaxValue", 100.0);
    const double value = w.real("Value", min);
    const double ratio = max > min ? std::clamp((value - min) / (max - min), 0.0, 1.0) : 0.0;
    const bool reversed = w.integer("Orientation", orientLeftToRight) == orientRightToLeft ||
                          w.integer("Orientation", orientLeftToRight) == orientTopToBottom;
    const float pos = static_cast<float>(reversed ? 1.0 - ratio : ratio);
    const float thumb = std::min(horizontal ? r.h : r.w, (horizontal ? r.w : r.h) * 0.5F);
    if (horizontal) {
        cx.mesh.rect(r.x + thumb / 2.0F, r.y + r.h * 0.4F, r.w - thumb, r.h * 0.2F, kTrack);
        const float tx = r.x + pos * (r.w - thumb);
        cx.mesh.rect(tx, r.y, thumb, r.h, kThumb);
        bevel(cx, Local{tx, r.y, thumb, r.h}, false, Color::white, kDarkEdge);
        // major ticks
        const double interval = w.real("MajorTickInterval", 0.0);
        if (interval > 0.0 && max > min) {
            for (double v = min; v <= max + 1e-9; v += interval) {
                const float x = r.x + thumb / 2.0F + static_cast<float>((v - min) / (max - min)) * (r.w - thumb);
                cx.mesh.line(x, r.y + r.h * 0.75F, x, r.y + r.h * 0.95F, 6.0F, kLightEdge);
            }
        }
    } else {
        cx.mesh.rect(r.x + r.w * 0.4F, r.y + thumb / 2.0F, r.w * 0.2F, r.h - thumb, kTrack);
        const float ty = r.y + pos * (r.h - thumb);
        cx.mesh.rect(r.x, ty, r.w, thumb, kThumb);
        bevel(cx, Local{r.x, ty, r.w, thumb}, false, Color::white, kDarkEdge);
    }
    if (hasFocus(cx, w)) focusRing(cx, r);
}

void fieldFrame(PaintContext& cx, const Widget& w, const Local& r)
{
    cx.mesh.rect(r.x, r.y, r.w, r.h, kField);
    cx.mesh.rectOutline(r.x, r.y, r.w, r.h, lineWidth(cx), kLightEdge);
    if (hasFocus(cx, w) || isPressed(cx, w)) cx.mesh.rectOutline(r.x, r.y, r.w, r.h, 8.0F, kFocus);
}

/// Legend of numeric edit boxes and readouts at its LegendPosition.
void legend(PaintContext& cx, const Widget& w, const Local& r)
{
    const std::string text = w.text("LegendString");
    if (text.empty() || w.boolean("LegendRemoved", false)) return;
    const Color color = textColor(cx, w, Color{80, 80, 80, 255});
    const std::int64_t position = w.integer("LegendPosition", alignLeft);
    const float area = static_cast<float>(std::max<std::int64_t>(w.integer("LegendAreaSizeX", 0), 0));
    if (position == 0x12) { // bottom
        cx.drawText(text, color, r.x, r.y + r.h + 20.0F, r.w, 500.0F, Align::Center);
    } else if (position == 0x11) { // top
        cx.drawText(text, color, r.x, r.y - 520.0F, r.w, 500.0F, Align::Center);
    } else if (position == alignRight) {
        cx.drawText(text, color, r.x + r.w + 40.0F, r.y, area > 0 ? area : 3000.0F, r.h, Align::Left);
    } else {
        cx.drawText(text, color, r.x - (area > 0 ? area + 40.0F : 3040.0F), r.y, area > 0 ? area : 3000.0F, r.h, Align::Right);
    }
}

void editBox(PaintContext& cx, const Widget& w, const Local& r)
{
    fieldFrame(cx, w, r);
    const bool numeric = w.type.starts_with("A661_EDIT_BOX_NUMERIC");
    const std::string text = numeric ? formatNumeric(w.real("Value", 0.0), w.text("FormatString")) : w.text("LabelString");
    const Color color = textColor(cx, w, kText);
    const Align align = cx.alignOf(w, numeric ? Align::Right : Align::Left);
    const auto lines = textLines(text);
    if (lines.size() > 1) {
        const float lineH = r.h / static_cast<float>(lines.size());
        for (std::size_t i = 0; i < lines.size(); ++i) {
            cx.drawText(lines[i], color, r.x + 50.0F, r.y + lineH * static_cast<float>(i), r.w - 100.0F, lineH, Align::Left);
        }
    } else {
        cx.drawText(text, color, r.x + 50.0F, r.y, r.w - 100.0F, r.h, align);
    }
    legend(cx, w, r);
}

void dropDownList(PaintContext& cx, const Local& r, const std::vector<std::string>& entries, std::size_t selected,
                  float rowHeight, bool up)
{
    const float listHeight = rowHeight * static_cast<float>(entries.size()) + 40.0F;
    const float ly = up ? r.y - listHeight - 20.0F : r.y + r.h + 20.0F;
    cx.mesh.rect(r.x + 40.0F, ly + 40.0F, r.w, listHeight, Color{0, 0, 0, 60});
    cx.mesh.rect(r.x, ly, r.w, listHeight, kField);
    cx.mesh.rectOutline(r.x, ly, r.w, listHeight, lineWidth(cx), kDarkEdge);
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const float ry = ly + 20.0F + rowHeight * static_cast<float>(i);
        if (i == selected) cx.mesh.rect(r.x + 10.0F, ry, r.w - 20.0F, rowHeight, kSelection);
        cx.drawText(entries[i], kText, r.x + 50.0F, ry, r.w - 100.0F, rowHeight, Align::Left);
    }
}

void comboBox(PaintContext& cx, const Widget& w, const Local& r)
{
    const bool down = isPressed(cx, w);
    cx.mesh.rect(r.x, r.y, r.w, r.h, down ? kControlFillPressed : kControlFill);
    bevel(cx, r, down);
    const float arrowWidth = std::clamp(static_cast<float>(std::max<std::int64_t>(w.integer("SelectingAreaWidth", 0), 0)), std::min(r.w, r.h) * 0.4F, r.w * 0.5F);
    const std::vector<std::string> entries = stringArray(w, "EntryList");
    const auto selected = static_cast<std::size_t>(std::max<std::int64_t>(0, w.integer("SelectedEntry", 0)));
    std::string shown = selected < entries.size() ? entries[selected] : std::string("-");
    if (w.type == "A661_COMBO_BOX_EDIT" && !w.text("LabelString").empty()) shown = w.text("LabelString");
    cx.mesh.rect(r.x + r.w - arrowWidth, r.y, arrowWidth, r.h, kTrack);
    cx.mesh.line(r.x + r.w - arrowWidth, r.y, r.x + r.w - arrowWidth, r.y + r.h, lineWidth(cx), kDarkEdge);
    cx.mesh.triangle({r.x + r.w - arrowWidth * 0.75F, r.y + r.h * 0.4F},
                     {r.x + r.w - arrowWidth * 0.25F, r.y + r.h * 0.4F}, {r.x + r.w - arrowWidth * 0.5F, r.y + r.h * 0.7F},
                     kText);
    cx.drawText(shown, textColor(cx, w, kText), r.x + 50.0F, r.y, r.w - arrowWidth - 100.0F, r.h,
                cx.alignOf(w, Align::Left));
    if (hasFocus(cx, w)) focusRing(cx, r);
    if (down && !entries.empty()) {
        const std::int64_t mode = w.integer("OpeningMode", 0x18);
        dropDownList(cx, r, entries, selected, std::max(r.h, 500.0F), mode == 0x16 /* OPEN_UP */);
    }
}

void scrollList(PaintContext& cx, const Widget& w, const Local& r)
{
    fieldFrame(cx, w, r);
    const std::vector<std::string> entries = stringArray(w, "LabelStringArray");
    if (entries.empty()) return;
    const std::int64_t count = std::min<std::int64_t>(w.integer("NumberOfEntries", static_cast<std::int64_t>(entries.size())), static_cast<std::int64_t>(entries.size()));
    const auto first = static_cast<std::size_t>(std::max<std::int64_t>(0, w.integer("FirstVisibleEntry", 0)));
    const auto selected = static_cast<std::size_t>(std::max<std::int64_t>(0, w.integer("SelectedEntry", 0)));
    const std::int64_t scroll = w.integer("VerticalScroll", scrollAbsent);
    const bool hasBar = scroll != scrollAbsent;
    const float barWidth = hasBar ? std::max(r.w * 0.08F, 150.0F) : 0.0F;
    const bool barLeft = scroll == alignLeft;
    const float listX = barLeft ? r.x + barWidth : r.x;
    const float listW = r.w - barWidth;
    // row height: fit the entries, within a comfortable range
    const float fit = count > 0 ? (r.h - 20.0F) / static_cast<float>(count) : 600.0F;
    const float rowHeight = std::clamp(fit, 350.0F, 700.0F);
    const float fontRow = std::min(rowHeight, 600.0F);
    if (hasBar) {
        const float bx = barLeft ? r.x : r.x + r.w - barWidth;
        cx.mesh.rect(bx, r.y, barWidth, r.h, kTrack);
        const auto rows = static_cast<float>(std::max<std::size_t>(entries.size(), 1));
        const float visible = std::clamp(static_cast<float>(count) / rows, 0.1F, 1.0F);
        const float thumbH = std::max(r.h * visible, barWidth);
        const float maxFirst = static_cast<float>(std::max<std::size_t>(entries.size() - static_cast<std::size_t>(std::max<std::int64_t>(count, 0)), 0));
        const float ty = maxFirst > 0 ? static_cast<float>(first) / maxFirst : 0.0F;
        cx.mesh.rect(bx, r.y + ty * (r.h - thumbH), barWidth, thumbH, kThumb);
    }
    float y = r.y + 10.0F;
    for (std::size_t i = first; i < entries.size() && i < first + static_cast<std::size_t>(std::max<std::int64_t>(count, 0)); ++i) {
        if (y + rowHeight > r.y + r.h + 1.0F) break;
        if (i == selected) cx.mesh.rect(listX + 10.0F, y, listW - 20.0F, rowHeight, kSelection);
        cx.drawText(entries[i], textColor(cx, w, kText), listX + 50.0F, y, listW - 100.0F, fontRow,
                    cx.alignOf(w, Align::Left));
        y += rowHeight;
    }
    if (hasFocus(cx, w)) focusRing(cx, r);
}

void popUpMenu(PaintContext& cx, const Widget& w, const Local& r)
{
    const std::vector<std::string> entries = stringArray(w, "StringArray");
    const float rowHeight = entries.empty() ? 500.0F : r.h / static_cast<float>(entries.size());
    cx.mesh.rect(r.x, r.y, r.w, r.h, kControlFill);
    cx.mesh.rectOutline(r.x, r.y, r.w, r.h, lineWidth(cx), kLightEdge);
    const auto selected = static_cast<std::size_t>(std::max<std::int64_t>(0, w.integer("SelectedEntry", -1)));
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i == selected) cx.mesh.rect(r.x + 10.0F, r.y + rowHeight * static_cast<float>(i), r.w - 20.0F, rowHeight, kSelection);
        cx.drawText(entries[i], kText, r.x + 50.0F, r.y + rowHeight * static_cast<float>(i), r.w - 100.0F, rowHeight, Align::Left);
    }
}

void label(PaintContext& cx, const Widget& w, const Local& r)
{
    const Color color = cx.colorOf(w, kText);
    const int font = static_cast<int>(w.integer("Font", -1));
    const int rotation = static_cast<int>(w.integer("RotationAngle", 0));
    const Align align = cx.alignOf(w, Align::Left);
    if (w.type == "A661_LABEL_COMPLEX") {
        const std::string legendText = w.text("LegendString");
        if (!legendText.empty()) {
            const float lw = r.w * 0.5F;
            cx.drawText(legendText, color, r.x, r.y, lw, r.h, Align::Left, font, rotation);
            cx.drawText(w.text("LabelString"), color, r.x + lw, r.y, r.w - lw, r.h, align, font, rotation);
        } else {
            cx.drawText(w.text("LabelString"), color, r.x, r.y, r.w, r.h, align, font, rotation);
        }
        return;
    }
    cx.drawText(w.text("LabelString"), color, r.x, r.y, r.w, r.h, align, font, rotation);
}

void numericReadout(PaintContext& cx, const Widget& w, const Local& r)
{
    const Color color = cx.colorOf(w, kText);
    const int font = static_cast<int>(w.integer("Font", -1));
    const std::string text = formatNumeric(w.real("Value", 0.0), w.text("FormatString"));
    const float area = static_cast<float>(std::max<std::int64_t>(w.integer("LegendAreaSizeX", 0), 0));
    const std::string legendText = w.text("LegendString");
    float valueX = r.x;
    float valueW = r.w;
    if (!legendText.empty() && area > 0.0F) {
        const bool right = w.integer("LegendPosition", alignLeft) == alignRight;
        if (right) {
            valueW = r.w - area;
            cx.drawText(legendText, color, r.x + valueW, r.y, area, r.h, Align::Left, font);
        } else {
            valueX = r.x + area;
            valueW = r.w - area;
            cx.drawText(legendText, color, r.x, r.y, area, r.h, Align::Left, font);
        }
    }
    cx.drawText(text, color, valueX, r.y, valueW, r.h, cx.alignOf(w, Align::Right), font,
                static_cast<int>(w.integer("RotationAngle", 0)));
    if (legendText.empty() || area <= 0.0F) legend(cx, w, r);
}

/// Graphic primitives (A661_GP_*): coordinates relative to the parent.
void graphics(PaintContext& cx, const Widget& w, float ox, float oy, const Local& r)
{
    const Color line = cx.colorOf(w, kText);
    const Color fill = cx.fillOf(w, line);
    const bool filled = w.boolean("Filled", false);
    const float halo = w.integer("Halo", 0) == 1 ? kLineWidth * 2.5F : 0.0F;
    const std::string_view t = w.type;
    const auto x = [&](const char* n) { return ox + fl(w.integer(n, 0)); };
    const auto y = [&](const char* n) { return oy + fl(w.integer(n, 0)); };
    const float lw = lineWidth(cx);
    if (t == "A661_GP_LINE") {
        if (halo > 0.0F) cx.mesh.line(x("PosXStart"), y("PosYStart"), x("PosXEnd"), y("PosYEnd"), lw + halo, Color::black);
        cx.mesh.line(x("PosXStart"), y("PosYStart"), x("PosXEnd"), y("PosYEnd"), lw, line);
    } else if (t == "A661_GP_LINE_POLAR") {
        const float rad = static_cast<float>(w.real("RotationAngle", 0.0)) * static_cast<float>(std::numbers::pi) / 180.0F;
        const float l = fl(w.integer("LineLength", 1000));
        const float x1 = x("PosXStart");
        const float y1 = y("PosYStart");
        cx.mesh.line(x1, y1, x1 + l * std::cos(rad), y1 - l * std::sin(rad), lw, line);
    } else if (t == "A661_GP_RECTANGLE") {
        const float rx = x("PosX");
        const float ry = y("PosY");
        const float rw = fl(w.integer("SizeX", 1000));
        const float rh = fl(w.integer("SizeY", 1000));
        if (filled) cx.mesh.rect(rx, ry, rw, rh, fill);
        if (halo > 0.0F) cx.mesh.rectOutline(rx, ry, rw, rh, lw + halo, Color::black);
        cx.mesh.rectOutline(rx, ry, rw, rh, lw, line);
    } else if (t == "A661_GP_TRIANGLE") {
        const PointF a{x("PosX"), y("PosY")};
        const PointF b{x("PosX2"), y("PosY2")};
        const PointF c{x("PosX3"), y("PosY3")};
        if (filled) cx.mesh.triangle(a, b, c, fill);
        const PointF edges[3] = {a, b, c};
        cx.mesh.polyline(edges, true, lw, line);
    } else if (t == "A661_GP_ARC_CIRCLE") {
        const float cxp = x("PosX");
        const float cyp = y("PosY");
        const float radius = fl(w.integer("Radius", 1000));
        const float a0 = static_cast<float>(w.real("StartAngle", 0.0));
        const float a1 = static_cast<float>(w.real("EndAngle", 360.0));
        if (filled) cx.mesh.arc(cxp, cyp, radius, radius, a0, a1, true, true, fill, 48, lw);
        cx.mesh.arc(cxp, cyp, radius, radius, a0, a1, false, false, line, 48, lw);
    } else if (t == "A661_GP_CROWN") {
        const float cxp = x("PosX");
        const float cyp = y("PosY");
        const float inner = fl(w.integer("InnerRadius", 500));
        const float outer = fl(w.integer("OuterRadius", 1000));
        const float a0 = static_cast<float>(w.real("StartAngle", 0.0));
        const float a1 = static_cast<float>(w.real("EndAngle", 360.0));
        if (filled) cx.mesh.arc(cxp, cyp, outer, outer, a0, a1, true, true, fill, 48, lw);
        cx.mesh.arc(cxp, cyp, outer, outer, a0, a1, false, false, line, 48, lw);
        cx.mesh.arc(cxp, cyp, inner, inner, a0, a1, false, false, line, 48, lw);
    } else if (t == "A661_GP_ARC_ELLIPSE") {
        const float rx = x("PosX");
        const float ry = y("PosY");
        const float rw = fl(w.integer("SizeX", 1000));
        const float rh = fl(w.integer("SizeY", 1000));
        const float a0 = static_cast<float>(w.real("StartAngle", 0.0));
        const float a1 = static_cast<float>(w.real("EndAngle", 360.0));
        if (filled) cx.mesh.arc(rx + rw / 2.0F, ry + rh / 2.0F, rw / 2.0F, rh / 2.0F, a0, a1, true, true, fill, 48, lw);
        cx.mesh.arc(rx + rw / 2.0F, ry + rh / 2.0F, rw / 2.0F, rh / 2.0F, a0, a1, false, false, line, 48, lw);
    } else if (t == "A661_GP_POLYLINE") {
        std::vector<PointF> points;
        if (const Prop* v = w.find("Vertices")) {
            if (auto ints = get_if<std::vector<std::int64_t>>(&v->value)) {
                for (std::size_t i = 0; i + 1 < ints->size(); i += 2) points.push_back({ox + fl((*ints)[i]), oy + fl((*ints)[i + 1])});
            } else if (auto doubles = get_if<std::vector<double>>(&v->value)) {
                for (std::size_t i = 0; i + 1 < doubles->size(); i += 2) points.push_back({ox + static_cast<float>((*doubles)[i]), oy + static_cast<float>((*doubles)[i + 1])});
            }
        }
        if (points.size() >= 2) cx.mesh.polyline(points, w.boolean("Closed", false), lw, line);
    }
    (void)r;
}

/// Tabs of a tabbed panel group; returns the height of the tab row.
float tabbedPanelGroup(PaintContext& cx, const Widget& w, const Local& r)
{
    std::vector<const Widget*> tabs;
    for (const auto& child : w.children) {
        if (child.type == "A661_TABBED_PANEL") tabs.push_back(&child);
    }
    if (tabs.empty()) return 0.0F;
    const std::int64_t position = w.integer("TabPosition", 0x10); // ABSENT when not set
    const std::int64_t active = w.integer("ActiveTabbedPanelID", tabs.front()->id);
    const std::size_t activeIndex = static_cast<std::size_t>(std::max<std::ptrdiff_t>(
        std::find_if(tabs.begin(), tabs.end(), [&](const Widget* t) { return static_cast<std::int64_t>(t->id) == active; }) - tabs.begin(), 0));
    const float tabHeight = 520.0F;
    const float tabWidth = r.w / static_cast<float>(tabs.size());
    if (position != 0x10) {
        for (std::size_t i = 0; i < tabs.size(); ++i) {
            const Local tab{r.x + tabWidth * static_cast<float>(i), r.y, tabWidth, tabHeight};
            cx.mesh.rect(tab.x, tab.y, tab.w, tab.h, i == activeIndex ? kControlFillOn : kControlFillPressed);
            bevel(cx, tab, i != activeIndex);
            cx.drawText(tabs[i]->text("LabelString"), kText, tab.x, tab.y, tab.w, tab.h, Align::Center);
        }
    }
    return tabHeight;
}

/// Rotates the geometry painted since `firstVertex` (and the sprites since
/// `firstSprite`) by `degrees` around (cx0, cy0).
void rotateSince(PaintContext& cx, std::size_t firstVertex, std::size_t firstSprite, float degrees, float cx0,
                 float cy0)
{
    const float rad = degrees * static_cast<float>(std::numbers::pi) / 180.0F;
    const float cosA = std::cos(rad);
    const float sinA = std::sin(rad);
    auto& vertices = cx.mesh.vertices();
    for (std::size_t i = firstVertex; i < vertices.size(); ++i) {
        const float dx = vertices[i].x - cx0;
        const float dy = vertices[i].y - cy0;
        vertices[i].x = cx0 + dx * cosA - dy * sinA;
        vertices[i].y = cy0 + dx * sinA + dy * cosA;
    }
    for (std::size_t i = firstSprite; i < cx.sprites.size(); ++i) {
        for (PointF& p : cx.sprites[i].pos) {
            const float dx = p.x - cx0;
            const float dy = p.y - cy0;
            p.x = cx0 + dx * cosA - dy * sinA;
            p.y = cy0 + dx * sinA + dy * cosA;
        }
    }
}

/// Rectangle of a clipping path ("r1000,1000,2000,2000"); nullopt for other shapes.
std::optional<ClipRect> clipRect(const ClipEntry* clip)
{
    if (clip == nullptr) return std::nullopt;
    const std::string_view path = trim(clip->path);
    if (path.size() < 2 || (path[0] != 'r' && path[0] != 'R')) return std::nullopt;
    const std::vector<std::string> parts = splitList(path.substr(1), ',');
    if (parts.size() < 4) return std::nullopt;
    const auto v = [&](std::size_t i) { return static_cast<float>(parseInteger(parts[i]).value_or(0)); };
    return ClipRect{v(0), v(1), v(2), v(3)};
}

/// Map containers and map items: shown as a dark green "chart" rectangle.
bool isMapContainer(std::string_view type)
{
    return type.starts_with("A661_MAPHORZ") || type.starts_with("A661_MAPVERT") || type == "A661_MAP_LEGACY" ||
           type == "A661_MAP_GRID" || type == "A661_MAP_BOUNDARY";
}

} // namespace

const Picture* resolvePicture(const CdsDefinition& def, const Widget& widget)
{
    return def.pictureFor(widget);
}

void paintWidget(const Widget& w, PaintContext& cx, float originX, float originY, bool radioLook)
{
    if (!w.isVisible()) return;
    if (w.type == "A661_TABBED_PANEL") return; // painted by its group
    const Extent extent = effectiveExtent(w);
    Local r{originX + fl(w.posX()), originY + fl(w.posY()), fl(extent.w), fl(extent.h)};
    const bool gp = w.type.starts_with("A661_GP_");
    if (gp) {
        // graphic primitives use their own coordinates (relative to the parent)
        r.x = originX;
        r.y = originY;
    }
    const bool enabled = w.isEnabled();
    const std::string_view type = w.type;
    const bool hasFrame = !gp && w.hasRect();

    if (type == "A661_PANEL" || type == "A661_MENU_BAR" || type == "A661_NO_SERVICE_MONITOR" || type == "A661_WATCHDOG_CONTAINER") {
        panel(cx, w, r, false);
    } else if (type == "A661_POP_UP_PANEL") {
        panel(cx, w, r, true);
    } else if (type == "A661_SCROLL_PANEL") {
        panel(cx, w, r, false);
    } else if (isMapContainer(type)) {
        cx.mesh.rect(r.x, r.y, r.w, r.h, kMapFill);
        cx.mesh.rectOutline(r.x, r.y, r.w, r.h, lineWidth(cx), Color{90, 140, 90, 255});
    } else if (type == "A661_PUSH_BUTTON" || type == "A661_TOGGLE_BUTTON" || type == "A661_MULTI_STATE_BUTTON" ||
               type == "A661_PICTURE_PUSH_BUTTON" || type == "A661_PICTURE_TOGGLE_BUTTON" ||
               type == "A661_POP_UP_MENU_BUTTON") {
        button(cx, w, r);
    } else if (type == "A661_CHECK_BUTTON") {
        checkButton(cx, w, r, radioLook);
    } else if (type == "A661_SLIDER") {
        slider(cx, w, r);
    } else if (type.starts_with("A661_EDIT_BOX_")) {
        editBox(cx, w, r);
    } else if (type == "A661_COMBO_BOX" || type == "A661_COMBO_BOX_EDIT") {
        comboBox(cx, w, r);
    } else if (type == "A661_SCROLL_LIST") {
        scrollList(cx, w, r);
    } else if (type == "A661_POP_UP_MENU") {
        popUpMenu(cx, w, r);
    } else if (type == "A661_LABEL" || type == "A661_LABEL_COMPLEX") {
        label(cx, w, r);
    } else if (type == "A661_NUMERIC_READOUT") {
        numericReadout(cx, w, r);
    } else if (type == "A661_PICTURE" || type == "A661_PICTURE_ANIMATED") {
        if (const Picture* picture = cx.def.pictureFor(w); picture != nullptr) cx.drawPicture(*picture, r.x, r.y, r.w, r.h);
        else cx.mesh.dashedRectOutline(r.x, r.y, r.w, r.h, lineWidth(cx), 120.0F, Color::magenta);
    } else if (type == "A661_SYMBOL" || type == "A661_SYMBOL_ANIMATED") {
        if (const Symbol* symbol = cx.def.symbolFor(w); symbol != nullptr) {
            const int rotation = static_cast<int>(w.real("RotationAngle", 0.0));
            if (rotation != 0) {
                // draw into a scratch context, then rotate the produced geometry
                const std::size_t firstVertex = cx.mesh.vertexCount();
                const std::size_t firstSprite = cx.sprites.size();
                paintSymbol(*symbol, cx, r.x, r.y, r.w, r.h, cx.colorOf(w, kText));
                rotateSince(cx, firstVertex, firstSprite, static_cast<float>(rotation), r.x + r.w / 2.0F, r.y + r.h / 2.0F);
            } else {
                paintSymbol(*symbol, cx, r.x, r.y, r.w, r.h, cx.colorOf(w, kText));
            }
        } else {
            cx.mesh.dashedRectOutline(r.x, r.y, r.w, r.h, lineWidth(cx), 120.0F, Color::magenta);
        }
    } else if (gp) {
        graphics(cx, w, originX, originY, r);
    } else if (type == "A661_TABBED_PANEL_GROUP") {
        cx.mesh.rect(r.x, r.y, r.w, r.h, kPanelFill);
        cx.mesh.rectOutline(r.x, r.y, r.w, r.h, 6.0F, kPanelEdge);
    } else if (!cx.def.widgets().exists(type)) {
        // unknown type: dashed placeholder so the designer notices it
        cx.mesh.dashedRectOutline(r.x, r.y, r.w, r.h, lineWidth(cx), 120.0F, Color::magenta);
    }
    // the other widgets of the library (active areas, cursors, connectors,
    // buffer formats, data scalings ...) are logical: nothing to draw

    if (!enabled && hasFrame) {
        cx.mesh.rect(r.x, r.y, r.w, r.h, Color{0, 0, 0, 60});
    }
    if (cx.options.showWidgetFrames && hasFrame) {
        cx.mesh.rectOutline(r.x, r.y, r.w, r.h, 6.0F, Color{80, 160, 255, 160});
    }
    if (cx.options.highlightWidget == w.id) {
        cx.mesh.rectOutline(r.x, r.y, r.w, r.h, 40.0F, cx.options.highlightColor);
    }

    // children (positioned relative to this widget, clipped to it)
    if (w.children.empty()) return;
    float childX = r.x;
    float childY = r.y;
    bool clip = hasFrame;
    const Widget* only = nullptr;
    if (type == "A661_TABBED_PANEL_GROUP") {
        const float tabHeight = tabbedPanelGroup(cx, w, r);
        childY += tabHeight;
        const std::int64_t active = w.integer("ActiveTabbedPanelID", -1);
        for (const auto& child : w.children) {
            if (child.type == "A661_TABBED_PANEL" && (static_cast<std::int64_t>(child.id) == active || only == nullptr)) {
                only = &child;
                if (static_cast<std::int64_t>(child.id) == active) break;
            }
        }
    } else if (type == "A661_MUTUALLY_EXCLUSIVE_CONTAINER") {
        const std::int64_t visibleChild = w.integer("VisibleChild", -1);
        for (const auto& child : w.children) {
            if (static_cast<std::int64_t>(child.id) == visibleChild) only = &child;
        }
        clip = false;
    } else if (type == "A661_TRANSLATION_CONTAINER") {
        childX += fl(w.integer("TranslationX", 0));
        childY += fl(w.integer("TranslationY", 0));
        clip = false;
    } else if (type == "A661_ROTATION_CONTAINER") {
        clip = false;
    } else if (type == "A661_MASK_CONTAINER") {
        if (w.boolean("MaskEnabled", true)) {
            const ClipEntry* entry = cx.def.graphics.clip(static_cast<int>(w.integer("MaskReference", -1)));
            if (auto rect = clipRect(entry); rect.has_value()) {
                cx.pushClip(ClipRect{r.x + rect->x, r.y + rect->y, rect->w, rect->h});
            } else {
                cx.pushClip(ClipRect{r.x, r.y, r.w, r.h});
            }
        } else {
            clip = false;
        }
    } else if (type == "A661_SCROLL_PANEL") {
        childX -= fl(w.integer("FrameX", 0) - w.integer("HomeX", 0));
        childY -= fl(w.integer("FrameY", 0) - w.integer("HomeY", 0));
    } else if (type == "A661_BLINKING_CONTAINER") {
        // blinking schemes alternate visible/invisible; the static look shows the content
        clip = false;
    }

    const std::size_t firstVertex = cx.mesh.vertexCount();
    const std::size_t firstSprite = cx.sprites.size();
    if (clip || type == "A661_MASK_CONTAINER") {
        cx.pushClip(ClipRect{r.x, r.y, r.w, r.h});
    }
    for (const auto& child : w.children) {
        if (only != nullptr && &child != only) continue;
        paintWidget(child, cx, childX, childY, radioLook || type == "A661_RADIO_BOX");
    }
    if (clip || type == "A661_MASK_CONTAINER") cx.popClip();
    if (type == "A661_ROTATION_CONTAINER") {
        rotateSince(cx, firstVertex, firstSprite, static_cast<float>(w.real("RotationAngle", 0.0)), r.x + fl(w.integer("CenterX", 0)),
                    r.y + fl(w.integer("CenterY", 0)));
    }
}

} // namespace arinc661::render
