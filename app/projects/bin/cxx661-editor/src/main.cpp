// cxx661-editor: the Definition File editor. Edits the layers and widgets of
// the ARINC 661 XML Definition Files with a tree, a property table and a
// graphical panel; starts the server and the client on the edited file.
#include <cstdio>
#include <optional>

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
    // the editor reads the same properties files as the server and the client
    // (graphics, pictures, supplement); without one, the built-in defaults apply
    ConfigResult result;
    std::optional<EditorConfig> config = config::loadEditor(configPath, result);
    if (!config.has_value()) {
        config = config::defaultEditor();
    }
    auto* frame = new EditorFrame(*config, startup);
    if (!frame->create()) {
        delete frame;
        return nullptr;
    }
    for (const auto& warning : result.warnings) log::get(log::editor)->warn("{}", warning);
    return frame;
}

class EditorApp final : public ToolkitApp {
public:
    EditorApp()
        : ToolkitApp("cxx661-editor", "config/arincWindowClient1.properties",
                     [this](const StartupOptions& s) { return makeFrame(s, configPath()); })
    {
    }
};

} // namespace

wxIMPLEMENT_APP(EditorApp);
