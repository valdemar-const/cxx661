#include "arinc661/wx/app_support.h"

#include <algorithm>
#include <vector>

#include <wx/app.h>
#include <wx/dcmemory.h>
#include <wx/dcscreen.h>
#include <wx/filename.h>
#include <wx/frame.h>
#include <wx/image.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/statusbr.h>
#include <wx/stdpaths.h>

#include "arinc661/core/logging.h"
#include "arinc661/wx/frames.h"

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

namespace arinc661::wxui {

namespace {
#if defined(__WXGTK__) && !defined(__WXGTK4__)
// libgtk is linked through wxWidgets; declared here to avoid a dependency on the GTK headers
extern "C" void gtk_window_set_focus_on_map(void* gtkWindow, int focusOnMap);
#endif

/// The top-level windows of the program, in the order they were created.
std::vector<FrameBase*>& windows()
{
    static std::vector<FrameBase*> list;
    return list;
}
} // namespace

std::string_view toolkitVersion()
{
    return "0.2.0";
}

std::string_view buildDate()
{
    return __DATE__;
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
        } else if (arg == "--config" || arg == "-config") {
            options.config = next();
        } else if (arg.starts_with("--config=")) {
            options.config = std::string(arg.substr(sizeof("--config=") - 1));
        } else if (arg.starts_with("-config=")) {
            options.config = std::string(arg.substr(sizeof("-config=") - 1));
        } else if (arg == "--file" || arg == "-file") {
            options.openFile = next();
        } else if (arg.starts_with("--file=")) {
            options.openFile = std::string(arg.substr(sizeof("--file=") - 1));
        } else if (arg == "--frames") {
            const std::string n = next();
            options.screenshotFrames = static_cast<int>(parseInteger(n).value_or(120));
        } else if (arg == "--help" || arg == "-h") {
            options.error = "usage: PROGRAM [--config file] [--screenshot picture.png [--frames N]]";
        } else if (!arg.starts_with('-')) {
            // the first free argument is a configuration for the server and
            // the client, a Definition File for the editor
            if (options.config.empty() && options.openFile.empty()) {
                if (arg.ends_with(".xml")) options.openFile = std::string(arg);
                else options.config = std::string(arg);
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
    for (const auto& candidate : {exeDir / defaultName, exeDir.parent_path() / defaultName,
                                  exeDir.parent_path().parent_path() / defaultName, exeDir / "config" / defaultName,
                                  exeDir.parent_path().parent_path() / "config" / defaultName}) {
        if (std::filesystem::exists(candidate)) {
            config = candidate;
            return true;
        }
    }
    return false;
}

void registerWindow(FrameBase* frame)
{
    windows().push_back(frame);
}

void unregisterWindow(FrameBase* frame)
{
    auto& list = windows();
    list.erase(std::remove(list.begin(), list.end(), frame), list.end());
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
    wxMessageBox(FrameBase::aboutText(wxString::FromUTF8(program)), "About", wxOK | wxICON_INFORMATION, parent);
}

// ---------------------------------------------------------------------------
// FrameBase
// ---------------------------------------------------------------------------

FrameBase::FrameBase(const StartupOptions& startup) : startup_(startup)
{
    screenshotTimer_.Bind(wxEVT_TIMER, &FrameBase::onScreenshotTick, this);
}

FrameBase::~FrameBase()
{
    screenshotTimer_.Stop();
    unregisterWindow(this);
}

bool FrameBase::createWindow(const wxString& title, const wxSize& size, long style, const wxPoint& position)
{
    registerWindow(this);
#ifndef __WXMSW__
    // elsewhere the picture of the check is read from the screen: the windows
    // must stay above the others for the two seconds of the run
    if (startup_.screenshotMode()) style |= wxSTAY_ON_TOP;
#endif
    return wxFrame::Create(nullptr, wxID_ANY, title, position, size, style);
}

bool FrameBase::show()
{
    if (startup_.screenshotMode() && canvas_ != nullptr) {
        // keep drawing while the window is not focused: the check needs its frames
        canvas_->setContinuousRepaint(true);
        canvas_->setAnimation(60);
    }
    Show();
    if (startup_.screenshotMode()) {
        lowerBehindOthers(this);
    }
    return true;
}

void FrameBase::armScreenshot()
{
    if (!startup_.screenshotMode() || screenshotDone_) return;
    if (canvas_ != nullptr) {
        // the main window has the canvas: count its painted frames
        canvas_->onFrame = [this](std::uint64_t frame) {
            if (frame >= static_cast<std::uint64_t>(startup_.screenshotFrames)) takeScreenshot();
        };
        canvas_->requestRefresh();
    } else {
        // no canvas here: count the ticks of a 60 Hz timer (about two seconds)
        ticks_ = 0;
        screenshotTimer_.Start(16, wxTIMER_CONTINUOUS);
    }
}

void FrameBase::onScreenshotTick(wxTimerEvent&)
{
    if (++ticks_ >= startup_.screenshotFrames) takeScreenshot();
}

/// Picture of one window of the program: the widgets as the platform draws
/// them off screen, the OpenGL canvas from its off-screen buffer pasted over.
static wxImage captureWindow(FrameBase* frame)
{
    const wxRect rect = nativeWindowRect(frame);
    wxImage picture = renderWindowOffScreen(frame);
    if (picture.IsOk() && (picture.GetWidth() != rect.GetWidth() || picture.GetHeight() != rect.GetHeight())) {
        picture.Rescale(rect.GetWidth(), rect.GetHeight(), wxIMAGE_QUALITY_BILINEAR);
    }
    if (!picture.IsOk()) {
        // platform without off-screen drawing: read the display
        if (rect.GetWidth() <= 0 || rect.GetHeight() <= 0) return picture;
        wxBitmap bitmap(rect.GetWidth(), rect.GetHeight(), 32);
        wxMemoryDC memory(bitmap);
        wxScreenDC screen;
        memory.Blit(0, 0, rect.GetWidth(), rect.GetHeight(), &screen, rect.GetX(), rect.GetY());
        picture = bitmap.ConvertToImage();
        if (picture.HasAlpha()) picture.ClearAlpha();
        if (!picture.IsOk()) return picture;
    }
    if (LayerCanvas* canvas = frame->screenshotCanvas(); canvas != nullptr && canvas->IsShown()) {
        const wxImage gl = canvas->captureImage();
        if (gl.IsOk()) {
            const wxPoint inFrame = canvas->ClientToScreen(wxPoint(0, 0)) - rect.GetTopLeft();
            picture.Paste(gl, std::max(inFrame.x, 0), std::max(inFrame.y, 0));
        }
    }
    return picture;
}

bool FrameBase::saveAllWindowsPicture(const std::filesystem::path& file)
{
    std::vector<FrameBase*> shown;
    for (FrameBase* frame : windows()) {
        if (frame->IsShown()) shown.push_back(frame);
    }
    bool ok = false;
    if (!shown.empty()) {
        // the windows are laid out in a row in the picture, wherever the window
        // manager put them on the display
        std::vector<wxImage> parts;
        std::vector<int> offsets;
        int x = 0;
        int height = 0;
        for (FrameBase* frame : shown) {
            wxImage part = captureWindow(frame);
            if (!part.IsOk()) continue;
            log::get("j661.ui")->info("window '{}' {}x{}", frame->GetTitle().ToStdString(), part.GetWidth(),
                                     part.GetHeight());
            parts.push_back(std::move(part));
            offsets.push_back(x);
            x += parts.back().GetWidth() + 20;
            height = std::max(height, parts.back().GetHeight());
        }
        if (!parts.empty()) {
            wxImage picture(std::max(x - 20, 1), height, false);
            picture.SetRGB(wxRect(0, 0, picture.GetWidth(), picture.GetHeight()), 96, 96, 96);
            for (std::size_t i = 0; i < parts.size(); ++i) {
                picture.Paste(parts[i], offsets[i], 0);
            }
            std::error_code ec;
            if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
            ok = picture.SaveFile(wxString::FromUTF8(file.string()), wxBITMAP_TYPE_PNG);
        }
    }
    log::get("j661.ui")->info("screenshot {}: {} ({} window(s))", ok ? "saved" : "FAILED", file.string(), shown.size());
    return ok;
}

void FrameBase::takeScreenshot()
{
    if (screenshotDone_) return;
    screenshotDone_ = true;
    screenshotTimer_.Stop();
    if (canvas_ != nullptr) canvas_->onFrame = nullptr;
    saveAllWindowsPicture(startup_.screenshot);
    wxTheApp->CallAfter([] {
        for (FrameBase* frame : windows()) frame->Close(true);
    });
}

wxString FrameBase::aboutText(const wxString& program)
{
    return wxString::Format("%s version %s\nbuilding date: %s\n\nC++23 port: wxWidgets %s, OpenGL 3.3 Core profile "
                             "through glad (reentrant GladGLContext)",
                             program, wxString::FromUTF8(toolkitVersion()), wxString::FromUTF8(buildDate()),
                             wxString(wxVERSION_STRING));
}

void FrameBase::onAbout(wxCommandEvent&)
{
    showAbout(this, GetTitle().ToStdString());
}

} // namespace arinc661::wxui
