#include "arinc661/rpc/server.h"

#include <atomic>
#include <boost/asio.hpp>
#include <chrono>
#include <map>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <thread>

#include "arinc661/rpc/jsonrpc.h"

namespace arinc661::rpc {

using namespace arinc661::editor;

namespace {

namespace asio = boost::asio;
using asio::ip::tcp;

constexpr std::size_t kMaxHeaderBytes = 64 * 1024;
constexpr std::size_t kMaxBodyBytes = 32 * 1024 * 1024;
constexpr int kSessionTimeoutSeconds = 120;

std::string toLower(std::string text)
{
    for (char& c : text) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return text;
}

/// One line of an HTTP header: "Name: value".
std::optional<std::pair<std::string, std::string>> headerLine(const std::string& line)
{
    const std::size_t colon = line.find(':');
    if (colon == std::string::npos) return std::nullopt;
    std::string name = toLower(line.substr(0, colon));
    std::string value = line.substr(colon + 1);
    const auto isSpace = [](unsigned char c) { return c == ' ' || c == '\t'; };
    while (!value.empty() && isSpace(static_cast<unsigned char>(value.front()))) value.erase(value.begin());
    while (!value.empty() && isSpace(static_cast<unsigned char>(value.back()))) value.pop_back();
    while (!name.empty() && isSpace(static_cast<unsigned char>(name.back()))) name.pop_back();
    return std::make_pair(std::move(name), std::move(value));
}

/// "Bearer <token>" of the Authorization header ("" when absent or of another kind).
std::string bearerToken(const std::string& authorization)
{
    const std::string lower = toLower(authorization);
    if (!lower.starts_with("bearer ")) return {};
    std::string token = authorization.substr(7);
    while (!token.empty() && (token.front() == ' ' || token.front() == '\t')) token.erase(token.begin());
    return token;
}

std::string httpStatus(int code, const std::string& reason)
{
    return "HTTP/1.1 " + std::to_string(code) + " " + reason + "\r\n";
}

/// A complete answer with a JSON body (or an empty body for 204).
std::string httpResponse(int code, const std::string& reason, const std::string& body, const std::string& contentType = "application/json; charset=utf-8")
{
    std::string out = httpStatus(code, reason);
    out += "Server: cxx661-editor\r\n";
    out += "Access-Control-Allow-Origin: *\r\n";
    out += "Access-Control-Allow-Methods: GET, POST, OPTIONS\r\n";
    out += "Access-Control-Allow-Headers: Content-Type, Authorization\r\n";
    if (body.empty()) {
        out += "Content-Length: 0\r\n";
    } else {
        out += "Content-Type: " + contentType + "\r\n";
        out += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    out += "Connection: close\r\n\r\n";
    out += body;
    return out;
}

std::string textPage(const std::string& title, const std::string& text)
{
    std::string out = "<!doctype html><html lang=\"ru\"><head><meta charset=\"utf-8\"><title>";
    out += title;
    out += "</title><style>body{font-family:system-ui,sans-serif;margin:2rem;max-width:60rem}pre{background:#f3f4f6;padding:1rem;overflow:auto}</style></head><body><h1>";
    out += title;
    out += "</h1><pre>";
    for (char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        default: out += c; break;
        }
    }
    out += "</pre></body></html>";
    return out;
}

} // namespace

// ---------------------------------------------------------------------------
// RpcServer
// ---------------------------------------------------------------------------

class RpcServer::Impl {
public:
    struct Session {
        explicit Session(asio::io_context& io) : socket(io), timer(io)
        {
        }
        tcp::socket socket;
        asio::steady_timer timer;
        std::string buffer;
        std::string response; // owned by the session while async_write is in flight
        bool timedOut{false};

        void cancelSocket()
        {
            boost::system::error_code ec;
            socket.close(ec);
        }
    };

    Handler handler;
    std::string token;
    Value info = Value::object();
    std::function<void(const std::string& line)> logger;
    asio::io_context io;
    std::optional<tcp::acceptor> acceptor;
    std::thread thread;
    std::atomic<std::uint16_t>* port = nullptr;
    std::atomic<bool>* running = nullptr;
    std::string host;

    void log(const std::string& line)
    {
        if (logger) logger(line);
    }

    void accept()
    {
        auto session = std::make_shared<Session>(io);
        acceptor->async_accept(session->socket, [this, session](const boost::system::error_code& ec) {
            if (!running->load()) return;
            if (ec) return;
            armTimer(session);
            readHeaders(session);
            accept();
        });
    }

    void armTimer(const std::shared_ptr<Session>& session)
    {
        session->timer.expires_after(std::chrono::seconds(kSessionTimeoutSeconds));
        session->timer.async_wait([session](const boost::system::error_code& ec) {
            if (ec) return;
            session->timedOut = true;
            session->cancelSocket();
        });
    }

    void finish(const std::shared_ptr<Session>& session, const std::string& response)
    {
        try {
            session->timer.cancel(); // the answer is on its way: the deadline is off
        } catch (const std::exception&) {
        }
        // async_write must not look at the caller's string: it is a temporary at
        // most call sites, and the operation outlives this function.
        session->response = response;
        asio::async_write(session->socket, asio::buffer(session->response), [session](const boost::system::error_code&, std::size_t) {
            boost::system::error_code ignored;
            session->socket.shutdown(tcp::socket::shutdown_both, ignored);
            session->socket.close(ignored);
        });
    }

    void readHeaders(const std::shared_ptr<Session>& session)
    {
        asio::async_read_until(session->socket, asio::dynamic_buffer(session->buffer), "\r\n\r\n",
                               [this, session](const boost::system::error_code& ec, std::size_t) {
                                   if (ec) return;
                                   if (session->buffer.size() > kMaxHeaderBytes) return;
                                   // the position of the end of the head (the count of the call
                                   // counts the delimiter in or not, depending on the Boost version)
                                   const std::size_t headEnd = session->buffer.find("\r\n\r\n");
                                   if (headEnd == std::string::npos) return;
                                   handle(session, headEnd + 4);
                               });
    }

    void readBody(const std::shared_ptr<Session>& session, std::string head, std::size_t contentLength)
    {
        if (contentLength > kMaxBodyBytes) {
            finish(session, httpResponse(413, "Payload Too Large", dump(errorResponse(nullptr, code::invalidRequest, "тело запроса больше 32 МБ"))));
            return;
        }
        const std::size_t have = session->buffer.size() - head.size();
        asio::async_read(session->socket, asio::dynamic_buffer(session->buffer), asio::transfer_exactly(contentLength - std::min(have, contentLength)),
                         [this, session, head = std::move(head), contentLength](const boost::system::error_code& ec, std::size_t) {
                             if (ec) return;
                             const std::string body = session->buffer.substr(head.size(), contentLength);
                             handlePost(session, body);
                         });
    }

    /// The head is complete: the request line and the headers decide what happens.
    void handle(const std::shared_ptr<Session>& session, std::size_t headEnd)
    {
        const std::string head = session->buffer.substr(0, headEnd);
        std::istringstream lines(head);
        std::string line;
        std::getline(lines, line);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream requestLine(line);
        std::string method;
        std::string target;
        std::string version;
        requestLine >> method >> target >> version;
        (void)version;
        std::map<std::string, std::string> headers;
        while (std::getline(lines, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) break;
            if (auto h = headerLine(line)) headers[h->first] = h->second;
        }
        const auto header = [&headers](const char* name) -> std::string {
            const auto it = headers.find(name);
            return it != headers.end() ? it->second : std::string();
        };
        if (method == "OPTIONS") {
            finish(session, httpResponse(204, "No Content", ""));
            return;
        }
        if (method == "GET") {
            Value status = info;
            status["url"] = "http://" + host + ":" + std::to_string(port->load());
            const std::string text = "cxx661-editor: локальный сервер управления (JSON-RPC 2.0 over HTTP)\n\n" +
                                     dumpPretty(status) +
                                     "\n\nПример вызова (POST /):\n" +
                                     "  curl -s -X POST http://" + host + ":" + std::to_string(port->load()) +
                                     " -H 'Content-Type: application/json' -d '{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"hello\"}'\n";
            finish(session, httpResponse(200, "OK", textPage("cxx661-editor", text), "text/html; charset=utf-8"));
            return;
        }
        if (method != "POST") {
            finish(session, httpResponse(405, "Method Not Allowed", dump(errorResponse(nullptr, code::invalidRequest, "только GET, POST и OPTIONS"))));
            return;
        }
        if (!token.empty() && bearerToken(header("authorization")) != token) {
            finish(session, httpResponse(401, "Unauthorized",
                                         dump(errorResponse(nullptr, code::unauthorized, "нужен заголовок Authorization: Bearer <токен из настроек [rpc].token>"))));
            return;
        }
        std::size_t contentLength = 0;
        const std::string lengthText = header("content-length");
        if (!lengthText.empty()) {
            try {
                contentLength = static_cast<std::size_t>(std::stoull(lengthText));
            } catch (const std::exception&) {
                finish(session, httpResponse(400, "Bad Request", dump(errorResponse(nullptr, code::invalidRequest, "Content-Length не число"))));
                return;
            }
        }
        if (session->buffer.size() >= headEnd + contentLength) {
            const std::string body = session->buffer.substr(headEnd, contentLength);
            handlePost(session, body);
            return;
        }
        readBody(session, head, contentLength);
    }

    /// A POST body: parse, answer every request (or the one error of the body).
    void handlePost(const std::shared_ptr<Session>& session, const std::string& body)
    {
        const Parsed parsed = parseRequests(body);
        if (!parsed.ok()) {
            finish(session, httpResponse(400, "Bad Request", dump(parsed.error)));
            return;
        }
        std::vector<Value> responses;
        for (const Request& request : parsed.requests) {
            if (request.method.empty()) {
                responses.push_back(errorResponse(nullptr, code::invalidRequest, "элемент пакета не запрос JSON-RPC 2.0"));
                continue;
            }
            if (request.notification) continue; // no answer
            if (!handler) {
                responses.push_back(errorResponse(request.id, code::unavailable, "сервер не подключён к редактору"));
                continue;
            }
            try {
                responses.push_back(resultResponse(request.id, handler(request)));
            } catch (const CallError& e) {
                responses.push_back(errorResponse(request.id, e.code, e.what(), e.data));
            } catch (const std::exception& e) {
                responses.push_back(errorResponse(request.id, code::internalError, std::string("внутренняя ошибка: ") + e.what()));
            } catch (...) {
                responses.push_back(errorResponse(request.id, code::internalError, "внутренняя ошибка"));
            }
        }
        const std::string answer = serializeResponses(responses);
        if (answer.empty()) {
            finish(session, httpResponse(204, "No Content", ""));
            return;
        }
        finish(session, httpResponse(200, "OK", answer));
    }
};

RpcServer::RpcServer() : impl_(std::make_unique<Impl>())
{
    impl_->port = &port_;
    impl_->running = &running_;
}

RpcServer::~RpcServer()
{
    stop();
}

void RpcServer::setHandler(Handler handler)
{
    impl_->handler = std::move(handler);
}

void RpcServer::setAuthToken(std::string token)
{
    impl_->token = std::move(token);
}

void RpcServer::setInfo(Value info)
{
    impl_->info = std::move(info);
}

void RpcServer::setLogger(std::function<void(const std::string& line)> logger)
{
    impl_->logger = std::move(logger);
}

bool RpcServer::start(const std::string& host, const std::vector<int>& ports, std::string& error)
{
    if (running_.load()) stop();
    host_ = host;
    boost::system::error_code ec;
    const asio::ip::address address = asio::ip::make_address(host, ec);
    if (ec) {
        error = "адрес '" + host + "' не разбирается: " + ec.message();
        return false;
    }
    std::uint16_t bound = 0;
    std::string tried;
    for (int candidate : ports) {
        if (candidate <= 0 || candidate > 65535) continue;
        const tcp::endpoint endpoint(address, static_cast<std::uint16_t>(candidate));
        tcp::acceptor acceptor(impl_->io);
        acceptor.open(endpoint.protocol(), ec);
        if (ec) continue;
#ifndef _WIN32
        // On Windows SO_REUSEADDR lets a second listener bind the same port:
        // the next free port would never be looked for.
        asio::socket_base::reuse_address reuse(true);
        acceptor.set_option(reuse, ec);
#endif
        acceptor.bind(endpoint, ec);
        if (ec) {
            if (!tried.empty()) tried += ", ";
            tried += std::to_string(candidate);
            continue;
        }
        acceptor.listen(asio::socket_base::max_listen_connections, ec);
        if (ec) continue;
        impl_->acceptor.emplace(std::move(acceptor));
        bound = static_cast<std::uint16_t>(candidate);
        break;
    }
    if (bound == 0) {
        error = "не удалось открыть порт на " + host + " (заняты: " + tried + ")";
        return false;
    }
    impl_->host = host;
    port_.store(bound);
    running_.store(true);
    impl_->accept();
    impl_->thread = std::thread([this] { impl_->io.run(); });
    return true;
}

void RpcServer::stop()
{
    if (!running_.exchange(false)) return;
    asio::post(impl_->io, [this] {
        boost::system::error_code ec;
        if (impl_->acceptor) {
            impl_->acceptor->close(ec);
            impl_->acceptor.reset();
        }
        impl_->io.stop();
    });
    if (impl_->thread.joinable()) impl_->thread.join();
    impl_->io.restart();
    port_.store(0);
}

std::string RpcServer::url() const
{
    return "http://" + host_ + ":" + std::to_string(port_.load());
}

} // namespace arinc661::rpc
