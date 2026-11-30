#include "arinc661/core/protocol.h"

#include <bit>
#include <cstring>

#include "arinc661/core/logging.h"

namespace arinc661::proto {

namespace {

constexpr std::byte kTagBytes[4] = {std::byte{'A'}, std::byte{'6'}, std::byte{'6'}, std::byte{'1'}};

std::uint16_t readU16(const std::byte* p, Endian e)
{
    const auto b0 = static_cast<std::uint16_t>(p[0]);
    const auto b1 = static_cast<std::uint16_t>(p[1]);
    return e == Endian::Big ? static_cast<std::uint16_t>((b0 << 8U) | b1)
                            : static_cast<std::uint16_t>((b1 << 8U) | b0);
}

std::uint32_t readU32(const std::byte* p, Endian e)
{
    const auto b0 = static_cast<std::uint32_t>(p[0]);
    const auto b1 = static_cast<std::uint32_t>(p[1]);
    const auto b2 = static_cast<std::uint32_t>(p[2]);
    const auto b3 = static_cast<std::uint32_t>(p[3]);
    if (e == Endian::Big) {
        return (b0 << 24U) | (b1 << 16U) | (b2 << 8U) | b3;
    }
    return (b3 << 24U) | (b2 << 16U) | (b1 << 8U) | b0;
}

void writeU16(std::byte* p, std::uint16_t v, Endian e)
{
    const auto b0 = static_cast<std::byte>(v >> 8U);
    const auto b1 = static_cast<std::byte>(v & 0xFFU);
    if (e == Endian::Big) {
        p[0] = b0;
        p[1] = b1;
    } else {
        p[0] = b1;
        p[1] = b0;
    }
}

void writeU32(std::byte* p, std::uint32_t v, Endian e)
{
    const std::byte b[4] = {static_cast<std::byte>((v >> 24U) & 0xFFU), static_cast<std::byte>((v >> 16U) & 0xFFU),
                            static_cast<std::byte>((v >> 8U) & 0xFFU), static_cast<std::byte>(v & 0xFFU)};
    if (e == Endian::Big) {
        std::memcpy(p, b, 4);
    } else {
        for (int i = 0; i < 4; ++i) {
            p[i] = b[3 - i];
        }
    }
}

float bitsToFloat(std::uint32_t bits)
{
    return std::bit_cast<float>(bits);
}

std::uint32_t floatToBits(float f)
{
    return std::bit_cast<std::uint32_t>(f);
}

template <typename T>
bool inRange(std::int64_t v)
{
    return v >= static_cast<std::int64_t>(std::numeric_limits<T>::min())
           && v <= static_cast<std::int64_t>(std::numeric_limits<T>::max());
}

} // namespace

std::string_view commandName(std::uint32_t command)
{
    switch (static_cast<Command>(command)) {
    case Command::LayerVisible: return "A661_CMD_LAYER_VISIBLE";
    case Command::LayerHide: return "A661_CMD_LAYER_HIDE";
    case Command::LayerActive: return "A661_CMD_LAYER_ACTIVE";
    case Command::LayerInactive: return "A661_CMD_LAYER_INACTIVE";
    case Command::LayerAllVisible: return "A661_CMD_LAYER_ALL_VISIBLE";
    case Command::LayerAllHide: return "A661_CMD_LAYER_ALL_HIDE";
    case Command::WidgetParameter: return "A661_CMD_WIDGET_PARAMETER";
    case Command::ErrLayerUnknown: return "A661_ERR_LAYER_UNKNOWN";
    case Command::ErrWidgetUnknown: return "A661_ERR_WIDGET_UNKNOWN";
    case Command::ErrParameterUnknown: return "A661_ERR_PARAMETER_UNKNOWN";
    case Command::ErrParameterTypeMismatch: return "A661_ERR_PARAMETER_TYPE_MISMATCH";
    case Command::ErrUnusedCommand: return "A661_ERR_UNUSED_COMMAND";
    case Command::ErrInvalidCommandStructure: return "A661_ERR_INVALID_COMMAND_STRUCTURE";
    case Command::ErrLayerNotActive: return "A661_ERR_LAYER_NOT_ACTIVE";
    case Command::ErrWrongArincId: return "A661_ERR_WRONG_ARINC_ID";
    case Command::NotifyLayerEvent: return "A661_NOTIFY_LAYER_EVENT";
    case Command::NotifyWidgetEvent: return "A661_NOTIFY_WIDGET_EVENT";
    default: return "A661_CMD_UNKNOWN";
    }
}

// ---------------------------------------------------------------------------
// MessageReader
// ---------------------------------------------------------------------------

MessageReader::MessageReader(std::span<const std::byte> message) : message_(message)
{
    if (message.size() < headerSize) {
        valid_ = false;
        error_ = "message shorter than the " + std::to_string(headerSize) + "-byte header";
        return;
    }
    for (std::size_t i = 0; i < 4; ++i) {
        if (message[i] != kTagBytes[i]) {
            error_ = "wrong message tag (expected \"A661\")";
            return;
        }
    }
    // The header itself is always big-endian.
    length_ = readU32(message.data() + 4, Endian::Big);
    const auto ver = static_cast<std::uint8_t>(message[8]);
    if (ver < 1 || ver > 10) {
        error_ = "unsupported protocol version " + std::to_string(ver);
        return;
    }
    const auto e = static_cast<std::uint8_t>(message[9]);
    if (e != static_cast<std::uint8_t>(Endian::Little) && e != static_cast<std::uint8_t>(Endian::Big)) {
        error_ = "unknown endianness byte";
        return;
    }
    endian_ = static_cast<Endian>(e);
    if (length_ < headerSize) {
        error_ = "declared message length is shorter than the header";
        return;
    }
    if (length_ > message.size()) {
        error_ = "declared message length exceeds the buffer (" + std::to_string(length_) + " > "
                 + std::to_string(message.size()) + ")";
        return;
    }
    message_ = message.first(length_);
    valid_ = true;
}

bool MessageReader::next(CommandBlock& block)
{
    if (!valid_ || offset_ + 8 > message_.size()) {
        return false;
    }
    const std::uint32_t id = readU32(message_.data() + offset_, endian_);
    const std::uint32_t blockLength = readU32(message_.data() + offset_ + 4, endian_);
    if (blockLength < 8 || offset_ + blockLength > message_.size()) {
        error_ = "block length out of range at offset " + std::to_string(offset_);
        valid_ = false;
        return false;
    }
    block.id = id;
    block.data = message_.subspan(offset_ + 8, blockLength - 8);
    offset_ += blockLength;
    return true;
}

// ---------------------------------------------------------------------------
// MessageWriter
// ---------------------------------------------------------------------------

MessageWriter::MessageWriter(Endian endian) : buffer_(headerSize), endian_(endian)
{
    for (std::size_t i = 0; i < 4; ++i) {
        buffer_[i] = kTagBytes[i];
    }
    buffer_[8] = static_cast<std::byte>(version);
    buffer_[9] = static_cast<std::byte>(endian);
}

void MessageWriter::beginBlock(std::uint32_t command)
{
    blockStart_ = buffer_.size();
    u32(command);
    u32(0); // patched in endBlock()
}

void MessageWriter::endBlock()
{
    writeU32(buffer_.data() + blockStart_ + 4, static_cast<std::uint32_t>(buffer_.size() - blockStart_),
             endian_);
}

void MessageWriter::u8(std::uint8_t v)
{
    buffer_.push_back(static_cast<std::byte>(v));
}

void MessageWriter::i8(std::int8_t v)
{
    buffer_.push_back(static_cast<std::byte>(v));
}

void MessageWriter::u16(std::uint16_t v)
{
    const std::size_t at = buffer_.size();
    buffer_.resize(at + 2);
    writeU16(buffer_.data() + at, v, endian_);
}

void MessageWriter::i16(std::int16_t v)
{
    u16(static_cast<std::uint16_t>(v));
}

void MessageWriter::u32(std::uint32_t v)
{
    const std::size_t at = buffer_.size();
    buffer_.resize(at + 4);
    writeU32(buffer_.data() + at, v, endian_);
}

void MessageWriter::i32(std::int32_t v)
{
    u32(static_cast<std::uint32_t>(v));
}

void MessageWriter::f32(float v)
{
    u32(floatToBits(v));
}

void MessageWriter::string(std::string_view s)
{
    const auto len = static_cast<std::uint16_t>(std::min<std::size_t>(s.size(), 0xFFFFU));
    u16(len);
    for (std::size_t i = 0; i < len; ++i) {
        buffer_.push_back(static_cast<std::byte>(s[i]));
    }
}

void MessageWriter::bytes(std::span<const std::byte> raw)
{
    buffer_.insert(buffer_.end(), raw.begin(), raw.end());
}

void MessageWriter::address(LayerId layer, ContextId context)
{
    u32(layer);
    u32(context);
}

bool MessageWriter::value(ParamType type, const PropValue& v)
{
    switch (type) {
    case ParamType::Bool: {
        if (auto b = std::get_if<bool>(&v)) {
            u8(*b ? 1 : 0);
            return true;
        }
        break;
    }
    case ParamType::Char:
    case ParamType::Short:
    case ParamType::Long: {
        if (auto i = std::get_if<std::int64_t>(&v)) {
            if (type == ParamType::Long) {
                if (!inRange<std::int32_t>(*i)) break;
                i32(static_cast<std::int32_t>(*i));
            } else if (type == ParamType::Short) {
                if (!inRange<std::int16_t>(*i)) break;
                i16(static_cast<std::int16_t>(*i));
            } else {
                if (!inRange<std::int8_t>(*i)) break;
                i8(static_cast<std::int8_t>(*i));
            }
            return true;
        }
        break;
    }
    case ParamType::UChar:
    case ParamType::UShort:
    case ParamType::ULong:
    case ParamType::Font: {
        if (auto i = std::get_if<std::int64_t>(&v); i && *i >= 0) {
            if (type == ParamType::ULong) {
                if (!inRange<std::uint32_t>(*i)) break;
                u32(static_cast<std::uint32_t>(*i));
            } else if (type == ParamType::UShort) {
                if (!inRange<std::uint16_t>(*i)) break;
                u16(static_cast<std::uint16_t>(*i));
            } else {
                if (!inRange<std::uint8_t>(*i)) break;
                u8(static_cast<std::uint8_t>(*i));
            }
            return true;
        }
        break;
    }
    case ParamType::Float: {
        if (auto d = std::get_if<double>(&v)) {
            f32(static_cast<float>(*d));
            return true;
        }
        break;
    }
    case ParamType::String:
    case ParamType::Structure: {
        if (auto s = std::get_if<std::string>(&v)) {
            string(*s);
            return true;
        }
        break;
    }
    case ParamType::Color: {
        if (auto c = std::get_if<Color>(&v)) {
            color(*c);
            return true;
        }
        break;
    }
    }
    return false;
}

std::vector<std::byte> MessageWriter::finish()
{
    writeU32(buffer_.data() + 4, static_cast<std::uint32_t>(buffer_.size()), Endian::Big);
    return std::move(buffer_);
}

// ---------------------------------------------------------------------------
// ByteCursor
// ---------------------------------------------------------------------------

std::uint8_t ByteCursor::u8()
{
    if (!remaining(1)) {
        failed_ = true;
        return 0;
    }
    return static_cast<std::uint8_t>(data_[pos_++]);
}

std::int8_t ByteCursor::i8()
{
    return static_cast<std::int8_t>(u8());
}

std::uint16_t ByteCursor::u16()
{
    if (!remaining(2)) {
        failed_ = true;
        return 0;
    }
    const std::uint16_t v = readU16(data_.data() + pos_, endian_);
    pos_ += 2;
    return v;
}

std::int16_t ByteCursor::i16()
{
    return static_cast<std::int16_t>(u16());
}

std::uint32_t ByteCursor::u32()
{
    if (!remaining(4)) {
        failed_ = true;
        return 0;
    }
    const std::uint32_t v = readU32(data_.data() + pos_, endian_);
    pos_ += 4;
    return v;
}

std::int32_t ByteCursor::i32()
{
    return static_cast<std::int32_t>(u32());
}

float ByteCursor::f32()
{
    return bitsToFloat(u32());
}

std::string ByteCursor::string()
{
    const auto len = u16();
    if (!remaining(len)) {
        failed_ = true;
        return {};
    }
    std::string s;
    s.resize(len);
    for (std::uint16_t i = 0; i < len; ++i) {
        s[i] = static_cast<char>(data_[pos_ + i]);
    }
    pos_ += len;
    return s;
}

Color ByteCursor::color()
{
    return Color::fromArgb(u32());
}

PropValue ByteCursor::value(ParamType type)
{
    switch (type) {
    case ParamType::Bool: return u8() != 0;
    case ParamType::Char: return static_cast<std::int64_t>(i8());
    case ParamType::UChar:
    case ParamType::Font: return static_cast<std::int64_t>(u8());
    case ParamType::Short: return static_cast<std::int64_t>(i16());
    case ParamType::UShort: return static_cast<std::int64_t>(u16());
    case ParamType::Long: return static_cast<std::int64_t>(i32());
    case ParamType::ULong: return static_cast<std::int64_t>(u32());
    case ParamType::Float: return static_cast<double>(f32());
    case ParamType::String:
    case ParamType::Structure: return string();
    case ParamType::Color: return color();
    }
    failed_ = true;
    return std::monostate{};
}

LayerAddress ByteCursor::address()
{
    LayerAddress a;
    a.layer = u32();
    a.context = u32();
    return a;
}

void ByteCursor::skip(std::size_t n)
{
    if (!remaining(n)) {
        failed_ = true;
        pos_ = data_.size();
        return;
    }
    pos_ += n;
}

PropValue decodeValue(std::span<const std::byte> data, Endian endian, ParamType type, std::size_t& consumed)
{
    consumed = 0;
    ByteCursor c(data, endian);
    PropValue v = c.value(type);
    if (c.failed()) {
        return std::monostate{};
    }
    consumed = c.position();
    return v;
}

bool typeMatches(ParamType type, const PropValue& value)
{
    switch (type) {
    case ParamType::Bool: return std::holds_alternative<bool>(value);
    case ParamType::Char:
    case ParamType::Short:
    case ParamType::Long:
    case ParamType::UChar:
    case ParamType::UShort:
    case ParamType::ULong:
    case ParamType::Font: return std::holds_alternative<std::int64_t>(value);
    case ParamType::Float: return std::holds_alternative<double>(value);
    case ParamType::String:
    case ParamType::Structure: return std::holds_alternative<std::string>(value);
    case ParamType::Color: return std::holds_alternative<Color>(value);
    }
    return false;
}

std::size_t messageLength(std::span<const std::byte> buffer, bool& malformed)
{
    malformed = false;
    if (buffer.size() < headerSize) {
        if (buffer.size() >= 4) {
            for (std::size_t i = 0; i < 4; ++i) {
                if (buffer[i] != kTagBytes[i]) {
                    malformed = true;
                    return 0;
                }
            }
        }
        return 0;
    }
    for (std::size_t i = 0; i < 4; ++i) {
        if (buffer[i] != kTagBytes[i]) {
            malformed = true;
            return 0;
        }
    }
    const std::uint32_t len = readU32(buffer.data() + 4, Endian::Big);
    if (len < headerSize || len > 16U * 1024U * 1024U) {
        malformed = true;
        return 0;
    }
    return len;
}

std::vector<std::byte> makeWidgetParameterMessage(LayerId layer, ContextId context, WidgetId widget,
                                                  ParamId param, ParamType type, const PropValue& value,
                                                  Endian endian)
{
    MessageWriter w(endian);
    w.beginBlock(static_cast<std::uint32_t>(Command::WidgetParameter));
    w.address(layer, context);
    w.u32(widget);
    w.u16(param);
    w.u8(static_cast<std::uint8_t>(type));
    w.value(type, value);
    w.endBlock();
    return w.finish();
}

std::vector<std::byte> makeLayerCommandMessage(Command command, LayerId layer, ContextId context, Endian endian)
{
    MessageWriter w(endian);
    w.beginBlock(static_cast<std::uint32_t>(command));
    w.address(layer, context);
    w.endBlock();
    return w.finish();
}

} // namespace arinc661::proto
