// JSON-RPC 2.0 messages (https://www.jsonrpc.org/specification): parsing of
// one request or a batch, and the shapes of the answers. Pure functions over
// JSON values; nothing here knows HTTP, Asio or the editor.
#pragma once

#include <string>
#include <vector>

#include "arinc661/editor/value.h"
#include "arinc661/rpc/export.h"

namespace arinc661::rpc {

using arinc661::editor::JsonArray;
using arinc661::editor::Value;

/// Error codes of the specification.
namespace code {
inline constexpr int parseError = -32700;
inline constexpr int invalidRequest = -32600;
inline constexpr int methodNotFound = -32601;
inline constexpr int invalidParams = -32602;
inline constexpr int internalError = -32603;
inline constexpr int unauthorized = -32001; // this server: the token does not match
inline constexpr int unavailable = -32002;  // this server: the editor cannot answer now
} // namespace code

/// One request of the wire: `id` is null for notifications (no answer expected).
struct ARINC661_RPC_API Request {
    Value id{};
    bool notification{false};
    std::string method;
    Value params{}; // object, array or null
};

/// What a body parsed into: either requests, or one error answer for the whole body.
struct ARINC661_RPC_API Parsed {
    std::vector<Request> requests;
    Value error{}; // a JSON-RPC error object for the body (parse error, empty batch)
    [[nodiscard]] bool ok() const { return error.is_null(); }
};

/// Parses the body of a POST: one request object or an array of them.
[[nodiscard]] ARINC661_RPC_API Parsed parseRequests(const std::string& body);

/// `{jsonrpc: "2.0", id, result}`.
[[nodiscard]] ARINC661_RPC_API Value resultResponse(const Value& id, Value result);
/// `{jsonrpc: "2.0", id, error: {code, message, data?}}` (a null id for unknown ids).
[[nodiscard]] ARINC661_RPC_API Value errorResponse(const Value& id, int code, const std::string& message, Value data = nullptr);
/// The body to answer: one response object, an array of responses, or "" (only notifications).
[[nodiscard]] ARINC661_RPC_API std::string serializeResponses(const std::vector<Value>& responses);

} // namespace arinc661::rpc
