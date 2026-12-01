// Configuration of the three programs: the ".properties" files of the
// reference toolkit (key = value lines; graphics, pictures, supplement,
// network ports, window configuration ...) and, as an alternative, TOML
// files with the same keys. Paths inside a configuration are relative to
// the file's directory.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/export.h"
#include "arinc661/core/model.h"
#include "arinc661/core/protocol.h"
#include "arinc661/core/widget_catalog.h"

namespace arinc661 {

/// Ordered key/value set of a configuration file.
class ARINC661_CORE_API Properties {
public:
    /// Reads a .properties (java.util.Properties syntax) or .toml file.
    static std::optional<Properties> load(const std::filesystem::path& file, std::string& error);

    void set(std::string key, std::string value);
    [[nodiscard]] std::optional<std::string> get(std::string_view key) const;
    [[nodiscard]] std::string get(std::string_view key, std::string_view fallback) const;
    [[nodiscard]] int getInt(std::string_view key, int fallback) const;
    [[nodiscard]] bool getBool(std::string_view key, bool fallback) const;
    /// Semicolon separated list.
    [[nodiscard]] std::vector<std::string> getList(std::string_view key) const;
    [[nodiscard]] const std::vector<std::pair<std::string, std::string>>& items() const { return items_; }

private:
    std::vector<std::pair<std::string, std::string>> items_;
};

/// How the CDS talks to the User Applications.
enum class TransportProtocol { Udp, Tcp };

[[nodiscard]] ARINC661_CORE_API std::string_view toString(TransportProtocol p);
[[nodiscard]] ARINC661_CORE_API std::optional<TransportProtocol> parseProtocol(std::string_view text);

/// One channel of the network configuration.
struct ARINC661_CORE_API NetworkConfig {
    std::string name{"channel"};
    TransportProtocol protocol{TransportProtocol::Udp};
    /// Peer host (the UA for a CDS, the CDS for a UA).
    std::string host{"127.0.0.1"};
    /// Port the CDS receives UA messages on (TCP listener or UDP input port).
    std::uint16_t inputPort{8080};
    /// Port the UA receives CDS events on.
    std::uint16_t outputPort{8081};
    int inputSize{50000};
    int outputSize{500};
    /// Byte order of the messages on the wire (the reference toolkit's default is big-endian).
    bool bigEndian{true};
    /// Layers routed through the channel (empty = all).
    std::vector<LayerId> layers;
};

struct ARINC661_CORE_API ConfigResult {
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

/// Settings shared by the three programs.
struct ARINC661_CORE_API CommonConfig {
    int supplement{6};
    std::filesystem::path graphics;
    std::filesystem::path pictures;
    std::filesystem::path symbols;
    std::filesystem::path ui; // look and feel definition (names of the UI choices)
    std::filesystem::path configFile;
    bool warnForUndefAttrs{false};
    std::string lookAndFeel{"DEFAULT"};
    std::vector<std::string> uiNames; // choices of the LookAndFeel file ("DEFAULT" first)
};

struct ARINC661_CORE_API ServerConfig {
    CommonConfig common;
    std::string title{"ARINC 661 Server"};
    NetworkConfig network;
    std::vector<std::filesystem::path> definitionFiles;
    std::filesystem::path windowsFile; // server.windows (cockpit configuration)
    std::string windowManager{"windows"};
    CockpitConfig cockpit;
    Color background{Color::black};
    int zoomFactor{1};
    bool computeLayerSize{false};
    bool menus{true};
    bool autoVisible{true};
    bool logServerArea{true};
    bool superLayer{false};
    bool uiCombo{true};
    int logMaximumLines{10};
    bool loggerEnabled{true};
};

struct ARINC661_CORE_API ClientConfig {
    CommonConfig common;
    std::string title{"ARINC 661 Client"};
    NetworkConfig network;
    std::vector<std::filesystem::path> definitionFiles;
    std::filesystem::path windowLayerSet; // client.windowLayerSet (alternative list of DFs)
    std::vector<LayerId> layerSet; // layers the UA sends to (empty = all)
    int logMaximumLines{10};
};

struct ARINC661_CORE_API EditorConfig {
    CommonConfig common;
    std::string title{"ARINC 661 Editor"};
    std::vector<std::filesystem::path> recentFiles;
    int gridCoarse{1000};
};

namespace config {

/// Loads the configuration of each program (`.properties` or `.toml`).
[[nodiscard]] ARINC661_CORE_API std::optional<ServerConfig> loadServer(const std::filesystem::path& file,
                                                                        ConfigResult& result);
[[nodiscard]] ARINC661_CORE_API std::optional<ClientConfig> loadClient(const std::filesystem::path& file,
                                                                        ConfigResult& result);
[[nodiscard]] ARINC661_CORE_API std::optional<EditorConfig> loadEditor(const std::filesystem::path& file,
                                                                        ConfigResult& result);

/// The configuration of the reference toolkit's sample (config/arincWindowClient1.properties).
[[nodiscard]] ARINC661_CORE_API ServerConfig defaultServer();
[[nodiscard]] ARINC661_CORE_API ClientConfig defaultClient();
[[nodiscard]] ARINC661_CORE_API EditorConfig defaultEditor();

/// Reads the common keys (graphics, pictures, supplement ...) of a properties set.
[[nodiscard]] ARINC661_CORE_API CommonConfig loadCommon(const Properties& properties, const std::filesystem::path& dir,
                                                        ConfigResult& result);
/// Reads the network keys (ports, protocol, sizes; or the network XML file).
[[nodiscard]] ARINC661_CORE_API NetworkConfig loadNetwork(const Properties& properties, const std::filesystem::path& dir,
                                                          ConfigResult& result);
/// Reads a network.xml (<network><channel>...).
[[nodiscard]] ARINC661_CORE_API bool loadNetworkFile(const std::filesystem::path& file, NetworkConfig& network,
                                                     std::vector<NetworkConfig>& allChannels, ConfigResult& result);
/// Reads a windowsLayersSet.xml (<windowsLayers><layerSet .../>) of the client.
[[nodiscard]] ARINC661_CORE_API bool loadLayerSet(const std::filesystem::path& file, std::vector<LayerId>& layers,
                                                  std::vector<std::filesystem::path>& files, ConfigResult& result);

/// Loads every definition/symbol/picture/graphics file of a configuration into `def`.
ARINC661_CORE_API void loadDefinition(const CommonConfig& common,
                                      const std::vector<std::filesystem::path>& definitions, CdsDefinition& def,
                                      ConfigResult& result);
/// Loads the names of the look and feel choices of a LookAndFeel.xml.
ARINC661_CORE_API void loadUiNames(const std::filesystem::path& file, std::vector<std::string>& names);

/// Colour of a "r,g,b" text (server.background).
[[nodiscard]] ARINC661_CORE_API std::optional<Color> parseBackground(const std::string& text);

} // namespace config

} // namespace arinc661
