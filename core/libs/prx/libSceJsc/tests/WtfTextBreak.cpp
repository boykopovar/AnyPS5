#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceJsc/libSceJsc.hpp"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

using GuestText = Jsc::WtfAbi::UText;
using GuestTextFuncs = Jsc::WtfAbi::UTextFuncs;
using Jsc::WtfAbi::UTextWithBuffer;

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t MemoryAllocation = 7;
constexpr std::int32_t IndexOutOfBounds = 8;
constexpr std::int32_t BufferOverflow = 15;
constexpr std::int32_t NotTerminated = -124;
constexpr std::int32_t Open = Jsc::WtfAbi::UTextOpen;
constexpr std::int32_t HeapAllocated = Jsc::WtfAbi::UTextHeapAllocated;
constexpr std::int32_t ExtraHeapAllocated = Jsc::WtfAbi::UTextExtraHeapAllocated;

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF text break check failed at line %d\n", line);
        std::abort();
    }
}

template <typename Exception, typename Function>
bool Throws(Function function) {
    try {
        function();
    } catch (const Exception&) {
        return true;
    }
    return false;
}

GuestText Initializer() {
    GuestText text{};
    text.magic = Jsc::WtfAbi::UTextMagic;
    text.sizeOfStruct = static_cast<std::int32_t>(sizeof(GuestText));
    return text;
}

void PrepareBuffer(UTextWithBuffer& text) {
    text.text = Initializer();
    for (auto& unit : text.buffer) unit = 0xaaaa;
    text.text.extraSize = sizeof(text.buffer);
    text.text.pExtra = text.buffer;
}

GuestText* Open8(UTextWithBuffer* text, const std::string& string, std::int32_t& status) {
    return _ZN3WTF23openLatin1UTextProviderEPNS_15UTextWithBufferEPKhjP10UErrorCode(
        text, reinterpret_cast<const std::uint8_t*>(string.data()), static_cast<unsigned>(string.size()), &status);
}

std::u16string Widen(const std::string& string) {
    std::u16string result;
    for (const char character : string) result.push_back(static_cast<unsigned char>(character));
    return result;
}

std::u16string Chunk(const GuestText* text) {
    return std::u16string(text->chunkContents, static_cast<std::size_t>(text->chunkLength));
}

std::vector<std::pair<void*, std::size_t>> allocations;
std::vector<void*> releases;
bool failAllocations = false;

void* APS5_VABI RecordAllocate(const void*, std::size_t size) {
    if (failAllocations) return nullptr;
    void* memory = std::malloc(size);
    allocations.emplace_back(memory, size);
    return memory;
}

void* APS5_VABI RecordReallocate(const void*, void* memory, std::size_t size) {
    return std::realloc(memory, size);
}

void APS5_VABI RecordRelease(const void*, void* memory) {
    releases.push_back(memory);
    std::free(memory);
}

int foreignCloses = 0;
GuestText* foreignClosed = nullptr;

void APS5_VABI ForeignClose(GuestText* text) {
    ++foreignCloses;
    foreignClosed = text;
}

int allocatorContext = 0;

void InstallAllocator() {
    std::int32_t status = 0;
    u_cleanup_nid_postfix();
    u_setMemoryFunctions_nid_postfix(&allocatorContext, RecordAllocate, RecordReallocate, RecordRelease, &status);
    Check(status == 0, __LINE__);
}

void TestOpenWithInlineBuffer() {
    const std::string string = "The quick brown fox jumps \xe9t\xe9 over the lazy dog \xff!";
    const std::u16string wide = Widen(string);
    const auto length = static_cast<std::int64_t>(string.size());
    UTextWithBuffer storage{};
    PrepareBuffer(storage);
    std::int32_t status = 0;
    GuestText* text = Open8(&storage, string, status);
    Check(text == &storage.text && status == 0, __LINE__);
    Check(text->magic == Jsc::WtfAbi::UTextMagic && text->flags == Open && text->sizeOfStruct == 144, __LINE__);
    Check(text->extraSize == 32 && text->pExtra == storage.buffer && text->chunkContents == storage.buffer, __LINE__);
    Check(text->context == string.data() && text->a == length && text->b == 0 && text->c == 0, __LINE__);
    Check(text->chunkNativeStart == 0 && text->chunkNativeLimit == 0 && text->chunkLength == 0 && text->nativeIndexingLimit == 0, __LINE__);
    for (const char16_t unit : storage.buffer) Check(unit == 0, __LINE__);

    const GuestTextFuncs* functions = text->pFuncs;
    Check(functions->tableSize == 112 && functions->replace == nullptr && functions->copy == nullptr, __LINE__);
    Check(functions->spare1 == nullptr && functions->spare2 == nullptr && functions->spare3 == nullptr, __LINE__);
    Check(functions->nativeLength(text) == length, __LINE__);

    std::u16string forward;
    std::int64_t index = 0;
    while (functions->access(text, index, 1)) {
        Check(text->chunkNativeStart == index && text->chunkOffset == 0, __LINE__);
        Check(text->chunkLength == text->nativeIndexingLimit && text->chunkLength <= 16 && text->chunkLength > 0, __LINE__);
        Check(text->chunkNativeLimit == text->chunkNativeStart + text->chunkLength, __LINE__);
        Check(functions->mapOffsetToNative(text) == index, __LINE__);
        forward += Chunk(text);
        index = text->chunkNativeLimit;
    }
    Check(forward == wide, __LINE__);
    Check(text->chunkNativeLimit == length && text->chunkOffset == static_cast<std::int32_t>(length - text->chunkNativeStart), __LINE__);
    Check(!functions->access(text, length + 3, 1) && text->chunkOffset == static_cast<std::int32_t>(length + 3 - text->chunkNativeStart), __LINE__);

    Check(functions->access(text, 5, 1), __LINE__);
    Check(text->chunkNativeStart == 5 && text->chunkNativeLimit == 21 && Chunk(text) == wide.substr(5, 16), __LINE__);
    storage.buffer[0] = u'#';
    Check(functions->access(text, 9, 1) && text->chunkOffset == 4 && storage.buffer[0] == u'#', __LINE__);
    Check(functions->mapOffsetToNative(text) == 9, __LINE__);
    Check(functions->access(text, 21, 0) && text->chunkOffset == 16 && storage.buffer[0] == u'#', __LINE__);
    Check(functions->mapNativeIndexToUTF16(text, 7) == 7, __LINE__);

    std::u16string backward;
    index = length;
    while (functions->access(text, index, 0)) {
        Check(text->chunkNativeLimit == index && text->chunkOffset == text->chunkLength, __LINE__);
        Check(text->chunkNativeStart == (index > 16 ? index - 16 : 0), __LINE__);
        backward = Chunk(text) + backward;
        index = text->chunkNativeStart;
    }
    Check(backward == wide && index == 0 && text->chunkOffset == 0, __LINE__);
    Check(functions->access(text, 3, 0) && text->chunkNativeStart == 0 && text->chunkNativeLimit == 3 && text->chunkOffset == 3, __LINE__);
    Check(functions->access(text, length + 4, 0) && text->chunkNativeLimit == length && text->chunkOffset == 20, __LINE__);
    Check(Chunk(text) == wide.substr(wide.size() - 16), __LINE__);

    Check(functions->access(text, 0, 1) && text->chunkNativeLimit == 16, __LINE__);
    Check(Throws<std::runtime_error>([&] { functions->access(text, length + 1, 1); }), __LINE__);
    Check(Throws<std::runtime_error>([&] { functions->access(text, -2, 1); }), __LINE__);
    Check(Throws<std::runtime_error>([&] { functions->access(text, -2, 0); }), __LINE__);

    char16_t output[64];
    std::int32_t extractStatus = 0;
    Check(functions->extract(text, 0, length, output, 64, &extractStatus) == length && extractStatus == 0, __LINE__);
    Check(std::u16string(output) == wide, __LINE__);
    for (auto& unit : output) unit = u'?';
    Check(functions->extract(text, 4, 9, output, 5, &extractStatus) == 5 && extractStatus == NotTerminated, __LINE__);
    Check(std::u16string(output, 6) == wide.substr(4, 5) + u"?", __LINE__);
    Check(functions->extract(text, 4, 9, output, 6, &extractStatus) == 5 && extractStatus == 0 && output[5] == 0, __LINE__);
    Check(functions->extract(text, 26, 1000, output, 3, &extractStatus) == length - 26 && extractStatus == BufferOverflow, __LINE__);
    Check(std::u16string(output, 3) == u"été", __LINE__);
    extractStatus = 0;
    Check(functions->extract(text, 0, length, nullptr, 0, &extractStatus) == length && extractStatus == BufferOverflow, __LINE__);
    extractStatus = 0;
    Check(functions->extract(text, length + 5, length + 9, output, 64, &extractStatus) == 0 && extractStatus == 0, __LINE__);
    Check(functions->extract(text, 0, 1, output, -1, &extractStatus) == 0 && extractStatus == IllegalArgument, __LINE__);
    extractStatus = 0;
    Check(functions->extract(text, 0, 1, nullptr, 4, &extractStatus) == 0 && extractStatus == IllegalArgument, __LINE__);
    extractStatus = 0;
    Check(functions->extract(text, 5, 4, output, 4, &extractStatus) == 0 && extractStatus == IndexOutOfBounds, __LINE__);
    extractStatus = 0;
    Check(functions->extract(text, -1, 4, output, 4, &extractStatus) == 0 && extractStatus == IndexOutOfBounds, __LINE__);
    extractStatus = 0;
    Check(functions->extract(text, 0, std::int64_t{1} << 32, output, 4, &extractStatus) == 0 && extractStatus == IndexOutOfBounds, __LINE__);
    extractStatus = BufferOverflow;
    Check(functions->extract(text, 0, 4, output, 64, &extractStatus) == 0 && extractStatus == BufferOverflow, __LINE__);
    extractStatus = NotTerminated;
    Check(functions->extract(text, 0, 4, output, 64, &extractStatus) == 4 && extractStatus == 0, __LINE__);
    Check(Throws<std::invalid_argument>([&] { functions->extract(text, 0, 4, output, 64, nullptr); }), __LINE__);

    Check(functions->access(text, 20, 1), __LINE__);
    UTextWithBuffer cloneStorage{};
    PrepareBuffer(cloneStorage);
    cloneStorage.text.providerProperties = 3;
    std::int32_t cloneStatus = 0;
    text->providerProperties = 5;
    GuestText* clone = functions->clone(&cloneStorage.text, text, 0, &cloneStatus);
    Check(clone == &cloneStorage.text && cloneStatus == 0 && clone->flags == Open, __LINE__);
    Check(clone->providerProperties == 5 && clone->chunkNativeStart == 20 && clone->chunkNativeLimit == 20, __LINE__);
    Check(clone->nativeIndexingLimit == 20 && clone->chunkOffset == 0 && clone->chunkLength == 0, __LINE__);
    Check(clone->context == string.data() && clone->a == length && clone->pFuncs == functions, __LINE__);
    Check(clone->chunkContents == cloneStorage.buffer, __LINE__);
    for (const char16_t unit : cloneStorage.buffer) Check(unit == 0, __LINE__);
    Check(functions->access(clone, 20, 1) && Chunk(clone) == wide.substr(20, 16), __LINE__);
    cloneStatus = IllegalArgument;
    Check(functions->clone(&cloneStorage.text, text, 0, &cloneStatus) == nullptr && cloneStatus == IllegalArgument, __LINE__);

    auto* closedClone = reinterpret_cast<::UText*>(clone);
    Check(utext_close(closedClone) == closedClone, __LINE__);
    Check(cloneStorage.text.context == nullptr && cloneStorage.text.flags == 0 && cloneStorage.text.pFuncs == nullptr, __LINE__);

    functions->close(text);
    Check(text->context == nullptr && text->flags == Open, __LINE__);
    Check(Throws<std::invalid_argument>([&] { functions->close(nullptr); }), __LINE__);
}

void TestHeapStorage() {
    const std::string string = "line one\nline two";
    InstallAllocator();
    allocations.clear();
    releases.clear();

    UTextWithBuffer storage{};
    storage.text = Initializer();
    std::int32_t status = 0;
    GuestText* text = Open8(&storage, string, status);
    Check(text == &storage.text && status == 0, __LINE__);
    Check(allocations.size() == 1 && allocations[0].second == 32, __LINE__);
    Check(text->flags == (Open | ExtraHeapAllocated) && text->extraSize == 32 && text->pExtra == allocations[0].first, __LINE__);
    Check(text->chunkContents == text->pExtra, __LINE__);
    Check(text->pFuncs->access(text, 0, 1) && Chunk(text) == Widen(string.substr(0, 16)), __LINE__);

    std::int32_t cloneStatus = 0;
    GuestText* clone = text->pFuncs->clone(nullptr, text, 0, &cloneStatus);
    Check(clone != nullptr && cloneStatus == 0 && allocations.size() == 2, __LINE__);
    Check(allocations[1].first == clone && allocations[1].second == 176, __LINE__);
    Check(clone->magic == Jsc::WtfAbi::UTextMagic && clone->sizeOfStruct == 144, __LINE__);
    Check(clone->flags == (Open | HeapAllocated) && clone->extraSize == 32, __LINE__);
    Check(clone->pExtra == reinterpret_cast<std::uint8_t*>(clone) + 144 && clone->chunkContents == clone->pExtra, __LINE__);
    Check(clone->context == string.data() && clone->a == static_cast<std::int64_t>(string.size()), __LINE__);
    Check(clone->pFuncs->access(clone, 4, 1) && Chunk(clone) == Widen(string.substr(4)), __LINE__);
    Check(utext_close(reinterpret_cast<::UText*>(clone)) == nullptr, __LINE__);
    Check(releases.size() == 1 && releases[0] == allocations[1].first, __LINE__);
    Check(Throws<std::invalid_argument>([&] { text->pFuncs->clone(nullptr, nullptr, 0, &cloneStatus); }), __LINE__);
    Check(cloneStatus == 0 && allocations.size() == 2 && releases.size() == 1, __LINE__);

    status = 0;
    Check(Open8(&storage, string.substr(5), status) == text && status == 0 && allocations.size() == 2, __LINE__);
    Check(text->flags == (Open | ExtraHeapAllocated) && text->pExtra == allocations[0].first, __LINE__);

    auto* closed = reinterpret_cast<::UText*>(text);
    Check(utext_close(closed) == closed, __LINE__);
    Check(storage.text.flags == 0 && storage.text.pExtra == nullptr && storage.text.extraSize == 0 && storage.text.context == nullptr, __LINE__);
    Check(releases.size() == 2 && releases[1] == allocations[0].first, __LINE__);

    failAllocations = true;
    storage.text = Initializer();
    status = 0;
    Check(Open8(&storage, string, status) == nullptr && status == MemoryAllocation, __LINE__);
    Check(storage.text.flags == 0 && storage.text.pExtra == nullptr && storage.text.extraSize == 0, __LINE__);
    status = 0;
    UTextWithBuffer source{};
    PrepareBuffer(source);
    Check(Open8(&source, string, status) != nullptr, __LINE__);
    Check(source.text.pFuncs->clone(nullptr, &source.text, 0, &status) == nullptr && status == MemoryAllocation, __LINE__);
    failAllocations = false;
    u_cleanup_nid_postfix();
}

void TestReopenAndErrors() {
    const std::string string = "abc";
    GuestTextFuncs foreign{};
    foreign.tableSize = sizeof(GuestTextFuncs);
    foreign.close = ForeignClose;
    UTextWithBuffer storage{};
    PrepareBuffer(storage);
    storage.text.flags = Open;
    storage.text.pFuncs = &foreign;
    storage.text.privA = 9;
    storage.text.p = &storage;
    std::int32_t status = 0;
    Check(Open8(&storage, string, status) == &storage.text && status == 0, __LINE__);
    Check(foreignCloses == 1 && foreignClosed == &storage.text, __LINE__);
    Check(storage.text.privA == 0 && storage.text.p == nullptr && storage.text.pFuncs != &foreign, __LINE__);

    storage.text.flags = Open;
    storage.text.pFuncs = nullptr;
    Check(Throws<std::invalid_argument>([&] { Open8(&storage, string, status); }), __LINE__);

    UTextWithBuffer untouched{};
    PrepareBuffer(untouched);
    UTextWithBuffer before = untouched;
    status = IllegalArgument;
    Check(Open8(&untouched, string, status) == nullptr && status == IllegalArgument, __LINE__);
    Check(std::memcmp(&before, &untouched, sizeof(before)) == 0, __LINE__);
    status = NotTerminated;
    Check(Open8(&untouched, string, status) == &untouched.text && status == NotTerminated, __LINE__);

    UTextWithBuffer bad{};
    PrepareBuffer(bad);
    bad.text.magic = 0;
    before = bad;
    status = 0;
    Check(Open8(&bad, string, status) == nullptr && status == IllegalArgument, __LINE__);
    Check(std::memcmp(&before, &bad, sizeof(before)) == 0, __LINE__);

    UTextWithBuffer other{};
    PrepareBuffer(other);
    status = 0;
    Check(_ZN3WTF23openLatin1UTextProviderEPNS_15UTextWithBufferEPKhjP10UErrorCode(&other, nullptr, 3, &status) == nullptr, __LINE__);
    Check(status == IllegalArgument && other.text.flags == 0, __LINE__);
    status = 0;
    Check(_ZN3WTF23openLatin1UTextProviderEPNS_15UTextWithBufferEPKhjP10UErrorCode(
              &other, reinterpret_cast<const std::uint8_t*>(string.data()), 0x80000000u, &status) == nullptr, __LINE__);
    Check(status == IllegalArgument && other.text.flags == 0, __LINE__);
    status = 0;
    GuestText* empty = _ZN3WTF23openLatin1UTextProviderEPNS_15UTextWithBufferEPKhjP10UErrorCode(
        &other, reinterpret_cast<const std::uint8_t*>(string.data()), 0, &status);
    Check(empty == &other.text && status == 0 && empty->pFuncs->nativeLength(empty) == 0, __LINE__);
    Check(!empty->pFuncs->access(empty, 0, 1) && !empty->pFuncs->access(empty, 0, 0), __LINE__);

    Check(Throws<std::invalid_argument>([&] {
        _ZN3WTF23openLatin1UTextProviderEPNS_15UTextWithBufferEPKhjP10UErrorCode(
            &other, reinterpret_cast<const std::uint8_t*>(string.data()), 3, nullptr);
    }), __LINE__);
    Check(Throws<std::invalid_argument>([&] {
        status = 0;
        _ZN3WTF23openLatin1UTextProviderEPNS_15UTextWithBufferEPKhjP10UErrorCode(
            nullptr, reinterpret_cast<const std::uint8_t*>(string.data()), 3, &status);
    }), __LINE__);
}

}

int main() {
    TestOpenWithInlineBuffer();
    TestHeapStorage();
    TestReopenAndErrors();
    return 0;
}
