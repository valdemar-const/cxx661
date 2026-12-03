// The Lua script runtime (sol2 is confined to this file).
#include "arinc661/script/runtime.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <future>
#include <map>
#include <optional>
#include <memory>
#include <regex>
#include <set>
#include <sstream>
#include <thread>

#include <sol/sol.hpp>

#include "arinc661/editor/suggest.h"

namespace arinc661::script {

using arinc661::editor::CommandResult;
using arinc661::editor::CommandSpec;
using arinc661::editor::Document;
using arinc661::editor::Hint;
using arinc661::editor::Warning;
using arinc661::editor::closest;
using arinc661::editor::joinNames;
using arinc661::editor::lower;
using arinc661::editor::object;

/// A key read from a table that has it not (the record of the __index metamethods).
struct MissingKey {
    int line{-1};
    std::string key;
    std::string context;              // "df.current" (the command whose result was read) or the name of a command group
    std::vector<std::string> keys;    // the keys the table really has (the commands of a group)
    bool group{false};
};

namespace {

// The hook counts every VM instruction: an exact count is worth its price
// (a run of a few commands executes tens of instructions; a step of 500
// would report 0 for most agent scripts).
constexpr int kHookEvery = 1;
constexpr int kMaxDepth = 32;   // nesting read back from Lua values
constexpr std::size_t kMaxMissingKeys = 50; // records of keys read from tables that have them not

/// "script:12: message" -> 12 (-1 when there is no position).
int lineOfText(const std::string& text)
{
    const std::size_t colon = text.find(':');
    if (colon == std::string::npos) return -1;
    const std::size_t second = text.find(':', colon + 1);
    if (second == std::string::npos) return -1;
    const std::string number = text.substr(colon + 1, second - colon - 1);
    if (number.empty() || !std::all_of(number.begin(), number.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) return -1;
    return std::atoi(number.c_str());
}

/// The first non-empty lines of a script (the description of its history entry).
std::string scriptHead(const std::string& source)
{
    std::istringstream lines(source);
    std::string line;
    std::string out;
    int count = 0;
    while (std::getline(lines, line) && count < 3) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        const std::string_view trimmed = trim(line);
        if (trimmed.empty() || trimmed.starts_with("--")) continue;
        if (!out.empty()) out += " / ";
        std::string part(trimmed.substr(0, 60));
        if (trimmed.size() > 60) part += "…";
        out += part;
        ++count;
    }
    return out.empty() ? std::string("(пусто)") : out;
}

// ---------------------------------------------------------------------------
// the hints for interpreter errors
// ---------------------------------------------------------------------------

/// Signatures of the standard functions agents call most (for "bad argument"
/// and "wrong number of arguments"); Lua 5.4.
const std::map<std::string, std::string> kStdSignatures = {
    {"insert", "table.insert(list, [pos,] value)"}, {"remove", "table.remove(list, [pos])"},
    {"concat", "table.concat(list, [sep, [i, [j]]])"}, {"sort", "table.sort(list, [comp])"},
    {"unpack", "table.unpack(list, [i, [j]])"},
    {"sub", "string.sub(s, i, [j])"}, {"rep", "string.rep(s, n, [sep])"}, {"format", "string.format(fmt, ...)"},
    {"find", "string.find(s, pattern, [init, [plain]])"}, {"match", "string.match(s, pattern, [init])"},
    {"gmatch", "string.gmatch(s, pattern)"}, {"gsub", "string.gsub(s, pattern, repl, [n])"}, {"len", "string.len(s)"},
    {"byte", "string.byte(s, [i, [j]])"}, {"char", "string.char(...)"}, {"upper", "string.upper(s)"}, {"lower", "string.lower(s)"},
    {"floor", "math.floor(x)"}, {"ceil", "math.ceil(x)"}, {"abs", "math.abs(x)"}, {"sqrt", "math.sqrt(x)"},
    {"max", "math.max(...)"}, {"min", "math.min(...)"},
    {"tonumber", "tonumber(e, [base])"}, {"tostring", "tostring(v)"}, {"type", "type(v)"}, {"error", "error(message, [level])"},
    {"assert", "assert(v, [message, ...])"}, {"pcall", "pcall(f, ...)"}, {"xpcall", "xpcall(f, msgh, ...)"}, {"select", "select(index, ...)"},
    {"setmetatable", "setmetatable(table, metatable)"}, {"getmetatable", "getmetatable(object)"}, {"rawget", "rawget(t, index)"},
    {"rawset", "rawset(t, index, value)"}, {"next", "next(table, [index])"}, {"ipairs", "ipairs(t)"}, {"pairs", "pairs(t)"},
    {"print", "print(...)"},
};

/// What a Lua error message names: "attempt to ... (field 'x')".
struct ErrorName {
    bool named{false};
    std::string kind;   // field, global, local, method, upvalue
    std::string name;
    std::string action; // "call a nil value", "index a nil value" ...
};

ErrorName parseLuaError(const std::string& message)
{
    static const std::regex named("attempt to ([a-z]+(?: [a-z]+)*) an? ([a-z]+) value \\((field|global|local|method|upvalue) '([^']+)'\\)");
    ErrorName out;
    std::smatch m;
    if (std::regex_search(message, m, named)) {
        out.named = true;
        out.action = m[1].str() + " a " + m[2].str() + " value";
        out.kind = m[3].str();
        out.name = m[4].str();
    }
    return out;
}

struct StdCall {
    bool found{false};
    std::string function;
    std::string detail;
};

/// "bad argument #1 to 'insert' (...)" / "wrong number of arguments to 'insert'".
StdCall parseStdCall(const std::string& message)
{
    static const std::regex bad("bad argument #(\\d+) to '([^']+)' \\((.*)\\)");
    static const std::regex count("wrong number of arguments to '([^']+)'");
    StdCall out;
    std::smatch m;
    if (std::regex_search(message, m, bad)) {
        out.found = true;
        out.function = m[2].str();
        out.detail = "аргумент #" + m[1].str() + ": " + m[3].str();
    } else if (std::regex_search(message, m, count)) {
        out.found = true;
        out.function = m[1].str();
        out.detail = "неверное число аргументов";
    }
    return out;
}

// ---------------------------------------------------------------------------
// sandbox: allocator with a memory limit, instruction/time hook
// ---------------------------------------------------------------------------

struct AllocState {
    std::size_t used{0};
    std::size_t limit{0};
    bool exhausted{false};
};

void* limitedAlloc(void* userdata, void* pointer, std::size_t oldSize, std::size_t newSize)
{
    auto* state = static_cast<AllocState*>(userdata);
    const std::size_t was = pointer != nullptr ? oldSize : 0; // for a new block oldSize is a type tag
    if (newSize == 0) {
        std::free(pointer);
        state->used -= std::min(state->used, was);
        return nullptr;
    }
    if (state->used - was + newSize > state->limit) {
        state->exhausted = true;
        return nullptr;
    }
    void* block = std::realloc(pointer, newSize);
    if (block != nullptr) state->used = state->used - was + newSize;
    return block;
}

struct RunState {
    std::int64_t instructions{0};
    std::int64_t limit{0};
    std::chrono::steady_clock::time_point deadline{};
    std::atomic<bool>* stop{nullptr}; // set by the owner at shutdown
    std::string failure;              // LIMIT / TIME / STOP: what ended the script
};

thread_local RunState* t_run = nullptr;

void countHook(lua_State* L, lua_Debug*)
{
    RunState* state = t_run;
    if (state == nullptr) return;
    state->instructions += kHookEvery;
    if (state->stop != nullptr && state->stop->load()) {
        state->failure = "STOP";
        luaL_error(L, "редактор завершает работу: скрипт прерван");
    }
    if (state->instructions > state->limit) {
        state->failure = "LIMIT";
        // luaL_error formats like Lua (%d only): the number goes in as text
        lua_pushfstring(L, "превышен лимит инструкций Lua (%d); разбейте скрипт на части", static_cast<lua_Integer>(state->limit));
        lua_error(L);
    }
    if (std::chrono::steady_clock::now() > state->deadline) {
        state->failure = "TIME";
        luaL_error(L, "превышен лимит времени скрипта; уменьшите работу или поднимите time_limit_ms в настройках [script]");
    }
}

/// Removes from `names` the exact `text` (a missing key is never its own suggestion).
std::vector<std::string> without(const std::vector<std::string>& names, const std::string& text)
{
    std::vector<std::string> out;
    for (const std::string& n : names) {
        if (lower(n) != lower(text)) out.push_back(n);
    }
    return out;
}

/// A key read from a table that does not exist, as the warning the API returns.
Warning missingKeyWarning(const MissingKey& m)
{
    Warning w;
    w.param = m.key;
    if (m.group) {
        w.message = "у таблицы '" + m.context + "' нет команды '" + m.key + "'; команды группы: " + joinNames(m.keys);
    } else {
        w.message = "у таблицы (результат " + m.context + ") нет ключа '" + m.key + "'; ключи: " + joinNames(m.keys);
        if (std::find(m.keys.begin(), m.keys.end(), "data") != m.keys.end()) {
            // the data of every command lives under `data`: name the full path
            w.message += "; данные команд лежат в data, проверьте data." + m.key;
            w.correct = "data." + m.key;
        }
    }
    if (w.correct.empty()) w.correct = m.keys.empty() ? std::string() : m.keys.front();
    w.suggest = closest(m.key, without(m.keys, m.key), 3, 50.0);
    return w;
}

} // namespace

// ---------------------------------------------------------------------------
// ScriptResult
// ---------------------------------------------------------------------------

Value ScriptResult::toJson() const
{
    Value out = Value::object();
    out["ok"] = ok;
    out["log"] = log.is_null() ? Value(JsonArray()) : log;
    out["returns"] = returns.is_null() ? Value(JsonArray()) : returns;
    out["globals"] = globals.is_null() ? Value::object() : globals;
    out["instructions"] = instructions;
    if (instructionLimit > 0) out["instruction_limit"] = instructionLimit;
    out["elapsed_ms"] = static_cast<std::int64_t>(elapsedMs);
    // the entry of the run in the current document (several documents: every entry in history_entries)
    out["history_entry"] = historyEntry >= 0 ? Value(historyEntry) : Value(nullptr);
    if (historyEntries.size() > 1) out["history_entries"] = historyEntries;
    if (!warnings.empty()) out["warnings"] = warningsJson(warnings);
    if (!ok) {
        out["code"] = errorCode;
        out["message"] = error;
        if (errorLine >= 0) out["line"] = errorLine;
        if (!errorHint.empty()) out["hint"] = errorHint;
        if (!errorSuggests.empty()) out["suggest"] = errorSuggests;
        out["rolled_back"] = rolledBack;
        if (!undone.empty()) out["undone"] = undone;
        if (!kept.empty()) out["kept"] = kept;
        if (timedOut) out["main_thread_blocked"] = true;
    } else if (historyEntry >= 0) {
        out["message"] = "скрипт выполнен: запись истории " + std::to_string(historyEntry);
    } else {
        out["message"] = "скрипт выполнен: DF не изменён";
    }
    if (!next.empty()) {
        JsonArray hints;
        for (const Hint& h : next) hints.push_back(object({{"call", h.call}, {"why", h.why}}));
        out["next"] = hints;
    }
    return out;
}

// ---------------------------------------------------------------------------
// ScriptRuntime::Impl
// ---------------------------------------------------------------------------

class ScriptRuntime::Impl {
public:
    Impl(const CommandRegistry& commands, EditorSession& document, MainThreadQueue& mainQueue, const Limits& sandboxLimits)
        : registry(commands), session(document), queue(mainQueue), limits(sandboxLimits)
    {
    }

    ~Impl()
    {
        stop.store(true);
        *alive = false;
        // a running script ends at its next hook (the deadline is now)
        if (RunState* running = active.load(); running != nullptr) running->deadline = std::chrono::steady_clock::now();
        if (worker.joinable()) worker.join();
    }

    /// Runs `task` on the main thread and waits for it (at most limits.callTimeoutMs).
    /// The task carries its own copies: when the main thread comes late, nothing
    /// it touches has gone out of scope. Nullopt: the main thread did not answer.
    template<class F>
    auto onMain(F&& task)
    {
        using R = std::invoke_result_t<F>;
        using Out = std::conditional_t<std::is_void_v<R>, bool, R>;
        auto promise = std::make_shared<std::promise<Out>>();
        std::future<Out> future = promise->get_future();
        queue.post([promise, fn = std::forward<F>(task), alive = alive]() mutable {
            if (!*alive) return; // the runtime is gone: nothing to deliver to
            try {
                if constexpr (std::is_void_v<R>) {
                    fn();
                    promise->set_value(true);
                } else {
                    promise->set_value(fn());
                }
            } catch (...) {
                promise->set_exception(std::current_exception());
            }
        });
        if (future.wait_for(std::chrono::milliseconds(limits.callTimeoutMs)) != std::future_status::ready) {
            timedOut.store(true);
            return std::optional<Out>{};
        }
        return std::optional<Out>{future.get()};
    }

    /// Runs a command on the main thread; a TIMEOUT failure when the main thread did not answer.
    CommandResult callOnMain(const std::string& name, const Value& args)
    {
        auto promise = std::make_shared<std::promise<CommandResult>>();
        std::future<CommandResult> future = promise->get_future();
        queue.post([this, promise, name, args, alive = alive]() mutable {
            if (!*alive) return;
            try {
                promise->set_value(registry.execute(session, name, args));
            } catch (const std::exception& e) {
                promise->set_value(CommandResult::failure("RUNTIME", std::string("исключение в команде ") + name + ": " + e.what(), "сообщите разработчику"));
            } catch (...) {
                promise->set_value(CommandResult::failure("RUNTIME", "неизвестное исключение в команде " + name, "сообщите разработчику"));
            }
        });
        if (future.wait_for(std::chrono::milliseconds(limits.callTimeoutMs)) != std::future_status::ready) {
            timedOut.store(true);
            const CommandSpec* spec = registry.find(name);
            CommandResult r = CommandResult::failure("TIMEOUT", "главный поток не ответил за " + std::to_string(limits.callTimeoutMs) +
                                                                  " мс (открыто модальное окно?): команда " + name + " не выполнена",
                                                      spec != nullptr ? "сигнатура: " + CommandRegistry::signature(*spec) + "; закройте модальное окно и повторите"
                                                                      : "закройте модальное окно редактора и повторите");
            r.next.push_back({"history.list()", "история не изменилась этой командой"});
            return r;
        }
        return future.get();
    }

    void addLog(const char* kind, int line, const std::string& text)
    {
        Value entry = Value::object();
        entry["kind"] = kind;
        entry["line"] = line >= 0 ? Value(line) : Value(nullptr);
        entry["text"] = text;
        log.push_back(entry);
    }

    /// Fills the hints of an interpreter error: what the nil was, where the keys are, what to call.
    void explainLuaError(ScriptResult& result, const std::string& message);

    ScriptResult run(const std::string& source, const std::string& chunkName, bool keepChanges);

    const CommandRegistry& registry;
    EditorSession& session;
    MainThreadQueue& queue;
    Limits limits;
    std::mutex mutex;                 // one script at a time
    std::atomic<RunState*> active{nullptr};
    std::atomic<bool> stop{false};
    std::atomic<bool> timedOut{false};
    std::shared_ptr<bool> alive{std::make_shared<bool>(true)}; // false once the runtime is destroyed
    std::thread worker;               // the runAsync() worker
    Value log = JsonArray();          // the log of the current/last run
    bool commandFailed{false};        // a command raised a Lua error during the run
    CommandResult lastFailure{CommandResult::success(nullptr)};
    std::string raiseText;             // the Lua text of the failure, see raiseLuaError()
    std::vector<MissingKey> missingKeys; // keys read from tables that have them not
    std::vector<Warning> runWarnings;    // the warnings of the commands of the run
    int runId{0};                     // numbers the history entries of every run
};

namespace {

// Context of one command closure: the runtime and the name of the command.
struct CallContext {
    ScriptRuntime::Impl* impl;
    std::string name;
};

/// "script:12: " of the caller ("" at the top level).
std::string where(lua_State* L)
{
    luaL_where(L, 1);
    const char* text = lua_tostring(L, -1);
    std::string out = text != nullptr ? text : "";
    lua_pop(L, 1);
    return out;
}

/// Reads the keys of the table at `index` as text.
std::vector<std::string> tableKeys(lua_State* L, int index)
{
    std::vector<std::string> keys;
    const int idx = lua_absindex(L, index);
    lua_pushnil(L);
    while (lua_next(L, idx) != 0) {
        std::size_t length = 0;
        const char* text = luaL_tolstring(L, -2, &length);
        if (text != nullptr) keys.emplace_back(text, length);
        lua_pop(L, 2); // the text copy and the value
    }
    return keys;
}

/// Records a missing key with the line of the reader. The keys come in the
/// order describe() lists them (Lua's pairs() walks a table in hash order).
void recordMissing(lua_State* L, ScriptRuntime::Impl* impl, std::string key, std::string context, std::vector<std::string> keys, bool group)
{
    if (impl->missingKeys.size() >= kMaxMissingKeys) return;
    const int line = lineOfText(where(L));
    if (!group) {
        if (const CommandSpec* spec = impl->registry.find(context); spec != nullptr) {
            std::stable_sort(keys.begin(), keys.end(), [&spec](const std::string& a, const std::string& b) {
                const auto rank = [&spec](const std::string& k) {
                    for (std::size_t i = 0; i < spec->result.size(); ++i) {
                        if (spec->result[i].name == k) return i;
                    }
                    return spec->result.size();
                };
                return rank(a) < rank(b);
            });
        }
    }
    impl->missingKeys.push_back(MissingKey{line, std::move(key), std::move(context), std::move(keys), group});
}

/// The __index of a result table: a read of a missing key is recorded (so the
/// answer can tell) and answers nil as plain Lua would. Upvalues: impl, command name.
int missingIndex(lua_State* L)
{
    auto* impl = static_cast<ScriptRuntime::Impl*>(lua_touserdata(L, lua_upvalueindex(1)));
    const char* context = lua_tostring(L, lua_upvalueindex(2));
    if (impl == nullptr) return 0;
    std::size_t length = 0;
    const char* key = luaL_tolstring(L, 2, &length);
    if (key == nullptr) {
        lua_pop(L, 1);
        return 0;
    }
    recordMissing(L, impl, std::string(key, length), context != nullptr ? context : "", tableKeys(L, 1), false);
    lua_pop(L, 1); // the key copy
    return 0;
}

/// The __index of a command group (widget, df ...): a missing field is a
/// missing command; the answer suggests the close names. Upvalues: impl, group.
int missingCommand(lua_State* L)
{
    auto* impl = static_cast<ScriptRuntime::Impl*>(lua_touserdata(L, lua_upvalueindex(1)));
    const char* group = lua_tostring(L, lua_upvalueindex(2));
    if (impl == nullptr || group == nullptr) return 0;
    std::size_t length = 0;
    const char* key = luaL_tolstring(L, 2, &length);
    if (key == nullptr) {
        lua_pop(L, 1);
        return 0;
    }
    std::vector<std::string> commands;
    for (const CommandSpec* spec : impl->registry.all()) {
        if (spec->name.starts_with(std::string(group) + ".")) commands.push_back(spec->name);
    }
    recordMissing(L, impl, std::string(key, length), group, std::move(commands), true);
    lua_pop(L, 1);
    return 0;
}

/// `metaIndex`: the metatable every object of the value gets (0: none).
void pushJson(lua_State* L, const Value& value, int depth, int metaIndex)
{
    switch (value.type()) {
    case Value::value_t::boolean:
        lua_pushboolean(L, value.get<bool>() ? 1 : 0);
        break;
    case Value::value_t::number_integer:
    case Value::value_t::number_unsigned:
        lua_pushinteger(L, value.get<std::int64_t>());
        break;
    case Value::value_t::number_float:
        lua_pushnumber(L, value.get<double>());
        break;
    case Value::value_t::string: {
        const std::string& text = value.get_ref<const std::string&>();
        lua_pushlstring(L, text.data(), text.size());
        break;
    }
    case Value::value_t::array: {
        if (depth >= kMaxDepth) {
            lua_pushnil(L);
            break;
        }
        lua_createtable(L, static_cast<int>(value.size()), 0);
        int index = 1;
        for (const Value& item : value) {
            pushJson(L, item, depth + 1, metaIndex);
            lua_rawseti(L, -2, index);
            ++index;
        }
        break;
    }
    case Value::value_t::object: {
        if (depth >= kMaxDepth) {
            lua_pushnil(L);
            break;
        }
        lua_createtable(L, 0, static_cast<int>(value.size()));
        for (auto it = value.begin(); it != value.end(); ++it) {
            const std::string key(it.key());
            lua_pushlstring(L, key.data(), key.size());
            pushJson(L, it.value(), depth + 1, metaIndex);
            lua_rawset(L, -3);
        }
        if (metaIndex > 0) {
            lua_pushvalue(L, metaIndex);
            lua_setmetatable(L, -2);
        }
        break;
    }
    default:
        lua_pushnil(L);
        break;
    }
}

/// The key of the value at `index` as text (a copy is converted, so the key
/// itself stays untouched for lua_next; the stack is left as it was).
std::string keyText(lua_State* L, int index)
{
    lua_pushvalue(L, index);
    std::size_t length = 0;
    const char* text = luaL_tolstring(L, -1, &length);
    std::string out = text != nullptr ? std::string(text, length) : std::string("?");
    lua_pop(L, 2); // the text and the copy
    return out;
}

Value readJson(lua_State* L, int index, int depth)
{
    switch (lua_type(L, index)) {
    case LUA_TNIL:
    case LUA_TNONE:
        return nullptr;
    case LUA_TBOOLEAN:
        return lua_toboolean(L, index) != 0;
    case LUA_TNUMBER:
        if (lua_isinteger(L, index) != 0) return static_cast<std::int64_t>(lua_tointeger(L, index));
        return lua_tonumber(L, index);
    case LUA_TSTRING: {
        std::size_t length = 0;
        const char* text = lua_tolstring(L, index, &length);
        return std::string(text != nullptr ? text : "", length);
    }
    case LUA_TTABLE: {
        if (depth >= kMaxDepth) return "[too deep]";
        const int idx = lua_absindex(L, index);
        const std::ptrdiff_t count = static_cast<std::ptrdiff_t>(lua_rawlen(L, idx));
        bool sequence = count > 0;
        for (std::ptrdiff_t i = 1; sequence && i <= count; ++i) {
            lua_rawgeti(L, idx, static_cast<lua_Integer>(i));
            sequence = lua_isnil(L, -1) == 0;
            lua_pop(L, 1);
        }
        if (sequence) {
            JsonArray out;
            for (std::ptrdiff_t i = 1; i <= count; ++i) {
                lua_rawgeti(L, idx, static_cast<lua_Integer>(i));
                out.push_back(readJson(L, -1, depth + 1));
                lua_pop(L, 1);
            }
            return out;
        }
        Value out = Value::object();
        lua_pushnil(L);
        while (lua_next(L, idx) != 0) {
            const std::string key = keyText(L, -2);
            out[key] = readJson(L, -1, depth + 1);
            lua_pop(L, 1);
        }
        return out;
    }
    case LUA_TFUNCTION:
        return "<function>";
    default:
        return std::string("<") + lua_typename(L, lua_type(L, index)) + ">";
    }
}

/// The refusal or the failure of a command call. `raise` is the text the Lua
/// error carries (empty: the same text as the log entry). It lives in the
/// runtime, not on the stack of the Lua callback: see raiseLuaError().
void recordFailure(ScriptRuntime::Impl& impl, CommandResult failure, const std::string& message, int line, bool withSuggests,
                   const std::string& raise = std::string())
{
    impl.commandFailed = true;
    impl.lastFailure = failure;
    std::string text = message;
    if (!failure.hint.empty()) text += "\n  подсказка: " + failure.hint;
    if (withSuggests && !failure.suggests.empty()) text += "\n  возможно, вы имели в виду: " + joinNames(failure.suggests);
    impl.addLog("error", line, text);
    impl.raiseText = raise.empty() ? text : raise;
}

/// `lua_error()` with nothing left to destroy in the frame it jumps through.
/// A `longjmp` across a frame that holds C++ objects is undefined behaviour:
/// glibc jumps over the frame, MSVC unwinds it and runs the destructors on
/// the way, which corrupts the heap of the Release build. The text is read
/// from the runtime (`impl.raiseText`), so this function and its caller hold
/// no object with a destructor when the jump happens.
int raiseLuaError(ScriptRuntime::Impl& impl, lua_State* L)
{
    luaL_where(L, 1); // the position, as luaL_error() prepends it: "script:12: "
    lua_pushlstring(L, impl.raiseText.data(), impl.raiseText.size());
    lua_concat(L, 2);
    return lua_error(L);
}

/// Calls the command on the main thread and leaves the result table on the
/// stack. False: the run failed, the Lua error is recorded in the runtime.
bool callCommand(lua_State* L, ScriptRuntime::Impl& impl, const std::string& name, int line)
{
    Value args = Value::object();
    if (lua_gettop(L) >= 1) args = readJson(L, 1, 0); // a table: named arguments; a string: the first parameter

    CommandResult result = impl.callOnMain(name, args);
    if (result.errorCode == "TIMEOUT") {
        recordFailure(impl, result, result.message, line, true);
        return false;
    }
    if (!result.ok) {
        recordFailure(impl, result, result.message, line, true);
        return false;
    }
    if (!result.message.empty()) impl.addLog("info", line, name + ": " + result.message);
    for (const Warning& w : result.warnings) {
        std::string text = w.param + ": " + w.message;
        if (!w.correct.empty()) text += " (правильно: " + w.correct + ")";
        impl.addLog("warning", line, text);
    }
    impl.runWarnings.insert(impl.runWarnings.end(), result.warnings.begin(), result.warnings.end());
    // the result table and its objects carry the metatable of this command
    const std::string metaKey = "cxx661_meta:" + name;
    lua_getfield(L, LUA_REGISTRYINDEX, metaKey.c_str());
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_newtable(L);
        lua_pushlightuserdata(L, &impl);
        lua_pushlstring(L, name.data(), name.size());
        lua_pushcclosure(L, missingIndex, 2);
        lua_setfield(L, -2, "__index");
        lua_pushvalue(L, -1);
        lua_setfield(L, LUA_REGISTRYINDEX, metaKey.c_str());
    }
    const int metaIndex = lua_absindex(L, -1);
    pushJson(L, result.toJson(), 0, metaIndex);
    lua_replace(L, -2); // the result takes the place of the metatable
    return true;
}

/// The refusal of a call whose arguments are not the one table {name = value}
/// (a single string counts as the first parameter only where that parameter
/// is a string: describe("widget.add")).
void refuseCall(ScriptRuntime::Impl& impl, const std::string& name, const CommandSpec* spec, int line, bool table, int argc, int type)
{
    std::string what;
    if (table) what = "таблица и ещё " + std::to_string(argc - 1) + " аргумент(а)";
    else if (argc > 1) what = std::to_string(argc) + " аргумент(а)";
    else what = std::string(lua_typename(nullptr, type));
    const std::string message = name + ": ожидается один аргумент — таблица {имя = значение}, получено " + what;
    CommandResult failure = CommandResult::failure("BAD_PARAM", message, spec != nullptr ? "сигнатура: " + CommandRegistry::signature(*spec) : std::string());
    if (spec != nullptr) {
        for (const arinc661::editor::ParamSpec& p : spec->params) failure.suggests.push_back(p.name);
    }
    failure.next.push_back({"describe(\"" + name + "\")", "параметры команды"});
    // the log carries the hint; the Lua error is the message alone
    recordFailure(impl, failure, message, line, false, message);
}

/// `widget.add{type=...}`: the arguments go to the main thread, the result comes back as a table.
/// Holds no object with a destructor: every failure path raises the Lua error
/// from a frame the `longjmp` can safely jump through (see raiseLuaError()).
int commandCall(lua_State* L)
{
    auto* context = static_cast<CallContext*>(lua_touserdata(L, lua_upvalueindex(1)));
    ScriptRuntime::Impl& impl = *context->impl;
    const std::string& name = context->name;
    const CommandSpec* spec = impl.registry.find(name);
    const int line = lineOfText(where(L));
    const int argc = lua_gettop(L);

    // the argument is one table {name = value}; a string counts as the first
    // parameter only where that parameter is a string (describe("widget.add"))
    const bool table = argc >= 1 && lua_type(L, 1) == LUA_TTABLE;
    const bool positional = argc == 1 && !table && spec != nullptr && !spec->params.empty() &&
                            (spec->params.front().type == arinc661::editor::ParamType::String || spec->params.front().type == arinc661::editor::ParamType::Any);
    if (argc > 1 || (argc == 1 && !table && !positional)) {
        refuseCall(impl, name, spec, line, table, argc, argc >= 1 ? lua_type(L, 1) : LUA_TNONE);
        return raiseLuaError(impl, L);
    }
    if (!callCommand(L, impl, name, line)) {
        return raiseLuaError(impl, L);
    }
    return 1;
}

/// print(...) of the sandbox: the log of the run instead of stdout.
int sandboxPrint(lua_State* L)
{
    auto* context = static_cast<CallContext*>(lua_touserdata(L, lua_upvalueindex(1)));
    ScriptRuntime::Impl& impl = *context->impl;
    const int line = lineOfText(where(L));
    std::string text;
    const int top = lua_gettop(L);
    for (int i = 1; i <= top; ++i) {
        if (i > 1) text += '\t';
        std::size_t length = 0;
        const char* part = luaL_tolstring(L, i, &length); // respects __tostring, pushes a copy
        text += part != nullptr ? std::string(part, length) : std::string();
        lua_pop(L, 1);
    }
    impl.addLog("print", line, text);
    return 0;
}

/// Removes what the sandbox must not have: os, io, require, load, debug, package.
void sandbox(sol::state_view& lua)
{
    sol::table globals = lua.globals();
    for (const char* name : {"os", "io", "package", "debug", "require", "load", "loadstring", "loadfile", "dofile", "module", "setfenv", "getfenv"}) {
        globals.set(name, sol::lua_nil);
    }
    globals.set("warn", sol::lua_nil);
    sol::table stringLib = globals["string"];
    stringLib.set("dump", sol::lua_nil);
}

} // namespace

void ScriptRuntime::Impl::explainLuaError(ScriptResult& result, const std::string& message)
{
    result.errorCode = "RUNTIME";
    const ErrorName name = parseLuaError(message);
    const StdCall call = parseStdCall(message);
    if (name.named) {
        // the key the nil came from: read from a result table (or a command group) earlier in the run
        const MissingKey* record = nullptr;
        for (auto it = missingKeys.rbegin(); it != missingKeys.rend(); ++it) {
            if (lower(it->key) == lower(name.name)) {
                record = &*it;
                break;
            }
        }
        if (record != nullptr && record->group) {
            // a command of a group that does not exist: widgets.get -> widget.get
            std::vector<std::string> commands;
            for (const CommandSpec* spec : registry.all()) commands.push_back(spec->name);
            std::vector<std::string> suggests = closest(record->context + "." + name.name, commands, 3, 45.0);
            result.errorHint = "команды '" + record->context + "." + name.name + "' нет; у группы " + record->context + " есть: " +
                               joinNames(record->keys) + (suggests.empty() ? "" : "; возможно, вы имели в виду " + joinNames(suggests));
            result.errorSuggests = suggests;
            result.next.push_back(suggests.empty() ? Hint{"describe()", "обзор всех команд"} : Hint{"describe(\"" + suggests.front() + "\")", "параметры команды"});
            return;
        }
        if (record != nullptr) {
            std::vector<std::string> suggests = closest(name.name, without(record->keys, name.name), 3, 50.0);
            result.errorHint = "у таблицы (результат " + record->context + ") нет ключа '" + name.name + "' (строка " +
                               std::to_string(record->line) + "); ключи: " + joinNames(record->keys);
            result.errorSuggests = suggests;
            result.next.push_back({"describe(\"" + record->context + "\")", "ключи data команды"});
            return;
        }
        if (name.kind == "global") {
            std::vector<std::string> names;
            for (const CommandSpec* spec : registry.all()) names.push_back(spec->name);
            for (const std::string& group : registry.groups()) names.push_back(group);
            std::vector<std::string> suggests = closest(name.name, names, 3, 45.0);
            result.errorHint = "глобального имени '" + name.name + "' нет; команды API — имена с точкой (widget.add); " +
                               (suggests.empty() ? "оглавление: help()" : "возможно, вы имели в виду " + joinNames(suggests));
            result.errorSuggests = suggests;
            result.next.push_back(suggests.empty() ? Hint{"help()", "оглавление справки"} : Hint{"describe(\"" + suggests.front() + "\")", "параметры команды"});
            return;
        }
        if (name.kind == "local" || name.kind == "upvalue") {
            // the local got its nil from somewhere: a missing key read just before is the usual source
            const MissingKey* source = nullptr;
            for (auto it = missingKeys.rbegin(); it != missingKeys.rend(); ++it) {
                if (it->line <= result.errorLine && it->line != result.errorLine) {
                    source = &*it;
                    break;
                }
            }
            if (source != nullptr) {
                result.errorHint = "переменная '" + name.name + "' равна nil: выше (строка " + std::to_string(source->line) +
                                   ") у таблицы (результат " + source->context + ") нет ключа '" + source->key + "'; ключи: " + joinNames(source->keys);
                result.errorSuggests = closest(source->key, without(source->keys, source->key), 3, 50.0);
                result.next.push_back({"describe(\"" + source->context + "\")", "ключи data команды"});
                return;
            }
        }
        result.errorHint = "значение '" + name.name + "' (" + name.kind + ") равно nil в момент операции \"" + name.action +
                           "\"; проверьте, что строкой выше команда вернула ok = true и нужный ключ (describe(\"команда\") перечисляет ключи data)";
        result.next.push_back({"help(\"api\")", "как устроен API"});
        return;
    }
    if (call.found) {
        auto it = kStdSignatures.find(call.function);
        if (it == kStdSignatures.end()) it = kStdSignatures.find(lower(call.function));
        result.errorHint = "проверьте аргументы функции '" + call.function + "' (" + call.detail + ")" +
                           (it != kStdSignatures.end() ? "; ожидает: " + it->second : "; стандартная библиотека Lua 5.4");
        result.next.push_back({"help(\"api\")", "как устроен API"});
        return;
    }
    if (message.find("attempt to") != std::string::npos) {
        result.errorHint = "значение равно nil или не того типа; проверьте предыдущую команду: её ответ r.ok и r.data (ключи перечисляет describe(\"команда\"))";
        result.next.push_back({"help(\"api\")", "как устроен API"});
        return;
    }
    result.errorHint = "ошибка интерпретатора Lua 5.4; проверьте строку " + std::to_string(result.errorLine);
}

ScriptResult ScriptRuntime::Impl::run(const std::string& source, const std::string& chunkName, bool keepChanges)
{
    ScriptResult out;
    const auto start = std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lock(mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        out.ok = false;
        out.outcome = RunOutcome::Busy;
        out.errorCode = "BUSY";
        out.error = "другой скрипт уже выполняется: дождитесь его конца";
        out.errorHint = "history.list() покажет, изменилось ли что-то";
        out.log = JsonArray();
        return out;
    }
    if (stop.load()) {
        out.ok = false;
        out.outcome = RunOutcome::Stopped;
        out.errorCode = "STOP";
        out.error = "редактор завершает работу";
        out.log = JsonArray();
        return out;
    }
    log = JsonArray();
    commandFailed = false;
    lastFailure = CommandResult::success(nullptr);
    missingKeys.clear();
    runWarnings.clear();
    timedOut.store(false);
    const int currentRun = ++runId;

    // the script's history entry opens and closes on the main thread
    const std::string head = scriptHead(source);
    const bool began = onMain([&session = session, head, currentRun] { session.beginScript(head, currentRun); }).has_value();
    if (!began) {
        // the begin stays queued and will open the run later: a matching end follows it
        (void)onMain([&session = session] { session.endScript(); });
        out.ok = false;
        out.outcome = RunOutcome::Timeout;
        out.errorCode = "TIMEOUT";
        out.timedOut = true;
        out.error = "главный поток не ответил за " + std::to_string(limits.callTimeoutMs) + " мс: скрипт не запущен (открыто модальное окно?)";
        out.errorHint = "закройте модальное окно редактора и повторите; DF не изменён";
        out.next.push_back({"history.list()", "история не изменилась"});
        out.log = log;
        out.instructionLimit = limits.instructionLimit;
        out.rolledBack = false;
        return out;
    }
    // whatever happens, the run closes on the main thread (a failure rolls
    // back unless told otherwise); `done` marks the run closed by finish()
    struct Closer {
        Impl& impl;
        int run;
        bool keepChanges{false};
        bool done{false};
        ~Closer()
        {
            if (done) return;
            if (keepChanges) impl.onMain([&session = impl.session] { session.endScript(); });
            else impl.onMain([&session = impl.session, run = run] { session.rollbackScript(run); });
        }
    } closer{*this, currentRun, keepChanges};

    AllocState alloc;
    alloc.limit = limits.memoryLimitBytes;
    RunState run;
    run.limit = std::max<std::int64_t>(limits.instructionLimit, 1000);
    run.deadline = start + std::chrono::milliseconds(std::max(limits.timeLimitMs, 10));
    run.stop = &stop;
    t_run = &run;
    active.store(&run);
    struct RunGuard {
        Impl* self;
        ~RunGuard()
        {
            self->active.store(nullptr);
            t_run = nullptr;
        }
    } runGuard{this};

    sol::state lua(sol::default_at_panic, limitedAlloc, &alloc);
    lua_State* L = lua.lua_state();
    lua_sethook(L, countHook, LUA_MASKCOUNT, kHookEvery);
    // only the harmless standard libraries are linked in and opened (os, io
    // and package are not even compiled into lua54); sol2's open_libraries
    // would reference them all, so the libs are opened directly
    struct Lib {
        const char* name;
        lua_CFunction open;
    };
    constexpr Lib kLibraries[] = {{LUA_GNAME, luaopen_base}, {"string", luaopen_string}, {"table", luaopen_table},
                                  {"math", luaopen_math},     {"coroutine", luaopen_coroutine}};
    for (const Lib& lib : kLibraries) {
        luaL_requiref(L, lib.name, lib.open, 1); // opens the library and sets the global
        lua_pop(L, 1);
    }
    sandbox(lua);

    // print of the sandbox
    CallContext context{this, {}};
    lua_pushlightuserdata(L, &context);
    lua_pushcclosure(L, sandboxPrint, 1);
    lua_setglobal(L, "print");

    // every command: widget.add{...} -> the table `widget` with the field `add`
    std::deque<CallContext> contexts; // stable addresses: every closure has its own
    for (const CommandSpec* spec : registry.all()) {
        contexts.push_back(CallContext{this, spec->name});
        const std::size_t dot = spec->name.find('.');
        if (dot == std::string::npos) {
            lua_pushlightuserdata(L, &contexts.back());
            lua_pushcclosure(L, commandCall, 1);
            lua_setglobal(L, spec->name.c_str());
            continue;
        }
        const std::string group = spec->name.substr(0, dot);
        const std::string field = spec->name.substr(dot + 1);
        lua_getglobal(L, group.c_str()); // the group table, created on first use
        if (lua_isnil(L, -1)) {
            lua_pop(L, 1);
            lua_newtable(L);
            // a missing field of the group is a missing command: record it with the group's commands
            lua_newtable(L);
            lua_pushlightuserdata(L, this);
            lua_pushlstring(L, group.data(), group.size());
            lua_pushcclosure(L, missingCommand, 2);
            lua_setfield(L, -2, "__index");
            lua_setmetatable(L, -2);
            lua_pushvalue(L, -1);
            lua_setglobal(L, group.c_str());
        }
        lua_pushlightuserdata(L, &contexts.back());
        lua_pushcclosure(L, commandCall, 1);
        lua_setfield(L, -2, field.c_str()); // pops the closure
        lua_pop(L, 1);                      // the group table
    }

    // the names the sandbox itself defines: everything else the chunk defines is reported
    std::set<std::string> builtin;
    {
        sol::table globals = lua.globals();
        for (const auto& entry : globals) builtin.insert(entry.first.as<std::string>());
    }

    const auto finish = [&](ScriptResult& result) {
        result.instructions = run.instructions;
        result.instructionLimit = limits.instructionLimit;
        result.elapsedMs = static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
        result.log = log;
        result.timedOut = timedOut.load();
        // the keys read from tables that have them not: warnings (one per line and key)
        std::set<std::string> seen;
        for (const MissingKey& m : missingKeys) {
            if (seen.insert(std::to_string(m.line) + ":" + m.context + ":" + m.key).second) result.warnings.push_back(missingKeyWarning(m));
        }
        result.warnings.insert(result.warnings.end(), runWarnings.begin(), runWarnings.end());
        if (result.ok) {
            // the entry of the script is written before the position is read (closing twice is harmless)
            onMain([&session = session] { session.endScript(); });
            closer.done = true;
            if (Document* doc = session.current(); doc != nullptr) {
                result.historyEntries = doc->history.entriesOfRun(currentRun);
                result.historyEntry = result.historyEntries.empty() ? -1 : result.historyEntries.front();
            }
            return;
        }
        const std::vector<std::string> applied = session.appliedCommands();
        if (keepChanges) {
            onMain([&session = session] { session.endScript(); });
            closer.done = true;
            result.kept = applied;
            result.rolledBack = false;
            if (Document* doc = session.current(); doc != nullptr) {
                result.historyEntries = doc->history.entriesOfRun(currentRun);
                result.historyEntry = result.historyEntries.empty() ? -1 : result.historyEntries.front();
            }
            if (!applied.empty()) {
                const std::string note = "правки скрипта остались (" + joinNames(applied) + "), запись истории " +
                                         (result.historyEntry >= 0 ? std::to_string(result.historyEntry) : "не создана") + "; undo() вернёт всё";
                result.errorHint = result.errorHint.empty() ? note : result.errorHint + "; " + note;
                result.next.push_back({"undo()", "вернуть всё, что изменил скрипт"});
                result.next.push_back({"history.list()", "записи истории"});
            }
            return;
        }
        // the default: everything the run changed goes back, the history stays whole
        const std::size_t restored = onMain([&session = session, currentRun] { return static_cast<std::size_t>(session.rollbackScript(currentRun)); }).value_or(0);
        closer.done = true;
        result.undone = applied;
        result.historyEntries.clear();
        result.historyEntry = -1;
        if (applied.empty()) {
            result.rolledBack = false; // nothing had changed
            return;
        }
        result.rolledBack = restored > 0 || !timedOut.load();
        if (timedOut.load() && restored == 0) {
            result.rolledBack = true; // queued: the main thread rolls back as soon as it is free
        }
        const std::string note = "скрипт остановлен после правок (" + joinNames(applied) +
                                 "); редактор откатил эти правки, история осталась целой";
        result.errorHint = result.errorHint.empty() ? note : result.errorHint + "; " + note;
        result.next.insert(result.next.begin(), {"history.list()", "история осталась целой"});
    };

    sol::load_result loaded = lua.load(source, chunkName);
    if (!loaded.valid()) {
        out.ok = false;
        out.outcome = RunOutcome::SyntaxError;
        out.errorCode = "SYNTAX";
        out.error = loaded.get<sol::error>().what();
        out.errorLine = lineOfText(out.error);
        out.errorHint = "синтаксис Lua 5.4: параметры команды — таблица в фигурных скобках, например widget.add{type=\"A661_PANEL\"}";
        addLog("error", out.errorLine, out.error);
        finish(out);
        return out;
    }

    sol::protected_function chunk = loaded;
    sol::protected_function_result result = chunk();
    if (!result.valid()) {
        std::string message;
        if (result.get_type() == sol::type::string) {
            message = result.get<std::string>();
        } else {
            message = result.get<sol::error>().what(); // a non-string error value: its text
        }
        out.ok = false;
        out.errorLine = lineOfText(message);
        out.error = message;
        if (commandFailed) {
            out.outcome = RunOutcome::CommandFailed;
            out.errorCode = lastFailure.errorCode;
            out.errorHint = lastFailure.hint;
            out.errorSuggests = lastFailure.suggests;
            out.next = lastFailure.next;
        } else if (run.failure == "LIMIT" || run.failure == "TIME" || run.failure == "STOP") {
            out.errorCode = run.failure;
            out.outcome = RunOutcome::Limit;
            if (run.failure == "LIMIT") {
                out.errorHint = "лимит инструкций instruction_limit = " + std::to_string(limits.instructionLimit) +
                                "; разбейте скрипт на части или поднимите его в настройках [script]. Выполнено " + std::to_string(run.instructions);
                out.next.push_back({"history.list()", "история"});
            }
        } else if (alloc.exhausted) {
            out.errorCode = "LIMIT";
            out.outcome = RunOutcome::Limit;
            out.errorHint = "превышен лимит памяти песочницы; обрабатывайте данные порциями";
        } else if (timedOut.load()) {
            out.errorCode = "TIMEOUT";
            out.outcome = RunOutcome::Timeout;
            out.errorHint = "главный поток занят (открыто модальное окно?); команды не выполняются";
        } else {
            out.outcome = RunOutcome::LuaError;
            explainLuaError(out, message);
            addLog("error", out.errorLine, message);
        }
        finish(out);
        return out;
    }

    // the values the chunk returned
    JsonArray returns;
    for (int i = 0; i < static_cast<int>(result.return_count()); ++i) {
        sol::object value = result.get<sol::object>(i);
        value.push();
        returns.push_back(readJson(L, -1, 0));
        lua_pop(L, 1);
    }
    out.returns = returns;

    // the global variables the chunk defined (functions excluded: helpers of the script)
    Value globalsOut = Value::object();
    sol::table globals = lua.globals();
    for (const auto& entry : globals) {
        const std::string name = entry.first.as<std::string>();
        if (builtin.count(name) != 0 || entry.second.get_type() == sol::type::function) continue;
        entry.second.push();
        globalsOut[name] = readJson(L, -1, 0);
        lua_pop(L, 1);
    }
    out.globals = globalsOut;
    finish(out);
    return out;
}

ScriptRuntime::ScriptRuntime(const CommandRegistry& registry, EditorSession& session, MainThreadQueue& queue, Limits limits)
    : impl_(std::make_unique<Impl>(registry, session, queue, limits))
{
}

ScriptRuntime::~ScriptRuntime() = default;

bool ScriptRuntime::busy() const
{
    if (!impl_->mutex.try_lock()) return true;
    impl_->mutex.unlock(); // it was free: nothing runs
    return false;
}

void ScriptRuntime::setLimits(Limits limits)
{
    impl_->limits = limits;
}

const Limits& ScriptRuntime::limits() const
{
    return impl_->limits;
}

ScriptResult ScriptRuntime::run(const std::string& source, const std::string& chunkName, bool keepChanges)
{
    return impl_->run(source, chunkName, keepChanges);
}

void ScriptRuntime::runAsync(const std::string& source, std::string chunkName, std::function<void(const ScriptResult&)> done)
{
    if (impl_->worker.joinable()) impl_->worker.join(); // the previous run is over (the callback is already posted)
    impl_->worker = std::thread([impl = impl_.get(), source, chunkName = std::move(chunkName), done = std::move(done)] {
        const ScriptResult result = impl->run(source, chunkName, false);
        impl->queue.post([done, result] {
            if (done) done(result);
        });
    });
}

} // namespace arinc661::script
