#include "arinc661/wx/rasterizer.h"

#include <wx/dcscreen.h>
#include <wx/dcmemory.h>
#include <wx/graphics.h>
#include <wx/image.h>
#include <wx/settings.h>

namespace arinc661::wxui {

namespace {

/// Font for a text style: pixel height from pointSize (96 dpi convention,
/// the renderer converts its pixel request the same way), monospaced family
/// unless a family is configured.
wxFont fontFor(const render::TextStyle& style)
{
    wxFont font;
    if (style.pointSize > 0) {
        font = wxFont(wxFontInfo(wxSize(0, style.pointSize))
                          .FaceName(style.family.empty() ? wxString("monospace") : wxString(style.family))
                          .Bold(style.bold)
                          .Italic(style.italic));
    } else {
        font = wxSystemSettings::GetFont(wxSYS_DEFAULT_GUI_FONT);
    }
    if (!font.IsOk()) {
        font = wxFont(12, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL);
    }
    return font;
}

/// RGBA bitmap of an image with an alpha channel (straight alpha, as the
/// renderer uploads it).
render::Bitmap rgbaOf(const wxImage& img)
{
    render::Bitmap bitmap;
    bitmap.width = img.GetWidth();
    bitmap.height = img.GetHeight();
    bitmap.rgba.resize(static_cast<std::size_t>(bitmap.width) * static_cast<std::size_t>(bitmap.height) * 4);
    const unsigned char* rgb = img.GetData();
    const unsigned char* a = img.GetAlpha();
    for (std::size_t i = 0; i < bitmap.rgba.size() / 4; ++i) {
        bitmap.rgba[i * 4 + 0] = rgb[i * 3 + 0];
        bitmap.rgba[i * 4 + 1] = rgb[i * 3 + 1];
        bitmap.rgba[i * 4 + 2] = rgb[i * 3 + 2];
        bitmap.rgba[i * 4 + 3] = a[i];
    }
    return bitmap;
}

/// A rasterized text keeps transparent margins around its glyphs. Without one
/// transparent pixel the platform gave the bitmap no alpha channel: a plain
/// memory DC on Windows drops it, and the background would come out opaque.
bool hasTransparency(const wxImage& img)
{
    const unsigned char* a = img.GetAlpha();
    const std::size_t count = static_cast<std::size_t>(img.GetWidth()) * static_cast<std::size_t>(img.GetHeight());
    for (std::size_t i = 0; i < count; ++i) {
        if (a[i] < 255) {
            return true;
        }
    }
    return false;
}

/// Text for a platform without alpha in a memory DC: black glyphs on white
/// paper. The darkness of a pixel becomes its alpha, the colour is the one
/// asked for.
render::Bitmap textOnPaper(const wxString& text, const wxFont& font, int width, int height, int pad, const Color& color)
{
    wxBitmap bmp(width, height, 24);
    wxMemoryDC dc(bmp);
    dc.SetBackground(*wxWHITE);
    dc.Clear();
    dc.SetTextBackground(*wxWHITE);
    dc.SetTextForeground(*wxBLACK);
    dc.SetFont(font);
    dc.DrawText(text, pad, pad);
    dc.SelectObject(wxNullBitmap);

    wxImage img = bmp.ConvertToImage();
    render::Bitmap bitmap;
    bitmap.width = img.GetWidth();
    bitmap.height = img.GetHeight();
    bitmap.rgba.resize(static_cast<std::size_t>(bitmap.width) * static_cast<std::size_t>(bitmap.height) * 4);
    const unsigned char* rgb = img.GetData();
    for (std::size_t i = 0; i < bitmap.rgba.size() / 4; ++i) {
        const unsigned darkness = 255U - (rgb[i * 3] + rgb[i * 3 + 1] + rgb[i * 3 + 2]) / 3U;
        bitmap.rgba[i * 4 + 0] = color.r;
        bitmap.rgba[i * 4 + 1] = color.g;
        bitmap.rgba[i * 4 + 2] = color.b;
        bitmap.rgba[i * 4 + 3] = static_cast<std::uint8_t>(darkness * color.a / 255U);
    }
    return bitmap;
}

} // namespace

render::Bitmap TextRasterizerWx::rasterize(std::string_view text, const render::TextStyle& style, const Color& color)
{
    const wxString s = wxString::FromUTF8(text.data(), text.size());
    const wxFont font = fontFor(style);

    // measure on a 1x1 memory bitmap (works without a window on every platform)
    wxBitmap probe(1, 1, 32);
    wxMemoryDC probeDc(probe);
    probeDc.SetFont(font);
    int w = 0;
    int h = 0;
    int descent = 0;
    probeDc.GetTextExtent(s, &w, &h, &descent);
    if (w <= 0 || h <= 0) {
        return {};
    }
    const int pad = 2;
    wxImage drawn;
    {
        wxBitmap bmp(w + 2 * pad, h + 2 * pad, 32);
        wxMemoryDC dc(bmp);
        std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
        if (gc) {
            gc->SetCompositionMode(wxCOMPOSITION_SOURCE);
            gc->SetBrush(*wxTRANSPARENT_BRUSH);
            gc->DrawRectangle(0, 0, bmp.GetWidth(), bmp.GetHeight());
            gc->SetCompositionMode(wxCOMPOSITION_OVER);
            gc->SetFont(font, wxColour(color.r, color.g, color.b, color.a));
            gc->DrawText(s, pad, pad);
            gc.reset();
            dc.SelectObject(wxNullBitmap);
            drawn = bmp.ConvertToImage();
        }
    }
    if (drawn.IsOk() && drawn.HasAlpha() && hasTransparency(drawn)) {
        return rgbaOf(drawn);
    }
    return textOnPaper(s, font, w + 2 * pad, h + 2 * pad, pad, color);
}

render::Bitmap ImageLoaderWx::load(const std::filesystem::path& file)
{
    wxImage img;
    if (!img.LoadFile(wxString::FromUTF8(file.string()), wxBITMAP_TYPE_ANY) || !img.IsOk()) {
        return {};
    }
    if (!img.HasAlpha()) {
        img.InitAlpha();
    }
    return rgbaOf(img);
}

} // namespace arinc661::wxui
