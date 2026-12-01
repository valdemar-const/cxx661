#include "arinc661/core/model.h"

#include <algorithm>

namespace arinc661 {

namespace {

/// Text of a parameter of a freshly created widget (the editor): the
/// defaults the ARINC 661 widget library gives to optional parameters.
std::string defaultText(const std::string& type, const std::string& name)
{
    if (name == "Enable" || name == "Visible") return "A661_TRUE";
    if (name == "Filled" || name == "Closed" || name == "MotionAllowed" || name == "AutomaticFocusMotion" ||
        name == "AlternateFlag" || name == "Halo" || name == "Anonymous") {
        return "A661_FALSE";
    }
    if (name == "ReportAllChanges") return "A661_EDB_CHANGE_CONFIRMED";
    if (name == "PosX" || name == "PosY" || name == "PosXStart" || name == "PosYStart" || name == "PosX2" ||
        name == "PosY2" || name == "PosX3" || name == "PosY3" || name == "PosXEnd" || name == "PosYEnd" ||
        name == "StyleSet" || name == "NextFocusedWidget" || name == "RotationAngle" || name == "StartAngle" ||
        name == "StartCursorPos" || name == "SelectedEntry" || name == "NumberOfEntries" || name == "MaxNumberOfEntries") {
        return "0";
    }
    if (name == "SizeX" || name == "SizeY" || name == "Radius" || name == "MaxStringLength") return "1000";
    if (name == "EndAngle") return "360";
    if (name == "ColorIndex" || name == "FillIndex") return "white";
    if (name == "Font") return "default";
    if (name == "Alignment") return "A661_CENTER";
    if (name == "PicturePosition") return "A661_LEFT";
    if (name == "InnerState" || name == "CheckButtonState") return "A661_UNSELECTED";
    if (name == "OpeningMode") return "A661_OPEN_DOWN";
    if (name == "LabelString" || name == "String" || name == "AlternateString" || name == "Legend" ||
        name == "Prompt" || name == "FormatString") {
        return "TEXT";
    }
    return "0";
}

/// Parameters every new widget gets even when the definition does not list them
/// as mandatory; keeps the editor's new widgets well formed.
bool isEssential(const std::string& name)
{
    return name == "Visible" || name == "Enable" || name == "Anonymous" || name == "PosX" || name == "PosY" ||
           name == "SizeX" || name == "SizeY" || name == "PosXStart" || name == "PosYStart" || name == "PosXEnd" ||
           name == "PosYEnd" || name == "PosX2" || name == "PosY2" || name == "PosX3" || name == "PosY3" ||
           name == "StyleSet" || name == "ColorIndex" || name == "FillIndex" || name == "Filled" ||
           name == "LabelString" || name == "String" || name == "Font" || name == "Alignment" ||
           name == "MaxStringLength" || name == "Radius" || name == "StartAngle" || name == "EndAngle" ||
           name == "Halo" || name == "RotationAngle";
}

} // namespace

const Prop* Widget::find(std::string_view name) const
{
    for (const auto& p : props) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

Prop* Widget::find(std::string_view name)
{
    for (auto& p : props) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

bool Widget::setFromText(std::string_view name, std::string_view raw, const WidgetCatalog& catalog,
                         const GraphicsConfig* graphics, std::string* error)
{
    PropValue value;
    if (const catalog::ParamDef* def = catalog.findParam(type, name)) {
        value = parseValue(*def, raw, graphics);
        if (holds_alternative<std::monostate>(value) && def->type != catalog::WireType::Void) {
            if (error != nullptr) {
                *error = "value '" + std::string(trim(raw)) + "' does not fit parameter " + std::string(name) + " (" +
                         std::string(displayType(*def)) + ")";
            }
        }
    } else {
        // unknown to the catalogue: kept as text so nothing is lost
        value = std::string(trim(raw));
    }
    if (Prop* p = find(name); p != nullptr) {
        p->raw = std::string(raw);
        p->value = std::move(value);
    } else {
        props.push_back(Prop{std::string(name), std::string(raw), std::move(value)});
    }
    return !holds_alternative<std::monostate>(value);
}

void Widget::set(std::string_view name, const PropValue& value, const WidgetCatalog& catalog)
{
    std::string raw;
    if (const catalog::ParamDef* def = catalog.findParam(type, name)) {
        raw = toDfText(*def, value);
    } else {
        raw = toString(value);
    }
    if (Prop* p = find(name); p != nullptr) {
        p->raw = std::move(raw);
        p->value = value;
    } else {
        props.push_back(Prop{std::string(name), std::move(raw), value});
    }
}

bool Widget::boolean(std::string_view name, bool fallback) const
{
    if (const Prop* p = find(name)) {
        if (auto b = get_if<bool>(&p->value)) return *b;
        if (auto i = get_if<std::int64_t>(&p->value)) return *i != 0;
        if (auto d = get_if<double>(&p->value)) return *d != 0.0;
        if (auto s = get_if<std::string>(&p->value)) {
            if (auto b = parseBool(*s)) return *b;
        }
        return fallback;
    }
    return fallback;
}

std::int64_t Widget::integer(std::string_view name, std::int64_t fallback) const
{
    if (const Prop* p = find(name)) {
        if (auto i = get_if<std::int64_t>(&p->value)) return *i;
        if (auto b = get_if<bool>(&p->value)) return *b ? 1 : 0;
        if (auto d = get_if<double>(&p->value)) return static_cast<std::int64_t>(*d);
        if (auto s = get_if<std::string>(&p->value)) {
            if (auto i = parseInteger(*s)) return *i;
        }
    }
    return fallback;
}

double Widget::real(std::string_view name, double fallback) const
{
    if (const Prop* p = find(name)) {
        if (auto d = get_if<double>(&p->value)) return *d;
        if (auto i = get_if<std::int64_t>(&p->value)) return static_cast<double>(*i);
        if (auto s = get_if<std::string>(&p->value)) {
            if (auto r = parseReal(*s)) return *r;
        }
        return fallback;
    }
    return fallback;
}

std::string Widget::text(std::string_view name, std::string_view fallback) const
{
    if (const Prop* p = find(name)) {
        if (auto s = get_if<std::string>(&p->value)) return *s;
        if (!holds_alternative<std::monostate>(p->value)) return toString(p->value);
    }
    return std::string(fallback);
}

const Widget* Widget::findById(WidgetId widgetId) const
{
    if (id == widgetId) return this;
    for (const auto& child : children) {
        if (const Widget* found = child.findById(widgetId)) return found;
    }
    return nullptr;
}

Widget* Widget::findById(WidgetId widgetId)
{
    if (id == widgetId) return this;
    for (auto& child : children) {
        if (Widget* found = child.findById(widgetId)) return found;
    }
    return nullptr;
}

void Widget::walk(const std::function<bool(const Widget&)>& fn) const
{
    if (!fn(*this)) return;
    for (const auto& child : children) {
        child.walk(fn);
    }
}

bool Widget::effectivelyVisible() const
{
    if (!isVisible()) return false;
    for (const Widget* p = parent; p != nullptr; p = p->parent) {
        if (!p->isVisible()) return false;
    }
    return true;
}

void Widget::fixParents(Widget* parentPointer)
{
    parent = parentPointer;
    for (auto& child : children) {
        child.fixParents(this);
    }
}

std::string Widget::path() const
{
    std::vector<std::string> parts;
    for (const Widget* w = this; w != nullptr; w = w->parent) {
        parts.push_back(w->name.empty() ? std::to_string(w->id) : w->name);
    }
    std::ranges::reverse(parts);
    std::string out;
    for (const auto& part : parts) {
        if (!out.empty()) out += '/';
        out += part;
    }
    return out;
}

const Prop* Layer::find(std::string_view name) const
{
    for (const auto& p : props) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

Prop* Layer::find(std::string_view name)
{
    for (auto& p : props) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

const Widget* Layer::findWidget(WidgetId widgetId) const
{
    for (const auto& widget : widgets) {
        if (const Widget* found = widget.findById(widgetId)) return found;
    }
    return nullptr;
}

Widget* Layer::findWidget(WidgetId widgetId)
{
    for (auto& widget : widgets) {
        if (Widget* found = widget.findById(widgetId)) return found;
    }
    return nullptr;
}

void Layer::fixParents()
{
    for (auto& widget : widgets) {
        widget.fixParents(nullptr);
    }
}

void Layer::walkWidgets(const std::function<bool(Widget&)>& fn) const
{
    for (auto& widget : const_cast<std::vector<Widget>&>(widgets)) {
        std::function<bool(Widget&)> step = [&](Widget& w) -> bool {
            if (!fn(w)) return false;
            for (auto& child : w.children) {
                if (!step(child)) return false;
            }
            return true;
        };
        if (!step(widget)) return;
    }
}

const Prop* SymbolCommand::find(std::string_view name) const
{
    for (const auto& p : props) {
        if (p.name == name) return &p;
    }
    return nullptr;
}

const WidgetCatalog& CdsDefinition::widgets() const
{
    return catalog != nullptr ? *catalog : WidgetCatalog::forSupplement(supplement);
}

const Layer* CdsDefinition::findLayer(LayerId layerId) const
{
    for (const auto& layer : layers) {
        if (layer.id == layerId) return &layer;
    }
    return nullptr;
}

Layer* CdsDefinition::findLayer(LayerId layerId)
{
    for (auto& layer : layers) {
        if (layer.id == layerId) return &layer;
    }
    return nullptr;
}

const Symbol* CdsDefinition::findSymbol(std::string_view name) const
{
    for (const auto& symbol : symbols) {
        if (symbol.name == name) return &symbol;
    }
    return nullptr;
}

const Symbol* CdsDefinition::findSymbol(SymbolId id) const
{
    for (const auto& symbol : symbols) {
        if (symbol.id == id) return &symbol;
    }
    return nullptr;
}

const Picture* CdsDefinition::findPicture(PictureId id) const
{
    for (const auto& picture : pictures) {
        if (picture.id == id) return &picture;
    }
    return nullptr;
}

const Picture* CdsDefinition::findPicture(std::string_view name) const
{
    for (const auto& picture : pictures) {
        if (iequals(picture.name, name)) return &picture;
    }
    return nullptr;
}

const Picture* CdsDefinition::pictureFor(const Widget& widget) const
{
    const Prop* p = widget.find("PictureReference");
    if (p == nullptr) return nullptr;
    std::string text = p->raw;
    if (auto s = get_if<std::string>(&p->value)) text = *s;
    else if (auto i = get_if<std::int64_t>(&p->value)) return findPicture(static_cast<PictureId>(*i));
    const std::string_view trimmed = trim(text);
    if (trimmed.empty()) return nullptr;
    if (const Picture* byName = findPicture(trimmed)) return byName;
    if (auto i = parseInteger(trimmed)) return findPicture(static_cast<PictureId>(*i));
    return nullptr;
}

const Symbol* CdsDefinition::symbolFor(const Widget& widget) const
{
    const Prop* p = widget.find("SymbolReference");
    if (p == nullptr) return nullptr;
    std::string text = p->raw;
    if (auto s = get_if<std::string>(&p->value)) text = *s;
    else if (auto i = get_if<std::int64_t>(&p->value)) return findSymbol(static_cast<SymbolId>(*i));
    const std::string_view trimmed = trim(text);
    if (trimmed.empty()) return nullptr;
    if (const Symbol* byName = findSymbol(trimmed)) return byName;
    if (auto i = parseInteger(trimmed)) return findSymbol(static_cast<SymbolId>(*i));
    return nullptr;
}

void CdsDefinition::fixParents()
{
    for (auto& layer : layers) {
        layer.fixParents();
    }
}

void CdsDefinition::reparseAll()
{
    const WidgetCatalog& catalogRef = widgets();
    for (auto& layer : layers) {
        for (auto& widget : layer.widgets) {
            std::function<void(Widget&)> reparse = [&](Widget& w) {
                for (auto& p : w.props) {
                    if (const catalog::ParamDef* def = catalogRef.findParam(w.type, p.name)) {
                        p.value = parseValue(*def, p.raw, &graphics);
                    }
                }
                for (auto& child : w.children) {
                    reparse(child);
                }
            };
            reparse(widget);
        }
    }
}

Layer CdsDefinition::makeLayer(const WidgetCatalog& catalog, LayerId id, std::string name, AppliId appliId)
{
    Layer layer;
    layer.id = id;
    layer.name = std::move(name);
    layer.appliId = appliId;
    Widget panel = makeWidget(catalog, "A661_PANEL", 1, "Panel");
    panel.setFromText("SizeX", "10000", catalog);
    panel.setFromText("SizeY", "10000", catalog);
    layer.widgets.push_back(std::move(panel));
    layer.fixParents();
    return layer;
}

Widget makeWidget(const WidgetCatalog& catalog, std::string_view type, WidgetId id, std::string name)
{
    Widget widget;
    widget.type = std::string(type);
    widget.name = std::move(name);
    widget.id = id;
    for (const catalog::ParamDef* def : catalog.params(widget.type)) {
        if (isEssential(def->name)) {
            std::string raw = defaultText(widget.type, def->name);
            if (def->name == "Visible" || def->name == "Enable") raw = "A661_TRUE";
            widget.props.push_back(Prop{def->name, raw, parseValue(*def, raw, nullptr)});
        }
    }
    if (widget.props.empty()) {
        // type unknown to the catalogue: the minimum to show it
        widget.props.push_back({"Visible", "A661_TRUE", std::int64_t(1)});
        widget.props.push_back({"PosX", "0", std::int64_t(0)});
        widget.props.push_back({"PosY", "0", std::int64_t(0)});
    }
    widget.props.push_back(Prop{"WidgetIdent", std::to_string(id), std::int64_t(id)});
    return widget;
}

bool isInteractiveWidget(const Widget& widget)
{
    return widget.type.starts_with("A661_PUSH_BUTTON") || widget.type == "A661_TOGGLE_BUTTON" ||
           widget.type == "A661_CHECK_BUTTON" || widget.type == "A661_PICTURE_PUSH_BUTTON" ||
           widget.type == "A661_PICTURE_TOGGLE_BUTTON" || widget.type == "A661_ACTIVE_AREA" ||
           widget.type == "A661_EDIT_BOX_NUMERIC" || widget.type == "A661_EDIT_BOX_NUMERIC_BCD" ||
           widget.type == "A661_EDIT_BOX_TEXT" || widget.type == "A661_EDIT_BOX_MASKED" ||
           widget.type == "A661_EDIT_BOX_MULTILINE" || widget.type == "A661_SLIDER" ||
           widget.type == "A661_SCROLL_LIST" || widget.type == "A661_COMBO_BOX" ||
           widget.type == "A661_COMBO_BOX_EDIT" || widget.type == "A661_MULTI_STATE_BUTTON" ||
           widget.type == "A661_RADIO_BOX";
}

bool isButtonLike(const Widget& widget)
{
    return widget.type == "A661_PUSH_BUTTON" || widget.type == "A661_TOGGLE_BUTTON" ||
           widget.type == "A661_CHECK_BUTTON" || widget.type == "A661_PICTURE_PUSH_BUTTON" ||
           widget.type == "A661_PICTURE_TOGGLE_BUTTON" || widget.type == "A661_ACTIVE_AREA" ||
           widget.type == "A661_MULTI_STATE_BUTTON";
}

Extent effectiveExtent(const Widget& widget)
{
    Extent extent;
    extent.w = widget.sizeX();
    extent.h = widget.sizeY();
    if (extent.w > 0 && extent.h > 0) return extent;
    if (widget.type.starts_with("A661_GP_")) {
        // graphic primitives: the bounding box of their points
        const bool hasStart = widget.find("PosXStart") != nullptr;
        if (hasStart) {
            const std::int64_t x1 = widget.integer("PosXStart", 0);
            const std::int64_t y1 = widget.integer("PosYStart", 0);
            const std::int64_t x2 = widget.integer("PosXEnd", widget.integer("PosX2", x1));
            const std::int64_t y2 = widget.integer("PosYEnd", widget.integer("PosY2", y1));
            extent.w = std::max<std::int64_t>(std::abs(x2 - x1), 1);
            extent.h = std::max<std::int64_t>(std::abs(y2 - y1), 1);
        } else if (widget.find("Radius") != nullptr) {
            const std::int64_t radius = widget.integer("Radius", 1000);
            extent.w = extent.h = 2 * std::max<std::int64_t>(radius, 1);
        } else if (widget.find("PosX2") != nullptr) {
            std::int64_t minX = widget.posX();
            std::int64_t maxX = minX;
            std::int64_t minY = widget.posY();
            std::int64_t maxY = minY;
            for (const char* xName : {"PosX2", "PosX3"}) {
                const std::int64_t x = widget.integer(xName, minX);
                minX = std::min(minX, x);
                maxX = std::max(maxX, x);
            }
            for (const char* yName : {"PosY2", "PosY3"}) {
                const std::int64_t y = widget.integer(yName, minY);
                minY = std::min(minY, y);
                maxY = std::max(maxY, y);
            }
            extent.w = std::max<std::int64_t>(maxX - minX, 1);
            extent.h = std::max<std::int64_t>(maxY - minY, 1);
        }
        return extent;
    }
    if (widget.type == "A661_LABEL" || widget.type == "A661_LABEL_COMPLEX" || widget.type == "A661_MUTABLE_SYMBOL") {
        extent.w = 3000;
        extent.h = 1000;
    } else if (widget.type == "A661_SYMBOL" || widget.type == "A661_PICTURE" || widget.type == "A661_PICTURE_ANIMATED") {
        extent.w = extent.h = 2000;
    } else if (widget.type == "A661_TABBED_PANEL" || widget.type == "A661_TABBED_PANEL_GROUP") {
        extent.w = extent.h = 5000;
    } else if (isInteractiveWidget(widget) || widget.type == "A661_CURSOR_POS_OVERLAY" ||
               widget.type == "A661_CURSOR_OVER") {
        extent.w = 3000;
        extent.h = 1000;
    }
    if (extent.w <= 0) extent.w = 1000;
    if (extent.h <= 0) extent.h = 1000;
    return extent;
}

} // namespace arinc661
