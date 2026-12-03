#include "arinc661/net/transport.h"

#include <array>
#include <deque>
#include <utility>

#include "arinc661/core/config.h"
#include "arinc661/core/logging.h"

namespace arinc661::net {

namespace {

namespace asio = boost::asio;
using boost::system::error_code;


std::shared_ptr<spdlog::logger> logger()
{
    return log::get(log::net);
}

/// Resolves host:port on the I/O context (blocking, used from start()).
template <typename Protocol>
std::optional<typename Protocol::resolver::results_type> resolve(asio::io_context& io, const std::string& host,
                                                                 std::uint16_t port, std::string& error)
{
    try {
        typename Protocol::resolver resolver(io);
        return resolver.resolve(host, std::to_string(port));
    } catch (const boost::system::system_error& e) {
        error = "cannot resolve " + host + ":" + std::to_string(port) + ": " + e.what();
    }
    return std::nullopt;
}

} // namespace

// ---------------------------------------------------------------------------
// Transport
// ---------------------------------------------------------------------------

Transport::Transport(const NetworkConfig& config) : config_(config) {}

Transport::~Transport() = default;

void Transport::runThread()
{
    running_ = true;
    try {
        io_.run();
    } catch (const std::exception& e) {
        reportError(e.what());
    }
    running_ = false;
    reportState(false, "stopped");
}

void Transport::launch()
{
    running_ = true;
    thread_ = std::thread([this] { runThread(); });
}

void Transport::stop()
{
    if (!thread_.joinable()) {
        return;
    }
    // Make the network thread leave run() first; sockets are only touched
    // from this thread once that thread is gone (asio objects are not
    // thread-safe).
    io_.stop();
    thread_.join();
    running_ = false;
}

void Transport::reportError(std::string_view what) const
{
    logger()->error("{}", what);
    if (onError_) {
        onError_(what);
    }
}

void Transport::reportState(bool running, std::string_view detail) const
{
    if (onState_) {
        onState_(running, detail);
    }
}

bool Transport::dispatchFrames(Bytes& buffer, const Peer& from) const
{
    while (true) {
        bool malformed = false;
        const auto endian = config_.bigEndian ? proto::Endian::Big : proto::Endian::Little;
        const std::size_t len = proto::MessageReader::blockSize(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(buffer.data()), buffer.size()), endian,
            malformed);
        if (malformed) {
            reportError("malformed message from " + from.toString() + " (connection dropped)");
            return false;
        }
        if (len == 0) {
            break;
        }
        if (onMessage_) {
            onMessage_(std::span<const std::byte>(buffer).first(len), from);
        }
        buffer.erase(buffer.begin(), buffer.begin() + static_cast<std::ptrdiff_t>(len));
    }
    return true;
}

// ---------------------------------------------------------------------------
// TcpServerTransport
// ---------------------------------------------------------------------------

struct TcpServerTransport::Session {
    explicit Session(tcp::socket s) : socket(std::move(s)) {}

    tcp::socket socket;
    Peer peer;
    Bytes rxInput;  // bytes of the last read, moved into `buffer` by the frame parser
    Bytes buffer;   // received, not yet framed
    std::array<std::byte, 16384> rx{};
    std::deque<Bytes> outbox;
    bool writing{false};
};

TcpServerTransport::TcpServerTransport(const NetworkConfig& config) : Transport(config) {}

TcpServerTransport::~TcpServerTransport()
{
    stop();
}

std::string TcpServerTransport::describe() const
{
    return "tcp://" + config_.host + ":" + std::to_string(config_.inputPort);
}

bool TcpServerTransport::start(std::string& error)
{
    try {
        std::string bindHost = config_.host.empty() ? "0.0.0.0" : config_.host;
        error_code ec;
        asio::ip::address address = asio::ip::make_address(bindHost, ec);
        if (ec) {
            // not a literal address: resolve it, fall back to every interface
            if (auto results = resolve<tcp>(io_, bindHost, config_.inputPort, error)) {
                address = results->begin()->endpoint().address();
            } else {
                address = asio::ip::address_v4::any();
            }
        }
        acceptor_ = std::make_unique<tcp::acceptor>(io_);
        acceptor_->open(tcp::v4());
#ifndef _WIN32
        // On Windows SO_REUSEADDR lets a second listener bind the same port:
        // a busy port would go unnoticed.
        acceptor_->set_option(tcp::acceptor::reuse_address(true));
#endif
        acceptor_->bind(tcp::endpoint(address, config_.inputPort), ec);
        if (ec) {
            error = "cannot listen on " + describe() + ": " + ec.message();
            acceptor_.reset();
            return false;
        }
        acceptor_->listen(asio::socket_base::max_listen_connections, ec);
        if (ec) {
            error = "cannot listen on " + describe() + ": " + ec.message();
            acceptor_.reset();
            return false;
        }
        work_ = std::make_unique<asio::executor_work_guard<asio::io_context::executor_type>>(
            asio::make_work_guard(io_));
        logger()->info("listening on {}", describe());
        accept();
        launch();
        reportState(true, "listening on " + describe());
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

void TcpServerTransport::stop()
{
    Transport::stop();
    {
        std::lock_guard lock(sessionsMutex_);
        for (auto& s : sessions_) {
            error_code ec;
            s->socket.shutdown(tcp::socket::shutdown_both, ec);
            s->socket.close(ec);
        }
        sessions_.clear();
    }
    if (acceptor_) {
        error_code ec;
        acceptor_->close(ec);
    }
    acceptor_.reset();
    work_.reset();
}

void TcpServerTransport::accept()
{
    acceptor_->async_accept([this](error_code ec, tcp::socket socket) {
        if (!acceptor_->is_open()) {
            return;
        }
        if (ec) {
            if (ec != asio::error::operation_aborted) {
                reportError("accept failed: " + ec.message());
            }
        } else {
            auto session = std::make_shared<Session>(std::move(socket));
            error_code pe;
            const tcp::endpoint remote = session->socket.remote_endpoint(pe);
            if (!pe) {
                session->peer = {remote.address().to_string(), remote.port()};
            }
            {
                std::lock_guard lock(sessionsMutex_);
                sessions_.push_back(session);
            }
            logger()->info("UA connected from {}", session->peer.toString());
            reportState(true, "UA connected from " + session->peer.toString());
            read(session);
        }
        accept();
    });
}

void TcpServerTransport::read(std::shared_ptr<Session> session)
{
    session->socket.async_read_some(asio::buffer(session->rx), [this, session](error_code ec, std::size_t n) {
        if (ec) {
            if (ec != asio::error::operation_aborted && ec != asio::error::eof) {
                reportError("read from " + session->peer.toString() + ": " + ec.message());
            }
            remove(session.get());
            return;
        }
        session->buffer.insert(session->buffer.end(), session->rx.begin(), session->rx.begin() + static_cast<std::ptrdiff_t>(n));
        if (!dispatchFrames(session->buffer, session->peer)) {
            remove(session.get());
            return;
        }
        read(session);
    });
}

void TcpServerTransport::remove(Session* session)
{
    std::shared_ptr<Session> found;
    {
        std::lock_guard lock(sessionsMutex_);
        for (auto it = sessions_.begin(); it != sessions_.end(); ++it) {
            if (it->get() == session) {
                found = *it;
                sessions_.erase(it);
                break;
            }
        }
    }
    if (found) {
        error_code ec;
        found->socket.shutdown(tcp::socket::shutdown_both, ec);
        found->socket.close(ec);
        logger()->info("UA disconnected from {}", found->peer.toString());
        reportState(true, "UA disconnected from " + found->peer.toString());
    }
}

void TcpServerTransport::send(std::span<const std::byte> message)
{
    auto payload = std::make_shared<Bytes>(message.begin(), message.end());
    asio::post(io_, [this, payload] {
        std::vector<std::shared_ptr<Session>> copy;
        {
            std::lock_guard lock(sessionsMutex_);
            copy = sessions_;
        }
        for (auto& s : copy) {
            s->outbox.push_back(*payload);
            if (!s->writing) {
                writeNext(s);
            }
        }
    });
}

void TcpServerTransport::writeNext(std::shared_ptr<Session> session)
{
    session->writing = true;
    asio::async_write(session->socket, asio::buffer(session->outbox.front()),
                      [this, session](error_code ec, std::size_t /*n*/) {
                          session->outbox.pop_front();
                          session->writing = false;
                          if (ec) {
                              if (ec != asio::error::operation_aborted) {
                                  reportError("write to " + session->peer.toString() + ": " + ec.message());
                              }
                              remove(session.get());
                              return;
                          }
                          if (!session->outbox.empty()) {
                              writeNext(session);
                          }
                      });
}

std::size_t TcpServerTransport::peerCount() const
{
    std::lock_guard lock(sessionsMutex_);
    return sessions_.size();
}

// ---------------------------------------------------------------------------
// UdpTransport
// ---------------------------------------------------------------------------

UdpTransport::UdpTransport(const NetworkConfig& config, std::uint16_t bindPort, std::uint16_t defaultPort)
    : Transport(config), bindPort_(bindPort), defaultPort_(defaultPort)
{
}

UdpTransport::~UdpTransport()
{
    stop();
}

std::string UdpTransport::describe() const
{
    return "udp://" + config_.host + ":" + std::to_string(config_.inputPort) + " (local port "
           + std::to_string(bindPort_) + ")";
}

bool UdpTransport::start(std::string& error)
{
    try {
        std::string bindHost = config_.host.empty() ? "0.0.0.0" : config_.host;
        error_code ec;
        udp::endpoint local(udp::v4(), bindPort_);
        if (bindPort_ != 0 || bindHost != "0.0.0.0") {
            asio::ip::address address = asio::ip::make_address(bindHost, ec);
            if (!ec) {
                local = udp::endpoint(address, bindPort_);
            }
        }
        socket_ = std::make_unique<udp::socket>(io_);
        socket_->open(udp::v4());
        socket_->set_option(udp::socket::reuse_address(true));
        socket_->bind(local, ec);
        if (ec) {
            error = "cannot bind " + describe() + ": " + ec.message();
            socket_.reset();
            return false;
        }
        if (defaultPort_ != 0 && !config_.host.empty()) {
            if (auto results = resolve<udp>(io_, config_.host, defaultPort_, error)) {
                target_ = results->begin()->endpoint();
            }
        }
        work_ = std::make_unique<asio::executor_work_guard<asio::io_context::executor_type>>(
            asio::make_work_guard(io_));
        logger()->info("listening on {}", describe());
        receive();
        launch();
        reportState(true, "listening on " + describe());
        return true;
    } catch (const std::exception& e) {
        error = e.what();
        return false;
    }
}

void UdpTransport::stop()
{
    Transport::stop();
    if (socket_) {
        error_code ec;
        socket_->close(ec);
    }
    socket_.reset();
    work_.reset();
}

void UdpTransport::receive()
{
    socket_->async_receive_from(asio::buffer(datagram_), lastSender_, [this](error_code ec, std::size_t n) {
        if (ec) {
            if (ec != asio::error::operation_aborted) {
                reportError("receive failed: " + ec.message());
            }
            return;
        }
        havePeer_ = true;
        Peer peer{lastSender_.address().to_string(), lastSender_.port()};
        Bytes buffer(datagram_.begin(), datagram_.begin() + static_cast<std::ptrdiff_t>(n));
        dispatchFrames(buffer, peer);
        receive();
    });
}

void UdpTransport::send(std::span<const std::byte> message)
{
    auto payload = std::make_shared<Bytes>(message.begin(), message.end());
    asio::post(io_, [this, payload] {
        udp::endpoint target = havePeer_ ? lastSender_ : target_;
        if (target == udp::endpoint{}) {
            reportError("no UA to send to yet (no datagram received and no outputPort configured)");
            return;
        }
        socket_->async_send_to(asio::buffer(*payload), target, [payload](error_code ec, std::size_t /*n*/) {
            if (ec && ec != asio::error::operation_aborted) {
                logger()->warn("send failed: {}", ec.message());
            }
        });
    });
}

std::size_t UdpTransport::peerCount() const
{
    return havePeer_ ? 1 : 0;
}

// ---------------------------------------------------------------------------
// TcpClientTransport
// ---------------------------------------------------------------------------

TcpClientTransport::TcpClientTransport(const NetworkConfig& config) : Transport(config), socket_(io_) {}

TcpClientTransport::~TcpClientTransport()
{
    stop();
}

std::string TcpClientTransport::describe() const
{
    return "tcp://" + config_.host + ":" + std::to_string(config_.inputPort);
}

bool TcpClientTransport::start(std::string& error)
{
    auto results = resolve<tcp>(io_, config_.host, config_.inputPort, error);
    if (!results) {
        return false;
    }
    work_ = std::make_unique<asio::executor_work_guard<asio::io_context::executor_type>>(
        asio::make_work_guard(io_));
    reportState(true, "connecting to " + describe());
    asio::async_connect(socket_, *results, [this](error_code ec, const tcp::endpoint& /*endpoint*/) {
        if (ec) {
            fail("cannot connect to " + describe() + ": " + ec.message());
            return;
        }
        logger()->info("connected to {}", describe());
        connected_ = true;
        reportState(true, "connected to " + describe());
        read();
    });
    launch();
    return true;
}

void TcpClientTransport::stop()
{
    Transport::stop();
    error_code ec;
    socket_.shutdown(tcp::socket::shutdown_both, ec);
    socket_.close(ec);
    work_.reset();
    connected_ = false;
}

void TcpClientTransport::fail(std::string_view what)
{
    reportError(what);
    error_code ec;
    socket_.close(ec);
    connected_ = false;
    reportState(false, what);
}

void TcpClientTransport::read()
{
    socket_.async_read_some(asio::buffer(rx_), [this](error_code ec, std::size_t n) {
        if (ec) {
            fail(ec == asio::error::eof ? "CDS closed the connection" : "read failed: " + ec.message());
            return;
        }
        buffer_.insert(buffer_.end(), rx_.begin(), rx_.begin() + static_cast<std::ptrdiff_t>(n));
        if (!dispatchFrames(buffer_, Peer{config_.host, config_.inputPort})) {
            fail("malformed message from the CDS");
            return;
        }
        read();
    });
}

void TcpClientTransport::send(std::span<const std::byte> message)
{
    if (!connected_) {
        reportError("not connected to " + describe());
        return;
    }
    auto payload = std::make_shared<Bytes>(message.begin(), message.end());
    asio::post(io_, [this, payload] {
        if (!socket_.is_open()) {
            return;
        }
        outbox_.push_back(std::move(*payload));
        if (!writing_) {
            writeNext();
        }
    });
}

void TcpClientTransport::writeNext()
{
    writing_ = true;
    asio::async_write(socket_, asio::buffer(outbox_.front()), [this](error_code ec, std::size_t /*n*/) {
        outbox_.pop_front();
        writing_ = false;
        if (ec && ec != asio::error::operation_aborted) {
            fail("write failed: " + ec.message());
        } else if (!outbox_.empty()) {
            writeNext();
        }
    });
}

std::size_t TcpClientTransport::peerCount() const
{
    return connected_ ? 1 : 0;
}

// ---------------------------------------------------------------------------
// factories
// ---------------------------------------------------------------------------

std::unique_ptr<Transport> makeServerTransport(const NetworkConfig& config)
{
    if (config.protocol == TransportProtocol::Udp) {
        return std::make_unique<UdpTransport>(config, config.inputPort, config.outputPort);
    }
    return std::make_unique<TcpServerTransport>(config);
}

std::unique_ptr<Transport> makeClientTransport(const NetworkConfig& config)
{
    if (config.protocol == TransportProtocol::Udp) {
        return std::make_unique<UdpTransport>(config, config.outputPort, config.inputPort);
    }
    return std::make_unique<TcpClientTransport>(config);
}

} // namespace arinc661::net
