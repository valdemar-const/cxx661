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

} // namespace

render::Bitmap TextRasterizerWx::rasterize(std::string_view text, const render::TextStyle& style, const Color& color)
{
    render::Bitmap bitmap;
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
        return bitmap;
    }
    const int pad = 2;
    wxBitmap bmp(w + 2 * pad, h + 2 * pad, 32);
    wxMemoryDC dc(bmp);
    std::unique_ptr<wxGraphicsContext> gc(wxGraphicsContext::Create(dc));
    if (gc == nullptr) {
        // fall back to a plain DC: opaque background, no anti-aliasing
        dc.SetBackground(wxColour(0, 0, 0, 0));
        dc.Clear();
        dc.SetTextForeground(wxColour(color.r, color.g, color.b));
        dc.SetFont(font);
        dc.DrawText(s, pad, pad);
    } else {
        gc->SetCompositionMode(wxCOMPOSITION_SOURCE);
        gc->SetBrush(*wxTRANSPARENT_BRUSH);
        gc->DrawRectangle(0, 0, bmp.GetWidth(), bmp.GetHeight());
        gc->SetCompositionMode(wxCOMPOSITION_OVER);
        gc->SetFont(font, wxColour(color.r, color.g, color.b, color.a));
        gc->DrawText(s, pad, pad);
    }
    dc.SelectObject(wxNullBitmap);

    wxImage img = bmp.ConvertToImage();
    if (!img.HasAlpha()) {
        img.InitAlpha();
    }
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

render::Bitmap ImageLoaderWx::load(const std::filesystem::path& file)
{
    render::Bitmap bitmap;
    wxImage img;
    if (!img.LoadFile(wxString::FromUTF8(file.string()), wxBITMAP_TYPE_ANY) || !img.IsOk()) {
        return bitmap;
    }
    if (!img.HasAlpha()) {
        img.InitAlpha();
    }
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

} // namespace arinc661::wxui
