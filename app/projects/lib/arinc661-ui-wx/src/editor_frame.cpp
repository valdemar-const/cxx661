// The Definition File editor: every change of the document goes through the
// command layer (the registry of arinc661-editor-core), so the menus and the
// mouse do exactly what a Lua script or a call to the local management
// server does, every change lands in the same history and the windows follow
// the session through its change notices.
#include "arinc661/wx/frames.h"

#include <algorithm>
#include <cstdio>
#include <fstream>

#include <wx/base64.h>
#include <wx/button.h>
#include <wx/config.h>
#include <wx/mstream.h>
#include <wx/filedlg.h>
#include <wx/listbox.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/process.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/textctrl.h>

#if defined(__WXGTK__)
#include <gdk/gdkkeysyms.h>
#include <gtk/gtk.h>
#endif

#include <boost/asio.hpp>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/logging.h"
#include "arinc661/wx/api_panels.h"
#include "arinc661/wx/icons.h"
#include "arinc661/wx/theme.h"

namespace arinc661::wxui {

namespace ed = arinc661::editor;
using ed::at;
using ed::object;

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
    ID_SETTINGS,
    ID_CONSOLE,
};

constexpr int kMaxRecent = 8;
constexpr int kGridFine = 100; // arrow keys nudge by 1 mm without snap

// How the right dock is shared between the Properties pane and the History pane
// (the proportion of wxAUI: parts of a hundred thousand). The first builds
// shared the dock equally; the Properties pane then sat at its minimum height.
constexpr int kEqualShare = 100000;
constexpr int kPropertiesShare = 65000;
constexpr int kHistoryShare = 35000;

std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::editor);
}

/// Name of the Definition File shown as the tab title.
wxString tabTitle(const EditorTab& tab)
{
    wxString title = wxString::FromUTF8(tab.doc->name.empty() ? tab.doc->file.stem().string() : tab.doc->name);
    if (tab.doc->modified()) title << " *";
    return title;
}

/// Writes the properties file of the server/client started from the editor.
std::filesystem::path writeRuntimeProperties(const EditorConfig& config, const std::filesystem::path& df,
                                              const char* program)
{
    const std::filesystem::path file = std::filesystem::temp_directory_path() /
                                       (std::string("cxx661-") + program + "-from-editor.properties");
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
    std::filesystem::path exe = exeDir / (std::string("cxx661-") + program);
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

/// The root of the source tree of the toolkit (sampleFiles/, tools/): the
/// nearest directory above the program that holds them, else an empty path.
std::filesystem::path sourceRoot()
{
    std::error_code ec;
    std::filesystem::path directory = programDirectory();
    for (int level = 0; level < 4; ++level) {
        if (std::filesystem::exists(directory / "sampleFiles", ec) || std::filesystem::exists(directory / "tools", ec)) return directory;
        const std::filesystem::path up = directory.parent_path();
        if (up == directory) break;
        directory = up;
    }
    return {};
}

/// The root of the toolkit for the program (sampleFiles/, tools/, config/):
/// the "assets" subdirectory next to it (the build copies them there), else
/// the source tree above (a build without assets), else the program's directory.
std::filesystem::path appRoot()
{
    std::error_code ec;
    const std::filesystem::path assets = programDirectory() / "assets";
    if (std::filesystem::exists(assets / "sampleFiles", ec)) return assets;
    const std::filesystem::path source = sourceRoot();
    return source.empty() ? programDirectory() : source;
}

/// Asks whether to save a modified document: wxYES, wxNO or wxCANCEL.
int askSave(wxWindow* parent, const EditorTab& tab)
{
    wxMessageDialog dialog(parent, "Save the changes to '" + tabTitle(tab) + "' before closing?", "Close Definition File",
                           wxYES_NO | wxCANCEL | wxICON_QUESTION | wxCENTER);
    return dialog.ShowModal();
}

/// One JSON-RPC call over HTTP to the local management server (CXX661_SMOKE=rpc).
std::string httpPost(const std::string& host, unsigned short port, const std::string& body, int& status)
{
    namespace asio = boost::asio;
    asio::io_context io;
    asio::ip::tcp::resolver resolver(io);
    asio::ip::tcp::socket socket(io);
    boost::system::error_code ec;
    asio::connect(socket, resolver.resolve(host, std::to_string(port)), ec);
    if (ec) {
        status = 0;
        return {};
    }
    const std::string request = "POST / HTTP/1.1\r\nHost: " + host + "\r\nContent-Type: application/json\r\nContent-Length: " +
                                std::to_string(body.size()) + "\r\n\r\n" + body;
    asio::write(socket, asio::buffer(request), ec);
    if (ec) {
        status = 0;
        return {};
    }
    socket.shutdown(asio::ip::tcp::socket::shutdown_send, ec);
    std::string answer;
    asio::read(socket, asio::dynamic_buffer(answer), [&ec](const boost::system::error_code& error, std::size_t) -> std::size_t {
        if (error) ec = error;
        return error ? 0 : 1;
    }, ec);
    const std::size_t split = answer.find("\r\n\r\n");
    status = answer.size() > 12 ? std::atoi(answer.c_str() + 9) : 0;
    return split == std::string::npos ? std::string() : answer.substr(split + 4);
}

/// The result object of a JSON-RPC answer ({ok, ...} of the command layer).
ed::Value rpcResult(const std::string& host, unsigned short port, const std::string& method, ed::Value params)
{
    ed::Value request = ed::Value::object();
    request["jsonrpc"] = "2.0";
    request["id"] = 1;
    request["method"] = method;
    request["params"] = params.is_null() ? ed::Value::object() : std::move(params);
    int status = 0;
    const std::string body = httpPost(host, port, ed::dump(request), status);
    std::string error;
    const std::optional<ed::Value> answer = ed::parseJson(body, error);
    if (!answer.has_value()) {
        ed::Value failed = ed::Value::object();
        failed["ok"] = false;
        failed["code"] = "HTTP";
        failed["message"] = "status " + std::to_string(status) + ": " + (body.empty() ? error : body);
        return failed;
    }
    if (ed::at(*answer, "error").is_object()) {
        ed::Value failed = ed::Value::object();
        failed["ok"] = false;
        failed["code"] = "JSONRPC";
        failed["message"] = ed::stringOr(ed::at(*answer, "error"), "message", "error");
        return failed;
    }
    return ed::at(*answer, "result");
}

bool suggestsContain(const ed::Value& result, const char* name)
{
    for (const ed::Value& item : ed::at(result, "suggest")) {
        if (item == name) return true;
    }
    return false;
}

/// The answer of a screenshot without the picture itself (`data.png_base64`,
/// `data.data_uri`): a failure line of a self-check stays readable.
ed::Value withoutPicture(ed::Value answer)
{
    if (answer.is_object() && answer.contains("data") && answer["data"].is_object()) {
        answer["data"].erase("png_base64");
        answer["data"].erase("data_uri");
    }
    return answer;
}

/// The PNG of a screenshot answer (`data.png_base64`) as an image.
std::optional<wxImage> screenshotImage(const ed::Value& answer)
{
    const std::string encoded = ed::stringOr(ed::at(answer, "data"), "png_base64", "");
    if (encoded.empty()) return std::nullopt;
    const wxMemoryBuffer bytes = wxBase64Decode(encoded.c_str(), encoded.size());
    wxMemoryInputStream stream(bytes.GetData(), bytes.GetDataLen());
    wxImage image;
    if (!image.LoadFile(stream, wxBITMAP_TYPE_PNG) || !image.IsOk()) return std::nullopt;
    return image;
}

/// The pixels of a screenshot picture: dark ones are text and frames of the
/// widgets, light ones are the background of the layer.
struct PictureStats {
    long long dark = 0;
    long long light = 0;
    long long total = 0;
};

PictureStats pictureStats(const wxImage& image)
{
    PictureStats stats;
    stats.total = static_cast<long long>(image.GetWidth()) * static_cast<long long>(image.GetHeight());
    const unsigned char* rgb = image.GetData();
    for (long long i = 0; i < stats.total; ++i, rgb += 3) {
        if (rgb[0] < 64 && rgb[1] < 64 && rgb[2] < 64) ++stats.dark;
        else if (rgb[0] > 180 && rgb[1] > 180 && rgb[2] > 180) ++stats.light;
    }
    return stats;
}

} // namespace

EditorFrame::EditorFrame(const EditorConfig& config, const StartupOptions& startup)
    : AuiFrame(startup), config_(config)
{
}

EditorFrame::~EditorFrame()
{
    // the script worker and the server stop before the session goes away
    script_.reset();
    api_.reset();
    server_.reset();
    session_.reset();
}

bool EditorFrame::create()
{
    if (!createWindow("ARINC 661 Editor", wxSize(FromDIP(1280), FromDIP(820)))) return false;
    definition_.catalog = &WidgetCatalog::forSupplement(config_.common.supplement);
    definition_.supplement = config_.common.supplement;
    // the graphics/picture tables of the configuration (the DFs are opened by the user)
    ConfigResult result;
    config::loadDefinition(config_.common, {}, definition_, result);
    for (const auto& warning : result.warnings) logger()->warn("{}", warning);

    // the command layer: the session over the definition, the registry of the commands, the queue to this thread
    queue_ = std::make_unique<WxMainThreadQueue>();
    session_ = std::make_unique<ed::EditorSession>(definition_);
    session_->setBaseDirectory(appRoot());
    ed::registerBuiltinCommands(registry_);
    session_->onChange = [this](const ed::ChangeNotice& notice) { onChanged(notice); };
    // the screenshots of the API: the canvas of the layer draws off screen
    session_->screenshotProvider = [this](ed::ScreenshotRequest& request, std::string& png, int& width, int& height,
                                          std::string& error, std::vector<ed::Warning>* warnings) {
        EditorTab* tab = tabForLayer(request.layer);
        Layer* layer = definition_.findLayer(request.layer);
        if (tab == nullptr || layer == nullptr) {
            error = "слой " + std::to_string(request.layer) + " не показан в окне редактора";
            return false;
        }
        showLayer(*tab, *layer);
        // the rectangle in layer units (the whole layer by default), cut to the layer
        double x = static_cast<double>(request.x);
        double y = static_cast<double>(request.y);
        double w = request.width > 0 ? static_cast<double>(request.width) : static_cast<double>(layer->width) - x;
        double h = request.height > 0 ? static_cast<double>(request.height) : static_cast<double>(layer->height) - y;
        const auto warn = [&](const char* param, const std::string& message, const std::string& correct) {
            if (warnings == nullptr) return;
            ed::Warning warning;
            warning.param = param;
            warning.message = message;
            warning.correct = correct;
            warnings->push_back(std::move(warning));
        };
        if (x < 0.0 || y < 0.0 || x + w > static_cast<double>(layer->width) || y + h > static_cast<double>(layer->height)) {
            const double x0 = std::clamp(x, 0.0, static_cast<double>(layer->width));
            const double y0 = std::clamp(y, 0.0, static_cast<double>(layer->height));
            const double x1 = std::clamp(x + w, 0.0, static_cast<double>(layer->width));
            const double y1 = std::clamp(y + h, 0.0, static_cast<double>(layer->height));
            warn("rect", "прямоугольник выходит за границы слоя " + std::to_string(layer->width) + " x " + std::to_string(layer->height) +
                             ": снята часть [" + std::to_string(static_cast<long long>(x0)) + ", " + std::to_string(static_cast<long long>(y0)) + ", " +
                             std::to_string(static_cast<long long>(x1 - x0)) + ", " + std::to_string(static_cast<long long>(y1 - y0)) + "]",
                 "[" + std::to_string(static_cast<long long>(x0)) + ", " + std::to_string(static_cast<long long>(y0)) + ", " +
                     std::to_string(static_cast<long long>(x1 - x0)) + ", " + std::to_string(static_cast<long long>(y1 - y0)) + "]");
            x = x0;
            y = y0;
            w = x1 - x0;
            h = y1 - y0;
        }
        if (w <= 0.0 || h <= 0.0) {
            error = "прямоугольник не пересекается со слоем " + std::to_string(layer->width) + " x " + std::to_string(layer->height);
            return false;
        }
        // the scale: pixels per layer unit; without one the picture is as the canvas shows it
        const bool natural = !(request.scale > 0.0);
        double scale = natural ? tab->canvas->fitScale(*layer) : request.scale;
        if (natural) scale = std::max(scale, 0.001);
        // the picture is exactly w·scale x h·scale pixels; OpenGL caps the side and the memory caps the area
        const int maxSide = std::min(tab->canvas->maxRenderSize(), 16384);
        constexpr double kMaxPixels = 24.0 * 1024.0 * 1024.0;
        const double area = w * scale * h * scale;
        double capped = scale;
        if (w * scale > static_cast<double>(maxSide)) capped = std::min(capped, static_cast<double>(maxSide) / w);
        if (h * scale > static_cast<double>(maxSide)) capped = std::min(capped, static_cast<double>(maxSide) / h);
        if (area > kMaxPixels) capped = std::min(capped, std::sqrt(kMaxPixels / (w * h)));
        if (capped < scale) {
            warn("scale", "размер картинки " + std::to_string(static_cast<long long>(w * scale)) + " x " + std::to_string(static_cast<long long>(h * scale)) +
                              " пикселей превышает предел OpenGL; масштаб уменьшен", std::to_string(capped));
            scale = capped;
        }
        // what was drawn (the command reports it)
        request.x = static_cast<std::int64_t>(x);
        request.y = static_cast<std::int64_t>(y);
        request.width = static_cast<std::int64_t>(w);
        request.height = static_cast<std::int64_t>(h);
        request.scale = scale;
        // fonts follow the physical scale: 10000 units = 100 mm = 378 px at 96 dpi
        const float textScale = natural ? 1.0F : static_cast<float>(scale / 0.0378);
        wxImage image = tab->canvas->captureRegion(*layer, x, y, w, h, scale, scale, textScale);
        if (!image.IsOk()) {
            error = "не удалось нарисовать слой (нет OpenGL или размер " + std::to_string(static_cast<long long>(w * scale)) + " x " +
                    std::to_string(static_cast<long long>(h * scale)) + " больше предела)";
            return false;
        }
        wxMemoryOutputStream stream;
        if (!image.SaveFile(stream, wxBITMAP_TYPE_PNG)) {
            error = "не удалось закодировать PNG";
            return false;
        }
        png.resize(static_cast<std::size_t>(stream.GetSize()));
        if (!png.empty()) stream.CopyTo(png.data(), png.size());
        width = image.GetWidth();
        height = image.GetHeight();
        return true;
    };

    createStatusBar({"Ready", "10000, 10000", "Fit", "12 layers", "API: http://127.0.0.1:8661"});
    setStatusText("API: off", 4);
    buildMenus();
    buildPanes();
    buildToolBar();
    loadRecent();
    Bind(wxEVT_CLOSE_WINDOW, &EditorFrame::onClose, this);
    // the settings of the API (TOML of the user): the sandbox and the server
    std::string settingsError;
    settings_ = ed::AppSettings::loadDefault(settingsError);
    if (!settingsError.empty()) logger()->warn("{}", settingsError);
    applySettings();
    // a file given on the command line is opened at start
    if (!startup().openFile.empty()) openFile(startup().openFile);
    showWelcome(tabs_.empty());
    updateWindowTitle();
    updateZoomChoice();
    show();
    armScreenshot();
    // CXX661_CHOOSER_SHOT: open the widget chooser once (picture of the dialog, then exit)
    if (std::getenv("CXX661_CHOOSER_SHOT") != nullptr) {
        CallAfter([this] {
            WidgetChooserDialog chooser(this, *definition_.catalog);
            chooser.ShowModal();
            Close(true);
        });
    }
    // the self-checks without a user (screenshots of the Output pane show the result)
    const char* smoke = std::getenv("CXX661_SMOKE");
    if (smoke != nullptr && std::string_view(smoke) == "edit") {
        CallAfter([this] { smokeEdit(); });
    }
    if (smoke != nullptr && std::string_view(smoke) == "layout") {
        CallAfter([this] { smokeLayout(); });
    }
    if (smoke != nullptr && std::string_view(smoke) == "rpc") {
        CallAfter([this] { smokeRpc(); });
    }
    if (smoke != nullptr && std::string_view(smoke) == "feedback") {
        CallAfter([this] { smokeFeedback(); });
    }
    if (smoke != nullptr && std::string_view(smoke) == "grid") {
        CallAfter([this] { smokeGrid(); });
    }
    if (smoke != nullptr && std::string_view(smoke) == "keys") {
        CallAfter([this] { smokeKeys(); });
    }
    return true;
}

// ---------------------------------------------------------------------------
// the command layer
// ---------------------------------------------------------------------------

ed::CommandResult EditorFrame::run(std::string_view name, ed::Value args)
{
    // a value typed in the property grid (without Enter) belongs to the document
    // before any other action of the user runs: undo then takes it back first
    if (properties_ != nullptr) properties_->commitTypedValue();
    ed::CommandResult result = registry_.execute(*session_, name, args);
    if (!result.ok) {
        std::string line = std::string(name) + ": " + result.message;
        if (!result.hint.empty()) line += " (" + result.hint + ")";
        logger()->warn("{}", line);
        setStatusText(wxString::FromUTF8(result.message));
    }
    return result;
}

bool EditorFrame::editingBlocked()
{
    if (!session_->inScript()) return false;
    setStatusText("A script is running: the document cannot be edited until it ends");
    return true;
}

void EditorFrame::onChanged(const ed::ChangeNotice& notice)
{
    switch (notice.kind) {
    case ed::ChangeNotice::Kind::DocumentOpened: {
        EditorTab* tab = tabForDocument(notice.document);
        if (tab == nullptr) tab = addTab(*notice.document);
        refreshTree(*tab);
        if (Layer* layer = definition_.findLayer(notice.document->shownLayer); layer != nullptr) showLayer(*tab, *layer);
        const int index = notebook_->GetPageIndex(tab->page);
        if (index != wxNOT_FOUND) notebook_->SetSelection(static_cast<std::size_t>(index));
        activateTab(tab);
        repointCanvases(); // the layers of the other documents may have moved in memory
        break;
    }
    case ed::ChangeNotice::Kind::DocumentClosed: {
        // the documents the session no longer has lose their page (closed by a script or the server)
        std::vector<EditorTab*> gone;
        for (const auto& tab : tabs_) {
            bool alive = false;
            for (const auto& doc : session_->documents()) alive = alive || doc.get() == tab->doc;
            if (!alive) gone.push_back(tab.get());
        }
        for (EditorTab* tab : gone) {
            const int index = notebook_->GetPageIndex(tab->page);
            if (index != wxNOT_FOUND) {
                detachTab(*tab);
                notebook_->DeletePage(static_cast<std::size_t>(index));
            }
            for (auto it = tabs_.begin(); it != tabs_.end(); ++it) {
                if (it->get() == tab) {
                    tabs_.erase(it);
                    break;
                }
            }
        }
        if (tabs_.empty()) {
            showWelcome(true);
            tree_->setDefinition(nullptr);
            properties_->clear();
            history_->setHistory(nullptr);
            setStatusText("Ready");
        }
        repointCanvases(); // the layers left by the closed document moved in memory
        activateTab(currentTab());
        break;
    }
    case ed::ChangeNotice::Kind::CurrentChanged: {
        if (EditorTab* tab = tabForDocument(notice.document); tab != nullptr) {
            const int index = notebook_->GetPageIndex(tab->page);
            if (index != wxNOT_FOUND) notebook_->SetSelection(static_cast<std::size_t>(index));
        }
        break;
    }
    case ed::ChangeNotice::Kind::LayersChanged:
    case ed::ChangeNotice::Kind::WidgetsChanged:
    case ed::ChangeNotice::Kind::ParamsChanged:
    case ed::ChangeNotice::Kind::HistoryMoved:
    case ed::ChangeNotice::Kind::Saved:
        refreshAfterChange(notice);
        break;
    }
}

void EditorFrame::refreshAfterChange(const ed::ChangeNotice& notice)
{
    if (properties_->insideEdit()) {
        // The change comes from the property grid: the windows follow once its
        // event is over. The grid is never rebuilt or refilled in the middle of
        // handling its own event (wxWidgets still works with its rows there).
        deferredNotice_ = notice;
        refreshDeferred_ = true;
        return;
    }
    // A change of a document in another tab (a value applied while the tab
    // changed, a script that names the document): the title of its page
    // follows; its canvas catches up when the tab is shown again.
    if (notice.document != nullptr) {
        EditorTab* own = tabForDocument(notice.document);
        if (own != nullptr && own->page != notebook_->GetCurrentPage()) {
            updateTabTitle(*own);
            return;
        }
    }
    EditorTab* tab = currentTab();
    if (tab == nullptr) {
        history_->setHistory(nullptr);
        return;
    }
    if (dragging_) {
        // during a drag only the picture follows; the trees are rebuilt when it ends
        tab->canvas->requestRefresh();
        properties_->refreshValues();
        return;
    }
    // The selection follows by identifiers: undo and redo may have put the
    // layers back as other objects, so the pointers of the tree nodes are not
    // read here, only the identifiers the nodes were created with.
    const LayerId layerId = tree_->selectedLayerId();
    const WidgetId widgetId = tree_->selectedWidgetId();
    // what the tree shows: a change of parameters or the saved flag leaves it as it is;
    // anything else rebuilds it (names, layers, the widgets of a layer)
    using Kind = ed::ChangeNotice::Kind;
    const bool rebuild = notice.kind != Kind::ParamsChanged && notice.kind != Kind::Saved;
    if (rebuild) refreshTree(*tab);
    if (rebuild) {
        repointCanvases(); // a layer added, removed or put back by undo moves the layers in memory
    } else if (Layer* layer = tab->doc->shownLayer != 0 ? definition_.findLayer(tab->doc->shownLayer) : nullptr; layer != nullptr) {
        showLayer(*tab, *layer);
    }
    if (rebuild) {
        if (layerId != 0 && definition_.findLayer(layerId) != nullptr) {
            Layer* layer = definition_.findLayer(layerId);
            if (widgetId != 0 && layer->findWidget(widgetId) != nullptr) tree_->selectWidget(*layer, layer->findWidget(widgetId));
            else tree_->selectLayer(*layer);
        } else {
            tree_->clearSelection(); // nothing is selected any more (or was): the panels empty
        }
    }
    updateTabTitle(*tab);
    updateWindowTitle();
    updateUndoTools();
    updateInfo(*tab);
    history_->setHistory(&tab->doc->history);
    // the rows of the shown widget or layer take the new values; the scroll and the selection of the grid stay
    properties_->refreshValues();
    tab->canvas->requestRefresh();
}

void EditorFrame::followDeferredChange()
{
    if (!refreshDeferred_) return;
    refreshDeferred_ = false;
    refreshAfterChange(deferredNotice_);
}

void EditorFrame::applySettings()
{
    // the script sandbox: the directories of the settings; without any, the
    // assets of the program and the source tree above it (the root of the toolkit)
    std::vector<std::filesystem::path> directories = settings_.scriptDirectories();
    const std::filesystem::path source = sourceRoot();
    if (directories.empty() && !source.empty() && source != appRoot()) {
        directories.push_back(appRoot());
        directories.push_back(source);
    }
    session_->setAllowedDirectories(directories);
    if (!script_) {
        script::Limits limits;
        limits.instructionLimit = settings_.script.instructionLimit;
        limits.timeLimitMs = settings_.script.timeLimitMs;
        limits.callTimeoutMs = settings_.script.callTimeoutMs;
        script_ = std::make_unique<script::ScriptRuntime>(registry_, *session_, *queue_, limits);
    } else {
        script::Limits limits = script_->limits();
        limits.instructionLimit = settings_.script.instructionLimit;
        limits.timeLimitMs = settings_.script.timeLimitMs;
        limits.callTimeoutMs = settings_.script.callTimeoutMs;
        script_->setLimits(limits);
    }
    // the server: restarted with the new settings
    stopServer();
    if (settings_.rpc.enabled) startServer();
}

void EditorFrame::startServer()
{
    if (server_ == nullptr) {
        server_ = std::make_unique<rpc::RpcServer>();
        api_ = std::make_unique<rpc::ApiDispatcher>(registry_, *session_, *queue_, script_.get());
    }
    api_->setCallTimeout(std::chrono::milliseconds(settings_.script.callTimeoutMs));
    server_->setHandler([this](const rpc::Request& request) { return (*api_)(request); });
    server_->setAuthToken(settings_.rpc.token);
    server_->setLogger([this](const std::string& line) { logger()->info("{}", line); });
    ed::Value info = ed::Value::object();
    info["name"] = "cxx661-editor";
    info["version"] = std::string(toolkitVersion());
    info["methods"] = api_->methods();
    server_->setInfo(info);
    std::string error;
    if (!server_->start(settings_.rpc.host, settings_.rpc.ports(), error)) {
        logger()->error("management server: {}", error);
        setStatusText("API: error", 4);
        showOutputPane();
        return;
    }
    session_->apiInfo.name = "cxx661-editor";
    session_->apiInfo.version = std::string(toolkitVersion());
    session_->apiInfo.url = server_->url();
    setStatusText("API: " + wxString::FromUTF8(server_->url()), 4);
    logger()->info("management server: {} (JSON-RPC 2.0 over HTTP; eval_script, hello, help, describe, screenshot)", server_->url());
    if (!settings_.rpc.token.empty()) logger()->info("management server: the token of the settings is required (Authorization: Bearer)");
}

void EditorFrame::stopServer()
{
    if (server_ != nullptr) server_->stop();
    if (session_ != nullptr) session_->apiInfo.url.clear();
    setStatusText("API: off", 4);
}

void EditorFrame::openSettings()
{
    SettingsDialog dialog(this, settings_, appRoot() / "tools" / "mcp-shim" / "mcp_shim.py");
    if (dialog.ShowModal() != wxID_OK) return;
    settings_ = dialog.settings();
    const std::filesystem::path file = settings_.file.empty() ? ed::AppSettings::defaultPath() : settings_.file;
    std::string error;
    if (!settings_.save(file, error)) {
        logger()->error("{}", error);
        wxMessageBox(wxString::FromUTF8(error), "Settings", wxOK | wxICON_ERROR, this);
    }
    settings_.file = file;
    applySettings();
}

void EditorFrame::runConsoleScript(const std::string& source)
{
    if (script_->busy()) {
        console_->appendLine("a script is still running: wait for its end", true);
        return;
    }
    console_->setBusy(true);
    script_->runAsync(source, "console", [this](const script::ScriptResult& result) {
        console_->setBusy(false);
        console_->appendResult(result);
        // the entry of the script and the document follow the change notices already
    });
}

void EditorFrame::smokeRpc()
{
    // the same way as the other self-checks: the lines go to the Output pane and to the standard output
    runSmoke("rpc", [this](const SmokeCheck& check) {
        const std::string host = settings_.rpc.host;
        const unsigned short port = server_->port();
        const ed::Value hello = rpcResult(host, port, "hello", ed::Value::object());
        check(at(hello, "ok") == true && at(at(hello, "data"), "name") == "cxx661-editor", "hello", hello);
        const ed::Value described = rpcResult(host, port, "describe", ed::object({{"name", "A661_PUSH_BUTON"}}));
        check(at(described, "ok") == false && suggestsContain(described, "A661_PUSH_BUTTON"), "describe with a typo suggests A661_PUSH_BUTTON", described);
        const ed::Value opened = rpcResult(host, port, "df.open", ed::object({{"path", "sampleFiles/ARINC_WidgetSet1.xml"}}));
        check(at(opened, "ok") == true, "df.open sampleFiles/ARINC_WidgetSet1.xml", opened);
        // the sample has layers of its own: the shown one is the target
        const std::string layer = std::to_string(at(at(opened, "data"), "shown_layer").get<std::int64_t>());
        const std::string source = "local r = widget.add{layer=" + layer + ", type=\"A661_PUSH_BUTTON\"}\n"
                                   "param.set{layer=" + layer + ", widget=r.data.id, name=\"LabelString\", value=\"SMOKE\"}\n"
                                   "print('added', r.data.id)\n"
                                   "return r.data.id";
        const ed::Value scripted = rpcResult(host, port, "eval_script", ed::object({{"source", source}}));
        check(at(scripted, "ok") == true && at(scripted, "history_entry") == 0, "eval_script adds a widget, changes a parameter, prints", scripted);
        const ed::Value undone = rpcResult(host, port, "eval_script", ed::object({{"source", "undo()"}}));
        check(at(undone, "ok") == true && at(undone, "log").size() > 0 && at(at(undone, "log").at(0), "kind") == "info", "undo", undone);
        const ed::Value redone = rpcResult(host, port, "eval_script", ed::object({{"source", "redo()"}}));
        check(at(redone, "ok") == true, "redo", redone);
        const ed::Value failed = rpcResult(host, port, "eval_script", ed::object({{"source", "widget.add{layer=" + layer + ", type=\"A661_POP_BUTON\"}"}}));
        check(at(failed, "ok") == false && at(failed, "code") == "NOT_FOUND" && suggestsContain(failed, "A661_PUSH_BUTTON") &&
                  ed::stringOr(failed, "hint", "").find("widgets.list") != std::string::npos,
              "an error carries the hint and the suggestion", failed);
        // the screenshot needs the main thread: the request waits for it
        const ed::Value shot = rpcResult(host, port, "screenshot", ed::object({{"layer", std::atoi(layer.c_str())}}));
        check(at(shot, "ok") == true && ed::stringOr(at(shot, "data"), "png_base64", "").size() > 100, "screenshot of the shown layer", withoutPicture(shot));
    });
}

/// Runs `checks` on a worker thread against the local server, logs every line
/// and ends with "smoke: <name> ok" (or FAILED) in the Output pane.
void EditorFrame::runSmoke(const char* name, std::function<void(const SmokeCheck&)> checks)
{
    if (server_ == nullptr || !server_->running()) {
        logger()->error("smoke: the management server did not start");
        setStatusText("smoke: FAILED");
        return;
    }
    const std::string host = settings_.rpc.host;
    const unsigned short port = server_->port();
    setStatusText(wxString::FromUTF8(std::string("smoke: ") + name + " running..."));
    std::thread worker([this, host, port, name = std::string(name), checks = std::move(checks)] {
        struct Shared {
            std::mutex mutex;
            bool all = true;
        };
        auto shared = std::make_shared<Shared>();
        SmokeCheck check = [this, shared, host, port](bool ok, const std::string& what, const ed::Value& result) {
            std::lock_guard<std::mutex> lock(shared->mutex);
            shared->all = shared->all && ok;
            const std::string line = what + (ok ? ": ok" : ": FAILED: " + ed::dump(result));
            // the lines go to the Output pane and to the standard output (a headless run reads them there)
            std::printf("smoke: %s\n", line.c_str());
            std::fflush(stdout);
            queue_->post([this, line, ok] {
                logger()->info("smoke: {}", line);
                if (!ok) logger()->error("smoke: FAILED: {}", line);
            });
        };
        checks(check);
        queue_->post([this, all = shared->all, name] {
            logger()->info("smoke: {} {}", name, all ? "ok" : "FAILED");
            setStatusText(wxString::FromUTF8("smoke: " + name + (all ? " ok" : " FAILED")));
            showOutputPane();
            if (!all) logger()->error("smoke: {} FAILED", name);
        });
        const std::string verdict = "smoke: " + name + (shared->all ? " ok" : " FAILED");
        std::printf("%s\n", verdict.c_str());
        std::fflush(stdout);
    });
    worker.detach();
}

void EditorFrame::smokeFeedback()
{
    runSmoke("feedback", [this](const SmokeCheck& check) {
        // the sample: the shown layer holds a push button (51) and a rectangle (5) with ColorIndex
        const ed::Value opened = rpcResult(settings_.rpc.host, server_->port(), "df.open", ed::object({{"path", "sampleFiles/ARINC_WidgetSet1.xml"}}));
        check(at(opened, "ok") == true, "df.open sampleFiles/ARINC_WidgetSet1.xml", opened);
        const std::string layer = std::to_string(at(at(opened, "data"), "shown_layer").get<std::int64_t>());
        const auto call = [this](const std::string& method, ed::Value params) { return rpcResult(settings_.rpc.host, server_->port(), method, std::move(params)); };
        const auto script = [&](const std::string& source, bool keepChanges = false) {
            ed::Value params = ed::object({{"source", source}});
            if (keepChanges) params["keep_changes"] = true;
            return call("eval_script", params);
        };
        const auto countWidgets = [&]() -> int {
            const ed::Value tree = call("widgets.tree", ed::object({{"layer", std::atoi(layer.c_str())}}));
            std::function<std::size_t(const ed::Value&)> walk = [&](const ed::Value& list) -> std::size_t {
                std::size_t count = 0;
                for (const ed::Value& w : list) count += 1 + walk(at(w, "children"));
                return count;
            };
            return static_cast<int>(walk(at(at(tree, "data"), "widgets")));
        };
        const int before = countWidgets();
        // 1. an error in the middle: the changes of the run go back, the history stays whole
        const std::string failing = "local r = widget.add{type=\"A661_PUSH_BUTTON\"}\n"
                                    "param.set{widget=r.data.id, name=\"LabelString\", value=\"X\"}\n"
                                    "widget.add{type=\"A661_POP_BUTON\"}";
        const ed::Value rolled = script(failing);
        check(at(rolled, "ok") == false && at(rolled, "rolled_back") == true && at(rolled, "undone").size() == 2 &&
                  at(rolled, "history_entry").is_null() && at(rolled, "code") == "NOT_FOUND" && suggestsContain(rolled, "A661_PUSH_BUTTON"),
              "a failed script is rolled back: rolled_back, undone, no history entry, code and suggest", rolled);
        const int afterRollback = countWidgets();
        check(afterRollback == before, "the widgets after the rollback: " + std::to_string(afterRollback) + " = " + std::to_string(before), rolled);
        // 2. keep_changes = true: the changes stay, the answer names the entry and undo()
        const ed::Value kept = script(failing, true);
        check(at(kept, "ok") == false && at(kept, "rolled_back") == false && at(kept, "history_entry").is_number_integer() &&
                  at(kept, "kept").size() == 2 && ed::stringOr(kept, "hint", "").find("undo() вернёт всё") != std::string::npos,
              "keep_changes keeps the changes: history_entry, kept, hint with undo()", kept);
        const ed::Value undone = script("undo()");
        check(at(undone, "ok") == true && countWidgets() == before, "undo() takes the kept changes back", undone);
        // 3. a field that does not exist: the same fields as a command error
        const ed::Value nilField = script("local r = widgets.get{widget=51}\nreturn r");
        check(at(nilField, "ok") == false && at(nilField, "code") == "RUNTIME" && suggestsContain(nilField, "widget.get") &&
                  ed::stringOr(nilField, "hint", "").find("widget.get") != std::string::npos && at(nilField, "instructions").get<std::int64_t>() > 0,
              "a nil field answers code, hint and suggest (widgets.get -> widget.get); instructions counted", nilField);
        // 4. the wrong key of a table: a warning when it works, a hint with the keys when it fails
        const ed::Value wrongKey = script("local r = df.current()\nlocal x = r.data.layer\nreturn x");
        bool warned = false;
        for (const ed::Value& w : at(wrongKey, "warnings")) {
            if (ed::stringOr(w, "param", "") == "layer" && ed::stringOr(w, "message", "").find("нет ключа") != std::string::npos) warned = true;
        }
        check(at(wrongKey, "ok") == true && warned, "a missing key read comes in warnings", wrongKey);
        const ed::Value nilKey = script("local r = df.current()\nlocal x = r.data.layer\nreturn x.y");
        check(at(nilKey, "ok") == false && ed::stringOr(nilKey, "hint", "").find("нет ключа 'layer'") != std::string::npos &&
                  suggestsContain(nilKey, "shown_layer"),
              "the wrong key of a table: the hint lists the keys", nilKey);
        // 5. the wrong number of arguments
        const ed::Value argCount = script("undo(1, 2, 3)");
        check(at(argCount, "ok") == false && at(argCount, "code") == "BAD_PARAM" && ed::stringOr(argCount, "hint", "").find("сигнатура") != std::string::npos,
              "a wrong number of arguments answers the signature", argCount);
        // 6. a rectangle at a scale: the size is exactly width·scale x height·scale
        const ed::Value shot = call("screenshot", ed::object({{"layer", std::atoi(layer.c_str())}, {"rect", ed::JsonArray{0, 0, 4000, 2500}}, {"scale", 0.3}}));
        check(at(shot, "ok") == true && at(at(shot, "data"), "width") == 1200 && at(at(shot, "data"), "height") == 750 &&
                  ed::stringOr(at(shot, "data"), "png_base64", "").size() > 1000,
              "screenshot{rect=[0,0,4000,2500], scale=0.3} is 1200 x 750", withoutPicture(shot));
        // the pixels: the push button (51) and its label are drawn there, the picture is not blank
        const std::optional<wxImage> picture = screenshotImage(shot);
        const PictureStats stats = picture.has_value() ? pictureStats(*picture) : PictureStats{};
        check(stats.dark >= 2000 && stats.light * 2 >= stats.total,
              "the rectangle shows the button: " + std::to_string(stats.dark) + " dark pixels (label, frames) on " +
                  std::to_string(stats.light) + " background pixels of " + std::to_string(stats.total),
              withoutPicture(shot));
        // the picture lies next to the window screenshot (shots/feedback-rect.png): look at it by eye
        if (picture.has_value() && startup().screenshotMode()) {
            std::filesystem::path file = startup().screenshot;
            file.replace_filename(file.stem().string() + "-rect.png");
            if (!picture->SaveFile(wxString::FromUTF8(file.string()), wxBITMAP_TYPE_PNG)) {
                logger()->warn("smoke: the rectangle picture was not saved to {}", file.string());
            }
        }
        // 7. the colour by name
        const ed::Value colors = call("describe", ed::object({{"name", "colors"}}));
        check(at(colors, "ok") == true && at(at(colors, "data"), "kind") == "table" && at(at(colors, "data"), "count").get<int>() >= 8, "describe(\"colors\") is the colour table", colors);
        const ed::Value colored = call("param.set", ed::object({{"widget", 5}, {"name", "ColorIndex"}, {"value", "blue"}}));
        check(at(colored, "ok") == true && at(at(at(colored, "data"), "resolved"), "index") == 9 && at(at(at(colored, "data"), "resolved"), "name") == "blue",
              "param.set ColorIndex = \"blue\" resolves to index 9", colored);
        const ed::Value listed = call("params.list", ed::object({{"widget", 5}}));
        bool bothForms = false;
        for (const ed::Value& p : at(at(listed, "data"), "params")) {
            if (ed::stringOr(p, "name", "") == "ColorIndex" && at(p, "value") == 9 && at(at(p, "resolved"), "name") == "blue") bothForms = true;
        }
        check(at(listed, "ok") == true && bothForms, "params.list returns the index and the name of the colour", listed);
        const ed::Value wrongColor = call("param.set", ed::object({{"widget", 5}, {"name", "ColorIndex"}, {"value", "yelow"}}));
        check(at(wrongColor, "ok") == false && suggestsContain(wrongColor, "yellow") && ed::stringOr(wrongColor, "hint", "").find("colors") != std::string::npos,
              "an unknown colour name gets the close names", wrongColor);
        // 8. describe names the keys of data
        const ed::Value described = call("describe", ed::object({{"name", "layers.list"}}));
        bool layersKey = false;
        for (const ed::Value& k : at(at(described, "data"), "data")) {
            if (ed::stringOr(k, "name", "") == "layers" && ed::stringOr(k, "type", "") == "array") layersKey = true;
        }
        check(at(described, "ok") == true && layersKey, "describe(\"layers.list\") lists data.layers as an array", described);
        // 9. x/y for a type without PosX: a warning, not silence
        const ed::Value line = call("widget.add", ed::object({{"type", "A661_GP_LINE"}, {"x", 100}, {"y", 200}}));
        bool positionWarning = false;
        for (const ed::Value& w : at(line, "warnings")) {
            if (ed::stringOr(w, "param", "") == "x" && ed::stringOr(w, "correct", "") == "PosXStart") positionWarning = true;
        }
        check(at(line, "ok") == true && positionWarning, "x/y for A661_GP_LINE come in warnings with the correct name", line);
        script("undo()");
    });
}

// ---------------------------------------------------------------------------
// self-checks
// ---------------------------------------------------------------------------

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
    // the standard output too: a run without a screen reads the verdict there
    const bool ok = roundTrip && withoutEntry && reset;
    std::printf("smoke: layout restored: documents shown after a round trip=%s, without an entry=%s, after a reset=%s\n",
                roundTrip ? "true" : "false", withoutEntry ? "true" : "false", reset ? "true" : "false");
    std::printf("smoke: layout %s\n", ok ? "ok" : "FAILED");
    std::fflush(stdout);
    setStatusText(ok ? "smoke: layout ok" : "smoke: LAYOUT BROKEN");
}

void EditorFrame::smokeEdit()
{
    newDefinition();
    EditorTab* tab = currentTab();
    if (tab == nullptr || tab->doc->layerIds.empty()) return;
    Layer* layer = definition_.findLayer(*tab->doc->layerIds.begin());
    if (layer == nullptr) return;
    // the new layer holds one panel (ID 1); the widgets created here get IDs 2, 3, 4, 5
    const WidgetId buttonId = createWidget(*tab, *layer, nullptr, nullptr, 0, "A661_PUSH_BUTTON");
    Widget* button = layer->findWidget(buttonId);
    if (button == nullptr) return;
    tree_->selectWidget(*layer, button);
    std::string error;
    if (!onPropertyEdited(button, "LabelString", "SMOKE", error)) logger()->error("smoke: edit: LabelString was refused: {}", error);
    if (!onPropertyEdited(button, "PosX", "2500", error)) logger()->error("smoke: edit: PosX was refused: {}", error);
    onDragStarted(*tab, *layer, *button);
    onDragged(*tab, *layer, *button, 2000, 3000);
    onDragEnded(*tab, *layer, *button);
    layer = definition_.findLayer(layer->id);
    button = layer->findWidget(buttonId);
    if (button == nullptr) return;
    undo(*tab);
    redo(*tab);
    button = layer->findWidget(buttonId);
    createWidget(*tab, *layer, nullptr, button, 2, "A661_LABEL");
    createWidget(*tab, *layer, nullptr, nullptr, 0, "A661_PANEL");
    if (Widget* panel = layer->findWidget(4); panel != nullptr) {
        createWidget(*tab, *layer, panel, nullptr, 0, "A661_CHECK_BUTTON");
    }
    if (Widget* label = layer->findWidget(3); label != nullptr) {
        tree_->selectWidget(*layer, label);
        deleteSelection();
    }
    button = layer->findWidget(buttonId);
    tree_->selectWidget(*layer, button);
    tab->canvas->nudgeHighlighted(100, 0);
    undo(*tab);
    button = layer->findWidget(buttonId);
    logger()->info("smoke: history={} can_undo={} can_redo={} PosX={} PosY={} label={}", tab->doc->history.size(),
                   tab->doc->history.canUndo(), tab->doc->history.canRedo(), button->posX(), button->posY(), widgetName(*button));
    setStatusText("smoke: edits applied");
}

namespace {

/// Puts `text` into the editor of the selected row the way the keyboard does;
/// with `enter` the value is committed the way Enter commits it. False when
/// the row has no text editor.
bool typeInGrid(wxPropertyGrid* grid, const std::string& text, bool enter)
{
    wxTextCtrl* editor = grid->GetEditorTextCtrl();
    if (editor == nullptr) return false;
    editor->ChangeValue(wxString::FromUTF8(text));
    wxCommandEvent typed(wxEVT_TEXT, editor->GetId());
    typed.SetEventObject(editor);
    typed.SetString(editor->GetValue());
    editor->GetEventHandler()->ProcessEvent(typed);
    if (!enter) return true;
    wxCommandEvent committed(wxEVT_TEXT_ENTER, editor->GetId());
    committed.SetEventObject(editor);
    committed.SetString(editor->GetValue());
    editor->GetEventHandler()->ProcessEvent(committed);
    return true;
}

/// Counts of a self-check of the grid: every line goes to the standard output and the Output pane.
struct GridCheck {
    explicit GridCheck(const char* checkName = "grid") : name(checkName) {}
    int failed{0};
    void operator()(bool ok, const std::string& what)
    {
        const std::string line = what + (ok ? ": ok" : ": FAILED");
        std::printf("smoke: %s: %s\n", name, line.c_str());
        std::fflush(stdout);
        if (ok) logger()->info("smoke: {}: {}", name, line);
        else logger()->error("smoke: {}: FAILED: {}", name, what);
        if (!ok) ++failed;
    }
    /// "smoke: <name> ok" or "smoke: <name> FAILED (n)".
    std::string verdict() const
    {
        return std::string("smoke: ") + name + (failed == 0 ? " ok" : " FAILED (" + std::to_string(failed) + ")");
    }
    const char* name;
};

#if defined(__WXGTK__)

/// The GDK window of a window of the editor: the place the display delivers its events to.
/// Null when the window is not shown yet.
GdkWindow* gdkWindowOf(const wxWindow* window)
{
    // The events of a wx window go to its "connect" widget (the surface inside a
    // scrolled window, the entry of a text control), not to the frame widget.
    GtkWidget* widget = window != nullptr ? static_cast<const wxWindowGTK*>(window)->GetConnectWidget() : nullptr;
    return widget != nullptr && gtk_widget_get_realized(widget) ? gtk_widget_get_window(widget) : nullptr;
}

/// The keyboard of the display, else its pointer: the device the handed events name.
GdkDevice* gdkKeyboard()
{
    GdkDisplay* display = gdk_display_get_default();
    GdkSeat* seat = display != nullptr ? gdk_display_get_default_seat(display) : nullptr;
    GdkDevice* keyboard = seat != nullptr ? gdk_seat_get_keyboard(seat) : nullptr;
    return keyboard != nullptr ? keyboard : (seat != nullptr ? gdk_seat_get_pointer(seat) : nullptr);
}

constexpr const char* const kHandedEvents = nullptr; // here the clicks and the keys can be handed

/// An event of the display built by hand and handed to GTK.
class FedEvent final {
public:
    FedEvent(GdkEventType type, GdkWindow* window) : event_(static_cast<GdkEvent*>(gdk_event_new(type)))
    {
        event_->any.window = static_cast<GdkWindow*>(g_object_ref(window));
        event_->any.send_event = TRUE;
        if (GdkDevice* device = gdkKeyboard(); device != nullptr) {
            gdk_event_set_device(event_, device);
            gdk_event_set_source_device(event_, device);
        }
    }
    ~FedEvent() { gdk_event_free(event_); }
    FedEvent(const FedEvent&) = delete;
    FedEvent& operator=(const FedEvent&) = delete;
    [[nodiscard]] GdkEvent* get() const { return event_; }

private:
    GdkEvent* event_;
};

/// Hands a key press to a window the way the display does: GTK passes it to wx and to the control
/// (an accelerator of the menu runs as from the keyboard). Nothing reaches the real keyboard.
bool feedKey(wxWindow* target, guint keyval, guint state = 0)
{
    // The display delivers a key to the window that has the keyboard focus, the
    // top-level one; GTK hands it to the widget with the focus inside.
    GtkWidget* widget = static_cast<GtkWidget*>(target->GetHandle());
    GtkWidget* toplevel = widget != nullptr ? gtk_widget_get_toplevel(widget) : nullptr;
    GdkWindow* window = toplevel != nullptr && gtk_widget_get_realized(toplevel) ? gtk_widget_get_window(toplevel) : nullptr;
    if (window == nullptr) return false;
    FedEvent fed(GDK_KEY_PRESS, window);
    GdkEventKey* key = &fed.get()->key;
    key->time = GDK_CURRENT_TIME;
    key->state = static_cast<GdkModifierType>(state);
    key->keyval = keyval;
    key->length = 0;
    key->string = nullptr;
    key->group = 0;
    key->is_modifier = 0;
    // the code of the key on the keymap of the display (wx reads the layout through it)
    if (GdkKeymap* map = gdk_keymap_get_for_display(gdk_window_get_display(window)); map != nullptr) {
        GdkKeymapKey* keys = nullptr;
        gint count = 0;
        if (gdk_keymap_get_entries_for_keyval(map, keyval, &keys, &count) && count > 0) {
            key->hardware_keycode = keys[0].keycode;
            key->group = keys[0].group;
        }
        g_free(keys);
    }
    gtk_main_do_event(fed.get());
    return true;
}

/// Hands a click of the left button to a window at a client point: the press, then the release.

bool feedClick(wxWindow* target, const wxPoint& point)
{
    GdkWindow* window = gdkWindowOf(target);
    if (window == nullptr) return false;
    for (const GdkEventType type : {GDK_BUTTON_PRESS, GDK_BUTTON_RELEASE}) {
        FedEvent fed(type, window);
        GdkEventButton* button = &fed.get()->button;
        button->time = GDK_CURRENT_TIME;
        button->x = point.x;
        button->y = point.y;
        button->axes = nullptr;
        button->state = type == GDK_BUTTON_RELEASE ? GDK_BUTTON1_MASK : static_cast<GdkModifierType>(0);
        button->button = 1;
        gtk_main_do_event(fed.get());
    }
    return true;
}

/// Whether the keys of the display reach this widget: it has the keyboard focus of its window.
bool keysReach(const wxWindow* target)
{
    GtkWidget* widget = target != nullptr ? static_cast<GtkWidget*>(target->GetHandle()) : nullptr;
    GtkWidget* toplevel = widget != nullptr ? gtk_widget_get_toplevel(widget) : nullptr;
    return toplevel != nullptr && GTK_IS_WINDOW(toplevel) && gtk_window_get_focus(GTK_WINDOW(toplevel)) == widget;
}

/// Types `text` into the editor key by key, Enter at the end when `enter`. Empty when the editor
/// holds the text, else what went wrong on the way.
std::string typeKeys(wxTextCtrl* editor, const std::string& text, bool enter)
{
    if (!keysReach(editor)) return "the keyboard focus is not on the editor";
    for (const char c : text) {
        if (!feedKey(editor, static_cast<guint>(static_cast<unsigned char>(c)))) return "the window is not shown";
    }
    if (enter && !feedKey(editor, GDK_KEY_Return)) return "the window is not shown";
    const std::string held = std::string(editor->GetValue().utf8_str());
    return held == text ? std::string() : "the editor holds '" + held + "' instead";
}

/// Client point of the value cell of a row of the grid (the middle of the row in the column of the
/// values). False when the row is not in view.
bool valueCellPoint(wxPropertyGrid* grid, wxPGProperty* prop, wxPoint& point)
{
    grid->EnsureVisible(prop); // the person scrolls the row into view first
    const wxSize size = grid->GetClientSize();
    const int x = (grid->GetSplitterPosition() + size.GetWidth()) / 2;
    for (int y = grid->GetRowHeight() / 2; y < size.GetHeight(); y += grid->GetRowHeight()) {
        const wxPropertyGridHitTestResult hit = grid->HitTest(wxPoint(x, y));
        if (hit.GetProperty() == prop && hit.GetColumn() == 1) {
            point = wxPoint(x, y);
            return true;
        }
    }
    return false;
}

/// The bounds of the pixels of a colour of a picture (each channel within `tolerance`); an empty
/// rectangle when the picture has no such pixel.
wxRect colourBounds(const wxImage& picture, const wxColour& colour, int tolerance)
{
    wxRect bounds;
    const unsigned char* rgb = picture.GetData();
    for (int y = 0; y < picture.GetHeight(); ++y) {
        for (int x = 0; x < picture.GetWidth(); ++x, rgb += 3) {
            if (std::abs(rgb[0] - colour.Red()) > tolerance || std::abs(rgb[1] - colour.Green()) > tolerance ||
                std::abs(rgb[2] - colour.Blue()) > tolerance) {
                continue;
            }
            bounds = bounds.IsEmpty() ? wxRect(x, y, 1, 1) : bounds.Union(wxRect(x, y, 1, 1));
        }
    }
    return bounds;
}

#else
// elsewhere the self-check of the keys reports what it cannot do (the values are the ones of GDK)
constexpr const char* const kHandedEvents = "clicks and keys are handed to the widgets only through GTK";
constexpr unsigned int GDK_KEY_Return = 0xFF0D;
constexpr unsigned int GDK_KEY_s = 0x73;
constexpr unsigned int GDK_CONTROL_MASK = 1U << 2;
bool feedKey(wxWindow*, unsigned int, unsigned int = 0) { return false; }
bool feedClick(wxWindow*, const wxPoint&) { return false; }
bool valueCellPoint(wxPropertyGrid*, wxPGProperty*, wxPoint&) { return false; }
std::string typeKeys(wxTextCtrl*, const std::string&, bool) { return "keys are not handed on this platform"; }
wxRect colourBounds(const wxImage&, const wxColour&, int) { return wxRect(); }
#endif

} // namespace

void EditorFrame::smokeGrid()
{
    auto check = std::make_shared<GridCheck>();
    openFile(appRoot() / "sampleFiles" / "ARINC_WidgetSet1.xml");
    EditorTab* tab = currentTab();
    Layer* layer = tab != nullptr && tab->doc->shownLayer != 0 ? definition_.findLayer(tab->doc->shownLayer) : nullptr;
    if (tab == nullptr || layer == nullptr) {
        (*check)(false, "the sample opens and shows its layer");
        return;
    }
    const LayerId layerId = layer->id;
    const std::size_t historyBefore = tab->doc->history.size();
    wxPropertyGrid* grid = properties_->grid();
    // Dark pixels of a forced frame of a canvas: the text and frames of the widgets drawn on it.
    const auto darkPixels = [](LayerCanvas* canvas) -> long long {
        const wxImage image = canvas->captureImage();
        if (!image.IsOk()) return -1;
        return pictureStats(image).dark;
    };

    // --- the layer: its rows take an edit (Name, AppliID, Width, Height, ContextNumber) ---
    tree_->selectLayer(*layer);
    wxPGProperty* width = grid->GetPropertyByName("Width");
    (*check)(width != nullptr && !width->HasFlag(wxPGFlags::ReadOnly),
             std::string("the rows of a layer are editable (rows ") + std::to_string(grid->GetRoot()->GetChildCount()) + ", shown layer " +
                 (properties_->layer() != nullptr ? std::to_string(properties_->layer()->id) : "none") + ", widget " +
                 (properties_->widget() != nullptr ? std::to_string(properties_->widget()->id) : "none") + ")");
    grid->SelectProperty(width, false); // opens the editor, as a click on the value does
    (*check)(typeInGrid(grid, "8000", true), "Width gets a text editor");
    (*check)(definition_.findLayer(layerId) != nullptr && definition_.findLayer(layerId)->width == 8000, "Width = 8000 with Enter: the layer is 8000 wide");
    (*check)(propertyText(grid->GetPropertyByName("Width")) == "8000", "the row Width shows 8000");
    grid->SelectProperty(width, false);
    typeInGrid(grid, "0", true);
    (*check)(definition_.findLayer(layerId)->width == 8000, "Width = 0 is refused: the layer stays 8000 wide");
    (*check)(propertyText(grid->GetPropertyByName("Width")) == "8000" && grid->GetPropertyTextColour(width) == theme::error(),
             "the refused row shows the old value again and is marked");
    (*check)(statusText().StartsWith("Not applied:"), "the status bar names the refusal: " + std::string(statusText().utf8_str()));
    grid->SelectProperty(width, false);
    typeInGrid(grid, "wide", true);
    (*check)(definition_.findLayer(layerId)->width == 8000 && propertyText(grid->GetPropertyByName("Width")) == "8000", "Width = \"wide\" is refused");
    // `layer` is the model object: its name changes in place, the expected one is taken first
    const std::string renamed = layer->name + "2";
    wxPGProperty* layerName = grid->GetPropertyByName("Name");
    grid->SelectProperty(layerName, false);
    typeInGrid(grid, renamed, true);
    (*check)(definition_.findLayer(layerId)->name == renamed, "the name of the layer changes through its row");

    // --- a widget: the value applies at once, the grid keeps its rows and the selection ---
    const Widget* button = nullptr;
    const Widget* other = nullptr;
    layer = definition_.findLayer(layerId);
    // the rows exist for every parameter of the type, set in the file or not;
    // the buttons of the sample sit inside a panel, the walk goes through containers
    layer->walkWidgets([&](Widget& candidate) {
        if (candidate.type != "A661_PUSH_BUTTON") return true;
        if (button == nullptr) button = &candidate;
        else other = &candidate;
        return other == nullptr;
    });
    (*check)(button != nullptr, "the sample has a push button with PosX and LabelString");
    if (button == nullptr) return;
    const WidgetId buttonId = button->id;
    const std::string oldLabel = button->text("LabelString");
    tree_->selectWidget(*layer, button);
    wxPGProperty* posX = grid->GetPropertyByName("PosX");
    grid->SelectProperty(posX, false);
    typeInGrid(grid, "4321", true);
    Widget* edited = definition_.findLayer(layerId)->findWidget(buttonId);
    (*check)(edited->posX() == 4321, "PosX = 4321 with Enter: the widget stands at 4321");
    (*check)(grid->GetPropertyByName("PosX") == posX && grid->GetSelection() == posX, "the grid kept its rows and the selection");

    // typed without Enter, then the selection moves elsewhere: the value is applied, not lost
    wxPGProperty* label = grid->GetPropertyByName("LabelString");
    grid->SelectProperty(label, false);
    typeInGrid(grid, "GRID", false);
    (*check)(edited->text("LabelString") == oldLabel, "a value typed without Enter is not applied yet");
    if (other != nullptr) tree_->selectWidget(*layer, other);
    else tree_->selectLayer(*layer);
    (*check)(edited->text("LabelString") == "GRID", "the selection moved: the typed value applies (LabelString = GRID)");
    (*check)(other == nullptr || properties_->widget() == other, "the grid shows the element selected meanwhile");

    // back to the button: a refused value returns to the old one; the name changes through its row
    tree_->selectWidget(*layer, edited);
    posX = grid->GetPropertyByName("PosX");
    grid->SelectProperty(posX, false);
    typeInGrid(grid, "twelve", true);
    (*check)(edited->posX() == 4321 && propertyText(grid->GetPropertyByName("PosX")) == "4321", "PosX = \"twelve\" is refused: 4321 stays");
    wxPGProperty* name = grid->GetPropertyByName("Name");
    grid->SelectProperty(name, false);
    typeInGrid(grid, "Renamed", true);
    (*check)(edited->name == "Renamed" && tree_->selectedWidget() == edited, "the name of the widget changes through its row, the selection stays");
    grid->SelectProperty(name, false);
    typeInGrid(grid, "", true);
    (*check)(edited->name == "Renamed" && propertyText(grid->GetPropertyByName("Name")) == "Renamed", "an empty name is refused");

    // keys typed in the grid's editor belong to the editor: Delete must not remove the widget
    grid->SelectProperty(name, false);
    if (grid->GetEditorTextCtrl() != nullptr) grid->GetEditorTextCtrl()->SetFocus();
    if (focusIsInside(properties_)) {
        wxKeyEvent del(wxEVT_KEY_DOWN);
        del.m_keyCode = WXK_DELETE;
        HandleWindowEvent(del);
        (*check)(definition_.findLayer(layerId) != nullptr && definition_.findLayer(layerId)->findWidget(buttonId) != nullptr,
                 "Delete pressed in the property grid keeps the widget");
    } else {
        logger()->info("smoke: grid: the check of Delete needs the keyboard focus: skipped (a run without focus)");
    }

    // typed without Enter, then Undo: the typed value is the last change, and Undo takes it back.
    // Undo may put the layers back as other objects: the widget is found again by its identifier.
    posX = grid->GetPropertyByName("PosX");
    grid->SelectProperty(posX, false);
    typeInGrid(grid, "5000", false);
    const LayerId undoLayerId = tab->doc->shownLayer;
    undo(*tab);
    layer = definition_.findLayer(undoLayerId);
    Widget* afterUndo = layer != nullptr ? layer->findWidget(buttonId) : nullptr;
    (*check)(afterUndo != nullptr && afterUndo->posX() == 4321 && tab->doc->history.canRedo(),
             "Undo right after typing takes the typed value back: PosX is 4321 again");

    // A second document in another tab, then Redo in the first: the layers
    // move in memory, and every canvas must point at its own layer again. A
    // frame is forced on both canvases: a stale pointer would crash here.
    newDefinition();
    EditorTab* second = currentTab();
    const int firstIndex = notebook_->GetPageIndex(tab->page);
    if (firstIndex != wxNOT_FOUND) notebook_->SetSelection(static_cast<std::size_t>(firstIndex));
    activateTab(tab);
    // commands name no document: they act on the shown tab, not on the document opened last
    (*check)(session_->current() == tab->doc && second != nullptr && session_->current() != second->doc, "the shown tab is the current document of the commands");
    if (Layer* first = definition_.findLayer(undoLayerId); first != nullptr) tree_->selectWidget(*first, first->findWidget(buttonId));
    redo(*tab);
    // the layer put back by redo draws as before: its widgets are on the canvas
    (*check)(darkPixels(tab->canvas) >= 2000, "after redo the canvas still shows the widgets: " + std::to_string(darkPixels(tab->canvas)) + " dark pixels");
    const bool frames = tab->canvas->captureImage().IsOk() && (second == nullptr || second->canvas->captureImage().IsOk());
    (*check)(frames && second != nullptr && second->doc->shownLayer != tab->doc->shownLayer,
             "two documents: both canvases draw after redo moved the layers in memory");

    // The windows follow these edits once the events of the grid are over (deferred): the
    // remaining checks run after those updates. Six changes touched the document: Width,
    // the name of the layer, PosX, LabelString, the name of the widget, the typed PosX (undone).
    CallAfter([this, check, tab, layerId, buttonId, historyBefore] {
        Layer* layer = definition_.findLayer(layerId);
        Widget* edited = layer != nullptr ? layer->findWidget(buttonId) : nullptr;
        const std::string size = std::to_string(layer != nullptr ? layer->width : 0);
        (*check)(layer != nullptr && layer->width == 8000 && tab->info->GetLabel().Contains(size + " x "), "the strip of the canvas shows the new size of the layer");
        (*check)(edited != nullptr && edited->name == "Renamed" && edited->posX() == 5000 && edited->text("LabelString") == "GRID" && !tab->doc->history.canRedo(),
                 "the edits hold after the redo: name, LabelString, PosX back at 5000");
        (*check)(tree_->selectedWidget() == edited && properties_->widget() == edited, "the tree and the grid still show the widget");
        (*check)(tree_->selectedText() == "Renamed", "the tree shows the new name of the widget: " + std::string(tree_->selectedText().utf8_str()));
        (*check)(tab->doc->history.size() == historyBefore + 6, "the history has an entry per change: " + std::to_string(tab->doc->history.size()) + " (was " +
                                                                   std::to_string(historyBefore) + ")");
        (*check)(!refreshDeferred_, "no update of the windows is left pending");
        wxWindow* manager = properties_->grid()->GetParent();
        const wxSize pane = manager->GetParent()->GetClientSize();
        const wxRect place = manager->GetRect();
        (*check)(place.GetWidth() == pane.GetWidth() && place.GetBottom() >= pane.GetHeight() - 1,
                 "the grid fills the Properties pane: grid " + std::to_string(place.GetWidth()) + " x " + std::to_string(place.GetHeight()) + " in " +
                     std::to_string(pane.GetWidth()) + " x " + std::to_string(pane.GetHeight()));
        int boxes = 0;
        for (wxWindow* child : manager->GetChildren()) boxes += wxDynamicCast(child, wxStaticText) != nullptr ? 1 : 0;
        (*check)(boxes == 0, "no description box takes room under the rows");
        (*check)(properties_->grid()->GetClientSize().GetHeight() >= 100, "the rows have room: " + std::to_string(properties_->grid()->GetClientSize().GetHeight()) + " pixels");
        const std::string verdict = check->verdict();
        std::printf("%s\n", verdict.c_str());
        std::fflush(stdout);
        if (check->failed == 0) logger()->info("{}", verdict);
        else logger()->error("{}", verdict);
        setStatusText(wxString::FromUTF8(verdict));
    });
}

void EditorFrame::smokeKeys()
{
    // The scenario of the person: a new Definition File, a new push button, then
    // SizeX, SizeY, PosX and PosY in the Properties pane, another element and the
    // button again. The clicks and the keys are handed to the widgets through GTK,
    // as the ones of the mouse and the keyboard arrive: a click on a value opens
    // the editor with its text selected, the typed digits replace it. Nothing
    // reaches the real display.
    auto check = std::make_shared<GridCheck>("keys");
    openFile(appRoot() / "sampleFiles" / "ARINC_WidgetSet1.xml"); // the first tab: the switch of a tab needs two documents
    newDefinition();
    EditorTab* tab = currentTab();
    const LayerId layerId = tab != nullptr ? tab->doc->shownLayer : 0;
    if (tab == nullptr || layerId == 0 || definition_.findLayer(layerId) == nullptr) {
        (*check)(false, "a new Definition File shows its layer");
        return;
    }
    // the layer of the first tab (the sample): the pane of the properties shows it after the switch of the tab
    const EditorTab* sample = tabForPage(notebook_->GetPage(0));
    const LayerId sampleLayer = sample != nullptr && sample != tab ? sample->doc->shownLayer : 0;
    Layer* layer = definition_.findLayer(layerId);
    // the panel a new layer starts with: the "other element" of the selection
    WidgetId panelId = 0;
    for (const Widget& widget : layer->widgets) {
        if (widget.type == "A661_PANEL") panelId = widget.id;
    }
    const WidgetId buttonId = createWidget(*tab, *layer, nullptr, nullptr, 0, "A661_PUSH_BUTTON");

    // The button is found again by its identifiers: undo, redo or a new document may move the layers in memory.
    struct Geometry {
        std::int64_t x{0}, y{0}, w{0}, h{0};
    };
    const auto geometry = [this, layerId, buttonId] {
        const Layer* owner = definition_.findLayer(layerId);
        const Widget* widget = owner != nullptr ? owner->findWidget(buttonId) : nullptr;
        return widget != nullptr ? Geometry{widget->posX(), widget->posY(), widget->sizeX(), widget->sizeY()} : Geometry{};
    };
    const auto described = [geometry] {
        const Geometry g = geometry();
        return std::to_string(g.x) + ", " + std::to_string(g.y) + ", " + std::to_string(g.w) + " x " + std::to_string(g.h);
    };
    // the value of a row in the model: PosX, PosY, SizeX or SizeY
    const auto valueOf = [geometry](const char* row) {
        const Geometry g = geometry();
        if (std::string_view(row) == "PosX") return g.x;
        if (std::string_view(row) == "PosY") return g.y;
        if (std::string_view(row) == "SizeX") return g.w;
        return g.h;
    };
    const auto rowText = [this](const char* row) { return propertyText(properties_->grid()->GetPropertyByName(wxString::FromUTF8(row))); };
    const auto shownWidget = [this] { return properties_->widget() != nullptr ? properties_->widget()->id : WidgetId{0}; };
    const auto select = [this, layerId](WidgetId id) {
        if (Layer* owner = definition_.findLayer(layerId); owner != nullptr && id != 0 && owner->findWidget(id) != nullptr) {
            tree_->selectWidget(*owner, owner->findWidget(id));
        }
    };
    // A click on the value of a row opens its editor; the text goes there key by key, with Enter
    // at the end unless the person leaves the row without it. Empty when all went well, else what did not.
    const auto typeInto = [this](const char* row, const std::string& text, bool enter) -> std::string {
        if (kHandedEvents != nullptr) return kHandedEvents;
        wxPropertyGrid* grid = properties_->grid();
        wxPGProperty* prop = grid->GetPropertyByName(wxString::FromUTF8(row));
        wxPoint point;
        if (prop == nullptr || !valueCellPoint(grid, prop, point)) return "the row is not in view";
        if (!feedClick(grid, point)) return "the grid is not shown";
        wxTextCtrl* editor = grid->GetEditorTextCtrl();
        if (editor == nullptr || grid->GetSelection() != prop) {
            return "the click did not open the editor of the row at " + std::to_string(point.x) + "," + std::to_string(point.y) + " of " +
                   std::to_string(grid->GetClientSize().GetWidth()) + " x " + std::to_string(grid->GetClientSize().GetHeight()) + "; selected: " +
                   (grid->GetSelection() != nullptr ? std::string(grid->GetSelection()->GetName().utf8_str()) : std::string("nothing"));
        }
        return typeKeys(editor, text, enter);
    };
    const auto rows = [rowText] {
        return std::string("PosX ") + rowText("PosX") + ", PosY " + rowText("PosY") + ", SizeX " + rowText("SizeX") + ", SizeY " + rowText("SizeY");
    };

    (*check)(buttonId != 0 && shownWidget() == buttonId && rowText("SizeX") == "1000",
             std::string("the new push button is selected: its rows are in the Properties pane (") + rows() + ")");
    if (buttonId == 0 || panelId == 0) return;

    // --- SizeX, SizeY, PosX, PosY: a click, the digits, Enter ---
    const struct {
        const char* row;
        const char* text;
    } edits[] = {{"SizeX", "3000"}, {"SizeY", "2000"}, {"PosX", "1500"}, {"PosY", "2500"}};
    for (const auto& edit : edits) {
        const std::string trouble = typeInto(edit.row, edit.text, true);
        (*check)(trouble.empty() && valueOf(edit.row) == std::atoll(edit.text) && rowText(edit.row) == edit.text,
                 std::string(edit.row) + " = " + edit.text + " (a click, the digits, Enter): the button holds " +
                     std::to_string(valueOf(edit.row)) + ", the row shows " + rowText(edit.row) + (trouble.empty() ? "" : "; " + trouble));
    }
    (*check)(geometry().x == 1500 && geometry().y == 2500 && geometry().w == 3000 && geometry().h == 2000,
             std::string("the button stands at ") + described());

    // --- another element, then the button again: the rows show the new values ---
    select(panelId);
    (*check)(shownWidget() == panelId, "the Panel is selected: its rows replace the ones of the button");
    select(buttonId);
    (*check)(shownWidget() == buttonId && rowText("SizeX") == "3000" && rowText("SizeY") == "2000" && rowText("PosX") == "1500" &&
                 rowText("PosY") == "2500",
             std::string("the button again: the rows show ") + rows());

    // --- a value typed without Enter applies when the selection moves ---
    const std::string typed = typeInto("SizeX", "3333", false);
    (*check)(typed.empty() && geometry().w == 3000,
             std::string("SizeX = 3333 typed without Enter: the button is still 3000 wide") + (typed.empty() ? "" : "; " + typed));
    select(panelId);
    (*check)(geometry().w == 3333 && !statusText().StartsWith("Not applied:"),
             std::string("the Panel is selected: the typed value applies first (SizeX ") + std::to_string(geometry().w) + ")");

    // The windows follow the edits once the events of the grid are over (deferred): the rest runs after those updates.
    CallAfter([this, check, tab, layerId, sampleLayer, buttonId, geometry, described, rowText, rows, typeInto, select, shownWidget] {
        // --- the canvas draws the button where the model puts it ---
        Layer* owner = definition_.findLayer(layerId);
        const wxImage picture = tab->canvas->captureImage();
        std::string report = "no picture of the canvas";
        bool drawn = false;
        if (picture.IsOk() && owner != nullptr) {
            const wxRect place = tab->canvas->layerRect(*owner);
            const double scale = tab->canvas->fitScale(*owner);
            const Geometry g = geometry();
            // the rectangle of the button in pixels of the canvas (1/100 mm times the scale)
            const wxRect expected(place.x + static_cast<int>(g.x * scale), place.y + static_cast<int>(g.y * scale), static_cast<int>(g.w * scale),
                                  static_cast<int>(g.h * scale));
            // the fill of a button (kControlFill of the painter) inside its bevel
            const wxRect fill = colourBounds(picture, wxColour(214, 214, 214), 1);
            const bool inside = !fill.IsEmpty() && fill.GetLeft() >= expected.GetLeft() - 4 && fill.GetTop() >= expected.GetTop() - 4 &&
                                fill.GetRight() <= expected.GetRight() + 4 && fill.GetBottom() <= expected.GetBottom() + 4;
            const bool covers = inside && fill.GetLeft() <= expected.GetLeft() + 4 && fill.GetTop() <= expected.GetTop() + 4 &&
                                fill.GetRight() >= expected.GetRight() - 4 && fill.GetBottom() >= expected.GetBottom() - 4;
            drawn = covers;
            report = "fill of the button " + std::to_string(fill.x) + "," + std::to_string(fill.y) + " " + std::to_string(fill.width) + " x " +
                     std::to_string(fill.height) + ", the model names " + std::to_string(expected.x) + "," + std::to_string(expected.y) + " " +
                     std::to_string(expected.width) + " x " + std::to_string(expected.height);
            // the picture lies next to the window screenshot (shots/<name>-canvas.png): look at it by eye
            if (startup().screenshotMode()) {
                std::filesystem::path file = startup().screenshot;
                file.replace_filename(file.stem().string() + "-canvas.png");
                if (!picture.SaveFile(wxString::FromUTF8(file.string()), wxBITMAP_TYPE_PNG)) {
                    logger()->warn("smoke: keys: the picture of the canvas was not saved to {}", file.string());
                }
            }
        }
        (*check)(drawn, "the canvas shows the button at " + described() + ": " + report);

        // --- a value typed without Enter, then another tab: it applies to its own Definition File first ---
        select(buttonId);
        const std::string pressed = typeInto("SizeY", "2222", false);
        const int page = notebook_->GetPageIndex(tab->page);
        notebook_->SetSelection(0);
        (*check)(pressed.empty() && page != wxNOT_FOUND && currentTab() != tab && geometry().h == 2222 && !statusText().StartsWith("Not applied:"),
                 std::string("SizeY = 2222 typed without Enter, then the first tab: the value applies to the Definition File of the button (height ") +
                     std::to_string(geometry().h) + ", " + std::string(statusText().utf8_str()) +
                     (pressed.empty() ? "" : "; " + pressed) + ")");
        (*check)(sampleLayer == 0 || (properties_->layer() != nullptr && properties_->layer()->id == sampleLayer),
                 "the first tab shows its layer: " + (properties_->layer() != nullptr ? std::to_string(properties_->layer()->id) : std::string("no layer")));

        CallAfter([this, check, tab, buttonId, geometry, described, rowText, rows, typeInto, select, shownWidget] {
            // --- the tab of the button again ---
            const int back = notebook_->GetPageIndex(tab->page);
            if (back != wxNOT_FOUND) notebook_->SetSelection(static_cast<std::size_t>(back));
            (*check)(currentTab() == tab && geometry().h == 2222, std::string("the tab of the button again: the button is ") + described());
            select(buttonId);
            (*check)(shownWidget() == buttonId && rowText("SizeY") == "2222", std::string("its rows show ") + rows());

            // --- a value typed without Enter, then Ctrl+S: the file holds it ---
            const std::filesystem::path file = std::filesystem::temp_directory_path() / "cxx661-smoke-keys.xml";
            std::string error;
            const bool written = session_->saveDocument(*tab->doc, file, &error, false);
            const std::string keyed = typeInto("PosX", "4444", false);
            wxTextCtrl* editor = properties_->grid()->GetEditorTextCtrl();
            const bool shortcut = keyed.empty() && editor != nullptr && feedKey(editor, GDK_KEY_s, GDK_CONTROL_MASK);
            std::string text;
            if (std::ifstream in(file); in) text = std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            const bool inFile = text.find("name=\"PosX\" value=\"4444\"") != std::string::npos;
            (*check)(written && shortcut && inFile && geometry().x == 4444 && !tab->doc->modified(),
                     std::string("PosX = 4444 typed without Enter, then Ctrl+S: the file ") + (inFile ? "holds" : "lacks") + " it, the button is at " +
                         described() + (tab->doc->modified() ? ", the document counts as changed" : "") +
                         (keyed.empty() ? "" : "; " + keyed));
            std::error_code ec;
            std::filesystem::remove(file, ec);

            CallAfter([this, check, tab, buttonId, geometry, described, rowText, rows, select, shownWidget] {
                // --- everything settled ---
                select(buttonId);
                (*check)(shownWidget() == buttonId && rowText("PosX") == "4444" && rowText("SizeX") == "3333" && rowText("SizeY") == "2222" &&
                             rowText("PosY") == "2500" && !refreshDeferred_ && tab->doc->history.canUndo(),
                         std::string("the rows of the button at the end: ") + rows() + "; the button is at " + described());
                const std::string verdict = check->verdict();
                std::printf("%s\n", verdict.c_str());
                std::fflush(stdout);
                if (check->failed == 0) logger()->info("{}", verdict);
                else logger()->error("{}", verdict);
                setStatusText(wxString::FromUTF8(verdict));
            });
        });
    });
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
    edit->AppendSeparator();
    addMenuItem(edit, ID_SETTINGS, "&Settings...", "The local server and the Lua sandbox", icons::settings());

    viewMenu(); // the panes are listed in it (buildPanes); the view options end it

    wxMenu* runtime = addMenu("&Runtime");
    addMenuItem(runtime, ID_CREATE_SERVER, "&Start server on this DF\tF5", "Start the CDS server on the current Definition File",
                icons::server());
    addMenuItem(runtime, ID_OPEN_CLIENT, "&Open client on this DF\tF6", "Open the UA test tool on the current Definition File",
                icons::client());
    addMenuItem(runtime, ID_CONSOLE, "&Lua console", "Show the Lua console (the same functions as the local server)",
                icons::console());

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
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { openSettings(); }, ID_SETTINGS);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showPane("console"); console_->SetFocus(); }, ID_CONSOLE);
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
        e.Enable(tab != nullptr && tab->doc->history.canUndo());
    }, ID_UNDO);
    Bind(wxEVT_UPDATE_UI, [this](wxUpdateUIEvent& e) {
        const EditorTab* tab = currentTab();
        e.Enable(tab != nullptr && tab->doc->history.canRedo());
    }, ID_REDO);

    // arrows nudge the selected widget, Escape clears the selection, Delete removes
    // it (the tree or the canvas has the focus); in the property grid, the history,
    // the console, the output and the filter box the same keys edit text there
    Bind(wxEVT_KEY_DOWN, [this](wxKeyEvent& e) {
        EditorTab* tab = currentTab();
        if (tab == nullptr || !selectionKeys()) {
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
    toolBar_->AddTool(ID_CONSOLE, "Console", icons::console(), "Lua console: the same functions as the local server");
    toolBar_->AddTool(ID_SETTINGS, "Settings", icons::settings(), "Settings of the local server and the Lua sandbox");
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
    // The right dock gives the Properties pane most of its height (the History
    // pane takes the rest); the panes share it through their dock proportions.
    wxAuiPaneInfo propertiesPane = wxAuiPaneInfo().Right().Layer(0).Row(0).MinSize(300, 240).BestSize(360, 400);
    propertiesPane.dock_proportion = kPropertiesShare;
    addPane(properties_, propertiesPane, "properties", "Properties", icons::properties());
    // every edit of a row goes through the command layer: the model, the canvas,
    // the tree and the history follow from its change notice
    properties_->onChange = [this](const Widget* widget, const std::string& name, const std::string& raw, std::string& error) {
        return onPropertyEdited(widget, name, raw, error);
    };
    properties_->onLayerChange = [this](const Layer* layer, const std::string& name, const std::string& raw, std::string& error) {
        return onLayerEdited(layer, name, raw, error);
    };
    properties_->onRefused = [this](const std::string& message) { onValueRefused(message); };
    // the windows follow the change after the event of the grid (never inside it)
    properties_->onEditSettled = [this] { CallAfter([this] { followDeferredChange(); }); };

    // the history of the changes of the current Definition File (the same list as history.list)
    history_ = new HistoryPanel(this);
    wxAuiPaneInfo historyPane = wxAuiPaneInfo().Right().Layer(0).Row(0).Position(1).MinSize(300, 140).BestSize(360, 240);
    historyPane.dock_proportion = kHistoryShare;
    addPane(history_, historyPane, "history", "History", icons::undo());
    history_->onGoto = [this](std::ptrdiff_t index) { run("history.goto", ed::object({{"index", index}})); };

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
        // The question about saving sees a value typed without Enter in the property grid.
        properties_->commitTypedValue();
        if (tab->doc->modified() && askSave(this, *tab) == wxID_CANCEL) {
            e.Veto();
            return;
        }
        if (tab->doc->modified() && !save(*tab, tab->doc->file.empty())) {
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
    auto* api = new wxStaticText(welcome_, wxID_ANY, wxEmptyString);
    api->SetForegroundColour(theme::muted());
    api->SetName("welcomeApi");
    column->Add(api, 0, wxALIGN_CENTRE_HORIZONTAL | wxALL, FromDIP(4));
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

    // the output of the program and the Lua console share the bottom row
    log_ = new LogPanel(this);
    log_->attachLogging();
    log_->onAppend = [this](LogLevel level) { onLogAppend(level); };
    addPane(log_, wxAuiPaneInfo().Bottom().Layer(0).Row(0).MinSize(360, 120).BestSize(620, 200), "output", "Output", icons::console());
    console_ = new ConsolePanel(this);
    console_->onRun = [this](const std::string& source) { runConsoleScript(source); };
    addPane(console_, wxAuiPaneInfo().Bottom().Layer(0).Row(0).MinSize(420, 120).BestSize(600, 200), "console", "Console", icons::play());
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

EditorTab* EditorFrame::tabForDocument(const ed::Document* doc) const
{
    for (const auto& tab : tabs_) {
        if (tab->doc == doc) return tab.get();
    }
    return nullptr;
}

EditorTab* EditorFrame::tabForLayer(LayerId layer) const
{
    if (const ed::Document* doc = session_->documentOfLayer(layer); doc != nullptr) return tabForDocument(doc);
    return nullptr;
}

EditorTab* EditorFrame::addTab(ed::Document& doc)
{
    auto owned = std::make_unique<EditorTab>();
    EditorTab* tab = owned.get();
    tab->doc = &doc;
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
    tab->canvas->onDragEnded = [this, tab](Layer& layer, Widget& widget) { onDragEnded(*tab, layer, widget); };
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
    tab.canvas->onDragEnded = nullptr;
    tab.canvas->onCursorMoved = nullptr;
}

void EditorFrame::activateTab(EditorTab* tab)
{
    if (tab == nullptr) {
        tree_->setDefinition(nullptr);
        properties_->clear();
        history_->setHistory(nullptr);
        updateWindowTitle();
        updateUndoTools();
        return;
    }
    // A value typed in the property grid of the previous tab (without Enter)
    // is applied first, while its document is still the current one.
    properties_->commitTypedValue();
    // Every command that names no document acts on the current one: undo, redo,
    // the history, and the edits of the grid (they name a layer, which has to
    // be in the current document). The current document is the shown tab.
    session_->setCurrent(tab->doc);
    // the panels show the selection of this document: nothing of the previous tab stays
    properties_->clear();
    tab->canvas->setHighlight(0);
    refreshTree(*tab);
    if (tab->doc->shownLayer != 0) {
        if (const Layer* layer = definition_.findLayer(tab->doc->shownLayer); layer != nullptr) tree_->selectLayer(*layer);
    } else {
        const std::vector<Layer*> layers = session_->layers(*tab->doc);
        if (!layers.empty()) tree_->selectLayer(*layers.front());
    }
    history_->setHistory(&tab->doc->history);
    updateWindowTitle();
    updateUndoTools();
    updateZoomChoice();
    // a script or the server changed the document while another tab was in front: the canvas catches up
    if (Layer* layer = tab->doc->shownLayer != 0 ? definition_.findLayer(tab->doc->shownLayer) : nullptr; layer != nullptr) showLayer(*tab, *layer);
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
        // the address of the local management server on the welcome page
        if (auto* api = wxDynamicCast(welcome_->FindWindowByName("welcomeApi"), wxStaticText); api != nullptr) {
            api->SetLabel(server_ != nullptr && server_->running()
                              ? "Local management server: " + wxString::FromUTF8(server_->url()) + "   (Lua scripts, MCP shim, curl)"
                              : wxString::FromUTF8("Local management server: off (Edit > Settings)"));
        }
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
    // A value typed in the property grid (without Enter) belongs to the document it was typed for.
    properties_->commitTypedValue();
    // the user of the window opens any file (the directory policy is for scripts and the server)
    std::string error;
    ed::Document* doc = session_->openDocument(canonical, &error, false);
    if (doc == nullptr) {
        logger()->error("{}", error);
        setStatusText("Cannot open " + wxString::FromUTF8(canonical.filename().string()));
        showOutputPane();
        return false;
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
    ed::CommandResult result = run("df.new");
    if (result.ok) {
        setStatusText("New Definition File: right-click the layer in the tree to create a widget");
    }
}

void EditorFrame::refreshTree(EditorTab& tab)
{
    // only the layers of this Definition File are in the tree; the caller selects again
    const std::set<LayerId> ids = tab.doc->layerIds;
    tree_->setLayerFilter([ids](const Layer& layer) { return ids.count(layer.id) != 0; });
    tree_->setDefinition(&definition_, true);
    tree_->setRootLabel(wxString::FromUTF8(tab.doc->name.empty() ? tab.doc->file.filename().string() : tab.doc->name));
}

void EditorFrame::showLayer(EditorTab& tab, const Layer& layer)
{
    tab.doc->shownLayer = layer.id;
    tab.canvas->setLayers({CanvasLayer{&layer, 0, 0, 0, 0}});
    updateInfo(tab);
}

void EditorFrame::repointCanvases()
{
    // A layer added, removed or put back by undo moves the layers in memory.
    // Every canvas points at its layer again, the hidden tabs too: a canvas
    // that kept an old pointer would crash at its next frame.
    for (const auto& page : tabs_) {
        Layer* layer = page->doc->shownLayer != 0 ? definition_.findLayer(page->doc->shownLayer) : nullptr;
        if (layer != nullptr) showLayer(*page, *layer);
        else page->canvas->setLayers({});
    }
}

void EditorFrame::updateInfo(EditorTab& tab)
{
    if (tab.doc->shownLayer == 0) {
        tab.info->SetLabel(wxEmptyString);
        return;
    }
    const Layer* layer = definition_.findLayer(tab.doc->shownLayer);
    if (layer == nullptr) return;
    tab.info->SetLabel(wxString::Format("Layer %s   ID %u   application %u   %lld x %lld      "
                                        "(drag widgets; Ctrl + wheel zooms, middle button pans)",
                                        layerName(*layer), static_cast<unsigned>(layer->id),
                                        static_cast<unsigned>(layer->appliId), static_cast<long long>(layer->width),
                                        static_cast<long long>(layer->height)));
    setStatusText(wxString::Format("%zu layer%s", tab.doc->layerIds.size(), tab.doc->layerIds.size() == 1 ? "" : "s"), 3);
}

bool EditorFrame::closeTab(EditorTab& tab, bool askToSave)
{
    // The question about saving sees a value typed without Enter.
    properties_->commitTypedValue();
    if (askToSave && tab.doc->modified()) {
        const int answer = askSave(this, tab);
        if (answer == wxID_CANCEL) return false;
        if (answer == wxID_YES && !save(tab, tab.doc->file.empty())) return false;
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
    // the page is gone: the document is closed (the change notice finds no tab for it)
    for (auto it = tabs_.begin(); it != tabs_.end(); ++it) {
        if (it->get() == tab) {
            ed::Document* doc = tab->doc;
            tabs_.erase(it);
            if (doc != nullptr) session_->closeDocument(*doc, true, nullptr);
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
    // A value typed in the property grid (without Enter) belongs to the
    // document before the file is written.
    properties_->commitTypedValue();
    std::filesystem::path target = tab.doc->file;
    if (saveAs || target.empty()) {
        wxFileDialog dialog(this, "Save Definition File", "", tab.doc->name + ".xml",
                            "Definition File (*.xml)|*.xml|All files (*.*)|*.*", wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dialog.ShowModal() != wxID_OK) return false;
        target = dialog.GetPath().ToStdString();
    }
    std::string error;
    if (!session_->saveDocument(*tab.doc, target, &error, false)) {
        logger()->error("{}", error);
        wxMessageBox(wxString::FromUTF8("Cannot write " + target.string() + ": " + error), "ARINC 661 Editor", wxOK | wxICON_ERROR, this);
        return false;
    }
    setStatusText(wxString::FromUTF8("Saved " + tab.doc->file.string()));
    logger()->info("saved {}", tab.doc->file.string());
    auto& recent = recentFiles_;
    recent.erase(std::remove(recent.begin(), recent.end(), tab.doc->file), recent.end());
    recent.insert(recent.begin(), tab.doc->file);
    if (recent.size() > kMaxRecent) recent.resize(kMaxRecent);
    saveRecent();
    loadRecent();
    return true;
}

bool EditorFrame::saveSnapshot(EditorTab& tab)
{
    properties_->commitTypedValue(); // the picture shows a value typed without Enter too
    wxFileDialog dialog(this, "Save a snapshot of the layer", "", tab.doc->name + ".png", "PNG image (*.png)|*.png|All files (*.*)|*.*",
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
// undo / redo (the history of the command layer)
// ---------------------------------------------------------------------------

void EditorFrame::undo(EditorTab& /*tab*/)
{
    run("undo");
}

void EditorFrame::redo(EditorTab& /*tab*/)
{
    run("redo");
}

void EditorFrame::updateUndoTools()
{
    if (toolBar_ == nullptr) return;
    const EditorTab* tab = currentTab();
    toolBar_->EnableTool(ID_UNDO, tab != nullptr && tab->doc->history.canUndo());
    toolBar_->EnableTool(ID_REDO, tab != nullptr && tab->doc->history.canRedo());
}

bool EditorFrame::selectionKeys() const
{
    // a panel that takes text: its keys stay its own
    const wxWindow* typing[] = {properties_, history_, console_, log_};
    for (const wxWindow* panel : typing) {
        if (panel != nullptr && focusIsInside(panel)) return false;
    }
    return !tree_->filterHasFocus();
}

void EditorFrame::migrateLayout(std::uint32_t /*savedVersion*/)
{
    // The first builds shared the right dock equally, so the Properties pane
    // sat at its minimum height. A layout that still has both shares untouched
    // gets the current default; a splitter the person moved stays as it is.
    wxAuiPaneInfo& properties = manager().GetPane("properties");
    wxAuiPaneInfo& history = manager().GetPane("history");
    if (!properties.IsOk() || !history.IsOk()) return;
    if (properties.dock_proportion != kEqualShare || history.dock_proportion != kEqualShare) return;
    properties.dock_proportion = kPropertiesShare;
    history.dock_proportion = kHistoryShare;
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
    if (tab->doc->shownLayer != layer->id) showLayer(*tab, *layer);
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
        menu.Enable(ID_DELETE, tab.doc->layerIds.size() > 1);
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
// edits: every one is a command of the registry
// ---------------------------------------------------------------------------

void EditorFrame::addLayer(EditorTab& /*tab*/)
{
    if (editingBlocked()) return;
    run("layer.add");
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

WidgetId EditorFrame::createWidget(EditorTab& /*tab*/, Layer& layer, const Widget* parent, const Widget* sibling, int where,
                                   const std::string& type)
{
    if (editingBlocked()) return 0;
    // the command layer places the new widget next to its sibling, names it, checks its type
    ed::Value args = ed::object({{"layer", layer.id}, {"type", type}});
    if (parent != nullptr) args["parent"] = parent->id;
    if (sibling != nullptr) {
        args[where == 1 ? "before" : "after"] = sibling->id;
    }
    const ed::CommandResult result = run("widget.add", args);
    if (!result.ok || !at(result.value, "id").is_number_integer()) return 0;
    const WidgetId id = static_cast<WidgetId>(at(result.value, "id").get<std::int64_t>());
    // the new widget is selected: its parameters are ready to be edited
    if (Layer* current = definition_.findLayer(layer.id); current != nullptr) {
        if (const Widget* created = current->findWidget(id); created != nullptr) tree_->selectWidget(*current, created);
    }
    setStatusText(wxString::FromUTF8("Created " + ed::stringOr(result.value, "name", "") + " (" + type + ")"));
    return id;
}

void EditorFrame::deleteWidget(EditorTab& tab, Layer& layer, Widget& widget)
{
    if (editingBlocked()) return;
    tab.canvas->setHighlight(0);
    properties_->clear();
    run("widget.delete", ed::object({{"layer", layer.id}, {"widget", widget.id}}));
    tree_->selectLayer(*definition_.findLayer(layer.id));
}

void EditorFrame::deleteLayer(EditorTab& tab, Layer& layer)
{
    if (editingBlocked()) return;
    tab.canvas->setHighlight(0);
    properties_->clear();
    run("layer.delete", ed::object({{"layer", layer.id}}));
}

bool EditorFrame::onPropertyEdited(const Widget* widget, const std::string& name, const std::string& raw, std::string& error)
{
    const auto refused = [&error](const std::string& reason) {
        error = reason;
        logger()->warn("{}", reason);
        return false;
    };
    if (editingBlocked()) return refused("a script is running: the document cannot be edited until it ends");
    Layer* layer = nullptr;
    for (auto& candidate : definition_.layers) {
        if (candidate.findWidget(widget->id) == widget) layer = &candidate;
    }
    if (layer == nullptr) return refused("the widget is no longer in the Definition File");
    // The command names the document of the widget: it holds even when another
    // tab became current meanwhile (a value typed without Enter and applied at
    // the switch of the tab).
    ed::Value target = ed::object({{"layer", layer->id}, {"widget", widget->id}});
    if (const ed::Document* doc = session_->documentOfLayer(layer->id); doc != nullptr) target["document"] = doc->name;
    // the command layer checks the value against the catalogue: a bad one is refused, and the
    // grid shows the old value again; run() already put the reason into the status bar and the Output pane
    ed::CommandResult result;
    if (name == "Name") {
        if (raw.empty()) return refused("the name of a widget cannot be empty");
        if (raw == widget->name) return true; // nothing changes
        ed::Value args = target;
        args["name"] = raw;
        result = run("widget.rename", std::move(args));
    } else {
        ed::Value args = target;
        args["name"] = name;
        args["value"] = raw;
        result = run("param.set", std::move(args));
    }
    if (result.ok) return true;
    error = result.message;
    if (!result.hint.empty()) error += ". " + result.hint;
    return false;
}

bool EditorFrame::onLayerEdited(const Layer* layer, const std::string& name, const std::string& raw, std::string& error)
{
    const auto refused = [&error](const std::string& reason) {
        error = reason;
        logger()->warn("{}", reason);
        return false;
    };
    if (editingBlocked()) return refused("a script is running: the document cannot be edited until it ends");
    Layer* current = definition_.findLayer(layer->id);
    if (current == nullptr) return refused("the layer is no longer in the Definition File");
    std::string_view key;
    if (name == "Name") key = "name";
    else if (name == "AppliID") key = "appli_id";
    else if (name == "Width") key = "width";
    else if (name == "Height") key = "height";
    else if (name == "ContextNumber") key = "context";
    else return true; // not a property of a layer the command layer knows
    ed::Value args = ed::object({{"layer", current->id}});
    // the command names the document of the layer (see onPropertyEdited)
    if (const ed::Document* doc = session_->documentOfLayer(current->id); doc != nullptr) args["document"] = doc->name;
    if (key == "name") {
        if (raw == current->name) return true;
        args["name"] = raw;
    } else {
        // whole numbers (1/100 mm for the size); the command layer refuses the impossible ones
        const std::optional<std::int64_t> value = parseInteger(raw);
        if (!value.has_value() || *value < 0) return refused(name + ": a whole number of 0 or more is expected");
        const std::int64_t before = key == "width" ? current->width
                                   : key == "height" ? current->height
                                   : key == "appli_id" ? static_cast<std::int64_t>(current->appliId)
                                                       : static_cast<std::int64_t>(current->context);
        if (*value == before) return true; // nothing changes
        args[std::string(key)] = *value;
    }
    const ed::CommandResult result = run("layer.set", args);
    if (result.ok) return true;
    error = result.message;
    if (!result.hint.empty()) error += ". " + result.hint;
    return false;
}

void EditorFrame::onValueRefused(const std::string& message)
{
    // the row shows the old value again (marked); the reason stays in the status bar until the next message
    setStatusText("Not applied: " + wxString::FromUTF8(message));
}

void EditorFrame::onDragStarted(EditorTab& /*tab*/, Layer& layer, Widget& widget)
{
    if (session_->inScript()) return;
    dragging_ = true;
    // the whole move is one entry of the history
    session_->beginGroup("перемещён виджет " + std::to_string(widget.id) + " (" + widget.name + ") в слой " + std::to_string(layer.id), "drag");
}

void EditorFrame::onDragged(EditorTab& /*tab*/, Layer& layer, Widget& widget, std::int64_t x, std::int64_t y)
{
    if (!dragging_) return;
    run("widget.move", ed::object({{"layer", layer.id}, {"widget", widget.id}, {"x", x}, {"y", y}}));
}

void EditorFrame::onDragEnded(EditorTab& tab, Layer& layer, Widget& widget)
{
    if (!dragging_) return;
    dragging_ = false;
    session_->endGroup();
    // the move is one entry of the history: titles, tools and history follow (the tree shows no positions)
    const ed::ChangeNotice notice{ed::ChangeNotice::Kind::ParamsChanged, tab.doc, layer.id, widget.id};
    refreshAfterChange(notice);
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

void EditorFrame::onZoomChoice(wxCommandEvent& /*event*/)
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
    if (tab == nullptr || tab->doc->file.empty()) {
        wxMessageBox("Save the Definition File first", "Start server on this DF", wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (tab->doc->modified() && !save(*tab, false)) return;
    runProgram(this, config_, tab->doc->file, "server", "Start server on this DF");
}

void EditorFrame::onOpenClient(wxCommandEvent&)
{
    EditorTab* tab = currentTab();
    if (tab == nullptr || tab->doc->file.empty()) {
        wxMessageBox("Save the Definition File first", "Open client on this DF", wxOK | wxICON_INFORMATION, this);
        return;
    }
    if (tab->doc->modified() && !save(*tab, false)) return;
    runProgram(this, config_, tab->doc->file, "client", "Open client on this DF");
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
    // a value typed in the property grid is applied first: the question about saving sees it
    if (properties_ != nullptr) properties_->commitTypedValue();
    // the automated screenshot runs close without asking (their documents are not kept)
    if (startup().screenshotMode()) {
        if (script_ != nullptr && script_->busy()) {
            wxBusyCursor busy;
            while (script_->busy()) wxYield();
        }
        stopServer();
        closeWindow();
        return;
    }
    for (const auto& tab : tabs_) {
        if (!tab->doc->modified()) continue;
        const int answer = askSave(this, *tab);
        if (answer == wxID_CANCEL) {
            event.Veto();
            return;
        }
        if (answer == wxID_YES && !save(*tab, tab->doc->file.empty())) {
            event.Veto();
            return;
        }
    }
    // the worker of the console and the server end before the session goes away
    if (script_ != nullptr) {
        if (script_->busy()) {
            wxBusyCursor busy;
            while (script_->busy()) wxYield();
        }
    }
    stopServer();
    closeWindow();
}

} // namespace arinc661::wxui
