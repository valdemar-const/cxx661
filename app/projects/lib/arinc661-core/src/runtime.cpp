#include "arinc661/core/runtime.h"

#include <algorithm>
#include <cmath>

#include "arinc661/core/logging.h"
#include "arinc661/core/widget_library.h"

namespace arinc661 {

namespace {

const WidgetLibrary& lib()
{
    return WidgetLibrary::standard();
}

std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::protocol);
}

/// Finds `target` (a container somewhere in `root`'s subtree) as mutable.
Widget* findContainer(Widget& root, const Widget* target)
{
    if (&root == target) return &root;
    for (auto& child : root.children) {
        if (Widget* found = findContainer(child, target)) return found;
    }
    return nullptr;
}

bool contains(const Widget& w, double x, double y)
{
    const Extent s = effectiveExtent(w);
    if (s.w <= 0 || s.h <= 0) {
        return false;
    }
    return x >= static_cast<double>(w.posX()) && y >= static_cast<double>(w.posY())
           && x < static_cast<double>(w.posX() + s.w) && y < static_cast<double>(w.posY() + s.h);
}

const char* const kInteractiveTypes[] = {
    "A661_PUSH_BUTTON",     "A661_TOGGLE_BUTTON",   "A661_CHECK_BOX",     "A661_RADIO_BUTTON",
    "A661_EDIT_BOX_NUMERIC", "A661_EDIT_BOX_STRING", "A661_SLIDER",       "A661_SCROLL_BAR",
    "A661_COMBO_BOX",
};

} // namespace

bool isInteractiveWidget(const Widget& widget)
{
    for (const char* type : kInteractiveTypes) {
        if (widget.type == type) {
            // the Definition File may opt out explicitly with Interactive=A661_FALSE
            if (const Prop* p = widget.find("Interactive"); p != nullptr) {
                if (auto b = std::get_if<bool>(&p->value)) return *b;
            }
            return true;
        }
    }
    return false;
}

Extent effectiveExtent(const Widget& w)
{
    std::int64_t width = w.width(0);
    std::int64_t height = w.height(0);
    if (width > 0 && height > 0) {
        return {width, height};
    }
    const std::string_view type = w.type;
    if (type == "A661_PUSH_BUTTON" || type == "A661_TOGGLE_BUTTON" || type == "A661_CHECK_BOX"
        || type == "A661_RADIO_BUTTON") {
        return {width > 0 ? width : 1800, height > 0 ? height : 600};
    }
    if (type == "A661_EDIT_BOX_NUMERIC" || type == "A661_EDIT_BOX_STRING" || type == "A661_COMBO_BOX") {
        return {width > 0 ? width : 3000, height > 0 ? height : 600};
    }
    if (type == "A661_SLIDER" || type == "A661_SCROLL_BAR") {
        const bool vertical = w.integer("A661_ORIENTATION", 0) == 1;
        return vertical ? Extent{width > 0 ? width : 400, height > 0 ? height : 3000}
                        : Extent{width > 0 ? width : 3000, height > 0 ? height : 400};
    }
    return {width, height};
}

const Widget* hitTest(const Layer& layer, double x, double y)
{
    // Coordinates handed to `search` are relative to the widget's parent.
    std::function<const Widget*(const Widget&, double, double)> search =
        [&](const Widget& w, double lx, double ly) -> const Widget* {
        if (!w.isVisible()) {
            return nullptr;
        }
        const bool inside = contains(w, lx, ly);
        if (inside && lib().isContainer(w.type)) {
            const double cx = lx - static_cast<double>(w.posX());
            const double cy = ly - static_cast<double>(w.posY());
            for (auto it = w.children.rbegin(); it != w.children.rend(); ++it) {
                if (const Widget* hit = search(*it, cx, cy); hit != nullptr) {
                    return hit;
                }
            }
        }
        return inside ? &w : nullptr;
    };
    for (auto it = layer.widgets.rbegin(); it != layer.widgets.rend(); ++it) {
        if (const Widget* hit = search(*it, x, y); hit != nullptr) {
            return hit;
        }
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
// CdsRuntime
// ---------------------------------------------------------------------------

CdsRuntime::CdsRuntime(CdsDefinition& def, RuntimeOptions options)
    : def_(def), options_(options)
{
    for (auto& layer : def_.layers) {
        layer.visible = true;
        layer.active = true;
    }
}

void CdsRuntime::changed()
{
    ++revision_;
    if (onChanged) {
        onChanged();
    }
}

void CdsRuntime::pushLayerAddress(proto::MessageWriter& w, const Layer& layer, const Widget& widget)
{
    w.address(layer.id, layer.context);
    w.u32(widget.id);
}

ApplyStats CdsRuntime::applyMessage(std::span<const std::byte> message, std::vector<std::byte>& reply)
{
    ApplyStats stats;
    proto::MessageReader reader(message);
    if (!reader.valid()) {
        logger()->warn("rejecting message: {}", reader.error());
        proto::MessageWriter w(proto::Endian::Little);
        w.beginBlock(static_cast<std::uint32_t>(proto::Command::ErrWrongArincId));
        w.u32(0);
        w.u32(0);
        w.endBlock();
        reply = w.finish();
        stats.errors = 1;
        return stats;
    }
    proto::MessageWriter w(reader.endian());
    proto::CommandBlock block;
    bool structureError = false;

    auto reportError = [&](proto::Command error, std::uint32_t original) {
        w.beginBlock(static_cast<std::uint32_t>(error));
        w.u32(original);
        w.u32(0);
        w.endBlock();
        ++stats.errors;
    };

    while (reader.next(block)) {
        ++stats.blocks;
        const auto command = static_cast<proto::Command>(block.id);
        proto::ByteCursor c(block.data, reader.endian());
        switch (command) {
        case proto::Command::LayerVisible:
        case proto::Command::LayerHide:
        case proto::Command::LayerActive:
        case proto::Command::LayerInactive: {
            const proto::LayerAddress a = c.address();
            if (c.failed()) {
                structureError = true;
                break;
            }
            Layer* layer = def_.findLayer(a.layer, a.context);
            if (layer == nullptr) {
                logger()->warn("{}: unknown layer {} / {}", proto::commandName(block.id), a.layer, a.context);
                reportError(proto::Command::ErrLayerUnknown, block.id);
                break;
            }
            if (command == proto::Command::LayerVisible) layer->visible = true;
            if (command == proto::Command::LayerHide) layer->visible = false;
            if (command == proto::Command::LayerActive) layer->active = true;
            if (command == proto::Command::LayerInactive) layer->active = false;
            ++stats.applied;
            changed();
            break;
        }
        case proto::Command::LayerAllVisible:
        case proto::Command::LayerAllHide:
            for (auto& layer : def_.layers) {
                layer.visible = command == proto::Command::LayerAllVisible;
            }
            ++stats.applied;
            changed();
            break;
        case proto::Command::WidgetParameter: {
            const proto::LayerAddress a = c.address();
            const WidgetId widgetId = c.u32();
            const ParamId paramId = c.u16();
            const auto type = static_cast<ParamType>(c.u8());
            PropValue value = c.value(type);
            if (c.failed()) {
                structureError = true;
                break;
            }
            Layer* layer = def_.findLayer(a.layer, a.context);
            if (layer == nullptr) {
                logger()->warn("{}: unknown layer {} / {}", proto::commandName(block.id), a.layer, a.context);
                reportError(proto::Command::ErrLayerUnknown, block.id);
                break;
            }
            Widget* widget = layer->findWidget(widgetId);
            if (widget == nullptr) {
                logger()->warn("layer {}: unknown widget {}", a.layer, widgetId);
                reportError(proto::Command::ErrWidgetUnknown, block.id);
                break;
            }
            const ParamSpec* spec = lib().findById(widget->type, paramId);
            if (spec == nullptr || !spec->runtime) {
                logger()->warn("widget {} ({}): parameter {:#x} is not runtime-settable", widgetId, widget->type,
                               paramId);
                reportError(proto::Command::ErrParameterUnknown, block.id);
                break;
            }
            if (!proto::typeMatches(spec->type, value)) {
                logger()->warn("widget {}: parameter {} expects {}", widgetId, spec->name, paramName(spec->type));
                reportError(proto::Command::ErrParameterTypeMismatch, block.id);
                break;
            }
            if (options_.strictActivation && !layer->active) {
                logger()->warn("layer {} is not active; parameter change refused", a.layer);
                reportError(proto::Command::ErrLayerNotActive, block.id);
                break;
            }
            if (const Prop* old = widget->find(spec->name); old != nullptr) {
                logger()->debug("layer {} widget {}.{}: {} -> {}", a.layer, widgetId, spec->name, toString(old->value),
                                toString(value));
            } else {
                logger()->debug("layer {} widget {}.{} = {}", a.layer, widgetId, spec->name, toString(value));
            }
            widget->set(spec->name, value);
            ++stats.applied;
            changed();
            break;
        }
        default:
            logger()->warn("unused command {:#x}", block.id);
            reportError(proto::Command::ErrUnusedCommand, block.id);
            break;
        }
    }
    if (structureError || !reader.valid()) {
        logger()->warn("invalid command structure ({})", reader.error());
        reportError(proto::Command::ErrInvalidCommandStructure, block.id);
    }
    // nothing to send back when every block was accepted
    reply = stats.errors > 0 ? w.finish() : std::vector<std::byte>{};
    if (stats.blocks > 0) {
        logger()->info("message: {} block(s), {} applied, {} error(s)", stats.blocks, stats.applied, stats.errors);
    }
    return stats;
}

std::vector<std::byte> CdsRuntime::applyMessage(std::span<const std::byte> message)
{
    std::vector<std::byte> reply;
    applyMessage(message, reply);
    return reply;
}

bool CdsRuntime::setParameter(Layer& /*layer*/, Widget& widget, std::string_view name,
                              const PropValue& value, std::string* error)
{
    const ParamSpec* spec = lib().findParam(widget.type, name);
    if (spec == nullptr) {
        if (error != nullptr) *error = "unknown parameter '" + std::string(name) + "' for " + widget.type;
        return false;
    }
    if (!spec->runtime) {
        if (error != nullptr) *error = spec->name + " cannot be changed at runtime";
        return false;
    }
    const PropValue coerced = coerceValue(*spec, value);
    if (std::holds_alternative<std::monostate>(coerced)) {
        if (error != nullptr) *error = "value does not fit " + spec->name + " (" + std::string(paramName(spec->type)) + ")";
        return false;
    }
    widget.set(spec->name, coerced);
    changed();
    return true;
}

bool CdsRuntime::setParameter(Layer& layer, Widget& widget, ParamId param, const PropValue& value, std::string* error)
{
    const ParamSpec* spec = lib().findById(widget.type, param);
    if (spec == nullptr) {
        if (error != nullptr) *error = "unknown parameter id for " + widget.type;
        return false;
    }
    return setParameter(layer, widget, spec->name, value, error);
}

bool CdsRuntime::setLayerVisible(LayerId layerId, ContextId context, bool visible)
{
    if (Layer* layer = def_.findLayer(layerId, context); layer != nullptr) {
        layer->visible = visible;
        changed();
        return true;
    }
    return false;
}

bool CdsRuntime::setLayerActive(LayerId layerId, ContextId context, bool active)
{
    if (Layer* layer = def_.findLayer(layerId, context); layer != nullptr) {
        layer->active = active;
        changed();
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// events produced on the display
// ---------------------------------------------------------------------------

void CdsRuntime::pushWidgetEvent(const Layer& layer, const Widget& widget, std::string_view paramName)
{
    const ParamSpec* spec = lib().findParam(widget.type, paramName);
    if (spec == nullptr) return;
    const Prop* p = widget.find(spec->name);
    if (p == nullptr) {
        pushWidgetEvent(layer, widget, paramName, parseValue(*spec, spec->defaultValue, &def_.palette));
        return;
    }
    pushWidgetEvent(layer, widget, paramName, p->value);
}

void CdsRuntime::appendNotification(const std::function<void(proto::MessageWriter&)>& fill)
{
    const proto::Endian endian = options_.bigEndian ? proto::Endian::Big : proto::Endian::Little;
    proto::MessageWriter w(endian);
    if (!notifications_.empty()) {
        // keep the blocks queued so far (drop the old header, finish() writes a new one)
        w.bytes(std::span<const std::byte>(notifications_).subspan(proto::headerSize));
    }
    fill(w);
    notifications_ = w.finish();
}

void CdsRuntime::pushWidgetEvent(const Layer& layer, const Widget& widget, std::string_view paramName,
                                 const PropValue& value)
{
    const ParamSpec* spec = lib().findParam(widget.type, paramName);
    if (spec == nullptr) return;
    appendNotification([&](proto::MessageWriter& w) {
        w.beginBlock(static_cast<std::uint32_t>(proto::Command::NotifyWidgetEvent));
        pushLayerAddress(w, layer, widget);
        w.u16(spec->id);
        w.u8(static_cast<std::uint8_t>(spec->type));
        w.value(spec->type, value);
        w.endBlock();
    });
    logger()->info("event: layer {} widget {} ({}).{} = {}", layer.id, widget.id, widget.type, spec->name,
                   toString(value));
    if (onNotification) onNotification();
}

void CdsRuntime::pushLayerEvent(const Layer& layer, std::string_view eventName)
{
    appendNotification([&](proto::MessageWriter& w) {
        w.beginBlock(static_cast<std::uint32_t>(proto::Command::NotifyLayerEvent));
        w.address(layer.id, layer.context);
        w.string(eventName);
        w.endBlock();
    });
    if (onNotification) onNotification();
}

std::vector<std::byte> CdsRuntime::takeNotifications()
{
    std::vector<std::byte> out;
    out.swap(notifications_);
    return out;
}

// ---------------------------------------------------------------------------
// user interaction
// ---------------------------------------------------------------------------

void CdsRuntime::toggle(Layer& layer, Widget& widget)
{
    const bool state = !widget.boolean("A661_STATE", false);
    widget.set("A661_STATE", PropValue(state));
    changed();
    pushWidgetEvent(layer, widget, "A661_STATE", PropValue(state));
}

void CdsRuntime::dragValue(Layer& layer, Widget& widget, double x, double y)
{
    const Extent s = effectiveExtent(widget);
    const double min = static_cast<double>(widget.integer("A661_MIN_VALUE", 0));
    const double max = static_cast<double>(widget.integer("A661_MAX_VALUE", 10000));
    const bool vertical = widget.integer("A661_ORIENTATION", 0) == 1;
    const double pos = vertical ? y - static_cast<double>(widget.posY()) : x - static_cast<double>(widget.posX());
    const double len = static_cast<double>(vertical ? s.h : s.w);
    double ratio = len > 0 ? pos / len : 0.0;
    ratio = std::clamp(ratio, 0.0, 1.0);
    const auto value = static_cast<std::int64_t>(std::llround(min + ratio * (max - min)));
    if (value == widget.integer("A661_VALUE", 0)) return;
    widget.set("A661_VALUE", PropValue(value));
    changed();
    pushWidgetEvent(layer, widget, "A661_VALUE", PropValue(value));
}

void CdsRuntime::commitText(Layer& layer, Widget& widget, std::string_view text)
{
    std::string value(text);
    if (const auto maxLen = static_cast<std::size_t>(widget.integer("MaxStringLength", 0)); maxLen > 0) {
        if (value.size() > maxLen) value.resize(maxLen);
    }
    if (value == widget.text("A661_VALUE")) return;
    widget.set("A661_VALUE", PropValue(value));
    changed();
    pushWidgetEvent(layer, widget, "A661_VALUE", PropValue(value));
}

void CdsRuntime::selectEntry(Layer& layer, Widget& widget, int entry)
{
    const auto count = static_cast<int>(splitList(widget.text("Entries")).size());
    const auto selected = static_cast<std::int64_t>(std::clamp(entry, 0, std::max(count - 1, 0)));
    if (selected == widget.integer("SelectedEntry", 0)) return;
    widget.set("SelectedEntry", PropValue(selected));
    changed();
    pushWidgetEvent(layer, widget, "SelectedEntry", PropValue(selected));
}

void CdsRuntime::handlePointer(Layer& layer, Widget& widget, PointerAction action, double x, double y)
{
    if (!widget.isEnabled()) {
        return;
    }
    const bool isDown = action == PointerAction::Down;
    const bool isUp = action == PointerAction::Up;
    if (widget.type == "A661_PUSH_BUTTON") {
        if (isDown) {
            pressedLayers_.insert(layer.id);
            pressed_.insert(widget.id);
            pushWidgetEvent(layer, widget, "A661_EVENT", PropValue(std::int64_t{1}));
            changed();
        } else if (isUp && pressed_.contains(widget.id)) {
            pressed_.erase(widget.id);
            pushWidgetEvent(layer, widget, "A661_EVENT", PropValue(std::int64_t{2}));
            changed();
        }
        return;
    }
    if (widget.type == "A661_TOGGLE_BUTTON" || widget.type == "A661_CHECK_BOX") {
        if (isDown) {
            pressedLayers_.insert(layer.id);
            pressed_.insert(widget.id);
            changed();
        } else if (isUp && pressed_.contains(widget.id)) {
            pressed_.erase(widget.id);
            toggle(layer, widget);
        }
        return;
    }
    if (widget.type == "A661_RADIO_BUTTON") {
        if (isDown) {
            pressed_.insert(widget.id);
            changed();
        } else if (isUp && pressed_.contains(widget.id)) {
            pressed_.erase(widget.id);
            const bool state = !widget.boolean("A661_STATE", false);
            // switching on a radio button switches its siblings off
            if (state && widget.parent != nullptr) {
                for (auto& top : layer.widgets) {
                    if (Widget* container = findContainer(top, widget.parent); container != nullptr) {
                        for (auto& sibling : container->children) {
                            if (sibling.id != widget.id && sibling.type == "A661_RADIO_BUTTON"
                                && sibling.boolean("A661_STATE", false)) {
                                sibling.set("A661_STATE", PropValue(false));
                            }
                        }
                    }
                }
            }
            widget.set("A661_STATE", PropValue(state));
            changed();
            pushWidgetEvent(layer, widget, "A661_STATE", PropValue(state));
        }
        return;
    }
    if (widget.type == "A661_SLIDER" || widget.type == "A661_SCROLL_BAR") {
        if (isDown || action == PointerAction::Enter) {
            dragValue(layer, widget, x, y);
        }
        return;
    }
    // edit boxes and combo boxes are edited through commitText()/selectEntry()
}

bool CdsRuntime::isPressed(const Layer& layer, WidgetId widget) const
{
    return pressedLayers_.contains(layer.id) && pressed_.contains(widget);
}

} // namespace arinc661
