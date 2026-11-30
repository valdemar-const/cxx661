#include "arinc661/core/definition_loader.h"

#include <cctype>
#include <fstream>
#include <functional>
#include <map>
#include <sstream>

#include <pugixml.hpp>

#include "arinc661/core/logging.h"

namespace arinc661 {

namespace {

namespace xml = pugi;

/// First non-empty attribute (or child element text) among `names`.
std::string attrValue(const xml::xml_node& node, std::initializer_list<const char*> names)
{
    for (const char* n : names) {
        if (auto v = node.attribute(n); !v.empty()) {
            return v.value();
        }
    }
    for (const char* n : names) {
        if (auto c = node.child(n); !c.empty()) {
            return c.text().as_string();
        }
    }
    return {};
}

std::vector<Prop> readProps(const xml::xml_node& node)
{
    std::vector<Prop> out;
    for (const auto& p : node.children("prop")) {
        Prop prop;
        prop.name = p.attribute("name").as_string();
        prop.raw = p.attribute("value").as_string();
        out.push_back(std::move(prop));
    }
    return out;
}

void writeProps(xml::xml_node& node, const std::vector<Prop>& props, const WidgetLibrary& library,
                const std::string& ownerType)
{
    for (const auto& p : props) {
        xml::xml_node prop = node.append_child("prop");
        prop.append_attribute("name") = p.name.c_str();
        std::string text = p.raw;
        if (text.empty()) {
            if (const ParamSpec* spec = library.findParam(ownerType, p.name)) {
                text = toDfText(*spec, p.value);
            } else {
                text = toString(p.value);
            }
        }
        prop.append_attribute("value") = text.c_str();
    }
}

void writeWidgets(xml::xml_node& parent, const std::vector<Widget>& widgets, const WidgetLibrary& library)
{
    for (const auto& w : widgets) {
        xml::xml_node node = parent.append_child("widget");
        node.append_attribute("type") = w.type.c_str();
        node.append_attribute("id") = std::to_string(w.id).c_str();
        if (!w.name.empty()) {
            node.append_attribute("name") = w.name.c_str();
        }
        writeProps(node, w.props, library, w.type);
        writeWidgets(node, w.children, library);
    }
}

} // namespace

DefinitionLoader::DefinitionLoader(const WidgetLibrary& library) : library_(library) {}

PropValue DefinitionLoader::parse(const std::string& widgetType, std::string_view name, std::string_view raw) const
{
    const ParamSpec* spec = library_.findParam(widgetType, name);
    if (spec == nullptr) {
        return std::string(raw);
    }
    return parseValue(*spec, raw);
}

// ---------------------------------------------------------------------------
// Definition Files
// ---------------------------------------------------------------------------

LoadResult DefinitionLoader::loadDefinitionFile(const std::filesystem::path& file, CdsDefinition& out) const
{
    LoadResult result;
    xml::xml_document doc;
    const xml::xml_parse_result parsed = doc.load_file(file.string().c_str(), xml::parse_default | xml::parse_full);
    if (!parsed) {
        result.error("cannot parse " + file.string() + ": " + parsed.description() + " at offset "
                     + std::to_string(parsed.offset));
        return result;
    }

    const xml::xml_node root = doc.document_element();
    if (root.empty()) {
        result.error(file.string() + ": empty document");
        return result;
    }
    const xml::xml_node model = root.child("model");
    if (model.empty()) {
        result.error(file.string() + ": no <model> element (not an ARINC 661 Definition File?)");
        return result;
    }

    // <application><df id="appli"><layer id="..."/></df></application> binds
    // layers to User Applications.
    std::map<LayerId, AppliId> appliOfLayer;
    for (const auto& dfNode : root.child("application").children("df")) {
        const auto appli = parseInteger(attrValue(dfNode, {"id", "appliId", "appli_id", "applicationId"}));
        for (const auto& l : dfNode.children("layer")) {
            if (auto id = parseInteger(l.attribute("id").as_string())) {
                appliOfLayer[static_cast<LayerId>(*id)] = static_cast<AppliId>(appli.value_or(0));
            }
        }
    }

    auto readLayer = [&](const xml::xml_node& node) {
        const auto id = parseInteger(attrValue(node, {"id"}));
        if (!id || *id < 0) {
            result.error(file.string() + ": <layer> without a valid id");
            return;
        }
        Layer layer;
        layer.id = static_cast<LayerId>(*id);
        layer.name = attrValue(node, {"name"});
        if (auto ctx = parseInteger(attrValue(node, {"context", "Context"})); ctx && *ctx >= 0) {
            layer.context = static_cast<ContextId>(*ctx);
        }
        layer.width = parseInteger(attrValue(node, {"width", "Width"})).value_or(10000);
        layer.height = parseInteger(attrValue(node, {"height", "Height"})).value_or(10000);
        layer.props = readProps(node);
        if (const Prop* ctx = layer.find("Context"); ctx != nullptr) {
            if (auto v = parseInteger(ctx->raw); v && *v >= 0) layer.context = static_cast<ContextId>(*v);
        }
        if (auto it = appliOfLayer.find(layer.id); it != appliOfLayer.end()) {
            layer.appliId = it->second;
        }

        std::function<void(const xml::xml_node&, std::vector<Widget>&)> readWidgets =
            [&](const xml::xml_node& parent, std::vector<Widget>& into) {
                for (const auto& wn : parent.children("widget")) {
                    const auto wid = parseInteger(attrValue(wn, {"id"}));
                    if (!wid || *wid < 0) {
                        result.warning(file.string() + ": <widget> without a valid id in layer "
                                       + std::to_string(layer.id) + " (skipped)");
                        continue;
                    }
                    Widget w;
                    w.id = static_cast<WidgetId>(*wid);
                    w.type = attrValue(wn, {"type"});
                    w.name = attrValue(wn, {"name"});
                    for (const auto& prop : readProps(wn)) {
                        if (!w.setFromText(prop.name, prop.raw, &out.palette)) {
                            result.warning(file.string() + ": layer " + std::to_string(layer.id) + " widget "
                                           + std::to_string(w.id) + " (" + w.type + "): '" + prop.raw
                                           + "' is not a valid value for " + prop.name + " (kept as text)");
                            w.props.push_back(prop);
                        }
                    }
                    if (library_.find(w.type) == nullptr) {
                        result.warning(file.string() + ": layer " + std::to_string(layer.id) + " widget "
                                       + std::to_string(w.id) + " has unknown type " + w.type);
                    }
                    readWidgets(wn, w.children);
                    into.push_back(std::move(w));
                }
            };
        readWidgets(node, layer.widgets);
        layer.fixParents();
        out.layers.push_back(std::move(layer));
        ++result.layers;
    };

    // Layout A: <model><layer><layer id=".."/>...</layer></model>
    // Layout B: <model><layer id=".."/>...</model>
    for (const auto& group : model.children("layer")) {
        if (group.attribute("id").empty() && !group.children("layer").empty()) {
            for (const auto& node : group.children("layer")) {
                readLayer(node);
            }
        } else {
            readLayer(group);
        }
    }
    log::get("j661.core")->info("{}: {} layer(s)", file.string(), result.layers);
    return result;
}

// ---------------------------------------------------------------------------
// Symbols
// ---------------------------------------------------------------------------

LoadResult DefinitionLoader::loadSymbols(const std::filesystem::path& file, CdsDefinition& out) const
{
    LoadResult result;
    xml::xml_document doc;
    const xml::xml_parse_result parsed = doc.load_file(file.string().c_str(), xml::parse_default | xml::parse_full);
    if (!parsed) {
        result.error("cannot parse " + file.string() + ": " + parsed.description());
        return result;
    }
    const xml::xml_node root = doc.document_element();
    for (const auto& sn : root.children("symbol")) {
        Symbol symbol;
        symbol.name = attrValue(sn, {"name", "Name"});
        symbol.id = static_cast<SymbolId>(parseInteger(attrValue(sn, {"id"})).value_or(0));
        for (const auto& g : sn.children("graphic")) {
            SymbolCommand cmd;
            cmd.type = toLower(attrValue(g, {"name", "type"}));
            cmd.props = readProps(g);
            symbol.commands.push_back(std::move(cmd));
        }
        out.symbols.push_back(std::move(symbol));
        ++result.items;
    }
    return result;
}

// ---------------------------------------------------------------------------
// Pictures
// ---------------------------------------------------------------------------

LoadResult DefinitionLoader::loadPictures(const std::filesystem::path& file, CdsDefinition& out,
                                          const std::filesystem::path& picturesDir) const
{
    LoadResult result;
    xml::xml_document doc;
    const xml::xml_parse_result parsed = doc.load_file(file.string().c_str(), xml::parse_default | xml::parse_full);
    if (!parsed) {
        result.error("cannot parse " + file.string() + ": " + parsed.description());
        return result;
    }
    const xml::xml_node root = doc.document_element();
    static const char* extensions[] = {".png", ".jpg", ".jpeg", ".bmp", ".gif", ".tiff"};
    for (const auto& pn : root.children("picture")) {
        Picture pic;
        pic.name = attrValue(pn, {"name", "Name"});
        pic.index = static_cast<int>(parseInteger(attrValue(pn, {"id", "index", "Index"})).value_or(0));
        std::filesystem::path rel = attrValue(pn, {"url", "path", "file", "href"});
        if (rel.empty() && !pic.name.empty()) {
            rel = pic.name;
        }
        if (!rel.empty() && rel.has_extension()) {
            pic.path = picturesDir / rel;
        } else if (!rel.empty()) {
            for (const char* ext : extensions) {
                const std::filesystem::path candidate = picturesDir / (rel.string() + ext);
                if (std::filesystem::exists(candidate)) {
                    pic.path = candidate;
                    break;
                }
            }
            if (pic.path.empty()) {
                pic.path = picturesDir / (rel.string() + ".png");
            }
        }
        out.pictures.push_back(std::move(pic));
        ++result.items;
    }
    return result;
}

// ---------------------------------------------------------------------------
// Writing
// ---------------------------------------------------------------------------

std::string DefinitionLoader::definitionToXml(const CdsDefinition& def) const
{
    xml::xml_document doc;
    xml::xml_node decl = doc.append_child(xml::node_declaration);
    decl.append_attribute("version") = "1.0";
    decl.append_attribute("encoding") = "UTF-8";
    xml::xml_node doctype = doc.append_child(xml::node_doctype);
    doctype.set_value("arinc661_1 SYSTEM \"arinc661_1.dtd\"");
    xml::xml_node root = doc.append_child("arinc661_1");
    xml::xml_node model = root.append_child("model");
    xml::xml_node layers = model.append_child("layer");
    for (const auto& layer : def.layers) {
        xml::xml_node ln = layers.append_child("layer");
        ln.append_attribute("id") = std::to_string(layer.id).c_str();
        if (!layer.name.empty()) ln.append_attribute("name") = layer.name.c_str();
        ln.append_attribute("width") = std::to_string(layer.width).c_str();
        ln.append_attribute("height") = std::to_string(layer.height).c_str();
        ln.append_attribute("context") = std::to_string(layer.context).c_str();
        writeProps(ln, layer.props, library_, "");
        writeWidgets(ln, layer.widgets, library_);
    }
    // application bindings
    std::map<AppliId, std::vector<const Layer*>> byAppli;
    for (const auto& layer : def.layers) {
        byAppli[layer.appliId].push_back(&layer);
    }
    if (!byAppli.empty()) {
        xml::xml_node application = root.append_child("application");
        for (const auto& [appli, ls] : byAppli) {
            xml::xml_node df = application.append_child("df");
            df.append_attribute("id") = std::to_string(appli).c_str();
            for (const Layer* l : ls) {
                xml::xml_node ref = df.append_child("layer");
                ref.append_attribute("id") = std::to_string(l->id).c_str();
            }
        }
    }
    std::ostringstream out;
    doc.save(out, "   ", xml::format_default, xml::encoding_utf8);
    return out.str();
}

bool DefinitionLoader::writeDefinitionFile(const CdsDefinition& def, const std::filesystem::path& file) const
{
    std::error_code ec;
    if (file.has_parent_path()) {
        std::filesystem::create_directories(file.parent_path(), ec);
    }
    const std::string text = definitionToXml(def);
    std::ofstream out(file, std::ios::binary | std::ios::trunc);
    if (!out) {
        return false;
    }
    out << text;
    return static_cast<bool>(out);
}

// ---------------------------------------------------------------------------
// Factory helpers
// ---------------------------------------------------------------------------

std::vector<Prop> DefinitionLoader::defaultProps(std::string_view type) const
{
    std::vector<Prop> out;
    for (const auto& spec : library_.paramsOf(type)) {
        Prop p;
        p.name = spec.name;
        p.raw = spec.defaultValue;
        p.value = parseValue(spec, spec.defaultValue);
        out.push_back(std::move(p));
    }
    return out;
}

Widget DefinitionLoader::makeWidget(std::string_view type, WidgetId id, std::string name) const
{
    Widget w;
    w.type = std::string(type);
    w.id = id;
    w.name = std::move(name);
    w.props = defaultProps(type);
    // friendlier defaults for the editor: containers fill their parent
    if (library_.isContainer(type)) {
        w.setFromText("Width", "10000");
        w.setFromText("Height", "10000");
    }
    return w;
}

Layer DefinitionLoader::makeLayer(LayerId id, std::string name) const
{
    Layer layer;
    layer.id = id;
    layer.name = std::move(name);
    layer.width = 10000;
    layer.height = 10000;
    Widget root = makeWidget("A661_PANEL_BASIC", 1, "RootPanel");
    root.setFromText("Width", "10000");
    root.setFromText("Height", "10000");
    root.setFromText("BorderColor", "white");
    root.setFromText("FillColor", "black");
    layer.widgets.push_back(std::move(root));
    layer.fixParents();
    return layer;
}

} // namespace arinc661
