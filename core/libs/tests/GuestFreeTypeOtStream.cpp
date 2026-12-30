#include "prx/libSceFreeTypeOt/include/Stream.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {

using FreeType::GuestFrameField;
using FreeType::GuestMemoryRec;
using FreeType::GuestStreamRec;

constexpr int InvalidArgument = 0x06;
constexpr int OutOfMemory = 0x40;
constexpr int InvalidStreamOperation = 0x55;
constexpr std::uint8_t FrameStart = 4;
constexpr std::uint8_t FrameBytes = 24;
constexpr std::uint8_t FrameSkip = 25;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FreeType Ot stream: %s\n", message);
    std::exit(1);
}

struct Recorder {
    GuestMemoryRec memory{};
    int allocs = 0;
    int frees = 0;
    std::int64_t lastSize = 0;
    void* lastBlock = nullptr;
    bool failAlloc = false;
};

Recorder* Owner(GuestMemoryRec* memory) {
    return static_cast<Recorder*>(memory->user);
}

void* APS5_VABI RecordAlloc(GuestMemoryRec* memory, std::int64_t size) {
    auto* recorder = Owner(memory);
    ++recorder->allocs;
    recorder->lastSize = size;
    if (recorder->failAlloc) return nullptr;
    recorder->lastBlock = std::malloc(static_cast<std::size_t>(size));
    return recorder->lastBlock;
}

void APS5_VABI RecordFree(GuestMemoryRec* memory, void* block) {
    auto* recorder = Owner(memory);
    ++recorder->frees;
    recorder->lastBlock = block;
    std::free(block);
}

void* APS5_VABI RecordRealloc(GuestMemoryRec* memory, std::int64_t, std::int64_t size, void* block) {
    auto* recorder = Owner(memory);
    recorder->lastBlock = std::realloc(block, static_cast<std::size_t>(size));
    return recorder->lastBlock;
}

struct Source {
    std::vector<std::uint8_t> data;
    bool shortReads = false;
    bool seekFails = false;
};

std::uint64_t APS5_VABI ReadCallback(GuestStreamRec* stream, std::uint64_t pos, std::uint8_t* buffer, std::uint64_t count) {
    auto* source = static_cast<Source*>(stream->descriptor);
    if (count == 0) return source->seekFails ? 1 : 0;
    if (source->shortReads) return count - 1;
    if (pos >= source->data.size()) return 0;
    const std::uint64_t available = source->data.size() - pos;
    const std::uint64_t readBytes = std::min(available, count);
    std::memcpy(buffer, source->data.data() + pos, static_cast<std::size_t>(readBytes));
    return readBytes;
}

struct MemoryFixture {
    std::vector<std::uint8_t> data;
    GuestStreamRec stream{};

    explicit MemoryFixture(std::vector<std::uint8_t> bytes) : data(std::move(bytes)) {
        std::memset(&stream, 0, sizeof(stream));
        FT_Stream_OpenMemory_nid_postfix(&stream, data.data(), data.size());
    }
};

struct CallbackFixture {
    Source source;
    Recorder recorder;
    GuestStreamRec stream{};

    explicit CallbackFixture(std::vector<std::uint8_t> bytes) {
        source.data = std::move(bytes);
        recorder.memory = {&recorder, RecordAlloc, RecordFree, RecordRealloc};
        std::memset(&stream, 0, sizeof(stream));
        stream.size = source.data.size();
        stream.descriptor = &source;
        stream.read = ReadCallback;
        stream.memory = &recorder.memory;
    }
};

template <class ReadFn>
void ExpectRead(GuestStreamRec* stream, std::uint64_t start, ReadFn read, std::int64_t expected, std::uint64_t width, const char* message) {
    Require(FT_Stream_Seek_nid_postfix(stream, start) == 0, message);
    int error = -1;
    const auto value = static_cast<std::int64_t>(read(stream, &error));
    Require(error == 0 && value == expected && FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(start + width), message);
}

template <class ReadFn>
void ExpectReadFailure(GuestStreamRec* stream, std::uint64_t start, ReadFn read, const char* message) {
    Require(FT_Stream_Seek_nid_postfix(stream, start) == 0, message);
    int error = -1;
    const auto value = static_cast<std::int64_t>(read(stream, &error));
    Require(error == InvalidStreamOperation && value == 0 && FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(start), message);
}

template <class GetFn>
void ExpectGet(GuestStreamRec* stream, std::uint64_t start, std::uint64_t count, GetFn get, std::int64_t expected, std::uint64_t width, const char* message) {
    Require(FT_Stream_Seek_nid_postfix(stream, start) == 0, message);
    Require(FT_Stream_EnterFrame_nid_postfix(stream, count) == 0, message);
    std::uint8_t* const before = stream->cursor;
    const auto value = static_cast<std::int64_t>(get(stream));
    Require(value == expected && stream->cursor == before + width, message);
    FT_Stream_ExitFrame_nid_postfix(stream);
}

template <class GetFn>
void ExpectGetPastLimit(GuestStreamRec* stream, std::uint64_t start, std::uint64_t count, GetFn get, const char* message) {
    Require(FT_Stream_Seek_nid_postfix(stream, start) == 0, message);
    Require(FT_Stream_EnterFrame_nid_postfix(stream, count) == 0, message);
    std::uint8_t* const before = stream->cursor;
    const auto value = static_cast<std::int64_t>(get(stream));
    Require(value == 0 && stream->cursor == before, message);
    FT_Stream_ExitFrame_nid_postfix(stream);
}

template <class ReadFn>
void CheckReadBoth(const std::vector<std::uint8_t>& data, std::uint64_t start, ReadFn read, std::int64_t expected, std::uint64_t width, const char* message) {
    MemoryFixture memory(data);
    ExpectRead(&memory.stream, start, read, expected, width, message);
    CallbackFixture callback(data);
    ExpectRead(&callback.stream, start, read, expected, width, message);
}

template <class ReadFn>
void CheckReadFailureBoth(const std::vector<std::uint8_t>& data, std::uint64_t start, ReadFn read, const char* message) {
    MemoryFixture memory(data);
    ExpectReadFailure(&memory.stream, start, read, message);
    CallbackFixture callback(data);
    ExpectReadFailure(&callback.stream, start, read, message);
}

template <class ReadFn>
void CheckShortReadBoth(const std::vector<std::uint8_t>& data, ReadFn read, const char* message) {
    CallbackFixture callback(data);
    callback.source.shortReads = true;
    ExpectReadFailure(&callback.stream, 0, read, message);
}

template <class GetFn>
void CheckGetBoth(const std::vector<std::uint8_t>& data, std::uint64_t start, GetFn get, std::int64_t expected, std::uint64_t width, const char* message) {
    MemoryFixture memory(data);
    ExpectGet(&memory.stream, start, width, get, expected, width, message);
    CallbackFixture callback(data);
    ExpectGet(&callback.stream, start, width, get, expected, width, message);
}

template <class GetFn>
void CheckGetPastLimitBoth(const std::vector<std::uint8_t>& data, GetFn get, std::uint64_t width, const char* message) {
    const std::uint64_t count = width - 1;
    MemoryFixture memory(data);
    ExpectGetPastLimit(&memory.stream, 0, count, get, message);
    CallbackFixture callback(data);
    ExpectGetPastLimit(&callback.stream, 0, count, get, message);
}

void ReadCharTests() {
    const std::vector<std::uint8_t> data = {0x7F, 0x80, 0xFF, 0x00, 0x01};

    {
        MemoryFixture fixture(data);
        auto* stream = &fixture.stream;
        Require(stream->base == fixture.data.data() && stream->size == fixture.data.size() && stream->pos == 0 && stream->cursor == nullptr &&
                    stream->limit == nullptr && stream->read == nullptr && stream->close == nullptr,
                "a memory stream is opened with no callback");
        int error = -1;
        Require(FT_Stream_ReadChar_nid_postfix(stream, &error) == 0x7F && error == 0 && FT_Stream_Pos_nid_postfix(stream) == 1,
                "ReadChar reads a positive signed byte");
        error = -1;
        Require(FT_Stream_ReadChar_nid_postfix(stream, &error) == -128 && error == 0 && FT_Stream_Pos_nid_postfix(stream) == 2,
                "ReadChar reads the most negative signed byte");
        error = -1;
        Require(FT_Stream_ReadChar_nid_postfix(stream, &error) == -1 && error == 0 && FT_Stream_Pos_nid_postfix(stream) == 3,
                "ReadChar reads a negative signed byte");
        Require(FT_Stream_Seek_nid_postfix(stream, data.size()) == 0, "a memory stream seeks to the end");
        error = -1;
        Require(FT_Stream_ReadChar_nid_postfix(stream, &error) == 0 && error == InvalidStreamOperation &&
                    FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(data.size()),
                "ReadChar at the memory end fails without advancing");
    }

    {
        CallbackFixture fixture(data);
        auto* stream = &fixture.stream;
        Require(stream->read != nullptr && stream->size == data.size() && stream->pos == 0, "a callback stream has a read callback");
        int error = -1;
        Require(FT_Stream_ReadChar_nid_postfix(stream, &error) == 0x7F && error == 0 && FT_Stream_Pos_nid_postfix(stream) == 1,
                "ReadChar reads a positive signed byte from a callback");
        error = -1;
        Require(FT_Stream_ReadChar_nid_postfix(stream, &error) == -128 && error == 0 && FT_Stream_Pos_nid_postfix(stream) == 2,
                "ReadChar reads the most negative signed byte from a callback");
        error = -1;
        Require(FT_Stream_ReadChar_nid_postfix(stream, &error) == -1 && error == 0 && FT_Stream_Pos_nid_postfix(stream) == 3,
                "ReadChar reads a negative signed byte from a callback");

        fixture.source.shortReads = true;
        Require(FT_Stream_Seek_nid_postfix(stream, 0) == 0, "a short callback stream rewinds");
        error = -1;
        Require(FT_Stream_ReadChar_nid_postfix(stream, &error) == 0 && error == InvalidStreamOperation && FT_Stream_Pos_nid_postfix(stream) == 0,
                "ReadChar fails on a short callback read without advancing");

        fixture.source.shortReads = false;
        Require(FT_Stream_Seek_nid_postfix(stream, data.size()) == 0, "a callback stream seeks to the end");
        error = -1;
        Require(FT_Stream_ReadChar_nid_postfix(stream, &error) == 0 && error == InvalidStreamOperation &&
                    FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(data.size()),
                "ReadChar at the callback end fails without advancing");
    }
}

void ReadShortTests() {
    const std::vector<std::uint8_t> data = {0x80, 0x01, 0x01, 0x80, 0x7F, 0xFF, 0xFF, 0x7F};
    CheckReadBoth(data, 0, FT_Stream_ReadShort_nid_postfix, -32767, 2, "ReadShort decodes a negative big-endian value");
    CheckReadBoth(data, 0, FT_Stream_ReadUShort_nid_postfix, 32769, 2, "ReadUShort decodes an unsigned high-bit big-endian value");
    CheckReadBoth(data, 2, FT_Stream_ReadShortLE_nid_postfix, -32767, 2, "ReadShortLE decodes a negative little-endian value");
    CheckReadBoth(data, 2, FT_Stream_ReadUShortLE_nid_postfix, 32769, 2, "ReadUShortLE decodes an unsigned high-bit little-endian value");
    CheckReadBoth(data, 4, FT_Stream_ReadShort_nid_postfix, 32767, 2, "ReadShort decodes a positive big-endian value");
    CheckReadBoth(data, 6, FT_Stream_ReadShortLE_nid_postfix, 32767, 2, "ReadShortLE decodes a positive little-endian value");
    CheckReadFailureBoth(data, data.size() - 1, FT_Stream_ReadShort_nid_postfix, "ReadShort fails on a one-byte tail");
    CheckReadFailureBoth(data, data.size() - 1, FT_Stream_ReadUShort_nid_postfix, "ReadUShort fails on a one-byte tail");
    CheckReadFailureBoth(data, data.size() - 1, FT_Stream_ReadShortLE_nid_postfix, "ReadShortLE fails on a one-byte tail");
    CheckReadFailureBoth(data, data.size() - 1, FT_Stream_ReadUShortLE_nid_postfix, "ReadUShortLE fails on a one-byte tail");
    CheckReadFailureBoth(data, data.size(), FT_Stream_ReadShort_nid_postfix, "ReadShort fails at the end");
    CheckShortReadBoth(data, FT_Stream_ReadShort_nid_postfix, "ReadShort fails on a short callback read");
    CheckShortReadBoth(data, FT_Stream_ReadUShort_nid_postfix, "ReadUShort fails on a short callback read");
    CheckShortReadBoth(data, FT_Stream_ReadShortLE_nid_postfix, "ReadShortLE fails on a short callback read");
    CheckShortReadBoth(data, FT_Stream_ReadUShortLE_nid_postfix, "ReadUShortLE fails on a short callback read");
}

void ReadOffsetTests() {
    const std::vector<std::uint8_t> data = {0x80, 0x00, 0x01, 0x00, 0x00, 0x02, 0xFF, 0xFF, 0xFF, 0x7F, 0xFF, 0xFF};
    CheckReadBoth(data, 0, FT_Stream_ReadOffset_nid_postfix, -8388607, 3, "ReadOffset decodes a negative three-byte value");
    CheckReadBoth(data, 0, FT_Stream_ReadUOffset_nid_postfix, 8388609, 3, "ReadUOffset decodes an unsigned high-bit three-byte value");
    CheckReadBoth(data, 3, FT_Stream_ReadOffset_nid_postfix, 2, 3, "ReadOffset decodes a positive three-byte value");
    CheckReadBoth(data, 3, FT_Stream_ReadUOffset_nid_postfix, 2, 3, "ReadUOffset decodes a small three-byte value");
    CheckReadBoth(data, 6, FT_Stream_ReadOffset_nid_postfix, -1, 3, "ReadOffset sign-extends all ones");
    CheckReadBoth(data, 6, FT_Stream_ReadUOffset_nid_postfix, 16777215, 3, "ReadUOffset keeps all ones unsigned");
    CheckReadBoth(data, 9, FT_Stream_ReadOffset_nid_postfix, 8388607, 3, "ReadOffset decodes the largest positive three-byte value");
    CheckReadBoth(data, 9, FT_Stream_ReadUOffset_nid_postfix, 8388607, 3, "ReadUOffset decodes the largest three-byte value");
    CheckReadFailureBoth(data, data.size() - 2, FT_Stream_ReadOffset_nid_postfix, "ReadOffset fails on a two-byte tail");
    CheckReadFailureBoth(data, data.size() - 2, FT_Stream_ReadUOffset_nid_postfix, "ReadUOffset fails on a two-byte tail");
    CheckReadFailureBoth(data, data.size() - 1, FT_Stream_ReadOffset_nid_postfix, "ReadOffset fails on a one-byte tail");
    CheckReadFailureBoth(data, data.size(), FT_Stream_ReadUOffset_nid_postfix, "ReadUOffset fails at the end");
    CheckShortReadBoth(data, FT_Stream_ReadOffset_nid_postfix, "ReadOffset fails on a short callback read");
    CheckShortReadBoth(data, FT_Stream_ReadUOffset_nid_postfix, "ReadUOffset fails on a short callback read");
}

void ReadLongTests() {
    const std::vector<std::uint8_t> data = {0x80, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x80, 0x7F, 0xFF,
                                            0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF};
    CheckReadBoth(data, 0, FT_Stream_ReadLong_nid_postfix, -2147483647, 4, "ReadLong decodes a negative big-endian value");
    CheckReadBoth(data, 0, FT_Stream_ReadULong_nid_postfix, 2147483649, 4, "ReadULong decodes an unsigned high-bit big-endian value");
    CheckReadBoth(data, 4, FT_Stream_ReadLongLE_nid_postfix, -2147483647, 4, "ReadLongLE decodes a negative little-endian value");
    CheckReadBoth(data, 4, FT_Stream_ReadULongLE_nid_postfix, 2147483649, 4, "ReadULongLE decodes an unsigned high-bit little-endian value");
    CheckReadBoth(data, 8, FT_Stream_ReadLong_nid_postfix, 2147483647, 4, "ReadLong decodes a positive big-endian value");
    CheckReadBoth(data, 12, FT_Stream_ReadLongLE_nid_postfix, 2147483647, 4, "ReadLongLE decodes a positive little-endian value");
    CheckReadBoth(data, 16, FT_Stream_ReadLong_nid_postfix, -1, 4, "ReadLong sign-extends all ones");
    CheckReadBoth(data, 16, FT_Stream_ReadLongLE_nid_postfix, -1, 4, "ReadLongLE sign-extends all ones");
    CheckReadBoth(data, 16, FT_Stream_ReadULong_nid_postfix, 4294967295, 4, "ReadULong keeps all ones unsigned");
    CheckReadBoth(data, 16, FT_Stream_ReadULongLE_nid_postfix, 4294967295, 4, "ReadULongLE keeps all ones unsigned");
    CheckReadFailureBoth(data, data.size() - 3, FT_Stream_ReadLong_nid_postfix, "ReadLong fails on a three-byte tail");
    CheckReadFailureBoth(data, data.size() - 1, FT_Stream_ReadLongLE_nid_postfix, "ReadLongLE fails on a one-byte tail");
    CheckReadFailureBoth(data, data.size(), FT_Stream_ReadULong_nid_postfix, "ReadULong fails at the end");
    CheckShortReadBoth(data, FT_Stream_ReadLong_nid_postfix, "ReadLong fails on a short callback read");
    CheckShortReadBoth(data, FT_Stream_ReadLongLE_nid_postfix, "ReadLongLE fails on a short callback read");
    CheckShortReadBoth(data, FT_Stream_ReadULong_nid_postfix, "ReadULong fails on a short callback read");
    CheckShortReadBoth(data, FT_Stream_ReadULongLE_nid_postfix, "ReadULongLE fails on a short callback read");
}

void SkipTests() {
    const std::vector<std::uint8_t> data = {0x10, 0x20, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80, 0x90, 0xA0};

    {
        MemoryFixture fixture(data);
        auto* stream = &fixture.stream;
        Require(FT_Stream_Skip_nid_postfix(stream, 4) == 0 && FT_Stream_Pos_nid_postfix(stream) == 4, "Skip moves a memory stream forward");
        Require(FT_Stream_Skip_nid_postfix(stream, 6) == 0 && FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(data.size()),
                "Skip reaches the exact memory end");
        Require(FT_Stream_Skip_nid_postfix(stream, 1) == InvalidStreamOperation && FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(data.size()),
                "Skip past the memory end fails without advancing");
        Require(FT_Stream_Seek_nid_postfix(stream, 3) == 0, "a memory stream rewinds");
        Require(FT_Stream_Skip_nid_postfix(stream, -1) == InvalidStreamOperation && FT_Stream_Pos_nid_postfix(stream) == 3,
                "Skip rejects a negative distance without advancing");
    }

    {
        CallbackFixture fixture(data);
        auto* stream = &fixture.stream;
        Require(FT_Stream_Skip_nid_postfix(stream, 4) == 0 && FT_Stream_Pos_nid_postfix(stream) == 4, "Skip moves a callback stream forward");
        Require(FT_Stream_Skip_nid_postfix(stream, 6) == 0 && FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(data.size()),
                "Skip reaches the exact callback end");
        Require(FT_Stream_Skip_nid_postfix(stream, -1) == InvalidStreamOperation && FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(data.size()),
                "Skip rejects a negative callback distance without advancing");

        fixture.source.seekFails = true;
        Require(FT_Stream_Skip_nid_postfix(stream, 1) == InvalidStreamOperation && FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(data.size()),
                "Skip fails when the callback rejects the seek without advancing");
    }
}

void FrameTests() {
    const std::vector<std::uint8_t> data = {0xFE, 0x80, 0x01, 0x01, 0x80, 0x80, 0x00, 0x01, 0xFF, 0xFF,
                                            0xFF, 0x80, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00, 0x80, 0xFF,
                                            0xFF, 0xFF, 0xFF};

    CheckGetBoth(data, 0, FT_Stream_GetChar_nid_postfix, -2, 1, "GetChar reads a signed byte inside a frame");
    CheckGetBoth(data, 1, FT_Stream_GetShort_nid_postfix, -32767, 2, "GetShort reads a negative big-endian value inside a frame");
    CheckGetBoth(data, 1, FT_Stream_GetUShort_nid_postfix, 32769, 2, "GetUShort reads an unsigned high-bit value inside a frame");
    CheckGetBoth(data, 3, FT_Stream_GetShortLE_nid_postfix, -32767, 2, "GetShortLE reads a negative little-endian value inside a frame");
    CheckGetBoth(data, 3, FT_Stream_GetUShortLE_nid_postfix, 32769, 2, "GetUShortLE reads an unsigned high-bit value inside a frame");
    CheckGetBoth(data, 5, FT_Stream_GetOffset_nid_postfix, -8388607, 3, "GetOffset reads a negative three-byte value inside a frame");
    CheckGetBoth(data, 5, FT_Stream_GetUOffset_nid_postfix, 8388609, 3, "GetUOffset reads an unsigned high-bit value inside a frame");
    CheckGetBoth(data, 8, FT_Stream_GetOffset_nid_postfix, -1, 3, "GetOffset sign-extends all ones inside a frame");
    CheckGetBoth(data, 8, FT_Stream_GetUOffset_nid_postfix, 16777215, 3, "GetUOffset keeps all ones unsigned inside a frame");
    CheckGetBoth(data, 11, FT_Stream_GetLong_nid_postfix, -2147483647, 4, "GetLong reads a negative big-endian value inside a frame");
    CheckGetBoth(data, 11, FT_Stream_GetULong_nid_postfix, 2147483649, 4, "GetULong reads an unsigned high-bit value inside a frame");
    CheckGetBoth(data, 15, FT_Stream_GetLongLE_nid_postfix, -2147483647, 4, "GetLongLE reads a negative little-endian value inside a frame");
    CheckGetBoth(data, 15, FT_Stream_GetULongLE_nid_postfix, 2147483649, 4, "GetULongLE reads an unsigned high-bit value inside a frame");
    CheckGetBoth(data, 19, FT_Stream_GetLong_nid_postfix, -1, 4, "GetLong sign-extends all ones inside a frame");
    CheckGetBoth(data, 19, FT_Stream_GetLongLE_nid_postfix, -1, 4, "GetLongLE sign-extends all ones inside a frame");
    CheckGetBoth(data, 19, FT_Stream_GetULong_nid_postfix, 4294967295, 4, "GetULong keeps all ones unsigned inside a frame");
    CheckGetBoth(data, 19, FT_Stream_GetULongLE_nid_postfix, 4294967295, 4, "GetULongLE keeps all ones unsigned inside a frame");

    CheckGetPastLimitBoth(data, FT_Stream_GetChar_nid_postfix, 1, "GetChar past the frame limit returns zero without advancing");
    CheckGetPastLimitBoth(data, FT_Stream_GetShort_nid_postfix, 2, "GetShort past the frame limit returns zero without advancing");
    CheckGetPastLimitBoth(data, FT_Stream_GetShortLE_nid_postfix, 2, "GetShortLE past the frame limit returns zero without advancing");
    CheckGetPastLimitBoth(data, FT_Stream_GetUShort_nid_postfix, 2, "GetUShort past the frame limit returns zero without advancing");
    CheckGetPastLimitBoth(data, FT_Stream_GetUShortLE_nid_postfix, 2, "GetUShortLE past the frame limit returns zero without advancing");
    CheckGetPastLimitBoth(data, FT_Stream_GetOffset_nid_postfix, 3, "GetOffset past the frame limit returns zero without advancing");
    CheckGetPastLimitBoth(data, FT_Stream_GetUOffset_nid_postfix, 3, "GetUOffset past the frame limit returns zero without advancing");
    CheckGetPastLimitBoth(data, FT_Stream_GetLong_nid_postfix, 4, "GetLong past the frame limit returns zero without advancing");
    CheckGetPastLimitBoth(data, FT_Stream_GetLongLE_nid_postfix, 4, "GetLongLE past the frame limit returns zero without advancing");
    CheckGetPastLimitBoth(data, FT_Stream_GetULong_nid_postfix, 4, "GetULong past the frame limit returns zero without advancing");
    CheckGetPastLimitBoth(data, FT_Stream_GetULongLE_nid_postfix, 4, "GetULongLE past the frame limit returns zero without advancing");

    {
        MemoryFixture fixture(data);
        auto* stream = &fixture.stream;
        Require(FT_Stream_Seek_nid_postfix(stream, data.size()) == 0, "a memory stream seeks to the end for a frame");
        Require(FT_Stream_EnterFrame_nid_postfix(stream, 1) == InvalidStreamOperation && stream->cursor == nullptr && stream->limit == nullptr &&
                    FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(data.size()),
                "a frame at the memory end fails without changing the frame or position");
        Require(FT_Stream_Seek_nid_postfix(stream, data.size() - 2) == 0, "a memory stream seeks into the tail");
        Require(FT_Stream_EnterFrame_nid_postfix(stream, 4) == InvalidStreamOperation && stream->cursor == nullptr && stream->limit == nullptr &&
                    FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(data.size() - 2),
                "a frame longer than the memory tail fails without changing the frame or position");
        Require(FT_Stream_Seek_nid_postfix(stream, 0) == 0, "a memory stream rewinds for a frame");
        Require(FT_Stream_EnterFrame_nid_postfix(stream, 4) == 0, "a memory frame is entered");
        Require(stream->base == fixture.data.data() && stream->cursor == fixture.data.data() && stream->limit == fixture.data.data() + 4 &&
                    FT_Stream_Pos_nid_postfix(stream) == 4,
                "a memory frame points into the base and advances the position");
        Require(FT_Stream_GetChar_nid_postfix(stream) == -2 && stream->cursor == fixture.data.data() + 1, "a memory frame advances its cursor");
        Require(FT_Stream_GetLong_nid_postfix(stream) == 0 && stream->cursor == fixture.data.data() + 1,
                "a memory frame read past the limit leaves the cursor unchanged");
        FT_Stream_ExitFrame_nid_postfix(stream);
        Require(stream->cursor == nullptr && stream->limit == nullptr && stream->base == fixture.data.data(),
                "exiting a memory frame clears the cursor and limit but keeps the base");
    }

    {
        CallbackFixture fixture(data);
        auto* stream = &fixture.stream;
        Require(FT_Stream_EnterFrame_nid_postfix(stream, data.size() + 1) == InvalidStreamOperation && fixture.recorder.allocs == 0 &&
                    fixture.recorder.frees == 0 && stream->base == nullptr && stream->cursor == nullptr && stream->limit == nullptr &&
                    FT_Stream_Pos_nid_postfix(stream) == 0,
                "a callback frame longer than the stream fails without allocating");

        Require(FT_Stream_Seek_nid_postfix(stream, data.size() - 2) == 0, "a callback stream seeks into the tail");
        Require(FT_Stream_EnterFrame_nid_postfix(stream, 4) == InvalidStreamOperation && fixture.recorder.allocs == 1 &&
                    fixture.recorder.frees == 1 && stream->base == nullptr && stream->cursor == nullptr && stream->limit == nullptr &&
                    FT_Stream_Pos_nid_postfix(stream) == static_cast<std::int64_t>(data.size()),
                "a callback frame over the tail frees the frame and clears the cursor and limit");

        fixture.source.shortReads = true;
        Require(FT_Stream_Seek_nid_postfix(stream, 0) == 0, "a short callback stream rewinds for a frame");
        Require(FT_Stream_EnterFrame_nid_postfix(stream, 4) == InvalidStreamOperation && fixture.recorder.allocs == 2 &&
                    fixture.recorder.frees == 2 && stream->base == nullptr && stream->cursor == nullptr && stream->limit == nullptr &&
                    FT_Stream_Pos_nid_postfix(stream) == 3,
                "a short callback frame frees the frame and clears the cursor and limit");
        fixture.source.shortReads = false;

        Require(FT_Stream_Seek_nid_postfix(stream, 0) == 0, "a callback stream rewinds for a frame");
        Require(FT_Stream_EnterFrame_nid_postfix(stream, 4) == 0 && fixture.recorder.allocs == 3 && fixture.recorder.frees == 2 &&
                    stream->base != nullptr && stream->cursor == stream->base && stream->limit == stream->base + 4 &&
                    FT_Stream_Pos_nid_postfix(stream) == 4,
                "a callback frame allocates a block and advances the position");
        Require(FT_Stream_GetChar_nid_postfix(stream) == -2 && stream->cursor == stream->base + 1, "a callback frame advances its cursor");
        Require(FT_Stream_GetLong_nid_postfix(stream) == 0 && stream->cursor == stream->base + 1,
                "a callback frame read past the limit leaves the cursor unchanged");
        FT_Stream_ExitFrame_nid_postfix(stream);
        Require(fixture.recorder.allocs == 3 && fixture.recorder.frees == 3 && stream->base == nullptr && stream->cursor == nullptr &&
                    stream->limit == nullptr,
                "exiting a callback frame frees the block and clears the cursor and limit");
    }
}

template <class Fn>
bool ThrowsInvalidArgument(Fn&& fn) {
    try {
        fn();
        return false;
    } catch (const std::invalid_argument&) {
        return true;
    }
}

void ReadFieldsTests() {
    struct ParsedRecord {
        std::uint8_t u8;
        std::int16_t s8To16;
        std::uint16_t u16Be;
        std::int32_t s16BeTo32;
        std::uint16_t u16Le;
        std::int64_t s16LeTo64;
        std::uint32_t u24Be;
        std::int32_t s24Be;
        std::uint32_t u24Le;
        std::int64_t s24LeTo64;
        std::uint32_t u32Be;
        std::int32_t s32Be;
        std::uint64_t u32LeTo64;
        std::int64_t s32LeTo64;
        std::array<std::uint8_t, 70> bytes;
        std::uint8_t zeroBytesSentinel;
    };

    std::vector<std::uint8_t> data = {
        0x5A,
        0xFE,
        0x80,
        0x80, 0x01,
        0x80, 0x01,
        0x02, 0x80,
        0x01, 0x80,
        0x80, 0x00, 0x01,
        0xFF, 0xFF, 0xFE,
        0x01, 0x00, 0x80,
        0xFE, 0xFF, 0xFF,
        0x80, 0x00, 0x00, 0x03,
        0xFF, 0xFF, 0xFF, 0xFD,
        0x03, 0x00, 0x00, 0x80,
        0xFD, 0xFF, 0xFF, 0xFF,
        0xAA, 0xBB, 0xCC,
    };
    std::array<std::uint8_t, 70> expectedBytes{};
    for (std::size_t index = 0; index < expectedBytes.size(); ++index) {
        expectedBytes[index] = static_cast<std::uint8_t>(0x10 + index);
        data.push_back(expectedBytes[index]);
    }

    constexpr std::uint16_t frameBytesCount = 111;
    const GuestFrameField fullFields[] = {
        {FrameStart, 0, frameBytesCount},
        {8, 1, static_cast<std::uint16_t>(offsetof(ParsedRecord, u8))},
        {9, 2, static_cast<std::uint16_t>(offsetof(ParsedRecord, s8To16))},
        {12, 2, static_cast<std::uint16_t>(offsetof(ParsedRecord, u16Be))},
        {13, 4, static_cast<std::uint16_t>(offsetof(ParsedRecord, s16BeTo32))},
        {14, 2, static_cast<std::uint16_t>(offsetof(ParsedRecord, u16Le))},
        {15, 8, static_cast<std::uint16_t>(offsetof(ParsedRecord, s16LeTo64))},
        {20, 4, static_cast<std::uint16_t>(offsetof(ParsedRecord, u24Be))},
        {21, 4, static_cast<std::uint16_t>(offsetof(ParsedRecord, s24Be))},
        {22, 4, static_cast<std::uint16_t>(offsetof(ParsedRecord, u24Le))},
        {23, 8, static_cast<std::uint16_t>(offsetof(ParsedRecord, s24LeTo64))},
        {16, 4, static_cast<std::uint16_t>(offsetof(ParsedRecord, u32Be))},
        {17, 4, static_cast<std::uint16_t>(offsetof(ParsedRecord, s32Be))},
        {18, 8, static_cast<std::uint16_t>(offsetof(ParsedRecord, u32LeTo64))},
        {19, 8, static_cast<std::uint16_t>(offsetof(ParsedRecord, s32LeTo64))},
        {FrameSkip, 3, 0},
        {FrameBytes, 70, static_cast<std::uint16_t>(offsetof(ParsedRecord, bytes))},
        {FrameBytes, 0, static_cast<std::uint16_t>(offsetof(ParsedRecord, zeroBytesSentinel))},
        {0, 0, 0},
    };

    const auto checkParsed = [&](const ParsedRecord& parsed) {
        Require(parsed.u8 == 0xFE, "ReadFields decodes unsigned 8-bit field");
        Require(parsed.s8To16 == -128, "ReadFields sign-extends signed 8-bit field into 16-bit target");
        Require(parsed.u16Be == 0x8001, "ReadFields decodes unsigned big-endian 16-bit field");
        Require(parsed.s16BeTo32 == -32767, "ReadFields sign-extends big-endian 16-bit field into 32-bit target");
        Require(parsed.u16Le == 0x8002, "ReadFields decodes unsigned little-endian 16-bit field");
        Require(parsed.s16LeTo64 == -32767, "ReadFields sign-extends little-endian 16-bit field into 64-bit target");
        Require(parsed.u24Be == 0x800001u, "ReadFields decodes unsigned big-endian 24-bit field");
        Require(parsed.s24Be == -2, "ReadFields sign-extends big-endian 24-bit field");
        Require(parsed.u24Le == 0x800001u, "ReadFields decodes unsigned little-endian 24-bit field");
        Require(parsed.s24LeTo64 == -2, "ReadFields sign-extends little-endian 24-bit field into 64-bit target");
        Require(parsed.u32Be == 0x80000003u, "ReadFields decodes unsigned big-endian 32-bit field");
        Require(parsed.s32Be == -3, "ReadFields sign-extends big-endian 32-bit field");
        Require(parsed.u32LeTo64 == 0x80000003ull, "ReadFields decodes unsigned little-endian 32-bit field into 64-bit target");
        Require(parsed.s32LeTo64 == -3, "ReadFields sign-extends little-endian 32-bit field into 64-bit target");
        Require(parsed.bytes == expectedBytes, "ReadFields copies byte arrays across multiple 64-byte chunks");
        Require(parsed.zeroBytesSentinel == 0x55, "ReadFields leaves zero-length byte targets untouched");
    };

    {
        MemoryFixture memory(data);
        Require(FT_Stream_Seek_nid_postfix(&memory.stream, 1) == 0, "seek memory stream before ReadFields");
        ParsedRecord parsed{};
        parsed.zeroBytesSentinel = 0x55;
        Require(FT_Stream_ReadFields_nid_postfix(&memory.stream, fullFields, &parsed) == 0, "ReadFields parses a framed memory stream");
        Require(FT_Stream_Pos_nid_postfix(&memory.stream) == static_cast<std::int64_t>(data.size()),
                "ReadFields advances memory stream position by the frame size");
        Require(memory.stream.cursor == nullptr && memory.stream.limit == nullptr && memory.stream.base == memory.data.data(),
                "ReadFields exits its memory frame on completion");
        checkParsed(parsed);

        Require(FT_Stream_ReadFields_nid_postfix(nullptr, fullFields, &parsed) == InvalidArgument, "ReadFields rejects null stream");
        Require(FT_Stream_ReadFields_nid_postfix(&memory.stream, nullptr, &parsed) == InvalidArgument, "ReadFields rejects null fields");
        Require(FT_Stream_ReadFields_nid_postfix(nullptr, nullptr, nullptr) == InvalidArgument, "ReadFields rejects null stream and fields");
    }

    {
        CallbackFixture callback(data);
        Require(FT_Stream_Seek_nid_postfix(&callback.stream, 1) == 0, "seek callback stream before ReadFields");
        ParsedRecord parsed{};
        parsed.zeroBytesSentinel = 0x55;
        Require(FT_Stream_ReadFields_nid_postfix(&callback.stream, fullFields, &parsed) == 0, "ReadFields parses a framed callback stream");
        Require(FT_Stream_Pos_nid_postfix(&callback.stream) == static_cast<std::int64_t>(data.size()),
                "ReadFields advances callback stream position by the frame size");
        Require(callback.recorder.allocs == 1 && callback.recorder.frees == 1 && callback.stream.base == nullptr &&
                    callback.stream.cursor == nullptr && callback.stream.limit == nullptr,
                "ReadFields frees and clears its callback frame on completion");
        checkParsed(parsed);
    }

    const auto checkActiveFrame = [](GuestStreamRec* stream, const char* kind) {
        struct ShortPair {
            std::uint16_t first;
        } out{};
        const GuestFrameField fields[] = {
            {12, 2, 0},
            {0, 0, 0},
        };
        Require(FT_Stream_Seek_nid_postfix(stream, 3) == 0, kind);
        Require(FT_Stream_EnterFrame_nid_postfix(stream, 4) == 0, kind);
        std::uint8_t* const initialCursor = stream->cursor;
        std::uint8_t* const initialLimit = stream->limit;
        Require(FT_Stream_ReadFields_nid_postfix(stream, fields, &out) == 0, kind);
        Require(out.first == 0x8001, kind);
        Require(stream->cursor == initialCursor + 2 && stream->limit == initialLimit,
                "ReadFields advances an externally entered frame cursor without exiting the frame");
        Require(FT_Stream_GetUShort_nid_postfix(stream) == 0x8001, kind);
        FT_Stream_ExitFrame_nid_postfix(stream);
    };

    {
        MemoryFixture memory(data);
        checkActiveFrame(&memory.stream, "ReadFields parses inside an existing memory frame");
        CallbackFixture callback(data);
        checkActiveFrame(&callback.stream, "ReadFields parses inside an existing callback frame");
        Require(callback.recorder.allocs == 1 && callback.recorder.frees == 1,
                "external callback frame frees cleanly after ReadFields");
    }

    {
        const GuestFrameField tooLongFrame[] = {{FrameStart, 0, 5}, {0, 0, 0}};
        MemoryFixture memory({0x01, 0x02, 0x03});
        std::uint32_t out = 0;
        Require(FT_Stream_ReadFields_nid_postfix(&memory.stream, tooLongFrame, &out) == InvalidStreamOperation &&
                    memory.stream.cursor == nullptr && memory.stream.limit == nullptr,
                "ReadFields returns InvalidStreamOperation when FrameStart exceeds memory stream");

        CallbackFixture callback({0x01, 0x02, 0x03});
        Require(FT_Stream_ReadFields_nid_postfix(&callback.stream, tooLongFrame, &out) == InvalidStreamOperation &&
                    callback.recorder.allocs == 0 && callback.recorder.frees == 0 && callback.stream.cursor == nullptr &&
                    callback.stream.limit == nullptr,
                "ReadFields returns InvalidStreamOperation when FrameStart exceeds callback stream");

        CallbackFixture shortCallback({0x01, 0x02, 0x03, 0x04, 0x05});
        shortCallback.source.shortReads = true;
        Require(FT_Stream_ReadFields_nid_postfix(&shortCallback.stream, tooLongFrame, &out) == InvalidStreamOperation &&
                    shortCallback.recorder.allocs == 1 && shortCallback.recorder.frees == 1 &&
                    shortCallback.stream.base == nullptr && shortCallback.stream.cursor == nullptr &&
                    shortCallback.stream.limit == nullptr,
                "ReadFields cleans up on short callback read in FrameStart");

        CallbackFixture oomCallback({0x01, 0x02, 0x03, 0x04, 0x05});
        oomCallback.recorder.failAlloc = true;
        Require(FT_Stream_ReadFields_nid_postfix(&oomCallback.stream, tooLongFrame, &out) == OutOfMemory &&
                    oomCallback.stream.base == nullptr && oomCallback.stream.cursor == nullptr &&
                    oomCallback.stream.limit == nullptr,
                "ReadFields returns OutOfMemory when FrameStart allocation fails");
    }

    {
        const GuestFrameField bytesOverrun[] = {{FrameStart, 0, 2}, {FrameBytes, 3, 0}, {0, 0, 0}};
        const GuestFrameField skipOverrun[] = {{FrameStart, 0, 2}, {FrameSkip, 3, 0}, {0, 0, 0}};
        const GuestFrameField nullSkipAndZeroBytes[] = {{FrameStart, 0, 2}, {FrameSkip, 2, 0}, {FrameBytes, 0, 0}, {0, 0, 0}};
        const GuestFrameField nullBytes[] = {{FrameStart, 0, 2}, {FrameBytes, 1, 0}, {0, 0, 0}};
        const GuestFrameField nullNumeric[] = {{FrameStart, 0, 2}, {12, 2, 0}, {0, 0, 0}};
        const GuestFrameField numericOverrun[] = {{FrameStart, 0, 2}, {16, 4, 0}, {0, 0, 0}};
        const GuestFrameField noFrameNumeric[] = {{8, 1, 0}, {0, 0, 0}};
        std::array<std::uint8_t, 4> out{};

        CallbackFixture callback({0x01, 0x02, 0x03, 0x04});
        Require(FT_Stream_ReadFields_nid_postfix(&callback.stream, bytesOverrun, out.data()) == InvalidStreamOperation &&
                    callback.recorder.allocs == 1 && callback.recorder.frees == 1 && callback.stream.base == nullptr &&
                    callback.stream.cursor == nullptr && callback.stream.limit == nullptr,
                "ReadFields fails and exits frame when FrameBytes exceeds frame limit");

        Require(FT_Stream_Seek_nid_postfix(&callback.stream, 0) == 0, "rewind for FrameSkip overrun");
        Require(FT_Stream_ReadFields_nid_postfix(&callback.stream, skipOverrun, out.data()) == InvalidStreamOperation &&
                    callback.recorder.allocs == 2 && callback.recorder.frees == 2 && callback.stream.base == nullptr &&
                    callback.stream.cursor == nullptr && callback.stream.limit == nullptr,
                "ReadFields fails and exits frame when FrameSkip exceeds frame limit");

        Require(FT_Stream_Seek_nid_postfix(&callback.stream, 0) == 0, "rewind for null structure skip");
        Require(FT_Stream_ReadFields_nid_postfix(&callback.stream, nullSkipAndZeroBytes, nullptr) == 0 &&
                    callback.recorder.allocs == 3 && callback.recorder.frees == 3 && callback.stream.base == nullptr &&
                    callback.stream.cursor == nullptr && callback.stream.limit == nullptr,
                "ReadFields allows FrameSkip and zero-length FrameBytes with a null structure");

        Require(FT_Stream_Seek_nid_postfix(&callback.stream, 0) == 0, "rewind for null structure bytes");
        Require(ThrowsInvalidArgument([&] { FT_Stream_ReadFields_nid_postfix(&callback.stream, nullBytes, nullptr); }) &&
                    callback.recorder.allocs == 4 && callback.recorder.frees == 4 && callback.stream.base == nullptr &&
                    callback.stream.cursor == nullptr && callback.stream.limit == nullptr,
                "ReadFields rejects non-empty FrameBytes with a null structure and exits frame");

        Require(FT_Stream_Seek_nid_postfix(&callback.stream, 0) == 0, "rewind for null structure numeric");
        Require(ThrowsInvalidArgument([&] { FT_Stream_ReadFields_nid_postfix(&callback.stream, nullNumeric, nullptr); }) &&
                    callback.recorder.allocs == 5 && callback.recorder.frees == 5 && callback.stream.base == nullptr &&
                    callback.stream.cursor == nullptr && callback.stream.limit == nullptr,
                "ReadFields rejects numeric fields with a null structure and exits frame");

        Require(FT_Stream_Seek_nid_postfix(&callback.stream, 0) == 0, "rewind for numeric overrun");
        Require(ThrowsInvalidArgument([&] { FT_Stream_ReadFields_nid_postfix(&callback.stream, numericOverrun, out.data()); }) &&
                    callback.recorder.allocs == 6 && callback.recorder.frees == 6 && callback.stream.base == nullptr &&
                    callback.stream.cursor == nullptr && callback.stream.limit == nullptr,
                "ReadFields rejects numeric fields exceeding the frame and exits frame");

        MemoryFixture noFrame({0x01, 0x02});
        Require(ThrowsInvalidArgument([&] { FT_Stream_ReadFields_nid_postfix(&noFrame.stream, noFrameNumeric, out.data()); }),
                "ReadFields rejects numeric fields without an active frame");
    }
}

void GuestPointerTests() {
    const auto throwsNotImplemented = [](auto&& action) {
        try {
            action();
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    };
    auto* unmappedStream = reinterpret_cast<GuestStreamRec*>(std::uintptr_t{0x10});
    auto* unmappedBytes = reinterpret_cast<std::uint8_t*>(std::uintptr_t{0x10});
    auto* unmappedError = reinterpret_cast<int*>(std::uintptr_t{0x10});
    std::array<std::uint8_t, 8> data{1, 2, 3, 4, 5, 6, 7, 8};
    std::array<std::uint8_t, 8> out{};
    int error = 0;

    Require(throwsNotImplemented([&] { FT_Stream_OpenMemory_nid_postfix(unmappedStream, data.data(), data.size()); }), "OpenMemory rejects unmapped stream");
    Require(throwsNotImplemented([&] { FT_Stream_Seek_nid_postfix(unmappedStream, 0); }), "Seek rejects unmapped stream");
    Require(throwsNotImplemented([&] { FT_Stream_Skip_nid_postfix(unmappedStream, 1); }), "Skip rejects unmapped stream");
    Require(throwsNotImplemented([&] { FT_Stream_Pos_nid_postfix(unmappedStream); }), "Pos rejects unmapped stream");
    Require(throwsNotImplemented([&] { FT_Stream_Read_nid_postfix(unmappedStream, out.data(), 4); }), "Read rejects unmapped stream");
    Require(throwsNotImplemented([&] { FT_Stream_ReadAt_nid_postfix(unmappedStream, 0, out.data(), 4); }), "ReadAt rejects unmapped stream");
    Require(throwsNotImplemented([&] { FT_Stream_TryRead_nid_postfix(unmappedStream, out.data(), 4); }), "TryRead rejects unmapped stream");
    Require(throwsNotImplemented([&] { FT_Stream_EnterFrame_nid_postfix(unmappedStream, 4); }), "EnterFrame rejects unmapped stream");
    Require(throwsNotImplemented([&] { FT_Stream_ExitFrame_nid_postfix(unmappedStream); }), "ExitFrame rejects unmapped stream");
    Require(throwsNotImplemented([&] { FT_Stream_GetChar_nid_postfix(unmappedStream); }), "GetChar rejects unmapped stream");
    Require(throwsNotImplemented([&] { FT_Stream_GetUShort_nid_postfix(unmappedStream); }), "GetUShort rejects unmapped stream");
    Require(throwsNotImplemented([&] { FT_Stream_ReadUShort_nid_postfix(unmappedStream, &error); }), "ReadUShort rejects unmapped stream");

    MemoryFixture memory({1, 2, 3, 4, 5, 6, 7, 8});
    Require(throwsNotImplemented([&] { FT_Stream_Read_nid_postfix(&memory.stream, unmappedBytes, 4); }), "Read rejects unmapped destination buffer");
    Require(throwsNotImplemented([&] { FT_Stream_TryRead_nid_postfix(&memory.stream, unmappedBytes, 4); }), "TryRead rejects unmapped destination buffer");
    Require(throwsNotImplemented([&] { FT_Stream_ReadUShort_nid_postfix(&memory.stream, unmappedError); }), "ReadUShort rejects unmapped error pointer");
    Require(throwsNotImplemented([&] { FT_Stream_ReadULong_nid_postfix(&memory.stream, unmappedError); }), "ReadULong rejects unmapped error pointer");

    static const GuestStreamRec readOnlyStream{nullptr, 8, 0, {}, {}, nullptr, nullptr, nullptr, nullptr, nullptr};
    auto* roStream = const_cast<GuestStreamRec*>(&readOnlyStream);
    Require(throwsNotImplemented([&] { FT_Stream_OpenMemory_nid_postfix(roStream, data.data(), data.size()); }), "OpenMemory rejects read-only stream");
    Require(throwsNotImplemented([&] { FT_Stream_Seek_nid_postfix(roStream, 2); }), "Seek rejects read-only stream");
    Require(throwsNotImplemented([&] { FT_Stream_ExitFrame_nid_postfix(roStream); }), "ExitFrame rejects read-only stream");
}

}

int main() {
    ReadCharTests();
    ReadShortTests();
    ReadOffsetTests();
    ReadLongTests();
    SkipTests();
    FrameTests();
    ReadFieldsTests();
    GuestPointerTests();
    std::puts("Guest FreeType Ot stream tests passed");
    return 0;
}
