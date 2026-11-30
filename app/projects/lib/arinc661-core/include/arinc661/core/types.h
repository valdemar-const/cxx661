// Basic value types shared by the whole toolkit: identifiers, colours, the
// property value variant and its conversions.
#pragma once

#include <array>
#include <cstdint>
#include <compare>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include "arinc661/core/export.h"

namespace arinc661 {

using LayerId = std::uint32_t;
using WidgetId = std::uint32_t;
using ContextId = std::uint32_t;
using AppliId = std::uint32_t;
using SymbolId = std::uint32_t;
/// Runtime parameter identifier as used in the UA <-> CDS protocol.
using ParamId = std::uint16_t;

/// RGBA colour, 8 bits per channel. ARINC 661 colours are opaque by nature;
/// the alpha channel only matters for pictures and anti-aliased text.
struct ARINC661_CORE_API Color {
    std::uint8_t r{0};
    std::uint8_t g{0};
    std::uint8_t b{0};
    std::uint8_t a{255};

    constexpr friend auto operator<=>(const Color&, const Color&) = default;
    constexpr friend bool operator==(const Color&, const Color&) = default;

    /// Channels as floats 0..1: {r, g, b, a}
    [[nodiscard]] constexpr std::array<float, 4> rgba() const
    {
        return {static_cast<float>(r) / 255.0F, static_cast<float>(g) / 255.0F,
                static_cast<float>(b) / 255.0F, static_cast<float>(a) / 255.0F};
    }
    /// Channels as floats 0..1: {r, g, b}
    [[nodiscard]] constexpr std::array<float, 3> rgb() const
    {
        return {static_cast<float>(r) / 255.0F, static_cast<float>(g) / 255.0F,
                static_cast<float>(b) / 255.0F};
    }

    /// Packs the colour as 0xAARRGGBB (the wire representation).
    [[nodiscard]] constexpr std::uint32_t toArgb() const
    {
        return (static_cast<std::uint32_t>(a) << 24U) | (static_cast<std::uint32_t>(r) << 16U)
               | (static_cast<std::uint32_t>(g) << 8U) | static_cast<std::uint32_t>(b);
    }

    static constexpr Color fromArgb(std::uint32_t argb)
    {
        return Color{static_cast<std::uint8_t>((argb >> 16U) & 0xFFU),
                     static_cast<std::uint8_t>((argb >> 8U) & 0xFFU),
                     static_cast<std::uint8_t>(argb & 0xFFU),
                     static_cast<std::uint8_t>((argb >> 24U) & 0xFFU)};
    }

    /// Parses the textual colour forms accepted in Definition Files:
    /// "white", "black", "red", "green", "blue", "yellow", "cyan", "magenta",
    /// "grey"/"gray", "orange", "brown", "purple", "pink", "lightgrey",
    /// "darkgrey", "#RRGGBB", "#AARRGGBB", "0xRRGGBB" and "A661_COLOR_..." names.
    static std::optional<Color> parse(std::string_view text);

    /// "#RRGGBB" (or "#AARRGGBB" when not opaque).
    [[nodiscard]] std::string toHex() const;

    static const Color black;
    static const Color white;
    static const Color red;
    static const Color green;
    static const Color blue;
    static const Color yellow;
    static const Color cyan;
    static const Color magenta;
    static const Color grey;
    static const Color transparent;
};

/// The 16 colours of the ARINC 661 default colour table (index 0..15).
[[nodiscard]] ARINC661_CORE_API const std::vector<Color>& defaultPalette();

/// A value of a widget parameter: as parsed from a Definition File or as
/// received over the protocol. Integers keep their width in the library's
/// parameter specification; the variant holds the signed 64-bit form.
using PropValue = std::variant<std::monostate, bool, std::int64_t, double, std::string, Color>;

/// Canonical text of a value, as it is written back into a Definition File.
[[nodiscard]] ARINC661_CORE_API std::string toString(const PropValue& value);

/// Case-insensitive comparison helpers for ARINC enumerators.
[[nodiscard]] ARINC661_CORE_API bool iequals(std::string_view a, std::string_view b);
[[nodiscard]] ARINC661_CORE_API std::string toLower(std::string_view text);
/// Removes leading/trailing blanks (and the "_ANDROID_" oddities that appear
/// in hand-edited files).
[[nodiscard]] ARINC661_CORE_API std::string_view trim(std::string_view text);

/// "A661_TRUE"/"A661_FALSE"/"true"/"false"/"1"/"0"/"yes"/"no".
[[nodiscard]] ARINC661_CORE_API std::optional<bool> parseBool(std::string_view text);
[[nodiscard]] ARINC661_CORE_API std::optional<std::int64_t> parseInteger(std::string_view text);
[[nodiscard]] ARINC661_CORE_API std::optional<double> parseReal(std::string_view text);

/// Splits "a|b|c" on the separator, trimming each element.
[[nodiscard]] ARINC661_CORE_API std::vector<std::string> splitList(std::string_view text, char separator = '|');

} // namespace arinc661
