// Unit tests of the Lua runtime: the sandbox (what is missing, the limits),
// the commands as Lua functions, the log, the history entry of a script.
#include <gtest/gtest.h>

#include <chrono>
#include <thread>

#include "arinc661/editor/editor.h"
#include "arinc661/script/runtime.h"

using namespace arinc661;
using namespace arinc661::editor;
using arinc661::script::Limits;
using arinc661::script::ScriptResult;
using arinc661::script::ScriptRuntime;

namespace {

class ScriptTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        definition.catalog = &WidgetCatalog::forSupplement(6);
        definition.supplement = 6;
        session = std::make_unique<EditorSession>(definition);
        registerBuiltinCommands(registry);
        runtime = std::make_unique<ScriptRuntime>(registry, *session, queue, Limits{});
    }

    ScriptResult run(const std::string& source)
    {
        return runtime->run(source, "script");
    }

    CdsDefinition definition;
    std::unique_ptr<EditorSession> session;
    CommandRegistry registry;
    InlineQueue queue;
    std::unique_ptr<ScriptRuntime> runtime;
};

const Value& logEntry(const ScriptResult& result, std::size_t index)
{
    return result.log.at(index);
}

} // namespace

TEST_F(ScriptTest, SandboxRemovesWhatScriptsMustNotHave)
{
    const ScriptResult r = run("return type(os), type(io), type(require), type(load), type(loadstring), type(dofile), "
                               "type(debug), type(package), type(string.dump), type(print), type(string), type(table), type(math)");
    ASSERT_TRUE(r.ok) << r.error;
    ASSERT_EQ(r.returns.size(), 13u);
    for (std::size_t i = 0; i < 9; ++i) EXPECT_EQ(r.returns.at(i), "nil") << i;
    EXPECT_EQ(r.returns.at(9), "function");
    EXPECT_EQ(r.returns.at(10), "table");
}

TEST_F(ScriptTest, InstructionLimit)
{
    Limits limits;
    limits.instructionLimit = 200000;
    runtime->setLimits(limits);
    const ScriptResult r = run("local s = 0\nfor i = 1, 100000000 do s = s + i end\nreturn s");
    EXPECT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "LIMIT");
    EXPECT_NE(r.error.find("лимит инструкций"), std::string::npos) << r.error;
    EXPECT_GE(r.instructions, 200000);
}

TEST_F(ScriptTest, TimeLimit)
{
    Limits limits;
    limits.instructionLimit = 100'000'000'000;
    limits.timeLimitMs = 60;
    runtime->setLimits(limits);
    const ScriptResult r = run("while true do end");
    EXPECT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "TIME");
    EXPECT_LT(r.elapsedMs, 2000.0);
}

TEST_F(ScriptTest, MemoryLimit)
{
    Limits limits;
    limits.memoryLimitBytes = 4u << 20;
    runtime->setLimits(limits);
    const ScriptResult r = run("local t = {}\nfor i = 1, 2000 do t[#t + 1] = string.rep('x', 100000) end\nreturn #t");
    EXPECT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "LIMIT");
}

TEST_F(ScriptTest, PrintReturnsAndGlobals)
{
    const ScriptResult r = run("print(\"a\", 1, true)\nprint(\"second\")\nx = 42\nt = {a = \"b\", n = {1, 2}}\nlocal y = 1\n"
                               "function helper() end\nreturn 1, \"two\", {3, 4}, {x = 5}, nil, true");
    ASSERT_TRUE(r.ok) << r.error;
    ASSERT_EQ(r.log.size(), 2u);
    EXPECT_EQ(at(logEntry(r, 0), "kind"), "print");
    EXPECT_EQ(at(logEntry(r, 0), "text"), "a\t1\ttrue");
    EXPECT_EQ(at(logEntry(r, 0), "line"), 1);
    EXPECT_EQ(at(logEntry(r, 1), "text"), "second");
    EXPECT_EQ(at(logEntry(r, 1), "line"), 2);
    ASSERT_EQ(r.returns.size(), 6u);
    EXPECT_EQ(r.returns.at(0), 1);
    EXPECT_EQ(r.returns.at(1), "two");
    EXPECT_EQ(r.returns.at(2), JsonArray({3, 4}));
    EXPECT_EQ(at(r.returns.at(3), "x"), 5);
    EXPECT_TRUE(r.returns.at(4).is_null());
    EXPECT_EQ(r.returns.at(5), true);
    EXPECT_EQ(at(r.globals, "x"), 42);
    EXPECT_EQ(at(at(r.globals, "t"), "a"), "b");
    EXPECT_EQ(at(at(r.globals, "t"), "n").size(), 2u);
    EXPECT_TRUE(at(r.globals, "y").is_null());     // local
    EXPECT_TRUE(at(r.globals, "helper").is_null()); // a function of the script
    EXPECT_EQ(r.historyEntry, -1);
    // the JSON form
    const Value json = r.toJson();
    EXPECT_EQ(at(json, "ok"), true);
    EXPECT_EQ(at(json, "log").size(), 2u);
    EXPECT_NE(at(json, "message").get<std::string>().find("не изменён"), std::string::npos);
}

TEST_F(ScriptTest, CommandsChangeTheDocumentAsOneHistoryEntry)
{
    ASSERT_TRUE(registry.execute(*session, "df.new", Value::object()).ok);
    Document& doc = *session->current();
    const std::size_t before = doc.history.size();
    const ScriptResult r = run("local r = widget.add{layer=1, type=\"A661_PUSH_BUTTON\"}\n"
                               "param.set{layer=1, widget=r.data.id, name=\"LabelString\", value=\"Hi\"}\n"
                               "print(r.data.name, r.data.id)\n"
                               "return r.data.id, r.message");
    ASSERT_TRUE(r.ok) << r.error;
    ASSERT_EQ(r.returns.size(), 2u);
    const WidgetId id = static_cast<WidgetId>(r.returns.at(0).get<std::int64_t>());
    EXPECT_EQ(session->widget(1, id)->find("LabelString")->raw, "Hi");
    EXPECT_NE(r.returns.at(1).get<std::string>().find("добавлен виджет"), std::string::npos);
    EXPECT_EQ(doc.history.size(), before + 1);
    ASSERT_EQ(r.historyEntry, static_cast<std::ptrdiff_t>(before));
    EXPECT_EQ(doc.history.entries().back().kind, EntryKind::Script);
    EXPECT_NE(doc.history.entries().back().description.find("widget.add"), std::string::npos);
    // the log: the info line of the command and the print
    bool printed = false;
    for (const Value& entry : r.log) {
        if (at(entry, "kind") == "print" && at(entry, "text").get<std::string>().find("pushButton") != std::string::npos) printed = true;
    }
    EXPECT_TRUE(printed);

    // one undo takes both changes back
    ASSERT_TRUE(registry.execute(*session, "undo", Value::object()).ok);
    EXPECT_EQ(session->widget(1, id), nullptr);
    ASSERT_TRUE(registry.execute(*session, "redo", Value::object()).ok);
    EXPECT_EQ(session->widget(1, id)->find("LabelString")->raw, "Hi");
}

TEST_F(ScriptTest, AFailedCommandStopsTheScriptWithHints)
{
    ASSERT_TRUE(registry.execute(*session, "df.new", Value::object()).ok);
    const ScriptResult r = run("local ok = df.current()\nwidget.add{layer=1, type=\"A661_POP_BUTON\"}\nprint(\"never\")");
    EXPECT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "NOT_FOUND");
    EXPECT_EQ(r.errorLine, 2);
    ASSERT_FALSE(r.errorSuggests.empty());
    EXPECT_EQ(r.errorSuggests.front(), "A661_PUSH_BUTTON");
    EXPECT_NE(r.errorHint.find("widgets.list"), std::string::npos);
    EXPECT_NE(r.error.find("[string \"script\"]:2:"), std::string::npos) << r.error;
    bool logged = false;
    bool never = true;
    for (const Value& entry : r.log) {
        if (at(entry, "kind") == "error" && at(entry, "text").get<std::string>().find("A661_PUSH_BUTTON") != std::string::npos) logged = true;
        if (at(entry, "text").get<std::string>().find("never") != std::string::npos) never = false;
    }
    EXPECT_TRUE(logged);
    EXPECT_TRUE(never);
    EXPECT_EQ(r.historyEntry, -1); // nothing changed
}

TEST_F(ScriptTest, PcallSeesTheErrorText)
{
    ASSERT_TRUE(registry.execute(*session, "df.new", Value::object()).ok);
    const ScriptResult r = run("local ok, err = pcall(widget.add, {layer=1, type=\"X\"})\nreturn ok, type(err), err:find(\"возможно\") ~= nil");
    ASSERT_TRUE(r.ok) << r.error;
    ASSERT_EQ(r.returns.size(), 3u);
    EXPECT_EQ(r.returns.at(0), false);
    EXPECT_EQ(r.returns.at(1), "string");
    EXPECT_EQ(r.returns.at(2), true);
}

TEST_F(ScriptTest, SyntaxError)
{
    const ScriptResult r = run("widget.add{");
    EXPECT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "SYNTAX");
    EXPECT_EQ(r.errorLine, 1);
    EXPECT_NE(r.errorHint.find("Lua 5.4"), std::string::npos);
}

TEST_F(ScriptTest, RuntimeError)
{
    const ScriptResult r = run("local a = 1\nerror(\"boom\")");
    EXPECT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "RUNTIME");
    EXPECT_EQ(r.errorLine, 2);
    EXPECT_NE(r.error.find("boom"), std::string::npos);
}

TEST_F(ScriptTest, WithoutADocumentCommandsExplainHowToGetOne)
{
    const ScriptResult r = run("layers.list()");
    EXPECT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "NO_DOCUMENT");
    EXPECT_NE(r.errorHint.find("df.new"), std::string::npos);
}

TEST_F(ScriptTest, EveryCommandIsALuaFunction)
{
    std::string source = "return ";
    bool first = true;
    for (const CommandSpec* spec : registry.all()) {
        if (!first) source += ", ";
        first = false;
        // `goto` is a Lua keyword: the global and the history field are reached through indexing
        if (spec->name == "goto") source += "type(_G[\"goto\"])";
        else if (spec->name == "history.goto") source += "type(history[\"goto\"])";
        else source += "type(" + spec->name + ")";
    }
    source += ", type(hello), type(help), type(describe), type(eval_script)";
    const ScriptResult r = run(source);
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.returns.size(), registry.all().size() + 4u);
    for (std::size_t i = 0; i < registry.all().size(); ++i) EXPECT_EQ(r.returns.at(i), "function") << i;
    EXPECT_EQ(r.returns.at(registry.all().size() + 3), "nil"); // eval_script is a server method, not a Lua function
}

TEST_F(ScriptTest, SecondScriptWhileOneRunsIsBusy)
{
    Limits limits;
    limits.instructionLimit = 100'000'000'000;
    limits.timeLimitMs = 300;
    runtime->setLimits(limits);
    ScriptResult first;
    std::thread worker([&] { first = runtime->run("while true do end", "long"); });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    EXPECT_TRUE(runtime->busy());
    const ScriptResult second = runtime->run("return 1", "second");
    EXPECT_FALSE(second.ok);
    EXPECT_EQ(second.errorCode, "BUSY");
    worker.join();
    EXPECT_FALSE(first.ok);
    EXPECT_EQ(first.errorCode, "TIME");
    EXPECT_FALSE(runtime->busy());
    const ScriptResult again = runtime->run("return 1");
    EXPECT_TRUE(again.ok) << again.error;
}

TEST_F(ScriptTest, RunAsyncHandsTheResultToTheQueue)
{
    ScriptResult got;
    bool called = false;
    runtime->runAsync("return 7", "async", [&](const ScriptResult& result) {
        got = result;
        called = true;
    });
    // the inline queue runs the callback on the worker; give it a moment
    for (int i = 0; i < 100 && !called; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    ASSERT_TRUE(called);
    EXPECT_TRUE(got.ok);
    EXPECT_EQ(got.returns.at(0), 7);
}
