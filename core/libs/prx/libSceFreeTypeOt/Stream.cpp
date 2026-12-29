#include "prx/libSceFreeTypeOt/include/Stream.hpp"
#include "prx/libSceFreeTypeOt/include/System.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

using namespace FreeType;

namespace {

constexpr int InvalidArgument = 0x06;
constexpr int OutOfMemory = 0x40;
constexpr int InvalidStreamOperation = 0x55;

constexpr std::uint8_t FrameStart = 4;
constexpr std::uint8_t FrameBytes = 24;
constexpr std::uint8_t FrameSkip = 25;
constexpr std::uint8_t FrameSigned = 1;

[[noreturn]] void Unsupported(const char* function, const char* what) {
    throw std::invalid_argument(std::string(function) + ": " + what);
}

template <class T>
T Load(const T* source, const char* function) {
    T value{};
    const int saved = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&value, source, sizeof(value));
    errno = saved;
    if (!ok) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

template <class T>
void Put(T* destination, const T& value, const char* function) {
    const int saved = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, &value, sizeof(value));
    errno = saved;
    if (!ok) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

template <class T>
T* FieldAt(GuestStreamRec* stream, std::size_t offset) {
    return reinterpret_cast<T*>(reinterpret_cast<std::byte*>(stream) + offset);
}

std::uint8_t** CursorOf(GuestStreamRec* stream) {
    return FieldAt<std::uint8_t*>(stream, offsetof(GuestStreamRec, cursor));
}

std::uint8_t** LimitOf(GuestStreamRec* stream) {
    return FieldAt<std::uint8_t*>(stream, offsetof(GuestStreamRec, limit));
}

std::uint64_t* PosOf(GuestStreamRec* stream) {
    return FieldAt<std::uint64_t>(stream, offsetof(GuestStreamRec, pos));
}

GuestStreamRec LoadStream(const GuestStreamRec* stream, const char* function) {
    if (!stream) Unsupported(function, "null stream");
    return Load(stream, function);
}

std::uintptr_t Address(const void* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

std::uint8_t* Offset(const void* pointer, std::uint64_t count) {
    return reinterpret_cast<std::uint8_t*>(Address(pointer) + count);
}

std::uint64_t BigEndian(const std::uint8_t* bytes, unsigned count) {
    std::uint64_t value = 0;
    for (unsigned index = 0; index < count; ++index) value = value << 8 | bytes[index];
    return value;
}

std::uint64_t LittleEndian(const std::uint8_t* bytes, unsigned count) {
    std::uint64_t value = 0;
    for (unsigned index = count; index > 0; --index) value = value << 8 | bytes[index - 1];
    return value;
}

std::int64_t SignExtend(std::uint64_t value, unsigned bytes) {
    const unsigned shift = 64 - bytes * 8;
    return static_cast<std::int64_t>(value << shift) >> shift;
}

void CopyFromBase(std::uint8_t* buffer, const GuestStreamRec& stream, std::uint64_t pos, std::uint64_t count, const char* function) {
    if (count == 0) return;
    if (!buffer) Unsupported(function, "null buffer");
    if (!stream.base) Unsupported(function, "null memory stream base");
    std::vector<std::uint8_t> temp(static_cast<std::size_t>(count));
    const int saved = errno;
    const bool ok = GuestCopyIn_nid_no_patch(temp.data(), Offset(stream.base, pos), temp.size()) &&
                    GuestCopyOut_nid_no_patch(buffer, temp.data(), temp.size());
    errno = saved;
    if (!ok) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

std::uint8_t* QAlloc(GuestMemoryRec* memory, std::int64_t size, int& error, const char* function) {
    error = 0;
    if (size > 0) {
        if (!memory) Unsupported(function, "null memory allocator or release");
        const GuestMemoryRec memoryRec = Load(memory, function);
        if (!memoryRec.alloc || !memoryRec.free) Unsupported(function, "null memory allocator or release");
        auto* block = static_cast<std::uint8_t*>(memoryRec.alloc(memory, size));
        if (!block) error = OutOfMemory;
        return block;
    }
    if (size < 0) error = InvalidArgument;
    return nullptr;
}

void Free(GuestMemoryRec* memory, void* block, const char* function) {
    if (!block) return;
    if (!memory) Unsupported(function, "null memory release");
    const GuestMemoryRec memoryRec = Load(memory, function);
    if (!memoryRec.free) Unsupported(function, "null memory release");
    memoryRec.free(memory, block);
}

int Seek(GuestStreamRec* stream, std::uint64_t pos, const char* function) {
    const GuestStreamRec record = LoadStream(stream, function);
    int error = 0;
    if (record.read) {
        if (record.read(stream, pos, nullptr, 0)) error = InvalidStreamOperation;
    } else if (pos > record.size) {
        error = InvalidStreamOperation;
    }
    if (!error) Put(PosOf(stream), pos, function);
    return error;
}

int ReadAt(GuestStreamRec* stream, std::uint64_t pos, std::uint8_t* buffer, std::uint64_t count, const char* function) {
    const GuestStreamRec record = LoadStream(stream, function);
    if (pos >= record.size) return InvalidStreamOperation;
    std::uint64_t readBytes;
    if (record.read) {
        readBytes = record.read(stream, pos, buffer, count);
        if (!count && readBytes && OtIsFileStream(record)) return InvalidStreamOperation;
    } else {
        readBytes = record.size - pos;
        if (readBytes > count) readBytes = count;
        CopyFromBase(buffer, record, pos, readBytes, function);
    }
    Put(PosOf(stream), pos + readBytes, function);
    return readBytes < count ? InvalidStreamOperation : 0;
}

int EnterFrame(GuestStreamRec* stream, std::uint64_t count, const char* function) {
    GuestStreamRec record = LoadStream(stream, function);
    int error = 0;
    if (record.read) {
        auto* memory = record.memory;
        if (count > record.size) return InvalidStreamOperation;
        Put(stream, record, function);
        std::uint8_t* allocated = QAlloc(memory, static_cast<std::int64_t>(count), error, function);
        Put(FieldAt<std::uint8_t*>(stream, offsetof(GuestStreamRec, base)), allocated, function);
        if (error) return error;
        std::uint64_t readBytes;
        try {
            readBytes = record.read(stream, record.pos, allocated, count);
        } catch (...) {
            Free(memory, allocated, function);
            GuestStreamRec updated = LoadStream(stream, function);
            updated.base = nullptr;
            updated.cursor = nullptr;
            updated.limit = nullptr;
            Put(stream, updated, function);
            throw;
        }
        GuestStreamRec updated = LoadStream(stream, function);
        if (readBytes < count) {
            Free(memory, allocated, function);
            updated.base = nullptr;
            updated.cursor = nullptr;
            updated.limit = nullptr;
            updated.pos += readBytes;
            Put(stream, updated, function);
            return InvalidStreamOperation;
        }
        updated.base = allocated;
        updated.cursor = allocated;
        updated.limit = Offset(allocated, count);
        updated.pos += readBytes;
        Put(stream, updated, function);
    } else {
        if (record.pos >= record.size || record.size - record.pos < count) return InvalidStreamOperation;
        if (!record.base && record.pos != 0) Unsupported(function, "null memory stream base");
        record.cursor = Offset(record.base, record.pos);
        record.limit = Offset(record.cursor, count);
        record.pos += count;
        Put(stream, record, function);
    }
    return error;
}

void ExitFrame(GuestStreamRec* stream, const char* function) {
    GuestStreamRec record = LoadStream(stream, function);
    Put(stream, record, function);
    if (record.read) {
        Free(record.memory, record.base, function);
        record.base = nullptr;
    }
    record.cursor = nullptr;
    record.limit = nullptr;
    Put(stream, record, function);
}

template <unsigned Bytes, bool Little>
std::uint64_t Get(GuestStreamRec* stream, const char* function) {
    const GuestStreamRec record = LoadStream(stream, function);
    auto* cursor = record.cursor;
    std::uint64_t value = 0;
    if (Address(cursor) + (Bytes - 1) < Address(record.limit)) {
        if (!cursor) Unsupported(function, "null frame cursor");
        std::uint8_t raw[Bytes]{};
        const int saved = errno;
        const bool ok = GuestCopyIn_nid_no_patch(raw, cursor, Bytes);
        errno = saved;
        if (!ok) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
        value = Little ? LittleEndian(raw, Bytes) : BigEndian(raw, Bytes);
        cursor += Bytes;
    }
    Put(CursorOf(stream), cursor, function);
    return value;
}

template <unsigned Bytes, bool Little>
std::uint64_t Read(GuestStreamRec* stream, int* error, const char* function) {
    const GuestStreamRec record = LoadStream(stream, function);
    if (!error) Unsupported(function, "null error");
    Put(error, 0, function);
    if (record.pos > record.size || record.size - record.pos < Bytes) {
        Put(error, InvalidStreamOperation, function);
        return 0;
    }
    std::uint8_t reads[Bytes]{};
    const std::uint8_t* bytes;
    if (record.read) {
        if (record.read(stream, record.pos, reads, Bytes) != Bytes) {
            Put(error, InvalidStreamOperation, function);
            return 0;
        }
        bytes = reads;
    } else {
        const auto* source = Offset(record.base, record.pos);
        if (source && !record.base) Unsupported(function, "null memory stream base");
        if (source) {
            const int saved = errno;
            const bool ok = GuestCopyIn_nid_no_patch(reads, source, Bytes);
            errno = saved;
            if (!ok) NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
        }
        bytes = source ? reads : nullptr;
    }
    std::uint64_t value = 0;
    if (bytes) value = Little ? LittleEndian(bytes, Bytes) : BigEndian(bytes, Bytes);
    Put(PosOf(stream), Load(PosOf(stream), function) + Bytes, function);
    return value;
}

template <class T, class CopyOut>
void Store(std::uint8_t* target, std::uint64_t value, const CopyOut& copyOut) {
    const auto stored = static_cast<T>(value);
    copyOut(target, &stored, sizeof(stored));
}

}

extern "C" {

void APS5_VABI FT_Stream_OpenMemory_nid_postfix(GuestStreamRec* stream, const std::uint8_t* base, std::uint64_t size) {
    GuestStreamRec record = LoadStream(stream, __func__);
    record.base = const_cast<std::uint8_t*>(base);
    record.size = size;
    record.pos = 0;
    record.cursor = nullptr;
    record.read = nullptr;
    record.close = nullptr;
    Put(stream, record, __func__);
}

void APS5_VABI FT_Stream_Close_nid_postfix(GuestStreamRec* stream) {
    if (!stream) return;
    const GuestStreamCloseFunc close = Load(stream, __func__).close;
    if (close) close(stream);
}

int APS5_VABI FT_Stream_Seek_nid_postfix(GuestStreamRec* stream, std::uint64_t pos) {
    return Seek(stream, pos, __func__);
}

int APS5_VABI FT_Stream_Skip_nid_postfix(GuestStreamRec* stream, std::int64_t distance) {
    if (distance < 0) return InvalidStreamOperation;
    const GuestStreamRec record = LoadStream(stream, __func__);
    return Seek(stream, record.pos + static_cast<std::uint64_t>(distance), __func__);
}

std::int64_t APS5_VABI FT_Stream_Pos_nid_postfix(GuestStreamRec* stream) {
    return static_cast<std::int64_t>(LoadStream(stream, __func__).pos);
}

int APS5_VABI FT_Stream_Read_nid_postfix(GuestStreamRec* stream, std::uint8_t* buffer, std::uint64_t count) {
    return ReadAt(stream, LoadStream(stream, __func__).pos, buffer, count, __func__);
}

int APS5_VABI FT_Stream_ReadAt_nid_postfix(GuestStreamRec* stream, std::uint64_t pos, std::uint8_t* buffer, std::uint64_t count) {
    return ReadAt(stream, pos, buffer, count, __func__);
}

std::uint64_t APS5_VABI FT_Stream_TryRead_nid_postfix(GuestStreamRec* stream, std::uint8_t* buffer, std::uint64_t count) {
    const GuestStreamRec record = LoadStream(stream, __func__);
    if (record.pos >= record.size) return 0;
    std::uint64_t readBytes;
    if (record.read) {
        readBytes = record.read(stream, record.pos, buffer, count);
    } else {
        readBytes = record.size - record.pos;
        if (readBytes > count) readBytes = count;
        CopyFromBase(buffer, record, record.pos, readBytes, __func__);
    }
    Put(PosOf(stream), Load(PosOf(stream), __func__) + readBytes, __func__);
    return readBytes;
}

int APS5_VABI FT_Stream_EnterFrame_nid_postfix(GuestStreamRec* stream, std::uint64_t count) {
    return EnterFrame(stream, count, __func__);
}

void APS5_VABI FT_Stream_ExitFrame_nid_postfix(GuestStreamRec* stream) {
    ExitFrame(stream, __func__);
}

int APS5_VABI FT_Stream_ExtractFrame_nid_postfix(GuestStreamRec* stream, std::uint64_t count, std::uint8_t** bytes) {
    if (!bytes) Unsupported(__func__, "null frame pointer");
    if (!GuestWritable_nid_no_patch(bytes, sizeof(*bytes)) || (stream && !GuestWritable_nid_no_patch(stream, sizeof(*stream)))) {
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    }
    const int error = EnterFrame(stream, count, __func__);
    if (!error) {
        Put(bytes, Load(CursorOf(stream), __func__), __func__);
        Put<std::uint8_t*>(CursorOf(stream), nullptr, __func__);
        Put<std::uint8_t*>(LimitOf(stream), nullptr, __func__);
    }
    return error;
}

void APS5_VABI FT_Stream_ReleaseFrame_nid_postfix(GuestStreamRec* stream, std::uint8_t** bytes) {
    if (!bytes) Unsupported(__func__, "null frame pointer");
    if (!GuestWritable_nid_no_patch(bytes, sizeof(*bytes))) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (stream) {
        const GuestStreamRec record = Load(stream, __func__);
        if (record.read) Free(record.memory, Load(bytes, __func__), __func__);
    }
    Put<std::uint8_t*>(bytes, nullptr, __func__);
}

std::int8_t APS5_VABI FT_Stream_GetChar_nid_postfix(GuestStreamRec* stream) {
    const GuestStreamRec record = LoadStream(stream, __func__);
    std::int8_t value = 0;
    if (Address(record.cursor) < Address(record.limit)) {
        if (!record.cursor) Unsupported(__func__, "null frame cursor");
        value = static_cast<std::int8_t>(Load(record.cursor, __func__));
        Put(CursorOf(stream), record.cursor + 1, __func__);
    }
    return value;
}

std::int16_t APS5_VABI FT_Stream_GetShort_nid_postfix(GuestStreamRec* stream) {
    return static_cast<std::int16_t>(Get<2, false>(stream, __func__));
}

std::int16_t APS5_VABI FT_Stream_GetShortLE_nid_postfix(GuestStreamRec* stream) {
    return static_cast<std::int16_t>(Get<2, true>(stream, __func__));
}

std::uint16_t APS5_VABI FT_Stream_GetUShort_nid_postfix(GuestStreamRec* stream) {
    return static_cast<std::uint16_t>(Get<2, false>(stream, __func__));
}

std::uint16_t APS5_VABI FT_Stream_GetUShortLE_nid_postfix(GuestStreamRec* stream) {
    return static_cast<std::uint16_t>(Get<2, true>(stream, __func__));
}

std::int64_t APS5_VABI FT_Stream_GetOffset_nid_postfix(GuestStreamRec* stream) {
    return SignExtend(Get<3, false>(stream, __func__), 3);
}

std::uint64_t APS5_VABI FT_Stream_GetUOffset_nid_postfix(GuestStreamRec* stream) {
    return Get<3, false>(stream, __func__);
}

std::int64_t APS5_VABI FT_Stream_GetLong_nid_postfix(GuestStreamRec* stream) {
    return SignExtend(Get<4, false>(stream, __func__), 4);
}

std::int64_t APS5_VABI FT_Stream_GetLongLE_nid_postfix(GuestStreamRec* stream) {
    return SignExtend(Get<4, true>(stream, __func__), 4);
}

std::uint64_t APS5_VABI FT_Stream_GetULong_nid_postfix(GuestStreamRec* stream) {
    return Get<4, false>(stream, __func__);
}

std::uint64_t APS5_VABI FT_Stream_GetULongLE_nid_postfix(GuestStreamRec* stream) {
    return Get<4, true>(stream, __func__);
}

std::int8_t APS5_VABI FT_Stream_ReadChar_nid_postfix(GuestStreamRec* stream, int* error) {
    if (!stream) Unsupported(__func__, "null stream");
    if (!error) Unsupported(__func__, "null error");
    Put(error, 0, __func__);
    const GuestStreamRec record = Load(stream, __func__);
    std::uint8_t value = 0;
    if (record.read) {
        if (record.read(stream, record.pos, &value, 1) != 1) {
            Put(error, InvalidStreamOperation, __func__);
            return 0;
        }
    } else {
        if (record.pos >= record.size) {
            Put(error, InvalidStreamOperation, __func__);
            return 0;
        }
        if (!record.base) Unsupported(__func__, "null memory stream base");
        value = Load(record.base + record.pos, __func__);
    }
    Put(PosOf(stream), Load(PosOf(stream), __func__) + 1, __func__);
    return static_cast<std::int8_t>(value);
}

std::int16_t APS5_VABI FT_Stream_ReadShort_nid_postfix(GuestStreamRec* stream, int* error) {
    return static_cast<std::int16_t>(Read<2, false>(stream, error, __func__));
}

std::int16_t APS5_VABI FT_Stream_ReadShortLE_nid_postfix(GuestStreamRec* stream, int* error) {
    return static_cast<std::int16_t>(Read<2, true>(stream, error, __func__));
}

std::uint16_t APS5_VABI FT_Stream_ReadUShort_nid_postfix(GuestStreamRec* stream, int* error) {
    return static_cast<std::uint16_t>(Read<2, false>(stream, error, __func__));
}

std::uint16_t APS5_VABI FT_Stream_ReadUShortLE_nid_postfix(GuestStreamRec* stream, int* error) {
    return static_cast<std::uint16_t>(Read<2, true>(stream, error, __func__));
}

std::int64_t APS5_VABI FT_Stream_ReadOffset_nid_postfix(GuestStreamRec* stream, int* error) {
    return SignExtend(Read<3, false>(stream, error, __func__), 3);
}

std::uint64_t APS5_VABI FT_Stream_ReadUOffset_nid_postfix(GuestStreamRec* stream, int* error) {
    return Read<3, false>(stream, error, __func__);
}

std::int64_t APS5_VABI FT_Stream_ReadLong_nid_postfix(GuestStreamRec* stream, int* error) {
    return SignExtend(Read<4, false>(stream, error, __func__), 4);
}

std::int64_t APS5_VABI FT_Stream_ReadLongLE_nid_postfix(GuestStreamRec* stream, int* error) {
    return SignExtend(Read<4, true>(stream, error, __func__), 4);
}

std::uint64_t APS5_VABI FT_Stream_ReadULong_nid_postfix(GuestStreamRec* stream, int* error) {
    return Read<4, false>(stream, error, __func__);
}

std::uint64_t APS5_VABI FT_Stream_ReadULongLE_nid_postfix(GuestStreamRec* stream, int* error) {
    return Read<4, true>(stream, error, __func__);
}

int APS5_VABI FT_Stream_ReadFields_nid_postfix(GuestStreamRec* stream, const GuestFrameField* fields, void* structure) {
    const char* function = __func__;
    if (!fields || !stream) return InvalidArgument;
    int error = 0;
    bool frameAccessed = false;
    const auto finish = [&] {
        if (frameAccessed) ExitFrame(stream, function);
        return error;
    };
    const auto refuse = [&](const char* what) {
        if (frameAccessed) ExitFrame(stream, function);
        Unsupported(function, what);
    };
    const auto copyIn = [&](void* destination, const void* source, std::size_t bytes) {
        if (GuestCopyIn_nid_no_patch(destination, source, bytes)) return;
        if (frameAccessed) ExitFrame(stream, function);
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    };
    const auto copyOut = [&](void* destination, const void* source, std::size_t bytes) {
        if (GuestCopyOut_nid_no_patch(destination, source, bytes)) return;
        if (frameAccessed) ExitFrame(stream, function);
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    };
    GuestStreamRec record{};
    copyIn(&record, stream, sizeof(record));
    auto* cursor = record.cursor;
    for (;; ++fields) {
        GuestFrameField field{};
        copyIn(&field, fields, sizeof(field));
        if (field.value == FrameStart) {
            error = EnterFrame(stream, field.offset, function);
            if (error) return finish();
            frameAccessed = true;
            copyIn(&record, stream, sizeof(record));
            cursor = record.cursor;
            continue;
        }
        if (field.value == FrameBytes || field.value == FrameSkip) {
            const std::uint64_t length = field.size;
            if (Address(cursor) + length > Address(record.limit)) {
                error = InvalidStreamOperation;
                return finish();
            }
            if (field.value == FrameBytes && length != 0) {
                if (!structure) refuse("null structure");
                if (!cursor) refuse("null frame cursor");
                auto* destination = static_cast<std::uint8_t*>(structure) + field.offset;
                std::array<std::uint8_t, 64> copy{};
                for (std::uint64_t done = 0; done < length;) {
                    const std::size_t chunk = std::min<std::uint64_t>(length - done, copy.size());
                    copyIn(copy.data(), Offset(cursor, done), chunk);
                    copyOut(destination + done, copy.data(), chunk);
                    done += chunk;
                }
            }
            cursor = Offset(cursor, length);
            continue;
        }
        unsigned bytes = 0;
        bool little = false;
        switch (field.value) {
        case 8: case 9: bytes = 1; break;
        case 12: case 13: bytes = 2; break;
        case 14: case 15: bytes = 2; little = true; break;
        case 16: case 17: bytes = 4; break;
        case 18: case 19: bytes = 4; little = true; break;
        case 20: case 21: bytes = 3; break;
        case 22: case 23: bytes = 3; little = true; break;
        default:
            copyOut(CursorOf(stream), &cursor, sizeof(cursor));
            return finish();
        }
        if (!cursor) refuse("null frame cursor");
        if (Address(cursor) > Address(record.limit) || bytes > Address(record.limit) - Address(cursor)) {
            refuse("numeric field exceeds frame");
        }
        std::uint8_t raw[4]{};
        copyIn(raw, cursor, bytes);
        std::uint64_t value = little ? LittleEndian(raw, bytes) : BigEndian(raw, bytes);
        cursor += bytes;
        if (field.value & FrameSigned) {
            const unsigned shift = 32 - bytes * 8;
            value = static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(static_cast<std::uint32_t>(value << shift)) >> shift));
        }
        if (!structure) refuse("null structure");
        auto* target = static_cast<std::uint8_t*>(structure) + field.offset;
        switch (field.size) {
        case 1: Store<std::uint8_t>(target, value, copyOut); break;
        case 2: Store<std::uint16_t>(target, value, copyOut); break;
        case 4: Store<std::uint32_t>(target, value, copyOut); break;
        default: Store<std::uint64_t>(target, value, copyOut); break;
        }
    }
}

void APS5_VABI FT_Stream_Free_nid_postfix(GuestStreamRec* stream, std::int32_t external) {
    if (!stream) return;
    auto* memory = Load(stream, __func__).memory;
    if (!external && (!memory || !Load(memory, __func__).free)) Unsupported(__func__, "null memory release");
    try {
        FT_Stream_Close_nid_postfix(stream);
    } catch (...) {
        if (!external) Free(memory, stream, __func__);
        throw;
    }
    if (!external) Free(memory, stream, __func__);
}

}
