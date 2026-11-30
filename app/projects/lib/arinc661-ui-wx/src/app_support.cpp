#include "arinc661/wx/app_support.h"

#include <wx/app.h>
#include <wx/filename.h>
#include <wx/frame.h>
#include <wx/stdpaths.h>

#include "arinc661/core/logging.h"
#include <wx/image.h>
#include <wx/msgdlg.h>

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

#include "arinc661/core/logging.h"
#include "arinc661/wx/gl_canvas.h"

namespace arinc661::wxui {

namespace {
#if defined(__WXGTK__) && !defined(__WXGTK4__)
// libgtk is linked through wxWidgets; declared here to avoid a dependency on the GTK headers
extern "C" void gtk_window_set_focus_on_map(void* gtkWindow, int focusOnMap);
#endif
} // namespace

std::string_view toolkitVersion()
{
    return "0.1.0";
}

StartupOptions parseCommandLine(int argc, char** argv)
{
    StartupOptions options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i];
        const auto next = [&]() -> std::string {
            return i + 1 < argc ? std::string(argv[++i]) : std::string();
        };
        if (arg == "--screenshot") {
            options.screenshot = next();
            if (options.screenshot.empty()) {
                options.error = "--screenshot needs a file name";
            }
        } else if (arg.starts_with("--screenshot=")) {
            options.screenshot = std::string(arg.substr(sizeof("--screenshot=") - 1));
        } else if (arg == "--config") {
            options.config = next();
        } else if (arg.starts_with("--config=")) {
            options.config = std::string(arg.substr(sizeof("--config=") - 1));
        } else if (arg == "--frames") {
            const std::string n = next();
            options.screenshotFrames = static_cast<int>(parseInteger(n).value_or(120));
        } else if (arg == "--help" || arg == "-h") {
            options.error = "usage: PROGRAM [--config file] [--screenshot picture.png [--frames N]]";
        } else if (!arg.starts_with('-')) {
            if (options.config.empty()) {
                options.config = std::string(arg);
            }
        } else {
            options.error = "unknown option " + std::string(arg);
        }
    }
    return options;
}

bool resolveConfigPath(const std::filesystem::path& given, const char* defaultName, std::filesystem::path& config)
{
    if (!given.empty()) {
        config = given;
        return std::filesystem::exists(config);
    }
    config = std::filesystem::path(defaultName);
    if (std::filesystem::exists(config)) return true;
    // next to the executable (build tree: <build>/bin/programs, sources two levels up)
    const std::filesystem::path exeDir = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath().ToStdString();
    for (const auto& candidate : {exeDir / defaultName, exeDir.parent_path().parent_path() / defaultName}) {
        if (std::filesystem::exists(candidate)) {
            config = candidate;
            return true;
        }
    }
    return false;
}

ToolkitApp::ToolkitApp(const char* programName, const char* defaultConfigName, FrameFactory factory)
    : programName_(programName), defaultConfigName_(defaultConfigName), factory_(std::move(factory))
{
}

bool ToolkitApp::OnInit()
{
    wxInitAllImageHandlers();
    SetAppName(wxString::FromUTF8(programName_));
    const StartupOptions startup = parseCommandLine(argc, argv);
    if (!startup.error.empty()) {
        wxMessageBox(wxString::FromUTF8(startup.error), wxString::FromUTF8(programName_), wxOK | wxICON_ERROR);
        return false;
    }
    if (!resolveConfigPath(startup.config, defaultConfigName_.c_str(), configPath_)) {
        configPath_ = startup.config.empty() ? std::filesystem::path(defaultConfigName_) : startup.config;
    }
    wxFrame* frame = factory_(startup);
    return frame != nullptr;
}

int ToolkitApp::OnExit()
{
    log::flushAll();
    return wxApp::OnExit();
}

void prepareNonActivating(wxFrame* frame)
{
    // wxWidgets 3.3 has no portable "do not activate" style any more; the
    // frame simply never asks for the focus (FrameBase::AcceptsFocus) and on
    // Windows the native extended style is added once the window exists.
    wxUnusedVar(frame);
}

void lowerBehindOthers(wxWindow* window)
{
#ifdef __WXMSW__
    // A covered window keeps drawing on Windows; stay out of the way.
    if (const HWND hwnd = window->GetHWND(); hwnd != nullptr) {
        ::SetWindowLong(hwnd, GWL_EXSTYLE, ::GetWindowLong(hwnd, GWL_EXSTYLE) | WS_EX_NOACTIVATE);
        ::SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    }
#elif defined(__WXGTK__)
    // GTK3: do not take the focus when the window appears (declared here to
    // avoid a dependency on the GTK headers; libgtk is linked through wxWidgets)
    if (void* widget = window->GetHandle(); widget != nullptr) {
        gtk_window_set_focus_on_map(widget, 0);
    }
#else
    wxUnusedVar(window);
#endif
}

bool saveCanvasPicture(LayerCanvas& canvas, const std::filesystem::path& file)
{
    return canvas.savePicture(file);
}

void showAbout(wxWindow* parent, const std::string& program)
{
    wxMessageBox(wxString::Format("%s\n\nARINC 661 toolkit %s\n\nGUI: wxWidgets %s\nRendering: OpenGL 3.3 Core profile through glad (reentrant)",
                                  wxString::FromUTF8(program), wxString::FromUTF8(toolkitVersion()),
                                  wxString(wxVERSION_STRING)),
                  "About", wxOK | wxICON_INFORMATION, parent);
}

} // namespace arinc661::wxui
