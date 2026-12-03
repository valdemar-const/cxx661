#include "arinc661/wx/frames.h"

#include <map>

#include <wx/config.h>
#include <wx/filedlg.h>
#include <wx/menu.h>
#include <wx/msgdlg.h>
#include <wx/sizer.h>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/logging.h"
#include "arinc661/wx/icons.h"

namespace arinc661::wxui {

namespace {

enum {
    ID_LOAD = wxID_HIGHEST + 1,
    ID_CONNECT,
    ID_ENDPOINT,
    ID_CLEAR_OUTBOX,
    ID_SAVE_LOG,
    ID_ABOUT,
};

constexpr int kMaxEndpoints = 8;

std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::client);
}

/// "udp://127.0.0.1:8080" from the configuration.
wxString endpointText(const NetworkConfig& network)
{
    return wxString::Format("%s://%s:%u", wxString::FromUTF8(toString(network.protocol)),
                            wxString::FromUTF8(network.host), static_cast<unsigned>(network.inputPort));
}

/// Parses "udp://host:port" into the configuration; false when malformed.
bool parseEndpoint(const wxString& text, NetworkConfig& network)
{
    wxString scheme;
    wxString rest;
    if (!text.BeforeFirst(':', &scheme) || !text.AfterFirst(':').StartsWith("//", &rest)) return false;
    const auto protocol = parseProtocol(scheme.ToStdString());
    if (!protocol.has_value()) return false;
    const long colon = static_cast<long>(rest.rfind(':'));
    if (colon == wxNOT_FOUND) return false;
    long port = 0;
    if (!rest.Mid(static_cast<size_t>(colon) + 1).ToLong(&port) || port <= 0 || port > 65535) return false;
    const wxString host = rest.Left(static_cast<size_t>(colon));
    if (host.empty()) return false;
    network.protocol = *protocol;
    network.host = host.ToStdString();
    network.inputPort = static_cast<std::uint16_t>(port);
    return true;
}

} // namespace

ClientFrame::ClientFrame(const ClientConfig& config, const std::filesystem::path& configFile,
                         const StartupOptions& startup)
    : AuiFrame(startup), config_(config), configFile_(configFile)
{
}

ClientFrame::~ClientFrame()
{
    disconnect();
}

bool ClientFrame::create()
{
    if (!createWindow("ARINC 661 Client", wxSize(FromDIP(1280), FromDIP(800)))) return false;
    definition_.catalog = &WidgetCatalog::forSupplement(config_.common.supplement);
    definition_.supplement = config_.common.supplement;
    createStatusBar({"Ready", "Connected to udp://127.0.0.1:8080", "3 layers in 2 Definition Files", "Outbox: 12 messages"});
    buildMenus();
    buildPanes();
    buildToolBar();
    Bind(wxEVT_CLOSE_WINDOW, &ClientFrame::onClose, this);
    if (!config_.definitionFiles.empty()) loadFiles(config_.definitionFiles);
    updateConnectionUi();
    show();
    armScreenshot();
    return true;
}

void ClientFrame::buildMenus()
{
    wxMenu* file = addMenu("&File");
    addMenuItem(file, ID_LOAD, "&Open Definition Files...\tCtrl+O", "Load the layers and widgets of Definition Files",
                icons::fileOpen());
    file->AppendSeparator();
    addMenuItem(file, ID_SAVE_LOG, "Save the &log...", "Save the communication log to a text file", icons::saveFile());
    file->AppendSeparator();
    addMenuItem(file, wxID_EXIT, "E&xit\tCtrl+Q", "Close the client", icons::close());

    viewMenu(); // the panes are listed in it (buildPanes)

    wxMenu* connection = addMenu("&Connection");
    addMenuItem(connection, ID_CONNECT, "&Connect\tCtrl+Shift+C", "Connect to the CDS at the endpoint of the tool bar",
                icons::connect());
    addMenuItem(connection, ID_CLEAR_OUTBOX, "&Clear outbox", "Remove every queued message", icons::erase());

    wxMenu* help = addMenu("&Help");
    addMenuItem(help, ID_ABOUT, "&About ARINC 661 Client", "About the program", icons::info());

    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onLoad(); }, ID_LOAD);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) {
        wxFileDialog dialog(this, "Save the communication log", "", "cxx661-client-log.txt", "Text file (*.txt)|*.txt",
                            wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
        if (dialog.ShowModal() == wxID_OK) log_->saveToFile(dialog.GetPath().ToStdString());
    }, ID_SAVE_LOG);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(true); }, wxID_EXIT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { onToggleConnect(); }, ID_CONNECT);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { outbox_->clear(); }, ID_CLEAR_OUTBOX);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { showAbout(this, "ARINC 661 Client"); }, ID_ABOUT);
}

void ClientFrame::buildPanes()
{
    tree_ = new WidgetTreePanel(this, "Layers");
    tree_->onSelect = [this](const Layer* layer, const Widget* widget) { onTreeSelection(layer, widget); };
    addPane(tree_, wxAuiPaneInfo().Left().Layer(0).Row(0).MinSize(260, 320).BestSize(320, 640), "widgets",
            "Layers & widgets", icons::layers());

    element_ = new ElementPanel(this);
    element_->onAdd = [this](const PendingMessage& message) {
        outbox_->add(message);
        showPane("outbox", true);
    };
    addCentrePane(element_, "element");

    outbox_ = new OutboxPanel(this);
    outbox_->onSend = [this](std::vector<PendingMessage> batch) { sendMessages(std::move(batch)); };
    outbox_->onChanged = [this] { updateStatus(); };
    addPane(outbox_, wxAuiPaneInfo().Right().Layer(0).Row(0).MinSize(280, 320).BestSize(360, 640), "outbox", "Outbox",
            icons::send());

    log_ = new LogPanel(this);
    log_->setMaximumLines(config_.logMaximumLines);
    log_->attachLogging();
    log_->onAppend = [this](LogLevel level) { onLogAppend(level); };
    addPane(log_, wxAuiPaneInfo().Bottom().Layer(0).MinSize(-1, 120).BestSize(-1, 180), "output", "Communication log",
            icons::console());
    finishPanes();
}

void ClientFrame::buildToolBar()
{
    toolBar_ = createToolBar();
    toolBar_->AddTool(ID_LOAD, "Open", icons::fileOpen(), "Open Definition Files (Ctrl+O)");
    toolBar_->AddSeparator();
    toolBar_->AddLabel(wxID_ANY, "CDS:");
    endpoint_ = new wxComboBox(toolBar_, ID_ENDPOINT, endpointText(config_.network), wxDefaultPosition, FromDIP(wxSize(220, -1)), 0,
                               nullptr, wxCB_DROPDOWN | wxTE_PROCESS_ENTER);
    endpoint_->SetToolTip("Endpoint of the CDS: udp://host:port or tcp://host:port (Enter to connect)");
    toolBar_->AddControl(endpoint_, "CDS endpoint");
    toolBar_->AddTool(ID_CONNECT, "Connect", icons::connect(), "Connect to the CDS (Ctrl+Shift+C)");
    toolBar_->AddSeparator();
    toolBar_->AddTool(ID_CLEAR_OUTBOX, "Clear", icons::erase(), "Remove every queued message");
    toolBar_->Realize();
    dockToolBar(toolBar_, "toolbar");

    toolBar_->Bind(wxEVT_TOOL, [this](wxCommandEvent& e) {
        switch (e.GetId()) {
        case ID_LOAD: onLoad(); return;
        case ID_CONNECT: onToggleConnect(); return;
        case ID_CLEAR_OUTBOX: outbox_->clear(); return;
        default: e.Skip();
        }
    });
    endpoint_->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { onEndpoint(); });
    endpoint_->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent&) { onEndpoint(); });

    // the endpoints of the previous sessions
    wxConfigBase* config = wxConfigBase::Get();
    if (config != nullptr) {
        for (int i = 0; i < kMaxEndpoints; ++i) {
            wxString endpoint;
            if (config->Read(settingsPath(wxString::Format("Endpoint%d", i)), &endpoint) && !endpoint.empty() &&
                endpoint_->FindString(endpoint) == wxNOT_FOUND) {
                endpoint_->Append(endpoint);
            }
        }
    }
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
    if (!definition_.layers.empty()) tree_->selectLayer(definition_.layers.front());
    updateStatus();
}

void ClientFrame::onLoad()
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
    setStatusText(wxString::Format("%zu Definition File%s loaded", files.size(), files.size() == 1 ? "" : "s"));
}

void ClientFrame::onEndpoint()
{
    if (!parseEndpoint(endpoint_->GetValue(), config_.network)) {
        wxMessageBox("The endpoint must have the form udp://host:port or tcp://host:port", "ARINC 661 Client", wxOK | wxICON_WARNING, this);
        return;
    }
    // remember the endpoint
    wxConfigBase* config = wxConfigBase::Get();
    if (config != nullptr && !startup().screenshotMode()) {
        const wxString text = endpoint_->GetValue();
        if (endpoint_->FindString(text) == wxNOT_FOUND) endpoint_->Append(text);
        int index = 0;
        for (unsigned int i = 0; i < endpoint_->GetCount() && index < kMaxEndpoints; ++i) {
            config->Write(settingsPath(wxString::Format("Endpoint%d", index)), endpoint_->GetString(i));
            ++index;
        }
        config->Flush();
    }
    if (connected_) {
        disconnect();
        connect();
    }
}

void ClientFrame::connect()
{
    if (transport_ != nullptr) return;
    if (!parseEndpoint(endpoint_->GetValue(), config_.network)) {
        wxMessageBox("The endpoint must have the form udp://host:port or tcp://host:port", "ARINC 661 Client", wxOK | wxICON_WARNING, this);
        return;
    }
    std::string error;
    transport_ = net::makeClientTransport(config_.network);
    transport_->onMessage([this](std::span<const std::byte> message, const net::Peer& from) {
        onMessageFromCds(std::vector<std::byte>(message.begin(), message.end()), from);
    });
    transport_->onError([this](std::string_view what) {
        CallAfter([this, what = std::string(what)] {
            if (log_ != nullptr) log_->appendEntry(LogLevel::Error, "client", what);
        });
    });
    transport_->onState([this](bool running, std::string_view detail) {
        CallAfter([this, running, detail = std::string(detail)] { onNetworkState(running, detail); });
    });
    if (!transport_->start(error)) {
        logger()->error("{}", error);
        log_->appendEntry(LogLevel::Error, "client", error);
        transport_.reset();
        wxMessageBox("Cannot connect to " + endpoint_->GetValue(), "ARINC 661 Client", wxOK | wxICON_ERROR, this);
        return;
    }
    connected_ = true;
    updateConnectionUi();
    logger()->info("Client connected to {}", transport_->describe());
}

void ClientFrame::disconnect()
{
    if (transport_ == nullptr) return;
    transport_.reset();
    connected_ = false;
    if (log_ != nullptr) logger()->info("Client disconnected");
    if (toolBar_ != nullptr) updateConnectionUi();
}

void ClientFrame::updateConnectionUi()
{
    const wxString endpoint = endpoint_ != nullptr ? endpoint_->GetValue() : endpointText(config_.network);
    toolBar_->SetToolLabel(ID_CONNECT, connected_ ? "Disconnect" : "Connect");
    toolBar_->SetToolBitmap(ID_CONNECT, connected_ ? icons::disconnect() : icons::connect());
    toolBar_->SetToolShortHelp(ID_CONNECT, connected_ ? "Disconnect from the CDS (Ctrl+Shift+C)" : "Connect to the CDS (Ctrl+Shift+C)");
    toolBar_->Realize();
    setStatusText(connected_ ? "Connected to " + endpoint : wxString("Disconnected"), 1);
    if (outbox_ != nullptr) outbox_->setConnected(connected_);
    if (element_ != nullptr) element_->setConnected(connected_);
}

void ClientFrame::updateStatus()
{
    // one Definition File per distinct file of the layers
    std::set<std::filesystem::path> files;
    for (const auto& layer : definition_.layers) files.insert(layer.file);
    if (definition_.layers.empty()) setStatusText("No Definition File", 2);
    else setStatusText(wxString::Format("%zu layer%s in %zu Definition File%s", definition_.layers.size(),
                                        definition_.layers.size() == 1 ? "" : "s", files.size(), files.size() == 1 ? "" : "s"),
                       2);
    if (outbox_ != nullptr) {
        setStatusText(outbox_->empty() ? wxString("Outbox: empty")
                                       : wxString::Format("Outbox: %zu message%s", outbox_->count(),
                                                          outbox_->count() == 1 ? "" : "s"),
                       3);
    }
}

void ClientFrame::onToggleConnect()
{
    if (connected_) disconnect();
    else connect();
}

void ClientFrame::onNetworkState(bool running, const std::string& detail)
{
    if (!detail.empty() && log_ != nullptr) log_->appendEntry(running ? LogLevel::Info : LogLevel::Warning, "network", detail);
}

void ClientFrame::onTreeSelection(const Layer* layer, const Widget* widget)
{
    selectedLayer_ = layer;
    selectedWidget_ = widget;
    if (layer == nullptr) {
        element_->clear();
        return;
    }
    if (widget != nullptr) element_->showWidget(definition_.catalog, layer, widget);
    else element_->showLayer(definition_.catalog, layer);
}

void ClientFrame::onMessageFromCds(const std::vector<std::byte>& message, const net::Peer& from)
{
    // the network thread hands the buffer over; it is decoded on the GUI thread
    CallAfter([this, message, from] {
        if (log_ == nullptr) return;
        const auto endian = config_.network.bigEndian ? proto::Endian::Big : proto::Endian::Little;
        proto::MessageReader reader(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(message.data()), message.size()), endian);
        proto::LayerBlock block;
        bool anything = false;
        while (reader.next(block)) {
            const Layer* layer = definition_.findLayer(block.layer);
            proto::Cursor cursor(block.commands, endian);
            proto::CommandBlock command;
            std::string error;
            while (proto::MessageReader::nextCommand(block, cursor, command, error)) {
                anything = true;
                proto::Cursor content(command.content, endian);
                switch (command.id) {
                case proto::NotifyWidgetEvent: {
                    const auto widget = content.u16();
                    content.skip(2); // event origin
                    const auto event = content.u16();
                    const Layer* owner = layer;
                    const Widget* w = owner != nullptr ? owner->findWidget(widget) : nullptr;
                    const auto* def = w != nullptr ? definition_.catalog->findEvent(w->type, event) : nullptr;
                    const std::string name = def != nullptr ? def->arincId : hex(event);
                    log_->appendEntry(LogLevel::Info, "received",
                                      "Widget event " + name + " from widget " + std::to_string(widget) + " (" +
                                          (w != nullptr ? w->name : "?") + "), layer " +
                                          (owner != nullptr ? owner->name : "?") + " [appliID " +
                                          (owner != nullptr ? std::to_string(owner->appliId) : "?") + ", layerID " +
                                          std::to_string(block.layer) + "], from " + from.toString());
                    break;
                }
                case proto::NotifyLayerEvent: {
                    const auto note = content.u16();
                    log_->appendEntry(LogLevel::Info, "received",
                                      std::string("Layer notification ") + std::string(proto::noteName(note)) + " for layer " +
                                          (layer != nullptr ? layer->name : "?") + " [appliID " +
                                          (layer != nullptr ? std::to_string(layer->appliId) : "?") + ", layerID " +
                                          std::to_string(block.layer) + "], from " + from.toString());
                    break;
                }
                case proto::NotifyException: {
                    const auto type = content.u16();
                    log_->appendEntry(LogLevel::Error, "received",
                                      std::string("Exception ") + std::string(proto::errorName(type)) + " for layer " +
                                          std::to_string(block.layer) + ", from " + from.toString());
                    break;
                }
                default:
                    log_->appendEntry(LogLevel::Info, "received",
                                      std::string("Command ") + std::string(proto::commandName(command.id)) + ", from " + from.toString());
                    break;
                }
            }
        }
        if (!anything) log_->appendEntry(LogLevel::Warning, "received", "Empty or malformed message from " + from.toString());
    });
}

void ClientFrame::sendMessages(std::vector<PendingMessage> messages)
{
    if (transport_ == nullptr) {
        wxMessageBox("Connect to the CDS first", "ARINC 661 Client", wxOK | wxICON_ERROR, this);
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
    if (log_ != nullptr) {
        log_->appendEntry(LogLevel::Info, "sent", std::to_string(messages.size()) + " message(s) in " +
                                                   std::to_string(perLayer.size()) + " layer block(s), " +
                                                   std::to_string(bytes.size()) + " bytes to " + transport_->describe());
    }
    logger()->info("sent {} bytes", bytes.size());
}

void ClientFrame::onLogAppend(LogLevel level)
{
    if (level >= LogLevel::Warning) showOutputPane();
}

void ClientFrame::onClose(wxCloseEvent&)
{
    disconnect();
    closeWindow();
}

} // namespace arinc661::wxui
