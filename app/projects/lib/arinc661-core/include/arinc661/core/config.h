// Configuration files (TOML) of the three programs. Paths inside a
// configuration are relative to the file's directory.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "arinc661/core/export.h"
#include "arinc661/core/model.h"

namespace arinc661 {

/// How the CDS talks to the User Applications.
enum class TransportProtocol { Tcp, Udp };

[[nodiscard]] ARINC661_CORE_API std::string_view toString(TransportProtocol p);
[[nodiscard]] ARINC661_CORE_API std::optional<TransportProtocol> parseProtocol(std::string_view text);

struct NetworkConfig {
    TransportProtocol protocol{TransportProtocol::Tcp};
    std::string host{"127.0.0.1"};
    /// Port the CDS listens on (TCP) or the input port (UDP).
    std::uint16_t port{5555};
    /// UDP only: port the CDS sends events to. 0 = send back to the sender's port.
    std::uint16_t outputPort{0};
    /// Messages sent by the CDS use this byte order.
    bool bigEndian{false};
};

struct FilesConfig {
    std::vector<std::filesystem::path> definitions;
    std::optional<std::filesystem::path> symbols;
    std::optional<std::filesystem::path> pictures;
    std::filesystem::path picturesDir; // defaults to the pictures file's directory
};

/// Where a layer is shown on the server's display (pixels).
struct LayerPlacement {
    LayerId id{0};
    ContextId context{1};
    int x{0};
    int y{0};
    int width{640};
    int height{640};
    bool frame{true}; // draw a thin frame around the layer
};

struct ServerConfig {
    std::string title{"ARINC 661 Server"};
    NetworkConfig network;
    FilesConfig files;
    std::vector<FontDef> fonts;
    std::vector<Color> palette;
    int displayWidth{1280};
    int displayHeight{720};
    Color background{Color::black};
    std::vector<LayerPlacement> layers;
    bool layersStartVisible{true};
    bool layersStartActive{true};
    /// Repaint rate in frames per second (0 = only on change).
    int refreshRate{30};
};

struct ClientConfig {
    std::string title{"ARINC 661 Client"};
    NetworkConfig network;
    FilesConfig files;
    std::vector<FontDef> fonts;
    std::vector<Color> palette;
};

struct EditorConfig {
    std::string title{"ARINC 661 Editor"};
    std::vector<std::filesystem::path> recentFiles;
};

struct ConfigResult {
    bool ok{true};
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    std::filesystem::path directory; // the config file's directory

    void error(std::string msg)
    {
        ok = false;
        errors.push_back(std::move(msg));
    }
    void warning(std::string msg) { warnings.push_back(std::move(msg)); }
};

/// Loads and validates the TOML configuration of each program.
namespace config {

[[nodiscard]] ARINC661_CORE_API std::optional<ServerConfig> loadServer(const std::filesystem::path& file,
                                                                       ConfigResult& result);
[[nodiscard]] ARINC661_CORE_API std::optional<ClientConfig> loadClient(const std::filesystem::path& file,
                                                                       ConfigResult& result);
[[nodiscard]] ARINC661_CORE_API std::optional<EditorConfig> loadEditor(const std::filesystem::path& file,
                                                                       ConfigResult& result);

/// The default server configuration shipped with the toolkit (config/server.toml).
[[nodiscard]] ARINC661_CORE_API ServerConfig defaultServer();
[[nodiscard]] ARINC661_CORE_API ClientConfig defaultClient();

/// Loads every definition/symbol/picture file listed in `files` into `def`.
[[nodiscard]] ARINC661_CORE_API bool loadFiles(const FilesConfig& files, CdsDefinition& def,
                                               ConfigResult& result);

/// Applies the palette and fonts of a configuration to a definition
/// (re-parses colour indices).
ARINC661_CORE_API void applyTables(const std::vector<FontDef>& fonts,
                                   const std::vector<Color>& palette, CdsDefinition& def);

} // namespace config

/// Layer placement of a layer (first matching entry), or a default placement.
[[nodiscard]] ARINC661_CORE_API LayerPlacement placementFor(const ServerConfig& cfg, LayerId layer,
                                                            ContextId context);

} // namespace arinc661
