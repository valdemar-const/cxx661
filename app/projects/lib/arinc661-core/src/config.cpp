#include "arinc661/core/config.h"

#include <pugixml.hpp>
#include <toml++/toml.hpp>

#include <fstream>
#include <sstream>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/logging.h"

namespace arinc661 {

namespace fs = std::filesystem;

// --- Properties -----------------------------------------------------------------

void Properties::set(std::string key, std::string value)
{
    for (auto& [k, v] : items_) {
        if (k == key) {
            v = std::move(value);
            return;
        }
    }
    items_.emplace_back(std::move(key), std::move(value));
}

std::optional<std::string> Properties::get(std::string_view key) const
{
    for (const auto& [k, v] : items_) {
        if (k == key) return v;
    }
    return std::nullopt;
}

std::string Properties::get(std::string_view key, std::string_view fallback) const
{
    if (auto value = get(key)) return *value;
    return std::string(fallback);
}

int Properties::getInt(std::string_view key, int fallback) const
{
    if (auto value = get(key)) return static_cast<int>(parseInteger(*value).value_or(fallback));
    return fallback;
}

bool Properties::getBool(std::string_view key, bool fallback) const
{
    if (auto value = get(key)) return parseBool(*value).value_or(fallback);
    return fallback;
}

std::vector<std::string> Properties::getList(std::string_view key) const
{
    if (auto value = get(key)) return splitList(*value, ';');
    return {};
}

std::optional<Properties> Properties::load(const fs::path& file, std::string& error)
{
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        error = "cannot read " + file.string();
        return std::nullopt;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    const std::string text = buffer.str();
    Properties properties;
    const std::string extension = file.extension().string();
    if (extension == ".toml") {
        try {
            const toml::table table = toml::parse(text);
            for (const auto& [key, value] : table) {
                if (const auto* s = value.as_string()) {
                    properties.set(std::string(key), s->get());
                } else if (const auto* i = value.as_integer()) {
                    properties.set(std::string(key), std::to_string(i->get()));
                } else if (const auto* b = value.as_boolean()) {
                    properties.set(std::string(key), b->get() ? "true" : "false");
                } else if (const auto* a = value.as_array()) {
                    std::string joined;
                    for (const auto& item : *a) {
                        if (const auto* element = item.as_string()) {
                            if (!joined.empty()) joined += ';';
                            joined += element->get();
                        }
                    }
                    properties.set(std::string(key), joined);
                }
            }
        } catch (const toml::parse_error& e) {
            error = std::string(file.string()) + ": " + std::string(e.description());
            return std::nullopt;
        }
        return properties;
    }
    // java.util.Properties: "key=value" or "key : value", '#'/'!' comments,
    // a trailing backslash continues the line
    std::istringstream lines(text);
    std::string line;
    while (std::getline(lines, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string_view view = line;
        if (view.empty() || view.front() == '#' || view.front() == '!') continue;
        while (!view.empty() && view.back() == '\\') {
            view.remove_suffix(1);
            std::string next;
            if (!std::getline(lines, next)) break;
            if (!next.empty() && next.back() == '\r') next.pop_back();
            view = std::string(view) + next;
            line = std::string(view);
        }
        view = trim(line);
        std::size_t split = view.find_first_of("=:");
        if (split == std::string_view::npos) continue;
        const std::string key(trim(view.substr(0, split)));
        std::string value(trim(view.substr(split + 1)));
        // unicode escapes \uXXXX
        std::string decoded;
        for (std::size_t i = 0; i < value.size(); ++i) {
            if (value[i] == '\\' && i + 1 < value.size() && value[i + 1] == 'u' && i + 5 < value.size()) {
                if (auto code = parseInteger("0x" + value.substr(i + 2, 4))) {
                    const auto cp = static_cast<std::uint32_t>(*code);
                    if (cp < 0x80) {
                        decoded += static_cast<char>(cp);
                    } else if (cp < 0x800) {
                        decoded += static_cast<char>(0xC0 | (cp >> 6));
                        decoded += static_cast<char>(0x80 | (cp & 0x3F));
                    } else {
                        decoded += static_cast<char>(0xE0 | (cp >> 12));
                        decoded += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                        decoded += static_cast<char>(0x80 | (cp & 0x3F));
                    }
                    i += 5;
                    continue;
                }
            }
            decoded += value[i];
        }
        properties.set(std::string(key), decoded);
    }
    return properties;
}

// --- helpers ------------------------------------------------------------------------

std::string_view toString(TransportProtocol p)
{
    return p == TransportProtocol::Udp ? "udp" : "tcp";
}

std::optional<TransportProtocol> parseProtocol(std::string_view text)
{
    if (iequals(trim(text), "udp") || iequals(trim(text), "datagram")) return TransportProtocol::Udp;
    if (iequals(trim(text), "tcp")) return TransportProtocol::Tcp;
    return std::nullopt;
}

namespace {

fs::path resolve(const fs::path& dir, const std::string& value)
{
    if (value.empty()) return {};
    const fs::path path(value);
    return path.is_absolute() ? path : dir / path;
}

std::vector<LayerId> parseLayerList(const std::string& text)
{
    std::vector<LayerId> out;
    for (const auto& item : splitList(text, ' ')) {
        if (auto id = parseInteger(item)) out.push_back(static_cast<LayerId>(*id));
    }
    return out;
}

} // namespace

namespace config {

CommonConfig loadCommon(const Properties& properties, const fs::path& dir, ConfigResult& result)
{
    CommonConfig common;
    common.configFile = dir / "config";
    common.supplement = properties.getInt("supplement", 6);
    common.graphics = resolve(dir, properties.get("graphics", ""));
    common.pictures = resolve(dir, properties.get("pictures", ""));
    common.symbols = resolve(dir, properties.get("symbols", ""));
    common.ui = resolve(dir, properties.get("ui", ""));
    common.warnForUndefAttrs = properties.getBool("warnForUndefAttrs", false);
    common.lookAndFeel = properties.get("lf", "DEFAULT");
    if (!common.ui.empty() && fs::exists(common.ui)) loadUiNames(common.ui, common.uiNames);
    if (!common.graphics.empty() && !fs::exists(common.graphics)) {
        result.warning("graphics configuration not found: " + common.graphics.string());
    }
    return common;
}

NetworkConfig loadNetwork(const Properties& properties, const fs::path& dir, ConfigResult& result)
{
    NetworkConfig network;
    const std::string networkFile = properties.get("network", "");
    if (!networkFile.empty()) {
        std::vector<NetworkConfig> channels;
        if (loadNetworkFile(resolve(dir, networkFile), network, channels, result)) {
            if (channels.size() > 1) {
                result.warning("several network channels: only the first one (" + network.name + ") is used");
            }
            const std::string endianness = properties.get("endianness", "");
            if (!endianness.empty()) network.bigEndian = !iequals(endianness, "LittleEndian");
            return network;
        }
    }
    network.name = "channel";
    network.protocol = parseProtocol(properties.get("protocol", "udp")).value_or(TransportProtocol::Udp);
    network.inputPort = static_cast<std::uint16_t>(properties.getInt("serverInputPort", 8080));
    network.outputPort = static_cast<std::uint16_t>(properties.getInt("serverOutputPort", 8081));
    network.inputSize = properties.getInt("serverInputSize", 50000);
    network.outputSize = properties.getInt("serverOutputSize", network.protocol == TransportProtocol::Udp ? 500 : 20000);
    network.host = properties.get("protocol.serverHost", properties.get("protocol.clientHost", "127.0.0.1"));
    const std::string endianness = properties.get("endianness", "BigEndian");
    network.bigEndian = !iequals(endianness, "LittleEndian") && !iequals(endianness, "little");
    return network;
}

bool loadNetworkFile(const fs::path& file, NetworkConfig& network, std::vector<NetworkConfig>& allChannels,
                     ConfigResult& result)
{
    pugi::xml_document doc;
    if (!doc.load_file(file.string().c_str())) {
        result.error("cannot read network configuration " + file.string());
        return false;
    }
    const pugi::xml_node root = doc.document_element();
    for (const pugi::xml_node channelNode : root.children("channel")) {
        NetworkConfig channel;
        channel.name = channelNode.attribute("name").as_string("channel");
        for (const pugi::xml_node direction : channelNode.children("direction")) {
            const std::string type = direction.attribute("type").as_string();
            if (type == "serverInput") {
                channel.inputPort = static_cast<std::uint16_t>(direction.attribute("port").as_uint(8080));
                channel.inputSize = direction.attribute("size").as_int(channel.inputSize);
            } else if (type == "serverOutput") {
                channel.outputPort = static_cast<std::uint16_t>(direction.attribute("port").as_uint(8081));
                channel.outputSize = direction.attribute("size").as_int(channel.outputSize);
            } else if (type == "clientInput") {
                channel.outputPort = static_cast<std::uint16_t>(direction.attribute("port").as_uint(8081));
                channel.outputSize = direction.attribute("size").as_int(channel.outputSize);
            } else if (type == "clientOutput") {
                channel.inputPort = static_cast<std::uint16_t>(direction.attribute("port").as_uint(8080));
                channel.inputSize = direction.attribute("size").as_int(channel.inputSize);
            } else if (type == "both") {
                channel.inputPort = channel.outputPort = static_cast<std::uint16_t>(direction.attribute("port").as_uint(8080));
                channel.inputSize = channel.outputSize = direction.attribute("size").as_int(channel.inputSize);
            }
        }
        if (pugi::xml_node layerSet = channelNode.child("layerSet")) {
            channel.layers = parseLayerList(layerSet.attribute("layers").as_string());
        }
        for (const pugi::xml_node property : channelNode.children("property")) {
            const std::string key = property.attribute("key").as_string();
            const std::string value = property.attribute("value").as_string();
            if (key == "protocol") channel.protocol = parseProtocol(value).value_or(TransportProtocol::Udp);
            else if (key == "host") channel.host = value;
            else if (key == "endianness" || key == "bigEndian") channel.bigEndian = parseBool(value).value_or(true);
        }
        allChannels.push_back(channel);
    }
    if (allChannels.empty()) {
        result.error("no channel in " + file.string());
        return false;
    }
    network = allChannels.front();
    return true;
}

bool loadLayerSet(const fs::path& file, std::vector<LayerId>& layers, std::vector<fs::path>& files, ConfigResult& result)
{
    pugi::xml_document doc;
    if (!doc.load_file(file.string().c_str())) {
        result.error("cannot read layer set " + file.string());
        return false;
    }
    for (const pugi::xml_node layer : doc.document_element().children("layer")) {
        if (auto id = parseInteger(layer.attribute("layerID").as_string())) layers.push_back(static_cast<LayerId>(*id));
    }
    for (const pugi::xml_node df : doc.document_element().children("df")) {
        files.push_back(file.parent_path() / df.attribute("path").as_string());
    }
    return true;
}

void loadDefinition(const CommonConfig& common, const std::vector<fs::path>& definitions, CdsDefinition& def,
                    ConfigResult& result)
{
    const WidgetCatalog& catalog = WidgetCatalog::forSupplement(common.supplement);
    def.catalog = &catalog;
    def.supplement = common.supplement;
    DefinitionLoader loader(catalog);
    if (!common.graphics.empty() && fs::exists(common.graphics)) {
        LoadResult graphics = loader.loadGraphics(common.graphics, def);
        for (const auto& e : graphics.errors) result.error(e);
        for (const auto& w : graphics.warnings) result.warning(w);
    }
    def.graphics.applyDefaults();
    if (!common.pictures.empty() && fs::exists(common.pictures)) {
        LoadResult pictures = loader.loadPictures(common.pictures, def);
        for (const auto& e : pictures.errors) result.error(e);
    }
    if (!common.symbols.empty() && fs::exists(common.symbols)) {
        LoadResult symbols = loader.loadSymbols(common.symbols, def);
        for (const auto& e : symbols.errors) result.error(e);
    }
    for (const auto& file : definitions) {
        if (!fs::exists(file)) {
            result.error("Definition File not found: " + file.string());
            continue;
        }
        LoadResult loaded = loader.loadDefinitionFile(file, def, false);
        for (const auto& e : loaded.errors) result.error(e);
        for (const auto& w : loaded.warnings) {
            if (common.warnForUndefAttrs) result.warning(w);
            else log::get("cxx661.core")->debug("{}", w);
        }
    }
    def.fixParents();
}

void loadUiNames(const fs::path& file, std::vector<std::string>& names)
{
    pugi::xml_document doc;
    if (!doc.load_file(file.string().c_str())) return;
    for (const pugi::xml_node ui : doc.document_element().children("ui")) {
        const std::string name = ui.attribute("name").as_string();
        if (!name.empty()) names.push_back(name);
    }
}

std::optional<Color> parseBackground(const std::string& text)
{
    return Color::parse(text);
}

std::optional<ServerConfig> loadServer(const fs::path& file, ConfigResult& result)
{
    std::string error;
    const auto properties = Properties::load(file, error);
    if (!properties) {
        result.error(error);
        return std::nullopt;
    }
    result.directory = file.parent_path();
    ServerConfig cfg;
    cfg.common = loadCommon(*properties, result.directory, result);
    cfg.network = loadNetwork(*properties, result.directory, result);
    cfg.windowManager = properties->get("windowManager", "windows");
    cfg.windowsFile = resolve(result.directory, properties->get("server.windows", ""));
    cfg.background = parseBackground(properties->get("server.background", "0,0,0")).value_or(Color::black);
    cfg.zoomFactor = properties->getInt("server.zoomfactor", 1);
    if (cfg.zoomFactor < 1) cfg.zoomFactor = 1;
    cfg.computeLayerSize = properties->getBool("server.computeLayerSize", false);
    cfg.menus = properties->getBool("server.menus", true);
    cfg.autoVisible = properties->getBool("server.autoVisible", true);
    cfg.logServerArea = properties->getBool("logServerArea", true);
    cfg.superLayer = properties->getBool("server.superLayer", false);
    cfg.uiCombo = properties->getBool("server.uiCombo", true);
    cfg.logMaximumLines = properties->getInt("logMaximumLines", -1);
    for (const auto& df : properties->getList("dfs")) cfg.definitionFiles.push_back(resolve(result.directory, df));
    if (!cfg.windowsFile.empty() && fs::exists(cfg.windowsFile)) {
        const WidgetCatalog& catalog = WidgetCatalog::forSupplement(cfg.common.supplement);
        DefinitionLoader loader(catalog);
        LoadResult cockpit = loader.loadCockpit(cfg.windowsFile, cfg.cockpit);
        for (const auto& e : cockpit.errors) result.error(e);
        for (const auto& df : cfg.cockpit.definitionFiles) {
            cfg.definitionFiles.push_back(cfg.windowsFile.parent_path() / df);
        }
    } else if (!cfg.windowsFile.empty()) {
        result.warning("window configuration not found: " + cfg.windowsFile.string());
    }
    if (cfg.definitionFiles.empty()) {
        result.warning("no Definition File configured (dfs=... or server.windows=...)");
    }
    return cfg;
}

std::optional<ClientConfig> loadClient(const fs::path& file, ConfigResult& result)
{
    std::string error;
    const auto properties = Properties::load(file, error);
    if (!properties) {
        result.error(error);
        return std::nullopt;
    }
    result.directory = file.parent_path();
    ClientConfig cfg;
    cfg.common = loadCommon(*properties, result.directory, result);
    cfg.network = loadNetwork(*properties, result.directory, result);
    cfg.logMaximumLines = properties->getInt("logMaximumLines", -1);
    for (const auto& df : properties->getList("dfs")) cfg.definitionFiles.push_back(resolve(result.directory, df));
    cfg.windowLayerSet = resolve(result.directory, properties->get("client.windowLayerSet", ""));
    if (!cfg.windowLayerSet.empty() && fs::exists(cfg.windowLayerSet)) {
        static_cast<void>(loadLayerSet(cfg.windowLayerSet, cfg.layerSet, cfg.definitionFiles, result));
    }
    // without dfs, the Definition Files of the window configuration are the ones to send to
    const fs::path windowsFile = resolve(result.directory, properties->get("server.windows", ""));
    if (cfg.definitionFiles.empty() && !windowsFile.empty() && fs::exists(windowsFile)) {
        DefinitionLoader loader(WidgetCatalog::forSupplement(cfg.common.supplement));
        CockpitConfig cockpit;
        static_cast<void>(loader.loadCockpit(windowsFile, cockpit));
        for (const auto& df : cockpit.definitionFiles) cfg.definitionFiles.push_back(windowsFile.parent_path() / df);
    }
    return cfg;
}

std::optional<EditorConfig> loadEditor(const fs::path& file, ConfigResult& result)
{
    std::string error;
    const auto properties = Properties::load(file, error);
    if (!properties) {
        result.error(error);
        return std::nullopt;
    }
    result.directory = file.parent_path();
    EditorConfig cfg;
    cfg.common = loadCommon(*properties, result.directory, result);
    cfg.gridCoarse = properties->getInt("editor.gridCoarse", 1000);
    return cfg;
}

ServerConfig defaultServer()
{
    ServerConfig cfg;
    cfg.common.supplement = 6;
    cfg.common.graphics = "config/DefGraphics.xml";
    cfg.common.pictures = "config/DefPictures.xml";
    cfg.definitionFiles = {"sampleFiles/ARINC_WidgetSet1.xml"};
    return cfg;
}

ClientConfig defaultClient()
{
    ClientConfig cfg;
    cfg.common.supplement = 6;
    cfg.common.graphics = "config/DefGraphics.xml";
    cfg.common.pictures = "config/DefPictures.xml";
    cfg.definitionFiles = {"sampleFiles/ARINC_WidgetSet1.xml"};
    return cfg;
}

EditorConfig defaultEditor()
{
    EditorConfig cfg;
    cfg.common.supplement = 6;
    cfg.common.graphics = "config/DefGraphics.xml";
    cfg.common.pictures = "config/DefPictures.xml";
    return cfg;
}

} // namespace config

} // namespace arinc661
