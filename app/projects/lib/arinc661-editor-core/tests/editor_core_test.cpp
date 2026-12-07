// Unit tests of the command layer: the registry (descriptions, argument
// checks, hints), the history (undo, redo, n steps, goto, a script as one
// entry, the save entry), the file policy, the settings file and the
// "did you mean" suggestions.
#include <gtest/gtest.h>

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "arinc661/editor/editor.h"

namespace fs = std::filesystem;

using namespace arinc661;
using namespace arinc661::editor;

namespace {

/// A session over an empty definition with a registry of the builtin commands.
class EditorCoreTest : public ::testing::Test {
protected:
    void SetUp() override
    {
        definition.catalog = &WidgetCatalog::forSupplement(6);
        definition.supplement = 6;
        session = std::make_unique<EditorSession>(definition);
        // relative paths resolve inside the temporary directory; the sample
        // files of the toolkit may be read
        session->setBaseDirectory(fs::temp_directory_path() / "cxx661-editor-core-test");
        session->allowDirectory(session->baseDirectory());
        session->allowDirectory(fs::path(CXX661_APP_DIR) / "sampleFiles");
        fs::create_directories(session->baseDirectory());
        registerBuiltinCommands(registry);
        notices = 0;
        session->onChange = [this](const ChangeNotice&) { ++notices; };
    }

    void TearDown() override
    {
        session.reset();
        std::error_code ec;
        fs::remove_all(fs::temp_directory_path() / "cxx661-editor-core-test", ec);
    }

    /// Runs a command and expects success.
    CommandResult ok(std::string_view name, Value args = Value::object())
    {
        CommandResult r = registry.execute(*session, name, args);
        if (!r.ok) ADD_FAILURE() << name << " failed: " << r.message << " (" << r.errorCode << ") hint: " << r.hint;
        return r;
    }

    CommandResult fail(std::string_view name, Value args = Value::object(), std::string_view code = {})
    {
        CommandResult r = registry.execute(*session, name, args);
        EXPECT_FALSE(r.ok) << name << " unexpectedly succeeded: " << r.message;
        if (!code.empty()) {
            EXPECT_EQ(r.errorCode, code) << name << ": " << r.message;
        }
        return r;
    }

    /// A new DF with one push button; returns its identifier.
    WidgetId newDfWithButton()
    {
        ok("df.new");
        ok("widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}}));
        return session->layer(1)->findWidget(2) != nullptr ? 2 : 1;
    }

    CdsDefinition definition;
    std::unique_ptr<EditorSession> session;
    CommandRegistry registry;
    int notices = 0;
};

bool contains(const std::vector<std::string>& list, std::string_view text)
{
    return std::find(list.begin(), list.end(), text) != list.end();
}

/// Whether an array of objects has an element whose `field` equals `text`.
bool jsonContains(const Value& array, const char* field, std::string_view text)
{
    for (const Value& item : array) {
        if (item.is_object() && at(item, field).is_string() && at(item, field).get_ref<const std::string&>() == text) return true;
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------
// registry: descriptions and hints
// ---------------------------------------------------------------------------

TEST_F(EditorCoreTest, EveryCommandDescribesItself)
{
    EXPECT_GT(registry.all().size(), 20u);
    for (const CommandSpec* spec : registry.all()) {
        EXPECT_FALSE(spec->summary.empty()) << spec->name;
        EXPECT_FALSE(spec->example.empty()) << spec->name;
        // `goto` is a Lua keyword: its calls go through history["goto"]
        const std::string prefix = spec->name == "history.goto" || spec->name == "goto" ? "history[\"goto\"]" : spec->name;
        // an example either is the call, or creates the widget it needs first (local b = widget.add{...})
        EXPECT_TRUE(spec->example.starts_with(prefix) || spec->example.starts_with("local ")) << spec->name << ": " << spec->example;
        if (spec->name != "history.goto" && spec->name != "goto") {
            EXPECT_NE(spec->example.find(spec->name), std::string::npos) << spec->name << ": " << spec->example;
        }
        EXPECT_FALSE(spec->example.find("layer=1") != std::string::npos) << spec->name << ": " << spec->example; // the shown layer is taken
        EXPECT_FALSE(spec->result.empty()) << spec->name; // describe() lists the keys of data
        for (const ParamSpec& p : spec->params) EXPECT_FALSE(p.description.empty()) << spec->name << "." << p.name;
    }
}

TEST_F(EditorCoreTest, DescribeWithoutArgumentIsAnOverview)
{
    CommandResult r = ok("describe");
    EXPECT_EQ(at(r.value, "kind"), "overview");
    EXPECT_EQ(at(r.value, "sections").size(), registry.categories().size());
    r = ok("describe", object({{"name", "widget.add"}}));
    EXPECT_EQ(at(r.value, "kind"), "command");
    EXPECT_EQ(at(r.value, "signature"), "widget.add{layer?, type, parent?, before?, after?, x?, y?, name?, id?, params?, document?}");
    EXPECT_TRUE(at(r.value, "related").is_array());
}

TEST_F(EditorCoreTest, DescribeWidgetAndParameter)
{
    CommandResult r = ok("describe", "A661_PUSH_BUTTON");
    EXPECT_EQ(at(r.value, "kind"), "widget");
    EXPECT_EQ(at(r.value, "name"), "A661_PUSH_BUTTON");
    EXPECT_TRUE(at(r.value, "params").size() > 5);
    EXPECT_GE(at(r.value, "supplement").at("min").get<int>(), 1);

    r = ok("describe", "A661_PUSH_BUTTON.Visible");
    EXPECT_EQ(at(r.value, "kind"), "param");
    EXPECT_EQ(at(r.value, "name"), "Visible");
    EXPECT_TRUE(contains(at(r.value, "allowed").get<std::vector<std::string>>(), "A661_FALSE"));

    // other spellings: without the prefix, camel case, lower case
    EXPECT_EQ(at(ok("describe", "pushButton").value, "kind"), "widget");
    EXPECT_EQ(at(ok("describe", "push_button.labelstring").value, "kind"), "param");

    // a parameter that does not exist: the parameters of the widget are suggested
    r = fail("describe", "A661_PUSH_BUTTON.Label", "NOT_FOUND");
    EXPECT_TRUE(contains(r.suggests, "LabelString"));
}

TEST_F(EditorCoreTest, DescribeUnknownNameSuggests)
{
    CommandResult r = fail("describe", "A661_POP_BUTON", "NOT_FOUND");
    EXPECT_TRUE(contains(r.suggests, "A661_PUSH_BUTTON")) << joinNames(r.suggests);
    EXPECT_NE(r.message.find("возможно, вы имели в виду"), std::string::npos);
    r = fail("describe", "widget.ad", "NOT_FOUND");
    EXPECT_TRUE(contains(r.suggests, "widget.add")) << joinNames(r.suggests);
}

TEST_F(EditorCoreTest, UnknownCommandSuggestsClosest)
{
    CommandResult r = fail("widgets.ad", {}, "UNKNOWN_COMMAND");
    EXPECT_EQ(r.suggests.size(), 3u);
    EXPECT_EQ(r.suggests.front(), "widget.add");
    EXPECT_NE(r.hint.find("help()"), std::string::npos);
}

TEST_F(EditorCoreTest, NoArgumentsAnswersWithTheDescription)
{
    CommandResult r = ok("widget.add");
    EXPECT_EQ(at(r.value, "kind"), "command");
    EXPECT_EQ(at(r.value, "params_needed"), JsonArray{"type"});
    EXPECT_FALSE(r.next.empty());
    EXPECT_EQ(r.next.front().call, registry.find("widget.add")->example);
}

TEST_F(EditorCoreTest, BadParameterNameSuggests)
{
    CommandResult r = fail("widget.add", object({{"typ", "A661_PANEL"}}), "BAD_PARAM");
    EXPECT_TRUE(contains(r.suggests, "type"));
    EXPECT_NE(r.hint.find("widget.add{"), std::string::npos);
}

TEST_F(EditorCoreTest, WrongAllowedValueListsThem)
{
    CommandResult r = fail("widgets.list", object({{"category", "contaner"}}), "BAD_VALUE");
    EXPECT_NE(r.hint.find("container"), std::string::npos);
    EXPECT_NE(r.hint.find("interactive"), std::string::npos);
    EXPECT_EQ(r.suggests.front(), "container");
}

TEST_F(EditorCoreTest, MissingRequiredParameters)
{
    CommandResult r = fail("widget.add", object({{"layer", 1}}), "BAD_PARAM");
    EXPECT_NE(r.message.find("type"), std::string::npos);
}

TEST_F(EditorCoreTest, HelpTableOfContentsAndTopics)
{
    CommandResult r = ok("help");
    EXPECT_EQ(at(r.value, "kind"), "toc");
    EXPECT_GE(at(r.value, "sections").size(), 7u);
    r = ok("help", "widgets");
    EXPECT_EQ(at(r.value, "kind"), "section");
    EXPECT_EQ(at(r.value, "name"), "widgets");
    EXPECT_TRUE(at(r.value, "commands").size() >= 7u);
    ok("help", "start");
    ok("help", "api");
    r = fail("help", "widgts", "NOT_FOUND");
    EXPECT_TRUE(contains(r.suggests, "widgets"));
}

TEST_F(EditorCoreTest, HelloGreets)
{
    session->apiInfo.version = "test";
    CommandResult r = ok("hello");
    EXPECT_EQ(at(r.value, "version"), "test");
    EXPECT_EQ(at(r.value, "name"), "cxx661-editor");
    EXPECT_TRUE(at(r.value, "start").size() >= 2u);
    EXPECT_TRUE(at(r.value, "sections").size() == registry.categories().size());
    EXPECT_TRUE(at(r.value, "document").is_null());
}

TEST_F(EditorCoreTest, NoDocumentAnswersWithHowToGetOne)
{
    CommandResult r = fail("layers.list", {}, "NO_DOCUMENT");
    EXPECT_NE(r.hint.find("df.new"), std::string::npos);
    EXPECT_FALSE(r.next.empty());
}

// ---------------------------------------------------------------------------
// documents, widgets, parameters
// ---------------------------------------------------------------------------

TEST_F(EditorCoreTest, NewDocumentHasALayerAndAButtonCanBeAdded)
{
    CommandResult r = ok("df.new");
    EXPECT_EQ(at(r.value, "name"), "Default");
    EXPECT_EQ(session->documents().size(), 1u);
    EXPECT_TRUE(session->current()->modified()); // never saved
    ok("widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}}));
    const Layer* layer = session->layer(1);
    ASSERT_NE(layer, nullptr);
    EXPECT_EQ(layer->widgets.size(), 2u); // the panel of the new layer and the button
    const Widget& button = layer->widgets.back();
    EXPECT_EQ(button.type, "A661_PUSH_BUTTON");
    EXPECT_EQ(button.name, "pushButton");
    EXPECT_EQ(button.posX(), 500);
    EXPECT_NE(button.path().find("pushButton"), std::string::npos);
    EXPECT_GT(notices, 0);

    // a second DF gets another name, a third one too
    ok("df.new");
    EXPECT_EQ(session->documentByName("Default_1"), session->current());
}

TEST_F(EditorCoreTest, WidgetOperations)
{
    const WidgetId id = newDfWithButton();
    const std::string ref = "layer=1, widget=" + std::to_string(id);
    CommandResult r = ok("param.set", object({{"layer", 1}, {"widget", id}, {"name", "LabelString"}, {"value", "Hi"}}));
    EXPECT_EQ(at(r.value, "raw"), "Hi");
    r = ok("param.get", object({{"layer", 1}, {"widget", id}, {"name", "LabelString"}}));
    EXPECT_EQ(at(r.value, "raw"), "Hi");
    EXPECT_EQ(at(r.value, "value"), "Hi");

    ok("widget.move", object({{"layer", 1}, {"widget", id}, {"x", 2500}, {"y", 3000}}));
    EXPECT_EQ(session->widget(1, id)->posX(), 2500);
    EXPECT_EQ(session->widget(1, id)->posY(), 3000);

    ok("widget.rename", object({{"layer", 1}, {"widget", id}, {"name", "ok"}}));
    EXPECT_EQ(session->widget(1, id)->name, "ok");

    r = ok("widget.get", object({{"layer", 1}, {"widget", "ok"}})); // by name
    EXPECT_EQ(at(r.value, "id"), id);

    // into the panel (a container), before the panel's end
    const WidgetId panel = session->layer(1)->widgets.front().id;
    ok("widget.move", object({{"layer", 1}, {"widget", id}, {"parent", panel}}));
    ASSERT_NE(session->widget(1, id)->parent, nullptr);
    EXPECT_EQ(session->widget(1, id)->parent->id, panel);

    // the panel cannot go into the button (not a container), the panel cannot go into itself
    fail("widget.move", object({{"layer", 1}, {"widget", panel}, {"parent", id}}), "BAD_VALUE");
    fail("widget.move", object({{"layer", 1}, {"widget", panel}, {"parent", panel}}), "BAD_VALUE");

    r = ok("params.list", object({{"layer", 1}, {"widget", id}}));
    EXPECT_TRUE(at(r.value, "params").size() > 5);
    EXPECT_EQ(at(at(r.value, "params").front(), "set"), true);

    ok("widget.delete", object({{"layer", 1}, {"widget", id}}));
    EXPECT_EQ(session->widget(1, id), nullptr);
}

TEST_F(EditorCoreTest, WidgetAabbFollowsTheTree)
{
    ok("df.new");
    // a panel at (1000, 2000), a button inside it at (500, 500) relative to the panel
    CommandResult r = ok("widget.add", object({{"layer", 1}, {"type", "A661_PANEL"},
                                               {"params", object({{"PosX", 1000}, {"PosY", 2000}, {"SizeX", 4000}, {"SizeY", 3000}})}}));
    const WidgetId panel = static_cast<WidgetId>(at(r.value, "id").get<std::int64_t>());
    r = ok("widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}, {"parent", panel},
                                 {"params", object({{"PosX", 500}, {"PosY", 500}, {"SizeX", 2000}, {"SizeY", 1000}})}}));
    const WidgetId button = static_cast<WidgetId>(at(r.value, "id").get<std::int64_t>());

    r = ok("widget.aabb", object({{"layer", 1}, {"widget", button}}));
    EXPECT_EQ(at(r.value, "x"), 1500);
    EXPECT_EQ(at(r.value, "y"), 2500);
    EXPECT_EQ(at(r.value, "width"), 2000);
    EXPECT_EQ(at(r.value, "height"), 1000);
    EXPECT_EQ(at(r.value, "children"), 0);
    EXPECT_EQ(at(r.value, "empty"), false);

    // the panel is 4000 × 3000 and the button lies inside: the box does not grow
    r = ok("widget.aabb", object({{"layer", 1}, {"widget", panel}}));
    EXPECT_EQ(at(at(r.value, "own"), "width"), 4000);
    EXPECT_EQ(at(r.value, "width"), 4000);
    EXPECT_EQ(at(r.value, "children"), 1);

    // a child outside the frame of its parent grows the box
    ok("widget.move", object({{"layer", 1}, {"widget", button}, {"x", 5000}, {"y", 500}}));
    r = ok("widget.aabb", object({{"layer", 1}, {"widget", panel}}));
    EXPECT_EQ(at(r.value, "x"), 1000);
    EXPECT_EQ(at(r.value, "width"), 7000);
    EXPECT_EQ(at(r.value, "inside_layer"), true);

    // a connector has no frame and no children: it takes no place
    r = ok("widget.add", object({{"layer", 1}, {"type", "A661_CONNECTOR"}}));
    const WidgetId connector = static_cast<WidgetId>(at(r.value, "id").get<std::int64_t>());
    r = ok("widget.aabb", object({{"layer", 1}, {"widget", connector}}));
    EXPECT_EQ(at(r.value, "empty"), true);
}

TEST_F(EditorCoreTest, PointProbeNamesTheDeepestWidgetFirst)
{
    ok("df.new");
    const WidgetId background = session->layer(1)->widgets.front().id; // the panel of the new layer covers it all
    CommandResult r = ok("widget.add", object({{"layer", 1}, {"type", "A661_PANEL"},
                                               {"params", object({{"PosX", 1000}, {"PosY", 1000}, {"SizeX", 4000}, {"SizeY", 3000}})}}));
    const WidgetId panel = static_cast<WidgetId>(at(r.value, "id").get<std::int64_t>());
    r = ok("widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}, {"parent", panel},
                                 {"params", object({{"PosX", 500}, {"PosY", 500}, {"SizeX", 2000}, {"SizeY", 1000}})}}));
    const WidgetId button = static_cast<WidgetId>(at(r.value, "id").get<std::int64_t>());

    // (2000, 2000) is inside the button (depth 1), the panel of the layer and the panel (both depth 0,
    // in the order of the tree): the deepest comes first
    r = ok("widgets.at_point", object({{"layer", 1}, {"x", 2000}, {"y", 2000}}));
    const Value& hits = at(r.value, "widgets");
    ASSERT_EQ(hits.size(), 3u);
    EXPECT_EQ(at(hits[0], "id"), button);
    EXPECT_EQ(at(hits[0], "depth"), 1);
    EXPECT_EQ(at(hits[1], "id"), background);
    EXPECT_EQ(at(hits[2], "id"), panel);
    EXPECT_EQ(r.warnings.size(), 0u);

    // a line is bounded by its points
    r = ok("widget.add", object({{"layer", 1}, {"type", "A661_GP_LINE"},
                                 {"params", object({{"PosXStart", 7000}, {"PosYStart", 7000}, {"PosXEnd", 8000}, {"PosYEnd", 7500}})}}));
    const WidgetId line = static_cast<WidgetId>(at(r.value, "id").get<std::int64_t>());
    r = ok("widget.aabb", object({{"layer", 1}, {"widget", line}}));
    EXPECT_EQ(at(r.value, "x"), 7000);
    EXPECT_EQ(at(r.value, "x2"), 8000);
    EXPECT_EQ(at(r.value, "y2"), 7500);
    r = ok("widgets.at_point", object({{"layer", 1}, {"x", 8000}, {"y", 7000}}));
    ASSERT_EQ(at(r.value, "widgets").size(), 2u); // the line and the panel of the layer
    EXPECT_EQ(at(at(r.value, "widgets")[1], "id"), line);

    // a point outside every box is free: the answer names the nearest widget and warns about the layer
    r = ok("widgets.at_point", object({{"layer", 1}, {"x", 12000}, {"y", 12000}}));
    EXPECT_TRUE(at(r.value, "widgets").empty());
    EXPECT_EQ(at(at(r.value, "nearest"), "id"), background);
    EXPECT_EQ(at(at(r.value, "nearest"), "distance"), 2828);
    EXPECT_EQ(r.warnings.size(), 1u);

    fail("widgets.at_point", object({{"layer", 1}, {"x", 1000}}), "BAD_PARAM");
    fail("widget.aabb", object({{"layer", 1}, {"widget", 999}}), "NOT_FOUND");
}

TEST_F(EditorCoreTest, ACommandNamesItsDocument)
{
    // An edit of the property grid names the document of the widget: it holds
    // even when another document became current meanwhile (a value typed
    // without Enter and applied when the person switched the tab).
    const WidgetId id = newDfWithButton();
    const std::string first = session->current()->name;
    const std::size_t entries = session->current()->history.size();
    ok("df.new");
    ASSERT_NE(session->current()->name, first);
    // without the document the layer is looked for in the current one
    fail("param.set", object({{"layer", 1}, {"widget", id}, {"name", "PosX"}, {"value", 777}}), "NOT_FOUND");
    ok("param.set", object({{"document", first}, {"layer", 1}, {"widget", id}, {"name", "PosX"}, {"value", 777}}));
    EXPECT_EQ(session->layer(1)->findWidget(id)->posX(), 777);
    ok("widget.move", object({{"document", first}, {"layer", 1}, {"widget", id}, {"x", 1500}}));
    EXPECT_EQ(session->layer(1)->findWidget(id)->posX(), 1500);
    CommandResult r = ok("param.get", object({{"document", first}, {"layer", 1}, {"widget", id}, {"name", "PosX"}}));
    EXPECT_EQ(at(r.value, "raw"), "1500");
    // the change lands in the history of its own document
    EXPECT_EQ(session->documentByName(first)->history.size(), entries + 2);
    EXPECT_FALSE(session->current()->history.canUndo());
}

TEST_F(EditorCoreTest, ValuesAreCheckedAgainstTheCatalogue)
{
    const WidgetId id = newDfWithButton();
    CommandResult r = fail("param.set", object({{"layer", 1}, {"widget", id}, {"name", "Visible"}, {"value", "A661_TRU"}}), "BAD_VALUE");
    EXPECT_EQ(r.suggests.front(), "A661_TRUE");
    EXPECT_NE(r.hint.find("A661_FALSE"), std::string::npos);

    r = fail("param.set", object({{"layer", 1}, {"widget", id}, {"name", "PosX"}, {"value", "abc"}}), "BAD_VALUE");
    EXPECT_NE(r.hint.find("целое"), std::string::npos);

    r = fail("param.set", object({{"layer", 1}, {"widget", id}, {"name", "Label"}}), "NOT_FOUND");
    ASSERT_FALSE(r.suggests.empty());
    EXPECT_EQ(r.suggests.front(), "LabelString");
    r = fail("param.set", object({{"layer", 1}, {"widget", id}, {"name", "PosX"}}), "BAD_PARAM"); // no value
    EXPECT_NE(r.hint.find("PosX"), std::string::npos);

    // booleans become A661_TRUE / A661_FALSE, numbers become text
    ok("param.set", object({{"layer", 1}, {"widget", id}, {"name", "Visible"}, {"value", false}}));
    ASSERT_NE(session->widget(1, id)->find("Visible"), nullptr);
    EXPECT_EQ(session->widget(1, id)->find("Visible")->raw, "A661_FALSE");
    r = ok("param.set", object({{"layer", 1}, {"widget", id}, {"name", "PosX"}, {"value", 1234}}));
    EXPECT_EQ(at(r.value, "raw"), "1234");

    // an unknown widget type: the closest types are suggested
    r = fail("widget.add", object({{"layer", 1}, {"type", "A661_POP_BUTON"}}), "NOT_FOUND");
    EXPECT_EQ(r.suggests.front(), "A661_PUSH_BUTTON");
    EXPECT_NE(r.hint.find("widgets.list"), std::string::npos);

    // the initial parameters of a new widget are checked before anything changes
    const std::size_t before = session->layer(1)->widgets.size();
    fail("widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}, {"params", object({{"Visible", "maybe"}})}}), "BAD_VALUE");
    EXPECT_EQ(session->layer(1)->widgets.size(), before);
}

TEST_F(EditorCoreTest, ListingCommands)
{
    newDfWithButton();
    CommandResult r = ok("layers.list");
    EXPECT_EQ(at(r.value, "layers").size(), 1u);
    r = ok("widgets.tree");
    EXPECT_EQ(at(r.value, "widgets").size(), 2u);
    EXPECT_TRUE(at(at(r.value, "widgets").front(), "children").is_array());
    r = ok("widgets.list", object({{"filter", "PUSH"}}));
    EXPECT_GE(at(r.value, "types").size(), 1u);
    EXPECT_EQ(at(at(r.value, "types").front(), "name"), "A661_PUSH_BUTTON");
    r = ok("widgets.list", object({{"filter", "buton"}})); // a typo still finds it
    EXPECT_TRUE(jsonContains(at(r.value, "types"), "name", "A661_PUSH_BUTTON"));
    r = ok("widgets.list", object({{"filter", "zzzzzz"}}));
    EXPECT_EQ(at(r.value, "types").size(), 0u);
    r = ok("widgets.list", object({{"category", "container"}}));
    EXPECT_TRUE(at(r.value, "types").size() >= 3u);
    r = ok("df.validate");
    EXPECT_EQ(at(r.value, "ok"), true);
}

TEST_F(EditorCoreTest, Layers)
{
    ok("df.new");
    CommandResult r = ok("layer.add", object({{"name", "Second"}}));
    const LayerId second = static_cast<LayerId>(at(r.value, "layer").get<std::int64_t>());
    EXPECT_EQ(second, 2u);
    EXPECT_EQ(session->layers(*session->current()).size(), 2u);
    ok("layer.set", object({{"layer", second}, {"width", 5000}}));
    EXPECT_EQ(session->layer(second)->width, 5000);
    fail("layer.set", object({{"layer", second}, {"height", 0}}), "BAD_VALUE"); // a layer needs an area
    EXPECT_EQ(session->layer(second)->height, 10000);
    fail("layer.set", object({{"layer", second}, {"width", -5}}), "BAD_VALUE");
    EXPECT_EQ(session->layer(second)->width, 5000);
    ok("layer.delete", object({{"layer", second}}));
    EXPECT_EQ(session->layer(second), nullptr);
    fail("layer.delete", object({{"layer", 1}}), "BAD_VALUE"); // the last one stays
    fail("layer.get", object({{"layer", 77}}), "NOT_FOUND");
}

TEST_F(EditorCoreTest, AFailedChangeLeavesNoHistoryEntry)
{
    const WidgetId id = newDfWithButton();
    const std::size_t entries = session->current()->history.size();
    fail("param.set", object({{"layer", 1}, {"widget", id}, {"name", "Visible"}, {"value", "nonsense"}}));
    EXPECT_EQ(session->current()->history.size(), entries);
}

// ---------------------------------------------------------------------------
// history
// ---------------------------------------------------------------------------

TEST_F(EditorCoreTest, UndoRedoAndSteps)
{
    newDfWithButton(); // entry 0: the button
    ok("widget.add", object({{"layer", 1}, {"type", "A661_PANEL"}})); // entry 1
    const WidgetId second = session->layer(1)->widgets.back().id;
    ok("widget.delete", object({{"layer", 1}, {"widget", second}})); // entry 2
    Document& doc = *session->current();
    ASSERT_EQ(doc.history.size(), 3u);
    EXPECT_EQ(doc.history.entries()[0].description.find("добавлен виджет"), 0u);
    EXPECT_NE(doc.history.entries()[2].description.find("удалён виджет"), std::string::npos);
    const std::size_t three = session->layer(1)->widgets.size();
    fail("redo", {}, "HISTORY"); // nothing to redo

    CommandResult r = ok("undo");
    EXPECT_EQ(at(r.value, "position"), 2);
    EXPECT_EQ(session->layer(1)->widgets.size(), three + 1); // the panel is back
    EXPECT_EQ(at(r.value, "can_redo"), true);
    ok("undo", object({{"n", 2}}));
    EXPECT_EQ(at(ok("df.current").value, "history").at("position"), 0);
    EXPECT_EQ(session->layer(1)->widgets.size(), three - 1); // only the panel of the layer
    fail("undo", {}, "HISTORY");
    ok("redo", object({{"n", 3}}));
    EXPECT_EQ(session->layer(1)->widgets.size(), three);
    fail("redo", {}, "HISTORY");
    fail("undo", object({{"n", 0}}), "BAD_VALUE");
}

TEST_F(EditorCoreTest, HistoryNavigation)
{
    newDfWithButton(); // entry 0
    ok("widget.add", object({{"layer", 1}, {"type", "A661_PANEL"}})); // entry 1
    Document& doc = *session->current();
    ASSERT_EQ(doc.history.size(), 2u);
    const std::size_t two = session->layer(1)->widgets.size();

    CommandResult r = ok("undo");
    EXPECT_EQ(at(r.value, "position"), 1);
    EXPECT_EQ(session->layer(1)->widgets.size(), two - 1);
    EXPECT_TRUE(doc.history.canRedo());

    ok("redo");
    EXPECT_EQ(session->layer(1)->widgets.size(), two);

    r = ok("undo", object({{"n", 5}})); // more steps than there are: goes to the start
    EXPECT_EQ(at(r.value, "position"), 0);
    EXPECT_EQ(session->layer(1)->widgets.size(), two - 2);
    fail("undo", {}, "HISTORY");

    ok("redo", object({{"n", 2}}));
    EXPECT_EQ(session->layer(1)->widgets.size(), two);

    ok("history.goto", object({{"index", 0}}));
    EXPECT_EQ(session->layer(1)->widgets.size(), two - 1);
    EXPECT_EQ(doc.history.position(), 1);
    ok("history.goto", object({{"index", -1}})); // as created
    EXPECT_EQ(session->layer(1)->widgets.size(), two - 2);
    fail("history.goto", object({{"index", 9}}), "HISTORY");

    r = ok("history.list");
    EXPECT_EQ(at(r.value, "entries").size(), 2u);
    EXPECT_EQ(at(r.value, "position"), 0);
    EXPECT_EQ(at(r.value, "current"), nullptr);
    EXPECT_EQ(at(r.value, "document"), "Default");

    // a change at the start of the history drops everything that followed
    ok("widget.add", object({{"layer", 1}, {"type", "A661_CHECK_BUTTON"}}));
    EXPECT_EQ(doc.history.size(), 1u);
    EXPECT_FALSE(doc.history.canRedo());
    EXPECT_EQ(doc.history.entries().front().command, "widget.add");
}

TEST_F(EditorCoreTest, SaveIsAnEntryAndClearsModified)
{
    ok("df.new");
    Document& doc = *session->current();
    EXPECT_TRUE(doc.modified());
    CommandResult r = ok("df.save", object({{"path", "out/test DF.xml"}}));
    EXPECT_EQ(at(r.value, "modified"), false);
    EXPECT_TRUE(fs::exists(session->baseDirectory() / "out" / "test DF.xml"));
    ASSERT_EQ(doc.history.size(), 1u);
    EXPECT_EQ(doc.history.entries().front().kind, EntryKind::Save);
    EXPECT_EQ(doc.name, "test DF");
    EXPECT_FALSE(doc.modified());

    ok("widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}}));
    EXPECT_TRUE(doc.modified());
    ok("df.save");
    EXPECT_FALSE(doc.modified());
    EXPECT_EQ(doc.history.size(), 3u);

    ok("undo");
    EXPECT_TRUE(doc.modified()); // back before the save
    EXPECT_EQ(doc.history.size(), 3u);

    // the written file opens again as a DF
    ok("df.close", object({{"force", true}}));
    r = ok("df.open", object({{"path", "out/test DF.xml"}}));
    EXPECT_EQ(at(r.value, "name"), "test DF");
    EXPECT_EQ(session->layer(1)->widgets.size(), 2u);
    EXPECT_FALSE(session->current()->modified());
}

TEST_F(EditorCoreTest, ScriptIsOneEntry)
{
    newDfWithButton();
    Document& doc = *session->current();
    const std::size_t before = doc.history.size();
    const std::size_t widgetsBefore = session->layer(1)->widgets.size();

    session->beginScript("local a = 1 / widget.add{}");
    ok("widget.add", object({{"layer", 1}, {"type", "A661_PANEL"}}));
    ok("widget.add", object({{"layer", 1}, {"type", "A661_LABEL"}}));
    session->endScript();

    ASSERT_EQ(doc.history.size(), before + 1);
    const HistoryEntry& entry = doc.history.entries().back();
    EXPECT_EQ(entry.kind, EntryKind::Script);
    EXPECT_EQ(entry.command, "script");
    EXPECT_NE(entry.description.find("скрипт:"), std::string::npos);
    EXPECT_EQ(session->layer(1)->widgets.size(), widgetsBefore + 2);

    ok("undo");
    EXPECT_EQ(session->layer(1)->widgets.size(), widgetsBefore); // both additions gone at once
    ok("redo");
    EXPECT_EQ(session->layer(1)->widgets.size(), widgetsBefore + 2);

    // a script that changes nothing leaves no entry
    session->beginScript("print(1)");
    session->endScript();
    EXPECT_EQ(doc.history.size(), before + 1);
}

TEST_F(EditorCoreTest, ChangesOfferUndoAndLikelyNextCalls)
{
    CommandResult r = ok("df.new");
    ASSERT_FALSE(r.next.empty());
    ok("widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}}));
    r = registry.execute(*session, "widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}}));
    bool hasUndo = false;
    for (const Hint& h : r.next) hasUndo = hasUndo || h.call == "undo()";
    EXPECT_TRUE(hasUndo);
}

TEST_F(EditorCoreTest, HistoryStartsAnewWithAnotherFile)
{
    ok("df.new");
    ok("widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}}));
    EXPECT_EQ(session->current()->history.size(), 1u);
    // the sample DF of the toolkit (read only: saved copies go to the temporary directory)
    CommandResult r = ok("df.open", object({{"path", (fs::path(CXX661_APP_DIR) / "sampleFiles" / "ARINC_WidgetSet1.xml").string()}}));
    EXPECT_TRUE(r.value.at("layer_details").size() >= 1u);
    EXPECT_EQ(session->current()->history.size(), 0u);
    EXPECT_EQ(session->documents().size(), 2u);
    ok("df.new");
    EXPECT_EQ(session->documents().size(), 3u);
    fail("df.open", object({{"path", (fs::path(CXX661_APP_DIR) / "sampleFiles" / "no-such-file.xml").string()}}), "NOT_FOUND");
    EXPECT_EQ(session->documents().size(), 3u); // nothing stayed behind
}

// ---------------------------------------------------------------------------
// files
// ---------------------------------------------------------------------------

#ifndef _WIN32
TEST_F(EditorCoreTest, FilesOutsideTheAllowedDirectoriesAreRefused)
{
    CommandResult r = fail("df.open", object({{"path", "/etc/passwd"}}), "FORBIDDEN");
    EXPECT_NE(r.message.find("[script].dirs"), std::string::npos);
    session->allowDirectory("/etc");
    fail("df.open", object({{"path", "/etc/passwd"}}), "NOT_FOUND"); // allowed now, but not a DF
}
#endif

// ---------------------------------------------------------------------------
// suggestions
// ---------------------------------------------------------------------------

TEST(Suggestions, ClosestNames)
{
    const std::vector<std::string> names{"widget.add", "widget.move", "widget.delete", "layer.add", "undo", "redo", "history.list"};
    EXPECT_EQ(closest("widget.ad", names).front(), "widget.add");
    EXPECT_EQ(closest("redo", names).front(), "redo");
    EXPECT_TRUE(closest("zzzzzz", names, 3, 55.0).empty());
    EXPECT_EQ(closest("layer", names, 3, 30.0).front(), "layer.add");
    EXPECT_TRUE(containsIgnoreCase("A661_PUSH_BUTTON", "push"));
    EXPECT_FALSE(containsIgnoreCase("A661_PANEL", "push"));
    EXPECT_EQ(joinNames({"a"}), "a");
    EXPECT_EQ(joinNames({"a", "b"}), "a или b");
    EXPECT_EQ(joinNames({"a", "b", "c"}), "a, b или c");
    EXPECT_EQ(camelCase("A661_PUSH_BUTTON"), "pushButton");
    EXPECT_EQ(camelCase("A661_PANEL"), "panel");
}

TEST(Suggestions, TypesAndParameters)
{
    const WidgetCatalog& catalog = WidgetCatalog::forSupplement(6);
    CommandRegistry registry;
    registerBuiltinCommands(registry);
    Suggester suggester(registry, catalog);
    EXPECT_EQ(suggester.widgetTypes("A661_POP_BUTON").front(), "A661_PUSH_BUTTON");
    EXPECT_TRUE(contains(suggester.widgetTypes("buton", 50), "A661_PUSH_BUTTON"));
    EXPECT_EQ(suggester.widgetTypes("PUSH_BUTON").front(), "A661_PUSH_BUTTON");
    EXPECT_EQ(suggester.paramsOf("A661_PUSH_BUTTON", "LabelStrng").front(), "LabelString");
    EXPECT_EQ(suggester.enumerators("A661_PUSH_BUTTON", "Visible", "A661_TRU").front(), "A661_TRUE");
    EXPECT_EQ(suggester.commands("histry.list").front(), "history.list");
    EXPECT_TRUE(suggester.widgetTypesContaining("BUTTON").size() >= 2u);
    EXPECT_GE(suggester.allWidgetTypes().size(), 70u);
}

// ---------------------------------------------------------------------------
// settings
// ---------------------------------------------------------------------------

TEST(Settings, RoundTrip)
{
    AppSettings settings;
    settings.rpc.enabled = false;
    settings.rpc.port = 9000;
    settings.rpc.fallbackPorts = {9001, 9002};
    settings.rpc.token = "secret";
    settings.script.dirs = {"scripts", "/tmp/other"};
    settings.script.instructionLimit = 500000;
    settings.script.timeLimitMs = 500;
    const std::string text = settings.toToml();
    EXPECT_NE(text.find("port = 9000"), std::string::npos);

    const fs::path file = fs::temp_directory_path() / "cxx661-settings-test" / "settings.toml";
    std::error_code ec;
    std::string error;
    ASSERT_TRUE(settings.save(file, error)) << error;
    AppSettings loaded = AppSettings::load(file, error);
    ASSERT_TRUE(error.empty()) << error;
    EXPECT_FALSE(loaded.rpc.enabled);
    EXPECT_EQ(loaded.rpc.port, 9000);
    EXPECT_EQ(loaded.rpc.fallbackPorts, (std::vector<int>{9001, 9002}));
    EXPECT_EQ(loaded.rpc.token, "secret");
    EXPECT_EQ(loaded.script.dirs.size(), 2u);
    EXPECT_EQ(loaded.script.instructionLimit, 500000);
    EXPECT_EQ(loaded.script.timeLimitMs, 500);
    EXPECT_EQ(loaded.script.callTimeoutMs, 5000);
    const std::vector<fs::path> dirs = loaded.scriptDirectories();
    ASSERT_EQ(dirs.size(), 2u);
    EXPECT_EQ(dirs.front(), file.parent_path() / "scripts");
    // a rooted path without a drive keeps its meaning on Windows (C:/tmp/other)
    EXPECT_TRUE(dirs.back().generic_string().ends_with("/tmp/other")) << dirs.back();
    EXPECT_EQ(loaded.rpc.ports(), (std::vector<int>{9000, 9001, 9002}));
    fs::remove_all(file.parent_path(), ec);
}

TEST(Settings, MissingAndBrokenFiles)
{
    std::string error;
    AppSettings defaults = AppSettings::load(fs::temp_directory_path() / "cxx661-no-such-settings.toml", error);
    EXPECT_TRUE(error.empty());
    EXPECT_TRUE(defaults.rpc.enabled);
    EXPECT_EQ(defaults.rpc.port, 8661);
    EXPECT_FALSE(defaults.save("", error));
    EXPECT_FALSE(error.empty());

    const fs::path broken = fs::temp_directory_path() / "cxx661-settings-broken.toml";
    { std::ofstream out(broken); out << "[rpc\nport = " ; }
    AppSettings bad = AppSettings::load(broken, error);
    EXPECT_FALSE(error.empty());
    EXPECT_EQ(bad.rpc.port, 8661);
    std::error_code ec;
    fs::remove(broken, ec);
}

TEST(Settings, DefaultFileIsWellFormed)
{
    std::string error;
    const fs::path file = fs::temp_directory_path() / "cxx661-settings-default.toml";
    { std::ofstream out(file); out << AppSettings::defaultToml(); }
    AppSettings loaded = AppSettings::load(file, error);
    EXPECT_TRUE(error.empty()) << error;
    EXPECT_EQ(loaded.rpc.port, 8661);
    EXPECT_EQ(loaded.script.instructionLimit, 100000000);
    std::error_code ec;
    fs::remove(file, ec);
    EXPECT_FALSE(AppSettings::defaultPath().empty());
    std::error_code ec2;
    fs::remove(file, ec2);
}

// ---------------------------------------------------------------------------
// describe: the keys of data, the graphics tables
// ---------------------------------------------------------------------------

TEST_F(EditorCoreTest, DescribeListsTheKeysOfData)
{
    CommandResult r = ok("describe", object({{"name", "layers.list"}}));
    ASSERT_TRUE(at(r.value, "data").is_array());
    ASSERT_EQ(at(r.value, "data").size(), 2u);
    EXPECT_EQ(at(r.value, "data").at(0), object({{"name", "document"}, {"type", "string"}, {"description", "имя DF"}}));
    EXPECT_EQ(at(at(r.value, "data").at(1), "name"), "layers");
    EXPECT_EQ(at(at(r.value, "data").at(1), "type"), "array");
    EXPECT_EQ(r.message, "Слои DF") << r.message; // the summary of the command
    // every command declares its keys with a known type
    for (const CommandSpec* spec : registry.all()) {
        ASSERT_FALSE(spec->result.empty()) << spec->name;
        for (const ResultKey& k : spec->result) {
            EXPECT_TRUE(k.type == "array" || k.type == "object" || k.type == "string" || k.type == "integer" || k.type == "number" ||
                        k.type == "boolean" || k.type == "null")
                    << spec->name << "." << k.name << ": " << k.type;
            EXPECT_FALSE(k.description.empty()) << spec->name << "." << k.name;
        }
    }
}

TEST_F(EditorCoreTest, GraphicsTablesAreDescribedAndListed)
{
    // the definition of the test has no graphics file: the defaults of the toolkit
    definition.graphics.applyDefaults();
    CommandResult r = ok("describe", object({{"name", "colors"}}));
    EXPECT_EQ(at(r.value, "kind"), "table");
    EXPECT_GE(at(r.value, "count").get<int>(), 8);
    EXPECT_TRUE(jsonContains(at(r.value, "entries"), "name", "red"));
    EXPECT_NE(r.message.find("Цвета"), std::string::npos) << r.message;

    r = ok("describe", object({{"name", "colors.red"}}));
    EXPECT_EQ(at(r.value, "kind"), "table_entry");
    EXPECT_EQ(at(r.value, "index"), 4);
    EXPECT_EQ(at(r.value, "rgb"), (JsonArray{255, 0, 0}));

    r = ok("describe", object({{"name", "colors.redd"}}));
    EXPECT_EQ(r.ok, true); // the table is described, the close names suggested
    EXPECT_TRUE(contains(r.suggests, "red")) << joinNames(r.suggests);

    for (const char* table : {"fonts", "line_styles", "clippings", "blinkings", "frequencies"}) {
        r = ok("describe", object({{"name", table}}));
        EXPECT_EQ(at(r.value, "kind"), "table") << table;
    }
    EXPECT_TRUE(at(ok("describe", object({{"name", "fonts"}})).value, "entries").size() >= 1u);
    EXPECT_TRUE(at(ok("describe", object({{"name", "line_styles"}})).value, "entries").size() >= 1u);

    r = ok("graphics.colors");
    EXPECT_EQ(at(r.value, "table"), "colors");
    EXPECT_TRUE(at(r.value, "entries").size() >= 8u);
    r = ok("graphics.colors", object({{"name", "blue"}}));
    ASSERT_EQ(at(r.value, "entries").size(), 1u);
    EXPECT_EQ(at(at(r.value, "entries").at(0), "index"), 9);
    r = ok("graphics.fonts");
    EXPECT_TRUE(at(r.value, "entries").size() >= 1u);
    r = ok("graphics.line_styles");
    EXPECT_EQ(at(r.value, "entries").size(), 1u);
    r = ok("graphics.colors", object({{"name", "gren"}}));
    EXPECT_TRUE(contains(r.suggests, "green")) << joinNames(r.suggests);
    EXPECT_NE(r.message.find("возможно"), std::string::npos);
    r = ok("describe");
    EXPECT_TRUE(at(r.value, "graphics_tables").size() == 6u);
}

TEST_F(EditorCoreTest, ColoursFontsAndLineStylesByNameOrIndex)
{
    definition.graphics.applyDefaults();
    // the interactive widgets of supplement 6 take their colours from the style set; the graphic primitives have ColorIndex
    ok("df.new");
    CommandResult r = ok("widget.add", object({{"layer", 1}, {"type", "A661_GP_RECTANGLE"}}));
    const WidgetId id = static_cast<WidgetId>(at(r.value, "id").get<std::int64_t>());
    const std::string ref = "layer=1, widget=" + std::to_string(id);

    // by name: the DF keeps the name, the answer tells the index too
    r = ok("param.set", object({{"layer", 1}, {"widget", id}, {"name", "ColorIndex"}, {"value", "red"}}));
    EXPECT_EQ(at(r.value, "raw"), "red");
    EXPECT_EQ(at(at(r.value, "resolved"), "index"), 4);
    EXPECT_EQ(at(at(r.value, "resolved"), "name"), "red");
    EXPECT_EQ(at(at(r.value, "resolved"), "rgb"), (JsonArray{255, 0, 0}));
    EXPECT_NE(r.message.find("4"), std::string::npos) << r.message;

    // by index: the answer tells the name
    r = ok("param.set", object({{"layer", 1}, {"widget", id}, {"name", "ColorIndex"}, {"value", 9}}));
    EXPECT_EQ(at(r.value, "raw"), "9");
    EXPECT_EQ(at(at(r.value, "resolved"), "name"), "blue");
    EXPECT_EQ(session->widget(1, id)->colorIndex(), 9);

    r = ok("param.get", object({{"layer", 1}, {"widget", id}, {"name", "ColorIndex"}}));
    EXPECT_EQ(at(at(r.value, "resolved"), "index"), 9);
    EXPECT_EQ(at(at(r.value, "resolved"), "name"), "blue");

    // params.list returns both forms
    r = ok("params.list", object({{"layer", 1}, {"widget", id}}));
    bool found = false;
    for (const Value& p : at(r.value, "params")) {
        if (at(p, "name") == "ColorIndex") {
            found = true;
            EXPECT_EQ(at(p, "value"), 9);
            EXPECT_EQ(at(at(p, "resolved"), "name"), "blue");
            EXPECT_EQ(at(at(p, "resolved"), "rgb"), (JsonArray{0, 0, 255}));
            EXPECT_NE(at(p, "table").get<std::string>().find("colors"), std::string::npos);
        }
        if (at(p, "name") == "FillIndex") EXPECT_TRUE(p.contains("resolved"));
    }
    EXPECT_TRUE(found);
    r = ok("widget.get", object({{"layer", 1}, {"widget", id}}));
    for (const Value& p : at(r.value, "params")) {
        if (at(p, "name") == "ColorIndex") EXPECT_EQ(at(at(p, "resolved"), "name"), "blue");
    }

    // a font by name
    ok("widget.add", object({{"layer", 1}, {"type", "A661_LABEL"}}));
    Widget* label = nullptr;
    session->layer(1)->walkWidgets([&](Widget& w) {
        if (w.type == "A661_LABEL") label = &w;
        return true;
    });
    ASSERT_NE(label, nullptr);
    r = ok("param.set", object({{"layer", 1}, {"widget", label->id}, {"name", "Font"}, {"value", "default"}}));
    EXPECT_EQ(at(at(r.value, "resolved"), "index"), 30);

    // the initial parameters of a new widget take a name too
    r = ok("widget.add", object({{"layer", 1}, {"type", "A661_GP_RECTANGLE"}, {"params", object({{"ColorIndex", "yellow"}})}}));
    const WidgetId second = static_cast<WidgetId>(at(r.value, "id").get<std::int64_t>());
    EXPECT_EQ(session->widget(1, second)->colorIndex(), 5);

    // an unknown name: the close names of the table are suggested
    r = fail("param.set", object({{"layer", 1}, {"widget", id}, {"name", "ColorIndex"}, {"value", "yelow"}}), "BAD_VALUE");
    EXPECT_TRUE(contains(r.suggests, "yellow")) << joinNames(r.suggests);
    EXPECT_NE(r.hint.find("colors"), std::string::npos);
    EXPECT_EQ(session->widget(1, id)->colorIndex(), 9); // nothing changed
    r = fail("widget.add", object({{"layer", 1}, {"type", "A661_GP_RECTANGLE"}, {"params", object({{"ColorIndex", "blu"}})}}), "BAD_VALUE");
    EXPECT_TRUE(contains(r.suggests, "blue")) << joinNames(r.suggests);
    // an index outside the table
    r = fail("param.set", object({{"layer", 1}, {"widget", id}, {"name", "ColorIndex"}, {"value", 42}}), "BAD_VALUE");
    EXPECT_NE(r.hint.find("colors"), std::string::npos);
    (void)ref;
}

// ---------------------------------------------------------------------------
// warnings
// ---------------------------------------------------------------------------

TEST_F(EditorCoreTest, ArgumentsThatDidNotApplyComeInWarnings)
{
    ok("df.new");
    // A661_GP_LINE has no PosX/PosY: x and y do not apply
    CommandResult r = ok("widget.add", object({{"layer", 1}, {"type", "A661_GP_LINE"}, {"x", 100}, {"y", 200}}));
    ASSERT_EQ(r.warnings.size(), 2u);
    EXPECT_EQ(r.warnings[0].param, "x");
    EXPECT_EQ(r.warnings[0].correct, "PosXStart");
    EXPECT_EQ(r.warnings[1].param, "y");
    EXPECT_EQ(r.warnings[1].correct, "PosYStart");
    EXPECT_NE(r.warnings[0].message.find("A661_GP_LINE"), std::string::npos);
    const Value json = r.toJson();
    ASSERT_TRUE(at(json, "warnings").is_array());
    EXPECT_EQ(at(at(json, "warnings").at(0), "param"), "x");
    EXPECT_EQ(at(at(json, "warnings").at(0), "correct"), "PosXStart");

    // a widget with PosX: no warning
    r = ok("widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}, {"x", 100}, {"y", 200}}));
    EXPECT_TRUE(r.warnings.empty());
    // move of a line: x/y do not apply
    const WidgetId line = session->layer(1)->widgets.front().id;
    Widget* found = nullptr;
    for (Layer* layer : session->layers(*session->current())) {
        layer->walkWidgets([&](Widget& w) {
            if (w.type == "A661_GP_LINE") found = &w;
            return found == nullptr;
        });
    }
    ASSERT_NE(found, nullptr);
    r = ok("widget.move", object({{"layer", 1}, {"widget", found->id}, {"x", 300}}));
    ASSERT_EQ(r.warnings.size(), 1u);
    EXPECT_EQ(r.warnings[0].param, "x");
    (void)line;
}

// ---------------------------------------------------------------------------
// rollback of a script run (session level)
// ---------------------------------------------------------------------------

TEST_F(EditorCoreTest, RollbackScriptTakesBackEverythingAndKeepsTheHistoryWhole)
{
    const WidgetId button = newDfWithButton(); // entry 0
    Document& doc = *session->current();
    ASSERT_EQ(doc.history.size(), 1u);

    // a run that changes the document, then "fails"
    session->beginScript("x = 1", 1);
    ok("widget.add", object({{"layer", 1}, {"type", "A661_PANEL"}}));
    ok("param.set", object({{"layer", 1}, {"widget", button}, {"name", "LabelString"}, {"value", "X"}}));
    ok("layer.add", object({{"name", "Temp"}}));
    EXPECT_EQ(doc.history.size(), 1u); // nothing in the history yet
    EXPECT_EQ(session->appliedCommands(), (std::vector<std::string>{"widget.add", "param.set", "layer.add"}));
    const std::size_t restored = session->rollbackScript(1);
    EXPECT_EQ(restored, 1u);
    EXPECT_EQ(session->layer(1)->widgets.size(), 2u); // the panel of the layer and the button
    EXPECT_EQ(session->widget(1, button)->find("LabelString")->raw, "TEXT");
    EXPECT_EQ(session->layer(2), nullptr);
    EXPECT_EQ(doc.history.size(), 1u);
    EXPECT_FALSE(session->inScript());

    // a run with an undo inside: the redo branch comes back whole
    ok("widget.add", object({{"layer", 1}, {"type", "A661_PANEL"}})); // entry 1
    ASSERT_EQ(doc.history.size(), 2u);
    session->beginScript("y = 1", 2);
    ok("undo"); // back to entry 0
    ok("widget.add", object({{"layer", 1}, {"type", "A661_CHECK_BUTTON"}})); // entry 1 replaces the redo branch
    EXPECT_EQ(doc.history.size(), 2u);
    session->rollbackScript(2);
    ASSERT_EQ(doc.history.size(), 2u);
    EXPECT_EQ(doc.history.entries()[1].description.find("A661_PANEL") != std::string::npos, true);
    EXPECT_EQ(doc.history.position(), 2); // as before the run
    EXPECT_TRUE(session->widget(1, button) != nullptr);
    EXPECT_EQ(session->layer(1)->widgets.size(), 3u); // the panel of the layer, the button, the panel of entry 1
    EXPECT_FALSE(doc.history.canRedo());

    // the end of a good run commits one entry
    session->beginScript("z = 1", 3);
    ok("widget.add", object({{"layer", 1}, {"type", "A661_PANEL"}}));
    session->endScript();
    ASSERT_EQ(doc.history.size(), 3u);
    EXPECT_EQ(doc.history.entries()[2].run, 3);
    EXPECT_EQ(doc.history.entriesOfRun(3), (std::vector<std::ptrdiff_t>{2}));
}

// ---------------------------------------------------------------------------
// a parameter the widget type has not
// ---------------------------------------------------------------------------

TEST_F(EditorCoreTest, AMissingParameterNamesTheTypesThatHaveIt)
{
    definition.graphics.applyDefaults();
    ok("df.new");
    CommandResult r = ok("widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}}));
    const WidgetId button = static_cast<WidgetId>(at(r.value, "id").get<std::int64_t>());

    // a button has no ColorIndex: the answer names the types that have it and shows a call that works
    r = fail("param.set", object({{"layer", 1}, {"widget", button}, {"name", "ColorIndex"}, {"value", "red"}}), "NOT_FOUND");
    EXPECT_NE(r.message.find("A661_GP_RECTANGLE"), std::string::npos) << r.message;
    EXPECT_NE(r.hint.find("describe(\"A661_GP_RECTANGLE.ColorIndex\")"), std::string::npos) << r.hint;
    bool working = false;
    for (const Hint& n : r.next) {
        // no dead end: nothing sends back to the parameter of the button
        EXPECT_EQ(n.call.find("A661_PUSH_BUTTON.ColorIndex"), std::string::npos) << n.call;
        if (n.call.find("widget.add{type=\"A661_GP_RECTANGLE\"}") != std::string::npos) working = true;
    }
    EXPECT_TRUE(working) << r.next.size();
    EXPECT_EQ(session->widget(1, button)->find("ColorIndex"), nullptr); // nothing changed

    // the same answer from param.get, from the params of widget.add and from describe()
    r = fail("param.get", object({{"layer", 1}, {"widget", button}, {"name", "ColorIndex"}}), "NOT_FOUND");
    EXPECT_NE(r.hint.find("A661_GP_RECTANGLE"), std::string::npos) << r.hint;
    r = fail("widget.add", object({{"layer", 1}, {"type", "A661_PUSH_BUTTON"}, {"params", object({{"Font", "t1"}})}}), "NOT_FOUND");
    EXPECT_NE(r.message.find("A661_LABEL"), std::string::npos) << r.message;
    EXPECT_EQ(session->layer(1)->widgets.size(), 2u); // the panel of the layer and the button
    r = fail("describe", object({{"name", "A661_PUSH_BUTTON.ColorIndex"}}), "NOT_FOUND");
    EXPECT_NE(r.hint.find("A661_GP_RECTANGLE"), std::string::npos) << r.hint;
    EXPECT_NE(r.message.find("ColorIndex"), std::string::npos) << r.message;

    // a parameter nobody has: the parameters of the type are suggested, nothing about other types
    r = fail("param.set", object({{"layer", 1}, {"widget", button}, {"name", "LabelStrng"}, {"value", "x"}}), "NOT_FOUND");
    EXPECT_TRUE(contains(r.suggests, "LabelString")) << joinNames(r.suggests);
    EXPECT_EQ(r.message.find("параметр есть у"), std::string::npos) << r.message;

    // a parameter name without a widget type: described over the types that have it
    r = ok("describe", object({{"name", "StyleSet"}}));
    EXPECT_EQ(at(r.value, "kind"), "param");
    EXPECT_EQ(at(r.value, "name"), "StyleSet");
    EXPECT_TRUE(at(r.value, "widget_count").get<std::int64_t>() > 10);
    EXPECT_TRUE(at(r.value, "widgets").size() >= 2u);
    EXPECT_NE(r.message.find("StyleSet"), std::string::npos) << r.message;
    EXPECT_NE(stringOr(r.value, "example", "").find("param.set"), std::string::npos);
    EXPECT_EQ(r.next.size(), 2u);
    r = ok("describe", object({{"name", "ColorIndex"}}));
    EXPECT_EQ(at(r.value, "kind"), "param");
    EXPECT_NE(at(r.value, "table").get<std::string>().find("colors"), std::string::npos);
    EXPECT_EQ(r.next.size(), 3u);
    // the example shows a graphic primitive, not the first type of the standard (a symbol)
    EXPECT_NE(stringOr(r.value, "example", "").find("A661_GP_RECTANGLE"), std::string::npos) << stringOr(r.value, "example", "");
    EXPECT_EQ(at(r.value, "widget"), "A661_GP_RECTANGLE");
    // the names of commands, tables and widget types keep their meaning
    EXPECT_EQ(at(ok("describe", object({{"name", "colors"}})).value, "kind"), "table");
    EXPECT_EQ(at(ok("describe", object({{"name", "A661_PUSH_BUTTON"}})).value, "kind"), "widget");
    EXPECT_EQ(at(ok("describe", object({{"name", "param.set"}})).value, "kind"), "command");
}

TEST_F(EditorCoreTest, GraphicsTableExamplesUseAWidgetThatHasTheParameter)
{
    definition.graphics.applyDefaults();
    ok("df.new");
    // a new DF holds one panel: the example creates a widget that has the parameter
    CommandResult r = ok("describe", object({{"name", "colors.red"}}));
    std::string example = stringOr(r.value, "example", "");
    EXPECT_NE(example.find("widget.add{type=\"A661_GP_RECTANGLE\"}"), std::string::npos) << example;
    EXPECT_NE(example.find("value=\"red\""), std::string::npos) << example;
    EXPECT_EQ(r.next.front().call, example);
    EXPECT_EQ(at(r.value, "param"), "ColorIndex");
    // the call runs: a rectangle appears with the colour
    ok("widget.add", object({{"layer", 1}, {"type", "A661_GP_RECTANGLE"}}));
    r = ok("describe", object({{"name", "colors.blue"}}));
    example = stringOr(r.value, "example", "");
    EXPECT_NE(example.find("widget=" + std::to_string(session->layer(1)->widgets.back().id)), std::string::npos) << example;
    EXPECT_NE(example.find("value=\"blue\""), std::string::npos) << example;
    ASSERT_EQ(example, "param.set{widget=" + std::to_string(session->layer(1)->widgets.back().id) + ", name=\"ColorIndex\", value=\"blue\"}");
    ok("param.set", object({{"layer", 1}, {"widget", session->layer(1)->widgets.back().id}, {"name", "ColorIndex"}, {"value", "blue"}}));
    EXPECT_EQ(session->layer(1)->widgets.back().colorIndex(), 9);
    // fonts and line styles the same way
    r = ok("describe", object({{"name", "fonts"}}));
    EXPECT_NE(stringOr(r.value, "example", "").find("Font"), std::string::npos);
    // no widget parameter refers to the line styles (the catalogue has no LineStyleIndex): read only
    r = ok("describe", object({{"name", "line_styles"}}));
    EXPECT_EQ(stringOr(r.value, "example", "").find("param.set"), std::string::npos) << stringOr(r.value, "example", "");
    EXPECT_NE(stringOr(r.value, "example", "").find("line_styles"), std::string::npos);
    EXPECT_NE(r.next.front().why.find("по имени"), std::string::npos) << r.next.front().why;
    r = ok("graphics.fonts", object({{"name", "default"}}));
    std::string use;
    for (const Hint& n : r.next) {
        if (n.why == "использовать запись") use = n.call;
    }
    EXPECT_NE(use.find("value=\"default\""), std::string::npos) << use;
    EXPECT_NE(use.find("A661_LABEL"), std::string::npos) << use;
}
