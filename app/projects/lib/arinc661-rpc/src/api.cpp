#include "arinc661/rpc/api.h"

#include <future>
#include <memory>

#include "arinc661/editor/suggest.h"
#include "arinc661/rpc/server.h"

namespace arinc661::rpc {

using namespace arinc661::editor;

ApiDispatcher::ApiDispatcher(const CommandRegistry& registry, EditorSession& session, MainThreadQueue& queue, ScriptRuntime* script)
    : registry_(registry), session_(session), queue_(queue), script_(script)
{
}

std::vector<std::string> ApiDispatcher::methods() const
{
    std::vector<std::string> out;
    out.emplace_back("eval_script");
    for (const CommandSpec* spec : registry_.all()) out.push_back(spec->name);
    return out;
}

Value ApiDispatcher::operator()(const Request& request) const
{
    Value params = request.params.is_null() ? Value::object() : request.params;
    // a one-element array is the positional form: describe(["widget.add"])
    if (params.is_array() && params.size() == 1) params = params.front();

    if (request.method == "eval_script" || request.method == "script" || request.method == "eval") {
        if (script_ == nullptr) {
            return CommandResult::failure("UNAVAILABLE", "скрипты Lua недоступны в этой сборке", "используйте команды напрямую: describe()").toJson();
        }
        std::string source = params.is_string() ? params.get<std::string>() : stringOr(params, "source", "");
        if (source.empty()) {
            CommandResult r = CommandResult::failure("BAD_PARAM", "не указан source — текст скрипта Lua",
                                                      "пример: eval_script{source=\"print(hello().data.what)\"}");
            r.next.push_back({"help(\"api\")", "как устроен API"});
            return r.toJson();
        }
        const std::string name = stringOr(params, "name", "script");
        // keep_changes = true: a failed run leaves its changes in the document
        // (the answer names the history entry); the default rolls them back
        const bool keepChanges = boolOr(params, "keep_changes", false);
        // the chunk runs here, on the server thread; its commands go to the main thread
        return script_->run(source, name, keepChanges).toJson();
    }

    // every other method is a command of the registry (hello, help, describe,
    // screenshot included); an unknown one answers with suggestions
    auto promise = std::make_shared<std::promise<CommandResult>>();
    std::future<CommandResult> future = promise->get_future();
    const std::string method = request.method;
    // the task carries its own copies: a late main thread never touches a gone scope
    queue_.post([&registry = registry_, &session = session_, promise, method, params] {
        try {
            promise->set_value(registry.execute(session, method, params));
        } catch (const std::exception& e) {
            promise->set_value(CommandResult::failure("RUNTIME", std::string("исключение в команде ") + method + ": " + e.what(), "сообщите разработчику"));
        } catch (...) {
            promise->set_value(CommandResult::failure("RUNTIME", "неизвестное исключение в команде " + method, "сообщите разработчику"));
        }
    });
    if (future.wait_for(timeout_) != std::future_status::ready) {
        // the main thread is busy (a modal dialog): the same fields as any other error
        const CommandSpec* spec = registry_.find(method);
        CommandResult r = CommandResult::failure("TIMEOUT", "главный поток не ответил за " + std::to_string(timeout_.count()) +
                                                            " мс: команда " + method + " не выполнена (открыто модальное окно?)",
                                                 spec != nullptr ? "сигнатура: " + CommandRegistry::signature(*spec) + "; закройте модальное окно и повторите"
                                                                 : "закройте модальное окно редактора и повторите");
        r.next.push_back({"history.list{}", "история не изменилась этой командой"});
        return r.toJson();
    }
    return future.get().toJson();
}

} // namespace arinc661::rpc
