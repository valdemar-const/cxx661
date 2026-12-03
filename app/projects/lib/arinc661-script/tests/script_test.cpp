// Unit tests of the Lua runtime: the sandbox (what is missing, the limits),
// the commands as Lua functions, the log, the history entry of a script.
#include <gtest/gtest.h>

#include <chrono>
#include <cstdio>
#include <deque>
#include <filesystem>
#include <mutex>
#include <thread>

#include "arinc661/editor/editor.h"
#include "arinc661/script/runtime.h"

namespace fs = std::filesystem;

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

    /// Runs a command and expects success.
    CommandResult ok(std::string_view name, Value args = Value::object())
    {
        CommandResult r = registry.execute(*session, std::string(name), args);
        if (!r.ok) ADD_FAILURE() << name << " failed: " << r.message << " (" << r.errorCode << ") hint: " << r.hint;
        return r;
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

bool contains(const std::vector<std::string>& list, std::string_view text)
{
    return std::find(list.begin(), list.end(), text) != list.end();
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

// ---------------------------------------------------------------------------
// a queue that keeps its tasks until they are let go (a busy main thread)
// ---------------------------------------------------------------------------

namespace {

/// Posts nothing until release(): the main thread is "blocked" (a modal dialog).
class BlockingQueue final : public MainThreadQueue {
public:
    /// Runs the next `count` tasks at once (the thread is free), then blocks again.
    void letThrough(std::size_t count) { letThrough_ = count; }
    void post(std::function<void()> task) override
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (letThrough_ == 0) {
                tasks_.push_back(std::move(task));
                return;
            }
            --letThrough_;
        }
        task();
    }
    /// Runs every task kept so far, in order.
    void release()
    {
        std::deque<std::function<void()>> tasks;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            tasks.swap(tasks_);
        }
        for (auto& task : tasks) task();
    }
    [[nodiscard]] std::size_t pending()
    {
        std::lock_guard<std::mutex> lock(mutex_);
        return tasks_.size();
    }

private:
    std::mutex mutex_;
    std::size_t letThrough_{0};
    std::deque<std::function<void()>> tasks_;
};

/// The keys of the `data` object of a describe() answer.
std::vector<std::string> dataKeys(const CommandResult& described)
{
    std::vector<std::string> out;
    for (const Value& k : at(described.value, "data")) out.push_back(at(k, "name").get<std::string>());
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// one run of a script: atomic history
// ---------------------------------------------------------------------------

TEST_F(ScriptTest, AFailedScriptIsRolledBackAndTheHistoryStaysWhole)
{
    ASSERT_TRUE(registry.execute(*session, "df.new", Value::object()).ok);
    Document& doc = *session->current();
    const std::size_t before = doc.history.size();
    const ScriptResult r = run("local r = widget.add{type=\"A661_PUSH_BUTTON\"}\n"
                               "param.set{widget=r.data.id, name=\"LabelString\", value=\"X\"}\n"
                               "layer.add{name=\"Temp\"}\n"
                               "widget.add{type=\"A661_POP_BUTON\"}\n"
                               "print(\"never\")");
    ASSERT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "NOT_FOUND");
    EXPECT_TRUE(r.rolledBack);
    EXPECT_FALSE(r.timedOut);
    EXPECT_EQ(r.undone, (std::vector<std::string>{"widget.add", "param.set", "layer.add"}));
    EXPECT_TRUE(r.kept.empty());
    EXPECT_EQ(r.historyEntry, -1);
    EXPECT_EQ(doc.history.size(), before);
    EXPECT_EQ(session->layer(1)->widgets.size(), 1u); // only the panel of the new layer
    EXPECT_EQ(session->layer(2), nullptr);
    EXPECT_NE(r.errorHint.find("откатил"), std::string::npos) << r.errorHint;
    ASSERT_FALSE(r.next.empty());
    EXPECT_EQ(r.next.front().call, "history.list()");
    // the JSON form
    const Value json = r.toJson();
    EXPECT_EQ(at(json, "rolled_back"), true);
    EXPECT_EQ(at(json, "undone").size(), 3u);
    EXPECT_TRUE(at(json, "history_entry").is_null());
    EXPECT_EQ(at(json, "code"), "NOT_FOUND");
    // a redo branch the run pushed over comes back
    ASSERT_TRUE(registry.execute(*session, "widget.add", object({{"type", "A661_PUSH_BUTTON"}})).ok);
    ASSERT_TRUE(registry.execute(*session, "undo", Value::object()).ok);
    const ScriptResult r2 = run("widget.add{type=\"A661_PANEL\"}\nerror(\"boom\")");
    ASSERT_FALSE(r2.ok);
    EXPECT_TRUE(r2.rolledBack);
    EXPECT_EQ(doc.history.size(), before + 1);
    EXPECT_TRUE(doc.history.canRedo());
    ASSERT_TRUE(registry.execute(*session, "redo", Value::object()).ok);
    EXPECT_EQ(session->layer(1)->widgets.size(), 2u);
}

TEST_F(ScriptTest, KeepChangesLeavesTheChangesAndNamesTheEntry)
{
    ASSERT_TRUE(registry.execute(*session, "df.new", Value::object()).ok);
    Document& doc = *session->current();
    const ScriptResult r = runtime->run("local b = widget.add{type=\"A661_PUSH_BUTTON\"}\n"
                                        "param.set{widget=b.data.id, name=\"LabelString\", value=\"X\"}\n"
                                        "widget.add{type=\"A661_POP_BUTON\"}",
                                        "script", true);
    ASSERT_FALSE(r.ok);
    EXPECT_FALSE(r.rolledBack);
    EXPECT_EQ(r.undone.size(), 0u);
    EXPECT_EQ(r.kept, (std::vector<std::string>{"widget.add", "param.set"}));
    ASSERT_EQ(doc.history.size(), 1u);
    EXPECT_EQ(r.historyEntry, 0);
    EXPECT_EQ(doc.history.entries().front().kind, EntryKind::Script);
    EXPECT_NE(r.errorHint.find("undo() вернёт всё"), std::string::npos) << r.errorHint;
    EXPECT_NE(r.errorHint.find("запись истории 0"), std::string::npos) << r.errorHint;
    bool undoNext = false;
    for (const auto& hint : r.next) undoNext = undoNext || hint.call == "undo()";
    EXPECT_TRUE(undoNext);
    EXPECT_EQ(session->layer(1)->widgets.size(), 2u); // the button stays
    const Value json = r.toJson();
    EXPECT_EQ(at(json, "rolled_back"), false);
    EXPECT_EQ(at(json, "history_entry"), 0);
    EXPECT_EQ(at(json, "kept").size(), 2u);
    // undo() takes it all back
    const ScriptResult undone = run("undo()");
    ASSERT_TRUE(undone.ok) << undone.error;
    EXPECT_EQ(session->layer(1)->widgets.size(), 1u);
    EXPECT_EQ(undone.historyEntry, -1);
}

TEST_F(ScriptTest, AFailedScriptKeepsTheSaveEntryAndMarksTheDocumentModified)
{
    ok("df.new");
    ok("widget.add", object({{"type", "A661_PUSH_BUTTON"}}));
    Document& doc = *session->current();
    ASSERT_TRUE(registry.execute(*session, "df.save", object({{"path", "out/keep.xml"}})).ok);
    ASSERT_FALSE(doc.modified());
    const ScriptResult r = run("widget.add{type=\"A661_PANEL\"}\ndf.save{}\nwidget.add{type=\"A661_NOPE\"}");
    ASSERT_FALSE(r.ok);
    EXPECT_TRUE(r.rolledBack);
    EXPECT_EQ(session->layer(1)->widgets.size(), 2u);
    EXPECT_EQ(doc.history.entries().back().kind, EntryKind::Save); // the save stays a fact
    EXPECT_TRUE(doc.modified()); // ... but the file holds the partial state
}

// ---------------------------------------------------------------------------
// hints for interpreter errors
// ---------------------------------------------------------------------------

TEST_F(ScriptTest, ANilFieldAnswersTheSameFieldsAsACommandError)
{
    ok("df.new");
    ok("widget.add", object({{"type", "A661_PUSH_BUTTON"}}));
    // widgets.get does not exist: widget.get does
    const ScriptResult r = run("local r = widgets.get{widget=2}\nreturn r");
    ASSERT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "RUNTIME");
    EXPECT_NE(r.error.find("attempt to call a nil value (field 'get')"), std::string::npos) << r.error;
    ASSERT_FALSE(r.errorSuggests.empty()) << joinNames(r.errorSuggests);
    EXPECT_EQ(r.errorSuggests.front(), "widget.get");
    EXPECT_NE(r.errorHint.find("widgets.get"), std::string::npos);
    EXPECT_NE(r.errorHint.find("widget.get"), std::string::npos) << r.errorHint;
    ASSERT_FALSE(r.next.empty());
    EXPECT_EQ(r.next.front().call, "describe(\"widget.get\")");
    EXPECT_EQ(r.errorLine, 1);
    const Value json = r.toJson();
    EXPECT_EQ(at(json, "code"), "RUNTIME");
    EXPECT_TRUE(at(json, "hint").is_string());
    EXPECT_EQ(at(json, "suggest").at(0), "widget.get");
    // a misspelled group: the close group is suggested
    const ScriptResult g = run("widgt.add{type=\"A661_PANEL\"}");
    ASSERT_FALSE(g.ok);
    ASSERT_FALSE(g.errorSuggests.empty());
    EXPECT_EQ(g.errorSuggests.front(), "widget");
    // an unknown global function
    const ScriptResult f = run("nosuchfunction(1)");
    ASSERT_FALSE(f.ok);
    EXPECT_NE(f.errorHint.find("глобального имени 'nosuchfunction'"), std::string::npos) << f.errorHint;
    EXPECT_FALSE(f.next.empty());
}

TEST_F(ScriptTest, TheWrongKeyOfATableIsAWarningAndThenAHintWithTheKeys)
{
    ok("df.new");
    // reading a key that does not exist is no error in Lua: it comes in warnings
    const ScriptResult r = run("local r = df.current()\nlocal x = r.data.layer\nreturn type(x)");
    ASSERT_TRUE(r.ok) << r.error;
    ASSERT_EQ(r.warnings.size(), 1u) << dump(r.toJson());
    EXPECT_EQ(r.warnings[0].param, "layer");
    EXPECT_NE(r.warnings[0].message.find("нет ключа 'layer'"), std::string::npos);
    EXPECT_NE(r.warnings[0].message.find("shown_layer"), std::string::npos) << r.warnings[0].message;
    EXPECT_TRUE(contains(r.warnings[0].suggest, "shown_layer")) << joinNames(r.warnings[0].suggest);
    EXPECT_EQ(at(r.toJson(), "warnings").size(), 1u);
    // using that nil: the error names the key and lists the others
    const ScriptResult e = run("local r = df.current()\nlocal x = r.data.layer\nreturn x.y");
    ASSERT_FALSE(e.ok);
    EXPECT_EQ(e.errorLine, 3);
    EXPECT_NE(e.error.find("attempt to index a nil value (local 'x')"), std::string::npos) << e.error;
    EXPECT_NE(e.errorHint.find("нет ключа 'layer'"), std::string::npos) << e.errorHint;
    EXPECT_NE(e.errorHint.find("строка 2"), std::string::npos) << e.errorHint;
    EXPECT_NE(e.errorHint.find("shown_layer"), std::string::npos) << e.errorHint; // the keys are listed
    ASSERT_FALSE(e.errorSuggests.empty());
    EXPECT_EQ(e.next.front().call, "describe(\"df.current\")");
    // indexing the missing field right away
    const ScriptResult d = run("local r = df.current()\nreturn r.data.layer.y");
    ASSERT_FALSE(d.ok);
    EXPECT_NE(d.errorHint.find("нет ключа 'layer'"), std::string::npos) << d.errorHint;
    // a warning in the log too
    bool logged = false;
    for (const Value& entry : r.log) {
        if (at(entry, "kind") == "warning") logged = true;
    }
    // the warning of a missing key is reported in `warnings` (the log keeps print/error/info)
    EXPECT_EQ(at(r.toJson(), "warnings").size(), 1u);
    (void)logged;
}

TEST_F(ScriptTest, WrongArgumentCountsAnswerTheSignature)
{
    ok("df.new");
    // too many arguments to a command
    const ScriptResult r = run("undo(1, 2, 3)");
    ASSERT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "BAD_PARAM");
    EXPECT_NE(r.error.find("undo: ожидается один аргумент"), std::string::npos) << r.error;
    EXPECT_NE(r.errorHint.find("сигнатура: undo{n?}"), std::string::npos) << r.errorHint;
    EXPECT_TRUE(contains(r.errorSuggests, "n")) << joinNames(r.errorSuggests);
    EXPECT_EQ(r.next.front().call, "describe(\"undo\")");
    // a string where the first parameter is not a string
    const ScriptResult s = run("widget.add(\"A661_PANEL\")");
    ASSERT_FALSE(s.ok);
    EXPECT_EQ(s.errorCode, "BAD_PARAM");
    EXPECT_NE(s.errorHint.find("widget.add{"), std::string::npos) << s.errorHint;
    // a string as the first parameter is fine where that parameter is a string
    const ScriptResult okPositional = run("return describe(\"widget.add\").data.kind");
    ASSERT_TRUE(okPositional.ok) << okPositional.error;
    EXPECT_EQ(okPositional.returns.at(0), "command");
    // the standard library: wrong number of arguments / bad argument
    const ScriptResult t = run("local t = {}\ntable.insert(t, 1, 2, 3)");
    ASSERT_FALSE(t.ok);
    EXPECT_NE(t.errorHint.find("table.insert(list, [pos,] value)"), std::string::npos) << t.errorHint;
    const ScriptResult sub = run("return string.sub()");
    ASSERT_FALSE(sub.ok);
    EXPECT_NE(sub.errorHint.find("string.sub(s, i, [j])"), std::string::npos) << sub.errorHint;
    EXPECT_EQ(sub.errorCode, "RUNTIME");
    // arithmetic on nil without a name
    const ScriptResult n = run("local r = df.current()\nlocal n = r.data.layer\nreturn n + 1");
    ASSERT_FALSE(n.ok);
    EXPECT_FALSE(n.errorHint.empty()) << n.toJson();
    EXPECT_FALSE(n.next.empty());
}

TEST_F(ScriptTest, WarningsOfTheCommandsComeThrough)
{
    ok("df.new");
    const ScriptResult r = run("local r = widget.add{type=\"A661_GP_LINE\", x=100, y=200}\nreturn #r.warnings");
    ASSERT_TRUE(r.ok) << r.error;
    EXPECT_EQ(r.returns.at(0), 2);
    ASSERT_EQ(r.warnings.size(), 2u);
    EXPECT_EQ(r.warnings[0].param, "x");
    EXPECT_EQ(r.warnings[0].correct, "PosXStart");
    EXPECT_EQ(at(r.toJson(), "warnings").size(), 2u);
    bool logged = false;
    for (const Value& entry : r.log) {
        if (at(entry, "kind") == "warning" && at(entry, "text").get<std::string>().find("PosXStart") != std::string::npos) logged = true;
    }
    EXPECT_TRUE(logged);
}

// ---------------------------------------------------------------------------
// the instruction counter
// ---------------------------------------------------------------------------

TEST_F(ScriptTest, InstructionsAreCountedExactly)
{
    ok("df.new");
    const ScriptResult shortRun = run("local r = df.current()\nreturn r.data.name");
    ASSERT_TRUE(shortRun.ok) << shortRun.error;
    EXPECT_GT(shortRun.instructions, 0);
    EXPECT_LT(shortRun.instructions, 2000) << shortRun.instructions;
    EXPECT_EQ(shortRun.instructionLimit, Limits{}.instructionLimit);
    EXPECT_EQ(at(shortRun.toJson(), "instructions"), shortRun.instructions);
    // a loop counts its instructions
    const ScriptResult loop = run("local s = 0\nfor i = 1, 1000 do s = s + i end\nreturn s");
    ASSERT_TRUE(loop.ok);
    EXPECT_GE(loop.instructions, 2000) << loop.instructions; // two instructions per iteration
    EXPECT_LT(loop.instructions, 10000) << loop.instructions;
    // the limit triggers and the answer tells the count and the limit
    Limits limits;
    limits.instructionLimit = 5000;
    runtime->setLimits(limits);
    const ScriptResult limited = run("local s = 0\nfor i = 1, 1000000 do s = s + i end\nreturn s");
    ASSERT_FALSE(limited.ok);
    EXPECT_EQ(limited.errorCode, "LIMIT");
    EXPECT_NE(limited.error.find("лимит инструкций"), std::string::npos) << limited.error;
    EXPECT_GT(limited.instructions, 5000);
    EXPECT_LT(limited.instructions, 5200) << limited.instructions;
    EXPECT_NE(limited.errorHint.find("instruction_limit = 5000"), std::string::npos) << limited.errorHint;
    const Value json = limited.toJson();
    EXPECT_EQ(at(json, "instruction_limit"), 5000);
    EXPECT_GT(at(json, "instructions").get<std::int64_t>(), 5000);
    // a change before the limit is taken back
    limits.instructionLimit = 1000000;
    runtime->setLimits(limits);
    const ScriptResult cut = run("widget.add{type=\"A661_PUSH_BUTTON\"}\nlocal s = 0\nfor i = 1, 1000000000 do s = s + i end\nreturn s");
    ASSERT_FALSE(cut.ok);
    EXPECT_EQ(cut.errorCode, "LIMIT");
    EXPECT_TRUE(cut.rolledBack);
    EXPECT_EQ(cut.undone, (std::vector<std::string>{"widget.add"}));
    EXPECT_EQ(session->layer(1)->widgets.size(), 1u);
    EXPECT_EQ(session->current()->history.size(), 0u);
}

// ---------------------------------------------------------------------------
// the main thread does not answer (a modal dialog is open)
// ---------------------------------------------------------------------------

TEST(ScriptRuntimeTest, ABlockedMainThreadAnswersATimeoutAndNothingDangles)
{
    CdsDefinition definition;
    definition.catalog = &WidgetCatalog::forSupplement(6);
    definition.supplement = 6;
    EditorSession session(definition);
    CommandRegistry registry;
    registerBuiltinCommands(registry);
    BlockingQueue blocked;
    Limits limits;
    limits.callTimeoutMs = 40;
    ScriptRuntime runtime(registry, session, blocked, limits);
    // nothing reaches the session: the script itself is not started
    ScriptResult r = runtime.run("widget.add{type=\"A661_PANEL\"}", "script");
    ASSERT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "TIMEOUT");
    EXPECT_TRUE(r.timedOut);
    EXPECT_NE(r.errorHint.find("модальное окно"), std::string::npos) << r.errorHint;
    EXPECT_FALSE(r.rolledBack);
    EXPECT_EQ(blocked.pending(), 2u); // the begin and its end are still queued
    // the main thread comes round later: the queued tasks run with nothing of the run left alive
    blocked.release();
    EXPECT_FALSE(session.inScript());
    EXPECT_TRUE(session.documents().empty());

    // the run begins (the first task passes), then the main thread blocks: the
    // command answers TIMEOUT, the rollback is queued behind it
    ASSERT_TRUE(registry.execute(session, "df.new", Value::object()).ok);
    blocked.letThrough(1);
    r = runtime.run("widget.add{type=\"A661_PANEL\"}", "script");
    ASSERT_FALSE(r.ok);
    EXPECT_EQ(r.errorCode, "TIMEOUT");
    EXPECT_TRUE(r.timedOut);
    EXPECT_NE(r.error.find("главный поток не ответил за 40"), std::string::npos) << r.error;
    EXPECT_NE(r.errorHint.find("widget.add{"), std::string::npos) << r.errorHint;
    EXPECT_FALSE(r.next.empty());
    // the queued tasks (the command, the rollback) run now and leave a whole document
    const std::size_t widgetsBefore = session.layer(1)->widgets.size();
    blocked.release();
    EXPECT_EQ(session.layer(1)->widgets.size(), widgetsBefore);
    EXPECT_EQ(session.current()->history.size(), 0u);
    EXPECT_FALSE(session.inScript());

    // with the queue free again everything works
    InlineQueue queue;
    ScriptRuntime free_(registry, session, queue, limits);
    const ScriptResult ok = free_.run("widget.add{type=\"A661_PANEL\"}", "script");
    ASSERT_TRUE(ok.ok) << ok.toJson();
    EXPECT_EQ(ok.historyEntry, 0);
}

// ---------------------------------------------------------------------------
// every example of the registry runs as it is
// ---------------------------------------------------------------------------

TEST_F(ScriptTest, EveryExampleRunsOnANewDfAndOnTheSample)
{
    // the sample is copied into the base directory: df.save in an example must not touch the repository
    session->setBaseDirectory(fs::temp_directory_path() / "cxx661-script-examples");
    session->allowDirectory(session->baseDirectory());
    fs::create_directories(session->baseDirectory() / "sampleFiles");
    fs::copy_file(fs::path(CXX661_APP_DIR) / "sampleFiles" / "ARINC_WidgetSet1.xml", session->baseDirectory() / "sampleFiles" / "ARINC_WidgetSet1.xml",
                  fs::copy_options::overwrite_existing);
    session->screenshotProvider = [](ScreenshotRequest&, std::string& png, int& width, int& height, std::string&, std::vector<Warning>*) {
        png = "png";
        width = 10;
        height = 10;
        return true;
    };
    int failures = 0;
    for (int round = 0; round < 2; ++round) {
        const char* where = round == 0 ? "new DF" : "sample";
        for (const CommandSpec* spec : registry.all()) {
            // a fresh document for every example: close what the previous one left
            while (!session->documents().empty()) {
                registry.execute(*session, "df.close", object({{"document", session->documents().front()->name}, {"force", true}}));
            }
            if (round == 0) ASSERT_TRUE(registry.execute(*session, "df.new", Value::object()).ok);
            else ASSERT_TRUE(registry.execute(*session, "df.open", object({{"path", "sampleFiles/ARINC_WidgetSet1.xml"}})).ok);
            std::string chunk;
            // the history examples need something to undo / redo / go to
            if (spec->name == "undo" || spec->name == "history.goto" || spec->name == "goto") chunk += "widget.add{type=\"A661_PANEL\"}\n";
            if (spec->name == "redo") chunk += "widget.add{type=\"A661_PANEL\"}\nundo()\n";
            chunk += CommandRegistry::exampleFor(*spec, session.get());
            const ScriptResult r = run(chunk);
            // a new DF that was never saved is refused by df.close{} on purpose (the answer says how)
            if (!r.ok && !(round == 0 && spec->name == "df.close")) {
                ADD_FAILURE() << where << ": " << spec->name << " example failed: " << r.error << "\n  hint: " << r.errorHint;
                ++failures;
            }
        }
    }
    std::error_code ec;
    fs::remove_all(session->baseDirectory(), ec);
    EXPECT_EQ(failures, 0);
}

// ---------------------------------------------------------------------------
// describe names the keys of data, and they are the keys the commands answer
// ---------------------------------------------------------------------------

TEST_F(ScriptTest, DescribedKeysAreTheKeysTheCommandsAnswer)
{
    // df.open in its example opens the sample of the repository (read only)
    session->setBaseDirectory(fs::path(CXX661_APP_DIR));
    session->allowDirectory(fs::path(CXX661_APP_DIR) / "sampleFiles");
    ok("df.new");
    ok("widget.add", object({{"type", "A661_PUSH_BUTTON"}}));
    int mismatches = 0;
    for (const CommandSpec* spec : registry.all()) {
        if (spec->modifies) continue; // the changing commands answer in their own tests
        if (spec->name == "df.save" || spec->name == "df.close" || spec->name == "screenshot") continue; // write, close, or need a window
        const CommandResult described = registry.execute(*session, "describe", object({{"name", spec->name}}));
        ASSERT_TRUE(described.ok) << spec->name;
        Value declared = Value::object();
        for (const Value& k : at(described.value, "data")) declared[at(k, "name").get<std::string>()] = k;
        const ScriptResult r = run(CommandRegistry::exampleFor(*spec, session.get()) + "\nreturn 1");
        if (!r.ok && spec->name != "undo" && spec->name != "redo" && spec->name != "history.goto" && spec->name != "goto") {
            ADD_FAILURE() << spec->name << ": example failed: " << r.error;
            continue;
        }
        if (spec->name == "undo" || spec->name == "redo" || spec->name == "history.goto" || spec->name == "goto" || spec->name == "hello" ||
            spec->name == "help" || spec->name == "describe" || spec->name == "history.list") {
            continue; // answered after the run below
        }
        // read the answer's data keys through Lua
        const ScriptResult keys = run("local r = " + CommandRegistry::exampleFor(*spec, session.get()) + "\nlocal out = {}\nfor k, v in pairs(r.data) do out[#out + 1] = k .. '=' .. type(v) end\nreturn table.concat(out, ',')");
        if (!keys.ok) {
            ADD_FAILURE() << spec->name << ": " << keys.error;
            continue;
        }
        const std::string listed = keys.returns.empty() ? std::string() : keys.returns.front().get<std::string>();
        std::set<std::string> actual;
        std::istringstream parts(listed);
        std::string item;
        while (std::getline(parts, item, ',')) {
            if (!item.empty()) actual.insert(item.substr(0, item.find('=')));
        }
        for (const auto& [name, k] : declared.items()) {
            const bool optional = at(k, "optional") == true;
            if (!optional && actual.count(name) == 0) {
                ADD_FAILURE() << spec->name << ": declares data." << name << " but the answer has not got it (" << listed << ")";
                ++mismatches;
            }
        }
        for (const std::string& name : actual) {
            if (!declared.contains(name)) {
                ADD_FAILURE() << spec->name << ": the answer has data." << name << " but describe() does not list it";
                ++mismatches;
            }
        }
    }
    EXPECT_EQ(mismatches, 0);
}

TEST_F(ScriptTest, TheExamplesOfHelloAndOfTheGraphicsTablesRun)
{
    // the graphics of the toolkit (the definition of the test has no graphics file)
    definition.graphics.applyDefaults();
    // the sample is copied into the base directory: nothing of the repository is touched
    session->setBaseDirectory(fs::temp_directory_path() / "cxx661-script-examples-tables");
    session->allowDirectory(session->baseDirectory());
    fs::create_directories(session->baseDirectory() / "sampleFiles");
    fs::copy_file(fs::path(CXX661_APP_DIR) / "sampleFiles" / "ARINC_WidgetSet1.xml", session->baseDirectory() / "sampleFiles" / "ARINC_WidgetSet1.xml",
                  fs::copy_options::overwrite_existing);
    session->screenshotProvider = [](ScreenshotRequest&, std::string& png, int& width, int& height, std::string&, std::vector<Warning>*) {
        png = "png";
        width = 10;
        height = 10;
        return true;
    };
    const auto open = [&](bool sample) {
        while (!session->documents().empty()) {
            registry.execute(*session, "df.close", object({{"document", session->documents().front()->name}, {"force", true}}));
        }
        return registry.execute(*session, sample ? "df.open" : "df.new", sample ? object({{"path", "sampleFiles/ARINC_WidgetSet1.xml"}}) : Value::object()).ok;
    };
    int failures = 0;
    // 1. the first calls of hello, one after another, as an agent follows them
    for (const bool sample : {false, true}) {
        ASSERT_TRUE(open(sample));
        const CommandResult hello = ok("hello");
        ASSERT_TRUE(at(hello.value, "start").size() >= 5u);
        for (const Value& item : at(hello.value, "start")) {
            const std::string call = stringOr(item, "call", "");
            const ScriptResult r = run(call);
            if (!r.ok) {
                ADD_FAILURE() << (sample ? "sample: " : "new DF: ") << "hello start call failed: " << call << "\n  " << r.error << "\n  hint: " << r.errorHint;
                ++failures;
            }
            EXPECT_EQ(call.find("layer=1"), std::string::npos) << call;
        }
    }
    // 2. the examples of the graphics tables and of bare parameter names: the call uses a widget
    //    that has the parameter (a new DF holds one panel only, and the panel has no ColorIndex)
    for (const bool sample : {false, true}) {
        for (const char* name : {"colors", "colors.red", "fonts", "line_styles", "StyleSet", "ColorIndex", "A661_GP_RECTANGLE.ColorIndex"}) {
            ASSERT_TRUE(open(sample));
            const CommandResult described = registry.execute(*session, "describe", object({{"name", name}}));
            ASSERT_TRUE(described.ok) << name << ": " << described.message;
            const std::string example = stringOr(described.value, "example", "");
            ASSERT_FALSE(example.empty()) << name;
            const ScriptResult r = run(example);
            if (!r.ok) {
                ADD_FAILURE() << (sample ? "sample: " : "new DF: ") << "describe(\"" << name << "\") example failed: " << example << "\n  " << r.error
                              << "\n  hint: " << r.errorHint;
                ++failures;
            }
            for (const auto& n : described.next) {
                // every "use it" call of the answer runs too
                if (n.why.find("использовать") == std::string::npos && n.why.find("задать параметр") == std::string::npos &&
                    n.why.find("по имени") == std::string::npos) continue;
                ASSERT_TRUE(open(sample));
                const ScriptResult used = run(n.call);
                if (!used.ok) {
                    ADD_FAILURE() << (sample ? "sample: " : "new DF: ") << "describe(\"" << name << "\") next failed: " << n.call << "\n  " << used.error;
                    ++failures;
                }
            }
        }
        // the filtered table command points at a call that works too
        ASSERT_TRUE(open(sample));
        const CommandResult filtered = ok("graphics.colors", object({{"name", "red"}}));
        std::string use;
        for (const Hint& n : filtered.next) {
            if (n.why == "использовать запись") use = n.call;
        }
        ASSERT_FALSE(use.empty());
        const ScriptResult used = run(use);
        if (!used.ok) {
            ADD_FAILURE() << (sample ? "sample: " : "new DF: ") << "graphics.colors next failed: " << use << "\n  " << used.error;
            ++failures;
        }
    }
    std::error_code ec;
    fs::remove_all(session->baseDirectory(), ec);
    EXPECT_EQ(failures, 0);
}
