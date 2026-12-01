// The editing session: the opened Definition Files (documents) of the editor
// over a CdsDefinition, the current document, the protocol every change
// follows (begin -> commit/rollback, with the history entry and the
// notifications), undo/redo navigation, and the file policy of scripts and
// remote callers. GUI-free and script-free: the frame, the RPC server and the
// Lua bindings all drive the same session.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "arinc661/core/definition_loader.h"
#include "arinc661/core/model.h"
#include "arinc661/editor/export.h"
#include "arinc661/editor/history.h"
#include "arinc661/editor/value.h"

namespace arinc661::editor {

/// One opened Definition File (a tab of the editor).
struct Document {
    std::filesystem::path file; // empty until the first save
    std::string name;           // "WidgetSet1" (name of the DF), "Default" for a new one
    std::set<LayerId> layerIds; // its layers inside CdsDefinition::layers
    LayerId shownLayer{0};      // the layer of the canvas; commands without `layer` use it
    History history;
    bool newFile{false};        // created by df.new, never saved

    [[nodiscard]] bool modified() const { return history.modified(); }
    [[nodiscard]] Value toJson() const;
};

/// What changed after a command (sent to the windows on the main thread).
struct ChangeNotice {
    enum class Kind : std::uint8_t {
        DocumentOpened,   // a document was opened or created (its layers are new)
        DocumentClosed,   // a document was closed (its layers are gone)
        CurrentChanged,   // another document is current
        LayersChanged,    // the set of layers of a document changed
        WidgetsChanged,   // widgets were added, moved or removed in `layer`
        ParamsChanged,    // parameter(s) of `widget` changed
        HistoryMoved,     // undo / redo / goto restored a state (all layers of the document may have changed)
        Saved,            // the document was written to `document->file`
    };
    Kind kind;
    Document* document{nullptr};
    LayerId layer{0};
    WidgetId widget{0};
};

struct ScreenshotRequest {
    LayerId layer{0};
    std::int64_t x{0};      // rectangle in layer units (1/100 mm)
    std::int64_t y{0};
    std::int64_t width{0};  // 0: the whole layer
    std::int64_t height{0};
    double scale{0.0};      // pixels per layer unit (0: the natural size of the canvas)
};

/// Draws a layer off screen and returns PNG bytes. Installed by the GUI
/// (which owns the OpenGL context); nothing is installed without a window.
using ScreenshotProvider = std::function<bool(const ScreenshotRequest&, std::string& png, int& width, int& height,
                                               std::string& error)>;

/// Identity the API reports in hello().
struct ApiInfo {
    std::string name{"j661-editor"};
    std::string version;
    std::string url; // "http://127.0.0.1:8661" (empty when the server is off)
};

class ARINC661_EDITOR_API EditorSession {
public:
    explicit EditorSession(CdsDefinition& definition);
    ~EditorSession();
    EditorSession(const EditorSession&) = delete;
    EditorSession& operator=(const EditorSession&) = delete;

    [[nodiscard]] CdsDefinition& definition() const { return definition_; }
    [[nodiscard]] const WidgetCatalog& catalog() const { return definition_.widgets(); }

    // --- documents --------------------------------------------------------------
    [[nodiscard]] const std::vector<std::unique_ptr<Document>>& documents() const { return documents_; }
    [[nodiscard]] Document* current() const { return current_; }
    [[nodiscard]] Document* documentByName(std::string_view name) const;
    [[nodiscard]] Document* documentOfLayer(LayerId layer) const;
    /// The open document saved at `file` (canonical comparison).
    [[nodiscard]] Document* documentOfFile(const std::filesystem::path& file) const;
    void setCurrent(Document* document);
    /// Creates a DF with one layer "Default"; `name` empty: "Default", "Default_1" ...
    Document* newDocument(std::string name, std::string* error);
    /// Opens a Definition File (already open: it becomes current). Relative
    /// paths are resolved against baseDirectory(). `checkPolicy` (scripts and
    /// remote callers): the file must be in an allowed directory; the user
    /// of the window opens any file.
    Document* openDocument(const std::filesystem::path& file, std::string* error, bool checkPolicy = true);
    /// Writes the document to `target` (empty: its own file name). A new file
    /// gets the name of `target`. `checkPolicy`: see openDocument().
    bool saveDocument(Document& document, const std::filesystem::path& target, std::string* error, bool checkPolicy = true);
    /// Closes the document; a modified one needs `force` (or a save first).
    bool closeDocument(Document& document, bool force, std::string* error);

    // --- access -----------------------------------------------------------------
    /// The layers of the document, in the order of the definition.
    [[nodiscard]] std::vector<Layer*> layers(const Document& document) const;
    [[nodiscard]] Layer* layer(LayerId id) const;
    /// The layer commands use when `layer` is omitted: the shown layer of the
    /// document (default: the current one), else its first layer.
    [[nodiscard]] Layer* defaultLayer(const Document* document = nullptr) const;
    [[nodiscard]] Widget* widget(LayerId layer, WidgetId widget) const;
    [[nodiscard]] LayerId freeLayerId() const;
    [[nodiscard]] WidgetId freeWidgetId(const Layer& layer) const;
    /// Name for a new widget of `type` not yet used in the layer ("pushButton", "pushButton_1").
    [[nodiscard]] std::string freeWidgetName(const Layer& layer, const std::string& type) const;
    /// "A661_PUSH_BUTTON" -> "pushButton"
    [[nodiscard]] static std::string defaultWidgetName(const std::string& type);

    // --- the change protocol (used by the commands) -----------------------------
    /// Takes the snapshot the entry of the command will hold, then the command
    /// changes the model and calls commitChange() (or rollbackChange()).
    void beginChange(const std::string& command, const std::string& description, const Value& params, Document& document,
                     LayerId layer);
    /// Pushes the entry (one per command; inside a script the commands merge
    /// into one entry). Returns the index of the entry, -1 when nothing changed.
    std::ptrdiff_t commitChange();
    void rollbackChange();
    [[nodiscard]] bool changeOpen() const { return commandOpen_; }
    /// Everything the script changes until endScript() is one entry described
    /// by the first lines of the script.
    void beginScript(const std::string& firstLines);
    void endScript();
    [[nodiscard]] bool inScript() const { return inGroup(); }
    /// Everything the following commands change until endGroup() is one entry
    /// of the history (a drag of a widget in the editor, a script ...).
    void beginGroup(const std::string& description, const std::string& command);
    void endGroup();
    [[nodiscard]] bool inGroup() const { return !scriptDescription_.empty(); }
    /// The description of the group being recorded ("" outside a group).
    [[nodiscard]] const std::string& groupDescription() const { return scriptDescription_; }

    // --- history navigation -------------------------------------------------------
    bool undo(std::size_t steps, std::string* error);
    bool redo(std::size_t steps, std::string* error);
    bool goTo(std::ptrdiff_t index, std::string* error);

    // --- files --------------------------------------------------------------------
    /// Directory relative paths are resolved against (the application root).
    void setBaseDirectory(const std::filesystem::path& directory);
    [[nodiscard]] const std::filesystem::path& baseDirectory() const { return base_; }
    /// Directories scripts and remote callers may open and save files in
    /// (empty: the base directory only).
    void setAllowedDirectories(const std::vector<std::filesystem::path>& directories);
    void allowDirectory(const std::filesystem::path& directory);
    [[nodiscard]] const std::vector<std::filesystem::path>& allowedDirectories() const { return allowed_; }
    [[nodiscard]] std::filesystem::path resolvePath(const std::filesystem::path& file) const;
    /// Whether a script or a remote caller may use `file` (sets `error` otherwise).
    [[nodiscard]] bool pathAllowed(const std::filesystem::path& file, std::string* error) const;

    // --- services and identity set by the application -----------------------------
    ScreenshotProvider screenshotProvider;
    ApiInfo apiInfo;
    std::size_t maxHistoryEntries{200};

    /// Called after every change, on the thread of the session (the main thread).
    std::function<void(const ChangeNotice&)> onChange;

    void notify(ChangeNotice::Kind kind, Document* document, LayerId layer = 0, WidgetId widget = 0);

private:
    [[nodiscard]] std::vector<Layer> snapshot(const Document& document) const;
    void replaceLayers(Document& document, const std::vector<Layer>& state);
    void syncLayerIds(Document& document);
    /// Pushes the entry a script is building (its changes so far).
    void commitScriptEntry();
    [[nodiscard]] Document* historyDocument() const;

    CdsDefinition& definition_;
    std::vector<std::unique_ptr<Document>> documents_;
    Document* current_{nullptr};
    // the command being run
    std::vector<Layer> commandBefore_;
    Document* commandDocument_{nullptr};
    bool commandOpen_{false};
    // the entry a script builds (one document per entry: a command on another
    // document closes the entry and starts another)
    Document* scriptDocument_{nullptr};
    std::string scriptCommand_;             // "script", "drag" ...
    std::vector<Layer> scriptBefore_;
    std::vector<Layer> scriptAfter_;
    std::string scriptDescription_;
    Value scriptParams_;
    LayerId scriptLayer_{0};
    std::vector<std::filesystem::path> allowed_;
    std::filesystem::path base_;
};

} // namespace arinc661::editor
