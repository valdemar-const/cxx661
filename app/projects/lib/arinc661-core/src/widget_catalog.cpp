#include "arinc661/core/widget_catalog.h"

#include <unordered_map>

#include "arinc661/core/graphics.h"

namespace arinc661 {

namespace {

using catalog::ApiType;
using catalog::ParamDef;
using catalog::WireType;

bool isFloat(WireType type)
{
    return type == WireType::Float || type == WireType::Bcd || type == WireType::Fr180 || type == WireType::Fr32768 ||
           type == WireType::Fr1;
}

bool isInteger(WireType type)
{
    switch (type) {
    case WireType::Bool:
    case WireType::UChar:
    case WireType::Char:
    case WireType::Short:
    case WireType::UShort:
    case WireType::Long:
    case WireType::ULong:
    case WireType::LongLong:
        return true;
    default:
        return false;
    }
}

bool isIntArray(WireType type)
{
    return type == WireType::BoolArray || type == WireType::UShortArray || type == WireType::LongArray ||
           type == WireType::LongLongArray;
}

/// Range of the integer wire types, for the validation of run-time values.
bool fitsRange(WireType type, std::int64_t value)
{
    switch (type) {
    case WireType::Bool:
    case WireType::UChar:
        return value >= 0 && value <= 0xFF;
    case WireType::Char:
        return value >= -128 && value <= 127;
    case WireType::UShort:
        return value >= 0 && value <= 0xFFFF;
    case WireType::Short:
        return value >= -32768 && value <= 32767;
    case WireType::ULong:
        return value >= 0 && value <= 0xFFFFFFFFLL;
    case WireType::Long:
        return value >= -2147483648LL && value <= 2147483647LL;
    case WireType::LongLong:
    case WireType::Bcd:
        return true;
    default:
        return false;
    }
}

} // namespace

bool WidgetCatalog::inSupplement(int supplement, std::uint8_t suppMin, std::uint8_t suppMax)
{
    return supplement >= static_cast<int>(suppMin) && supplement <= static_cast<int>(suppMax);
}

const WidgetCatalog& WidgetCatalog::forSupplement(int supplement)
{
    static const WidgetCatalog instance(supplement < 1 || supplement > 9 ? 6 : supplement);
    return instance;
}

WidgetCatalog::WidgetCatalog(int supplement) : supplement_(supplement) {}

std::vector<const catalog::WidgetDef*> WidgetCatalog::widgets() const
{
    std::vector<const catalog::WidgetDef*> out;
    for (std::size_t i = 0; i < catalog::widgetCount; ++i) {
        const auto& widget = catalog::widgets[i];
        if (inSupplement(supplement_, widget.suppMin, widget.suppMax)) out.push_back(&widget);
    }
    return out;
}

std::vector<std::string> WidgetCatalog::widgetTypes(catalog::WidgetCategory category) const
{
    std::vector<std::string> out;
    for (const auto* widget : widgets()) {
        if (widget->hasRenderer && widget->category == category) out.emplace_back(widget->arincId);
    }
    return out;
}

const catalog::WidgetDef* WidgetCatalog::find(std::string_view arincId) const
{
    for (std::size_t i = 0; i < catalog::widgetCount; ++i) {
        const auto& widget = catalog::widgets[i];
        if (arincId == widget.arincId && inSupplement(supplement_, widget.suppMin, widget.suppMax)) return &widget;
    }
    // the type exists in the standard but not for this supplement: still
    // returned (the loader reports the supplement mismatch itself)
    for (std::size_t i = 0; i < catalog::widgetCount; ++i) {
        const auto& widget = catalog::widgets[i];
        if (arincId == widget.arincId) return &widget;
    }
    return nullptr;
}

const catalog::WidgetDef* WidgetCatalog::findByHexId(std::uint16_t hexId) const
{
    for (std::size_t i = 0; i < catalog::widgetCount; ++i) {
        const auto& widget = catalog::widgets[i];
        if (hexId == widget.hexId) return &widget;
    }
    return nullptr;
}

bool WidgetCatalog::exists(std::string_view arincId) const
{
    for (std::size_t i = 0; i < catalog::widgetCount; ++i) {
        if (arincId == catalog::widgets[i].arincId) return true;
    }
    return false;
}

bool WidgetCatalog::isContainer(std::string_view arincId) const
{
    const catalog::WidgetDef* widget = find(arincId);
    return widget != nullptr && widget->container;
}

std::vector<const ParamDef*> WidgetCatalog::params(std::string_view arincId) const
{
    std::vector<const ParamDef*> out;
    const catalog::WidgetDef* widget = find(arincId);
    if (widget == nullptr) return out;
    for (std::size_t i = 0; i < widget->paramCount; ++i) {
        const auto& param = widget->params[i];
        if (inSupplement(supplement_, param.suppMin, param.suppMax)) out.push_back(&param);
    }
    return out;
}

std::vector<const ParamDef*> WidgetCatalog::runtimeParams(std::string_view arincId) const
{
    std::vector<const ParamDef*> out;
    for (const ParamDef* param : params(arincId)) {
        if (param->runtime && param->hexId != 0) out.push_back(param);
    }
    return out;
}

const ParamDef* WidgetCatalog::findParam(std::string_view arincId, std::string_view name) const
{
    const catalog::WidgetDef* widget = find(arincId);
    if (widget == nullptr) return nullptr;
    const ParamDef* fallback = nullptr;
    for (std::size_t i = 0; i < widget->paramCount; ++i) {
        const auto& param = widget->params[i];
        if (name == param.name) {
            if (inSupplement(supplement_, param.suppMin, param.suppMax)) return &param;
            if (fallback == nullptr) fallback = &param;
        }
    }
    return fallback;
}

const ParamDef* WidgetCatalog::findParamByArincId(std::string_view arincId, std::string_view paramArincId) const
{
    const catalog::WidgetDef* widget = find(arincId);
    if (widget == nullptr) return nullptr;
    for (std::size_t i = 0; i < widget->paramCount; ++i) {
        const auto& param = widget->params[i];
        if (paramArincId == param.arincId && inSupplement(supplement_, param.suppMin, param.suppMax)) return &param;
    }
    for (std::size_t i = 0; i < widget->paramCount; ++i) {
        const auto& param = widget->params[i];
        if (paramArincId == param.arincId) return &param;
    }
    return nullptr;
}

std::vector<const catalog::MessageDef*> WidgetCatalog::messages(std::string_view arincId) const
{
    std::vector<const catalog::MessageDef*> out;
    const catalog::WidgetDef* widget = find(arincId);
    if (widget == nullptr) return out;
    for (std::size_t i = 0; i < widget->messageCount; ++i) {
        const auto& message = widget->messages[i];
        if (inSupplement(supplement_, message.suppMin, message.suppMax)) out.push_back(&message);
    }
    return out;
}

const catalog::MessageDef* WidgetCatalog::findMessage(std::string_view arincId, ParamHexId hexId) const
{
    const catalog::WidgetDef* widget = find(arincId);
    if (widget == nullptr) return nullptr;
    for (std::size_t i = 0; i < widget->messageCount; ++i) {
        const auto& message = widget->messages[i];
        if (hexId == message.hexId && inSupplement(supplement_, message.suppMin, message.suppMax)) return &message;
    }
    // messages of other supplements are accepted too: a UA built for another
    // supplement must get a meaningful answer rather than "unknown parameter"
    for (std::size_t i = 0; i < widget->messageCount; ++i) {
        const auto& message = widget->messages[i];
        if (hexId == message.hexId) return &message;
    }
    return nullptr;
}

std::vector<const catalog::EventDef*> WidgetCatalog::events(std::string_view arincId) const
{
    std::vector<const catalog::EventDef*> out;
    const catalog::WidgetDef* widget = find(arincId);
    if (widget == nullptr) return out;
    for (std::size_t i = 0; i < widget->eventCount; ++i) {
        const auto& event = widget->events[i];
        if (inSupplement(supplement_, event.suppMin, event.suppMax)) out.push_back(&event);
    }
    return out;
}

const catalog::EventDef* WidgetCatalog::findEvent(std::string_view arincId, ParamHexId hexId) const
{
    const catalog::WidgetDef* widget = find(arincId);
    if (widget == nullptr) return nullptr;
    for (std::size_t i = 0; i < widget->eventCount; ++i) {
        const auto& event = widget->events[i];
        if (hexId == event.hexId) return &event;
    }
    return nullptr;
}

std::optional<std::string> enumeratorName(const ParamDef& def, std::int64_t value)
{
    for (std::size_t i = 0; i < def.enumeratorCount; ++i) {
        if (static_cast<std::int64_t>(def.enumerators[i].value) == value) return def.enumerators[i].name;
    }
    return std::nullopt;
}

std::optional<std::int64_t> enumeratorValue(const ParamDef& def, std::string_view name)
{
    for (std::size_t i = 0; i < def.enumeratorCount; ++i) {
        if (iequals(def.enumerators[i].name, name)) return static_cast<std::int64_t>(def.enumerators[i].value);
    }
    return std::nullopt;
}

PropValue parseValue(const ParamDef& def, std::string_view text, const GraphicsConfig* graphics)
{
    std::string_view raw = trim(text);
    switch (def.type) {
    case WireType::String:
        return std::string(raw);
    case WireType::StringArray: {
        std::vector<std::string> out;
        for (const auto& item : splitList(raw, '\n')) {
            if (!item.empty()) out.push_back(item);
        }
        return out;
    }
    case WireType::BoolArray:
    case WireType::UShortArray:
    case WireType::LongArray:
    case WireType::LongLongArray: {
        std::vector<std::int64_t> out;
        for (const auto& item : splitList(raw, ',')) {
            std::int64_t value = 0;
            if (auto parsed = enumeratorValue(def, item)) {
                value = *parsed;
            } else if (auto parsed = parseInteger(item)) {
                value = *parsed;
            } else {
                return std::monostate{};
            }
            out.push_back(value);
        }
        return out;
    }
    case WireType::FloatArray: {
        std::vector<double> out;
        for (const auto& item : splitList(raw, ',')) {
            if (auto parsed = parseReal(item)) {
                out.push_back(*parsed);
            } else {
                return std::monostate{};
            }
        }
        return out;
    }
    case WireType::Buffer:
    case WireType::BufferStruct:
    case WireType::Struct:
    case WireType::Void:
        return std::monostate{};
    case WireType::Float:
    case WireType::Bcd:
        if (auto value = parseReal(raw)) return *value;
        if (auto value = enumeratorValue(def, raw)) return static_cast<double>(*value);
        return std::monostate{};
    case WireType::Fr180:
    case WireType::Fr32768:
    case WireType::Fr1:
        // angles and scaled values are decimal numbers in the Definition File
        // ("0.0", "90"); the wire form (32-bit fraction) is made by the protocol
        if (auto value = parseReal(raw)) return *value;
        if (auto value = enumeratorValue(def, raw)) return static_cast<double>(*value);
        return std::monostate{};
    default:
        break;
    }
    // booleans are enumerated uchars ("A661_TRUE" = 1) held as bool
    if (def.type == WireType::Bool) {
        if (auto value = enumeratorValue(def, raw)) return *value != 0;
        if (auto value = parseBool(raw)) return *value;
        return std::monostate{};
    }
    if (auto value = enumeratorValue(def, raw)) return *value;
    if (graphics != nullptr && def.api == ApiType::Color) {
        if (auto value = graphics->resolveColor(raw)) return *value;
    }
    if (graphics != nullptr && def.api == ApiType::Font) {
        if (auto value = graphics->resolveFont(raw)) return *value;
    }
    if (auto value = parseInteger(raw)) return *value;
    // references to tables (pictures, symbols, clippings ...) may be names in
    // the Definition File; the text is kept and resolved by the user of the model
    if (def.api == ApiType::Picture || def.api == ApiType::Symbol || def.api == ApiType::Clip ||
        def.api == ApiType::Blink || def.api == ApiType::LineStyle || def.api == ApiType::Frequency) {
        return std::string(raw);
    }
    return std::monostate{};
}

std::string toDfText(const ParamDef& def, const PropValue& value)
{
    if (holds_alternative<std::monostate>(value)) return {};
    if (auto i = get_if<std::int64_t>(&value)) {
        if (auto name = enumeratorName(def, *i)) return *name;
        return std::to_string(*i);
    }
    if (auto b = get_if<bool>(&value)) {
        if (auto name = enumeratorName(def, *b ? 1 : 0)) return *name;
        return *b ? "A661_TRUE" : "A661_FALSE";
    }
    return toString(value);
}

bool valueMatches(const ParamDef& def, const PropValue& value)
{
    if (holds_alternative<std::monostate>(value)) return false;
    if (auto b = get_if<bool>(&value)) return def.type == WireType::Bool;
    if (auto i = get_if<std::int64_t>(&value)) return isInteger(def.type) && fitsRange(def.type, *i);
    if (auto d = get_if<double>(&value)) return isFloat(def.type);
    if (auto s = get_if<std::string>(&value)) return def.type == WireType::String;
    if (auto v = get_if<std::vector<std::int64_t>>(&value)) return isIntArray(def.type);
    if (auto v = get_if<std::vector<double>>(&value)) return def.type == WireType::FloatArray;
    if (auto v = get_if<std::vector<std::string>>(&value)) return def.type == WireType::StringArray;
    if (auto v = get_if<StructValue>(&value)) return def.type == WireType::Struct;
    if (auto v = get_if<std::vector<StructValue>>(&value)) return def.type == WireType::BufferStruct;
    if (auto v = get_if<std::vector<std::uint8_t>>(&value)) return def.type == WireType::Buffer;
    return false;
}

PropValue coerceValue(const ParamDef& def, const PropValue& value)
{
    if (holds_alternative<std::monostate>(value)) return value;
    if (valueMatches(def, value)) {
        if (def.type == WireType::Bool) {
            if (auto i = get_if<std::int64_t>(&value)) return *i != 0;
        }
        return value;
    }
    if (auto i = get_if<std::int64_t>(&value)) {
        if (def.type == WireType::Bool) return *i != 0;
        if (isFloat(def.type)) return static_cast<double>(*i);
        if (isInteger(def.type) && fitsRange(def.type, *i)) return *i;
        if (isIntArray(def.type)) return std::vector<std::int64_t>{*i};
        if (def.type == WireType::String) return std::to_string(*i);
        return std::monostate{};
    }
    if (auto d = get_if<double>(&value)) {
        if (isInteger(def.type) && fitsRange(def.type, static_cast<std::int64_t>(*d))) {
            return static_cast<std::int64_t>(*d);
        }
        if (def.type == WireType::String) return toString(value);
        return std::monostate{};
    }
    if (auto b = get_if<bool>(&value)) {
        if (isInteger(def.type)) return *b ? std::int64_t(1) : std::int64_t(0);
        return std::monostate{};
    }
    if (auto s = get_if<std::string>(&value)) {
        if (def.type == WireType::String) return *s;
        PropValue parsed = parseValue(def, *s);
        if (!holds_alternative<std::monostate>(parsed)) return parsed;
    }
    return std::monostate{};
}

std::string_view displayType(const ParamDef& def)
{
    if (def.api != ApiType::Plain && def.api != ApiType::StyleSet) return catalog::apiTypeName(def.api);
    return catalog::wireTypeName(def.type);
}

std::size_t wireTypeSize(WireType type)
{
    switch (type) {
    case WireType::Bool:
    case WireType::UChar:
    case WireType::Char: return 1;
    case WireType::Short:
    case WireType::UShort: return 2;
    case WireType::Long:
    case WireType::ULong:
    case WireType::Float: return 4;
    case WireType::LongLong:
    case WireType::Bcd: return 8;
    default: return 0;
    }
}

bool isIntegerType(WireType type)
{
    return isInteger(type);
}

} // namespace arinc661
