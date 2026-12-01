// The local management server of the editor: JSON-RPC 2.0 over HTTP on
// 127.0.0.1 (Boost.Asio, one thread of its own). Every request is handed to
// the handler on the server thread; the handler (ApiDispatcher) runs the
// commands on the main thread and answers after they ran. When the port is
// taken the next one of the list is tried.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "arinc661/editor/value.h"
#include "arinc661/rpc/export.h"
#include "arinc661/rpc/jsonrpc.h"

namespace arinc661::rpc {

using arinc661::editor::Value;

/// An error of a call: becomes a JSON-RPC error answer with `data` attached.
class ARINC661_RPC_API CallError final : public std::runtime_error {
public:
    CallError(int errorCode, const std::string& message, Value payload = nullptr)
        : std::runtime_error(message), code(errorCode), data(std::move(payload))
    {
    }
    int code;
    Value data;
};

/// Answers one JSON-RPC request: the result value, or throws CallError.
using Handler = std::function<Value(const Request& request)>;

class ARINC661_RPC_API RpcServer {
public:
    RpcServer();
    ~RpcServer();
    RpcServer(const RpcServer&) = delete;
    RpcServer& operator=(const RpcServer&) = delete;

    void setHandler(Handler handler);
    /// When not empty, requests must carry `Authorization: Bearer <token>`.
    void setAuthToken(std::string token);
    /// Text of the GET / status page (name, version, how to call).
    void setInfo(Value info);
    void setLogger(std::function<void(const std::string& line)> logger);

    /// Binds host:port, trying the ports in order (a busy port is skipped).
    /// Returns false with `error` when none of them is free.
    bool start(const std::string& host, const std::vector<int>& ports, std::string& error);
    void stop();
    [[nodiscard]] bool running() const { return running_.load(); }
    [[nodiscard]] std::uint16_t port() const { return port_.load(); }
    /// "http://127.0.0.1:8661"
    [[nodiscard]] std::string url() const;
    [[nodiscard]] std::string host() const { return host_; }

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
    std::atomic<bool> running_{false};
    std::atomic<std::uint16_t> port_{0};
    std::string host_;
};

} // namespace arinc661::rpc
