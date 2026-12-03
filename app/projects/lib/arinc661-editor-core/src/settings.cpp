#include "arinc661/editor/settings.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include <toml++/toml.hpp>

namespace arinc661::editor {

std::vector<int> RpcSettings::ports() const
{
    std::vector<int> out;
    out.push_back(port);
    for (int p : fallbackPorts) {
        if (p > 0 && p != port && std::find(out.begin(), out.end(), p) == out.end()) out.push_back(p);
    }
    return out;
}

Value RpcSettings::toJson() const
{
    JsonArray fallback;
    for (int p : fallbackPorts) fallback.push_back(p);
    return object({{"enabled", enabled}, {"host", host}, {"port", port}, {"fallback_ports", fallback}, {"token", token}});
}

Value ScriptSettings::toJson() const
{
    JsonArray dirsJson;
    for (const auto& dir : dirs) dirsJson.push_back(dir.string());
    return object({{"dirs", dirsJson},
                   {"instruction_limit", instructionLimit},
                   {"time_limit_ms", timeLimitMs},
                   {"call_timeout_ms", callTimeoutMs}});
}

Value AppSettings::toJson() const
{
    return object({{"rpc", rpc.toJson()}, {"script", script.toJson()}});
}

std::string AppSettings::defaultToml()
{
    return "# Настройки cxx661-editor (TOML). Формат .properties оригинала не меняется: этот файл\n"
           "# касается только API редактора — локального сервера управления и скриптов Lua.\n"
           "\n"
           "[rpc]\n"
           "# Локальный сервер управления: JSON-RPC 2.0 over HTTP (POST /). Человек, Lua-скрипты и\n"
           "# агенты (MCP-shim) используют один API. Порт занят — берётся следующий из fallback_ports.\n"
           "enabled = true\n"
           "host = \"127.0.0.1\"\n"
           "port = 8661\n"
           "fallback_ports = [8662, 8663, 8664, 8665]\n"
           "# Токен для заголовка Authorization: Bearer <token>; пустая строка — без проверки.\n"
           "token = \"\"\n"
           "\n"
           "[script]\n"
           "# Каталоги, из которых скрипты и удалённые вызовы могут открывать и сохранять файлы\n"
           "# (пути относительно этого файла). Пусто — только корень приложения.\n"
           "dirs = []\n"
           "# Лимиты песочницы Lua на один запуск скрипта.\n"
           "instruction_limit = 100000000\n"
           "time_limit_ms = 2000\n"
           "call_timeout_ms = 5000\n";
}

std::string AppSettings::toToml() const
{
    std::ostringstream out;
    out << "# Настройки cxx661-editor (TOML): локальный сервер управления ([rpc]) и скрипты ([script]).\n\n";
    out << "[rpc]\n";
    out << "enabled = " << (rpc.enabled ? "true" : "false") << "\n";
    out << "host = \"" << rpc.host << "\"\n";
    out << "port = " << rpc.port << "\n";
    out << "fallback_ports = [";
    for (std::size_t i = 0; i < rpc.fallbackPorts.size(); ++i) {
        if (i != 0) out << ", ";
        out << rpc.fallbackPorts[i];
    }
    out << "]\n";
    out << "token = \"" << rpc.token << "\"\n\n";
    out << "[script]\n";
    out << "dirs = [";
    for (std::size_t i = 0; i < script.dirs.size(); ++i) {
        if (i != 0) out << ", ";
        out << "\"" << script.dirs[i].string() << "\"";
    }
    out << "]\n";
    out << "instruction_limit = " << script.instructionLimit << "\n";
    out << "time_limit_ms = " << script.timeLimitMs << "\n";
    out << "call_timeout_ms = " << script.callTimeoutMs << "\n";
    return out.str();
}

AppSettings AppSettings::load(const std::filesystem::path& file, std::string& error)
{
    AppSettings settings;
    error.clear();
    std::error_code ec;
    if (file.empty() || !std::filesystem::is_regular_file(file, ec)) return settings;
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        error = "не удалось прочитать " + file.string();
        return settings;
    }
    std::ostringstream buffer;
    buffer << in.rdbuf();
    settings.file = file;
    try {
        const toml::table table = toml::parse(buffer.str(), file.string());
        if (const auto* rpc = table.get_as<toml::table>("rpc")) {
            if (const auto* v = rpc->get_as<bool>("enabled")) settings.rpc.enabled = v->get();
            if (const auto* v = rpc->get_as<std::string>("host")) settings.rpc.host = v->get();
            if (const auto* v = rpc->get_as<int64_t>("port")) settings.rpc.port = static_cast<int>(std::clamp<int64_t>(v->get(), 0, 65535));
            if (const auto* v = rpc->get_as<toml::array>("fallback_ports")) {
                settings.rpc.fallbackPorts.clear();
                for (const auto& item : *v) {
                    if (const auto* p = item.as_integer()) settings.rpc.fallbackPorts.push_back(static_cast<int>(p->get()));
                }
            }
            if (const auto* v = rpc->get_as<std::string>("token")) settings.rpc.token = v->get();
        }
        if (const auto* script = table.get_as<toml::table>("script")) {
            if (const auto* v = script->get_as<toml::array>("dirs")) {
                settings.script.dirs.clear();
                for (const auto& item : *v) {
                    if (const auto* d = item.as_string()) settings.script.dirs.emplace_back(d->get());
                }
            }
            if (const auto* v = script->get_as<int64_t>("instruction_limit")) settings.script.instructionLimit = std::max<int64_t>(v->get(), 1000);
            if (const auto* v = script->get_as<int64_t>("time_limit_ms")) settings.script.timeLimitMs = static_cast<int>(std::max<int64_t>(v->get(), 10));
            if (const auto* v = script->get_as<int64_t>("call_timeout_ms")) settings.script.callTimeoutMs = static_cast<int>(std::max<int64_t>(v->get(), 100));
        }
    } catch (const toml::parse_error& e) {
        error = file.string() + ": " + std::string(e.description());
    }
    return settings;
}

bool AppSettings::save(const std::filesystem::path& path, std::string& error) const
{
    if (path.empty()) {
        error = "не задан файл настроек";
        return false;
    }
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) {
        error = "не удалось записать " + path.string();
        return false;
    }
    const std::string text = toToml();
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    return static_cast<bool>(out);
}

std::filesystem::path AppSettings::defaultPath()
{
    if (const char* env = std::getenv("CXX661_SETTINGS"); env != nullptr && *env != '\0') return std::filesystem::path(env);
    std::filesystem::path base;
    if (const char* xdg = std::getenv("XDG_CONFIG_HOME"); xdg != nullptr && *xdg != '\0') {
        base = std::filesystem::path(xdg);
    } else if (const char* appdata = std::getenv("APPDATA"); appdata != nullptr && *appdata != '\0') {
        base = std::filesystem::path(appdata);
    } else if (const char* home = std::getenv("HOME"); home != nullptr && *home != '\0') {
        base = std::filesystem::path(home) / ".config";
    } else {
        return {};
    }
    return base / "cxx661" / "settings.toml";
}

AppSettings AppSettings::loadDefault(std::string& error)
{
    return load(defaultPath(), error);
}

std::vector<std::filesystem::path> AppSettings::scriptDirectories() const
{
    std::vector<std::filesystem::path> out;
    for (const auto& dir : script.dirs) {
        out.push_back(dir.is_absolute() ? dir : (file.empty() ? std::filesystem::path(".") : file.parent_path()) / dir);
    }
    return out;
}

} // namespace arinc661::editor
