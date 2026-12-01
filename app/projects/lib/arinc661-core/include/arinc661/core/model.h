// In-memory model of an ARINC 661 cockpit display: the Definition Files
// (applications, layers with their widget trees), the symbol library, the
// picture table and the graphics configuration. This layer knows nothing
// about XML, sockets, OpenGL or wxWidgets.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include "arinc661/core/export.h"
#include "arinc661/core/graphics.h"
#include "arinc661/core/types.h"
#include "arinc661/core/widget_catalog.h"

namespace arinc661 {

/// One parameter of a widget/layer as read from a Definition File: the name,
/// the raw text and the parsed value (monostate when the parameter is unknown
/// to the catalogue or its text is malformed).
struct ARINC661_CORE_API Prop {
    std::string name;
    std::string raw;
    PropValue value;

    [[nodiscard]] bool is(std::string_view n) const { return name == n; }
    [[nodiscard]] bool hasValue() const { return !value.empty(); }
};

/// A widget of a layer. Container widgets own their children.
struct ARINC661_CORE_API Widget {
    WidgetId id{0};
    std::string type; // "A661_PANEL"
    std::string name;
    std::vector<Prop> props;
    std::vector<Widget> children;
    const Widget* parent{nullptr};
    /// Raw XML of elements the toolkit does not interpret (extensions), kept
    /// so the editor writes them back unchanged.
    std::vector<std::string> extraXml;
    /// Whether the widget was created by an operator action (interactive state).
    bool pressed{false};
    bool focused{false};

    [[nodiscard]] const Prop* find(std::string_view name) const;
    [[nodiscard]] Prop* find(std::string_view name);
    /// Sets (or appends) a property from its raw text; the value is parsed
    /// against the catalogue. Returns false when the text does not fit the
    /// parameter type (the property is then kept with a monostate value).
    bool setFromText(std::string_view name, std::string_view raw, const WidgetCatalog& catalog,
                     const GraphicsConfig* graphics = nullptr, std::string* error = nullptr);
    /// Sets (or appends) a property value; the raw text becomes the canonical text.
    void set(std::string_view name, const PropValue& value, const WidgetCatalog& catalog);

    // --- typed accessors (fall back to `fallback` when absent)
    [[nodiscard]] bool boolean(std::string_view name, bool fallback) const;
    [[nodiscard]] std::int64_t integer(std::string_view name, std::int64_t fallback) const;
    [[nodiscard]] double real(std::string_view name, double fallback) const;
    [[nodiscard]] std::string text(std::string_view name, std::string_view fallback = {}) const;

    // --- frequently used structural parameters
    [[nodiscard]] bool isVisible() const { return boolean("Visible", true); }
    [[nodiscard]] bool isEnabled() const { return boolean("Enable", true); }
    [[nodiscard]] std::int64_t posX() const { return integer("PosX", 0); }
    [[nodiscard]] std::int64_t posY() const { return integer("PosY", 0); }
    [[nodiscard]] std::int64_t sizeX() const { return integer("SizeX", 0); }
    [[nodiscard]] std::int64_t sizeY() const { return integer("SizeY", 0); }
    [[nodiscard]] std::int64_t styleSet() const { return integer("StyleSet", 0); }
    /// Colour index (ColorIndex), -1 when the widget has no colour parameter.
    [[nodiscard]] std::int64_t colorIndex() const { return integer("ColorIndex", -1); }
    [[nodiscard]] std::int64_t fontIndex() const { return integer("Font", -1); }
    /// Whether the widget occupies a rectangle (has PosX/PosY and SizeX/SizeY).
    [[nodiscard]] bool hasRect() const { return find("PosX") != nullptr && find("SizeX") != nullptr; }

    /// Depth-first search by widget identifier.
    [[nodiscard]] const Widget* findById(WidgetId widgetId) const;
    [[nodiscard]] Widget* findById(WidgetId widgetId);
    /// Calls `fn` for the widget and every descendant (pre-order). Stops when fn returns false.
    void walk(const std::function<bool(const Widget&)>& fn) const;
    /// Whether any ancestor hides the widget (invisible or disabled parent).
    [[nodiscard]] bool effectivelyVisible() const;
    /// Wires the parent pointers of the subtree (call after moving a tree).
    void fixParents(Widget* parent);
    /// Path of widget identifiers from the layer root (for the tree panels).
    [[nodiscard]] std::string path() const;
};

/// A layer: one display page, owned by one User Application.
struct ARINC661_CORE_API Layer {
    LayerId id{0};
    std::string name;
    ContextId context{0};
    AppliId appliId{0};
    std::int64_t width{10000};
    std::int64_t height{10000};
    std::vector<Prop> props;
    std::vector<Widget> widgets;
    std::filesystem::path file; // Definition File the layer came from
    std::string dfName;         // name of that Definition File ("WidgetSet1")
    // run-time state driven by UA requests
    bool visible{true};
    bool active{true};
    /// Last context number received from the UA (echoed back in events).
    ContextId runtimeContext{0};
    std::int64_t focusWidget{0};

    [[nodiscard]] const Prop* find(std::string_view name) const;
    [[nodiscard]] Prop* find(std::string_view name);
    [[nodiscard]] const Widget* findWidget(WidgetId widgetId) const;
    [[nodiscard]] Widget* findWidget(WidgetId widgetId);
    void fixParents();
    /// Calls `fn` for every widget of the layer (pre-order).
    void walkWidgets(const std::function<bool(Widget&)>& fn) const;
};

/// One drawing instruction of a vector symbol.
struct ARINC661_CORE_API SymbolCommand {
    std::string type; // "A661_SYMBOL_DEFN_LINE" ...
    std::string name;
    std::vector<Prop> props;
    [[nodiscard]] const Prop* find(std::string_view name) const;
};

struct ARINC661_CORE_API Symbol {
    std::string name;
    SymbolId id{0};
    std::vector<SymbolCommand> standard;  // <stdrepr>
    std::vector<SymbolCommand> focus;     // <focusrepr>
    std::vector<SymbolCommand> highlight; // <highlightrepr>
};

struct ARINC661_CORE_API Picture {
    std::string name;
    PictureId id{0};
    std::filesystem::path path; // resolved against the pictures file directory
    std::string size;           // "stretched", "proportionate" or ""
};

/// A window of the cockpit configuration (server.windows): where a layer
/// is shown on a display.
struct ARINC661_CORE_API WindowLayout {
    std::string name;
    int x{0};
    int y{0};
    int width{10000};
    int height{10000};
    std::vector<LayerId> layers;
};

struct ARINC661_CORE_API Layout {
    std::string name;
    int id{1};
    std::vector<WindowLayout> windows;
};

struct ARINC661_CORE_API DisplayDef {
    int id{1};
    std::string name;
    int width{10000};
    int height{10000};
    int defaultLayout{1};
    std::vector<Layout> layouts;
};

/// Everything a CDS (or a UA test tool) knows about a configuration: the
/// layers of all Definition Files plus the shared tables.
struct ARINC661_CORE_API CdsDefinition {
    const WidgetCatalog* catalog{nullptr};
    int supplement{6};
    std::vector<Layer> layers;
    std::vector<Symbol> symbols;
    std::vector<Picture> pictures;
    GraphicsConfig graphics;
    std::vector<DisplayDef> displays;
    Color background{Color::black};

    [[nodiscard]] const WidgetCatalog& widgets() const;
    [[nodiscard]] const Layer* findLayer(LayerId layerId) const;
    [[nodiscard]] Layer* findLayer(LayerId layerId);
    [[nodiscard]] const Symbol* findSymbol(std::string_view name) const;
    [[nodiscard]] const Symbol* findSymbol(SymbolId id) const;
    [[nodiscard]] const Picture* findPicture(PictureId id) const;
    [[nodiscard]] const Picture* findPicture(std::string_view name) const;
    /// Resolves the PictureReference (index or name) of a widget to a picture.
    [[nodiscard]] const Picture* pictureFor(const Widget& widget) const;
    /// Resolves the SymbolReference (index or name) of a widget to a symbol.
    [[nodiscard]] const Symbol* symbolFor(const Widget& widget) const;

    void fixParents();
    /// Re-parses every property of every layer/widget (after the graphics tables changed).
    void reparseAll();

    /// Creates a layer with a panel filling it (new Definition File).
    static Layer makeLayer(const WidgetCatalog& catalog, LayerId id, std::string name, AppliId appliId);
};

/// Identifies a widget for the runtime, the renderer and the editor.
struct WidgetRef {
    Layer* layer{nullptr};
    Widget* widget{nullptr};

    [[nodiscard]] explicit operator bool() const { return layer != nullptr && widget != nullptr; }
};

/// New widget of `type` with the given identifier and name; the mandatory
/// parameters (Visible, Enable, positions, sizes, strings) get sensible defaults.
ARINC661_CORE_API Widget makeWidget(const WidgetCatalog& catalog, std::string_view type, WidgetId id,
                                    std::string name);

/// Whether the widget reacts to pointer input (interactive widgets).
[[nodiscard]] ARINC661_CORE_API bool isInteractiveWidget(const Widget& widget);
/// Whether the widget is an interactive control that reports events on click.
[[nodiscard]] ARINC661_CORE_API bool isButtonLike(const Widget& widget);

/// Width/height a widget occupies on the display: SizeX/SizeY when positive,
/// otherwise a sensible size by widget type (hit-testing, drawing).
struct ARINC661_CORE_API Extent {
    std::int64_t w{0};
    std::int64_t h{0};
};
[[nodiscard]] ARINC661_CORE_API Extent effectiveExtent(const Widget& widget);

} // namespace arinc661
