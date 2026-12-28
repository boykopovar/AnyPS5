#pragma once
#include <cstdint>

namespace Icu::Utf8Text {

struct Chunk {
    const char16_t* contents;
    std::int64_t start;
    std::int64_t limit;
    std::int32_t offset;
    std::int32_t length;
    std::int32_t nativeIndexingLimit;
    std::int32_t byteLength;
};

void* Open(const char* source, std::int64_t length, std::int32_t& status);
void Close(void* handle);
Chunk Current(const void* handle);
std::int64_t Length(void* handle);
std::int8_t Access(void* handle, std::int64_t index, std::int8_t forward);
std::int32_t Extract(void* handle, std::int32_t offset, std::int64_t start, std::int64_t limit, char16_t* output,
                     std::int32_t capacity, std::int32_t& status);
std::int64_t ByteIndex(void* handle, std::int32_t offset);
std::int32_t ChunkOffset(const void* handle, std::int64_t index);

}
