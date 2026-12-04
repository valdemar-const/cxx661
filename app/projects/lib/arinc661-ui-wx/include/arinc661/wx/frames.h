// The main windows of the three programs: the CDS server (console with the
// displays as dockable panes), the UA test client and the Definition File
// editor. They own the model and wire panels, canvas and network together;
// all toolkit logic lives in the arinc661 libraries. Every window is laid
// out by wxAUI (dockable panes, tool bar, View menu, remembered layout).
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <vector>

#include <wx/aui/auibar.h>
#include <wx/aui/auibook.h>
#include <wx/choice.h>
#include <wx/combobox.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>

#include "arinc661/core/config.h"
#include "arinc661/core/model.h"
#include "arinc661/core/runtime.h"
#include "arinc661/editor/editor.h"
#include "arinc661/net/transport.h"
#include "arinc661/rpc/api.h"
#include "arinc661/rpc/server.h"
#include "arinc661/script/runtime.h"
#include "arinc661/wx/api_panels.h"
#include "arinc661/wx/app_support.h"
#include "arinc661/wx/export.h"
#include "arinc661/wx/gl_canvas.h"
#include "arinc661/wx/panels.h"
#include "arinc661/wx/rasterizer.h"

class wxMenu;
class wxStatusBar;

namespace arinc661::wxui {

// ---------------------------------------------------------------------------
// the CDS server
// ---------------------------------------------------------------------------

/// The console of the CDS server ("ARINC 661 Server"): a tool bar with the
/// start/stop toggle and the look and feel choice, one dockable pane per
/// display of the cockpit configuration (floatable to another monitor),
/// the server log and a status bar with the connection state.
class ARINC661_UI_WX_API ServerFrame final : public AuiFrame {
public:
    ServerFrame(const ServerConfig& config, const std::filesystem::path& configFile, const StartupOptions& startup);
    ~ServerFrame() override;

    bool create();

private:
    void buildMenus();
    void buildToolBar();
    void buildPanes();
    /// Reads the configuration: definition files, runtime and displays.
    void loadDefinition();
    void openDisplays();
    void closeDisplays();
    void startTransport();
    void stopTransport();
    void updateConnectionUi();
    void onToggleConnect();
    void onMessageFromNetwork(const std::vector<std::byte>& message, const net::Peer& from);
    void onNetworkState(bool running, const std::string& detail);
    void sendNotifications();
    void onTrace(std::size_t from);
    void onPerformanceOptions(wxCommandEvent&);
    void onOpenConfiguration();
    void onDisplayCursor(const Layer* layer, double x, double y);
    void onLogAppend(LogLevel level);
    void onClose(wxCloseEvent&) override;
    [[nodiscard]] wxString settingsSection() const override { return "server"; }

    ServerConfig config_;
    std::filesystem::path configFile_;
    CdsDefinition definition_;
    std::unique_ptr<CdsRuntime> runtime_;
    std::unique_ptr<net::Transport> transport_;
    TextRasterizerWx textRasterizer_;
    ImageLoaderWx imageLoader_;
    LogPanel* log_{nullptr};
    wxAuiToolBar* toolBar_{nullptr};
    wxChoice* uiChoice_{nullptr};
    std::vector<LayerCanvas*> displays_; // owned by the pane hierarchy
    std::size_t traceSeen_{0};
    bool connected_{false};
};

// ---------------------------------------------------------------------------
// the UA test client
// ---------------------------------------------------------------------------

/// The UA test tool ("ARINC 661 Client"): a tool bar with the Definition
/// Files and the CDS endpoint, the tree of layers and widgets, the element
/// under test, the outbox of queued messages and the communication log.
class ARINC661_UI_WX_API ClientFrame final : public AuiFrame {
public:
    ClientFrame(const ClientConfig& config, const std::filesystem::path& configFile, const StartupOptions& startup);
    ~ClientFrame() override;

    bool create();
    /// Opens Definition Files (the "Open" action).
    void loadFiles(const std::vector<std::filesystem::path>& files);

private:
    void buildMenus();
    void buildToolBar();
    void buildPanes();
    void connect();
    void disconnect();
    void updateConnectionUi();
    void updateStatus();
    void onToggleConnect();
    void onLoad();
    void onEndpoint();
    void onNetworkState(bool running, const std::string& detail);
    void onMessageFromCds(const std::vector<std::byte>& message, const net::Peer& from);
    void onTreeSelection(const Layer* layer, const Widget* widget);
    void sendMessages(std::vector<PendingMessage> messages);
    void onLogAppend(LogLevel level);
    void onClose(wxCloseEvent&) override;
    [[nodiscard]] wxString settingsSection() const override { return "client"; }

    ClientConfig config_;
    std::filesystem::path configFile_;
    CdsDefinition definition_;
    std::unique_ptr<net::Transport> transport_;
    LogPanel* log_{nullptr};
    WidgetTreePanel* tree_{nullptr};
    ElementPanel* element_{nullptr};
    OutboxPanel* outbox_{nullptr};
    wxAuiToolBar* toolBar_{nullptr};
    wxComboBox* endpoint_{nullptr};
    const Layer* selectedLayer_{nullptr};
    const Widget* selectedWidget_{nullptr};
    bool connected_{false};
};

// ---------------------------------------------------------------------------
// the Definition File editor
// ---------------------------------------------------------------------------

/// One opened Definition File of the editor: the notebook page with the
/// canvas of its shown layer. The document itself (file, layers, modified
/// flag, history) lives in the session of the command layer; the frame
/// changes it only through the registry.
struct EditorTab {
    wxWindow* page{nullptr};            // the notebook page (info strip + canvas)
    wxStaticText* info{nullptr};        // "Layer ... 10000 x 10000"
    LayerCanvas* canvas{nullptr};
    editor::Document* doc{nullptr};     // owned by EditorSession
};

/// The Definition File editor ("ARINC 661 Editor"): a tool bar (files, undo,
/// grid, zoom, snapshot, run), dockable panes for the widget tree (with its
/// filter) and the properties, a tab per Definition File with the canvas of
/// one of its layers, the output table and a status bar (cursor, zoom).
class WxMainThreadQueue;

/// The Definition File editor ("ARINC 661 Editor"): a tool bar (files, undo,
/// grid, zoom, snapshot, run), dockable panes for the widget tree (with its
/// filter), the properties, the history of changes, the output table and the
/// Lua console, a tab per Definition File with the canvas of one of its
/// layers, and a status bar (cursor, zoom, API address). Every change goes
/// through the command layer (arinc661-editor-core): the menus and the mouse
/// use the same commands as the Lua scripts and the local management server.
class ARINC661_UI_WX_API EditorFrame final : public AuiFrame {
public:
    EditorFrame(const EditorConfig& config, const StartupOptions& startup);
    ~EditorFrame() override;

    bool create();
    /// Opens a Definition File in a new tab; false when it cannot be read.
    bool openFile(const std::filesystem::path& file);
    /// Creates a new Definition File (tab "Default").
    void newDefinition();

private:
    void buildMenus();
    void buildToolBar();
    void buildPanes();
    /// The view options (grid, zoom) and the end of the View menu, once the panes are listed.
    void finishMenus();
    void loadRecent();
    void saveRecent();

    // --- the command layer ------------------------------------------------------
    /// Runs a command of the registry for the user; a failure goes to the Output pane.
    editor::CommandResult run(std::string_view name, editor::Value args = editor::Value::object());
    /// The session changed (GUI, script or server): the windows follow.
    void onChanged(const editor::ChangeNotice& notice);
    /// Tree, canvas, properties, titles, history and tools after a change of the current document.
    /// A change of parameters keeps the tree; anything else rebuilds it.
    void refreshAfterChange(const editor::ChangeNotice& notice);
    /// The change a grid event started: the windows follow once that event is over
    /// (the property grid is never rebuilt or refilled inside its own event).
    void followDeferredChange();
    /// Whether the arrow keys, Delete and Escape now act on the selection: the focus is in
    /// the tree (outside its filter box), on the canvas or on the window itself. In the
    /// property grid, the history, the console and the output the same keys edit text there.
    [[nodiscard]] bool selectionKeys() const;
    /// The local management server: start, stop, the address in the status bar.
    void startServer();
    void stopServer();
    void applySettings();
    void openSettings();
    void runConsoleScript(const std::string& source);
    /// CXX661_SMOKE=rpc: the server answered hello, describe, a script, an error with a hint, a screenshot.
    void smokeRpc();
    /// One check of a self-check: `ok`, what was checked, the answer it came from.
    using SmokeCheck = std::function<void(bool ok, const std::string& what, const editor::Value& result)>;
    /// Runs the checks against the local server on a worker thread; logs "smoke: <name> ok".
    void runSmoke(const char* name, std::function<void(const SmokeCheck&)> checks);
    /// CXX661_SMOKE=feedback: rollback, Lua error hints, warnings, rect/scale screenshot, colours by name.
    void smokeFeedback();
    /// CXX661_SMOKE=grid: the property grid is driven the way the keyboard does; every edit applies.
    void smokeGrid();
    /// CXX661_SMOKE=keys: the rows of a new push button are edited with the clicks and
    /// the keys GTK hands to the widgets; the model, the grid and the canvas follow.
    void smokeKeys();

    EditorTab* currentTab() const;
    EditorTab* tabForPage(wxWindow* page) const;
    EditorTab* tabForDocument(const editor::Document* doc) const;
    EditorTab* tabForLayer(LayerId layer) const;
    EditorTab* addTab(editor::Document& doc);
    /// Closes a document (asks to save when `askToSave`); false when cancelled.
    bool closeTab(EditorTab& tab, bool askToSave);
    /// After the page of a document disappeared: the document is closed, the welcome page shows if none is left.
    void afterTabClosed(EditorTab* tab);
    void detachTab(EditorTab& tab);
    void activateTab(EditorTab* tab);
    void updateTabTitle(EditorTab& tab);
    void updateWindowTitle();
    void showWelcome(bool show);

    bool save(EditorTab& tab, bool saveAs);
    bool saveSnapshot(EditorTab& tab);
    void refreshTree(EditorTab& tab);
    void showLayer(EditorTab& tab, const Layer& layer);
    /// Points every canvas (the hidden tabs too) at its layer again: after a
    /// document was opened or closed, a layer added or removed, undo or redo
    /// the layers sit at other places in memory.
    void repointCanvases();
    void updateInfo(EditorTab& tab);
    void undo(EditorTab& tab);
    void redo(EditorTab& tab);
    void updateUndoTools();
    /// Whether a script runs: the user cannot edit meanwhile (the script's entry stays whole).
    bool editingBlocked();

    void onTreeSelection(const Layer* layer, const Widget* widget);
    void onWidgetClicked(EditorTab& tab, const Layer* layer, const Widget* widget);
    void onContextMenu(EditorTab& tab, Layer* layer, Widget* widget, const wxPoint& screenPoint);
    void onRootContextMenu(const wxPoint& screenPoint);
    void addLayer(EditorTab& tab);
    /// `where`: 0 under, 1 before, 2 after, 3 delete the sibling.
    void addWidget(EditorTab& tab, Layer& layer, const Widget* parent, const Widget* sibling, int where);
    /// Creates a widget of a given type (what the chooser returns); returns its identifier.
    WidgetId createWidget(EditorTab& tab, Layer& layer, const Widget* parent, const Widget* sibling, int where,
                          const std::string& type);
    /// CXX661_SMOKE=edit: the editing paths without a user.
    void smokeEdit();
    /// CXX661_SMOKE=layout: the saved layout must show every pane again.
    void smokeLayout();
    void deleteWidget(EditorTab& tab, Layer& layer, Widget& widget);
    void deleteLayer(EditorTab& tab, Layer& layer);
    void deleteSelection();
    /// A row of the property grid changed: the command layer applies it. Returns false and fills `error` when it refuses.
    bool onPropertyEdited(const Widget* widget, const std::string& name, const std::string& rawText, std::string& error);
    /// A property of the layer changed in the grid (Name, AppliID, Width, Height, ContextNumber).
    bool onLayerEdited(const Layer* layer, const std::string& name, const std::string& rawText, std::string& error);
    /// The property grid refused a typed value: the reason goes to the status bar and the Output pane.
    void onValueRefused(const std::string& message);
    void onDragStarted(EditorTab& tab, Layer& layer, Widget& widget);
    void onDragged(EditorTab& tab, Layer& layer, Widget& widget, std::int64_t x, std::int64_t y);
    void onDragEnded(EditorTab& tab, Layer& layer, Widget& widget);
    void setGrid(bool shown);
    void setSnap(bool snap);
    void setZoom(double factor);
    void onZoomChoice(wxCommandEvent&);
    void updateZoomChoice();
    void onCursorMoved(const Layer* layer, double x, double y);
    void onLogAppend(LogLevel level);
    void onRunServer(wxCommandEvent&);
    void onOpenClient(wxCommandEvent&);
    void onSpecification(wxCommandEvent&);
    void onClose(wxCloseEvent&) override;
    [[nodiscard]] wxString settingsSection() const override { return "editor"; }
    /// Layouts saved before Properties took the larger share of the right dock
    /// get that share, unless the person moved the splitter between the two panes.
    void migrateLayout(std::uint32_t savedVersion) override;

    EditorConfig config_;
    CdsDefinition definition_;
    TextRasterizerWx textRasterizer_;
    ImageLoaderWx imageLoader_;
    LogPanel* log_{nullptr};
    WidgetTreePanel* tree_{nullptr};
    PropertyPanel* properties_{nullptr};
    HistoryPanel* history_{nullptr};
    ConsolePanel* console_{nullptr};
    wxAuiNotebook* notebook_{nullptr};
    wxPanel* welcome_{nullptr};
    wxAuiToolBar* toolBar_{nullptr};
    wxComboBox* zoomChoice_{nullptr};
    wxMenu* recentMenu_{nullptr};
    std::vector<std::unique_ptr<EditorTab>> tabs_;
    std::vector<std::filesystem::path> recentFiles_;
    bool snapToGrid_{false};
    bool showGrid_{false};
    bool dragging_{false}; // a drag (or nudge) records its entry: the view is refreshed at its end
    // the change a grid event started: the windows follow when that event is over
    bool refreshDeferred_{false};
    editor::ChangeNotice deferredNotice_{editor::ChangeNotice::Kind::ParamsChanged};
    // the command layer and its front ends
    std::unique_ptr<editor::EditorSession> session_;
    editor::CommandRegistry registry_;
    editor::AppSettings settings_;
    std::unique_ptr<WxMainThreadQueue> queue_;
    std::unique_ptr<script::ScriptRuntime> script_;
    std::unique_ptr<rpc::ApiDispatcher> api_;
    std::unique_ptr<rpc::RpcServer> server_;
};

} // namespace arinc661::wxui
