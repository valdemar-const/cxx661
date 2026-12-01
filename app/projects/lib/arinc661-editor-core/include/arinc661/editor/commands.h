// The command layer of the editor: a registry of typed commands over the
// opened Definition File. Every command carries its own description (name,
// parameters with their types and value domains, an example, the keys of its
// answer), so help texts, "did you mean" hints and the suggestions after a
// call are produced from the registry itself and from the widget catalogue.
// The layer knows nothing of wxWidgets, Lua or sockets: the GUI, scripts and
// the RPC server all come through here.
#pragma once

#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "arinc661/editor/export.h"
#include "arinc661/editor/value.h"

namespace arinc661::editor {

class EditorSession;

/// Type of a command parameter.
enum class ParamType : std::uint8_t { Integer, Number, String, Boolean, Object, Array, Any };

[[nodiscard]] ARINC661_EDITOR_API std::string_view paramTypeName(ParamType type);

/// One parameter of a command.
struct ParamSpec {
    std::string name;                        // as written in the call: layer, widget, type ...
    ParamType type{ParamType::Any};
    bool required{false};
    std::string description;
    std::vector<std::string> allowed;        // closed set of values (listed on a type error)
    std::string howToGet;                    // command that lists the acceptable values (open domain)
    std::string fallback;                    // value used when omitted (text, for the description)
};

/// One key of the `data` object a command answers with.
struct ResultKey {
    std::string name;                        // "layers"
    std::string type;                        // array, object, string, integer, number, boolean, null
    std::string description;
    bool optional{false};                    // present only in some cases (depends on the arguments)
};

/// A likely next call.
struct Hint {
    std::string call;   // "undo()"
    std::string why;    // "отменить добавление виджета"
};

/// What the command accepted but the caller probably got wrong: the command
/// ran, yet an argument had no effect (x/y for a type without PosX) or was
/// replaced by another value.
struct Warning {
    std::string param;                 // the argument: "x"
    std::string message;               // what happened
    std::string correct;               // the right name or value: "PosXStart"
    std::vector<std::string> suggest;  // close names
};

/// A group of commands (a section of the help).
struct CommandCategory {
    std::string name;        // "widgets"
    std::string title;       // "Виджеты"
    std::string description; // what the commands of the group do; becomes a help topic
};

/// Description of a command.
struct CommandSpec {
    std::string name;                     // "widget.add"
    std::string category;                 // "widgets"
    std::string summary;                  // one line
    std::string description;              // details, shown by describe()
    std::vector<ParamSpec> params;
    std::vector<ResultKey> result;        // the keys of `data` in the answer
    std::string example;                  // Lua call text
    bool modifies{false};                 // changes the Definition File (one history entry)
    std::vector<std::string> related;     // commands to look at next
};

/// What a command answers: either a value, or an error with its code, a plain
/// phrase about what happened and a hint about what to call next. Successful
/// calls carry one or two likely next calls as well. Warnings tell what the
/// command accepted but did not apply as the caller meant.
struct CommandResult {
    bool ok{true};
    Value value;                          // payload of a success
    std::string message;                  // "что произошло" (successes too)
    std::string errorCode;                // NOT_FOUND, BAD_PARAM, BAD_VALUE, NO_DOCUMENT, IO_ERROR, FORBIDDEN, HISTORY, LIMIT, UNAVAILABLE, TIMEOUT
    std::string hint;                     // what to call next
    std::vector<std::string> suggests;    // "возможно, вы имели в виду": names sorted by closeness
    std::vector<Hint> next;               // likely next calls
    std::vector<Warning> warnings;        // accepted arguments that did not apply

    [[nodiscard]] static CommandResult success(Value value, std::string message = {}, std::vector<Hint> next = {});
    [[nodiscard]] static CommandResult failure(std::string code, std::string message, std::string hint = {},
                                                std::vector<std::string> suggests = {});
    /// Adds a warning about an argument that did not apply.
    CommandResult& warn(std::string param, std::string message, std::string correct = {}, std::vector<std::string> suggest = {});
    /// {ok: true, data, message, warnings?, next} or {ok: false, code, message, hint, suggest, warnings?, next}.
    [[nodiscard]] Value toJson() const;
};

/// The warnings as the API returns them: [{param, message, correct?, suggest?}].
[[nodiscard]] ARINC661_EDITOR_API Value warningsJson(const std::vector<Warning>& warnings);

using CommandHandler = std::function<CommandResult(EditorSession& session, const Value& args)>;

/// The commands known to the editor, by name.
class ARINC661_EDITOR_API CommandRegistry {
public:
    void addCategory(CommandCategory category);
    void add(CommandSpec spec, CommandHandler handler);

    [[nodiscard]] const CommandSpec* find(std::string_view name) const;
    [[nodiscard]] bool contains(std::string_view name) const;
    /// Every command, by name.
    [[nodiscard]] std::vector<const CommandSpec*> all() const;
    /// The commands of a category, in registration order.
    [[nodiscard]] std::vector<const CommandSpec*> inCategory(std::string_view category) const;
    [[nodiscard]] const std::vector<CommandCategory>& categories() const;
    [[nodiscard]] const CommandCategory* category(std::string_view name) const;
    /// Every parameter name of every command (for suggestions).
    [[nodiscard]] std::vector<std::string> parameterNames() const;
    /// Names of the command groups (the part before the dot: widget, df ...).
    [[nodiscard]] std::vector<std::string> groups() const;

    /// Checks the arguments against the specification of the command and runs
    /// it. Unknown commands and bad arguments answer with suggestions.
    CommandResult execute(EditorSession& session, std::string_view name, const Value& args) const;

    /// The description of a command as the API returns it: signature, parameters,
    /// types, allowed values, the keys of `data`, example, related names.
    [[nodiscard]] Value describe(const CommandSpec& spec) const;
    /// Signature text "widget.add{layer, type, parent?, before?, after?}".
    [[nodiscard]] static std::string signature(const CommandSpec& spec);
    /// Example text with the real identifiers of the current document when it has one.
    [[nodiscard]] static std::string exampleFor(const CommandSpec& spec, const EditorSession* session);
    /// The keys of `data` of a command as describe() lists them.
    [[nodiscard]] static Value resultKeys(const CommandSpec& spec);

private:
    std::vector<CommandCategory> categories_;
    std::vector<std::pair<CommandSpec, CommandHandler>> commands_;
};

/// The commands of the editor over the opened Definition File (df, layers,
/// widgets, params, history, help, graphics, screenshot). Called once per registry.
ARINC661_EDITOR_API void registerBuiltinCommands(CommandRegistry& registry);

} // namespace arinc661::editor
