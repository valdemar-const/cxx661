// Panels shared by the three programs: the layer/widget tree, the parameter
// grid and the log window.
#pragma once

#include <functional>
#include <memory>
#include <vector>

#include <spdlog/common.h>

#include <wx/propgrid/propgrid.h>
#include <wx/panel.h>
#include <wx/textctrl.h>
#include <wx/treectrl.h>

#include "arinc661/core/model.h"
#include "arinc661/core/widget_library.h"
#include "arinc661/wx/export.h"

namespace arinc661::wxui {

class ARINC661_UI_WX_API LogPanel final : public wxPanel {
public:
    explicit LogPanel(wxWindow* parent);
    /// Installs this panel as the sink of every toolkit logger.
    void attachLogging(spdlog::level::level_enum level = spdlog::level::info);
    void appendLine(const wxString& line);
    void clear();
    void saveToFile(const std::filesystem::path& file);

private:
    wxTextCtrl* text_;
    std::size_t lines_{0};
};

/// Tree of the definition: one node per layer, widgets nested as in the DF.
class ARINC661_UI_WX_API WidgetTreePanel final : public wxPanel {
public:
    explicit WidgetTreePanel(wxWindow* parent);
    void setDefinition(CdsDefinition* def);
    /// Rebuilds the widget nodes of one layer (after adding/removing widgets).
    void rebuildLayer(const Layer& layer);
    void selectWidget(const Layer& layer, const Widget* widget);
    void selectLayer(const Layer& layer);

    [[nodiscard]] const Layer* selectedLayer() const;
    [[nodiscard]] const Widget* selectedWidget() const;
    /// Container widget selected, or nullptr when a layer node is selected.
    [[nodiscard]] Widget* selectedWidgetMutable() const;

    std::function<void(const Layer*, const Widget*)> onSelect;
    /// Context menu request on a node (editor adds/removes widgets).
    std::function<void(Layer*, Widget*, wxPoint)> onContextMenu;

private:
    void onTreeSelect(wxTreeEvent&);
    void onTreeContextMenu(wxTreeEvent&);
    wxTreeItemId appendWidgets(wxTreeItemId parent, const Layer& layer, const Widget& widget);
    wxTreeItemId layerItem(const Layer& layer) const;

    CdsDefinition* def_{nullptr};
    wxTreeCtrl* tree_;
};

/// Parameters of one widget in a property grid: the catalogue parameters with
/// their current values, plus the properties of the file that are not in the
/// catalogue.
class ARINC661_UI_WX_API PropertyPanel final : public wxPanel {
public:
    explicit PropertyPanel(wxWindow* parent);
    void setEditable(bool editable);
    void showWidget(const Widget* widget);
    void clear();

    /// A parameter was edited (editor). Receives the raw text.
    std::function<void(const Widget*, const std::string& name, const std::string& rawText)> onChange;
    /// Re-reads the values from the widget (after runtime changes).
    void refreshValues();

private:
    void onPropertyChange(wxPropertyGridEvent&);
    void onPropertyChanging(wxPropertyGridEvent&);

    const Widget* widget_{nullptr};
    bool editable_{false};
    wxPropertyGrid* grid_;
};

/// Builds the property grid entries of a widget into `grid` (shared with the editor).
ARINC661_UI_WX_API void populatePropertyGrid(wxPropertyGrid* grid, const Widget& widget, bool editable);

/// Label of a tree node for a widget: "id: name (TYPE)".
[[nodiscard]] ARINC661_UI_WX_API wxString widgetLabel(const Widget& widget);
[[nodiscard]] ARINC661_UI_WX_API wxString layerLabel(const Layer& layer);

} // namespace arinc661::wxui
