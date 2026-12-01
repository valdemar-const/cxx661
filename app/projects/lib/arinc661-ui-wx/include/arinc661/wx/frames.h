// The main windows of the three programs: the CDS server (console with the
// connection panel and the logger, plus one window per display), the UA test
// client and the Definition File editor. They own the model and wire panels,
// canvas and network together; all toolkit logic lives in the arinc661
// libraries.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
#include <vector>

#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/frame.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/timer.h>

#include "arinc661/core/config.h"
#include "arinc661/core/model.h"
#include "arinc661/core/runtime.h"
#include "arinc661/net/transport.h"
#include "arinc661/wx/app_support.h"
#include "arinc661/wx/export.h"
#include "arinc661/wx/gl_canvas.h"
#include "arinc661/wx/panels.h"
#include "arinc661/wx/rasterizer.h"

class wxButton;
class wxNotebook;
class wxSplitterWindow;
class wxStatusBar;

namespace arinc661::wxui {

/// Base of the three main windows: command line handling (including the
/// screenshot option used by automated checks) and the About box.
class ARINC661_UI_WX_API FrameBase : public wxFrame {
public:
    FrameBase(const StartupOptions& startup);
    ~FrameBase() override;

    /// Step 1: creates the native window (children can be added afterwards).
    bool createWindow(const wxString& title, const wxSize& size = wxSize(1280, 800),
                      long style = wxDEFAULT_FRAME_STYLE, const wxPoint& position = wxDefaultPosition);
    /// Step 2: shows the window; in screenshot mode without taking focus and
    /// (on Windows) behind the other windows.
    bool show();
    /// The canvas of the window, drawn into the picture (nullptr: none).
    void setCanvas(LayerCanvas* canvas) { canvas_ = canvas; }
    [[nodiscard]] LayerCanvas* screenshotCanvas() const { return canvas_; }
    /// Starts the screenshot countdown of the program (done by the main
    /// window once every window is shown).
    void armScreenshot();
    /// Picture of every window of the program, as a PNG file.
    static bool saveAllWindowsPicture(const std::filesystem::path& file);
    void onAbout(wxCommandEvent&);
    // in screenshot mode the window never asks for the focus
    bool AcceptsFocus() const override { return !startup_.screenshotMode(); }
    bool AcceptsFocusFromKeyboard() const override { return !startup_.screenshotMode(); }

    [[nodiscard]] const StartupOptions& startup() const { return startup_; }
    /// Text of the About box: "<program> version <version>\nbuilding date: <date>".
    static wxString aboutText(const wxString& program);

private:
    void onScreenshotTick(wxTimerEvent&);
    void takeScreenshot();

    StartupOptions startup_;
    LayerCanvas* canvas_{nullptr};
    wxTimer screenshotTimer_;
    int ticks_{0};
    bool screenshotDone_{false};
};

/// One display of the cockpit configuration: a black window titled with the
/// display name, sized like the display (10000 units = 100 mm = 378 pixels),
/// showing the layers of its default layout.
class ARINC661_UI_WX_API DisplayFrame final : public FrameBase {
public:
    DisplayFrame(const std::string& name, const StartupOptions& startup);
    ~DisplayFrame() override;

    bool create(CdsDefinition& def, CdsRuntime& runtime, render::TextRasterizer& text, render::ImageLoader& images,
                const Color& background);
    /// Places the layers of a window of the display (units of the configuration).
    void addLayer(const Layer& layer, int x, int y, int width, int height, double pixelsPerUnit);
    void finishLayout(int width, int height, double pixelsPerUnit);
    LayerCanvas& canvas() { return *canvasOwned_; }

private:
    std::string name_;
    LayerCanvas* canvasOwned_{nullptr}; // owned by the window hierarchy
    std::vector<CanvasLayer> layers_;
};

/// The console of the CDS server ("ARINC 661 Server"): menu bar, the
/// connection panel (Disconnect / Connect toggle, choice of the UI) and the
/// logger area; the displays open in their own windows.
class ARINC661_UI_WX_API ServerFrame final : public FrameBase {
public:
    ServerFrame(const ServerConfig& config, const std::filesystem::path& configFile, const StartupOptions& startup);
    ~ServerFrame() override;

    bool create();
    /// Reloads the Definition Files of the configuration.
    void reloadDefinition();

private:
    void buildMenu();
    void buildContent();
    void openDisplays();
    void closeDisplays();
    void startTransport();
    void stopTransport();
    void onToggleConnect(wxCommandEvent&);
    void onMessageFromNetwork(const std::vector<std::byte>& message, const net::Peer& from);
    void onNetworkState(bool running, const std::string& detail);
    void sendNotifications();
    void onTrace(std::size_t from);
    void onOpenConfig();
    void onClose(wxCloseEvent&);
    void onPerformanceOptions(wxCommandEvent&);

    ServerConfig config_;
    std::filesystem::path configFile_;
    CdsDefinition definition_;
    std::unique_ptr<CdsRuntime> runtime_;
    std::unique_ptr<net::Transport> transport_;
    TextRasterizerWx textRasterizer_;
    ImageLoaderWx imageLoader_;
    LogPanel* log_{nullptr};
    wxButton* connectButton_{nullptr};
    wxChoice* uiChoice_{nullptr};
    std::vector<DisplayFrame*> displays_; // owned by the window hierarchy
    std::size_t traceSeen_{0};
    bool connected_{false};
};

/// The UA test tool ("ARINC 661 Client"): toolbar "Connexion" (Load,
/// Connect), the tab "Tree" with the layer/widget tree, the message tree and
/// the element panel, and the logger area.
class ARINC661_UI_WX_API ClientFrame final : public FrameBase {
public:
    ClientFrame(const ClientConfig& config, const std::filesystem::path& configFile, const StartupOptions& startup);
    ~ClientFrame() override;

    bool create();
    /// Opens Definition Files (the "Load" action).
    void loadFiles(const std::vector<std::filesystem::path>& files);

private:
    void buildMenu();
    void buildToolbar(wxSizer* parent);
    void buildContent();
    void connect();
    void disconnect();
    void onToggleConnect(wxCommandEvent&);
    void onLoad(wxCommandEvent&);
    void onNetworkState(bool running, const std::string& detail);
    void onMessageFromCds(const std::vector<std::byte>& message, const net::Peer& from);
    void onTreeSelection(const Layer* layer, const Widget* widget);
    void sendMessages(std::vector<PendingMessage> messages);
    void onClose(wxCloseEvent&);

    ClientConfig config_;
    std::filesystem::path configFile_;
    CdsDefinition definition_;
    std::unique_ptr<net::Transport> transport_;
    LogPanel* log_{nullptr};
    WidgetTreePanel* tree_{nullptr};
    MessagePanel* messages_{nullptr};
    ElementPanel* element_{nullptr};
    wxButton* loadButton_{nullptr};
    wxButton* connectButton_{nullptr};
    const Layer* selectedLayer_{nullptr};
    const Widget* selectedWidget_{nullptr};
    bool connected_{false};
};

/// One opened Definition File of the editor: the tree, the property table
/// and the graphical panel.
struct EditorTab {
    wxNotebook* notebook{nullptr};
    wxWindow* page{nullptr};
    wxSplitterWindow* splitter{nullptr};
    WidgetTreePanel* tree{nullptr};
    PropertyPanel* properties{nullptr};
    LayerCanvas* canvas{nullptr};
    wxChoice* uiChoice{nullptr};
    std::filesystem::path file;
    std::string name;   // DF name ("Default" for a new file)
    std::set<LayerId> layerIds; // the layers of this Definition File
    bool modified{false};
};

/// The Definition File editor ("ARINC 661 Editor").
class ARINC661_UI_WX_API EditorFrame final : public FrameBase {
public:
    EditorFrame(const EditorConfig& config, const StartupOptions& startup);
    ~EditorFrame() override;

    bool create();
    /// Opens a Definition File in a new tab; false when it cannot be read.
    bool openFile(const std::filesystem::path& file);
    /// Creates a new Definition File (tab "Default").
    void newDefinition();

private:
    void buildMenu();
    void buildToolbar();
    void buildContent();
    EditorTab* currentTab();
    EditorTab* addTab(const std::filesystem::path& file, const std::string& name, bool modified);
    void closeTab(std::size_t index);
    bool save(EditorTab& tab, bool saveAs);
    bool saveSnapshot(EditorTab& tab);
    void markModified(EditorTab& tab, bool modified);
    void refreshTree(EditorTab& tab);
    void onTreeSelection(EditorTab& tab, const Layer* layer, const Widget* widget);
    void onContextMenu(EditorTab& tab, Layer* layer, Widget* widget, wxPoint point);
    void onRootContextMenu(EditorTab& tab, wxPoint point);
    void addLayer(EditorTab& tab);
    /// `where`: 0 under, 1 before, 2 after, 3 delete the sibling.
    void addWidget(EditorTab& tab, Layer& layer, const Widget* parent, const Widget* sibling, int where);
    void deleteWidget(EditorTab& tab, Layer& layer, Widget& widget);
    void onPropertyEdited(EditorTab& tab, const Widget* widget, const std::string& name, const std::string& rawText);
    void setStatusBar(const wxString& text);
    void onRunServer(wxCommandEvent&);
    void onOpenClient(wxCommandEvent&);
    void onClose(wxCloseEvent&);

    EditorConfig config_;
    CdsDefinition definition_;
    TextRasterizerWx textRasterizer_;
    ImageLoaderWx imageLoader_;
    LogPanel* log_{nullptr};
    wxNotebook* notebook_{nullptr};
    wxChoice* uiChoice_{nullptr};
    wxStatusBar* status_{nullptr};
    std::vector<EditorTab> tabs_;
    bool snapToGrid_{false};
    bool showGrid_{false};
};

} // namespace arinc661::wxui
