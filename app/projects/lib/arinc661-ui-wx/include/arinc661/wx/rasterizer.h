// Text rasterization and picture decoding with wxWidgets: the platform
// services the OpenGL renderer needs.
#pragma once

#include <filesystem>

#include <wx/graphics.h>

#include "arinc661/render/renderer.h"
#include "arinc661/wx/export.h"

namespace arinc661::wxui {

/// Renders text with the platform fonts into an RGBA bitmap (anti-aliased,
/// transparent background).
class ARINC661_UI_WX_API TextRasterizerWx final : public render::TextRasterizer {
public:
    [[nodiscard]] render::Bitmap rasterize(std::string_view text, const render::TextStyle& style,
                                           const Color& color) override;
};

/// Decodes picture files with wxImage (png, jpeg, bmp, gif, tiff ...).
class ARINC661_UI_WX_API ImageLoaderWx final : public render::ImageLoader {
public:
    [[nodiscard]] render::Bitmap load(const std::filesystem::path& file) override;
};

} // namespace arinc661::wxui
