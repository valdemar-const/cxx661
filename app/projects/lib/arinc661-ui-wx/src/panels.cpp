#include "arinc661/wx/panels.h"

#include <wx/filedlg.h>
#include <wx/log.h>
#include <wx/menu.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include <spdlog/pattern_formatter.h>
#include <spdlog/sinks/dist_sink.h>
#include <spdlog/sinks/stdout_sinks.h>

#include <cstdlib>

#include "arinc661/core/logging.h"
#include "arinc661/core/runtime.h"

namespace arinc661::wxui {

wxDEFINE_EVENT(EVT_LOG_LINE, wxThreadEvent);

namespace {

/// spdlog sink feeding a LogPanel from any thread.
class LogPanelSink final : public spdlog::sinks::base_sink<std::mutex> {
public:
    explicit LogPanelSink(LogPanel* panel) : panel_(panel)
    {
        formatter_ = std::make_unique<spdlog::pattern_formatter>("[%H:%M:%S.%e] [%L] %v");
    }

protected:
    void sink_it_(const spdlog::details::log_msg& msg) override
    {
        spdlog::memory_buf_t formatted;
        formatter_->format(msg, formatted);
        auto* event = new wxThreadEvent(EVT_LOG_LINE);
        event->SetString(wxString::FromUTF8(formatted.data(), formatted.size()));
        wxQueueEvent(panel_, event);
    }
    void flush_() override {}

private:
    LogPanel* panel_;
};

class NodeData final : public wxTreeItemData {
public:
    NodeData(Layer* l, Widget* w) : layer(l), widget(w) {}
    Layer* layer;
    Widget* widget;
};

} // namespace

// ---------------------------------------------------------------------------
// LogPanel
// ---------------------------------------------------------------------------

LogPanel::LogPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY), text_(nullptr)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    text_ = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                           wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH | wxTE_DONTWRAP | wxBORDER_NONE);
    text_->SetFont(wxFont(9, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL));
    sizer->Add(text_, 1, wxEXPAND);
    SetSizer(sizer);
    Bind(EVT_LOG_LINE, [this](wxThreadEvent& e) { appendLine(e.GetString()); });
}

void LogPanel::attachLogging(spdlog::level::level_enum level)
{
    // J661_LOG_STDERR=1: mirror the log to stderr (screenshots, debugging)
    if (std::getenv("J661_LOG_STDERR") != nullptr) {
        auto dist = std::make_shared<spdlog::sinks::dist_sink_mt>();
        dist->add_sink(std::make_shared<LogPanelSink>(this));
        dist->add_sink(std::make_shared<spdlog::sinks::stderr_sink_mt>());
        log::configure(dist, level);
        return;
    }
    log::configure(std::make_shared<LogPanelSink>(this), level);
}

void LogPanel::appendLine(const wxString& line)
{
    if (lines_ > 5000) {
        text_->Clear();
        lines_ = 0;
    }
    text_->AppendText(line + "\n");
    ++lines_;
}

void LogPanel::clear()
{
    text_->Clear();
    lines_ = 0;
}

void LogPanel::saveToFile(const std::filesystem::path& file)
{
    text_->SaveFile(wxString::FromUTF8(file.string()));
}

// ---------------------------------------------------------------------------
// labels
// ---------------------------------------------------------------------------

wxString widgetLabel(const Widget& widget)
{
    wxString label = wxString::Format("%u", static_cast<unsigned>(widget.id));
    if (!widget.name.empty()) label << " " << wxString::FromUTF8(widget.name);
    label << "  [" << wxString::FromUTF8(widget.type) << "]";
    return label;
}

wxString layerLabel(const Layer& layer)
{
    return wxString::Format("Layer %u  %s  (ctx %u%s)", static_cast<unsigned>(layer.id),
                            wxString::FromUTF8(layer.name), static_cast<unsigned>(layer.context),
                            layer.visible ? "" : ", hidden");
}

// ---------------------------------------------------------------------------
// WidgetTreePanel
// ---------------------------------------------------------------------------

WidgetTreePanel::WidgetTreePanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    tree_ = new wxTreeCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                           wxTR_DEFAULT_STYLE | wxTR_HIDE_ROOT | wxTR_FULL_ROW_HIGHLIGHT | wxBORDER_NONE);
    sizer->Add(tree_, 1, wxEXPAND);
    SetSizer(sizer);
    tree_->Bind(wxEVT_TREE_SEL_CHANGED, &WidgetTreePanel::onTreeSelect, this);
    tree_->Bind(wxEVT_TREE_ITEM_MENU, [this](wxTreeEvent& e) {
        const NodeData* data = dynamic_cast<NodeData*>(tree_->GetItemData(e.GetItem()));
        if (data == nullptr) return;
        if (onContextMenu) onContextMenu(data->layer, data->widget, e.GetPoint());
    });
}

void WidgetTreePanel::setDefinition(CdsDefinition* def)
{
    def_ = def;
    tree_->DeleteAllItems();
    if (def_ == nullptr) return;
    const wxTreeItemId root = tree_->AddRoot("Definition");
    for (auto& layer : def_->layers) {
        const wxTreeItemId layerNode = tree_->AppendItem(root, layerLabel(layer), -1, -1, new NodeData(&layer, nullptr));
        for (const auto& widget : layer.widgets) {
            appendWidgets(layerNode, layer, widget);
        }
        tree_->Expand(layerNode);
    }
}

wxTreeItemId WidgetTreePanel::appendWidgets(wxTreeItemId parent, const Layer& layer, const Widget& widget)
{
    const wxTreeItemId node = tree_->AppendItem(parent, widgetLabel(widget), -1, -1,
                                                new NodeData(const_cast<Layer*>(&layer), const_cast<Widget*>(&widget)));
    for (const auto& child : widget.children) {
        appendWidgets(node, layer, child);
    }
    tree_->Expand(node);
    return node;
}

wxTreeItemId WidgetTreePanel::layerItem(const Layer& layer) const
{
    wxTreeItemIdValue cookie;
    for (wxTreeItemId item = tree_->GetFirstChild(tree_->GetRootItem(), cookie); item.IsOk();
         item = tree_->GetNextChild(tree_->GetRootItem(), cookie)) {
        const auto* data = dynamic_cast<NodeData*>(tree_->GetItemData(item));
        if (data != nullptr && data->layer != nullptr && data->layer->id == layer.id && data->layer->context == layer.context) {
            return item;
        }
    }
    return wxTreeItemId{};
}

void WidgetTreePanel::rebuildLayer(const Layer& layer)
{
    const wxTreeItemId node = layerItem(layer);
    if (!node.IsOk()) {
        setDefinition(def_);
        return;
    }
    tree_->Freeze();
    tree_->DeleteChildren(node);
    tree_->SetItemText(node, layerLabel(layer));
    for (const auto& widget : layer.widgets) {
        appendWidgets(node, layer, widget);
    }
    tree_->Thaw();
}

void WidgetTreePanel::selectLayer(const Layer& layer)
{
    const wxTreeItemId node = layerItem(layer);
    if (node.IsOk()) tree_->SelectItem(node);
}

void WidgetTreePanel::selectWidget(const Layer& layer, const Widget* widget)
{
    if (widget == nullptr) {
        selectLayer(layer);
        return;
    }
    // depth-first search for the node of the widget
    std::function<bool(const wxTreeItemId&)> find = [&](const wxTreeItemId& item) -> bool {
        const auto* data = dynamic_cast<NodeData*>(tree_->GetItemData(item));
        if (data != nullptr && data->widget != nullptr && data->widget->id == widget->id
            && data->layer->id == layer.id) {
            tree_->SelectItem(item);
            tree_->EnsureVisible(item);
            return true;
        }
        wxTreeItemIdValue cookie;
        for (wxTreeItemId child = tree_->GetFirstChild(item, cookie); child.IsOk();
             child = tree_->GetNextChild(item, cookie)) {
            if (find(child)) return true;
        }
        return false;
    };
    if (def_ != nullptr) {
        const wxTreeItemId layerNode = layerItem(layer);
        if (layerNode.IsOk()) find(layerNode);
    }
}

void WidgetTreePanel::onTreeSelect(wxTreeEvent& event)
{
    if (!onSelect) return;
    const NodeData* data = dynamic_cast<NodeData*>(tree_->GetItemData(event.GetItem()));
    if (data == nullptr) {
        onSelect(nullptr, nullptr);
        return;
    }
    onSelect(data->layer, data->widget);
}

const Layer* WidgetTreePanel::selectedLayer() const
{
    const NodeData* data = dynamic_cast<NodeData*>(tree_->GetItemData(tree_->GetSelection()));
    return data != nullptr ? data->layer : nullptr;
}

const Widget* WidgetTreePanel::selectedWidget() const
{
    const NodeData* data = dynamic_cast<NodeData*>(tree_->GetItemData(tree_->GetSelection()));
    return data != nullptr ? data->widget : nullptr;
}

Widget* WidgetTreePanel::selectedWidgetMutable() const
{
    const NodeData* data = dynamic_cast<NodeData*>(tree_->GetItemData(tree_->GetSelection()));
    return data != nullptr ? data->widget : nullptr;
}

// ---------------------------------------------------------------------------
// PropertyPanel
// ---------------------------------------------------------------------------

PropertyPanel::PropertyPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    grid_ = new wxPropertyGrid(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                               wxPG_DEFAULT_STYLE | wxPG_SPLITTER_AUTO_CENTER | wxPG_BOLD_MODIFIED);
    sizer->Add(grid_, 1, wxEXPAND);
    SetSizer(sizer);
    grid_->Bind(wxEVT_PG_CHANGING, &PropertyPanel::onPropertyChanging, this);
    grid_->Bind(wxEVT_PG_CHANGED, &PropertyPanel::onPropertyChange, this);
}

void PropertyPanel::setEditable(bool editable)
{
    editable_ = editable;
    grid_->Enable(editable_);
}

void PropertyPanel::clear()
{
    widget_ = nullptr;
    grid_->Clear();
}

void PropertyPanel::showWidget(const Widget* widget)
{
    widget_ = widget;
    grid_->Clear();
    if (widget == nullptr) return;
    populatePropertyGrid(grid_, *widget, editable_);
}

void PropertyPanel::refreshValues()
{
    if (widget_ != nullptr) showWidget(widget_);
}

void populatePropertyGrid(wxPropertyGrid* grid, const Widget& widget, bool editable)
{
    const auto& lib = WidgetLibrary::standard();
    const std::vector<ParamSpec> specs = lib.paramsOf(widget.type);
    grid->Freeze();
    const wxPGProperty* idProp = grid->Append(new wxIntProperty("id", "id", static_cast<int>(widget.id)));
    grid->DisableProperty(idProp);
    const wxPGProperty* typeProp = grid->Append(new wxStringProperty("type", "type", wxString::FromUTF8(widget.type)));
    grid->DisableProperty(typeProp);
    const wxPGProperty* nameProp = grid->Append(new wxStringProperty("name", "name", wxString::FromUTF8(widget.name)));
    grid->SetPropertyReadOnly(nameProp, !editable);
    wxPGProperty* root = grid->Append(new wxPropertyCategory("Parameters", "params"));
    for (const ParamSpec& spec : specs) {
        const Prop* current = widget.find(spec.name);
        const std::string raw = current != nullptr ? current->raw : spec.defaultValue;
        if (!spec.enumerators.empty() && spec.type != ParamType::Bool) {
            wxPGChoices choices;
            for (const auto& e : spec.enumerators) choices.Add(wxString::FromUTF8(e));
            const long index = static_cast<long>(parseInteger(raw).value_or(0));
            grid->AppendIn(root, new wxEnumProperty(spec.name, spec.name, choices,
                                                    index >= 0 && index < static_cast<long>(choices.GetCount()) ? index : 0));
            continue;
        }
        wxPGProperty* prop = nullptr;
        switch (spec.type) {
        case ParamType::Bool:
            prop = new wxBoolProperty(spec.name, spec.name, parseBool(raw).value_or(false));
            break;
        case ParamType::Char:
        case ParamType::Short:
        case ParamType::Long:
            prop = new wxIntProperty(spec.name, spec.name, static_cast<int>(parseInteger(raw).value_or(0)));
            break;
        case ParamType::UChar:
        case ParamType::UShort:
        case ParamType::ULong:
        case ParamType::Font:
            prop = new wxIntProperty(spec.name, spec.name, static_cast<int>(parseInteger(raw).value_or(0)));
            prop->SetAttribute(wxPG_ATTR_MIN, 0);
            break;
        case ParamType::Float:
            prop = new wxFloatProperty(spec.name, spec.name, parseReal(raw).value_or(0.0));
            break;
        case ParamType::Color:
            prop = new wxStringProperty(spec.name, spec.name, wxString::FromUTF8(raw));
            break;
        case ParamType::String:
            prop = new wxStringProperty(spec.name, spec.name, wxString::FromUTF8(raw));
            break;
        case ParamType::Structure:
            prop = new wxLongStringProperty(spec.name, spec.name, wxString::FromUTF8(raw));
            break;
        }
        if (prop == nullptr) continue;
        grid->AppendIn(root, prop);
        prop->SetHelpString(wxString::FromUTF8(spec.arincName + (spec.runtime ? "  (runtime-settable)" : "")
                                           + (spec.event ? " (event)" : "") + "  " + spec.description));
    }
    // properties of the file that are not in the catalogue
    wxPGProperty* extra = nullptr;
    for (const Prop& p : widget.props) {
        if (lib.findParam(widget.type, p.name) != nullptr || p.name == "name" || p.name == "type") continue;
        if (extra == nullptr) extra = grid->Append(new wxPropertyCategory("Other properties", "extra"));
        grid->AppendIn(extra, new wxStringProperty(p.name, p.name, wxString::FromUTF8(p.raw)));
    }
    grid->ExpandAll();
    grid->Thaw();
    grid->SetPropertyAttributeAll(wxPG_BOOL_USE_CHECKBOX, true);
}

void PropertyPanel::onPropertyChanging(wxPropertyGridEvent& event)
{
    if (!editable_ || widget_ == nullptr) return;
    const wxString name = event.GetPropertyName();
    if (name == "name" || name == "id" || name == "type") return;
    const ParamSpec* spec = WidgetLibrary::standard().findParam(widget_->type, name.ToStdString());
    if (spec == nullptr) return; // free-form property
    const std::string text = event.GetPropertyValue().GetString().ToStdString();
    PropValue value;
    if (spec->type == ParamType::Bool) {
        value = PropValue(event.GetValue().GetBool());
    } else {
        value = parseValue(*spec, text);
    }
    if (std::holds_alternative<std::monostate>(value)) {
        event.Veto();
        wxLogWarning("'%s' is not a valid %s for %s", text, paramName(spec->type), name);
    }
}

void PropertyPanel::onPropertyChange(wxPropertyGridEvent& event)
{
    if (!editable_ || widget_ == nullptr || !onChange) return;
    const wxString name = event.GetPropertyName();
    if (name == "id" || name == "type") return;
    if (name == "name") {
        onChange(widget_, "name", event.GetPropertyValue().GetString().ToStdString());
        return;
    }
    onChange(widget_, name.ToStdString(), event.GetPropertyValue().GetString().ToStdString());
}

} // namespace arinc661::wxui
