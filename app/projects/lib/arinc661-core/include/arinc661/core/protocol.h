// The binary UA <-> CDS protocol: message framing, command blocks and the
// encoding of parameter values. Little- and big-endian messages are accepted;
// replies use the endianness of the request.
//
// Message layout (ARINC 661 Supplement 5 style):
//   "A661" | length (uint32) | version (uint8) | endianness ('L' or 'B')
//   followed by command blocks: commandId (uint32) | blockLength (uint32) | data
// The 10-byte header is always big-endian; blocks use the message endianness.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "arinc661/core/export.h"
#include "arinc661/core/types.h"
#include "arinc661/core/widget_library.h"

namespace arinc661::proto {

inline constexpr std::string_view tag = "A661";
inline constexpr std::size_t headerSize = 10;
inline constexpr std::uint8_t version = 5;

enum class Endian : std::uint8_t { Little = 'L', Big = 'B' };

/// Command identifiers. The numbering follows the ARINC 661 command set
/// (layer commands 0x0001xxxx, widget commands 0x0002xxxx, error reports
/// 0x0003xxxx, event notifications 0x0004xxxx).
enum class Command : std::uint32_t {
    LayerVisible = 0x00010001,
    LayerHide = 0x00010002,
    LayerActive = 0x00010003,
    LayerInactive = 0x00010004,
    LayerAllVisible = 0x0001000A,
    LayerAllHide = 0x0001000B,

    WidgetParameter = 0x00020001,

    ErrLayerUnknown = 0x00030001,
    ErrWidgetUnknown = 0x00030002,
    ErrParameterUnknown = 0x00030003,
    ErrParameterTypeMismatch = 0x00030004,
    ErrUnusedCommand = 0x00030005,
    ErrInvalidCommandStructure = 0x00030006,
    ErrLayerNotActive = 0x00030007,
    ErrWrongArincId = 0x00030008,

    NotifyLayerEvent = 0x00040001,
    NotifyWidgetEvent = 0x00040002,
};

[[nodiscard]] ARINC661_CORE_API std::string_view commandName(std::uint32_t command);

/// A block of a received message: identifier and the payload after the block header.
struct CommandBlock {
    std::uint32_t id{0};
    std::span<const std::byte> data;
};

/// A request block with its layer coordinates decoded.
struct LayerAddress {
    LayerId layer{0};
    ContextId context{1};
};

/// Iterates the blocks of one message.
class ARINC661_CORE_API MessageReader {
public:
    /// Parses the header of `message`. `valid()` is false when the tag or the
    /// version does not match or the buffer is shorter than the declared length.
    explicit MessageReader(std::span<const std::byte> message);

    [[nodiscard]] bool valid() const { return valid_; }
    [[nodiscard]] Endian endian() const { return endian_; }
    [[nodiscard]] std::uint32_t length() const { return length_; }
    [[nodiscard]] std::string error() const { return error_; }

    /// Returns the next block; false when the message is exhausted.
    bool next(CommandBlock& block);

private:
    std::span<const std::byte> message_;
    std::size_t offset_{headerSize};
    Endian endian_{Endian::Little};
    std::uint32_t length_{0};
    bool valid_{false};
    std::string error_;
};

/// Streaming message writer.
class ARINC661_CORE_API MessageWriter {
public:
    explicit MessageWriter(Endian endian = Endian::Little);

    /// Starts a block; the block length is patched by endBlock().
    void beginBlock(std::uint32_t command);
    void endBlock();

    void u8(std::uint8_t v);
    void i8(std::int8_t v);
    void u16(std::uint16_t v);
    void i16(std::int16_t v);
    void u32(std::uint32_t v);
    void i32(std::int32_t v);
    void f32(float v);
    /// Bounded string: uint16 length + bytes.
    void string(std::string_view s);
    void color(const Color& c) { u32(c.toArgb()); }
    void bytes(std::span<const std::byte> raw);

    /// Encodes `value` for the parameter type. Returns false when the value
    /// does not fit the type (nothing is written then).
    bool value(ParamType type, const PropValue& value);
    void address(LayerId layer, ContextId context = 1);

    /// Returns true when no block was written.
    [[nodiscard]] bool empty() const { return buffer_.size() == headerSize; }
    /// Finalises the header and hands out the message bytes.
    [[nodiscard]] std::vector<std::byte> finish();

    [[nodiscard]] Endian endian() const { return endian_; }

private:
    std::vector<std::byte> buffer_;
    Endian endian_;
    std::size_t blockStart_{0};
};

/// A cursor over received bytes with bounds checking.
class ARINC661_CORE_API ByteCursor {
public:
    ByteCursor(std::span<const std::byte> data, Endian endian) : data_(data), endian_(endian) {}

    [[nodiscard]] bool remaining(std::size_t n) const { return pos_ + n <= data_.size(); }
    [[nodiscard]] std::size_t left() const { return data_.size() - pos_; }
    [[nodiscard]] std::size_t position() const { return pos_; }
    [[nodiscard]] bool failed() const { return failed_; }
    [[nodiscard]] std::span<const std::byte> rest() const { return data_.subspan(pos_); }

    std::uint8_t u8();
    std::int8_t i8();
    std::uint16_t u16();
    std::int16_t i16();
    std::uint32_t u32();
    std::int32_t i32();
    float f32();
    std::string string();
    Color color();
    /// Decodes a value of the parameter type; std::monostate on mismatch.
    PropValue value(ParamType type);
    LayerAddress address();
    void skip(std::size_t n);

private:
    std::span<const std::byte> data_;
    Endian endian_;
    std::size_t pos_{0};
    bool failed_{false};
};

/// Decodes one value of `type` starting at `data[0]`. `consumed` receives the
/// number of bytes used; std::monostate when the bytes do not form a value.
[[nodiscard]] ARINC661_CORE_API PropValue decodeValue(std::span<const std::byte> data, Endian endian,
                                                       ParamType type, std::size_t& consumed);

/// Whether the received value can be stored as `type` (see valueMatches).
[[nodiscard]] ARINC661_CORE_API bool typeMatches(ParamType type, const PropValue& value);

/// Framing helper for byte streams: returns the total length of the message at
/// the start of `buffer` when the header is complete, 0 when more bytes are
/// needed, and reports malformed input through `malformed`.
[[nodiscard]] ARINC661_CORE_API std::size_t messageLength(std::span<const std::byte> buffer,
                                                          bool& malformed);

/// Builds a complete A661_CMD_WIDGET_PARAMETER message (client helper).
[[nodiscard]] ARINC661_CORE_API std::vector<std::byte> makeWidgetParameterMessage(
    LayerId layer, ContextId context, WidgetId widget, ParamId param, ParamType type,
    const PropValue& value, Endian endian = Endian::Little);

/// Builds a layer command message (LayerVisible, LayerHide, ...).
[[nodiscard]] ARINC661_CORE_API std::vector<std::byte> makeLayerCommandMessage(
    Command command, LayerId layer, ContextId context, Endian endian = Endian::Little);

} // namespace arinc661::proto
