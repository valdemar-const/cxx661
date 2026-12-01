#include "arinc661/wx/frames.h"

#include <map>

#include <wx/button.h>
#include <wx/filedlg.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/notebook.h>
#include <wx/sizer.h>
#include <wx/splitter.h>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/logging.h"

namespace arinc661::wxui {

namespace {

enum {
    ID_LOAD = wxID_HIGHEST + 1,
    ID_CONNECT,
    ID_ABOUT,
};

std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::client);
}

} // namespace

ClientFrame::ClientFrame(const ClientConfig& config, const std::filesystem::path& configFile,
                         const StartupOptions& startup)
    : FrameBase(startup), config_(config), configFile_(configFile)
{
}

ClientFrame::~ClientFrame()
{
    disconnect();
}

bool ClientFrame::create()
{
    if (!createWindow("ARINC 661 Client", wxSize(960, 720))) return false;
    buildMenu();
    buildContent();
    Bind(wxEVT_CLOSE_WINDOW, &ClientFrame::onClose, this);
    definition_.catalog = &WidgetCatalog::forSupplement(config_.common.supplement);
    definition_.supplement = config_.common.supplement;
    if (!config_.definitionFiles.empty()) loadFiles(config_.definitionFiles);
    show();
    armScreenshot();
    return true;
}

void ClientFrame::buildMenu()
{
    wxMenuBar* bar = new wxMenuBar();
    wxMenu* help = new wxMenu();
    help->Append(ID_ABOUT, "About");
    bar->Append(help, "Help");
    SetMenuBar(bar);
    Bind(wxEVT_MENU, &FrameBase::onAbout, this, ID_ABOUT);
}

void ClientFrame::buildToolbar(wxSizer* parent)
{
    // the "Connexion" toolbar of the reference client: Load, then the Connect toggle
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    auto* load = new wxButton(this, ID_LOAD, "Load");
    load->Bind(wxEVT_BUTTON, &ClientFrame::onLoad, this);
    row->Add(load, 0, wxALL, 4);
    connectButton_ = new wxButton(this, ID_CONNECT, "Connect");
    connectButton_->Bind(wxEVT_BUTTON, &ClientFrame::onToggleConnect, this);
    connectButton_->Disable(); // until a Definition File is loaded
    row->Add(connectButton_, 0, wxALL, 4);
    parent->Add(row, 0, wxEXPAND);
}

void ClientFrame::buildContent()
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    SetSizer(sizer);
    buildToolbar(sizer);
    auto* notebook = new wxNotebook(this, wxID_ANY);
    auto* page = new wxPanel(notebook);
    auto* horizontal = new wxSplitterWindow(page, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    auto* left = new wxSplitterWindow(horizontal, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    tree_ = new WidgetTreePanel(left, "Layers");
    tree_->setRootLabel("Empty");
    messages_ = new MessagePanel(left);
    left->SplitHorizontally(tree_, messages_, 300);
    left->SetMinimumPaneSize(120);
    element_ = new ElementPanel(horizontal);
    horizontal->SplitVertically(left, element_, 400);
    horizontal->SetMinimumPaneSize(200);
    auto* pageSizer = new wxBoxSizer(wxVERTICAL);
    pageSizer->Add(horizontal, 1, wxEXPAND);
    page->SetSizer(pageSizer);
    notebook->AddPage(page, "Tree");
    sizer->Add(notebook, 1, wxEXPAND);
    log_ = new LogPanel(this);
    log_->setMaximumLines(config_.logMaximumLines);
    log_->attachLogging();
    sizer->Add(log_, 0, wxEXPAND | wxALL, 4);
    log_->SetMinSize(wxSize(-1, 140));
    SetSizer(sizer);

    tree_->onSelect = [this](const Layer* layer, const Widget* widget) { onTreeSelection(layer, widget); };
    messages_->onSend = [this](std::vector<PendingMessage> batch) { sendMessages(std::move(batch)); };
    element_->onAdd = [this](const PendingMessage& message) { messages_->add(message); };
}

void ClientFrame::loadFiles(const std::vector<std::filesystem::path>& files)
{
    definition_.layers.clear();
    DefinitionLoader loader(*definition_.catalog);
    for (const auto& file : files) {
        LoadResult result = loader.loadDefinitionFile(file, definition_, false);
        for (const auto& error : result.errors) logger()->error("{}", error);
        for (const auto& warning : result.warnings) logger()->debug("{}", warning);
    }
    definition_.fixParents();
    tree_->setDefinition(&definition_);
    tree_->setRootLabel("Layers");
    if (!definition_.layers.empty()) {
        tree_->selectLayer(definition_.layers.front());
    }
    if (connectButton_ != nullptr && !definition_.layers.empty()) connectButton_->Enable();
}

void ClientFrame::onLoad(wxCommandEvent&)
{
    wxFileDialog dialog(this, "Definition File Selection", "", "",
                        "Definition File (*.xml)|*.xml|Binary Definition File (*.bin)|*.bin|All files (*.*)|*.*",
                        wxFD_OPEN | wxFD_FILE_MUST_EXIST | wxFD_MULTIPLE);
    if (dialog.ShowModal() != wxID_OK) return;
    wxArrayString paths;
    dialog.GetPaths(paths);
    std::vector<std::filesystem::path> files;
    for (const auto& path : paths) files.emplace_back(path.ToStdString());
    loadFiles(files);
}

void ClientFrame::connect()
{
    if (transport_ != nullptr) return;
    std::string error;
    transport_ = net::makeClientTransport(config_.network);
    transport_->onMessage([this](std::span<const std::byte> message, const net::Peer& from) {
        onMessageFromCds(std::vector<std::byte>(message.begin(), message.end()), from);
    });
    transport_->onError([this](std::string_view what) {
        CallAfter([this, what = std::string(what)] {
            if (log_ != nullptr) log_->appendLine("CLIENT: " + what, true);
        });
    });
    transport_->onState([this](bool running, std::string_view detail) {
        CallAfter([this, running, detail = std::string(detail)] { onNetworkState(running, detail); });
    });
    if (!transport_->start(error)) {
        logger()->error("{}", error);
        transport_.reset();
        wxMessageBox("Impossible to connect", "ARINC 661 Client", wxOK | wxICON_ERROR, this);
        return;
    }
    connected_ = true;
    connectButton_->SetLabel("Disconnect");
    messages_->setConnected(true);
    element_->setConnected(true);
    logger()->info("Client connected to {}", transport_->describe());
}

void ClientFrame::disconnect()
{
    if (transport_ == nullptr) return;
    transport_.reset();
    connected_ = false;
    if (connectButton_ != nullptr) connectButton_->SetLabel("Connect");
    if (messages_ != nullptr) messages_->setConnected(false);
    if (element_ != nullptr) element_->setConnected(false);
    logger()->info("Client disconnected");
}

void ClientFrame::onToggleConnect(wxCommandEvent&)
{
    if (connected_) {
        disconnect();
    } else {
        connect();
    }
}

void ClientFrame::onNetworkState(bool running, const std::string& detail)
{
    if (!detail.empty() && log_ != nullptr) log_->appendLine("CLIENT: " + detail, !running);
}

void ClientFrame::onTreeSelection(const Layer* layer, const Widget* widget)
{
    selectedLayer_ = layer;
    selectedWidget_ = widget;
    if (layer == nullptr) {
        element_->clear();
        return;
    }
    if (widget != nullptr) {
        element_->showWidget(definition_.catalog, layer, widget);
    } else {
        element_->showLayer(definition_.catalog, layer);
    }
}

/// Text of a value of a notification (for the logger).
std::string describeValue(const PropValue& value)
{
    return CdsRuntime::describe(value);
}

void ClientFrame::onMessageFromCds(const std::vector<std::byte>& message, const net::Peer&)
{
    CallAfter([this, message] {
        if (log_ == nullptr) return;
        const auto endian = config_.network.bigEndian ? proto::Endian::Big : proto::Endian::Little;
        proto::MessageReader reader(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(message.data()), message.size()), endian);
        proto::LayerBlock block;
        while (reader.next(block)) {
            const Layer* layer = definition_.findLayer(block.layer);
            proto::Cursor cursor(block.commands, endian);
            proto::CommandBlock command;
            std::string error;
            while (proto::MessageReader::nextCommand(block, cursor, command, error)) {
                proto::Cursor content(command.content, endian);
                switch (command.id) {
                case proto::NotifyWidgetEvent: {
                    const auto widget = content.u16();
                    content.skip(2); // event origin
                    const auto event = content.u16();
                    const auto* def = layer != nullptr ? definition_.catalog->findEvent(
                                                             layer->findWidget(widget) != nullptr ? layer->findWidget(widget)->type : "",
                                                             event)
                                                       : nullptr;
                    const std::string name = def != nullptr ? def->arincId : hex(event);
                    log_->appendLine("CLIENT: Received widget event " + name + " for widget " + std::to_string(widget) +
                                     " [appliID: " + (layer != nullptr ? std::to_string(layer->appliId) : "?") +
                                     ", layerID: " + std::to_string(block.layer) + "]");
                    break;
                }
                case proto::NotifyLayerEvent: {
                    const auto note = content.u16();
                    log_->appendLine("CLIENT: Received layer notification " + std::string(proto::noteName(note)) +
                                     " for Layer " + (layer != nullptr ? std::to_string(layer->appliId) : "?") + " / " +
                                     std::to_string(block.layer));
                    break;
                }
                case proto::NotifyException: {
                    const auto type = content.u16();
                    log_->appendLine("CLIENT: Received exception " + std::string(proto::errorName(type)) + " for Layer " +
                                     std::to_string(block.layer), true);
                    break;
                }
                default:
                    log_->appendLine("CLIENT: Received command " + std::string(proto::commandName(command.id)));
                    break;
                }
            }
        }
    });
}

void ClientFrame::sendMessages(std::vector<PendingMessage> messages)
{
    if (transport_ == nullptr) {
        wxMessageBox("Error when creating the ARINC 661 Buffer", "ARINC 661 Client", wxOK | wxICON_ERROR, this);
        return;
    }
    const auto endian = config_.network.bigEndian ? proto::Endian::Big : proto::Endian::Little;
    // one layer block per layer, as the reference client does
    std::map<std::uint32_t, std::vector<const PendingMessage*>> perLayer;
    for (const PendingMessage& message : messages) perLayer[message.layer->id].push_back(&message);
    proto::MessageWriter writer(endian);
    for (const auto& [layerId, list] : perLayer) {
        writer.beginLayerBlock(static_cast<std::uint8_t>(layerId & 0xFF), list.front()->layer->context);
        for (const PendingMessage* message : list) encodeMessage(*message, writer);
        writer.endLayerBlock();
    }
    const auto bytes = writer.finish();
    const auto raw = std::as_bytes(std::span<const std::uint8_t>(bytes));
    transport_->send(std::span<const std::byte>(raw.begin(), raw.size()));
    log_->appendLine("CLIENT: Construct " + std::to_string(perLayer.size()) + " blocks to send");
    logger()->info("sent {} bytes", bytes.size());
}

void ClientFrame::onClose(wxCloseEvent&)
{
    disconnect();
    Destroy();
}

} // namespace arinc661::wxui
