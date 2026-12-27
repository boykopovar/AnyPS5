#pragma once

#include <cstdint>

namespace Icu::BreakText {

struct Chunk {
    const char16_t* contents;
    std::int64_t start;
    std::int64_t limit;
    std::int32_t offset;
    std::int32_t length;
    std::int32_t nativeIndexingLimit;
    std::int32_t properties;
};

Chunk View(const void* input);
void* Clone(const void* input, std::int32_t offset, std::int8_t deep, std::int32_t& status);
void Close(const void* input);
std::int64_t Length(const void* input, std::int32_t offset);
std::int8_t Access(const void* input, std::int32_t offset, std::int64_t index, std::int8_t forward);
std::int32_t Extract(const void* input, std::int32_t offset, std::int64_t start, std::int64_t limit,
                     char16_t* output, std::int32_t capacity, std::int32_t& status);
std::int64_t MapOffset(const void* input, std::int32_t offset);
std::int32_t MapIndex(const void* input, std::int32_t offset, std::int64_t index);

}
