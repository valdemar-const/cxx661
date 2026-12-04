// cxx661-editor: the Definition File editor. Edits the layers and widgets of
// the ARINC 661 XML Definition Files with a tree, a property table and a
// graphical panel; starts the server and the client on the edited file.
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <string_view>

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

#ifdef __WXGTK__
// CXX661_SMOKE=keys hands key events to the widgets by hand (EditorFrame::smokeKeys).
// The input method of the desktop must not take them for a composition: the
// run takes the plain one. The variable is read before GTK starts.
const bool plainInputMethod = [] {
    if (const char* smoke = std::getenv("CXX661_SMOKE"); smoke != nullptr && std::string_view(smoke) == "keys") {
        setenv("GTK_IM_MODULE", "gtk-im-context-simple", 1);
    }
    return true;
}();
#endif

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
