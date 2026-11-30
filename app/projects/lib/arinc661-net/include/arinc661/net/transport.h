// Transports between the CDS and the User Applications: TCP server, UDP
// server (CDS side) and TCP/UDP clients (UA side), built on Boost.Asio.
// Messages are frames of the ARINC 661 protocol (see core/protocol.h).
// Callbacks run on the transport's own network thread.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <boost/asio.hpp>

#include "arinc661/core/config.h"
#include "arinc661/core/protocol.h"
#include "arinc661/net/export.h"

namespace arinc661::net {

using Bytes = std::vector<std::byte>;

/// Where a message came from.
struct ARINC661_NET_API Peer {
    std::string address;
    std::uint16_t port{0};
    [[nodiscard]] std::string toString() const { return address + ":" + std::to_string(port); }
};

using MessageHandler = std::function<void(std::span<const std::byte> message, const Peer& from)>;
using ErrorHandler = std::function<void(std::string_view what)>;
/// Called when the transport starts, stops, or a peer connects/disconnects.
using StateHandler = std::function<void(bool running, std::string_view detail)>;

/// Base class: owns the I/O thread and the handlers.
class ARINC661_NET_API Transport {
public:
    explicit Transport(const NetworkConfig& config);
    virtual ~Transport();

    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;

    /// Opens the socket(s) and starts the network thread. Returns false and
    /// fills `error` when the endpoint cannot be used (port in use ...).
    virtual bool start(std::string& error) = 0;
    /// Closes everything and joins the thread. Safe to call twice.
    virtual void stop();
    /// Sends one message. TCP server: to every connected UA; otherwise to the peer.
    virtual void send(std::span<const std::byte> message) = 0;
    [[nodiscard]] virtual std::size_t peerCount() const = 0;
    /// Human readable description (e.g. "tcp://127.0.0.1:5555").
    [[nodiscard]] virtual std::string describe() const = 0;

    [[nodiscard]] bool isRunning() const { return running_.load(); }
    [[nodiscard]] const NetworkConfig& config() const { return config_; }

    void onMessage(MessageHandler h) { onMessage_ = std::move(h); }
    void onError(ErrorHandler h) { onError_ = std::move(h); }
    void onState(StateHandler h) { onState_ = std::move(h); }

protected:
    using tcp = boost::asio::ip::tcp;
    using udp = boost::asio::ip::udp;
    using WorkGuard = boost::asio::executor_work_guard<boost::asio::io_context::executor_type>;

    /// Runs the I/O thread until stop().
    void runThread();
    /// Marks the transport running and starts the I/O thread.
    void launch();
    void reportError(std::string_view what) const;
    void reportState(bool running, std::string_view detail) const;
    /// Extracts complete frames from `buffer` and hands them to the message
    /// handler. Returns false when the stream is not an ARINC 661 message
    /// stream (the connection should be dropped).
    bool dispatchFrames(Bytes& buffer, const Peer& from) const;

    NetworkConfig config_;
    boost::asio::io_context io_;
    std::unique_ptr<WorkGuard> work_;
    std::thread thread_;
    std::atomic<bool> running_{false};

private:
    MessageHandler onMessage_;
    ErrorHandler onError_;
    StateHandler onState_;
};

/// CDS side, TCP: listens for User Applications; every connection gets its
/// own read buffer, messages are framed with the A661 header.
class ARINC661_NET_API TcpServerTransport final : public Transport {
public:
    explicit TcpServerTransport(const NetworkConfig& config);
    ~TcpServerTransport() override;

    bool start(std::string& error) override;
    void stop() override;
    void send(std::span<const std::byte> message) override;
    [[nodiscard]] std::size_t peerCount() const override;
    [[nodiscard]] std::string describe() const override;

private:
    struct Session;
    void accept();
    void read(std::shared_ptr<Session> session);
    void writeNext(std::shared_ptr<Session> session);
    void remove(Session* session);

    std::unique_ptr<tcp::acceptor> acceptor_;
    mutable std::mutex sessionsMutex_;
    std::vector<std::shared_ptr<Session>> sessions_;
};

/// Either side, UDP: the CDS binds its input port and answers the sender of
/// the last message (or host:outputPort when configured); a UA binds its
/// output port to receive the CDS events.
class ARINC661_NET_API UdpTransport final : public Transport {
public:
    /// `bindPort` is the local port to bind (input port for the CDS, output
    /// port — or 0 — for a UA). Messages are sent to the sender of the last
    /// received datagram, or to host:`defaultPort` before any datagram
    /// arrived (the CDS's output port resp. the CDS input port for a UA).
    UdpTransport(const NetworkConfig& config, std::uint16_t bindPort, std::uint16_t defaultPort);
    ~UdpTransport() override;

    bool start(std::string& error) override;
    void stop() override;
    void send(std::span<const std::byte> message) override;
    [[nodiscard]] std::size_t peerCount() const override;
    [[nodiscard]] std::string describe() const override;

private:
    void receive();

    std::uint16_t bindPort_;
    std::uint16_t defaultPort_;
    std::unique_ptr<udp::socket> socket_;
    udp::endpoint lastSender_;
    udp::endpoint target_;
    std::atomic<bool> havePeer_{false};
    std::array<std::byte, 65536> datagram_{};
};

/// UA side, TCP: connects to the CDS; a dropped connection is reported
/// through the error handler and `start()` connects again.
class ARINC661_NET_API TcpClientTransport final : public Transport {
public:
    explicit TcpClientTransport(const NetworkConfig& config);
    ~TcpClientTransport() override;

    bool start(std::string& error) override; // resolves host and connects
    void stop() override;
    void send(std::span<const std::byte> message) override;
    [[nodiscard]] std::size_t peerCount() const override;
    [[nodiscard]] std::string describe() const override;

private:
    void read();
    void writeNext();
    void fail(std::string_view what);

    tcp::socket socket_;
    Bytes buffer_;
    std::array<std::byte, 16384> rx_{};
    std::deque<Bytes> outbox_;
    bool writing_{false};
    std::atomic<bool> connected_{false};
};

/// Builds the right CDS transport for a configuration.
[[nodiscard]] ARINC661_NET_API std::unique_ptr<Transport> makeServerTransport(const NetworkConfig& config);
/// Builds the right UA transport for a configuration.
[[nodiscard]] ARINC661_NET_API std::unique_ptr<Transport> makeClientTransport(const NetworkConfig& config);

} // namespace arinc661::net
