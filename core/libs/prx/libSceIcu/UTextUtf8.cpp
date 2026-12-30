#include "prx/libSceIcu/UTextUtf8.hpp"
#include "unicode/utext.h"

namespace Icu::Utf8Text {

void* Open(const char* source, std::int64_t length, std::int32_t& status) {
    auto error = static_cast<UErrorCode>(status);
    auto* text = utext_openUTF8(nullptr, source, length, &error);
    status = error;
    return text;
}

void Close(void* handle) {
    utext_close(static_cast<UText*>(handle));
}

Chunk Current(const void* handle) {
    const auto* text = static_cast<const UText*>(handle);
    return {text->chunkContents, text->chunkNativeStart, text->chunkNativeLimit, text->chunkOffset,
            text->chunkLength, text->nativeIndexingLimit, text->b};
}

std::int64_t Length(void* handle) {
    return utext_nativeLength(static_cast<UText*>(handle));
}

std::int8_t Access(void* handle, std::int64_t index, std::int8_t forward) {
    auto* text = static_cast<UText*>(handle);
    return text->pFuncs->access(text, index, forward);
}

std::int32_t Extract(void* handle, std::int32_t offset, std::int64_t start, std::int64_t limit, char16_t* output,
                     std::int32_t capacity, std::int32_t& status) {
    auto error = static_cast<UErrorCode>(status);
    auto* text = static_cast<UText*>(handle);
    text->chunkOffset = offset;
    if (text->b < 0 && capacity >= 0 && (output || capacity == 0)) utext_nativeLength(text);
    const auto result = utext_extract(text, start, limit, output, capacity, &error);
    status = error;
    return result;
}

std::int64_t ByteIndex(void* handle, std::int32_t offset) {
    auto* text = static_cast<UText*>(handle);
    text->chunkOffset = offset;
    return text->pFuncs->mapOffsetToNative(text);
}

std::int32_t ChunkOffset(const void* handle, std::int64_t index) {
    const auto* text = static_cast<const UText*>(handle);
    return text->pFuncs->mapNativeIndexToUTF16(text, index);
}

}
