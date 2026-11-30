#include "painter.h"

#include <algorithm>
#include <cmath>

#include "arinc661/core/logging.h"
#include "arinc661/core/runtime.h"
#include "arinc661/core/widget_library.h"

namespace arinc661::render {

namespace {

const Color kPanelFill{40, 40, 48, 255};
const Color kControlFill{72, 72, 82, 255};
const Color kControlFillPressed{38, 38, 46, 255};
const Color kControlFillOn{96, 112, 96, 255};
const Color kLightEdge{168, 168, 176, 255};
const Color kDarkEdge{22, 22, 26, 255};
const Color kTrack{28, 28, 34, 255};
const Color kThumb{196, 196, 200, 255};
const Color kFocus{255, 220, 80, 255};

constexpr float kLineWidth = 20.0F;      // layer units (1/10000 of a layer)
constexpr float kBorderWidth = 25.0F;

float fl(std::int64_t v)
{
    return static_cast<float>(v);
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

bool isOn(const Widget& w)
{
    return w.boolean("A661_STATE", false);
}

bool pressed(const PaintContext& cx, const Widget& w)
{
    return cx.options.pressedHighlight && cx.runtime != nullptr && cx.runtime->isPressed(cx.layer, w.id);
}

/// Raised / sunken 3D border.
void bevel(PaintContext& cx, const Local& r, bool sunken, const Color& light, const Color& dark)
{
    const float t = std::min(kBorderWidth, std::min(r.w, r.h) / 4.0F);
    const Color top = sunken ? dark : light;
    const Color bottom = sunken ? light : dark;
    cx.mesh.rect(r.x, r.y, r.w, t, top);
    cx.mesh.rect(r.x, r.y, t, r.h, top);
    cx.mesh.rect(r.x, r.y + r.h - t, r.w, t, bottom);
    cx.mesh.rect(r.x + r.w - t, r.y, t, r.h, bottom);
}

void panel(PaintContext& cx, const Widget& w, const Local& r)
{
    const bool transparent = w.boolean("Transparent", false);
    if (w.boolean("Filled", true) && !transparent) {
        cx.mesh.rect(r.x, r.y, r.w, r.h, w.color("FillColor", kPanelFill));
    }
    const std::int64_t borderType = w.integer("BorderType", 1);
    if (borderType != 0 && r.w > 0 && r.h > 0) {
        const Color borderColor = w.color("BorderColor", Color::grey);
        const float t = std::min(kBorderWidth, std::min(r.w, r.h) / 4.0F);
        if (borderType == 2) {
            cx.mesh.roundedRectOutline(r.x, r.y, r.w, r.h, std::min(r.w, r.h) / 8.0F, t, borderColor);
        } else {
            cx.mesh.rectOutline(r.x, r.y, r.w, r.h, t, borderColor);
        }
    }
    if (w.type == "A661_PANEL_GENERIC") {
        const std::string title = w.text("Title");
        if (!title.empty()) {
            cx.drawText(title, w.color("BorderColor", Color::white), r.x + 60.0F, r.y + 40.0F, r.w - 120.0F, 500.0F, 0);
        }
    }
}

void button(PaintContext& cx, const Widget& w, const Local& r)
{
    const bool down = pressed(cx, w);
    const bool on = (w.type == "A661_TOGGLE_BUTTON") && isOn(w);
    cx.mesh.rect(r.x, r.y, r.w, r.h, on ? kControlFillOn : (down ? kControlFillPressed : kControlFill));
    bevel(cx, r, down, kLightEdge, kDarkEdge);
    if (on) {
        cx.mesh.rectOutline(r.x + kBorderWidth, r.y + kBorderWidth, r.w - 2 * kBorderWidth,
                            r.h - 2 * kBorderWidth, 15.0F, kFocus);
    }
    const int alignment = static_cast<int>(w.integer("Alignment", 1));
    cx.drawText(w.text("A661_STRING"), w.color("Color", Color::white), r.x + 60.0F, r.y, r.w - 120.0F, r.h, alignment);
}

void checkBox(PaintContext& cx, const Widget& w, const Local& r)
{
    const bool down = pressed(cx, w);
    const float side = std::min(r.h, r.w) * 0.8F;
    const float bx = r.x;
    const float by = r.y + (r.h - side) / 2.0F;
    cx.mesh.rect(bx, by, side, side, down ? kControlFillPressed : kControlFill);
    cx.mesh.rectOutline(bx, by, side, side, kLineWidth, kLightEdge);
    if (isOn(w)) {
        const float m = side * 0.25F;
        cx.mesh.line(bx + m, by + side * 0.5F, bx + side * 0.45F, by + side - m, side * 0.12F, Color::white);
        cx.mesh.line(bx + side * 0.45F, by + side - m, bx + side - m, by + m, side * 0.12F, Color::white);
    }
    cx.drawText(w.text("A661_STRING"), w.color("Color", Color::white), r.x + side + 60.0F, r.y, r.w - side - 60.0F,
                r.h, 0);
}

void radioButton(PaintContext& cx, const Widget& w, const Local& r)
{
    const float side = std::min(r.h, r.w) * 0.8F;
    const float cxp = r.x + side / 2.0F;
    const float cyp = r.y + r.h / 2.0F;
    cx.mesh.ellipse(cxp, cyp, side / 2.0F, side / 2.0F, kControlFill);
    cx.mesh.ellipseOutline(cxp, cyp, side / 2.0F, side / 2.0F, kLineWidth, kLightEdge);
    if (isOn(w)) {
        cx.mesh.ellipse(cxp, cyp, side * 0.22F, side * 0.22F, w.color("Color", Color::white));
    }
    cx.drawText(w.text("A661_STRING"), w.color("Color", Color::white), r.x + side + 60.0F, r.y, r.w - side - 60.0F,
                r.h, 0);
}

void editBox(PaintContext& cx, const Widget& w, const Local& r)
{
    cx.mesh.rect(r.x, r.y, r.w, r.h, kTrack);
    cx.mesh.rectOutline(r.x, r.y, r.w, r.h, kLineWidth, kLightEdge);
    if (pressed(cx, w)) {
        cx.mesh.rectOutline(r.x, r.y, r.w, r.h, 8.0F, kFocus);
    }
    const int alignment = w.type == "A661_EDIT_BOX_NUMERIC" ? static_cast<int>(w.integer("Alignment", 2))
                                                             : static_cast<int>(w.integer("Alignment", 0));
    cx.drawText(w.text("A661_VALUE"), w.color("Color", Color::white), r.x + 50.0F, r.y, r.w - 100.0F, r.h, alignment);
    const std::string legend = w.text("Legend");
    if (!legend.empty()) {
        // legend to the left of the edit box, same height
        cx.drawText(legend, w.color("Color", Color::grey), r.x - 3000.0F, r.y, 2900.0F, r.h, 2);
    }
}

void slider(PaintContext& cx, const Widget& w, const Local& r)
{
    const bool vertical = w.integer("A661_ORIENTATION", 0) == 1;
    const double min = static_cast<double>(w.integer("A661_MIN_VALUE", 0));
    const double max = static_cast<double>(w.integer("A661_MAX_VALUE", 10000));
    const double value = static_cast<double>(w.integer("A661_VALUE", 0));
    const double ratio = max > min ? std::clamp((value - min) / (max - min), 0.0, 1.0) : 0.0;
    const float thumb = vertical ? r.w : r.h;
    if (vertical) {
        cx.mesh.rect(r.x + r.w * 0.25F, r.y, r.w * 0.5F, r.h, kTrack);
        const float ty = r.y + static_cast<float>(1.0 - ratio) * (r.h - thumb);
        cx.mesh.rect(r.x, ty, r.w, thumb, kThumb);
        bevel(cx, Local{r.x, ty, r.w, thumb}, false, Color::white, kDarkEdge);
    } else {
        cx.mesh.rect(r.x, r.y + r.h * 0.25F, r.w, r.h * 0.5F, kTrack);
        const float tx = r.x + static_cast<float>(ratio) * (r.w - thumb);
        cx.mesh.rect(tx, r.y, thumb, r.h, kThumb);
        bevel(cx, Local{tx, r.y, thumb, r.h}, false, Color::white, kDarkEdge);
    }
    const std::string legend = w.text("A661_VALUE");
    if (!legend.empty() && w.type == "A661_SLIDER") {
        cx.drawText(legend, w.color("Color", Color::grey), r.x, r.y - 450.0F, r.w, 400.0F, 1);
    }
}

void comboBox(PaintContext& cx, const Widget& w, const Local& r)
{
    cx.mesh.rect(r.x, r.y, r.w, r.h, kControlFill);
    bevel(cx, r, pressed(cx, w), kLightEdge, kDarkEdge);
    const float arrowWidth = std::min(r.h, r.w * 0.25F);
    const std::vector<std::string> entries = splitList(w.text("Entries"));
    const auto selected = static_cast<std::size_t>(std::max<std::int64_t>(0, w.integer("SelectedEntry", 0)));
    const std::string shown = selected < entries.size() ? entries[selected] : std::string("-");
    cx.mesh.rect(r.x + r.w - arrowWidth, r.y, arrowWidth, r.h, kTrack);
    cx.mesh.triangle({r.x + r.w - arrowWidth * 0.75F, r.y + r.h * 0.4F},
                     {r.x + r.w - arrowWidth * 0.25F, r.y + r.h * 0.4F}, {r.x + r.w - arrowWidth * 0.5F, r.y + r.h * 0.7F},
                     Color::white);
    cx.drawText(shown, w.color("Color", Color::white), r.x + 50.0F, r.y, r.w - arrowWidth - 100.0F, r.h,
                static_cast<int>(w.integer("Alignment", 0)));
    if (pressed(cx, w)) {
        // drop-down list with the entries
        const float rowHeight = 520.0F;
        const float listHeight = rowHeight * static_cast<float>(entries.size()) + 40.0F;
        const float lx = r.x;
        const float ly = r.y + r.h + 20.0F;
        cx.mesh.rect(lx, ly, r.w, listHeight, kControlFillPressed);
        cx.mesh.rectOutline(lx, ly, r.w, listHeight, kLineWidth, kLightEdge);
        for (std::size_t i = 0; i < entries.size(); ++i) {
            if (i == selected) {
                cx.mesh.rect(lx + 10.0F, ly + 20.0F + rowHeight * static_cast<float>(i), r.w - 20.0F, rowHeight,
                             Color{60, 80, 120, 255});
            }
            cx.drawText(entries[i], Color::white, lx + 50.0F, ly + 20.0F + rowHeight * static_cast<float>(i),
                        r.w - 100.0F, rowHeight, 0);
        }
    }
}

void graphics(PaintContext& cx, const Widget& w, [[maybe_unused]] const Local& r)
{
    const Color line = w.color("Color", Color::white);
    const Color fill = w.color("FillColor", Color::grey);
    const bool filled = w.boolean("Filled", false);
    if (w.type == "A661_GP_LINE") {
        cx.mesh.line(fl(w.integer("StartX", 0)), fl(w.integer("StartY", 0)), fl(w.integer("EndX", 1000)),
                     fl(w.integer("EndY", 1000)), kLineWidth, line);
    } else if (w.type == "A661_GP_RECTANGLE") {
        const float x0 = fl(std::min(w.integer("StartX", 0), w.integer("EndX", 0)));
        const float y0 = fl(std::min(w.integer("StartY", 0), w.integer("EndY", 0)));
        const float ww = fl(std::abs(w.integer("EndX", 0) - w.integer("StartX", 0)));
        const float hh = fl(std::abs(w.integer("EndY", 0) - w.integer("StartY", 0)));
        if (filled) cx.mesh.rect(x0, y0, ww, hh, fill);
        cx.mesh.rectOutline(x0, y0, ww, hh, kLineWidth, line);
    } else if (w.type == "A661_GP_TRIANGLE") {
        const PointF a{fl(w.integer("Vertex1X", 0)), fl(w.integer("Vertex1Y", 1000))};
        const PointF b{fl(w.integer("Vertex2X", 500)), fl(w.integer("Vertex2Y", 0))};
        const PointF c{fl(w.integer("Vertex3X", 1000)), fl(w.integer("Vertex3Y", 1000))};
        if (filled) cx.mesh.triangle(a, b, c, fill);
        const PointF edges[3] = {a, b, c};
        cx.mesh.polyline(edges, true, kLineWidth, line);
    } else if (w.type == "A661_GP_POLYGON") {
        std::vector<PointF> pts;
        for (const auto& token : splitList(w.text("Vertices"), ' ')) {
            const std::vector<std::string> xy = splitList(token, ',');
            if (xy.size() >= 2) {
                pts.push_back({fl(parseInteger(xy[0]).value_or(0)), fl(parseInteger(xy[1]).value_or(0))});
            }
        }
        if (pts.size() >= 3) {
            if (filled) cx.mesh.polygon(pts, fill);
            cx.mesh.polyline(pts, w.boolean("Closed", true), kLineWidth, line);
        }
    } else if (w.type == "A661_GP_CIRCLE") {
        const float x0 = fl(std::min(w.integer("StartX", 0), w.integer("EndX", 1000)));
        const float y0 = fl(std::min(w.integer("StartY", 0), w.integer("EndY", 1000)));
        const float ww = fl(std::abs(w.integer("EndX", 1000) - w.integer("StartX", 0)));
        const float hh = fl(std::abs(w.integer("EndY", 1000) - w.integer("StartY", 0)));
        if (filled) cx.mesh.ellipse(x0 + ww / 2, y0 + hh / 2, ww / 2, hh / 2, fill);
        cx.mesh.ellipseOutline(x0 + ww / 2, y0 + hh / 2, ww / 2, hh / 2, kLineWidth, line);
    } else if (w.type == "A661_GP_ARC_CIRCLE" || w.type == "A661_GP_ARC") {
        const float x0 = fl(std::min(w.integer("StartX", 0), w.integer("EndX", 1000)));
        const float y0 = fl(std::min(w.integer("StartY", 0), w.integer("EndY", 1000)));
        const float ww = fl(std::abs(w.integer("EndX", 1000) - w.integer("StartX", 0)));
        const float hh = fl(std::abs(w.integer("EndY", 1000) - w.integer("StartY", 0)));
        const float start = fl(w.integer("StartAngle", 0));
        const float end = fl(w.integer("EndAngle", 90));
        const bool closed = w.boolean("ClosedArc", false);
        if (filled) {
            if (closed) {
                cx.mesh.arc(x0 + ww / 2, y0 + hh / 2, ww / 2, hh / 2, start, end, true, true, fill);
            } else {
                cx.mesh.arc(x0 + ww / 2, y0 + hh / 2, ww / 2, hh / 2, start, end, false, true, fill);
            }
        }
        cx.mesh.arc(x0 + ww / 2, y0 + hh / 2, ww / 2, hh / 2, start, end, closed, false, line);
    }
}

void tabbedPanel(PaintContext& cx, const Widget& w, const Local& r)
{
    panel(cx, w, r);
    const std::vector<std::string> titles = splitList(w.text("Titles"));
    if (titles.empty()) return;
    const auto count = static_cast<float>(std::max<std::size_t>(1, titles.size()));
    const auto selected = static_cast<std::size_t>(std::max<std::int64_t>(0, w.integer("SelectedTab", 0)));
    const float tabHeight = 520.0F;
    const float tabWidth = r.w / count;
    for (std::size_t i = 0; i < titles.size(); ++i) {
        const Local tab{r.x + tabWidth * static_cast<float>(i), r.y, tabWidth, tabHeight};
        cx.mesh.rect(tab.x, tab.y, tab.w, tab.h, i == selected ? kControlFillOn : kControlFillPressed);
        bevel(cx, tab, i != selected, kLightEdge, kDarkEdge);
        cx.drawText(titles[i], w.color("BorderColor", Color::white), tab.x, tab.y, tab.w, tab.h, 1);
    }
}

} // namespace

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
    if (textCount_ > 256) clearText(gl);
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
// PaintContext helpers
// ---------------------------------------------------------------------------

TextStyle textStyleFor(const CdsDefinition& def, int fontIndex)
{
    TextStyle style;
    if (const FontDef* f = def.font(fontIndex); f != nullptr) {
        style.family = f->family;
        style.pointSize = f->size > 0 ? f->size : 12;
        style.bold = f->bold;
        style.italic = f->italic;
    }
    return style;
}

const Picture* resolvePicture(const CdsDefinition& def, const Widget& widget)
{
    const std::string name = widget.text("PictureName");
    if (!name.empty()) {
        if (const Picture* p = def.findPicture(name); p != nullptr) return p;
    }
    const int index = static_cast<int>(widget.integer("PictureIndex", -1));
    return index >= 0 ? def.findPicture(index) : nullptr;
}

void PaintContext::drawText(const std::string& str, const Color& color, float x, float y, float w, float h,
                            int alignment, int fontIndex, int rotation)
{
    if (str.empty() || w <= 0 || h <= 0) return;
    // Rasterize at the on-screen size: crisp at any zoom level.
    const float pixelHeight = std::clamp(h / unitsPerPixel * 0.72F, 8.0F, 160.0F);
    TextStyle style = textStyleFor(def, fontIndex);
    style.pointSize = static_cast<int>(std::lround(pixelHeight * 72.0F / 96.0F));
    if (style.pointSize < 6) style.pointSize = 6;
    std::string key = "t:" + std::to_string(style.pointSize) + ":" + style.family + (style.bold ? "b" : "")
                      + (style.italic ? "i" : "") + ":" + color.toHex() + ":" + str;
    const Bitmap bitmap = this->text.rasterize(str, style, color);
    if (bitmap.empty()) return;
    const TextureCache::Entry entry = textures.text(*gl, key, bitmap);
    if (entry.id == 0) return;
    const float bw = static_cast<float>(bitmap.width) * unitsPerPixel;
    const float bh = static_cast<float>(bitmap.height) * unitsPerPixel;
    float px = x;
    if (alignment == 1) px = x + (w - bw) / 2.0F;
    if (alignment == 2) px = x + (w - bw);
    const float py = y + (h - bh) / 2.0F;
    Sprite s;
    s.texture = entry.id;
    s.tint = Color::white;
    const PointF corners[4] = {{px, py}, {px + bw, py}, {px + bw, py + bh}, {px, py + bh}};
    const PointF uvs[4] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    // TextRotation: quarter turns around the centre of the label box.
    const float cxp = x + w / 2.0F;
    const float cyp = y + h / 2.0F;
    const int steps = ((rotation % 4) + 4) % 4;
    for (int i = 0; i < 4; ++i) {
        float dx = corners[i].x - cxp;
        float dy = corners[i].y - cyp;
        for (int k = 0; k < steps; ++k) {
            const float nx = -dy;
            dy = dx;
            dx = nx;
        }
        s.pos[i] = {cxp + dx, cyp + dy};
        s.uv[i] = uvs[i];
    }
    sprites.push_back(s);
}

void PaintContext::drawPicture(const Picture& picture, float x, float y, float w, float h)
{
    if (picture.path.empty() || w <= 0 || h <= 0) return;
    const TextureCache::Entry entry = textures.image(*gl, picture.path, images);
    if (entry.id == 0 || entry.width <= 0 || entry.height <= 0) return;
    // keep the aspect ratio, centre inside the rectangle
    const float aspect = static_cast<float>(entry.width) / static_cast<float>(entry.height);
    float bw = w;
    float bh = w / aspect;
    if (bh > h) {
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
// widget painting
// ---------------------------------------------------------------------------

void paintSymbol(const Symbol& symbol, PaintContext& cx, float x, float y, float w, float h, const Color& color)
{
    // symbol coordinates are 0..1000 in both directions
    const float sx = w / 1000.0F;
    const float sy = h / 1000.0F;
    const auto px = [&](const Prop* p, float fallback) { return p != nullptr ? fl(parseInteger(p->raw).value_or(0)) * sx + x : fallback; };
    const auto py = [&](const Prop* p, float fallback) { return p != nullptr ? fl(parseInteger(p->raw).value_or(0)) * sy + y : fallback; };
    for (const auto& cmd : symbol.commands) {
        const Prop* c = cmd.find("Color");
        const Color col = c != nullptr ? Color::parse(c->raw).value_or(color) : color;
        const Prop* fc = cmd.find("FillColor");
        const Color fill = fc != nullptr ? Color::parse(fc->raw).value_or(col) : col;
        if (cmd.type == "line") {
            cx.mesh.line(px(cmd.find("StartX"), x), py(cmd.find("StartY"), y), px(cmd.find("EndX"), x + w),
                         py(cmd.find("EndY"), y + h), kLineWidth, col);
        } else if (cmd.type == "rectangle") {
            const float x0 = px(cmd.find("StartX"), x);
            const float y0 = py(cmd.find("StartY"), y);
            const float x1 = px(cmd.find("EndX"), x + w);
            const float y1 = py(cmd.find("EndY"), y + h);
            if (cmd.find("Filled") != nullptr) cx.mesh.rect(x0, y0, x1 - x0, y1 - y0, fill);
            cx.mesh.rectOutline(x0, y0, x1 - x0, y1 - y0, kLineWidth, col);
        } else if (cmd.type == "circle") {
            const float x0 = px(cmd.find("StartX"), x);
            const float y0 = py(cmd.find("StartY"), y);
            const float x1 = px(cmd.find("EndX"), x + w);
            const float y1 = py(cmd.find("EndY"), y + h);
            if (cmd.find("Filled") != nullptr) cx.mesh.ellipse((x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2, fill);
            cx.mesh.ellipseOutline((x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2, kLineWidth, col);
        } else if (cmd.type == "triangle") {
            const PointF a{px(cmd.find("Vertex1X"), x), py(cmd.find("Vertex1Y"), y + h)};
            const PointF b{px(cmd.find("Vertex2X"), x + w / 2), py(cmd.find("Vertex2Y"), y)};
            const PointF c2{px(cmd.find("Vertex3X"), x + w), py(cmd.find("Vertex3Y"), y + h)};
            if (cmd.find("Filled") != nullptr) cx.mesh.triangle(a, b, c2, fill);
            const PointF edges[3] = {a, b, c2};
            cx.mesh.polyline(edges, true, kLineWidth, col);
        } else if (cmd.type == "polygon") {
            std::vector<PointF> pts;
            for (const auto& token : splitList(cmd.find("Vertices") != nullptr ? cmd.find("Vertices")->raw : "", ' ')) {
                const std::vector<std::string> xy = splitList(token, ',');
                if (xy.size() >= 2) pts.push_back({fl(parseInteger(xy[0]).value_or(0)) * sx + x, fl(parseInteger(xy[1]).value_or(0)) * sy + y});
            }
            if (pts.size() >= 3) {
                if (cmd.find("Filled") != nullptr) cx.mesh.polygon(pts, fill);
                cx.mesh.polyline(pts, true, kLineWidth, col);
            }
        } else if (cmd.type == "text") {
            const std::string t = cmd.find("Text") != nullptr ? cmd.find("Text")->raw : cmd.find("A661_STRING") != nullptr ? cmd.find("A661_STRING")->raw : "";
            cx.drawText(t, col, px(cmd.find("StartX"), x), py(cmd.find("StartY"), y), std::max(w, 1000.0F * sx), 400.0F * sy, 0);
        } else if (cmd.type == "arc" || cmd.type == "arccircle") {
            const float x0 = px(cmd.find("StartX"), x);
            const float y0 = py(cmd.find("StartY"), y);
            const float x1 = px(cmd.find("EndX"), x + w);
            const float y1 = py(cmd.find("EndY"), y + h);
            const float a0 = cmd.find("StartAngle") != nullptr ? fl(parseInteger(cmd.find("StartAngle")->raw).value_or(0)) : 0.0F;
            const float a1 = cmd.find("EndAngle") != nullptr ? fl(parseInteger(cmd.find("EndAngle")->raw).value_or(90)) : 90.0F;
            if (cmd.find("Filled") != nullptr) cx.mesh.arc((x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2, a0, a1, false, true, fill);
            cx.mesh.arc((x0 + x1) / 2, (y0 + y1) / 2, (x1 - x0) / 2, (y1 - y0) / 2, a0, a1, false, false, col);
        } else if (cmd.type == "picture") {
            const std::string name = cmd.find("PictureName") != nullptr ? cmd.find("PictureName")->raw : "";
            if (const Picture* p = cx.def.findPicture(name); p != nullptr) {
                cx.drawPicture(*p, x, y, w, h);
            }
        }
    }
}

void paintWidget(const Widget& w, PaintContext& cx, float originX, float originY)
{
    if (!w.isVisible()) return;
    const Local r = localRect(w, originX, originY);
    const bool enabled = w.isEnabled();
    const std::string_view type = w.type;

    if (type == "A661_PANEL_BASIC" || type == "A661_BASIC_CONTAINER" || type == "A661_RADIO_BOX"
        || type == "A661_MAPHORZ_CONTAINER" || type == "A661_MAPVERT_CONTAINER" || type == "A661_PANEL_GENERIC") {
        panel(cx, w, r);
    } else if (type == "A661_TABULATED_PANEL_GROUP") {
        tabbedPanel(cx, w, r);
    } else if (type == "A661_LABEL") {
        cx.drawText(w.text("A661_STRING"), w.color("Color", Color::white), r.x, r.y, r.w, r.h,
                    static_cast<int>(w.integer("Alignment", 0)), static_cast<int>(w.integer("Font", 0)),
                    static_cast<int>(w.integer("TextRotation", 0)));
    } else if (type == "A661_PUSH_BUTTON") {
        button(cx, w, r);
    } else if (type == "A661_TOGGLE_BUTTON") {
        button(cx, w, r);
    } else if (type == "A661_CHECK_BOX") {
        checkBox(cx, w, r);
    } else if (type == "A661_RADIO_BUTTON") {
        radioButton(cx, w, r);
    } else if (type == "A661_EDIT_BOX_NUMERIC" || type == "A661_EDIT_BOX_STRING") {
        editBox(cx, w, r);
    } else if (type == "A661_SLIDER" || type == "A661_SCROLL_BAR") {
        slider(cx, w, r);
    } else if (type == "A661_COMBO_BOX") {
        comboBox(cx, w, r);
    } else if (type == "A661_MUTABLE_SYMBOL") {
        if (const Symbol* symbol = cx.def.findSymbol(w.text("VisibleSymbol")); symbol != nullptr) {
            paintSymbol(*symbol, cx, r.x, r.y, r.w, r.h, w.color("Color", Color::white));
        }
    } else if (type == "A661_PICTURE") {
        if (const Picture* picture = resolvePicture(cx.def, w); picture != nullptr) {
            cx.drawPicture(*picture, r.x, r.y, r.w, r.h);
        }
    } else if (type.starts_with("A661_GP_")) {
        graphics(cx, w, r);
    } else {
        // unknown type: dashed placeholder so the designer notices it
        cx.mesh.dashedRectOutline(r.x, r.y, r.w, r.h, kLineWidth, 120.0F, Color::magenta);
    }

    if (!enabled) {
        cx.mesh.rect(r.x, r.y, r.w, r.h, Color{0, 0, 0, 110});
    }
    if (cx.options.showWidgetFrames) {
        cx.mesh.rectOutline(r.x, r.y, r.w, r.h, 6.0F, Color{80, 160, 255, 160});
    }
    if (cx.options.highlightWidget == w.id) {
        cx.mesh.rectOutline(r.x, r.y, r.w, r.h, 40.0F, cx.options.highlightColor);
    }

    // children (positioned relative to this widget, clipped to it)
    if (!w.children.empty()) {
        cx.pushClip(ClipRect{r.x, r.y, r.w, r.h});
        for (const auto& child : w.children) {
            paintWidget(child, cx, r.x, r.y);
        }
        cx.popClip();
    }
}

} // namespace arinc661::render
