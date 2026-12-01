// The value type of the command layer: JSON (nlohmann::ordered_json, keys keep
// their order). Commands take their arguments as JSON objects and answer with
// JSON, whatever the caller is (Lua, JSON-RPC over HTTP, the GUI, tests), so
// one description of a command serves every front end. Conversions between
// JSON and the parameter values of the model (PropValue) live here too.
#pragma once

#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "arinc661/core/types.h"
#include "arinc661/editor/export.h"

namespace arinc661::editor {

using Value = nlohmann::ordered_json;
using JsonArray = Value::array_t;

/// Compact one-line JSON text.
[[nodiscard]] ARINC661_EDITOR_API std::string dump(const Value& value);
/// Indented JSON text (2 spaces).
[[nodiscard]] ARINC661_EDITOR_API std::string dumpPretty(const Value& value);
/// JSON text -> value; nullopt (and `error`) when the text is malformed.
[[nodiscard]] ARINC661_EDITOR_API std::optional<Value> parseJson(std::string_view text, std::string& error);
/// Object from a list of (key, value) pairs, in order.
[[nodiscard]] ARINC661_EDITOR_API Value object(std::initializer_list<Value::value_type> items);

/// A parameter value of the model as JSON (arrays and structures included).
[[nodiscard]] ARINC661_EDITOR_API Value toJson(const PropValue& value);
/// Parameter value from JSON (scalars, arrays of scalars); std::monostate when
/// the JSON value has no DF form.
[[nodiscard]] ARINC661_EDITOR_API PropValue toPropValue(const Value& value);
/// Scalar JSON value as the text of a Definition File ("A661_TRUE", "12", "1.5").
[[nodiscard]] ARINC661_EDITOR_API std::string valueText(const Value& value);

/// Key of an object ("" when `value` is not an object or lacks the key).
[[nodiscard]] inline const Value& at(const Value& value, std::string_view key)
{
    static const Value null;
    if (!value.is_object()) return null;
    auto it = value.find(key);
    return it != value.end() ? *it : null;
}

/// Integer key (fallback when absent, null or not a whole number).
[[nodiscard]] inline std::int64_t intOr(const Value& value, std::string_view key, std::int64_t fallback)
{
    const Value& v = at(value, key);
    if (v.is_number_integer()) return v.get<std::int64_t>();
    if (v.is_number_float()) {
        const double d = v.get<double>();
        if (d == static_cast<double>(static_cast<std::int64_t>(d))) return static_cast<std::int64_t>(d);
    }
    if (v.is_string()) {
        if (auto i = parseInteger(v.get_ref<const std::string&>())) return *i;
    }
    if (v.is_boolean()) return v.get<bool>() ? 1 : 0;
    return fallback;
}

/// Number key (fallback when absent, null or not numeric).
[[nodiscard]] inline double numberOr(const Value& value, std::string_view key, double fallback)
{
    const Value& v = at(value, key);
    if (v.is_number()) return v.get<double>();
    if (v.is_string()) {
        if (auto r = parseReal(v.get_ref<const std::string&>())) return *r;
    }
    return fallback;
}

/// String key (fallback when absent, null or not a string; numbers are spelled out).
[[nodiscard]] inline std::string stringOr(const Value& value, std::string_view key, const std::string& fallback)
{
    const Value& v = at(value, key);
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number() || v.is_boolean()) return v.dump();
    return fallback;
}

/// Boolean key (accepts true/false and "true"/"false").
[[nodiscard]] inline bool boolOr(const Value& value, std::string_view key, bool fallback)
{
    const Value& v = at(value, key);
    if (v.is_boolean()) return v.get<bool>();
    if (v.is_number()) return v.get<double>() != 0.0;
    if (v.is_string()) {
        if (auto b = parseBool(v.get_ref<const std::string&>())) return *b;
    }
    return fallback;
}

/// Whether the key is present and not null.
[[nodiscard]] inline bool has(const Value& value, std::string_view key)
{
    const Value& v = at(value, key);
    return !v.is_null();
}

/// Type name of a JSON value as the API spells it: array, object, string,
/// integer, number, boolean, null.
[[nodiscard]] inline std::string_view jsonTypeName(const Value& value)
{
    if (value.is_null()) return "null";
    if (value.is_array()) return "array";
    if (value.is_object()) return "object";
    if (value.is_boolean()) return "boolean";
    if (value.is_string()) return "string";
    if (value.is_number_integer()) return "integer";
    if (value.is_number_float()) return "number";
    return "any";
}

} // namespace arinc661::editor
