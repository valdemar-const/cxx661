// The methods of the local management server, bound to the editor: hello,
// help, describe, eval_script, screenshot and every command of the registry
// by name (widget.add ...). The dispatcher runs on the server thread; each
// command is executed on the main thread through MainThreadQueue and the
// answer is sent after it ran. Every answer is a CommandResult as JSON
// ({ok, data, message, warnings?, next} or {ok: false, code, message, hint,
// suggest?, next}); a busy main thread answers code TIMEOUT the same way.
#pragma once

#include <chrono>
#include <string>

#include "arinc661/editor/commands.h"
#include "arinc661/editor/dispatch.h"
#include "arinc661/editor/document.h"
#include "arinc661/rpc/export.h"
#include "arinc661/rpc/jsonrpc.h"
#include "arinc661/script/runtime.h"

namespace arinc661::rpc {

using arinc661::editor::CommandRegistry;
using arinc661::editor::CommandSpec;
using arinc661::editor::EditorSession;
using arinc661::editor::MainThreadQueue;
using arinc661::editor::Value;
using arinc661::script::ScriptRuntime;

class ARINC661_RPC_API ApiDispatcher {
public:
    /// `script` may be null (no Lua in this build): eval_script then answers UNAVAILABLE.
    ApiDispatcher(const CommandRegistry& registry, EditorSession& session, MainThreadQueue& queue, ScriptRuntime* script);

    /// How long a request waits for the main thread (a modal dialog blocks it).
    void setCallTimeout(std::chrono::milliseconds timeout) { timeout_ = timeout; }
    [[nodiscard]] std::chrono::milliseconds callTimeout() const { return timeout_; }

    /// The names of the methods (the registry commands and eval_script).
    [[nodiscard]] std::vector<std::string> methods() const;

    /// Answers one request; a main thread that did not answer in time answers code TIMEOUT.
    Value operator()(const Request& request) const;

private:
    const CommandRegistry& registry_;
    EditorSession& session_;
    MainThreadQueue& queue_;
    ScriptRuntime* script_;
    std::chrono::milliseconds timeout_{5000};
};

} // namespace arinc661::rpc
