#include "arinc661/core/protocol.h"

#include <bit>
#include <cstring>

namespace arinc661::proto {

namespace {

using catalog::ParamStructure;
using catalog::WireType;

constexpr std::size_t blockHeaderSize = 8; // BEGIN_BLOCK + layer + context + size
constexpr std::size_t blockTrailerSize = 4; // END_BLOCK + 24-bit pad

std::uint16_t read16(const std::uint8_t* p, Endian endian)
{
    const auto value = static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[0]) << 8U | p[1]);
    return endian == Endian::Big ? value : std::byteswap(value);
}

std::uint32_t read32(const std::uint8_t* p, Endian endian)
{
    std::uint32_t value = 0;
    for (int i = 0; i < 4; ++i) {
        value = value << 8U | p[i];
    }
    return endian == Endian::Big ? value : std::byteswap(value);
}

const std::int64_t* int64Of(const PropValue& value)
{
    return get_if<std::int64_t>(&value);
}

} // namespace

std::string_view toString(Endian endian)
{
    return endian == Endian::Big ? "big-endian" : "little-endian";
}

std::string_view commandName(std::uint16_t id)
{
    switch (id) {
    case CmdSetParameter: return "A661_CMD_SET_PARAMETER";
    case CmdUaRequest: return "A661_CMD_UA_REQUEST";
    case NotifyWidgetEvent: return "A661_NOTIFY_WIDGET_EVENT";
    case NotifyLayerEvent: return "A661_NOTIFY_LAYER_EVENT";
    case NotifyException: return "A661_NOTIFY_EXCEPTION";
    default: return "A661_UNKNOWN_COMMAND";
    }
}

std::string_view requestName(std::uint16_t id)
{
    switch (id) {
    case ReqLayerActive: return "A661_REQ_LAYER_ACTIVE";
    case ReqLayerInactive: return "A661_REQ_LAYER_INACTIVE";
    case ReqFocusOnWidget: return "A661_REQ_FOCUS_ON_WIDGET";
    case ReqLayerVisible: return "A661_REQ_LAYER_VISIBLE";
    case ReqCursorOnWidget: return "A661_REQ_CURSOR_ON_WIDGET";
    default: return "A661_UNKNOWN_REQUEST";
    }
}

std::string_view noteName(std::uint16_t id)
{
    switch (id) {
    case NoteReinitLayerData: return "A661_NOTE_REINIT_LAYER_DATA";
    case NoteLayerIsActive: return "A661_NOTE_LAYER_IS_ACTIVE";
    case NoteLayerIsInactive: return "A661_NOTE_LAYER_IS_INACTIVE";
    case NoteCyclicActivation: return "A661_NOTE_CYCLIC_ACTIVATION";
    case NoteConnectorData: return "A661_NOTE_CONNECTOR_DATA";
    default: return "A661_UNKNOWN_NOTE";
    }
}

std::string_view errorName(std::uint16_t id)
{
    switch (id) {
    case ErrBadCommand: return "A661_ERR_BAD_COMMAND";
    case ErrCreateAborted: return "A661_ERR_CREATE_ABORTED";
    case ErrSetAborted: return "A661_ERR_SET_ABORTED";
    case ErrUaRequestAborted: return "A661_ERR_UA_REQUEST_ABORTED";
    case ErrMemoryOverload: return "A661_ERR_MEMORY_OVERLOAD";
    case ErrProcessOverload: return "A661_ERR_PROCESS_OVERLOAD";
    case ErrRenderingOverload: return "A661_ERR_RENDERING_OVERLOAD";
    case ErrExtendAborted: return "A661_ERR_EXTEND_ABORTED";
    default: return "A661_UNKNOWN_ERROR";
    }
}

// --- Cursor -----------------------------------------------------------------

void Cursor::skip(std::size_t n)
{
    if (!remaining(n)) {
        failed_ = true;
        return;
    }
    pos_ += n;
}

void Cursor::align4()
{
    skip((4 - pos_ % 4) % 4);
}

std::uint8_t Cursor::u8()
{
    if (!remaining(1)) {
        failed_ = true;
        return 0;
    }
    return data_[pos_++];
}

std::uint16_t Cursor::u16()
{
    if (!remaining(2)) {
        failed_ = true;
        return 0;
    }
    const std::uint16_t value = read16(data_.data() + pos_, endian_);
    pos_ += 2;
    return value;
}

std::uint32_t Cursor::u32()
{
    if (!remaining(4)) {
        failed_ = true;
        return 0;
    }
    const std::uint32_t value = read32(data_.data() + pos_, endian_);
    pos_ += 4;
    return value;
}

std::uint64_t Cursor::u64()
{
    const std::uint64_t high = u32();
    return high << 32U | u32();
}

float Cursor::f32()
{
    return std::bit_cast<float>(u32());
}

std::string Cursor::string(std::size_t length)
{
    if (!remaining(length)) {
        failed_ = true;
        return {};
    }
    const auto* first = reinterpret_cast<const char*>(data_.data() + pos_);
    std::size_t n = length;
    while (n > 0 && first[n - 1] == '\0') --n;
    pos_ += length;
    return std::string(first, n);
}

std::span<const std::uint8_t> Cursor::bytes(std::size_t length)
{
    if (!remaining(length)) {
        failed_ = true;
        return {};
    }
    const auto out = data_.subspan(pos_, length);
    pos_ += length;
    return out;
}

double Cursor::fr180ToDegrees(std::int32_t raw)
{
    return static_cast<double>(raw) * 180.0 / 2147483648.0;
}

std::int32_t Cursor::degreesToFr180(double degrees)
{
    const double raw = degrees * 2147483648.0 / 180.0;
    if (raw > 2147483647.0) return 2147483647;
    if (raw < -2147483648.0) return -2147483648;
    return static_cast<std::int32_t>(raw);
}

PropValue Cursor::scalar(WireType type)
{
    switch (type) {
    case WireType::Bool:
    case WireType::UChar:
        return static_cast<std::int64_t>(u8());
    case WireType::Char:
        return static_cast<std::int64_t>(static_cast<std::int8_t>(u8()));
    case WireType::Short:
        return static_cast<std::int64_t>(static_cast<std::int16_t>(u16()));
    case WireType::UShort:
        return static_cast<std::int64_t>(u16());
    case WireType::Long:
        return static_cast<std::int64_t>(static_cast<std::int32_t>(u32()));
    case WireType::ULong:
        return static_cast<std::int64_t>(u32());
    case WireType::Float:
        return static_cast<double>(f32());
    case WireType::Fr180:
        return fr180ToDegrees(static_cast<std::int32_t>(u32()));
    case WireType::Fr32768:
        return static_cast<double>(static_cast<std::int32_t>(u32())) / 32768.0;
    case WireType::Fr1:
        return static_cast<double>(static_cast<std::int32_t>(u32())) / 2147483648.0;
    case WireType::LongLong:
        return static_cast<std::int64_t>(u64());
    case WireType::Bcd: {
        // 64 bit binary coded decimal: one digit per nibble, least significant first
        const std::uint64_t raw = u64();
        double value = 0.0;
        double scale = 1.0;
        for (int shift = 0; shift < 64; shift += 4) {
            const auto digit = static_cast<unsigned>((raw >> shift) & 0x0FU);
            if (digit <= 9) value += static_cast<double>(digit) * scale;
            scale *= 10.0;
        }
        return value;
    }
    case WireType::String:
        return string(u16());
    default:
        failed_ = true;
        return std::monostate{};
    }
}

// --- MessageReader -------------------------------------------------------------

MessageReader::MessageReader(std::span<const std::uint8_t> message, Endian endian)
    : message_(message), endian_(endian)
{
}

std::size_t MessageReader::blockSize(std::span<const std::uint8_t> buffer, Endian endian, bool& malformed)
{
    malformed = false;
    if (buffer.size() < blockHeaderSize) return 0;
    if (buffer[0] != beginBlock) {
        malformed = true;
        return 0;
    }
    const std::uint32_t size = read32(buffer.data() + 4, endian);
    // the size field counts itself, the commands and the trailer
    if (size < 8 || size > 0x00FFFFFFU) {
        malformed = true;
        return 0;
    }
    const std::size_t total = blockHeaderSize + static_cast<std::size_t>(size) - 4;
    if (buffer.size() < total) return 0;
    if (buffer[total - blockTrailerSize] != endBlock) {
        malformed = true;
        return 0;
    }
    return total;
}

bool MessageReader::next(LayerBlock& block)
{
    if (offset_ >= message_.size()) return false;
    const auto rest = message_.subspan(offset_);
    bool malformed = false;
    const std::size_t total = blockSize(rest, endian_, malformed);
    if (malformed) {
        error_ = "expected A661_BEGIN_BLOCK at offset " + std::to_string(offset_);
        offset_ = message_.size();
        return false;
    }
    if (total == 0) {
        error_ = "incomplete layer block at offset " + std::to_string(offset_);
        offset_ = message_.size();
        return false;
    }
    block.layer = rest[1];
    block.context = read16(rest.data() + 2, endian_);
    block.blockSize = read32(rest.data() + 4, endian_);
    block.commands = rest.subspan(blockHeaderSize, total - blockHeaderSize - blockTrailerSize);
    offset_ += total;
    return true;
}

bool MessageReader::nextCommand(const LayerBlock& block, Cursor& cursor, CommandBlock& command, std::string& error)
{
    if (cursor.left() == 0) return false;
    command.offset = cursor.position();
    command.id = cursor.u16();
    command.size = cursor.u16();
    if (!cursor.ok()) {
        error = "truncated command header";
        return false;
    }
    if (command.size <= 4 || static_cast<std::size_t>(command.size) > cursor.left() + 4) {
        error = "wrong size " + std::to_string(command.size) + " for command " + hex(command.id) + " in layer " +
                std::to_string(block.layer);
        return false;
    }
    command.content = cursor.bytes(static_cast<std::size_t>(command.size) - 4);
    return true;
}

// --- MessageWriter -------------------------------------------------------------

void MessageWriter::beginLayerBlock(std::uint8_t layer, std::uint16_t context)
{
    u8(beginBlock);
    u8(layer);
    u16(context);
    blockSizePos_ = buffer_.size();
    u32(0);
}

void MessageWriter::beginCommand(std::uint16_t id)
{
    u16(id);
    commandStart_ = buffer_.size();
    u16(0);
    inCommand_ = true;
}

void MessageWriter::endCommand()
{
    if (!inCommand_) return;
    inCommand_ = false;
    // the content (after the size word) is padded to 32 bits
    const std::size_t content = buffer_.size() - commandStart_ - 2;
    pad((4 - content % 4) % 4);
    const auto size = static_cast<std::uint16_t>(buffer_.size() - commandStart_ + 2);
    if (endian_ == Endian::Big) {
        buffer_[commandStart_] = static_cast<std::uint8_t>(size >> 8U);
        buffer_[commandStart_ + 1] = static_cast<std::uint8_t>(size & 0xFFU);
    } else {
        buffer_[commandStart_] = static_cast<std::uint8_t>(size & 0xFFU);
        buffer_[commandStart_ + 1] = static_cast<std::uint8_t>(size >> 8U);
    }
}

void MessageWriter::endLayerBlock()
{
    u8(endBlock);
    pad(3);
    const std::uint32_t size = static_cast<std::uint32_t>(buffer_.size() - blockSizePos_);
    auto* p = buffer_.data() + blockSizePos_;
    for (int i = 0; i < 4; ++i) {
        const int shift = endian_ == Endian::Big ? 3 - i : i;
        p[i] = static_cast<std::uint8_t>((size >> (8 * shift)) & 0xFFU);
    }
}

void MessageWriter::u8(std::uint8_t v)
{
    buffer_.push_back(v);
}

void MessageWriter::u16(std::uint16_t v)
{
    if (endian_ == Endian::Big) {
        buffer_.push_back(static_cast<std::uint8_t>(v >> 8U));
        buffer_.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    } else {
        buffer_.push_back(static_cast<std::uint8_t>(v & 0xFFU));
        buffer_.push_back(static_cast<std::uint8_t>(v >> 8U));
    }
}

void MessageWriter::u32(std::uint32_t v)
{
    for (int i = 0; i < 4; ++i) {
        const int shift = endian_ == Endian::Big ? 3 - i : i;
        buffer_.push_back(static_cast<std::uint8_t>((v >> (8 * shift)) & 0xFFU));
    }
}

void MessageWriter::u64(std::uint64_t v)
{
    u32(static_cast<std::uint32_t>(v >> 32U));
    u32(static_cast<std::uint32_t>(v & 0xFFFFFFFFULL));
}

void MessageWriter::f32(float v)
{
    u32(std::bit_cast<std::uint32_t>(v));
}

void MessageWriter::pad(std::size_t n)
{
    for (std::size_t i = 0; i < n; ++i) buffer_.push_back(0);
}

void MessageWriter::bytes(std::span<const std::uint8_t> raw)
{
    buffer_.insert(buffer_.end(), raw.begin(), raw.end());
}

void MessageWriter::string(std::string_view text)
{
    u16(static_cast<std::uint16_t>(text.size() + 1));
    buffer_.insert(buffer_.end(), text.begin(), text.end());
    buffer_.push_back(0);
    pad((4 - (text.size() + 1) % 4) % 4);
}

void MessageWriter::scalar(WireType type, const PropValue& value)
{
    const auto integer = [&]() -> std::int64_t {
        if (const auto* i = int64Of(value)) return *i;
        if (const auto* b = get_if<bool>(&value)) return *b ? 1 : 0;
        if (const auto* d = get_if<double>(&value)) return static_cast<std::int64_t>(*d);
        return 0;
    };
    switch (type) {
    case WireType::Bool:
    case WireType::UChar:
        u8(static_cast<std::uint8_t>(integer()));
        break;
    case WireType::Char:
        u8(static_cast<std::uint8_t>(static_cast<std::int8_t>(integer())));
        break;
    case WireType::Short:
    case WireType::UShort:
        u16(static_cast<std::uint16_t>(integer()));
        break;
    case WireType::Long:
    case WireType::ULong:
        u32(static_cast<std::uint32_t>(integer()));
        break;
    case WireType::Float: {
        float f = 0.0F;
        if (const auto* d = get_if<double>(&value)) f = static_cast<float>(*d);
        else if (const auto* i = int64Of(value)) f = static_cast<float>(*i);
        f32(f);
        break;
    }
    case WireType::Fr180: {
        const auto* d = get_if<double>(&value);
        u32(static_cast<std::uint32_t>(Cursor::degreesToFr180(d != nullptr ? *d : 0.0)));
        break;
    }
    case WireType::Fr32768: {
        double v = 0.0;
        if (const auto* d = get_if<double>(&value)) v = *d;
        else if (const auto* i = int64Of(value)) v = static_cast<double>(*i);
        u32(static_cast<std::uint32_t>(static_cast<std::int32_t>(v * 32768.0)));
        break;
    }
    case WireType::Fr1: {
        const auto* d = get_if<double>(&value);
        u32(static_cast<std::uint32_t>(static_cast<std::int32_t>((d != nullptr ? *d : 0.0) * 2147483648.0)));
        break;
    }
    case WireType::LongLong:
        u64(static_cast<std::uint64_t>(integer()));
        break;
    case WireType::Bcd: {
        std::int64_t digits = integer();
        std::uint64_t raw = 0;
        int shift = 0;
        while (digits > 0 && shift < 60) {
            raw |= static_cast<std::uint64_t>(digits % 10) << shift;
            digits /= 10;
            shift += 4;
        }
        u64(raw);
        break;
    }
    case WireType::String:
        if (const auto* s = get_if<std::string>(&value)) string(*s);
        else string("");
        break;
    default:
        break; // arrays and buffers are written by writeStructure
    }
}

// --- parameter structures ---------------------------------------------------------------

std::size_t stringFieldSize(std::string_view text)
{
    return 2 + text.size() + 1 + (4 - (text.size() + 1) % 4) % 4;
}

std::size_t structureSize(ParamStructure structure)
{
    switch (structure) {
    case ParamStructure::Byte1: return 4;
    case ParamStructure::Byte2: return 2;
    case ParamStructure::Byte4: return 6;
    case ParamStructure::Byte8: return 10;
    default: return 0;
    }
}

namespace {

/// Returns the field `name` of an array cell, or nullptr.
const PropValue* cellField(const StructValue& cell, std::string_view name)
{
    return cell.find(name);
}

} // namespace

bool writeStructure(MessageWriter& writer, ParamStructure structure, std::span<const WireType> types,
                    std::span<const PropValue> parts)
{
    const auto scalarAt = [&](std::size_t index) -> bool {
        if (index >= parts.size() || index >= types.size()) return false;
        if (holds_alternative<std::monostate>(parts[index])) return false;
        writer.scalar(types[index], parts[index]);
        return true;
    };
    const auto intArray = [&](std::size_t index) -> const std::vector<std::int64_t>* {
        return index < parts.size() ? get_if<std::vector<std::int64_t>>(&parts[index]) : nullptr;
    };
    switch (structure) {
    case ParamStructure::Byte1:
        writer.pad(1);
        return scalarAt(0);
    case ParamStructure::Byte2:
        return scalarAt(0);
    case ParamStructure::Byte4:
        writer.pad(2);
        return scalarAt(0);
    case ParamStructure::Byte8:
        writer.pad(2);
        return scalarAt(0) && scalarAt(1);
    case ParamStructure::String: {
        const auto* s = parts.empty() ? nullptr : get_if<std::string>(&parts[0]);
        if (s == nullptr) return false;
        writer.string(*s);
        return true;
    }
    case ParamStructure::StringArray: {
        const auto* strings = parts.empty() ? nullptr : get_if<std::vector<std::string>>(&parts[0]);
        if (strings == nullptr) return false;
        writer.u16(static_cast<std::uint16_t>(strings->size()));
        for (std::size_t i = 0; i < strings->size(); ++i) {
            writer.u16(static_cast<std::uint16_t>(i));
            writer.string((*strings)[i]);
        }
        return true;
    }
    case ParamStructure::EntryArray: {
        // entries of a scroll list / combo box: {index, enable, string}
        const auto* cells = parts.empty() ? nullptr : get_if<std::vector<StructValue>>(&parts[0]);
        const auto* strings = parts.empty() ? nullptr : get_if<std::vector<std::string>>(&parts[0]);
        if (cells == nullptr && strings == nullptr) return false;
        const std::size_t count = cells != nullptr ? cells->size() : strings->size();
        writer.u16(static_cast<std::uint16_t>(count));
        for (std::size_t i = 0; i < count; ++i) {
            std::string text;
            std::int64_t enable = 1;
            if (cells != nullptr) {
                if (const PropValue* s = cellField((*cells)[i], "String")) text = toString(*s);
                if (const PropValue* e = cellField((*cells)[i], "Enable")) {
                    if (const auto* v = int64Of(*e)) enable = *v;
                }
            } else {
                text = (*strings)[i];
            }
            writer.u16(static_cast<std::uint16_t>(text.size() + 1));
            writer.u16(static_cast<std::uint16_t>(i));
            writer.u8(enable != 0 ? 1 : 0);
            writer.pad(1);
            writer.bytes({reinterpret_cast<const std::uint8_t*>(text.data()), text.size()});
            writer.pad(1 + (4 - (text.size() + 1) % 4) % 4);
        }
        return true;
    }
    case ParamStructure::EnableArray: {
        const auto* values = intArray(0);
        if (values == nullptr) return false;
        writer.u16(static_cast<std::uint16_t>(values->size()));
        for (std::size_t i = 0; i < values->size(); ++i) {
            writer.u16(static_cast<std::uint16_t>(i));
            writer.u8((*values)[i] != 0 ? 1 : 0);
            writer.pad(1);
        }
        return true;
    }
    case ParamStructure::PictureArray: {
        const auto* values = intArray(0);
        if (values == nullptr) return false;
        writer.u16(static_cast<std::uint16_t>(values->size()));
        for (std::size_t i = 0; i < values->size(); ++i) {
            writer.u16(static_cast<std::uint16_t>(i));
            writer.u16(static_cast<std::uint16_t>((*values)[i]));
        }
        return true;
    }
    case ParamStructure::ShortArray:
    case ParamStructure::LongLongArray: {
        const auto* values = intArray(0);
        if (values == nullptr) return false;
        const std::size_t perCell = structure == ParamStructure::LongLongArray ? 2 : 1;
        writer.u16(static_cast<std::uint16_t>((values->size() + perCell - 1) / perCell));
        for (std::size_t i = 0; i * perCell < values->size(); ++i) {
            writer.u16(static_cast<std::uint16_t>(i));
            if (perCell == 2) {
                writer.pad(2);
                writer.u32(static_cast<std::uint32_t>((*values)[i * 2]));
                writer.u32(static_cast<std::uint32_t>(i * 2 + 1 < values->size() ? (*values)[i * 2 + 1] : 0));
            } else {
                writer.u16(static_cast<std::uint16_t>((*values)[i]));
            }
        }
        return true;
    }
    case ParamStructure::AppData: {
        const auto* values = intArray(0);
        if (values == nullptr) return false;
        writer.u16(static_cast<std::uint16_t>(values->size()));
        for (const auto v : *values) writer.u32(static_cast<std::uint32_t>(v));
        return true;
    }
    case ParamStructure::BoundaryArray: {
        const auto* values = intArray(0);
        if (values == nullptr) return false;
        writer.u16(static_cast<std::uint16_t>(values->size() / 3));
        for (std::size_t i = 0; i + 2 < values->size(); i += 3) {
            writer.u16(static_cast<std::uint16_t>(i / 3));
            writer.pad(2);
            writer.u32(static_cast<std::uint32_t>((*values)[i]));
            writer.u32(static_cast<std::uint32_t>((*values)[i + 1]));
            writer.u32(static_cast<std::uint32_t>((*values)[i + 2]));
        }
        return true;
    }
    case ParamStructure::BufferOfParam:
    case ParamStructure::BufferOfItems: {
        const auto* raw = parts.empty() ? nullptr : get_if<std::vector<std::uint8_t>>(&parts[0]);
        if (raw == nullptr) return false;
        writer.u16(static_cast<std::uint16_t>(raw->size()));
        writer.bytes(*raw);
        writer.pad((4 - raw->size() % 4) % 4);
        return true;
    }
    case ParamStructure::None:
    case ParamStructure::Void:
        return true;
    }
    return false;
}

bool readStructure(Cursor& cursor, ParamStructure structure, std::span<const WireType> types,
                   std::vector<PropValue>& values)
{
    const auto scalarAt = [&](std::size_t index) {
        return cursor.scalar(index < types.size() ? types[index] : WireType::Long);
    };
    switch (structure) {
    case ParamStructure::Byte1:
        cursor.skip(1);
        values.push_back(scalarAt(0));
        break;
    case ParamStructure::Byte2:
        values.push_back(scalarAt(0));
        break;
    case ParamStructure::Byte4:
        cursor.skip(2);
        values.push_back(scalarAt(0));
        break;
    case ParamStructure::Byte8:
        cursor.skip(2);
        values.push_back(scalarAt(0));
        values.push_back(scalarAt(1));
        break;
    case ParamStructure::String: {
        const auto length = cursor.u16();
        std::string text = cursor.string(length);
        cursor.align4();
        values.push_back(std::move(text));
        break;
    }
    case ParamStructure::StringArray:
    case ParamStructure::EntryArray: {
        const bool entry = structure == ParamStructure::EntryArray;
        const auto count = cursor.u16();
        for (std::uint16_t i = 0; i < count && cursor.ok(); ++i) {
            std::uint16_t index = 0;
            std::uint16_t length = 0;
            if (entry) {
                length = cursor.u16();
                index = cursor.u16();
            } else {
                index = cursor.u16();
                length = cursor.u16();
            }
            std::int64_t enable = 1;
            if (entry) {
                enable = cursor.u8();
                cursor.skip(1);
            }
            std::string text = cursor.string(length);
            cursor.align4();
            StructValue cell;
            cell.fields.emplace_back("Index", PropValue(static_cast<std::int64_t>(index)));
            if (entry) cell.fields.emplace_back("Enable", PropValue(enable));
            cell.fields.emplace_back("String", PropValue(std::move(text)));
            values.push_back(std::move(cell));
        }
        break;
    }
    case ParamStructure::EnableArray:
    case ParamStructure::PictureArray:
    case ParamStructure::ShortArray: {
        const auto count = cursor.u16();
        const WireType type = structure == ParamStructure::EnableArray ? WireType::UChar : WireType::UShort;
        for (std::uint16_t i = 0; i < count && cursor.ok(); ++i) {
            const auto index = cursor.u16();
            PropValue value = cursor.scalar(type);
            if (structure == ParamStructure::EnableArray) cursor.skip(1);
            StructValue cell;
            cell.fields.emplace_back("Index", PropValue(static_cast<std::int64_t>(index)));
            cell.fields.emplace_back("Value", std::move(value));
            values.push_back(std::move(cell));
        }
        break;
    }
    case ParamStructure::LongLongArray:
    case ParamStructure::BoundaryArray: {
        const auto count = cursor.u16();
        const int fields = structure == ParamStructure::BoundaryArray ? 3 : 2;
        for (std::uint16_t i = 0; i < count && cursor.ok(); ++i) {
            const auto index = cursor.u16();
            cursor.skip(2);
            StructValue cell;
            cell.fields.emplace_back("Index", PropValue(static_cast<std::int64_t>(index)));
            for (int f = 0; f < fields; ++f) {
                cell.fields.emplace_back(std::string("Value") + std::to_string(f + 1), cursor.scalar(WireType::Long));
            }
            values.push_back(std::move(cell));
        }
        break;
    }
    case ParamStructure::AppData: {
        const auto count = cursor.u16();
        std::vector<std::int64_t> words;
        for (std::uint16_t i = 0; i < count && cursor.ok(); ++i) {
            words.push_back(static_cast<std::int64_t>(static_cast<std::int32_t>(cursor.u32())));
        }
        values.push_back(std::move(words));
        break;
    }
    case ParamStructure::BufferOfParam:
    case ParamStructure::BufferOfItems: {
        const auto size = cursor.u16();
        auto raw = cursor.bytes(size);
        std::vector<std::uint8_t> buffer(raw.begin(), raw.end());
        cursor.align4();
        values.push_back(std::move(buffer));
        break;
    }
    case ParamStructure::None:
    case ParamStructure::Void:
        break;
    }
    return cursor.ok();
}

void writeException(MessageWriter& writer, std::uint16_t errorType)
{
    writer.beginCommand(NotifyException);
    writer.u16(errorType);
    writer.pad(2);
    writer.endCommand();
}

} // namespace arinc661::proto
