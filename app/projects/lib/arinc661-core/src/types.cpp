#include "arinc661/core/types.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>

namespace arinc661 {

const Color Color::black{0, 0, 0, 255};
const Color Color::white{255, 255, 255, 255};
const Color Color::red{255, 0, 0, 255};
const Color Color::green{0, 255, 0, 255};
const Color Color::blue{0, 0, 255, 255};
const Color Color::yellow{255, 255, 0, 255};
const Color Color::cyan{0, 255, 255, 255};
const Color Color::magenta{255, 0, 255, 255};
const Color Color::grey{128, 128, 128, 255};
const Color Color::transparent{0, 0, 0, 0};

const std::vector<Color>& defaultPalette()
{
    static const std::vector<Color> palette = {
        Color{0, 0, 0, 255},       // 0 black
        Color{255, 255, 255, 255}, // 1 white
        Color{255, 0, 0, 255},     // 2 red
        Color{0, 255, 0, 255},     // 3 green
        Color{0, 0, 255, 255},     // 4 blue
        Color{255, 255, 0, 255},   // 5 yellow
        Color{0, 255, 255, 255},   // 6 cyan
        Color{255, 0, 255, 255},   // 7 magenta
        Color{128, 128, 128, 255}, // 8 grey
        Color{255, 165, 0, 255},   // 9 orange
        Color{139, 69, 19, 255},   // 10 brown
        Color{128, 0, 128, 255},   // 11 purple
        Color{192, 192, 192, 255}, // 12 light grey
        Color{64, 64, 64, 255},    // 13 dark grey
        Color{0, 128, 128, 255},   // 14 teal
        Color{255, 192, 203, 255}, // 15 pink
    };
    return palette;
}

std::string toLower(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
    }
    return out;
}

bool iequals(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        const auto ca = static_cast<unsigned char>(a[i]);
        const auto cb = static_cast<unsigned char>(b[i]);
        if (std::tolower(ca) != std::tolower(cb)) {
            return false;
        }
    }
    return true;
}

std::string_view trim(std::string_view text)
{
    constexpr auto isSpace = [](char c) {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n';
    };
    while (!text.empty() && isSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && isSpace(text.back())) {
        text.remove_suffix(1);
    }
    return text;
}

std::optional<bool> parseBool(std::string_view text)
{
    text = trim(text);
    if (iequals(text, "A661_TRUE") || iequals(text, "true") || text == "1" || iequals(text, "yes")
        || iequals(text, "on")) {
        return true;
    }
    if (iequals(text, "A661_FALSE") || iequals(text, "false") || text == "0" || iequals(text, "no")
        || iequals(text, "off")) {
        return false;
    }
    return std::nullopt;
}

std::optional<std::int64_t> parseInteger(std::string_view text)
{
    text = trim(text);
    if (text.empty()) {
        return std::nullopt;
    }
    std::int64_t value = 0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        auto res = std::from_chars(first + 2, last, value, 16);
        if (res.ec == std::errc{} && res.ptr == last) {
            return value;
        }
        return std::nullopt;
    }
    auto res = std::from_chars(first, last, value, 10);
    if (res.ec == std::errc{} && res.ptr == last) {
        return value;
    }
    return std::nullopt;
}

std::optional<double> parseReal(std::string_view text)
{
    text = trim(text);
    if (text.empty()) {
        return std::nullopt;
    }
    if (auto i = parseInteger(text)) {
        return static_cast<double>(*i);
    }
    double value = 0.0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    auto res = std::from_chars(first, last, value, std::chars_format::general);
    if (res.ec == std::errc{} && res.ptr == last) {
        return value;
    }
    return std::nullopt;
}

std::vector<std::string> splitList(std::string_view text, char separator)
{
    std::vector<std::string> out;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find(separator, start);
        std::string_view item = end == std::string_view::npos ? text.substr(start) : text.substr(start, end - start);
        out.emplace_back(trim(item));
        if (end == std::string_view::npos) {
            break;
        }
        start = end + 1;
    }
    return out;
}

std::optional<Color> Color::parse(std::string_view text)
{
    text = trim(text);
    if (text.empty()) {
        return std::nullopt;
    }
    // ARINC 661 names carry an "A661_" prefix in some files: A661_COLOR_WHITE
    std::string name = toLower(text);
    if (name.starts_with("a661_")) {
        name.erase(0, 5);
    }
    if (name.starts_with("color_")) {
        name.erase(0, 6);
    }
    if (name == "black") return black;
    if (name == "white") return white;
    if (name == "red") return red;
    if (name == "green") return green;
    if (name == "blue") return blue;
    if (name == "yellow") return yellow;
    if (name == "cyan" || name == "turquoise") return cyan;
    if (name == "magenta" || name == "violet") return magenta;
    if (name == "grey" || name == "gray") return grey;
    if (name == "lightgrey" || name == "lightgray" || name == "silver") return Color{192, 192, 192, 255};
    if (name == "darkgrey" || name == "darkgray") return Color{64, 64, 64, 255};
    if (name == "orange") return Color{255, 165, 0, 255};
    if (name == "brown") return Color{139, 69, 19, 255};
    if (name == "purple") return Color{128, 0, 128, 255};
    if (name == "pink") return Color{255, 192, 203, 255};
    if (name == "beige") return Color{245, 245, 220, 255};
    if (name == "olive") return Color{128, 128, 0, 255};
    if (name == "lime") return Color{0, 255, 0, 255};
    if (name == "maroon") return Color{128, 0, 0, 255};
    if (name == "navy") return Color{0, 0, 128, 255};
    if (name == "teal") return Color{0, 128, 128, 255};
    if (name == "aqua") return cyan;
    if (name == "fuchsia") return magenta;
    if (name == "transparent" || name == "none") return transparent;

    if (text.front() == '#' || text.starts_with("0x") || text.starts_with("0X")) {
        std::string_view digits = text.front() == '#' ? text.substr(1) : text.substr(2);
        std::uint32_t argb = 0;
        auto res = std::from_chars(digits.data(), digits.data() + digits.size(), argb, 16);
        if (res.ec != std::errc{} || res.ptr != digits.data() + digits.size()) {
            return std::nullopt;
        }
        if (digits.size() <= 6) {
            argb |= 0xFF000000U;
        }
        return Color::fromArgb(argb);
    }

    // Plain decimal numbers are colour indices into the palette; they are
    // resolved by DefinitionLoader with the definition at hand, not here.
    return std::nullopt;
}

std::string Color::toHex() const
{
    char buf[16];
    if (a == 255) {
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", r, g, b);
    } else {
        std::snprintf(buf, sizeof(buf), "#%02X%02X%02X%02X", a, r, g, b);
    }
    return buf;
}

std::string toString(const PropValue& value)
{
    if (std::holds_alternative<std::monostate>(value)) {
        return {};
    }
    if (auto b = std::get_if<bool>(&value)) {
        return *b ? "A661_TRUE" : "A661_FALSE";
    }
    if (auto i = std::get_if<std::int64_t>(&value)) {
        return std::to_string(*i);
    }
    if (auto d = std::get_if<double>(&value)) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.6g", *d);
        return buf;
    }
    if (auto s = std::get_if<std::string>(&value)) {
        return *s;
    }
    if (auto c = std::get_if<Color>(&value)) {
        return c->toHex();
    }
    return {};
}

} // namespace arinc661
