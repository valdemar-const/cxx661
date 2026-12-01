#include "arinc661/editor/value.h"

#include <chrono>
#include <iomanip>
#include <sstream>

namespace arinc661::editor {

std::string dump(const Value& value)
{
    return value.dump();
}

std::string dumpPretty(const Value& value)
{
    return value.dump(2);
}

std::optional<Value> parseJson(std::string_view text, std::string& error)
{
    try {
        return Value::parse(text.begin(), text.end());
    } catch (const Value::parse_error& e) {
        error = "JSON: " + std::string(e.what());
        return std::nullopt;
    }
}

Value object(std::initializer_list<Value::value_type> items)
{
    Value out = Value::object();
    // every element is a [key, value] pair built from its two items
    for (const Value& pair : items) out[pair.at(0).get<std::string>()] = pair.at(1);
    return out;
}

Value toJson(const PropValue& value)
{
    if (auto v = get_if<bool>(&value)) return *v;
    if (auto v = get_if<std::int64_t>(&value)) return *v;
    if (auto v = get_if<double>(&value)) return *v;
    if (auto v = get_if<std::string>(&value)) return *v;
    if (auto v = get_if<std::vector<std::int64_t>>(&value)) {
        JsonArray out;
        for (std::int64_t i : *v) out.push_back(i);
        return out;
    }
    if (auto v = get_if<std::vector<double>>(&value)) {
        JsonArray out;
        for (double d : *v) out.push_back(d);
        return out;
    }
    if (auto v = get_if<std::vector<std::string>>(&value)) {
        JsonArray out;
        for (const auto& s : *v) out.push_back(s);
        return out;
    }
    if (auto v = get_if<StructValue>(&value)) {
        Value out = Value::object();
        for (const auto& [name, field] : v->fields) out[name] = toJson(field);
        return out;
    }
    if (auto v = get_if<std::vector<StructValue>>(&value)) {
        JsonArray out;
        for (const auto& s : *v) out.push_back(toJson(PropValue(s)));
        return out;
    }
    if (auto v = get_if<std::vector<std::uint8_t>>(&value)) {
        JsonArray out;
        for (std::uint8_t b : *v) out.push_back(static_cast<std::int64_t>(b));
        return out;
    }
    return nullptr;
}

PropValue toPropValue(const Value& value)
{
    if (value.is_null()) return std::monostate{};
    if (value.is_boolean()) return value.get<bool>();
    if (value.is_number_integer()) return value.get<std::int64_t>();
    if (value.is_number_float()) return value.get<double>();
    if (value.is_string()) return value.get<std::string>();
    if (value.is_array()) {
        bool allInt = true;
        bool allDouble = true;
        bool allString = true;
        for (const auto& item : value) {
            allInt = allInt && item.is_number_integer();
            allDouble = allDouble && item.is_number();
            allString = allString && item.is_string();
        }
        if (allString) {
            std::vector<std::string> out;
            for (const auto& item : value) out.push_back(item.get<std::string>());
            return out;
        }
        if (allInt) {
            std::vector<std::int64_t> out;
            for (const auto& item : value) out.push_back(item.get<std::int64_t>());
            return out;
        }
        if (allDouble) {
            std::vector<double> out;
            for (const auto& item : value) out.push_back(item.get<double>());
            return out;
        }
        return std::string(value.dump());
    }
    if (value.is_object()) return std::string(value.dump());
    return std::monostate{};
}

std::string valueText(const Value& value)
{
    if (value.is_null()) return {};
    if (value.is_boolean()) return value.get<bool>() ? "A661_TRUE" : "A661_FALSE";
    if (value.is_string()) return value.get<std::string>();
    if (value.is_array()) {
        // the Definition File form of an array: items separated by commas
        std::string out;
        for (const auto& item : value) {
            if (!out.empty()) out += ',';
            out += item.is_string() ? item.get<std::string>() : item.dump();
        }
        return out;
    }
    return value.dump();
}

} // namespace arinc661::editor
