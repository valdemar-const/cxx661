#include <gtest/gtest.h>

#include <arinc661/net/transport.h>

#include <chrono>
#include <cstdint>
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
    c.inputPort = port;
    return c;
}

NetworkConfig udpConfig(std::uint16_t port, std::uint16_t outputPort)
{
    NetworkConfig c;
    c.protocol = TransportProtocol::Udp;
    c.host = "127.0.0.1";
    c.inputPort = port;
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

Bytes toBytes(const std::vector<std::uint8_t>& bytes)
{
    const auto raw = std::as_bytes(std::span<const std::uint8_t>(bytes));
    return Bytes(raw.begin(), raw.end());
}

/// A661_CMD_SET_PARAMETER of one 32 bit parameter (Byte4 structure).
Bytes setParameterMessage(std::uint8_t layer, std::uint16_t context, std::uint16_t widget, std::uint16_t param,
                          std::uint32_t value)
{
    proto::MessageWriter writer(proto::Endian::Big);
    writer.beginLayerBlock(layer, context);
    writer.beginCommand(proto::CmdSetParameter);
    writer.u16(widget);
    writer.pad(2);
    writer.u16(param);
    writer.pad(2);
    writer.u32(value);
    writer.endCommand();
    writer.endLayerBlock();
    return toBytes(writer.finish());
}

/// A661_CMD_UA_REQUEST (layer request).
Bytes uaRequestMessage(std::uint8_t layer, std::uint16_t context, std::uint16_t request)
{
    proto::MessageWriter writer(proto::Endian::Big);
    writer.beginLayerBlock(layer, context);
    writer.beginCommand(proto::CmdUaRequest);
    writer.u16(request);
    writer.pad(2);
    writer.endCommand();
    writer.endLayerBlock();
    return toBytes(writer.finish());
}

/// A661_NOTIFY_LAYER_EVENT sent back by the CDS.
Bytes layerEventMessage(std::uint8_t layer, std::uint16_t context, std::uint16_t note)
{
    proto::MessageWriter writer(proto::Endian::Big);
    writer.beginLayerBlock(layer, context);
    writer.beginCommand(proto::NotifyLayerEvent);
    writer.u16(note);
    writer.pad(2);
    writer.endCommand();
    writer.endLayerBlock();
    return toBytes(writer.finish());
}

/// Two messages sent back to back: the framing must split the stream.
Bytes joined(const Bytes& a, const Bytes& b)
{
    Bytes out(a);
    out.insert(out.end(), b.begin(), b.end());
    return out;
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
    EXPECT_EQ(server->describe(), "tcp://127.0.0.1:45555");

    auto client = net::makeClientTransport(tcpConfig(45555));
    std::promise<Bytes> reply;
    client->onMessage([&](std::span<const std::byte> m, const net::Peer&) {
        reply.set_value(Bytes(m.begin(), m.end()));
    });
    ASSERT_TRUE(client->start(error)) << error;

    const Bytes msg = setParameterMessage(1, 1, 20, 0xB300, 1500); // A661_POS_X
    // the client may not be connected yet; retry briefly
    for (int i = 0; i < 50 && client->peerCount() == 0; ++i) {
        std::this_thread::sleep_for(20ms);
    }
    ASSERT_EQ(client->peerCount(), 1u);
    client->send(msg);

    const Bytes got = waitFor(received.get_future(), Bytes{});
    ASSERT_EQ(got, msg);
    EXPECT_EQ(waitFor(peer.get_future(), Peer{}).address, "127.0.0.1");

    // a notification of the CDS reaches the UA
    const Bytes note = layerEventMessage(1, 1, proto::NoteLayerIsActive);
    server->send(note);
    EXPECT_EQ(waitFor(reply.get_future(), Bytes{}), note);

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

    const Bytes msg = uaRequestMessage(1, 1, proto::ReqLayerInactive);
    client->send(msg);
    EXPECT_EQ(waitFor(received.get_future(), Bytes{}), msg);

    const Bytes event = setParameterMessage(1, 1, 20, 0xB300, 7);
    server->send(event);
    EXPECT_EQ(waitFor(reply.get_future(), Bytes{}), event) << "answered to the sender's port";

    client->stop();
    server->stop();
}
