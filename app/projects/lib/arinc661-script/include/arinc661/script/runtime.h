// The Lua side of the editor API: every command of the registry is a Lua
// function with the same name and parameters (widget.add{layer=1, ...}),
// run in a sandbox with limits. The script never touches the GUI: it runs on
// its own thread and every command is handed over to the main thread through
// MainThreadQueue; one run of a script is one entry of the history.
//
// Lua 5.4 comes from the official tarball (cpm pantry, custom recipe), the
// bindings are sol2 3.5 (header-only, MIT): both fit gcc-15 and MSVC, and
// sol2's state_view keeps the script runtime independent of who owns the
// lua_State. sol2 is confined to runtime.cpp; everything here is plain C++.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "arinc661/editor/commands.h"
#include "arinc661/editor/dispatch.h"
#include "arinc661/editor/document.h"
#include "arinc661/editor/export.h"
#include "arinc661/editor/value.h"
#include "arinc661/script/export.h"

namespace arinc661::script {

using arinc661::editor::CommandRegistry;
using arinc661::editor::EditorSession;
using arinc661::editor::JsonArray;
using arinc661::editor::MainThreadQueue;
using arinc661::editor::Value;

/// Limits of the sandbox for one run.
struct Limits {
    std::int64_t instructionLimit{100'000'000}; // Lua VM instructions
    int timeLimitMs{2000};                      // wall clock
    std::size_t memoryLimitBytes{64u << 20};    // Lua heap
    int callTimeoutMs{5000};                    // wait for the main thread per command
};

/// What one run of a script produced.
struct ARINC661_SCRIPT_API ScriptResult {
    bool ok{true};
    std::string error;          // message of the failure ("" when ok)
    int errorLine{-1};          // line of the chunk the failure is attributed to
    std::string errorCode;      // command error code (NOT_FOUND ...), LIMIT, SYNTAX, RUNTIME, BUSY
    std::string errorHint;      // what to call next (from the failed command)
    std::vector<std::string> errorSuggests;
    Value returns = JsonArray();  // values returned by the chunk
    Value globals = Value::object(); // global variables the chunk defined
    Value log = JsonArray();      // [{kind: print|error|info, line, text}]
    std::int64_t instructions{0};
    double elapsedMs{0.0};
    std::ptrdiff_t historyEntry{-1}; // index of the history entry of the run (-1: nothing changed)

    [[nodiscard]] Value toJson() const;
};

/// Runs Lua scripts over the opened Definition File.
class ARINC661_SCRIPT_API ScriptRuntime {
public:
    ScriptRuntime(const CommandRegistry& registry, EditorSession& session, MainThreadQueue& queue, Limits limits = {});
    ~ScriptRuntime();
    ScriptRuntime(const ScriptRuntime&) = delete;
    ScriptRuntime& operator=(const ScriptRuntime&) = delete;

    void setLimits(Limits limits);
    [[nodiscard]] const Limits& limits() const;

    /// Runs `source` on the calling thread (a worker or the RPC thread, never
    /// the main thread when the queue is deferred): every command is executed
    /// on the main thread through the queue. One script at a time: a second
    /// run while one is in progress answers ok = false, errorCode BUSY.
    ScriptResult run(const std::string& source, const std::string& chunkName = "script");

    /// Runs `source` on a worker thread and hands the result to `done` on the
    /// main thread (through the queue).
    void runAsync(const std::string& source, std::string chunkName, std::function<void(const ScriptResult&)> done);

    [[nodiscard]] bool busy() const;

    class Impl;

private:
    std::unique_ptr<Impl> impl_;
};

} // namespace arinc661::script
