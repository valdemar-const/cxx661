#include "arinc661/core/widget_library.h"

#include <algorithm>
#include <unordered_map>

#include "arinc661/core/logging.h"

namespace arinc661 {

namespace {

using PT = ParamType; // short alias, keeps the catalogue readable
using Enums = std::vector<std::string>;

ParamSpec p(std::string name, std::string arincName, ParamType type, bool runtime, bool event,
            std::string def = {}, Enums enums = {}, std::string description = {})
{
    ParamSpec s;
    s.name = std::move(name);
    s.arincName = std::move(arincName);
    s.type = type;
    s.runtime = runtime;
    s.event = event;
    s.defaultValue = std::move(def);
    s.enumerators = std::move(enums);
    s.description = std::move(description);
    return s;
}

WidgetSpec w(std::string type, std::string parent, bool concrete, bool container, std::string description,
             std::vector<ParamSpec> params)
{
    WidgetSpec s;
    s.type = std::move(type);
    s.parent = std::move(parent);
    s.concrete = concrete;
    s.container = container;
    s.description = std::move(description);
    s.params = std::move(params);
    return s;
}

const Enums kBool = {"A661_TRUE", "A661_FALSE"};
const Enums kAlignment = {"A661_LEFT", "A661_CENTER", "A661_RIGHT"};
const Enums kRotation = {"A661_ROTATION_0", "A661_ROTATION_90", "A661_ROTATION_180", "A661_ROTATION_270"};
const Enums kOrientation = {"A661_HORIZONTAL", "A661_VERTICAL"};
const Enums kMinMax = {"A661_NONE", "A661_MIN", "A661_MAX", "A661_BOTH"};
const Enums kTabPosition = {"A661_TOP", "A661_BOTTOM", "A661_LEFT", "A661_RIGHT"};
const Enums kBorderType = {"A661_NONE", "A661_BORDER", "A661_ROUNDED"};
const Enums kButtonEvent = {"A661_EVT_PUSH_BUTTON_PRESS", "A661_EVT_PUSH_BUTTON_RELEASE"};

/// Event enumerators carry their own values instead of their position.
std::optional<std::int64_t> eventValue(std::string_view name)
{
    if (name.ends_with("_PRESS")) return 1;
    if (name.ends_with("_RELEASE")) return 2;
    return std::nullopt;
}

std::vector<WidgetSpec> standardSpecs()
{
    std::vector<ParamSpec> base;
    // Common parameters: identifiers are shared by every widget type.
    base.push_back(p("Visible", "A661_VISIBLE", PT::Bool, true, false, "A661_TRUE", kBool));
    base.push_back(p("Enable", "A661_ENABLE", PT::Bool, true, false, "A661_TRUE", kBool));
    base.push_back(p("PosX", "A661_POS_X", PT::Long, false, false, "0"));
    base.push_back(p("PosY", "A661_POS_Y", PT::Long, false, false, "0"));
    base.push_back(p("Width", "A661_WIDTH", PT::Long, false, false, "0"));
    base.push_back(p("Height", "A661_HEIGHT", PT::Long, false, false, "0"));
    base.push_back(p("StyleSet", "A661_STYLE_SET", PT::Short, true, false, "0"));
    base.push_back(p("Anonymous", "A661_ANONYMOUS", PT::Bool, false, false, "A661_FALSE", kBool));
    base.push_back(p("Interactive", "A661_INTERACTIVE", PT::Bool, false, false, "A661_FALSE", kBool));
    base.push_back(p("NextTabWidget", "A661_NEXT_TAB_WIDGET", PT::UShort, true, false, "0"));
    base.push_back(p("RotationAngle", "A661_ROTATION_ANGLE", PT::Long, true, false, "0"));

    std::vector<ParamSpec> panel;
    panel.push_back(p("BorderColor", "A661_BORDER_COLOR", PT::Color, true, false, "white"));
    panel.push_back(p("FillColor", "A661_FILL_COLOR", PT::Color, true, false, "grey"));
    panel.push_back(p("BorderType", "A661_BORDER_TYPE", PT::UChar, true, false, "A661_BORDER", kBorderType));
    panel.push_back(p("Filled", "A661_FILLED", PT::Bool, true, false, "A661_TRUE", kBool));
    panel.push_back(p("Transparent", "A661_TRANSPARENT", PT::Bool, false, false, "A661_FALSE", kBool));

    std::vector<ParamSpec> graphic;
    graphic.push_back(p("Color", "A661_COLOR", PT::Color, true, false, "white"));

    std::vector<ParamSpec> filled;
    filled.push_back(p("Filled", "A661_FILLED", PT::Bool, true, false, "A661_FALSE", kBool));
    filled.push_back(p("FillColor", "A661_FILL_COLOR", PT::Color, true, false, "grey"));

    std::vector<ParamSpec> box; // bounding box of a graphic primitive
    box.push_back(p("StartX", "A661_START_X", PT::Long, true, false, "0"));
    box.push_back(p("StartY", "A661_START_Y", PT::Long, true, false, "0"));
    box.push_back(p("EndX", "A661_END_X", PT::Long, true, false, "1000"));
    box.push_back(p("EndY", "A661_END_Y", PT::Long, true, false, "1000"));

    auto concat = [](std::vector<ParamSpec> a, const std::vector<ParamSpec>& b) {
        a.insert(a.end(), b.begin(), b.end());
        return a;
    };

    auto labelled = [&](std::string defaultText) {
        // label-like widgets: text, colour, font, alignment, text rotation
        std::vector<ParamSpec> v;
        v.push_back(p("A661_STRING", "A661_STRING", PT::String, true, false, std::move(defaultText)));
        v.push_back(p("Color", "A661_COLOR", PT::Color, true, false, "white"));
        v.push_back(p("Font", "A661_FONT", PT::Font, false, false, "0"));
        v.push_back(p("Alignment", "A661_ALIGNMENT", PT::UChar, true, false, "A661_LEFT", kAlignment));
        v.push_back(p("TextRotation", "A661_TEXT_ROTATION", PT::UChar, true, false, "A661_ROTATION_0",
                      kRotation));
        return v;
    };

    std::vector<ParamSpec> slider;
    slider.push_back(p("A661_VALUE", "A661_VALUE", PT::Long, true, true, "0"));
    slider.push_back(p("A661_SIZE", "A661_SIZE", PT::UShort, true, false, "1000"));
    slider.push_back(p("A661_MIN_VALUE", "A661_MIN_VALUE", PT::Long, false, false, "0"));
    slider.push_back(p("A661_MAX_VALUE", "A661_MAX_VALUE", PT::Long, false, false, "10000"));
    slider.push_back(p("A661_ORIENTATION", "A661_ORIENTATION", PT::UChar, false, false, "A661_HORIZONTAL",
                       kOrientation));
    slider.push_back(p("Color", "A661_COLOR", PT::Color, true, false, "white"));

    auto arc = [&]() {
        std::vector<ParamSpec> v = box;
        v.push_back(p("StartAngle", "A661_START_ANGLE", PT::UShort, true, false, "0"));
        v.push_back(p("EndAngle", "A661_END_ANGLE", PT::UShort, true, false, "90"));
        v.push_back(p("ClosedArc", "A661_CLOSED_ARC", PT::Bool, true, false, "A661_FALSE", kBool));
        return concat(std::move(v), filled);
    };

    std::vector<WidgetSpec> s;
    auto map = [&](std::string type, std::string desc) {
        return w(std::move(type), "A661_WIDGET", true, false, std::move(desc),
                 {p("MapFormat", "A661_MAP_FORMAT", PT::UChar, true, false, "0")});
    };
    // --- abstract nodes -----------------------------------------------------
    s.push_back(w("A661_WIDGET", "", false, true, "Abstract base of every widget", base));
    s.push_back(w("A661_PANEL", "A661_WIDGET", false, true, "Abstract panel (border, fill)", panel));
    s.push_back(w("A661_GRAPHIC", "A661_WIDGET", false, false, "Abstract graphic primitive", graphic));
    // --- containers ---------------------------------------------------------
    s.push_back(w("A661_PANEL_BASIC", "A661_PANEL", true, true, "Basic panel", {}));
    s.push_back(w("A661_PANEL_GENERIC", "A661_PANEL", true, true, "Generic panel with a title",
                  {p("Title", "A661_TITLE", PT::String, true, false, "")}));
    s.push_back(w("A661_BASIC_CONTAINER", "A661_PANEL", true, true, "Container without decoration", {}));
    s.push_back(w("A661_TABULATED_PANEL_GROUP", "A661_PANEL", true, true, "Tabbed panel group",
                  {p("TabbedPanelsNumber", "A661_NB_TABS", PT::UShort, true, false, "1"),
                   p("Titles", "A661_TITLES", PT::String, true, false, "Tab 1"),
                   p("SelectedTab", "A661_SELECTED_TAB", PT::UShort, true, true, "0"),
                   p("TabPosition", "A661_TAB_POSITION", PT::UChar, true, false, "A661_TOP", kTabPosition)}));
    s.push_back(w("A661_RADIO_BOX", "A661_PANEL", true, true, "Container of radio buttons",
                  {p("Title", "A661_TITLE", PT::String, true, false, "")}));
    s.push_back(w("A661_MAPHORZ_CONTAINER", "A661_PANEL", true, true, "Horizontal map container", {}));
    s.push_back(w("A661_MAPVERT_CONTAINER", "A661_PANEL", true, true, "Vertical map container", {}));
    // --- display widgets ----------------------------------------------------
    s.push_back(w("A661_LABEL", "A661_WIDGET", true, false, "Non-interactive text", labelled("Label")));
    s.push_back(w("A661_MUTABLE_SYMBOL", "A661_WIDGET", true, false, "Widget showing one of the library symbols",
                  {p("VisibleSymbol", "A661_VISIBLE_SYMBOL", PT::String, true, false, ""),
                   p("KeepSymbol", "A661_KEEP_SYMBOL", PT::Bool, true, false, "A661_FALSE", kBool),
                   p("Color", "A661_COLOR", PT::Color, true, false, "white"),
                   p("Font", "A661_FONT", PT::Font, false, false, "0")}));
    s.push_back(w("A661_PICTURE", "A661_WIDGET", true, false, "Raster picture of the picture library",
                  {p("PictureIndex", "A661_PICTURE_INDEX", PT::Short, true, false, "0"),
                   p("PictureName", "A661_PICTURE_NAME", PT::String, true, false, "")}));
    // --- interactive widgets ------------------------------------------------
    s.push_back(w("A661_PUSH_BUTTON", "A661_WIDGET", true, false, "Push button",
                  concat(labelled("Button"),
                         {p("A661_EVENT", "A661_EVENT", PT::UChar, false, true, "A661_EVT_PUSH_BUTTON_RELEASE",
                            kButtonEvent, "Event reported to the UA: press or release")})));
    s.push_back(w("A661_TOGGLE_BUTTON", "A661_WIDGET", true, false, "Two-state button",
                  concat(labelled("Toggle"),
                         {p("A661_STATE", "A661_STATE", PT::Bool, true, true, "A661_FALSE", kBool)})));
    s.push_back(w("A661_CHECK_BOX", "A661_WIDGET", true, false, "Check box",
                  concat(labelled("Check"),
                         {p("A661_STATE", "A661_STATE", PT::Bool, true, true, "A661_FALSE", kBool)})));
    s.push_back(w("A661_RADIO_BUTTON", "A661_WIDGET", true, false, "Radio button",
                  concat(labelled("Radio"),
                         {p("A661_STATE", "A661_STATE", PT::Bool, true, true, "A661_FALSE", kBool)})));
    s.push_back(w("A661_EDIT_BOX_NUMERIC", "A661_WIDGET", true, false, "Numeric edit box",
                  {p("A661_VALUE", "A661_VALUE", PT::String, true, true, "0"),
                   p("FormatString", "A661_FORMAT_STRING", PT::String, false, false, "%.2f"),
                   p("MinMaxValue", "A661_MINMAX", PT::UChar, true, false, "A661_NONE", kMinMax),
                   p("MinValue", "A661_MIN_VALUE", PT::Float, false, false, "0"),
                   p("MaxValue", "A661_MAX_VALUE", PT::Float, false, false, "100"),
                   p("MaxStringLength", "A661_MAX_STRING_LENGTH", PT::UChar, false, false, "10"),
                   p("Legend", "A661_LEGEND", PT::String, true, false, ""),
                   p("Prompt", "A661_PROMPT", PT::String, true, false, ""),
                   p("Color", "A661_COLOR", PT::Color, true, false, "white"),
                   p("Font", "A661_FONT", PT::Font, false, false, "0"),
                   p("Alignment", "A661_ALIGNMENT", PT::UChar, true, false, "A661_RIGHT", kAlignment),
                   p("TextRotation", "A661_TEXT_ROTATION", PT::UChar, true, false, "A661_ROTATION_0",
                     kRotation)}));
    s.push_back(w("A661_EDIT_BOX_STRING", "A661_WIDGET", true, false, "Text edit box",
                  {p("A661_VALUE", "A661_VALUE", PT::String, true, true, ""),
                   p("MaxStringLength", "A661_MAX_STRING_LENGTH", PT::UChar, false, false, "20"),
                   p("Legend", "A661_LEGEND", PT::String, true, false, ""),
                   p("Prompt", "A661_PROMPT", PT::String, true, false, ""),
                   p("Color", "A661_COLOR", PT::Color, true, false, "white"),
                   p("Font", "A661_FONT", PT::Font, false, false, "0"),
                   p("Alignment", "A661_ALIGNMENT", PT::UChar, true, false, "A661_LEFT", kAlignment),
                   p("TextRotation", "A661_TEXT_ROTATION", PT::UChar, true, false, "A661_ROTATION_0",
                     kRotation)}));
    s.push_back(w("A661_SLIDER", "A661_WIDGET", true, false, "Slider", slider));
    s.push_back(w("A661_SCROLL_BAR", "A661_WIDGET", true, false, "Scroll bar", slider));
    s.push_back(w("A661_COMBO_BOX", "A661_WIDGET", true, false, "Combo box",
                  {p("EntriesNumber", "A661_NB_ENTRIES", PT::UShort, true, false, "0"),
                   p("Entries", "A661_ENTRIES", PT::String, true, false, ""),
                   p("SelectedEntry", "A661_SELECTED_ENTRY", PT::UShort, true, true, "0"),
                   p("Legend", "A661_LEGEND", PT::String, true, false, ""),
                   p("Prompt", "A661_PROMPT", PT::String, true, false, ""),
                   p("Color", "A661_COLOR", PT::Color, true, false, "white"),
                   p("Font", "A661_FONT", PT::Font, false, false, "0"),
                   p("Alignment", "A661_ALIGNMENT", PT::UChar, true, false, "A661_LEFT", kAlignment),
                   p("TextRotation", "A661_TEXT_ROTATION", PT::UChar, true, false, "A661_ROTATION_0",
                     kRotation)}));
    s.push_back(map("A661_MAPHORZ_ITEMS", "Horizontal map items"));
    s.push_back(map("A661_MAPVERT_ITEMS", "Vertical map items"));
    // --- graphic primitives -------------------------------------------------
    s.push_back(w("A661_GP_LINE", "A661_GRAPHIC", true, false, "Line", box));
    s.push_back(w("A661_GP_RECTANGLE", "A661_GRAPHIC", true, false, "Rectangle", concat(box, filled)));
    s.push_back(w("A661_GP_TRIANGLE", "A661_GRAPHIC", true, false, "Triangle",
                  concat({p("Vertex1X", "A661_VERTEX1_X", PT::Long, true, false, "0"),
                          p("Vertex1Y", "A661_VERTEX1_Y", PT::Long, true, false, "1000"),
                          p("Vertex2X", "A661_VERTEX2_X", PT::Long, true, false, "500"),
                          p("Vertex2Y", "A661_VERTEX2_Y", PT::Long, true, false, "0"),
                          p("Vertex3X", "A661_VERTEX3_X", PT::Long, true, false, "1000"),
                          p("Vertex3Y", "A661_VERTEX3_Y", PT::Long, true, false, "1000")},
                         filled)));
    s.push_back(w("A661_GP_POLYGON", "A661_GRAPHIC", true, false, "Polygon",
                  {p("NbVertices", "A661_NB_VERTICES", PT::UShort, true, false, "3"),
                   p("Vertices", "A661_VERTICES", PT::String, true, false, "0,1000 500,0 1000,1000"),
                   p("Closed", "A661_CLOSED", PT::Bool, true, false, "A661_TRUE", kBool),
                   p("Filled", "A661_FILLED", PT::Bool, true, false, "A661_FALSE", kBool),
                   p("FillColor", "A661_FILL_COLOR", PT::Color, true, false, "grey")}));
    s.push_back(w("A661_GP_CIRCLE", "A661_GRAPHIC", true, false, "Circle (bounding box)", concat(box, filled)));
    s.push_back(w("A661_GP_ARC_CIRCLE", "A661_GRAPHIC", true, false, "Circular arc", arc()));
    s.push_back(w("A661_GP_ARC", "A661_GRAPHIC", true, false, "Elliptical arc", arc()));
    return s;
}

} // namespace

std::string_view paramName(ParamType type)
{
    switch (type) {
    case ParamType::Bool: return "Boolean";
    case ParamType::Char: return "Char";
    case ParamType::UChar: return "UChar";
    case ParamType::Short: return "Short";
    case ParamType::UShort: return "UShort";
    case ParamType::Long: return "Long";
    case ParamType::ULong: return "ULong";
    case ParamType::Float: return "Float";
    case ParamType::String: return "String";
    case ParamType::Color: return "Color";
    case ParamType::Font: return "Font";
    case ParamType::Structure: return "Structure";
    }
    return "?";
}

const WidgetLibrary& WidgetLibrary::standard()
{
    static const WidgetLibrary lib = WidgetLibrary::fromSpecs(standardSpecs());
    return lib;
}

WidgetLibrary WidgetLibrary::fromSpecs(std::vector<WidgetSpec> specs)
{
    WidgetLibrary lib;
    // Parameter identifiers of the common (A661_WIDGET) parameters are fixed
    // (A661_VISIBLE = 0xA001, A661_ENABLE = 0xA002, ...); the own parameters
    // of every type are numbered from 0xB001 (they are always qualified by
    // the widget type).
    for (auto& spec : specs) {
        ParamId next = spec.type == "A661_WIDGET" ? 0xA001 : 0xB001;
        for (auto& param : spec.params) {
            param.id = next++;
        }
    }
    lib.specs_ = std::move(specs);
    for (const auto& spec : lib.specs_) {
        if (!spec.parent.empty() && lib.find(spec.parent) == nullptr) {
            log::get("j661.core")->warn("widget library: {} inherits unknown {}", spec.type, spec.parent);
        }
    }
    return lib;
}

const WidgetSpec* WidgetLibrary::find(std::string_view type) const
{
    for (const auto& s : specs_) {
        if (s.type == type) {
            return &s;
        }
    }
    return nullptr;
}

bool WidgetLibrary::isContainer(std::string_view type) const
{
    const WidgetSpec* s = find(type);
    return s != nullptr && s->container;
}

std::vector<std::string> WidgetLibrary::concreteTypes() const
{
    std::vector<std::string> out;
    for (const auto& s : specs_) {
        if (s.concrete) {
            out.push_back(s.type);
        }
    }
    return out;
}

std::vector<ParamSpec> WidgetLibrary::paramsOf(std::string_view type) const
{
    std::vector<const WidgetSpec*> chain;
    std::string current(type);
    for (int guard = 0; guard < 16 && !current.empty(); ++guard) {
        const WidgetSpec* s = find(current);
        if (s == nullptr) {
            break;
        }
        chain.push_back(s);
        current = s->parent;
    }
    std::vector<ParamSpec> out;
    for (const WidgetSpec* s : chain) {
        out.insert(out.end(), s->params.begin(), s->params.end());
    }
    return out;
}

const ParamSpec* WidgetLibrary::findParam(std::string_view type, std::string_view name) const
{
    std::string current(type);
    for (int guard = 0; guard < 16 && !current.empty(); ++guard) {
        const WidgetSpec* s = find(current);
        if (s == nullptr) {
            return nullptr;
        }
        for (const auto& param : s->params) {
            if (param.name == name) {
                return &param;
            }
        }
        // SizeX / SizeY are synonyms of Width / Height used by some widget types
        if (s->type == "A661_WIDGET") {
            const std::string_view synonym = name == "SizeX" ? "Width" : name == "SizeY" ? "Height" : "";
            if (!synonym.empty()) {
                for (const auto& param : s->params) {
                    if (param.name == synonym) {
                        return &param;
                    }
                }
            }
        }
        current = s->parent;
    }
    return nullptr;
}

const ParamSpec* WidgetLibrary::findById(std::string_view type, ParamId id) const
{
    std::string current(type);
    for (int guard = 0; guard < 16 && !current.empty(); ++guard) {
        const WidgetSpec* s = find(current);
        if (s == nullptr) {
            return nullptr;
        }
        for (const auto& param : s->params) {
            if (param.id == id) {
                return &param;
            }
        }
        current = s->parent;
    }
    return nullptr;
}

PropValue parseValue(const ParamSpec& spec, std::string_view text, const std::vector<Color>* palette)
{
    text = trim(text);
    switch (spec.type) {
    case ParamType::Bool: {
        if (auto b = parseBool(text)) return *b;
        break;
    }
    case ParamType::Char:
    case ParamType::Short:
    case ParamType::Long: {
        if (auto i = parseInteger(text)) return *i;
        break;
    }
    case ParamType::UChar:
    case ParamType::UShort:
    case ParamType::ULong: {
        if (auto i = parseInteger(text); i && *i >= 0) return *i;
        break;
    }
    case ParamType::Float: {
        if (auto r = parseReal(text)) return *r;
        break;
    }
    case ParamType::String:
    case ParamType::Structure:
        return std::string(text);
    case ParamType::Color: {
        if (auto c = Color::parse(text)) return *c;
        if (auto i = parseInteger(text); i && *i >= 0) {
            // colour index into the palette
            const auto& pal = palette != nullptr ? *palette : defaultPalette();
            if (pal.empty()) return Color::white;
            return pal[static_cast<std::size_t>(*i) % pal.size()];
        }
        break;
    }
    case ParamType::Font: {
        if (auto i = parseInteger(text); i && *i >= 0) return *i;
        break;
    }
    }
    // enumerators (A661_LEFT, A661_TOP, A661_EVT_PUSH_BUTTON_PRESS ...) are
    // accepted for integer parameters
    for (std::size_t k = 0; k < spec.enumerators.size(); ++k) {
        if (iequals(spec.enumerators[k], text)) {
            if (auto ev = eventValue(spec.enumerators[k])) return *ev;
            return static_cast<std::int64_t>(k);
        }
    }
    return std::monostate{};
}

std::string toDfText(const ParamSpec& spec, const PropValue& value)
{
    if (std::holds_alternative<std::monostate>(value)) {
        return {};
    }
    if (spec.type == ParamType::Bool) {
        if (auto b = std::get_if<bool>(&value)) return *b ? "A661_TRUE" : "A661_FALSE";
    }
    if (spec.type == ParamType::Color) {
        if (auto c = std::get_if<Color>(&value)) return c->toHex();
    }
    if (spec.type == ParamType::String || spec.type == ParamType::Structure) {
        if (auto s = std::get_if<std::string>(&value)) return *s;
    }
    if (!spec.enumerators.empty()) {
        if (auto i = std::get_if<std::int64_t>(&value)) {
            if (*i >= 0 && static_cast<std::size_t>(*i) < spec.enumerators.size()) {
                return spec.enumerators[static_cast<std::size_t>(*i)];
            }
            // event values: 1 = press, 2 = release
            for (const auto& e : spec.enumerators) {
                if (eventValue(e) == *i) return e;
            }
        }
    }
    return toString(value);
}

bool valueMatches(const ParamSpec& spec, const PropValue& value)
{
    if (std::holds_alternative<std::monostate>(value)) return false;
    const bool isInt = std::holds_alternative<std::int64_t>(value);
    const bool nonNegative = isInt && std::get<std::int64_t>(value) >= 0;
    switch (spec.type) {
    case ParamType::Bool: return std::holds_alternative<bool>(value);
    case ParamType::Char:
    case ParamType::Short:
    case ParamType::Long: return isInt;
    case ParamType::UChar:
    case ParamType::UShort:
    case ParamType::ULong:
    case ParamType::Font: return nonNegative;
    case ParamType::Float: return std::holds_alternative<double>(value);
    case ParamType::String:
    case ParamType::Structure: return std::holds_alternative<std::string>(value);
    case ParamType::Color: return std::holds_alternative<Color>(value);
    }
    return false;
}

PropValue coerceValue(const ParamSpec& spec, const PropValue& value)
{
    if (std::holds_alternative<std::monostate>(value)) return value;
    if (valueMatches(spec, value)) return value;
    if (auto i = std::get_if<std::int64_t>(&value)) {
        switch (spec.type) {
        case ParamType::Bool: return *i != 0;
        case ParamType::Float: return static_cast<double>(*i);
        case ParamType::Color: return Color::fromArgb(static_cast<std::uint32_t>(*i) | 0xFF000000U);
        case ParamType::Char:
        case ParamType::Short:
        case ParamType::Long:
            return *i;
        case ParamType::UChar:
        case ParamType::UShort:
        case ParamType::ULong:
        case ParamType::Font:
            return *i >= 0 ? PropValue(*i) : PropValue(std::monostate{});
        case ParamType::String:
        case ParamType::Structure:
            return std::to_string(*i);
        }
        return std::monostate{};
    }
    if (auto d = std::get_if<double>(&value)) {
        switch (spec.type) {
        case ParamType::Bool: return *d != 0.0;
        case ParamType::Char:
        case ParamType::Short:
        case ParamType::Long:
            return static_cast<std::int64_t>(*d);
        case ParamType::UChar:
        case ParamType::UShort:
        case ParamType::ULong:
        case ParamType::Font:
            return *d >= 0 ? PropValue(static_cast<std::int64_t>(*d)) : PropValue(std::monostate{});
        case ParamType::String:
        case ParamType::Structure:
            return toString(value);
        case ParamType::Color:
        case ParamType::Float:
            break;
        }
        return std::monostate{};
    }
    if (auto b = std::get_if<bool>(&value)) {
        switch (spec.type) {
        case ParamType::String:
        case ParamType::Structure: return *b ? std::string("A661_TRUE") : std::string("A661_FALSE");
        case ParamType::Color: return std::monostate{};
        case ParamType::Float: return *b ? 1.0 : 0.0;
        default: return static_cast<std::int64_t>(*b ? 1 : 0);
        }
    }
    if (auto s = std::get_if<std::string>(&value)) {
        if (spec.type == ParamType::String || spec.type == ParamType::Structure) return *s;
        PropValue parsed = parseValue(spec, *s);
        if (!std::holds_alternative<std::monostate>(parsed)) return parsed;
    }
    return std::monostate{};
}

} // namespace arinc661
