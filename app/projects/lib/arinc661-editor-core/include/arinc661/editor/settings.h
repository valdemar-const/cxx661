// The settings of the application (TOML, a file of its own): the local
// management server ([rpc]) and the script sandbox ([script]). The .properties
// files of the reference toolkit keep their format and purpose (configuration
// of the server/client/editor sessions); these settings only concern the
// editor's API.
//
//   [rpc]
//   enabled = true
//   host = "127.0.0.1"
//   port = 8661
//   fallback_ports = [8662, 8663, 8664, 8665]
//   token = ""
//
//   [script]
//   dirs = []                        # directories scripts may open/save files in (empty: the application root)
//   instruction_limit = 100000000
//   time_limit_ms = 2000
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "arinc661/editor/export.h"
#include "arinc661/editor/value.h"

namespace arinc661::editor {

struct RpcSettings {
    bool enabled{true};
    std::string host{"127.0.0.1"};
    int port{8661};
    std::vector<int> fallbackPorts{8662, 8663, 8664, 8665};
    std::string token; // empty: no check

    [[nodiscard]] std::vector<int> ports() const;
    [[nodiscard]] Value toJson() const;
};

struct ScriptSettings {
    std::vector<std::filesystem::path> dirs;        // relative to the settings file
    std::int64_t instructionLimit{100'000'000};
    int timeLimitMs{2000};
    int callTimeoutMs{5000};                        // a command waits this long for the main thread

    [[nodiscard]] Value toJson() const;
};

struct AppSettings {
    RpcSettings rpc;
    ScriptSettings script;
    std::filesystem::path file;    // where it was read (empty: defaults)

    /// The defaults.
    AppSettings() = default;
    /// Reads `file` (missing: the defaults, no error); `error` tells what is wrong in the file.
    [[nodiscard]] static AppSettings load(const std::filesystem::path& file, std::string& error);
    /// Reads the default file of the user (see defaultPath()), or the file named by the
    /// CXX661_SETTINGS environment variable.
    [[nodiscard]] static AppSettings loadDefault(std::string& error);
    bool save(const std::filesystem::path& file, std::string& error) const;
    bool save(std::string& error) const { return save(file, error); }
    [[nodiscard]] std::string toToml() const;
    /// The TOML text of a fresh settings file (written when the file does not exist yet).
    [[nodiscard]] static std::string defaultToml();
    /// <user config dir>/cxx661/settings.toml (XDG_CONFIG_HOME / APPDATA), or CXX661_SETTINGS.
    [[nodiscard]] static std::filesystem::path defaultPath();
    /// Directories scripts may use, made absolute (relative to the settings file's directory).
    [[nodiscard]] std::vector<std::filesystem::path> scriptDirectories() const;

    [[nodiscard]] Value toJson() const;
};

} // namespace arinc661::editor
