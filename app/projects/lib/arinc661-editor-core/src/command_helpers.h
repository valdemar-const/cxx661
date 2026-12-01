// Shared pieces of the builtin commands (internal to the library).
#pragma once

#include <cstdint>
#include <functional>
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

inline json paramJson(const Widget& widget, const Prop& prop, const WidgetCatalog& catalog)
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
    if (def.maxLength != nullptr && def.maxLength[0] != '\0') out["max_length_param"] = def.maxLength;
    std::string exampleValue = "0";
    if (def.enumeratorCount > 0) exampleValue = def.enumerators[0].name;
    else if (displayType(def) == "String") exampleValue = "\"text\"";
    else if (displayType(def) == "Float" || displayType(def) == "Double") exampleValue = "1.5";
    out["example"] = std::string("param.set{layer=1, widget=2, name=\"") + def.name + "\", value=" + exampleValue + "}";
    if (widgetType != nullptr) out["widget"] = widgetType;
    return out;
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
    out["example"] = "widget.add{layer=1, type=\"" + std::string(def.arincId) + "\"}";
    return out;
}

/// The first lines of a script, for the description of its history entry.
inline std::string scriptHead(const std::string& source)
{
    std::string out;
    std::istringstream lines(source);
    std::string line;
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
inline CommandResult badValue(const std::string& widgetType, const catalog::ParamDef& def, const std::string& text)
{
    std::vector<std::string> names;
    for (std::uint8_t i = 0; i < def.enumeratorCount; ++i) names.push_back(def.enumerators[i].name);
    std::string allowed;
    if (!names.empty()) {
        allowed = joinNames(names);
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
            std::string message = "у виджета " + widget.type + " нет параметра '" + name + "'";
            if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
            CommandResult r = CommandResult::failure("NOT_FOUND", message, "параметры типа: describe(\"" + widget.type + "\")", suggests);
            r.next.push_back({"describe(\"" + widget.type + "\")", "параметры типа виджета"});
            return r;
        }
        const std::string text = valueText(it.value());
        std::string error;
        if (!widget.setFromText(name, text, catalog, &def.graphics, &error)) {
            return badValue(widget.type, *pdef, text);
        }
    }
    return std::nullopt;
}

/// Checks a parameter text against the catalogue before anything changes.
inline std::optional<CommandResult> checkParamText(const std::string& widgetType, const catalog::ParamDef& def,
                                                    const std::string& text)
{
    if (def.enumeratorCount > 0) {
        if (!enumeratorValue(def, text).has_value() && !parseInteger(text).has_value()) return badValue(widgetType, def, text);
        return std::nullopt;
    }
    switch (def.type) {
    case catalog::WireType::Bool:
        if (!parseBool(text).has_value()) return badValue(widgetType, def, text);
        break;
    case catalog::WireType::UChar: case catalog::WireType::Char:
    case catalog::WireType::Short: case catalog::WireType::UShort:
    case catalog::WireType::Long: case catalog::WireType::ULong:
    case catalog::WireType::LongLong:
        if (!parseInteger(text).has_value()) return badValue(widgetType, def, text);
        break;
    case catalog::WireType::Float:
        if (!parseReal(text).has_value()) return badValue(widgetType, def, text);
        break;
    default: break;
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
        const std::uint32_t n = (static_cast<std::uint8_t>(bytes[i]) << 16) | (static_cast<std::uint8_t>(bytes[i + 1]) << 8);
        out.push_back(kBase64[(n >> 18) & 63]);
        out.push_back(kBase64[(n >> 12) & 63]);
        out.push_back(kBase64[(n >> 6) & 63]);
        out.push_back('=');
    }
    return out;
}

} // namespace arinc661::editor::commands_internal
