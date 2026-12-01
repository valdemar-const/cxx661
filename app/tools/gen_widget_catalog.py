#!/usr/bin/env python3
"""Generate the ARINC 661 widget catalogue of the C++ toolkit.

The catalogue holds the facts of the ARINC 661 widget library that the
protocol and the Definition Files rely on: the hexadecimal identifiers of the
widget types, of their runtime parameters and of their events, the data type
of every parameter, which parameters a User Application may change at runtime
and with which parameter structure, and the supplement range of each item.

The facts are read from a widget definition file in the format used by the
j661 reference implementation (``arincWidgets.xml``, ARINC 661 Supplement 2
to 8). That file mirrors the tables of ARINC 661 Part 1, section 3 "Widget
Library" and section 4.6 "Keywords"; regenerate whenever the library changes:

    python3 tools/gen_widget_catalog.py path/to/arincWidgets.xml \
        projects/lib/arinc661-core/include/arinc661/core/catalog_data.h \
        projects/lib/arinc661-core/src/catalog_data.cpp

Only identifiers, types and flags are taken over; the layout of the generated
tables is this project's own. The output is C++ source: do not edit it by
hand.
"""

from __future__ import annotations

import argparse
import sys
import xml.etree.ElementTree as ET
from dataclasses import dataclass, field
from pathlib import Path

# ---------------------------------------------------------------------------
# C++ kinds
# ---------------------------------------------------------------------------

# coded (wire) type of a parameter, by the type name of the definition file
WIRE_TYPES = {
    "bool": "Bool",
    "uchar": "UChar",
    "char": "Char",
    "short": "Short",
    "ushort": "UShort",
    "long": "Long",
    "ulong": "ULong",
    "float": "Float",
    "longlong": "LongLong",
    "bcd": "Bcd",
    "string": "String",
    "stringArray": "StringArray",
    "boolArray": "BoolArray",
    "ucharArray": "BoolArray",
    "ushortArray": "UShortArray",
    "longArray": "LongArray",
    "ulongArray": "LongArray",
    "longlongArray": "LongLongArray",
    "floatfloatArray": "LongLongArray",
    "fr180": "Fr180",
    "fr32768": "Fr32768",
    "fr1": "Fr1",
    "scaledInt": "Long",
    "fr180Array": "FloatArray",
    "pictureArray": "LongArray",
    "symbolArray": "LongArray",
    "widgetIDArray": "UShortArray",
    "bufferArray": "Buffer",
    "bufferOfParam": "Buffer",
    "bufferOfHorzItems": "Buffer",
    "bufferOfVertItems": "Buffer",
    "bufferStruct": "BufferStruct",
    "runtimeParam": "String",
    "runtimeParamOrUShort": "String",
    "defaultStyles": "Struct",
    "endFlag": "Bool",
    "symbolType": "UChar",
    "word": "UShort",
    "widgetType": "String",
    "parentId": "UShort",
    "widgetId": "UShort",
    "widgetIdRef": "UShort",
    "connectorId": "UShort",
    "sourceRef": "UShort",
    "freqIndex": "UChar",
    "lineStyleId": "UChar",
    "blinkId": "UChar",
    "clipId": "UChar",
    "colorId": "UChar",
    "fontId": "UChar",
    "pictureId": "UShort",
    "symbolId": "UShort",
    "styleSet": "UShort",
    "void": "Void",
}

# what an integer parameter means (how the renderer / editor shows it)
API_TYPES = {
    "colorId": "Color",
    "fontId": "Font",
    "pictureId": "Picture",
    "symbolId": "Symbol",
    "clipId": "Clip",
    "blinkId": "Blink",
    "lineStyleId": "LineStyle",
    "styleSet": "StyleSet",
    "widgetIdRef": "WidgetRef",
    "parentId": "WidgetRef",
    "freqIndex": "Frequency",
}

# id of a <paramStructBlock> -> C++ enumerator
PARAM_STRUCTS = {
    "byte_1": "Byte1",
    "byte_2": "Byte2",
    "byte_4": "Byte4",
    "byte_8": "Byte8",
    "byte_8A": "Byte8",
    "string": "String",
    "stringArray": "StringArray",
    "entryArray": "EntryArray",
    "enableArray": "EnableArray",
    "pictureArray": "PictureArray",
    "shortArray": "ShortArray",
    "byte_2_array": "ShortArray",
    "byte_8_array": "LongLongArray",
    "appData": "AppData",
    "boundaryArray": "BoundaryArray",
    "bufferOfParam": "BufferOfParam",
    "bufferOfItems": "BufferOfItems",
    "void": "Void",
}

EVENT_STRUCTS = {
    "empty": "Empty",
    "uchar": "UChar",
    "ushort": "UShort",
    "ushort2": "UShort2",
    "ulong": "ULong",
    "string": "String",
    "ushortArray": "UShortArray",
    "coordinates": "Coordinates",
    "synchronization": "Synchronization",
    "gestureSimple": "GestureSimple",
    "gestureDouble": "GestureDouble",
    "gestureDrag": "GestureDrag",
    "gestureFlick": "GestureFlick",
    "gestureDirFlick": "GestureDirFlick",
    "cursorEntryEvent": "CursorEntry",
}

CATEGORIES = {"container": "Container", "interactive": "Interactive", "graphic": "Graphic",
              "map": "Map", "misc": "Misc"}

PROTO_KEYWORDS = [
    "A661_DF_MAGIC_NUMBER", "A661_BEGIN_BLOCK", "A661_END_BLOCK", "A661_BEGIN_LAYER_BLOCK",
    "A661_END_LAYER_BLOCK", "A661_BEGIN_CHARSET_ENCODING_BLOCK", "A661_END_CHARSET_ENCODING_BLOCK",
    "A661_BEGIN_SYMBOL_BLOCK", "A661_END_SYMBOL_BLOCK", "A661_CMD_CREATE", "A661_CMD_CREATE_SYMBOL",
    "A661_CMD_SET_PARAMETER", "A661_CMD_UA_REQUEST", "A661_NOTIFY_WIDGET_EVENT",
    "A661_NOTIFY_LAYER_EVENT", "A661_NOTIFY_EXCEPTION", "A661_REQ_LAYER_ACTIVE", "A661_REQ_LAYER_INACTIVE",
    "A661_REQ_LAYER_VISIBLE", "A661_REQ_FOCUS_ON_WIDGET", "A661_REQ_CURSOR_ON_WIDGET",
    "A661_NOTE_LAYER_IS_ACTIVE", "A661_NOTE_LAYER_IS_INACTIVE", "A661_NOTE_REINIT_LAYER_DATA",
    "A661_NOTE_CYCLIC_ACTIVATION", "A661_NOTE_CONNECTOR_DATA", "A661_ERR_BAD_COMMAND",
    "A661_ERR_CREATE_ABORTED", "A661_ERR_EXTEND_ABORTED", "A661_ERR_SET_ABORTED",
    "A661_ERR_UA_REQUEST_ABORTED", "A661_ERR_MEMORY_OVERLOAD", "A661_ERR_PROCESS_OVERLOAD",
    "A661_ERR_RENDERING_OVERLOAD",
]


# ---------------------------------------------------------------------------
# Reading
# ---------------------------------------------------------------------------

def supp_range(text: str | None) -> tuple[int, int]:
    """'3+' -> (3, 255), '2-4' -> (2, 4), '2' -> (2, 2)."""
    if not text:
        return 1, 255
    if text.endswith("+"):
        return int(text[:-1]), 255
    if "-" in text:
        low, high = text.split("-", 1)
        return int(low), int(high)
    value = int(text)
    return value, value


def intersect(a: tuple[int, int], b: tuple[int, int]) -> tuple[int, int]:
    return max(a[0], b[0]), min(a[1], b[1])


def c_string(text: str) -> str:
    return '"' + text.replace("\\", "\\\\").replace('"', '\\"') + '"'


@dataclass
class AttrDef:
    arinc_id: str
    wire: str
    api: str
    hex_id: int
    supp: tuple[int, int]
    enumerators: list[tuple[str, int]] = field(default_factory=list)


@dataclass
class Param:
    name: str           # name in the Definition File ("PosX")
    arinc_id: str       # ARINC 661 name ("A661_POS_X")
    wire: str
    api: str
    hex_id: int         # run-time parameter identifier (0 = design-time only)
    runtime: bool
    event: bool
    enumerators: list[tuple[str, int]]
    supp: tuple[int, int]
    max_length: str     # parameter bounding the string length ("" = none)


@dataclass
class Message:
    """A run-time message of a widget: the structure that carries one or two parameters."""
    arinc_id: str       # "A661_POS_XY"
    hex_id: int
    structure: str
    parts: list[str]    # ARINC names of the parameters carried ("A661_POS_X", "A661_POS_Y")
    supp: tuple[int, int]


@dataclass
class Event:
    arinc_id: str
    hex_id: int
    structure: str
    params: list[str]
    supp: tuple[int, int]


@dataclass
class WidgetDef:
    arinc_id: str
    hex_id: int
    container: bool
    has_renderer: bool
    category: str
    supp: tuple[int, int]
    params: list[Param]
    messages: list[Message]
    events: list[Event]


class Reader:
    def __init__(self, root: ET.Element):
        self.root = root
        self.values: dict[str, tuple[str, tuple[int, int]]] = {}
        for value in root.iter("value"):
            self.values[value.get("arincID")] = (value.get("value"), supp_range(value.get("supp")))
        self.attrs: dict[str, AttrDef] = {}
        for attr in root.iter("attr"):
            enumerators = []
            for attr_value in attr.findall("attrValue"):
                enumerators.append((attr_value.get("arincID"), int(self.values[attr_value.get("arincID")][0], 16)))
            self.attrs[attr.get("arincID")] = AttrDef(
                arinc_id=attr.get("arincID"),
                wire=WIRE_TYPES.get(attr.get("type"), "Long"),
                api=API_TYPES.get(attr.get("type"), "Plain"),
                hex_id=int(attr.get("hexID"), 16) if attr.get("hexID") else 0,
                supp=supp_range(attr.get("supp")),
                enumerators=enumerators,
            )
        self.message_ids: dict[str, tuple[int, tuple[int, int]]] = {}
        for message_id in root.iter("messageID"):
            self.message_ids[message_id.get("arincID")] = (int(message_id.get("hexID"), 16), supp_range(message_id.get("supp")))
        self.event_ids: dict[str, tuple[int, tuple[int, int]]] = {}
        for event_id in root.iter("eventID"):
            self.event_ids[event_id.get("arincID")] = (int(event_id.get("hexID"), 16), supp_range(event_id.get("supp")))
        self.keywords: dict[str, int] = {}
        for keyword in root.iter("keywordID"):
            self.keywords[keyword.get("arincID")] = int(keyword.get("hexID"), 16)
        self.param_structs = {block.get("id") for block in root.iter("paramStructBlock")}
        self.event_structs = {block.get("id") for block in root.iter("eventBlock")}

    def new_param(self, name: str, arinc_id: str, supp: tuple[int, int]) -> Param:
        definition = self.attrs.get(arinc_id)
        if definition is None:
            sys.exit(f"unknown attribute definition {arinc_id}")
        # booleans are enumerated uchars in the standard ("A661_TRUE" = 1)
        wire = "UChar" if wire_is_bool(definition) else definition.wire
        return Param(
            name=name, arinc_id=arinc_id, wire=wire, api=definition.api, hex_id=definition.hex_id,
            runtime=False, event=False, enumerators=definition.enumerators,
            supp=intersect(supp, definition.supp), max_length="",
        )

    def definition_hex(self, arinc_id: str) -> int:
        definition = self.attrs.get(arinc_id)
        return definition.hex_id if definition else 0

    def definition(self, arinc_id: str) -> AttrDef | None:
        return self.attrs.get(arinc_id)

    def widgets(self) -> list[WidgetDef]:
        result = []
        for widget in self.root.iter("widget"):
            if widget.get("abstract") == "true":
                continue
            supp = supp_range(widget.get("supp"))
            params: dict[str, Param] = {}  # by ARINC name
            for attr in widget.findall("widgetAttr"):
                param = self.new_param(attr.get("name"), attr.get("arincID"),
                                       intersect(supp, supp_range(attr.get("supp"))))
                flag = attr.get("runtimeType")
                param.runtime = flag == "R"
                param.event = flag == "EVT"
                param.max_length = attr.get("maxLength") or ""
                params[attr.get("arincID")] = param
            messages = []
            for message in widget.findall("message"):
                arinc_id = message.get("arincID")
                structure = PARAM_STRUCTS.get(message.get("type"))
                if structure is None:
                    sys.exit(f"unknown parameter structure {message.get('type')} for {arinc_id}")
                message_supp = intersect(supp, supp_range(message.get("supp")))
                parts = [part.get("arincID") for part in message.findall("messageParam")]
                if parts:
                    # combined structure (A661_POS_XY): its own identifier, the parts become run-time parameters
                    hex_id, id_supp = self.message_ids[arinc_id]
                    messages.append(Message(arinc_id, hex_id, structure, parts, intersect(message_supp, id_supp)))
                    for part in parts:
                        if part in params:
                            params[part].runtime = True
                            params[part].hex_id = params[part].hex_id or self.definition_hex(part)
                    continue
                param = params.get(arinc_id)
                if param is None:
                    # run-time parameter without a design-time attribute of the same name
                    param = self.new_param(arinc_id, arinc_id, supp)
                    params[arinc_id] = param
                message_supp = intersect(message_supp, param.supp)
                param.runtime = True
                param.hex_id = param.hex_id or self.definition_hex(arinc_id)
                messages.append(Message(arinc_id, param.hex_id, structure, [arinc_id], message_supp))
            events = []
            for event in widget.findall("event"):
                arinc_id = event.get("arincID")
                hex_id, event_supp = self.event_ids[arinc_id]
                events.append(Event(
                    arinc_id=arinc_id, hex_id=hex_id,
                    structure=EVENT_STRUCTS.get(event.get("type"), "Empty"),
                    params=[event_attr.get("arincID") for event_attr in event.findall("eventAttr")],
                    supp=intersect(intersect(supp, event_supp), supp_range(event.get("supp"))),
                ))
            result.append(WidgetDef(
                arinc_id=widget.get("arincID"),
                hex_id=int(widget.get("hexID"), 16) if widget.get("hexID") else 0,
                container=widget.get("container") == "true",
                has_renderer=widget.get("hasRenderer") != "false",
                category=CATEGORIES.get(widget.get("cat"), "Misc"),
                supp=supp,
                params=list(params.values()),
                messages=messages,
                events=events,
            ))
        return result


def wire_is_bool(definition: AttrDef) -> bool:
    return definition.wire == "Bool"


# ---------------------------------------------------------------------------
# Writing
# ---------------------------------------------------------------------------

HEADER = """// Generated by tools/gen_widget_catalog.py from the ARINC 661 widget
// definitions (Supplements 2-8). Do not edit: regenerate instead.
//
// The catalogue of the widget library: identifiers, data types, runtime
// parameters with their parameter structures, events and supplement ranges.
#pragma once

#include <cstdint>
#include <span>

#include "arinc661/core/export.h"

namespace arinc661::catalog {

/// Code (wire) type of a parameter: its width in run-time messages.
enum class WireType : std::uint8_t {
    Bool,          ///< one byte, 0 or 1
    UChar,         ///< unsigned 8 bit (enumerations included)
    Char,          ///< signed 8 bit
    Short,         ///< signed 16 bit
    UShort,        ///< unsigned 16 bit
    Long,          ///< signed 32 bit
    ULong,         ///< unsigned 32 bit
    Float,         ///< IEEE 754 single
    Fr180,         ///< 32 bit signed fraction of a half circle (angles in degrees)
    Fr32768,       ///< 32 bit signed value scaled by 32768
    Fr1,           ///< 32 bit signed fraction of 1 (scale factor 1)
    LongLong,      ///< signed 64 bit, also pairs of 32 bit values
    Bcd,           ///< 64 bit binary coded decimal
    String,        ///< length + characters
    StringArray,   ///< array of strings with indices
    BoolArray,     ///< array of 0/1 bytes with indices
    UShortArray,   ///< array of 16 bit values with indices
    LongArray,     ///< array of 32 bit values with indices
    LongLongArray, ///< array of 64 bit values with indices
    FloatArray,    ///< array of floats with indices
    Buffer,        ///< opaque bytes (buffers of map items)
    BufferStruct,  ///< array of (widget, parameter) pairs
    Struct,        ///< structure of named fields (default styles)
    Void           ///< no value
};

/// What a parameter means for the display.
enum class ApiType : std::uint8_t {
    Plain, Color, Font, Picture, Symbol, Clip, Blink, LineStyle, StyleSet, WidgetRef, Frequency
};

/// Run-time parameter structure (ARINC 661 Part 1, 4.5.4.5).
enum class ParamStructure : std::uint8_t {
    None, Byte1, Byte2, Byte4, Byte8, String, StringArray, EntryArray, EnableArray, PictureArray,
    ShortArray, LongLongArray, AppData, BoundaryArray, BufferOfParam, BufferOfItems, Void
};

/// Content of a widget event notification.
enum class EventStructure : std::uint8_t {
    Empty, UChar, UShort, UShort2, ULong, String, UShortArray, Coordinates, Synchronization,
    GestureSimple, GestureDouble, GestureDrag, GestureFlick, GestureDirFlick, CursorEntry
};

enum class WidgetCategory : std::uint8_t { Container, Interactive, Graphic, Map, Misc };

struct ARINC661_CORE_API Enumerator {
    const char* name;      ///< "A661_TRUE"
    std::uint32_t value;   ///< 1
};

struct ARINC661_CORE_API ParamDef {
    const char* name;      ///< in Definition Files: "PosX"
    const char* arincId;   ///< ARINC 661 name: "A661_POS_X"
    std::uint16_t hexId;   ///< run-time parameter identifier (0 = design-time only)
    WireType type;
    ApiType api;
    std::uint8_t suppMin;
    std::uint8_t suppMax;
    bool runtime;          ///< may be set by a User Application at run time
    bool event;            ///< reported to the UA in a widget event
    const Enumerator* enumerators; ///< accepted keywords, ordered by value
    std::uint8_t enumeratorCount;
    const char* maxLength; ///< parameter bounding the string length ("" = none)
};

/// A run-time message of a widget (A661_CMD_SET_PARAMETER content).
struct ARINC661_CORE_API MessageDef {
    const char* arincId;   ///< "A661_POS_XY"
    std::uint16_t hexId;   ///< 0xB320
    ParamStructure structure;
    std::uint8_t partCount; ///< parameters carried by the structure (1, or 2 for POS_XY)
    std::uint8_t suppMin;
    std::uint8_t suppMax;
    const char* const* parts;  ///< ARINC names of the parameters carried
};

struct ARINC661_CORE_API EventDef {
    const char* arincId;
    std::uint16_t hexId;
    EventStructure structure;
    std::uint8_t paramCount;
    std::uint8_t suppMin;
    std::uint8_t suppMax;
    const char* const* params;   ///< ARINC names of the parameters carried by the event
};

struct ARINC661_CORE_API WidgetDef {
    const char* arincId;   ///< "A661_PANEL"
    std::uint16_t hexId;   ///< 0xA1F0
    WidgetCategory category;
    std::uint8_t suppMin;
    std::uint8_t suppMax;
    bool container;        ///< may hold child widgets
    bool hasRenderer;      ///< false for logical widgets (buffer format, data scaling ...)
    std::uint16_t paramCount;
    const ParamDef* params;
    std::uint16_t messageCount;
    const MessageDef* messages;
    std::uint8_t eventCount;
    const EventDef* events;
};

/// Protocol keyword (ARINC 661 Part 1, 4.6).
struct ARINC661_CORE_API Keyword {
    const char* name;
    std::uint16_t value;
};

extern ARINC661_CORE_API const Keyword keywords[];
extern ARINC661_CORE_API const std::size_t keywordCount;
extern ARINC661_CORE_API const WidgetDef widgets[];
extern ARINC661_CORE_API const std::size_t widgetCount;
extern ARINC661_CORE_API const char* wireTypeName(WireType type);
extern ARINC661_CORE_API const char* apiTypeName(ApiType type);

} // namespace arinc661::catalog
"""


class Writer:
    def __init__(self) -> None:
        self.lines: list[str] = []
        self.strings: dict[str, int] = {}
        self.string_list: list[str] = []
        self.enum_pools: dict[tuple, str] = {}
        self.counter = 0

    def s(self, text: str) -> str:
        if text not in self.strings:
            self.strings[text] = len(self.string_list)
            self.string_list.append(text)
        return f'strings[{self.strings[text]}]'

    def enum_pool(self, enumerators: list[tuple[str, int]]) -> str:
        if not enumerators:
            return "nullptr"
        key = tuple(sorted(enumerators, key=lambda item: item[1]))
        if key not in self.enum_pools:
            name = f"enumeratorPool{len(self.enum_pools)}"
            self.enum_pools[key] = name
            self.lines.append(f"const Enumerator {name}[] = {{\n")
            for enum_name, value in key:
                self.lines.append(f"    {{{self.s(enum_name)}, {value}}},\n")
            self.lines.append("};\n")
        return self.enum_pools[key]

    def params_pool(self, params: list[Param]) -> str:
        # the enumerator pools are emitted first, so that they precede the array that uses them
        pools = [self.enum_pool(param.enumerators) for param in params]
        name = f"paramPool{self.counter}"
        self.counter += 1
        self.lines.append(f"const ParamDef {name}[] = {{\n")
        for param, pool in zip(params, pools):
            self.lines.append(
                f"    {{{self.s(param.name)}, {self.s(param.arinc_id)}, 0x{param.hex_id:04X}, "
                f"WireType::{param.wire}, ApiType::{param.api}, "
                f"{param.supp[0]}, {param.supp[1]}, "
                f'{"true" if param.runtime else "false"}, {"true" if param.event else "false"}, '
                f"{pool}, {len(param.enumerators)}, {self.s(param.max_length)}}},\n")
        self.lines.append("};\n")
        return name

    def messages_pool(self, messages: list[Message]) -> str:
        if not messages:
            return "nullptr"
        name = f"messagePool{self.counter}"
        self.counter += 1
        entries = []
        for message in messages:
            parts_name = "nullptr"
            if message.parts:
                parts_name = f"messageParts{self.counter}"
                self.counter += 1
                joined = ", ".join(self.s(p) for p in message.parts)
                self.lines.append(f"const char* const {parts_name}[] = {{{joined}}};\n")
            entries.append(
                f"    {{{self.s(message.arinc_id)}, 0x{message.hex_id:04X}, ParamStructure::{message.structure}, "
                f"{len(message.parts)}, {message.supp[0]}, {message.supp[1]}, {parts_name}}},\n")
        self.lines.append(f"const MessageDef {name}[] = {{\n")
        self.lines.extend(entries)
        self.lines.append("};\n")
        return name

    def events_pool(self, events: list[Event]) -> str:
        if not events:
            return "nullptr"
        name = f"eventPool{self.counter}"
        self.counter += 1
        entries = []
        for event in events:
            params_name = "nullptr"
            if event.params:
                params_name = f"eventParams{self.counter}"
                self.counter += 1
                joined = ', '.join(self.s(p) for p in event.params)
                self.lines.append(f"const char* const {params_name}[] = {{{joined}}};\n")
            entries.append(
                f"    {{{self.s(event.arinc_id)}, 0x{event.hex_id:04X}, EventStructure::{event.structure}, "
                f"{len(event.params)}, {event.supp[0]}, {event.supp[1]}, {params_name}}},\n")
        self.lines.append(f"const EventDef {name}[] = {{\n")
        self.lines.extend(entries)
        self.lines.append("};\n")
        return name

    def write(self, widgets: list[WidgetDef], keywords: list[tuple[str, int]]) -> str:
        for name, _ in keywords:
            self.s(name)
        entries = []
        for widget in widgets:
            entries.append(
                f"    {{{self.s(widget.arinc_id)}, 0x{widget.hex_id:04X}, WidgetCategory::{widget.category}, "
                f"{widget.supp[0]}, {widget.supp[1]}, {'true' if widget.container else 'false'}, "
                f"{'true' if widget.has_renderer else 'false'}, {len(widget.params)}, "
                f"{self.params_pool(widget.params)}, {len(widget.messages)}, {self.messages_pool(widget.messages)}, "
                f"{len(widget.events)}, {self.events_pool(widget.events)}}},\n")
        body = "".join(self.lines)
        out = []
        out.append('// Generated by tools/gen_widget_catalog.py from the ARINC 661 widget\n'
                   '// definitions (Supplements 2-8). Do not edit: regenerate instead.\n'
                   '#include "arinc661/core/catalog_data.h"\n\n'
                   'namespace arinc661::catalog {\n\n'
                   'namespace {\n\n')
        out.append('const char* const strings[] = {\n')
        for text in self.string_list:
            out.append(f"    {c_string(text)},\n")
        out.append('};\n\n')
        out.append(body)
        out.append('} // namespace\n\n')
        out.append('const WidgetDef widgets[] = {\n')
        out.extend(entries)
        out.append('};\n\n')
        out.append('const Keyword keywords[] = {\n')
        for name, value in keywords:
            out.append(f"    {{{self.s(name)}, 0x{value:04X}}},\n")
        out.append('};\n\n')
        out.append(f'const std::size_t keywordCount = {len(keywords)};\n')
        out.append(f'const std::size_t widgetCount = {len(widgets)};\n\n')
        out.append('const char* wireTypeName(WireType type)\n{\n    switch (type) {\n')
        for wire in ["Bool", "UChar", "Char", "Short", "UShort", "Long", "ULong", "Float", "Fr180", "Fr32768", "Fr1",
                     "LongLong", "Bcd", "String",
                     "StringArray", "BoolArray", "UShortArray", "LongArray", "LongLongArray", "FloatArray", "Buffer",
                     "BufferStruct", "Struct", "Void"]:
            out.append(f'    case WireType::{wire}: return "{wire}";\n')
        out.append('    }\n    return "?";\n}\n\n')
        out.append('const char* apiTypeName(ApiType type)\n{\n    switch (type) {\n')
        for api in ["Plain", "Color", "Font", "Picture", "Symbol", "Clip", "Blink", "LineStyle", "StyleSet",
                    "WidgetRef", "Frequency"]:
            out.append(f'    case ApiType::{api}: return "{api}";\n')
        out.append('    }\n    return "?";\n}\n\n')
        out.append('} // namespace arinc661::catalog\n')
        return "".join(out)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("definitions", type=Path, help="widget definition file (arincWidgets.xml)")
    parser.add_argument("header", type=Path, help="generated catalog_data.h")
    parser.add_argument("source", type=Path, help="generated catalog_data.cpp")
    args = parser.parse_args()

    root = ET.parse(args.definitions).getroot()
    reader = Reader(root)
    widgets = reader.widgets()
    keywords = [(name, reader.keywords[name]) for name in PROTO_KEYWORDS if name in reader.keywords]
    args.header.write_text(HEADER, encoding="utf-8")
    args.source.write_text(Writer().write(widgets, keywords), encoding="utf-8")
    print(f"{len(widgets)} widgets, {sum(len(w.params) for w in widgets)} parameters, "
          f"{sum(len(w.events) for w in widgets)} events, {len(keywords)} keywords -> {args.header.name}, {args.source.name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
