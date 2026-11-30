// The ARINC 661 widget library: which widget types exist, which parameters
// they have, of which type, whether a User Application may change them at
// runtime and whether they are reported back as events.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "arinc661/core/export.h"
#include "arinc661/core/types.h"

namespace arinc661 {

/// Wire / storage types of ARINC 661 parameters.
enum class ParamType : std::uint8_t {
    Bool,     ///< A661_BOOLEAN
    Char,     ///< A661_CHAR (8-bit signed)
    UChar,    ///< A661_UCHAR (8-bit unsigned)
    Short,    ///< A661_SHORT
    UShort,   ///< A661_USHORT
    Long,     ///< A661_LONG
    ULong,    ///< A661_ULONG
    Float,    ///< A661_FLOAT
    String,   ///< A661_STRING
    Color,    ///< A661_COLOR
    Font,     ///< A661_FONT
    Structure ///< structured buffer (lists of coordinates, map items ...)
};

/// Textual name of a parameter type, for logs and the editor.
[[nodiscard]] ARINC661_CORE_API std::string_view paramName(ParamType type);

struct ParamSpec {
    std::string name;         ///< as in the Definition File, e.g. "Visible"
    std::string arincName;    ///< standard name, e.g. "A661_VISIBLE"
    ParamId id{};             ///< runtime identifier used in the protocol
    ParamType type{ParamType::Long};
    bool runtime{false};      ///< may be changed by the UA at runtime
    bool event{false};        ///< sent to the UA when the widget emits it
    std::string defaultValue; ///< textual default used when a DF omits it
    std::vector<std::string> enumerators; ///< accepted keywords ( Bool/enum types )
    std::string description;
};

struct WidgetSpec {
    std::string type;         ///< "A661_PUSH_BUTTON"
    std::string parent;       ///< inherits the parameters of this type ("" = root)
    bool concrete{true};      ///< false for abstract nodes such as A661_WIDGET
    bool container{false};    ///< may hold child widgets
    std::string description;
    std::vector<ParamSpec> params; ///< own parameters (base ones are added through `parent`)
};

/// The catalogue of widget types. `WidgetLibrary::standard()` is the ARINC 661
/// set the toolkit ships with; the editor uses the same catalogue to offer
/// widget types and to validate Definition Files.
class ARINC661_CORE_API WidgetLibrary {
public:
    /// The standard library.
    static const WidgetLibrary& standard();

    /// Builds a library from a list of specifications (parent before child).
    static WidgetLibrary fromSpecs(std::vector<WidgetSpec> specs);

    [[nodiscard]] const WidgetSpec* find(std::string_view type) const;
    [[nodiscard]] bool isContainer(std::string_view type) const;
    [[nodiscard]] std::vector<std::string> concreteTypes() const;
    [[nodiscard]] const std::vector<WidgetSpec>& all() const { return specs_; }

    /// Own parameters followed by the inherited ones (root last).
    [[nodiscard]] std::vector<ParamSpec> paramsOf(std::string_view type) const;
    [[nodiscard]] const ParamSpec* findParam(std::string_view type, std::string_view name) const;
    [[nodiscard]] const ParamSpec* findById(std::string_view type, ParamId id) const;

private:
    std::vector<WidgetSpec> specs_;
};

/// Parses a textual parameter value according to its specification.
/// Unknown / malformed values yield std::monostate. `palette` resolves
/// decimal colour indices (the default palette is used when null).
[[nodiscard]] ARINC661_CORE_API PropValue parseValue(const ParamSpec& spec, std::string_view text,
                                                     const std::vector<Color>* palette = nullptr);

/// Converts a value to the canonical text written into Definition Files
/// ("A661_TRUE", "1234", "1.5", "#FF0000", ...).
[[nodiscard]] ARINC661_CORE_API std::string toDfText(const ParamSpec& spec, const PropValue& value);

/// Checks that a value received at runtime matches the parameter type.
[[nodiscard]] ARINC661_CORE_API bool valueMatches(const ParamSpec& spec, const PropValue& value);

/// Normalises a value to the declared type (e.g. integer -> Bool for
/// A661_BOOLEAN, integer -> Color). Returns std::monostate when impossible.
[[nodiscard]] ARINC661_CORE_API PropValue coerceValue(const ParamSpec& spec, const PropValue& value);

} // namespace arinc661
