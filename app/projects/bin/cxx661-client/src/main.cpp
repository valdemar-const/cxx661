// cxx661-client: the UA test tool. Loads the Definition Files of a CDS, lets
// the user compose run-time messages (parameters, layer requests) and sends
// them to the CDS; the events of the CDS are logged.
#include <cstdio>
#include <optional>

#include <wx/frame.h>

#include "arinc661/core/config.h"
#include "arinc661/core/logging.h"
#include "arinc661/wx/app_support.h"
#include "arinc661/wx/frames.h"

namespace {

using namespace arinc661;
using arinc661::wxui::ClientFrame;
using arinc661::wxui::StartupOptions;
using arinc661::wxui::ToolkitApp;

wxFrame* makeFrame(const StartupOptions& startup, const std::filesystem::path& configPath)
{
    ConfigResult result;
    std::optional<ClientConfig> config = config::loadClient(configPath, result);
    if (!config.has_value()) {
        for (const auto& error : result.errors) {
            std::fprintf(stderr, "cxx661-client: %s\n", error.c_str());
        }
        config = config::defaultClient();
    }
    auto* frame = new ClientFrame(*config, configPath, startup);
    if (!frame->create()) {
        delete frame;
        return nullptr;
    }
    for (const auto& error : result.errors) log::get(log::client)->error("{}", error);
    return frame;
}

class ClientApp final : public ToolkitApp {
public:
    ClientApp()
        : ToolkitApp("cxx661-client", "config/arincWindowClient1.properties",
                     [this](const StartupOptions& s) { return makeFrame(s, configPath()); })
    {
    }
};

} // namespace

wxIMPLEMENT_APP(ClientApp);
