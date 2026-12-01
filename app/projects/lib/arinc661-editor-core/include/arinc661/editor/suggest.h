// "Возможно, вы имели в виду": names close to what was asked for, over the
// commands of the registry, the widget types of the catalogue, their
// parameters and enumerators. Distances come from RapidFuzz (ratio of the
// lower-case names, without the "A661_" prefix for widget types and with it
// as well, so both "PUSH_BUTTON" and "A661_PUSH_BUTTON" find the type).
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "arinc661/core/widget_catalog.h"
#include "arinc661/editor/export.h"

namespace arinc661::editor {

class CommandRegistry;

/// Names of `candidates` close to `text`, closest first (at most `limit`).
[[nodiscard]] ARINC661_EDITOR_API std::vector<std::string> closest(std::string_view text,
                                                                   const std::vector<std::string>& candidates,
                                                                   std::size_t limit = 3, double threshold = 55.0);
/// Whether `text` is part of `candidate` (case-insensitive): the "перечень виджетов" filter.
[[nodiscard]] ARINC661_EDITOR_API bool containsIgnoreCase(std::string_view candidate, std::string_view text);
/// "a, b или c" of a list of names (for the hint phrases).
[[nodiscard]] ARINC661_EDITOR_API std::string joinNames(const std::vector<std::string>& names);
/// Lower-case copy.
[[nodiscard]] ARINC661_EDITOR_API std::string lower(std::string_view text);
/// "A661_PUSH_BUTTON" -> "pushButton", "push_button" -> "pushButton".
[[nodiscard]] ARINC661_EDITOR_API std::string camelCase(std::string_view arincName);

class ARINC661_EDITOR_API Suggester {
public:
    Suggester(const CommandRegistry& registry, const WidgetCatalog& catalog);

    [[nodiscard]] std::vector<std::string> commands(std::string_view text, std::size_t limit = 3) const;
    [[nodiscard]] std::vector<std::string> widgetTypes(std::string_view text, std::size_t limit = 3) const;
    /// Parameters of every widget type.
    [[nodiscard]] std::vector<std::string> params(std::string_view text, std::size_t limit = 3) const;
    /// Parameters of one widget type.
    [[nodiscard]] std::vector<std::string> paramsOf(std::string_view widgetType, std::string_view text,
                                                     std::size_t limit = 3) const;
    /// Allowed keywords of an enumerated parameter.
    [[nodiscard]] std::vector<std::string> enumerators(std::string_view widgetType, std::string_view param,
                                                       std::string_view text, std::size_t limit = 3) const;
    /// Widget types whose name contains `text` (the list the hints point at).
    [[nodiscard]] std::vector<std::string> widgetTypesContaining(std::string_view text, std::size_t limit = 50) const;
    [[nodiscard]] std::vector<std::string> allWidgetTypes() const;

private:
    const CommandRegistry& registry_;
    const WidgetCatalog& catalog_;
};

} // namespace arinc661::editor
