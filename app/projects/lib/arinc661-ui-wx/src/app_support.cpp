#include "arinc661/wx/app_support.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <utility>
#include <vector>

#include <wx/aboutdlg.h>
#include <wx/aui/auibar.h>
#include <wx/aui/auibook.h>
#include <wx/aui/dockart.h>
#include <wx/filedlg.h>
#include <wx/config.h>
#include <wx/dcmemory.h>
#include <wx/dcscreen.h>
#include <wx/filename.h>
#include <wx/image.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/stdpaths.h>
#include <wx/settings.h>

#include "arinc661/core/logging.h"
#include "arinc661/core/types.h"
#include "arinc661/wx/gl_canvas.h"
#include "arinc661/wx/icons.h"
#include "arinc661/wx/theme.h"

#ifdef __WXMSW__
#include <wx/msw/wrapwin.h>
#endif

namespace arinc661::wxui {

void WxMainThreadQueue::post(std::function<void()> task)
{
    if (wxIsMainThread() || wxTheApp == nullptr) {
        task();
        return;
    }
    wxTheApp->CallAfter(std::move(task));
}

namespace {
#if defined(__WXGTK__) && !defined(__WXGTK4__)
// libgtk is linked through wxWidgets; declared here to avoid a dependency on the GTK headers
extern "C" void gtk_window_set_focus_on_map(void* gtkWindow, int focusOnMap);
#endif

/// The top-level windows of the program, in the order they were created.
std::vector<AuiFrame*>& windows()
{
    static std::vector<AuiFrame*> list;
    return list;
}

void registerWindow(AuiFrame* frame)
{
    windows().push_back(frame);
}

void unregisterWindow(AuiFrame* frame)
{
    auto& list = windows();
    list.erase(std::remove(list.begin(), list.end(), frame), list.end());
}

/// `t` = 0: `a`, `t` = 1: `b`.
wxColour mix(const wxColour& a, const wxColour& b, double t)
{
    return wxColour(static_cast<unsigned char>(a.Red() + (b.Red() - a.Red()) * t),
                    static_cast<unsigned char>(a.Green() + (b.Green() - a.Green()) * t),
                    static_cast<unsigned char>(a.Blue() + (b.Blue() - a.Blue()) * t));
}

/// Flat dock art in the colours of the desktop theme: no gradients, thin
/// sashes, captions in the window colour (the active one slightly tinted
/// with the accent colour).
void applyDockArt(wxAuiManager& manager)
{
    auto* art = new wxAuiDefaultDockArt;
    const wxColour face = wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE);
    const wxColour text = theme::text();
    const wxColour accent = theme::accent();
    art->SetMetric(wxAUI_DOCKART_PANE_BORDER_SIZE, 0);
    art->SetMetric(wxAUI_DOCKART_SASH_SIZE, 5);
    art->SetMetric(wxAUI_DOCKART_CAPTION_SIZE, 24);
    art->SetMetric(wxAUI_DOCKART_GRADIENT_TYPE, wxAUI_GRADIENT_NONE);
    // the area behind the panes (visible right of a tool bar) matches the panes
    art->SetColour(wxAUI_DOCKART_BACKGROUND_COLOUR, face);
    art->SetColour(wxAUI_DOCKART_SASH_COLOUR, mix(face, text, 0.2));
    art->SetColour(wxAUI_DOCKART_BORDER_COLOUR, mix(face, text, 0.4));
    art->SetColour(wxAUI_DOCKART_INACTIVE_CAPTION_COLOUR, face);
    art->SetColour(wxAUI_DOCKART_INACTIVE_CAPTION_GRADIENT_COLOUR, face);
    art->SetColour(wxAUI_DOCKART_INACTIVE_CAPTION_TEXT_COLOUR, theme::muted());
    art->SetColour(wxAUI_DOCKART_ACTIVE_CAPTION_COLOUR, mix(face, accent, 0.18));
    art->SetColour(wxAUI_DOCKART_ACTIVE_CAPTION_GRADIENT_COLOUR, mix(face, accent, 0.18));
    art->SetColour(wxAUI_DOCKART_ACTIVE_CAPTION_TEXT_COLOUR, text);
    manager.SetArtProvider(art);
}

/// Picture of one window of the program: the widgets as the platform draws
/// them off screen, every OpenGL canvas from its off-screen buffer pasted over.
wxImage captureWindow(AuiFrame* frame)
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
    for (LayerCanvas* canvas : frame->canvases()) {
        // a canvas of a hidden tab is "shown" by itself: only a canvas that is
        // on screen has a place in the picture (it would cover the shown one)
        if (canvas == nullptr || !canvas->IsShownOnScreen()) continue;
        const wxImage gl = canvas->captureImage();
        if (!gl.IsOk()) continue;
        const wxPoint inFrame = canvas->ClientToScreen(wxPoint(0, 0)) - rect.GetTopLeft();
        picture.Paste(gl, std::max(inFrame.x, 0), std::max(inFrame.y, 0));
    }
    return picture;
}

enum { ID_VIEW_PANE = wxID_HIGHEST + 100, ID_RESET_LAYOUT = wxID_HIGHEST + 200 };

} // namespace

std::string_view toolkitVersion()
{
    return "0.3.0";
}

std::string_view buildDate()
{
    return __DATE__;
}

unsigned int auiManagerFlags()
{
    return wxAUI_MGR_DEFAULT | wxAUI_MGR_TRANSPARENT_HINT | wxAUI_MGR_HINT_FADE | wxAUI_MGR_ALLOW_ACTIVE_PANE;
}

unsigned long notebookStyle()
{
    return wxAUI_NB_TOP | wxAUI_NB_TAB_MOVE | wxAUI_NB_SCROLL_BUTTONS | wxAUI_NB_WINDOWLIST_BUTTON |
           wxAUI_NB_CLOSE_ON_ALL_TABS | wxAUI_NB_MIDDLE_CLICK_CLOSE;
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
            options.error = "usage: PROGRAM [--config file] [--file definition.xml] [--screenshot picture.png [--frames N]]";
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
    // the assets of the toolkit copied next to the program (<build>/bin/assets)
    const std::filesystem::path exeDir = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath().ToStdString();
    if (std::filesystem::exists(exeDir / "assets" / defaultName)) {
        config = exeDir / "assets" / defaultName;
        return true;
    }
    config = std::filesystem::path(defaultName);
    if (std::filesystem::exists(config)) return true;
    // the source tree of a build without assets: <build>/bin/programs, sources two levels up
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

ToolkitApp::ToolkitApp(const char* programName, const char* defaultConfigName, FrameFactory factory)
    : programName_(programName), defaultConfigName_(defaultConfigName), factory_(std::move(factory))
{
}

bool ToolkitApp::OnInit()
{
    wxInitAllImageHandlers();
    SetAppName(wxString::FromUTF8(programName_));
    SetVendorName("cxx661");
    // settings of the toolkit: pane layouts, recent files (wxFileConfig: ~/.cxx661, the registry on Windows)
    wxConfigBase::Set(new wxConfig("cxx661"));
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
    const int result = wxApp::OnExit();
    delete wxConfigBase::Set(nullptr);
    return result;
}

void prepareNonActivating(wxFrame* frame)
{
    // wxWidgets 3.3 has no portable "do not activate" style any more; the
    // frame simply never asks for the focus (AuiFrame::AcceptsFocus) and on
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
#elif defined(__WXGTK__) && !defined(__WXGTK4__)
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
    wxAboutDialogInfo info;
    info.SetName(wxString::FromUTF8(program));
    info.SetVersion(wxString::FromUTF8(toolkitVersion()));
    info.SetDescription("ARINC 661 toolkit (CDS simulator, User Application test tool, Definition File editor).\n\n"
                        "C++23 port built with " +
                        wxString::FromUTF8(buildDate()) + ".\n" + wxString(wxVERSION_STRING) +
                        ", OpenGL 3.3 Core profile through glad (reentrant GladGLContext).");
    info.SetCopyright("ARINC 661 is a specification of Aeronautical Radio, Inc.");
    info.SetIcon(icons::display());
    info.AddDeveloper("cxx661 C++ port");
    wxAboutBox(info, parent);
}

// ---------------------------------------------------------------------------
// AuiFrame
// ---------------------------------------------------------------------------

AuiFrame::AuiFrame(const StartupOptions& startup) : startup_(startup), manager_(nullptr, auiManagerFlags())
{
    screenshotTimer_.Bind(wxEVT_TIMER, &AuiFrame::onScreenshotTick, this);
    dumpTimer_.Bind(wxEVT_TIMER, &AuiFrame::onDumpTick, this);
}

AuiFrame::~AuiFrame()
{
    screenshotTimer_.Stop();
    dumpTimer_.Stop();
    if (manager_.GetManagedWindow() == this) manager_.UnInit();
    unregisterWindow(this);
}

bool AuiFrame::createWindow(const wxString& title, const wxSize& size, long style, const wxPoint& position)
{
    registerWindow(this);
#ifndef __WXMSW__
    // elsewhere the picture of the check is read from the screen: the windows
    // must stay above the others for the two seconds of the run
    if (startup_.screenshotMode()) style |= wxSTAY_ON_TOP;
#endif
    if (!wxFrame::Create(nullptr, wxID_ANY, title, position, size, style)) return false;
    manager_.SetManagedWindow(this);
    applyDockArt(manager_);
    Bind(wxEVT_AUI_PANE_CLOSE, &AuiFrame::onPaneClose, this);
    return true;
}

bool AuiFrame::show()
{
    // the default arrangement (with the sizes the panes were built with) is
    // what "Reset layout" puts back; then the remembered one, if any
    manager_.Update();
    defaultPerspective_ = manager_.SavePerspective();
    restorePerspective();
    manager_.Update();
    Show();
    if (startup_.screenshotMode()) {
        lowerBehindOthers(this);
    }
    shown_ = true;
    onShown();
    // CXX661_GTK_DUMP=<file>: diagnostic dump of the native widget tree two seconds later
    if (const char* dump = std::getenv("CXX661_GTK_DUMP"); dump != nullptr && *dump != '\0') {
        dumpFile_ = dump;
        dumpTimer_.StartOnce(2000);
    }
    return true;
}

void AuiFrame::onDumpTick(wxTimerEvent&)
{
    if (dumpFile_.empty()) return;
    if (std::ofstream out(dumpFile_, std::ios::trunc); out) {
        out << "--- " << GetTitle().ToStdString() << " ---\n" << dumpWidgetTree(this);
        out << "--- perspective ---\n" << manager_.SavePerspective() << "\n";
        for (const wxAuiPaneInfo& pane : manager_.GetAllPanes()) {
            const wxRect r = pane.window != nullptr ? pane.window->GetRect() : wxRect();
            out << "pane " << pane.name.ToStdString() << " shown=" << pane.IsShown() << " window=" << pane.window
                << " isShown=" << (pane.window != nullptr && pane.window->IsShown()) << " rect=" << r.x << "," << r.y << " "
                << r.width << "x" << r.height << " rect(info)=" << pane.rect.x << "," << pane.rect.y << " " << pane.rect.width
                << "x" << pane.rect.height << " iconOk=" << pane.icon.IsOk();
            if (pane.icon.IsOk()) {
                const wxSize preferred = pane.icon.GetPreferredLogicalSizeFor(this);
                const wxBitmap bitmap = pane.icon.GetBitmapFor(this);
                out << " preferred=" << preferred.x << "x" << preferred.y << " bitmap=" << bitmap.GetWidth() << "x"
                    << bitmap.GetHeight() << " ok=" << bitmap.IsOk();
            }
            out << "\n";
        }
    }
    dumpFile_.clear();
}

wxMenuBar* AuiFrame::menuBar()
{
    if (menuBar_ == nullptr) {
        menuBar_ = new wxMenuBar();
        SetMenuBar(menuBar_);
    }
    return menuBar_;
}

wxMenu* AuiFrame::addMenu(const wxString& title)
{
    auto* menu = new wxMenu();
    menuBar()->Append(menu, title);
    return menu;
}

wxMenuItem* AuiFrame::addMenuItem(wxMenu* menu, int id, const wxString& label, const wxString& help,
                                  const wxBitmapBundle& icon)
{
    auto* item = menu->Append(id, label, help);
    if (icon.IsOk()) item->SetBitmap(icon);
    return item;
}

wxMenu* AuiFrame::viewMenu()
{
    if (viewMenu_ == nullptr) viewMenu_ = addMenu("&View");
    return viewMenu_;
}

void AuiFrame::finishPanes()
{
    if (!panes_.empty()) viewMenu()->AppendSeparator();
    auto* reset = viewMenu()->Append(ID_RESET_LAYOUT, "Reset la&yout", "Go back to the default arrangement of the panes");
    reset->SetBitmap(icons::refresh());
    Bind(wxEVT_MENU, &AuiFrame::onResetLayout, this, ID_RESET_LAYOUT);
}

void AuiFrame::addPane(wxWindow* window, const wxAuiPaneInfo& info, const wxString& name, const wxString& caption,
                       const wxBitmapBundle& icon, bool closeable)
{
    wxAuiPaneInfo pane = info;
    pane.Name(name).Caption(caption).Icon(icon);
    pane.CloseButton(closeable).MaximizeButton(false).MinimizeButton(false).PinButton(false);
    if (pane.min_size.x > 0 || pane.min_size.y > 0) pane.MinSize(FromDIP(pane.min_size));
    if (pane.best_size.x > 0 && pane.best_size.y > 0) pane.BestSize(FromDIP(pane.best_size));
    manager_.AddPane(window, pane);
    // the icon is put back after a layout restore (the saved layout does not hold it)
    if (icon.IsOk()) icons_.push_back({name, caption, icon});
    if (!closeable) return; // the displays of the server are not listed in the View menu
    panes_.push_back({name, caption, icon});
    // the entry of the View menu: toggle the pane
    const int id = ID_VIEW_PANE + static_cast<int>(panes_.size()) - 1;
    auto* item = viewMenu()->AppendCheckItem(id, caption, "Show or hide the \"" + caption + "\" pane");
    if (icon.IsOk()) item->SetBitmap(icon);
    Bind(wxEVT_MENU, &AuiFrame::onViewPane, this, id);
    Bind(wxEVT_UPDATE_UI, &AuiFrame::onUpdateViewPane, this, id);
}

void AuiFrame::addCentrePane(wxWindow* window, const wxString& name)
{
    // no caption, no border, not movable: the pane fills the middle of the window
    manager_.AddPane(window, wxAuiPaneInfo().CenterPane().PaneBorder(false).Name(name));
}

wxAuiToolBar* AuiFrame::createToolBar()
{
    auto* bar = new wxAuiToolBar(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxAUI_TB_PLAIN_BACKGROUND);
    bar->SetToolBitmapSize(FromDIP(wxSize(22, 22)));
    return bar;
}

void AuiFrame::dockToolBar(wxAuiToolBar* bar, const wxString& name, int row)
{
    manager_.AddPane(bar, wxAuiPaneInfo()
                              .Name(name)
                              .ToolbarPane()
                              .Top()
                              .Row(row)
                              .Floatable(false)
                              .Gripper(false)
                              .PaneBorder(false)
                              .LeftDockable(false)
                              .RightDockable(false)
                              .BottomDockable(false)
                              .Movable(false));
}

void AuiFrame::showPane(const wxString& name, bool show)
{
    wxAuiPaneInfo& pane = manager_.GetPane(name);
    if (!pane.IsOk()) return;
    if (pane.IsShown() != show) {
        pane.Show(show);
        manager_.Update();
    }
}

bool AuiFrame::isPaneShown(const wxString& name)
{
    const wxAuiPaneInfo& pane = manager_.GetPane(name);
    return pane.IsOk() && pane.IsShown();
}

void AuiFrame::showOutputPane()
{
    showPane("output", true);
}

wxString AuiFrame::settingsPath(const wxString& key) const
{
    return "/" + settingsSection() + "/" + key;
}

namespace {
wxString joinLayout(const wxString& perspective);
} // namespace

void AuiFrame::savePerspective()
{
    wxConfigBase* config = wxConfigBase::Get();
    if (config == nullptr || !shown_ || startup_.screenshotMode() || forcedLayout_) return; // checks never change the settings
    config->Write(settingsPath("Layout"), joinLayout(manager_.SavePerspective()));
    config->Flush();
}

namespace {

/// The layout CXX661_LAYOUT names: the text of the variable itself, or the
/// first "Layout=" entry of a settings file when it starts with '@' (a
/// person's ~/.config/cxx661.conf reproduces the arrangement of a report).
/// Empty when the variable is not set or cannot be read.
wxString forcedLayout()
{
    const char* value = std::getenv("CXX661_LAYOUT");
    if (value == nullptr) return wxString();
    wxString text = wxString::FromUTF8(value);
    if (text.StartsWith("@")) {
        std::ifstream in(text.Mid(1).ToStdString());
        if (!in) return wxString();
        std::string file((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        text = wxString::FromUTF8(file);
    }
    const int start = text.Find("Layout=");
    if (start == wxNOT_FOUND) return text;
    wxString layout = text.Mid(static_cast<std::size_t>(start) + 7);
    const int end = layout.Find('\n');
    if (end != wxNOT_FOUND) layout.erase(static_cast<std::size_t>(end));
    return layout;
}

/// A saved layout starts with "cxx661-layout-<version>:"; a layout without
/// the prefix comes from the first builds (version 1). Returns the
/// perspective and the number of the arrangement rules it was saved with.
std::pair<wxString, std::uint32_t> splitLayout(const wxString& saved)
{
    const wxString prefix = "cxx661-layout-";
    if (saved.StartsWith(prefix)) {
        const wxString rest = saved.Mid(prefix.length());
        const int colon = rest.Find(':');
        long version = 0;
        if (colon > 0 && rest.Left(static_cast<std::size_t>(colon)).ToLong(&version)) {
            return {rest.Mid(static_cast<std::size_t>(colon) + 1), static_cast<std::uint32_t>(version)};
        }
    }
    return {saved, 1};
}

/// The layout as the settings hold it: the number of the rules, then the perspective.
wxString joinLayout(const wxString& perspective)
{
    return "cxx661-layout-" + wxString::Format("%u", AuiFrame::layoutVersion) + ":" + perspective;
}

} // namespace

void AuiFrame::restorePerspective()
{
    const auto apply = [this](const wxString& saved) {
        const auto [perspective, version] = splitLayout(saved);
        applyPerspective(perspective);
        // saved before the current arrangement rules: the window adapts it
        if (version < layoutVersion) migrateLayout(version);
    };
    // CXX661_LAYOUT puts a saved arrangement back even in a screenshot run
    // (the checks of a report see what the person sees); a forced layout is never saved
    if (const wxString forced = forcedLayout(); !forced.empty()) {
        forcedLayout_ = true;
        apply(forced);
        return;
    }
    if (startup_.screenshotMode()) return; // the checks see the default layout
    wxConfigBase* config = wxConfigBase::Get();
    wxString saved;
    if (config == nullptr || !config->Read(settingsPath("Layout"), &saved) || saved.empty()) return;
    apply(saved);
}

void AuiFrame::applyPerspective(const wxString& saved)
{
    // Loading first hides every pane, then shows those the saved layout knows
    // by name. A pane the layout does not know (added since it was saved) keeps
    // the visibility it was given when it was added.
    std::vector<std::pair<wxString, bool>> unknown;
    for (const wxAuiPaneInfo& pane : manager_.GetAllPanes()) {
        if (!saved.Contains("name=" + pane.name + ";")) unknown.emplace_back(pane.name, pane.IsShown());
    }
    manager_.LoadPerspective(saved, false);
    for (const auto& [name, shown] : unknown) {
        wxAuiPaneInfo& pane = manager_.GetPane(name);
        if (pane.IsOk() && pane.IsShown() != shown) pane.Show(shown);
    }
    // the saved layout does not hold the icons of the captions: they come back from the panes of the window
    for (const PaneEntry& entry : icons_) {
        wxAuiPaneInfo& pane = manager_.GetPane(entry.name);
        if (pane.IsOk()) pane.Icon(entry.icon);
    }
}

void AuiFrame::resetPerspective()
{
    if (!startup_.screenshotMode() && !forcedLayout_) { // checks never touch the settings
        wxConfigBase* config = wxConfigBase::Get();
        if (config != nullptr) {
            config->DeleteEntry(settingsPath("Layout"));
            config->Flush();
        }
    }
    // the arrangement the window was built with, applied at once
    if (!defaultPerspective_.empty()) {
        applyPerspective(defaultPerspective_);
        manager_.Update();
    }
    setStatusText("Layout reset to the default arrangement");
}

void AuiFrame::createStatusBar(const std::vector<wxString>& fields)
{
    if (fields.empty()) return;
    status_ = wxFrame::CreateStatusBar(static_cast<int>(fields.size()));
    std::vector<int> widths;
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (i == 0) {
            widths.push_back(-1); // the message field stretches
        } else {
            const int text = status_->GetTextExtent(fields[i]).GetWidth();
            widths.push_back(std::max(text + FromDIP(24), FromDIP(80)));
        }
    }
    status_->SetStatusWidths(static_cast<int>(widths.size()), widths.data());
}

void AuiFrame::setStatusText(const wxString& text, int field)
{
    if (status_ != nullptr) status_->SetStatusText(text, field);
}

void AuiFrame::addCanvas(LayerCanvas* canvas)
{
    if (canvas != nullptr && std::find(canvases_.begin(), canvases_.end(), canvas) == canvases_.end()) {
        canvases_.push_back(canvas);
    }
}

void AuiFrame::removeCanvas(LayerCanvas* canvas)
{
    canvases_.erase(std::remove(canvases_.begin(), canvases_.end(), canvas), canvases_.end());
}

void AuiFrame::armScreenshot()
{
    if (!startup_.screenshotMode() || screenshotDone_) return;
    if (!canvases_.empty()) {
        // the first canvas counts its painted frames
        LayerCanvas* canvas = canvases_.front();
        canvas->setContinuousRepaint(true);
        canvas->setAnimation(60);
        canvas->onFrame = [this](std::uint64_t frame) {
            if (frame >= static_cast<std::uint64_t>(startup_.screenshotFrames)) takeScreenshot();
        };
        canvas->requestRefresh();
    } else {
        // no canvas here: count the ticks of a 60 Hz timer (about two seconds)
        ticks_ = 0;
        screenshotTimer_.Start(16, wxTIMER_CONTINUOUS);
    }
}

void AuiFrame::onScreenshotTick(wxTimerEvent&)
{
    if (++ticks_ >= startup_.screenshotFrames) takeScreenshot();
}

bool AuiFrame::saveAllWindowsPicture(const std::filesystem::path& file)
{
    std::vector<AuiFrame*> shown;
    for (AuiFrame* frame : windows()) {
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
        for (AuiFrame* frame : shown) {
            wxImage part = captureWindow(frame);
            if (!part.IsOk()) continue;
            log::get("cxx661.ui")->info("window '{}' {}x{}", frame->GetTitle().ToStdString(), part.GetWidth(),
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
    log::get("cxx661.ui")->info("screenshot {}: {} ({} window(s))", ok ? "saved" : "FAILED", file.string(), shown.size());
    return ok;
}

bool AuiFrame::savePicture(const std::filesystem::path& file)
{
    wxImage picture = captureWindow(this);
    if (!picture.IsOk()) return false;
    std::error_code ec;
    if (file.has_parent_path()) std::filesystem::create_directories(file.parent_path(), ec);
    return picture.SaveFile(wxString::FromUTF8(file.string()), wxBITMAP_TYPE_PNG);
}

void AuiFrame::onSavePicture(wxCommandEvent&)
{
    wxFileDialog dialog(this, "Save a picture of the window", "", "cxx661.png", "PNG image (*.png)|*.png",
                         wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dialog.ShowModal() != wxID_OK) return;
    if (!savePicture(dialog.GetPath().ToStdString())) {
        wxMessageBox("The picture could not be saved", GetTitle(), wxOK | wxICON_ERROR, this);
    }
}

void AuiFrame::takeScreenshot()
{
    if (screenshotDone_) return;
    screenshotDone_ = true;
    screenshotTimer_.Stop();
    if (!canvases_.empty()) canvases_.front()->onFrame = nullptr;
    saveAllWindowsPicture(startup_.screenshot);
    wxTheApp->CallAfter([] {
        for (AuiFrame* frame : windows()) frame->Close(true);
    });
}

wxString AuiFrame::aboutText(const wxString& program)
{
    return wxString::Format("%s version %s\nbuilding date: %s\n\nC++23 port: wxWidgets %s, OpenGL 3.3 Core profile "
                             "through glad (reentrant GladGLContext)",
                             program, wxString::FromUTF8(toolkitVersion()), wxString::FromUTF8(buildDate()),
                             wxString(wxVERSION_STRING));
}

void AuiFrame::onAbout(wxCommandEvent&)
{
    showAbout(this, GetTitle().ToStdString());
}

void AuiFrame::onViewPane(wxCommandEvent& event)
{
    const std::size_t index = static_cast<std::size_t>(event.GetId() - ID_VIEW_PANE);
    if (index >= panes_.size()) return;
    showPane(panes_[index].name, !isPaneShown(panes_[index].name));
}

void AuiFrame::onUpdateViewPane(wxUpdateUIEvent& event)
{
    const std::size_t index = static_cast<std::size_t>(event.GetId() - ID_VIEW_PANE);
    if (index < panes_.size()) event.Check(isPaneShown(panes_[index].name));
}

void AuiFrame::onPaneClose(wxAuiManagerEvent& event)
{
    // the pane is hidden (not destroyed); the View menu shows it again
    event.Skip();
}

void AuiFrame::onResetLayout(wxCommandEvent&)
{
    resetPerspective();
}

void AuiFrame::onClose(wxCloseEvent&)
{
    closeWindow();
}

void AuiFrame::closeWindow()
{
    savePerspective();
    screenshotTimer_.Stop();
    for (LayerCanvas* canvas : canvases_) canvas->onFrame = nullptr;
    manager_.UnInit();
    Destroy();
}

} // namespace arinc661::wxui
