// Shared plumbing of the three wxWidgets programs: command line handling
// (including the --screenshot option used by automated checks), the base
// window with its wxAUI manager (dockable panes, tool bar, View menu, saved
// layout, status bar), and logging into a panel.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include <wx/aui/framemanager.h>
#include <wx/app.h>
#include <wx/frame.h>
#include <wx/timer.h>

#include "arinc661/editor/dispatch.h"
#include "arinc661/wx/export.h"

class wxAuiManagerEvent;
class wxAuiToolBar;
class wxMenu;
class wxMenuBar;
class wxStatusBar;

namespace arinc661::wxui {

class LayerCanvas;

/// What the command line asked for.
struct ARINC661_UI_WX_API StartupOptions {
    /// `--screenshot <file.png>`: start, draw about 120 frames, save the
    /// window picture, exit. Empty when not requested.
    std::filesystem::path screenshot;
    /// `--config <file>` or the first free argument.
    std::filesystem::path config;
    /// `--file <file>`: a Definition File to open (editor).
    std::filesystem::path openFile;
    /// Number of frames drawn before the screenshot is taken (default 120).
    int screenshotFrames{120};
    /// Message shown in a dialog before anything else (bad arguments).
    std::string error;

    [[nodiscard]] bool screenshotMode() const { return !screenshot.empty(); }
};

ARINC661_UI_WX_API StartupOptions parseCommandLine(int argc, char** argv);

/// Base of the three programs: image handlers, command line, default
/// configuration lookup (working directory, then the program's directory)
/// and the settings store of the toolkit (pane layouts, recent files).
class ARINC661_UI_WX_API ToolkitApp : public wxApp {
public:
    /// `factory` creates the main window for the startup options (may return null).
    using FrameFactory = std::function<wxFrame*(const StartupOptions&)>;

    ToolkitApp(const char* programName, const char* defaultConfigName, FrameFactory factory);

    bool OnInit() override;
    int OnExit() override;

    [[nodiscard]] std::filesystem::path configPath() const { return configPath_; }

private:
    std::string programName_;
    std::string defaultConfigName_;
    FrameFactory factory_;
    std::filesystem::path configPath_;
};

/// Fills `config` with the configuration path to use: the given path, the
/// default name in the working directory, or next to the program.
ARINC661_UI_WX_API bool resolveConfigPath(const std::filesystem::path& given, const char* defaultName,
                                           std::filesystem::path& config);

/// Flags of every wxAUI manager of the toolkit: live resize of the panes,
/// a transparent drag hint (rectangle hint where the desktop has no
/// compositing) and a highlighted active pane, for smooth updates without
/// flicker while the panes are moved or resized.
ARINC661_UI_WX_API unsigned int auiManagerFlags();

/// Flags of the tabbed documents (wxAuiNotebook): movable tabs, scroll
/// arrows when they do not fit, a list of the tabs, a close button on
/// every tab and closing with the middle button.
ARINC661_UI_WX_API unsigned long notebookStyle();

/// Call before the frame is created: the window will not take the focus when
/// it appears (screenshot mode).
ARINC661_UI_WX_API void prepareNonActivating(wxFrame* frame);
/// Call after the frame is shown: on Windows also puts it behind the other
/// windows (a covered window still draws there; elsewhere it may stop).
ARINC661_UI_WX_API void lowerBehindOthers(wxWindow* window);

/// Rectangle of the native window on the display (decorations included where
/// the platform has them).
[[nodiscard]] ARINC661_UI_WX_API wxRect nativeWindowRect(wxWindow* window);
/// Picture of a window and its widgets, drawn off screen by the platform
/// (independent of what the display shows); an empty image where the platform
/// cannot do it.
[[nodiscard]] ARINC661_UI_WX_API wxImage renderWindowOffScreen(wxWindow* window);
/// Diagnostic (GTK): one line per native widget under `window` with its
/// state, allocation and window; empty elsewhere.
[[nodiscard]] ARINC661_UI_WX_API std::string dumpWidgetTree(wxWindow* window);
/// Saves the client area picture of a wxGLCanvas (OpenGL read-back) as PNG.
ARINC661_UI_WX_API bool saveCanvasPicture(LayerCanvas& canvas, const std::filesystem::path& file);

/// Shows the About box of a program of the toolkit.
ARINC661_UI_WX_API void showAbout(wxWindow* parent, const std::string& program);

/// Version of the toolkit ("0.3.0").
ARINC661_UI_WX_API std::string_view toolkitVersion();

/// The main thread queue of the command layer for wxWidgets: a task posted
/// from another thread (the script worker, the management server) runs on
/// the main thread through wxApp::CallAfter (thread-safe); a task posted on
/// the main thread runs at once.
class ARINC661_UI_WX_API WxMainThreadQueue final : public editor::MainThreadQueue {
public:
    void post(std::function<void()> task) override;
};

/// Base window of the three programs: a wxFrame whose client area is laid
/// out by a wxAuiManager. Tool bars and panes are added with addToolBar()
/// and addPane(); the View menu lists the panes, the layout is remembered
/// between sessions (screenshot runs use the default layout) and the
/// OpenGL canvases are composed into the screenshot.
class ARINC661_UI_WX_API AuiFrame : public wxFrame {
public:
    explicit AuiFrame(const StartupOptions& startup);
    ~AuiFrame() override;

    /// Step 1: creates the native window (menus, panes and tool bars are added afterwards).
    bool createWindow(const wxString& title, const wxSize& size = wxSize(1280, 800),
                      long style = wxDEFAULT_FRAME_STYLE, const wxPoint& position = wxDefaultPosition);
    /// Step 2: applies the saved layout, shows the window; in screenshot mode
    /// without taking focus and (on Windows) behind the other windows.
    bool show();
    // in screenshot mode the window never asks for the focus
    bool AcceptsFocus() const override { return !startup_.screenshotMode(); }
    bool AcceptsFocusFromKeyboard() const override { return !startup_.screenshotMode(); }

    [[nodiscard]] const StartupOptions& startup() const { return startup_; }
    [[nodiscard]] wxAuiManager& manager() { return manager_; }

    // --- menus ----------------------------------------------------------------
    /// The menu bar of the window (created on demand).
    wxMenuBar* menuBar();
    /// Appends a menu to the menu bar and returns it.
    wxMenu* addMenu(const wxString& title);
    /// The "View" menu (panes, layout); append view options to it.
    wxMenu* viewMenu();
    /// Ends the View menu ("Reset layout"); call once every pane is added.
    void finishPanes();
    /// Appends a menu item with an icon and an optional accelerator.
    wxMenuItem* addMenuItem(wxMenu* menu, int id, const wxString& label, const wxString& help = wxEmptyString,
                            const wxBitmapBundle& icon = {});

    // --- panes ----------------------------------------------------------------
    /// Adds a dockable pane; `name` identifies it in the View menu and the saved layout.
    void addPane(wxWindow* window, const wxAuiPaneInfo& info, const wxString& name, const wxString& caption,
                 const wxBitmapBundle& icon = {}, bool closeable = true);
    /// Adds the centre pane of the window (the documents of the editor, the
    /// element panel of the client). `name` must be stable: the saved layout
    /// is applied to the panes it knows by name, an unknown pane would stay hidden.
    void addCentrePane(wxWindow* window, const wxString& name);
    /// Creates a tool bar (add the tools, call its Realize(), then dockToolBar()).
    wxAuiToolBar* createToolBar();
    /// Docks a realized tool bar at the top (row 0 = the main tool bar, 1 = a second row).
    void dockToolBar(wxAuiToolBar* bar, const wxString& name, int row = 0);
    /// Shows or hides a pane by name.
    void showPane(const wxString& name, bool show = true);
    [[nodiscard]] bool isPaneShown(const wxString& name);
    /// Re-opens the "Output" pane (used when an error arrives).
    void showOutputPane();

    // --- layout ---------------------------------------------------------------
    /// Remembers the current pane layout (screenshot runs do not touch the settings).
    void savePerspective();
    /// Applies the remembered layout (nothing when none was saved yet).
    /// CXX661_LAYOUT=<layout> or CXX661_LAYOUT=@<settings file> applies that
    /// arrangement instead, in screenshot runs too: the check of a report
    /// sees what the person sees, and the settings stay untouched.
    /// A layout saved by an older build follows the current arrangement
    /// rules after migrateLayout().
    void restorePerspective();
    /// Applies a saved layout: the panes it names take its state, the others
    /// keep the visibility they were added with.
    void applyPerspective(const wxString& saved);
    /// Goes back to the default arrangement at once and forgets the saved one.
    void resetPerspective();
    /// Number of the arrangement rules the window is built with. A saved
    /// layout remembers its number: a lower one gets migrateLayout().
    static constexpr std::uint32_t layoutVersion = 2;

    // --- status bar -----------------------------------------------------------
    /// Status bar with the given fields; the first one stretches.
    void createStatusBar(const std::vector<wxString>& fields);
    void setStatusText(const wxString& text, int field = 0);

    // --- canvases (OpenGL) ----------------------------------------------------
    void addCanvas(LayerCanvas* canvas);
    void removeCanvas(LayerCanvas* canvas);
    [[nodiscard]] const std::vector<LayerCanvas*>& canvases() const { return canvases_; }

    // --- screenshots ----------------------------------------------------------
    /// Starts the screenshot countdown of the program (done by the main
    /// window once every pane is shown).
    void armScreenshot();
    /// Picture of every window of the program, as a PNG file.
    static bool saveAllWindowsPicture(const std::filesystem::path& file);
    /// Picture of this window (widgets and canvases), as a PNG file.
    bool savePicture(const std::filesystem::path& file);
    /// "Save a picture" menu action: asks for the file, saves the picture.
    void onSavePicture(wxCommandEvent&);
    void onAbout(wxCommandEvent&);
    static wxString aboutText(const wxString& program);

protected:
    /// A layout saved with the arrangement rules of an older build was just
    /// applied: the window moves what the newer rules arrange differently
    /// (the default share of the panes that were never resized by hand).
    virtual void migrateLayout(std::uint32_t savedVersion) { wxUnusedVar(savedVersion); }
    /// Key of a setting of this window ("/editor/Layout").
    [[nodiscard]] wxString settingsPath(const wxString& key) const;
    /// Text of a field of the status bar (the self-checks read what the person would read).
    [[nodiscard]] wxString statusText(int field = 0) const { return status_ != nullptr ? status_->GetStatusText(field) : wxString(); }
    /// Closing: the derived class vetoes the event or calls closeWindow().
    virtual void onClose(wxCloseEvent& event);
    /// Saves the layout, releases the panes and destroys the window.
    void closeWindow();
    /// Section of the settings holding the layouts and the recent files ("editor").
    virtual wxString settingsSection() const = 0;
    /// Called once the window is shown (nothing by default).
    virtual void onShown() {}

private:
    void onScreenshotTick(wxTimerEvent&);
    void takeScreenshot();
    void onViewPane(wxCommandEvent&);
    void onUpdateViewPane(wxUpdateUIEvent&);
    void onPaneClose(wxAuiManagerEvent&);
    void onResetLayout(wxCommandEvent&);
    void onDumpTick(wxTimerEvent&);

    struct PaneEntry {
        wxString name;
        wxString caption;
        wxBitmapBundle icon;
    };

    StartupOptions startup_;
    wxAuiManager manager_;
    wxMenuBar* menuBar_{nullptr};
    wxMenu* viewMenu_{nullptr};
    wxStatusBar* status_{nullptr};
    std::vector<PaneEntry> panes_;
    // every pane with an icon (the View menu lists only `panes_`)
    std::vector<PaneEntry> icons_;
    std::vector<LayerCanvas*> canvases_;
    wxTimer screenshotTimer_;
    int ticks_{0};
    bool screenshotDone_{false};
    bool shown_{false};
    // CXX661_GTK_DUMP=<file>: diagnostic dump of the native widgets (GTK only)
    wxTimer dumpTimer_;
    std::string dumpFile_;
    // the arrangement the window was built with (put back by "Reset layout")
    wxString defaultPerspective_;
    // CXX661_LAYOUT applied a saved arrangement: it is shown but never saved over the settings
    bool forcedLayout_{false};
};

} // namespace arinc661::wxui
