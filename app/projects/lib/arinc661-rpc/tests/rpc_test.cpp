// Unit tests of the local management server: the JSON-RPC 2.0 parser and
// the HTTP listener with the dispatcher over the real commands (hello,
// describe, eval_script, an unknown method with suggestions, the token, a
// busy port).
#include <gtest/gtest.h>

#include <boost/asio.hpp>

#include <chrono>
#include <filesystem>
#include <memory>
#include <mutex>
#include <thread>

#include "arinc661/editor/editor.h"
#include "arinc661/rpc/api.h"
#include "arinc661/rpc/server.h"
#include "arinc661/script/runtime.h"

namespace asio = boost::asio;
using asio::ip::tcp;

using namespace arinc661;
using namespace arinc661::editor;
using namespace arinc661::rpc;
using arinc661::script::ScriptRuntime;

namespace {

struct HttpAnswer {
    int status = 0;
    std::string headers;
    std::string body;
};

/// A free TCP port on the loopback interface (binds to 0, reads it, closes).
std::uint16_t freePort()
{
    asio::io_context io;
    tcp::acceptor acceptor(io, tcp::endpoint(asio::ip::make_address("127.0.0.1"), 0));
    return acceptor.local_endpoint().port();
}

/// One HTTP request over a fresh connection; the server closes it after the answer.
HttpAnswer http(const std::string& method, std::uint16_t port, const std::string& body, const std::string& authorization = {})
{
    asio::io_context io;
    tcp::socket socket(io);
    tcp::resolver resolver(io);
    asio::connect(socket, resolver.resolve("127.0.0.1", std::to_string(port)));
    std::string request = method + " / HTTP/1.1\r\nHost: 127.0.0.1\r\n";
    if (!authorization.empty()) request += "Authorization: Bearer " + authorization + "\r\n";
    if (!body.empty()) {
        request += "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
    }
    request += "\r\n" + body;
    asio::write(socket, asio::buffer(request));
    socket.shutdown(tcp::socket::shutdown_send);
    std::string answer;
    boost::system::error_code ec;
    // read until the server closes the connection
    asio::read(socket, asio::dynamic_buffer(answer), [&ec](const boost::system::error_code& error, std::size_t) -> std::size_t {
        if (error) ec = error;
        return error ? 0 : 1;
    }, ec);
    (void)ec;
    HttpAnswer out;
    const std::size_t split = answer.find("\r\n\r\n");
    out.headers = split == std::string::npos ? answer : answer.substr(0, split);
    out.body = split == std::string::npos ? std::string() : answer.substr(split + 4);
    out.status = std::atoi(answer.c_str() + 9);
    return out;
}

std::string post(std::uint16_t port, const std::string& body, const std::string& authorization = {})
{
    return http("POST", port, body, authorization).body;
}

/// The editor side of the tests: a session, a registry, a script runtime, a dispatcher.
struct Editor {
    CdsDefinition definition;
    std::unique_ptr<EditorSession> session;
    CommandRegistry registry;
    InlineQueue queue;
    std::unique_ptr<ScriptRuntime> script;
    std::unique_ptr<ApiDispatcher> api;

    Editor()
    {
        definition.catalog = &WidgetCatalog::forSupplement(6);
        definition.supplement = 6;
        session = std::make_unique<EditorSession>(definition);
        registerBuiltinCommands(registry);
        script = std::make_unique<ScriptRuntime>(registry, *session, queue, arinc661::script::Limits{});
        api = std::make_unique<ApiDispatcher>(registry, *session, queue, script.get());
    }
};

} // namespace

// ---------------------------------------------------------------------------
// JSON-RPC messages
// ---------------------------------------------------------------------------

TEST(JsonRpc, ParsesOneRequest)
{
    const Parsed parsed = parseRequests(R"({"jsonrpc": "2.0", "id": 7, "method": "widget.add", "params": {"layer": 1, "type": "A661_PANEL"}})");
    ASSERT_TRUE(parsed.ok()) << dump(parsed.error);
    ASSERT_EQ(parsed.requests.size(), 1u);
    EXPECT_EQ(parsed.requests[0].method, "widget.add");
    EXPECT_EQ(parsed.requests[0].id, 7);
    EXPECT_FALSE(parsed.requests[0].notification);
    EXPECT_EQ(at(parsed.requests[0].params, "type"), "A661_PANEL");

    const Parsed notification = parseRequests(R"({"jsonrpc":"2.0","method":"hello"})");
    ASSERT_TRUE(notification.ok());
    ASSERT_EQ(notification.requests.size(), 1u);
    EXPECT_TRUE(notification.requests[0].notification);
    EXPECT_TRUE(notification.requests[0].params.is_object());
}

TEST(JsonRpc, ParsesABatch)
{
    const Parsed parsed = parseRequests(R"([{"jsonrpc":"2.0","id":1,"method":"hello"},{"jsonrpc":"2.0","method":"help"},{"jsonrpc":"2.0","id":"b","method":"describe","params":["widget.add"]}])");
    ASSERT_TRUE(parsed.ok());
    ASSERT_EQ(parsed.requests.size(), 3u);
    EXPECT_EQ(parsed.requests[2].id, "b");
    EXPECT_TRUE(parsed.requests[2].params.is_array());
}

TEST(JsonRpc, ParseErrorAndInvalidRequest)
{
    Parsed parsed = parseRequests("{not json");
    EXPECT_FALSE(parsed.ok());
    EXPECT_EQ(at(at(parsed.error, "error"), "code"), code::parseError);

    parsed = parseRequests(R"({"jsonrpc":"1.0","id":3,"method":"hello"})");
    EXPECT_FALSE(parsed.ok());
    EXPECT_EQ(at(at(parsed.error, "error"), "code"), code::invalidRequest);
    EXPECT_EQ(at(parsed.error, "id"), 3);

    parsed = parseRequests("[]");
    EXPECT_FALSE(parsed.ok());
    EXPECT_EQ(at(at(parsed.error, "error"), "code"), code::invalidRequest);

    parsed = parseRequests(R"([{"jsonrpc":"2.0","id":1,"method":"hello"}, 42])");
    ASSERT_TRUE(parsed.ok());
    ASSERT_EQ(parsed.requests.size(), 2u);
    EXPECT_TRUE(parsed.requests[1].method.empty()); // answered as an invalid request
}

TEST(JsonRpc, Responses)
{
    const Value ok = resultResponse(5, object({{"a", 1}}));
    EXPECT_EQ(at(ok, "jsonrpc"), "2.0");
    EXPECT_EQ(at(ok, "id"), 5);
    EXPECT_EQ(at(at(ok, "result"), "a"), 1);
    const Value error = errorResponse(nullptr, code::methodNotFound, "нет", object({{"suggest", JsonArray{"hello"}}}));
    EXPECT_TRUE(at(error, "id").is_null());
    EXPECT_EQ(at(at(error, "error"), "code"), code::methodNotFound);
    EXPECT_EQ(at(at(at(error, "error"), "data"), "suggest").size(), 1u);
    EXPECT_EQ(serializeResponses({}), "");
    EXPECT_EQ(serializeResponses({ok}), dump(ok));
    EXPECT_EQ(serializeResponses({ok, error}), dump(JsonArray{ok, error}));
}

// ---------------------------------------------------------------------------
// the server with the dispatcher
// ---------------------------------------------------------------------------

TEST(Server, AnswersHelloAndDescribe)
{
    Editor editor;
    editor.session->apiInfo.version = "1.2.3";
    RpcServer server;
    server.setHandler([&editor](const Request& request) { return (*editor.api)(request); });
    server.setInfo(object({{"name", "cxx661-editor"}, {"version", "1.2.3"}}));
    std::string error;
    ASSERT_TRUE(server.start("127.0.0.1", {freePort()}, error)) << error;
    EXPECT_EQ(server.url(), "http://127.0.0.1:" + std::to_string(server.port()));
    editor.session->apiInfo.url = server.url();

    const HttpAnswer page = http("GET", server.port(), "");
    EXPECT_EQ(page.status, 200);
    EXPECT_NE(page.body.find("cxx661-editor"), std::string::npos);
    EXPECT_NE(page.body.find("curl"), std::string::npos);
    EXPECT_EQ(http("OPTIONS", server.port(), "").status, 204);
    EXPECT_EQ(http("DELETE", server.port(), "").status, 405);

    const Value hello = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":1,"method":"hello"})"), error);
    ASSERT_TRUE(error.empty()) << error;
    EXPECT_EQ(at(hello, "id"), 1);
    EXPECT_EQ(at(at(hello, "result"), "ok"), true);
    EXPECT_EQ(at(at(at(hello, "result"), "data"), "version"), "1.2.3");
    EXPECT_EQ(at(at(at(hello, "result"), "data"), "url"), server.url());

    const Value described = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":2,"method":"describe","params":{"name":"A661_PUSH_BUTON"}})"), error);
    EXPECT_EQ(at(at(described, "result"), "ok"), false);
    EXPECT_EQ(at(at(described, "result"), "suggest").at(0), std::string("A661_PUSH_BUTTON"));

    // notifications get no body
    EXPECT_EQ(post(server.port(), R"({"jsonrpc":"2.0","method":"hello"})"), "");

    // malformed bodies
    EXPECT_EQ(http("POST", server.port(), "{oops").status, 400);
    EXPECT_EQ(at(at(parseJson(http("POST", server.port(), "{oops").body, error), "error"), "code"), code::parseError);

    server.stop();
    EXPECT_FALSE(server.running());
}

TEST(Server, CommandsRunOnTheQueueThread)
{
    Editor editor;
    RpcServer server;
    server.setHandler([&editor](const Request& request) { return (*editor.api)(request); });
    std::string error;
    ASSERT_TRUE(server.start("127.0.0.1", {freePort()}, error)) << error;
    // with the inline queue the command runs on the server thread; the
    // dispatcher is what stands between: it always goes through the queue
    const Value created = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":1,"method":"df.new","params":{}})"), error);
    EXPECT_EQ(at(at(created, "result"), "ok"), true);
    EXPECT_EQ(editor.session->documents().size(), 1u);

    // an unknown method: a result with suggestions, not a protocol error
    const Value unknown = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":2,"method":"widgets.ad"})"), error);
    EXPECT_EQ(at(unknown, "id"), 2);
    EXPECT_TRUE(at(unknown, "error").is_null());
    EXPECT_EQ(at(at(unknown, "result"), "code"), "UNKNOWN_COMMAND");
    EXPECT_EQ(at(at(unknown, "result"), "suggest").at(0), std::string("widget.add"));

    // a batch of two calls
    const Value batch = parseJson(post(server.port(), R"([{"jsonrpc":"2.0","id":3,"method":"layers.list"},{"jsonrpc":"2.0","id":4,"method":"hello"}])"), error);
    ASSERT_TRUE(batch.is_array());
    EXPECT_EQ(batch.size(), 2u);
    EXPECT_EQ(at(batch.at(0), "id"), 3);
    server.stop();
}

TEST(Server, EvalScriptRollsBackUnlessKeepChanges)
{
    Editor editor;
    RpcServer server;
    server.setHandler([&editor](const Request& request) { return (*editor.api)(request); });
    std::string error;
    ASSERT_TRUE(server.start("127.0.0.1", {freePort()}, error)) << error;
    // the sample of the repository is opened read-only here (nothing is saved)
    editor.session->setBaseDirectory(std::filesystem::path(CXX661_APP_DIR));
    editor.session->allowDirectory(std::filesystem::path(CXX661_APP_DIR) / "sampleFiles");
    const Value opened = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":1,"method":"df.open","params":{"path":"sampleFiles/ARINC_WidgetSet1.xml"}})"), error);
    ASSERT_TRUE(error.empty()) << error;
    ASSERT_EQ(at(at(opened, "result"), "ok"), true) << dump(opened);
    const std::int64_t layer = at(at(at(opened, "result"), "data"), "shown_layer").get<std::int64_t>();
    const std::string source = "widget.add{layer=" + std::to_string(layer) + ", type=\"A661_PUSH_BUTTON\"}\n"
                               "widget.add{layer=" + std::to_string(layer) + ", type=\"A661_NOPE\"}";
    const auto eval = [&](bool keepChanges) {
        Value params = object({{"source", source}});
        if (keepChanges) params["keep_changes"] = true;
        const Value request = object({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "eval_script"}, {"params", params}});
        return parseJson(post(server.port(), dump(request)), error);
    };
    // the default: the widget goes back, no entry, the history stays whole
    Value answer = eval(false);
    ASSERT_TRUE(error.empty()) << error;
    const Value& rolled = at(answer, "result");
    EXPECT_EQ(at(rolled, "ok"), false);
    EXPECT_EQ(at(rolled, "rolled_back"), true) << dump(rolled);
    EXPECT_EQ(at(rolled, "undone").size(), 1u);
    EXPECT_TRUE(at(rolled, "history_entry").is_null());
    EXPECT_EQ(at(rolled, "code"), "NOT_FOUND");
    EXPECT_NE(at(rolled, "hint").get<std::string>().find("откатил"), std::string::npos);
    EXPECT_GT(at(rolled, "instructions").get<std::int64_t>(), 0);
    EXPECT_EQ(editor.session->documents().front()->history.size(), 0u);
    // keep_changes = true: the changes stay, the entry is named
    answer = eval(true);
    ASSERT_TRUE(error.empty()) << error;
    const Value& kept = at(answer, "result");
    EXPECT_EQ(at(kept, "ok"), false);
    EXPECT_EQ(at(kept, "rolled_back"), false) << dump(kept);
    EXPECT_TRUE(at(kept, "history_entry").is_number_integer());
    EXPECT_EQ(at(kept, "kept").size(), 1u);
    EXPECT_NE(at(kept, "hint").get<std::string>().find("undo() вернёт всё"), std::string::npos);
    EXPECT_EQ(editor.session->documents().front()->history.size(), 1u);
    // a Lua error answers the same fields (a nil field suggests the right command)
    const Value nilField = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":3,"method":"eval_script","params":{"source":"widgets.get{widget=51}"}})"), error);
    const Value& nil = at(nilField, "result");
    EXPECT_EQ(at(nil, "code"), "RUNTIME");
    EXPECT_EQ(at(nil, "suggest").at(0), "widget.get");
    EXPECT_NE(at(nil, "hint").get<std::string>().find("widget.get"), std::string::npos);
    // an argument that did not apply: warnings
    const Value line = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":4,"method":"widget.add","params":{"layer":)" + std::to_string(layer) +
                                                          R"(,"type":"A661_GP_LINE","x":100}})"), error);
    EXPECT_EQ(at(at(line, "result"), "ok"), true) << dump(line);
    ASSERT_EQ(at(at(line, "result"), "warnings").size(), 1u);
    EXPECT_EQ(at(at(at(line, "result"), "warnings").at(0), "param"), "x");
    EXPECT_EQ(at(at(at(line, "result"), "warnings").at(0), "correct"), "PosXStart");
    server.stop();
}

/// A main thread that never answers (a modal dialog): the dispatcher answers code TIMEOUT, not a protocol error.
TEST(Dispatcher, ABusyMainThreadAnswersTimeout)
{
    CdsDefinition definition;
    definition.catalog = &WidgetCatalog::forSupplement(6);
    definition.supplement = 6;
    EditorSession session(definition);
    CommandRegistry registry;
    registerBuiltinCommands(registry);
    // a queue that keeps its tasks until release()
    struct Blocking final : MainThreadQueue {
        std::mutex mutex;
        std::vector<std::function<void()>> tasks;
        std::size_t letThrough{0};
        void post(std::function<void()> task) override
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (letThrough > 0) {
                --letThrough;
                task();
                return;
            }
            tasks.push_back(std::move(task));
        }
        void release()
        {
            std::vector<std::function<void()>> run;
            std::lock_guard<std::mutex> lock(mutex);
            run.swap(tasks);
            for (auto& t : run) t();
        }
    } blocked;
    arinc661::script::Limits limits;
    limits.callTimeoutMs = 30;
    ScriptRuntime script(registry, session, blocked, limits);
    ApiDispatcher api(registry, session, blocked, &script);
    api.setCallTimeout(std::chrono::milliseconds(30));
    Request request;
    request.id = 1;
    request.method = "widget.add";
    request.params = object({{"type", "A661_PANEL"}});
    // the task stays queued; the answer has the fields of any error
    const Value answer = api(request);
    EXPECT_EQ(at(answer, "ok"), false);
    EXPECT_EQ(at(answer, "code"), "TIMEOUT");
    EXPECT_NE(at(answer, "message").get<std::string>().find("widget.add"), std::string::npos);
    EXPECT_NE(at(answer, "hint").get<std::string>().find("widget.add{"), std::string::npos) << dump(answer);
    EXPECT_FALSE(at(answer, "next").is_null());
    // the command runs when the thread is free: the copies it holds are its own
    blocked.release();
    EXPECT_TRUE(session.documents().empty()); // nothing was open: the command answered NO_DOCUMENT on the main thread
    // a script whose begin cannot be delivered is not started
    blocked.letThrough = 0;
    Request eval;
    eval.id = 2;
    eval.method = "eval_script";
    eval.params = object({{"source", "return 1"}});
    const Value scripted = api(eval);
    EXPECT_EQ(at(scripted, "code"), "TIMEOUT");
    EXPECT_EQ(at(scripted, "rolled_back"), false);
    blocked.release();
    EXPECT_FALSE(session.inScript());
}

TEST(Server, EvalScriptAndScreenshot)
{
    Editor editor;
    RpcServer server;
    server.setHandler([&editor](const Request& request) { return (*editor.api)(request); });
    std::string error;
    ASSERT_TRUE(server.start("127.0.0.1", {freePort()}, error)) << error;

    const Value scripted = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":1,"method":"eval_script","params":{"source":"df.new()\nlocal r = widget.add{layer=1, type=\"A661_PUSH_BUTTON\"}\nprint(r.data.name)\nreturn r.data.id"}})"), error);
    ASSERT_TRUE(error.empty()) << error;
    const Value& result = at(scripted, "result");
    EXPECT_EQ(at(result, "ok"), true) << dumpPretty(scripted);
    EXPECT_EQ(at(result, "returns").at(0), 2);
    bool printed = false;
    for (const Value& entry : at(result, "log")) {
        if (at(entry, "kind") == "print" && at(entry, "text") == "pushButton") printed = true;
    }
    EXPECT_TRUE(printed) << dump(result);
    EXPECT_EQ(at(result, "history_entry"), 0);
    EXPECT_EQ(editor.session->layer(1)->widgets.size(), 2u);

    // a script that fails on a command: ok = false with the hints of the command
    const Value failed = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":2,"method":"eval_script","params":{"source":"widget.add{layer=1, type=\"A661_NOPE\"}"}})"), error);
    EXPECT_EQ(at(at(failed, "result"), "ok"), false);
    EXPECT_EQ(at(at(failed, "result"), "code"), "NOT_FOUND");
    EXPECT_EQ(at(at(failed, "result"), "line"), 1);
    EXPECT_NE(at(at(failed, "result"), "hint").get<std::string>().find("widgets.list"), std::string::npos);

    // no source: how to call it
    const Value empty = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":3,"method":"eval_script"})"), error);
    EXPECT_EQ(at(at(empty, "result"), "code"), "BAD_PARAM");
    EXPECT_NE(at(at(empty, "result"), "hint").get<std::string>().find("source"), std::string::npos);

    // the screenshot needs a window: the answer says so
    const Value shot = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":4,"method":"screenshot","params":{"layer":1}})"), error);
    EXPECT_EQ(at(at(shot, "result"), "code"), "UNAVAILABLE");

    // a positional parameter in the array form
    const Value described = parseJson(post(server.port(), R"({"jsonrpc":"2.0","id":5,"method":"describe","params":["widget.add"]})"), error);
    EXPECT_EQ(at(at(at(described, "result"), "data"), "kind"), "command");
    server.stop();
}

TEST(Server, TokenAndBusyPort)
{
    Editor editor;
    RpcServer server;
    server.setHandler([&editor](const Request& request) { return (*editor.api)(request); });
    server.setAuthToken("secret");
    std::string error;
    const std::uint16_t port = freePort();
    ASSERT_TRUE(server.start("127.0.0.1", {port}, error)) << error;
    EXPECT_EQ(http("POST", port, R"({"jsonrpc":"2.0","id":1,"method":"hello"})").status, 401);
    EXPECT_EQ(http("POST", port, R"({"jsonrpc":"2.0","id":1,"method":"hello"})", "wrong").status, 401);
    EXPECT_EQ(http("POST", port, R"({"jsonrpc":"2.0","id":1,"method":"hello"})", "secret").status, 200);

    // a second server on the same port takes the next one
    RpcServer second;
    second.setHandler([&editor](const Request& request) { return (*editor.api)(request); });
    ASSERT_TRUE(second.start("127.0.0.1", {port, port + 1}, error)) << error;
    EXPECT_EQ(second.port(), port + 1);

    RpcServer none;
    EXPECT_FALSE(none.start("127.0.0.1", {port, port + 1}, error));
    EXPECT_NE(error.find(std::to_string(port)), std::string::npos);
    EXPECT_FALSE(none.start("999.1.1.1", {port}, error));
    second.stop();
    server.stop();
}

TEST(Server, Restarts)
{
    Editor editor;
    RpcServer server;
    server.setHandler([&editor](const Request& request) { return (*editor.api)(request); });
    std::string error;
    for (int i = 0; i < 3; ++i) {
        ASSERT_TRUE(server.start("127.0.0.1", {freePort()}, error)) << error;
        EXPECT_EQ(http("POST", server.port(), R"({"jsonrpc":"2.0","id":1,"method":"hello"})").status, 200);
        server.stop();
    }
}

TEST(Dispatcher, ListsMethods)
{
    Editor editor;
    EXPECT_EQ(editor.api->methods().front(), "eval_script");
    EXPECT_GE(editor.api->methods().size(), 20u);
}
