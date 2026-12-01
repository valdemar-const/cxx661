// The main windows of the three programs: the CDS server (console with the
// displays as dockable panes), the UA test client and the Definition File
// editor. They own the model and wire panels, canvas and network together;
// all toolkit logic lives in the arinc661 libraries. Every window is laid
// out by wxAUI (dockable panes, tool bar, View menu, remembered layout).
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <set>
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
#include "arinc661/net/transport.h"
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

/// One opened Definition File of the editor: a tab with the canvas of one
/// of its layers, and the undo/redo stacks (snapshots of a layer).
struct EditorTab {
    /// A layer as it was before a change.
    struct Snapshot {
        LayerId layer{0};
        Layer content;
        WidgetId selected{0}; // selected widget at the time of the snapshot
    };

    wxWindow* page{nullptr};       // the notebook page (info strip + canvas)
    wxStaticText* info{nullptr};   // "Layer ... 10000 x 10000"
    LayerCanvas* canvas{nullptr};
    std::filesystem::path file;
    std::string name;              // DF name ("Default" for a new file)
    std::set<LayerId> layerIds;    // the layers of this Definition File
    LayerId shownLayer{0};         // the layer drawn in the canvas
    bool modified{false};
    std::vector<Snapshot> undo;
    std::vector<Snapshot> redo;
};

/// The Definition File editor ("ARINC 661 Editor"): a tool bar (files, undo,
/// grid, zoom, snapshot, run), dockable panes for the widget tree (with its
/// filter) and the properties, a tab per Definition File with the canvas of
/// one of its layers, the output table and a status bar (cursor, zoom).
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

    EditorTab* currentTab() const;
    EditorTab* tabForPage(wxWindow* page) const;
    EditorTab* addTab(const std::filesystem::path& file, const std::string& name, bool modified);
    /// Closes a document (asks to save when `askToSave`); false when cancelled.
    bool closeTab(EditorTab& tab, bool askToSave);
    /// After the page of a document disappeared: forget it, show the welcome page if none is left.
    void afterTabClosed(EditorTab* tab);
    void detachTab(EditorTab& tab);
    void activateTab(EditorTab* tab);
    void updateTabTitle(EditorTab& tab);
    void updateWindowTitle();
    void showWelcome(bool show);

    bool save(EditorTab& tab, bool saveAs);
    bool saveSnapshot(EditorTab& tab);
    void markModified(EditorTab& tab, bool modified);
    void refreshTree(EditorTab& tab);
    void showLayer(EditorTab& tab, const Layer& layer);
    void updateInfo(EditorTab& tab);
    void pushUndo(EditorTab& tab, const Layer& layer);
    void undo(EditorTab& tab);
    void redo(EditorTab& tab);
    void updateUndoTools();

    void onTreeSelection(const Layer* layer, const Widget* widget);
    void onWidgetClicked(EditorTab& tab, const Layer* layer, const Widget* widget);
    void onContextMenu(EditorTab& tab, Layer* layer, Widget* widget, const wxPoint& screenPoint);
    void onRootContextMenu(const wxPoint& screenPoint);
    void addLayer(EditorTab& tab);
    /// `where`: 0 under, 1 before, 2 after, 3 delete the sibling.
    void addWidget(EditorTab& tab, Layer& layer, const Widget* parent, const Widget* sibling, int where);
    /// Creates a widget of a given type (what the chooser returns).
    void createWidget(EditorTab& tab, Layer& layer, const Widget* parent, const Widget* sibling, int where,
                      const std::string& type);
    /// J661_SMOKE=edit: the editing paths without a user.
    void smokeEdit();
    /// J661_SMOKE=layout: the saved layout must show every pane again.
    void smokeLayout();
    void deleteWidget(EditorTab& tab, Layer& layer, Widget& widget);
    void deleteLayer(EditorTab& tab, Layer& layer);
    void deleteSelection();
    void onPropertyEdited(EditorTab& tab, const Widget* widget, const std::string& name, const std::string& rawText);
    void onDragStarted(EditorTab& tab, Layer& layer, Widget& widget);
    void onDragged(EditorTab& tab, Layer& layer, Widget& widget, std::int64_t x, std::int64_t y);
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

    EditorConfig config_;
    CdsDefinition definition_;
    TextRasterizerWx textRasterizer_;
    ImageLoaderWx imageLoader_;
    LogPanel* log_{nullptr};
    WidgetTreePanel* tree_{nullptr};
    PropertyPanel* properties_{nullptr};
    wxAuiNotebook* notebook_{nullptr};
    wxPanel* welcome_{nullptr};
    wxAuiToolBar* toolBar_{nullptr};
    wxComboBox* zoomChoice_{nullptr};
    wxMenu* recentMenu_{nullptr};
    std::vector<std::unique_ptr<EditorTab>> tabs_;
    std::vector<std::filesystem::path> recentFiles_;
    bool snapToGrid_{false};
    bool showGrid_{false};
};

} // namespace arinc661::wxui
