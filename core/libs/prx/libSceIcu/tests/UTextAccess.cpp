#include "prx/libSceIcu/libSceIcu.hpp"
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

void InstallEmptyFunctions(UText* text) {
    alignas(16) static std::uint8_t functions[96]{};
    const void* pointer = functions;
    std::memcpy(reinterpret_cast<std::uint8_t*>(text) + 56, &pointer, sizeof(pointer));
}

void CheckUtf8() {
    alignas(16) std::uint8_t storage[StructSize];
    UText* text = Prepare(storage);
    std::int32_t status = 7;
    Require(!utext_openUTF8_nid_postfix(text, nullptr, 1, &status) && status == 7, "failed UTF-8 open changed status");
    status = 0;
    Require(!utext_openUTF8_nid_postfix(text, nullptr, -1, &status) && status == IllegalArgument, "null terminated UTF-8 input");
    status = 0;
    Require(!utext_openUTF8_nid_postfix(text, "", -2, &status) && status == IllegalArgument, "negative UTF-8 length");
    status = 0;
    Require(!utext_openUTF8_nid_postfix(text, "", INT64_C(2147483648), &status) && status == IllegalArgument, "oversize UTF-8 input");
    status = 0;
    Require(utext_openUTF8_nid_postfix(text, nullptr, 0, &status) == text && status == 0, "empty UTF-8 input");
    Require(utext_next32_nid_postfix(text) == -1 && utext_previous32_nid_postfix(text) == -1, "empty UTF-8 bounds");

    char bytes[] = "A\xf0\x9f\x98\x80\xc3\xa9Z";
    status = -128;
    Require(utext_openUTF8_nid_postfix(text, bytes, -1, &status) == text && status == -128, "UTF-8 open lost warning");
    Require(utext_isLengthExpensive_nid_postfix(text) && !utext_isWritable_nid_postfix(text), "UTF-8 provider flags");
    Require(utext_nativeLength_nid_postfix(text) == 8 && !utext_isLengthExpensive_nid_postfix(text), "UTF-8 byte length");
    Require(utext_next32_nid_postfix(text) == 'A' && utext_next32_nid_postfix(text) == 0x1f600, "UTF-8 forward");
    status = 0;
    Require(utext_extract_nid_postfix(text, 7, 1, nullptr, 0, &status) == 0 && status == 8, "UTF-8 reversed range");
    status = 0;
    Require(utext_getNativeIndex_nid_postfix(text) == 5 && utext_getPreviousNativeIndex_nid_postfix(text) == 1, "UTF-8 offsets");
    Require(utext_char32At_nid_postfix(text, 3) == 0x1f600 && utext_getNativeIndex_nid_postfix(text) == 1, "UTF-8 continuation");
    Require(utext_next32From_nid_postfix(text, 6) == 0xe9 && utext_getNativeIndex_nid_postfix(text) == 7, "UTF-8 next from");
    Require(utext_previous32From_nid_postfix(text, 7) == 0xe9 && utext_getNativeIndex_nid_postfix(text) == 5, "UTF-8 previous from");
    status = 0;
    UText* shared = utext_clone_nid_postfix(nullptr, text, 0, 1, &status);
    UText* owned = utext_clone_nid_postfix(nullptr, text, 1, 0, &status);
    Require(shared && owned && status == 0, "UTF-8 clones");
    Require(utext_equals_nid_postfix(shared, text) && !utext_equals_nid_postfix(owned, text), "UTF-8 clone identity");
    Require(utext_next32_nid_postfix(shared) == 0xe9 && utext_getNativeIndex_nid_postfix(text) == 5, "shared clone moved source");
    Require(utext_previous32_nid_postfix(owned) == 0x1f600, "deep clone lost cursor");
    Require(!utext_close(shared), "shared UTF-8 clone close");
    status = 0;
    Require(utext_extract_nid_postfix(text, 1, 7, nullptr, 0, &status) == 3 && status == 15, "UTF-8 extract preflight");
    char16_t result[5] = {0, 0, 0, SentinelUnit, SentinelUnit};
    status = 0;
    Require(utext_extract_nid_postfix(text, 1, 7, result, 3, &status) == 3 && status == NotTerminated, "UTF-8 exact fit");
    Require(result[0] == 0xd83d && result[1] == 0xde00 && result[2] == 0xe9 && result[3] == SentinelUnit, "UTF-8 extract contents");
    status = 0;
    Require(utext_replace_nid_postfix(text, 0, 1, u"B", 1, &status) == 0 && status == NoWritePermission, "UTF-8 replace");
    status = 0;
    Require(utext_openUChars_nid_postfix(text, u"K", 1, &status) == text && utext_next32_nid_postfix(text) == 'K', "UTF-8 provider reuse");
    bytes[0] = 'B';
    Require(utext_char32At_nid_postfix(owned, 0) == 'A' && !utext_close(owned), "UTF-8 clone lifetime");

    const char malformed[] = {'a', 0, char(0xe2), char(0x82), 'b', char(0xff)};
    Require(utext_openUTF8_nid_postfix(text, malformed, sizeof(malformed), &status) == text && status == 0, "bounded UTF-8");
    for (const int code : {97, 0, 0xfffd, 98, 0xfffd, -1}) Require(utext_next32_nid_postfix(text) == code, "malformed UTF-8 sequence");
    Require(utext_getNativeIndex_nid_postfix(text) == 6, "bounded UTF-8 read outside input");

    std::string mixed;
    for (int i = 0; i < 80; ++i) mixed += "a\xf0\x9f\x98\x80";
    Require(utext_openUTF8_nid_postfix(text, mixed.data(), mixed.size(), &status) == text && status == 0, "long UTF-8");
    for (int i = 0; i < 80; ++i) {
        Require(utext_getNativeIndex_nid_postfix(text) == 5 * i, "UTF-8 forward chunk index");
        Require(utext_next32_nid_postfix(text) == 'a' && utext_next32_nid_postfix(text) == 0x1f600, "UTF-8 forward chunk");
    }
    for (int i = 79; i >= 0; --i) {
        Require(utext_previous32_nid_postfix(text) == 0x1f600 && utext_previous32_nid_postfix(text) == 'a', "UTF-8 backward chunk");
        Require(utext_getNativeIndex_nid_postfix(text) == 5 * i, "UTF-8 backward chunk index");
    }
    Require(utext_close(text) == text, "stack UTF-8 close");
}

void CheckSetup() {
    alignas(16) std::uint8_t storage[StructSize];
    UText* prepared = Prepare(storage);
    alignas(16) std::uint8_t before[StructSize];
    std::memcpy(before, storage, StructSize);
    std::int32_t status = NoWritePermission;
    Require(utext_setup_nid_postfix(prepared, 16, &status) == prepared, "failed setup did not return the text");
    Require(status == NoWritePermission, "failed setup changed the status");
    Require(std::memcmp(before, storage, StructSize) == 0, "failed setup modified the text");
    Require(utext_setup_nid_postfix(prepared, 16, nullptr) == prepared, "null status did not return the text");
    Require(std::memcmp(before, storage, StructSize) == 0, "null status modified the text");

    alignas(16) std::uint8_t badStorage[StructSize]{};
    auto* bad = reinterpret_cast<UText*>(badStorage);
    status = ZeroError;
    Require(utext_setup_nid_postfix(bad, 0, &status) == bad, "invalid magic did not return the text");
    Require(status == IllegalArgument, "invalid magic did not report an illegal argument");
    for (const auto byte : badStorage) Require(byte == 0, "invalid magic modified the text");

    status = ZeroError;
    UText* allocated = utext_setup_nid_postfix(nullptr, 32, &status);
    Require(status == ZeroError && allocated != nullptr, "setup did not allocate an extended text");
    InstallEmptyFunctions(allocated);
    Require(utext_close(allocated) == nullptr, "close did not release the allocated text");

    status = ZeroError;
    UText* text = utext_setup_nid_postfix(Prepare(storage), 16, &status);
    Require(status == ZeroError && text == prepared, "setup did not reuse the supplied text");
    std::int32_t flags = 0;
    std::int32_t extraSize = 0;
    void* extra = nullptr;
    std::memcpy(&flags, storage + 4, sizeof(flags));
    std::memcpy(&extraSize, storage + 24, sizeof(extraSize));
    std::memcpy(&extra, storage + 64, sizeof(extra));
    Require(flags == (2 | 4), "setup did not mark the text open with an extra allocation");
    Require(extraSize == 16 && extra != nullptr, "setup did not store the extra allocation");

    status = ZeroError;
    Require(utext_setup_nid_postfix(text, 32, &status) == text && status == ZeroError, "larger extra setup failed");
    std::memcpy(&flags, storage + 4, sizeof(flags));
    std::memcpy(&extraSize, storage + 24, sizeof(extraSize));
    std::memcpy(&extra, storage + 64, sizeof(extra));
    Require(flags == (2 | 4) && extraSize == 32 && extra != nullptr, "larger extra setup did not replace the allocation");
    InstallEmptyFunctions(text);
    Require(utext_close(text) == text, "close did not release the stack text's extra allocation");
    std::memcpy(&flags, storage + 4, sizeof(flags));
    std::memcpy(&extraSize, storage + 24, sizeof(extraSize));
    std::memcpy(&extra, storage + 64, sizeof(extra));
    Require(flags == 0 && extraSize == 0 && extra == nullptr, "close did not clear the extra allocation fields");

    status = ZeroError;
    UText* reused = utext_setup_nid_postfix(Prepare(storage), 40, &status);
    std::memcpy(&extra, storage + 64, sizeof(extra));
    void* const firstExtra = extra;
    status = ZeroError;
    Require(utext_setup_nid_postfix(reused, 8, &status) == reused && status == ZeroError, "smaller extra setup failed");
    std::memcpy(&extraSize, storage + 24, sizeof(extraSize));
    std::memcpy(&extra, storage + 64, sizeof(extra));
    Require(extraSize == 40 && extra == firstExtra, "smaller extra setup replaced the allocation");
    InstallEmptyFunctions(reused);
    Require(utext_close(reused) == reused, "close did not release the reused text");
}

}

int main() {
    std::int32_t memoryStatus = ZeroError;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &memoryStatus);
    Require(memoryStatus == ZeroError, "u_setMemoryFunctions failed");
    CheckSetup();
    CheckUtf8();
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
    return 0;
}
