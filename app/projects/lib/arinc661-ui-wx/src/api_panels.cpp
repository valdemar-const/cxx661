#include "arinc661/wx/api_panels.h"

#include <wx/clipbrd.h>
#include <wx/listctrl.h>
#include <wx/sizer.h>
#include <wx/stattext.h>
#include <wx/textctrl.h>
#include <wx/spinctrl.h>
#include <wx/checkbox.h>
#include <wx/button.h>
#include <wx/settings.h>

#include "arinc661/editor/commands.h"
#include "arinc661/editor/suggest.h"
#include "arinc661/wx/icons.h"
#include "arinc661/wx/theme.h"

namespace arinc661::wxui {

namespace {

int kColTime = 1;
int kColWhat = 2;

} // namespace

// ---------------------------------------------------------------------------
// HistoryPanel
// ---------------------------------------------------------------------------

HistoryPanel::HistoryPanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto* hint = new wxStaticText(this, wxID_ANY, "Changes of the Definition File. Click a row to go to it; Undo / Redo walk the same list.");
    hint->SetFont(theme::smallFont());
    hint->SetForegroundColour(theme::muted());
    sizer->Add(hint, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, 6);
    list_ = new wxListView(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL | wxLC_NO_HEADER | wxBORDER_NONE);
    list_->AppendColumn("#", wxLIST_FORMAT_RIGHT, FromDIP(44));
    list_->AppendColumn("Time", wxLIST_FORMAT_LEFT, FromDIP(80));
    list_->AppendColumn("Change", wxLIST_FORMAT_LEFT, 400);
    list_->SetFont(theme::smallFont());
    sizer->Add(list_, 1, wxEXPAND);
    SetSizer(sizer);
    list_->Bind(wxEVT_LIST_ITEM_ACTIVATED, [this](wxListEvent& event) { onActivated(static_cast<int>(event.GetIndex())); });
    // a click on a row goes to the entry (the selection itself is drawn from the history)
    list_->Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& event) {
        int flags = 0;
        const long row = list_->HitTest(event.GetPosition(), flags);
        if (row != wxNOT_FOUND) onActivated(static_cast<int>(row));
        event.Skip();
    });
}

void HistoryPanel::setHistory(const editor::History* history)
{
    history_ = history;
    list_->DeleteAllItems();
    if (history == nullptr) return;
    const std::ptrdiff_t position = history->position();
    const wxColour normal = wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT);
    long row = 0;
    for (const editor::HistoryEntry& entry : history->entries()) {
        const bool current = entry.index == position - 1;
        const bool redoable = entry.index >= position;
        const char* kind = entry.kind == editor::EntryKind::Save ? "save    " : entry.kind == editor::EntryKind::Script ? "script  " : "change  ";
        const wxString index = current ? wxString::FromUTF8("\u25b6 " + std::to_string(entry.index)) : wxString::FromUTF8(std::to_string(entry.index));
        list_->InsertItem(row, index);
        list_->SetItem(row, kColTime, wxString::FromUTF8(editor::History::clockText(entry.time)));
        list_->SetItem(row, kColWhat, wxString::FromUTF8(std::string(kind) + entry.description));
        // what a redo would bring back is muted; the current entry is highlighted
        list_->SetItemTextColour(row, redoable ? theme::muted() : current ? wxSystemSettings::GetColour(wxSYS_COLOUR_HIGHLIGHT) : normal);
        if (current) {
            list_->EnsureVisible(row);
            list_->SetItemState(row, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
        }
        ++row;
    }
    if (row == 0) {
        list_->InsertItem(row, "-1");
        list_->SetItem(row, kColWhat, "as opened (no changes yet)");
        list_->SetItemTextColour(row, theme::muted());
    }
}

void HistoryPanel::onActivated(int row)
{
    if (history_ == nullptr || onGoto == nullptr) return;
    const auto& entries = history_->entries();
    if (row < 0 || static_cast<std::size_t>(row) >= entries.size()) return;
    onGoto(entries[static_cast<std::size_t>(row)].index);
}

// ---------------------------------------------------------------------------
// ConsolePanel
// ---------------------------------------------------------------------------

ConsolePanel::ConsolePanel(wxWindow* parent) : wxPanel(parent, wxID_ANY)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto* bar = new wxBoxSizer(wxHORIZONTAL);
    run_ = new wxButton(this, wxID_ANY, "&Run");
    run_->SetBitmap(icons::play());
    run_->SetToolTip("Run the script (Ctrl+Enter): the same functions as eval_script of the local server");
    bar->Add(run_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 6);
    auto* clear = new wxButton(this, wxID_ANY, "Clear log");
    clear->SetToolTip("Remove the lines of the log");
    bar->Add(clear, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, 12);
    auto* hint = new wxStaticText(this, wxID_ANY, "Lua 5.4: widget.add{type=\"A661_PANEL\"}, help(\"api\"), describe(\"A661_PUSH_BUTTON\")");
    hint->SetFont(theme::smallFont());
    hint->SetForegroundColour(theme::muted());
    bar->Add(hint, 1, wxALIGN_CENTER_VERTICAL);
    sizer->Add(bar, 0, wxEXPAND | wxALL, 6);
    input_ = new wxTextCtrl(this, wxID_ANY,
                            "-- one run = one entry of the history; print() goes to the log below\n"
                            "print(hello().data.what)\n",
                            wxDefaultPosition, FromDIP(wxSize(-1, 110)), wxTE_MULTILINE | wxTE_DONTWRAP | wxTE_PROCESS_TAB | wxBORDER_SIMPLE);
    input_->SetFont(theme::monospace());
    sizer->Add(input_, 1, wxEXPAND | wxLEFT | wxRIGHT, 6);
    output_ = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(-1, 120)),
                             wxTE_MULTILINE | wxTE_READONLY | wxTE_DONTWRAP | wxTE_RICH | wxBORDER_SIMPLE);
    output_->SetFont(theme::monospace());
    sizer->Add(output_, 1, wxEXPAND | wxALL, 6);
    SetSizer(sizer);
    run_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onRunClicked(); });
    clear->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { onClear(); });
    input_->Bind(wxEVT_KEY_DOWN, &ConsolePanel::onKeyDown, this);
    appendLine("Lua console: the commands of the API are Lua functions with the same names; the log of every run is shown here.");
}

void ConsolePanel::onKeyDown(wxKeyEvent& event)
{
    // Ctrl+Enter runs the script (Enter alone keeps editing the text)
    if ((event.ControlDown() || event.RawControlDown()) && event.GetKeyCode() == WXK_RETURN) {
        onRunClicked();
        return;
    }
    event.Skip();
}

void ConsolePanel::onRunClicked()
{
    if (busy_ || onRun == nullptr) return;
    // the selection is run when there is one, else the whole text
    long from = 0;
    long to = 0;
    input_->GetSelection(&from, &to);
    std::string source = to > from ? input_->GetStringSelection().ToStdString() : input_->GetValue().ToStdString();
    if (source.empty()) return;
    onRun(source);
}

void ConsolePanel::onClear()
{
    output_->ChangeValue(wxEmptyString);
}

void ConsolePanel::setBusy(bool busy)
{
    busy_ = busy;
    run_->Enable(!busy);
    input_->SetEditable(!busy);
}

void ConsolePanel::appendLine(const std::string& line, bool error)
{
    if (!output_->GetValue().IsEmpty() && !output_->GetValue().EndsWith("\n")) output_->AppendText("\n");
    wxTextAttr attr;
    attr.SetTextColour(error ? theme::error() : wxSystemSettings::GetColour(wxSYS_COLOUR_WINDOWTEXT));
    output_->SetDefaultStyle(attr);
    output_->AppendText(wxString::FromUTF8(line) + "\n");
    output_->ShowPosition(output_->GetLastPosition());
}

void ConsolePanel::appendResult(const script::ScriptResult& result)
{
    wxTextAttr muted;
    muted.SetTextColour(theme::muted());
    output_->SetDefaultStyle(muted);
    // the format string is non-ASCII: it must be a wxString, a narrow literal with
    // U+2500 crashes in wxFormatString::AsWChar() (use of a destroyed buffer)
    const wxString runLine = wxString::Format(wxString::FromUTF8("\u2500\u2500 run: %s, %lld instructions, %d ms\n"), result.ok ? "ok" : "failed",
                                              static_cast<long long>(result.instructions), static_cast<int>(result.elapsedMs));
    output_->AppendText(runLine);
    for (const editor::Value& entry : result.log) {
        const std::string kind = editor::stringOr(entry, "kind", "info");
        const std::string text = editor::stringOr(entry, "text", "");
        const bool errorLine = kind == "error";
        wxString prefix;
        if (kind == "print") prefix = "  ";
        else if (kind == "error") prefix = "  error: ";
        else prefix = "  . ";
        appendLine((prefix + wxString::FromUTF8(text)).ToStdString(), errorLine);
    }
    for (const editor::Warning& w : result.warnings) {
        std::string text = "warning " + w.param + ": " + w.message;
        if (!w.correct.empty()) text += " (right: " + w.correct + ")";
        if (!w.suggest.empty()) text += " (did you mean: " + editor::joinNames(w.suggest) + ")";
        appendLine(text, true);
    }
    if (!result.ok) {
        std::string text = "failed: " + result.error;
        if (!result.errorHint.empty()) text += "\n  hint: " + result.errorHint;
        if (!result.errorSuggests.empty()) text += "\n  did you mean: " + editor::joinNames(result.errorSuggests);
        if (result.rolledBack) {
            text += "\n  changes of the run were rolled back (" + editor::joinNames(result.undone) + "); the history is whole";
        } else if (!result.kept.empty()) {
            text += "\n  changes of the run kept (history entry " + std::to_string(result.historyEntry) + "): undo() takes them back";
        }
        appendLine(text, true);
    } else if (result.historyEntry >= 0) {
        appendLine("history entry " + std::to_string(result.historyEntry) + " (undo() takes it back)");
    }
    const editor::Value returns = result.returns;
    if (returns.is_array() && !returns.empty()) appendLine("returns: " + editor::dump(returns));
}

// ---------------------------------------------------------------------------
// SettingsDialog
// ---------------------------------------------------------------------------

SettingsDialog::SettingsDialog(wxWindow* parent, const editor::AppSettings& settings, const std::filesystem::path& shimPath)
    : wxDialog(parent, wxID_ANY, "Settings", wxDefaultPosition, FromDIP(wxSize(640, 520))), shimPath_(shimPath)
{
    auto* sizer = new wxBoxSizer(wxVERTICAL);
    auto* grid = new wxFlexGridSizer(2, FromDIP(8), FromDIP(6));
    grid->AddGrowableCol(1);

    auto* rpcTitle = new wxStaticText(this, wxID_ANY, "Local management server  [rpc]");
    wxFont bold = rpcTitle->GetFont();
    bold.MakeBold();
    rpcTitle->SetFont(bold);
    grid->Add(rpcTitle, 0, wxTOP, FromDIP(4));
    grid->Add(new wxStaticText(this, wxID_ANY, "JSON-RPC 2.0 over HTTP on this computer: people, Lua scripts and agents (the MCP shim) use it."),
              0, wxTOP, FromDIP(4));

    rpcEnabled_ = new wxCheckBox(this, wxID_ANY, "Start the server with the editor");
    rpcEnabled_->SetValue(settings.rpc.enabled);
    grid->Add(rpcEnabled_, 0, wxALIGN_CENTER_VERTICAL);
    grid->Add(new wxStaticText(this, wxID_ANY, "Off: the port stays closed, the console still works."), 0, wxALIGN_CENTER_VERTICAL);

    grid->Add(new wxStaticText(this, wxID_ANY, "Host"), 0, wxALIGN_CENTER_VERTICAL);
    host_ = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(settings.rpc.host));
    grid->Add(host_, 1, wxEXPAND);

    grid->Add(new wxStaticText(this, wxID_ANY, "Port"), 0, wxALIGN_CENTER_VERTICAL);
    port_ = new wxSpinCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(120, -1)), wxSP_ARROW_KEYS, 1, 65535,
                           settings.rpc.port);
    grid->Add(port_, 0);

    grid->Add(new wxStaticText(this, wxID_ANY, "Fallback ports"), 0, wxALIGN_CENTER_VERTICAL);
    std::vector<std::string> ports;
    for (int value : settings.rpc.fallbackPorts) ports.push_back(std::to_string(value));
    fallback_ = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(editor::joinNames(ports)));
    fallback_->SetToolTip("Tried in order when the port is taken (comma separated)");
    grid->Add(fallback_, 1, wxEXPAND);

    grid->Add(new wxStaticText(this, wxID_ANY, "Token"), 0, wxALIGN_CENTER_VERTICAL);
    token_ = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(settings.rpc.token));
    token_->SetToolTip("Requests must carry 'Authorization: Bearer <token>'; empty: no check");
    grid->Add(token_, 1, wxEXPAND);

    auto* scriptTitle = new wxStaticText(this, wxID_ANY, "Lua sandbox  [script]");
    scriptTitle->SetFont(bold);
    grid->Add(scriptTitle, 0, wxTOP, FromDIP(12));
    grid->Add(new wxStaticText(this, wxID_ANY, "What scripts of the console and of eval_script may do."), 0, wxTOP, FromDIP(12));

    grid->Add(new wxStaticText(this, wxID_ANY, "Allowed directories"), 0, wxALIGN_CENTER_VERTICAL);
    std::vector<std::string> directories;
    for (const auto& directory : settings.script.dirs) directories.push_back(directory.string());
    dirs_ = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(editor::joinNames(directories)));
    dirs_->SetToolTip("Files scripts may open and save: comma separated, relative to the settings file (empty: the application root only)");
    grid->Add(dirs_, 1, wxEXPAND);

    grid->Add(new wxStaticText(this, wxID_ANY, "Instruction limit"), 0, wxALIGN_CENTER_VERTICAL);
    instructionLimit_ = new wxSpinCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(160, -1)), wxSP_ARROW_KEYS, 1000,
                                       2000000000, static_cast<int>(settings.script.instructionLimit));
    grid->Add(instructionLimit_, 0);

    grid->Add(new wxStaticText(this, wxID_ANY, "Time limit (ms)"), 0, wxALIGN_CENTER_VERTICAL);
    timeLimit_ = new wxSpinCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, FromDIP(wxSize(160, -1)), wxSP_ARROW_KEYS, 10, 60000,
                                settings.script.timeLimitMs);
    grid->Add(timeLimit_, 0);

    sizer->Add(grid, 1, wxEXPAND | wxALL, FromDIP(12));

    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    auto* copy = new wxButton(this, wxID_ANY, "&Copy MCP config");
    copy->SetToolTip("The configuration of the MCP shim for opencode (the shim forwards its tools to this editor)");
    buttons->Add(copy, 0, wxRIGHT, 8);
    auto* settingsFile = new wxStaticText(this, wxID_ANY, "Settings file: " + wxString::FromUTF8(settings.file.string()));
    settingsFile->SetFont(theme::smallFont());
    settingsFile->SetForegroundColour(theme::muted());
    buttons->Add(settingsFile, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, 8);
    buttons->Add(CreateStdDialogButtonSizer(wxOK | wxCANCEL), 0, wxALIGN_CENTER_VERTICAL);
    sizer->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, FromDIP(12));
    SetSizer(sizer);
    copy->Bind(wxEVT_BUTTON, &SettingsDialog::onCopyMcp, this);
}

editor::AppSettings SettingsDialog::settings() const
{
    editor::AppSettings out;
    out.rpc.enabled = rpcEnabled_->GetValue();
    out.rpc.host = host_->GetValue().ToStdString();
    out.rpc.port = static_cast<int>(port_->GetValue());
    out.rpc.fallbackPorts.clear();
    for (const std::string& item : arinc661::splitList(fallback_->GetValue().ToStdString(), ',')) {
        if (const auto value = arinc661::parseInteger(item); value.has_value()) out.rpc.fallbackPorts.push_back(static_cast<int>(*value));
    }
    out.rpc.token = token_->GetValue().ToStdString();
    out.script.dirs.clear();
    for (const std::string& item : arinc661::splitList(dirs_->GetValue().ToStdString(), ',')) {
        if (!item.empty()) out.script.dirs.emplace_back(item);
    }
    out.script.instructionLimit = instructionLimit_->GetValue();
    out.script.timeLimitMs = timeLimit_->GetValue();
    return out;
}

std::string SettingsDialog::mcpConfigJson(const std::filesystem::path& shimPath, int port, const std::string& token)
{
    // the configuration of opencode (V2): a local server it starts over stdio
    editor::Value shim = editor::Value::object();
    shim["type"] = "local";
    shim["command"] = editor::JsonArray{"python3", shimPath.string(), "--port", std::to_string(port)};
    shim["protocol"] = "legacy"; // the shim speaks the classic initialize handshake
    if (!token.empty()) shim["environment"] = editor::object({{"CXX661_TOKEN", token}});
    editor::Value servers = editor::Value::object();
    servers["cxx661-editor"] = shim;
    editor::Value mcp = editor::Value::object();
    mcp["servers"] = servers;
    editor::Value root = editor::Value::object();
    root["$schema"] = "https://opencode.ai/config.json";
    root["mcp"] = mcp;
    return editor::dumpPretty(root);
}

void SettingsDialog::onCopyMcp(wxCommandEvent&)
{
    const std::string json = mcpConfigJson(shimPath_, static_cast<int>(port_->GetValue()), token_->GetValue().ToStdString());
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8(json)));
        wxTheClipboard->Close();
    }
}

} // namespace arinc661::wxui
