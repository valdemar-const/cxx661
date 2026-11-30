// The main windows of the three programs (CDS server, UA test client,
// Definition File editor). They own the model and wire panels, canvas and
// network together; all toolkit logic lives in the arinc661 libraries.
#pragma once

#include <filesystem>
#include <memory>
#include <vector>

#include <wx/checkbox.h>
#include <wx/choice.h>
#include <wx/frame.h>
#include <wx/spinctrl.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>

#include "arinc661/core/config.h"
#include "arinc661/core/model.h"
#include "arinc661/core/runtime.h"
#include "arinc661/net/transport.h"
#include "arinc661/wx/app_support.h"
#include "arinc661/wx/export.h"
#include "arinc661/wx/gl_canvas.h"
#include "arinc661/wx/panels.h"
#include "arinc661/wx/rasterizer.h"

namespace arinc661::wxui {

/// Everything a window needs for the screenshot check and the about box.
class ARINC661_UI_WX_API FrameBase : public wxFrame {
public:
    FrameBase(const StartupOptions& startup);
    ~FrameBase() override;

    /// Step 1: creates the native window (children can be added afterwards).
    bool createWindow(const wxString& title, const wxSize& size = wxSize(1280, 800));
    /// Step 2: shows the window; in screenshot mode without taking focus and
    /// (on Windows) behind the other windows.
    bool show();
    void takeScreenshot(std::uint64_t frame);
    bool saveWindowPicture(const std::filesystem::path& file);
    void onAbout(wxCommandEvent&);
    // in screenshot mode the window never asks for the focus
    bool AcceptsFocus() const override { return !startup_.screenshotMode(); }
    bool AcceptsFocusFromKeyboard() const override { return !startup_.screenshotMode(); }

    [[nodiscard]] const StartupOptions& startup() const { return startup_; }
    void setCanvas(LayerCanvas* canvas) { canvas_ = canvas; }

private:
    StartupOptions startup_;
    LayerCanvas* canvas_{nullptr};
    bool screenshotDone_{false};
};

class ARINC661_UI_WX_API ServerFrame final : public FrameBase {
public:
    ServerFrame(const ServerConfig& config, const std::filesystem::path& configFile, const StartupOptions& startup);
    ~ServerFrame() override;

    bool create();
    void reloadDefinition();

private:
    void buildMenu();
    void buildContent();
    void startTransport();
    void stopTransport();
    void onMessageFromNetwork(const std::vector<std::byte>& message);
    void onNetworkState(bool running, const std::string& detail);
    void sendNotifications();
    void updateStatus();
    void onOpenConfig();
    void onClose(wxCloseEvent&);
    void onViewOption(wxCommandEvent& event);

    ServerConfig config_;
    std::filesystem::path configFile_;
    CdsDefinition definition_;
    std::unique_ptr<CdsRuntime> runtime_;
    std::unique_ptr<net::Transport> transport_;
    TextRasterizerWx textRasterizer_;
    ImageLoaderWx imageLoader_;
    WidgetTreePanel* tree_{nullptr};
    PropertyPanel* properties_{nullptr};
    LogPanel* log_{nullptr};
    LayerCanvas* canvas_{nullptr};
    render::RenderOptions renderOptions_;
    bool gridItem_{false};
    bool framesItem_{false};
};

class ARINC661_UI_WX_API ClientFrame final : public FrameBase {
public:
    ClientFrame(const ClientConfig& config, const std::filesystem::path& configFile, const StartupOptions& startup);
    ~ClientFrame() override;

    bool create();

private:
    void buildMenu();
    void buildContent();
    void loadDefinition();
    void connect();
    void disconnect();
    void onNetworkState(bool running, const std::string& detail);
    void onMessageFromCds(const std::vector<std::byte>& message);
    void onTreeSelection(const Layer* layer, const Widget* widget);
    void fillParameterList();
    void showValueEditor();
    void sendParameter();
    void sendLayerCommand(proto::Command command);
    void logHex(const char* direction, const std::vector<std::byte>& message);
    void onClose(wxCloseEvent&);

    ClientConfig config_;
    std::filesystem::path configFile_;
    CdsDefinition definition_;
    std::unique_ptr<net::Transport> transport_;
    TextRasterizerWx textRasterizer_;
    ImageLoaderWx imageLoader_;
    WidgetTreePanel* tree_{nullptr};
    LogPanel* log_{nullptr};
    LayerCanvas* canvas_{nullptr};
    wxChoice* protocol_{nullptr};
    wxTextCtrl* host_{nullptr};
    wxSpinCtrl* port_{nullptr};
    wxSpinCtrl* outputPort_{nullptr};
    wxCheckBox* bigEndian_{nullptr};
    wxButton* connectButton_{nullptr};
    wxChoice* parameter_{nullptr};
    wxPanel* valuePanel_{nullptr};
    wxCheckBox* boolValue_{nullptr};
    wxSpinCtrl* intValue_{nullptr};
    wxTextCtrl* textValue_{nullptr};
    wxStaticText* widgetInfo_{nullptr};
    const Layer* selectedLayer_{nullptr};
    const Widget* selectedWidget_{nullptr};
    std::vector<ParamSpec> parameters_;
};

class ARINC661_UI_WX_API EditorFrame final : public FrameBase {
public:
    EditorFrame(const EditorConfig& config, const StartupOptions& startup);
    ~EditorFrame() override;

    bool create();
    /// Opens a Definition File; false when it cannot be read (already logged).
    bool openFile(const std::filesystem::path& file);

private:
    void buildMenu();
    void buildContent();
    bool save(bool saveAs);
    void newDefinition();
    void markModified(bool modified);
    void refreshTree();
    void onTreeSelection(const Layer* layer, const Widget* widget);
    void onContextMenu(Layer* layer, Widget* widget, wxPoint point);
    void addWidget(Layer& layer, Widget* parent);
    void deleteWidget(Layer& layer, Widget& widget);
    void addLayer();
    void onPropertyEdited(const Widget* widget, const std::string& name, const std::string& rawText);
    void showLayer(const Layer* layer);
    void onClose(wxCloseEvent&);

    EditorConfig config_;
    CdsDefinition definition_;
    std::filesystem::path file_;
    bool modified_{false};
    TextRasterizerWx textRasterizer_;
    ImageLoaderWx imageLoader_;
    WidgetTreePanel* tree_{nullptr};
    PropertyPanel* properties_{nullptr};
    LogPanel* log_{nullptr};
    LayerCanvas* canvas_{nullptr};
    wxTextCtrl* xmlPreview_{nullptr};
    const Layer* selectedLayer_{nullptr};
};

} // namespace arinc661::wxui
