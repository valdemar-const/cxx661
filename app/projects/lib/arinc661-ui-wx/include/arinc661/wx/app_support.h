// Shared plumbing of the three wxWidgets programs: command line handling
// (including the --screenshot option used by automated checks), window
// placement that does not steal focus, and logging into a panel.
#pragma once

#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include <wx/app.h>

#include <wx/frame.h>

#include "arinc661/wx/export.h"

namespace arinc661::wxui {

/// What the command line asked for.
struct ARINC661_UI_WX_API StartupOptions {
    /// `--screenshot <file.png>`: start, draw about 120 frames, save the
    /// window picture, exit. Empty when not requested.
    std::filesystem::path screenshot;
    /// `--config <file>` or the first free argument.
    std::filesystem::path config;
    /// `--file <file>`: a Definition File to open (editor).
    std::filesystem::path openFile;
    /// Number of frames drawn before the screenshot is taken (default 120).
    int screenshotFrames{120};
    /// Message shown in a dialog before anything else (bad arguments).
    std::string error;

    [[nodiscard]] bool screenshotMode() const { return !screenshot.empty(); }
};

ARINC661_UI_WX_API StartupOptions parseCommandLine(int argc, char** argv);

/// Base of the three programs: image handlers, command line, default
/// configuration lookup (working directory, then the program's directory).
class ARINC661_UI_WX_API ToolkitApp : public wxApp {
public:
    /// `factory` creates the main window for the startup options (may return null).
    using FrameFactory = std::function<wxFrame*(const StartupOptions&)>;

    ToolkitApp(const char* programName, const char* defaultConfigName, FrameFactory factory);

    bool OnInit() override;
    int OnExit() override;

    [[nodiscard]] std::filesystem::path configPath() const { return configPath_; }

private:
    std::string programName_;
    std::string defaultConfigName_;
    FrameFactory factory_;
    std::filesystem::path configPath_;
};

/// Fills `config` with the configuration path to use: the given path, the
/// default name in the working directory, or next to the program.
ARINC661_UI_WX_API bool resolveConfigPath(const std::filesystem::path& given, const char* defaultName,
                                          std::filesystem::path& config);

/// Call before the frame is created: the window will not take the focus when
/// it appears (screenshot mode).
ARINC661_UI_WX_API void prepareNonActivating(wxFrame* frame);
/// Call after the frame is shown: on Windows also puts it behind the other
/// windows (a covered window still draws there; elsewhere it may stop).
ARINC661_UI_WX_API void lowerBehindOthers(wxWindow* window);

/// Rectangle of the native window on the display (decorations included where
/// the platform has them).
[[nodiscard]] ARINC661_UI_WX_API wxRect nativeWindowRect(wxWindow* window);
/// Picture of a window and its widgets, drawn off screen by the platform
/// (independent of what the display shows); an empty image where the platform
/// cannot do it.
[[nodiscard]] ARINC661_UI_WX_API wxImage renderWindowOffScreen(wxWindow* window);
/// Saves the client area picture of a wxGLCanvas (OpenGL read-back) as PNG.
class LayerCanvas;
ARINC661_UI_WX_API bool saveCanvasPicture(LayerCanvas& canvas, const std::filesystem::path& file);

/// Simple "About" box with the toolkit name, version and the GUI/OpenGL stacks.
ARINC661_UI_WX_API void showAbout(wxWindow* parent, const std::string& program);

/// Version of the toolkit ("0.1.0").
ARINC661_UI_WX_API std::string_view toolkitVersion();

} // namespace arinc661::wxui
