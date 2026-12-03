// cxx661-server: ARINC 661 CDS simulator. Shows the layers of the Definition
// Files in display windows (OpenGL) and applies the commands the User
// Applications send; the console holds the connection panel and the logger.
#include <cstdio>
#include <optional>

#include <wx/frame.h>

#include "arinc661/core/config.h"
#include "arinc661/core/logging.h"
#include "arinc661/wx/app_support.h"
#include "arinc661/wx/frames.h"

namespace {

using namespace arinc661;
using arinc661::wxui::ServerFrame;
using arinc661::wxui::StartupOptions;
using arinc661::wxui::ToolkitApp;

wxFrame* makeFrame(const StartupOptions& startup, const std::filesystem::path& configPath)
{
    ConfigResult result;
    std::optional<ServerConfig> config = config::loadServer(configPath, result);
    if (!config.has_value()) {
        for (const auto& error : result.errors) {
            std::fprintf(stderr, "cxx661-server: %s\n", error.c_str());
        }
        config = config::defaultServer();
    }
    auto* frame = new ServerFrame(*config, configPath, startup);
    if (!frame->create()) {
        delete frame;
        return nullptr;
    }
    for (const auto& error : result.errors) log::get(log::server)->error("{}", error);
    for (const auto& warning : result.warnings) log::get(log::server)->warn("{}", warning);
    return frame;
}

class ServerApp final : public ToolkitApp {
public:
    ServerApp()
        : ToolkitApp("cxx661-server", "config/arincWindowClient1.properties",
                     [this](const StartupOptions& s) { return makeFrame(s, configPath()); })
    {
    }
};

} // namespace

wxIMPLEMENT_APP(ServerApp);
