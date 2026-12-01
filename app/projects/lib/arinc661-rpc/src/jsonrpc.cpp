#include "arinc661/rpc/jsonrpc.h"

#include "arinc661/editor/commands.h"

namespace arinc661::rpc {

using namespace arinc661::editor;

Parsed parseRequests(const std::string& body)
{
    Parsed out;
    std::string parseError;
    const std::optional<Value> root = parseJson(body, parseError);
    if (!root.has_value()) {
        out.error = errorResponse(nullptr, code::parseError, "JSON не разобран: " + parseError);
        return out;
    }
    const auto readOne = [&](const Value& item) -> std::optional<Request> {
        Request request;
        if (!item.is_object()) return std::nullopt;
        if (const Value& version = at(item, "jsonrpc"); !version.is_string() || version.get_ref<const std::string&>() != "2.0") return std::nullopt;
        const Value& method = at(item, "method");
        if (!method.is_string()) return std::nullopt;
        request.method = method.get<std::string>();
        const Value& id = at(item, "id");
        request.notification = id.is_null();
        request.id = id;
        request.params = at(item, "params");
        if (request.params.is_null()) request.params = Value::object();
        return request;
    };
    if (root->is_array()) {
        if (root->empty()) {
            out.error = errorResponse(nullptr, code::invalidRequest, "пустой пакет запросов");
            return out;
        }
        for (const Value& item : *root) {
            if (auto request = readOne(item); request.has_value()) out.requests.push_back(std::move(*request));
            else out.requests.push_back(Request{}); // invalid member: answered with invalid request
        }
        return out;
    }
    if (auto request = readOne(*root); request.has_value()) {
        out.requests.push_back(std::move(*request));
    } else {
        // the id is kept when it is there, so the client can match the answer
        Value id = root->is_object() ? at(*root, "id") : Value(nullptr);
        out.error = errorResponse(id.is_null() ? Value(nullptr) : id, code::invalidRequest, "запрос не JSON-RPC 2.0: нужны jsonrpc = \"2.0\" и method");
    }
    return out;
}

Value resultResponse(const Value& id, Value result)
{
    return object({{"jsonrpc", "2.0"}, {"id", id.is_null() ? Value(nullptr) : id}, {"result", result.is_null() ? Value::object() : std::move(result)}});
}

Value errorResponse(const Value& id, int code, const std::string& message, Value data)
{
    Value error = Value::object();
    error["code"] = code;
    error["message"] = message;
    if (!data.is_null()) error["data"] = std::move(data);
    return object({{"jsonrpc", "2.0"}, {"id", id.is_null() ? Value(nullptr) : id}, {"error", error}});
}

std::string serializeResponses(const std::vector<Value>& responses)
{
    if (responses.empty()) return {};
    if (responses.size() == 1) return dump(responses.front());
    return dump(JsonArray(responses.begin(), responses.end()));
}

} // namespace arinc661::rpc
