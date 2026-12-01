#include "arinc661/wx/frames.h"

#include <wx/checkbox.h>
#include <wx/config.h>
#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/filedlg.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include "arinc661/core/logging.h"
#include "arinc661/wx/icons.h"

namespace arinc661::wxui {

namespace {

enum {
    ID_CONNECT = wxID_HIGHEST + 1,
    ID_UI,
    ID_PERFORMANCE,
    ID_OPEN_CONFIG,
    ID_SAVE_PICTURE,
    ID_CLEAR_LOG,
    ID_ABOUT,
};

/// Reference size of a display pane: 10000 units = 100 mm = 378 px at 96 dpi.
constexpr int kDisplayPixels = 378;

std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::server);
}

/// "udp://0.0.0.0:8080 -> 127.0.0.1:8081": where the CDS listens and where it answers.
wxString endpointText(const NetworkConfig& network)
{
    return wxString::Format("%s://%s:%u  ->  %s:%u", wxString::FromUTF8(toString(network.protocol)),
                            wxString::FromUTF8(network.host), static_cast<unsigned>(network.inputPort),
                            wxString::FromUTF8(network.host), static_cast<unsigned>(network.outputPort));
}

} // namespace

ServerFrame::ServerFrame(const ServerConfig& config, const std::filesystem::path& configFile, const StartupOptions& startup)
    : AuiFrame(startup), config_(config), configFile_(configFile)
{
}

ServerFrame::~ServerFrame()
{
    stopTransport();
}

bool ServerFrame::create()
{
    if (!createWindow("ARINC 661 Server", wxSize(FromDIP(1200), FromDIP(760)))) return false;
    createStatusBar({"Configuration: arincWindowClient1.properties", "Listening on udp://127.0.0.1:8080", "1 display",
                      "12 layers"});
    buildMenus();
    // the log pane comes first: the configuration loads into it
    log_ = new LogPanel(this);
    log_->setMaximumLines(config_.logMaximumLines);
    log_->attachLogging();
    log_->onAppend = [this](LogLevel level) { onLogAppend(level); };
    addPane(log_, wxAuiPaneInfo().Bottom().Layer(0).MinSize(-1, 120).BestSize(-1, 180), "output", "Server log",
            icons::console());
    finishPanes();
    buildToolBar();
    loadDefinition();
    Bind(wxEVT_CLOSE_WINDOW, &ServerFrame::onClose, this);
    // server.autoConnect (default true): the UAs can send as soon as the window is up
    startTransport();
    show();
    armScreenshot();
    return true;
}

void ServerFrame::buildMenus()
{
    wxMenu* file = addMenu("&File");
    addMenuItem(file, ID_OPEN_CONFIG, "&Open configuration...", "Load another .properties configuration", icons::fileOpen());
    addMenuItem(file, ID_SAVE_PICTURE, "Save &picture...", "Save a picture of the window as a PNG image", icons::snapshot());
    file->AppendSeparator();
    addMenuItem(file, wxID_EXIT, "E&xit\tCtrl+Q", "Close the server", icons::close());

    viewMenu(); // the server log pane is listed in it

    wxMenu* tools = addMenu("&Tools");
    addMenuItem(tools, ID_PERFORMANCE, "&Performance...", "Performance options", icons::settings());
    addMenuItem(tools, ID_CLEAR_LOG, "&Clear log\tCtrl+L", "Remove every line of the server log", icons::erase());

    wxMenu* help = addMenu("&Help");
    addMenuItem(help, ID_ABOUT, "&About ARINC 661 Server", "About the program", icons::info());

    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onOpenConfiguration(); }, ID_OPEN_CONFIG);
    Bind(wxEVT_MENU, &AuiFrame::onSavePicture, this, ID_SAVE_PICTURE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(true); }, wxID_EXIT);
    Bind(wxEVT_MENU, &ServerFrame::onPerformanceOptions, this, ID_PERFORMANCE);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { log_->clear(); }, ID_CLEAR_LOG);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showAbout(this, "ARINC 661 Server"); }, ID_ABOUT);
}

void ServerFrame::buildToolBar()
{
    toolBar_ = createToolBar();
    toolBar_->AddTool(ID_CONNECT, "Start", icons::play(), "Start listening for the User Applications", wxITEM_CHECK);
    toolBar_->AddLabel(wxID_ANY, endpointText(config_.network));
    toolBar_->AddSeparator();
    if (config_.uiCombo) {
        toolBar_->AddLabel(wxID_ANY, "Look:");
        uiChoice_ = new wxChoice(toolBar_, ID_UI);
        uiChoice_->Append("DEFAULT");
        for (const auto& name : config_.common.uiNames) uiChoice_->Append(wxString::FromUTF8(name));
        const int selected = uiChoice_->FindString(wxString::FromUTF8(config_.common.lookAndFeel));
        uiChoice_->SetSelection(selected != wxNOT_FOUND ? selected : 0);
        uiChoice_->SetToolTip("Look and feel of the widgets (the UI definition of the configuration)");
        toolBar_->AddControl(uiChoice_, "Look and feel");
        toolBar_->AddSeparator();
    }
    toolBar_->AddTool(ID_SAVE_PICTURE, "Picture", icons::snapshot(), "Save a picture of the window as PNG");
    toolBar_->Realize();
    dockToolBar(toolBar_, "toolbar");
    toolBar_->Bind(wxEVT_TOOL, [this](wxCommandEvent& e) {
        switch (e.GetId()) {
        case ID_CONNECT: onToggleConnect(); return;
        case ID_SAVE_PICTURE: onSavePicture(e); return;
        default: e.Skip();
        }
    });
    if (uiChoice_ != nullptr) {
        uiChoice_->Bind(wxEVT_CHOICE, [this](wxCommandEvent& e) {
            config_.common.lookAndFeel = e.GetString().ToStdString();
            for (LayerCanvas* canvas : displays_) canvas->requestRefresh();
        });
    }
}

// ---------------------------------------------------------------------------
// configuration and displays
// ---------------------------------------------------------------------------

void ServerFrame::loadDefinition()
{
    definition_ = CdsDefinition{};
    definition_.catalog = &WidgetCatalog::forSupplement(config_.common.supplement);
    definition_.supplement = config_.common.supplement;
    ConfigResult result;
    config::loadDefinition(config_.common, config_.definitionFiles, definition_, result);
    for (const auto& error : result.errors) logger()->error("{}", error);
    for (const auto& warning : result.warnings) logger()->warn("{}", warning);
    definition_.background = config_.background;
    RuntimeOptions options;
    options.bigEndian = config_.network.bigEndian;
    options.autoVisible = config_.autoVisible;
    runtime_ = std::make_unique<CdsRuntime>(definition_, options);
    runtime_->onNotification = [this] { sendNotifications(); };
    runtime_->onChanged = [this] {
        for (LayerCanvas* canvas : displays_) canvas->requestRefresh();
    };
    traceSeen_ = 0;
    openDisplays();
    setStatusText(wxString::Format("%zu layer%s", definition_.layers.size(), definition_.layers.size() == 1 ? "" : "s"), 3);
    setStatusText("Configuration: " + wxString::FromUTF8(configFile_.filename().string()), 0);
}

void ServerFrame::openDisplays()
{
    int position = 0;
    const auto addDisplay = [&](const wxString& name, int width, int height, std::vector<CanvasLayer> layers) {
        auto* canvas = new LayerCanvas(this, definition_, runtime_.get(), textRasterizer_, imageLoader_, config_.background);
        canvas->setDisplaySize(width, height);
        canvas->setLayers(std::move(layers));
        canvas->onCursorMoved = [this](const Layer* layer, double x, double y) { onDisplayCursor(layer, x, y); };
        canvas->onDestroyed = [this](LayerCanvas* c) { removeCanvas(c); };
        addCanvas(canvas);
        addPane(canvas,
                wxAuiPaneInfo().Centre().Row(0).Position(position).MinSize(200, 200).BestSize(kDisplayPixels, kDisplayPixels)
                    .Floatable()
                    .Resizable()
                    .Movable()
                    .PaneBorder(false),
                wxString::Format("display_%d", position), name, icons::display(), false);
        displays_.push_back(canvas);
        ++position;
    };

    if (!config_.cockpit.displays.empty()) {
        // windowManager=windows: one pane per display of the cockpit configuration
        for (const DisplayDef& display : config_.cockpit.displays) {
            const arinc661::Layout* layout = nullptr;
            for (const arinc661::Layout& candidate : display.layouts) {
                if (candidate.id == display.defaultLayout) layout = &candidate;
            }
            if (layout == nullptr && !display.layouts.empty()) layout = &display.layouts.front();
            std::vector<CanvasLayer> layers;
            if (layout != nullptr) {
                for (const WindowLayout& window : layout->windows) {
                    for (const LayerId layerId : window.layers) {
                        if (const Layer* layer = definition_.findLayer(layerId); layer != nullptr) {
                            layers.push_back(CanvasLayer{layer, window.x, window.y, window.width, window.height});
                        } else {
                            logger()->warn("display {}: layer {} is not defined", display.name, layerId);
                        }
                    }
                }
            }
            addDisplay("Display: " + wxString::FromUTF8(display.name.empty() ? "display" : display.name), display.width,
                       display.height, std::move(layers));
        }
    } else {
        // windowManager=basic: one pane per Definition File, its layers stacked
        std::vector<std::pair<std::string, std::vector<const Layer*>>> files;
        for (const Layer& layer : definition_.layers) {
            const std::string file = layer.dfName.empty() ? layer.file.stem().string() : layer.dfName;
            auto it = std::find_if(files.begin(), files.end(), [&](const auto& f) { return f.first == file; });
            if (it == files.end()) it = files.emplace(files.end(), file, std::vector<const Layer*>{});
            it->second.push_back(&layer);
        }
        if (files.empty()) files.emplace(files.end(), "No Definition File", std::vector<const Layer*>{});
        for (const auto& [file, layers] : files) {
            std::int64_t width = 0;
            std::int64_t height = 0;
            std::vector<CanvasLayer> entries;
            for (const Layer* layer : layers) {
                entries.push_back(CanvasLayer{layer, 0, 0, static_cast<int>(layer->width), static_cast<int>(layer->height)});
                width = std::max(width, layer->width);
                height = std::max(height, layer->height);
            }
            addDisplay(wxString::FromUTF8(file), static_cast<int>(width > 0 ? width : 10000),
                       static_cast<int>(height > 0 ? height : 10000), std::move(entries));
        }
    }
    manager().Update();
    setStatusText(wxString::Format("%zu display%s", displays_.size(), displays_.size() == 1 ? "" : "s"), 2);
}

void ServerFrame::closeDisplays()
{
    for (LayerCanvas* canvas : displays_) {
        canvas->onFrame = nullptr;
        manager().DetachPane(canvas);
        canvas->Destroy();
    }
    displays_.clear();
    manager().Update();
}

void ServerFrame::onOpenConfiguration()
{
    wxFileDialog dialog(this, "Open a configuration", "", configFile_.string(), "Properties (*.properties)|*.properties|All files (*.*)|*.*",
                        wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dialog.ShowModal() != wxID_OK) return;
    const std::filesystem::path file = dialog.GetPath().ToStdString();
    ConfigResult result;
    const std::optional<ServerConfig> config = config::loadServer(file, result);
    if (!config.has_value()) {
        wxString text;
        for (const auto& error : result.errors) text << wxString::FromUTF8(error) << "\n";
        wxMessageBox("Cannot read the configuration:\n" + text, "ARINC 661 Server", wxOK | wxICON_ERROR, this);
        return;
    }
    for (const auto& warning : result.warnings) logger()->warn("{}", warning);
    stopTransport();
    closeDisplays();
    runtime_.reset();
    config_ = *config;
    configFile_ = std::filesystem::weakly_canonical(file);
    // the tool bar follows the new configuration
    manager().DetachPane(toolBar_);
    toolBar_->Destroy();
    toolBar_ = nullptr;
    uiChoice_ = nullptr;
    loadDefinition();
    buildToolBar();
    manager().Update();
    updateConnectionUi();
    startTransport();
}

// ---------------------------------------------------------------------------
// network
// ---------------------------------------------------------------------------

void ServerFrame::startTransport()
{
    if (transport_ != nullptr) return;
    std::string error;
    transport_ = net::makeServerTransport(config_.network);
    transport_->onMessage([this](std::span<const std::byte> message, const net::Peer& from) {
        onMessageFromNetwork(std::vector<std::byte>(message.begin(), message.end()), from);
    });
    transport_->onError([this](std::string_view what) {
        CallAfter([this, what = std::string(what)] {
            if (log_ != nullptr) log_->appendEntry(LogLevel::Error, "server", what);
        });
    });
    transport_->onState([this](bool running, std::string_view detail) {
        CallAfter([this, running, detail = std::string(detail)] { onNetworkState(running, detail); });
    });
    if (!transport_->start(error)) {
        logger()->error("{}", error);
        if (log_ != nullptr) log_->appendEntry(LogLevel::Error, "server", error);
        transport_.reset();
        connected_ = false;
        updateConnectionUi();
        return;
    }
    connected_ = true;
    logger()->info("Server connected on port {} ({})", config_.network.inputPort, transport_->describe());
    updateConnectionUi();
}

void ServerFrame::stopTransport()
{
    if (transport_ == nullptr) return;
    transport_.reset();
    connected_ = false;
    logger()->info("Server disconnected");
    updateConnectionUi();
}

void ServerFrame::updateConnectionUi()
{
    if (toolBar_ != nullptr) {
        toolBar_->ToggleTool(ID_CONNECT, connected_);
        toolBar_->SetToolBitmap(ID_CONNECT, connected_ ? icons::stop() : icons::play());
        toolBar_->SetToolLabel(ID_CONNECT, connected_ ? "Stop" : "Start");
        toolBar_->SetToolShortHelp(ID_CONNECT, connected_ ? "Stop listening (the User Applications are disconnected)"
                                                          : "Start listening for the User Applications");
        toolBar_->Refresh();
    }
    setStatusText(connected_ ? "Listening on " + wxString::FromUTF8(transport_ != nullptr ? transport_->describe() : "")
                             : wxString("Stopped"),
                   1);
}

void ServerFrame::onToggleConnect()
{
    if (connected_) stopTransport();
    else startTransport();
}

void ServerFrame::onNetworkState(bool running, const std::string& detail)
{
    if (!detail.empty() && log_ != nullptr) log_->appendEntry(running ? LogLevel::Info : LogLevel::Warning, "network", detail);
}

void ServerFrame::onMessageFromNetwork(const std::vector<std::byte>& message, const net::Peer& from)
{
    // the network thread hands the buffer over; the runtime is applied on the GUI thread
    CallAfter([this, message, from] {
        if (runtime_ == nullptr || log_ == nullptr) return;
        ApplyStats stats;
        const auto reply = runtime_->applyMessage(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(message.data()), message.size()), stats);
        onTrace(traceSeen_);
        traceSeen_ = runtime_->trace.size();
        if (!reply.empty() && transport_ != nullptr) {
            const auto bytes = std::as_bytes(std::span<const std::uint8_t>(reply));
            transport_->send(std::span<const std::byte>(bytes.begin(), bytes.size()));
        }
        if (stats.blocks > 0) {
            log_->appendEntry(LogLevel::Info, "server",
                              "Received " + std::to_string(message.size()) + " bytes from " + from.toString() + " (" +
                                  std::to_string(stats.applied) + " applied, " + std::to_string(stats.errors) + " errors)");
        }
        sendNotifications();
    });
}

void ServerFrame::sendNotifications()
{
    if (runtime_ == nullptr || transport_ == nullptr) return;
    const auto reply = runtime_->takeNotifications();
    if (reply.empty()) return;
    const auto bytes = std::as_bytes(std::span<const std::uint8_t>(reply));
    transport_->send(std::span<const std::byte>(bytes.begin(), bytes.size()));
}

/// One line of the log for every trace entry produced since `from`.
void ServerFrame::onTrace(std::size_t from)
{
    if (log_ == nullptr) return;
    const auto& trace = runtime_->trace;
    for (std::size_t i = from; i < trace.size(); ++i) {
        const RuntimeTrace& entry = trace[i];
        const Layer* layer = definition_.findLayer(entry.layer);
        const std::string appli = layer != nullptr ? std::to_string(layer->appliId) : "?";
        std::string line;
        LogLevel level = LogLevel::Info;
        switch (entry.kind) {
        case RuntimeTrace::Kind::Set:
            line = "Received " + std::string(proto::commandName(proto::CmdSetParameter)) + " for layer of appliID " + appli +
                   " and layer ID " + std::to_string(entry.layer) + ": " + entry.text;
            break;
        case RuntimeTrace::Kind::Request:
            line = "Received " + std::string(proto::commandName(proto::CmdUaRequest)) + " for layer of appliID " + appli +
                   " and layer ID " + std::to_string(entry.layer) + ": " + entry.text;
            break;
        case RuntimeTrace::Kind::Error:
            line = std::string("Exception ") + std::string(proto::errorName(entry.id)) + ": " + entry.text;
            level = LogLevel::Error;
            break;
        case RuntimeTrace::Kind::Event:
            line = "Event " + entry.text + " for widget " + std::to_string(entry.widget);
            break;
        case RuntimeTrace::Kind::Note:
            line = "Event " + entry.text + " for layer of appliID " + appli + " and layerID " + std::to_string(entry.layer);
            break;
        }
        log_->appendEntry(level, "runtime", line);
    }
}

void ServerFrame::onDisplayCursor(const Layer* layer, double x, double y)
{
    if (layer == nullptr) {
        setStatusText(wxString::Format("%zu layer%s", definition_.layers.size(), definition_.layers.size() == 1 ? "" : "s"), 0);
        return;
    }
    setStatusText(wxString::Format("%s: %d, %d", layerName(*layer), static_cast<int>(x), static_cast<int>(y)), 0);
}

void ServerFrame::onLogAppend(LogLevel level)
{
    if (level >= LogLevel::Warning) showOutputPane();
}

void ServerFrame::onPerformanceOptions(wxCommandEvent&)
{
    wxDialog dialog(this, wxID_ANY, "Performance options");
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto* grid = new wxFlexGridSizer(2, FromDIP(8), FromDIP(8));
    grid->AddGrowableCol(1);
    grid->Add(new wxStaticText(&dialog, wxID_ANY, "Channel"), 0, wxALIGN_CENTER_VERTICAL);
    auto* channels = new wxChoice(&dialog, wxID_ANY);
    channels->Append(wxString::FromUTF8(config_.network.name));
    channels->SetSelection(0);
    channels->Disable(); // one channel
    grid->Add(channels, 1, wxEXPAND);
    grid->Add(new wxStaticText(&dialog, wxID_ANY, "Results"), 0, wxALIGN_CENTER_VERTICAL);
    auto* detailed = new wxCheckBox(&dialog, wxID_ANY, "Detailed (every message in the log)");
    detailed->SetValue(log_->levelFilter() == LogLevel::Debug);
    grid->Add(detailed, 1, wxEXPAND);
    sizer->Add(grid, 0, wxEXPAND | wxALL, FromDIP(12));
    auto* buttons = new wxStdDialogButtonSizer();
    buttons->AddButton(new wxButton(&dialog, wxID_OK));
    buttons->AddButton(new wxButton(&dialog, wxID_CANCEL));
    buttons->Realize();
    sizer->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(8));
    dialog.SetSizer(sizer);
    dialog.Fit();
    dialog.CentreOnParent();
    if (dialog.ShowModal() == wxID_OK) {
        log_->setLevelFilter(detailed->GetValue() ? LogLevel::Debug : LogLevel::Info);
    }
}

void ServerFrame::onClose(wxCloseEvent&)
{
    stopTransport();
    for (LayerCanvas* canvas : displays_) canvas->onFrame = nullptr;
    closeWindow();
}

} // namespace arinc661::wxui
