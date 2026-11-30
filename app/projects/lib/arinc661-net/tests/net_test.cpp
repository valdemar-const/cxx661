#include <gtest/gtest.h>

#include <arinc661/net/transport.h>

#include <chrono>
#include <future>
#include <thread>

using namespace arinc661;
using namespace arinc661::net;
using namespace std::chrono_literals;

namespace {

NetworkConfig tcpConfig(std::uint16_t port)
{
    NetworkConfig c;
    c.protocol = TransportProtocol::Tcp;
    c.host = "127.0.0.1";
    c.port = port;
    return c;
}

NetworkConfig udpConfig(std::uint16_t port, std::uint16_t outputPort)
{
    NetworkConfig c;
    c.protocol = TransportProtocol::Udp;
    c.host = "127.0.0.1";
    c.port = port;
    c.outputPort = outputPort;
    return c;
}

template <typename T>
T waitFor(std::future<T> future, T fallback)
{
    if (future.wait_for(5s) != std::future_status::ready) {
        return fallback;
    }
    return future.get();
}

} // namespace

TEST(Transport, TcpLoopback)
{
    auto server = net::makeServerTransport(tcpConfig(45555));
    std::promise<Bytes> received;
    std::promise<Peer> peer;
    server->onMessage([&](std::span<const std::byte> m, const net::Peer& from) {
        peer.set_value(from);
        received.set_value(Bytes(m.begin(), m.end()));
    });
    std::string error;
    ASSERT_TRUE(server->start(error)) << error;
    EXPECT_TRUE(server->isRunning());

    auto client = net::makeClientTransport(tcpConfig(45555));
    std::promise<Bytes> reply;
    client->onMessage([&](std::span<const std::byte> m, const net::Peer&) {
        reply.set_value(Bytes(m.begin(), m.end()));
    });
    ASSERT_TRUE(client->start(error)) << error;

    const Bytes msg = proto::makeWidgetParameterMessage(1, 1, 20, 0xB001, ParamType::String,
                                                        PropValue(std::string("hello")));
    // the client may not be connected yet; retry briefly
    for (int i = 0; i < 50 && client->peerCount() == 0; ++i) {
        std::this_thread::sleep_for(20ms);
    }
    ASSERT_EQ(client->peerCount(), 1u);
    client->send(msg);

    const Bytes got = waitFor(received.get_future(), Bytes{});
    ASSERT_EQ(got, msg);
    EXPECT_EQ(waitFor(peer.get_future(), Peer{}).address, "127.0.0.1");

    // a reply from the CDS reaches the UA
    const Bytes err = proto::makeLayerCommandMessage(proto::Command::LayerVisible, 1, 1);
    server->send(err);
    EXPECT_EQ(waitFor(reply.get_future(), Bytes{}), err);

    EXPECT_EQ(server->peerCount(), 1u);
    client->stop();
    for (int i = 0; i < 50 && server->peerCount() != 0; ++i) {
        std::this_thread::sleep_for(20ms);
    }
    EXPECT_EQ(server->peerCount(), 0u) << "the server drops closed sessions";
    server->stop();
    EXPECT_FALSE(server->isRunning());

    // a busy port is reported
    auto busy = net::makeServerTransport(tcpConfig(45555));
    ASSERT_TRUE(busy->start(error)) << error;
    auto second = net::makeServerTransport(tcpConfig(45555));
    EXPECT_FALSE(second->start(error));
    EXPECT_FALSE(error.empty());
    busy->stop();
}

TEST(Transport, UdpLoopback)
{
    auto server = net::makeServerTransport(udpConfig(45556, 45557));
    std::promise<Bytes> received;
    server->onMessage([&](std::span<const std::byte> m, const net::Peer&) {
        received.set_value(Bytes(m.begin(), m.end()));
    });
    std::string error;
    ASSERT_TRUE(server->start(error)) << error;

    auto client = net::makeClientTransport(udpConfig(45556, 45557));
    std::promise<Bytes> reply;
    client->onMessage([&](std::span<const std::byte> m, const net::Peer&) {
        reply.set_value(Bytes(m.begin(), m.end()));
    });
    ASSERT_TRUE(client->start(error)) << error;
    std::this_thread::sleep_for(50ms);

    const Bytes msg = proto::makeLayerCommandMessage(proto::Command::LayerHide, 1, 1);
    client->send(msg);
    EXPECT_EQ(waitFor(received.get_future(), Bytes{}), msg);

    const Bytes event = proto::makeWidgetParameterMessage(1, 1, 20, 0xB001, ParamType::Long,
                                                          PropValue(std::int64_t{7}), proto::Endian::Big);
    server->send(event);
    EXPECT_EQ(waitFor(reply.get_future(), Bytes{}), event) << "answered to the sender's port";

    client->stop();
    server->stop();
}
