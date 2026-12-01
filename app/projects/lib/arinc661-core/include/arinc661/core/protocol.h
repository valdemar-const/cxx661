// The binary UA <-> CDS run-time protocol (ARINC 661 Part 1, 4.5.4):
// block framing, the run-time commands and the parameter structures.
//
// A message is a sequence of layer blocks:
//   A661_BEGIN_BLOCK (0xB0) | LayerIdent (uchar) | ContextNumber (ushort)
//   | BlockSize (ulong) | {Command}+ | A661_END_BLOCK (0xD0) | UnusedPad (24)
// BlockSize counts the size field, the commands and the end marker with its
// pad. A command is:
//   CommandId (ushort) | CommandSize (ushort) | content
// with CommandSize counting from the command identifier. Every datum sits in
// a 32-bit word; structures carry their own padding.
//
// The byte order is not part of the message: the CDS and the UA agree on it
// (big-endian by default, as in the reference toolkit), so every reader and
// writer takes it explicitly.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "arinc661/core/catalog_data.h"
#include "arinc661/core/export.h"
#include "arinc661/core/types.h"

namespace arinc661::proto {

enum class Endian : std::uint8_t { Big, Little };

[[nodiscard]] ARINC661_CORE_API std::string_view toString(Endian endian);

// --- keywords (ARINC 661 Part 1, 4.6) --------------------------------------
inline constexpr std::uint8_t beginBlock = 0xB0;
inline constexpr std::uint8_t endBlock = 0xD0;

enum Command : std::uint16_t {
    CmdSetParameter = 0xCA02,
    CmdUaRequest = 0xCA03,
    NotifyWidgetEvent = 0xCC01,
    NotifyLayerEvent = 0xCC02,
    NotifyException = 0xCC03,
};

enum Request : std::uint16_t {
    ReqLayerActive = 0xDA01,
    ReqLayerInactive = 0xDA02,
    ReqFocusOnWidget = 0xDA03,
    ReqLayerVisible = 0xDA04,
    ReqCursorOnWidget = 0xDA05,
};

enum Note : std::uint16_t {
    NoteReinitLayerData = 0xDC01,
    NoteLayerIsActive = 0xDC02,
    NoteLayerIsInactive = 0xDC03,
    NoteCyclicActivation = 0xDC82,
    NoteConnectorData = 0xDC86,
};

enum Error : std::uint16_t {
    ErrBadCommand = 0xF001,
    ErrCreateAborted = 0xF002,
    ErrSetAborted = 0xF003,
    ErrUaRequestAborted = 0xF004,
    ErrMemoryOverload = 0xF005,
    ErrProcessOverload = 0xF006,
    ErrRenderingOverload = 0xF007,
    ErrExtendAborted = 0xF008,
};

[[nodiscard]] ARINC661_CORE_API std::string_view commandName(std::uint16_t id);
[[nodiscard]] ARINC661_CORE_API std::string_view requestName(std::uint16_t id);
[[nodiscard]] ARINC661_CORE_API std::string_view noteName(std::uint16_t id);
[[nodiscard]] ARINC661_CORE_API std::string_view errorName(std::uint16_t id);

// --- cursor ------------------------------------------------------------------
/// Bounds-checked reader over a byte span.
class ARINC661_CORE_API Cursor {
public:
    Cursor(std::span<const std::uint8_t> data, Endian endian) : data_(data), endian_(endian) {}

    [[nodiscard]] bool ok() const { return !failed_; }
    [[nodiscard]] std::size_t position() const { return pos_; }
    [[nodiscard]] std::size_t left() const { return data_.size() - pos_; }
    [[nodiscard]] bool remaining(std::size_t n) const { return pos_ + n <= data_.size(); }
    void seek(std::size_t position) { pos_ = position; }
    void skip(std::size_t n);
    [[nodiscard]] std::span<const std::uint8_t> rest() const { return data_.subspan(pos_); }
    [[nodiscard]] Endian endian() const { return endian_; }

    std::uint8_t u8();
    std::uint16_t u16();
    std::uint32_t u32();
    std::uint64_t u64();
    float f32();
    /// String of `length` bytes (the terminating NUL is dropped).
    std::string string(std::size_t length);
    std::span<const std::uint8_t> bytes(std::size_t length);
    /// Skips bytes up to the next 32-bit boundary of the buffer.
    void align4();

    /// Reads one scalar of the wire type (no structure padding).
    PropValue scalar(catalog::WireType type);
    /// fr(180): 32-bit signed fraction of a half circle -> degrees.
    static double fr180ToDegrees(std::int32_t raw);
    static std::int32_t degreesToFr180(double degrees);

private:
    std::span<const std::uint8_t> data_;
    Endian endian_;
    std::size_t pos_{0};
    bool failed_{false};
};

// --- reading -----------------------------------------------------------------
struct ARINC661_CORE_API LayerBlock {
    std::uint8_t layer{0};
    std::uint16_t context{0};
    std::uint32_t blockSize{0};
    std::span<const std::uint8_t> commands; // the body between the header and END_BLOCK
};

struct ARINC661_CORE_API CommandBlock {
    std::uint16_t id{0};
    std::uint16_t size{0};
    std::span<const std::uint8_t> content; // after the command header
    std::size_t offset{0};                  // position in the message (diagnostics)
};

/// Iterates the layer blocks of one message.
class ARINC661_CORE_API MessageReader {
public:
    MessageReader(std::span<const std::uint8_t> message, Endian endian);

    /// Next layer block; false at the end or when the block is malformed
    /// (see error()).
    bool next(LayerBlock& block);
    /// Iterates the commands of a layer block.
    static bool nextCommand(const LayerBlock& block, Cursor& cursor, CommandBlock& command, std::string& error);

    [[nodiscard]] const std::string& error() const { return error_; }

    /// Total length of the first layer block at the start of `buffer`
    /// (0 when more bytes are needed); `malformed` is set when the header
    /// cannot be a block start. Used by stream transports (TCP).
    static std::size_t blockSize(std::span<const std::uint8_t> buffer, Endian endian, bool& malformed);

private:
    std::span<const std::uint8_t> message_;
    Endian endian_;
    std::size_t offset_{0};
    std::string error_;
};

// --- writing -----------------------------------------------------------------
/// Streaming writer of one message.
class ARINC661_CORE_API MessageWriter {
public:
    explicit MessageWriter(Endian endian = Endian::Big) : endian_(endian) {}

    [[nodiscard]] Endian endian() const { return endian_; }
    [[nodiscard]] bool empty() const { return buffer_.empty(); }

    void beginLayerBlock(std::uint8_t layer, std::uint16_t context);
    void beginCommand(std::uint16_t id);
    /// Patches the command size (content is padded to 32 bits).
    void endCommand();
    /// Writes END_BLOCK with its 24-bit pad and patches the block size.
    void endLayerBlock();

    void u8(std::uint8_t v);
    void u16(std::uint16_t v);
    void u32(std::uint32_t v);
    void u64(std::uint64_t v);
    void f32(float v);
    void pad(std::size_t n);
    void bytes(std::span<const std::uint8_t> raw);
    /// Run-time string: length (incl. NUL) + characters + NUL + pad to 32 bits.
    void string(std::string_view text);
    /// Writes one scalar of the wire type.
    void scalar(catalog::WireType type, const PropValue& value);
    /// Hands out the finished message.
    [[nodiscard]] std::vector<std::uint8_t> finish() const { return buffer_; }

private:
    std::vector<std::uint8_t> buffer_;
    Endian endian_;
    std::size_t blockSizePos_{0};
    std::size_t commandStart_{0};
    bool inCommand_{false};
};

// --- parameter structures (4.5.4.5) ------------------------------------------
/// Fixed size in bytes of the scalar structures (0 = variable sized).
[[nodiscard]] ARINC661_CORE_API std::size_t structureSize(catalog::ParamStructure structure);
/// Writes the parameter structure with its values (one, or two for POS_XY),
/// each encoded with its wire type. Returns false when a value is missing.
ARINC661_CORE_API bool writeStructure(MessageWriter& writer, catalog::ParamStructure structure,
                                      std::span<const catalog::WireType> types, std::span<const PropValue> parts);
/// Reads a parameter structure. Values come back in the order of the
/// structure's fields: scalar structures give one (or two) values, array
/// structures give one cell per entry (a structure with Index / Value ...).
ARINC661_CORE_API bool readStructure(Cursor& cursor, catalog::ParamStructure structure,
                                     std::span<const catalog::WireType> types, std::vector<PropValue>& values);

/// A661_ERR_* notification command: ExceptionType + UnusedPad (no OEM data).
ARINC661_CORE_API void writeException(MessageWriter& writer, std::uint16_t errorType);

/// Length of a run-time string field (length word + text + NUL + pad).
[[nodiscard]] ARINC661_CORE_API std::size_t stringFieldSize(std::string_view text);

} // namespace arinc661::proto
