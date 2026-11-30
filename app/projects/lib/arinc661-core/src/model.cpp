#include "arinc661/core/model.h"

#include "arinc661/core/logging.h"
#include "arinc661/core/widget_library.h"

namespace arinc661 {

namespace {

const WidgetLibrary& lib()
{
    return WidgetLibrary::standard();
}

} // namespace

// ---------------------------------------------------------------------------
// Widget
// ---------------------------------------------------------------------------

const Prop* Widget::find(std::string_view propName) const
{
    for (const auto& p : props) {
        if (p.name == propName) {
            return &p;
        }
    }
    return nullptr;
}

Prop* Widget::find(std::string_view propName)
{
    for (auto& p : props) {
        if (p.name == propName) {
            return &p;
        }
    }
    return nullptr;
}

bool Widget::setFromText(std::string_view propName, std::string_view raw, const std::vector<Color>* palette,
                         std::string* error)
{
    const ParamSpec* spec = lib().findParam(type, propName);
    PropValue value;
    if (spec != nullptr) {
        value = parseValue(*spec, raw, palette);
        if (std::holds_alternative<std::monostate>(value)) {
            if (error != nullptr) {
                *error = "'" + std::string(raw) + "' is not a valid " + std::string(paramName(spec->type))
                         + " for " + std::string(propName);
            }
            return false;
        }
    } else {
        // parameter not in the catalogue: kept verbatim so nothing is lost
        value = std::string(raw);
    }
    if (Prop* p = find(propName); p != nullptr) {
        p->raw = std::string(raw);
        p->value = std::move(value);
    } else {
        props.push_back(Prop{std::string(propName), std::string(raw), std::move(value)});
    }
    return true;
}

void Widget::set(std::string_view propName, const PropValue& value)
{
    const ParamSpec* spec = lib().findParam(type, propName);
    std::string raw = spec != nullptr ? toDfText(*spec, value) : toString(value);
    if (Prop* p = find(propName); p != nullptr) {
        p->raw = std::move(raw);
        p->value = value;
    } else {
        props.push_back(Prop{std::string(propName), std::move(raw), value});
    }
}

bool Widget::boolean(std::string_view propName, bool fallback) const
{
    if (const Prop* p = find(propName)) {
        if (auto b = std::get_if<bool>(&p->value)) return *b;
        if (auto i = std::get_if<std::int64_t>(&p->value)) return *i != 0;
        if (auto s = std::get_if<std::string>(&p->value)) {
            if (auto b = parseBool(*s)) return *b;
        }
    }
    // library default (parsed on demand)
    if (const ParamSpec* spec = lib().findParam(type, propName); spec != nullptr && !spec->defaultValue.empty()) {
        if (auto b = parseBool(spec->defaultValue)) return *b;
    }
    return fallback;
}

std::int64_t Widget::integer(std::string_view propName, std::int64_t fallback) const
{
    if (const Prop* p = find(propName)) {
        if (auto i = std::get_if<std::int64_t>(&p->value)) return *i;
        if (auto d = std::get_if<double>(&p->value)) return static_cast<std::int64_t>(*d);
        if (auto s = std::get_if<std::string>(&p->value)) {
            if (auto i = parseInteger(*s)) return *i;
        }
        return fallback;
    }
    if (const ParamSpec* spec = lib().findParam(type, propName); spec != nullptr && !spec->defaultValue.empty()) {
        if (auto i = parseInteger(spec->defaultValue)) return *i;
    }
    return fallback;
}

double Widget::real(std::string_view propName, double fallback) const
{
    if (const Prop* p = find(propName)) {
        if (auto d = std::get_if<double>(&p->value)) return *d;
        if (auto i = std::get_if<std::int64_t>(&p->value)) return static_cast<double>(*i);
        if (auto s = std::get_if<std::string>(&p->value)) {
            if (auto r = parseReal(*s)) return *r;
        }
        return fallback;
    }
    if (const ParamSpec* spec = lib().findParam(type, propName); spec != nullptr && !spec->defaultValue.empty()) {
        if (auto r = parseReal(spec->defaultValue)) return *r;
    }
    return fallback;
}

std::string Widget::text(std::string_view propName, std::string_view fallback) const
{
    if (const Prop* p = find(propName)) {
        if (auto s = std::get_if<std::string>(&p->value)) return *s;
        return toString(p->value);
    }
    if (const ParamSpec* spec = lib().findParam(type, propName); spec != nullptr && !spec->defaultValue.empty()) {
        return spec->defaultValue;
    }
    return std::string(fallback);
}

Color Widget::color(std::string_view propName, const Color& fallback) const
{
    if (const Prop* p = find(propName)) {
        if (auto c = std::get_if<Color>(&p->value)) return *c;
        if (auto s = std::get_if<std::string>(&p->value)) {
            if (auto c = Color::parse(*s)) return *c;
        }
    }
    if (const ParamSpec* spec = lib().findParam(type, propName); spec != nullptr && !spec->defaultValue.empty()) {
        if (auto c = Color::parse(spec->defaultValue)) return *c;
    }
    return fallback;
}

std::int64_t Widget::width(std::int64_t fallback) const
{
    if (find("Width") != nullptr || find("SizeX") != nullptr) {
        if (const Prop* p = find("Width")) {
            if (auto i = std::get_if<std::int64_t>(&p->value)) return *i;
        }
        if (const Prop* p = find("SizeX")) {
            if (auto i = std::get_if<std::int64_t>(&p->value)) return *i;
        }
    }
    if (const ParamSpec* spec = lib().findParam(type, "Width"); spec != nullptr && !spec->defaultValue.empty()) {
        if (auto i = parseInteger(spec->defaultValue)) return *i;
    }
    return fallback;
}

std::int64_t Widget::height(std::int64_t fallback) const
{
    if (find("Height") != nullptr || find("SizeY") != nullptr) {
        if (const Prop* p = find("Height")) {
            if (auto i = std::get_if<std::int64_t>(&p->value)) return *i;
        }
        if (const Prop* p = find("SizeY")) {
            if (auto i = std::get_if<std::int64_t>(&p->value)) return *i;
        }
    }
    if (const ParamSpec* spec = lib().findParam(type, "Height"); spec != nullptr && !spec->defaultValue.empty()) {
        if (auto i = parseInteger(spec->defaultValue)) return *i;
    }
    return fallback;
}

const Widget* Widget::findById(WidgetId widgetId) const
{
    if (id == widgetId) {
        return this;
    }
    for (const auto& child : children) {
        if (const Widget* found = child.findById(widgetId)) {
            return found;
        }
    }
    return nullptr;
}

Widget* Widget::findById(WidgetId widgetId)
{
    if (id == widgetId) {
        return this;
    }
    for (auto& child : children) {
        if (Widget* found = child.findById(widgetId)) {
            return found;
        }
    }
    return nullptr;
}

void Widget::walk(const std::function<bool(const Widget&)>& fn) const
{
    if (!fn(*this)) {
        return;
    }
    for (const auto& child : children) {
        child.walk(fn);
    }
}

bool Widget::effectivelyVisible() const
{
    if (!isVisible()) {
        return false;
    }
    for (const Widget* p = parent; p != nullptr; p = p->parent) {
        if (!p->isVisible()) {
            return false;
        }
    }
    return true;
}

void Widget::fixParents(Widget* parentWidget)
{
    parent = parentWidget;
    for (auto& child : children) {
        child.fixParents(this);
    }
}

// ---------------------------------------------------------------------------
// Layer
// ---------------------------------------------------------------------------

const Prop* Layer::find(std::string_view propName) const
{
    for (const auto& p : props) {
        if (p.name == propName) {
            return &p;
        }
    }
    return nullptr;
}

Prop* Layer::find(std::string_view propName)
{
    for (auto& p : props) {
        if (p.name == propName) {
            return &p;
        }
    }
    return nullptr;
}

const Widget* Layer::findWidget(WidgetId widgetId) const
{
    for (const auto& w : widgets) {
        if (const Widget* found = w.findById(widgetId)) {
            return found;
        }
    }
    return nullptr;
}

Widget* Layer::findWidget(WidgetId widgetId)
{
    for (auto& w : widgets) {
        if (Widget* found = w.findById(widgetId)) {
            return found;
        }
    }
    return nullptr;
}

void Layer::fixParents()
{
    for (auto& w : widgets) {
        w.fixParents(nullptr);
    }
}

// ---------------------------------------------------------------------------
// SymbolCommand
// ---------------------------------------------------------------------------

const Prop* SymbolCommand::find(std::string_view propName) const
{
    for (const auto& p : props) {
        if (p.name == propName) {
            return &p;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// CdsDefinition
// ---------------------------------------------------------------------------

const std::vector<Color>& CdsDefinition::defaultPalette()
{
    return arinc661::defaultPalette();
}

const Layer* CdsDefinition::findLayer(LayerId layerId, ContextId context) const
{
    for (const auto& l : layers) {
        if (l.id == layerId && l.context == context) {
            return &l;
        }
    }
    return nullptr;
}

Layer* CdsDefinition::findLayer(LayerId layerId, ContextId context)
{
    for (auto& l : layers) {
        if (l.id == layerId && l.context == context) {
            return &l;
        }
    }
    return nullptr;
}

const Symbol* CdsDefinition::findSymbol(std::string_view name) const
{
    for (const auto& s : symbols) {
        if (s.name == name) {
            return &s;
        }
    }
    return nullptr;
}

const Picture* CdsDefinition::findPicture(int index) const
{
    for (const auto& p : pictures) {
        if (p.index == index) {
            return &p;
        }
    }
    return nullptr;
}

const Picture* CdsDefinition::findPicture(std::string_view name) const
{
    for (const auto& p : pictures) {
        if (p.name == name) {
            return &p;
        }
    }
    return nullptr;
}

const FontDef* CdsDefinition::font(int index) const
{
    for (const auto& f : fonts) {
        if (f.index == index) {
            return &f;
        }
    }
    return nullptr;
}

Color CdsDefinition::color(int index) const
{
    if (index >= 0 && static_cast<std::size_t>(index) < palette.size()) {
        return palette[static_cast<std::size_t>(index)];
    }
    if (static_cast<std::size_t>(index) < defaultPalette().size()) {
        return defaultPalette()[static_cast<std::size_t>(index)];
    }
    return Color::white;
}

void CdsDefinition::fixParents()
{
    for (auto& l : layers) {
        l.fixParents();
    }
}

void CdsDefinition::reparseAll()
{
    for (auto& l : layers) {
        const std::function<void(Widget&)> reparse = [&](Widget& w) {
            for (auto& prop : w.props) {
                if (const ParamSpec* spec = lib().findParam(w.type, prop.name)) {
                    prop.value = parseValue(*spec, prop.raw, &palette);
                }
            }
            for (auto& child : w.children) {
                reparse(child);
            }
        };
        for (auto& w : l.widgets) {
            reparse(w);
        }
    }
}

} // namespace arinc661
