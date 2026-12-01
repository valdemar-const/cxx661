#include "arinc661/wx/frames.h"

#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/dialog.h>
#include <wx/menu.h>
#include <wx/sizer.h>
#include <wx/stattext.h>

#include "arinc661/core/logging.h"

namespace arinc661::wxui {

namespace {

enum {
    ID_CONNECT = wxID_HIGHEST + 1,
    ID_UI,
    ID_PERFORMANCE,
    ID_ABOUT,
};

/// Pixels per ARINC 661 unit of the displays: 10000 units = 100 mm = 378 px at 96 dpi.
constexpr double kPixelsPerUnit = 378.0 / 10000.0;

std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::server);
}

} // namespace

// ---------------------------------------------------------------------------
// DisplayFrame
// ---------------------------------------------------------------------------

DisplayFrame::DisplayFrame(const std::string& name, const StartupOptions& startup)
    : FrameBase(startup), name_(name)
{
}

DisplayFrame::~DisplayFrame() = default;

bool DisplayFrame::create(CdsDefinition& def, CdsRuntime& runtime, render::TextRasterizer& text,
                          render::ImageLoader& images, const Color& background)
{
    const long style = wxDEFAULT_FRAME_STYLE & ~wxRESIZE_BORDER & ~wxMAXIMIZE_BOX;
    if (!createWindow(wxString::FromUTF8(name_), wxSize(378, 378), style)) return false;
    canvasOwned_ = new LayerCanvas(this, def, &runtime, text, images, background);
    setCanvas(canvasOwned_);
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    sizer->Add(canvasOwned_, 1, wxEXPAND);
    SetSizer(sizer);
    return true;
}

void DisplayFrame::addLayer(const Layer& layer, int x, int y, int width, int height, double pixelsPerUnit)
{
    layers_.push_back(CanvasLayer{&layer, static_cast<int>(x * pixelsPerUnit), static_cast<int>(y * pixelsPerUnit),
                                  static_cast<int>(width * pixelsPerUnit), static_cast<int>(height * pixelsPerUnit)});
}

void DisplayFrame::finishLayout(int width, int height, double pixelsPerUnit)
{
    const int w = std::max(static_cast<int>(width * pixelsPerUnit), 200);
    const int h = std::max(static_cast<int>(height * pixelsPerUnit), 200);
    SetClientSize(w, h);
    canvasOwned_->SetMinSize(wxSize(w, h));
    canvasOwned_->setLayers(layers_);
}

// ---------------------------------------------------------------------------
// ServerFrame
// ---------------------------------------------------------------------------

ServerFrame::ServerFrame(const ServerConfig& config, const std::filesystem::path& configFile,
                         const StartupOptions& startup)
    : FrameBase(startup), config_(config), configFile_(configFile)
{
}

ServerFrame::~ServerFrame()
{
    stopTransport();
}

bool ServerFrame::create()
{
    if (!createWindow("ARINC 661 Server", wxSize(480, 320))) return false;
    definition_.catalog = &WidgetCatalog::forSupplement(config_.common.supplement);
    definition_.supplement = config_.common.supplement;
    ConfigResult result;
    config::loadDefinition(config_.common, config_.definitionFiles, definition_, result);
    for (const auto& error : result.errors) log::get(log::server)->error("{}", error);
    for (const auto& warning : result.warnings) log::get(log::server)->warn("{}", warning);
    definition_.background = config_.background;
    RuntimeOptions options;
    options.bigEndian = config_.network.bigEndian;
    options.autoVisible = config_.autoVisible;
    runtime_ = std::make_unique<CdsRuntime>(definition_, options);
    runtime_->onNotification = [this] { sendNotifications(); };
    runtime_->onChanged = [this] {
        for (auto& display : displays_) display->canvas().requestRefresh();
    };
    buildMenu();
    buildContent();
    openDisplays();
    Bind(wxEVT_CLOSE_WINDOW, &ServerFrame::onClose, this);
    // server.autoConnect (default true): the UAs can send as soon as the window is up
    startTransport();
    show();
    armScreenshot();
    return true;
}

void ServerFrame::buildMenu()
{
    wxMenuBar* bar = new wxMenuBar();
    wxMenu* tools = new wxMenu();
    tools->Append(ID_PERFORMANCE, "Performance Options");
    bar->Append(tools, "Tools");
    wxMenu* help = new wxMenu();
    help->Append(ID_ABOUT, "About");
    bar->Append(help, "Help");
    SetMenuBar(bar);
    Bind(wxEVT_MENU, &ServerFrame::onPerformanceOptions, this, ID_PERFORMANCE);
    Bind(wxEVT_MENU, &FrameBase::onAbout, this, ID_ABOUT);
}

void ServerFrame::buildContent()
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    if (config_.menus) {
        auto* connection = new wxBoxSizer(wxHORIZONTAL);
        connection->Add(20, 20);
        connectButton_ = new wxButton(this, ID_CONNECT, "Disconnect");
        connectButton_->Bind(wxEVT_BUTTON, &ServerFrame::onToggleConnect, this);
        connection->Add(connectButton_, 0, wxALIGN_CENTER_VERTICAL);
        connection->Add(20, 20);
        if (config_.uiCombo) {
            uiChoice_ = new wxChoice(this, ID_UI);
            uiChoice_->Append("DEFAULT");
            for (const auto& name : config_.common.uiNames) uiChoice_->Append(wxString::FromUTF8(name));
            const int selected = uiChoice_->FindString(wxString::FromUTF8(config_.common.lookAndFeel));
            uiChoice_->SetSelection(selected != wxNOT_FOUND ? selected : 0);
            connection->Add(uiChoice_, 0, wxALIGN_CENTER_VERTICAL);
            connection->Add(20, 20);
        }
        connection->Add(10, 10);
        sizer->Add(connection, 0, wxEXPAND);
    }
    if (config_.logServerArea || !config_.menus) {
        log_ = new LogPanel(this);
        log_->setMaximumLines(config_.logMaximumLines);
        log_->attachLogging();
        sizer->Add(log_, 1, wxEXPAND | wxALL, 4);
    }
    SetSizer(sizer);
}

void ServerFrame::openDisplays()
{
    const double ppu = kPixelsPerUnit * config_.zoomFactor;
    const auto& catalog = WidgetCatalog::forSupplement(config_.common.supplement);
    (void)catalog;
    int offset = 0;
    if (!config_.cockpit.displays.empty()) {
        // windowManager=windows: one window per display of the cockpit configuration
        for (const DisplayDef& display : config_.cockpit.displays) {
            auto* frame = new DisplayFrame(display.name.empty() ? "display" : display.name, startup());
            if (!frame->create(definition_, *runtime_, textRasterizer_, imageLoader_, config_.background)) {
                frame->Destroy();
                continue;
            }
            const arinc661::Layout* layout = nullptr;
            for (const arinc661::Layout& candidate : display.layouts) {
                if (candidate.id == display.defaultLayout) layout = &candidate;
            }
            if (layout == nullptr && !display.layouts.empty()) layout = &display.layouts.front();
            if (layout != nullptr) {
                for (const WindowLayout& window : layout->windows) {
                    for (const LayerId layerId : window.layers) {
                        if (const Layer* layer = definition_.findLayer(layerId); layer != nullptr) {
                            frame->addLayer(*layer, window.x, window.y, window.width, window.height, ppu);
                        } else {
                            logger()->warn("display {}: layer {} is not defined", display.name, layerId);
                        }
                    }
                }
            }
            frame->finishLayout(display.width, display.height, ppu);
            displays_.push_back(frame);
        }
    } else {
        // windowManager=basic: one window per Definition File, its layers stacked
        std::vector<std::pair<std::filesystem::path, std::vector<const Layer*>>> files;
        for (const Layer& layer : definition_.layers) {
            auto it = std::find_if(files.begin(), files.end(), [&](const auto& f) { return f.first == layer.file; });
            if (it == files.end()) it = files.emplace(files.end(), layer.file, std::vector<const Layer*>{});
            it->second.push_back(&layer);
        }
        for (const auto& [file, layers] : files) {
            auto* frame = new DisplayFrame(file.stem().string(), startup());
            if (!frame->create(definition_, *runtime_, textRasterizer_, imageLoader_, config_.background)) {
                frame->Destroy();
                continue;
            }
            int width = 0;
            int height = 0;
            for (const Layer* layer : layers) {
                frame->addLayer(*layer, 0, 0, layer->width, layer->height, ppu);
                width = std::max(width, static_cast<int>(layer->width));
                height = std::max(height, static_cast<int>(layer->height));
            }
            frame->finishLayout(width > 0 ? width : 10000, height > 0 ? height : 10000, ppu);
            displays_.push_back(frame);
        }
    }
    // the displays open to the right of the console, one after the other
    const wxSize console = GetClientSize();
    int x = 40 + console.GetWidth() + 20;
    for (DisplayFrame* display : displays_) {
        display->SetPosition(wxPoint(x, 40));
        x += display->GetClientSize().GetWidth() + 20;
        display->show();
    }
    (void)offset;
}

void ServerFrame::closeDisplays()
{
    for (DisplayFrame* display : displays_) display->Close(true);
    displays_.clear();
}

void ServerFrame::startTransport()
{
    if (transport_ != nullptr) return;
    std::string error;
    transport_ = net::makeServerTransport(config_.network);
    transport_->onMessage([this](std::span<const std::byte> message, const net::Peer& from) {
        onMessageFromNetwork(std::vector<std::byte>(message.begin(), message.end()), from);
    });
    transport_->onError([this](std::string_view what) { CallAfter([this, what = std::string(what)] { log_->appendLine("SERVER: " + what, true); }); });
    transport_->onState([this](bool running, std::string_view detail) {
        CallAfter([this, running, detail = std::string(detail)] { onNetworkState(running, detail); });
    });
    if (!transport_->start(error)) {
        logger()->error("{}", error);
        transport_.reset();
        connected_ = false;
        if (connectButton_ != nullptr) connectButton_->SetLabel("Connect");
        return;
    }
    connected_ = true;
    logger()->info("Server connected on port {} ({})", config_.network.inputPort, transport_->describe());
}

void ServerFrame::stopTransport()
{
    if (transport_ == nullptr) return;
    transport_.reset();
    connected_ = false;
    if (connectButton_ != nullptr) connectButton_->SetLabel("Connect");
    logger()->info("Server disconnected");
}

void ServerFrame::onToggleConnect(wxCommandEvent&)
{
    if (connected_) {
        stopTransport();
    } else {
        startTransport();
    }
}

void ServerFrame::onNetworkState(bool running, const std::string& detail)
{
    if (!detail.empty() && log_ != nullptr) log_->appendLine("SERVER: " + detail, !running);
}

void ServerFrame::onMessageFromNetwork(const std::vector<std::byte>& message, const net::Peer& from)
{
    // the network thread hands the buffer over; the runtime is applied on the GUI thread
    CallAfter([this, message, from] {
        if (runtime_ == nullptr) return;
        ApplyStats stats;
        const auto reply = runtime_->applyMessage(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(message.data()), message.size()), stats);
        onTrace(traceSeen_);
        traceSeen_ = runtime_->trace.size();
        if (!reply.empty() && transport_ != nullptr) {
            const auto bytes = std::as_bytes(std::span<const std::uint8_t>(reply));
            transport_->send(std::span<const std::byte>(bytes.begin(), bytes.size()));
        }
        if (log_ != nullptr && stats.blocks > 0) {
            log_->appendLine("SERVER: Received " + std::to_string(message.size()) + " bytes from " + from.toString() +
                             " (" + std::to_string(stats.applied) + " applied, " + std::to_string(stats.errors) + " errors)");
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

/// One line of the logger for every trace entry produced since `from`.
void ServerFrame::onTrace(std::size_t from)
{
    if (log_ == nullptr) return;
    const auto& trace = runtime_->trace;
    for (std::size_t i = from; i < trace.size(); ++i) {
        const RuntimeTrace& entry = trace[i];
        const Layer* layer = definition_.findLayer(entry.layer);
        const std::string appli = layer != nullptr ? std::to_string(layer->appliId) : "?";
        std::string line;
        bool error = false;
        switch (entry.kind) {
        case RuntimeTrace::Kind::Set:
            line = "SERVER: Received " + std::string(proto::commandName(proto::CmdSetParameter)) + " for Layer of AppliID " +
                   appli + " and Layer ID " + std::to_string(entry.layer) + " from client: " + entry.text;
            break;
        case RuntimeTrace::Kind::Request:
            line = "SERVER: Received " + std::string(proto::commandName(proto::CmdUaRequest)) + " for Layer of AppliID " +
                   appli + " and Layer ID " + std::to_string(entry.layer) + " from client: " + entry.text;
            break;
        case RuntimeTrace::Kind::Error:
            line = "SERVER: Exception event: " + std::string(proto::errorName(entry.id)) + " (" + entry.text + ")";
            error = true;
            break;
        case RuntimeTrace::Kind::Event:
            line = "SERVER: Event " + entry.text + " for widget " + std::to_string(entry.widget);
            break;
        case RuntimeTrace::Kind::Note:
            line = "SERVER: Event " + entry.text + " for layer of AppliID " + appli + " and LayerID " +
                   std::to_string(entry.layer);
            break;
        }
        log_->appendLine(line, error);
    }
}

void ServerFrame::reloadDefinition()
{
    // not bound in this version: the configuration is read at start-up
}

void ServerFrame::onOpenConfig()
{
}

void ServerFrame::onPerformanceOptions(wxCommandEvent&)
{
    wxDialog dialog(this, wxID_ANY, "Performance");
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    row->Add(new wxStaticText(&dialog, wxID_ANY, "Channel Selection"), 0, wxALIGN_CENTER_VERTICAL | wxALL, 8);
    auto* channels = new wxChoice(&dialog, wxID_ANY);
    channels->Append("channel");
    channels->SetSelection(0);
    channels->Disable(); // one channel
    row->Add(channels, 0, wxALIGN_CENTER_VERTICAL | wxALL, 8);
    sizer->Add(row, 0, wxEXPAND);
    auto* detailed = new wxCheckBox(&dialog, wxID_ANY, "Detailed Results");
    sizer->Add(detailed, 0, wxALL, 8);
    auto* buttons = new wxStdDialogButtonSizer();
    buttons->AddButton(new wxButton(&dialog, wxID_YES, "Yes"));
    buttons->AddButton(new wxButton(&dialog, wxID_NO, "No"));
    buttons->Realize();
    sizer->Add(buttons, 0, wxEXPAND | wxALL, 8);
    dialog.SetSizer(sizer);
    dialog.Fit();
    dialog.CentreOnParent();
    dialog.ShowModal();
}

void ServerFrame::onClose(wxCloseEvent&)
{
    stopTransport();
    closeDisplays();
    // the displays were closed above; they destroy themselves with their windows
    displays_.clear();
    Destroy();
}

} // namespace arinc661::wxui
