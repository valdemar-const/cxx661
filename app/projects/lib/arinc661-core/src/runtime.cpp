#include "arinc661/core/runtime.h"

#include <algorithm>
#include <unordered_set>

#include "arinc661/core/logging.h"

namespace arinc661 {

namespace {

using catalog::EventStructure;
using catalog::ParamStructure;
using catalog::WireType;

const std::int64_t* intOf(const PropValue& value)
{
    return get_if<std::int64_t>(&value);
}

/// Value of a parameter as read from a widget (for event parameters).
PropValue paramValue(const Widget& widget, std::string_view arincId, const WidgetCatalog& catalog)
{
    if (const catalog::ParamDef* def = catalog.findParamByArincId(widget.type, arincId)) {
        if (const Prop* p = widget.find(def->name)) return p->value;
    }
    return std::monostate{};
}

/// Wire types of the parameters an event carries.
std::vector<WireType> eventTypes(const WidgetCatalog& catalog, const std::string& type, const catalog::EventDef& event)
{
    std::vector<WireType> types;
    for (std::size_t i = 0; i < event.paramCount; ++i) {
        WireType wireType = WireType::Long;
        if (const catalog::ParamDef* def = catalog.findParamByArincId(type, event.params[i])) wireType = def->type;
        types.push_back(wireType);
    }
    return types;
}

} // namespace

CdsRuntime::CdsRuntime(CdsDefinition& def, RuntimeOptions options) : def_(def), options_(options)
{
    if (!options.autoVisible) {
        for (auto& layer : def_.layers) layer.visible = false;
    }
}

void CdsRuntime::changed()
{
    ++revision_;
    if (onChanged) onChanged();
}

std::string CdsRuntime::describe(const PropValue& value)
{
    return toString(value);
}

void CdsRuntime::record(RuntimeTrace::Kind kind, const proto::LayerBlock& block, WidgetId widget, std::uint16_t id,
                        std::string text)
{
    RuntimeTrace entry;
    entry.kind = kind;
    entry.layer = block.layer;
    entry.context = block.context;
    entry.widget = widget;
    entry.id = id;
    entry.text = std::move(text);
    trace.push_back(std::move(entry));
    if (trace.size() > maxTrace) trace.erase(trace.begin(), trace.end() - static_cast<std::ptrdiff_t>(maxTrace));
}

void CdsRuntime::sendError(proto::MessageWriter& writer, const proto::LayerBlock& block, std::uint16_t errorType,
                           const std::string& reason)
{
    proto::writeException(writer, errorType);
    record(RuntimeTrace::Kind::Error, block, 0, errorType, reason);
}

// --- parameters -----------------------------------------------------------------------

bool CdsRuntime::applyArray(const Widget& widget, const catalog::MessageDef& message, std::vector<PropValue>& cells,
                            std::string& error)
{
    const WidgetCatalog& catalog = def_.widgets();
    // the array properties the cells update, in the order of the message parts
    std::vector<Prop*> targets;
    for (std::size_t i = 0; i < message.partCount; ++i) {
        const catalog::ParamDef* def = catalog.findParamByArincId(widget.type, message.parts[i]);
        if (def == nullptr) {
            error = "unknown parameter " + std::string(message.parts[i]);
            return false;
        }
        targets.push_back(const_cast<Prop*>(widget.find(def->name)));
    }
    for (const auto& cell : cells) {
        const auto* structure = get_if<StructValue>(&cell);
        if (structure == nullptr) continue;
        std::int64_t index = 0;
        if (const PropValue* v = structure->find("Index")) {
            if (const auto* i = intOf(*v)) index = *i;
        }
        const PropValue* value1 = structure->find("Value");
        const PropValue* value2 = structure->find("Value2");
        const PropValue* string = structure->find("String");
        const PropValue* enable = structure->find("Enable");
        const auto setInt = [&](Prop* target, std::int64_t value) {
            if (target == nullptr) return;
            auto* array = get_if<std::vector<std::int64_t>>(&target->value);
            if (array == nullptr) target->value = std::vector<std::int64_t>{};
            array = get_if<std::vector<std::int64_t>>(&target->value);
            if (static_cast<std::size_t>(index) >= array->size()) array->resize(static_cast<std::size_t>(index) + 1, 0);
            (*array)[static_cast<std::size_t>(index)] = value;
        };
        const auto setString = [&](Prop* target, const std::string& value) {
            if (target == nullptr) return;
            auto* array = get_if<std::vector<std::string>>(&target->value);
            if (array == nullptr) target->value = std::vector<std::string>{};
            array = get_if<std::vector<std::string>>(&target->value);
            if (static_cast<std::size_t>(index) >= array->size()) array->resize(static_cast<std::size_t>(index) + 1);
            (*array)[static_cast<std::size_t>(index)] = value;
        };
        switch (message.structure) {
        case ParamStructure::StringArray:
            if (string != nullptr) setString(targets.empty() ? nullptr : targets[0], toString(*string));
            break;
        case ParamStructure::EntryArray:
            if (enable != nullptr && targets.size() > 0) setInt(targets[0], *intOf(*enable));
            if (string != nullptr && targets.size() > 1) setString(targets[1], toString(*string));
            break;
        case ParamStructure::LongLongArray:
        case ParamStructure::BoundaryArray: {
            if (targets.empty()) break;
            auto* array = get_if<std::vector<std::int64_t>>(&targets[0]->value);
            if (array == nullptr) {
                targets[0]->value = std::vector<std::int64_t>{};
                array = get_if<std::vector<std::int64_t>>(&targets[0]->value);
            }
            const std::size_t per = message.structure == ParamStructure::BoundaryArray ? 3 : 2;
            const std::size_t base = static_cast<std::size_t>(index) * per;
            if (base + per > array->size()) array->resize(base + per, 0);
            (*array)[base] = value1 != nullptr && intOf(*value1) != nullptr ? *intOf(*value1) : 0;
            (*array)[base + 1] = value2 != nullptr && intOf(*value2) != nullptr ? *intOf(*value2) : 0;
            if (per == 3) {
                const PropValue* value3 = structure->find("Value3");
                (*array)[base + 2] = value3 != nullptr && intOf(*value3) != nullptr ? *intOf(*value3) : 0;
            }
            break;
        }
        default:
            if (value1 != nullptr && !targets.empty()) {
                if (const auto* i = intOf(*value1)) setInt(targets[0], *i);
            }
            break;
        }
    }
    for (Prop* target : targets) {
        if (target != nullptr) target->raw = toString(target->value);
    }
    return true;
}

bool CdsRuntime::setParameters(const proto::LayerBlock& block, Layer& layer, std::span<const std::uint8_t> content,
                               proto::MessageWriter& reply, ApplyStats& stats)
{
    const WidgetCatalog& catalog = def_.widgets();
    proto::Cursor cursor(content, reply.endian());
    const auto widgetId = static_cast<WidgetId>(cursor.u16());
    cursor.skip(2); // UnusedPad
    Widget* widget = layer.findWidget(widgetId);
    if (widget == nullptr) {
        sendError(reply, block, proto::ErrSetAborted, "undefined widget " + std::to_string(widgetId));
        ++stats.errors;
        return false;
    }
    std::string error;
    while (cursor.ok() && cursor.left() > 0) {
        const auto paramId = cursor.u16();
        const catalog::MessageDef* message = catalog.findMessage(widget->type, paramId);
        if (message == nullptr) {
            sendError(reply, block, proto::ErrSetAborted,
                      "undefined parameter " + hex(paramId) + " for widget " + std::to_string(widgetId));
            ++stats.errors;
            return false;
        }
        std::vector<WireType> types;
        for (std::size_t i = 0; i < message->partCount; ++i) {
            WireType type = WireType::Long;
            if (const catalog::ParamDef* def = catalog.findParamByArincId(widget->type, message->parts[i])) type = def->type;
            types.push_back(type);
        }
        std::vector<PropValue> values;
        if (!proto::readStructure(cursor, message->structure, types, values) || !cursor.ok()) {
            sendError(reply, block, proto::ErrSetAborted, "truncated parameter " + hex(paramId));
            ++stats.errors;
            return false;
        }
        bool applied = false;
        switch (message->structure) {
        case ParamStructure::StringArray:
        case ParamStructure::EntryArray:
        case ParamStructure::EnableArray:
        case ParamStructure::PictureArray:
        case ParamStructure::ShortArray:
        case ParamStructure::LongLongArray:
        case ParamStructure::BoundaryArray: {
            // an A661_STRING_ARRAY message of a scroll list / combo box is
            // written by some UAs as the EntryList structure (index + string):
            // apply the cells to the array properties
            std::string arrayError;
            applied = applyArray(*widget, *message, values, arrayError);
            if (!applied) error = arrayError;
            break;
        }
        case ParamStructure::AppData: {
            const catalog::ParamDef* def = message->partCount > 0 ? catalog.findParamByArincId(widget->type, message->parts[0]) : nullptr;
            Prop* target = def != nullptr ? widget->find(def->name) : nullptr;
            if (target != nullptr && !values.empty()) {
                target->value = values.front();
                target->raw = toString(values.front());
                applied = true;
            }
            break;
        }
        case ParamStructure::BufferOfParam:
        case ParamStructure::BufferOfItems:
        case ParamStructure::None:
        case ParamStructure::Void:
            applied = true; // accepted, not interpreted (map items)
            break;
        default:
            for (std::size_t i = 0; i < message->partCount && i < values.size(); ++i) {
                const catalog::ParamDef* def = catalog.findParamByArincId(widget->type, message->parts[i]);
                if (def == nullptr) continue;
                const PropValue normalized = coerceValue(*def, values[i]);
                if (holds_alternative<std::monostate>(normalized)) {
                    error = "value does not fit " + std::string(def->name);
                    break;
                }
                if (def->maxLength != nullptr && *def->maxLength != '\0') {
                    if (const auto* s = get_if<std::string>(&normalized)) {
                        if (const std::int64_t max = widget->integer(def->maxLength, 0); max > 0 && static_cast<std::int64_t>(s->size()) > max) {
                            error = "string longer than " + std::string(def->maxLength);
                            break;
                        }
                    }
                }
                if (Prop* p = widget->find(def->name); p != nullptr) {
                    p->value = normalized;
                    p->raw = toDfText(*def, normalized);
                } else {
                    widget->props.push_back(Prop{def->name, toDfText(*def, normalized), normalized});
                }
                applied = true;
            }
            break;
        }
        if (!applied) {
            sendError(reply, block, proto::ErrSetAborted,
                      error.empty() ? "wrong value for parameter " + hex(paramId) : error);
            ++stats.errors;
            return false;
        }
        ++stats.applied;
        std::string names;
        for (std::size_t i = 0; i < message->partCount; ++i) {
            if (!names.empty()) names += ",";
            const catalog::ParamDef* def = catalog.findParamByArincId(widget->type, message->parts[i]);
            names += def != nullptr ? def->name : message->parts[i];
        }
        std::string valueText;
        for (const auto& value : values) {
            if (!valueText.empty()) valueText += " ";
            valueText += describe(value);
        }
        record(RuntimeTrace::Kind::Set, block, widgetId, paramId, names + " = " + valueText);
        if (onParameterChanged) onParameterChanged(layer, *widget, names);
    }
    changed();
    return true;
}

bool CdsRuntime::applyRequest(const proto::LayerBlock& block, Layer& layer, std::span<const std::uint8_t> content,
                              proto::MessageWriter& reply, ApplyStats& stats)
{
    proto::Cursor cursor(content, reply.endian());
    while (cursor.ok() && cursor.left() > 0) {
        const auto requestId = cursor.u16();
        switch (requestId) {
        case proto::ReqLayerActive:
            cursor.skip(2);
            layer.active = true;
            record(RuntimeTrace::Kind::Request, block, 0, requestId, "layer active");
            pushLayerEvent(layer, proto::NoteLayerIsActive);
            break;
        case proto::ReqLayerInactive:
            cursor.skip(2);
            layer.active = false;
            record(RuntimeTrace::Kind::Request, block, 0, requestId, "layer inactive");
            pushLayerEvent(layer, proto::NoteLayerIsInactive);
            break;
        case proto::ReqLayerVisible:
            cursor.skip(2);
            layer.visible = true;
            record(RuntimeTrace::Kind::Request, block, 0, requestId, "layer visible");
            break;
        case proto::ReqFocusOnWidget: {
            const auto widgetId = static_cast<WidgetId>(cursor.u16());
            if (focusWidget(layer.id, widgetId)) {
                record(RuntimeTrace::Kind::Request, block, widgetId, requestId, "focus on widget");
            } else {
                sendError(reply, block, proto::ErrUaRequestAborted, "undefined widget for focus request");
                ++stats.errors;
                return false;
            }
            break;
        }
        case proto::ReqCursorOnWidget: {
            const auto widgetId = static_cast<WidgetId>(cursor.u16());
            cursor.skip(4); // OEM data
            record(RuntimeTrace::Kind::Request, block, widgetId, requestId, "cursor on widget");
            break;
        }
        default:
            cursor.skip(cursor.left());
            sendError(reply, block, proto::ErrUaRequestAborted, "invalid request " + hex(requestId));
            ++stats.errors;
            return false;
        }
        ++stats.applied;
    }
    changed();
    return true;
}

std::vector<std::uint8_t> CdsRuntime::applyMessage(std::span<const std::uint8_t> message, ApplyStats& stats)
{
    stats = {};
    // the byte order is a convention of the channel, but a UA may send the
    // other one: recognise it from the block size (it stays small)
    proto::Endian endian = options_.bigEndian ? proto::Endian::Big : proto::Endian::Little;
    if (message.size() >= 8) {
        bool malformedBig = false;
        bool malformedLittle = false;
        proto::MessageReader::blockSize(message, proto::Endian::Big, malformedBig);
        if (malformedBig) {
            proto::MessageReader::blockSize(message, proto::Endian::Little, malformedLittle);
            if (!malformedLittle) endian = proto::Endian::Little;
        }
    }
    proto::MessageReader reader(message, endian);
    proto::MessageWriter reply(endian);
    proto::LayerBlock block;
    while (reader.next(block)) {
        ++stats.blocks;
        Layer* layer = def_.findLayer(block.layer);
        if (layer == nullptr) {
            record(RuntimeTrace::Kind::Error, block, 0, proto::ErrSetAborted,
                   "undefined layer " + std::to_string(block.layer));
            ++stats.errors;
            continue;
        }
        layer->runtimeContext = block.context;
        proto::Cursor cursor(block.commands, endian);
        proto::CommandBlock command;
        std::string error;
        // error notifications of the block are collected apart: the reply
        // only gets a layer block when there is something to report
        proto::MessageWriter errors(endian);
        while (proto::MessageReader::nextCommand(block, cursor, command, error)) {
            switch (command.id) {
            case proto::CmdSetParameter:
                if (options_.strictActivation && !layer->active) {
                    record(RuntimeTrace::Kind::Set, block, 0, command.id, "layer not active: parameters ignored");
                    break;
                }
                setParameters(block, *layer, command.content, errors, stats);
                break;
            case proto::CmdUaRequest:
                applyRequest(block, *layer, command.content, errors, stats);
                break;
            default:
                sendError(errors, block, proto::ErrBadCommand, "unknown command " + hex(command.id));
                ++stats.errors;
                break;
            }
        }
        if (!error.empty()) {
            sendError(errors, block, proto::ErrBadCommand, error);
            ++stats.errors;
        }
        if (!errors.empty()) {
            reply.beginLayerBlock(block.layer, block.context);
            reply.bytes(errors.finish());
            reply.endLayerBlock();
        }
    }
    // queued layer notifications join the reply
    if (!notifications_.empty()) {
        const auto pending = takeNotifications();
        reply.bytes(pending);
    }
    return reply.finish();
}

std::vector<std::uint8_t> CdsRuntime::applyMessage(std::span<const std::uint8_t> message)
{
    ApplyStats stats;
    return applyMessage(message, stats);
}

// --- direct API ----------------------------------------------------------------------

bool CdsRuntime::setParameter(Layer& layer, Widget& widget, std::string_view paramName, const PropValue& value,
                              std::string* error)
{
    const WidgetCatalog& catalog = def_.widgets();
    const catalog::ParamDef* def = catalog.findParam(widget.type, paramName);
    if (def == nullptr) {
        if (error != nullptr) *error = "unknown parameter " + std::string(paramName) + " for " + widget.type;
        return false;
    }
    const catalog::MessageDef* message = def->hexId != 0 ? catalog.findMessage(widget.type, def->hexId) : nullptr;
    if (message == nullptr || !def->runtime) {
        if (error != nullptr) *error = std::string(paramName) + " is not a run-time parameter";
        return false;
    }
    const PropValue normalized = coerceValue(*def, value);
    if (holds_alternative<std::monostate>(normalized)) {
        if (error != nullptr) *error = "value does not fit " + std::string(paramName);
        return false;
    }
    const PropValue part = normalized;
    std::vector<catalog::WireType> types{def->type};
    proto::MessageWriter writer(options_.bigEndian ? proto::Endian::Big : proto::Endian::Little);
    writer.beginLayerBlock(static_cast<std::uint8_t>(layer.id), static_cast<std::uint16_t>(layer.runtimeContext));
    writer.beginCommand(proto::CmdSetParameter);
    writer.u16(static_cast<std::uint16_t>(widget.id));
    writer.pad(2);
    writer.u16(message->hexId);
    if (!proto::writeStructure(writer, message->structure, types, std::span<const PropValue>(&part, 1))) {
        if (error != nullptr) *error = "cannot encode " + std::string(paramName);
        return false;
    }
    writer.endCommand();
    writer.endLayerBlock();
    const auto bytes = writer.finish();
    ApplyStats stats;
    applyMessage(bytes, stats);
    if (stats.errors != 0) {
        if (error != nullptr && !trace.empty()) *error = trace.back().text;
        return false;
    }
    return true;
}

bool CdsRuntime::setLayerVisible(LayerId layerId, bool visible)
{
    Layer* layer = def_.findLayer(layerId);
    if (layer == nullptr) return false;
    layer->visible = visible;
    changed();
    return true;
}

bool CdsRuntime::setLayerActive(LayerId layerId, bool active)
{
    Layer* layer = def_.findLayer(layerId);
    if (layer == nullptr) return false;
    layer->active = active;
    if (options_.layerNotifications) pushLayerEvent(*layer, active ? proto::NoteLayerIsActive : proto::NoteLayerIsInactive);
    changed();
    return true;
}

bool CdsRuntime::focusWidget(LayerId layerId, WidgetId widgetId)
{
    Layer* layer = def_.findLayer(layerId);
    if (layer == nullptr) return false;
    Widget* widget = layer->findWidget(widgetId);
    if (widget == nullptr) return false;
    layer->focusWidget = widgetId;
    layer->walkWidgets([widgetId](Widget& w) {
        w.focused = w.id == widgetId;
        return true;
    });
    changed();
    return true;
}

// --- events -----------------------------------------------------------------------------

void CdsRuntime::pushWidgetEvent(const Layer& layer, Widget& widget, ParamHexId eventId, std::span<const PropValue> values)
{
    const WidgetCatalog& catalog = def_.widgets();
    const catalog::EventDef* event = catalog.findEvent(widget.type, eventId);
    proto::MessageWriter writer(options_.bigEndian ? proto::Endian::Big : proto::Endian::Little);
    writer.beginLayerBlock(static_cast<std::uint8_t>(layer.id), static_cast<std::uint16_t>(layer.runtimeContext));
    appendEvent(writer, layer, widget, eventId, values);
    writer.endLayerBlock();
    const auto bytes = writer.finish();
    notifications_.insert(notifications_.end(), bytes.begin(), bytes.end());
    std::string text;
    for (const auto& value : values) {
        if (!text.empty()) text += " ";
        text += describe(value);
    }
    RuntimeTrace entry;
    entry.kind = RuntimeTrace::Kind::Event;
    entry.layer = static_cast<std::uint8_t>(layer.id);
    entry.context = static_cast<std::uint16_t>(layer.runtimeContext);
    entry.widget = widget.id;
    entry.id = eventId;
    entry.text = (event != nullptr ? std::string(event->arincId) : hex(eventId)) + (text.empty() ? "" : " " + text);
    trace.push_back(std::move(entry));
    if (onNotification) onNotification();
}

void CdsRuntime::pushWidgetEvent(const Layer& layer, Widget& widget, std::string_view eventArincId)
{
    const WidgetCatalog& catalog = def_.widgets();
    for (const catalog::EventDef* event : catalog.events(widget.type)) {
        if (eventArincId == event->arincId) {
            std::vector<PropValue> values;
            const auto types = eventTypes(catalog, widget.type, *event);
            for (std::size_t i = 0; i < event->paramCount; ++i) {
                PropValue value = paramValue(widget, event->params[i], catalog);
                if (holds_alternative<std::monostate>(value)) {
                    value = types[i] == WireType::String ? PropValue(std::string{}) : PropValue(std::int64_t(0));
                }
                values.push_back(std::move(value));
            }
            pushWidgetEvent(layer, widget, event->hexId, values);
            return;
        }
    }
}

void CdsRuntime::appendEvent(proto::MessageWriter& writer, const Layer& layer, const Widget& widget, ParamHexId eventId,
                             std::span<const PropValue> values)
{
    const WidgetCatalog& catalog = def_.widgets();
    const catalog::EventDef* event = catalog.findEvent(widget.type, eventId);
    EventStructure structure = event != nullptr ? event->structure : EventStructure::Empty;
    std::vector<WireType> types;
    if (event != nullptr) types = eventTypes(catalog, widget.type, *event);
    writer.beginCommand(proto::NotifyWidgetEvent);
    writer.u16(static_cast<std::uint16_t>(widget.id));
    writer.u16(0); // EventOrigin: OEM defined, not used
    writer.u16(eventId);
    const auto value = [&](std::size_t index) -> const PropValue& {
        static const PropValue empty{};
        return index < values.size() ? values[index] : empty;
    };
    switch (structure) {
    case EventStructure::Empty:
        writer.pad(2);
        break;
    case EventStructure::UChar:
        writer.scalar(types.empty() ? WireType::UChar : types[0], value(0));
        writer.pad(1);
        break;
    case EventStructure::UShort:
        writer.scalar(types.empty() ? WireType::UShort : types[0], value(0));
        break;
    case EventStructure::UShort2:
        writer.scalar(types.empty() ? WireType::UShort : types[0], value(0));
        writer.scalar(types.size() < 2 ? WireType::UShort : types[1], value(1));
        writer.pad(2);
        break;
    case EventStructure::ULong:
        writer.pad(2);
        writer.scalar(types.empty() ? WireType::ULong : types[0], value(0));
        break;
    case EventStructure::String:
        writer.string(get_if<std::string>(&value(0)) != nullptr ? *get_if<std::string>(&value(0)) : describe(value(0)));
        break;
    case EventStructure::UShortArray: {
        std::vector<std::int64_t> items;
        if (const auto* array = get_if<std::vector<std::int64_t>>(&value(0))) items = *array;
        else if (const auto* i = intOf(value(0))) items = {*i};
        writer.u16(static_cast<std::uint16_t>(items.size()));
        for (const auto item : items) writer.u16(static_cast<std::uint16_t>(item));
        break;
    }
    case EventStructure::Coordinates:
    case EventStructure::Synchronization:
        writer.pad(2);
        writer.scalar(WireType::Long, value(0));
        writer.scalar(WireType::Long, value(1));
        if (structure == EventStructure::Synchronization) {
            writer.scalar(WireType::UChar, value(2));
            writer.pad(3);
        }
        break;
    case EventStructure::GestureSimple:
    case EventStructure::GestureDouble:
    case EventStructure::GestureDrag:
    case EventStructure::GestureFlick:
    case EventStructure::GestureDirFlick:
    case EventStructure::CursorEntry: {
        // gesture: state (uchar), pad, x, y [, x2, y2 ...]
        const int extra = structure == EventStructure::GestureSimple ? 0 : structure == EventStructure::GestureFlick ? 3 : 1;
        writer.scalar(WireType::UChar, value(0));
        writer.pad(1);
        writer.scalar(WireType::Long, value(1));
        writer.scalar(WireType::Long, value(2));
        for (int i = 0; i < extra; ++i) writer.scalar(WireType::Long, value(static_cast<std::size_t>(3 + i)));
        break;
    }
    }
    writer.endCommand();
}

void CdsRuntime::pushLayerEvent(const Layer& layer, std::uint16_t noteId)
{
    proto::MessageWriter writer(options_.bigEndian ? proto::Endian::Big : proto::Endian::Little);
    writer.beginLayerBlock(static_cast<std::uint8_t>(layer.id), static_cast<std::uint16_t>(layer.runtimeContext));
    writer.beginCommand(proto::NotifyLayerEvent);
    writer.u16(noteId);
    if (noteId == proto::NoteCyclicActivation) {
        writer.pad(2);
        writer.u32(0);
        writer.u32(0);
    } else {
        writer.pad(2);
    }
    writer.endCommand();
    writer.endLayerBlock();
    const auto bytes = writer.finish();
    notifications_.insert(notifications_.end(), bytes.begin(), bytes.end());
    RuntimeTrace entry;
    entry.kind = RuntimeTrace::Kind::Note;
    entry.layer = static_cast<std::uint8_t>(layer.id);
    entry.context = static_cast<std::uint16_t>(layer.runtimeContext);
    entry.id = noteId;
    entry.text = std::string(proto::noteName(noteId));
    trace.push_back(std::move(entry));
    if (onNotification) onNotification();
}

std::vector<std::uint8_t> CdsRuntime::takeNotifications()
{
    std::vector<std::uint8_t> out;
    out.swap(notifications_);
    return out;
}

// --- interaction -----------------------------------------------------------------------

bool contains(const Widget& widget, double x, double y)
{
    const Extent extent = effectiveExtent(widget);
    double left = static_cast<double>(widget.posX());
    double top = static_cast<double>(widget.posY());
    if (widget.type.starts_with("A661_GP_") && widget.find("PosXStart") != nullptr) {
        left = static_cast<double>(widget.integer("PosXStart", 0));
        top = static_cast<double>(widget.integer("PosYStart", 0));
    }
    return x >= left && y >= top && x < left + static_cast<double>(extent.w) && y < top + static_cast<double>(extent.h);
}

namespace {

/// The deepest visible widget under the point (children win over their
/// container: a button inside a panel is the one that was hit), `nullptr`
/// when the subtree holds none.
const Widget* deepestAt(const Widget& widget, double x, double y, bool requireEnabled)
{
    if (!widget.effectivelyVisible() || (requireEnabled && !widget.isEnabled())) return nullptr;
    for (auto it = widget.children.rbegin(); it != widget.children.rend(); ++it) {
        if (const Widget* hit = deepestAt(*it, x, y, requireEnabled)) return hit;
    }
    return contains(widget, x, y) ? &widget : nullptr;
}

} // namespace

const Widget* hitTest(const Layer& layer, double x, double y, bool requireEnabled)
{
    // the last widgets of the layer are drawn on top: they are hit first
    for (auto it = layer.widgets.rbegin(); it != layer.widgets.rend(); ++it) {
        if (const Widget* hit = deepestAt(*it, x, y, requireEnabled)) return hit;
    }
    return nullptr;
}

Widget* hitTest(Layer& layer, double x, double y, bool requireEnabled)
{
    return const_cast<Widget*>(hitTest(static_cast<const Layer&>(layer), x, y, requireEnabled));
}

void CdsRuntime::handlePointer(Layer& layer, Widget& widget, PointerAction action, double x, double y)
{
    const bool button = widget.type == "A661_PUSH_BUTTON" || widget.type == "A661_PICTURE_PUSH_BUTTON" ||
                        widget.type == "A661_ACTIVE_AREA";
    if (button) {
        if (action == PointerAction::Down) {
            widget.pressed = true;
            pressed_.push_back(widget.id);
        } else if (action == PointerAction::Up && widget.pressed) {
            widget.pressed = false;
            std::erase(pressed_, widget.id);
            pushWidgetEvent(layer, const_cast<Widget&>(widget), "A661_EVT_SELECTION");
        }
        changed();
        return;
    }
    if (isButtonLike(widget) && (action == PointerAction::Down || action == PointerAction::Up)) {
        if (action == PointerAction::Down) toggle(layer, widget);
        return;
    }
    if ((widget.type == "A661_SLIDER" || widget.type == "A661_SCROLL_LIST") && action == PointerAction::Move) {
        dragValue(layer, widget, x, y);
    }
}

void CdsRuntime::toggle(Layer& layer, Widget& widget)
{
    const auto flip = [&](const char* name, std::int64_t selected, std::int64_t unselected, const char* event) {
        const bool state = widget.integer(name, 0) != 0;
        widget.set(name, PropValue(state ? unselected : selected), def_.widgets());
        pushWidgetEvent(layer, widget, event);
        changed();
    };
    if (widget.type == "A661_TOGGLE_BUTTON" || widget.type == "A661_PICTURE_TOGGLE_BUTTON") {
        flip("InnerState", 1, 0, "A661_EVT_STATE_CHANGE");
    } else if (widget.type == "A661_CHECK_BUTTON") {
        flip("CheckButtonState", 1, 0, "A661_EVT_STATE_CHANGE");
    } else if (widget.type == "A661_MULTI_STATE_BUTTON") {
        const std::int64_t count = widget.integer("NumberOfStates", 2);
        const std::int64_t next = (widget.integer("ButtonState", 0) + 1) % std::max<std::int64_t>(count, 1);
        widget.set("ButtonState", PropValue(next), def_.widgets());
        pushWidgetEvent(layer, widget, "A661_EVT_STATE_CHANGE");
        changed();
    }
}

void CdsRuntime::dragValue(Layer& layer, Widget& widget, double x, double y)
{
    if (widget.type != "A661_SLIDER") return;
    const Extent extent = effectiveExtent(widget);
    const double minimum = widget.real("MinValue", 0.0);
    const double maximum = widget.real("MaxValue", 100.0);
    double ratio = 0.0;
    if (widget.integer("Orientation", 0) == 0 || widget.text("Orientation") == "A661_LEFT_TO_RIGHT") {
        ratio = extent.w > 0 ? (x - static_cast<double>(widget.posX())) / static_cast<double>(extent.w) : 0.0;
    } else {
        ratio = extent.h > 0 ? (y - static_cast<double>(widget.posY())) / static_cast<double>(extent.h) : 0.0;
    }
    ratio = std::clamp(ratio, 0.0, 1.0);
    widget.set("Value", PropValue(minimum + ratio * (maximum - minimum)), def_.widgets());
    pushWidgetEvent(layer, widget, "A661_EVT_VALUE_CHANGE");
    changed();
}

void CdsRuntime::commitText(Layer& layer, Widget& widget, std::string_view text)
{
    if (widget.type == "A661_EDIT_BOX_TEXT" || widget.type == "A661_EDIT_BOX_MASKED" || widget.type == "A661_EDIT_BOX_MULTILINE") {
        widget.set("LabelString", PropValue(std::string(text)), def_.widgets());
    } else if (widget.type == "A661_EDIT_BOX_NUMERIC" || widget.type == "A661_EDIT_BOX_NUMERIC_BCD") {
        if (auto value = parseReal(text)) widget.set("Value", PropValue(*value), def_.widgets());
        widget.set("LabelString", PropValue(std::string(text)), def_.widgets());
    } else if (widget.type == "A661_COMBO_BOX_EDIT") {
        widget.set("LabelString", PropValue(std::string(text)), def_.widgets());
    } else {
        return;
    }
    pushWidgetEvent(layer, widget, "A661_EVT_STRING_CONFIRMED");
    changed();
}

void CdsRuntime::selectEntry(Layer& layer, Widget& widget, int entry)
{
    if (widget.type != "A661_COMBO_BOX" && widget.type != "A661_COMBO_BOX_EDIT" && widget.type != "A661_SCROLL_LIST") return;
    widget.set("SelectedEntry", PropValue(static_cast<std::int64_t>(entry)), def_.widgets());
    pushWidgetEvent(layer, widget, "A661_EVT_SEL_ENTRY_CHANGE");
    changed();
}

bool CdsRuntime::isPressed(const Layer& layer, WidgetId widget) const
{
    return std::find(pressed_.begin(), pressed_.end(), widget) != pressed_.end();
}

} // namespace arinc661
