#include "arinc661/core/config.h"

#include <memory>
#include <toml++/toml.hpp>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/logging.h"

namespace arinc661 {

std::string_view toString(TransportProtocol p)
{
    return p == TransportProtocol::Tcp ? "tcp" : "udp";
}

std::optional<TransportProtocol> parseProtocol(std::string_view text)
{
    if (iequals(trim(text), "tcp")) return TransportProtocol::Tcp;
    if (iequals(trim(text), "udp")) return TransportProtocol::Udp;
    return std::nullopt;
}

LayerPlacement placementFor(const ServerConfig& cfg, LayerId layer, ContextId context)
{
    for (const auto& p : cfg.layers) {
        if (p.id == layer && p.context == context) {
            return p;
        }
    }
    // default: the layer fills the display
    LayerPlacement p;
    p.id = layer;
    p.context = context;
    p.width = cfg.displayWidth;
    p.height = cfg.displayHeight;
    p.frame = false;
    return p;
}

namespace config {

namespace {

namespace tl = toml;

std::filesystem::path resolve(const std::filesystem::path& base, std::string_view rel)
{
    std::filesystem::path p{std::string(rel)};
    if (p.is_absolute() || base.empty()) {
        return p;
    }
    return (base / p).lexically_normal();
}

template <typename T>
T get(const tl::node& node, std::string_view key, T fallback, ConfigResult& result, std::string_view where)
{
    const tl::node* n = node.as_table()->get(key);
    if (n == nullptr || !n->is_value()) {
        return fallback;
    }
    if (auto v = n->value<T>(); v.has_value()) {
        return *v;
    }
    result.warning(std::string(where) + ": '" + std::string(key) + "' has an unexpected type; using "
                   + std::to_string(fallback));
    return fallback;
}

std::string getString(const tl::node& node, std::string_view key, std::string fallback, ConfigResult& result,
                      std::string_view where)
{
    const tl::table* t = node.as_table();
    if (t == nullptr) return fallback;
    const tl::node* n = t->get(key);
    if (n == nullptr) return fallback;
    if (n->is_string()) return n->as_string()->get();
    result.warning(std::string(where) + ": '" + std::string(key) + "' should be a string");
    return fallback;
}

NetworkConfig readNetwork(const tl::node& root, ConfigResult& r)
{
    NetworkConfig n;
    const tl::node* net = root.as_table()->get("network");
    if (net == nullptr || !net->is_table()) {
        r.warning("no [network] table; using defaults (tcp 127.0.0.1:5555)");
        return n;
    }
    if (auto p = getString(*net, "protocol", "tcp", r, "[network]"); !p.empty()) {
        if (auto proto = parseProtocol(p)) {
            n.protocol = *proto;
        } else {
            r.error("[network] protocol '" + p + "' is unknown (use \"tcp\" or \"udp\")");
        }
    }
    n.host = getString(*net, "host", n.host, r, "[network]");
    n.port = static_cast<std::uint16_t>(get<int>(*net, "port", n.port, r, "[network]"));
    n.outputPort = static_cast<std::uint16_t>(get<int>(*net, "outputPort", n.outputPort, r, "[network]"));
    n.bigEndian = get<bool>(*net, "bigEndian", n.bigEndian, r, "[network]");
    if (n.port == 0) {
        r.error("[network] port must be 1..65535");
    }
    return n;
}

FilesConfig readFiles(const tl::node& root, const std::filesystem::path& base, ConfigResult& r)
{
    FilesConfig f;
    const tl::node* files = root.as_table()->get("files");
    if (files == nullptr || !files->is_table()) {
        r.warning("no [files] table: the display will be empty");
        return f;
    }
    if (const tl::array* defs = files->as_table()->get_as<tl::array>("definitions"); defs != nullptr) {
        for (const auto& e : *defs) {
            if (e.is_string()) {
                f.definitions.push_back(resolve(base, e.as_string()->get()));
            } else if (e.is_table()) {
                const auto p = getString(e, "path", "", r, "[[files.definitions]]");
                if (!p.empty()) f.definitions.push_back(resolve(base, p));
            }
        }
    }
    if (const auto* s = files->as_table()->get_as<std::string>("symbols")) {
        f.symbols = resolve(base, s->get());
    }
    if (const auto* p = files->as_table()->get_as<std::string>("pictures")) {
        f.pictures = resolve(base, p->get());
    }
    if (const auto* d = files->as_table()->get_as<std::string>("picturesDir")) {
        f.picturesDir = resolve(base, d->get());
    } else if (f.pictures.has_value()) {
        f.picturesDir = f.pictures->parent_path();
    }
    return f;
}

std::vector<FontDef> readFonts(const tl::node& root)
{
    std::vector<FontDef> fonts;
    if (const tl::array* arr = root.as_table()->get_as<tl::array>("font"); arr != nullptr) {
        for (const auto& e : *arr) {
            if (!e.is_table()) continue;
            ConfigResult ignore;
            FontDef f;
            f.index = get<int>(e, "index", 0, ignore, "font");
            f.family = getString(e, "family", "", ignore, "font");
            f.size = get<int>(e, "size", 0, ignore, "font");
            f.bold = get<bool>(e, "bold", false, ignore, "font");
            f.italic = get<bool>(e, "italic", false, ignore, "font");
            fonts.push_back(std::move(f));
        }
    }
    return fonts;
}

std::vector<Color> readPalette(const tl::node& root, ConfigResult& r)
{
    std::vector<Color> palette;
    const tl::array* arr = root.as_table()->get_as<tl::array>("palette");
    if (arr == nullptr) return palette;
    for (const auto& e : *arr) {
        if (!e.is_string()) continue;
        if (auto c = Color::parse(e.as_string()->get())) {
            palette.push_back(*c);
        } else {
            r.warning("palette: '" + e.as_string()->get() + "' is not a colour");
        }
    }
    return palette;
}

std::optional<tl::table> parse(const std::filesystem::path& file, ConfigResult& r)
{
    try {
        tl::table root = tl::parse_file(file.string());
        return root;
    } catch (const tl::parse_error& e) {
        r.error("cannot read " + file.string() + ": " + std::string(e.description()));
    } catch (const std::exception& e) {
        r.error("cannot read " + file.string() + ": " + e.what());
    }
    return std::nullopt;
}

} // namespace

ServerConfig defaultServer()
{
    ServerConfig c;
    return c;
}

ClientConfig defaultClient()
{
    ClientConfig c;
    return c;
}

std::optional<ServerConfig> loadServer(const std::filesystem::path& file, ConfigResult& r)
{
    r.directory = file.parent_path();
    auto parsed = parse(file, r);
    if (!parsed) return std::nullopt;
    const tl::table& root = *parsed;
    ServerConfig c;
    c.title = getString(root, "title", c.title, r, "server");
    c.network = readNetwork(root, r);
    c.files = readFiles(root, r.directory, r);
    c.fonts = readFonts(root);
    c.palette = readPalette(root, r);
    ConfigResult ignore;
    if (const tl::table* display = root.get_as<tl::table>("display"); display != nullptr) {
        c.displayWidth = get<int>(*display, "width", c.displayWidth, r, "[display]");
        c.displayHeight = get<int>(*display, "height", c.displayHeight, r, "[display]");
        c.background = Color::parse(getString(*display, "background", "#000000", r, "[display]")).value_or(Color::black);
        c.refreshRate = get<int>(*display, "refreshRate", c.refreshRate, r, "[display]");
        c.layersStartVisible = get<bool>(*display, "layersStartVisible", c.layersStartVisible, r, "[display]");
        c.layersStartActive = get<bool>(*display, "layersStartActive", c.layersStartActive, r, "[display]");
    }
    if (const tl::array* arr = root.get_as<tl::array>("layer"); arr != nullptr) {
        for (const auto& e : *arr) {
            if (!e.is_table()) continue;
            LayerPlacement p;
            p.id = static_cast<LayerId>(get<int>(e, "id", 0, r, "[[layer]]"));
            p.context = static_cast<ContextId>(get<int>(e, "context", 1, r, "[[layer]]"));
            p.x = get<int>(e, "x", p.x, r, "[[layer]]");
            p.y = get<int>(e, "y", p.y, r, "[[layer]]");
            p.width = get<int>(e, "width", p.width, r, "[[layer]]");
            p.height = get<int>(e, "height", p.height, r, "[[layer]]");
            p.frame = get<bool>(e, "frame", p.frame, r, "[[layer]]");
            c.layers.push_back(p);
        }
    }
    if (c.displayWidth <= 0 || c.displayHeight <= 0) {
        r.error("[display] width/height must be positive");
    }
    return c;
}

std::optional<ClientConfig> loadClient(const std::filesystem::path& file, ConfigResult& r)
{
    r.directory = file.parent_path();
    auto parsed = parse(file, r);
    if (!parsed) return std::nullopt;
    const tl::table& root = *parsed;
    ClientConfig c;
    c.title = getString(root, "title", c.title, r, "client");
    c.network = readNetwork(root, r);
    c.files = readFiles(root, r.directory, r);
    c.fonts = readFonts(root);
    c.palette = readPalette(root, r);
    return c;
}

std::optional<EditorConfig> loadEditor(const std::filesystem::path& file, ConfigResult& r)
{
    r.directory = file.parent_path();
    auto parsed = parse(file, r);
    if (!parsed) return std::nullopt;
    const tl::table& root = *parsed;
    EditorConfig c;
    c.title = getString(root, "title", c.title, r, "editor");
    if (const tl::array* arr = root.get_as<tl::array>("recentFiles"); arr != nullptr) {
        for (const auto& e : *arr) {
            if (e.is_string()) c.recentFiles.push_back(resolve(r.directory, e.as_string()->get()));
        }
    }
    return c;
}

bool loadFiles(const FilesConfig& files, CdsDefinition& def, ConfigResult& r)
{
    DefinitionLoader loader;
    bool ok = true;
    for (const auto& df : files.definitions) {
        if (!std::filesystem::exists(df)) {
            r.error("definition file not found: " + df.string());
            ok = false;
            continue;
        }
        LoadResult res = loader.loadDefinitionFile(df, def);
        for (auto& e : res.errors) r.error(std::move(e));
        for (auto& w : res.warnings) r.warning(std::move(w));
        ok = ok && res.ok;
    }
    if (files.symbols.has_value()) {
        if (!std::filesystem::exists(*files.symbols)) {
            r.warning("symbol file not found: " + files.symbols->string());
        } else {
            LoadResult res = loader.loadSymbols(*files.symbols, def);
            for (auto& e : res.errors) r.error(std::move(e));
            for (auto& w : res.warnings) r.warning(std::move(w));
        }
    }
    if (files.pictures.has_value()) {
        if (!std::filesystem::exists(*files.pictures)) {
            r.warning("picture file not found: " + files.pictures->string());
        } else {
            const std::filesystem::path dir = files.picturesDir.empty() ? files.pictures->parent_path() : files.picturesDir;
            LoadResult res = loader.loadPictures(*files.pictures, def, dir);
            for (auto& e : res.errors) r.error(std::move(e));
            for (auto& w : res.warnings) r.warning(std::move(w));
        }
    }
    return ok;
}

void applyTables(const std::vector<FontDef>& fonts, const std::vector<Color>& palette, CdsDefinition& def)
{
    def.fonts = fonts;
    if (!palette.empty()) {
        def.palette = palette;
    } else {
        def.palette = CdsDefinition::defaultPalette();
    }
    def.reparseAll();
}

} // namespace config

} // namespace arinc661
