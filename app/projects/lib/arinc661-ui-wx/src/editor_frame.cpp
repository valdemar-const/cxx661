#include "arinc661/wx/frames.h"

#include <algorithm>
#include <fstream>
#include <set>

#include <wx/button.h>
#include <wx/choice.h>
#include <wx/filedlg.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/notebook.h>
#include <wx/sizer.h>
#include <wx/splitter.h>
#include <wx/stdpaths.h>
#include <wx/toolbar.h>
#include <wx/process.h>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/logging.h"

namespace arinc661::wxui {

namespace {

enum {
    ID_NEW = wxID_HIGHEST + 1,
    ID_OPEN,
    ID_SAVE,
    ID_SAVE_AS_XML,
    ID_SAVE_SNAPSHOT,
    ID_EXIT,
    ID_SNAP_GRID,
    ID_CREATE_SERVER,
    ID_OPEN_CLIENT,
    ID_ABOUT,
    ID_GRID,
    ID_ZOOM_IN,
    ID_ZOOM_OUT,
    ID_CREATE_LAYER,
    ID_CREATE_UNDER,
    ID_CREATE_BEFORE,
    ID_CREATE_AFTER,
    ID_DELETE,
    ID_UI,
    ID_FIRST_RECENT,
};

constexpr int kMaxRecent = 5;

std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::editor);
}

/// Default widget name of the reference editor: "A661_PUSH_BUTTON" -> "pushButton".
std::string defaultWidgetName(const std::string& type)
{
    std::string out;
    bool upper = false;
    for (std::size_t i = type.starts_with("A661_") ? 5 : 0; i < type.size(); ++i) {
        if (type[i] == '_') {
            upper = true;
            continue;
        }
        if (upper) {
            out.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(type[i]))));
            upper = false;
        } else {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(type[i]))));
        }
    }
    return out.empty() ? std::string("default") : out;
}

/// Every widget identifier of a layer.
std::set<WidgetId> widgetIds(const Layer& layer)
{
    std::set<WidgetId> ids;
    layer.walkWidgets([&ids](const Widget& w) {
        ids.insert(w.id);
        return true;
    });
    return ids;
}

/// Every widget name of a layer.
std::set<std::string> widgetNames(const Layer& layer)
{
    std::set<std::string> names;
    layer.walkWidgets([&names](const Widget& w) {
        names.insert(w.name);
        return true;
    });
    return names;
}

/// Removes a widget (by identifier) from a list of children; true when found.
bool eraseWidget(std::vector<Widget>& list, WidgetId id, std::vector<Widget>& orphanage)
{
    for (auto it = list.begin(); it != list.end(); ++it) {
        if (it->id == id) {
            orphanage.push_back(std::move(*it));
            list.erase(it);
            return true;
        }
        if (eraseWidget(it->children, id, orphanage)) return true;
    }
    return false;
}

/// Finds the list holding the widget with `id` (nullptr when not found).
std::vector<Widget>* listHolding(std::vector<Widget>& list, WidgetId id)
{
    for (auto& w : list) {
        if (w.id == id) return &list;
    }
    for (auto& w : list) {
        if (auto* found = listHolding(w.children, id); found != nullptr) return found;
    }
    return nullptr;
}

/// The layers of one opened Definition File (a tab), in the order of the definition.
std::vector<Layer*> layersOf(CdsDefinition& def, const std::set<LayerId>& ids)
{
    std::vector<Layer*> out;
    for (auto& layer : def.layers) {
        if (ids.count(layer.id) != 0) out.push_back(&layer);
    }
    return out;
}

/// Name of the Definition File shown as the tab title.
wxString tabTitle(const EditorTab& tab)
{
    wxString title = wxString::FromUTF8(tab.name.empty() ? tab.file.stem().string() : tab.name);
    if (tab.modified) title << "*";
    return title;
}

/// Writes the properties file of the server/client started from the editor.
std::filesystem::path writeRuntimeProperties(const EditorConfig& config, const std::filesystem::path& df,
                                              const char* program)
{
    const std::filesystem::path file = std::filesystem::temp_directory_path() /
                                       (std::string("j661-") + program + "-from-editor.properties");
    std::ofstream out(file, std::ios::trunc);
    out << "supplement=" << config.common.supplement << "\n";
    if (!config.common.graphics.empty()) out << "graphics=" << config.common.graphics.string() << "\n";
    if (!config.common.pictures.empty()) out << "pictures=" << config.common.pictures.string() << "\n";
    if (!config.common.symbols.empty()) out << "symbols=" << config.common.symbols.string() << "\n";
    if (!config.common.ui.empty()) out << "ui=" << config.common.ui.string() << "\n";
    out << "dfs=" << df.string() << "\n";
    return file;
}

/// Starts a program of the toolkit (next to the editor) on a Definition File.
void runProgram(wxWindow* parent, const EditorConfig& config, const std::filesystem::path& df, const char* program,
                const wxString& title)
{
    const std::filesystem::path properties = writeRuntimeProperties(config, df, program);
    const std::filesystem::path exeDir = wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath().ToStdString();
    std::filesystem::path exe = exeDir / (std::string("j661-") + program);
#ifdef _WIN32
    exe.replace_extension(".exe");
#endif
    if (!std::filesystem::exists(exe)) {
        wxMessageBox(wxString::Format("%s not found next to the editor", wxString::FromUTF8(exe.string())), title,
                     wxOK | wxICON_ERROR, parent);
        return;
    }
    const wxString command = wxString::Format("\"%s\" --config=\"%s\"", wxString::FromUTF8(exe.string()),
                                              wxString::FromUTF8(properties.string()));
    if (wxExecute(command, wxEXEC_ASYNC | wxEXEC_MAKE_GROUP_LEADER) == 0) {
        wxMessageBox("Cannot start " + wxString::FromUTF8(exe.string()), title, wxOK | wxICON_ERROR, parent);
    }
}

} // namespace

EditorFrame::EditorFrame(const EditorConfig& config, const StartupOptions& startup)
    : FrameBase(startup), config_(config)
{
}

EditorFrame::~EditorFrame() = default;

bool EditorFrame::create()
{
    if (!createWindow("ARINC 661 Editor", wxSize(800, 700))) return false;
    definition_.catalog = &WidgetCatalog::forSupplement(config_.common.supplement);
    definition_.supplement = config_.common.supplement;
    // the graphics/picture tables of the configuration (the DFs are opened by the user)
    ConfigResult result;
    config::loadDefinition(config_.common, {}, definition_, result);
    for (const auto& warning : result.warnings) logger()->warn("{}", warning);
    buildMenu();
    buildContent();
    buildToolbar();
    Bind(wxEVT_CLOSE_WINDOW, &EditorFrame::onClose, this);
    setStatusBar("Ready");
    // a file given on the command line is opened at start
    if (!startup().openFile.empty()) openFile(startup().openFile);
    show();
    armScreenshot();
    return true;
}

void EditorFrame::buildMenu()
{
    wxMenuBar* bar = new wxMenuBar();
    wxMenu* file = new wxMenu();
    file->Append(ID_NEW, "New DF", "Create New Definition File");
    file->Append(ID_OPEN, "Open DF", "Open Definition File");
    wxMenu* recent = new wxMenu();
    std::size_t index = 0;
    for (const auto& path : config_.recentFiles) {
        recent->Append(ID_FIRST_RECENT + static_cast<int>(index), wxString::FromUTF8(path.string()));
        ++index;
    }
    if (index == 0) recent->Append(ID_FIRST_RECENT, "(empty)")->Enable(false);
    file->AppendSubMenu(recent, "Open recent DFs");
    file->AppendSeparator();
    file->Append(ID_SAVE, "Save");
    file->Append(ID_SAVE_AS_XML, "Save As\tAs XML");
    file->Append(ID_SAVE_SNAPSHOT, "Save Snapshot");
    file->AppendSeparator();
    file->Append(wxID_EXIT, "Exit");
    bar->Append(file, "File");

    wxMenu* editor = new wxMenu();
    editor->AppendCheckItem(ID_SNAP_GRID, "Snap To Grid");
    bar->Append(editor, "Editor");

    wxMenu* runtime = new wxMenu();
    runtime->Append(ID_CREATE_SERVER, "Create Server");
    runtime->AppendSeparator();
    runtime->Append(ID_OPEN_CLIENT, "Open Client");
    bar->Append(runtime, "Runtime");

    wxMenu* help = new wxMenu();
    help->Append(ID_ABOUT, "About");
    bar->Append(help, "Help");
    SetMenuBar(bar);

    Bind(wxEVT_MENU, [this](wxCommandEvent&) { newDefinition(); }, ID_NEW);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        wxFileDialog dialog(this, "Open Definition File", "", "", "Definition File (*.xml)|*.xml|All files (*.*)|*.*",
                            wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (dialog.ShowModal() == wxID_OK) openFile(dialog.GetPath().ToStdString());
    }, ID_OPEN);
    for (std::size_t i = 0; i < config_.recentFiles.size() && i < kMaxRecent; ++i) {
        Bind(wxEVT_MENU, [this, i](wxCommandEvent&) { openFile(config_.recentFiles[i]); },
             ID_FIRST_RECENT + static_cast<int>(i));
    }
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) save(*tab, false);
    }, ID_SAVE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) save(*tab, true);
    }, ID_SAVE_AS_XML);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) saveSnapshot(*tab);
    }, ID_SAVE_SNAPSHOT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(true); }, ID_EXIT);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) { snapToGrid_ = event.IsChecked(); }, ID_SNAP_GRID);
    Bind(wxEVT_MENU, &EditorFrame::onRunServer, this, ID_CREATE_SERVER);
    Bind(wxEVT_MENU, &EditorFrame::onOpenClient, this, ID_OPEN_CLIENT);
    Bind(wxEVT_MENU, &FrameBase::onAbout, this, ID_ABOUT);
}

void EditorFrame::buildToolbar()
{
    // the toolbars share one row above the tabs (the menu bar handles the same commands)
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    wxToolBar* fileBar = new wxToolBar(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTB_FLAT | wxTB_TEXT);
    fileBar->AddTool(ID_NEW, "New", wxNullBitmap, "New Definition File");
    fileBar->AddTool(ID_OPEN, "Open", wxNullBitmap, "Open Definition File");
    fileBar->AddTool(ID_SAVE, "Save", wxNullBitmap, "Save");
    fileBar->Realize();
    row->Add(fileBar, 0, wxALL, 2);
    wxToolBar* editorBar = new wxToolBar(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxTB_FLAT | wxTB_TEXT);
    editorBar->AddCheckTool(ID_GRID, "Grid", wxNullBitmap, wxNullBitmap, "Activate Grid");
    editorBar->AddTool(ID_ZOOM_IN, "Zoom In", wxNullBitmap);
    editorBar->AddTool(ID_ZOOM_OUT, "Zoom Out", wxNullBitmap);
    editorBar->Realize();
    row->Add(editorBar, 0, wxALL, 2);
    GetSizer()->Prepend(row, 0, wxEXPAND);
    Bind(wxEVT_MENU, [this](wxCommandEvent& event) {
        showGrid_ = event.IsChecked();
        for (auto& tab : tabs_) {
            auto options = tab.canvas->options();
            options.showGrid = showGrid_;
            tab.canvas->setOptions(options);
        }
    }, ID_GRID);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) tab->canvas->setZoom(tab->canvas->zoom() * 1.25);
    }, ID_ZOOM_IN);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) tab->canvas->setZoom(tab->canvas->zoom() / 1.25);
    }, ID_ZOOM_OUT);
}

void EditorFrame::buildContent()
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    SetSizer(sizer);
    notebook_ = new wxNotebook(this, wxID_ANY);
    sizer->Add(notebook_, 1, wxEXPAND | wxALL, 4);
    log_ = new LogPanel(this);
    log_->attachLogging();
    log_->SetMinSize(wxSize(-1, 100));
    sizer->Add(log_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, 4);
    status_ = CreateStatusBar();
    notebook_->Bind(wxEVT_NOTEBOOK_PAGE_CHANGED, [this](wxBookCtrlEvent&) {
        // the picture of the program shows the canvas of the current tab
        if (EditorTab* tab = currentTab(); tab != nullptr) {
            setCanvas(tab->canvas);
            tab->canvas->requestRefresh();
        }
    });
}

EditorTab* EditorFrame::currentTab()
{
    const int index = notebook_->GetSelection();
    if (index == wxNOT_FOUND) return nullptr;
    return &tabs_[static_cast<std::size_t>(index)];
}

EditorTab* EditorFrame::addTab(const std::filesystem::path& file, const std::string& name, bool modified)
{
    EditorTab tab;
    tab.notebook = notebook_;
    tab.file = file;
    tab.name = name;
    tab.modified = modified;
    tab.page = new wxPanel(notebook_);
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto* top = new wxBoxSizer(wxHORIZONTAL);
    top->Add(new wxStaticText(tab.page, wxID_ANY, "UI:"), 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxRIGHT, 4);
    tab.uiChoice = new wxChoice(tab.page, ID_UI);
    tab.uiChoice->Append("DEFAULT");
    for (const auto& ui : config_.common.uiNames) tab.uiChoice->Append(wxString::FromUTF8(ui));
    tab.uiChoice->SetSelection(0);
    tab.uiChoice->Bind(wxEVT_CHOICE, [this](wxCommandEvent& event) {
        config_.common.lookAndFeel = event.GetString().ToStdString();
        for (auto& t : tabs_) if (t.uiChoice != nullptr && t.uiChoice->GetSelection() != event.GetSelection()) t.uiChoice->SetSelection(event.GetSelection());
    });
    top->Add(tab.uiChoice, 0, wxALIGN_CENTER_VERTICAL);
    top->AddStretchSpacer();
    sizer->Add(top, 0, wxEXPAND | wxALL, 4);
    tab.splitter = new wxSplitterWindow(tab.page, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    auto* left = new wxSplitterWindow(tab.splitter, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    tab.tree = new WidgetTreePanel(left, name);
    tab.properties = new PropertyPanel(left);
    tab.properties->setCatalog(definition_.catalog);
    tab.properties->setEditable(true);
    left->SplitHorizontally(tab.tree, tab.properties, 300);
    left->SetMinimumPaneSize(100);
    tab.canvas = new LayerCanvas(tab.splitter, definition_, nullptr, textRasterizer_, imageLoader_, Color{245, 245, 245, 255});
    tab.splitter->SplitVertically(left, tab.canvas, 300);
    tab.splitter->SetMinimumPaneSize(150);
    sizer->Add(tab.splitter, 1, wxEXPAND);
    tab.page->SetSizer(sizer);

    const std::size_t index = tabs_.size();
    tab.tree->onSelect = [this, index](const Layer* layer, const Widget* widget) {
        if (index < tabs_.size()) onTreeSelection(tabs_[index], layer, widget);
    };
    tab.tree->onContextMenu = [this, index](Layer* layer, Widget* widget, wxPoint point) {
        if (index < tabs_.size()) onContextMenu(tabs_[index], layer, widget, point);
    };
    tab.tree->onRootContextMenu = [this, index](wxPoint point) {
        if (index < tabs_.size()) onRootContextMenu(tabs_[index], point);
    };
    tab.properties->onChange = [this, index](const Widget* widget, const std::string& n, const std::string& raw) {
        if (index < tabs_.size()) onPropertyEdited(tabs_[index], widget, n, raw);
    };
    tab.canvas->onWidgetClicked = [this, index](const Layer& layer, const Widget* widget) {
        if (index >= tabs_.size()) return;
        EditorTab& t = tabs_[index];
        if (widget != nullptr) t.tree->selectWidget(layer, widget);
        else t.tree->selectLayer(layer);
    };
    tabs_.push_back(std::move(tab));
    notebook_->AddPage(tabs_.back().page, tabTitle(tabs_.back()), true);
    setCanvas(tabs_.back().canvas);
    // the first layer is shown and its properties too
    std::vector<Layer*> layers = layersOf(definition_, tabs_.back().layerIds);
    if (!layers.empty()) {
        tabs_.back().canvas->setLayers({CanvasLayer{layers.front(), 0, 0, 0, 0}});
        tabs_.back().tree->selectLayer(*layers.front());
    }
    return &tabs_.back();
}


bool EditorFrame::openFile(const std::filesystem::path& file)
{
    std::error_code ec;
    const std::filesystem::path canonical = std::filesystem::weakly_canonical(file, ec);
    if (!std::filesystem::exists(canonical)) {
        logger()->error("{} is not a valid File", canonical.string());
        wxMessageBox(wxString::FromUTF8(canonical.string() + " is not a valid File"), "ARINC 661 Editor", wxOK | wxICON_ERROR, this);
        return false;
    }
    setStatusBar("Import ARINC Definition File...");
    DefinitionLoader loader(*definition_.catalog);
    LoadResult result = loader.loadDefinitionFile(canonical, definition_, false);
    definition_.fixParents();
    for (const auto& error : result.errors) logger()->error("{}", error);
    if (!result.ok) {
        setStatusBar("Import failed");
        return false;
    }
    for (const auto& warning : result.warnings) logger()->debug("{}", warning);
    // the layers just loaded belong to the new tab
    std::string dfName;
    for (const auto& layer : definition_.layers) {
        if (layer.file == canonical && !layer.dfName.empty()) dfName = layer.dfName;
    }
    EditorTab* tab = addTab(canonical, dfName.empty() ? canonical.stem().string() : dfName, false);
    for (const auto& layer : definition_.layers) {
        if (layer.file == canonical) tab->layerIds.insert(layer.id);
    }
    refreshTree(*tab);
    const std::vector<Layer*> layers = layersOf(definition_, tab->layerIds);
    if (!layers.empty()) {
        tab->canvas->setLayers({CanvasLayer{layers.front(), 0, 0, 0, 0}});
        tab->tree->selectLayer(*layers.front());
    }
    setStatusBar(wxString::FromUTF8(canonical.string()));
    // recent files
    auto& recent = config_.recentFiles;
    recent.erase(std::remove(recent.begin(), recent.end(), canonical), recent.end());
    recent.insert(recent.begin(), canonical);
    if (recent.size() > kMaxRecent) recent.resize(kMaxRecent);
    return true;
}

void EditorFrame::newDefinition()
{
    // a DF named "Default" (then "Default_1", "Default_2" ...) with one layer "Default"
    std::string name = "Default";
    for (int i = 1;; ++i) {
        bool taken = false;
        for (const auto& tab : tabs_) {
            if (tab.name == name) taken = true;
        }
        if (!taken) break;
        name = "Default_" + std::to_string(i);
    }
    LayerId layerId = 1;
    for (const auto& layer : definition_.layers) layerId = std::max(layerId, layer.id + 1);
    EditorTab* tab = addTab({}, name, true);
    Layer layer = CdsDefinition::makeLayer(*definition_.catalog, layerId, "Default", 1);
    layer.dfName = name;
    definition_.layers.push_back(std::move(layer));
    definition_.fixParents();
    tab->layerIds.insert(layerId);
    refreshTree(*tab);
    tab->tree->selectLayer(*definition_.findLayer(layerId));
    setStatusBar("New Definition File");
}

void EditorFrame::refreshTree(EditorTab& tab)
{
    // only the layers of this Definition File are in the tree
    tab.tree->setLayerFilter([ids = tab.layerIds](const Layer& layer) { return ids.count(layer.id) != 0; });
    tab.tree->setDefinition(&definition_);
    tab.tree->setRootLabel(wxString::FromUTF8(tab.name.empty() ? tab.file.filename().string() : tab.name));
}

void EditorFrame::markModified(EditorTab& tab, bool modified)
{
    if (tab.modified == modified) return;
    tab.modified = modified;
    const int index = notebook_->FindPage(tab.page);
    if (index != wxNOT_FOUND) notebook_->SetPageText(index, tabTitle(tab));
}

bool EditorFrame::save(EditorTab& tab, bool saveAs)
{
    std::filesystem::path target = tab.file;
    if (saveAs || target.empty()) {
        wxFileDialog dialog(this, "Save Definition File", "", tab.name + ".xml",
                            "Definition File (*.xml)|*.xml|All files (*.*)|*.*", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dialog.ShowModal() != wxID_OK) return false;
        target = dialog.GetPath().ToStdString();
    }
    std::vector<Layer*> layers = layersOf(definition_, tab.layerIds);
    std::vector<const Layer*> pointers;
    for (const Layer* layer : layers) pointers.push_back(layer);
    DefinitionLoader loader(*definition_.catalog);
    if (!loader.writeDefinitionFile(pointers, target)) {
        logger()->error("cannot write {}", target.string());
        return false;
    }
    for (Layer* layer : layers) layer->file = target;
    tab.file = target;
    if (tab.name.starts_with("Default")) {
        tab.name = target.stem().string();
        for (Layer* layer : layers) layer->dfName = tab.name;
        refreshTree(tab);
    }
    markModified(tab, false);
    setStatusBar(wxString::FromUTF8(target.string()));
    logger()->info("saved {}", target.string());
    return true;
}

bool EditorFrame::saveSnapshot(EditorTab& tab)
{
    wxFileDialog dialog(this, "Select Snapshot", "", tab.name + ".png", "PNG image (*.png)|*.png|All files (*.*)|*.*",
                        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dialog.ShowModal() != wxID_OK) return false;
    return tab.canvas->savePicture(dialog.GetPath().ToStdString());
}

void EditorFrame::onTreeSelection(EditorTab& tab, const Layer* layer, const Widget* widget)
{
    if (layer == nullptr) {
        tab.properties->clear();
        return;
    }
    Layer* mutableLayer = definition_.findLayer(layer->id);
    if (widget != nullptr) {
        tab.properties->showWidget(widget);
        tab.canvas->setHighlight(widget->id);
    } else {
        tab.properties->showLayer(layer);
        tab.canvas->setHighlight(0);
    }
    if (mutableLayer != nullptr) {
        tab.canvas->setLayers({CanvasLayer{mutableLayer, 0, 0, 0, 0}});
    }
}

void EditorFrame::onContextMenu(EditorTab& tab, Layer* layer, Widget* widget, wxPoint point)
{
    if (layer == nullptr) return;
    wxMenu menu;
    if (widget == nullptr) {
        menu.Append(ID_CREATE_UNDER, "Create Under");
        if (definition_.layers.size() > 1) menu.Append(ID_DELETE, "Delete");
    } else {
        wxMenu* create = new wxMenu();
        create->Append(ID_CREATE_BEFORE, "Before");
        create->Append(ID_CREATE_AFTER, "After");
        if (definition_.catalog->isContainer(widget->type)) create->Append(ID_CREATE_UNDER, "Under");
        menu.AppendSubMenu(create, "Create");
        menu.Append(ID_DELETE, "Delete");
    }
    menu.Bind(wxEVT_MENU, [this, &tab, layer, widget](wxCommandEvent& event) {
        switch (event.GetId()) {
        case ID_CREATE_UNDER:
            if (widget == nullptr) addWidget(tab, *layer, nullptr, nullptr, 0);
            else addWidget(tab, *layer, widget, nullptr, 0);
            break;
        case ID_CREATE_BEFORE:
            addWidget(tab, *layer, widget->parent, widget, 1);
            break;
        case ID_CREATE_AFTER:
            addWidget(tab, *layer, widget->parent, widget, 2);
            break;
        case ID_DELETE:
            if (widget == nullptr) {
                // the layer of the DF is removed
                auto it = std::find_if(definition_.layers.begin(), definition_.layers.end(), [&](const Layer& l) { return l.id == layer->id; });
                if (it != definition_.layers.end()) definition_.layers.erase(it);
                definition_.fixParents();
                tab.layerIds.erase(layer->id);
                refreshTree(tab);
                markModified(tab, true);
            } else {
                addWidget(tab, *layer, widget->parent, widget, 3);
            }
            break;
        default:
            break;
        }
    }, wxID_ANY);
    PopupMenu(&menu, point);
}

void EditorFrame::onRootContextMenu(EditorTab& tab, wxPoint point)
{
    wxMenu menu;
    menu.Append(ID_CREATE_LAYER, "Create Layer");
    menu.Bind(wxEVT_MENU, [this, &tab](wxCommandEvent&) { addLayer(tab); }, ID_CREATE_LAYER);
    PopupMenu(&menu, point);
}

void EditorFrame::addLayer(EditorTab& tab)
{
    LayerId layerId = 1;
    for (const auto& layer : definition_.layers) layerId = std::max(layerId, layer.id + 1);
    std::string name = "Default";
    for (int i = 1;; ++i) {
        bool taken = false;
        for (const auto& layer : definition_.layers) {
            if (layer.file == tab.file && layer.name == name) taken = true;
        }
        if (!taken) break;
        name = "Default_" + std::to_string(i);
    }
    Layer layer = CdsDefinition::makeLayer(*definition_.catalog, layerId, name, 1);
    layer.file = tab.file;
    layer.dfName = tab.name;
    definition_.layers.push_back(std::move(layer));
    definition_.fixParents();
    tab.layerIds.insert(layerId);
    refreshTree(tab);
    markModified(tab, true);
    tab.tree->selectLayer(*definition_.findLayer(layerId));
}

void EditorFrame::addWidget(EditorTab& tab, Layer& layer, const Widget* parent, const Widget* sibling, int where)
{
    if (where == 3) {
        if (Widget* target = layer.findWidget(sibling->id); target != nullptr) deleteWidget(tab, layer, *target);
        return;
    }
    WidgetChooserDialog dialog(this, *definition_.catalog);
    if (dialog.ShowModal() != wxID_OK || dialog.chosen().empty()) return;
    const std::string type = dialog.chosen();
    std::set<WidgetId> ids = widgetIds(layer);
    WidgetId id = 1;
    while (ids.count(id) != 0) ++id;
    std::set<std::string> names = widgetNames(layer);
    std::string name = defaultWidgetName(type);
    for (int i = 1; names.count(name) != 0; ++i) name = defaultWidgetName(type) + "_" + std::to_string(i);
    Widget widget = makeWidget(*definition_.catalog, type, id, name);
    // position: next to the sibling, or at the top-left corner of the parent
    std::int64_t x = 500;
    std::int64_t y = 500;
    if (sibling != nullptr) {
        x = sibling->posX();
        y = sibling->posY() + sibling->sizeY() + 100;
    }
    if (widget.find("PosX") != nullptr) widget.setFromText("PosX", std::to_string(x), *definition_.catalog);
    if (widget.find("PosY") != nullptr) widget.setFromText("PosY", std::to_string(y), *definition_.catalog);
    if (parent == nullptr) {
        auto* target = listHolding(layer.widgets, sibling != nullptr ? sibling->id : 0);
        std::vector<Widget>& list = target != nullptr ? *target : layer.widgets;
        auto it = sibling != nullptr ? std::find_if(list.begin(), list.end(), [&](const Widget& w) { return w.id == sibling->id; })
                                     : list.end();
        if (where == 2 && it != list.end()) ++it;
        list.insert(it, std::move(widget));
    } else {
        // the container is looked up again in the layer: the model hands out const pointers
        Widget* container = layer.findWidget(parent->id);
        if (container == nullptr) {
            layer.widgets.push_back(std::move(widget));
        } else {
            auto it = sibling != nullptr ? std::find_if(container->children.begin(), container->children.end(),
                                                        [&](const Widget& w) { return w.id == sibling->id; })
                                         : container->children.end();
            if (where == 2 && it != container->children.end()) ++it;
            container->children.insert(it, std::move(widget));
        }
    }
    layer.fixParents();
    refreshTree(tab);
    markModified(tab, true);
    tab.tree->selectWidget(layer, layer.findWidget(id));
    tab.canvas->requestRefresh();
}

void EditorFrame::deleteWidget(EditorTab& tab, Layer& layer, Widget& widget)
{
    std::vector<Widget> removed;
    if (eraseWidget(layer.widgets, widget.id, removed)) {
        layer.fixParents();
        refreshTree(tab);
        markModified(tab, true);
        tab.properties->clear();
        tab.canvas->setHighlight(0);
        tab.canvas->requestRefresh();
    }
}

void EditorFrame::onPropertyEdited(EditorTab& tab, const Widget* widget, const std::string& name, const std::string& raw)
{
    Layer* layer = nullptr;
    for (auto& candidate : definition_.layers) {
        if (candidate.findWidget(widget->id) == widget) layer = &candidate;
    }
    if (layer == nullptr) return;
    Widget* target = layer->findWidget(widget->id);
    if (target == nullptr) return;
    if (name == "Name") {
        target->name = raw;
    } else {
        std::string error;
        if (!target->setFromText(name, raw, *definition_.catalog, &definition_.graphics, &error) && !error.empty()) {
            logger()->warn("{}: {}", target->name, error);
        }
    }
    markModified(tab, true);
    refreshTree(tab);
    tab.tree->selectWidget(*layer, target);
    tab.canvas->requestRefresh();
}

void EditorFrame::setStatusBar(const wxString& text)
{
    if (status_ != nullptr) status_->SetStatusText(text);
}

void EditorFrame::onRunServer(wxCommandEvent&)
{
    EditorTab* tab = currentTab();
    if (tab == nullptr || tab->file.empty()) {
        wxMessageBox("Save the Definition File first", "Set Definition File for Server", wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (tab->modified && !save(*tab, false)) return;
    setStatusBar("Import ARINC Definition File...");
    runProgram(this, config_, tab->file, "server", "Set Definition File for Server");
}

void EditorFrame::onOpenClient(wxCommandEvent&)
{
    EditorTab* tab = currentTab();
    if (tab == nullptr || tab->file.empty()) {
        wxMessageBox("Save the Definition File first", "ARINC 661 Client", wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (tab->modified && !save(*tab, false)) return;
    runProgram(this, config_, tab->file, "client", "ARINC 661 Client");
}

void EditorFrame::onClose(wxCloseEvent& event)
{
    for (auto& tab : tabs_) {
        if (tab.modified) {
            const int answer = wxMessageBox(wxString::Format("Save %s?", tabTitle(tab)), "Save Dialog",
                                            wxYES_NO | wxCANCEL | wxICON_QUESTION, this);
            if (answer == wxCANCEL) {
                event.Veto();
                return;
            }
            if (answer == wxYES) save(tab, tab.file.empty());
        }
    }
    Destroy();
}

} // namespace arinc661::wxui
