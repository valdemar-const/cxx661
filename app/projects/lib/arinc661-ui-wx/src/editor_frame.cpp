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

/// The root of the toolkit (sampleFiles/, tools/, config/): the nearest
/// directory above the program that holds them (build tree: out/<preset>/bin),
/// else the program's directory.
std::filesystem::path appRoot()
{
    std::filesystem::path directory = programDirectory();
    std::error_code ec;
    for (int level = 0; level < 4; ++level) {
        if (std::filesystem::exists(directory / "sampleFiles", ec) || std::filesystem::exists(directory / "tools", ec)) return directory;
        const std::filesystem::path up = directory.parent_path();
        if (up == directory) break;
        directory = up;
    }
    return programDirectory();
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
    return true;
}

// ---------------------------------------------------------------------------
// the command layer
// ---------------------------------------------------------------------------

ed::CommandResult EditorFrame::run(std::string_view name, ed::Value args)
{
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
        refreshAfterChange();
        break;
    }
}

void EditorFrame::refreshAfterChange()
{
    EditorTab* tab = currentTab();
    if (tab == nullptr) {
        history_->setHistory(nullptr);
        return;
    }
    if (dragging_) {
        // during a drag only the picture follows; the trees are rebuilt when it ends
        tab->canvas->requestRefresh();
        if (properties_->widget() != nullptr) properties_->refreshValues();
        return;
    }
    // the model objects may have moved (undo/redo put layers back): the selection follows by identifiers
    const Layer* selectedLayer = tree_->selectedLayer();
    const Widget* selectedWidget = tree_->selectedWidget();
    const LayerId layerId = selectedLayer != nullptr ? selectedLayer->id : 0;
    const WidgetId widgetId = selectedWidget != nullptr ? selectedWidget->id : 0;
    refreshTree(*tab);
    if (Layer* layer = tab->doc->shownLayer != 0 ? definition_.findLayer(tab->doc->shownLayer) : nullptr; layer != nullptr) showLayer(*tab, *layer);
    if (layerId != 0 && definition_.findLayer(layerId) != nullptr) {
        Layer* layer = definition_.findLayer(layerId);
        if (widgetId != 0 && layer->findWidget(widgetId) != nullptr) tree_->selectWidget(*layer, layer->findWidget(widgetId));
        else tree_->selectLayer(*layer);
    }
    updateTabTitle(*tab);
    updateWindowTitle();
    updateUndoTools();
    updateInfo(*tab);
    history_->setHistory(&tab->doc->history);
    tab->canvas->requestRefresh();
}

void EditorFrame::applySettings()
{
    // the script sandbox
    session_->setAllowedDirectories(settings_.scriptDirectories());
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
    onPropertyEdited(*tab, button, "LabelString", "SMOKE");
    onPropertyEdited(*tab, button, "PosX", "2500");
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
    properties_->onChange = [this](const Widget* widget, const std::string& name, const std::string& raw) {
        if (EditorTab* tab = currentTab(); tab != nullptr) onPropertyEdited(*tab, widget, name, raw);
    };
    addPane(properties_, wxAuiPaneInfo().Right().Layer(0).Row(0).MinSize(300, 240).BestSize(360, 400), "properties",
            "Properties", icons::properties());

    // the history of the changes of the current Definition File (the same list as history.list)
    history_ = new HistoryPanel(this);
    addPane(history_, wxAuiPaneInfo().Right().Layer(0).Row(0).Position(1).MinSize(300, 140).BestSize(360, 240), "history", "History", icons::undo());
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
    // only the layers of this Definition File are in the tree
    const std::set<LayerId> ids = tab.doc->layerIds;
    tree_->setLayerFilter([ids](const Layer& layer) { return ids.count(layer.id) != 0; });
    tree_->setDefinition(&definition_);
    tree_->setRootLabel(wxString::FromUTF8(tab.doc->name.empty() ? tab.doc->file.filename().string() : tab.doc->name));
}

void EditorFrame::showLayer(EditorTab& tab, const Layer& layer)
{
    tab.doc->shownLayer = layer.id;
    tab.canvas->setLayers({CanvasLayer{&layer, 0, 0, 0, 0}});
    updateInfo(tab);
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

void EditorFrame::onPropertyEdited(EditorTab& /*tab*/, const Widget* widget, const std::string& name, const std::string& raw)
{
    if (editingBlocked()) return;
    Layer* layer = nullptr;
    for (auto& candidate : definition_.layers) {
        if (candidate.findWidget(widget->id) == widget) layer = &candidate;
    }
    if (layer == nullptr) return;
    if (name == "Name") {
        if (raw.empty() || raw == widget->name) return;
        const ed::CommandResult result = run("widget.rename", ed::object({{"layer", layer->id}, {"widget", widget->id}, {"name", raw}}));
        if (!result.ok) tree_->selectWidget(*layer, widget);
        return;
    }
    // the command checks the value against the catalogue: a bad one is refused, the grid shows the old value again
    const ed::CommandResult result = run("param.set", ed::object({{"layer", layer->id}, {"widget", widget->id}, {"name", name}, {"value", raw}}));
    if (!result.ok && properties_->widget() != nullptr) properties_->refreshValues();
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

void EditorFrame::onDragEnded(EditorTab& /*tab*/, Layer& /*layer*/, Widget& /*widget*/)
{
    if (!dragging_) return;
    dragging_ = false;
    session_->endGroup();
    refreshAfterChange();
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
