// j661-editor: editor for ARINC 661 Definition Files (layers, widgets and
// their parameters), saved back to the XML format of the standard.
#include <wx/frame.h>

#include "arinc661/core/config.h"
#include "arinc661/core/logging.h"
#include "arinc661/wx/app_support.h"
#include "arinc661/wx/frames.h"

namespace {

using namespace arinc661;
using arinc661::wxui::EditorFrame;
using arinc661::wxui::StartupOptions;
using arinc661::wxui::ToolkitApp;

wxFrame* makeFrame(const StartupOptions& startup, const std::filesystem::path& configPath)
{
    ConfigResult result;
    EditorConfig config;
    if (std::filesystem::exists(configPath)) {
        if (auto loaded = config::loadEditor(configPath, result); loaded.has_value()) {
            config = *loaded;
        }
    }
    auto* frame = new EditorFrame(config, startup);
    if (!frame->create()) {
        delete frame;
        return nullptr;
    }
    for (const auto& error : result.errors) log::get(log::editor)->error("{}", error);
    return frame;
}

class EditorApp final : public ToolkitApp {
public:
    EditorApp() : ToolkitApp("j661-editor", "config/editor.toml", [this](const StartupOptions& s) { return makeFrame(s, configPath()); })
    {
    }
};

} // namespace

wxIMPLEMENT_APP(EditorApp);
