#include "GuardedBuffer.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <vector>

namespace {

constexpr std::int32_t Success = 0;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t IndexOutOfBounds = 8;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t NoWritePermission = 30;
constexpr std::int32_t NotTerminated = -124;
constexpr std::uint32_t Magic = 0x345ad82c;
constexpr std::int32_t StableChunks = 1 << 2;
constexpr std::int32_t OwnsText = 1 << 5;
constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t BufferIsReadonly = 8;

struct GuestString {
    alignas(8) unsigned char bytes[64];
};

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "ICU text providers: %s\n", message);
    std::abort();
}

template <class F>
bool Throws(F call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void* APS5_VABI Allocate(const void*, std::size_t size) { return std::malloc(size); }
void* APS5_VABI Reallocate(const void*, void* memory, std::size_t size) { return std::realloc(memory, size); }
void APS5_VABI Release(const void*, void* memory) { std::free(memory); }

template <typename T>
void Store(GuestString& string, std::size_t offset, T value) {
    std::memcpy(string.bytes + offset, &value, sizeof(value));
}

GuestString StackString(const char16_t* units, std::int32_t length) {
    GuestString string{};
    Store(string, 8, static_cast<std::int16_t>(UsingStackBuffer | (length << 5)));
    std::memcpy(string.bytes + 10, units, static_cast<std::size_t>(length) * sizeof(char16_t));
    return string;
}

GuestString AliasString(const char16_t* units, std::int32_t length) {
    GuestString string{};
    if (length <= 0x3ff) {
        Store(string, 8, static_cast<std::int16_t>(BufferIsReadonly | (length << 5)));
    } else {
        Store(string, 8, static_cast<std::int16_t>(BufferIsReadonly | static_cast<std::int16_t>(0xffe0)));
        Store(string, 12, length);
    }
    Store(string, 16, length);
    Store(string, 24, units);
    return string;
}

GuestString BogusString() {
    GuestString string{};
    Store(string, 8, IsBogus);
    return string;
}

UText Initializer() {
    UText text{};
    text.magic = Magic;
    text.sizeOfStruct = sizeof(UText);
    return text;
}

std::vector<std::int32_t> Points(UText* text) {
    std::vector<std::int32_t> points;
    utext_setNativeIndex_nid_postfix(text, 0);
    for (auto point = utext_next32_nid_postfix(text); point != -1; point = utext_next32_nid_postfix(text)) {
        points.push_back(point);
    }
    return points;
}

void ChunkEnd() {
    const char16_t units[] = {u'a', u'b', 0};
    std::int32_t status = Success;
    UText* empty = utext_openUChars_nid_postfix(nullptr, nullptr, 0, &status);
    Require(status == Success && empty->pFuncs->mapOffsetToNative == nullptr, "empty UChars text");
    Require(utext_getNativeIndex_nid_postfix(empty) == 0, "empty UChars index");
    Require(utext_equals_nid_postfix(empty, empty), "empty UChars equals itself");
    Require(utext_close(empty) == nullptr, "close empty UChars");

    UText* chars = utext_openUChars_nid_postfix(nullptr, units, 2, &status);
    Require(status == Success && (Points(chars) == std::vector<std::int32_t>{u'a', u'b'}), "UChars iteration to the end");
    Require(chars->chunkOffset == 2 && chars->nativeIndexingLimit == 2, "UChars chunk end");
    Require(utext_getNativeIndex_nid_postfix(chars) == 2, "UChars index at the chunk end");
    Require(utext_equals_nid_postfix(chars, chars), "UChars equals itself at the chunk end");
    UText* charsClone = utext_clone_nid_postfix(nullptr, chars, 0, 0, &status);
    Require(status == Success && utext_equals_nid_postfix(chars, charsClone), "UChars clone at the chunk end");
    Require(utext_close(charsClone) == nullptr && utext_close(chars) == nullptr, "close UChars");

    const GuestString emptyString = StackString(units, 0);
    UText* emptyText = utext_openConstUnicodeString_nid_postfix(nullptr, &emptyString, &status);
    Require(status == Success && emptyText->pFuncs->mapOffsetToNative == nullptr, "empty UnicodeString text");
    Require(utext_getNativeIndex_nid_postfix(emptyText) == 0, "empty UnicodeString index");
    Require(utext_equals_nid_postfix(emptyText, emptyText), "empty UnicodeString equals itself");
    Require(utext_next32_nid_postfix(emptyText) == -1, "empty UnicodeString has no code point");
    Require(utext_next32From_nid_postfix(emptyText, -1) == -1, "empty UnicodeString next from before the start");
    Require(emptyText->chunkOffset == 0, "empty UnicodeString pins a negative index");
    Require(utext_previous32From_nid_postfix(emptyText, 1) == -1, "empty UnicodeString previous from past the end");
    Require(emptyText->chunkOffset == 0, "empty UnicodeString pins an index past the end");
    utext_setNativeIndex_nid_postfix(emptyText, 5);
    Require(utext_previous32_nid_postfix(emptyText) == -1, "empty UnicodeString previous after a pinned index");
    Require(utext_close(emptyText) == nullptr, "close empty UnicodeString");

    const GuestString nullAlias = AliasString(nullptr, 0);
    UText* nullAliasText = utext_openConstUnicodeString_nid_postfix(nullptr, &nullAlias, &status);
    Require(status == Success && nullAliasText->chunkContents == nullptr, "empty alias without an array");
    Require(utext_next32From_nid_postfix(nullAliasText, -1) == -1, "empty alias next from before the start");
    Require(utext_previous32From_nid_postfix(nullAliasText, 3) == -1, "empty alias previous from past the end");
    Require(utext_close(nullAliasText) == nullptr, "close empty alias");

    const GuestString string = StackString(units, 2);
    UText* unicode = utext_openConstUnicodeString_nid_postfix(nullptr, &string, &status);
    Require(status == Success && (Points(unicode) == std::vector<std::int32_t>{u'a', u'b'}), "UnicodeString iteration to the end");
    Require(unicode->chunkOffset == 2 && unicode->nativeIndexingLimit == 2, "UnicodeString chunk end");
    Require(utext_getNativeIndex_nid_postfix(unicode) == 2, "UnicodeString index at the chunk end");
    Require(utext_equals_nid_postfix(unicode, unicode), "UnicodeString equals itself at the chunk end");
    UText* unicodeClone = utext_clone_nid_postfix(nullptr, unicode, 0, 0, &status);
    Require(status == Success && utext_equals_nid_postfix(unicode, unicodeClone), "UnicodeString clone at the chunk end");
    Require(utext_close(unicodeClone) == nullptr && utext_close(unicode) == nullptr, "close UnicodeString");
}

void UnicodeStrings() {
    const char16_t units[] = {u'a', 0xd83d, 0xde00, u'b', u'c'};
    const GuestString string = StackString(units, 5);
    std::int32_t status = Success;
    UText* text = utext_openConstUnicodeString_nid_postfix(nullptr, &string, &status);
    Require(status == Success && text->context == &string && text->providerProperties == StableChunks, "open const UnicodeString");
    Require(text->chunkContents == reinterpret_cast<const char16_t*>(string.bytes + 10), "stack buffer chunk");
    Require(text->chunkLength == 5 && text->chunkNativeLimit == 5 && text->nativeIndexingLimit == 5, "UnicodeString chunk");
    Require(utext_nativeLength_nid_postfix(text) == 5 && !utext_isWritable_nid_postfix(text), "UnicodeString length and properties");
    Require(!utext_isLengthExpensive_nid_postfix(text), "UnicodeString length is not expensive");
    Require((Points(text) == std::vector<std::int32_t>{u'a', 0x1f600, u'b', u'c'}), "UnicodeString iteration");
    Require(utext_char32At_nid_postfix(text, 2) == 0x1f600 && utext_getNativeIndex_nid_postfix(text) == 1, "index snaps to a code point start");

    char16_t buffer[8]{};
    status = Success;
    Require(utext_extract_nid_postfix(text, 2, 4, buffer, 8, &status) == 3 && status == Success, "extract snaps both ends");
    Require(buffer[0] == 0xd83d && buffer[2] == u'b' && buffer[3] == 0 && text->chunkOffset == 4, "extract units and index");
    status = Success;
    Require(utext_extract_nid_postfix(text, 0, 9, buffer, 2, &status) == 5 && status == BufferOverflow, "extract trims to the capacity");
    Require(buffer[1] == 0xd83d && text->chunkOffset == 2, "trimmed extract units and index");
    status = Success;
    Require(utext_extract_nid_postfix(text, -1, 2, buffer, 8, &status) == 0 && status == IndexOutOfBounds, "extract negative start");
    status = Success;
    Require(utext_extract_nid_postfix(text, 3, 1, buffer, 8, &status) == 0 && status == IndexOutOfBounds, "extract reversed range");
    status = Success;
    Require(utext_extract_nid_postfix(text, 0, 9, nullptr, 0, &status) == 5 && status == BufferOverflow, "preflight extract counts the units");
    Require(text->chunkOffset == 0, "preflight extract leaves the index at the start");
    status = Success;
    Require(utext_extract_nid_postfix(text, 2, 2, nullptr, 0, &status) == 0 && status == NotTerminated, "empty preflight extract");
    Require(text->chunkOffset == 1, "empty preflight extract snaps the index");
    status = Success;
    Require(utext_extract_nid_postfix(text, 0, 1, nullptr, 1, &status) == 1 && status == IllegalArgument, "null buffer keeps counting");
    status = Success;
    Require(utext_replace_nid_postfix(text, 0, 1, u"z", 1, &status) == 0 && status == NoWritePermission, "const UnicodeString is not writable");
    status = Success;
    utext_copy_nid_postfix(text, 0, 1, 5, 0, &status);
    Require(status == NoWritePermission, "const UnicodeString cannot copy");

    status = Success;
    UText* shallow = utext_clone_nid_postfix(nullptr, text, 0, 0, &status);
    Require(status == Success && shallow->context == &string && !(shallow->providerProperties & OwnsText), "shallow clone shares the string");
    Require(shallow->chunkContents == text->chunkContents && !utext_isWritable_nid_postfix(shallow), "shallow clone chunk");
    Require((Points(shallow) == std::vector<std::int32_t>{u'a', 0x1f600, u'b', u'c'}), "shallow clone reads the source");
    Require(utext_close(shallow) == nullptr, "close the shallow clone");
    Require((Points(text) == std::vector<std::int32_t>{u'a', 0x1f600, u'b', u'c'}), "closing a shallow clone keeps the string");

    UText target = Initializer();
    status = Success;
    Require(Throws([&] { utext_clone_nid_postfix(&target, text, 1, 0, &status); }), "deep clone throws");
    status = IndexOutOfBounds;
    Require(utext_clone_nid_postfix(&target, text, 1, 0, &status) == &target && status == IndexOutOfBounds, "deep clone keeps a failure");

    std::vector<char16_t> longUnits(1100, u'x');
    longUnits[1098] = 0xd800;
    longUnits[1099] = 0xdc00;
    const GuestString alias = AliasString(longUnits.data(), 1100);
    status = Success;
    Require(utext_openConstUnicodeString_nid_postfix(text, &alias, &status) == text && status == Success, "reopen over an aliased string");
    Require(text->chunkContents == longUnits.data() && text->chunkLength == 1100, "aliased string with a long length");
    Require(utext_char32At_nid_postfix(text, 1099) == 0x10000 && utext_getNativeIndex_nid_postfix(text) == 1098, "aliased string pair");
    status = Success;
    Require(utext_extract_nid_postfix(text, 1099, 1100, buffer, 8, &status) == 2 && buffer[0] == 0xd800 && buffer[1] == 0xdc00, "aliased extract");

    const GuestString bogus = BogusString();
    status = Success;
    Require(utext_openConstUnicodeString_nid_postfix(text, &bogus, &status) == text && status == IllegalArgument, "bogus string");
    Require(text->context != &bogus && utext_nativeLength_nid_postfix(text) == 0, "bogus string leaves an empty text");
    status = IndexOutOfBounds;
    Require(utext_openConstUnicodeString_nid_postfix(text, nullptr, &status) == text && status == IndexOutOfBounds, "open keeps a failure");
    status = Success;
    Require(Throws([&] { utext_openConstUnicodeString_nid_postfix(text, nullptr, &status); }), "null UnicodeString");
    Require(Throws([&] { utext_openConstUnicodeString_nid_postfix(text, &string, nullptr); }), "null status");
    Require(utext_close(text) == nullptr, "close the heap text");

    UText stack = Initializer();
    status = Success;
    Require(utext_openConstUnicodeString_nid_postfix(&stack, &string, &status) == &stack && status == Success, "open into a caller UText");
    Require(utext_nativeLength_nid_postfix(&stack) == 5, "caller UText length");
    Require(utext_close(&stack) == &stack, "close a caller UText");
}

template <class F>
void RequireFault(F call, const char* message) {
    errno = 71;
    try {
        call();
    } catch (const GuestFaultError& error) {
        Require(std::strstr(error.what(), "utext_extract_nid_postfix") != nullptr && errno == 71, message);
        return;
    }
    Require(false, message);
}

void InaccessibleExtracts() {
    const char16_t units[] = {u'a', u'b', u'c', u'd'};
    const GuestString string = StackString(units, 4);
    std::int32_t status = Success;
    UText* text = utext_openConstUnicodeString_nid_postfix(nullptr, &string, &status);
    Require(status == Success, "open the text for inaccessible extracts");
    char16_t buffer[8]{};
    RequireFault([&] { utext_extract_nid_postfix(text, 0, 4, reinterpret_cast<char16_t*>(std::uintptr_t{0x10}), 8, &status); }, "extract to an unmapped buffer");
    Require(status == Success, "an unmapped buffer leaves the status");

    GuardedBuffer pages;
    auto* const edge = pages.At<char16_t>(4);
    Require(utext_extract_nid_postfix(text, 0, 4, edge, 4, &status) == 4 && status == NotTerminated, "extract to a buffer before a guard page");
    Require(std::memcmp(edge, units, sizeof(units)) == 0, "extracted units before a guard page");
    status = Success;
    RequireFault([&] { utext_extract_nid_postfix(text, 0, 4, edge + 1, 8, &status); }, "extract into a guard page");

    GuardedBuffer fixed;
    auto* const fixedStatus = fixed.At<std::int32_t>(1);
    *fixedStatus = Success;
    fixed.ReadOnly();
    Require(utext_extract_nid_postfix(text, 0, 4, buffer, 8, fixedStatus) == 4 && buffer[3] == u'd', "an unchanged status is not written");
    RequireFault([&] { utext_extract_nid_postfix(text, 0, 1, nullptr, 1, fixedStatus); }, "a null buffer with a read-only status");
    RequireFault([&] { utext_extract_nid_postfix(text, 3, 1, buffer, 8, fixedStatus); }, "a reversed range with a read-only status");
    Require(*fixedStatus == Success, "a read-only status is unchanged");

    char16_t shared[] = {u'a', u'b', u'c', u'd', u'e', 0, 0};
    const GuestString alias = AliasString(shared, 5);
    status = Success;
    Require(utext_openConstUnicodeString_nid_postfix(text, &alias, &status) == text && status == Success, "open an overlapping string");
    Require(utext_extract_nid_postfix(text, 0, 5, shared + 1, 6, &status) == 5 && status == Success, "extract over the source");
    Require(std::memcmp(shared, u"aabcde", 7 * sizeof(char16_t)) == 0, "an overlapping extract moves the units");
    Require(utext_close(text) == nullptr, "close the text for inaccessible extracts");
}

}

int main() {
    std::int32_t status = Success;
    u_setMemoryFunctions_nid_postfix(nullptr, Allocate, Reallocate, Release, &status);
    Require(status == Success, "memory functions");
    ChunkEnd();
    UnicodeStrings();
    InaccessibleExtracts();
    std::puts("ICU text provider tests passed");
    return 0;
}
