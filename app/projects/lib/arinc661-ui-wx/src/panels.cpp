#include "arinc661/wx/panels.h"

#include <algorithm>
#include <cstdlib>

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/filedlg.h>
#include <wx/image.h>
#include <wx/imaglist.h>
#include <wx/listctrl.h>
#include <wx/log.h>
#include <wx/sizer.h>
#include <wx/statbmp.h>
#include <wx/stattext.h>
#include <wx/srchctrl.h>
#include <wx/textfile.h>
#include <wx/toolbar.h>
#include <wx/txtstrm.h>
#include <wx/wfstream.h>

#include <spdlog/sinks/dist_sink.h>
#include <spdlog/sinks/stdout_sinks.h>

#include "arinc661/core/logging.h"
#include "arinc661/core/protocol.h"
#include "arinc661/core/runtime.h"
#include "arinc661/wx/app_support.h"
#include "arinc661/wx/icons.h"
#include "arinc661/wx/theme.h"

namespace arinc661::wxui {

// A record of a toolkit logger, handed over to the GUI thread.
wxDECLARE_EVENT(EVT_LOG_LINE, wxEvent);

namespace {

/// One record of a toolkit logger, handed over to the GUI thread.
class LogLineEvent final : public wxEvent {
public:
    LogLineEvent(LogLevel level, std::string source, std::string text)
        : wxEvent(0, EVT_LOG_LINE), level(level), source(std::move(source)), text(std::move(text))
    {
    }
    wxEvent* Clone() const override { return new LogLineEvent(*this); }
    LogLevel level;
    std::string source;
    std::string text;
};

LogLevel toLogLevel(spdlog::level::level_enum level)
{
    if (level >= spdlog::level::err) return LogLevel::Error;
    if (level >= spdlog::level::warn) return LogLevel::Warning;
    if (level >= spdlog::level::info) return LogLevel::Info;
    return LogLevel::Debug;
}

/// spdlog sink feeding a LogPanel from any thread.
class LogPanelSink final : public spdlog::sinks::base_sink<std::mutex> {
public:
    explicit LogPanelSink(LogPanel* panel) : panel_(panel) {}

protected:
    void sink_it_(const spdlog::details::log_msg& msg) override
    {
        const std::string name(msg.logger_name.data(), msg.logger_name.size());
        // the names of the toolkit loggers are "cxx661.server" ...: the suffix is enough
        const std::size_t dot = name.rfind('.');
        auto* event = new LogLineEvent(toLogLevel(msg.level), dot == std::string::npos ? name : name.substr(dot + 1),
                                       std::string(msg.payload.data(), msg.payload.size()));
        wxQueueEvent(panel_, event);
    }
    void flush_() override {}

private:
    LogPanel* panel_;
};

/// Node of the widget tree. It keeps the identifiers next to the pointers:
/// undo and redo put the layers back as other objects, and a node of the tree
/// built before that still knows what it names.
class NodeData final : public wxClientData {
public:
    NodeData(Layer* l, Widget* w) : layer(l), widget(w), layerId(l != nullptr ? l->id : 0), widgetId(w != nullptr ? w->id : 0) {}
    Layer* layer;
    Widget* widget;
    LayerId layerId;
    WidgetId widgetId;
};

/// Columns of the output table.
enum { COL_LEVEL = 0, COL_TIME, COL_SOURCE, COL_TEXT };

constexpr const char* kLevelNames[] = {"DEBUG", "INFO", "WARN", "ERROR"};

/// Images of the widget tree, in the order of the image list.
enum TreeImage { IMG_LAYER = 0, IMG_CONTAINER, IMG_INTERACTIVE, IMG_GRAPHIC, IMG_MAP, IMG_WIDGET, IMG_DOCUMENT };

int treeImage(std::string_view type)
{
    const catalog::WidgetDef* def = WidgetCatalog::forSupplement(8).find(type);
    if (def == nullptr) return IMG_WIDGET;
    switch (def->category) {
    case catalog::WidgetCategory::Container: return IMG_CONTAINER;
    case catalog::WidgetCategory::Graphic: return IMG_GRAPHIC;
    case catalog::WidgetCategory::Interactive: return IMG_INTERACTIVE;
    case catalog::WidgetCategory::Map: return IMG_MAP;
    default: return IMG_WIDGET;
    }
}

enum {
    ID_LOG_LEVEL = wxID_HIGHEST + 1,
    ID_LOG_AUTOSCROLL,
    ID_LOG_CLEAR,
    ID_LOG_SAVE,
    ID_OUT_REMOVE,
    ID_OUT_CLEAR,
    ID_OUT_SEND,
    ID_CHOOSER_CATEGORY,
};

/// The virtual table of the output panel.
class LogList final : public wxListView {
public:
    LogList(wxWindow* parent, const LogPanel* owner) : wxListView(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                                                wxLC_REPORT | wxLC_SINGLE_SEL | wxLC_VIRTUAL),
                                                       owner_(owner)
    {
    }

    wxString OnGetItemText(long item, long column) const override
    {
        const LogEntry& entry = owner_->entryAt(static_cast<std::size_t>(item));
        switch (column) {
        case COL_LEVEL: return kLevelNames[static_cast<int>(entry.level)];
        case COL_TIME: return entry.time;
        case COL_SOURCE: return entry.source;
        default: return entry.text;
        }
    }

    wxItemAttr* OnGetItemAttr(long item) const override
    {
        const LogEntry& entry = owner_->entryAt(static_cast<std::size_t>(item));
        switch (entry.level) {
        case LogLevel::Error:
            if (!error_) error_ = attribute(theme::error());
            return error_.get();
        case LogLevel::Warning:
            if (!warning_) warning_ = attribute(theme::warning());
            return warning_.get();
        case LogLevel::Debug:
            if (!debug_) debug_ = attribute(theme::muted());
            return debug_.get();
        default: return nullptr;
        }
    }

    int OnGetItemImage(long item) const override
    {
        return static_cast<int>(owner_->entryAt(static_cast<std::size_t>(item)).level);
    }

private:
    static std::unique_ptr<wxItemAttr> attribute(const wxColour& colour)
    {
        auto attr = std::make_unique<wxItemAttr>();
        attr->SetTextColour(colour);
        return attr;
    }
    const LogPanel* owner_;
    mutable std::unique_ptr<wxItemAttr> error_;
    mutable std::unique_ptr<wxItemAttr> warning_;
    mutable std::unique_ptr<wxItemAttr> debug_;
};

/// Image list of the levels (Debug, Info, Warning, Error) for the table.
wxImageList* levelImages(wxWindow* window)
{
    const int size = window->FromDIP(16);
    auto* images = new wxImageList(size, size);
    for (const wxBitmapBundle& icon : {icons::debug(), icons::info(), icons::warning(), icons::error()}) {
        images->Add(icon.GetBitmapFor(window));
    }
    return images;
}

wxString timeStamp()
{
    return wxDateTime::UNow().Format("%H:%M:%S.%l");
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

/// Where a parameter is shown in the property grid.
enum class Group { Layout, Appearance, Parameter };

Group groupOf(const catalog::ParamDef& def)
{
    const std::string_view n = def.name;
    if (n.starts_with("Pos") || n.starts_with("Size") || n.starts_with("LongSize") || n.starts_with("Anchor") ||
        n.starts_with("Angle") || n.starts_with("Rotation") || n.starts_with("Radius") || n.starts_with("Thickness") ||
        n.starts_with("Scale")) {
        return Group::Layout;
    }
    switch (def.api) {
    case catalog::ApiType::Color:
    case catalog::ApiType::Font:
    case catalog::ApiType::Picture:
    case catalog::ApiType::Symbol:
    case catalog::ApiType::Clip:
    case catalog::ApiType::Blink:
    case catalog::ApiType::LineStyle:
    case catalog::ApiType::StyleSet:
        return Group::Appearance;
    default: break;
    }
    if (n.starts_with("Color") || n.starts_with("Font") || n.starts_with("Fill") || n.starts_with("Line") ||
        n.starts_with("Frame") || n.starts_with("Transp") || n.starts_with("Blink") || n == "Visible" ||
        n == "Enable" || n.starts_with("StyleSet") || n.starts_with("Mask") || n.starts_with("Picture") ||
        n.starts_with("Symbol")) {
        return Group::Appearance;
    }
    return Group::Parameter;
}

/// Help text of a parameter row: its ARINC name, type and whether a UA may set it at run time.
wxString helpOf(const catalog::ParamDef& def)
{
    wxString help = wxString::FromUTF8(def.arincId) + "   " + wxString::FromUTF8(displayType(def));
    if (def.runtime) help += "   may be set at run time (A661_CMD_SET_PARAMETER)";
    else help += "   design-time parameter of the Definition File";
    return help;
}

/// Text of a row of the layer grid (Name, ID, AppliID, Width, Height, ContextNumber): the
/// value of the layer as the Definition File writes it.
std::string layerRowText(const Layer& layer, std::string_view name)
{
    if (name == "Name") return layer.name;
    if (name == "ID") return std::to_string(layer.id);
    if (name == "AppliID") return std::to_string(layer.appliId);
    if (name == "Width") return std::to_string(layer.width);
    if (name == "Height") return std::to_string(layer.height);
    if (name == "ContextNumber") return std::to_string(layer.context);
    return {};
}

/// Categories of the widget chooser, in the order of the catalogue.
constexpr catalog::WidgetCategory kCategories[] = {catalog::WidgetCategory::Container, catalog::WidgetCategory::Graphic,
                                                    catalog::WidgetCategory::Interactive, catalog::WidgetCategory::Map,
                                                    catalog::WidgetCategory::Misc};

const char* categoryName(catalog::WidgetCategory category)
{
    switch (category) {
    case catalog::WidgetCategory::Container: return "Container";
    case catalog::WidgetCategory::Graphic: return "Graphic";
    case catalog::WidgetCategory::Interactive: return "Interactive";
    case catalog::WidgetCategory::Map: return "Map";
    case catalog::WidgetCategory::Misc: return "Misc";
    }
    return "Misc";
}

wxString hexId(std::uint16_t id)
{
    return wxString::Format("0x%04X", static_cast<unsigned>(id));
}

} // namespace

wxDEFINE_EVENT(EVT_LOG_LINE, wxEvent);

// ---------------------------------------------------------------------------
// LogPanel
// ---------------------------------------------------------------------------

LogPanel::LogPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    bar_ = new wxAuiToolBar(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxAUI_TB_PLAIN_BACKGROUND);
    bar_->SetToolBitmapSize(FromDIP(wxSize(18, 18)));
    auto* label = new wxStaticText(bar_, wxID_ANY, "Show:");
    label->SetForegroundColour(theme::muted());
    bar_->AddControl(label, "Minimum level");
    levelChoice_ = new wxChoice(bar_, ID_LOG_LEVEL);
    for (const char* text : {"Errors only", "Warnings", "Information", "Everything"}) levelChoice_->Append(text);
    levelChoice_->SetSelection(2);
    levelChoice_->SetMinSize(FromDIP(wxSize(118, -1)));
    levelChoice_->SetToolTip("Lines below this level are hidden (they are still saved to file)");
    bar_->AddControl(levelChoice_, "Minimum level");
    bar_->AddSeparator();
    bar_->AddTool(ID_LOG_AUTOSCROLL, "Follow", icons::visible(), wxEmptyString, wxITEM_CHECK);
    bar_->ToggleTool(ID_LOG_AUTOSCROLL, true);
    bar_->AddStretchSpacer();
    bar_->AddTool(ID_LOG_CLEAR, "Clear", icons::erase(), "Remove every line");
    bar_->AddTool(ID_LOG_SAVE, "Save...", icons::saveFile(), "Save the lines to a text file");
    bar_->Realize();
    sizer->Add(bar_, 0, wxEXPAND);
    list_ = new LogList(this, this);
    list_->SetImageList(levelImages(this), wxIMAGE_LIST_SMALL);
    list_->SetFont(theme::monospace());
    list_->AppendColumn("Level", wxLIST_FORMAT_LEFT, FromDIP(74));
    list_->AppendColumn("Time", wxLIST_FORMAT_LEFT, FromDIP(124));
    list_->AppendColumn("Source", wxLIST_FORMAT_LEFT, FromDIP(86));
    list_->AppendColumn("Message", wxLIST_FORMAT_LEFT, 400);
    sizer->Add(list_, 1, wxEXPAND);
    SetSizer(sizer);
    Bind(EVT_LOG_LINE, [this](wxEvent& e) {
        const auto& line = static_cast<LogLineEvent&>(e);
        appendEntry(line.level, line.source, line.text);
    });
    levelChoice_->Bind(wxEVT_CHOICE, &LogPanel::onLevelFilter, this);
    bar_->Bind(wxEVT_TOOL, &LogPanel::onAutoScroll, this, ID_LOG_AUTOSCROLL);
    bar_->Bind(wxEVT_TOOL, [this](wxCommandEvent&) { clear(); }, ID_LOG_CLEAR);
    bar_->Bind(wxEVT_TOOL, &LogPanel::onSave, this, ID_LOG_SAVE);
    Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
        e.Skip();
        // the message column takes the remaining width
        int used = 0;
        for (int col = 0; col < COL_TEXT; ++col) used += list_->GetColumnWidth(col);
        const int rest = list_->GetClientSize().GetWidth() - used - FromDIP(4);
        if (rest > FromDIP(100)) list_->SetColumnWidth(COL_TEXT, rest);
    });
}

void LogPanel::attachLogging(spdlog::level::level_enum level)
{
    // CXX661_LOG_STDERR=1: mirror the log to stderr (screenshots, debugging)
    if (std::getenv("CXX661_LOG_STDERR") != nullptr) {
        auto dist = std::make_shared<spdlog::sinks::dist_sink_mt>();
        dist->add_sink(std::make_shared<LogPanelSink>(this));
        dist->add_sink(std::make_shared<spdlog::sinks::stderr_sink_mt>());
        log::configure(dist, level);
        return;
    }
    log::configure(std::make_shared<LogPanelSink>(this), level);
}

void LogPanel::appendLine(const std::string& line, bool error)
{
    appendEntry(error ? LogLevel::Error : LogLevel::Info, "program", line);
}

void LogPanel::appendEntry(LogLevel level, std::string_view source, std::string_view text)
{
    const std::size_t limit = static_cast<std::size_t>(maximumLines_ > 0 ? maximumLines_ : 5000);
    if (entries_.size() >= limit) {
        // drop the oldest tenth at once (keeping the table contiguous)
        const std::size_t drop = std::max<std::size_t>(limit / 10, 1);
        entries_.erase(entries_.begin(), entries_.begin() + static_cast<std::ptrdiff_t>(drop));
        errors_ = warnings_ = 0;
        for (const LogEntry& entry : entries_) {
            if (entry.level == LogLevel::Error) ++errors_;
            if (entry.level == LogLevel::Warning) ++warnings_;
        }
        rebuildView();
    }
    LogEntry entry;
    entry.level = level;
    entry.time = timeStamp();
    entry.source = wxString::FromUTF8(source.data(), source.size());
    entry.text = wxString::FromUTF8(text.data(), text.size());
    entries_.push_back(std::move(entry));
    if (level == LogLevel::Error) ++errors_;
    if (level == LogLevel::Warning) ++warnings_;
    if (level >= filter_) {
        visible_.push_back(entries_.size() - 1);
        list_->SetItemCount(static_cast<long>(visible_.size()));
        if (autoScroll_) list_->EnsureVisible(static_cast<long>(visible_.size()) - 1);
    }
    if (onAppend) onAppend(level);
}

void LogPanel::clear()
{
    entries_.clear();
    visible_.clear();
    errors_ = warnings_ = 0;
    list_->SetItemCount(0);
}

void LogPanel::saveToFile(const std::filesystem::path& file)
{
    wxFileOutputStream stream(wxString::FromUTF8(file.string()));
    if (!stream.IsOk()) return;
    wxTextOutputStream out(stream);
    for (const LogEntry& entry : entries_) {
        out << entry.time << " [" << kLevelNames[static_cast<int>(entry.level)] << "] " << entry.source << ": "
            << entry.text << "\n";
    }
}

void LogPanel::setLevelFilter(LogLevel level)
{
    filter_ = level;
    const int index = 3 - static_cast<int>(level);
    if (levelChoice_->GetSelection() != index) levelChoice_->SetSelection(index);
    rebuildView();
}

void LogPanel::rebuildView()
{
    visible_.clear();
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].level >= filter_) visible_.push_back(i);
    }
    list_->SetItemCount(static_cast<long>(visible_.size()));
    if (autoScroll_ && !visible_.empty()) list_->EnsureVisible(static_cast<long>(visible_.size()) - 1);
}

void LogPanel::onLevelFilter(wxCommandEvent&)
{
    setLevelFilter(static_cast<LogLevel>(3 - levelChoice_->GetSelection()));
}

void LogPanel::onAutoScroll(wxCommandEvent&)
{
    autoScroll_ = bar_->GetToolToggled(ID_LOG_AUTOSCROLL);
}

void LogPanel::onSave(wxCommandEvent&)
{
    wxFileDialog dialog(this, "Save the output", "", "cxx661-output.txt", "Text file (*.txt)|*.txt|All files (*.*)|*.*",
                        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dialog.ShowModal() != wxID_OK) return;
    saveToFile(dialog.GetPath().ToStdString());
}

// ---------------------------------------------------------------------------
// labels, icons, header line
// ---------------------------------------------------------------------------

wxString widgetName(const Widget& widget)
{
    return wxString::FromUTF8(widget.name.empty() ? widget.type : widget.name);
}

wxString layerName(const Layer& layer)
{
    return layer.name.empty() ? wxString::Format("Layer %u", static_cast<unsigned>(layer.id))
                              : wxString::FromUTF8(layer.name);
}

wxString widgetTypeName(std::string_view arincId)
{
    return wxString::FromUTF8(arincId.starts_with("A661_") ? arincId.substr(5) : arincId);
}

bool focusIsInside(const wxWindow* window)
{
    const wxWindow* focus = wxWindow::FindFocus();
    while (focus != nullptr) {
        if (focus == window) return true;
        focus = focus->GetParent();
    }
    return false;
}

wxBitmapBundle widgetIcon(std::string_view arincType)
{
    const catalog::WidgetDef* def = WidgetCatalog::forSupplement(8).find(arincType);
    if (def == nullptr) return icons::widgets();
    switch (def->category) {
    case catalog::WidgetCategory::Container: return icons::container();
    case catalog::WidgetCategory::Graphic: return icons::graphic();
    case catalog::WidgetCategory::Interactive: return icons::interactive();
    case catalog::WidgetCategory::Map: return icons::map();
    default: return icons::widgets();
    }
}

HeaderLine::HeaderLine(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    icon_ = new wxStaticBitmap(this, wxID_ANY, wxNullBitmap);
    title_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    wxFont font = title_->GetFont();
    font.MakeBold();
    title_->SetFont(font);
    subtitle_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    subtitle_->SetFont(theme::smallFont());
    subtitle_->SetForegroundColour(theme::muted());
    auto* column = new wxBoxSizer(wxVERTICAL);
    column->Add(title_, 0, wxALIGN_CENTER_VERTICAL);
    column->Add(subtitle_, 0, wxALIGN_CENTER_VERTICAL);
    row->Add(icon_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, 8);
    row->Add(column, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, 6);
    SetSizer(row);
}

void HeaderLine::set(const wxBitmapBundle& icon, const wxString& title, const wxString& subtitle)
{
    // the same texts again (a value was refreshed): nothing moves
    if (title_->GetLabel() == title && subtitle_->GetLabel() == subtitle && icon_->GetBitmap().IsOk()) return;
    icon_->SetBitmap(icon);
    title_->SetLabel(title);
    subtitle_->SetLabel(subtitle);
    InvalidateBestSize();
    Layout();
    if (GetParent() != nullptr) GetParent()->Layout();
}

void HeaderLine::clear()
{
    icon_->SetBitmap(wxNullBitmap);
    title_->SetLabel(wxEmptyString);
    subtitle_->SetLabel(wxEmptyString);
    InvalidateBestSize();
    Layout();
    if (GetParent() != nullptr) GetParent()->Layout();
}

// ---------------------------------------------------------------------------
// WidgetTreePanel
// ---------------------------------------------------------------------------

WidgetTreePanel::WidgetTreePanel(wxWindow* parent, const wxString& rootLabel)
    : wxPanel(parent, wxID_ANY), rootLabel_(rootLabel.IsEmpty() ? wxString("Layers") : rootLabel)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    filter_ = new wxSearchCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxTE_PROCESS_ENTER);
    filter_->SetDescriptiveText("Filter widgets   Ctrl+F");
    filter_->ShowSearchButton(true);
    filter_->ShowCancelButton(true);
    sizer->Add(filter_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    tree_ = new wxTreeListCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTL_DEFAULT_STYLE);
    tree_->AppendColumn("Widget", FromDIP(180), wxALIGN_LEFT, wxCOL_RESIZABLE);
    tree_->AppendColumn("Type", FromDIP(172), wxALIGN_LEFT, wxCOL_RESIZABLE);
    tree_->AppendColumn("ID", FromDIP(64), wxALIGN_RIGHT, wxCOL_RESIZABLE);
    const wxWithImages::Images images = {icons::layers(),  icons::container(), icons::interactive(),
                                         icons::graphic(), icons::map(),        icons::widgets(),
                                         icons::document()};
    tree_->SetImages(images);
    sizer->Add(tree_, 1, wxEXPAND | wxALL, 4);
    SetSizer(sizer);
    tree_->Bind(wxEVT_TREELIST_SELECTION_CHANGED, &WidgetTreePanel::onSelection, this);
    tree_->Bind(wxEVT_TREELIST_ITEM_CONTEXT_MENU, &WidgetTreePanel::onContextMenuEvent, this);
    tree_->Bind(wxEVT_TREELIST_ITEM_ACTIVATED, &WidgetTreePanel::onActivated, this);
    filter_->Bind(wxEVT_TEXT, &WidgetTreePanel::onFilter, this);
    filter_->Bind(wxEVT_SEARCHCTRL_CANCEL_BTN, [this](wxCommandEvent&) { filter_->SetValue(wxEmptyString); });
}

WidgetTreePanel::~WidgetTreePanel() = default;

void WidgetTreePanel::setRootLabel(const wxString& label)
{
    if (!label.IsEmpty()) rootLabel_ = label;
}

void WidgetTreePanel::focusFilter()
{
    filter_->SetFocus();
    filter_->SelectAll();
}

bool WidgetTreePanel::filterHasFocus() const
{
    return focusIsInside(filter_);
}

bool WidgetTreePanel::itemMatches(const Widget& widget, const wxString& needle) const
{
    if (needle.IsEmpty()) return true;
    const wxString name = widgetName(widget);
    return name.Upper().Contains(needle) || wxString::FromUTF8(widget.type).Upper().Contains(needle);
}

wxTreeListItem WidgetTreePanel::appendWidgets(wxTreeListItem parent, Layer& layer, const Widget& widget)
{
    const wxTreeListItem node = tree_->AppendItem(parent, widgetName(widget), treeImage(widget.type));
    tree_->SetItemText(node, 1, wxString::FromUTF8(widget.type));
    tree_->SetItemText(node, 2, wxString::Format("%u", static_cast<unsigned>(widget.id)));
    tree_->SetItemData(node, new NodeData(&layer, const_cast<Widget*>(&widget)));
    // containers are expanded unless the tree is big
    for (const auto& child : widget.children) {
        if (!itemMatches(child, needle_) && child.children.empty()) continue;
        appendWidgets(node, layer, child);
    }
    if (!needle_.IsEmpty() || widget.children.size() <= 40) tree_->Expand(node);
    return node;
}

void WidgetTreePanel::setDefinition(CdsDefinition* def, bool reselecting)
{
    def_ = def;
    // the nodes are gone: with `reselecting` the cleared selection is not
    // reported (the caller selects again right after, the panels keep their
    // content), and the next selection is reported even for the same element
    const bool wasQuiet = quiet_;
    if (reselecting) quiet_ = true;
    tree_->DeleteAllItems();
    quiet_ = wasQuiet;
    if (reselecting) {
        notifiedLayer_ = nullptr;
        notifiedWidget_ = nullptr;
    } else {
        notify(nullptr, nullptr);
    }
    if (def_ == nullptr) return;
    const wxTreeListItem root = tree_->GetRootItem();
    // several Definition Files: one node per file (the client), else the layers at the top (the editor)
    std::vector<std::pair<wxString, std::vector<Layer*>>> files;
    for (auto& layer : def_->layers) {
        if (layerFilter_ && !layerFilter_(layer)) continue;
        const wxString file = wxString::FromUTF8(layer.dfName.empty() ? layer.file.stem().string() : layer.dfName);
        auto it = std::find_if(files.begin(), files.end(), [&](const auto& f) { return f.first == file; });
        if (it == files.end()) it = files.emplace(files.end(), file, std::vector<Layer*>{});
        it->second.push_back(&layer);
    }
    const bool grouped = files.size() > 1;
    for (const auto& entry : files) {
        const wxTreeListItem parent = grouped ? tree_->AppendItem(root, entry.first, IMG_DOCUMENT) : root;
        if (grouped) tree_->SetItemData(parent, new NodeData(nullptr, nullptr));
        for (Layer* layer : entry.second) {
            const wxTreeListItem layerNode = tree_->AppendItem(parent, layerName(*layer), IMG_LAYER);
            tree_->SetItemText(layerNode, 1, "A661_LAYER");
            tree_->SetItemText(layerNode, 2, wxString::Format("%u", static_cast<unsigned>(layer->id)));
            tree_->SetItemData(layerNode, new NodeData(layer, nullptr));
            for (const auto& widget : layer->widgets) {
                if (!itemMatches(widget, needle_) && widget.children.empty()) continue;
                appendWidgets(layerNode, *layer, widget);
            }
            tree_->Expand(layerNode);
        }
        if (grouped) tree_->Expand(parent);
    }
}

void WidgetTreePanel::rebuildLayer(const Layer& layer)
{
    const wxTreeListItem node = layerItem(layer);
    if (!node.IsOk()) {
        setDefinition(def_, true);
        return;
    }
    // the caller selects again: the cleared selection is not reported (the
    // panels keep their content), and the next selection is reported even for
    // the same element as before
    const bool wasQuiet = quiet_;
    quiet_ = true;
    tree_->Freeze();
    for (wxTreeListItem child = tree_->GetFirstChild(node); child.IsOk(); child = tree_->GetFirstChild(node)) {
        tree_->DeleteItem(child);
    }
    tree_->SetItemText(node, layerName(layer));
    for (const auto& widget : layer.widgets) {
        if (!itemMatches(widget, needle_) && widget.children.empty()) continue;
        appendWidgets(node, const_cast<Layer&>(layer), widget);
    }
    tree_->Thaw();
    quiet_ = wasQuiet;
    notifiedLayer_ = nullptr;
    notifiedWidget_ = nullptr;
}

wxTreeListItem WidgetTreePanel::layerItem(const Layer& layer) const
{
    if (def_ == nullptr) return wxTreeListItem{};
    // the layer nodes are either at the top or under the node of their Definition File
    for (wxTreeListItem item = tree_->GetFirstItem(); item.IsOk(); item = tree_->GetNextItem(item)) {
        const auto* data = static_cast<const NodeData*>(tree_->GetItemData(item));
        if (data != nullptr && data->layer == &layer) return item;
    }
    return wxTreeListItem{};
}

wxTreeListItem WidgetTreePanel::findWidgetItem(wxTreeListItem parent, const Widget* widget) const
{
    for (wxTreeListItem item = tree_->GetFirstChild(parent); item.IsOk(); item = tree_->GetNextSibling(item)) {
        const auto* data = static_cast<const NodeData*>(tree_->GetItemData(item));
        if (data != nullptr && data->widget == widget) return item;
        if (tree_->GetFirstChild(item).IsOk()) {
            if (const wxTreeListItem found = findWidgetItem(item, widget); found.IsOk()) return found;
        }
    }
    return wxTreeListItem{};
}

void WidgetTreePanel::notify(const Layer* layer, const Widget* widget)
{
    if (quiet_) return;
    if (layer == notifiedLayer_ && widget == notifiedWidget_) return;
    notifiedLayer_ = layer;
    notifiedWidget_ = widget;
    if (onSelect) onSelect(layer, widget);
}

void WidgetTreePanel::selectLayer(const Layer& layer)
{
    const wxTreeListItem node = layerItem(layer);
    if (node.IsOk()) {
        tree_->Select(node);
        tree_->EnsureVisible(node);
        notify(&layer, nullptr);
    }
}

void WidgetTreePanel::selectWidget(const Layer& layer, const Widget* widget)
{
    if (widget == nullptr) {
        selectLayer(layer);
        return;
    }
    const wxTreeListItem layerNode = layerItem(layer);
    if (!layerNode.IsOk()) return;
    if (const wxTreeListItem node = findWidgetItem(layerNode, widget); node.IsOk()) {
        tree_->Select(node);
        tree_->EnsureVisible(node);
        notify(&layer, widget);
    }
}

void WidgetTreePanel::clearSelection()
{
    quiet_ = true;
    tree_->GetDataView()->UnselectAll();
    quiet_ = false;
    notify(nullptr, nullptr);
}

void WidgetTreePanel::onSelection(wxTreeListEvent& event)
{
    // a stale "selection cleared" event may arrive after the control was rebuilt
    // and a node selected again: the current selection of the control decides
    const wxTreeListItem item = tree_->GetSelection().IsOk() ? tree_->GetSelection() : event.GetItem();
    const auto* data = item.IsOk() ? static_cast<const NodeData*>(tree_->GetItemData(item)) : nullptr;
    if (data == nullptr || (data->layer == nullptr && data->widget == nullptr)) {
        notify(nullptr, nullptr);
        return;
    }
    notify(data->layer, data->widget);
}

void WidgetTreePanel::onContextMenuEvent(wxTreeListEvent& event)
{
    // the position of the mouse in screen coordinates (the menu opens where the user clicked)
    wxPoint point = wxGetMousePosition();
    if (point.x < 0 || point.y < 0) {
        point = tree_->ClientToScreen(wxPoint(FromDIP(24), FromDIP(24)));
    }
    const wxTreeListItem item = event.GetItem();
    const auto* data = item.IsOk() ? static_cast<const NodeData*>(tree_->GetItemData(item)) : nullptr;
    if (data == nullptr || (data->layer == nullptr && data->widget == nullptr)) {
        if (onRootContextMenu) onRootContextMenu(point);
        return;
    }
    if (onContextMenu) onContextMenu(data->layer, data->widget, point);
}

void WidgetTreePanel::onActivated(wxTreeListEvent& event)
{
    const wxTreeListItem item = event.GetItem();
    const auto* data = item.IsOk() ? static_cast<const NodeData*>(tree_->GetItemData(item)) : nullptr;
    if (data == nullptr) return;
    if (data->layer != nullptr && data->widget == nullptr) {
        if (onLayerActivated) onLayerActivated(*data->layer);
    } else if (data->layer == nullptr) {
        if (tree_->IsExpanded(item)) tree_->Collapse(item);
        else tree_->Expand(item);
    }
}

void WidgetTreePanel::onFilter(wxCommandEvent& event)
{
    event.Skip();
    const wxString clean = filter_->GetValue().Upper().Trim(false).Trim(true);
    if (clean == needle_) return;
    needle_ = clean;
    if (def_ == nullptr) return;
    // remember the selection, rebuild with the matching widgets only
    const Layer* layer = selectedLayer();
    const Widget* widget = selectedWidget();
    setDefinition(def_);
    if (layer != nullptr) {
        if (widget != nullptr) selectWidget(*layer, widget);
        else selectLayer(*layer);
    }
}

const Layer* WidgetTreePanel::selectedLayer() const
{
    const wxTreeListItem item = tree_->GetSelection();
    const auto* data = item.IsOk() ? static_cast<const NodeData*>(tree_->GetItemData(item)) : nullptr;
    return data != nullptr ? data->layer : nullptr;
}

const Widget* WidgetTreePanel::selectedWidget() const
{
    const wxTreeListItem item = tree_->GetSelection();
    const auto* data = item.IsOk() ? static_cast<const NodeData*>(tree_->GetItemData(item)) : nullptr;
    return data != nullptr ? data->widget : nullptr;
}

wxString WidgetTreePanel::selectedText() const
{
    const wxTreeListItem item = tree_->GetSelection();
    return item.IsOk() ? tree_->GetItemText(item, 0) : wxString();
}

LayerId WidgetTreePanel::selectedLayerId() const
{
    const wxTreeListItem item = tree_->GetSelection();
    const auto* data = item.IsOk() ? static_cast<const NodeData*>(tree_->GetItemData(item)) : nullptr;
    return data != nullptr ? data->layerId : 0;
}

WidgetId WidgetTreePanel::selectedWidgetId() const
{
    const wxTreeListItem item = tree_->GetSelection();
    const auto* data = item.IsOk() ? static_cast<const NodeData*>(tree_->GetItemData(item)) : nullptr;
    return data != nullptr ? data->widgetId : 0;
}

// ---------------------------------------------------------------------------
// PropertyPanel
// ---------------------------------------------------------------------------

PropertyPanel::PropertyPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    header_ = new HeaderLine(this);
    sizer->Add(header_, 0, wxEXPAND);
    // no description box under the rows: it took a fixed hundred pixels of a
    // small pane; the help of a row appears at the pointer instead
    grid_ = new wxPropertyGridManager(this, wxID_ANY, wxDefaultPosition, wxDefaultSize,
                                      wxPG_SPLITTER_AUTO_CENTER | wxPG_NO_INTERNAL_BORDER);
    grid_->AddPage("Properties"); // the header needs a selected page
    grid_->SetColumnTitle(0, "Property");
    grid_->SetColumnTitle(1, "Value");
    grid_->GetGrid()->SetVerticalSpacing(FromDIP(2));
    grid_->GetGrid()->SetExtraStyle(wxPG_EX_HELP_AS_TOOLTIPS);
    sizer->Add(grid_, 1, wxEXPAND);
    SetSizer(sizer); // the panel lays its rows out again whenever its pane changes size
    // The manager sends the events of its grid to itself (the event object is
    // the manager), so the handler belongs to the manager: bound to the inner
    // grid it would never be called, and no edit would ever apply.
    grid_->Bind(wxEVT_PG_CHANGED, &PropertyPanel::onPropertyChange, this);
}

void PropertyPanel::setCatalog(const WidgetCatalog* catalog)
{
    catalog_ = catalog;
}

void PropertyPanel::setEditable(bool editable)
{
    if (editable_ == editable) return;
    editable_ = editable;
    // the rows take the state right away
    if (widget_ != nullptr) populatePropertyGrid(grid_->GetGrid(), *widget_, usedCatalog(), editable_, true);
    else if (layer_ != nullptr) populateLayerGrid(grid_->GetGrid(), *layer_, editable_, true);
}

const WidgetCatalog& PropertyPanel::usedCatalog() const
{
    return catalog_ != nullptr ? *catalog_ : WidgetCatalog::forSupplement(6);
}

void PropertyPanel::clear()
{
    if (insideEdit_) {
        pending_ = Show::Empty;
        return;
    }
    commitPendingEdit();
    widget_ = nullptr;
    widgetLayer_ = nullptr;
    layer_ = nullptr;
    header_->clear();
    grid_->GetGrid()->Clear();
}

void PropertyPanel::showWidget(const Widget* widget, const Layer* layer)
{
    if (widget == nullptr) {
        clear();
        return;
    }
    if (insideEdit_) {
        pending_ = Show::Widget;
        pendingWidget_ = widget;
        pendingLayer_ = layer;
        return;
    }
    if (widget_ == widget) {
        // the same widget: the rows stay where they are (scroll, selection)
        if (layer != nullptr) widgetLayer_ = layer;
        refreshValues();
        return;
    }
    commitPendingEdit(); // the value typed for the previous element is applied first
    widget_ = widget;
    widgetLayer_ = layer;
    layer_ = nullptr;
    updateHeader();
    populatePropertyGrid(grid_->GetGrid(), *widget, usedCatalog(), editable_, false);
}

void PropertyPanel::showLayer(const Layer* layer)
{
    if (layer == nullptr) {
        clear();
        return;
    }
    if (insideEdit_) {
        pending_ = Show::Layer;
        pendingLayer_ = layer;
        return;
    }
    if (layer_ == layer && widget_ == nullptr) {
        refreshValues();
        return;
    }
    commitPendingEdit();
    layer_ = layer;
    widget_ = nullptr;
    widgetLayer_ = nullptr;
    updateHeader();
    populateLayerGrid(grid_->GetGrid(), *layer, editable_, false);
}

void PropertyPanel::refreshValues()
{
    if (insideEdit_) return; // the edited row already holds the typed value; the windows follow after the event
    commitPendingEdit();
    updateHeader();
    if (widget_ != nullptr) populatePropertyGrid(grid_->GetGrid(), *widget_, usedCatalog(), editable_, true);
    else if (layer_ != nullptr) populateLayerGrid(grid_->GetGrid(), *layer_, editable_, true);
}

void PropertyPanel::updateHeader()
{
    if (widget_ != nullptr) {
        std::string subtitle = std::string(widget_->type) + "   ID " + std::to_string(widget_->id);
        if (widgetLayer_ != nullptr) subtitle += "   layer " + widgetLayer_->name;
        header_->set(widgetIcon(widget_->type), widgetName(*widget_), wxString::FromUTF8(subtitle));
    } else if (layer_ != nullptr) {
        header_->set(icons::layers(), layerName(*layer_),
                     wxString::Format("A661_LAYER   ID %u   application %u   %lld x %lld", static_cast<unsigned>(layer_->id),
                                      static_cast<unsigned>(layer_->appliId), static_cast<long long>(layer_->width),
                                      static_cast<long long>(layer_->height)));
    }
}

void PropertyPanel::commitTypedValue()
{
    commitPendingEdit();
}

bool PropertyPanel::commitPendingEdit()
{
    wxPropertyGrid* grid = grid_->GetGrid();
    if (insideEdit_ || grid->GetSelection() == nullptr || grid->GetEditorControl() == nullptr || !grid->IsEditorsValueModified()) {
        return true;
    }
    insideEdit_ = true;
    const bool committed = grid->CommitChangesFromEditor();
    insideEdit_ = false;
    applyPending();
    return committed;
}

void PropertyPanel::applyPending()
{
    if (pending_ == Show::None) return;
    const Show show = pending_;
    pending_ = Show::None;
    const Widget* widget = pendingWidget_;
    const Layer* layer = pendingLayer_;
    pendingWidget_ = nullptr;
    pendingLayer_ = nullptr;
    switch (show) {
    case Show::Widget: showWidget(widget, layer); break;
    case Show::Layer: showLayer(layer); break;
    case Show::Empty: clear(); break;
    case Show::None: break;
    }
}

void PropertyPanel::restoreRow(const std::string& name)
{
    wxPropertyGrid* grid = grid_->GetGrid();
    wxPGProperty* prop = grid->GetPropertyByName(wxString::FromUTF8(name));
    if (prop == nullptr) return;
    if (widget_ != nullptr) {
        const catalog::ParamDef* def = name == "Name" ? nullptr : usedCatalog().findParam(widget_->type, name);
        const Prop* current = widget_->find(name);
        const std::string raw = name == "Name" ? widget_->name : current != nullptr ? current->raw : std::string();
        if (def != nullptr && def->type == catalog::WireType::Bool) grid->SetPropertyValue(prop, parseBool(raw).value_or(false));
        else grid->SetPropertyValue(prop, wxString::FromUTF8(raw));
    } else if (layer_ != nullptr) {
        grid->SetPropertyValue(prop, wxString::FromUTF8(layerRowText(*layer_, name)));
    }
    // the row stays marked until the next change shows the values again
    grid->SetPropertyTextColour(prop, theme::error());
    // the open editor shows the value of the row again
    if (prop == grid->GetSelection() && grid->GetEditorControl() != nullptr) grid->RefreshEditor();
}

void PropertyPanel::onPropertyChange(wxPropertyGridEvent& event)
{
    if (!editable_ || inCallback_) return;
    const std::string name = event.GetPropertyName().ToStdString();
    if (name == "Type" || name == "ID") return; // read-only rows
    const std::string text = propertyText(event.GetProperty());
    // from here until the event is over the grid is not rebuilt nor refilled:
    // it is in the middle of handling its own event
    const bool nested = insideEdit_;
    insideEdit_ = true;
    inCallback_ = true;
    std::string error;
    bool applied = true;
    if (widget_ != nullptr) applied = !onChange || onChange(widget_, name, text, error);
    else if (layer_ != nullptr) applied = !onLayerChange || onLayerChange(layer_, name, text, error);
    inCallback_ = false;
    if (!applied) {
        // the row shows the value of the model again and stays marked; the
        // reason goes to the window (status bar, Output pane)
        restoreRow(name);
        if (onRefused) onRefused(error);
    }
    if (!nested) {
        insideEdit_ = false;
        applyPending();
    }
    if (onEditSettled) onEditSettled(); // the windows follow once the event of the grid is over
}

wxPGProperty* makeProperty(const catalog::ParamDef& def, const std::string& raw, const wxString& name)
{
    if (def.enumeratorCount > 0 && def.type != catalog::WireType::Bool) {
        wxPGChoices choices;
        long selected = -1;
        const auto value = static_cast<long>(parseInteger(raw).value_or(enumeratorValue(def, raw).value_or(0)));
        for (std::size_t i = 0; i < def.enumeratorCount; ++i) {
            choices.Add(wxString::FromUTF8(def.enumerators[i].name));
            if (static_cast<long>(def.enumerators[i].value) == value) selected = static_cast<long>(i);
        }
        return new wxEnumProperty(name, name, choices, raw.empty() ? -1 : selected);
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

wxPGProperty* makeEditProperty(const catalog::ParamDef& def, const std::string& raw, const wxString& name)
{
    if (def.type != catalog::WireType::Bool && def.enumeratorCount > 0) {
        // the drop-down list of the standard; a value outside the list stays visible as its text
        wxPGChoices choices;
        for (std::size_t i = 0; i < def.enumeratorCount; ++i) choices.Add(wxString::FromUTF8(def.enumerators[i].name));
        return new wxEditEnumProperty(name, name, choices, wxString::FromUTF8(raw));
    }
    if (def.type == catalog::WireType::Bool) return makeProperty(def, raw, name); // the check box
    switch (def.type) {
    case catalog::WireType::StringArray:
    case catalog::WireType::BoolArray:
    case catalog::WireType::UShortArray:
    case catalog::WireType::LongArray:
    case catalog::WireType::LongLongArray:
    case catalog::WireType::FloatArray:
    case catalog::WireType::Buffer:
    case catalog::WireType::BufferStruct:
    case catalog::WireType::Struct:
        return new wxLongStringProperty(name, name, wxString::FromUTF8(raw)); // several lines, a dialog edits them
    default:
        // text, numbers included: the command layer checks it and explains a refusal,
        // so nothing typed is dropped without a word
        return new wxStringProperty(name, name, wxString::FromUTF8(raw));
    }
}

std::string propertyText(const wxPGProperty* prop)
{
    if (prop == nullptr) return {};
    return propertyText(prop, prop->GetValue());
}

std::string propertyText(const wxPGProperty* prop, const wxVariant& value)
{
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
        if (prop != nullptr && prop->GetChoices().GetCount() > 0) {
            const int index = static_cast<int>(value.GetLong());
            if (index >= 0 && index < static_cast<int>(prop->GetChoices().GetCount())) {
                return prop->GetChoices().GetLabel(index).ToStdString();
            }
        }
        return std::to_string(value.GetLong());
    }
    return value.MakeString().ToStdString();
}

namespace {

/// Puts the text of the Definition File into a row of the editor (the form the row shows).
void setRowText(wxPropertyGrid* grid, wxPGProperty* prop, const catalog::ParamDef* def, const std::string& raw)
{
    if (def != nullptr && def->type == catalog::WireType::Bool) {
        grid->SetPropertyValue(prop, parseBool(raw).value_or(false));
        return;
    }
    grid->SetPropertyValue(prop, wxString::FromUTF8(raw));
}

/// The category a row goes into ("Identification", "Layout", "Appearance", "Parameters", "Other properties"):
/// found among the rows, else added at the end.
wxPGProperty* rowGroup(wxPropertyGrid* grid, const char* title, const char* name)
{
    if (wxPGProperty* existing = grid->GetPropertyByName(name); existing != nullptr) return existing;
    return grid->Append(new wxPropertyCategory(title, name));
}

/// Rows of the properties that are not in the catalogue any more (a script removed them): gone.
void dropVanishedExtraRows(wxPropertyGrid* grid, const Widget& widget, const WidgetCatalog& catalog)
{
    wxPGProperty* extra = grid->GetPropertyByName("extra");
    if (extra == nullptr) return;
    std::vector<wxPGProperty*> gone;
    for (unsigned int i = extra->GetChildCount(); i-- > 0;) {
        wxPGProperty* child = extra->Item(i);
        const std::string name = child->GetName().ToStdString();
        if (widget.find(name) == nullptr && catalog.findParam(widget.type, name) == nullptr) gone.push_back(child);
    }
    for (wxPGProperty* child : gone) grid->DeleteProperty(child);
}

} // namespace

void populatePropertyGrid(wxPropertyGrid* grid, const Widget& widget, const WidgetCatalog& catalog, bool editable, bool update)
{
    grid->Freeze();
    if (!update) grid->Clear();
    if (update) {
        grid->SetPropertyValue("Type", wxString::FromUTF8(widget.type));
        grid->SetPropertyValue("Name", wxString::FromUTF8(widget.name));
    } else {
        wxPGProperty* identification = grid->Append(new wxPropertyCategory("Identification", "identification"));
        wxPGProperty* type = grid->AppendIn(identification, new wxStringProperty("Type", "Type", wxString::FromUTF8(widget.type)));
        type->SetHelpString("Type of the widget (ARINC 661 name)");
        grid->SetPropertyReadOnly(type);
        wxPGProperty* id = grid->AppendIn(identification, new wxIntProperty("ID", "ID", static_cast<long>(widget.id)));
        id->SetHelpString("Widget identifier, unique inside the layer");
        grid->SetPropertyReadOnly(id);
        wxPGProperty* name = grid->AppendIn(identification, new wxStringProperty("Name", "Name", wxString::FromUTF8(widget.name)));
        name->SetHelpString("Name of the widget in the Definition File");
        // The groups in the order of the editor: the rows of the layout (PosX, PosY,
        // SizeX, SizeY) come right after the name, before the look and the other
        // parameters. A group that gets no row of this widget is removed below.
        grid->Append(new wxPropertyCategory("Layout", "layout"));
        grid->Append(new wxPropertyCategory("Appearance", "appearance"));
        grid->Append(new wxPropertyCategory("Parameters", "parameters"));
    }
    for (const catalog::ParamDef* def : catalog.params(widget.type)) {
        const Prop* current = widget.find(def->name);
        if (current == nullptr && !editable) continue; // not set in the file
        const std::string raw = current != nullptr ? current->raw : std::string();
        const wxString name = wxString::FromUTF8(def->name);
        wxPGProperty* prop = update ? grid->GetPropertyByName(name) : nullptr;
        if (prop == nullptr) {
            prop = makeEditProperty(*def, raw, name);
            prop->SetHelpString(helpOf(*def));
            switch (groupOf(*def)) {
            case Group::Layout: grid->AppendIn(rowGroup(grid, "Layout", "layout"), prop); break;
            case Group::Appearance: grid->AppendIn(rowGroup(grid, "Appearance", "appearance"), prop); break;
            default: grid->AppendIn(rowGroup(grid, "Parameters", "parameters"), prop); break;
            }
        } else {
            setRowText(grid, prop, def, raw);
        }
        grid->SetPropertyReadOnly(prop, !editable);
        // a parameter not set in the file is shown in a muted colour until it gets a value
        grid->SetPropertyTextColour(prop, current == nullptr ? theme::muted() : theme::text());
    }
    // properties of the file that are not in the catalogue
    if (update) dropVanishedExtraRows(grid, widget, catalog);
    for (const Prop& p : widget.props) {
        if (p.name == "Name" || p.name == "ID" || catalog.findParam(widget.type, p.name) != nullptr) continue;
        const wxString name = wxString::FromUTF8(p.name);
        wxPGProperty* prop = update ? grid->GetPropertyByName(name) : nullptr;
        if (prop == nullptr) {
            prop = grid->AppendIn(rowGroup(grid, "Other properties", "extra"),
                                  new wxStringProperty(name, name, wxString::FromUTF8(p.raw)));
        } else {
            grid->SetPropertyValue(prop, wxString::FromUTF8(p.raw));
        }
        grid->SetPropertyReadOnly(prop, !editable);
    }
    if (!update) {
        for (const char* group : {"layout", "appearance", "parameters"}) {
            if (wxPGProperty* empty = grid->GetPropertyByName(group); empty != nullptr && empty->GetChildCount() == 0) grid->DeleteProperty(empty);
        }
        grid->ExpandAll(true);
    }
    grid->Thaw();
    // an editor left open on a row now shows the value of that row
    if (update && grid->GetEditorControl() != nullptr) grid->RefreshEditor();
}

void populateLayerGrid(wxPropertyGrid* grid, const Layer& layer, bool editable, bool update)
{
    struct Row {
        const char* name;
        const char* help;
    };
    static constexpr Row kRows[] = {
        {"Name", "Name of the layer in the Definition File"},
        {"ID", "Layer identifier (A661_LAYER_ID), unique for the application"},
        {"AppliID", "Application the layer belongs to (A661_APPLI_ID)"},
        {"Width", "A661_SIZE_X   width of the layer (1/100 mm)"},
        {"Height", "A661_SIZE_Y   height of the layer (1/100 mm)"},
        {"ContextNumber", "A661_CONTEXT_NUMBER   context of the layer at start-up"},
    };
    grid->Freeze();
    if (!update) grid->Clear();
    for (const Row& row : kRows) {
        const wxString name = wxString::FromUTF8(row.name);
        // text rows, numbers included: the command layer checks them (the identifier is fixed)
        wxPGProperty* prop = update ? grid->GetPropertyByName(name) : nullptr;
        if (prop == nullptr) {
            prop = grid->Append(new wxStringProperty(name, name, wxString::FromUTF8(layerRowText(layer, row.name))));
            prop->SetHelpString(row.help);
        } else {
            grid->SetPropertyValue(prop, wxString::FromUTF8(layerRowText(layer, row.name)));
        }
        grid->SetPropertyReadOnly(prop, !editable || std::string_view(row.name) == "ID");
    }
    grid->Thaw();
    if (update && grid->GetEditorControl() != nullptr) grid->RefreshEditor();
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
// OutboxPanel
// ---------------------------------------------------------------------------

OutboxPanel::OutboxPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    bar_ = new wxAuiToolBar(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxAUI_TB_PLAIN_BACKGROUND);
    bar_->SetToolBitmapSize(FromDIP(wxSize(18, 18)));
    bar_->AddTool(ID_OUT_SEND, "Send", icons::send(), "Send the queued messages to the CDS");
    bar_->AddSeparator();
    bar_->AddTool(ID_OUT_REMOVE, "Remove", icons::minus(), "Remove the selected message");
    bar_->AddTool(ID_OUT_CLEAR, "Clear", icons::erase(), "Remove every message");
    bar_->Realize();
    sizer->Add(bar_, 0, wxEXPAND);
    list_ = new wxDataViewListCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxDV_ROW_LINES | wxDV_SINGLE);
    list_->AppendTextColumn("#", wxDATAVIEW_CELL_INERT, FromDIP(40), wxALIGN_RIGHT);
    list_->AppendTextColumn("Layer", wxDATAVIEW_CELL_INERT, FromDIP(110), wxALIGN_LEFT);
    list_->AppendTextColumn("Widget", wxDATAVIEW_CELL_INERT, FromDIP(120), wxALIGN_LEFT);
    list_->AppendTextColumn("Message", wxDATAVIEW_CELL_INERT, FromDIP(220), wxALIGN_LEFT);
    list_->AppendTextColumn("Content", wxDATAVIEW_CELL_INERT, wxCOL_WIDTH_AUTOSIZE, wxALIGN_LEFT);
    sizer->Add(list_, 1, wxEXPAND);
    SetSizer(sizer);
    bar_->Bind(wxEVT_TOOL, [this](wxCommandEvent&) { removeSelected(); }, ID_OUT_REMOVE);
    bar_->Bind(wxEVT_TOOL, [this](wxCommandEvent&) { clear(); }, ID_OUT_CLEAR);
    bar_->Bind(wxEVT_TOOL, [this](wxCommandEvent&) {
        std::vector<PendingMessage> batch;
        for (const PendingMessage& item : messages_) {
            proto::MessageWriter writer(proto::Endian::Big);
            if (encodeMessage(item, writer)) batch.push_back(item);
            else wxLogWarning("Error when creating the ARINC 661 Buffer: %s", item.summary());
        }
        if (batch.empty()) return;
        if (onSend) onSend(std::move(batch));
        clear();
    }, ID_OUT_SEND);
    updateButtons();
}

void OutboxPanel::rebuild()
{
    list_->DeleteAllItems();
    for (std::size_t i = 0; i < messages_.size(); ++i) {
        const PendingMessage& message = messages_[i];
        wxVector<wxVariant> row;
        row.push_back(wxVariant(static_cast<long>(i + 1)));
        row.push_back(wxVariant(message.layer != nullptr ? layerName(*message.layer) : wxString("?")));
        row.push_back(wxVariant(message.widget != nullptr ? widgetName(*message.widget) : wxString("*")));
        row.push_back(wxVariant(wxString::FromUTF8(message.title)));
        row.push_back(wxVariant(wxString::FromUTF8(message.error.empty() ? message.summary() : "ERROR: " + message.error)));
        list_->AppendItem(row, static_cast<wxUIntPtr>(i));
    }
    if (!messages_.empty()) list_->SelectRow(messages_.size() - 1);
}

void OutboxPanel::add(const PendingMessage& message)
{
    messages_.push_back(message);
    rebuild();
    updateButtons();
}

void OutboxPanel::removeSelected()
{
    const int row = list_->GetSelectedRow();
    if (row < 0 || row >= static_cast<int>(messages_.size())) return;
    messages_.erase(messages_.begin() + row);
    rebuild();
    updateButtons();
}

void OutboxPanel::clear()
{
    messages_.clear();
    rebuild();
    updateButtons();
}

void OutboxPanel::setConnected(bool connected)
{
    connected_ = connected;
    updateButtons();
}

void OutboxPanel::updateButtons()
{
    bar_->EnableTool(ID_OUT_SEND, connected_ && !messages_.empty());
    bar_->EnableTool(ID_OUT_REMOVE, !messages_.empty());
    bar_->EnableTool(ID_OUT_CLEAR, !messages_.empty());
    if (onChanged) onChanged();
}

// ---------------------------------------------------------------------------
// ElementPanel
// ---------------------------------------------------------------------------

ElementPanel::ElementPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    header_ = new HeaderLine(this);
    sizer->Add(header_, 0, wxEXPAND);
    empty_ = new wxStaticText(this, wxID_ANY, "Select a layer or a widget in the tree\nto see its run-time messages.");
    empty_->SetForegroundColour(theme::muted());
    sizer->Add(empty_, 1, wxALIGN_CENTRE_HORIZONTAL | wxALIGN_CENTRE_VERTICAL | wxALL, 16);

    contentSizer_ = new wxBoxSizer(wxVERTICAL);
    filter_ = new wxSearchCtrl(this, wxID_ANY, wxEmptyString);
    filter_->SetDescriptiveText("Filter messages");
    filter_->ShowSearchButton(true);
    filter_->ShowCancelButton(true);
    contentSizer_->Add(filter_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    messages_ = new wxListView(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL);
    messages_->AppendColumn("Message", wxLIST_FORMAT_LEFT, 220);
    messages_->AppendColumn("Kind", wxLIST_FORMAT_LEFT, 90);
    messages_->AppendColumn("Parts", wxLIST_FORMAT_LEFT, 60);
    contentSizer_->Add(messages_, 2, wxEXPAND | wxALL, 6);
    contentSizer_->Add(new wxStaticText(this, wxID_ANY, "Content of the selected message"), 0, wxLEFT | wxRIGHT | wxTOP, 6);
    content_ = new wxPropertyGridManager(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxPG_DESCRIPTION | wxPG_SPLITTER_AUTO_CENTER);
    content_->AddPage("Content");
    content_->SetColumnTitle(0, "Property");
    content_->SetColumnTitle(1, "Value");
    contentSizer_->Add(content_, 3, wxEXPAND | wxLEFT | wxRIGHT, 6);
    auto* bottom = new wxBoxSizer(wxHORIZONTAL);
    bottom->AddStretchSpacer();
    add_ = new wxButton(this, wxID_ANY, "Add to outbox");
    add_->SetBitmap(icons::plus());
    bottom->Add(add_, 0, wxALL, 8);
    contentSizer_->Add(bottom, 0, wxEXPAND);
    sizer->Add(contentSizer_, 1, wxEXPAND);
    SetSizer(sizer);
    contentSizer_->Show(false);
    add_->Disable();

    messages_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent&) { onMessageSelected(); });
    // the events of the grid go to the manager (see PropertyPanel)
    content_->Bind(wxEVT_PG_CHANGED, [this](wxPropertyGridEvent& e) { onMessageEdited(e); });
    add_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onAddPressed(); });
    filter_->Bind(wxEVT_TEXT, &ElementPanel::onFilter, this);
    filter_->Bind(wxEVT_SEARCHCTRL_CANCEL_BTN, [this](wxCommandEvent&) { filter_->SetValue(wxEmptyString); });
    Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
        e.Skip();
        if (!contentSizer_->AreAnyItemsShown()) return;
        int used = 0;
        for (int col = 1; col < 3; ++col) used += messages_->GetColumnWidth(col);
        const int rest = messages_->GetClientSize().GetWidth() - used - FromDIP(4);
        if (rest > FromDIP(100)) messages_->SetColumnWidth(0, rest);
    });
}

void ElementPanel::clear()
{
    catalog_ = nullptr;
    layer_ = nullptr;
    widget_ = nullptr;
    ids_.clear();
    rows_.clear();
    current_ = PendingMessage{};
    header_->clear();
    messages_->DeleteAllItems();
    content_->GetGrid()->Clear();
    add_->Disable();
    empty_->Show(true);
    contentSizer_->Show(false);
    Layout();
}

void ElementPanel::setConnected(bool connected)
{
    connected_ = connected;
    add_->Enable(connected && !current_.title.empty());
}

void ElementPanel::showMessages()
{
    empty_->Show(false);
    contentSizer_->Show(true);
    const wxString needle = filter_->GetValue().Upper();
    messages_->DeleteAllItems();
    rows_.clear();
    long row = 0;
    for (std::size_t i = 0; i < ids_.size(); ++i) {
        const PendingMessage message = widget_ != nullptr && catalog_ != nullptr
                                           ? makeParameterMessage(*catalog_, *layer_, *widget_, ids_[i])
                                           : makeLayerRequest(*layer_, ids_[i]);
        if (!needle.empty() && !wxString::FromUTF8(message.title).Upper().Contains(needle)) continue;
        rows_.push_back(i);
        messages_->InsertItem(row, widgetTypeName(message.title));
        messages_->SetItem(row, 1, message.request ? "request" : "message");
        messages_->SetItem(row, 2, wxString::Format("%zu", message.names.size()));
        ++row;
    }
    if (messages_->GetItemCount() > 0) {
        messages_->SetItemState(0, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
    }
    Layout();
}

void ElementPanel::showWidget(const WidgetCatalog* catalog, const Layer* layer, const Widget* widget)
{
    clear();
    catalog_ = catalog;
    layer_ = layer;
    widget_ = widget;
    if (widget == nullptr || layer == nullptr || catalog == nullptr) return;
    header_->set(widgetIcon(widget->type), widgetName(*widget),
                 wxString::FromUTF8(std::string(widget->type) + "   ID " + std::to_string(widget->id) + "   layer " +
                                    layer->name));
    std::vector<const catalog::MessageDef*> list = catalog->messages(widget->type);
    std::sort(list.begin(), list.end(), [](const catalog::MessageDef* a, const catalog::MessageDef* b) { return a->hexId < b->hexId; });
    for (const catalog::MessageDef* message : list) ids_.push_back(message->hexId);
    showMessages();
}

void ElementPanel::showLayer(const WidgetCatalog* catalog, const Layer* layer)
{
    clear();
    catalog_ = catalog;
    layer_ = layer;
    if (layer == nullptr) return;
    header_->set(icons::layers(), layerName(*layer),
                 wxString::Format("A661_LAYER   application %u   layer ID %u", static_cast<unsigned>(layer->appliId),
                                  static_cast<unsigned>(layer->id)));
    for (const std::uint16_t request : {proto::ReqLayerActive, proto::ReqLayerInactive, proto::ReqLayerVisible, proto::ReqFocusOnWidget}) {
        ids_.push_back(request);
    }
    showMessages();
}

void ElementPanel::onFilter(wxCommandEvent& event)
{
    event.Skip();
    if (layer_ != nullptr) showMessages();
}

void ElementPanel::onMessageSelected()
{
    const long selection = messages_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    content_->GetGrid()->Clear();
    if (selection < 0 || layer_ == nullptr || selection >= static_cast<long>(rows_.size())) {
        current_ = PendingMessage{};
        add_->Disable();
        return;
    }
    const std::uint16_t id = ids_[rows_[static_cast<std::size_t>(selection)]];
    current_ = widget_ != nullptr && catalog_ != nullptr ? makeParameterMessage(*catalog_, *layer_, *widget_, id)
                                                          : makeLayerRequest(*layer_, id);
    wxPropertyGrid* grid = content_->GetGrid();
    grid->Freeze();
    if (current_.request) {
        for (std::size_t i = 0; i < current_.names.size(); ++i) {
            auto* prop = grid->Append(new wxIntProperty(wxString::FromUTF8(current_.names[i]),
                                                        wxString::FromUTF8(current_.names[i]),
                                                        static_cast<long>(integerValue(current_.values[i]))));
            prop->SetHelpString("Content of the request");
        }
    } else {
        for (std::size_t i = 0; i < current_.names.size(); ++i) {
            const wxString name = wxString::FromUTF8(current_.names[i]);
            const catalog::ParamDef* param = catalog_->findParam(widget_->type, current_.names[i]);
            wxPGProperty* prop = nullptr;
            if (param != nullptr) {
                prop = makeProperty(*param, toDfText(*param, current_.values[i]), name);
                prop->SetHelpString(helpOf(*param));
            } else if (current_.types[i] == catalog::WireType::String) {
                prop = new wxStringProperty(name, name, wxString::FromUTF8(toString(current_.values[i])));
            } else {
                prop = new wxIntProperty(name, name, static_cast<long>(integerValue(current_.values[i])));
            }
            grid->Append(prop);
        }
    }
    grid->Thaw();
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
    : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, parent->FromDIP(wxSize(760, 560)),
               wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER),
      catalog_(catalog)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto* filters = new wxBoxSizer(wxHORIZONTAL);
    category_ = new wxChoice(this, ID_CHOOSER_CATEGORY);
    category_->Append("Every category");
    for (const catalog::WidgetCategory category : kCategories) category_->Append(categoryName(category));
    category_->SetSelection(0);
    filters->Add(new wxStaticText(this, wxID_ANY, "Category"), 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, 8);
    filters->Add(category_, 0, wxALIGN_CENTER_VERTICAL | wxALL, 8);
    search_ = new wxSearchCtrl(this, wxID_ANY, wxEmptyString);
    search_->SetDescriptiveText("Search a widget type (PANEL, BUTTON, LABEL ...)");
    search_->ShowSearchButton(true);
    search_->ShowCancelButton(true);
    filters->Add(search_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxTOP | wxBOTTOM, 8);
    sizer->Add(filters, 0, wxEXPAND);
    list_ = new wxDataViewListCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxDV_ROW_LINES | wxDV_SINGLE);
    list_->AppendTextColumn("Widget", wxDATAVIEW_CELL_INERT, FromDIP(320), wxALIGN_LEFT);
    list_->AppendTextColumn("Category", wxDATAVIEW_CELL_INERT, FromDIP(130), wxALIGN_LEFT);
    list_->AppendTextColumn("ID", wxDATAVIEW_CELL_INERT, FromDIP(90), wxALIGN_LEFT);
    list_->AppendTextColumn("Parameters", wxDATAVIEW_CELL_INERT, FromDIP(100), wxALIGN_RIGHT);
    sizer->Add(list_, 1, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);
    detail_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    detail_->SetFont(theme::smallFont());
    detail_->SetForegroundColour(theme::muted());
    sizer->Add(detail_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 8);
    auto* buttons = new wxStdDialogButtonSizer();
    // wxID_OK: the standard button sizer only lays out the standard identifiers,
    // and the dialog closes itself when the button is pressed (it stays disabled
    // until a type is selected)
    ok_ = new wxButton(this, wxID_OK, "Create");
    ok_->Disable();
    buttons->AddButton(ok_);
    buttons->AddButton(new wxButton(this, wxID_CANCEL, "Cancel"));
    buttons->Realize();
    sizer->Add(buttons, 0, wxEXPAND | wxALL, 8);
    SetSizer(sizer);
    CentreOnParent();
    fillList();
    category_->Bind(wxEVT_CHOICE, &WidgetChooserDialog::onCategory, this);
    search_->Bind(wxEVT_TEXT, &WidgetChooserDialog::onSearch, this);
    search_->Bind(wxEVT_SEARCHCTRL_CANCEL_BTN, [this](wxCommandEvent&) { search_->SetValue(wxEmptyString); });
    list_->Bind(wxEVT_DATAVIEW_SELECTION_CHANGED, [this](wxDataViewEvent&) { onSelection(); });
    list_->Bind(wxEVT_DATAVIEW_ITEM_ACTIVATED, [this](wxDataViewEvent&) { onActivated(); });
    ok_->SetDefault();
    search_->SetFocus();
    // CXX661_CHOOSER_SHOT=<file.png>: picture of the dialog for the automated checks
    if (const char* shot = std::getenv("CXX661_CHOOSER_SHOT"); shot != nullptr) {
        Bind(wxEVT_SHOW, [this, file = std::string(shot)](wxShowEvent& e) {
            e.Skip();
            auto* timer = new wxTimer(this);
            Bind(wxEVT_TIMER, [this, file](wxTimerEvent&) {
                wxImage picture = renderWindowOffScreen(this);
                if (picture.IsOk()) picture.SaveFile(wxString::FromUTF8(file), wxBITMAP_TYPE_PNG);
                EndModal(wxID_CANCEL);
            });
            timer->StartOnce(800);
        });
    }
}

WidgetChooserDialog::~WidgetChooserDialog() = default;

void WidgetChooserDialog::fillList()
{
    list_->DeleteAllItems();
    rows_.clear();
    const wxString needle = search_->GetValue().Upper();
    const int category = category_->GetSelection();
    for (const catalog::WidgetCategory group : kCategories) {
        if (category > 0 && group != kCategories[static_cast<std::size_t>(category - 1)]) continue;
        for (const std::string& type : catalog_.widgetTypes(group)) {
            const catalog::WidgetDef* def = catalog_.find(type);
            if (def == nullptr) continue;
            if (!needle.empty() && !wxString::FromUTF8(type).Upper().Contains(needle)) continue;
            rows_.push_back(def);
            wxVector<wxVariant> row;
            row.push_back(wxVariant(wxString::FromUTF8(type)));
            row.push_back(wxVariant(categoryName(def->category)));
            row.push_back(wxVariant(hexId(def->hexId)));
            row.push_back(wxVariant(wxString::Format("%u", static_cast<unsigned>(def->paramCount))));
            list_->AppendItem(row, static_cast<wxUIntPtr>(rows_.size() - 1));
        }
    }
    if (!rows_.empty()) list_->SelectRow(0);
    onSelection();
}

void WidgetChooserDialog::onSelection()
{
    const int row = list_->GetSelectedRow();
    if (row < 0 || row >= static_cast<int>(rows_.size())) {
        chosen_.clear();
        detail_->SetLabel(wxEmptyString);
        ok_->Disable();
        return;
    }
    const catalog::WidgetDef& def = *rows_[static_cast<std::size_t>(row)];
    chosen_ = def.arincId;
    detail_->SetLabel(wxString::FromUTF8(std::string(def.arincId) + "   ") + hexId(def.hexId) +
                      wxString::FromUTF8(std::string("   ") + (def.container ? "container, " : "") +
                                         std::to_string(def.paramCount) + " parameters, " + std::to_string(def.messageCount) +
                                         " run-time messages"));
    ok_->Enable();
}

void WidgetChooserDialog::onActivated()
{
    if (chosen_.empty()) return;
    EndModal(wxID_OK);
}

void WidgetChooserDialog::onSearch(wxCommandEvent& event)
{
    event.Skip();
    fillList();
}

void WidgetChooserDialog::onCategory(wxCommandEvent&)
{
    fillList();
}

} // namespace arinc661::wxui
