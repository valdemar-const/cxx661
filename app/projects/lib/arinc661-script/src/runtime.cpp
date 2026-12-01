// The Lua script runtime (sol2 is confined to this file).
#include "arinc661/script/runtime.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <future>
#include <set>
#include <sstream>
#include <thread>

#include <sol/sol.hpp>

#include "arinc661/editor/suggest.h"

namespace arinc661::script {

using arinc661::editor::CommandResult;
using arinc661::editor::CommandSpec;
using arinc661::editor::joinNames;

namespace {

constexpr int kHookEvery = 500; // VM instructions between two hook calls
constexpr int kMaxDepth = 32;   // nesting read back from Lua values

// ---------------------------------------------------------------------------
// JSON <-> Lua
// ---------------------------------------------------------------------------

void pushJson(lua_State* L, const Value& value, int depth = 0)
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
            pushJson(L, item, depth + 1);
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
            pushJson(L, it.value(), depth + 1);
            lua_rawset(L, -3);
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

/// "script:12: message" -> 12 (-1 when there is no position).
int lineOf(const std::string& text)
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
    std::string out;
    std::istringstream lines(source);
    std::string line;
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
        luaL_error(L, "превышен лимит инструкций Lua (%d); разбейте скрипт на части", static_cast<int>(state->limit));
    }
    if (std::chrono::steady_clock::now() > state->deadline) {
        state->failure = "TIME";
        luaL_error(L, "превышен лимит времени скрипта; уменьшите работу или поднимите time_limit_ms в настройках [script]");
    }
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
    out["elapsed_ms"] = static_cast<std::int64_t>(elapsedMs);
    out["history_entry"] = historyEntry >= 0 ? Value(historyEntry) : Value(nullptr);
    if (!ok) {
        out["code"] = errorCode;
        out["message"] = error;
        if (errorLine >= 0) out["line"] = errorLine;
        if (!errorHint.empty()) out["hint"] = errorHint;
        if (!errorSuggests.empty()) out["suggest"] = errorSuggests;
    } else if (historyEntry >= 0) {
        out["message"] = "скрипт выполнен: запись истории " + std::to_string(historyEntry);
    } else {
        out["message"] = "скрипт выполнен: DF не изменён";
    }
    return out;
}

// ---------------------------------------------------------------------------
// ScriptRuntime::Impl
// ---------------------------------------------------------------------------

class ScriptRuntime::Impl {
public:
    class TimeoutError final : public std::runtime_error {
    public:
        using std::runtime_error::runtime_error;
    };

    Impl(const CommandRegistry& commands, EditorSession& document, MainThreadQueue& mainQueue, const Limits& sandboxLimits)
        : registry(commands), session(document), queue(mainQueue), limits(sandboxLimits)
    {
    }

    ~Impl()
    {
        stop.store(true);
        // a running script ends at its next hook (the deadline is now)
        if (RunState* running = active.load(); running != nullptr) running->deadline = std::chrono::steady_clock::now();
        if (worker.joinable()) worker.join();
    }

    /// Runs `task` on the main thread and waits for it (at most limits.callTimeoutMs).
    template<class F>
    auto onMain(F&& task) -> std::invoke_result_t<F>
    {
        using R = std::invoke_result_t<F>;
        std::promise<R> promise;
        std::future<R> future = promise.get_future();
        queue.post([&promise, fn = std::forward<F>(task)]() mutable {
            try {
                if constexpr (std::is_void_v<R>) {
                    fn();
                    promise.set_value();
                } else {
                    promise.set_value(fn());
                }
            } catch (...) {
                promise.set_exception(std::current_exception());
            }
        });
        if (future.wait_for(std::chrono::milliseconds(limits.callTimeoutMs)) != std::future_status::ready) {
            // the main thread never came round to it (a modal dialog, a blocked event loop)
            if constexpr (std::is_void_v<R>) return;
            else return R{};
        }
        return future.get();
    }

    /// Runs a command on the main thread; TimeoutError when the main thread did not answer.
    CommandResult callOnMain(const std::string& name, const Value& args)
    {
        std::promise<CommandResult> promise;
        std::future<CommandResult> future = promise.get_future();
        queue.post([this, &promise, &name, &args] {
            try {
                promise.set_value(registry.execute(session, name, args));
            } catch (const std::exception& e) {
                promise.set_value(CommandResult::failure("RUNTIME", std::string("исключение в команде ") + name + ": " + e.what(), "сообщите разработчику"));
            } catch (...) {
                promise.set_value(CommandResult::failure("RUNTIME", "неизвестное исключение в команде " + name, "сообщите разработчику"));
            }
        });
        if (future.wait_for(std::chrono::milliseconds(limits.callTimeoutMs)) != std::future_status::ready) {
            throw TimeoutError("главный поток не ответил за " + std::to_string(limits.callTimeoutMs) +
                               " мс (открыто модальное окно?): команда " + name + " не выполнена");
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

    ScriptResult run(const std::string& source, const std::string& chunkName);

    const CommandRegistry& registry;
    EditorSession& session;
    MainThreadQueue& queue;
    Limits limits;
    std::mutex mutex;                 // one script at a time
    std::atomic<RunState*> active{nullptr};
    std::atomic<bool> stop{false};
    std::thread worker;               // the runAsync() worker
    Value log = JsonArray();         // the log of the current/last run
    bool commandFailed{false};        // a command raised a Lua error during the run
    CommandResult lastFailure{CommandResult::success(nullptr)};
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

/// `widget.add{layer=1, ...}`: the arguments go to the main thread, the result comes back as a table.
int commandCall(lua_State* L)
{
    auto* context = static_cast<CallContext*>(lua_touserdata(L, lua_upvalueindex(1)));
    ScriptRuntime::Impl& impl = *context->impl;
    const std::string& name = context->name;
    Value args = Value::object();
    if (lua_gettop(L) >= 1) args = readJson(L, 1, 0); // a table: named arguments; anything else: the first parameter

    const int line = lineOf(where(L));

    CommandResult result = CommandResult::failure("RUNTIME", "команда не выполнена");
    try {
        result = impl.callOnMain(name, args);
    } catch (const ScriptRuntime::Impl::TimeoutError& e) {
        impl.addLog("error", line, e.what());
        return luaL_error(L, "%s", e.what());
    }
    if (!result.ok) {
        impl.commandFailed = true;
        impl.lastFailure = result;
        std::string text = result.message;
        if (!result.hint.empty()) text += "\n  подсказка: " + result.hint;
        if (!result.suggests.empty()) text += "\n  возможно, вы имели в виду: " + joinNames(result.suggests);
        impl.addLog("error", line, text);
        // the protected call of sol2 prefixes the position of the Lua line itself
        return luaL_error(L, "%s", text.c_str());
    }
    if (!result.message.empty()) impl.addLog("info", line, name + ": " + result.message);
    pushJson(L, result.toJson());
    return 1;
}

/// print(...) of the sandbox: the log of the run instead of stdout.
int sandboxPrint(lua_State* L)
{
    auto* context = static_cast<CallContext*>(lua_touserdata(L, lua_upvalueindex(1)));
    ScriptRuntime::Impl& impl = *context->impl;
    const int line = lineOf(where(L));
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

ScriptResult ScriptRuntime::Impl::run(const std::string& source, const std::string& chunkName)
{
    ScriptResult out;
    const auto start = std::chrono::steady_clock::now();
    std::unique_lock<std::mutex> lock(mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        out.ok = false;
        out.errorCode = "BUSY";
        out.error = "другой скрипт уже выполняется: дождитесь его конца";
        out.errorHint = "history.list() покажет, изменилось ли что-то";
        out.log = JsonArray();
        return out;
    }
    if (stop.load()) {
        out.ok = false;
        out.errorCode = "STOP";
        out.error = "редактор завершает работу";
        out.log = JsonArray();
        return out;
    }
    log = JsonArray();
    commandFailed = false;
    lastFailure = CommandResult::success(nullptr);

    // the script's history entry opens and closes on the main thread
    const std::ptrdiff_t positionBefore = session.current() != nullptr ? session.current()->history.position() : 0;
    onMain([&] { session.beginScript(scriptHead(source)); });
    struct Close {
        Impl& impl;
        ~Close()
        {
            impl.onMain([&] { impl.session.endScript(); });
        }
    } closer{*this};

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
        // the entry of the script is written before the position is read (closing twice is harmless)
        onMain([&] { session.endScript(); });
        result.instructions = run.instructions;
        result.elapsedMs = static_cast<double>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count());
        result.log = log;
        const std::ptrdiff_t positionAfter = session.current() != nullptr ? session.current()->history.position() : 0;
        result.historyEntry = positionAfter > positionBefore ? positionAfter - 1 : -1;
    };

    sol::load_result loaded = lua.load(source, chunkName);
    if (!loaded.valid()) {
        out.ok = false;
        out.errorCode = "SYNTAX";
        out.error = loaded.get<sol::error>().what();
        out.errorLine = lineOf(out.error);
        out.errorHint = "синтаксис Lua 5.4: параметры команды — таблица в фигурных скобках, например widget.add{layer=1, type=\"A661_PANEL\"}";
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
        out.errorLine = lineOf(message);
        out.error = message;
        if (commandFailed) {
            out.errorCode = lastFailure.errorCode;
            out.errorHint = lastFailure.hint;
            out.errorSuggests = lastFailure.suggests;
        } else if (run.failure == "LIMIT" || run.failure == "TIME" || run.failure == "STOP") {
            out.errorCode = run.failure;
        } else if (alloc.exhausted) {
            out.errorCode = "LIMIT";
            out.errorHint = "превышен лимит памяти песочницы; обрабатывайте данные порциями";
        } else {
            out.errorCode = "RUNTIME";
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

ScriptResult ScriptRuntime::run(const std::string& source, const std::string& chunkName)
{
    return impl_->run(source, chunkName);
}

void ScriptRuntime::runAsync(const std::string& source, std::string chunkName, std::function<void(const ScriptResult&)> done)
{
    if (impl_->worker.joinable()) impl_->worker.join(); // the previous run is over (the callback is already posted)
    impl_->worker = std::thread([impl = impl_.get(), source, chunkName, done] {
        const ScriptResult result = impl->run(source, chunkName);
        impl->queue.post([done, result] {
            if (done) done(result);
        });
    });
}

} // namespace arinc661::script
