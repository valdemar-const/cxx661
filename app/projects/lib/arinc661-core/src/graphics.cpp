#include "arinc661/core/graphics.h"

namespace arinc661 {

const ColorEntry* GraphicsConfig::color(int index) const
{
    for (const auto& entry : colors) {
        if (entry.index == index) return &entry;
    }
    return nullptr;
}

const ColorEntry* GraphicsConfig::findColor(std::string_view name) const
{
    for (const auto& entry : colors) {
        if (iequals(entry.name, name)) return &entry;
    }
    return nullptr;
}

Color GraphicsConfig::colorValue(std::int64_t index) const
{
    if (const ColorEntry* entry = color(static_cast<int>(index))) return entry->color;
    if (const ColorEntry* entry = color(defaultColorIndex)) return entry->color;
    return Color::white;
}

std::optional<std::int64_t> GraphicsConfig::resolveColor(std::string_view text) const
{
    text = trim(text);
    if (text.empty()) return std::nullopt;
    if (const ColorEntry* entry = findColor(text)) return entry->index;
    if (auto index = parseInteger(text)) {
        if (color(static_cast<int>(*index)) != nullptr || *index == 0) return *index;
    }
    return std::nullopt;
}

const FontEntry* GraphicsConfig::font(int index) const
{
    for (const auto& entry : fonts) {
        if (entry.index == index) return &entry;
    }
    return nullptr;
}

const FontEntry* GraphicsConfig::findFont(std::string_view name) const
{
    for (const auto& entry : fonts) {
        if (iequals(entry.name, name)) return &entry;
    }
    return nullptr;
}

std::optional<std::int64_t> GraphicsConfig::resolveFont(std::string_view text) const
{
    text = trim(text);
    if (text.empty()) return std::nullopt;
    if (const FontEntry* entry = findFont(text)) return entry->index;
    if (auto index = parseInteger(text)) return *index;
    return std::nullopt;
}

const LineStyleEntry* GraphicsConfig::lineStyle(int index) const
{
    for (const auto& entry : lineStyles) {
        if (entry.index == index) return &entry;
    }
    return nullptr;
}

const ClipEntry* GraphicsConfig::clip(int index) const
{
    for (const auto& entry : clippings) {
        if (entry.index == index) return &entry;
    }
    return nullptr;
}

const BlinkEntry* GraphicsConfig::blinking(int index) const
{
    for (const auto& entry : blinkings) {
        if (entry.index == index) return &entry;
    }
    return nullptr;
}

const FrequencyEntry* GraphicsConfig::frequency(int index) const
{
    for (const auto& entry : frequencies) {
        if (entry.index == index) return &entry;
    }
    return nullptr;
}

void GraphicsConfig::applyDefaults()
{
    if (colors.empty()) {
        // the colour table of the ARINC 661 sample graphics file
        colors = {
            {0, "green", Color{0, 255, 0, 255}},       {2, "lightGray", Color{128, 128, 128, 255}},
            {3, "white", Color::white},                {4, "red", Color::red},
            {5, "yellow", Color::yellow},              {6, "darkGreen", Color{51, 153, 0, 255}},
            {7, "cyan", Color::cyan},                  {8, "black", Color::black},
            {9, "blue", Color{0, 0, 255, 255}},        {254, "DEFAULT", Color{255, 175, 175, 255}},
        };
        defaultColorIndex = 254;
    }
    if (fonts.empty()) {
        fonts = {{30, "default", 0, false, false, ""}};
        defaultFontIndex = 30;
    }
    if (lineStyles.empty()) {
        lineStyles = {{0, "default", 1, "butt", "miter", {}}};
    }
}

} // namespace arinc661
