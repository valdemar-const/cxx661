#include "arinc661/editor/suggest.h"

#include <algorithm>
#include <cctype>

#include <rapidfuzz/fuzz.hpp>

#include "arinc661/editor/commands.h"

namespace arinc661::editor {

std::string lower(std::string_view text)
{
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool containsIgnoreCase(std::string_view candidate, std::string_view text)
{
    if (text.empty()) return true;
    return lower(candidate).find(lower(text)) != std::string::npos;
}

std::string joinNames(const std::vector<std::string>& names)
{
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (i != 0) out += i + 1 == names.size() ? " или " : ", ";
        out += names[i];
    }
    return out;
}

std::string camelCase(std::string_view arincName)
{
    std::string out;
    bool upper = false;
    const std::size_t start = arincName.starts_with("A661_") ? 5 : 0;
    for (std::size_t i = start; i < arincName.size(); ++i) {
        const char c = arincName[i];
        if (c == '_') {
            upper = true;
            continue;
        }
        if (upper) {
            out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
            upper = false;
        } else {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return out.empty() ? std::string("default") : out;
}

namespace {

/// Similarity of two names: the best of the plain ratio and the ratio of the
/// names without their "A661_" prefix (a caller writes either form).
double similarity(std::string_view a, std::string_view b)
{
    const double plain = rapidfuzz::fuzz::ratio(a, b);
    // the names arrive in lower case: either form may carry the a661_ prefix
    const auto strip = [](std::string_view text) {
        return text.starts_with("a661_") ? text.substr(5) : text;
    };
    const double stripped = rapidfuzz::fuzz::ratio(strip(a), strip(b));
    return std::max(plain, stripped);
}

} // namespace

std::vector<std::string> closest(std::string_view text, const std::vector<std::string>& candidates, std::size_t limit,
                                 double threshold)
{
    const std::string needle = lower(text);
    std::vector<std::pair<double, std::string>> scored;
    for (const std::string& candidate : candidates) {
        const double score = similarity(needle, lower(candidate));
        if (score >= threshold) scored.emplace_back(score, candidate);
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<std::string> out;
    for (const auto& [score, name] : scored) {
        if (out.size() >= limit) break;
        out.push_back(name);
    }
    return out;
}

Suggester::Suggester(const CommandRegistry& registry, const WidgetCatalog& catalog) : registry_(registry), catalog_(catalog) {}

std::vector<std::string> Suggester::commands(std::string_view text, std::size_t limit) const
{
    std::vector<std::string> names;
    for (const CommandSpec* spec : registry_.all()) names.push_back(spec->name);
    return closest(text, names, limit);
}

std::vector<std::string> Suggester::allWidgetTypes() const
{
    std::vector<std::string> out;
    for (const catalog::WidgetDef* def : catalog_.widgets()) out.push_back(def->arincId);
    return out;
}

std::vector<std::string> Suggester::widgetTypes(std::string_view text, std::size_t limit) const
{
    return closest(text, allWidgetTypes(), limit);
}

std::vector<std::string> Suggester::widgetTypesContaining(std::string_view text, std::size_t limit) const
{
    std::vector<std::string> out;
    for (const std::string& type : allWidgetTypes()) {
        if (containsIgnoreCase(type, text)) {
            out.push_back(type);
            if (out.size() >= limit) break;
        }
    }
    return out;
}

std::vector<std::string> Suggester::params(std::string_view text, std::size_t limit) const
{
    std::vector<std::string> names;
    for (const catalog::WidgetDef* def : catalog_.widgets()) {
        for (std::uint16_t i = 0; i < def->paramCount; ++i) names.push_back(def->params[i].name);
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return closest(text, names, limit);
}

std::vector<std::string> Suggester::paramsOf(std::string_view widgetType, std::string_view text, std::size_t limit) const
{
    std::vector<std::string> names;
    if (const catalog::WidgetDef* def = catalog_.find(widgetType)) {
        for (std::uint16_t i = 0; i < def->paramCount; ++i) names.push_back(def->params[i].name);
    }
    return closest(text, names, limit);
}

std::vector<std::string> Suggester::enumerators(std::string_view widgetType, std::string_view param, std::string_view text,
                                                std::size_t limit) const
{
    std::vector<std::string> names;
    if (const catalog::ParamDef* def = catalog_.findParam(widgetType, param)) {
        for (std::uint8_t i = 0; i < def->enumeratorCount; ++i) names.push_back(def->enumerators[i].name);
    }
    return closest(text, names, limit, 40.0);
}

} // namespace arinc661::editor
