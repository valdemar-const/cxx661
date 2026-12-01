// Basic value types shared by the whole toolkit: identifiers, colours and
// the property value type (what a widget parameter holds) with its text
// conversions.
#pragma once

#include <array>
#include <cstdint>
#include <compare>
#include <concepts>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "arinc661/core/export.h"

namespace arinc661 {

using LayerId = std::uint32_t;
using WidgetId = std::uint32_t;
using ContextId = std::uint32_t;
using AppliId = std::uint32_t;
using SymbolId = std::uint32_t;
using PictureId = std::uint32_t;
/// Run-time parameter identifier (16 bit) of the UA <-> CDS protocol.
using ParamHexId = std::uint16_t;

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

    /// Parses the textual colour forms used in graphics configuration files
    /// and in ARINC 661 sample files: "#RRGGBB", "0xRRGGBB", "r,g,b".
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

class PropValue;

/// Named fields of a structure parameter (DefaultStyleText of a scroll list,
/// the entries of a BufferFormat ...).
struct StructValue {
    std::vector<std::pair<std::string, PropValue>> fields;
    [[nodiscard]] const PropValue* find(std::string_view name) const;
};

/// A value of a widget parameter: as parsed from a Definition File or as
/// received over the protocol. Integers keep the signed 64-bit form of
/// their wire type; arrays carry their element values flat.
///
/// Use the member accessors (`value.get_if<T>()`, `value.holds<T>()`) or the
/// free `arinc661::get_if<T>(&value)` / `holds_alternative<T>(value)`.
class ARINC661_CORE_API PropValue {
public:
    using Variant = std::variant<std::monostate, bool, std::int64_t, double, std::string,
                                 std::vector<std::int64_t>, std::vector<double>, std::vector<std::string>,
                                 StructValue, std::vector<StructValue>, std::vector<std::uint8_t>>;

    PropValue() = default;
    PropValue(const PropValue&) = default;
    PropValue(PropValue&&) noexcept = default;
    PropValue& operator=(const PropValue&) = default;
    PropValue& operator=(PropValue&&) noexcept = default;

    template<class T>
        requires(!std::same_as<std::remove_cvref_t<T>, PropValue> &&
                 std::is_constructible_v<Variant, T&&>)
    PropValue(T&& value) : variant_(std::forward<T>(value)) // NOLINT(google-explicit-constructor)
    {
    }
    // the narrow integer types of C++ would be ambiguous between bool and int64
    PropValue(int value) : variant_(static_cast<std::int64_t>(value)) {}
    PropValue(unsigned value) : variant_(static_cast<std::int64_t>(value)) {}
    PropValue(float value) : variant_(static_cast<double>(value)) {}

    template<class T>
        requires(!std::same_as<std::remove_cvref_t<T>, PropValue>)
    PropValue& operator=(T&& value)
    {
        variant_ = Variant(std::forward<T>(value));
        return *this;
    }
    PropValue& operator=(int value)
    {
        variant_ = static_cast<std::int64_t>(value);
        return *this;
    }

    [[nodiscard]] std::size_t index() const { return variant_.index(); }
    [[nodiscard]] bool empty() const { return std::holds_alternative<std::monostate>(variant_); }

    template<class T>
    [[nodiscard]] const T* get_if() const
    {
        return std::get_if<T>(&variant_);
    }
    template<class T>
    [[nodiscard]] T* get_if()
    {
        return std::get_if<T>(&variant_);
    }
    template<class T>
    [[nodiscard]] bool holds() const
    {
        return std::holds_alternative<T>(variant_);
    }
    template<class T>
    [[nodiscard]] const T& get() const
    {
        return std::get<T>(variant_);
    }

    [[nodiscard]] const Variant& raw() const { return variant_; }
    [[nodiscard]] bool operator==(const PropValue&) const = default;

private:
    Variant variant_;
};

[[nodiscard]] inline bool operator==(const StructValue& a, const StructValue& b)
{
    return a.fields == b.fields;
}

inline const PropValue* StructValue::find(std::string_view name) const
{
    for (const auto& [fieldName, value] : fields) {
        if (fieldName == name) return &value;
    }
    return nullptr;
}

/// std::get_if / std::get / std::holds_alternative for PropValue (found by ADL).
template<class T>
[[nodiscard]] const T* get_if(const PropValue* value)
{
    return value->get_if<T>();
}
template<class T>
[[nodiscard]] T* get_if(PropValue* value)
{
    return value->get_if<T>();
}
template<class T>
[[nodiscard]] const T* get_if(const PropValue& value)
{
    return value.get_if<T>();
}
template<class T>
[[nodiscard]] const T& get(const PropValue& value)
{
    return value.get<T>();
}
template<class T>
[[nodiscard]] bool holds_alternative(const PropValue& value)
{
    return value.holds<T>();
}

/// Canonical text of a value, as it is written back into a Definition File.
[[nodiscard]] ARINC661_CORE_API std::string toString(const PropValue& value);

/// Case-insensitive comparison helpers for ARINC enumerators.
[[nodiscard]] ARINC661_CORE_API bool iequals(std::string_view a, std::string_view b);
[[nodiscard]] ARINC661_CORE_API std::string toLower(std::string_view text);
/// Removes leading/trailing blanks.
[[nodiscard]] ARINC661_CORE_API std::string_view trim(std::string_view text);

/// "A661_TRUE"/"A661_FALSE"/"true"/"false"/"1"/"0"/"yes"/"no".
[[nodiscard]] ARINC661_CORE_API std::optional<bool> parseBool(std::string_view text);
[[nodiscard]] ARINC661_CORE_API std::optional<std::int64_t> parseInteger(std::string_view text);
[[nodiscard]] ARINC661_CORE_API std::optional<double> parseReal(std::string_view text);

/// Splits "a,b,c" / "a|b|c" on the separator, trimming each element.
[[nodiscard]] ARINC661_CORE_API std::vector<std::string> splitList(std::string_view text, char separator);

/// Hexadecimal text "0xB180" of a run-time identifier.
[[nodiscard]] ARINC661_CORE_API std::string hex(std::uint64_t value, int digits = 4);
/// Hexadecimal dump of bytes ("CA 02 00 0C ..."), `perLine` bytes per line.
[[nodiscard]] ARINC661_CORE_API std::string hexDump(std::span<const std::uint8_t> bytes, int perLine = 16);

} // namespace arinc661
