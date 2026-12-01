// Panels shared by the three programs: the output table (log), the tree of
// layers and widgets with its filter box, the property grid with a help
// box, the widget chooser of the editor, and the panels of the UA test
// client (the element under test and the outbox of queued messages).
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <vector>

#include <spdlog/common.h>

#include <wx/aui/auibar.h>
#include <wx/dataview.h>
#include <wx/gdicmn.h>
#include <wx/panel.h>
#include <wx/propgrid/manager.h>
#include <wx/treelist.h>

#include "arinc661/core/model.h"
#include "arinc661/core/protocol.h"
#include "arinc661/core/widget_catalog.h"
#include "arinc661/wx/export.h"

class wxButton;
class wxChoice;
class wxImageList;
class wxListView;
class wxSearchCtrl;
class wxStaticBitmap;
class wxStaticText;
class wxToolBar;

namespace arinc661::wxui {

// ---------------------------------------------------------------------------
// LogPanel: the "Output" table
// ---------------------------------------------------------------------------

/// Severity of a line of the output table.
enum class LogLevel { Debug = 0, Info = 1, Warning = 2, Error = 3 };

/// One line of the output table.
struct LogEntry {
    LogLevel level{LogLevel::Info};
    wxString time;
    wxString source;
    wxString text;
};

/// The output panel: a table (level, time, source, text) with a filter by
/// level, "Clear", "Save to file" and auto-scroll; colour coded by level.
class LogPanel final : public wxPanel {
public:
    explicit LogPanel(wxWindow* parent);
    /// Installs this panel as the sink of every toolkit logger.
    void attachLogging(spdlog::level::level_enum level = spdlog::level::info);
    /// Appends an information line of the program ("SERVER: ..."), `error` in red.
    void appendLine(const std::string& line, bool error = false);
    void appendLine(const wxString& line, bool error = false) { appendLine(line.ToStdString(), error); }
    void appendEntry(LogLevel level, std::string_view source, std::string_view text);
    void clear();
    void saveToFile(const std::filesystem::path& file);
    /// Lines kept in the window (-1 = unlimited).
    void setMaximumLines(int lines) { maximumLines_ = lines; }
    /// Lines below this level are hidden.
    void setLevelFilter(LogLevel level);
    [[nodiscard]] LogLevel levelFilter() const { return filter_; }
    [[nodiscard]] std::size_t count() const { return entries_.size(); }
    [[nodiscard]] std::size_t errorCount() const { return errors_; }
    [[nodiscard]] std::size_t warningCount() const { return warnings_; }
    /// Called after every appended entry (the frame may re-open the pane).
    std::function<void(LogLevel)> onAppend;
    /// The entry shown at a visible row.
    [[nodiscard]] const LogEntry& entryAt(std::size_t visibleRow) const { return entries_[visible_[visibleRow]]; }

private:
    friend class LogList;
    void rebuildView();
    void onSave(wxCommandEvent&);
    void onLevelFilter(wxCommandEvent&);
    void onAutoScroll(wxCommandEvent&);

    std::vector<LogEntry> entries_;
    std::vector<std::size_t> visible_; // row -> index in entries_
    int maximumLines_{-1};
    LogLevel filter_{LogLevel::Info};
    std::size_t errors_{0};
    std::size_t warnings_{0};
    wxAuiToolBar* bar_{nullptr};
    wxChoice* levelChoice_{nullptr};
    wxListView* list_{nullptr};
    bool autoScroll_{true};
};

// ---------------------------------------------------------------------------
// labels and icons
// ---------------------------------------------------------------------------

/// Name of a widget for the tree: its name, or the type when unnamed.
[[nodiscard]] ARINC661_UI_WX_API wxString widgetName(const Widget& widget);
/// Name of a layer for the tree.
[[nodiscard]] ARINC661_UI_WX_API wxString layerName(const Layer& layer);
/// "A661_PUSH_BUTTON" -> "PUSH_BUTTON" (the prefix of the standard is implied).
[[nodiscard]] ARINC661_UI_WX_API wxString widgetTypeName(std::string_view arincId);
/// Icon of a widget by its category in the catalogue.
[[nodiscard]] ARINC661_UI_WX_API wxBitmapBundle widgetIcon(std::string_view arincType);

/// Title line of a panel: an icon, a title and a muted subtitle.
class HeaderLine final : public wxPanel {
public:
    explicit HeaderLine(wxWindow* parent);
    void set(const wxBitmapBundle& icon, const wxString& title, const wxString& subtitle);
    void clear();

private:
    wxStaticBitmap* icon_{nullptr};
    wxStaticText* title_{nullptr};
    wxStaticText* subtitle_{nullptr};
};

// ---------------------------------------------------------------------------
// WidgetTreePanel
// ---------------------------------------------------------------------------

/// Tree of the definition with three columns (Widget, Type, ID): one node
/// per layer (per Definition File when several are loaded), widgets nested
/// as in the DF. A filter box hides the widgets that do not match.
class WidgetTreePanel final : public wxPanel {
public:
    /// `rootLabel` is shown unless empty ("Layers", the name of a DF ...).
    explicit WidgetTreePanel(wxWindow* parent, const wxString& rootLabel = "Layers");
    ~WidgetTreePanel() override;
    void setDefinition(CdsDefinition* def);
    /// Only the layers accepted by the filter are shown (nullptr: every layer).
    void setLayerFilter(std::function<bool(const Layer&)> filter) { layerFilter_ = std::move(filter); }
    /// Root text of the tree (name of the opened Definition File).
    void setRootLabel(const wxString& label);
    /// Rebuilds the widget nodes of one layer (after adding/removing widgets).
    void rebuildLayer(const Layer& layer);
    void selectWidget(const Layer& layer, const Widget* widget);
    void selectLayer(const Layer& layer);
    /// Selects nothing (keeps the callbacks quiet).
    void clearSelection();
    /// Puts the keyboard focus into the filter box.
    void focusFilter();

    [[nodiscard]] const Layer* selectedLayer() const;
    [[nodiscard]] const Widget* selectedWidget() const;

    /// A node was selected (nullptr, nullptr: nothing selected).
    std::function<void(const Layer*, const Widget*)> onSelect;
    /// Context menu request on a node (editor adds/removes widgets); the
    /// position is in screen coordinates.
    std::function<void(Layer*, Widget*, const wxPoint& screenPoint)> onContextMenu;
    /// Context menu request on the root (the Definition File).
    std::function<void(const wxPoint& screenPoint)> onRootContextMenu;
    /// A layer node was activated (double click, Enter): show the layer.
    std::function<void(const Layer&)> onLayerActivated;

private:
    void onSelection(wxTreeListEvent&);
    /// Forwards a selection to onSelect once per change (programmatic selections
    /// of an unrealized control do not produce the event on GTK).
    void notify(const Layer* layer, const Widget* widget);
    void onContextMenuEvent(wxTreeListEvent&);
    void onActivated(wxTreeListEvent&);
    void onFilter(wxCommandEvent&);
    [[nodiscard]] bool itemMatches(const Widget& widget, const wxString& needle) const;
    wxTreeListItem appendWidgets(wxTreeListItem parent, Layer& layer, const Widget& widget);
    [[nodiscard]] wxTreeListItem layerItem(const Layer& layer) const;
    [[nodiscard]] wxTreeListItem findWidgetItem(wxTreeListItem parent, const Widget* widget) const;

    CdsDefinition* def_{nullptr};
    std::function<bool(const Layer&)> layerFilter_;
    wxString rootLabel_;
    wxString needle_;
    wxSearchCtrl* filter_{nullptr};
    wxTreeListCtrl* tree_{nullptr};
    bool quiet_{false};
    const Layer* notifiedLayer_{nullptr};
    const Widget* notifiedWidget_{nullptr};
};

// ---------------------------------------------------------------------------
// PropertyPanel
// ---------------------------------------------------------------------------

/// Parameters of one widget (or of a layer) in a property grid with the
/// columns "Property" and "Value", grouped (Identification, Layout,
/// Appearance, Parameters) and a help box describing the selected row.
class PropertyPanel final : public wxPanel {
public:
    explicit PropertyPanel(wxWindow* parent);
    /// The catalogue the parameters of the shown widgets come from.
    void setCatalog(const WidgetCatalog* catalog);
    void setEditable(bool editable);
    /// Shows a widget; `layer` names the layer it belongs to (subtitle).
    void showWidget(const Widget* widget, const Layer* layer = nullptr);
    void showLayer(const Layer* layer);
    void clear();
    /// Re-reads the values from the widget (after a change elsewhere).
    void refreshValues();
    [[nodiscard]] const Widget* widget() const { return widget_; }
    [[nodiscard]] const Layer* layer() const { return layer_; }

    /// A parameter was edited (editor). Receives the raw text.
    std::function<void(const Widget*, const std::string& name, const std::string& rawText)> onChange;

private:
    void onPropertyChange(wxPropertyGridEvent&);
    void onPropertyChanging(wxPropertyGridEvent&);

    const WidgetCatalog* catalog_{nullptr};
    const Widget* widget_{nullptr};
    const Layer* layer_{nullptr};
    bool editable_{false};
    HeaderLine* header_{nullptr};
    wxPropertyGridManager* grid_{nullptr};
};

/// Fills a property grid with the parameters of a widget.
ARINC661_UI_WX_API void populatePropertyGrid(wxPropertyGrid* grid, const Widget& widget, const WidgetCatalog& catalog,
                                             bool editable);
/// Fills a property grid with the parameters of a layer (ContextNumber, Width, Height ...).
ARINC661_UI_WX_API void populateLayerGrid(wxPropertyGrid* grid, const Layer& layer);
/// Property grid row for a parameter, by its wire type (drop down for the enumerated types).
ARINC661_UI_WX_API wxPGProperty* makeProperty(const catalog::ParamDef& def, const std::string& raw, const wxString& name);
/// Text of the value of a property grid row (the Definition File form).
ARINC661_UI_WX_API std::string propertyText(const wxPGProperty* prop);

// ---------------------------------------------------------------------------
// the UA test client
// ---------------------------------------------------------------------------

/// One message queued by the user of the client (one row of the outbox).
struct ARINC661_UI_WX_API PendingMessage {
    const Layer* layer{nullptr};
    const Widget* widget{nullptr}; // nullptr for a layer request
    bool request{false};           // A661_CMD_UA_REQUEST instead of A661_CMD_SET_PARAMETER
    std::uint16_t id{0};           // message / request identifier
    std::string title;             // "A661_POS_XY", "A661_REQ_LAYER_ACTIVE"
    catalog::ParamStructure structure{catalog::ParamStructure::None};
    std::vector<catalog::WireType> types; // wire type of every part
    std::vector<std::string> names;       // property name of every part ("PosX", "PosY")
    std::vector<PropValue> values;        // the value of every part
    std::string error;                    // why it cannot be encoded (empty when fine)

    [[nodiscard]] std::string summary() const;
};

/// Builds the pending message of a run-time message of a widget; the values
/// start as the current values of the parameters.
ARINC661_UI_WX_API PendingMessage makeParameterMessage(const WidgetCatalog& catalog, const Layer& layer,
                                                        const Widget& widget, std::uint16_t hexId);
/// Builds the pending message of a layer request.
ARINC661_UI_WX_API PendingMessage makeLayerRequest(const Layer& layer, std::uint16_t hexId);
/// Encodes one pending message as the content of its command; false when a value does not fit.
ARINC661_UI_WX_API bool encodeMessage(const PendingMessage& message, proto::MessageWriter& writer);

/// The outbox of the client: the queued messages in a table (layer, widget,
/// message, content) with "Send", "Remove" and "Clear".
class OutboxPanel final : public wxPanel {
public:
    explicit OutboxPanel(wxWindow* parent);
    void add(const PendingMessage& message);
    void removeSelected();
    void clear();
    [[nodiscard]] bool empty() const { return messages_.empty(); }
    [[nodiscard]] std::size_t count() const { return messages_.size(); }
    [[nodiscard]] const std::vector<PendingMessage>& messages() const { return messages_; }
    void setConnected(bool connected);

    /// "Send" was pressed and the messages could be encoded.
    std::function<void(std::vector<PendingMessage>)> onSend;
    /// The content of the outbox changed (status bar).
    std::function<void()> onChanged;

private:
    void rebuild();
    void updateButtons();

    bool connected_{false};
    std::vector<PendingMessage> messages_;
    wxAuiToolBar* bar_{nullptr};
    wxDataViewListCtrl* list_{nullptr};
};

/// The element under test of the client: what is selected in the tree (a
/// layer or a widget), the list of its run-time messages / requests with a
/// filter, the content of the chosen message (Property / Value) and
/// "Add to outbox".
class ElementPanel final : public wxPanel {
public:
    explicit ElementPanel(wxWindow* parent);
    /// Shows a widget (nullptr: the panel is emptied).
    void showWidget(const WidgetCatalog* catalog, const Layer* layer, const Widget* widget);
    void showLayer(const WidgetCatalog* catalog, const Layer* layer);
    void clear();
    void setConnected(bool connected);

    /// "Add to outbox" was pressed with the message content.
    std::function<void(const PendingMessage&)> onAdd;

private:
    void showMessages();
    void onMessageSelected();
    void onMessageEdited(wxPropertyGridEvent& event);
    void onAddPressed();
    void onFilter(wxCommandEvent&);

    const WidgetCatalog* catalog_{nullptr};
    const Layer* layer_{nullptr};
    const Widget* widget_{nullptr};
    std::vector<std::uint16_t> ids_;   // identifiers behind the list rows
    std::vector<std::size_t> rows_;    // visible rows -> index in ids_
    PendingMessage current_;           // message chosen in the list
    bool connected_{false};
    HeaderLine* header_{nullptr};
    wxStaticText* empty_{nullptr};
    wxSizer* contentSizer_{nullptr};
    wxSearchCtrl* filter_{nullptr};
    wxListView* messages_{nullptr};
    wxPropertyGridManager* content_{nullptr};
    wxButton* add_{nullptr};
};

// ---------------------------------------------------------------------------
// WidgetChooserDialog
// ---------------------------------------------------------------------------

/// The widget chooser of the editor ("New widget"): the widget types of the
/// supplement in a table (Widget, Category, ID) with a search box and a
/// category filter; returns the chosen ARINC identifier or "".
class ARINC661_UI_WX_API WidgetChooserDialog final : public wxDialog {
public:
    WidgetChooserDialog(wxWindow* parent, const WidgetCatalog& catalog, const wxString& title = "New widget");
    ~WidgetChooserDialog() override;
    [[nodiscard]] const std::string& chosen() const { return chosen_; }

private:
    void fillList();
    void onSelection();
    void onActivated();
    void onSearch(wxCommandEvent&);
    void onCategory(wxCommandEvent&);

    const WidgetCatalog& catalog_;
    std::vector<const catalog::WidgetDef*> rows_; // the rows behind the list
    std::string chosen_;
    wxChoice* category_{nullptr};
    wxSearchCtrl* search_{nullptr};
    wxDataViewListCtrl* list_{nullptr};
    wxStaticText* detail_{nullptr};
    wxButton* ok_{nullptr};
};

} // namespace arinc661::wxui
