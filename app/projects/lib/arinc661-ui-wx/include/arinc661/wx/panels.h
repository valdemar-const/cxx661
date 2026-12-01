// Panels shared by the three programs: the layer/widget tree, the parameter
// grid ("Property" / "Value"), the log window, and the panels of the UA test
// client (the message tree with Send, and the element panel).
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

#include <spdlog/common.h>

#include <wx/propgrid/propgrid.h>
#include <wx/panel.h>
#include <wx/textctrl.h>
#include <wx/treectrl.h>

#include "arinc661/core/model.h"
#include "arinc661/core/protocol.h"
#include "arinc661/core/widget_catalog.h"
#include "arinc661/wx/export.h"

class wxButton;
class wxListBox;
class wxStaticBoxSizer;
class wxStaticText;

namespace arinc661::wxui {

class LogPanel final : public wxPanel {
public:
    explicit LogPanel(wxWindow* parent);
    /// Installs this panel as the sink of every toolkit logger.
    void attachLogging(spdlog::level::level_enum level = spdlog::level::info);
    void appendLine(const wxString& line);
    /// Appends a line of the program itself ("SERVER: ..."), `error` in red.
    void appendLine(const std::string& line, bool error = false);
    void appendLine(const wxString& line, bool error) { appendLine(line.ToStdString(), error); }
    void clear();
    void saveToFile(const std::filesystem::path& file);
    /// Lines kept in the window (-1 = unlimited, the reference default).
    void setMaximumLines(int lines) { maximumLines_ = lines; }

private:
    wxTextCtrl* text_;
    std::size_t lines_{0};
    int maximumLines_{-1};
};

/// Tree of the definition: one node per layer, widgets nested as in the DF.
class WidgetTreePanel final : public wxPanel {
public:
    /// `rootLabel` is shown unless empty ("Layers", the name of a DF ...).
    explicit WidgetTreePanel(wxWindow* parent, const wxString& rootLabel = "Layers");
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

    [[nodiscard]] const Layer* selectedLayer() const;
    [[nodiscard]] const Widget* selectedWidget() const;
    /// Container widget selected, or nullptr when a layer node is selected.
    [[nodiscard]] Widget* selectedWidgetMutable() const;

    std::function<void(const Layer*, const Widget*)> onSelect;
    /// Context menu request on a node (editor adds/removes widgets).
    std::function<void(Layer*, Widget*, wxPoint)> onContextMenu;
    /// Context menu request on the root node (the Definition File).
    std::function<void(wxPoint)> onRootContextMenu;

private:
    void onTreeSelect(wxTreeEvent&);
    void onTreeContextMenu(wxTreeEvent&);
    wxTreeItemId appendWidgets(wxTreeItemId parent, const Layer& layer, const Widget& widget);
    [[nodiscard]] wxTreeItemId layerItem(const Layer& layer) const;

    CdsDefinition* def_{nullptr};
    std::function<bool(const Layer&)> layerFilter_;
    wxString rootLabel_;
    wxTreeCtrl* tree_;
};

/// Parameters of one widget (or of a layer) in a property grid with the
/// columns "Property" and "Value": the catalogue parameters with their
/// current values, then the properties of the file that are not in the
/// catalogue.
class PropertyPanel final : public wxPanel {
public:
    explicit PropertyPanel(wxWindow* parent);
    /// The catalogue the parameters of the shown widgets come from.
    void setCatalog(const WidgetCatalog* catalog);
    /// Shows the header line ("Widget ID: 12   A661_PUSH_BUTTON").
    void setHeader(const wxString& header);
    void setEditable(bool editable);
    void showWidget(const Widget* widget);
    void showLayer(const Layer* layer);
    void clear();

    /// A parameter was edited (editor). Receives the raw text.
    std::function<void(const Widget*, const std::string& name, const std::string& rawText)> onChange;
    /// Re-reads the values from the widget (after runtime changes).
    void refreshValues();

private:
    void onPropertyChange(wxPropertyGridEvent&);
    void onPropertyChanging(wxPropertyGridEvent&);

    const WidgetCatalog* catalog_{nullptr};
    const Widget* widget_{nullptr};
    const Layer* layer_{nullptr};
    bool editable_{false};
    wxStaticText* header_{nullptr};
    wxPropertyGrid* grid_{nullptr};
};

/// Fills a property grid with the parameters of a widget.
ARINC661_UI_WX_API void populatePropertyGrid(wxPropertyGrid* grid, const Widget& widget, const WidgetCatalog& catalog,
                                             bool editable);
/// Fills a property grid with the parameters of a layer (ContextNumber, Width, Height ...).
ARINC661_UI_WX_API void populateLayerGrid(wxPropertyGrid* grid, const Layer& layer);

/// Label of a tree node for a widget: "name (TYPE)".
[[nodiscard]] ARINC661_UI_WX_API wxString widgetLabel(const Widget& widget);
[[nodiscard]] ARINC661_UI_WX_API wxString layerLabel(const Layer& layer);

// ---------------------------------------------------------------------------
// the UA test client
// ---------------------------------------------------------------------------

/// One message queued by the user of the client (one node of the message tree).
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

/// The message tree of the client ("Message" root, a node per layer and per
/// widget), the "Remove" / "Clear" buttons and the "Send" button.
class MessagePanel final : public wxPanel {
public:
    explicit MessagePanel(wxWindow* parent);
    void add(const PendingMessage& message);
    void clear();
    [[nodiscard]] bool empty() const { return messages_.empty(); }
    [[nodiscard]] const std::vector<PendingMessage>& messages() const { return messages_; }
    void setConnected(bool connected);

    /// "Send" was pressed and the messages could be encoded.
    std::function<void(std::vector<PendingMessage>)> onSend;

private:
    void onRemove();
    void updateButtons();
    void rebuild();

    bool connected_{false};
    std::vector<PendingMessage> messages_;
    wxTreeCtrl* tree_{nullptr};
    wxButton* remove_{nullptr};
    wxButton* clear_{nullptr};
    wxButton* send_{nullptr};
};

/// The right side of the client: what is selected in the tree (a layer or a
/// widget), the list of its run-time messages / requests, the content of the
/// chosen message (table "Property" / "Value") and the "Add" button.
class ElementPanel final : public wxPanel {
public:
    explicit ElementPanel(wxWindow* parent);
    /// Shows a widget (nullptr: the panel is emptied).
    void showWidget(const WidgetCatalog* catalog, const Layer* layer, const Widget* widget);
    void showLayer(const WidgetCatalog* catalog, const Layer* layer);
    void clear();
    void setConnected(bool connected);

    /// "Add" was pressed with the message content.
    std::function<void(const PendingMessage&)> onAdd;

private:
    void onMessageSelected();
    void onMessageEdited(wxPropertyGridEvent& event);
    void onAddPressed();

    /// Shows the messages box, the content table and the Add button.
    void showContent();

    const WidgetCatalog* catalog_{nullptr};
    const Layer* layer_{nullptr};
    const Widget* widget_{nullptr};
    std::vector<std::uint16_t> ids_;   // identifiers behind the list rows
    PendingMessage current_;           // message chosen in the list
    bool connected_{false};
    wxStaticText* header_{nullptr};
    wxStaticBoxSizer* listBox_{nullptr};
    wxListBox* messages_{nullptr};
    wxStaticText* contentTitle_{nullptr};
    wxStaticText* tableHeader_{nullptr};
    wxPropertyGrid* content_{nullptr};
    wxButton* add_{nullptr};
};

/// The widget chooser of the editor ("Choose Widget"): the widget types
/// grouped by category; returns the chosen ARINC identifier or "".
class ARINC661_UI_WX_API WidgetChooserDialog final : public wxDialog {
public:
    WidgetChooserDialog(wxWindow* parent, const WidgetCatalog& catalog, const wxString& title = "Choose Widget");
    [[nodiscard]] const std::string& chosen() const { return chosen_; }

private:
    std::string chosen_;
};

} // namespace arinc661::wxui
