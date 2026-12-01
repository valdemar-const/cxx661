#include "arinc661/wx/frames.h"

#include <algorithm>
#include <fstream>

#include <wx/button.h>
#include <wx/config.h>
#include <wx/filedlg.h>
#include <wx/listbox.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/process.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/logging.h"
#include "arinc661/wx/icons.h"
#include "arinc661/wx/theme.h"

namespace arinc661::wxui {

namespace {

// The document commands (ID_SAVE .. ID_CLOSE_TAB) are one range: they all need an opened document.
enum {
    ID_NEW = wxID_HIGHEST + 1,
    ID_OPEN,
    ID_SAVE,
    ID_SAVE_AS,
    ID_SAVE_SNAPSHOT,
    ID_CLOSE_TAB,
    ID_UNDO,
    ID_REDO,
    ID_DELETE,
    ID_FIND,
    ID_GRID,
    ID_SNAP_GRID,
    ID_ZOOM_IN,
    ID_ZOOM_OUT,
    ID_ZOOM_FIT,
    ID_ZOOM_CHOICE,
    ID_CREATE_SERVER,
    ID_OPEN_CLIENT,
    ID_SPECIFICATION,
    ID_ABOUT,
    ID_CREATE_LAYER,
    ID_CREATE_UNDER,
    ID_CREATE_BEFORE,
    ID_CREATE_AFTER,
    ID_NOTEBOOK,
    ID_WELCOME_RECENT,
    ID_FIRST_RECENT,
};

constexpr int kMaxRecent = 8;
constexpr std::size_t kMaxUndo = 50;
constexpr int kGridFine = 100; // arrow keys nudge by 1 mm without snap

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
    if (tab.modified) title << " *";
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
        wxMessageBox(wxString::FromUTF8(exe.string()) + " not found next to the editor", title, wxOK | wxICON_ERROR, parent);
        return;
    }
    const wxString command = wxString::Format("\"%s\" --config=\"%s\"", wxString::FromUTF8(exe.string()),
                                              wxString::FromUTF8(properties.string()));
    if (wxExecute(command, wxEXEC_ASYNC | wxEXEC_MAKE_GROUP_LEADER) == 0) {
        wxMessageBox("Cannot start " + wxString::FromUTF8(exe.string()), title, wxOK | wxICON_ERROR, parent);
    }
}

/// Directory of the program (build tree: <build>/bin, sources two levels up).
std::filesystem::path programDirectory()
{
    return wxFileName(wxStandardPaths::Get().GetExecutablePath()).GetPath().ToStdString();
}

/// Asks whether to save a modified document: wxYES, wxNO or wxCANCEL.
int askSave(wxWindow* parent, const EditorTab& tab)
{
    wxMessageDialog dialog(parent, "Save the changes to '" + tabTitle(tab) + "' before closing?", "Close Definition File",
                           wxYES_NO | wxCANCEL | wxICON_QUESTION | wxCENTER);
    return dialog.ShowModal();
}

} // namespace

EditorFrame::EditorFrame(const EditorConfig& config, const StartupOptions& startup)
    : AuiFrame(startup), config_(config)
{
}

EditorFrame::~EditorFrame() = default;

bool EditorFrame::create()
{
    if (!createWindow("ARINC 661 Editor", wxSize(FromDIP(1280), FromDIP(820)))) return false;
    definition_.catalog = &WidgetCatalog::forSupplement(config_.common.supplement);
    definition_.supplement = config_.common.supplement;
    // the graphics/picture tables of the configuration (the DFs are opened by the user)
    ConfigResult result;
    config::loadDefinition(config_.common, {}, definition_, result);
    for (const auto& warning : result.warnings) logger()->warn("{}", warning);
    createStatusBar({"Ready", "10000, 10000", "Fit", "12 layers"});
    buildMenus();
    buildPanes();
    buildToolBar();
    loadRecent();
    Bind(wxEVT_CLOSE_WINDOW, &EditorFrame::onClose, this);
    // a file given on the command line is opened at start
    if (!startup().openFile.empty()) openFile(startup().openFile);
    showWelcome(tabs_.empty());
    updateWindowTitle();
    updateZoomChoice();
    show();
    armScreenshot();
    // J661_CHOOSER_SHOT: open the widget chooser once (picture of the dialog, then exit)
    if (std::getenv("J661_CHOOSER_SHOT") != nullptr) {
        CallAfter([this] {
            WidgetChooserDialog chooser(this, *definition_.catalog);
            chooser.ShowModal();
            Close(true);
        });
    }
    // J661_SMOKE=edit: exercise the editing paths without a user (screenshots of the result)
    if (const char* smoke = std::getenv("J661_SMOKE"); smoke != nullptr && std::string_view(smoke) == "edit") {
        CallAfter([this] { smokeEdit(); });
    }
    // J661_SMOKE=layout: the saved layout must bring the pane of the documents back
    if (const char* smoke = std::getenv("J661_SMOKE"); smoke != nullptr && std::string_view(smoke) == "layout") {
        CallAfter([this] { smokeLayout(); });
    }
    return true;
}

void EditorFrame::smokeLayout()
{
    const wxString saved = manager().SavePerspective();
    applyPerspective(saved);
    manager().Update();
    const bool roundTrip = notebook_->IsShown();
    // a layout written before the centre pane had a name holds no entry for it
    wxString stale = saved;
    const int start = stale.Find("|name=documents;");
    if (start != wxNOT_FOUND) {
        const int end = stale.find('|', static_cast<std::size_t>(start) + 1);
        stale.erase(static_cast<std::size_t>(start), static_cast<std::size_t>(end) - static_cast<std::size_t>(start));
    }
    applyPerspective(stale);
    manager().Update();
    const bool withoutEntry = notebook_->IsShown();
    // "Reset layout" puts the default arrangement back at once
    resetPerspective();
    const bool reset = notebook_->IsShown() && manager().GetPane("widgets").IsOk() && manager().GetPane("widgets").IsShown() &&
                       manager().GetPane("widgets").icon.IsOk();
    logger()->info("smoke: layout restored: documents shown after a round trip={}, without an entry={}, after a reset={}",
                   roundTrip, withoutEntry, reset);
    if (!roundTrip || !withoutEntry || !reset) logger()->error("smoke: the layout restore hides a pane");
    setStatusText(roundTrip && withoutEntry && reset ? "smoke: layout ok" : "smoke: LAYOUT BROKEN");
}

void EditorFrame::smokeEdit()
{
    newDefinition();
    EditorTab* tab = currentTab();
    if (tab == nullptr || tab->layerIds.empty()) return;
    Layer* layer = definition_.findLayer(*tab->layerIds.begin());
    if (layer == nullptr) return;
    // the new layer holds one panel (ID 1); the widgets created here get IDs 2, 3, 4, 5
    createWidget(*tab, *layer, nullptr, nullptr, 0, "A661_PUSH_BUTTON");
    Widget* button = layer->findWidget(2);
    if (button == nullptr) return;
    tree_->selectWidget(*layer, button);
    onPropertyEdited(*tab, button, "LabelString", "SMOKE");
    onPropertyEdited(*tab, button, "PosX", "2500");
    onDragStarted(*tab, *layer, *button);
    onDragged(*tab, *layer, *button, 2000, 3000);
    undo(*tab);
    redo(*tab);
    button = layer->findWidget(2);
    createWidget(*tab, *layer, nullptr, button, 2, "A661_LABEL");
    createWidget(*tab, *layer, nullptr, nullptr, 0, "A661_PANEL");
    if (Widget* panel = layer->findWidget(4); panel != nullptr) {
        createWidget(*tab, *layer, panel, nullptr, 0, "A661_CHECK_BUTTON");
    }
    if (Widget* label = layer->findWidget(3); label != nullptr) {
        tree_->selectWidget(*layer, label);
        deleteSelection();
    }
    button = layer->findWidget(2);
    tree_->selectWidget(*layer, button);
    tab->canvas->nudgeHighlighted(100, 0);
    undo(*tab);
    button = layer->findWidget(2);
    logger()->info("smoke: undo={} redo={} PosX={} PosY={} label={}", tab->undo.size(), tab->redo.size(),
                   button->posX(), button->posY(), widgetName(*button));
    setStatusText("smoke: edits applied");
}

// ---------------------------------------------------------------------------
// menus and tool bar
// ---------------------------------------------------------------------------

void EditorFrame::buildMenus()
{
    wxMenu* file = addMenu("&File");
    addMenuItem(file, ID_NEW, "&New Definition File\tCtrl+N", "Create a new Definition File", icons::fileNew());
    addMenuItem(file, ID_OPEN, "&Open...\tCtrl+O", "Open a Definition File", icons::fileOpen());
    recentMenu_ = new wxMenu();
    file->AppendSubMenu(recentMenu_, "Open &recent");
    file->AppendSeparator();
    addMenuItem(file, ID_CLOSE_TAB, "&Close\tCtrl+W", "Close the current Definition File", icons::close());
    addMenuItem(file, ID_SAVE, "&Save\tCtrl+S", "Save the current Definition File", icons::fileSave());
    addMenuItem(file, ID_SAVE_AS, "Save &as...\tCtrl+Shift+S", "Save the current Definition File under a new name",
                icons::fileSaveAs());
    addMenuItem(file, ID_SAVE_SNAPSHOT, "Save &snapshot...", "Save the picture of the layer as a PNG image", icons::snapshot());
    file->AppendSeparator();
    addMenuItem(file, wxID_EXIT, "E&xit\tCtrl+Q", "Close the editor", icons::close());

    wxMenu* edit = addMenu("&Edit");
    addMenuItem(edit, ID_UNDO, "&Undo\tCtrl+Z", "Undo the last change", icons::undo());
    addMenuItem(edit, ID_REDO, "&Redo\tCtrl+Y", "Redo the last undone change", icons::redo());
    edit->AppendSeparator();
    addMenuItem(edit, ID_DELETE, "&Delete\tDel", "Delete the selected widget", icons::trash());
    edit->AppendSeparator();
    addMenuItem(edit, ID_FIND, "&Find widget...\tCtrl+F", "Filter the widget tree", icons::search());

    viewMenu(); // the panes are listed in it (buildPanes); the view options end it

    wxMenu* runtime = addMenu("&Runtime");
    addMenuItem(runtime, ID_CREATE_SERVER, "&Start server on this DF\tF5", "Start the CDS server on the current Definition File",
                icons::server());
    addMenuItem(runtime, ID_OPEN_CLIENT, "&Open client on this DF\tF6", "Open the UA test tool on the current Definition File",
                icons::client());

    wxMenu* help = addMenu("&Help");
    addMenuItem(help, ID_SPECIFICATION, "ARINC 661 &specification", "Open the ARINC 661 Part 1 specification (PDF)", icons::document());
    help->AppendSeparator();
    addMenuItem(help, ID_ABOUT, "&About ARINC 661 Editor", "About the program", icons::info());

    const auto openDialog = [this](wxCommandEvent&) {
        wxFileDialog dialog(this, "Open Definition File", "", "", "Definition File (*.xml)|*.xml|All files (*.*)|*.*",
                            wxFD_OPEN | wxFD_FILE_MUST_EXIST);
        if (dialog.ShowModal() == wxID_OK) openFile(dialog.GetPath().ToStdString());
    };
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { newDefinition(); }, ID_NEW);
    Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { newDefinition(); }, ID_NEW);
    Bind(wxEVT_MENU, openDialog, ID_OPEN);
    Bind(wxEVT_BUTTON, openDialog, ID_OPEN);
    for (int i = 0; i < kMaxRecent; ++i) {
        Bind(wxEVT_MENU, [this, i](wxCommandEvent&) {
            if (static_cast<std::size_t>(i) < recentFiles_.size()) openFile(recentFiles_[static_cast<std::size_t>(i)]);
        }, ID_FIRST_RECENT + i);
    }
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) closeTab(*tab, true);
    }, ID_CLOSE_TAB);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) save(*tab, false);
    }, ID_SAVE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) save(*tab, true);
    }, ID_SAVE_AS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) saveSnapshot(*tab);
    }, ID_SAVE_SNAPSHOT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(true); }, wxID_EXIT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) undo(*tab);
    }, ID_UNDO);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) redo(*tab);
    }, ID_REDO);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { deleteSelection(); }, ID_DELETE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { tree_->focusFilter(); }, ID_FIND);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { setZoom(2.0); }, ID_ZOOM_IN);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { setZoom(0.5); }, ID_ZOOM_OUT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { setZoom(1.0); }, ID_ZOOM_FIT);
    Bind(wxEVT_MENU, &EditorFrame::onRunServer, this, ID_CREATE_SERVER);
    Bind(wxEVT_MENU, &EditorFrame::onOpenClient, this, ID_OPEN_CLIENT);
    Bind(wxEVT_MENU, &EditorFrame::onSpecification, this, ID_SPECIFICATION);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showAbout(this, "ARINC 661 Editor"); }, ID_ABOUT);

    const auto needsDocument = [this](wxUpdateUIEvent& e) { e.Enable(currentTab() != nullptr); };
    Bind(wxEVT_UPDATE_UI, needsDocument, ID_SAVE, ID_CLOSE_TAB);
    Bind(wxEVT_UPDATE_UI, needsDocument, ID_DELETE);
    Bind(wxEVT_UPDATE_UI, needsDocument, ID_CREATE_SERVER);
    Bind(wxEVT_UPDATE_UI, needsDocument, ID_OPEN_CLIENT);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) {
        const EditorTab* tab = currentTab();
        e.Enable(tab != nullptr && !tab->undo.empty());
    }, ID_UNDO);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) {
        const EditorTab* tab = currentTab();
        e.Enable(tab != nullptr && !tab->redo.empty());
    }, ID_REDO);

    // arrows nudge the selected widget, Escape clears the selection (the canvas has the focus)
    Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& e) {
        EditorTab* tab = currentTab();
        if (tab == nullptr) {
            e.Skip();
            return;
        }
        const std::int64_t step = snapToGrid_ ? config_.gridCoarse : kGridFine;
        switch (e.GetKeyCode()) {
        case WXK_LEFT: tab->canvas->nudgeHighlighted(-step, 0); return;
        case WXK_RIGHT: tab->canvas->nudgeHighlighted(step, 0); return;
        case WXK_UP: tab->canvas->nudgeHighlighted(0, -step); return;
        case WXK_DOWN: tab->canvas->nudgeHighlighted(0, step); return;
        case WXK_ESCAPE:
            tree_->clearSelection();
            tab->canvas->setHighlight(0);
            properties_->clear();
            return;
        case WXK_DELETE:
        case WXK_NUMPAD_DELETE: deleteSelection(); return;
        default: e.Skip();
        }
    });
}

void EditorFrame::finishMenus()
{
    // the view options end the View menu (after the panes)
    wxMenu* view = viewMenu();
    view->AppendSeparator();
    auto* grid = view->AppendCheckItem(ID_GRID, "Show &grid\tCtrl+G", "Draw the grid of the layer on the canvas");
    grid->SetBitmap(icons::grid());
    auto* snap = view->AppendCheckItem(ID_SNAP_GRID, "Snap to &grid", "Dragged widgets snap to the grid");
    snap->SetBitmap(icons::snap());
    view->AppendSeparator();
    addMenuItem(view, ID_ZOOM_IN, "Zoom &in\tCtrl++", "Zoom the canvas in", icons::zoomIn());
    addMenuItem(view, ID_ZOOM_OUT, "Zoom &out\tCtrl+-", "Zoom the canvas out", icons::zoomOut());
    addMenuItem(view, ID_ZOOM_FIT, "&Fit to window\tCtrl+0", "Show the whole layer", icons::zoomFit());
    finishPanes();
    Bind(wxEVT_MENU, [this, grid](wxCommandEvent&) { setGrid(grid->IsChecked()); }, ID_GRID);
    Bind(wxEVT_MENU, [this, snap](wxCommandEvent&) { setSnap(snap->IsChecked()); }, ID_SNAP_GRID);
}

void EditorFrame::buildToolBar()
{
    toolBar_ = createToolBar();
    toolBar_->AddTool(ID_NEW, "New", icons::fileNew(), "New Definition File (Ctrl+N)");
    toolBar_->AddTool(ID_OPEN, "Open", icons::fileOpen(), "Open a Definition File (Ctrl+O)");
    toolBar_->AddTool(ID_SAVE, "Save", icons::fileSave(), "Save (Ctrl+S)");
    toolBar_->AddTool(ID_SAVE_AS, "Save as", icons::fileSaveAs(), "Save under a new name (Ctrl+Shift+S)");
    toolBar_->AddSeparator();
    toolBar_->AddTool(ID_UNDO, "Undo", icons::undo(), "Undo (Ctrl+Z)");
    toolBar_->AddTool(ID_REDO, "Redo", icons::redo(), "Redo (Ctrl+Y)");
    toolBar_->AddSeparator();
    toolBar_->AddTool(ID_GRID, "Grid", icons::grid(), "Show the grid (Ctrl+G)", wxITEM_CHECK);
    toolBar_->AddTool(ID_SNAP_GRID, "Snap", icons::snap(), "Snap dragged widgets to the grid", wxITEM_CHECK);
    toolBar_->AddSeparator();
    toolBar_->AddTool(ID_ZOOM_OUT, "Zoom out", icons::zoomOut(), "Zoom out (Ctrl+-)");
    zoomChoice_ = new wxComboBox(toolBar_, ID_ZOOM_CHOICE, "Fit", wxDefaultPosition, FromDIP(wxSize(90, -1)), 0, nullptr,
                                 wxCB_DROPDOWN | wxTE_PROCESS_ENTER);
    for (const char* text : {"Fit", "25%", "50%", "75%", "100%", "150%", "200%", "400%"}) zoomChoice_->Append(text);
    zoomChoice_->SetToolTip("Zoom of the canvas (Ctrl + mouse wheel zooms around the pointer)");
    toolBar_->AddControl(zoomChoice_, "Zoom");
    toolBar_->AddTool(ID_ZOOM_IN, "Zoom in", icons::zoomIn(), "Zoom in (Ctrl++)");
    toolBar_->AddTool(ID_ZOOM_FIT, "Fit", icons::zoomFit(), "Fit the layer to the window (Ctrl+0)");
    toolBar_->AddSeparator();
    toolBar_->AddTool(ID_SAVE_SNAPSHOT, "Snapshot", icons::snapshot(), "Save the picture of the layer as PNG");
    toolBar_->AddSeparator();
    toolBar_->AddTool(ID_CREATE_SERVER, "Server", icons::server(), "Start the CDS server on this DF (F5)");
    toolBar_->AddTool(ID_OPEN_CLIENT, "Client", icons::client(), "Open the UA test tool on this DF (F6)");
    toolBar_->Realize();
    dockToolBar(toolBar_, "toolbar");
    // the view tools act here; the other tools share the commands of the menus
    toolBar_->Bind(wxEVT_TOOL, [this](wxCommandEvent& e) {
        switch (e.GetId()) {
        case ID_GRID: setGrid(toolBar_->GetToolToggled(ID_GRID)); return;
        case ID_SNAP_GRID: setSnap(toolBar_->GetToolToggled(ID_SNAP_GRID)); return;
        case ID_ZOOM_IN: setZoom(2.0); return;
        case ID_ZOOM_OUT: setZoom(0.5); return;
        case ID_ZOOM_FIT: setZoom(1.0); return;
        default: break;
        }
        wxCommandEvent menu(wxEVT_MENU, e.GetId());
        menu.SetEventObject(e.GetEventObject());
        HandleWindowEvent(menu);
    });
    zoomChoice_->Bind(wxEVT_COMBOBOX, &EditorFrame::onZoomChoice, this);
    zoomChoice_->Bind(wxEVT_TEXT_ENTER, &EditorFrame::onZoomChoice, this);
    updateUndoTools();
}

void EditorFrame::buildPanes()
{
    tree_ = new WidgetTreePanel(this, "Layers");
    addPane(tree_, wxAuiPaneInfo().Left().Layer(0).Row(0).MinSize(260, 320).BestSize(320, 640), "widgets", "Widgets",
            icons::widgets());
    tree_->onSelect = [this](const Layer* layer, const Widget* widget) { onTreeSelection(layer, widget); };
    tree_->onContextMenu = [this](Layer* layer, Widget* widget, const wxPoint& point) {
        if (EditorTab* tab = currentTab(); tab != nullptr) onContextMenu(*tab, layer, widget, point);
    };
    tree_->onRootContextMenu = [this](const wxPoint& point) { onRootContextMenu(point); };
    tree_->onLayerActivated = [this](const Layer& layer) {
        if (EditorTab* tab = currentTab(); tab != nullptr) showLayer(*tab, layer);
    };

    properties_ = new PropertyPanel(this);
    properties_->setCatalog(definition_.catalog);
    properties_->setEditable(true);
    properties_->onChange = [this](const Widget* widget, const std::string& name, const std::string& raw) {
        if (EditorTab* tab = currentTab(); tab != nullptr) onPropertyEdited(*tab, widget, name, raw);
    };
    addPane(properties_, wxAuiPaneInfo().Right().Layer(0).Row(0).MinSize(300, 320).BestSize(360, 640), "properties",
            "Properties", icons::properties());

    // the documents: a tab per Definition File, with close buttons and movable tabs
    notebook_ = new wxAuiNotebook(this, ID_NOTEBOOK, wxDefaultPosition, wxDefaultSize, notebookStyle());
    addCentrePane(notebook_, "documents");
    notebook_->Bind(wxEVT_AUINOTEBOOK_PAGE_CHANGED, [this](wxAuiNotebookEvent& e) {
        e.Skip();
        if (EditorTab* tab = tabForPage(notebook_->GetCurrentPage()); tab != nullptr) activateTab(tab);
    });
    // the close button of a tab: the document is saved on request, the notebook then deletes the page
    notebook_->Bind(wxEVT_AUINOTEBOOK_PAGE_CLOSE, [this](wxAuiNotebookEvent& e) {
        EditorTab* tab = tabForPage(notebook_->GetPage(static_cast<std::size_t>(e.GetSelection())));
        if (tab == nullptr) {
            e.Veto(); // the welcome page
            return;
        }
        if (tab->modified && askSave(this, *tab) == wxID_CANCEL) {
            e.Veto();
            return;
        }
        if (tab->modified && !save(*tab, tab->file.empty())) {
            e.Veto();
            return;
        }
        detachTab(*tab);
    });
    notebook_->Bind(wxEVT_AUINOTEBOOK_PAGE_CLOSED, [this](wxAuiNotebookEvent& e) {
        const std::size_t index = static_cast<std::size_t>(e.GetSelection());
        // the documents follow the welcome page in the notebook (absent while a document is shown)
        if (index < tabs_.size()) afterTabClosed(tabs_[index].get());
    });

    // the welcome page: no Definition File opened yet
    welcome_ = new wxPanel(notebook_);
    auto* column = new wxBoxSizer(wxVERTICAL);
    auto* title = new wxStaticText(welcome_, wxID_ANY, "ARINC 661 Editor");
    wxFont font = title->GetFont();
    font.MakeLarger();
    font.MakeBold();
    title->SetFont(font);
    column->Add(title, 0, wxALIGN_CENTRE_HORIZONTAL | wxTOP, FromDIP(60));
    auto* intro = new wxStaticText(welcome_, wxID_ANY, "Edit the layers and widgets of ARINC 661 XML Definition Files.");
    intro->SetForegroundColour(theme::muted());
    column->Add(intro, 0, wxALIGN_CENTRE_HORIZONTAL | wxALL, FromDIP(12));
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    auto* create = new wxButton(welcome_, ID_NEW, "&New Definition File");
    create->SetBitmap(icons::fileNew());
    auto* open = new wxButton(welcome_, ID_OPEN, "&Open...");
    open->SetBitmap(icons::fileOpen());
    open->SetDefault();
    row->Add(create, 0, wxALL, FromDIP(6));
    row->Add(open, 0, wxALL, FromDIP(6));
    column->Add(row, 0, wxALIGN_CENTRE_HORIZONTAL);
    column->Add(new wxStaticText(welcome_, wxID_ANY, "Recent files"), 0, wxALIGN_CENTRE_HORIZONTAL | wxTOP, FromDIP(30));
    auto* recent = new wxListBox(welcome_, ID_WELCOME_RECENT, wxDefaultPosition, FromDIP(wxSize(480, 150)), 0, nullptr,
                                 wxLB_SINGLE | wxBORDER_SIMPLE);
    column->Add(recent, 0, wxALIGN_CENTRE_HORIZONTAL | wxALL, FromDIP(8));
    column->AddStretchSpacer();
    welcome_->SetSizer(column);
    recent->Bind(wxEVT_LISTBOX_DCLICK, [this](wxCommandEvent& e) {
        if (auto* data = static_cast<wxStringClientData*>(static_cast<wxListBox*>(e.GetEventObject())->GetClientObject(
                e.GetSelection()))) {
            openFile(data->GetData().ToStdString());
        }
    });

    log_ = new LogPanel(this);
    log_->attachLogging();
    log_->onAppend = [this](LogLevel level) { onLogAppend(level); };
    addPane(log_, wxAuiPaneInfo().Bottom().Layer(0).MinSize(-1, 120).BestSize(-1, 180), "output", "Output", icons::console());
    finishMenus();
}

// ---------------------------------------------------------------------------
// tabs
// ---------------------------------------------------------------------------

EditorTab* EditorFrame::currentTab() const
{
    if (notebook_ == nullptr) return nullptr;
    return tabForPage(notebook_->GetCurrentPage());
}

EditorTab* EditorFrame::tabForPage(wxWindow* page) const
{
    for (const auto& tab : tabs_) {
        if (tab->page == page) return tab.get();
    }
    return nullptr;
}

EditorTab* EditorFrame::addTab(const std::filesystem::path& file, const std::string& name, bool modified)
{
    auto owned = std::make_unique<EditorTab>();
    EditorTab* tab = owned.get();
    tab->file = file;
    tab->name = name;
    tab->modified = modified;
    tab->page = new wxPanel(notebook_);
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    tab->info = new wxStaticText(tab->page, wxID_ANY, wxEmptyString);
    tab->info->SetFont(theme::smallFont());
    tab->info->SetForegroundColour(theme::muted());
    sizer->Add(tab->info, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    tab->canvas = new LayerCanvas(tab->page, definition_, nullptr, textRasterizer_, imageLoader_, Color{245, 245, 245, 255});
    auto options = tab->canvas->options();
    options.showGrid = showGrid_;
    tab->canvas->setOptions(options);
    tab->canvas->setSnapStep(snapToGrid_ ? config_.gridCoarse : 0);
    sizer->Add(tab->canvas, 1, wxEXPAND);
    tab->page->SetSizer(sizer);
    tab->canvas->onWidgetClicked = [this, tab](const Layer* layer, const Widget* widget) { onWidgetClicked(*tab, layer, widget); };
    tab->canvas->onContextMenu = [this, tab](Layer* layer, Widget* widget, const wxPoint& point) {
        onContextMenu(*tab, layer, widget, point);
    };
    tab->canvas->onDragStarted = [this, tab](Layer& layer, Widget& widget) { onDragStarted(*tab, layer, widget); };
    tab->canvas->onDragged = [this, tab](Layer& layer, Widget& widget, std::int64_t x, std::int64_t y) {
        onDragged(*tab, layer, widget, x, y);
    };
    tab->canvas->onCursorMoved = [this](const Layer* layer, double x, double y) { onCursorMoved(layer, x, y); };
    tab->canvas->onDestroyed = [this](LayerCanvas* canvas) { removeCanvas(canvas); };
    addCanvas(tab->canvas);
    tabs_.push_back(std::move(owned));
    showWelcome(false);
    notebook_->AddPage(tab->page, tabTitle(*tab), true, icons::document());
    return tab;
}

void EditorFrame::detachTab(EditorTab& tab)
{
    // nothing more reaches the editor from the page while it is being destroyed
    tab.canvas->onWidgetClicked = nullptr;
    tab.canvas->onContextMenu = nullptr;
    tab.canvas->onDragStarted = nullptr;
    tab.canvas->onDragged = nullptr;
    tab.canvas->onCursorMoved = nullptr;
}

void EditorFrame::activateTab(EditorTab* tab)
{
    if (tab == nullptr) {
        tree_->setDefinition(nullptr);
        properties_->clear();
        updateWindowTitle();
        updateUndoTools();
        return;
    }
    refreshTree(*tab);
    if (tab->shownLayer != 0) {
        if (const Layer* layer = definition_.findLayer(tab->shownLayer); layer != nullptr) tree_->selectLayer(*layer);
    } else {
        const std::vector<Layer*> layers = layersOf(definition_, tab->layerIds);
        if (!layers.empty()) tree_->selectLayer(*layers.front());
    }
    updateWindowTitle();
    updateUndoTools();
    updateZoomChoice();
}

void EditorFrame::updateTabTitle(EditorTab& tab)
{
    const int index = notebook_->GetPageIndex(tab.page);
    if (index != wxNOT_FOUND) notebook_->SetPageText(static_cast<std::size_t>(index), tabTitle(tab));
}

void EditorFrame::updateWindowTitle()
{
    const EditorTab* tab = currentTab();
    if (tab == nullptr) {
        SetTitle("ARINC 661 Editor");
        return;
    }
    SetTitle(tabTitle(*tab) + " - ARINC 661 Editor");
}

void EditorFrame::showWelcome(bool show)
{
    const bool shown = notebook_->GetPageIndex(welcome_) != wxNOT_FOUND;
    if (show == shown) return;
    if (show) {
        auto* list = static_cast<wxListBox*>(welcome_->FindWindow(ID_WELCOME_RECENT));
        list->Clear();
        for (const auto& path : recentFiles_) {
            list->Append(wxString::FromUTF8(path.string()), new wxStringClientData(wxString::FromUTF8(path.string())));
        }
        if (list->IsEmpty()) list->Append("(no recent file)");
        notebook_->InsertPage(0, welcome_, "Welcome", true, icons::info());
    } else {
        notebook_->RemovePage(0);
        welcome_->Hide();
    }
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
    setStatusText("Opening " + wxString::FromUTF8(canonical.filename().string()) + "...");
    DefinitionLoader loader(*definition_.catalog);
    LoadResult result = loader.loadDefinitionFile(canonical, definition_, false);
    definition_.fixParents();
    for (const auto& error : result.errors) logger()->error("{}", error);
    if (!result.ok) {
        setStatusText("Cannot open " + wxString::FromUTF8(canonical.filename().string()));
        showOutputPane();
        return false;
    }
    for (const auto& warning : result.warnings) logger()->debug("{}", warning);
    // already opened: show its tab
    for (const auto& tab : tabs_) {
        if (tab->file == canonical) {
            notebook_->SetSelection(static_cast<std::size_t>(notebook_->GetPageIndex(tab->page)));
            return true;
        }
    }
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
        showLayer(*tab, *layers.front());
        tree_->selectLayer(*layers.front());
    }
    setStatusText(wxString::FromUTF8(canonical.string()));
    // recent files
    auto& recent = recentFiles_;
    recent.erase(std::remove(recent.begin(), recent.end(), canonical), recent.end());
    recent.insert(recent.begin(), canonical);
    if (recent.size() > kMaxRecent) recent.resize(kMaxRecent);
    saveRecent();
    loadRecent();
    return true;
}

void EditorFrame::newDefinition()
{
    // a DF named "Default" (then "Default_1", "Default_2" ...) with one layer "Default"
    std::string name = "Default";
    for (int i = 1;; ++i) {
        bool taken = false;
        for (const auto& tab : tabs_) {
            if (tab->name == name) taken = true;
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
    showLayer(*tab, *definition_.findLayer(layerId));
    tree_->selectLayer(*definition_.findLayer(layerId));
    setStatusText("New Definition File: right-click the layer in the tree to create a widget");
}

void EditorFrame::refreshTree(EditorTab& tab)
{
    // only the layers of this Definition File are in the tree
    tree_->setLayerFilter([ids = tab.layerIds](const Layer& layer) { return ids.count(layer.id) != 0; });
    tree_->setDefinition(&definition_);
    tree_->setRootLabel(wxString::FromUTF8(tab.name.empty() ? tab.file.filename().string() : tab.name));
}

void EditorFrame::showLayer(EditorTab& tab, const Layer& layer)
{
    tab.shownLayer = layer.id;
    tab.canvas->setLayers({CanvasLayer{&layer, 0, 0, 0, 0}});
    updateInfo(tab);
}

void EditorFrame::updateInfo(EditorTab& tab)
{
    if (tab.shownLayer == 0) {
        tab.info->SetLabel(wxEmptyString);
        return;
    }
    const Layer* layer = definition_.findLayer(tab.shownLayer);
    if (layer == nullptr) return;
    tab.info->SetLabel(wxString::Format("Layer %s   ID %u   application %u   %lld x %lld      "
                                        "(drag widgets; Ctrl + wheel zooms, middle button pans)",
                                        layerName(*layer), static_cast<unsigned>(layer->id),
                                        static_cast<unsigned>(layer->appliId), static_cast<long long>(layer->width),
                                        static_cast<long long>(layer->height)));
    setStatusText(wxString::Format("%zu layer%s", tab.layerIds.size(), tab.layerIds.size() == 1 ? "" : "s"), 3);
}

void EditorFrame::markModified(EditorTab& tab, bool modified)
{
    if (tab.modified == modified) return;
    tab.modified = modified;
    updateTabTitle(tab);
    updateWindowTitle();
}

bool EditorFrame::closeTab(EditorTab& tab, bool askToSave)
{
    if (askToSave && tab.modified) {
        const int answer = askSave(this, tab);
        if (answer == wxID_CANCEL) return false;
        if (answer == wxID_YES && !save(tab, tab.file.empty())) return false;
    }
    const int index = notebook_->GetPageIndex(tab.page);
    if (index == wxNOT_FOUND) return false;
    detachTab(tab);
    notebook_->DeletePage(static_cast<std::size_t>(index));
    afterTabClosed(&tab);
    return true;
}

void EditorFrame::afterTabClosed(EditorTab* tab)
{
    for (auto it = tabs_.begin(); it != tabs_.end(); ++it) {
        if (it->get() == tab) {
            tabs_.erase(it);
            break;
        }
    }
    if (tabs_.empty()) {
        showWelcome(true);
        tree_->setDefinition(nullptr);
        properties_->clear();
        setStatusText("Ready");
    }
    activateTab(currentTab());
}

// ---------------------------------------------------------------------------
// files
// ---------------------------------------------------------------------------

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
        wxMessageBox("Cannot write " + wxString::FromUTF8(target.string()), "ARINC 661 Editor", wxOK | wxICON_ERROR, this);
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
    setStatusText(wxString::FromUTF8("Saved " + target.string()));
    logger()->info("saved {}", target.string());
    auto& recent = recentFiles_;
    recent.erase(std::remove(recent.begin(), recent.end(), target), recent.end());
    recent.insert(recent.begin(), target);
    if (recent.size() > kMaxRecent) recent.resize(kMaxRecent);
    saveRecent();
    loadRecent();
    return true;
}

bool EditorFrame::saveSnapshot(EditorTab& tab)
{
    wxFileDialog dialog(this, "Save a snapshot of the layer", "", tab.name + ".png", "PNG image (*.png)|*.png|All files (*.*)|*.*",
                        wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dialog.ShowModal() != wxID_OK) return false;
    return tab.canvas->savePicture(dialog.GetPath().ToStdString());
}

void EditorFrame::loadRecent()
{
    if (recentMenu_ == nullptr) return;
    // the recent files of the previous sessions come first; the configuration's ones fill the list
    if (recentFiles_.empty()) {
        wxConfigBase* config = wxConfigBase::Get();
        if (config != nullptr) {
            for (int i = 0; i < kMaxRecent; ++i) {
                wxString path;
                if (config->Read(settingsPath(wxString::Format("Recent%d", i)), &path) && !path.empty()) {
                    recentFiles_.emplace_back(path.ToStdString());
                }
            }
        }
    }
    if (recentFiles_.empty()) recentFiles_ = config_.recentFiles;
    while (recentMenu_->GetMenuItemCount() > 0) {
        recentMenu_->Delete(recentMenu_->FindItemByPosition(0));
    }
    if (recentFiles_.empty()) {
        recentMenu_->Append(ID_FIRST_RECENT, "(empty)")->Enable(false);
        return;
    }
    std::size_t index = 0;
    for (const auto& path : recentFiles_) {
        if (index >= kMaxRecent) break;
        recentMenu_->Append(ID_FIRST_RECENT + static_cast<int>(index), wxString::FromUTF8(path.string()));
        ++index;
    }
}

void EditorFrame::saveRecent()
{
    if (startup().screenshotMode()) return;
    wxConfigBase* config = wxConfigBase::Get();
    if (config == nullptr) return;
    for (std::size_t i = 0; i < recentFiles_.size() && i < kMaxRecent; ++i) {
        config->Write(settingsPath(wxString::Format("Recent%zu", i)), wxString::FromUTF8(recentFiles_[i].string()));
    }
    config->Flush();
}

// ---------------------------------------------------------------------------
// undo / redo
// ---------------------------------------------------------------------------

void EditorFrame::pushUndo(EditorTab& tab, const Layer& layer)
{
    const Widget* selected = tree_->selectedWidget();
    tab.undo.push_back({layer.id, Layer(layer), selected != nullptr ? selected->id : 0});
    if (tab.undo.size() > kMaxUndo) tab.undo.erase(tab.undo.begin());
    tab.redo.clear();
    updateUndoTools();
}

void EditorFrame::undo(EditorTab& tab)
{
    if (tab.undo.empty()) return;
    EditorTab::Snapshot snapshot = std::move(tab.undo.back());
    tab.undo.pop_back();
    Layer* current = definition_.findLayer(snapshot.layer);
    if (current == nullptr) return;
    const Widget* selected = tree_->selectedWidget();
    tab.redo.push_back({snapshot.layer, Layer(*current), selected != nullptr ? selected->id : 0});
    *current = std::move(snapshot.content);
    current->fixParents();
    markModified(tab, true);
    refreshTree(tab);
    showLayer(tab, *current);
    if (snapshot.selected != 0) {
        if (const Widget* widget = current->findWidget(snapshot.selected); widget != nullptr) tree_->selectWidget(*current, widget);
    } else {
        tree_->selectLayer(*current);
    }
    setStatusText("Undone");
    updateUndoTools();
}

void EditorFrame::redo(EditorTab& tab)
{
    if (tab.redo.empty()) return;
    EditorTab::Snapshot snapshot = std::move(tab.redo.back());
    tab.redo.pop_back();
    Layer* current = definition_.findLayer(snapshot.layer);
    if (current == nullptr) return;
    const Widget* selected = tree_->selectedWidget();
    tab.undo.push_back({snapshot.layer, Layer(*current), selected != nullptr ? selected->id : 0});
    *current = std::move(snapshot.content);
    current->fixParents();
    markModified(tab, true);
    refreshTree(tab);
    showLayer(tab, *current);
    if (snapshot.selected != 0) {
        if (const Widget* widget = current->findWidget(snapshot.selected); widget != nullptr) tree_->selectWidget(*current, widget);
    } else {
        tree_->selectLayer(*current);
    }
    setStatusText("Redone");
    updateUndoTools();
}

void EditorFrame::updateUndoTools()
{
    if (toolBar_ == nullptr) return;
    const EditorTab* tab = currentTab();
    toolBar_->EnableTool(ID_UNDO, tab != nullptr && !tab->undo.empty());
    toolBar_->EnableTool(ID_REDO, tab != nullptr && !tab->redo.empty());
}

// ---------------------------------------------------------------------------
// selection
// ---------------------------------------------------------------------------

void EditorFrame::onTreeSelection(const Layer* layer, const Widget* widget)
{
    EditorTab* tab = currentTab();
    if (tab == nullptr) return;
    if (layer == nullptr) {
        properties_->clear();
        tab->canvas->setHighlight(0);
        return;
    }
    if (widget != nullptr) {
        properties_->showWidget(widget, layer);
        tab->canvas->setHighlight(widget->id);
    } else {
        properties_->showLayer(layer);
        tab->canvas->setHighlight(0);
    }
    // the canvas shows the layer of the selection (zoom and pan are kept)
    if (tab->shownLayer != layer->id) showLayer(*tab, *layer);
}

void EditorFrame::onWidgetClicked(EditorTab& tab, const Layer* layer, const Widget* widget)
{
    if (layer == nullptr) {
        tree_->clearSelection();
        tab.canvas->setHighlight(0);
        properties_->clear();
        return;
    }
    if (widget != nullptr) tree_->selectWidget(*layer, widget);
    else tree_->selectLayer(*layer);
}

void EditorFrame::onContextMenu(EditorTab& tab, Layer* layer, Widget* widget, const wxPoint& screenPoint)
{
    if (layer == nullptr) return;
    wxMenu menu;
    if (widget == nullptr) {
        menu.Append(ID_CREATE_UNDER, "New widget...", "Create a widget in this layer");
        menu.AppendSeparator();
        menu.Append(ID_DELETE, "Delete layer", "Remove the layer from the Definition File");
        menu.Enable(ID_DELETE, tab.layerIds.size() > 1);
    } else {
        wxMenu* create = new wxMenu();
        create->Append(ID_CREATE_BEFORE, "Before", "Create a widget before this one");
        create->Append(ID_CREATE_AFTER, "After", "Create a widget after this one");
        if (definition_.catalog->isContainer(widget->type)) {
            create->Append(ID_CREATE_UNDER, "Under", "Create a widget inside this container");
        }
        menu.AppendSubMenu(create, "Create widget");
        menu.AppendSeparator();
        menu.Append(ID_DELETE, "Delete\tDel", "Delete this widget and its children");
    }
    menu.Bind(wxEVT_MENU, [this, &tab, layer, widget](wxCommandEvent& event) {
        switch (event.GetId()) {
        case ID_CREATE_UNDER:
            if (widget == nullptr) addWidget(tab, *layer, nullptr, nullptr, 0);
            else addWidget(tab, *layer, widget, nullptr, 0);
            break;
        case ID_CREATE_BEFORE: addWidget(tab, *layer, widget->parent, widget, 1); break;
        case ID_CREATE_AFTER: addWidget(tab, *layer, widget->parent, widget, 2); break;
        case ID_DELETE:
            if (widget == nullptr) deleteLayer(tab, *layer);
            else if (Widget* target = layer->findWidget(widget->id); target != nullptr) deleteWidget(tab, *layer, *target);
            break;
        default: break;
        }
    }, wxID_ANY);
    // the menu opens where the user clicked (screen coordinates -> frame)
    PopupMenu(&menu, ScreenToClient(screenPoint));
}

void EditorFrame::onRootContextMenu(const wxPoint& screenPoint)
{
    wxMenu menu;
    menu.Append(ID_CREATE_LAYER, "New layer...", "Create a layer in this Definition File");
    menu.Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        if (EditorTab* tab = currentTab(); tab != nullptr) addLayer(*tab);
    }, ID_CREATE_LAYER);
    PopupMenu(&menu, ScreenToClient(screenPoint));
}

void EditorFrame::deleteSelection()
{
    EditorTab* tab = currentTab();
    const Layer* layer = tree_->selectedLayer();
    const Widget* widget = tree_->selectedWidget();
    if (tab == nullptr || layer == nullptr || widget == nullptr) return;
    if (Layer* mutableLayer = definition_.findLayer(layer->id); mutableLayer != nullptr) {
        if (Widget* target = mutableLayer->findWidget(widget->id); target != nullptr) deleteWidget(*tab, *mutableLayer, *target);
    }
}

// ---------------------------------------------------------------------------
// edits
// ---------------------------------------------------------------------------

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
    showLayer(tab, *definition_.findLayer(layerId));
    tree_->selectLayer(*definition_.findLayer(layerId));
}

void EditorFrame::addWidget(EditorTab& tab, Layer& layer, const Widget* parent, const Widget* sibling, int where)
{
    if (where == 3) {
        if (Widget* target = layer.findWidget(sibling->id); target != nullptr) deleteWidget(tab, layer, *target);
        return;
    }
    WidgetChooserDialog dialog(this, *definition_.catalog);
    if (dialog.ShowModal() != wxID_OK || dialog.chosen().empty()) return;
    createWidget(tab, layer, parent, sibling, where, dialog.chosen());
}

void EditorFrame::createWidget(EditorTab& tab, Layer& layer, const Widget* parent, const Widget* sibling, int where,
                               const std::string& type)
{
    std::set<WidgetId> ids = widgetIds(layer);
    WidgetId id = 1;
    while (ids.count(id) != 0) ++id;
    std::set<std::string> names = widgetNames(layer);
    std::string name = defaultWidgetName(type);
    for (int i = 1; names.count(name) != 0; ++i) name = defaultWidgetName(type) + "_" + std::to_string(i);
    pushUndo(tab, layer);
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
    // the new widget is selected: its parameters are ready to be edited
    showLayer(tab, layer);
    if (const Widget* created = layer.findWidget(id); created != nullptr) tree_->selectWidget(layer, created);
    setStatusText(wxString::FromUTF8("Created " + name + " (" + type + ")"));
}

void EditorFrame::deleteWidget(EditorTab& tab, Layer& layer, Widget& widget)
{
    pushUndo(tab, layer);
    std::vector<Widget> removed;
    if (eraseWidget(layer.widgets, widget.id, removed)) {
        layer.fixParents();
        tab.canvas->setHighlight(0);
        properties_->clear();
        refreshTree(tab);
        markModified(tab, true);
        tree_->selectLayer(layer);
        tab.canvas->requestRefresh();
    }
}

void EditorFrame::deleteLayer(EditorTab& tab, Layer& layer)
{
    if (tab.layerIds.size() <= 1) return;
    auto it = std::find_if(definition_.layers.begin(), definition_.layers.end(), [&](const Layer& l) { return l.id == layer.id; });
    if (it == definition_.layers.end()) return;
    definition_.layers.erase(it);
    definition_.fixParents();
    tab.layerIds.erase(layer.id);
    // the snapshots refer to the layers of the document: the stacks are dropped with a layer
    tab.undo.clear();
    tab.redo.clear();
    refreshTree(tab);
    markModified(tab, true);
    const std::vector<Layer*> layers = layersOf(definition_, tab.layerIds);
    if (!layers.empty()) {
        showLayer(tab, *layers.front());
        tree_->selectLayer(*layers.front());
    }
    updateUndoTools();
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
        if (raw.empty() || raw == target->name) return;
        pushUndo(tab, *layer);
        target->name = raw;
        refreshTree(tab);
        tree_->selectWidget(*layer, target);
        properties_->showWidget(target, layer);
    } else {
        const Prop* before = target->find(name);
        const std::string previous = before != nullptr ? before->raw : std::string();
        pushUndo(tab, *layer);
        std::string error;
        if (!target->setFromText(name, raw, *definition_.catalog, &definition_.graphics, &error) && !error.empty()) {
            logger()->warn("{}: {}", target->name, error);
        }
        const Prop* after = target->find(name);
        if (after != nullptr && after->raw == previous) {
            tab.undo.pop_back(); // nothing changed
            updateUndoTools();
            return;
        }
        tab.canvas->requestRefresh();
    }
    markModified(tab, true);
    updateUndoTools();
}

void EditorFrame::onDragStarted(EditorTab& tab, Layer& layer, Widget& widget)
{
    pushUndo(tab, layer);
}

void EditorFrame::onDragged(EditorTab& tab, Layer& layer, Widget& widget, std::int64_t x, std::int64_t y)
{
    widget.setFromText("PosX", std::to_string(x), *definition_.catalog);
    widget.setFromText("PosY", std::to_string(y), *definition_.catalog);
    markModified(tab, true);
    if (properties_->widget() != nullptr && properties_->widget()->id == widget.id) properties_->refreshValues();
}

// ---------------------------------------------------------------------------
// view
// ---------------------------------------------------------------------------

void EditorFrame::setGrid(bool shown)
{
    showGrid_ = shown;
    for (auto& tab : tabs_) {
        auto options = tab->canvas->options();
        options.showGrid = shown;
        tab->canvas->setOptions(options);
    }
    viewMenu()->Check(ID_GRID, shown);
    if (toolBar_ != nullptr) toolBar_->ToggleTool(ID_GRID, shown);
}

void EditorFrame::setSnap(bool snap)
{
    snapToGrid_ = snap;
    for (auto& tab : tabs_) tab->canvas->setSnapStep(snap ? config_.gridCoarse : 0);
    viewMenu()->Check(ID_SNAP_GRID, snap);
    if (toolBar_ != nullptr) toolBar_->ToggleTool(ID_SNAP_GRID, snap);
}

void EditorFrame::setZoom(double factor)
{
    EditorTab* tab = currentTab();
    if (tab == nullptr) return;
    if (factor == 1.0) tab->canvas->zoomToFit();
    else tab->canvas->setZoom(tab->canvas->zoom() * factor);
    updateZoomChoice();
}

void EditorFrame::onZoomChoice(wxCommandEvent& event)
{
    const wxString text = zoomChoice_->GetValue();
    EditorTab* tab = currentTab();
    if (tab != nullptr && !text.empty()) {
        if (text == "Fit") tab->canvas->zoomToFit();
        else if (text.EndsWith('%')) {
            long percent = 100;
            if (text.BeforeFirst('%').ToLong(&percent) && percent > 0) {
                tab->canvas->setZoom(static_cast<double>(percent) / 100.0);
            }
        }
    }
    updateZoomChoice();
}

void EditorFrame::updateZoomChoice()
{
    const EditorTab* tab = currentTab();
    const double zoom = tab != nullptr ? tab->canvas->zoom() : 1.0;
    const wxString text = std::abs(zoom - 1.0) < 0.01 ? wxString("Fit") : wxString::Format("%d%%", static_cast<int>(zoom * 100.0));
    if (zoomChoice_ != nullptr && zoomChoice_->GetValue() != text) zoomChoice_->ChangeValue(text);
    setStatusText(text, 2);
}

void EditorFrame::onCursorMoved(const Layer* layer, double x, double y)
{
    if (layer == nullptr) setStatusText(wxEmptyString, 1);
    else setStatusText(wxString::Format("%d, %d", static_cast<int>(x), static_cast<int>(y)), 1);
}

void EditorFrame::onLogAppend(LogLevel level)
{
    if (level >= LogLevel::Warning) showOutputPane();
}

// ---------------------------------------------------------------------------
// runtime, help, closing
// ---------------------------------------------------------------------------

void EditorFrame::onRunServer(wxCommandEvent&)
{
    EditorTab* tab = currentTab();
    if (tab == nullptr || tab->file.empty()) {
        wxMessageBox("Save the Definition File first", "Start server on this DF", wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (tab->modified && !save(*tab, false)) return;
    runProgram(this, config_, tab->file, "server", "Start server on this DF");
}

void EditorFrame::onOpenClient(wxCommandEvent&)
{
    EditorTab* tab = currentTab();
    if (tab == nullptr || tab->file.empty()) {
        wxMessageBox("Save the Definition File first", "Open client on this DF", wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (tab->modified && !save(*tab, false)) return;
    runProgram(this, config_, tab->file, "client", "Open client on this DF");
}

void EditorFrame::onSpecification(wxCommandEvent&)
{
    const std::filesystem::path exeDir = programDirectory();
    for (const auto& candidate :
         {exeDir / "docs" / "ARINC_661P1-8.pdf", exeDir.parent_path().parent_path() / "docs" / "ARINC_661P1-8.pdf"}) {
        if (std::filesystem::exists(candidate)) {
            wxLaunchDefaultApplication(wxString::FromUTF8(candidate.string()));
            return;
        }
    }
    wxMessageBox("The ARINC 661 specification (docs/ARINC_661P1-8.pdf) was not found next to the program.", "ARINC 661 Editor",
                 wxOK | wxICON_INFORMATION, this);
}

void EditorFrame::onClose(wxCloseEvent& event)
{
    for (const auto& tab : tabs_) {
        if (!tab->modified) continue;
        const int answer = askSave(this, *tab);
        if (answer == wxID_CANCEL) {
            event.Veto();
            return;
        }
        if (answer == wxID_YES && !save(*tab, tab->file.empty())) {
            event.Veto();
            return;
        }
    }
    closeWindow();
}

} // namespace arinc661::wxui
