#include "arinc661/wx/panels.h"

#include <algorithm>

#include <wx/button.h>
#include <wx/listbox.h>
#include <wx/log.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/scrolwin.h>

#include <spdlog/pattern_formatter.h>
#include <spdlog/sinks/dist_sink.h>
#include <spdlog/sinks/stdout_sinks.h>

#include <cstdlib>

#include "arinc661/core/logging.h"
#include "arinc661/core/protocol.h"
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
        // like the logger area of the reference toolkit, the panel stays silent
        // until something happens: warnings and errors only (info goes to stderr
        // with J661_LOG_STDERR=1)
        if (msg.level < spdlog::level::warn) return;
        spdlog::memory_buf_t formatted;
        formatter_->format(msg, formatted);
        auto* event = new wxThreadEvent(EVT_LOG_LINE);
        event->SetString(wxString::FromUTF8(formatted.data(), formatted.size()));
        event->SetInt(1);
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

/// Index of a message in the message tree.
class MessageData final : public wxTreeItemData {
public:
    explicit MessageData(std::size_t i) : index(i) {}
    std::size_t index;
};

/// Property grid row of a parameter, by its wire type.
wxPGProperty* makeProperty(const catalog::ParamDef& def, const std::string& raw, const wxString& name)
{
    if (def.enumeratorCount > 0 && def.type != catalog::WireType::Bool) {
        wxPGChoices choices;
        long selected = 0;
        const auto value = static_cast<long>(parseInteger(raw).value_or(enumeratorValue(def, raw).value_or(0)));
        for (std::size_t i = 0; i < def.enumeratorCount; ++i) {
            choices.Add(wxString::FromUTF8(def.enumerators[i].name));
            if (static_cast<long>(def.enumerators[i].value) == value) selected = static_cast<long>(i);
        }
        return new wxEnumProperty(name, name, choices, selected);
    }
    switch (def.type) {
    case catalog::WireType::Bool: {
        auto* prop = new wxBoolProperty(name, name, parseBool(raw).value_or(false));
        prop->SetAttribute(wxPG_BOOL_USE_CHECKBOX, true);
        return prop;
    }
    case catalog::WireType::Float:
    case catalog::WireType::Fr180:
    case catalog::WireType::Fr32768:
    case catalog::WireType::Fr1:
        return new wxFloatProperty(name, name, parseReal(raw).value_or(0.0));
    case catalog::WireType::String:
    case catalog::WireType::Bcd:
    case catalog::WireType::Void:
        return new wxStringProperty(name, name, wxString::FromUTF8(raw));
    case catalog::WireType::StringArray:
    case catalog::WireType::BoolArray:
    case catalog::WireType::UShortArray:
    case catalog::WireType::LongArray:
    case catalog::WireType::LongLongArray:
    case catalog::WireType::FloatArray:
    case catalog::WireType::Buffer:
    case catalog::WireType::BufferStruct:
    case catalog::WireType::Struct:
        return new wxLongStringProperty(name, name, wxString::FromUTF8(raw));
    case catalog::WireType::UChar:
    case catalog::WireType::Char:
    case catalog::WireType::Short:
    case catalog::WireType::UShort:
    case catalog::WireType::Long:
    case catalog::WireType::ULong:
    case catalog::WireType::LongLong:
    default: {
        auto* prop = new wxIntProperty(name, name, static_cast<long>(parseInteger(raw).value_or(0)));
        if (isIntegerType(def.type) && def.type != catalog::WireType::Char && def.type != catalog::WireType::Short &&
            def.type != catalog::WireType::Long && def.type != catalog::WireType::LongLong) {
            prop->SetAttribute(wxPG_ATTR_MIN, 0);
        }
        return prop;
    }
    }
}

/// Text of the value of a property grid row (the Definition File form).
std::string propertyText(const wxPGProperty* prop)
{
    if (prop == nullptr) return {};
    const wxVariant value = prop->GetValue();
    if (value.IsType("string")) return value.GetString().ToStdString();
    if (value.IsType("bool")) return value.GetBool() ? "A661_TRUE" : "A661_FALSE";
    if (value.IsType("double")) {
        std::string text = std::to_string(value.GetDouble());
        if (text.find('.') != std::string::npos) {
            while (!text.empty() && text.back() == '0') text.pop_back();
            if (!text.empty() && text.back() == '.') text.pop_back();
        }
        return text;
    }
    if (value.IsType("long")) {
        if (prop->GetChoices().GetCount() > 0) {
            const int index = static_cast<int>(value.GetLong());
            if (index >= 0 && index < static_cast<int>(prop->GetChoices().GetCount())) {
                return prop->GetChoices().GetLabel(index).ToStdString();
            }
        }
        return std::to_string(value.GetLong());
    }
    return value.MakeString().ToStdString();
}

/// Column titles of a two-column table ("Property" / "Value").
wxStaticText* tableHeader(wxWindow* parent)
{
    auto* header = new wxStaticText(parent, wxID_ANY, "Property                         Value");
    wxFont font = header->GetFont();
    font.MakeBold();
    header->SetFont(font);
    return header;
}

/// Default value of a part of a message: zero, empty text or empty array.
PropValue defaultValueFor(const catalog::ParamDef* param)
{
    if (param == nullptr) return PropValue(std::int64_t(0));
    switch (param->type) {
    case catalog::WireType::String:
        return PropValue(std::string());
    case catalog::WireType::StringArray:
        return PropValue(std::vector<std::string>{});
    case catalog::WireType::BoolArray:
    case catalog::WireType::UShortArray:
    case catalog::WireType::LongArray:
    case catalog::WireType::LongLongArray:
        return PropValue(std::vector<std::int64_t>{});
    case catalog::WireType::FloatArray:
        return PropValue(std::vector<double>{});
    case catalog::WireType::Float:
    case catalog::WireType::Fr180:
    case catalog::WireType::Fr32768:
    case catalog::WireType::Fr1:
        return PropValue(0.0);
    default:
        return PropValue(std::int64_t(0));
    }
}

std::int64_t integerValue(const PropValue& value)
{
    if (const auto* i = get_if<std::int64_t>(&value)) return *i;
    if (const auto* b = get_if<bool>(&value)) return *b ? 1 : 0;
    if (const auto* d = get_if<double>(&value)) return static_cast<std::int64_t>(*d);
    return 0;
}

/// Parses the text of a message content cell according to the part's definition.
PropValue parsePart(const catalog::ParamDef* param, catalog::WireType type, const std::string& text)
{
    if (param != nullptr) {
        PropValue value = parseValue(*param, text, nullptr);
        if (!holds_alternative<std::monostate>(value)) return value;
        // colours and other references given by name: keep the numeric form
        if (const auto index = enumeratorValue(*param, text)) return *index;
    }
    switch (type) {
    case catalog::WireType::String:
        return PropValue(text);
    case catalog::WireType::StringArray: {
        std::vector<std::string> out;
        for (const auto& line : splitList(text, '\n')) {
            if (!line.empty()) out.push_back(line);
        }
        return PropValue(std::move(out));
    }
    case catalog::WireType::BoolArray:
    case catalog::WireType::UShortArray:
    case catalog::WireType::LongArray:
    case catalog::WireType::LongLongArray: {
        std::vector<std::int64_t> out;
        for (const auto& item : splitList(text, ',')) {
            if (item.empty()) continue;
            if (auto v = parseInteger(item)) out.push_back(*v);
            else if (auto b = parseBool(item)) out.push_back(*b ? 1 : 0);
        }
        return PropValue(std::move(out));
    }
    case catalog::WireType::FloatArray: {
        std::vector<double> out;
        for (const auto& item : splitList(text, ',')) {
            if (auto v = parseReal(item)) out.push_back(*v);
        }
        return PropValue(std::move(out));
    }
    case catalog::WireType::Float:
    case catalog::WireType::Fr180:
    case catalog::WireType::Fr32768:
    case catalog::WireType::Fr1:
        return PropValue(parseReal(text).value_or(0.0));
    default:
        return PropValue(parseInteger(text).value_or(0));
    }
}

/// Categories of the widget chooser, in the order of the reference editor.
constexpr catalog::WidgetCategory kCategories[] = {catalog::WidgetCategory::Container, catalog::WidgetCategory::Graphic,
                                                   catalog::WidgetCategory::Interactive, catalog::WidgetCategory::Map,
                                                   catalog::WidgetCategory::Misc};

const char* categoryName(catalog::WidgetCategory category)
{
    switch (category) {
    case catalog::WidgetCategory::Container: return "container";
    case catalog::WidgetCategory::Graphic: return "graphic";
    case catalog::WidgetCategory::Interactive: return "interactive";
    case catalog::WidgetCategory::Map: return "map";
    case catalog::WidgetCategory::Misc: return "misc";
    }
    return "misc";
}

} // namespace

// ---------------------------------------------------------------------------
// LogPanel
// ---------------------------------------------------------------------------

LogPanel::LogPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY), text_(nullptr)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    text_ = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                           wxTE_MULTILINE | wxTE_READONLY | wxTE_RICH | wxTE_DONTWRAP | wxBORDER_SUNKEN);
    text_->SetFont(wxFont(9, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL));
    sizer->Add(text_, 1, wxEXPAND);
    SetSizer(sizer);
    Bind(EVT_LOG_LINE, [this](wxThreadEvent& e) { appendLine(e.GetString(), e.GetInt() != 0); });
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
    appendLine(line.ToStdString(), false);
}

void LogPanel::appendLine(const std::string& line, bool error)
{
    const std::size_t limit = static_cast<std::size_t>(maximumLines_ > 0 ? maximumLines_ : 5000);
    if (lines_ >= limit) {
        text_->Clear();
        lines_ = 0;
    }
    if (error) {
        text_->SetDefaultStyle(wxTextAttr(*wxRED));
        text_->AppendText(wxString::FromUTF8(line) + "\n");
        text_->SetDefaultStyle(wxTextAttr(*wxBLACK));
    } else {
        text_->AppendText(wxString::FromUTF8(line) + "\n");
    }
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
    if (widget.name.empty()) return wxString::FromUTF8(widget.type);
    return wxString::FromUTF8(widget.name) + "  [" + wxString::FromUTF8(widget.type) + "]";
}

wxString layerLabel(const Layer& layer)
{
    wxString label = layer.name.empty() ? wxString::Format("Layer %u", static_cast<unsigned>(layer.id))
                                        : wxString::FromUTF8(layer.name);
    label << wxString::Format("  (%u)", static_cast<unsigned>(layer.id));
    if (!layer.visible) label << "  hidden";
    return label;
}

// ---------------------------------------------------------------------------
// WidgetTreePanel
// ---------------------------------------------------------------------------

WidgetTreePanel::WidgetTreePanel(wxWindow* parent, const wxString& rootLabel)
    : wxPanel(parent, wxID_ANY), rootLabel_(rootLabel.IsEmpty() ? wxString("Layers") : rootLabel)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    tree_ = new wxTreeCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                           wxTR_DEFAULT_STYLE | wxTR_FULL_ROW_HIGHLIGHT | wxTR_HAS_BUTTONS | wxBORDER_SUNKEN);
    sizer->Add(tree_, 1, wxEXPAND);
    SetSizer(sizer);
    tree_->Bind(wxEVT_TREE_SEL_CHANGED, &WidgetTreePanel::onTreeSelect, this);
    tree_->Bind(wxEVT_TREE_ITEM_MENU, [this](wxTreeEvent& e) {
        const wxTreeItemId item = e.GetItem();
        if (!item.IsOk()) return;
        if (item == tree_->GetRootItem()) {
            if (onRootContextMenu) onRootContextMenu(e.GetPoint());
            return;
        }
        const NodeData* data = dynamic_cast<NodeData*>(tree_->GetItemData(item));
        if (data == nullptr) return;
        if (onContextMenu) onContextMenu(data->layer, data->widget, e.GetPoint());
    });
}

void WidgetTreePanel::setRootLabel(const wxString& label)
{
    if (!label.IsEmpty()) rootLabel_ = label;
    if (tree_->GetCount() == 0 || !tree_->GetRootItem().IsOk()) {
        tree_->AddRoot(rootLabel_);
        return;
    }
    tree_->SetItemText(tree_->GetRootItem(), rootLabel_);
}

void WidgetTreePanel::setDefinition(CdsDefinition* def)
{
    def_ = def;
    tree_->DeleteAllItems();
    if (def_ == nullptr) return;
    const wxTreeItemId root = tree_->AddRoot(rootLabel_);
    for (auto& layer : def_->layers) {
        if (layerFilter_ && !layerFilter_(layer)) continue;
        const wxTreeItemId layerNode = tree_->AppendItem(root, layerLabel(layer), -1, -1, new NodeData(&layer, nullptr));
        for (const auto& widget : layer.widgets) {
            appendWidgets(layerNode, layer, widget);
        }
        tree_->Expand(layerNode);
    }
    tree_->Expand(root);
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
    if (!tree_->GetRootItem().IsOk()) return wxTreeItemId{};
    wxTreeItemIdValue cookie;
    for (wxTreeItemId item = tree_->GetFirstChild(tree_->GetRootItem(), cookie); item.IsOk();
         item = tree_->GetNextChild(tree_->GetRootItem(), cookie)) {
        const auto* data = dynamic_cast<NodeData*>(tree_->GetItemData(item));
        if (data != nullptr && data->layer != nullptr && data->layer->id == layer.id) {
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
        if (data != nullptr && data->widget != nullptr && data->widget->id == widget->id && data->layer->id == layer.id) {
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

void WidgetTreePanel::clearSelection()
{
    tree_->Unselect();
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
    header_ = new wxStaticText(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
    wxFont font = header_->GetFont();
    font.MakeBold();
    header_->SetFont(font);
    sizer->Add(header_, 0, wxALIGN_CENTRE_HORIZONTAL | wxALL, 4);
    sizer->Add(tableHeader(this), 0, wxLEFT | wxRIGHT | wxBOTTOM, 4);
    grid_ = new wxPropertyGrid(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxPG_DEFAULT_STYLE | wxPG_SPLITTER_AUTO_CENTER);
    sizer->Add(grid_, 1, wxEXPAND);
    SetSizer(sizer);
    grid_->Bind(wxEVT_PG_CHANGING, &PropertyPanel::onPropertyChanging, this);
    grid_->Bind(wxEVT_PG_CHANGED, &PropertyPanel::onPropertyChange, this);
}

void PropertyPanel::setCatalog(const WidgetCatalog* catalog)
{
    catalog_ = catalog;
}

void PropertyPanel::setHeader(const wxString& header)
{
    header_->SetLabel(header);
}

void PropertyPanel::setEditable(bool editable)
{
    editable_ = editable;
}

void PropertyPanel::clear()
{
    widget_ = nullptr;
    layer_ = nullptr;
    header_->SetLabel(wxEmptyString);
    grid_->Clear();
}

void PropertyPanel::showWidget(const Widget* widget)
{
    widget_ = widget;
    layer_ = nullptr;
    grid_->Clear();
    if (widget == nullptr) {
        header_->SetLabel(wxEmptyString);
        return;
    }
    setHeader(wxString::Format("Widget ID: %u   %s", static_cast<unsigned>(widget->id), wxString::FromUTF8(widget->type)));
    const WidgetCatalog& catalog = catalog_ != nullptr ? *catalog_ : WidgetCatalog::forSupplement(6);
    populatePropertyGrid(grid_, *widget, catalog, editable_);
}

void PropertyPanel::showLayer(const Layer* layer)
{
    layer_ = layer;
    widget_ = nullptr;
    grid_->Clear();
    if (layer == nullptr) {
        header_->SetLabel(wxEmptyString);
        return;
    }
    setHeader(wxString::Format("Layer : %s (ID: %u )", wxString::FromUTF8(layer->name), static_cast<unsigned>(layer->id)));
    populateLayerGrid(grid_, *layer);
}

void PropertyPanel::refreshValues()
{
    if (widget_ != nullptr) showWidget(widget_);
    else if (layer_ != nullptr) showLayer(layer_);
}

void populatePropertyGrid(wxPropertyGrid* grid, const Widget& widget, const WidgetCatalog& catalog, bool editable)
{
    grid->Freeze();
    const wxPGProperty* idProp = grid->Append(new wxIntProperty("ID", "ID", static_cast<long>(widget.id)));
    grid->SetPropertyReadOnly(idProp);
    const wxPGProperty* nameProp = grid->Append(new wxStringProperty("Name", "Name", wxString::FromUTF8(widget.name)));
    grid->SetPropertyReadOnly(nameProp, !editable);
    for (const catalog::ParamDef* def : catalog.params(widget.type)) {
        const Prop* current = widget.find(def->name);
        if (current == nullptr && !editable) continue; // not set in the file
        const std::string raw = current != nullptr ? current->raw : std::string();
        wxPGProperty* prop = makeProperty(*def, raw, wxString::FromUTF8(def->name));
        prop->SetHelpString(wxString::FromUTF8(std::string(def->arincId) + (def->runtime ? "  (run-time parameter)" : "") +
                                               "  " + std::string(displayType(*def))));
        grid->Append(prop);
        grid->SetPropertyReadOnly(prop, !editable || !def->runtime);
        if (!def->runtime) grid->SetPropertyTextColour(prop, wxColour(160, 160, 160)); // design-time only
    }
    // properties of the file that are not in the catalogue
    wxPGProperty* extra = nullptr;
    for (const Prop& p : widget.props) {
        if (catalog.findParam(widget.type, p.name) != nullptr || p.name == "Name" || p.name == "ID") continue;
        if (extra == nullptr) extra = grid->Append(new wxPropertyCategory("Other properties", "extra"));
        wxPGProperty* prop = grid->AppendIn(extra, new wxStringProperty(p.name, p.name, wxString::FromUTF8(p.raw)));
        if (!editable) grid->SetPropertyReadOnly(prop);
    }
    grid->ExpandAll();
    grid->Thaw();
}

void populateLayerGrid(wxPropertyGrid* grid, const Layer& layer)
{
    grid->Freeze();
    grid->SetPropertyReadOnly(grid->Append(new wxStringProperty("Name", "Name", wxString::FromUTF8(layer.name))));
    grid->Append(new wxIntProperty("ID", "ID", static_cast<long>(layer.id)));
    grid->Append(new wxIntProperty("Width", "Width", static_cast<long>(layer.width)));
    grid->Append(new wxIntProperty("Height", "Height", static_cast<long>(layer.height)));
    grid->Append(new wxIntProperty("ContextNumber", "ContextNumber", static_cast<long>(layer.context)));
    grid->Thaw();
}

void PropertyPanel::onPropertyChanging(wxPropertyGridEvent& event)
{
    if (!editable_ || widget_ == nullptr) return;
    const std::string name = event.GetPropertyName().ToStdString();
    if (name == "Name" || name == "ID") return;
    const WidgetCatalog& catalog = catalog_ != nullptr ? *catalog_ : WidgetCatalog::forSupplement(6);
    const catalog::ParamDef* def = catalog.findParam(widget_->type, name);
    if (def == nullptr) return; // free-form property
    const std::string text = propertyText(event.GetProperty());
    if (holds_alternative<std::monostate>(parseValue(*def, text, nullptr)) && !text.empty()) {
        // colours and fonts may be names of the graphics configuration: the editor decides
        const Prop* current = widget_->find(name);
        if (current == nullptr || parseValue(*def, text, nullptr).index() == 0) {
            if (def->api == catalog::ApiType::Color || def->api == catalog::ApiType::Font ||
                def->api == catalog::ApiType::Picture || def->api == catalog::ApiType::Symbol) {
                return;
            }
        }
        event.Veto();
        wxLogWarning("'%s' is not a valid %s for %s", text, displayType(*def), name);
    }
}

void PropertyPanel::onPropertyChange(wxPropertyGridEvent& event)
{
    if (!editable_ || widget_ == nullptr || !onChange) return;
    onChange(widget_, event.GetPropertyName().ToStdString(), propertyText(event.GetProperty()));
}

// ---------------------------------------------------------------------------
// the UA test client: messages
// ---------------------------------------------------------------------------

std::string PendingMessage::summary() const
{
    std::string text = title;
    if (request) return text;
    for (std::size_t i = 0; i < values.size(); ++i) {
        text += i == 0 ? " = " : ", ";
        if (const auto* strings = get_if<std::vector<std::string>>(&values[i])) text += std::to_string(strings->size()) + " entries";
        else if (const auto* ints = get_if<std::vector<std::int64_t>>(&values[i])) text += std::to_string(ints->size()) + " values";
        else if (const auto* v = get_if<std::string>(&values[i])) text += *v;
        else if (const auto* v = get_if<std::int64_t>(&values[i])) text += std::to_string(*v);
        else if (const auto* v = get_if<bool>(&values[i])) text += *v ? "A661_TRUE" : "A661_FALSE";
        else if (const auto* v = get_if<double>(&values[i])) text += std::to_string(*v);
    }
    return text;
}

PendingMessage makeParameterMessage(const WidgetCatalog& catalog, const Layer& layer, const Widget& widget,
                                    std::uint16_t hexId)
{
    PendingMessage message;
    message.layer = &layer;
    message.widget = &widget;
    message.id = hexId;
    if (const catalog::MessageDef* def = catalog.findMessage(widget.type, hexId); def != nullptr) {
        message.structure = def->structure;
        message.title = def->arincId;
        for (std::size_t i = 0; i < def->partCount; ++i) {
            const catalog::ParamDef* param = catalog.findParamByArincId(widget.type, def->parts[i]);
            message.types.push_back(param != nullptr ? param->type : catalog::WireType::Long);
            message.names.push_back(param != nullptr ? param->name : def->parts[i]);
            const Prop* current = widget.find(message.names.back());
            PropValue value = current != nullptr ? current->value : PropValue{};
            if (holds_alternative<std::monostate>(value)) value = defaultValueFor(param);
            message.values.push_back(std::move(value));
        }
    } else {
        message.error = "unknown message " + hex(hexId) + " for " + widget.type;
    }
    return message;
}

PendingMessage makeLayerRequest(const Layer& layer, std::uint16_t hexId)
{
    PendingMessage message;
    message.layer = &layer;
    message.request = true;
    message.id = hexId;
    message.title = std::string(proto::requestName(hexId));
    message.structure = catalog::ParamStructure::None;
    if (hexId == proto::ReqFocusOnWidget) {
        message.names.push_back("WidgetID");
        message.types.push_back(catalog::WireType::UShort);
        message.values.push_back(PropValue(std::int64_t(0)));
    }
    return message;
}

bool encodeMessage(const PendingMessage& message, proto::MessageWriter& writer)
{
    if (!message.error.empty()) return false;
    if (message.request) {
        writer.beginCommand(proto::CmdUaRequest);
        writer.u16(message.id);
        if (message.id == proto::ReqFocusOnWidget) {
            writer.u16(static_cast<std::uint16_t>(integerValue(message.values.empty() ? PropValue{} : message.values[0])));
        } else {
            writer.pad(2);
        }
        writer.endCommand();
        return true;
    }
    if (message.widget == nullptr) return false;
    writer.beginCommand(proto::CmdSetParameter);
    writer.u16(static_cast<std::uint16_t>(message.widget->id));
    writer.pad(2);
    writer.u16(message.id);
    if (!proto::writeStructure(writer, message.structure, message.types, message.values)) return false;
    writer.endCommand();
    return true;
}

// ---------------------------------------------------------------------------
// MessagePanel
// ---------------------------------------------------------------------------

MessagePanel::MessagePanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    tree_ = new wxTreeCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                           wxTR_DEFAULT_STYLE | wxTR_HIDE_ROOT | wxBORDER_SUNKEN);
    row->Add(tree_, 1, wxEXPAND);
    auto* buttons = new wxBoxSizer(wxVERTICAL);
    remove_ = new wxButton(this, wxID_ANY, "Remove");
    clear_ = new wxButton(this, wxID_ANY, "Clear");
    buttons->Add(remove_, 0, wxALL, 4);
    buttons->Add(clear_, 0, wxALL, 4);
    row->Add(buttons, 0, wxEXPAND);
    sizer->Add(row, 1, wxEXPAND);
    send_ = new wxButton(this, wxID_ANY, "Send");
    sizer->Add(send_, 0, wxALIGN_RIGHT | wxALL, 4);
    SetSizer(sizer);
    tree_->AddRoot("Message");
    remove_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onRemove(); });
    clear_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { clear(); });
    send_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        std::vector<PendingMessage> batch;
        for (const PendingMessage& item : messages_) {
            proto::MessageWriter writer(proto::Endian::Big);
            if (encodeMessage(item, writer)) batch.push_back(item);
            else wxLogWarning("Error when creating the ARINC 661 Buffer: %s", item.summary());
        }
        if (batch.empty()) return;
        if (onSend) onSend(std::move(batch));
        clear();
    });
    updateButtons();
}

void MessagePanel::rebuild()
{
    tree_->Freeze();
    tree_->DeleteAllItems();
    const wxTreeItemId root = tree_->AddRoot("Message");
    for (std::size_t i = 0; i < messages_.size(); ++i) {
        const PendingMessage& message = messages_[i];
        const wxString layerText = message.layer != nullptr
                                       ? wxString::Format("%s (%u)", wxString::FromUTF8(message.layer->name),
                                                          static_cast<unsigned>(message.layer->id))
                                       : wxString("?");
        wxTreeItemId layerNode;
        wxTreeItemIdValue cookie;
        for (wxTreeItemId item = tree_->GetFirstChild(root, cookie); item.IsOk();
             item = tree_->GetNextChild(root, cookie)) {
            if (tree_->GetItemText(item) == layerText) layerNode = item;
        }
        if (!layerNode.IsOk()) layerNode = tree_->AppendItem(root, layerText);
        if (message.widget == nullptr) {
            tree_->AppendItem(layerNode, wxString::FromUTF8(message.title), -1, -1, new MessageData(i));
        } else {
            const wxString widgetText = wxString::Format("%s (%u)", wxString::FromUTF8(message.widget->name),
                                                          static_cast<unsigned>(message.widget->id));
            wxTreeItemId widgetNode;
            for (wxTreeItemId item = tree_->GetFirstChild(layerNode, cookie); item.IsOk();
                 item = tree_->GetNextChild(layerNode, cookie)) {
                if (tree_->GetItemText(item) == widgetText) widgetNode = item;
            }
            if (!widgetNode.IsOk()) widgetNode = tree_->AppendItem(layerNode, widgetText);
            tree_->AppendItem(widgetNode, wxString::FromUTF8(message.title), -1, -1, new MessageData(i));
        }
    }
    tree_->ExpandAll();
    tree_->Thaw();
}

void MessagePanel::add(const PendingMessage& message)
{
    messages_.push_back(message);
    rebuild();
    updateButtons();
}

void MessagePanel::clear()
{
    messages_.clear();
    rebuild();
    updateButtons();
}

void MessagePanel::setConnected(bool connected)
{
    connected_ = connected;
    updateButtons();
}

void MessagePanel::updateButtons()
{
    remove_->Enable(!messages_.empty());
    clear_->Enable(!messages_.empty());
    send_->Enable(connected_ && !messages_.empty());
}

void MessagePanel::onRemove()
{
    const wxTreeItemId selected = tree_->GetSelection();
    if (selected.IsOk()) {
        if (const auto* data = dynamic_cast<MessageData*>(tree_->GetItemData(selected)); data != nullptr) {
            messages_.erase(messages_.begin() + static_cast<std::ptrdiff_t>(data->index));
            rebuild();
            updateButtons();
        }
    }
}

// ---------------------------------------------------------------------------
// ElementPanel
// ---------------------------------------------------------------------------

ElementPanel::ElementPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    header_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    sizer->Add(header_, 0, wxALL, 6);
    listBox_ = new wxStaticBoxSizer(wxVERTICAL, this, "Messages");
    messages_ = new wxListBox(listBox_->GetStaticBox(), wxID_ANY);
    listBox_->Add(messages_, 1, wxEXPAND | wxALL, 4);
    sizer->Add(listBox_, 1, wxEXPAND | wxLEFT | wxRIGHT, 4);
    header_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    contentTitle_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    tableHeader_ = tableHeader(this);
    sizer->Add(contentTitle_, 0, wxLEFT | wxRIGHT | wxTOP, 6);
    sizer->Add(tableHeader_, 0, wxLEFT | wxRIGHT | wxBOTTOM, 4);
    content_ = new wxPropertyGrid(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                  wxPG_DEFAULT_STYLE | wxPG_SPLITTER_AUTO_CENTER | wxPG_TOOLTIPS);
    content_->SetVerticalSpacing(2);
    sizer->Add(content_, 2, wxEXPAND | wxLEFT | wxRIGHT, 4);
    auto* bottom = new wxBoxSizer(wxHORIZONTAL);
    bottom->AddStretchSpacer();
    add_ = new wxButton(this, wxID_ANY, "Add");
    bottom->Add(add_, 0, wxALL, 4);
    sizer->Add(bottom, 0, wxEXPAND);
    SetSizer(sizer);

    messages_->Bind(wxEVT_LISTBOX, [this](wxCommandEvent&) { onMessageSelected(); });
    content_->Bind(wxEVT_PG_CHANGED, [this](wxPropertyGridEvent& e) { onMessageEdited(e); });
    add_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onAddPressed(); });
}

void ElementPanel::clear()
{
    catalog_ = nullptr;
    layer_ = nullptr;
    widget_ = nullptr;
    ids_.clear();
    current_ = PendingMessage{};
    header_->SetLabel(wxEmptyString);
    messages_->Clear();
    contentTitle_->SetLabel(wxEmptyString);
    content_->Clear();
    add_->Enable(false);
    // an empty panel until an element is selected (as the reference client)
    listBox_->Show(false);
    contentTitle_->Show(false);
    tableHeader_->Show(false);
    content_->Show(false);
    add_->Show(false);
    Layout();
}

void ElementPanel::showContent()
{
    listBox_->Show(true);
    contentTitle_->Show(true);
    tableHeader_->Show(true);
    content_->Show(true);
    add_->Show(true);
    Layout();
}

void ElementPanel::setConnected(bool connected)
{
    connected_ = connected;
    add_->Enable(connected && !current_.title.empty());
}

void ElementPanel::showWidget(const WidgetCatalog* catalog, const Layer* layer, const Widget* widget)
{
    clear();
    catalog_ = catalog;
    layer_ = layer;
    widget_ = widget;
    if (widget == nullptr || layer == nullptr || catalog == nullptr) return;
    header_->SetLabel(wxString::Format("%s   ID: %u", wxString::FromUTF8(widget->type), static_cast<unsigned>(widget->id)));
    showContent();
    std::vector<const catalog::MessageDef*> list = catalog->messages(widget->type);
    std::sort(list.begin(), list.end(), [](const catalog::MessageDef* a, const catalog::MessageDef* b) { return a->hexId < b->hexId; });
    for (const catalog::MessageDef* message : list) {
        ids_.push_back(message->hexId);
        messages_->Append(wxString::FromUTF8(message->arincId));
    }
    if (messages_->GetCount() > 0) messages_->SetSelection(0);
    onMessageSelected();
}

void ElementPanel::showLayer(const WidgetCatalog* catalog, const Layer* layer)
{
    clear();
    catalog_ = catalog;
    layer_ = layer;
    if (layer == nullptr) return;
    header_->SetLabel(wxString::Format("appliID: %u    layerID: %u", static_cast<unsigned>(layer->appliId),
                                       static_cast<unsigned>(layer->id)));
    showContent();
    listBox_->GetStaticBox()->SetLabel("Requests");
    for (const std::uint16_t request : {proto::ReqLayerActive, proto::ReqLayerInactive, proto::ReqLayerVisible, proto::ReqFocusOnWidget}) {
        ids_.push_back(request);
        messages_->Append(wxString::FromUTF8(proto::requestName(request)));
    }
    if (messages_->GetCount() > 0) messages_->SetSelection(0);
    onMessageSelected();
}

void ElementPanel::onMessageSelected()
{
    const int selection = messages_->GetSelection();
    content_->Clear();
    if (selection < 0 || layer_ == nullptr || selection >= static_cast<int>(ids_.size())) {
        current_ = PendingMessage{};
        contentTitle_->SetLabel(wxEmptyString);
        add_->Enable(false);
        return;
    }
    const std::uint16_t id = ids_[static_cast<std::size_t>(selection)];
    current_ = widget_ != nullptr && catalog_ != nullptr ? makeParameterMessage(*catalog_, *layer_, *widget_, id)
                                                          : makeLayerRequest(*layer_, id);
    const std::string kind = current_.request ? "Request " : "Message ";
    contentTitle_->SetLabel(wxString::FromUTF8(kind + current_.title));
    content_->Freeze();
    if (current_.request) {
        for (std::size_t i = 0; i < current_.names.size(); ++i) {
            content_->Append(new wxIntProperty(wxString::FromUTF8(current_.names[i]), wxString::FromUTF8(current_.names[i]),
                                               static_cast<long>(integerValue(current_.values[i]))));
        }
    } else {
        for (std::size_t i = 0; i < current_.names.size(); ++i) {
            const wxString name = wxString::FromUTF8(current_.names[i]);
            wxPGProperty* prop = nullptr;
            const catalog::ParamDef* param = catalog_->findParam(widget_->type, current_.names[i]);
            if (param != nullptr) {
                prop = makeProperty(*param, toDfText(*param, current_.values[i]), name);
            } else if (current_.types[i] == catalog::WireType::String) {
                prop = new wxStringProperty(name, name, wxString::FromUTF8(toString(current_.values[i])));
            } else {
                prop = new wxIntProperty(name, name, static_cast<long>(integerValue(current_.values[i])));
            }
            content_->Append(prop);
        }
    }
    content_->Thaw();
    add_->Enable(connected_ && !current_.title.empty());
}

void ElementPanel::onMessageEdited(wxPropertyGridEvent& event)
{
    if (current_.title.empty()) return;
    const std::string name = event.GetPropertyName().ToStdString();
    for (std::size_t i = 0; i < current_.names.size(); ++i) {
        if (current_.names[i] != name) continue;
        const std::string text = propertyText(event.GetProperty());
        if (current_.request) {
            current_.values[i] = PropValue(parseInteger(text).value_or(0));
        } else {
            const catalog::ParamDef* param = catalog_->findParam(widget_->type, name);
            current_.values[i] = parsePart(param, current_.types[i], text);
        }
    }
}

void ElementPanel::onAddPressed()
{
    if (!current_.title.empty() && onAdd) onAdd(current_);
}

// ---------------------------------------------------------------------------
// WidgetChooserDialog
// ---------------------------------------------------------------------------

WidgetChooserDialog::WidgetChooserDialog(wxWindow* parent, const WidgetCatalog& catalog, const wxString& title)
    : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxSize(720, 560), wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto* scroll = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL);
    scroll->SetScrollRate(10, 10);
    auto* groups = new wxBoxSizer(wxVERTICAL);
    constexpr int perRow = 8; // 8 icon buttons per row, as in the reference editor
    for (const catalog::WidgetCategory category : kCategories) {
        const std::vector<std::string> types = catalog.widgetTypes(category);
        if (types.empty()) continue;
        auto* box = new wxStaticBoxSizer(wxVERTICAL, scroll, categoryName(category));
        auto* grid = new wxFlexGridSizer(perRow, 4, 4);
        for (const std::string& type : types) {
            auto* button = new wxButton(scroll, wxID_ANY, wxString::FromUTF8(type.substr(5)), wxDefaultPosition, wxSize(150, 28));
            button->SetToolTip(wxString::FromUTF8(type));
            button->Bind(wxEVT_BUTTON, [this, type](wxCommandEvent& e) {
                const bool confirmed = chosen_ == type;
                chosen_ = type;
                if (confirmed) EndModal(wxID_OK);
                else e.Skip();
            });
            grid->Add(button, 0, wxEXPAND);
        }
        box->Add(grid, 1, wxEXPAND | wxALL, 4);
        groups->Add(box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 4);
    }
    scroll->SetSizer(groups);
    sizer->Add(scroll, 1, wxEXPAND | wxALL, 8);
    auto* buttons = new wxStdDialogButtonSizer();
    auto* yes = new wxButton(this, wxID_OK, "Yes");
    yes->Disable(); // enabled once a type is picked in the groups
    buttons->AddButton(yes);
    buttons->AddButton(new wxButton(this, wxID_CANCEL, "Cancel"));
    buttons->Realize();
    sizer->Add(buttons, 0, wxALIGN_RIGHT | wxALL, 8);
    SetSizer(sizer);
    CentreOnParent();
    // picking a type selects it; "Yes" then confirms (a second click on a
    // button confirms directly, like a double click)
    scroll->Bind(wxEVT_BUTTON, [this, yes](wxCommandEvent& e) {
        yes->Enable();
        e.Skip();
    }, wxID_ANY);
    yes->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { EndModal(wxID_OK); });
}

} // namespace arinc661::wxui
