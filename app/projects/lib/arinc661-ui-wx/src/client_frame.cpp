#include "arinc661/wx/frames.h"

#include <wx/choice.h>
#include <wx/menu.h>
#include <wx/sizer.h>
#include <wx/splitter.h>
#include <wx/stattext.h>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/logging.h"

namespace arinc661::wxui {

namespace {

constexpr int kIdConnect = wxID_HIGHEST + 1;
constexpr int kIdDisconnect = wxID_HIGHEST + 2;
constexpr int kIdSend = wxID_HIGHEST + 3;
constexpr int kIdLayerVisible = wxID_HIGHEST + 4;
constexpr int kIdLayerHide = wxID_HIGHEST + 5;
constexpr int kIdLayerActive = wxID_HIGHEST + 6;
constexpr int kIdLayerInactive = wxID_HIGHEST + 7;
constexpr int kIdAbout = wxID_ABOUT;

std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::client);
}

struct LayerCommand {
    int id;
    proto::Command command;
    const char* label;
};

const LayerCommand kLayerCommands[] = {
    {kIdLayerVisible, proto::Command::LayerVisible, "Layer visible"},
    {kIdLayerHide, proto::Command::LayerHide, "Layer hide"},
    {kIdLayerActive, proto::Command::LayerActive, "Activate"},
    {kIdLayerInactive, proto::Command::LayerInactive, "Inactivate"},
};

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
    if (!createWindow(wxString::FromUTF8(config_.title))) return false;
    buildMenu();
    buildContent();
    loadDefinition();
    return FrameBase::show();
}

void ClientFrame::buildMenu()
{
    auto* file = new wxMenu;
    file->Append(kIdConnect, "&Connect\tCtrl-C", "Connect to the CDS");
    file->Append(kIdDisconnect, "&Disconnect\tCtrl-D");
    file->AppendSeparator();
    file->Append(wxID_EXIT, "E&xit\tCtrl+Q");
    auto* help = new wxMenu;
    help->Append(kIdAbout, "&About...");
    auto* bar = new wxMenuBar;
    bar->Append(file, "&File");
    bar->Append(help, "&Help");
    SetMenuBar(bar);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { connect(); }, kIdConnect);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { disconnect(); }, kIdDisconnect);
    Bind(wxEVT_MENU, [this](wxCommandEvent& e) { onAbout(e); }, kIdAbout);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { Close(true); }, wxID_EXIT);
    Bind(wxEVT_CLOSE_WINDOW, &ClientFrame::onClose, this);
}

void ClientFrame::buildContent()
{
    CreateStatusBar(2);
    const int statusWidths[] = {-1, -1};
    SetStatusWidths(2, statusWidths);

    auto* main = new wxBoxSizer(wxVERTICAL);

    // connection bar
    auto* bar = new wxPanel(this);
    auto* barSizer = new wxBoxSizer(wxHORIZONTAL);
    barSizer->Add(new wxStaticText(bar, wxID_ANY, "Protocol"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    protocol_ = new wxChoice(bar, wxID_ANY);
    protocol_->Append("tcp");
    protocol_->Append("udp");
    protocol_->SetSelection(config_.network.protocol == TransportProtocol::Udp ? 1 : 0);
    barSizer->Add(protocol_, 0, wxRIGHT, 12);
    barSizer->Add(new wxStaticText(bar, wxID_ANY, "Host"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    host_ = new wxTextCtrl(bar, wxID_ANY, wxString::FromUTF8(config_.network.host), wxDefaultPosition, wxSize(150, -1));
    barSizer->Add(host_, 0, wxRIGHT, 12);
    barSizer->Add(new wxStaticText(bar, wxID_ANY, "Port"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    port_ = new wxSpinCtrl(bar, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(100, -1), wxSP_ARROW_KEYS, 1, 65535,
                           static_cast<int>(config_.network.port));
    barSizer->Add(port_, 0, wxRIGHT, 12);
    barSizer->Add(new wxStaticText(bar, wxID_ANY, "Output port (UDP)"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 4);
    outputPort_ = new wxSpinCtrl(bar, wxID_ANY, wxEmptyString, wxDefaultPosition, wxSize(100, -1), wxSP_ARROW_KEYS, 0,
                                 65535, static_cast<int>(config_.network.outputPort));
    barSizer->Add(outputPort_, 0, wxRIGHT, 12);
    bigEndian_ = new wxCheckBox(bar, wxID_ANY, "Big-endian");
    bigEndian_->SetValue(config_.network.bigEndian);
    barSizer->Add(bigEndian_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    connectButton_ = new wxButton(bar, kIdConnect, "Connect");
    barSizer->Add(connectButton_, 0, wxRIGHT, 6);
    barSizer->Add(new wxButton(bar, kIdDisconnect, "Disconnect"), 0, wxRIGHT, 20);
    bar->SetSizer(barSizer);
    connectButton_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { connect(); });
    Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { disconnect(); }, kIdDisconnect);
    // the layer commands go to a second row: the connection line is long enough
    auto* barSizerVertical = new wxBoxSizer(wxVERTICAL);
    barSizerVertical->Add(bar, 0, wxEXPAND);
    auto* layerBar = new wxPanel(this);
    auto* layerSizer = new wxBoxSizer(wxHORIZONTAL);
    layerSizer->Add(new wxStaticText(layerBar, wxID_ANY, "Layer commands (selected layer):"), 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 8);
    for (const LayerCommand& c : kLayerCommands) {
        auto* button = new wxButton(layerBar, c.id, c.label);
        layerSizer->Add(button, 0, wxRIGHT, 4);
        button->Bind(wxEVT_BUTTON, [this, c](wxCommandEvent&) { sendLayerCommand(c.command); });
    }
    layerBar->SetSizer(layerSizer);
    barSizerVertical->Add(layerBar, 0, wxEXPAND | wxTOP, 2);
    main->Add(barSizerVertical, 0, wxEXPAND | wxALL, 4);

    auto* splitter = new wxSplitterWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxSP_LIVE_UPDATE);
    splitter->SetSashGravity(0.3);
    auto* left = new wxPanel(splitter);
    auto* leftSizer = new wxBoxSizer(wxVERTICAL);
    leftSizer->Add(new wxStaticText(left, wxID_ANY, "Layers and widgets of the definition files"), 0, wxLEFT | wxTOP, 4);
    tree_ = new WidgetTreePanel(left);
    leftSizer->Add(tree_, 1, wxEXPAND);
    left->SetSizer(leftSizer);

    auto* right = new wxPanel(splitter);
    auto* rightSizer = new wxBoxSizer(wxVERTICAL);
    canvas_ = new LayerCanvas(right, definition_, nullptr, textRasterizer_, imageLoader_, Color{24, 24, 28, 255});
    render::RenderOptions options;
    options.showWidgetFrames = true;
    canvas_->setOptions(options);
    rightSizer->Add(canvas_, 1, wxEXPAND);
    log_ = new LogPanel(right);
    log_->attachLogging();
    log_->SetMinSize(wxSize(-1, 150));
    rightSizer->Add(log_, 0, wxEXPAND | wxTOP, 2);
    right->SetSizer(rightSizer);
    splitter->SplitVertically(left, right, 380);
    splitter->SetMinimumPaneSize(200);
    main->Add(splitter, 1, wxEXPAND);
    SetSizer(main);
    setCanvas(canvas_);

    // parameter editor lives on the left, under the tree
    auto* editor = new wxPanel(left);
    auto* editorSizer = new wxBoxSizer(wxVERTICAL);
    widgetInfo_ = new wxStaticText(editor, wxID_ANY, "Select a widget in the tree.");
    editorSizer->Add(widgetInfo_, 0, wxALL, 4);
    editorSizer->Add(new wxStaticText(editor, wxID_ANY, "Parameter (runtime-settable)"), 0, wxLEFT | wxRIGHT, 4);
    parameter_ = new wxChoice(editor, wxID_ANY);
    editorSizer->Add(parameter_, 0, wxEXPAND | wxLEFT | wxRIGHT, 4);
    editorSizer->Add(new wxStaticText(editor, wxID_ANY, "Value"), 0, wxLEFT | wxRIGHT | wxTOP, 4);
    valuePanel_ = new wxPanel(editor);
    auto* valueSizer = new wxBoxSizer(wxVERTICAL);
    boolValue_ = new wxCheckBox(valuePanel_, wxID_ANY, "A661_TRUE");
    intValue_ = new wxSpinCtrl(valuePanel_, wxID_ANY, "0", wxDefaultPosition, wxDefaultSize, wxSP_ARROW_KEYS,
                               -2000000000, 2000000000, 0);
    textValue_ = new wxTextCtrl(valuePanel_, wxID_ANY);
    valueSizer->Add(boolValue_, 0, wxEXPAND | wxALL, 2);
    valueSizer->Add(intValue_, 0, wxEXPAND | wxALL, 2);
    valueSizer->Add(textValue_, 0, wxEXPAND | wxALL, 2);
    valuePanel_->SetSizer(valueSizer);
    editorSizer->Add(valuePanel_, 0, wxEXPAND | wxLEFT | wxRIGHT, 4);
    editorSizer->Add(new wxButton(editor, kIdSend, "Send to CDS"), 0, wxALL, 4);
    editor->SetSizer(editorSizer);
    leftSizer->Add(editor, 0, wxEXPAND | wxTOP, 4);
    editor->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { sendParameter(); }, kIdSend);
    parameter_->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { showValueEditor(); });

    tree_->onSelect = [this](const Layer* layer, const Widget* widget) { onTreeSelection(layer, widget); };
}

void ClientFrame::loadDefinition()
{
    ConfigResult result;
    definition_ = CdsDefinition{};
    config::loadFiles(config_.files, definition_, result);
    config::applyTables(config_.fonts, config_.palette, definition_);
    for (const auto& e : result.errors) logger()->error("{}", e);
    for (const auto& w : result.warnings) logger()->warn("{}", w);
    tree_->setDefinition(&definition_);
    std::vector<CanvasLayer> layers;
    for (auto& layer : definition_.layers) {
        layers.push_back(CanvasLayer{&layer, LayerPlacement{}});
    }
    canvas_->setLayers(std::move(layers));
    logger()->info("{} layer(s) loaded; connect to send commands", definition_.layers.size());
}

void ClientFrame::connect()
{
    if (transport_ != nullptr) return;
    config_.network.protocol = protocol_->GetSelection() == 1 ? TransportProtocol::Udp : TransportProtocol::Tcp;
    config_.network.host = host_->GetValue().ToStdString();
    config_.network.port = static_cast<std::uint16_t>(std::clamp(port_->GetValue(), 1, 65535));
    config_.network.outputPort = static_cast<std::uint16_t>(std::clamp(outputPort_->GetValue(), 0, 65535));
    config_.network.bigEndian = bigEndian_->IsChecked();
    transport_ = net::makeClientTransport(config_.network);
    transport_->onMessage([this](std::span<const std::byte> message, const net::Peer&) {
        CallAfter([this, copy = net::Bytes(message.begin(), message.end())] { onMessageFromCds(copy); });
    });
    transport_->onState([this](bool running, std::string_view detail) {
        CallAfter([this, running, d = std::string(detail)] { onNetworkState(running, d); });
    });
    transport_->onError([this](std::string_view what) {
        CallAfter([this, w = std::string(what)] {
            logger()->error("{}", w);
            SetStatusText(wxString::FromUTF8(w), 1);
        });
    });
    std::string error;
    if (!transport_->start(error)) {
        logger()->error("{}", error);
        transport_.reset();
        return;
    }
    connectButton_->Enable(false);
    SetStatusText("connecting to " + wxString::FromUTF8(transport_->describe()), 1);
}

void ClientFrame::disconnect()
{
    if (transport_ == nullptr) return;
    transport_->stop();
    transport_.reset();
    if (connectButton_ != nullptr) connectButton_->Enable(true);
    SetStatusText("disconnected", 1);
}

void ClientFrame::onNetworkState(bool running, const std::string& detail)
{
    logger()->info("{}", detail);
    SetStatusText(wxString::FromUTF8(detail), 1);
    if (!running) disconnect();
}

void ClientFrame::onMessageFromCds(const std::vector<std::byte>& message)
{
    proto::MessageReader reader(message);
    if (!reader.valid()) {
        logger()->warn("invalid message from the CDS: {}", reader.error());
        return;
    }
    proto::CommandBlock block;
    while (reader.next(block)) {
        proto::ByteCursor cursor(block.data, reader.endian());
        const auto command = static_cast<proto::Command>(block.id);
        if (command == proto::Command::NotifyWidgetEvent) {
            const proto::LayerAddress address = cursor.address();
            const WidgetId widgetId = cursor.u32();
            const ParamId paramId = cursor.u16();
            const auto type = static_cast<ParamType>(cursor.u8());
            const PropValue value = cursor.value(type);
            logger()->info("EVENT layer {} / {} widget {} param {:#x} ({}) = {}", address.layer, address.context,
                           widgetId, paramId, paramName(type), toString(value));
        } else if (command == proto::Command::NotifyLayerEvent) {
            const proto::LayerAddress address = cursor.address();
            logger()->info("EVENT layer {} / {}: {}", address.layer, address.context, cursor.string());
        } else if (block.id >= 0x00030000U && block.id < 0x00040000U) {
            const std::uint32_t original = cursor.u32();
            logger()->warn("CDS reported {} for command {:#x}", proto::commandName(block.id), original);
        } else {
            logger()->info("received {} ({} bytes)", proto::commandName(block.id), block.data.size());
        }
    }
}

void ClientFrame::onTreeSelection(const Layer* layer, const Widget* widget)
{
    selectedLayer_ = layer;
    selectedWidget_ = widget;
    if (widget != nullptr && layer != nullptr) {
        widgetInfo_->SetLabel(wxString::Format("%s  (layer %u / %u)", widgetLabel(*widget),
                                               static_cast<unsigned>(layer->id), static_cast<unsigned>(layer->context)));
    } else if (layer != nullptr) {
        widgetInfo_->SetLabel(layerLabel(*layer) + "  - layer commands apply to this layer");
    } else {
        widgetInfo_->SetLabel("Select a widget in the tree.");
    }
    canvas_->setHighlight(widget != nullptr ? widget->id : 0);
    fillParameterList();
}

void ClientFrame::fillParameterList()
{
    parameter_->Clear();
    parameters_.clear();
    if (selectedWidget_ == nullptr) {
        showValueEditor();
        return;
    }
    for (const ParamSpec& spec : WidgetLibrary::standard().paramsOf(selectedWidget_->type)) {
        if (!spec.runtime) continue;
        parameters_.push_back(spec);
        parameter_->Append(wxString::FromUTF8(spec.name + "  (" + std::string(paramName(spec.type)) + ")"));
    }
    if (!parameters_.empty()) parameter_->SetSelection(0);
    showValueEditor();
}

void ClientFrame::showValueEditor()
{
    const int selection = parameter_->GetSelection();
    const ParamSpec* spec = selection >= 0 && selection < static_cast<int>(parameters_.size())
                                ? &parameters_[static_cast<std::size_t>(selection)]
                                : nullptr;
    boolValue_->Show(spec != nullptr && spec->type == ParamType::Bool);
    intValue_->Show(spec != nullptr && spec->type != ParamType::Bool && spec->type != ParamType::Float
                    && spec->type != ParamType::String && spec->type != ParamType::Color
                    && spec->type != ParamType::Structure);
    textValue_->Show(spec != nullptr && !boolValue_->IsShown() && !intValue_->IsShown());
    if (spec != nullptr && selectedWidget_ != nullptr) {
        const Prop* current = selectedWidget_->find(spec->name);
        const std::string raw = current != nullptr ? current->raw : spec->defaultValue;
        if (boolValue_->IsShown()) boolValue_->SetValue(parseBool(raw).value_or(false));
        if (intValue_->IsShown()) intValue_->SetValue(static_cast<int>(parseInteger(raw).value_or(0)));
        if (textValue_->IsShown()) textValue_->SetValue(wxString::FromUTF8(raw));
    }
    valuePanel_->Layout();
}

void ClientFrame::sendParameter()
{
    if (transport_ == nullptr || selectedWidget_ == nullptr || selectedLayer_ == nullptr || parameters_.empty()) {
        logger()->warn("connect to the CDS and select a widget first");
        return;
    }
    const int selection = parameter_->GetSelection();
    if (selection < 0 || selection >= static_cast<int>(parameters_.size())) return;
    const ParamSpec& spec = parameters_[static_cast<std::size_t>(selection)];
    PropValue value;
    if (spec.type == ParamType::Bool) {
        value = PropValue(boolValue_->IsChecked());
    } else if (spec.type == ParamType::Float) {
        value = PropValue(textValue_->GetValue().ToStdString());
    } else if (spec.type == ParamType::String || spec.type == ParamType::Color || spec.type == ParamType::Structure) {
        value = PropValue(textValue_->GetValue().ToStdString());
    } else {
        value = PropValue(static_cast<std::int64_t>(intValue_->GetValue()));
    }
    const PropValue coerced = coerceValue(spec, value);
    if (std::holds_alternative<std::monostate>(coerced)) {
        logger()->warn("'{}' does not fit {} ({})", toString(value), spec.name, paramName(spec.type));
        return;
    }
    const auto endian = config_.network.bigEndian ? proto::Endian::Big : proto::Endian::Little;
    const std::vector<std::byte> message = proto::makeWidgetParameterMessage(
        selectedLayer_->id, selectedLayer_->context, selectedWidget_->id, spec.id, spec.type, coerced, endian);
    logHex("->", message);
    transport_->send(message);
    logger()->info("sent {}.{} = {} to widget {}", selectedWidget_->id, spec.name, toString(coerced),
                   selectedWidget_->id);
}

void ClientFrame::sendLayerCommand(proto::Command command)
{
    if (transport_ == nullptr || selectedLayer_ == nullptr) {
        logger()->warn("connect to the CDS and select a layer in the tree first");
        return;
    }
    const auto endian = config_.network.bigEndian ? proto::Endian::Big : proto::Endian::Little;
    const std::vector<std::byte> message =
        proto::makeLayerCommandMessage(command, selectedLayer_->id, selectedLayer_->context, endian);
    logHex("->", message);
    transport_->send(message);
    logger()->info("sent {} for layer {} / {}", proto::commandName(static_cast<std::uint32_t>(command)),
                   selectedLayer_->id, selectedLayer_->context);
}

void ClientFrame::logHex(const char* direction, const std::vector<std::byte>& message)
{
    logger()->debug("{} {} bytes: {}", direction, message.size(), log::hex(message));
}

void ClientFrame::onClose(wxCloseEvent&)
{
    disconnect();
    Destroy();
}

} // namespace arinc661::wxui
