#include "arinc661/editor/commands.h"

#include <algorithm>

#include "arinc661/editor/document.h"
#include "arinc661/editor/suggest.h"

namespace arinc661::editor {

std::string_view paramTypeName(ParamType type)
{
    switch (type) {
    case ParamType::Integer: return "integer";
    case ParamType::Number: return "number";
    case ParamType::String: return "string";
    case ParamType::Boolean: return "boolean";
    case ParamType::Object: return "object";
    case ParamType::Array: return "array";
    case ParamType::Any: return "any";
    }
    return "any";
}

namespace {

/// Whether a JSON value fits a parameter type (numeric strings count as numbers).
bool fits(const Value& value, ParamType type)
{
    switch (type) {
    case ParamType::Integer:
        return value.is_number_integer() || value.is_boolean() ||
               (value.is_string() && parseInteger(value.get_ref<const std::string&>()).has_value());
    case ParamType::Number:
        return value.is_number() || value.is_boolean() ||
               (value.is_string() && parseReal(value.get_ref<const std::string&>()).has_value());
    case ParamType::String: return value.is_string() || value.is_number() || value.is_boolean();
    case ParamType::Boolean: return value.is_boolean() || value.is_number() || value.is_string();
    case ParamType::Object: return value.is_object();
    case ParamType::Array: return value.is_array();
    case ParamType::Any: return true;
    }
    return true;
}

/// "integer, string" for a list of types a wrong value would fit.
std::string typeName(ParamType type)
{
    switch (type) {
    case ParamType::Integer: return "целое число";
    case ParamType::Number: return "число";
    case ParamType::String: return "строка";
    case ParamType::Boolean: return "true или false";
    case ParamType::Object: return "объект {поле = значение}";
    case ParamType::Array: return "массив";
    case ParamType::Any: return "любое значение";
    }
    return "любое значение";
}

/// The text of a parameter in the signature: "layer", "parent?".
std::string paramText(const ParamSpec& p)
{
    return p.name + (p.required ? "" : "?");
}

} // namespace

// ---------------------------------------------------------------------------
// CommandResult
// ---------------------------------------------------------------------------

CommandResult CommandResult::success(Value value, std::string message, std::vector<Hint> next)
{
    CommandResult r;
    r.ok = true;
    r.value = std::move(value);
    r.message = std::move(message);
    r.next = std::move(next);
    return r;
}

CommandResult CommandResult::failure(std::string code, std::string message, std::string hint, std::vector<std::string> suggests)
{
    CommandResult r;
    r.ok = false;
    r.errorCode = std::move(code);
    r.message = std::move(message);
    r.hint = std::move(hint);
    r.suggests = std::move(suggests);
    return r;
}

CommandResult& CommandResult::warn(std::string param, std::string message, std::string correct, std::vector<std::string> suggest)
{
    Warning w;
    w.param = std::move(param);
    w.message = std::move(message);
    w.correct = std::move(correct);
    w.suggest = std::move(suggest);
    warnings.push_back(std::move(w));
    return *this;
}

/// The warnings as the API returns them: [{param, message, correct?, suggest?}].
Value warningsJson(const std::vector<Warning>& warnings)
{
    JsonArray out;
    for (const Warning& w : warnings) {
        Value item = object({{"param", w.param}, {"message", w.message}});
        if (!w.correct.empty()) item["correct"] = w.correct;
        if (!w.suggest.empty()) item["suggest"] = w.suggest;
        out.push_back(std::move(item));
    }
    return out;
}

Value CommandResult::toJson() const
{
    Value out = Value::object();
    out["ok"] = ok;
    if (ok) {
        out["data"] = value.is_null() ? Value::object() : value;
        if (!message.empty()) out["message"] = message;
    } else {
        out["code"] = errorCode;
        out["message"] = message;
        if (!hint.empty()) out["hint"] = hint;
        if (!suggests.empty()) out["suggest"] = suggests;
    }
    if (!warnings.empty()) out["warnings"] = warningsJson(warnings);
    if (!next.empty()) {
        JsonArray hints;
        for (const Hint& h : next) hints.push_back(object({{"call", h.call}, {"why", h.why}}));
        out["next"] = hints;
    }
    return out;
}

// ---------------------------------------------------------------------------
// CommandRegistry
// ---------------------------------------------------------------------------

void CommandRegistry::addCategory(CommandCategory category)
{
    for (CommandCategory& existing : categories_) {
        if (existing.name == category.name) {
            existing = std::move(category);
            return;
        }
    }
    categories_.push_back(std::move(category));
}

void CommandRegistry::add(CommandSpec spec, CommandHandler handler)
{
    for (auto& [existing, existingHandler] : commands_) {
        if (existing.name == spec.name) {
            existing = std::move(spec);
            existingHandler = std::move(handler);
            return;
        }
    }
    commands_.emplace_back(std::move(spec), std::move(handler));
}

const CommandSpec* CommandRegistry::find(std::string_view name) const
{
    for (const auto& [spec, handler] : commands_) {
        if (spec.name == name) return &spec;
    }
    return nullptr;
}

bool CommandRegistry::contains(std::string_view name) const
{
    return find(name) != nullptr;
}

std::vector<const CommandSpec*> CommandRegistry::all() const
{
    std::vector<const CommandSpec*> out;
    for (const auto& [spec, handler] : commands_) out.push_back(&spec);
    std::sort(out.begin(), out.end(), [](const CommandSpec* a, const CommandSpec* b) { return a->name < b->name; });
    return out;
}

std::vector<const CommandSpec*> CommandRegistry::inCategory(std::string_view category) const
{
    std::vector<const CommandSpec*> out;
    for (const auto& [spec, handler] : commands_) {
        if (spec.category == category) out.push_back(&spec);
    }
    return out;
}

const std::vector<CommandCategory>& CommandRegistry::categories() const
{
    return categories_;
}

const CommandCategory* CommandRegistry::category(std::string_view name) const
{
    for (const CommandCategory& c : categories_) {
        if (c.name == name) return &c;
    }
    return nullptr;
}

std::vector<std::string> CommandRegistry::parameterNames() const
{
    std::vector<std::string> out;
    for (const auto& [spec, handler] : commands_) {
        for (const ParamSpec& p : spec.params) out.push_back(p.name);
    }
    return out;
}

std::vector<std::string> CommandRegistry::groups() const
{
    std::vector<std::string> out;
    for (const auto& [spec, handler] : commands_) {
        const std::size_t dot = spec.name.find('.');
        if (dot == std::string::npos) continue;
        std::string group = spec.name.substr(0, dot);
        if (std::find(out.begin(), out.end(), group) == out.end()) out.push_back(std::move(group));
    }
    return out;
}

CommandResult CommandRegistry::execute(EditorSession& session, std::string_view name, const Value& args) const
{
    const CommandSpec* spec = find(name);
    if (spec == nullptr) {
        std::vector<std::string> names;
        for (const CommandSpec* s : all()) names.push_back(s->name);
        std::vector<std::string> suggests = closest(name, names, 3, 45.0);
        std::string message = "команды '" + std::string(name) + "' нет";
        if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
        CommandResult r = CommandResult::failure("UNKNOWN_COMMAND", message, "справка: help(); перечень команд: describe()", suggests);
        r.next.push_back({"help()", "оглавление справки"});
        r.next.push_back({"describe()", "обзор всех разделов"});
        return r;
    }

    // --- arguments against the specification
    Value given = args.is_object() ? args : Value::object();
    // the first parameter may be passed positionally (describe("widget.add"))
    if (!args.is_object() && !args.is_null() && !spec->params.empty() && !has(given, spec->params.front().name)) {
        given[spec->params.front().name] = args;
    }
    // unknown keys are the most common mistake: a wrong parameter name
    for (auto it = given.begin(); it != given.end(); ++it) {
        bool known = false;
        for (const ParamSpec& p : spec->params) known = known || p.name == it.key();
        if (known) continue;
        std::vector<std::string> names;
        for (const ParamSpec& p : spec->params) names.push_back(p.name);
        std::vector<std::string> suggests = closest(it.key(), names, 3, 50.0);
        std::string message = "у команды " + spec->name + " нет параметра '" + std::string(it.key()) + "'";
        if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
        CommandResult r = CommandResult::failure("BAD_PARAM", message, "сигнатура: " + signature(*spec), suggests);
        r.next.push_back({"describe(\"" + spec->name + "\")", "параметры команды"});
        return r;
    }
    std::vector<std::string> missing;
    for (const ParamSpec& p : spec->params) {
        if (!p.required || has(given, p.name)) continue;
        missing.push_back(p.name);
    }
    if (!missing.empty()) {
        // nothing was given at all: answer with the description of the command
        if (given.empty()) {
            Value overview = describe(*spec);
            overview["hint"] = missing.size() == 1 ? "укажите параметр " + missing.front() : "укажите параметры " + joinNames(missing);
            overview["params_needed"] = missing;
            CommandResult r = CommandResult::success(overview, "укажите параметры: " + joinNames(missing));
            r.next.push_back({spec->example, "пример вызова"});
            return r;
        }
        std::string how;
        for (const std::string& m : missing) {
            for (const ParamSpec& p : spec->params) {
                if (p.name != m) continue;
                how += "\n  " + m + ": " + p.description;
                if (!p.howToGet.empty()) how += " (список: " + p.howToGet + ")";
                else if (!p.allowed.empty()) how += " (" + joinNames(p.allowed) + ")";
            }
        }
        CommandResult r = CommandResult::failure("BAD_PARAM", "у команды " + spec->name + " не хватает параметров: " + joinNames(missing),
                                                 "передайте:" + how);
        r.next.push_back({spec->example, "пример вызова"});
        return r;
    }
    for (const ParamSpec& p : spec->params) {
        if (!has(given, p.name)) continue;
        const Value& v = at(given, p.name);
        if (!fits(v, p.type)) {
            std::string message = "параметр '" + p.name + "' команды " + spec->name + " должен быть " + typeName(p.type) + ", получено " +
                                  (v.is_null() ? "null" : v.type_name());
            std::string hint = p.description;
            CommandResult r = CommandResult::failure("BAD_PARAM", message, hint);
            if (!p.howToGet.empty()) {
                r.hint = "допустимые значения: " + p.howToGet;
                r.next.push_back({p.howToGet, "список допустимых значений"});
            } else if (!p.allowed.empty()) {
                r.hint = "допустимые значения: " + joinNames(p.allowed);
                std::vector<std::string> suggests = closest(valueText(v), p.allowed, 3, 50.0);
                if (!suggests.empty()) {
                    r.suggests = suggests;
                    r.message += "; возможно, вы имели в виду " + joinNames(suggests);
                }
            }
            return r;
        }
        if (!p.allowed.empty() && v.is_string()) {
            const std::string text = v.get<std::string>();
            if (std::find(p.allowed.begin(), p.allowed.end(), text) == p.allowed.end()) {
                std::vector<std::string> suggests = closest(text, p.allowed, 3, 50.0);
                std::string message = "параметр '" + p.name + "' команды " + spec->name + ": '" + text + "' не допускается";
                if (!suggests.empty()) message += "; возможно, вы имели в виду " + joinNames(suggests);
                return CommandResult::failure("BAD_VALUE", message, "допустимые значения: " + joinNames(p.allowed), suggests);
            }
        }
    }

    // --- run
    const CommandHandler& handler =
        std::find_if(commands_.begin(), commands_.end(), [&](const auto& entry) { return entry.first.name == spec->name; })->second;
    CommandResult result = handler(session, given);
    // a change always offers undo
    if (result.ok && spec->modifies) {
        bool hasUndo = std::any_of(result.next.begin(), result.next.end(), [](const Hint& h) { return h.call == "undo()"; });
        if (!hasUndo && session.current() != nullptr) result.next.push_back({"undo()", "отменить изменение"});
    }
    if (result.ok && result.value.is_null()) result.value = Value::object();
    return result;
}

Value CommandRegistry::describe(const CommandSpec& spec) const
{
    Value out = Value::object();
    out["kind"] = "command";
    out["name"] = spec.name;
    out["category"] = spec.category;
    if (const CommandCategory* c = category(spec.category)) out["section"] = c->title;
    out["summary"] = spec.summary;
    out["description"] = spec.description;
    out["signature"] = signature(spec);
    JsonArray params;
    for (const ParamSpec& p : spec.params) {
        params.push_back(object({{"name", p.name},
                                 {"type", std::string(paramTypeName(p.type))},
                                 {"required", p.required},
                                 {"description", p.description},
                                 {"allowed", p.allowed},
                                 {"how_to_get", p.howToGet},
                                 {"fallback", p.fallback}}));
    }
    out["params"] = params;
    out["data"] = resultKeys(spec);
    out["example"] = spec.example;
    out["modifies"] = spec.modifies;
    out["related"] = spec.related;
    return out;
}

Value CommandRegistry::resultKeys(const CommandSpec& spec)
{
    JsonArray keys;
    for (const ResultKey& k : spec.result) {
        Value item = object({{"name", k.name}, {"type", k.type}, {"description", k.description}});
        if (k.optional) item["optional"] = true;
        keys.push_back(std::move(item));
    }
    return keys;
}

std::string CommandRegistry::signature(const CommandSpec& spec)
{
    std::string out = spec.name + "{";
    bool first = true;
    for (const ParamSpec& p : spec.params) {
        if (!first) out += ", ";
        first = false;
        out += paramText(p);
    }
    return out + "}";
}

std::string CommandRegistry::exampleFor(const CommandSpec& spec, const EditorSession* session)
{
    // The examples need no identifiers of the document: a call without `layer`
    // takes the shown layer, and the widgets an example needs are created in
    // the example itself (local b = widget.add{...}).
    (void)session;
    return spec.example;
}

} // namespace arinc661::editor
