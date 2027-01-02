#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/GuardedBuffer.hpp"
#include <cerrno>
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

bool denyAllocation = false;
void* tracked = nullptr;
bool released = false;

bool trackCopy = false;
std::int32_t liveBlocks = 0;

void* APS5_VABI Allocate(const void*, std::size_t size) {
    auto* memory = denyAllocation ? nullptr : std::malloc(size);
    if (memory) ++liveBlocks;
    if (trackCopy) tracked = memory;
    return memory;
}
void* APS5_VABI Reallocate(const void*, void* memory, std::size_t size) { return std::realloc(memory, size); }
void APS5_VABI Release(const void*, void* memory) {
    if (memory) --liveBlocks;
    if (memory && memory == tracked) {
        released = true;
        tracked = nullptr;
    }
    std::free(memory);
}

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

void APS5_VABI RefuseClose(UText*) {
    throw std::runtime_error("close refused");
}

void CheckFailedUtf8Clone() {
    std::string bytes(256, 'x');
    std::int32_t status = 0;
    alignas(16) std::uint8_t input[StructSize], output[StructSize];
    auto* source = utext_openUTF8_nid_postfix(Prepare(input), bytes.data(), bytes.size(), &status);
    auto* destination = utext_openUChars_nid_postfix(Prepare(output), u"abc", 3, &status);
    Require(source && destination && !status, "UTF-8 failed clone fixture");
    const auto* original = destination->pFuncs;
    auto functions = *original;
    functions.close = RefuseClose;
    destination->pFuncs = &functions;
    released = false;
    trackCopy = true;
    bool threw = false;
    try {
        utext_clone_nid_postfix(destination, source, 1, 0, &status);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    trackCopy = false;
    destination->pFuncs = original;
    Require(threw && released, "failed UTF-8 setup did not release its copy");
    Require(utext_next32_nid_postfix(source) == 'x' && utext_next32_nid_postfix(destination) == 'a', "failed UTF-8 setup replaced a cursor");
    utext_close(source);
    utext_close(destination);
}

void CheckUtf8ExtractAfterOpen() {
    alignas(16) std::uint8_t input[StructSize];
    const char bytes[] = "A\xf0\x9f\x98\x80\xc3\xa9Z";
    std::int32_t status = 0;
    auto* text = utext_openUTF8_nid_postfix(Prepare(input), bytes, -1, &status);
    Require(text && !status && utext_isLengthExpensive_nid_postfix(text), "UTF-8 length should start unknown");
    char16_t result[5] = {0, 0, 0, SentinelUnit, SentinelUnit};
    Require(utext_extract_nid_postfix(text, 1, 7, result, 5, &status) == 3 && !status, "first UTF-8 extraction lost the range");
    Require(result[0] == 0xd83d && result[1] == 0xde00 && result[2] == 0xe9 && !result[3] && result[4] == SentinelUnit,
            "first UTF-8 extraction returned the wrong contents");
    Require(!utext_isLengthExpensive_nid_postfix(text) && utext_getNativeIndex_nid_postfix(text) == 7,
            "first UTF-8 extraction did not update length and cursor");
    Require(utext_next32_nid_postfix(text) == 'Z', "wrong cursor after first UTF-8 extraction");
    Require(utext_openUTF8_nid_postfix(text, bytes, -1, &status) == text && !status, "reopen before UTF-8 preflight");
    Require(!utext_extract_nid_postfix(text, 0, 1, nullptr, 1, &status) && status == IllegalArgument, "invalid UTF-8 destination");
    Require(utext_isLengthExpensive_nid_postfix(text), "invalid UTF-8 extraction scanned the input");
    status = 0;
    Require(utext_extract_nid_postfix(text, 0, 50, nullptr, 0, &status) == 5 && status == 15, "first UTF-8 preflight did not clip the limit");
    status = 0;
    Require(utext_openUTF8_nid_postfix(text, "", -1, &status) == text && !status, "open empty UTF-8 for extraction");
    result[0] = SentinelUnit;
    Require(!utext_extract_nid_postfix(text, 0, 1, result, 1, &status) && !status && !result[0], "first empty UTF-8 extraction");
    utext_close(text);
}

void CheckUtf8OwnerLifetime() {
    std::string bytes(256, 'x');
    bytes[199] = 'Q';
    std::int32_t status = -128;
    alignas(16) std::uint8_t input[StructSize], output[StructSize];
    auto* source = utext_openUTF8_nid_postfix(Prepare(input), bytes.data(), bytes.size(), &status);
    auto* owner = utext_clone_nid_postfix(Prepare(output), source, 1, 0, &status);
    Require(owner && status == -128, "deep UTF-8 copy lost a warning");
    tracked = const_cast<void*>(owner->context);
    released = false;
    denyAllocation = true;
    const auto* failed = utext_clone_nid_postfix(owner, source, 1, 0, &status);
    denyAllocation = false;
    Require(!failed && status == 7 && !released && owner->context == tracked, "failed deep UTF-8 clone replaced its destination");
    status = 0;
    auto* view = utext_clone_nid_postfix(nullptr, owner, 0, 0, &status);
    Require(view && !status, "shallow UTF-8 view");
    utext_close(owner);
    Require(!released && utext_char32At_nid_postfix(view, 199) == 'Q', "closing a UTF-8 owner invalidated its view");
    utext_close(view);
    Require(released, "closing the last UTF-8 view kept its storage");
    owner = utext_clone_nid_postfix(Prepare(output), source, 1, 0, &status);
    Require(owner && !status, "deep UTF-8 copy for reopen");
    const auto* original = static_cast<const char*>(owner->context);
    tracked = const_cast<char*>(original);
    released = false;
    Require(utext_openUTF8_nid_postfix(owner, original + 64, -1, &status) == owner && !status, "reopen UTF-8 suffix");
    Require(!released && utext_char32At_nid_postfix(owner, 135) == 'Q', "reopening a UTF-8 suffix released its storage");
    Require(utext_nativeLength_nid_postfix(owner) == 192, "length of reopened UTF-8 suffix");
    Require(!utext_openUTF8_nid_postfix(owner, original + 255, 3, &status) && status == IllegalArgument && !released, "oversize UTF-8 suffix");
    status = 0;
    Require(utext_openUTF8_nid_postfix(owner, original + 256, -1, &status) == owner && !status, "reopen at UTF-8 terminator");
    Require(!released && utext_next32_nid_postfix(owner) == -1, "empty UTF-8 suffix");
    utext_close(owner);
    Require(released, "reopened UTF-8 suffix leaked its storage");
    utext_close(source);
}

void CheckUtf8Owner() {
    std::string bytes(256, 'a');
    bytes[179] = 'Z';
    std::int32_t status = 0;
    alignas(16) std::uint8_t storage[StructSize];
    auto* input = utext_openUTF8_nid_postfix(Prepare(storage), bytes.data(), bytes.size(), &status);
    auto* owner = utext_clone_nid_postfix(nullptr, input, 1, 0, &status);
    Require(input && owner && status == 0, "deep UTF-8 owner");
    utext_close(input);
    bytes[179] = 'b';
    tracked = const_cast<void*>(owner->context);
    released = false;
    utext_setNativeIndex_nid_postfix(owner, 5);
    Require(utext_clone_nid_postfix(owner, owner, 0, 1, &status) == owner && status == 0, "shallow self-clone");
    Require(!released && utext_getNativeIndex_nid_postfix(owner) == 5, "self-clone released UTF-8 storage");
    auto* borrowed = utext_clone_nid_postfix(nullptr, owner, 0, 1, &status);
    Require(borrowed && borrowed->context == owner->context && status == 0, "shallow UTF-8 alias");
    utext_setNativeIndex_nid_postfix(borrowed, 33);
    Require(utext_clone_nid_postfix(owner, borrowed, 0, 0, &status) == owner && status == 0, "clone into UTF-8 owner");
    Require(!released && utext_getNativeIndex_nid_postfix(owner) == 33, "aliased clone released UTF-8 storage");
    Require(utext_char32At_nid_postfix(owner, 179) == 'Z' && utext_getNativeIndex_nid_postfix(borrowed) == 33, "reused UTF-8 owner cursor");
    Require(utext_char32At_nid_postfix(borrowed, 179) == 'Z', "reused UTF-8 borrower cursor");
    utext_close(borrowed);
    Require(!released && !utext_close(owner) && released, "release the UTF-8 allocation once");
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

struct TestIterator {
    const void* const* table;
    std::int32_t length;
    std::int32_t position;
    std::int32_t start;
    std::int32_t end;
    const char16_t* data;
    int* clones;
    bool reject;
    bool throwAfterClone = false;
    bool failSeek = false;
    int failPoint = -1;
    int failUnit = -1;
};

void APS5_VABI Destroy(void* p) {
    auto* self = static_cast<TestIterator*>(p);
    --*self->clones;
    delete self;
}

void* APS5_VABI Copy(const void* p) {
    const auto* self = static_cast<const TestIterator*>(p);
    if (self->reject) return nullptr;
    auto* copy = new TestIterator(*self);
    copy->failSeek = self->throwAfterClone;
    ++*copy->clones;
    return copy;
}

char16_t APS5_VABI Seek(void* p, std::int32_t pos) {
    auto* self = static_cast<TestIterator*>(p);
    if (self->failSeek) throw std::runtime_error("clone seek refused");
    self->position = pos;
    return pos < self->end ? self->data[pos] : 0xffff;
}

char16_t APS5_VABI Next(void* p) {
    auto* self = static_cast<TestIterator*>(p);
    if (self->position == self->failUnit) throw std::runtime_error("next unit refused");
    return self->position < self->end ? self->data[self->position++] : 0xffff;
}

std::int32_t APS5_VABI NextPoint(void* p) {
    auto* self = static_cast<TestIterator*>(p);
    if (self->position == self->failPoint) throw std::runtime_error("next point refused");
    const auto lead = Next(p);
    if (lead < 0xd800 || lead >= 0xdc00 || self->position == self->end) return lead;
    const auto trail = self->data[self->position];
    if (trail < 0xdc00 || trail >= 0xe000) return lead;
    ++self->position;
    return 0x10000 + (lead - 0xd800) * 1024 + trail - 0xdc00;
}

std::int32_t APS5_VABI SeekPoint(void* p, std::int32_t pos) {
    auto* self = static_cast<TestIterator*>(p);
    const auto unit = Seek(p, pos);
    if (unit >= 0xdc00 && unit <= 0xdfff && pos > 0) {
        const auto before = self->data[pos - 1];
        if (before >= 0xd800 && before <= 0xdbff) --pos;
    }
    self->position = pos;
    const auto cp = NextPoint(p);
    self->position = pos;
    return cp;
}

void IteratorText() {
    const void* table[27]{};
    table[1] = reinterpret_cast<const void*>(Destroy);
    table[5] = reinterpret_cast<const void*>(Next);
    table[6] = reinterpret_cast<const void*>(NextPoint);
    table[8] = reinterpret_cast<const void*>(Copy);
    table[15] = reinterpret_cast<const void*>(Seek);
    table[16] = reinterpret_cast<const void*>(SeekPoint);
    char16_t units[35]{};
    for (int i = 0; i < 35; ++i) units[i] = static_cast<char16_t>(0x41 + i);
    units[15] = 0xd83d;
    units[16] = 0xde00;
    int clones = 0;
    TestIterator it{table, 35, 13, 1, 34, units, &clones, false};
    alignas(16) std::uint8_t storage[StructSize];
    alignas(16) std::uint8_t other[StructSize];
    std::int32_t status = 0;
    auto* target = Prepare(storage);
    Require(utext_openCharacterIterator_nid_postfix(target, &it, &status) == nullptr && status == 16, "nonzero start");
    it.start = 0;
    Require(!utext_openCharacterIterator_nid_postfix(target, nullptr, &status) && status == 16, "incoming failure");
    status = 0;
    auto* text = utext_openCharacterIterator_nid_postfix(target, &it, &status);
    Require(text == target && status == 0 && utext_nativeLength_nid_postfix(text) == 34, "open a range");
    Require(utext_getNativeIndex_nid_postfix(text) == 0 && it.position == 13, "no read on open");
    utext_setNativeIndex_nid_postfix(text, 0x100000005LL);
    Require(utext_getNativeIndex_nid_postfix(text) == 5 && utext_current32_nid_postfix(text) == units[5],
            "ICU character iterators narrow the index before clipping");
    it.failUnit = 23;
    bool refillFailed = false;
    try {
        utext_setNativeIndex_nid_postfix(text, 21);
    } catch (const std::runtime_error&) {
        refillFailed = true;
    }
    it.failUnit = -1;
    Require(refillFailed && text->chunkNativeStart == 0 && text->chunkOffset == 5 && text->chunkLength == 16,
            "a failed refill keeps the previous chunk and offset");
    Require(utext_current32_nid_postfix(text) == units[5], "a partial refill does not overwrite the current unit");
    Require(utext_next32From_nid_postfix(text, 21) == units[21], "a failed refill can be retried");
    Require(utext_next32From_nid_postfix(text, 15) == 0x1f600, "forwards across the chunk boundary");
    Require(utext_previous32_nid_postfix(text) == 0x1f600, "backwards across the boundary");
    Require(utext_getNativeIndex_nid_postfix(text) == 15, "position after backwards step");
    char16_t out[4]{0, 0, 0, 0xfc};
    Require(utext_extract_nid_postfix(text, 16, 18, out, 1, &status) == 3 && status == 15, "short extraction");
    Require(out[0] == 0 && utext_getNativeIndex_nid_postfix(text) == 15, "no split output");
    status = 0;
    Require(utext_extract_nid_postfix(text, 16, 18, out, 4, &status) == 3 && status == 0, "aligned extraction");
    Require(out[0] == 0xd83d && out[1] == 0xde00 && out[2] == units[17] && !out[3], "extracted units");
    Require(!utext_clone_nid_postfix(Prepare(other), text, 1, 0, &status) && status == 16, "deep clone refused");
    status = 0;
    it.reject = true;
    Require(!utext_clone_nid_postfix(Prepare(other), text, 0, 0, &status) && status == 7, "refused iterator clone");
    status = 0;
    it.reject = false;
    auto* bad = Prepare(other);
    std::memset(other, 0, 4);
    utext_clone_nid_postfix(bad, text, 0, 0, &status);
    Require(status == 1 && !clones, "release the iterator if setup rejects the destination");
    status = 0;
    it.throwAfterClone = true;
    bool threw = false;
    try {
        utext_clone_nid_postfix(Prepare(other), text, 0, 0, &status);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && !clones, "release the iterator after a failed seek");
    char16_t existing[] = u"old";
    auto* destination = utext_openUChars_nid_postfix(nullptr, existing, 3, &status);
    Require(destination && status == 0, "allocate a reusable handle");
    tracked = destination;
    released = false;
    threw = false;
    try {
        utext_clone_nid_postfix(destination, text, 0, 0, &status);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && !clones && !released, "keep the supplied heap handle after a failed clone seek");
    it.throwAfterClone = false;
    denyAllocation = true;
    auto* unallocated = utext_clone_nid_postfix(destination, text, 0, 0, &status);
    denyAllocation = false;
    Require(unallocated == destination && status == 7 && !clones && !released, "keep the old handle if clone storage fails");
    status = 0;
    Require(utext_current32_nid_postfix(destination) == u'o', "failed clone preserves the previous view");
    denyAllocation = true;
    auto* refused = utext_openCharacterIterator_nid_postfix(destination, &it, &status);
    denyAllocation = false;
    Require(refused == destination && status == 7 && !released, "report allocation failure on reuse");
    status = 0;
    Require(utext_current32_nid_postfix(destination) == u'o', "failed replacement preserves the previous view");
    Require(utext_close(destination) == nullptr && released, "failed replacement leaves the destination closeable");
    it.failPoint = 2;
    char16_t untouched[4]{0xa1, 0xb2, 0xc3, 0xd4};
    threw = false;
    try {
        utext_extract_nid_postfix(text, 0, 3, untouched, 4, &status);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    it.failPoint = -1;
    Require(threw && untouched[0] == 0xa1 && untouched[1] == 0xb2 && untouched[2] == 0xc3 && untouched[3] == 0xd4,
            "do not publish a partial prefix on a guest exception");
    auto* copy = utext_clone_nid_postfix(Prepare(other), text, 0, 0, &status);
    Require(copy && clones == 1 && status == 0, "clone owns its iterator");
    Require(utext_getNativeIndex_nid_postfix(copy) == 18 && utext_next32From_nid_postfix(copy, 33) == units[33], "clone position");
    Require(utext_next32_nid_postfix(copy) == -1 && utext_getNativeIndex_nid_postfix(text) == 18, "independent cursors");
    utext_close(text);
    Require(clones == 1 && utext_previous32_nid_postfix(copy) == units[33], "source close leaves clone valid");
    Require(utext_clone_nid_postfix(copy, copy, 0, 0, &status) == copy && clones == 1, "replace an owned iterator");
    Require(utext_next32_nid_postfix(copy) == units[0], "replacement reopens at the start");
    utext_close(copy);
    Require(clones == 0, "clone closed once");
}

template<class TCall>
void RequireGuestFault(TCall call, const char* name) {
    errno = 71;
    try {
        call();
    } catch (const GuestFaultError& error) {
        Require(std::string(error.what()).find(name) != std::string::npos, std::string(name) + " fault names the export");
        Require(errno == 71, std::string(name) + " fault preserves errno");
        return;
    }
    Require(false, std::string(name) + " accepted an unreadable or unwritable status");
}

void GuestStatusPointers() {
    const char16_t units[] = {0x0041, 0};
    const char bytes[] = "A";
    alignas(16) std::uint8_t storage[StructSize];
    alignas(16) std::uint8_t cloneStorage[StructSize];
    alignas(8) unsigned char unicode[64]{};
    const std::int16_t flags = static_cast<std::int16_t>((1 << 5) | 2);
    std::memcpy(unicode + 8, &flags, sizeof(flags));
    const char16_t letter = 0x0041;
    std::memcpy(unicode + 10, &letter, sizeof(letter));
    std::int32_t status = ZeroError;
    UText* text = utext_openUChars_nid_postfix(Prepare(storage), units, 1, &status);
    Require(text != nullptr && status == ZeroError, "open UChars for status guards");
    Require(utext_setup_nid_postfix(Prepare(cloneStorage), 0, &status) != nullptr && status == ZeroError, "setup with a mapped status");
    status = ZeroError;
    Require(utext_openUTF8_nid_postfix(Prepare(cloneStorage), bytes, 1, &status) != nullptr && status == ZeroError, "open UTF-8 with a mapped status");
    status = ZeroError;
    char16_t extracted[4]{};
    Require(utext_extract_nid_postfix(text, 0, 1, extracted, 4, &status) == 1 && status == ZeroError, "extract with a mapped status");
    status = ZeroError;
    Require(utext_clone_nid_postfix(Prepare(cloneStorage), text, 0, 0, &status) != nullptr && status == ZeroError, "clone with a mapped status");
    status = ZeroError;
    Require(utext_replace_nid_postfix(text, 0, 1, units, 1, &status) == 0 && status == NoWritePermission, "replace with a mapped status");
    status = ZeroError;
    utext_copy_nid_postfix(text, 0, 1, 0, 0, &status);
    Require(status == NoWritePermission, "copy with a mapped status");
    status = ZeroError;
    Require(utext_openConstUnicodeString_nid_postfix(Prepare(cloneStorage), unicode, &status) != nullptr && status == ZeroError,
            "open UnicodeString with a mapped status");

    status = IllegalArgument;
    Require(utext_setup_nid_postfix(text, 0, &status) == text && status == IllegalArgument, "failed setup keeps the incoming status");
    Require(utext_openUTF8_nid_postfix(text, bytes, 1, &status) == nullptr && status == IllegalArgument, "failed UTF-8 open keeps the incoming status");
    Require(utext_openUChars_nid_postfix(text, units, 1, &status) == nullptr && status == IllegalArgument, "failed UChars open keeps the incoming status");
    Require(utext_clone_nid_postfix(Prepare(cloneStorage), text, 0, 0, &status) == reinterpret_cast<UText*>(cloneStorage) && status == IllegalArgument,
            "failed clone keeps the incoming status");
    Require(utext_extract_nid_postfix(text, 0, 1, extracted, 4, &status) == 0 && status == IllegalArgument, "failed extract keeps the incoming status");
    Require(utext_replace_nid_postfix(text, 0, 1, units, 1, &status) == 0 && status == IllegalArgument, "failed replace keeps the incoming status");
    utext_copy_nid_postfix(text, 0, 1, 0, 0, &status);
    Require(status == IllegalArgument, "failed copy keeps the incoming status");
    Require(utext_setup_nid_postfix(text, 0, nullptr) == text, "setup with a null status");
    Require(utext_openUTF8_nid_postfix(text, bytes, 1, nullptr) == nullptr, "UTF-8 open with a null status");
    Require(utext_openUChars_nid_postfix(text, units, 1, nullptr) == nullptr, "UChars open with a null status");
    Require(utext_clone_nid_postfix(Prepare(cloneStorage), text, 0, 0, nullptr) == reinterpret_cast<UText*>(cloneStorage), "clone with a null status");
    Require(utext_extract_nid_postfix(text, 0, 1, extracted, 4, nullptr) == 0, "extract with a null status");
    Require(utext_replace_nid_postfix(text, 0, 1, units, 1, nullptr) == 0, "replace with a null status");
    utext_copy_nid_postfix(text, 0, 1, 0, 0, nullptr);

    auto* unmapped = reinterpret_cast<std::int32_t*>(static_cast<std::uintptr_t>(16));
    RequireGuestFault([&] { utext_setup_nid_postfix(text, 0, unmapped); }, "utext_setup_nid_postfix");
    RequireGuestFault([&] { utext_openUTF8_nid_postfix(text, bytes, 1, unmapped); }, "utext_openUTF8_nid_postfix");
    RequireGuestFault([&] { utext_openUChars_nid_postfix(text, units, 1, unmapped); }, "utext_openUChars_nid_postfix");
    RequireGuestFault([&] { utext_clone_nid_postfix(Prepare(cloneStorage), text, 0, 0, unmapped); }, "utext_clone_nid_postfix");
    RequireGuestFault([&] { utext_extract_nid_postfix(text, 0, 1, extracted, 4, unmapped); }, "utext_extract_nid_postfix");
    RequireGuestFault([&] { utext_replace_nid_postfix(text, 0, 1, units, 1, unmapped); }, "utext_replace_nid_postfix");
    RequireGuestFault([&] { utext_copy_nid_postfix(text, 0, 1, 0, 0, unmapped); }, "utext_copy_nid_postfix");
    RequireGuestFault([&] { utext_openConstUnicodeString_nid_postfix(Prepare(cloneStorage), unicode, unmapped); },
                      "utext_openConstUnicodeString_nid_postfix");

    GuardedBuffer readOnlyFailure;
    auto* failed = readOnlyFailure.At<std::int32_t>(1);
    *failed = IllegalArgument;
    const std::int32_t keptFailure = *failed;
    readOnlyFailure.ReadOnly();
    Require(utext_setup_nid_postfix(text, 0, failed) == text && *failed == keptFailure, "read-only failing setup status");
    Require(utext_openUTF8_nid_postfix(text, bytes, 1, failed) == nullptr && *failed == keptFailure, "read-only failing UTF-8 status");
    Require(utext_openUChars_nid_postfix(text, units, 1, failed) == nullptr && *failed == keptFailure, "read-only failing UChars status");
    Require(utext_extract_nid_postfix(text, 0, 1, extracted, 4, failed) == 0 && *failed == keptFailure, "read-only failing extract status");
    Require(utext_replace_nid_postfix(text, 0, 1, units, 1, failed) == 0 && *failed == keptFailure, "read-only failing replace status");
    utext_copy_nid_postfix(text, 0, 1, 0, 0, failed);
    Require(*failed == keptFailure, "read-only failing copy status");
    Require(utext_clone_nid_postfix(Prepare(cloneStorage), text, 0, 0, failed) == reinterpret_cast<UText*>(cloneStorage) && *failed == keptFailure,
            "read-only failing clone status");
    Require(utext_openConstUnicodeString_nid_postfix(Prepare(cloneStorage), unicode, failed) != nullptr && *failed == keptFailure,
            "read-only failing UnicodeString status");

    GuardedBuffer readOnlySuccess;
    auto* success = readOnlySuccess.At<std::int32_t>(1);
    *success = ZeroError;
    readOnlySuccess.ReadOnly();
    RequireGuestFault([&] { utext_replace_nid_postfix(text, 0, 1, units, 1, success); }, "utext_replace_nid_postfix");
    RequireGuestFault([&] { utext_copy_nid_postfix(text, 0, 1, 0, 0, success); }, "utext_copy_nid_postfix");
    Require(*success == ZeroError, "rejected status writes leave the success code intact");
    alignas(16) std::uint8_t badStorage[StructSize]{};
    RequireGuestFault([&] { utext_setup_nid_postfix(reinterpret_cast<UText*>(badStorage), 0, success); }, "utext_setup_nid_postfix");
    Require(*success == ZeroError, "rejected setup status write leaves the success code intact");
    RequireGuestFault([&] { utext_openUChars_nid_postfix(text, nullptr, 1, success); }, "utext_openUChars_nid_postfix");
    Require(*success == ZeroError, "rejected UChars status write leaves the success code intact");

    GuardedBuffer straddling;
    auto* split = reinterpret_cast<std::int32_t*>(straddling.At<unsigned char>(1));
    const std::int32_t incoming = ZeroError;
    std::memcpy(split, &incoming, 1);
    unsigned char prefix = 0;
    std::memcpy(&prefix, split, 1);
    RequireGuestFault([&] { utext_setup_nid_postfix(text, 0, split); }, "utext_setup_nid_postfix");
    RequireGuestFault([&] { utext_openUTF8_nid_postfix(text, bytes, 1, split); }, "utext_openUTF8_nid_postfix");
    RequireGuestFault([&] { utext_openUChars_nid_postfix(text, units, 1, split); }, "utext_openUChars_nid_postfix");
    RequireGuestFault([&] { utext_clone_nid_postfix(Prepare(cloneStorage), text, 0, 0, split); }, "utext_clone_nid_postfix");
    RequireGuestFault([&] { utext_extract_nid_postfix(text, 0, 1, extracted, 4, split); }, "utext_extract_nid_postfix");
    RequireGuestFault([&] { utext_replace_nid_postfix(text, 0, 1, units, 1, split); }, "utext_replace_nid_postfix");
    RequireGuestFault([&] { utext_copy_nid_postfix(text, 0, 1, 0, 0, split); }, "utext_copy_nid_postfix");
    RequireGuestFault([&] { utext_openConstUnicodeString_nid_postfix(Prepare(cloneStorage), unicode, split); },
                      "utext_openConstUnicodeString_nid_postfix");
    unsigned char observed = 0;
    std::memcpy(&observed, split, 1);
    Require(observed == prefix, "straddling status writes leave the mapped prefix intact");

    utext_close(text);
}

void NestedStatusFaults() {
    const char16_t units[] = {0x0041, 0x0042, 0x0043, 0x0044, 0};
    alignas(16) std::uint8_t storage[StructSize];
    std::int32_t status = ZeroError;
    UText* text = utext_openUChars_nid_postfix(Prepare(storage), units, 4, &status);
    Require(text != nullptr && status == ZeroError, "open UChars for nested status faults");

    GuardedBuffer readOnlySuccess;
    auto* success = readOnlySuccess.At<std::int32_t>(1);
    *success = ZeroError;
    readOnlySuccess.ReadOnly();
    char16_t tight[2]{};
    RequireGuestFault([&] { utext_extract_nid_postfix(text, 0, 4, tight, 2, success); }, "utext_extract_nid_postfix");
    Require(*success == ZeroError, "a rejected extract termination leaves the status intact");

    alignas(16) std::uint8_t badStorage[StructSize]{};
    RequireGuestFault([&] { utext_openUChars_nid_postfix(reinterpret_cast<UText*>(badStorage), units, 4, success); },
                      "utext_openUChars_nid_postfix");
    Require(*success == ZeroError, "a nested open setup fault leaves the status intact");

    const std::int32_t beforeClone = liveBlocks;
    RequireGuestFault([&] { utext_clone_nid_postfix(reinterpret_cast<UText*>(badStorage), text, 1, 0, success); },
                      "utext_clone_nid_postfix");
    Require(liveBlocks == beforeClone, "a deep clone releases its copy when setup faults");
    Require(*success == ZeroError, "a nested clone setup fault leaves the status intact");

    utext_close(text);
}

}

int main() {
    std::int32_t memoryStatus = ZeroError;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &memoryStatus);
    Require(memoryStatus == ZeroError, "u_setMemoryFunctions failed");
    CheckSetup();
    CheckUtf8ExtractAfterOpen();
    CheckUtf8OwnerLifetime();
    CheckFailedUtf8Clone();
    CheckUtf8Owner();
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
    IteratorText();
    GuestStatusPointers();
    NestedStatusFaults();
    {
        alignas(16) std::uint8_t unicodeStorage[StructSize];
        std::int32_t openStatus = ZeroError;
        const auto* const badUnicode = reinterpret_cast<const void*>(std::uintptr_t{0x10});
        RequireGuestFault([&] { utext_openConstUnicodeString_nid_postfix(Prepare(unicodeStorage), badUnicode, &openStatus); },
            "utext_openConstUnicodeString_nid_postfix");
        alignas(16) std::uint8_t validUnicode[64]{};
        constexpr std::int16_t inlineTwoUnits = (2 << 5) | 2;
        std::memcpy(validUnicode + 8, &inlineTwoUnits, sizeof(inlineTwoUnits));
        validUnicode[10] = 'a';
        validUnicode[12] = 'b';
        openStatus = ZeroError;
        UText* const opened = utext_openConstUnicodeString_nid_postfix(Prepare(unicodeStorage), validUnicode, &openStatus);
        Require(opened && openStatus == ZeroError, "valid UnicodeString open failed");
        opened->context = const_cast<void*>(badUnicode);
        RequireGuestFault([&] { utext_nativeLength_nid_postfix(opened); }, "utext_nativeLength_nid_postfix");
        char16_t out[4]{};
        std::int32_t extractStatus = ZeroError;
        RequireGuestFault([&] { utext_extract_nid_postfix(opened, 0, 1, out, 4, &extractStatus); },
            "utext_extract_nid_postfix");
        utext_close(opened);
    }
    return 0;
}
