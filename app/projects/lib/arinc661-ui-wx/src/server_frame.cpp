#include "arinc661/wx/frames.h"

#include <wx/filedlg.h>
#include <wx/menu.h>
#include <wx/sizer.h>
#include <wx/splitter.h>
#include <wx/stattext.h>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/logging.h"

namespace arinc661::wxui {

namespace {

constexpr int kIdOpenConfig = wxID_HIGHEST + 1;
constexpr int kIdReload = wxID_HIGHEST + 2;
constexpr int kIdGrid = wxID_HIGHEST + 3;
constexpr int kIdFrames = wxID_HIGHEST + 4;
constexpr int kIdAbout = wxID_ABOUT;

std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::server);
}

} // namespace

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
    if (!createWindow(wxString::FromUTF8(config_.title))) return false;
    buildMenu();
    buildContent();
    reloadDefinition();
    startTransport();
    canvas_->setOptions(renderOptions_);
    if (!startup().screenshotMode()) canvas_->setAnimation(config_.refreshRate);
    return FrameBase::show();
}

void ServerFrame::buildMenu()
{
    auto* file = new wxMenu;
    file->Append(kIdOpenConfig, "Open &configuration...\tCtrl+O", "Load another server configuration");
    file->Append(kIdReload, "&Reload definition files\tCtrl+R", "Re-read the Definition Files of the configuration");
    file->AppendSeparator();
    file->Append(wxID_EXIT, "E&xit\tCtrl+Q");
    auto* view = new wxMenu;
    view->AppendCheckItem(kIdGrid, "Show &grid\tCtrl+G", "1000-unit grid of the layers");
    view->AppendCheckItem(kIdFrames, "Show widget &frames\tCtrl+F", "Outline of every widget");
    auto* help = new wxMenu;
    help->Append(kIdAbout, "&About...");
    auto* bar = new wxMenuBar;
    bar->Append(file, "&File");
    bar->Append(view, "&View");
    bar->Append(help, "&Help");
    SetMenuBar(bar);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onOpenConfig(); }, kIdOpenConfig);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { reloadDefinition(); }, kIdReload);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(true); }, wxID_EXIT);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { onViewOption(e); }, kIdGrid, kIdFrames);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { onAbout(e); }, kIdAbout);
    Bind(wxEVT_CLOSE_WINDOW, &ServerFrame::onClose, this);
}

void ServerFrame::buildContent()
{
    CreateStatusBar(2);
    const int statusWidths[] = {-1, -1};
    SetStatusWidths(2, statusWidths);

    auto* main = new wxBoxSizer(wxVERTICAL);
    auto* splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    splitter->SetSashGravity(0.25);
    auto* left = new wxPanel(splitter);
    auto* leftSizer = new wxBoxSizer(wxVERTICAL);
    tree_ = new WidgetTreePanel(left);
    properties_ = new PropertyPanel(left);
    properties_->setEditable(false);
    leftSizer->Add(new wxStaticText(left, wxID_ANY, "Layers and widgets"), 0, wxLEFT | wxTOP, 4);
    leftSizer->Add(tree_, 2, wxEXPAND);
    leftSizer->Add(new wxStaticText(left, wxID_ANY, "Parameters (current values)"), 0, wxLEFT | wxTOP, 4);
    leftSizer->Add(properties_, 1, wxEXPAND);
    left->SetSizer(leftSizer);

    auto* right = new wxPanel(splitter);
    auto* rightSizer = new wxBoxSizer(wxVERTICAL);
    canvas_ = new LayerCanvas(right, definition_, nullptr, textRasterizer_, imageLoader_, config_.background);
    log_ = new LogPanel(right);
    log_->attachLogging();
    rightSizer->Add(canvas_, 1, wxEXPAND);
    rightSizer->Add(log_, 0, wxEXPAND | wxTOP, 2);
    log_->SetMinSize(wxSize(-1, 160));
    right->SetSizer(rightSizer);

    splitter->SplitVertically(left, right, 320);
    splitter->SetMinimumPaneSize(200);
    main->Add(splitter, 1, wxEXPAND);
    SetSizer(main);
    setCanvas(canvas_);

    renderOptions_.background = config_.background;
    tree_->onSelect = [this](const Layer*, const Widget* widget) {
        canvas_->setHighlight(widget != nullptr ? widget->id : 0);
        properties_->showWidget(widget);
    };
    canvas_->onWidgetClicked = [this](const Layer& layer, const Widget* widget) { tree_->selectWidget(layer, widget); };
}

void ServerFrame::reloadDefinition()
{
    ConfigResult result;
    definition_ = CdsDefinition{};
    config::loadFiles(config_.files, definition_, result);
    config::applyTables(config_.fonts, config_.palette, definition_);
    for (const auto& error : result.errors) logger()->error("{}", error);
    for (const auto& warning : result.warnings) logger()->warn("{}", warning);
    for (auto& layer : definition_.layers) {
        layer.visible = config_.layersStartVisible;
        layer.active = config_.layersStartActive;
    }
    runtime_ = std::make_unique<CdsRuntime>(definition_);
    runtime_->onChanged = [this] {
        canvas_->requestRefresh();
        properties_->refreshValues();
    };
    runtime_->onNotification = [this] { sendNotifications(); };
    tree_->setDefinition(&definition_);
    std::vector<CanvasLayer> layers;
    for (const auto& layer : definition_.layers) {
        layers.push_back(CanvasLayer{&layer, placementFor(config_, layer.id, layer.context)});
    }
    canvas_->setLayers(std::move(layers));
    if (!definition_.layers.empty()) {
        const Layer& first = definition_.layers.front();
        tree_->selectWidget(first, first.widgets.empty() ? nullptr : &first.widgets.front());
    }
    logger()->info("{} layer(s) loaded from {} definition file(s)", definition_.layers.size(),
                   config_.files.definitions.size());
}

void ServerFrame::startTransport()
{
    stopTransport();
    transport_ = net::makeServerTransport(config_.network);
    // callbacks run on the network thread: hop to the GUI thread with CallAfter
    transport_->onMessage([this](std::span<const std::byte> message, const net::Peer&) {
        CallAfter([this, copy = net::Bytes(message.begin(), message.end())] { onMessageFromNetwork(copy); });
    });
    transport_->onState([this](bool running, std::string_view detail) {
        CallAfter([this, running, d = std::string(detail)] { onNetworkState(running, d); });
    });
    transport_->onError([this](std::string_view what) {
        CallAfter([this, w = std::string(what)] {
            logger()->error("{}", w);
            updateStatus();
        });
    });
    std::string error;
    if (!transport_->start(error)) {
        logger()->error("{}", error);
    }
    updateStatus();
}

void ServerFrame::stopTransport()
{
    if (transport_ != nullptr) {
        transport_->stop();
        transport_.reset();
    }
}

void ServerFrame::onMessageFromNetwork(const std::vector<std::byte>& message)
{
    if (runtime_ == nullptr) return;
    std::vector<std::byte> reply;
    const ApplyStats stats = runtime_->applyMessage(message, reply);
    if (transport_ != nullptr && !reply.empty()) transport_->send(reply);
    SetStatusText(wxString::Format("last message: %zu block(s), %zu applied, %zu error(s)", stats.blocks,
                                   stats.applied, stats.errors),
                  0);
}

void ServerFrame::onNetworkState(bool running, const std::string& detail)
{
    logger()->info("{}: {}", running ? "network" : "network stopped", detail);
    updateStatus();
}

void ServerFrame::sendNotifications()
{
    if (transport_ == nullptr || runtime_ == nullptr) return;
    while (runtime_->hasNotifications()) {
        transport_->send(runtime_->takeNotifications());
    }
}

void ServerFrame::updateStatus()
{
    SetStatusText(transport_ != nullptr
                      ? wxString::Format("%s  -  %zu UA connected", wxString::FromUTF8(transport_->describe()),
                                         transport_->peerCount())
                      : wxString("network stopped"),
                  1);
}

void ServerFrame::onOpenConfig()
{
    wxFileDialog dlg(this, "Open server configuration",
                     wxString::FromUTF8(configFile_.parent_path().string()), wxEmptyString,
                     "TOML configuration (*.toml)|*.toml|All files|*.*", wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK) return;
    ConfigResult result;
    const auto cfg = config::loadServer(dlg.GetPath().ToStdString(), result);
    for (const auto& error : result.errors) logger()->error("{}", error);
    if (!cfg.has_value()) return;
    config_ = *cfg;
    configFile_ = dlg.GetPath().ToStdString();
    SetTitle(wxString::FromUTF8(config_.title));
    reloadDefinition();
    startTransport();
}

void ServerFrame::onViewOption(wxCommandEvent& event)
{
    renderOptions_.showGrid = event.GetId() == kIdGrid ? !renderOptions_.showGrid : renderOptions_.showGrid;
    renderOptions_.showWidgetFrames =
        event.GetId() == kIdFrames ? !renderOptions_.showWidgetFrames : renderOptions_.showWidgetFrames;
    GetMenuBar()->Check(kIdGrid, renderOptions_.showGrid);
    GetMenuBar()->Check(kIdFrames, renderOptions_.showWidgetFrames);
    canvas_->setOptions(renderOptions_);
}

void ServerFrame::onClose(wxCloseEvent&)
{
    stopTransport();
    Destroy();
}

} // namespace arinc661::wxui
