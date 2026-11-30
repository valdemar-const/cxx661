#include "arinc661/wx/frames.h"

#include <algorithm>

#include <wx/choicdlg.h>
#include <wx/choicdlg.h>
#include <wx/filedlg.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/splitter.h>
#include <wx/stattext.h>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/logging.h"

namespace arinc661::wxui {

namespace {

constexpr int kIdNew = wxID_HIGHEST + 1;
constexpr int kIdSaveAs = wxID_HIGHEST + 2;
constexpr int kIdAddWidget = wxID_HIGHEST + 3;
constexpr int kIdDeleteWidget = wxID_HIGHEST + 4;
constexpr int kIdAddLayer = wxID_HIGHEST + 5;
constexpr int kIdAbout = wxID_ABOUT;

std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::editor);
}

/// Removes the widget `id` from a widget list (any depth).
bool removeWidget(std::vector<Widget>& list, WidgetId id)
{
    for (auto it = list.begin(); it != list.end(); ++it) {
        if (it->id == id) {
            list.erase(it);
            return true;
        }
        if (removeWidget(it->children, id)) return true;
    }
    return false;
}

/// Highest widget identifier used in a layer (ids only need to be unique inside a layer).
WidgetId highestWidgetId(const Layer& layer)
{
    WidgetId maxId = 0;
    for (const auto& w : layer.widgets) {
        w.walk([&](const Widget& x) {
            maxId = std::max(maxId, x.id);
            return true;
        });
    }
    return maxId;
}

} // namespace

EditorFrame::EditorFrame(const EditorConfig& config, const StartupOptions& startup)
    : FrameBase(startup), config_(config)
{
}

EditorFrame::~EditorFrame() = default;

bool EditorFrame::create()
{
    if (!createWindow(wxString::FromUTF8(config_.title))) return false;
    buildMenu();
    buildContent();
    bool opened = false;
    if (!startup().config.empty()) {
        opened = openFile(startup().config);
    }
    if (!opened) {
        for (const auto& recent : config_.recentFiles) {
            if (opened = openFile(recent); opened) break;
        }
    }
    if (!opened) newDefinition();
    return FrameBase::show();
}

void EditorFrame::buildMenu()
{
    auto* file = new wxMenu;
    file->Append(kIdNew, "&New definition\tCtrl-N");
    file->Append(wxID_OPEN, "&Open...\tCtrl-O");
    file->Append(wxID_SAVE, "&Save\tCtrl-S");
    file->Append(kIdSaveAs, "Save &as...\tCtrl-Shift-S");
    file->AppendSeparator();
    file->Append(wxID_EXIT, "E&xit\tCtrl+Q");
    auto* edit = new wxMenu;
    edit->Append(kIdAddLayer, "Add &layer");
    edit->Append(kIdAddWidget, "Add &widget...\tCtrl-Shift-A");
    edit->Append(kIdDeleteWidget, "&Delete widget\tCtrl-Shift-D");
    auto* help = new wxMenu;
    help->Append(kIdAbout, "&About...");
    auto* bar = new wxMenuBar;
    bar->Append(file, "&File");
    bar->Append(edit, "&Edit");
    bar->Append(help, "&Help");
    SetMenuBar(bar);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { newDefinition(); }, kIdNew);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        wxFileDialog dlg(this, "Open Definition File", wxEmptyString, wxEmptyString,
                         "ARINC 661 Definition Files (*.xml)|*.xml|All files|*.*", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (dlg.ShowModal() == wxID_OK) openFile(dlg.GetPath().ToStdString());
    }, wxID_OPEN);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { save(false); }, wxID_SAVE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { save(true); }, kIdSaveAs);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { addLayer(); }, kIdAddLayer);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (selectedLayer_ == nullptr) return;
        Layer* layer = definition_.findLayer(selectedLayer_->id, selectedLayer_->context);
        if (layer != nullptr) addWidget(*layer, tree_->selectedWidgetMutable());
    }, kIdAddWidget);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (selectedLayer_ == nullptr) return;
        Layer* layer = definition_.findLayer(selectedLayer_->id, selectedLayer_->context);
        Widget* widget = tree_->selectedWidgetMutable();
        if (layer != nullptr && widget != nullptr) deleteWidget(*layer, *widget);
    }, kIdDeleteWidget);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { onAbout(e); }, kIdAbout);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(true); }, wxID_EXIT);
    Bind(wxEVT_CLOSE_WINDOW, &EditorFrame::onClose, this);
}

void EditorFrame::buildContent()
{
    CreateStatusBar(2);
    const int statusWidths[] = {-1, -1};
    SetStatusWidths(2, statusWidths);

    auto* main = new wxBoxSizer(wxVERTICAL);
    auto* splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    splitter->SetSashGravity(0.25);
    auto* left = new wxPanel(splitter);
    auto* leftSizer = new wxBoxSizer(wxVERTICAL);
    leftSizer->Add(new wxStaticText(left, wxID_ANY, "Layers and widgets (right-click to add/remove)"), 0, wxLEFT | wxTOP, 4);
    tree_ = new WidgetTreePanel(left);
    leftSizer->Add(tree_, 1, wxEXPAND);
    left->SetSizer(leftSizer);

    auto* right = new wxPanel(splitter);
    auto* rightSizer = new wxBoxSizer(wxVERTICAL);
    auto* rightSplit = new wxSplitterWindow(right, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE | wxSP_3D);
    canvas_ = new LayerCanvas(rightSplit, definition_, nullptr, textRasterizer_, imageLoader_, Color{24, 24, 28, 255});
    render::RenderOptions options;
    options.showGrid = true;
    canvas_->setOptions(options);
    auto* east = new wxPanel(rightSplit);
    auto* eastSizer = new wxBoxSizer(wxVERTICAL);
    eastSizer->Add(new wxStaticText(east, wxID_ANY, "Properties of the selected widget"), 0, wxLEFT | wxTOP, 4);
    properties_ = new PropertyPanel(east);
    properties_->setEditable(true);
    eastSizer->Add(properties_, 2, wxEXPAND);
    eastSizer->Add(new wxStaticText(east, wxID_ANY, "XML preview"), 0, wxLEFT | wxTOP, 4);
    xmlPreview_ = new wxTextCtrl(east, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                 wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP);
    xmlPreview_->SetFont(wxFont(9, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL));
    eastSizer->Add(xmlPreview_, 1, wxEXPAND);
    east->SetSizer(eastSizer);
    rightSplit->SplitVertically(canvas_, east, 640);
    rightSplit->SetMinimumPaneSize(240);
    rightSizer->Add(rightSplit, 1, wxEXPAND);
    log_ = new LogPanel(right);
    log_->attachLogging();
    log_->SetMinSize(wxSize(-1, 130));
    rightSizer->Add(log_, 0, wxEXPAND | wxTOP, 2);
    right->SetSizer(rightSizer);
    splitter->SplitVertically(left, right, 300);
    splitter->SetMinimumPaneSize(200);
    main->Add(splitter, 1, wxEXPAND);
    SetSizer(main);
    setCanvas(canvas_);

    tree_->onSelect = [this](const Layer* layer, const Widget* widget) { onTreeSelection(layer, widget); };
    tree_->onContextMenu = [this](Layer* layer, Widget* widget, wxPoint point) { onContextMenu(layer, widget, point); };
    properties_->onChange = [this](const Widget* widget, const std::string& name, const std::string& raw) {
        onPropertyEdited(widget, name, raw);
    };
}

bool EditorFrame::openFile(const std::filesystem::path& file)
{
    CdsDefinition loaded;
    DefinitionLoader loader;
    const LoadResult result = loader.loadDefinitionFile(file, loaded);
    for (const auto& e : result.errors) logger()->error("{}", e);
    for (const auto& w : result.warnings) logger()->warn("{}", w);
    if (!result.ok || loaded.layers.empty()) return false;
    definition_ = std::move(loaded);
    definition_.palette = CdsDefinition::defaultPalette();
    definition_.reparseAll();
    file_ = file;
    refreshTree();
    markModified(false);
    showLayer(&definition_.layers.front());
    return true;
}

bool EditorFrame::save(bool saveAs)
{
    if (saveAs || file_.empty()) {
        wxFileDialog dlg(this, "Save Definition File", wxString::FromUTF8(file_.parent_path().string()),
                         file_.empty() ? wxString("layer.xml") : wxString::FromUTF8(file_.filename().string()),
                         "ARINC 661 Definition Files (*.xml)|*.xml", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dlg.ShowModal() != wxID_OK) return false;
        file_ = dlg.GetPath().ToStdString();
    }
    DefinitionLoader loader;
    if (!loader.writeDefinitionFile(definition_, file_)) {
        wxMessageBox("Cannot write " + wxString::FromUTF8(file_.string()), "Save failed", wxOK | wxICON_ERROR, this);
        return false;
    }
    logger()->info("saved {}", file_.string());
    markModified(false);
    return true;
}

void EditorFrame::newDefinition()
{
    DefinitionLoader loader;
    definition_ = CdsDefinition{};
    definition_.layers.push_back(loader.makeLayer(1, "Layer1"));
    definition_.fixParents();
    file_.clear();
    refreshTree();
    markModified(false);
    showLayer(&definition_.layers.front());
    logger()->info("new definition");
}

void EditorFrame::markModified(bool modified)
{
    SetStatusText(modified ? "modified" : "saved", 0);
    SetStatusText(wxString::FromUTF8(file_.empty() ? "(untitled)" : file_.string()), 1);
    SetTitle(wxString::FromUTF8((modified ? "* " : "") + config_.title + "  -  " + (file_.empty() ? "(untitled)" : file_.string())));
    DefinitionLoader loader;
    xmlPreview_->ChangeValue(wxString::FromUTF8(loader.definitionToXml(definition_)));
}

void EditorFrame::refreshTree()
{
    tree_->setDefinition(&definition_);
    if (!definition_.layers.empty()) {
        const Layer& first = definition_.layers.front();
        tree_->selectWidget(first, first.widgets.empty() ? nullptr : &first.widgets.front());
    }
}

void EditorFrame::onTreeSelection(const Layer* layer, const Widget* widget)
{
    if (layer != nullptr && selectedLayer_ != layer) showLayer(layer);
    properties_->showWidget(widget);
    canvas_->setHighlight(widget != nullptr ? widget->id : 0);
}

void EditorFrame::onContextMenu(Layer* layer, Widget* widget, wxPoint)
{
    if (layer == nullptr) return;
    wxMenu menu;
    menu.Append(kIdAddWidget, widget != nullptr ? "Add child widget..." : "Add widget to the layer...");
    menu.Append(kIdDeleteWidget, "Delete widget")->Enable(widget != nullptr);
    menu.AppendSeparator();
    menu.Append(kIdAddLayer, "Add layer");
    menu.Bind(wxEVT_MENU, [this, layer, widget](wxCommandEvent&) { addWidget(*layer, widget); }, kIdAddWidget);
    menu.Bind(wxEVT_MENU, [this, layer, widget](wxCommandEvent&) {
        if (widget != nullptr) deleteWidget(*layer, *widget);
    }, kIdDeleteWidget);
    menu.Bind(wxEVT_MENU, [this](wxCommandEvent&) { addLayer(); }, kIdAddLayer);
    PopupMenu(&menu);
}

void EditorFrame::addWidget(Layer& layer, Widget* parent)
{
    const auto& lib = WidgetLibrary::standard();
    wxArrayString types;
    for (const auto& type : lib.concreteTypes()) types.Add(wxString::FromUTF8(type));
    wxSingleChoiceDialog dialog(this, "Widget type", "Add widget", types);
    if (dialog.ShowModal() != wxID_OK) return;
    const std::string type = dialog.GetStringSelection().ToStdString();
    if (parent != nullptr && !lib.isContainer(parent->type)) {
        parent = nullptr; // children need a container; otherwise add to the layer root
    }
    DefinitionLoader loader;
    const WidgetId id = highestWidgetId(layer) + 1;
    Widget widget = loader.makeWidget(type, id, type.substr(5));
    if (parent == nullptr) {
        layer.widgets.push_back(std::move(widget));
    } else {
        Widget* mutableParent = layer.findWidget(parent->id);
        if (mutableParent == nullptr) return;
        mutableParent->children.push_back(std::move(widget));
    }
    layer.fixParents();
    tree_->rebuildLayer(layer);
    tree_->selectWidget(layer, layer.findWidget(id));
    markModified(true);
    logger()->info("added {} #{} to layer {}", type, id, layer.id);
}

void EditorFrame::deleteWidget(Layer& layer, Widget& widget)
{
    if (!removeWidget(layer.widgets, widget.id)) return;
    layer.fixParents();
    properties_->clear();
    tree_->rebuildLayer(layer);
    markModified(true);
    logger()->info("deleted widget {} from layer {}", widget.id, layer.id);
}

void EditorFrame::addLayer()
{
    LayerId maxId = 0;
    for (const auto& l : definition_.layers) maxId = std::max(maxId, l.id);
    DefinitionLoader loader;
    definition_.layers.push_back(loader.makeLayer(maxId + 1, "Layer" + std::to_string(maxId + 1)));
    definition_.fixParents();
    refreshTree();
    showLayer(&definition_.layers.back());
    markModified(true);
}

void EditorFrame::onPropertyEdited(const Widget* widget, const std::string& name, const std::string& rawText)
{
    if (widget == nullptr || selectedLayer_ == nullptr) return;
    Layer* layer = definition_.findLayer(selectedLayer_->id, selectedLayer_->context);
    Widget* mutableWidget = layer != nullptr ? layer->findWidget(widget->id) : nullptr;
    if (mutableWidget == nullptr) return;
    if (name == "name") {
        mutableWidget->name = rawText;
    } else if (!mutableWidget->setFromText(name, rawText, &definition_.palette)) {
        wxLogWarning("'%s' is not a valid value for %s", rawText, name);
        properties_->refreshValues();
        return;
    }
    tree_->rebuildLayer(*selectedLayer_);
    markModified(true);
    canvas_->requestRefresh();
}

void EditorFrame::showLayer(const Layer* layer)
{
    selectedLayer_ = layer;
    std::vector<CanvasLayer> layers;
    if (layer != nullptr) layers.push_back(CanvasLayer{layer, LayerPlacement{}});
    canvas_->setLayers(std::move(layers));
}

void EditorFrame::onClose(wxCloseEvent&)
{
    Destroy();
}

} // namespace arinc661::wxui
