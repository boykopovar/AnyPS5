#include "prx/libSceIcu/libSceIcu.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>

namespace {

void Require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error("icu utext: " + message);
}

constexpr std::int32_t ZeroError = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t NoWritePermission = 30;
constexpr std::int32_t NotTerminated = -124;
constexpr std::uint32_t Magic = 0x345ad82c;
constexpr std::size_t StructSize = 144;
constexpr char16_t SentinelUnit = 0xffff;

void RequireNothingExtracted(UText* text, std::int64_t start, std::int64_t limit, const std::string& message) {
    char16_t destination[8];
    for (auto& unit : destination) unit = SentinelUnit;
    std::int32_t status = ZeroError;
    const auto length = utext_extract_nid_postfix(text, start, limit, destination, 8, &status);
    Require(length == 0, message + " returned a length");
    Require(status == ZeroError, message + " reported a status");
    Require(destination[0] == 0, message + " did not terminate the destination buffer");
    for (std::size_t index = 1; index < 8; ++index) {
        Require(destination[index] == SentinelUnit, message + " wrote past the terminator");
    }
}

void* APS5_VABI Allocate(const void*, std::size_t size) { return std::malloc(size); }
void* APS5_VABI Reallocate(const void*, void* memory, std::size_t size) { return std::realloc(memory, size); }
void APS5_VABI Release(const void*, void* memory) { std::free(memory); }

UText* Prepare(std::uint8_t* storage) {
    std::memset(storage, 0, StructSize);
    std::memcpy(storage, &Magic, sizeof(Magic));
    const auto size = static_cast<std::int32_t>(StructSize);
    std::memcpy(storage + 12, &size, sizeof(size));
    return reinterpret_cast<UText*>(storage);
}

void CheckUtf8Iteration() {
    constexpr char bytes[] = "A\xc2\xa2\xe2\x82\xac\xf0\x9f\x98\x80\xe1\x80X\0";
    constexpr std::int64_t blockSize = sizeof(bytes) - 1;
    constexpr std::array<std::int32_t, 7> points = {0x41, 0xa2, 0x20ac, 0x1f600, 0xfffd, 0x58, 0};
    constexpr std::array<std::int64_t, 8> offsets = {0, 1, 3, 6, 10, 12, 13, blockSize};
    constexpr std::int64_t blocks = 20;
    std::string input;
    for (std::int64_t block = 0; block < blocks; ++block) input.append(bytes, blockSize);

    alignas(16) std::uint8_t storage[StructSize];
    auto* text = Prepare(storage);
    std::int32_t status = ZeroError;
    Require(utext_openUTF8_nid_postfix(text, input.data(), input.size(), &status) == text && status == ZeroError,
        "UTF-8 open did not initialize the caller's text");
    Require(utext_nativeLength_nid_postfix(text) == blocks * blockSize, "UTF-8 native length counts bytes");
    Require(utext_isWritable_nid_postfix(text) == 0, "UTF-8 storage must be read-only");
    for (std::int64_t block = 0; block < blocks; ++block) {
        for (std::size_t i = 0; i < points.size(); ++i) {
            Require(utext_next32_nid_postfix(text) == points[i], "UTF-8 forward iteration returned a wrong code point");
            Require(utext_getNativeIndex_nid_postfix(text) == block * blockSize + offsets[i + 1],
                "UTF-8 forward iteration left a wrong byte index");
        }
    }
    Require(utext_next32_nid_postfix(text) == -1, "UTF-8 forward iteration went past the end");
    for (std::int64_t block = blocks; block > 0; --block) {
        for (std::size_t i = points.size(); i > 0; --i) {
            Require(utext_previous32_nid_postfix(text) == points[i - 1], "UTF-8 reverse iteration returned a wrong code point");
            Require(utext_getNativeIndex_nid_postfix(text) == (block - 1) * blockSize + offsets[i - 1],
                "UTF-8 reverse iteration left a wrong byte index");
        }
    }
    Require(utext_previous32_nid_postfix(text) == -1, "UTF-8 reverse iteration went before the start");

    for (const std::int64_t block : {0, 7, 19}) {
        for (std::size_t i = 0; i < points.size(); ++i) {
            const auto start = block * blockSize + offsets[i];
            const auto end = block * blockSize + offsets[i + 1];
            for (auto index = start; index < end; ++index) {
                utext_setNativeIndex_nid_postfix(text, index);
                Require(utext_getNativeIndex_nid_postfix(text) == start, "UTF-8 seek did not align to a code point");
                Require(utext_current32_nid_postfix(text) == points[i], "UTF-8 seek selected a wrong code point");
            }
        }
    }

    std::array<char16_t, 9> output{};
    constexpr std::array<char16_t, 9> expected = {0x41, 0xa2, 0x20ac, 0xd83d, 0xde00, 0xfffd, 0x58, 0, 0};
    Require(utext_extract_nid_postfix(text, 0, blockSize, nullptr, 0, &status) == 8 && status == BufferOverflow,
        "UTF-8 extract did not report the required UTF-16 capacity");
    status = ZeroError;
    Require(utext_extract_nid_postfix(text, 0, blockSize, output.data(), output.size(), &status) == 8 &&
        status == ZeroError && output == expected && utext_getNativeIndex_nid_postfix(text) == blockSize,
        "UTF-8 extract returned incorrect UTF-16, status or final byte index");
    Require(utext_close(text) == text, "UTF-8 close did not retain the caller's storage");
}

void CheckUtf8Ownership() {
    constexpr char source[] = "A\xf0\x9f\x98\x80Z";
    alignas(16) std::uint8_t storage[StructSize];
    alignas(16) std::uint8_t cloneStorage[StructSize];
    auto* text = Prepare(storage);
    std::int32_t status = ZeroError;
    Require(utext_openUTF8_nid_postfix(text, source, -1, &status) == text && status == ZeroError,
        "UTF-8 open rejected a NUL-terminated source");
    Require(utext_isLengthExpensive_nid_postfix(text) != 0, "UTF-8 open measured a NUL-terminated source eagerly");
    Require(utext_nativeLength_nid_postfix(text) == 6 && utext_isLengthExpensive_nid_postfix(text) == 0,
        "UTF-8 length did not cache the NUL-terminated byte count");
    utext_setNativeIndex_nid_postfix(text, 3);
    auto* shallow = utext_clone_nid_postfix(Prepare(cloneStorage), text, 0, 1, &status);
    Require(status == ZeroError && shallow != nullptr && utext_equals_nid_postfix(text, shallow),
        "a shallow UTF-8 clone did not retain its source and position");
    Require(utext_next32_nid_postfix(shallow) == 0x1f600 && utext_getNativeIndex_nid_postfix(shallow) == 5 &&
        utext_getNativeIndex_nid_postfix(text) == 1, "a shallow UTF-8 clone did not iterate independently");
    utext_close(shallow);

    std::array<char, 197> ownedSource;
    ownedSource.fill('q');
    std::memcpy(ownedSource.data(), source, sizeof(source) - 1);
    ownedSource.back() = 'Z';
    Require(utext_openUTF8_nid_postfix(text, ownedSource.data(), ownedSource.size(), &status) == text &&
        status == ZeroError,
        "UTF-8 reopen did not reuse the caller's text");
    utext_setNativeIndex_nid_postfix(text, 1);
    auto* deep = utext_clone_nid_postfix(nullptr, text, 1, 0, &status);
    Require(status == ZeroError && deep != nullptr, "a deep UTF-8 clone could not allocate its text");
    utext_close(text);
    ownedSource.fill(0);
    Require(utext_nativeLength_nid_postfix(deep) == ownedSource.size() && utext_getNativeIndex_nid_postfix(deep) == 1 &&
        utext_next32_nid_postfix(deep) == 0x1f600 &&
        utext_char32At_nid_postfix(deep, ownedSource.size() - 1) == 'Z',
        "a deep UTF-8 clone lost its position or shared its source bytes");
    Require(utext_close(deep) == nullptr, "UTF-8 close did not release a heap-allocated text");

    Require(utext_openUTF8_nid_postfix(text, nullptr, 0, &status) == text && status == ZeroError &&
        utext_next32_nid_postfix(text) == -1, "UTF-8 open did not accept null as an empty string");
    Require(utext_openUTF8_nid_postfix(text, nullptr, -1, &status) == nullptr && status == IllegalArgument &&
        utext_nativeLength_nid_postfix(text) == 0, "invalid UTF-8 open replaced the previous text");
    const auto invalidLength = static_cast<std::int64_t>(INT32_MAX) + 1;
    status = ZeroError;
    Require(utext_openUTF8_nid_postfix(text, source, invalidLength, &status) == nullptr && status == IllegalArgument,
        "UTF-8 open accepted a length beyond INT32_MAX");
    utext_close(text);
}

}

int main() {
    std::int32_t memoryStatus = ZeroError;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &memoryStatus);
    Require(memoryStatus == ZeroError, "u_setMemoryFunctions failed");
    const char16_t text[] = {0x0041, 0xd83d, 0xde00, 0x0042, 0};
    alignas(16) std::uint8_t storage[StructSize];
    alignas(16) std::uint8_t cloneStorage[StructSize];
    UText* source = Prepare(storage);

    std::int32_t status = ZeroError;
    UText* handle = utext_openUChars_nid_postfix(source, text, 4, &status);
    Require(status == ZeroError && handle == source, "utext_openUChars did not fill the supplied struct");
    Require(utext_nativeLength_nid_postfix(handle) == 4, "utext_nativeLength returned the wrong length");
    Require(utext_getNativeIndex_nid_postfix(handle) == 0, "the new text is not at index 0");
    Require(utext_isWritable_nid_postfix(handle) == 0, "a UChar string text reports itself writable");
    Require(utext_hasMetaData_nid_postfix(handle) == 0, "a UChar string text reports metadata");
    Require(utext_isLengthExpensive_nid_postfix(handle) == 0, "a known length reports itself expensive");

    Require(utext_next32_nid_postfix(handle) == 0x0041, "utext_next32 did not return A");
    Require(utext_next32_nid_postfix(handle) == 0x1f600, "utext_next32 did not join the surrogate pair");
    Require(utext_getNativeIndex_nid_postfix(handle) == 3, "the index is not past the surrogate pair");
    Require(utext_current32_nid_postfix(handle) == 0x0042, "utext_current32 did not return B");
    Require(utext_previous32_nid_postfix(handle) == 0x1f600, "utext_previous32 did not return the pair");
    Require(utext_getNativeIndex_nid_postfix(handle) == 1, "utext_previous32 left the wrong index");

    utext_setNativeIndex_nid_postfix(handle, 3);
    Require(utext_getNativeIndex_nid_postfix(handle) == 3, "utext_setNativeIndex did not take");
    Require(utext_char32At_nid_postfix(handle, 1) == 0x1f600, "utext_char32At did not decode the pair");
    Require(utext_char32At_nid_postfix(handle, 3) == 0x0042, "utext_char32At did not return B");
    Require(utext_getPreviousNativeIndex_nid_postfix(handle) == 1, "utext_getPreviousNativeIndex is wrong");
    Require(utext_moveIndex32_nid_postfix(handle, -1) == 1, "utext_moveIndex32 could not step back");
    Require(utext_getNativeIndex_nid_postfix(handle) == 1, "utext_moveIndex32 left the wrong index");
    Require(utext_next32From_nid_postfix(handle, 3) == 0x0042, "utext_next32From did not return B");
    Require(utext_previous32From_nid_postfix(handle, 3) == 0x1f600, "utext_previous32From did not return the pair");

    char16_t extracted[8] = {};
    status = ZeroError;
    const auto extractedLength = utext_extract_nid_postfix(handle, 0, 4, extracted, 8, &status);
    Require(status == ZeroError && extractedLength == 4, "utext_extract returned the wrong length");
    Require(extracted[0] == 0x0041 && extracted[1] == 0xd83d && extracted[2] == 0xde00 && extracted[3] == 0x0042 &&
        extracted[4] == 0, "utext_extract returned the wrong characters");

    char16_t tight[2] = {};
    status = ZeroError;
    Require(utext_extract_nid_postfix(handle, 0, 4, tight, 2, &status) == 4, "utext_extract preflight is wrong");
    Require(status != ZeroError, "utext_extract did not report the overflow");

    status = ZeroError;
    UText* copy = utext_clone_nid_postfix(Prepare(cloneStorage), handle, 0, 0, &status);
    Require(status == ZeroError && copy == reinterpret_cast<UText*>(cloneStorage),
        "utext_clone did not fill the supplied struct");
    Require(utext_nativeLength_nid_postfix(copy) == 4, "the clone has the wrong length");
    utext_setNativeIndex_nid_postfix(copy, 3);
    Require(utext_equals_nid_postfix(handle, copy) == 0, "the texts compare equal from different positions");
    utext_setNativeIndex_nid_postfix(handle, 3);
    Require(utext_equals_nid_postfix(handle, copy) == 1, "the texts do not compare equal from the same position");

    status = ZeroError;
    Require(utext_replace_nid_postfix(handle, 0, 1, text, 1, &status) == 0, "utext_replace accepted a write");
    Require(status == NoWritePermission, "utext_replace did not report the read-only text");
    status = ZeroError;
    utext_copy_nid_postfix(handle, 0, 1, 2, 0, &status);
    Require(status == NoWritePermission, "utext_copy did not report the read-only text");

    utext_freeze_nid_postfix(copy);
    Require(utext_isWritable_nid_postfix(copy) == 0, "utext_freeze left the clone writable");
    utext_close(copy);
    utext_close(handle);

    alignas(16) std::uint8_t emptyStorage[StructSize];
    status = ZeroError;
    UText* terminated = utext_openUChars_nid_postfix(Prepare(emptyStorage), nullptr, 0, &status);
    Require(status == ZeroError && terminated != nullptr, "utext_openUChars did not accept the empty string");
    Require(utext_nativeLength_nid_postfix(terminated) == 0, "the empty string has a length");
    Require(utext_next32_nid_postfix(terminated) == -1, "the empty string yielded a character");
    utext_close(terminated);

    // A start at or past the end of a NUL-terminated string has nothing to copy,
    // and the extraction must still terminate the caller's buffer.
    const char16_t emptyNulText[] = {0};
    alignas(16) std::uint8_t emptyNulStorage[StructSize];
    status = ZeroError;
    UText* emptyNul = utext_openUChars_nid_postfix(Prepare(emptyNulStorage), emptyNulText, -1, &status);
    Require(status == ZeroError && emptyNul != nullptr, "utext_openUChars did not accept the NUL-terminated empty string");
    RequireNothingExtracted(emptyNul, 1, 4, "a start past the NUL-terminated empty string");
    utext_close(emptyNul);

    const char16_t shortText[] = {0x0061, 0x0062, 0x0063, 0};
    alignas(16) std::uint8_t shortStorage[StructSize];
    status = ZeroError;
    UText* shortHandle = utext_openUChars_nid_postfix(Prepare(shortStorage), shortText, -1, &status);
    Require(status == ZeroError && shortHandle != nullptr, "utext_openUChars did not accept the three-unit string");
    RequireNothingExtracted(shortHandle, 5, 8, "a start past the three-unit string");
    RequireNothingExtracted(shortHandle, 50, 60, "a far start past the three-unit string");
    Require(utext_nativeLength_nid_postfix(shortHandle) == 3, "the three-unit string measured the wrong length");
    status = ZeroError;
    Require(utext_extract_nid_postfix(shortHandle, 3, 3, nullptr, 0, &status) == 0 && status == NotTerminated,
        "an empty extraction into no buffer did not report the missing terminator");
    Require(utext_previous32From_nid_postfix(shortHandle, 100) == 0x0063, "a backward read past the end failed");
    Require(utext_getNativeIndex_nid_postfix(shortHandle) == 2, "a backward read past the end left the wrong index");
    utext_close(shortHandle);

    char16_t unmeasuredText[] = {0x0061, 0x0062, 0x0063, 0};
    alignas(16) std::uint8_t unmeasuredStorage[StructSize];
    alignas(16) std::uint8_t deepStorage[StructSize];
    status = ZeroError;
    UText* unmeasured = utext_openUChars_nid_postfix(Prepare(unmeasuredStorage), unmeasuredText, -1, &status);
    UText* deep = utext_clone_nid_postfix(Prepare(deepStorage), unmeasured, 1, 0, &status);
    Require(status == ZeroError && deep != nullptr, "a deep clone of an unmeasured string failed");
    utext_close(unmeasured);
    unmeasuredText[0] = SentinelUnit;
    Require(utext_nativeLength_nid_postfix(deep) == 3 && utext_char32At_nid_postfix(deep, 0) == 0x0061,
        "a deep clone of an unmeasured string shares the source text");
    utext_close(deep);

    char16_t boundaryText[33] = {};
    for (std::int32_t unit = 0; unit < 32; ++unit) {
        boundaryText[unit] = static_cast<char16_t>(0x0041 + unit);
    }
    alignas(16) std::uint8_t boundaryStorage[StructSize];
    status = ZeroError;
    UText* boundaryHandle = utext_openUChars_nid_postfix(Prepare(boundaryStorage), boundaryText, -1, &status);
    Require(status == ZeroError && boundaryHandle != nullptr, "utext_openUChars did not accept the 32-unit string");
    RequireNothingExtracted(boundaryHandle, 32, 40, "a start at the 32-unit chunk boundary");
    RequireNothingExtracted(boundaryHandle, 33, 40, "a start past the 32-unit chunk boundary");
    Require(utext_nativeLength_nid_postfix(boundaryHandle) == 32, "the 32-unit string measured the wrong length");
    utext_close(boundaryHandle);
    CheckUtf8Iteration();
    CheckUtf8Ownership();
    return 0;
}
