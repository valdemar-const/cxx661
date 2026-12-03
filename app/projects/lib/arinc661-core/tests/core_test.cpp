// Unit tests of arinc661-core: catalogue, protocol framing, loaders, the
// run-time and the configuration reader. The sample files of the reference
// toolkit are used when its distribution is found (CXX661_DISTRIB).
#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>

#include "arinc661/core/config.h"
#include "arinc661/core/definition_loader.h"
#include "arinc661/core/protocol.h"
#include "arinc661/core/runtime.h"
#include "arinc661/core/widget_catalog.h"

namespace fs = std::filesystem;

using namespace arinc661;
using catalog::ParamStructure;
using catalog::WireType;

namespace {

fs::path distrib()
{
    if (const char* env = std::getenv("CXX661_DISTRIB"); env != nullptr) return env;
    const char* home = std::getenv("HOME");
    if (home == nullptr) return {};
    const fs::path candidate = fs::path(home) / "toolchains/j661fx/bin/distrib";
    return fs::exists(candidate) ? candidate : fs::path{};
}

const std::string kSampleDf = R"(<?xml version="1.0" encoding="UTF-8"?>
<a661_df name="Test" library_version="0" supp_version="6">
  <model>
    <prop name="ApplicationId" value="1" />
  </model>
  <a661_layer name="Layer">
    <model>
      <prop name="LayerId" value="56" />
      <prop name="ContextNumber" value="0" />
      <prop name="Height" value="10000" />
      <prop name="Width" value="10000" />
    </model>
    <a661_widget name="Panel" type="A661_PANEL">
      <model>
        <prop name="WidgetIdent" value="1" />
        <prop name="Enable" value="A661_TRUE" />
        <prop name="Visible" value="A661_TRUE" />
        <prop name="PosX" value="0" />
        <prop name="PosY" value="0" />
        <prop name="SizeX" value="10000" />
        <prop name="SizeY" value="10000" />
        <prop name="StyleSet" value="1" />
      </model>
      <a661_widget name="Combo" type="A661_COMBO_BOX">
        <model>
          <prop name="WidgetIdent" value="2" />
          <prop name="Enable" value="A661_TRUE" />
          <prop name="Visible" value="A661_TRUE" />
          <prop name="PosX" value="3600" />
          <prop name="PosY" value="1600" />
          <prop name="SizeX" value="2500" />
          <prop name="SizeY" value="1000" />
          <prop name="MaxNumberOfEntries" value="10" />
          <prop name="NumberOfEntries" value="3" />
          <prop name="SelectedEntry" value="1" />
          <prop name="MaxStringLength" value="6" />
          <arrayprop name="EntryList">
            <entry value="ONE" />
            <entry value="TWO" />
            <entry value="THREE" />
          </arrayprop>
        </model>
      </a661_widget>
      <a661_widget name="Line" type="A661_GP_LINE">
        <model>
          <prop name="WidgetIdent" value="3" />
          <prop name="Visible" value="A661_TRUE" />
          <prop name="PosXStart" value="0" />
          <prop name="PosYStart" value="5000" />
          <prop name="PosXEnd" value="3500" />
          <prop name="PosYEnd" value="8500" />
          <prop name="ColorIndex" value="red" />
        </model>
      </a661_widget>
    </a661_widget>
  </a661_layer>
</a661_df>
)";

const std::string kGraphics = R"(<?xml version="1.0" encoding="UTF-8"?>
<graphicConfig version="1">
   <colors default="254">
      <color index="3" name="white"><colorPath r="255" g="255" b="255"/></color>
      <color index="4" name="red"><colorPath r="255" g="0" b="0"/></color>
   </colors>
   <fonts>
      <font index="30" name="default" />
   </fonts>
</graphicConfig>
)";

fs::path writeTemp(const fs::path& name, const std::string& content)
{
    const fs::path file = fs::temp_directory_path() / "cxx661-tests" / name;
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out << content;
    return file;
}

} // namespace

// --- catalogue -----------------------------------------------------------------

TEST(Catalog, StandardWidgetsHaveTheHexIdentifiersOfTheStandard)
{
    const WidgetCatalog& catalog = WidgetCatalog::forSupplement(6);
    const catalog::WidgetDef* panel = catalog.find("A661_PANEL");
    ASSERT_NE(panel, nullptr);
    EXPECT_EQ(panel->hexId, 0xA1F0);
    EXPECT_TRUE(panel->container);
    const catalog::ParamDef* visible = catalog.findParam("A661_PANEL", "Visible");
    ASSERT_NE(visible, nullptr);
    EXPECT_EQ(visible->hexId, 0xB530);
    EXPECT_TRUE(visible->runtime);
    EXPECT_EQ(visible->type, WireType::UChar);
    const catalog::ParamDef* label = catalog.findParam("A661_LABEL", "LabelString");
    ASSERT_NE(label, nullptr);
    EXPECT_STREQ(label->arincId, "A661_STRING");
    EXPECT_EQ(label->hexId, 0xB490);
    EXPECT_STREQ(label->maxLength, "_MAXSTRINGLENGTH");
    const catalog::MessageDef* posXY = catalog.findMessage("A661_PANEL", 0xB320);
    ASSERT_NE(posXY, nullptr);
    EXPECT_EQ(posXY->structure, ParamStructure::Byte8);
    EXPECT_EQ(posXY->partCount, 2);
    const catalog::EventDef* selection = catalog.findEvent("A661_PUSH_BUTTON", 0xE060);
    ASSERT_NE(selection, nullptr);
    EXPECT_STREQ(selection->arincId, "A661_EVT_SELECTION");
}

TEST(Catalog, SupplementFiltering)
{
    const WidgetCatalog& supp6 = WidgetCatalog::forSupplement(6);
    const WidgetCatalog& supp2 = WidgetCatalog::forSupplement(2);
    EXPECT_TRUE(supp6.exists("A661_MULTI_STATE_BUTTON"));
    EXPECT_EQ(supp6.find("A661_SIZE_TO_FIT_CONTAINER")->suppMin, 3);
    EXPECT_TRUE(supp2.exists("A661_SIZE_TO_FIT_CONTAINER")); // known to the standard
    EXPECT_FALSE(WidgetCatalog::inSupplement(2, 3, 255));
    // the parameters listed for supplement 2 exclude the supplement 3+ ones
    for (const catalog::ParamDef* def : supp2.params("A661_PANEL")) {
        EXPECT_FALSE(std::string(def->name) == "EntryValidation");
    }
}

TEST(Catalog, Values)
{
    const WidgetCatalog& catalog = WidgetCatalog::forSupplement(6);
    const catalog::ParamDef* alignment = catalog.findParam("A661_LABEL", "Alignment");
    ASSERT_NE(alignment, nullptr);
    const PropValue center = parseValue(*alignment, "A661_CENTER");
    EXPECT_EQ(*get_if<std::int64_t>(center), 0x15);
    EXPECT_EQ(toDfText(*alignment, center), "A661_CENTER");
    const catalog::ParamDef* color = catalog.findParam("A661_GP_LINE", "ColorIndex");
    ASSERT_NE(color, nullptr);
    GraphicsConfig graphics;
    graphics.applyDefaults();
    const PropValue red = parseValue(*color, "red", &graphics);
    EXPECT_EQ(*get_if<std::int64_t>(red), 4);
    const PropValue index = parseValue(*color, "4");
    EXPECT_EQ(*get_if<std::int64_t>(index), 4);
    EXPECT_TRUE(parseValue(*color, "notacolor").empty());
    const catalog::ParamDef* visible = catalog.findParam("A661_PANEL", "Visible");
    // booleans are enumerated uchars on the wire ("A661_TRUE" = 1)
    EXPECT_EQ(*get_if<std::int64_t>(parseValue(*visible, "A661_TRUE")), 1);
    EXPECT_EQ(toDfText(*visible, parseValue(*visible, "1")), "A661_TRUE");
}

// --- protocol -----------------------------------------------------------------------

TEST(Protocol, LayerBlockRoundTrip)
{
    proto::MessageWriter writer(proto::Endian::Big);
    writer.beginLayerBlock(56, 7);
    writer.beginCommand(proto::CmdUaRequest);
    writer.u16(proto::ReqLayerActive);
    writer.pad(2);
    writer.endCommand();
    writer.endLayerBlock();
    const auto bytes = writer.finish();

    // B0 | 38 | 00 07 | 00 00 00 10 | DA 01 | 00 08 | DA 01 | 00 00 | D0 00 00 00
    const std::uint8_t expected[] = {0xB0, 56, 0x00, 0x07, 0x00, 0x00, 0x00, 0x10, 0xCA, 0x03, 0x00, 0x08,
                                     0xDA, 0x01, 0x00, 0x00, 0xD0, 0x00, 0x00, 0x00};
    ASSERT_EQ(bytes.size(), sizeof(expected));
    for (std::size_t i = 0; i < sizeof(expected); ++i) EXPECT_EQ(bytes[i], expected[i]) << "byte " << i;

    proto::MessageReader reader(bytes, proto::Endian::Big);
    proto::LayerBlock block;
    ASSERT_TRUE(reader.next(block));
    EXPECT_EQ(block.layer, 56);
    EXPECT_EQ(block.context, 7);
    EXPECT_EQ(block.blockSize, 16);
    proto::Cursor cursor(block.commands, proto::Endian::Big);
    proto::CommandBlock command;
    std::string error;
    ASSERT_TRUE(proto::MessageReader::nextCommand(block, cursor, command, error)) << error;
    EXPECT_EQ(command.id, proto::CmdUaRequest);
    EXPECT_EQ(command.size, 8);
    EXPECT_EQ(command.content.size(), 4u);
    EXPECT_FALSE(proto::MessageReader::nextCommand(block, cursor, command, error));
    EXPECT_FALSE(reader.next(block));

    bool malformed = false;
    EXPECT_EQ(proto::MessageReader::blockSize(bytes, proto::Endian::Big, malformed), bytes.size());
    EXPECT_FALSE(malformed);
    EXPECT_EQ(proto::MessageReader::blockSize(std::span(bytes).first(6), proto::Endian::Big, malformed), 0u);
    EXPECT_FALSE(malformed);
}

TEST(Protocol, ParameterStructures)
{
    std::vector<PropValue> parts{PropValue(std::int64_t(1500))};
    std::vector<WireType> types{WireType::Long};
    proto::MessageWriter writer(proto::Endian::Big);
    writer.beginLayerBlock(1, 0);
    writer.beginCommand(proto::CmdSetParameter);
    writer.u16(51); // widget
    writer.pad(2);
    writer.u16(0xB300); // A661_POS_X
    ASSERT_TRUE(proto::writeStructure(writer, ParamStructure::Byte4, types, parts));
    writer.u16(0xB490); // A661_STRING
    std::vector<PropValue> text{PropValue(std::string("HI"))};
    std::vector<WireType> textTypes{WireType::String};
    ASSERT_TRUE(proto::writeStructure(writer, ParamStructure::String, textTypes, text));
    writer.endCommand();
    writer.endLayerBlock();
    const auto bytes = writer.finish();

    // command: id(2) size(2) widget(2) pad(2) param(2) pad(2) value(4) param(2) len(2) "HI" 0 pad(1) = 24
    proto::MessageReader reader(bytes, proto::Endian::Big);
    proto::LayerBlock block;
    ASSERT_TRUE(reader.next(block));
    proto::Cursor cursor(block.commands, proto::Endian::Big);
    proto::CommandBlock command;
    std::string error;
    ASSERT_TRUE(proto::MessageReader::nextCommand(block, cursor, command, error)) << error;
    EXPECT_EQ(command.size, 24);
    proto::Cursor content(command.content, proto::Endian::Big);
    EXPECT_EQ(content.u16(), 51);
    content.skip(2);
    EXPECT_EQ(content.u16(), 0xB300);
    std::vector<PropValue> values;
    ASSERT_TRUE(proto::readStructure(content, ParamStructure::Byte4, types, values));
    ASSERT_EQ(values.size(), 1u);
    EXPECT_EQ(*get_if<std::int64_t>(values[0]), 1500);
    EXPECT_EQ(content.u16(), 0xB490);
    values.clear();
    ASSERT_TRUE(proto::readStructure(content, ParamStructure::String, textTypes, values));
    ASSERT_EQ(values.size(), 1u);
    EXPECT_EQ(*get_if<std::string>(values[0]), "HI");
    EXPECT_EQ(content.left(), 0u);
}

// --- loaders ------------------------------------------------------------------------------

TEST(Loader, DefinitionFile)
{
    const WidgetCatalog& catalog = WidgetCatalog::forSupplement(6);
    CdsDefinition def;
    def.catalog = &catalog;
    DefinitionLoader loader(catalog);
    const fs::path graphics = writeTemp("DefGraphics.xml", kGraphics);
    ASSERT_TRUE(loader.loadGraphics(graphics, def).ok);
    const fs::path file = writeTemp("Test.xml", kSampleDf);
    const LoadResult result = loader.loadDefinitionFile(file, def);
    ASSERT_TRUE(result.ok) << (result.errors.empty() ? "" : result.errors.front());
    EXPECT_TRUE(result.warnings.empty()) << (result.warnings.empty() ? "" : result.warnings.front());
    ASSERT_EQ(def.layers.size(), 1u);
    const Layer& layer = def.layers.front();
    EXPECT_EQ(layer.id, 56u);
    EXPECT_EQ(layer.appliId, 1u);
    ASSERT_EQ(layer.widgets.size(), 1u);
    const Widget& panel = layer.widgets.front();
    EXPECT_EQ(panel.id, 1u);
    EXPECT_TRUE(panel.isVisible());
    ASSERT_EQ(panel.children.size(), 2u);
    const Widget& combo = panel.children[0];
    const Prop* entries = combo.find("EntryList");
    ASSERT_NE(entries, nullptr);
    const auto* strings = get_if<std::vector<std::string>>(entries->value);
    ASSERT_NE(strings, nullptr);
    ASSERT_EQ(strings->size(), 3u);
    EXPECT_EQ((*strings)[2], "THREE");
    const Widget& line = panel.children[1];
    EXPECT_EQ(*get_if<std::int64_t>(line.find("ColorIndex")->value), 4); // "red" = index 4 of the graphics file
    EXPECT_EQ(*get_if<std::int64_t>(line.find("PosXEnd")->value), 3500);

    // round trip through the writer
    const std::string xml = loader.definitionToXml({&layer});
    EXPECT_NE(xml.find("type=\"A661_COMBO_BOX\""), std::string::npos);
    EXPECT_NE(xml.find("<entry value=\"THREE\" />"), std::string::npos);
    const fs::path copy = writeTemp("Copy.xml", xml);
    CdsDefinition reloaded;
    reloaded.catalog = &catalog;
    reloaded.graphics = def.graphics;
    const LoadResult again = loader.loadDefinitionFile(copy, reloaded);
    ASSERT_TRUE(again.ok) << (again.errors.empty() ? "" : again.errors.front());
    ASSERT_EQ(reloaded.layers.size(), 1u);
    const Widget* againCombo = reloaded.layers.front().findWidget(2);
    ASSERT_NE(againCombo, nullptr);
    const auto* againStrings = get_if<std::vector<std::string>>(againCombo->find("EntryList")->value);
    ASSERT_NE(againStrings, nullptr);
    EXPECT_EQ(againStrings->size(), 3u);
}

TEST(Loader, ReferenceSampleFiles)
{
    const fs::path dir = distrib();
    if (dir.empty()) GTEST_SKIP() << "reference distribution not found";
    const WidgetCatalog& catalog = WidgetCatalog::forSupplement(6);
    CdsDefinition def;
    def.catalog = &catalog;
    DefinitionLoader loader(catalog);
    ASSERT_TRUE(loader.loadGraphics(dir / "config/DefGraphics.xml", def).ok);
    EXPECT_NE(def.graphics.findColor("darkGreen"), nullptr);
    EXPECT_EQ(def.graphics.findColor("darkGreen")->color.g, 153);
    ASSERT_TRUE(loader.loadPictures(dir / "config/DefPictures.xml", def).ok);
    EXPECT_EQ(def.pictures.size(), 4u); // Ball, Hand, Warning, Crocodile
    ASSERT_TRUE(loader.loadSymbols(dir / "sampleFiles/ARINC_SymbolsDef.xml", def).ok);
    EXPECT_GE(def.symbols.size(), 1u);
    int total = 0;
    for (const char* name : {"ARINC_WidgetSet1.xml", "ARINC_WidgetSet2.xml", "ARINC_WidgetSet3.xml", "ARINC_WidgetSet4.xml",
                             "ARINC_WidgetSet5.xml", "ARINC_Buttons.xml", "ARINC_Label.xml", "ARINC_Shapes.xml",
                             "ARINC_Combos.xml", "ARINC_Slider.xml", "ARINC_Symbols.xml", "ARINC_Pictures.xml"}) {
        const LoadResult result = loader.loadDefinitionFile(dir / "sampleFiles" / name, def);
        EXPECT_TRUE(result.ok) << name << ": " << (result.errors.empty() ? "" : result.errors.front());
        total += static_cast<int>(result.layers);
    }
    EXPECT_GT(total, 10);
    // the widget set of the default configuration: layer 56 with a panel, buttons and a combo box
    const Layer* layer = def.findLayer(56);
    ASSERT_NE(layer, nullptr);
    EXPECT_NE(layer->findWidget(51), nullptr);
    EXPECT_EQ(layer->findWidget(51)->type, "A661_PUSH_BUTTON");
    const Prop* entryList = layer->findWidget(2)->find("EntryList");
    ASSERT_NE(entryList, nullptr);
    const auto* strings = get_if<std::vector<std::string>>(entryList->value);
    ASSERT_NE(strings, nullptr);
    EXPECT_EQ(strings->size(), 5u);
}

TEST(Loader, CockpitConfiguration)
{
    const fs::path dir = distrib();
    if (dir.empty()) GTEST_SKIP() << "reference distribution not found";
    const WidgetCatalog& catalog = WidgetCatalog::forSupplement(6);
    DefinitionLoader loader(catalog);
    CockpitConfig cockpit;
    const LoadResult result = loader.loadCockpit(dir / "sampleFiles/simpleWindow.xml", cockpit);
    ASSERT_TRUE(result.ok);
    ASSERT_EQ(cockpit.definitionFiles.size(), 1u);
    EXPECT_EQ(cockpit.definitionFiles.front().string(), "ARINC_WidgetSet1.xml");
    ASSERT_EQ(cockpit.displays.size(), 1u);
    EXPECT_EQ(cockpit.displays.front().width, 10000);
    ASSERT_EQ(cockpit.displays.front().layouts.size(), 1u);
    ASSERT_EQ(cockpit.displays.front().layouts.front().windows.front().layers.front(), 56u);
}

// --- configuration ------------------------------------------------------------------------

TEST(Config, ReferenceProperties)
{
    const fs::path dir = distrib();
    if (dir.empty()) GTEST_SKIP() << "reference distribution not found";
    ConfigResult result;
    const auto server = config::loadServer(dir / "config/arincWindowClient1.properties", result);
    ASSERT_TRUE(server.has_value());
    for (const auto& e : result.errors) ADD_FAILURE() << e;
    EXPECT_EQ(server->common.supplement, 6);
    EXPECT_EQ(server->network.protocol, TransportProtocol::Udp);
    EXPECT_EQ(server->network.inputPort, 8080);
    EXPECT_EQ(server->network.outputPort, 8081);
    EXPECT_EQ(server->network.inputSize, 50000);
    EXPECT_TRUE(server->network.bigEndian);
    EXPECT_TRUE(server->menus);
    EXPECT_FALSE(server->computeLayerSize);
    EXPECT_EQ(server->windowManager, "windows");
    ASSERT_EQ(server->definitionFiles.size(), 1u);
    EXPECT_EQ(server->definitionFiles.front().filename().string(), "ARINC_WidgetSet1.xml");
    CdsDefinition def;
    config::loadDefinition(server->common, server->definitionFiles, def, result);
    for (const auto& e : result.errors) ADD_FAILURE() << e;
    EXPECT_NE(def.findLayer(56), nullptr);
}

TEST(Config, TomlAndPropertiesAreEquivalent)
{
    const fs::path properties = writeTemp("test.properties",
                                          "# comment\nsupplement=5\nserverInputPort: 9000\nnetwork.protocol=udp\n");
    const fs::path toml = writeTemp("test.toml", "supplement = 5\nserverInputPort = 9000\n[network]\nprotocol = \"udp\"\n");
    ConfigResult result;
    const auto a = config::loadServer(properties, result);
    ASSERT_TRUE(a.has_value());
    EXPECT_EQ(a->common.supplement, 5);
    EXPECT_EQ(a->network.inputPort, 9000);
    const auto b = config::loadServer(toml, result);
    ASSERT_TRUE(b.has_value());
    EXPECT_EQ(b->common.supplement, 5);
    EXPECT_EQ(b->network.inputPort, 9000);
}

// --- runtime --------------------------------------------------------------------------

struct RuntimeTest : testing::Test {
    void SetUp() override
    {
        catalog = &WidgetCatalog::forSupplement(6);
        def.catalog = catalog;
        DefinitionLoader loader(*catalog);
        const fs::path graphics = writeTemp("DefGraphics.xml", kGraphics);
        loader.loadGraphics(graphics, def);
        const fs::path file = writeTemp("Test.xml", kSampleDf);
        loader.loadDefinitionFile(file, def);
        def.fixParents();
        runtime = std::make_unique<CdsRuntime>(def);
    }

    const WidgetCatalog* catalog{};
    CdsDefinition def;
    std::unique_ptr<CdsRuntime> runtime;
};

TEST_F(RuntimeTest, SetParameterAppliesAndAnswersInRequestEndian)
{
    Layer& layer = *def.findLayer(56);
    proto::MessageWriter writer(proto::Endian::Big);
    writer.beginLayerBlock(56, 42);
    writer.beginCommand(proto::CmdSetParameter);
    writer.u16(2); // combo box
    writer.pad(2);
    writer.u16(0xB430); // A661_SELECTED_ENTRY (byte_2)
    writer.u16(2);
    writer.u16(0xB530); // A661_VISIBLE (byte_1)
    writer.pad(1);
    writer.u8(0);
    writer.endCommand();
    writer.endLayerBlock();
    ApplyStats stats;
    const auto reply = runtime->applyMessage(writer.finish(), stats);
    EXPECT_EQ(stats.blocks, 1u);
    EXPECT_EQ(stats.applied, 2u);
    EXPECT_EQ(stats.errors, 0u) << hexDump(reply);
    EXPECT_TRUE(reply.empty()) << hexDump(reply);
    EXPECT_EQ(layer.findWidget(2)->integer("SelectedEntry", 0), 2);
    EXPECT_FALSE(layer.findWidget(2)->isVisible());
    EXPECT_EQ(layer.findWidget(2)->find("Visible")->raw, "A661_FALSE"); // canonical text of the file
    EXPECT_EQ(layer.runtimeContext, 42u);
    // PosX of a combo box is a run-time parameter only from supplement 7
    const_cast<Widget*>(layer.findWidget(2))->setFromText("PosX", "1000", *catalog);
    EXPECT_EQ(layer.findWidget(2)->posX(), 1000);
}

TEST_F(RuntimeTest, UndefinedWidgetAndParameterAreReported)
{
    proto::MessageWriter writer(proto::Endian::Big);
    writer.beginLayerBlock(56, 0);
    writer.beginCommand(proto::CmdSetParameter);
    writer.u16(99);
    writer.pad(2);
    writer.u16(0xB530);
    writer.pad(1);
    writer.u8(1);
    writer.endCommand();
    writer.endLayerBlock();
    ApplyStats stats;
    const auto reply = runtime->applyMessage(writer.finish(), stats);
    EXPECT_EQ(stats.errors, 1u);
    // reply: layer block with A661_NOTIFY_EXCEPTION 0xF003 (set aborted)
    proto::MessageReader reader(reply, proto::Endian::Big);
    proto::LayerBlock block;
    ASSERT_TRUE(reader.next(block));
    EXPECT_EQ(block.layer, 56);
    proto::Cursor cursor(block.commands, proto::Endian::Big);
    proto::CommandBlock command;
    std::string error;
    ASSERT_TRUE(proto::MessageReader::nextCommand(block, cursor, command, error));
    EXPECT_EQ(command.id, proto::NotifyException);
    proto::Cursor content(command.content, proto::Endian::Big);
    EXPECT_EQ(content.u16(), 0xF003);
    // an unknown parameter of a known widget is an error too
    proto::MessageWriter second(proto::Endian::Little);
    second.beginLayerBlock(56, 0);
    second.beginCommand(proto::CmdSetParameter);
    second.u16(2);
    second.pad(2);
    second.u16(0xBEFF);
    second.pad(2);
    second.u32(1);
    second.endCommand();
    second.endLayerBlock();
    const auto reply2 = runtime->applyMessage(second.finish(), stats);
    EXPECT_EQ(stats.errors, 1u);
    EXPECT_FALSE(reply2.empty());
}

TEST_F(RuntimeTest, LayerRequestsProduceNotifications)
{
    proto::MessageWriter writer(proto::Endian::Big);
    writer.beginLayerBlock(56, 3);
    writer.beginCommand(proto::CmdUaRequest);
    writer.u16(proto::ReqLayerActive);
    writer.pad(2);
    writer.endCommand();
    writer.endLayerBlock();
    ApplyStats stats;
    const auto reply = runtime->applyMessage(writer.finish(), stats);
    EXPECT_EQ(stats.errors, 0u);
    EXPECT_TRUE(def.findLayer(56)->active);
    proto::MessageReader reader(reply, proto::Endian::Big);
    proto::LayerBlock block;
    ASSERT_TRUE(reader.next(block));
    EXPECT_EQ(block.context, 3);
    proto::Cursor cursor(block.commands, proto::Endian::Big);
    proto::CommandBlock command;
    std::string error;
    ASSERT_TRUE(proto::MessageReader::nextCommand(block, cursor, command, error));
    EXPECT_EQ(command.id, proto::NotifyLayerEvent);
    EXPECT_EQ(command.content[0], 0xDC);
    EXPECT_EQ(command.content[1], 0x02);
    // inactive: parameters are then refused
    proto::MessageWriter off(proto::Endian::Big);
    off.beginLayerBlock(56, 0);
    off.beginCommand(proto::CmdUaRequest);
    off.u16(proto::ReqLayerInactive);
    off.pad(2);
    off.endCommand();
    off.endLayerBlock();
    runtime->applyMessage(off.finish(), stats);
    EXPECT_FALSE(def.findLayer(56)->active);
}

TEST_F(RuntimeTest, WidgetEventsCarryTheEventStructure)
{
    Layer& layer = *def.findLayer(56);
    Widget* combo = layer.findWidget(2);
    runtime->selectEntry(layer, *combo, 2);
    EXPECT_TRUE(runtime->hasNotifications());
    const auto bytes = runtime->takeNotifications();
    proto::MessageReader reader(bytes, proto::Endian::Big);
    proto::LayerBlock block;
    ASSERT_TRUE(reader.next(block));
    proto::Cursor cursor(block.commands, proto::Endian::Big);
    proto::CommandBlock command;
    std::string error;
    ASSERT_TRUE(proto::MessageReader::nextCommand(block, cursor, command, error));
    EXPECT_EQ(command.id, proto::NotifyWidgetEvent);
    proto::Cursor content(command.content, proto::Endian::Big);
    EXPECT_EQ(content.u16(), 2); // widget
    content.skip(2); // origin
    EXPECT_EQ(content.u16(), 0xE050); // A661_EVT_SEL_ENTRY_CHANGE
    EXPECT_EQ(content.u16(), 2); // selected entry
    EXPECT_EQ(content.left(), 0u);
}

TEST_F(RuntimeTest, MalformedMessageIsReportedWithoutCrashing)
{
    const std::vector<std::uint8_t> garbage{0xB0, 56, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0};
    ApplyStats stats;
    const auto reply = runtime->applyMessage(garbage, stats);
    EXPECT_TRUE(reply.empty());
    EXPECT_EQ(stats.blocks, 0u);
}

TEST_F(RuntimeTest, HitTestPicksTheDeepestTopmostVisibleWidget)
{
    Layer& layer = def.layers.front();
    // a click on the combo box inside the panel hits the combo box, not its container
    const Widget* hit = hitTest(layer, 4000, 2000);
    ASSERT_NE(hit, nullptr);
    EXPECT_EQ(hit->id, 2u);
    // a click elsewhere in the panel hits the panel
    hit = hitTest(layer, 9000, 9000);
    ASSERT_NE(hit, nullptr);
    EXPECT_EQ(hit->id, 1u);
    // outside every widget: nothing
    EXPECT_EQ(hitTest(layer, 20000, 20000), nullptr);
    // a disabled widget is not hit by the runtime, but the editor can still pick it
    Widget* combo = layer.findWidget(2);
    ASSERT_NE(combo, nullptr);
    combo->set("Enable", PropValue(false), *catalog);
    EXPECT_EQ(hitTest(layer, 4000, 2000)->id, 1u);
    hit = hitTest(layer, 4000, 2000, false);
    ASSERT_NE(hit, nullptr);
    EXPECT_EQ(hit->id, 2u);
    // a hidden widget hides its children as well
    combo->set("Visible", PropValue(false), *catalog);
    EXPECT_EQ(hitTest(layer, 4000, 2000, false)->id, 1u);
}
