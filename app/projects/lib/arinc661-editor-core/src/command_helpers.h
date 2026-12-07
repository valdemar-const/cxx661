// Shared pieces of the builtin commands (internal to the library).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "arinc661/editor/commands.h"
#include "arinc661/editor/document.h"
#include "arinc661/editor/suggest.h"

namespace arinc661::editor::commands_internal {

using json = Value;

/// Short names of the result key types (see ResultKey::type).
inline constexpr const char* kArray = "array";
inline constexpr const char* kObject = "object";
inline constexpr const char* kString = "string";
inline constexpr const char* kInteger = "integer";
inline constexpr const char* kNumber = "number";
inline constexpr const char* kBoolean = "boolean";
inline constexpr const char* kNull = "null";

inline ResultKey key(std::string name, const char* type, std::string description, bool optional = false)
{
    ResultKey k;
    k.name = std::move(name);
    k.type = type;
    k.description = std::move(description);
    k.optional = optional;
    return k;
}

/// The document of a call: `document` (name) or the current one; nullptr with `failure` set.
inline Document* documentOf(EditorSession& session, const Value& args, CommandResult* failure)
{
    const std::string name = stringOr(args, "document", "");
    if (!name.empty()) {
        if (Document* doc = session.documentByName(name)) return doc;
        std::vector<std::string> names;
        for (const auto& doc : session.documents()) names.push_back(doc->name);
        *failure = CommandResult::failure("NOT_FOUND", "DF '" + name + "' не открыт", "перечень открытых DF: df.list()",
                                          closest(name, names, 3, 40.0));
        failure->next.push_back({"df.list()", "открытые DF"});
        return nullptr;
    }
    if (Document* doc = session.current()) return doc;
    *failure = CommandResult::failure("NO_DOCUMENT", "нет открытого DF", "создайте DF (df.new{}) или откройте файл (df.open{path=...})");
    failure->next.push_back({"df.new{}", "новый DF"});
    failure->next.push_back({"df.open{path=\"sampleFiles/ARINC_WidgetSet1.xml\"}", "открыть образец"});
    return nullptr;
}

/// The layer of a call: `layer` or the default layer of the document; nullptr with `failure` set.
inline Layer* layerOf(EditorSession& session, Document& doc, const Value& args, CommandResult* failure)
{
    if (has(args, "layer")) {
        const std::int64_t id = intOr(args, "layer", -1);
        Layer* layer = id >= 0 ? session.layer(static_cast<LayerId>(id)) : nullptr;
        if (layer != nullptr && doc.layerIds.count(layer->id) != 0) return layer;
        std::vector<std::string> names;
        for (const Layer* l : session.layers(doc)) names.push_back(l->name);
        *failure = CommandResult::failure("NOT_FOUND", "слоя " + std::to_string(id) + " нет в DF '" + doc.name + "'",
                                          "перечень слоёв: layers.list()", closest(std::to_string(id), names, 3, 30.0));
        failure->next.push_back({"layers.list()", "слои DF"});
        return nullptr;
    }
    if (Layer* layer = session.defaultLayer(&doc)) return layer;
    *failure = CommandResult::failure("NOT_FOUND", "в DF '" + doc.name + "' нет слоёв", "добавьте слой: layer.add{}");
    return nullptr;
}

/// Names of the widgets of a list and of all their descendants.
inline void collectNames(const std::vector<Widget>& list, std::vector<std::string>& names)
{
    for (const Widget& w : list) {
        names.push_back(w.name);
        collectNames(w.children, names);
    }
}

/// The first widget called `name` in the tree (nullptr when none).
inline Widget* findByName(std::vector<Widget>& list, const std::string& name)
{
    for (Widget& w : list) {
        if (w.name == name) return &w;
        if (Widget* found = findByName(w.children, name)) return found;
    }
    return nullptr;
}

/// A widget by `widget` (identifier or name) in the layer; nullptr with `failure` set.
inline Widget* widgetOf(Layer& layer, const Value& args, CommandResult* failure)
{
    std::vector<std::string> names;
    collectNames(layer.widgets, names);
    const auto notFound = [&](const std::string& what) {
        *failure = CommandResult::failure("NOT_FOUND", "виджета " + what + " нет в слое " + std::to_string(layer.id),
                                          "дерево виджетов слоя: widgets.tree{layer=" + std::to_string(layer.id) + "}",
                                          closest(what, names, 3, 45.0));
        failure->next.push_back({"widgets.tree{layer=" + std::to_string(layer.id) + "}", "виджеты слоя"});
    };
    if (!has(args, "widget")) {
        *failure = CommandResult::failure("BAD_PARAM", "не указан виджет",
                                          "перечень виджетов слоя: widgets.tree{layer=" + std::to_string(layer.id) + "}");
        return nullptr;
    }
    const Value& w = at(args, "widget");
    if (w.is_number_integer() || w.is_boolean() || (w.is_string() && parseInteger(w.get_ref<const std::string&>()).has_value())) {
        const WidgetId id = static_cast<WidgetId>(intOr(args, "widget", 0));
        if (Widget* found = layer.findWidget(id)) return found;
        notFound(std::to_string(id));
        return nullptr;
    }
    const std::string name = valueText(w);
    if (Widget* found = findByName(layer.widgets, name)) return found;
    notFound("'" + name + "'");
    return nullptr;
}

/// The list holding the widget with `id` (nullptr when not found).
inline std::vector<Widget>* listHolding(std::vector<Widget>& list, WidgetId id)
{
    for (auto& w : list) {
        if (w.id == id) return &list;
    }
    for (auto& w : list) {
        if (auto* found = listHolding(w.children, id)) return found;
    }
    return nullptr;
}

/// Whether `widget` is `ancestor` or one of its descendants.
inline bool isDescendant(const Widget& widget, const Widget& ancestor)
{
    for (const Widget* p = &widget; p != nullptr; p = p->parent) {
        if (p == &ancestor) return true;
    }
    return false;
}

/// Removes the widget `id` from the tree (true when found).
inline bool eraseWidget(std::vector<Widget>& list, WidgetId id)
{
    for (auto it = list.begin(); it != list.end(); ++it) {
        if (it->id == id) {
            list.erase(it);
            return true;
        }
        if (eraseWidget(it->children, id)) return true;
    }
    return false;
}

inline std::size_t widgetCount(const Layer& layer)
{
    std::size_t count = 0;
    layer.walkWidgets([&count](const Widget&) {
        ++count;
        return true;
    });
    return count;
}

inline std::string categoryName(catalog::WidgetCategory category)
{
    switch (category) {
    case catalog::WidgetCategory::Container: return "container";
    case catalog::WidgetCategory::Interactive: return "interactive";
    case catalog::WidgetCategory::Graphic: return "graphic";
    case catalog::WidgetCategory::Map: return "map";
    case catalog::WidgetCategory::Misc: return "misc";
    }
    return "misc";
}

inline std::string categoryTitle(catalog::WidgetCategory category)
{
    switch (category) {
    case catalog::WidgetCategory::Container: return "контейнер";
    case catalog::WidgetCategory::Interactive: return "интерактивный";
    case catalog::WidgetCategory::Graphic: return "графический";
    case catalog::WidgetCategory::Map: return "карта";
    case catalog::WidgetCategory::Misc: return "прочее";
    }
    return "прочее";
}

inline json layerSummary(const Layer& layer, std::size_t widgets)
{
    return object({{"id", layer.id},
                   {"name", layer.name},
                   {"appli_id", layer.appliId},
                   {"context", layer.context},
                   {"width", layer.width},
                   {"height", layer.height},
                   {"widgets", widgets},
                   {"visible", layer.visible},
                   {"active", layer.active}});
}

/// The entries of the colour table as the API lists them.
inline JsonArray colorEntries(const GraphicsConfig& graphics, const std::string& filter)
{
    JsonArray out;
    for (const ColorEntry& entry : graphics.colors) {
        if (!filter.empty() && !containsIgnoreCase(entry.name, filter) && !containsIgnoreCase(std::to_string(entry.index), filter)) continue;
        out.push_back(object({{"index", entry.index},
                              {"name", entry.name},
                              {"rgb", JsonArray{entry.color.r, entry.color.g, entry.color.b}},
                              {"hex", entry.color.toHex()}}));
    }
    return out;
}

/// The entries of the font table.
inline JsonArray fontEntries(const GraphicsConfig& graphics, const std::string& filter)
{
    JsonArray out;
    for (const FontEntry& entry : graphics.fonts) {
        if (!filter.empty() && !containsIgnoreCase(entry.name, filter) && !containsIgnoreCase(std::to_string(entry.index), filter)) continue;
        out.push_back(object({{"index", entry.index},
                              {"name", entry.name},
                              {"size", entry.size},
                              {"bold", entry.bold},
                              {"italic", entry.italic},
                              {"family", entry.physicalName}}));
    }
    return out;
}

/// The entries of the line style table.
inline JsonArray lineStyleEntries(const GraphicsConfig& graphics, const std::string& filter)
{
    JsonArray out;
    for (const LineStyleEntry& entry : graphics.lineStyles) {
        if (!filter.empty() && !containsIgnoreCase(entry.name, filter) && !containsIgnoreCase(std::to_string(entry.index), filter)) continue;
        JsonArray dash;
        for (int d : entry.dash) dash.push_back(d);
        out.push_back(object({{"index", entry.index}, {"name", entry.name}, {"width", entry.width}, {"cap", entry.cap}, {"join", entry.join}, {"dash", dash}}));
    }
    return out;
}

/// The entries of the clipping table.
inline JsonArray clipEntries(const GraphicsConfig& graphics, const std::string& filter)
{
    JsonArray out;
    for (const ClipEntry& entry : graphics.clippings) {
        if (!filter.empty() && !containsIgnoreCase(entry.name, filter) && !containsIgnoreCase(std::to_string(entry.index), filter)) continue;
        out.push_back(object({{"index", entry.index}, {"name", entry.name}, {"path", entry.path}}));
    }
    return out;
}

/// The entries of the blinking table.
inline JsonArray blinkEntries(const GraphicsConfig& graphics, const std::string& filter)
{
    JsonArray out;
    for (const BlinkEntry& entry : graphics.blinkings) {
        if (!filter.empty() && !containsIgnoreCase(entry.name, filter) && !containsIgnoreCase(std::to_string(entry.index), filter)) continue;
        JsonArray scheme;
        for (int d : entry.scheme) scheme.push_back(d);
        out.push_back(object({{"index", entry.index}, {"name", entry.name}, {"scheme_ms", scheme}, {"start_visible", entry.startVisible}}));
    }
    return out;
}

/// The entries of the frequency table.
inline JsonArray frequencyEntries(const GraphicsConfig& graphics, const std::string& filter)
{
    JsonArray out;
    for (const FrequencyEntry& entry : graphics.frequencies) {
        if (!filter.empty() && !containsIgnoreCase(entry.name, filter) && !containsIgnoreCase(std::to_string(entry.index), filter)) continue;
        out.push_back(object({{"index", entry.index}, {"name", entry.name}, {"delay_ms", entry.delay}}));
    }
    return out;
}

/// The graphics table `name` (colors, fonts, line_styles, clippings, blinkings, frequencies): nullptr when there is none.
struct GraphicsTable {
    std::string name;
    std::string title;
    JsonArray entries;
    int defaultIndex{0};
    std::string example;
    std::string paramName;          // the parameter that refers to the table ("ColorIndex")
    const char* exampleType{nullptr}; // the widget type the example prefers (a graphic primitive)
};

inline std::optional<GraphicsTable> graphicsTable(const GraphicsConfig& graphics, const std::string& name, const std::string& filter = {})
{
    const auto table = [&](const char* title, JsonArray entries, int defaultIndex, const char* example, const char* paramName, const char* exampleType) {
        GraphicsTable t;
        t.name = name;
        t.title = title;
        t.entries = std::move(entries);
        t.defaultIndex = defaultIndex;
        t.example = example;
        t.paramName = paramName;
        t.exampleType = exampleType;
        return t;
    };
    if (name == "colors" || name == "colours" || name == "color") {
        return table("Цвета", colorEntries(graphics, filter), graphics.defaultColorIndex, "param.set{widget=1, name=\"ColorIndex\", value=\"red\"}", "ColorIndex", "A661_GP_RECTANGLE");
    }
    if (name == "fonts" || name == "font") {
        return table("Шрифты", fontEntries(graphics, filter), graphics.defaultFontIndex, "param.set{widget=1, name=\"Font\", value=\"t1\"}", "Font", "A661_LABEL");
    }
    if (name == "line_styles" || name == "linestyles" || name == "lineStyles" || name == "line_style") {
        return table("Стили линий", lineStyleEntries(graphics, filter), 0, "param.set{widget=1, name=\"LineStyleIndex\", value=\"dotted\"}", "LineStyleIndex", "A661_GP_LINE");
    }
    if (name == "clippings" || name == "clipping" || name == "clip") {
        return table("Клиппинги", clipEntries(graphics, filter), 0, "param.set{widget=1, name=\"ClipIndex\", value=\"Rectangle\"}", "ClipIndex", "A661_GP_RECTANGLE");
    }
    if (name == "blinkings" || name == "blinking" || name == "blink") {
        return table("Мигания", blinkEntries(graphics, filter), 0, "param.set{widget=1, name=\"BlinkingIndex\", value=\"second\"}", "BlinkingIndex", "A661_LABEL");
    }
    if (name == "frequencies" || name == "frequency") {
        return table("Частоты анимации", frequencyEntries(graphics, filter), 0, "param.set{widget=1, name=\"FreqIndex\", value=1}", "FreqIndex", "A661_GP_ARC_CIRCLE");
    }
    return std::nullopt;
}

inline std::vector<std::string> graphicsTableNames()
{
    return {"colors", "fonts", "line_styles", "clippings", "blinkings", "frequencies"};
}

/// A value of a table parameter (colour, font ...) with both forms: the index and the name.
/// Added to params.list / param.get answers as `name`, and for colours as `rgb`.
inline void addTableForms(json& out, const catalog::ParamDef& def, const std::int64_t index, const GraphicsConfig& graphics)
{
    switch (def.api) {
    case catalog::ApiType::Color:
        if (const ColorEntry* entry = graphics.color(static_cast<int>(index)); entry != nullptr) {
            out["name"] = entry->name;
            out["rgb"] = JsonArray{entry->color.r, entry->color.g, entry->color.b};
        }
        break;
    case catalog::ApiType::Font:
        if (const FontEntry* entry = graphics.font(static_cast<int>(index)); entry != nullptr) out["name"] = entry->name;
        break;
    case catalog::ApiType::LineStyle:
        for (const LineStyleEntry& entry : graphics.lineStyles) {
            if (entry.index == index) out["name"] = entry.name;
        }
        break;
    case catalog::ApiType::Clip:
        for (const ClipEntry& entry : graphics.clippings) {
            if (entry.index == index) out["name"] = entry.name;
        }
        break;
    case catalog::ApiType::Blink:
        for (const BlinkEntry& entry : graphics.blinkings) {
            if (entry.index == index) out["name"] = entry.name;
        }
        break;
    case catalog::ApiType::Frequency:
        for (const FrequencyEntry& entry : graphics.frequencies) {
            if (entry.index == index) out["name"] = entry.name;
        }
        break;
    default:
        break;
    }
}

/// Whether the parameter is an index into a graphics table (name or index in a DF).
inline bool isGraphicsIndex(const catalog::ParamDef& def)
{
    switch (def.api) {
    case catalog::ApiType::Color: case catalog::ApiType::Font: case catalog::ApiType::LineStyle:
    case catalog::ApiType::Clip: case catalog::ApiType::Blink: case catalog::ApiType::Frequency:
        return true;
    default:
        return false;
    }
}

/// The names of a graphics table (for the suggestions).
inline std::vector<std::string> graphicsNames(const GraphicsConfig& graphics, catalog::ApiType api)
{
    std::vector<std::string> out;
    switch (api) {
    case catalog::ApiType::Color:
        for (const ColorEntry& e : graphics.colors) out.push_back(e.name);
        break;
    case catalog::ApiType::Font:
        for (const FontEntry& e : graphics.fonts) out.push_back(e.name);
        break;
    case catalog::ApiType::LineStyle:
        for (const LineStyleEntry& e : graphics.lineStyles) out.push_back(e.name);
        break;
    case catalog::ApiType::Clip:
        for (const ClipEntry& e : graphics.clippings) out.push_back(e.name);
        break;
    case catalog::ApiType::Blink:
        for (const BlinkEntry& e : graphics.blinkings) out.push_back(e.name);
        break;
    case catalog::ApiType::Frequency:
        for (const FrequencyEntry& e : graphics.frequencies) out.push_back(e.name);
        break;
    default:
        break;
    }
    return out;
}

/// The table a parameter refers to, for the hint phrases ("таблица цветов: describe(\"colors\")").
inline std::string tableHint(const catalog::ParamDef& def)
{
    switch (def.api) {
    case catalog::ApiType::Color: return "таблица цветов: describe(\"colors\") или graphics.colors{}";
    case catalog::ApiType::Font: return "таблица шрифтов: describe(\"fonts\") или graphics.fonts{}";
    case catalog::ApiType::LineStyle: return "таблица стилей линий: describe(\"line_styles\")";
    case catalog::ApiType::Clip: return "таблица клиппингов: describe(\"clippings\")";
    case catalog::ApiType::Blink: return "таблица миганий: describe(\"blinkings\")";
    case catalog::ApiType::Frequency: return "таблица частот: describe(\"frequencies\")";
    default: return {};
    }
}

/// The describe() call that lists the table of a parameter.
inline std::string tableDescribeCall(const catalog::ParamDef& def)
{
    switch (def.api) {
    case catalog::ApiType::Color: return "describe(\"colors\")";
    case catalog::ApiType::Font: return "describe(\"fonts\")";
    case catalog::ApiType::LineStyle: return "describe(\"line_styles\")";
    case catalog::ApiType::Clip: return "describe(\"clippings\")";
    case catalog::ApiType::Blink: return "describe(\"blinkings\")";
    case catalog::ApiType::Frequency: return "describe(\"frequencies\")";
    default: return "describe()";
    }
}

/// The widget type that best shows a parameter: a simple graphic primitive that has it.
inline const char* representativeType(const catalog::ParamDef& def)
{
    switch (def.api) {
    case catalog::ApiType::Color: case catalog::ApiType::Clip: return "A661_GP_RECTANGLE";
    case catalog::ApiType::Font: case catalog::ApiType::Blink: return "A661_LABEL";
    case catalog::ApiType::LineStyle: return "A661_GP_LINE";
    default: return nullptr; // the order of the standard
    }
}

/// The widget types of the current supplement that can be added and have a parameter `name`,
/// at most `limit`; `total` gets the number of all of them. `prefer` (a type that has the
/// parameter) comes first, then the order of the standard.
inline std::vector<std::string> typesWithParam(const WidgetCatalog& catalog, const std::string& name, std::size_t limit = 3, std::size_t* total = nullptr,
                                               const char* prefer = nullptr)
{
    std::vector<std::string> types;
    std::size_t count = 0;
    if (prefer != nullptr && catalog.findParam(prefer, name) != nullptr) {
        ++count;
        types.push_back(prefer);
    }
    for (const catalog::WidgetDef* def : catalog.widgets()) {
        if (!def->hasRenderer || catalog.findParam(def->arincId, name) == nullptr) continue;
        if (!types.empty() && types.front() == def->arincId) continue;
        ++count;
        if (types.size() < limit) types.push_back(def->arincId);
    }
    if (total != nullptr) *total = count;
    return types;
}

/// `typesWithParam` with the representative type of the parameter first (a graphic
/// primitive for the parameters of the graphics tables), else the order of the standard.
inline std::vector<std::string> paramTypes(const WidgetCatalog& catalog, const std::string& name, std::size_t limit = 3, std::size_t* total = nullptr)
{
    std::vector<std::string> types = typesWithParam(catalog, name, 1);
    if (types.empty()) {
        if (total != nullptr) *total = 0;
        return {};
    }
    const catalog::ParamDef* pdef = catalog.findParam(types.front(), name);
    const char* prefer = pdef != nullptr ? representativeType(*pdef) : nullptr;
    return typesWithParam(catalog, name, limit, total, prefer);
}

/// The first widget of a layer (the order of the tree) that has a parameter `name`.
inline const Widget* firstWidgetWith(Layer& layer, const char* paramName)
{
    const Widget* found = nullptr;
    layer.walkWidgets([&](const Widget& w) {
        if (found == nullptr && w.find(paramName) != nullptr) found = &w;
        return found == nullptr;
    });
    return found;
}

/// The call that uses an entry of a graphics table so that it works: on the widget of the
/// shown layer that has the parameter of the table, else on a new widget of a type that has it.
/// Empty when no widget type of the supplement has the parameter (the catalogue knows no
/// LineStyleIndex): the table is read only, then.
inline std::string tableUseExample(const EditorSession& session, const GraphicsTable& table)
{
    if (table.paramName.empty()) return {};
    if (typesWithParam(session.catalog(), table.paramName, 1, nullptr, table.exampleType).empty()) return {};
    (void)0;
    // the value: the first named entry of the (maybe filtered) table, else the first index
    std::string value;
    for (const Value& e : table.entries) {
        const std::string entryName = stringOr(e, "name", "");
        if (!entryName.empty()) {
            value = "\"" + entryName + "\"";
            break;
        }
    }
    if (value.empty()) value = table.entries.empty() ? "0" : valueText(at(table.entries.front(), "index"));
    if (Layer* layer = session.defaultLayer(); layer != nullptr) {
        if (const Widget* widget = firstWidgetWith(*layer, table.paramName.c_str()); widget != nullptr) {
            return "param.set{widget=" + std::to_string(widget->id) + ", name=\"" + table.paramName + "\", value=" + value + "}";
        }
    }
    const std::vector<std::string> types = typesWithParam(session.catalog(), table.paramName, 1, nullptr, table.exampleType);
    if (types.empty()) return {};
    return "local w = widget.add{type=\"" + types.front() + "\"}\nparam.set{widget=w.data.id, name=\"" + table.paramName + "\", value=" + value + "}";
}

/// Whether the text of a graphics index parameter means an entry: a name of
/// its table or an integer index.
inline bool graphicsIndexAccepted(const std::string& text, const catalog::ParamDef& def, const GraphicsConfig& graphics)
{
    switch (def.api) {
    case catalog::ApiType::Color: return graphics.resolveColor(text).has_value();
    case catalog::ApiType::Font: return graphics.resolveFont(text).has_value();
    default: break;
    }
    for (const std::string& name : graphicsNames(graphics, def.api)) {
        if (iequals(name, text)) return true;
    }
    return parseInteger(text).has_value();
}

inline json paramJson(const Widget& widget, const Prop& prop, const WidgetCatalog& catalog, const GraphicsConfig* graphics)
{
    json out = json::object();
    const catalog::ParamDef* def = catalog.findParam(widget.type, prop.name);
    out["name"] = prop.name;
    out["raw"] = prop.raw;
    out["value"] = toJson(prop.value);
    out["type"] = def != nullptr ? std::string(displayType(*def)) : std::string("unknown");
    if (def != nullptr) {
        out["arinc_id"] = def->arincId;
        out["runtime"] = def->runtime;
        out["supplement"] = object({{"min", def->suppMin}, {"max", def->suppMax}});
        if (def->enumeratorCount > 0) {
            JsonArray allowed;
            for (std::uint8_t i = 0; i < def->enumeratorCount; ++i) allowed.push_back(def->enumerators[i].name);
            out["allowed"] = allowed;
        }
        if (graphics != nullptr && isGraphicsIndex(*def)) {
            if (auto index = get_if<std::int64_t>(&prop.value)) {
                Value resolved = object({{"index", *index}});
                addTableForms(resolved, *def, *index, *graphics);
                out["resolved"] = resolved;
            }
        }
    }
    return out;
}

inline json widgetSummary(const Layer& layer, const Widget& widget)
{
    const Widget* parent = widget.parent;
    std::int64_t index = -1;
    if (parent != nullptr) {
        for (std::size_t i = 0; i < parent->children.size(); ++i) {
            if (parent->children[i].id == widget.id) index = static_cast<std::int64_t>(i);
        }
    } else {
        for (std::size_t i = 0; i < layer.widgets.size(); ++i) {
            if (layer.widgets[i].id == widget.id) index = static_cast<std::int64_t>(i);
        }
    }
    return object({{"layer", layer.id},
                   {"id", widget.id},
                   {"name", widget.name},
                   {"type", widget.type},
                   {"parent", parent != nullptr ? json(parent->id) : json(nullptr)},
                   {"parent_name", parent != nullptr ? parent->name : std::string()},
                   {"index", index},
                   {"x", widget.posX()},
                   {"y", widget.posY()},
                   {"width", widget.find("SizeX") != nullptr ? json(widget.sizeX()) : json(nullptr)},
                   {"height", widget.find("SizeY") != nullptr ? json(widget.sizeY()) : json(nullptr)},
                   {"visible", widget.isVisible()},
                   {"enable", widget.isEnabled()},
                   {"path", widget.path()},
                   {"children", widget.children.size()}});
}

inline json widgetTree(const Layer& layer, const Widget& widget)
{
    json out = widgetSummary(layer, widget);
    JsonArray children;
    for (const Widget& child : widget.children) children.push_back(widgetTree(layer, child));
    out["children"] = children;
    return out;
}

// ---------------------------------------------------------------------------
// bounds (AABB) of the widgets
// ---------------------------------------------------------------------------

/// Axis-aligned box in layer units (1/100 mm): the left top corner and the size.
/// `empty`: the widget takes no place (no frame, no points, no children).
struct Bounds {
    std::int64_t x{0};
    std::int64_t y{0};
    std::int64_t w{0};
    std::int64_t h{0};
    bool empty{true};

    [[nodiscard]] std::int64_t right() const { return x + w; }
    [[nodiscard]] std::int64_t bottom() const { return y + h; }

    /// Grows to hold a point.
    void addPoint(std::int64_t px, std::int64_t py)
    {
        if (empty) {
            x = px;
            y = py;
            w = 0;
            h = 0;
            empty = false;
            return;
        }
        const std::int64_t x2 = std::max(right(), px);
        const std::int64_t y2 = std::max(bottom(), py);
        x = std::min(x, px);
        y = std::min(y, py);
        w = x2 - x;
        h = y2 - y;
    }

    /// Grows to hold the box (px, py, pw, ph).
    void unite(std::int64_t px, std::int64_t py, std::int64_t pw, std::int64_t ph)
    {
        addPoint(px, py);
        addPoint(px + pw, py + ph);
    }

    [[nodiscard]] bool contains(std::int64_t px, std::int64_t py) const
    {
        return !empty && px >= x && px <= right() && py >= y && py <= bottom();
    }

    /// Distance from a point to the box (0 inside).
    [[nodiscard]] double distance(std::int64_t px, std::int64_t py) const
    {
        const auto dx = std::max<std::int64_t>({x - px, px - right(), 0});
        const auto dy = std::max<std::int64_t>({y - py, py - bottom(), 0});
        return std::sqrt(static_cast<double>(dx) * dx + static_cast<double>(dy) * dy);
    }
};

/// Offset of a widget in the coordinates of its parent: PosX/PosY, else X/Y
/// (the items of a map), else the origin of the parent.
inline void widgetOffset(const Widget& w, std::int64_t& x, std::int64_t& y)
{
    x = w.find("PosX") != nullptr ? w.posX() : w.integer("X", 0);
    y = w.find("PosY") != nullptr ? w.posY() : w.integer("Y", 0);
}

/// Depth of a widget in the tree: 0 for the widgets of the layer.
inline std::int64_t depthOf(const Widget& w)
{
    std::int64_t depth = 0;
    for (const Widget* p = w.parent; p != nullptr; p = p->parent) ++depth;
    return depth;
}

inline std::size_t descendantCount(const Widget& w)
{
    std::size_t count = w.children.size();
    for (const Widget& child : w.children) count += descendantCount(child);
    return count;
}

/// The box the widget itself draws in, in the coordinates of its parent. A
/// graphic primitive is bounded by its points; a widget with a frame takes
/// its SizeX/SizeY or the size the renderer gives its type. Empty for a
/// widget that draws nothing by itself (a connector, a data scaling, a bare
/// container).
inline Bounds ownBounds(const WidgetCatalog& catalog, const Widget& w)
{
    Bounds b;
    if (w.type.starts_with("A661_GP_")) {
        const auto point = [&](const char* xName, std::int64_t xFallback, const char* yName, std::int64_t yFallback) {
            b.addPoint(w.integer(xName, xFallback), w.integer(yName, yFallback));
        };
        if (w.type == "A661_GP_LINE") {
            point("PosXStart", 0, "PosYStart", 0);
            point("PosXEnd", 0, "PosYEnd", 0);
        } else if (w.type == "A661_GP_LINE_POLAR") {
            // the line leaves its start at RotationAngle (counter-clockwise on the screen)
            const double radians = w.real("RotationAngle", 0.0) * std::numbers::pi / 180.0;
            const double length = static_cast<double>(w.integer("LineLength", 1000));
            const double x1 = static_cast<double>(w.integer("PosXStart", 0));
            const double y1 = static_cast<double>(w.integer("PosYStart", 0));
            const double x2 = x1 + length * std::cos(radians);
            const double y2 = y1 - length * std::sin(radians);
            b.addPoint(static_cast<std::int64_t>(std::floor(std::min(x1, x2))), static_cast<std::int64_t>(std::floor(std::min(y1, y2))));
            b.addPoint(static_cast<std::int64_t>(std::ceil(std::max(x1, x2))), static_cast<std::int64_t>(std::ceil(std::max(y1, y2))));
        } else if (w.type == "A661_GP_TRIANGLE") {
            point("PosX", 0, "PosY", 0);
            point("PosX2", w.posX(), "PosY2", w.posY());
            point("PosX3", w.posX(), "PosY3", w.posY());
        } else if (w.type == "A661_GP_ARC_CIRCLE") {
            const std::int64_t radius = std::max(w.integer("Radius", 1000), std::int64_t{0});
            b.unite(w.posX() - radius, w.posY() - radius, 2 * radius, 2 * radius);
        } else if (w.type == "A661_GP_CROWN") {
            const std::int64_t outer = std::max(w.integer("OuterRadius", 1000), std::int64_t{0});
            b.unite(w.posX() - outer, w.posY() - outer, 2 * outer, 2 * outer);
        } else if (w.type == "A661_GP_ARC_ELLIPSE" || w.type == "A661_GP_RECTANGLE") {
            b.unite(w.posX(), w.posY(), w.integer("SizeX", 1000), w.integer("SizeY", 1000));
        } else if (w.type == "A661_GP_POLYLINE") {
            if (const Prop* v = w.find("Vertices")) {
                if (const auto* ints = get_if<std::vector<std::int64_t>>(&v->value)) {
                    for (std::size_t i = 0; i + 1 < ints->size(); i += 2) b.addPoint((*ints)[i], (*ints)[i + 1]);
                } else if (const auto* doubles = get_if<std::vector<double>>(&v->value)) {
                    for (std::size_t i = 0; i + 1 < doubles->size(); i += 2) {
                        b.addPoint(static_cast<std::int64_t>((*doubles)[i]), static_cast<std::int64_t>((*doubles)[i + 1]));
                    }
                }
            }
        }
        return b;
    }
    // a frame when the type has one, even when the instance keeps the default position
    if (catalog.findParam(w.type, "PosX") == nullptr && catalog.findParam(w.type, "X") == nullptr) return b;
    std::int64_t ox = 0;
    std::int64_t oy = 0;
    widgetOffset(w, ox, oy);
    const Extent extent = effectiveExtent(w);
    b.unite(ox, oy, extent.w, extent.h);
    return b;
}

/// Sum of the offsets of the ancestors of the widget: where the coordinates
/// of its parent lie in the layer.
inline void ancestorsOffset(const Widget& w, std::int64_t& x, std::int64_t& y)
{
    x = 0;
    y = 0;
    for (const Widget* p = w.parent; p != nullptr; p = p->parent) {
        std::int64_t ox = 0;
        std::int64_t oy = 0;
        widgetOffset(*p, ox, oy);
        x += ox;
        y += oy;
    }
}

/// The box of the widget with all its descendants, in the coordinates of its
/// parent.
inline Bounds widgetBoundsInParent(const WidgetCatalog& catalog, const Widget& w)
{
    Bounds b = ownBounds(catalog, w);
    for (const Widget& child : w.children) {
        const Bounds box = widgetBoundsInParent(catalog, child);
        if (box.empty) continue;
        std::int64_t ox = 0;
        std::int64_t oy = 0;
        widgetOffset(w, ox, oy);
        b.unite(box.x + ox, box.y + oy, box.w, box.h);
    }
    return b;
}

/// The box of the widget with all its descendants, in the coordinates of the
/// layer: what the widget occupies, whatever draws it.
inline Bounds widgetBounds(const WidgetCatalog& catalog, const Widget& w)
{
    Bounds b = widgetBoundsInParent(catalog, w);
    std::int64_t ox = 0;
    std::int64_t oy = 0;
    ancestorsOffset(w, ox, oy);
    b.x += ox;
    b.y += oy;
    return b;
}

/// The frame of the widget itself (no children) in the coordinates of the layer.
inline Bounds ownLayerBounds(const WidgetCatalog& catalog, const Widget& w)
{
    Bounds b = ownBounds(catalog, w);
    std::int64_t ox = 0;
    std::int64_t oy = 0;
    ancestorsOffset(w, ox, oy);
    b.x += ox;
    b.y += oy;
    return b;
}

inline json boxJson(const Bounds& b)
{
    return object({{"x", b.x}, {"y", b.y}, {"width", b.w}, {"height", b.h}, {"x2", b.right()}, {"y2", b.bottom()}, {"empty", b.empty}});
}

/// The answer of widget.aabb.
inline CommandResult aabbResult(const WidgetCatalog& catalog, const Layer& layer, const Widget& w)
{
    const Bounds box = widgetBounds(catalog, w);
    const bool inside = box.empty || (box.x >= 0 && box.y >= 0 && box.right() <= layer.width && box.bottom() <= layer.height);
    const std::string who = std::to_string(w.id) + " (" + w.name + ")";
    CommandResult r = CommandResult::success(object({{"layer", layer.id},
                                                     {"id", w.id},
                                                     {"name", w.name},
                                                     {"type", w.type},
                                                     {"parent", w.parent != nullptr ? json(w.parent->id) : json(nullptr)},
                                                     {"x", box.x},
                                                     {"y", box.y},
                                                     {"width", box.w},
                                                     {"height", box.h},
                                                     {"x2", box.right()},
                                                     {"y2", box.bottom()},
                                                     {"own", boxJson(ownLayerBounds(catalog, w))},
                                                     {"empty", box.empty},
                                                     {"inside_layer", inside},
                                                     {"children", descendantCount(w)}}),
                                                box.empty ? "виджет " + who + " не занимает места на слое"
                                                          : "AABB виджета " + who + ": " + std::to_string(box.x) + ", " + std::to_string(box.y) + " — " +
                                                                std::to_string(box.right()) + ", " + std::to_string(box.bottom()) + " (" + std::to_string(box.w) +
                                                                " × " + std::to_string(box.h) + ")" + (inside ? "" : "; выходит за границы слоя"));
    if (box.empty) {
        r.next.push_back({"widgets.at_point{x=1000, y=1000}", "виджеты в точке"});
        return r;
    }
    r.next.push_back({"widgets.at_point{x=" + std::to_string(box.x + box.w / 2) + ", y=" + std::to_string(box.y + box.h / 2) + "}", "щуп в центре границ"});
    r.next.push_back({"widget.get{widget=" + std::to_string(w.id) + "}", "параметры виджета"});
    return r;
}

/// Parameter definition as describe()/params.list return it.
inline json paramDefJson(const catalog::ParamDef& def, const char* widgetType)
{
    json out = json::object();
    out["name"] = def.name;
    out["arinc_id"] = def.arincId;
    out["type"] = std::string(displayType(def));
    out["wire_type"] = std::string(catalog::wireTypeName(def.type));
    out["api"] = std::string(catalog::apiTypeName(def.api));
    out["runtime"] = def.runtime;
    out["event"] = def.event;
    out["supplement"] = object({{"min", def.suppMin}, {"max", def.suppMax}});
    if (def.enumeratorCount > 0) {
        JsonArray allowed;
        for (std::uint8_t i = 0; i < def.enumeratorCount; ++i) allowed.push_back(def.enumerators[i].name);
        out["allowed"] = allowed;
    }
    if (isGraphicsIndex(def)) out["table"] = tableHint(def);
    if (def.maxLength != nullptr && def.maxLength[0] != '\0') out["max_length_param"] = def.maxLength;
    std::string exampleValue = "0";
    if (def.enumeratorCount > 0) exampleValue = def.enumerators[0].name;
    else if (displayType(def) == "String") exampleValue = "\"text\"";
    else if (displayType(def) == "Float" || displayType(def) == "Double") exampleValue = "1.5";
    else if (def.api == catalog::ApiType::Color) exampleValue = "\"red\"";
    else if (def.api == catalog::ApiType::Font) exampleValue = "\"t1\"";
    // the example works on any DF: it creates the widget it needs
    const std::string type = widgetType != nullptr ? std::string(widgetType) : "A661_PUSH_BUTTON";
    out["example"] = "local w = widget.add{type=\"" + type + "\"}\nparam.set{widget=w.data.id, name=\"" + def.name + "\", value=" + exampleValue + "}";
    if (widgetType != nullptr) out["widget"] = widgetType;
    return out;
}

/// The failure for a parameter that the widget type does not have (`suggests`: the close
/// parameter names of the type; `hint`: how to list them). A parameter that other types have
/// (ColorIndex, Font, ...) names those types and shows a call that works.
inline CommandResult paramMissing(const WidgetCatalog& catalog, const std::string& widgetType, const std::string& name,
                                  const std::vector<std::string>& suggests, const std::string& hint)
{
    std::size_t total = 0;
    const std::vector<std::string> types = paramTypes(catalog, name, 3, &total);
    const catalog::ParamDef* pdef = types.empty() ? nullptr : catalog.findParam(types.front(), name);
    std::string message = "у виджета " + widgetType + " нет параметра '" + name + "'";
    if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
    CommandResult r = CommandResult::failure("NOT_FOUND", message, hint, suggests);
    if (types.empty() || pdef == nullptr) return r;
    r.message += "; параметр есть у " + joinNames(types) + (total > types.size() ? " (всего " + std::to_string(total) + " типов)" : "");
    r.hint += "; параметр '" + name + "' есть у " + joinNames(types) + ": describe(\"" + types.front() + "." + name + "\")";
    r.next.push_back({"describe(\"" + types.front() + "." + name + "\")", "описание параметра"});
    if (pdef != nullptr) r.next.push_back({stringOr(paramDefJson(*pdef, types.front().c_str()), "example", ""), "добавить виджет типа, у которого есть этот параметр"});
    return r;
}

inline json widgetDefJson(const WidgetCatalog& catalog, const catalog::WidgetDef& def)
{
    json out = json::object();
    out["kind"] = "widget";
    out["name"] = def.arincId;
    out["hex_id"] = arinc661::hex(def.hexId);
    out["category"] = categoryName(def.category);
    out["category_title"] = categoryTitle(def.category);
    out["container"] = def.container;
    out["supplement"] = object({{"min", def.suppMin}, {"max", def.suppMax}});
    out["available"] = catalog.exists(def.arincId);
    out["default_name"] = camelCase(def.arincId);
    JsonArray params;
    for (const catalog::ParamDef* p : catalog.params(def.arincId)) params.push_back(paramDefJson(*p, def.arincId));
    out["params"] = params;
    JsonArray messages;
    for (const catalog::MessageDef* m : catalog.messages(def.arincId)) {
        JsonArray parts;
        for (std::uint8_t i = 0; i < m->partCount; ++i) parts.push_back(m->parts[i]);
        messages.push_back(object({{"name", m->arincId},
                                   {"hex_id", arinc661::hex(m->hexId)},
                                   {"parts", parts},
                                   {"supplement", object({{"min", m->suppMin}, {"max", m->suppMax}})}}));
    }
    out["messages"] = messages;
    JsonArray events;
    for (const catalog::EventDef* e : catalog.events(def.arincId)) {
        events.push_back(object({{"name", e->arincId}, {"hex_id", arinc661::hex(e->hexId)}, {"params", e->paramCount}}));
    }
    out["events"] = events;
    out["example"] = "widget.add{type=\"" + std::string(def.arincId) + "\"}";
    return out;
}

/// The keys every widget answer carries (widget.get, widget.add ...).
inline std::vector<ResultKey> widgetKeys(bool withParams)
{
    std::vector<ResultKey> keys = {key("layer", kInteger, "слой"), key("id", kInteger, "идентификатор"), key("name", kString, "имя"),
                                   key("type", kString, "тип ARINC 661"), key("parent", kInteger, "id контейнера (нет ключа: корень слоя)", true),
                                   key("parent_name", kString, "имя контейнера"), key("index", kInteger, "место в списке родителя"),
                                   key("x", kInteger, "PosX"), key("y", kInteger, "PosY"), key("width", kInteger, "SizeX (нет ключа: у типа нет параметра)", true),
                                   key("height", kInteger, "SizeY (нет ключа: у типа нет параметра)", true), key("visible", kBoolean, "Visible"),
                                   key("enable", kBoolean, "Enable"), key("path", kString, "путь идентификаторов от корня слоя"),
                                   key("children", kInteger, "число детей")};
    if (withParams) keys.push_back(key("params", kArray, "параметры: [{name, raw, value, type, allowed?, name?, rgb?}]"));
    return keys;
}

inline std::vector<ResultKey> historyKeys()
{
    return {key("position", kInteger, "сколько записей применено"), key("current", kInteger, "индекс текущей записи (нет ключа: в начале)", true),
            key("modified", kBoolean, "есть несохранённые изменения"), key("can_undo", kBoolean, "undo() возможен"),
            key("can_redo", kBoolean, "redo() возможен")};
}

inline std::vector<ResultKey> documentKeys()
{
    return {key("name", kString, "имя DF"), key("file", kString, "файл (нет ключа: не сохранён)", true), key("layers", kArray, "идентификаторы слоёв"),
            key("shown_layer", kInteger, "показанный слой (его берут команды без layer)"), key("modified", kBoolean, "есть несохранённые изменения"),
            key("new", kBoolean, "создан df.new и не сохранён"), key("history", kObject, "история: entries, position, current, modified, can_undo, can_redo")};
}

inline std::vector<ResultKey> layerSummaryKeys()
{
    return {key("id", kInteger, "идентификатор"), key("name", kString, "имя слоя"), key("appli_id", kInteger, "приложение"),
            key("context", kInteger, "номер контекста"), key("width", kInteger, "ширина, 1/100 мм"), key("height", kInteger, "высота, 1/100 мм"),
            key("widgets", kInteger, "число виджетов"), key("visible", kBoolean, "видим"), key("active", kBoolean, "активен")};
}

/// The first lines of a script, for the description of its history entry.
inline std::string scriptHead(const std::string& source)
{
    std::istringstream lines(source);
    std::string line;
    std::string out;
    int count = 0;
    while (std::getline(lines, line) && count < 3) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string_view trimmed = trim(line);
        if (trimmed.empty()) continue;
        if (!out.empty()) out += " / ";
        std::string part(trimmed.substr(0, 60));
        if (trimmed.size() > 60) part += "…";
        out += part;
        ++count;
    }
    return out.empty() ? std::string("(пусто)") : out;
}

/// A describing error for a value that does not fit a parameter.
inline CommandResult badValue(const std::string& widgetType, const catalog::ParamDef& def, const std::string& text,
                              const GraphicsConfig* graphics = nullptr)
{
    std::vector<std::string> names;
    for (std::uint8_t i = 0; i < def.enumeratorCount; ++i) names.push_back(def.enumerators[i].name);
    std::string allowed;
    if (!names.empty()) {
        allowed = joinNames(names);
    } else if (isGraphicsIndex(def) && graphics != nullptr) {
        const std::vector<std::string> table = graphicsNames(*graphics, def.api);
        allowed = "имя из таблицы или индекс; " + tableHint(def);
        std::vector<std::string> suggests = closest(text, table, 3, 40.0);
        std::string message = "значение '" + text + "' не подходит для параметра " + def.name + " виджета " + widgetType + " (" +
                              std::string(displayType(def)) + ")";
        if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
        CommandResult r = CommandResult::failure("BAD_VALUE", message, allowed, suggests);
        r.next.push_back({tableDescribeCall(def), "имена и индексы таблицы"});
        r.next.push_back({"describe(\"" + widgetType + "." + def.name + "\")", "описание параметра"});
        return r;
    } else if (isIntegerType(def.type) || def.type == catalog::WireType::Bool) {
        allowed = "целое число (тип " + std::string(displayType(def)) + ")";
    } else if (def.type == catalog::WireType::Float) {
        allowed = "дробное число (тип " + std::string(displayType(def)) + ")";
    } else if (def.type == catalog::WireType::String) {
        allowed = "строка (тип String)";
    } else {
        allowed = "значение типа " + std::string(displayType(def));
    }
    std::vector<std::string> suggests = names.empty() ? std::vector<std::string>{} : closest(text, names, 3, 45.0);
    std::string message = "значение '" + text + "' не подходит для параметра " + def.name + " виджета " + widgetType + " (" +
                          std::string(displayType(def)) + ")";
    if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
    CommandResult r = CommandResult::failure("BAD_VALUE", message, "допустимые значения: " + allowed, suggests);
    r.next.push_back({"describe(\"" + widgetType + "." + def.name + "\")", "описание параметра"});
    return r;
}

/// Checks a parameter text against the catalogue (and the graphics tables)
/// before anything changes; a failure when it does not fit.
inline std::optional<CommandResult> checkParamText(const std::string& widgetType, const catalog::ParamDef& def, const std::string& text,
                                                    const GraphicsConfig* graphics = nullptr)
{
    if (def.enumeratorCount > 0) {
        if (!enumeratorValue(def, text).has_value() && !parseInteger(text).has_value()) return badValue(widgetType, def, text, graphics);
        return std::nullopt;
    }
    if (isGraphicsIndex(def)) {
        if (graphics != nullptr ? graphicsIndexAccepted(text, def, *graphics) : parseInteger(text).has_value()) return std::nullopt;
        return badValue(widgetType, def, text, graphics);
    }
    switch (def.type) {
    case catalog::WireType::Bool:
        if (!parseBool(text).has_value()) return badValue(widgetType, def, text, graphics);
        break;
    case catalog::WireType::UChar: case catalog::WireType::Char:
    case catalog::WireType::Short: case catalog::WireType::UShort:
    case catalog::WireType::Long: case catalog::WireType::ULong:
    case catalog::WireType::LongLong:
        if (!parseInteger(text).has_value()) return badValue(widgetType, def, text, graphics);
        break;
    case catalog::WireType::Float:
        if (!parseReal(text).has_value()) return badValue(widgetType, def, text, graphics);
        break;
    default: break;
    }
    return std::nullopt;
}

/// The index a graphics parameter means: the parsed value, else its text
/// resolved against the table (a widget created by the editor holds the
/// default colour as text only).
inline std::optional<std::int64_t> resolvedIndex(const Prop& prop, const catalog::ParamDef& def, const GraphicsConfig& graphics)
{
    if (auto i = get_if<std::int64_t>(&prop.value)) return *i;
    if (prop.raw.empty()) return std::nullopt;
    switch (def.api) {
    case catalog::ApiType::Color: return graphics.resolveColor(prop.raw);
    case catalog::ApiType::Font: return graphics.resolveFont(prop.raw);
    default: return parseInteger(prop.raw);
    }
}

/// The position-like parameters of a widget type ("PosXStart", "PosX2" ...), for the warning about x/y.
inline std::vector<std::string> positionParams(const WidgetCatalog& catalog, const std::string& type, char axis)
{
    std::vector<std::string> out;
    const std::string needle = std::string("Pos") + axis;
    for (const catalog::ParamDef* p : catalog.params(type)) {
        if (std::string_view(p->name).starts_with(needle)) out.push_back(p->name);
    }
    return out;
}

/// Warns that `x`/`y` do not apply to a widget type without PosX/PosY.
inline void warnPosition(CommandResult& r, const WidgetCatalog& catalog, const std::string& type, bool hasX, bool hasY)
{
    const auto warn = [&](const char* arg, char axis) {
        const std::vector<std::string> positions = positionParams(catalog, type, axis);
        std::string message = "тип " + type + " не имеет параметра Pos" + std::string(1, axis) + ": аргумент " + arg + " не применён";
        std::string correct;
        if (!positions.empty()) {
            correct = positions.front();
            message += "; у типа есть " + joinNames(positions) + " — задайте их в params или param.set";
        } else {
            message += "; положение этого типа задаёт контейнер";
        }
        r.warn(arg, message, correct, positions);
    };
    if (hasX) warn("x", 'X');
    if (hasY) warn("y", 'Y');
}

/// Sets parameters of a widget from the `params` object; a failure when one does not fit.
inline std::optional<CommandResult> applyParams(Widget& widget, const Value& params, const CdsDefinition& def)
{
    if (params.is_null()) return std::nullopt;
    if (!params.is_object()) {
        return CommandResult::failure("BAD_PARAM", "параметр params должен быть объектом {имя = значение}",
                                      "пример: params={LabelString=\"OK\", PosX=1000}");
    }
    const WidgetCatalog& catalog = def.widgets();
    for (auto it = params.begin(); it != params.end(); ++it) {
        const std::string name(it.key());
        const catalog::ParamDef* pdef = catalog.findParam(widget.type, name);
        if (pdef == nullptr) {
            std::vector<std::string> names;
            for (const catalog::ParamDef* p : catalog.params(widget.type)) names.push_back(p->name);
            std::vector<std::string> suggests = closest(name, names, 3, 50.0);
            CommandResult r = paramMissing(catalog, widget.type, name, suggests, "параметры типа: describe(\"" + widget.type + "\")");
            r.next.push_back({"describe(\"" + widget.type + "\")", "параметры типа виджета"});
            return r;
        }
        const std::string text = valueText(it.value());
        if (auto bad = checkParamText(widget.type, *pdef, text, &def.graphics); bad.has_value()) return *bad;
        std::string error;
        if (!widget.setFromText(name, text, catalog, &def.graphics, &error)) {
            return badValue(widget.type, *pdef, text, &def.graphics);
        }
    }
    return std::nullopt;
}

inline const char* kBase64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

inline std::string base64Encode(const std::string& bytes)
{
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    std::size_t i = 0;
    while (i + 2 < bytes.size()) {
        const std::uint32_t n = (static_cast<std::uint8_t>(bytes[i]) << 16) | (static_cast<std::uint8_t>(bytes[i + 1]) << 8) |
                                static_cast<std::uint8_t>(bytes[i + 2]);
        out.push_back(kBase64[(n >> 18) & 63]);
        out.push_back(kBase64[(n >> 12) & 63]);
        out.push_back(kBase64[(n >> 6) & 63]);
        out.push_back(kBase64[n & 63]);
        i += 3;
    }
    if (i + 1 == bytes.size()) {
        const std::uint32_t n = static_cast<std::uint8_t>(bytes[i]) << 16;
        out.push_back(kBase64[(n >> 18) & 63]);
        out.push_back(kBase64[(n >> 12) & 63]);
        out.push_back('=');
        out.push_back('=');
    } else if (i + 2 == bytes.size()) {
        const std::uint32_t n = (static_cast<std::uint8_t>(bytes[i]) << 16) | static_cast<std::uint8_t>(bytes[i + 1]) << 8;
        out.push_back(kBase64[(n >> 18) & 63]);
        out.push_back(kBase64[(n >> 12) & 63]);
        out.push_back(kBase64[(n >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

} // namespace arinc661::editor::commands_internal
