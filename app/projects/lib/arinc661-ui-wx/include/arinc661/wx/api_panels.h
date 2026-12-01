// The panes and dialogs of the editor that belong to its API: the history
// of the changes, the Lua console and the settings dialog ([rpc], [script]
// and the MCP configuration to copy). They show what the command layer
// (arinc661-editor-core) and the script runtime (arinc661-script) produce.
#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>

#include <wx/dialog.h>
#include <wx/panel.h>

#include "arinc661/editor/document.h"
#include "arinc661/editor/settings.h"
#include "arinc661/editor/value.h"
#include "arinc661/script/runtime.h"
#include "arinc661/wx/export.h"

class wxButton;
class wxCheckBox;
class wxListView;
class wxSpinCtrl;
class wxTextCtrl;

namespace arinc661::wxui {

// ---------------------------------------------------------------------------
// HistoryPanel
// ---------------------------------------------------------------------------

/// The history of changes of the current Definition File: one row per entry
/// (position, time, what changed, kind), the current position marked, the
/// entries that a redo would bring back drawn muted. A click goes to the
/// entry; the rows come from history.list of the command layer.
class ARINC661_UI_WX_API HistoryPanel final : public wxPanel {
public:
    explicit HistoryPanel(wxWindow* parent);
    /// Shows the entries of `history` (nullptr: no document, the list is empty).
    void setHistory(const editor::History* history);
    /// Goes to the entry `index` (a click on its row).
    std::function<void(std::ptrdiff_t index)> onGoto;

private:
    void onActivated(int row);

    const editor::History* history_{nullptr};
    wxListView* list_{nullptr};
};

// ---------------------------------------------------------------------------
// ConsolePanel
// ---------------------------------------------------------------------------

/// The Lua console: a multi-line input, "Run" (Ctrl+Enter), "Clear", and the
/// log of the runs (print lines, errors with the hints of the API). The same
/// interpreter and the same functions as eval_script of the server.
class ARINC661_UI_WX_API ConsolePanel final : public wxPanel {
public:
    explicit ConsolePanel(wxWindow* parent);
    /// Appends the lines of a run (print/info/error) and its outcome.
    void appendResult(const script::ScriptResult& result);
    /// Appends one line of the program (a hint, a state).
    void appendLine(const std::string& line, bool error = false);
    /// The script editor is disabled while a script runs.
    void setBusy(bool busy);
    /// Runs `source` (the Run button, Ctrl+Enter); runs the selection when there is one.
    std::function<void(const std::string& source)> onRun;

private:
    void onRunClicked();
    void onClear();
    void onKeyDown(wxKeyEvent& event);

    wxTextCtrl* input_{nullptr};
    wxTextCtrl* output_{nullptr};
    wxButton* run_{nullptr};
    bool busy_{false};
};

// ---------------------------------------------------------------------------
// SettingsDialog
// ---------------------------------------------------------------------------

/// The settings of the editor's API: the local management server ([rpc]:
/// enabled, host, port and the fallback ports, the token) and the script
/// sandbox ([script]: directories, instruction and time limits). "Copy MCP
/// config" puts the configuration of the MCP shim for opencode on the
/// clipboard.
class ARINC661_UI_WX_API SettingsDialog final : public wxDialog {
public:
    SettingsDialog(wxWindow* parent, const editor::AppSettings& settings, const std::filesystem::path& shimPath);
    /// The edited settings (the fields of the dialog).
    [[nodiscard]] editor::AppSettings settings() const;
    /// The JSON text of the opencode configuration for the shim on the given port.
    [[nodiscard]] static std::string mcpConfigJson(const std::filesystem::path& shimPath, int port, const std::string& token);

private:
    void onCopyMcp(wxCommandEvent&);

    wxCheckBox* rpcEnabled_{nullptr};
    wxTextCtrl* host_{nullptr};
    wxSpinCtrl* port_{nullptr};
    wxTextCtrl* fallback_{nullptr};
    wxTextCtrl* token_{nullptr};
    wxTextCtrl* dirs_{nullptr};
    wxSpinCtrl* instructionLimit_{nullptr};
    wxSpinCtrl* timeLimit_{nullptr};
    std::filesystem::path shimPath_;
};

} // namespace arinc661::wxui
