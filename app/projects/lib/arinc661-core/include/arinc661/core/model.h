// In-memory model of an ARINC 661 cockpit display: layers with their widget
// trees, the symbol library, the picture and font tables and the colour
// palette. This layer knows nothing about XML, sockets, OpenGL or wxWidgets.
#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "arinc661/core/export.h"
#include "arinc661/core/types.h"

namespace arinc661 {

/// One parameter of a widget/layer as read from a Definition File: the raw
/// text and its parsed value.
struct Prop {
    std::string name;
    std::string raw;
    PropValue value;

    [[nodiscard]] bool is(std::string_view n) const { return name == n; }
};

/// A widget of a layer. Container widgets own their children.
struct ARINC661_CORE_API Widget {
    WidgetId id{0};
    std::string type;
    std::string name;
    std::vector<Prop> props;
    std::vector<Widget> children;
    const Widget* parent{nullptr};

    [[nodiscard]] const Prop* find(std::string_view name) const;
    [[nodiscard]] Prop* find(std::string_view name);
    /// Sets (or appends) a property from its raw text; the value is parsed
    /// against the library specification (decimal colour indices are resolved
    /// through `palette` when given). Returns false when the text does not fit
    /// the parameter type (the property is then left unchanged).
    bool setFromText(std::string_view name, std::string_view raw,
                     const std::vector<Color>* palette = nullptr, std::string* error = nullptr);
    void set(std::string_view name, const PropValue& value);

    // --- typed accessors (fall back to the library default, then to `fallback`)
    [[nodiscard]] bool boolean(std::string_view name, bool fallback) const;
    [[nodiscard]] std::int64_t integer(std::string_view name, std::int64_t fallback) const;
    [[nodiscard]] double real(std::string_view name, double fallback) const;
    [[nodiscard]] std::string text(std::string_view name, std::string_view fallback = {}) const;
    [[nodiscard]] Color color(std::string_view name, const Color& fallback) const;

    // --- frequently used structural parameters
    [[nodiscard]] bool isVisible() const { return boolean("Visible", true); }
    [[nodiscard]] bool isEnabled() const { return boolean("Enable", true); }
    [[nodiscard]] std::int64_t posX() const { return integer("PosX", 0); }
    [[nodiscard]] std::int64_t posY() const { return integer("PosY", 0); }
    /// Width or SizeX, whichever the widget declares.
    [[nodiscard]] std::int64_t width(std::int64_t fallback = 0) const;
    /// Height or SizeY, whichever the widget declares.
    [[nodiscard]] std::int64_t height(std::int64_t fallback = 0) const;
    /// StyleSet (0 when absent).
    [[nodiscard]] std::int64_t styleSet() const { return integer("StyleSet", 0); }
    /// RotationAngle in degrees (0 when absent).
    [[nodiscard]] double rotation() const { return real("RotationAngle", 0.0); }

    /// Depth-first search by widget identifier.
    [[nodiscard]] const Widget* findById(WidgetId widgetId) const;
    [[nodiscard]] Widget* findById(WidgetId widgetId);
    /// Calls `fn` for the widget and every descendant (pre-order). Stops when fn returns false.
    void walk(const std::function<bool(const Widget&)>& fn) const;
    /// Whether any ancestor hides the widget (invisible or disabled parent).
    [[nodiscard]] bool effectivelyVisible() const;

    /// Wires the parent pointers of the subtree (call after moving a tree).
    void fixParents(Widget* parent);
};

/// A layer: one display page of the cockpit, owned by one User Application.
struct ARINC661_CORE_API Layer {
    LayerId id{0};
    std::string name;
    ContextId context{1};
    AppliId appliId{0};
    std::int64_t width{10000};
    std::int64_t height{10000};
    std::vector<Prop> props;
    std::vector<Widget> widgets;

    // runtime state driven by layer commands
    bool visible{true};
    bool active{true};

    [[nodiscard]] const Prop* find(std::string_view name) const;
    [[nodiscard]] Prop* find(std::string_view name);
    [[nodiscard]] const Widget* findWidget(WidgetId widgetId) const;
    [[nodiscard]] Widget* findWidget(WidgetId widgetId);
    void fixParents();
};

/// One drawing instruction of a vector symbol.
struct SymbolCommand {
    std::string type; // line, arc, arcCircle, rectangle, triangle, polygon, circle, text, picture
    std::vector<Prop> props;
    [[nodiscard]] const Prop* find(std::string_view name) const;
};

struct Symbol {
    std::string name;
    SymbolId id{0};
    std::vector<SymbolCommand> commands;
};

struct Picture {
    std::string name;
    int index{0};
    std::filesystem::path path; // resolved against the pictures directory
};

struct FontDef {
    int index{0};
    std::string family;
    int size{0}; // points; 0 = platform default
    bool bold{false};
    bool italic{false};
};

/// Everything a CDS (or a UA test tool) knows about a configuration: the
/// layers of all Definition Files plus the shared tables.
struct ARINC661_CORE_API CdsDefinition {
    std::vector<Layer> layers;
    std::vector<Symbol> symbols;
    std::vector<Picture> pictures;
    std::vector<FontDef> fonts;
    std::vector<Color> palette; // index 0 = palette[0]

    [[nodiscard]] const Layer* findLayer(LayerId layerId, ContextId context = 1) const;
    [[nodiscard]] Layer* findLayer(LayerId layerId, ContextId context = 1);
    [[nodiscard]] const Symbol* findSymbol(std::string_view name) const;
    [[nodiscard]] const Picture* findPicture(int index) const;
    [[nodiscard]] const Picture* findPicture(std::string_view name) const;
    [[nodiscard]] const FontDef* font(int index) const;
    /// Palette colour by index; falls back to ARINC 661's default palette,
    /// then to white.
    [[nodiscard]] Color color(int index) const;

    void fixParents();
    /// Re-parses every property of every layer/widget (after the palette changed).
    void reparseAll();

    /// The 16 standard ARINC 661 colours (index 0..15).
    static const std::vector<Color>& defaultPalette();
};

/// Identifies a widget for the runtime, the renderer and the editor.
struct WidgetRef {
    Layer* layer{nullptr};
    Widget* widget{nullptr};

    [[nodiscard]] explicit operator bool() const { return layer != nullptr && widget != nullptr; }
};

} // namespace arinc661
