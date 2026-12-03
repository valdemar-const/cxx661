#include "arinc661/core/definition_loader.h"

#include <pugixml.hpp>

#include <algorithm>
#include <fstream>
#include <sstream>

#include "arinc661/core/logging.h"

namespace arinc661 {

namespace {

using catalog::ParamDef;
using catalog::WireType;

std::string attr(const pugi::xml_node& node, const char* name)
{
    return node.attribute(name).as_string();
}

bool isIntegerArray(WireType type)
{
    return type == WireType::BoolArray || type == WireType::UShortArray || type == WireType::LongArray ||
           type == WireType::LongLongArray;
}

/// Known enumerators of files the catalogue does not describe (symbols).
std::optional<std::int64_t> looseEnumerator(std::string_view text)
{
    static const std::pair<std::string_view, std::int64_t> table[] = {
        {"A661_TRUE", 1},          {"A661_FALSE", 0},         {"A661_SELECTED", 1},       {"A661_UNSELECTED", 0},
        {"A661_LEFT", 0x13},       {"A661_RIGHT", 0x14},      {"A661_CENTER", 0x15},      {"A661_TOP", 0x11},
        {"A661_BOTTOM", 0x12},     {"A661_UP", 0x19},         {"A661_DOWN", 0x1A},        {"A661_TOP_LEFT", 0x34},
        {"A661_TOP_RIGHT", 0x35},  {"A661_BOTTOM_LEFT", 0x31}, {"A661_BOTTOM_RIGHT", 0x32}, {"A661_TOP_CENTER", 0x33},
        {"A661_BOTTOM_CENTER", 0x30}, {"A661_OPEN_UP", 0x16}, {"A661_OPEN_CENTERED", 0x17}, {"A661_OPEN_DOWN", 0x18},
        {"A661_COMPLETED", 1},     {"A661_ABORTED", 2},       {"A661_EDB_CHANGE_CONFIRMED", 0}, {"A661_EDB_ALL_CHANGE", 1},
        {"A661_EDB_OPEN_CLOSE", 2}, {"A661_NOT_CLAMPED", 0}, {"A661_BOTH_CLAMPED", 1},  {"A661_CLOCKWISE", 0},
        {"A661_COUNTER_CLOCKWISE", 1},
    };
    for (const auto& [name, value] : table) {
        if (iequals(name, text)) return value;
    }
    return std::nullopt;
}

} // namespace

PropValue parseLoose(std::string_view text)
{
    text = trim(text);
    if (text.empty()) return std::string();
    if (auto value = looseEnumerator(text)) return *value;
    if (auto value = parseInteger(text)) return *value;
    if (auto value = parseReal(text)) return *value;
    return std::string(text);
}

std::string xmlEscape(std::string_view text)
{
    std::string out;
    out.reserve(text.size());
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += c; break;
        }
    }
    return out;
}

// --- model nodes ---------------------------------------------------------------

namespace {

/// Parses an <arrayprop>: entries according to the parameter type.
PropValue parseArray(const pugi::xml_node& node, const ParamDef* def)
{
    std::vector<std::string> entries;
    std::vector<std::int64_t> pairs;
    std::vector<StructValue> cells;
    const WireType type = def != nullptr ? def->type : WireType::Void;
    const auto element = [&](std::string_view text) -> std::int64_t {
        if (def != nullptr) {
            if (PropValue value = parseValue(*def, text); auto i = get_if<std::int64_t>(&value)) return *i;
        }
        return parseInteger(text).value_or(0);
    };
    bool numeric = true;
    for (const pugi::xml_node child : node.children()) {
        const std::string kind = child.name();
        if (kind == "entry") {
            const std::string value = attr(child, "value");
            numeric = numeric && parseInteger(value).has_value();
            entries.push_back(value);
        } else if (kind == "xyentry") {
            pairs.push_back(element(attr(child, "x")));
            pairs.push_back(element(attr(child, "y")));
        } else if (kind == "structentry") {
            StructValue cell;
            for (const pugi::xml_node field : child.children()) {
                const std::string fieldKind = field.name();
                if (fieldKind == "field") {
                    cell.fields.emplace_back(attr(field, "name"), parseLoose(attr(field, "value")));
                } else if (fieldKind == "arrayfield") {
                    std::vector<std::int64_t> values;
                    for (const pugi::xml_node entry : field.children("entry")) {
                        values.push_back(parseInteger(attr(entry, "value")).value_or(0));
                    }
                    cell.fields.emplace_back(attr(field, "name"), std::move(values));
                }
            }
            cells.push_back(std::move(cell));
        }
    }
    if (!pairs.empty()) return pairs;
    if (!cells.empty()) return cells;
    const bool asStrings = type == WireType::StringArray || (def == nullptr && !numeric);
    if (asStrings) return entries;
    std::vector<std::int64_t> ints;
    for (const auto& entry : entries) ints.push_back(element(entry));
    return ints;
}

/// Parses a <structprop>: named fields.
PropValue parseStruct(const pugi::xml_node& node)
{
    StructValue value;
    for (const pugi::xml_node child : node.children()) {
        const std::string kind = child.name();
        if (kind == "field") {
            value.fields.emplace_back(attr(child, "name"), parseLoose(attr(child, "value")));
        } else if (kind == "structfield") {
            value.fields.emplace_back(attr(child, "name"), parseStruct(child));
        } else if (kind == "arrayfield") {
            value.fields.emplace_back(attr(child, "name"), parseArray(child, nullptr));
        }
    }
    return value;
}

/// Parses a <model> element (props, array props, struct props).
void parseModel(const pugi::xml_node& model, const std::string& type, std::vector<Prop>& props,
                const WidgetCatalog& catalog, const GraphicsConfig* graphics, LoadResult& result, const std::string& where)
{
    for (const pugi::xml_node child : model.children()) {
        const std::string kind = child.name();
        if (kind == "prop") {
            const std::string name = attr(child, "name");
            const std::string value = attr(child, "value");
            const ParamDef* def = catalog.findParam(type, name);
            PropValue parsed;
            if (def != nullptr) {
                parsed = parseValue(*def, value, graphics);
                if (holds_alternative<std::monostate>(parsed)) {
                    result.warning(where + ": value '" + value + "' does not fit parameter " + name + " of " + type);
                }
            } else {
                parsed = std::string(value);
                if (catalog.exists(type) && name != "WidgetIdent" && name != "WidgetType" && name != "ParentIdent") {
                    result.warning(where + ": unknown parameter " + name + " for " + type);
                }
            }
            props.push_back(Prop{name, value, std::move(parsed)});
        } else if (kind == "arrayprop") {
            const std::string name = attr(child, "name");
            const ParamDef* def = catalog.findParam(type, name);
            props.push_back(Prop{name, "", parseArray(child, def)});
        } else if (kind == "structprop") {
            const std::string name = attr(child, "name");
            props.push_back(Prop{name, "", parseStruct(child)});
        }
    }
}

/// Raw XML of an element, kept for the round trip of extensions.
std::string rawXml(const pugi::xml_node& node)
{
    std::ostringstream out;
    node.print(out, "   ", pugi::format_default, pugi::encoding_utf8);
    return out.str();
}

void parseWidget(const pugi::xml_node& node, Widget& widget, const WidgetCatalog& catalog, const GraphicsConfig* graphics,
                 LoadResult& result, const std::string& where)
{
    widget.type = attr(node, "type");
    widget.name = attr(node, "name");
    const std::string label = where + "/" + (widget.name.empty() ? widget.type : widget.name);
    if (pugi::xml_node model = node.child("model")) {
        parseModel(model, widget.type, widget.props, catalog, graphics, result, label);
    }
    if (const Prop* ident = widget.find("WidgetIdent")) {
        if (auto i = get_if<std::int64_t>(&ident->value)) widget.id = static_cast<WidgetId>(*i);
        else if (auto i = parseInteger(ident->raw)) widget.id = static_cast<WidgetId>(*i);
    } else {
        result.warning(label + ": widget without WidgetIdent");
    }
    for (const pugi::xml_node child : node.children()) {
        const std::string kind = child.name();
        if (kind == "a661_widget") {
            if (!catalog.isContainer(widget.type)) {
                result.warning(label + ": " + widget.type + " is not a container, child widget ignored");
            }
            Widget childWidget;
            parseWidget(child, childWidget, catalog, graphics, result, label);
            widget.children.push_back(std::move(childWidget));
        } else if (kind == "a661_extension") {
            widget.extraXml.push_back(rawXml(child));
        }
    }
}

/// XML text of a value (Definition File form).
std::string valueText(const ParamDef* def, const PropValue& value)
{
    if (def != nullptr) return toDfText(*def, value);
    return toString(value);
}

void writeModel(std::ostringstream& out, const std::vector<Prop>& props, const WidgetCatalog& catalog,
                const std::string& type, const std::string& indent)
{
    for (const auto& prop : props) {
        const ParamDef* def = catalog.findParam(type, prop.name);
        if (auto ints = get_if<std::vector<std::int64_t>>(&prop.value)) {
            out << indent << "<arrayprop name=\"" << xmlEscape(prop.name) << "\">\n";
            const bool pairs = def != nullptr && def->type == WireType::LongLongArray && ints->size() % 2 == 0;
            for (std::size_t i = 0; i < ints->size(); ++i) {
                if (pairs) {
                    out << indent << "   <xyentry x=\"" << (*ints)[i] << "\" y=\"" << (*ints)[++i] << "\" />\n";
                } else {
                    out << indent << "   <entry value=\"" << valueText(def, PropValue((*ints)[i])) << "\" />\n";
                }
            }
            out << indent << "</arrayprop>\n";
        } else if (auto strings = get_if<std::vector<std::string>>(&prop.value)) {
            out << indent << "<arrayprop name=\"" << xmlEscape(prop.name) << "\">\n";
            for (const auto& s : *strings) {
                out << indent << "   <entry value=\"" << xmlEscape(s) << "\" />\n";
            }
            out << indent << "</arrayprop>\n";
        } else if (auto cells = get_if<std::vector<StructValue>>(&prop.value)) {
            out << indent << "<arrayprop name=\"" << xmlEscape(prop.name) << "\">\n";
            for (const auto& cell : *cells) {
                out << indent << "   <structentry>\n";
                for (const auto& [fieldName, fieldValue] : cell.fields) {
                    out << indent << "      <field name=\"" << xmlEscape(fieldName) << "\" value=\""
                        << xmlEscape(toString(fieldValue)) << "\" />\n";
                }
                out << indent << "   </structentry>\n";
            }
            out << indent << "</arrayprop>\n";
        } else if (auto structure = get_if<StructValue>(&prop.value)) {
            out << indent << "<structprop name=\"" << xmlEscape(prop.name) << "\">\n";
            for (const auto& [fieldName, fieldValue] : structure->fields) {
                out << indent << "   <field name=\"" << xmlEscape(fieldName) << "\" value=\""
                    << xmlEscape(toString(fieldValue)) << "\" />\n";
            }
            out << indent << "</structprop>\n";
        } else {
            out << indent << "<prop name=\"" << xmlEscape(prop.name) << "\" value=\""
                << xmlEscape(valueText(def, prop.value)) << "\" />\n";
        }
    }
}

void writeWidget(std::ostringstream& out, const Widget& widget, const WidgetCatalog& catalog, const std::string& indent)
{
    out << indent << "<a661_widget name=\"" << xmlEscape(widget.name) << "\" type=\"" << widget.type << "\">\n";
    if (!widget.props.empty()) {
        out << indent << "   <model>\n";
        writeModel(out, widget.props, catalog, widget.type, indent + "      ");
        out << indent << "   </model>\n";
    }
    for (const auto& child : widget.children) {
        writeWidget(out, child, catalog, indent + "   ");
    }
    for (const auto& extra : widget.extraXml) {
        out << indent;
        std::istringstream lines(extra);
        std::string line;
        while (std::getline(lines, line)) {
            out << line << "\n" << indent;
        }
        out << "\n";
    }
    out << indent << "</a661_widget>\n";
}

std::string nodeText(const pugi::xml_node& node, const char* name, const char* fallback)
{
    return node.attribute(name).as_string(fallback);
}

} // namespace

// --- Definition Files -------------------------------------------------------------

LoadResult DefinitionLoader::loadDefinitionFile(const std::filesystem::path& file, CdsDefinition& def, bool strict) const
{
    LoadResult result;
    pugi::xml_document doc;
    const pugi::xml_parse_result parsed = doc.load_file(file.string().c_str(), pugi::parse_default, pugi::encoding_utf8);
    if (!parsed) {
        result.error(file.string() + ": " + parsed.description());
        return result;
    }
    const pugi::xml_node root = doc.document_element();
    if (std::string_view(root.name()) != "a661_df") {
        result.error(file.string() + ": not a Definition File (expected <a661_df>, got <" + root.name() + ">)");
        return result;
    }
    AppliId appliId = 0;
    if (pugi::xml_node model = root.child("model")) {
        for (const pugi::xml_node prop : model.children("prop")) {
            if (attr(prop, "name") == "ApplicationId") {
                appliId = static_cast<AppliId>(parseInteger(attr(prop, "value")).value_or(0));
            }
        }
    }
    const std::string dfName = attr(root, "name");
    const std::string where = file.filename().string() + (dfName.empty() ? "" : " (" + dfName + ")");
    for (const pugi::xml_node node : root.children("a661_layer")) {
        Layer layer;
        layer.name = attr(node, "name");
        layer.appliId = appliId;
        layer.file = file;
        layer.dfName = dfName;
        layer.width = 10000;
        layer.height = 10000;
        const std::string label = where + "/" + layer.name;
        if (pugi::xml_node model = node.child("model")) {
            for (const pugi::xml_node prop : model.children()) {
                const std::string name = attr(prop, "name");
                const std::string value = attr(prop, "value");
                if (name == "LayerId") layer.id = static_cast<LayerId>(parseInteger(value).value_or(0));
                else if (name == "ContextNumber") layer.context = static_cast<ContextId>(parseInteger(value).value_or(0));
                else if (name == "Width") layer.width = parseInteger(value).value_or(10000);
                else if (name == "Height") layer.height = parseInteger(value).value_or(10000);
                layer.props.push_back(Prop{name, value, parseLoose(value)});
            }
        }
        for (const pugi::xml_node child : node.children()) {
            const std::string kind = child.name();
            if (kind == "a661_widget") {
                Widget widget;
                parseWidget(child, widget, catalog_, &def.graphics, result, label);
                if (!catalog_.exists(widget.type)) {
                    (strict ? result.errors : result.warnings).push_back(label + ": unknown widget type " + widget.type);
                    if (strict) result.ok = false;
                }
                layer.widgets.push_back(std::move(widget));
            }
        }
        layer.fixParents();
        def.layers.push_back(std::move(layer));
        ++result.layers;
    }
    if (result.layers == 0) {
        result.error(where + ": no layer in the Definition File");
    }
    log::get("cxx661.core")->info("loaded {} layer(s) from {}", result.layers, file.string());
    return result;
}

std::string DefinitionLoader::definitionToXml(const std::vector<const Layer*>& layers) const
{
    std::ostringstream out;
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n";
    std::string name = "DefinitionFile";
    AppliId appliId = 1;
    if (!layers.empty()) {
        appliId = layers.front()->appliId;
        const std::filesystem::path file = layers.front()->file;
        if (!file.empty()) name = file.stem().string();
        if (layers.front()->props.empty() == false) {
            for (const auto& prop : layers.front()->props) {
                if (prop.name == "ApplicationId") appliId = static_cast<AppliId>(parseInteger(prop.raw).value_or(appliId));
            }
        }
    }
    out << "<a661_df name=\"" << xmlEscape(name) << "\" library_version=\"0\" supp_version=\"" << catalog_.supplement()
        << "\">\n";
    out << "  <model>\n     <prop name=\"ApplicationId\" value=\"" << appliId << "\" />\n  </model>\n";
    for (const Layer* layer : layers) {
        out << "  <a661_layer name=\"" << xmlEscape(layer->name) << "\">\n";
        out << "     <model>\n";
        out << "        <prop name=\"LayerId\" value=\"" << layer->id << "\" />\n";
        out << "        <prop name=\"ContextNumber\" value=\"" << layer->context << "\" />\n";
        out << "        <prop name=\"Height\" value=\"" << layer->height << "\" />\n";
        out << "        <prop name=\"Width\" value=\"" << layer->width << "\" />\n";
        out << "     </model>\n";
        for (const auto& widget : layer->widgets) {
            writeWidget(out, widget, catalog_, "     ");
        }
        out << "  </a661_layer>\n";
    }
    out << "</a661_df>\n";
    return out.str();
}

bool DefinitionLoader::writeDefinitionFile(const std::vector<const Layer*>& layers, const std::filesystem::path& file) const
{
    std::error_code ec;
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    const std::string xml = definitionToXml(layers);
    out.write(xml.data(), static_cast<std::streamsize>(xml.size()));
    return static_cast<bool>(out);
}

// --- symbols --------------------------------------------------------------------

LoadResult DefinitionLoader::loadSymbols(const std::filesystem::path& file, CdsDefinition& def) const
{
    LoadResult result;
    pugi::xml_document doc;
    const pugi::xml_parse_result parsed = doc.load_file(file.string().c_str(), pugi::parse_default, pugi::encoding_utf8);
    if (!parsed) {
        result.error(file.string() + ": " + parsed.description());
        return result;
    }
    const pugi::xml_node root = doc.document_element();
    if (std::string_view(root.name()) != "symboltable") {
        result.error(file.string() + ": not a symbol definition file (expected <symboltable>)");
        return result;
    }
    const auto parseRepr = [&](const pugi::xml_node& repr, std::vector<SymbolCommand>& commands) {
        for (const pugi::xml_node cmd : repr.children("symboldefncmd")) {
            SymbolCommand command;
            command.type = attr(cmd, "type");
            command.name = attr(cmd, "name");
            if (pugi::xml_node model = cmd.child("model")) {
                for (const pugi::xml_node child : model.children()) {
                    const std::string kind = child.name();
                    if (kind == "prop") {
                        const std::string value = attr(child, "value");
                        command.props.push_back(Prop{attr(child, "name"), value, parseLoose(value)});
                    } else if (kind == "arrayprop") {
                        command.props.push_back(Prop{attr(child, "name"), "", parseArray(child, nullptr)});
                    }
                }
            }
            commands.push_back(std::move(command));
        }
    };
    for (const pugi::xml_node node : root.children("symboldefn")) {
        Symbol symbol;
        symbol.name = attr(node, "name");
        if (pugi::xml_node model = node.child("model")) {
            for (const pugi::xml_node prop : model.children("prop")) {
                if (attr(prop, "name") == "Id") symbol.id = static_cast<SymbolId>(parseInteger(attr(prop, "value")).value_or(0));
            }
        }
        parseRepr(node.child("stdrepr"), symbol.standard);
        parseRepr(node.child("focusrepr"), symbol.focus);
        parseRepr(node.child("highlightrepr"), symbol.highlight);
        def.symbols.push_back(std::move(symbol));
        ++result.items;
    }
    return result;
}

// --- pictures -----------------------------------------------------------------------

LoadResult DefinitionLoader::loadPictures(const std::filesystem::path& file, CdsDefinition& def) const
{
    LoadResult result;
    pugi::xml_document doc;
    const pugi::xml_parse_result parsed = doc.load_file(file.string().c_str(), pugi::parse_default, pugi::encoding_utf8);
    if (!parsed) {
        result.error(file.string() + ": " + parsed.description());
        return result;
    }
    const pugi::xml_node root = doc.document_element();
    if (std::string_view(root.name()) != "pictures") {
        result.error(file.string() + ": not a picture definition file (expected <pictures>)");
        return result;
    }
    const std::filesystem::path base = file.parent_path() / attr(root, "baseURL");
    for (const pugi::xml_node node : root.children("picture")) {
        Picture picture;
        picture.id = static_cast<PictureId>(parseInteger(attr(node, "index")).value_or(0));
        picture.name = attr(node, "name");
        picture.size = attr(node, "size");
        picture.path = std::filesystem::path(attr(node, "url"));
        if (picture.path.is_relative()) picture.path = base / picture.path;
        def.pictures.push_back(std::move(picture));
        ++result.items;
    }
    return result;
}

// --- graphics -------------------------------------------------------------------------

LoadResult DefinitionLoader::loadGraphics(const std::filesystem::path& file, CdsDefinition& def) const
{
    LoadResult result;
    pugi::xml_document doc;
    const pugi::xml_parse_result parsed = doc.load_file(file.string().c_str(), pugi::parse_default, pugi::encoding_utf8);
    if (!parsed) {
        result.error(file.string() + ": " + parsed.description());
        return result;
    }
    const pugi::xml_node root = doc.document_element();
    if (std::string_view(root.name()) != "graphicConfig") {
        result.error(file.string() + ": not a graphics configuration (expected <graphicConfig>)");
        return result;
    }
    GraphicsConfig& graphics = def.graphics;
    if (pugi::xml_node colors = root.child("colors")) {
        graphics.defaultColorIndex = parseInteger(attr(colors, "default")).value_or(0);
        for (const pugi::xml_node node : colors.children("color")) {
            ColorEntry entry;
            entry.index = parseInteger(attr(node, "index")).value_or(0);
            entry.name = attr(node, "name");
            if (pugi::xml_node path = node.child("colorPath")) {
                entry.color = Color{static_cast<std::uint8_t>(parseInteger(attr(path, "r")).value_or(0)),
                                    static_cast<std::uint8_t>(parseInteger(attr(path, "g")).value_or(0)),
                                    static_cast<std::uint8_t>(parseInteger(attr(path, "b")).value_or(0)), 255};
            }
            graphics.colors.push_back(std::move(entry));
            ++result.items;
        }
    }
    if (pugi::xml_node fonts = root.child("fonts")) {
        for (const pugi::xml_node node : fonts.children("font")) {
            FontEntry entry;
            entry.index = parseInteger(attr(node, "index")).value_or(0);
            entry.name = attr(node, "name");
            entry.size = parseInteger(attr(node, "size")).value_or(0);
            entry.bold = iequals(attr(node, "bold"), "yes") || iequals(attr(node, "bold"), "true");
            entry.italic = iequals(attr(node, "italic"), "yes") || iequals(attr(node, "italic"), "true");
            entry.physicalName = attr(node.child("fontPath"), "physicalName");
            graphics.fonts.push_back(std::move(entry));
            ++result.items;
        }
    }
    if (pugi::xml_node styles = root.child("lineStyles")) {
        for (const pugi::xml_node node : styles.children("style")) {
            LineStyleEntry entry;
            entry.index = parseInteger(attr(node, "index")).value_or(0);
            entry.name = attr(node, "name");
            entry.width = parseInteger(attr(node, "width")).value_or(1);
            entry.cap = attr(node, "cap").empty() ? "butt" : attr(node, "cap");
            entry.join = attr(node, "join").empty() ? "miter" : attr(node, "join");
            for (const auto& part : splitList(attr(node.child("dash"), "dash"), ',')) {
                if (auto v = parseInteger(part)) entry.dash.push_back(static_cast<int>(*v));
            }
            graphics.lineStyles.push_back(std::move(entry));
            ++result.items;
        }
    }
    if (pugi::xml_node clippings = root.child("clippings")) {
        for (const pugi::xml_node node : clippings.children("clip")) {
            ClipEntry entry;
            entry.index = parseInteger(attr(node, "index")).value_or(0);
            entry.name = attr(node, "name");
            entry.path = attr(node, "path");
            if (entry.path.empty()) entry.path = attr(node.child("clipPath"), "path");
            graphics.clippings.push_back(std::move(entry));
            ++result.items;
        }
    }
    if (pugi::xml_node blinkings = root.child("blinkings")) {
        for (const pugi::xml_node node : blinkings.children("blink")) {
            BlinkEntry entry;
            entry.index = parseInteger(attr(node, "index")).value_or(0);
            entry.name = attr(node, "name");
            for (const auto& part : splitList(attr(node, "scheme"), ' ')) {
                if (auto v = parseInteger(part)) entry.scheme.push_back(static_cast<int>(*v));
            }
            entry.startVisible = parseBool(attr(node, "startAsVisible")).value_or(true);
            graphics.blinkings.push_back(std::move(entry));
            ++result.items;
        }
    }
    if (pugi::xml_node frequencies = root.child("frequencies")) {
        for (const pugi::xml_node node : frequencies.children("freq")) {
            FrequencyEntry entry;
            entry.index = parseInteger(attr(node, "index")).value_or(0);
            entry.name = attr(node, "name");
            entry.delay = parseInteger(attr(node, "delay")).value_or(0);
            graphics.frequencies.push_back(std::move(entry));
            ++result.items;
        }
    }
    return result;
}

// --- cockpit windows ----------------------------------------------------------------------

LoadResult DefinitionLoader::loadCockpit(const std::filesystem::path& file, CockpitConfig& cockpit) const
{
    LoadResult result;
    pugi::xml_document doc;
    const pugi::xml_parse_result parsed = doc.load_file(file.string().c_str(), pugi::parse_default, pugi::encoding_utf8);
    if (!parsed) {
        result.error(file.string() + ": " + parsed.description());
        return result;
    }
    const pugi::xml_node root = doc.document_element();
    if (std::string_view(root.name()) != "cockpit") {
        result.error(file.string() + ": not a cockpit configuration (expected <cockpit>)");
        return result;
    }
    cockpit.appliId = static_cast<AppliId>(parseInteger(attr(root, "appliID")).value_or(1));
    if (pugi::xml_node files = root.child("DFFiles")) {
        for (const pugi::xml_node df : files.children("df")) {
            cockpit.definitionFiles.emplace_back(attr(df, "path"));
        }
    }
    if (pugi::xml_node configs = root.child("configs")) {
        if (auto border = Color::parse(attr(configs, "border"))) cockpit.border = *border;
        cockpit.borderWidth = parseInteger(attr(configs, "borderWidth")).value_or(3);
        for (const pugi::xml_node displayNode : configs.children("display")) {
            DisplayDef display;
            display.id = parseInteger(attr(displayNode, "id")).value_or(1);
            display.name = attr(displayNode, "name");
            display.width = parseInteger(attr(displayNode, "width")).value_or(10000);
            display.height = parseInteger(attr(displayNode, "height")).value_or(10000);
            display.defaultLayout = parseInteger(attr(displayNode, "defaultLayout")).value_or(1);
            for (const pugi::xml_node layoutNode : displayNode.children("layout")) {
                Layout layout;
                layout.name = attr(layoutNode, "name");
                layout.id = parseInteger(attr(layoutNode, "id")).value_or(1);
                for (const pugi::xml_node windowNode : layoutNode.children("window")) {
                    WindowLayout window;
                    window.name = attr(windowNode, "name");
                    for (const pugi::xml_node layerNode : windowNode.children("layer")) {
                        if (auto id = parseInteger(attr(layerNode, "layerID"))) {
                            window.layers.push_back(static_cast<LayerId>(*id));
                        }
                    }
                    layout.windows.push_back(std::move(window));
                }
                display.layouts.push_back(std::move(layout));
            }
            cockpit.displays.push_back(std::move(display));
        }
    }
    if (pugi::xml_node windows = root.child("windows")) {
        // geometry of the windows (<windowDef name width height x y/>)
        for (const pugi::xml_node def : windows.children("windowDef")) {
            const std::string name = attr(def, "name");
            for (auto& display : cockpit.displays) {
                for (auto& layout : display.layouts) {
                    for (auto& window : layout.windows) {
                        if (window.name == name) {
                            window.x = parseInteger(attr(def, "x")).value_or(0);
                            window.y = parseInteger(attr(def, "y")).value_or(0);
                            window.width = parseInteger(attr(def, "width")).value_or(10000);
                            window.height = parseInteger(attr(def, "height")).value_or(10000);
                        }
                    }
                }
            }
        }
    }
    return result;
}

// --- editor helpers ---------------------------------------------------------------------------

std::vector<Prop> DefinitionLoader::defaultProps(std::string_view type) const
{
    Widget widget = makeWidget(catalog_, type, 0, "");
    return widget.props;
}

PropValue DefinitionLoader::parse(const std::string& widgetType, std::string_view name, std::string_view raw,
                                  const GraphicsConfig* graphics) const
{
    if (const ParamDef* def = catalog_.findParam(widgetType, name)) return parseValue(*def, raw, graphics);
    return std::string(trim(raw));
}

} // namespace arinc661
