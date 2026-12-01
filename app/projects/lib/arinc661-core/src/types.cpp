#include "arinc661/core/types.h"

#include <charconv>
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

bool iequals(std::string_view a, std::string_view b)
{
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        const char x = a[i];
        const char y = b[i];
        const char lx = static_cast<char>(x >= 'A' && x <= 'Z' ? x + ('a' - 'A') : x);
        const char ly = static_cast<char>(y >= 'A' && y <= 'Z' ? y + ('a' - 'A') : y);
        if (lx != ly) return false;
    }
    return true;
}

std::string toLower(std::string_view text)
{
    std::string out(text);
    for (char& c : out) {
        c = static_cast<char>(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
    }
    return out;
}

std::string_view trim(std::string_view text)
{
    constexpr std::string_view blanks = " \t\r\n";
    const std::size_t start = text.find_first_not_of(blanks);
    if (start == std::string_view::npos) return {};
    const std::size_t end = text.find_last_not_of(blanks);
    return text.substr(start, end - start + 1);
}

std::optional<bool> parseBool(std::string_view text)
{
    text = trim(text);
    if (iequals(text, "A661_TRUE") || iequals(text, "true") || text == "1" || iequals(text, "yes")) return true;
    if (iequals(text, "A661_FALSE") || iequals(text, "false") || text == "0" || iequals(text, "no")) return false;
    return std::nullopt;
}

std::optional<std::int64_t> parseInteger(std::string_view text)
{
    text = trim(text);
    if (text.empty()) return std::nullopt;
    std::int64_t value = 0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        auto res = std::from_chars(first + 2, last, value, 16);
        if (res.ec == std::errc{} && res.ptr == last) return value;
        return std::nullopt;
    }
    auto res = std::from_chars(first, last, value, 10);
    if (res.ec == std::errc{} && res.ptr == last) return value;
    return std::nullopt;
}

std::optional<double> parseReal(std::string_view text)
{
    text = trim(text);
    if (text.empty()) return std::nullopt;
    if (auto i = parseInteger(text)) return static_cast<double>(*i);
    double value = 0.0;
    const char* first = text.data();
    const char* last = text.data() + text.size();
    auto res = std::from_chars(first, last, value, std::chars_format::general);
    if (res.ec == std::errc{} && res.ptr == last) return value;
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
        if (end == std::string_view::npos) break;
        start = end + 1;
    }
    return out;
}

std::optional<Color> Color::parse(std::string_view text)
{
    text = trim(text);
    if (text.empty()) return std::nullopt;
    if (text.front() == '#' || text.starts_with("0x") || text.starts_with("0X")) {
        std::string_view digits = text.front() == '#' ? text.substr(1) : text.substr(2);
        std::uint32_t argb = 0;
        auto res = std::from_chars(digits.data(), digits.data() + digits.size(), argb, 16);
        if (res.ec != std::errc{} || res.ptr != digits.data() + digits.size()) return std::nullopt;
        if (digits.size() <= 6) argb |= 0xFF000000U;
        return Color{static_cast<std::uint8_t>((argb >> 16U) & 0xFFU), static_cast<std::uint8_t>((argb >> 8U) & 0xFFU),
                     static_cast<std::uint8_t>(argb & 0xFFU), static_cast<std::uint8_t>((argb >> 24U) & 0xFFU)};
    }
    // "r,g,b" as written in <colorPath r="255" g="0" b="0"/> and server.background
    const auto parts = splitList(text, ',');
    if (parts.size() == 3) {
        const auto r = parseInteger(parts[0]);
        const auto g = parseInteger(parts[1]);
        const auto b = parseInteger(parts[2]);
        if (r && g && b) {
            return Color{static_cast<std::uint8_t>(*r), static_cast<std::uint8_t>(*g), static_cast<std::uint8_t>(*b), 255};
        }
    }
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
    if (auto i = get_if<std::int64_t>(&value)) return std::to_string(*i);
    if (auto b = get_if<bool>(&value)) return *b ? "A661_TRUE" : "A661_FALSE";
    if (auto d = get_if<double>(&value)) {
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.6g", *d);
        return buf;
    }
    if (auto s = get_if<std::string>(&value)) return *s;
    if (auto ints = get_if<std::vector<std::int64_t>>(&value)) {
        std::string out;
        for (std::size_t k = 0; k < ints->size(); ++k) {
            if (k != 0) out += ' ';
            out += std::to_string((*ints)[k]);
        }
        return out;
    }
    if (auto reals = get_if<std::vector<double>>(&value)) {
        std::string out;
        for (std::size_t k = 0; k < reals->size(); ++k) {
            if (k != 0) out += ' ';
            out += toString(PropValue((*reals)[k]));
        }
        return out;
    }
    if (auto strings = get_if<std::vector<std::string>>(&value)) {
        std::string out;
        for (std::size_t k = 0; k < strings->size(); ++k) {
            if (k != 0) out += ' ';
            out += (*strings)[k];
        }
        return out;
    }
    return {};
}

std::string hex(std::uint64_t value, int digits)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%0*llX", digits, static_cast<unsigned long long>(value));
    return buf;
}

std::string hexDump(std::span<const std::uint8_t> bytes, int perLine)
{
    std::string out;
    char buf[8];
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i != 0 && static_cast<int>(i % static_cast<std::size_t>(perLine)) == 0) out += '\n';
        std::snprintf(buf, sizeof(buf), "%02X ", bytes[i]);
        out += buf;
    }
    return out;
}

} // namespace arinc661
