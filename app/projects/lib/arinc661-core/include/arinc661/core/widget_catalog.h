// The ARINC 661 widget catalogue: which widget types exist (per supplement of
// the standard), which parameters they have, of which type, whether a User
// Application may change them at run time, with which parameter structure,
// and which events they report. The data lives in catalog_data.* (generated
// from the widget definitions of the standard).
#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "arinc661/core/catalog_data.h"
#include "arinc661/core/export.h"
#include "arinc661/core/types.h"

namespace arinc661 {

/// Table of named colours (graphics configuration), used to resolve colour
/// names of Definition Files; the loader passes it, the catalogue does not
/// own it.
class GraphicsConfig;

/// The catalogue of one supplement of the standard.
class ARINC661_CORE_API WidgetCatalog {
public:
    /// The shared catalogue of a supplement (2..8; anything else is 6).
    static const WidgetCatalog& forSupplement(int supplement);

    explicit WidgetCatalog(int supplement);

    [[nodiscard]] int supplement() const { return supplement_; }
    /// Whether an item of the widget library is defined for the supplement.
    [[nodiscard]] static bool inSupplement(int supplement, std::uint8_t suppMin, std::uint8_t suppMax);

    /// Widgets defined for the supplement, in the order of the standard.
    [[nodiscard]] std::vector<const catalog::WidgetDef*> widgets() const;
    /// Non-abstract, renderable widget types ("A661_PANEL" ...) for the palette of the editor.
    [[nodiscard]] std::vector<std::string> widgetTypes(catalog::WidgetCategory category) const;
    [[nodiscard]] const catalog::WidgetDef* find(std::string_view arincId) const;
    [[nodiscard]] const catalog::WidgetDef* findByHexId(std::uint16_t hexId) const;
    [[nodiscard]] bool exists(std::string_view arincId) const;
    [[nodiscard]] bool isContainer(std::string_view arincId) const;

    /// Parameters of the widget defined for the supplement.
    [[nodiscard]] std::vector<const catalog::ParamDef*> params(std::string_view arincId) const;
    /// The parameters a User Application may set at run time (with a message).
    [[nodiscard]] std::vector<const catalog::ParamDef*> runtimeParams(std::string_view arincId) const;
    [[nodiscard]] const catalog::ParamDef* findParam(std::string_view arincId, std::string_view name) const;
    [[nodiscard]] const catalog::ParamDef* findParamByArincId(std::string_view arincId,
                                                               std::string_view paramArincId) const;
    /// Run-time messages of the widget (the content of A661_CMD_SET_PARAMETER).
    [[nodiscard]] std::vector<const catalog::MessageDef*> messages(std::string_view arincId) const;
    [[nodiscard]] const catalog::MessageDef* findMessage(std::string_view arincId, ParamHexId hexId) const;
    /// Events of the widget (the content of A661_NOTIFY_WIDGET_EVENT).
    [[nodiscard]] std::vector<const catalog::EventDef*> events(std::string_view arincId) const;
    [[nodiscard]] const catalog::EventDef* findEvent(std::string_view arincId, ParamHexId hexId) const;

private:
    int supplement_;
};

/// Enumerator name of a value ("A661_TRUE" for 1); nullopt when not enumerated.
[[nodiscard]] ARINC661_CORE_API std::optional<std::string> enumeratorName(const catalog::ParamDef& def,
                                                                           std::int64_t value);
/// Value of an enumerator name ("A661_CENTER" -> 0x15); nullopt when unknown.
[[nodiscard]] ARINC661_CORE_API std::optional<std::int64_t> enumeratorValue(const catalog::ParamDef& def,
                                                                             std::string_view name);

/// Parses the textual value of a Definition File according to the parameter
/// definition. Unknown or malformed text yields std::monostate. `graphics`
/// resolves named colours, fonts, pictures ... when given.
[[nodiscard]] ARINC661_CORE_API PropValue parseValue(const catalog::ParamDef& def, std::string_view text,
                                                     const GraphicsConfig* graphics = nullptr);
/// Canonical text written back into a Definition File ("A661_TRUE", "A661_CENTER", "1234", "1.5").
[[nodiscard]] ARINC661_CORE_API std::string toDfText(const catalog::ParamDef& def, const PropValue& value);
/// Whether a value received at run time has the form expected by the parameter type.
[[nodiscard]] ARINC661_CORE_API bool valueMatches(const catalog::ParamDef& def, const PropValue& value);
/// Normalises a value to the declared type (integer -> Bool/Float ...). Returns std::monostate when impossible.
[[nodiscard]] ARINC661_CORE_API PropValue coerceValue(const catalog::ParamDef& def, const PropValue& value);
/// Human readable type of a parameter for the editor ("Bool", "UChar", "String", "Color" ...).
[[nodiscard]] ARINC661_CORE_API std::string_view displayType(const catalog::ParamDef& def);

/// Size in bytes of one scalar of a wire type (0 = variable).
[[nodiscard]] ARINC661_CORE_API std::size_t wireTypeSize(catalog::WireType type);
/// Whether the wire type is an integer coded type.
[[nodiscard]] ARINC661_CORE_API bool isIntegerType(catalog::WireType type);

} // namespace arinc661
