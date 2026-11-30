#include <gtest/gtest.h>

#include <arinc661/core/config.h>
#include <arinc661/core/definition_loader.h>
#include <arinc661/core/model.h>
#include <arinc661/core/runtime.h>
#include <arinc661/core/widget_library.h>

#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

using namespace arinc661;

namespace {

const char* kSampleDf = R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE arinc661_1 SYSTEM "arinc661_1.dtd">
<arinc661_1>
   <model>
      <layer>
         <layer id="5" name="Test" width="10000" height="8000">
            <prop name="Context" value="2"/>
            <widget type="A661_PANEL_BASIC" id="1" name="Root">
               <prop name="Visible" value="A661_TRUE"/>
               <prop name="Enable" value="A661_TRUE"/>
               <prop name="PosX" value="0"/>
               <prop name="PosY" value="0"/>
               <prop name="Width" value="10000"/>
               <prop name="Height" value="8000"/>
               <prop name="BorderColor" value="white"/>
               <prop name="FillColor" value="#101820"/>
               <prop name="Filled" value="A661_TRUE"/>
               <widget type="A661_LABEL" id="10" name="Title">
                  <prop name="PosX" value="500"/>
                  <prop name="PosY" value="300"/>
                  <prop name="Width" value="5000"/>
                  <prop name="Height" value="600"/>
                  <prop name="A661_STRING" value="Hello"/>
                  <prop name="Color" value="3"/>
               </widget>
               <widget type="A661_PUSH_BUTTON" id="20">
                  <prop name="PosX" value="1000"/>
                  <prop name="PosY" value="2000"/>
                  <prop name="Width" value="2000"/>
                  <prop name="Height" value="800"/>
                  <prop name="A661_STRING" value="Press"/>
                  <prop name="Interactive" value="A661_TRUE"/>
               </widget>
            </widget>
         </layer>
      </layer>
   </model>
   <application>
      <df id="7"><layer id="5"/></df>
   </application>
</arinc661_1>
)";

fs::path writeTemp(const char* name, const char* content)
{
    const fs::path p = fs::temp_directory_path() / (std::string("arinc661-test-") + name + ".xml");
    std::ofstream out(p, std::ios::binary | std::ios::trunc);
    out << content;
    return p;
}

} // namespace

TEST(Types, ColorParsing)
{
    EXPECT_EQ(Color::parse("white"), Color::white);
    EXPECT_EQ(Color::parse("A661_COLOR_RED"), Color::red);
    EXPECT_EQ(Color::parse("#FF8000")->toHex(), "#FF8000");
    EXPECT_EQ(Color::parse("0x00FF00"), Color::green);
    EXPECT_EQ(Color::parse("not-a-color"), std::nullopt);
    EXPECT_EQ(Color::parse("3"), std::nullopt) << "bare indices are resolved by the loader";
    EXPECT_EQ(Color::fromArgb(Color::cyan.toArgb()), Color::cyan);
    EXPECT_EQ(toString(PropValue(true)), "A661_TRUE");
    EXPECT_EQ(toString(PropValue(std::int64_t{42})), "42");
}

TEST(Types, Helpers)
{
    EXPECT_EQ(parseBool("A661_FALSE"), false);
    EXPECT_EQ(parseBool("yes"), true);
    EXPECT_EQ(parseBool("maybe"), std::nullopt);
    EXPECT_EQ(parseInteger("0x1F"), std::int64_t{31});
    EXPECT_EQ(parseReal(" 2.5 "), 2.5);
    EXPECT_EQ(splitList("a | b||c"), (std::vector<std::string>{"a", "b", "", "c"}));
}

TEST(WidgetLibrary, Catalogue)
{
    const auto& lib = WidgetLibrary::standard();
    EXPECT_NE(lib.find("A661_PUSH_BUTTON"), nullptr);
    EXPECT_NE(lib.find("A661_PANEL_BASIC"), nullptr);
    EXPECT_EQ(lib.find("A661_NOPE"), nullptr);
    EXPECT_TRUE(lib.isContainer("A661_PANEL_BASIC"));
    EXPECT_FALSE(lib.isContainer("A661_LABEL"));

    const std::vector<ParamSpec> params = lib.paramsOf("A661_PUSH_BUTTON");
    // own parameters first, then the common ones
    EXPECT_EQ(params.front().name, "A661_STRING");
    EXPECT_NE(std::find_if(params.begin(), params.end(), [](const ParamSpec& p) { return p.name == "Visible"; }),
              params.end());

    const ParamSpec* width = lib.findParam("A661_PUSH_BUTTON", "SizeX");
    ASSERT_NE(width, nullptr);
    EXPECT_EQ(width->name, "Width");
    EXPECT_EQ(lib.findById("A661_PUSH_BUTTON", 0xA001)->name, "Visible");
    EXPECT_EQ(lib.findParam("A661_PUSH_BUTTON", "A661_EVENT")->event, true);
}

TEST(WidgetLibrary, Values)
{
    const auto& lib = WidgetLibrary::standard();
    const ParamSpec& alignment = *lib.findParam("A661_LABEL", "Alignment");
    EXPECT_EQ(parseValue(alignment, "A661_CENTER"), PropValue(std::int64_t{1}));
    EXPECT_EQ(parseValue(*lib.findParam("A661_LABEL", "Visible"), "A661_FALSE"), PropValue(false));

    const ParamSpec& color = *lib.findParam("A661_LABEL", "Color");
    std::vector<Color> palette{Color::black, Color::white, Color::red};
    EXPECT_EQ(parseValue(color, "2", &palette), PropValue(palette[2]));
    EXPECT_EQ(parseValue(color, "blue", &palette), PropValue(Color::blue));

    EXPECT_EQ(coerceValue(*lib.findParam("A661_LABEL", "Visible"), PropValue(std::int64_t{1})), PropValue(true));
    EXPECT_EQ(coerceValue(*lib.findParam("A661_LABEL", "Width"), PropValue(2.0)), PropValue(std::int64_t{2}));
    EXPECT_TRUE(std::holds_alternative<std::monostate>(coerceValue(color, PropValue(true))));

    EXPECT_EQ(toDfText(*lib.findParam("A661_LABEL", "Visible"), PropValue(false)), "A661_FALSE");
    EXPECT_EQ(toDfText(alignment, PropValue(std::int64_t{2})), "A661_RIGHT");
}

TEST(DefinitionLoader, LoadAndSave)
{
    const fs::path file = writeTemp("df", kSampleDf);
    CdsDefinition def;
    def.palette = CdsDefinition::defaultPalette();
    DefinitionLoader loader;
    LoadResult r = loader.loadDefinitionFile(file, def);
    ASSERT_TRUE(r.ok) << (r.errors.empty() ? std::string() : r.errors.front());
    ASSERT_EQ(def.layers.size(), 1u);
    const Layer& layer = def.layers[0];
    EXPECT_EQ(layer.id, 5u);
    EXPECT_EQ(layer.context, 2u);
    EXPECT_EQ(layer.appliId, 7u);
    EXPECT_EQ(layer.width, 10000);
    ASSERT_EQ(layer.widgets.size(), 1u);
    const Widget& root = layer.widgets[0];
    EXPECT_EQ(root.type, "A661_PANEL_BASIC");
    ASSERT_EQ(root.children.size(), 2u);
    const Widget* label = layer.findWidget(10);
    ASSERT_NE(label, nullptr);
    EXPECT_EQ(label->parent, &root);
    EXPECT_EQ(label->text("A661_STRING"), "Hello");
    EXPECT_EQ(label->color("Color", Color::black), def.defaultPalette()[3]);
    const Widget* button = layer.findWidget(20);
    ASSERT_NE(button, nullptr);
    EXPECT_EQ(button->width(), 2000);
    EXPECT_EQ(button->height(), 800);
    EXPECT_TRUE(button->isVisible());

    // round trip through the writer
    const std::string xml = loader.definitionToXml(def);
    EXPECT_NE(xml.find("A661_PUSH_BUTTON"), std::string::npos);
    const fs::path again = writeTemp("df-again", xml.c_str());
    CdsDefinition def2;
    def2.palette = CdsDefinition::defaultPalette();
    ASSERT_TRUE(loader.loadDefinitionFile(again, def2).ok);
    ASSERT_EQ(def2.layers.size(), 1u);
    EXPECT_EQ(def2.layers[0].findWidget(20)->text("A661_STRING"), "Press");
    EXPECT_EQ(def2.layers[0].findWidget(1)->color("FillColor", Color::black), Color::parse("#101820"));

    // malformed files are reported, not thrown
    const fs::path bad = writeTemp("bad", "<arinc661_1><model><layer id='x'/></model>");
    CdsDefinition def3;
    LoadResult rb = loader.loadDefinitionFile(bad, def3);
    EXPECT_FALSE(rb.ok);

    // factory helpers
    Widget w = loader.makeWidget("A661_SLIDER", 99, "s");
    EXPECT_EQ(w.width(), 0) << "library default";
    EXPECT_TRUE(w.setFromText("A661_VALUE", "17"));
    EXPECT_EQ(w.integer("A661_VALUE", -1), 17);
    EXPECT_FALSE(w.setFromText("Visible", "maybe"));
    Layer fresh = loader.makeLayer(1, "new");
    ASSERT_EQ(fresh.widgets.size(), 1u);
    EXPECT_EQ(fresh.widgets[0].width(), 10000);
    fs::remove(file);
    fs::remove(again);
    fs::remove(bad);
}

TEST(Protocol, RoundTrip)
{
    for (const proto::Endian e : {proto::Endian::Little, proto::Endian::Big}) {
        proto::MessageWriter w(e);
        w.beginBlock(static_cast<std::uint32_t>(proto::Command::WidgetParameter));
        w.address(5, 2);
        w.u32(20);
        w.u16(0xB001);
        w.u8(static_cast<std::uint8_t>(ParamType::String));
        w.string("Hi");
        w.endBlock();
        w.beginBlock(static_cast<std::uint32_t>(proto::Command::LayerVisible));
        w.address(5, 2);
        w.endBlock();
        const std::vector<std::byte> bytes = w.finish();

        EXPECT_EQ(bytes.size(), 10u + 8u + 4u + 4u + 4u + 2u + 1u + 2u + 2u + 8u + 8u);
        EXPECT_EQ(bytes[0], std::byte{'A'});
        EXPECT_EQ(bytes[9], static_cast<std::byte>(e));

        bool malformed = false;
        EXPECT_EQ(proto::messageLength(bytes, malformed), bytes.size());
        EXPECT_FALSE(malformed);

        proto::MessageReader reader(bytes);
        ASSERT_TRUE(reader.valid()) << reader.error();
        EXPECT_EQ(reader.endian(), e);
        proto::CommandBlock block;
        ASSERT_TRUE(reader.next(block));
        EXPECT_EQ(block.id, static_cast<std::uint32_t>(proto::Command::WidgetParameter));
        proto::ByteCursor c(block.data, e);
        const proto::LayerAddress a = c.address();
        EXPECT_EQ(a.layer, 5u);
        EXPECT_EQ(a.context, 2u);
        EXPECT_EQ(c.u32(), 20u);
        EXPECT_EQ(c.u16(), 0xB001);
        EXPECT_EQ(c.u8(), static_cast<std::uint8_t>(ParamType::String));
        EXPECT_EQ(c.value(ParamType::String), PropValue(std::string("Hi")));
        EXPECT_FALSE(c.failed());
        ASSERT_TRUE(reader.next(block));
        EXPECT_EQ(block.id, static_cast<std::uint32_t>(proto::Command::LayerVisible));
        EXPECT_FALSE(reader.next(block));
    }
}

TEST(Protocol, FramingAndErrors)
{
    const std::vector<std::byte> msg = proto::makeLayerCommandMessage(proto::Command::LayerHide, 3, 1);
    bool malformed = false;
    EXPECT_EQ(proto::messageLength(std::span<const std::byte>(msg).first(7), malformed), 0u);
    EXPECT_FALSE(malformed);
    EXPECT_EQ(proto::messageLength(msg, malformed), msg.size());
    std::vector<std::byte> garbage{std::byte{'X'}, std::byte{'6'}, std::byte{'6'}, std::byte{'1'}, std::byte{0},
                                   std::byte{0}, std::byte{0}, std::byte{99}};
    EXPECT_EQ(proto::messageLength(garbage, malformed), 0u);
    EXPECT_TRUE(malformed);

    proto::MessageReader shortReader(std::span<const std::byte>(msg).first(4));
    EXPECT_FALSE(shortReader.valid());
    proto::MessageReader longReader(msg);
    EXPECT_TRUE(longReader.valid());
    EXPECT_EQ(longReader.length(), msg.size());

    // truncated header-only message of 4 bytes is refused (length < header)
    std::vector<std::byte> bad = msg;
    bad[4] = std::byte{0};
    bad[5] = std::byte{0};
    bad[6] = std::byte{0};
    bad[7] = std::byte{4};
    proto::MessageReader badReader(bad);
    EXPECT_FALSE(badReader.valid());
}

TEST(Runtime, AppliesCommands)
{
    const fs::path file = writeTemp("rt", kSampleDf);
    CdsDefinition def;
    def.palette = CdsDefinition::defaultPalette();
    ASSERT_TRUE(DefinitionLoader().loadDefinitionFile(file, def).ok);
    CdsRuntime rt(def);
    for (auto& layer : def.layers) {
        layer.visible = false;
        layer.active = true;
    }

    int changes = 0;
    rt.onChanged = [&] { ++changes; };
    const std::uint64_t rev0 = rt.revision();

    // visibility
    std::vector<std::byte> reply = rt.applyMessage(proto::makeLayerCommandMessage(proto::Command::LayerVisible, 5, 2));
    EXPECT_TRUE(reply.empty()) << "no error report";
    EXPECT_TRUE(def.layers[0].visible);
    EXPECT_EQ(rt.setLayerActive(5, 2, true), true);
    EXPECT_EQ(rt.setLayerVisible(999, 2, true), false);

    // string parameter, little and big endian
    const ParamSpec* text = WidgetLibrary::standard().findParam("A661_PUSH_BUTTON", "A661_STRING");
    for (const proto::Endian e : {proto::Endian::Little, proto::Endian::Big}) {
        reply = rt.applyMessage(proto::makeWidgetParameterMessage(5, 2, 20, text->id, ParamType::String,
                                                                  PropValue(std::string("Stop")), e));
        EXPECT_TRUE(reply.empty());
    }
    EXPECT_EQ(def.layers[0].findWidget(20)->text("A661_STRING"), "Stop");

    // color parameter
    const ParamSpec* color = WidgetLibrary::standard().findParam("A661_PUSH_BUTTON", "Color");
    reply = rt.applyMessage(proto::makeWidgetParameterMessage(5, 2, 20, color->id, ParamType::Color,
                                                              PropValue(Color::red)));
    EXPECT_TRUE(reply.empty());
    EXPECT_EQ(def.layers[0].findWidget(20)->color("Color", Color::white), Color::red);
    EXPECT_GT(rt.revision(), rev0);
    EXPECT_GT(changes, 0);

    // errors: unknown layer, unknown widget, type mismatch, not runtime-settable, unused command
    const ParamSpec* posX = WidgetLibrary::standard().findParam("A661_PUSH_BUTTON", "PosX");
    struct Case {
        std::vector<std::byte> msg;
        proto::Command expected;
    };
    const std::vector<Case> cases = {
        {proto::makeWidgetParameterMessage(77, 2, 20, text->id, ParamType::String, PropValue(std::string("x"))),
         proto::Command::ErrLayerUnknown},
        {proto::makeWidgetParameterMessage(5, 2, 999, text->id, ParamType::String, PropValue(std::string("x"))),
         proto::Command::ErrWidgetUnknown},
        {proto::makeWidgetParameterMessage(5, 2, 20, text->id, ParamType::Long, PropValue(std::int64_t{3})),
         proto::Command::ErrParameterTypeMismatch},
        {proto::makeWidgetParameterMessage(5, 2, 20, posX->id, ParamType::Long, PropValue(std::int64_t{3})),
         proto::Command::ErrParameterUnknown},
        {proto::makeWidgetParameterMessage(5, 2, 20, 0x7FFF, ParamType::Long, PropValue(std::int64_t{3})),
         proto::Command::ErrParameterUnknown},
        {proto::makeLayerCommandMessage(static_cast<proto::Command>(0x12345678), 5, 2),
         proto::Command::ErrUnusedCommand},
    };
    for (const Case& c : cases) {
        reply = rt.applyMessage(c.msg);
        ASSERT_FALSE(reply.empty());
        proto::MessageReader reader(reply);
        ASSERT_TRUE(reader.valid());
        proto::CommandBlock block;
        ASSERT_TRUE(reader.next(block));
        EXPECT_EQ(block.id, static_cast<std::uint32_t>(c.expected));
        proto::ByteCursor cur(block.data, reader.endian());
        proto::MessageReader orig(c.msg);
        proto::CommandBlock original;
        orig.next(original);
        EXPECT_EQ(cur.u32(), original.id);
    }
    EXPECT_EQ(def.layers[0].findWidget(20)->text("A661_STRING"), "Stop") << "errors change nothing";

    // malformed message
    const std::vector<std::byte> junk{std::byte{'A'}, std::byte{'6'}, std::byte{'6'}, std::byte{'9'}, std::byte{0}};
    EXPECT_EQ(rt.applyMessage(junk).size(), 10u + 8u + 8u);

    // direct API + events
    Widget* button = def.layers[0].findWidget(20);
    std::string error;
    EXPECT_FALSE(rt.setParameter(def.layers[0], *button, "PosX", PropValue(std::int64_t{1}), &error));
    EXPECT_FALSE(error.empty());
    EXPECT_TRUE(rt.setParameter(def.layers[0], *button, "A661_STRING", PropValue(std::string("Again"))));
    EXPECT_EQ(button->text("A661_STRING"), "Again");

    rt.handlePointer(def.layers[0], *button, CdsRuntime::PointerAction::Down, 0, 0);
    EXPECT_TRUE(rt.isPressed(def.layers[0], 20));
    rt.handlePointer(def.layers[0], *button, CdsRuntime::PointerAction::Up, 0, 0);
    EXPECT_FALSE(rt.isPressed(def.layers[0], 20));
    ASSERT_TRUE(rt.hasNotifications());
    const std::vector<std::byte> events = rt.takeNotifications();
    EXPECT_FALSE(rt.hasNotifications());
    proto::MessageReader er(events);
    ASSERT_TRUE(er.valid());
    proto::CommandBlock b1;
    ASSERT_TRUE(er.next(b1));
    EXPECT_EQ(b1.id, static_cast<std::uint32_t>(proto::Command::NotifyWidgetEvent));
    proto::ByteCursor c1(b1.data, er.endian());
    EXPECT_EQ(c1.address().layer, 5u);
    EXPECT_EQ(c1.u32(), 20u);
    EXPECT_EQ(c1.u16(), WidgetLibrary::standard().findParam("A661_PUSH_BUTTON", "A661_EVENT")->id);
    EXPECT_EQ(c1.u8(), static_cast<std::uint8_t>(ParamType::UChar));
    EXPECT_EQ(c1.value(ParamType::UChar), PropValue(std::int64_t{1}));
    proto::CommandBlock b2;
    ASSERT_TRUE(er.next(b2));
    proto::ByteCursor c2(b2.data, er.endian());
    c2.address();
    c2.u32();
    c2.u16();
    c2.u8();
    EXPECT_EQ(c2.value(ParamType::UChar), PropValue(std::int64_t{2}));

    // hit testing: the button at 1000..3000 x 2000..2800 (children of root at 0,0)
    Layer& layer = def.layers[0];
    layer.visible = true;
    EXPECT_EQ(hitTest(layer, 1500, 2200), button);
    EXPECT_EQ(hitTest(layer, 500, 100), &layer.widgets[0]) << "the panel itself";
    EXPECT_EQ(hitTest(layer, 20000, 20000), nullptr);
    EXPECT_TRUE(isInteractiveWidget(*button));
    fs::remove(file);
}

TEST(Config, DefaultsAndParsing)
{
    const fs::path dir = fs::temp_directory_path() / "arinc661-test-config";
    fs::create_directories(dir);
    const fs::path df = dir / "layer.xml";
    { std::ofstream out(df, std::ios::binary); out << kSampleDf; }
    const fs::path cfg = dir / "server.toml";
    {
        std::ofstream out(cfg, std::ios::binary);
        out << R"(title = "T"
palette = ["#000000", "#111111"]
[network]
protocol = "udp"
host = "10.0.0.1"
port = 6000
outputPort = 6001
[display]
width = 800
height = 600
background = "#123456"
[[layer]]
id = 5
context = 2
x = 10
y = 20
width = 400
height = 300
[files]
definitions = ["layer.xml"]
)";
    }
    ConfigResult r;
    auto server = config::loadServer(cfg, r);
    ASSERT_TRUE(r.ok) << (r.errors.empty() ? std::string() : r.errors.front());
    ASSERT_TRUE(server.has_value());
    EXPECT_EQ(server->network.protocol, TransportProtocol::Udp);
    EXPECT_EQ(server->network.port, 6000);
    EXPECT_EQ(server->network.outputPort, 6001);
    EXPECT_EQ(server->displayWidth, 800);
    EXPECT_EQ(server->background, Color::parse("#123456"));
    ASSERT_EQ(server->layers.size(), 1u);
    EXPECT_EQ(server->layers[0].width, 400);
    EXPECT_EQ(server->files.definitions.size(), 1u);
    EXPECT_EQ(server->files.definitions[0].filename(), "layer.xml");
    const LayerPlacement p = placementFor(*server, 5, 2);
    EXPECT_EQ(p.x, 10);
    const LayerPlacement missing = placementFor(*server, 5, 1);
    EXPECT_EQ(missing.width, 800) << "fills the display";

    CdsDefinition def;
    ConfigResult r2;
    EXPECT_TRUE(config::loadFiles(server->files, def, r2));
    config::applyTables(server->fonts, server->palette, def);
    ASSERT_EQ(def.layers.size(), 1u);
    EXPECT_EQ(def.palette.size(), 2u);
    EXPECT_EQ(def.layers[0].findWidget(10)->color("Color", Color::black), Color::parse("#111111"))
        << "index 3 wraps around the 2-colour palette";

    ConfigResult r3;
    const fs::path bad = dir / "bad.toml";
    { std::ofstream out(bad, std::ios::binary); out << "[network\nport = "; }
    EXPECT_FALSE(config::loadServer(bad, r3).has_value());
    EXPECT_FALSE(r3.ok);
    fs::remove_all(dir);
}
