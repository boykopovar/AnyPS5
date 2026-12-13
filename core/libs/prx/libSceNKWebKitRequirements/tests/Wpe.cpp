#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKitRequirements/libSceNKWebKitRequirements.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <type_traits>
#include <unordered_set>
#ifndef _WIN32
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

struct Case {
    std::uint32_t input;
    std::uint32_t expected;
};

constexpr Case KeyCodeToUnicode[] = {
    {0x00000000, 0x00000000},
    {0x0000001f, 0x00000000},
    {0x00000020, 0x00000020},
    {0x00000041, 0x00000041},
    {0x0000007e, 0x0000007e},
    {0x0000007f, 0x00000000},
    {0x0000009f, 0x00000000},
    {0x000000a0, 0x000000a0},
    {0x000000e9, 0x000000e9},
    {0x000000ff, 0x000000ff},
    {0x00000100, 0x00000000},
    {0x000001a1, 0x00000104},
    {0x000001a4, 0x00000000},
    {0x000001ff, 0x000002d9},
    {0x000006c1, 0x00000430},
    {0x00000aa2, 0x00002002},
    {0x000013bc, 0x00000152},
    {0x000020ac, 0x000020ac},
    {0x000020ad, 0x00000000},
    {0x0000ff08, 0x00000008},
    {0x0000ff0d, 0x0000000d},
    {0x0000ff80, 0x00000020},
    {0x0000ffb5, 0x00000035},
    {0x0000ffbd, 0x0000003d},
    {0x0000ffbe, 0x00000000},
    {0x0000ffff, 0x0000007f},
    {0x00010000, 0x00000000},
    {0x0100263a, 0x0000263a},
    {0x01000000, 0x00000000},
    {0x01ffffff, 0x00ffffff},
    {0x02000041, 0x00000000},
    {0x11000041, 0x00000000},
    {0xff000041, 0x00000000},
    {0xffffffff, 0x00000000},
};

constexpr Case UnicodeToKeyCode[] = {
    {0x00000000, 0x01000000},
    {0x00000008, 0x0000ff08},
    {0x00000009, 0x0000ff09},
    {0x0000000a, 0x0000ff0a},
    {0x0000000b, 0x0000ff0b},
    {0x0000000c, 0x0100000c},
    {0x0000000d, 0x0000ff0d},
    {0x0000001b, 0x0000ff1b},
    {0x0000001f, 0x0100001f},
    {0x00000020, 0x00000020},
    {0x00000041, 0x00000041},
    {0x0000007e, 0x0000007e},
    {0x0000007f, 0x0100007f},
    {0x0000009f, 0x0100009f},
    {0x000000a0, 0x000000a0},
    {0x000000e9, 0x000000e9},
    {0x000000ff, 0x000000ff},
    {0x00000100, 0x000003c0},
    {0x00000104, 0x000001a1},
    {0x00000152, 0x000013bc},
    {0x000002d8, 0x000001a2},
    {0x00002002, 0x00000aa2},
    {0x000020ac, 0x000020ac},
    {0x0000263a, 0x0100263a},
    {0x0000318e, 0x00000ef7},
    {0x0000318f, 0x0100318f},
    {0x0000ffff, 0x0100ffff},
    {0x00010000, 0x01010000},
    {0x0010ffff, 0x0110ffff},
    {0x01000041, 0x01000041},
    {0xffffffff, 0xffffffff},
};

template <typename Function>
int Check(const char* name, Function function, const Case* cases, std::size_t count) {
    int failures = 0;
    for (std::size_t index = 0; index < count; ++index) {
        const std::uint32_t actual = function(cases[index].input);
        if (actual != cases[index].expected) {
            std::fprintf(stderr, "%s(0x%08x) returned 0x%08x, expected 0x%08x\n", name,
                static_cast<unsigned>(cases[index].input), static_cast<unsigned>(actual),
                static_cast<unsigned>(cases[index].expected));
            ++failures;
        }
    }
    return failures;
}

std::size_t lastCallocSize = 0;
std::unordered_set<void*> liveAllocations;
std::size_t freeCalls = 0;

static_assert(sizeof(NKWebKit::WpePasteboardStringVector) == 16);
static_assert(offsetof(NKWebKit::WpePasteboardStringVector, strings) == 0);
static_assert(offsetof(NKWebKit::WpePasteboardStringVector, length) == 8);
static_assert(std::is_same_v<decltype(&wpe_pasteboard_string_vector_free), void (APS5_VABI*)(NKWebKit::WpePasteboardStringVector*)>);
static_assert(sizeof(NKWebKit::WpePasteboardStringPair) == 32);
static_assert(offsetof(NKWebKit::WpePasteboardStringPair, type) == 0);
static_assert(offsetof(NKWebKit::WpePasteboardStringPair, string) == 16);
static_assert(sizeof(NKWebKit::WpePasteboardStringMap) == 16);
static_assert(offsetof(NKWebKit::WpePasteboardStringMap, pairs) == 0);
static_assert(offsetof(NKWebKit::WpePasteboardStringMap, length) == 8);
static_assert(sizeof(NKWebKit::WpePasteboardInterface) == 64);
static_assert(offsetof(NKWebKit::WpePasteboardInterface, initialize) == 0);
static_assert(offsetof(NKWebKit::WpePasteboardInterface, getTypes) == 8);
static_assert(offsetof(NKWebKit::WpePasteboardInterface, getString) == 16);
static_assert(offsetof(NKWebKit::WpePasteboardInterface, write) == 24);
static_assert(sizeof(NKWebKit::WpePasteboard) == 16);
static_assert(offsetof(NKWebKit::WpePasteboard, interface) == 0);
static_assert(offsetof(NKWebKit::WpePasteboard, interfaceData) == 8);
static_assert(std::is_same_v<decltype(&wpe_pasteboard_get_singleton), NKWebKit::WpePasteboard* (APS5_VABI*)()>);
static_assert(std::is_same_v<decltype(&wpe_pasteboard_get_types),
                             void (APS5_VABI*)(NKWebKit::WpePasteboard*, NKWebKit::WpePasteboardStringVector*)>);
static_assert(std::is_same_v<decltype(&wpe_pasteboard_get_string),
                             void (APS5_VABI*)(NKWebKit::WpePasteboard*, const char*, NKWebKit::WpePasteboardString*)>);
static_assert(std::is_same_v<decltype(&wpe_pasteboard_write),
                             void (APS5_VABI*)(NKWebKit::WpePasteboard*, NKWebKit::WpePasteboardStringMap*)>);

template <typename TException, typename Callback>
bool ExpectThrowsPreservingErrno(Callback&& callback, int sentinelErrno) {
    errno = sentinelErrno;
    bool threw = false;
    try {
        callback();
    } catch (const TException&) {
        threw = true;
    }
    return threw && errno == sentinelErrno;
}

int CheckPasteboardString() {
    NKWebKit::WpePasteboardString string{};
    char contents[] = {'a', '\0', 'b'};
    constexpr char expected[] = {'a', '\0', 'b'};
    wpe_pasteboard_string_initialize(&string, contents, sizeof(contents));
    char* allocation = string.data;
    contents[0] = 'c';
    wpe_pasteboard_string_initialize(&string, "d", 1);
    const bool preserved = string.data && string.data != contents && string.data == allocation &&
        string.length == sizeof(expected) && std::memcmp(string.data, expected, sizeof(expected)) == 0 &&
        lastCallocSize == sizeof(expected) + 1 && string.data[string.length] == '\0';
    wpe_pasteboard_string_free(&string);
    const bool cleared = !string.data && string.length == 0;
    wpe_pasteboard_string_free(&string);
    wpe_pasteboard_string_initialize(&string, nullptr, 0);
    const bool empty = string.data && string.length == 0 && lastCallocSize == 1 && string.data[0] == '\0';
    wpe_pasteboard_string_free(&string);
    bool rejectedString = false;
    try {
        wpe_pasteboard_string_initialize(nullptr, "a", 1);
    } catch (const std::invalid_argument&) {
        rejectedString = true;
    }
    bool rejectedContents = false;
    try {
        wpe_pasteboard_string_initialize(&string, nullptr, 1);
    } catch (const std::invalid_argument&) {
        rejectedContents = true;
    }
    bool rejectedOversize = false;
    try {
        wpe_pasteboard_string_initialize(&string, "a", std::numeric_limits<std::size_t>::max());
    } catch (const std::bad_alloc&) {
        rejectedOversize = true;
    }
    const bool untouched = !string.data && string.length == 0;
    if (!preserved || !cleared || !empty || !untouched || !rejectedString || !rejectedContents || !rejectedOversize) {
        std::fprintf(stderr, "WPE pasteboard string lifecycle failed.\n");
        return 1;
    }
    return 0;
}

int CheckPasteboardStringVector() {
    constexpr std::uint64_t Count = 3;
    auto* elements = static_cast<NKWebKit::WpePasteboardString*>(std::calloc(Count, sizeof(NKWebKit::WpePasteboardString)));
    if (!elements) return 1;
    liveAllocations.insert(elements);
    wpe_pasteboard_string_initialize(elements, "text/plain", 10);
    wpe_pasteboard_string_initialize(elements + 1, nullptr, 0);
    wpe_pasteboard_string_initialize(elements + 2, "text/html", 9);

    NKWebKit::WpePasteboardStringVector vector{elements, Count};
    errno = 41;
    wpe_pasteboard_string_vector_free(&vector);
    if (vector.strings != nullptr || vector.length != 0 || errno != 41 || !liveAllocations.empty()) {
        std::fprintf(stderr, "WPE pasteboard string vector free failed to clear or free all elements.\n");
        return 1;
    }

    const std::size_t freesBeforeIdempotent = freeCalls;
    wpe_pasteboard_string_vector_free(&vector);
    if (vector.strings != nullptr || vector.length != 0 || freeCalls != freesBeforeIdempotent) {
        std::fprintf(stderr, "WPE pasteboard string vector free was not idempotent on empty vector.\n");
        return 1;
    }

    vector = {nullptr, 7};
    wpe_pasteboard_string_vector_free(&vector);
    if (vector.strings != nullptr || vector.length != 0 || freeCalls != freesBeforeIdempotent) {
        std::fprintf(stderr, "WPE pasteboard string vector free freed null strings with nonzero length.\n");
        return 1;
    }

    auto* zeroLengthElements = static_cast<NKWebKit::WpePasteboardString*>(std::calloc(1, sizeof(NKWebKit::WpePasteboardString)));
    if (!zeroLengthElements) return 1;
    liveAllocations.insert(zeroLengthElements);
    vector = {zeroLengthElements, 0};
    wpe_pasteboard_string_vector_free(&vector);
    if (vector.strings != nullptr || vector.length != 0 || !liveAllocations.empty()) {
        std::fprintf(stderr, "WPE pasteboard string vector free failed for zero length with non-null array.\n");
        return 1;
    }

    if (!ExpectThrowsPreservingErrno<std::runtime_error>([] { wpe_pasteboard_string_vector_free(nullptr); }, 71)) {
        std::fprintf(stderr, "WPE pasteboard string vector free accepted null vector.\n");
        return 1;
    }

    auto* unmappedVector = reinterpret_cast<NKWebKit::WpePasteboardStringVector*>(std::uintptr_t{0x1000});
    if (!ExpectThrowsPreservingErrno<std::runtime_error>([unmappedVector] { wpe_pasteboard_string_vector_free(unmappedVector); }, 72)) {
        std::fprintf(stderr, "WPE pasteboard string vector free accepted unmapped vector.\n");
        return 1;
    }

    NKWebKit::WpePasteboardString dummyElement{};
    NKWebKit::WpePasteboardStringVector overflowVector{
        &dummyElement, std::numeric_limits<std::uint64_t>::max() / sizeof(NKWebKit::WpePasteboardString) + 1};
    if (!ExpectThrowsPreservingErrno<std::runtime_error>(
            [&overflowVector] { wpe_pasteboard_string_vector_free(&overflowVector); }, 73) ||
        overflowVector.strings != &dummyElement) {
        std::fprintf(stderr, "WPE pasteboard string vector free did not reject overflowing length.\n");
        return 1;
    }

    NKWebKit::WpePasteboardStringVector unmappedElementsVector{
        reinterpret_cast<NKWebKit::WpePasteboardString*>(std::uintptr_t{0x1000}), 2};
    if (!ExpectThrowsPreservingErrno<std::runtime_error>(
            [&unmappedElementsVector] { wpe_pasteboard_string_vector_free(&unmappedElementsVector); }, 74) ||
        unmappedElementsVector.strings == nullptr || unmappedElementsVector.length != 2) {
        std::fprintf(stderr, "WPE pasteboard string vector free mutated vector on unmapped elements.\n");
        return 1;
    }

#ifndef _WIN32
    const long rawPageSize = ::sysconf(_SC_PAGESIZE);
    if (rawPageSize <= 0) return 1;
    const std::size_t pageSize = static_cast<std::size_t>(rawPageSize);
    void* mapping = ::mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED) return 1;
    auto* base = static_cast<unsigned char*>(mapping);
    auto* readonlyVector = reinterpret_cast<NKWebKit::WpePasteboardStringVector*>(base + pageSize);
    *readonlyVector = {nullptr, 0};
    if (::mprotect(base + pageSize, pageSize, PROT_READ) != 0) {
        ::munmap(mapping, pageSize * 2);
        return 1;
    }
    if (!ExpectThrowsPreservingErrno<std::runtime_error>(
            [readonlyVector] { wpe_pasteboard_string_vector_free(readonlyVector); }, 75)) {
        ::munmap(mapping, pageSize * 2);
        std::fprintf(stderr, "WPE pasteboard string vector free allowed read-only vector.\n");
        return 1;
    }

    auto* boundaryStrings = reinterpret_cast<NKWebKit::WpePasteboardString*>(base + pageSize) - 1;
    wpe_pasteboard_string_initialize(boundaryStrings, "keep", 4);
    char* keptData = boundaryStrings->data;
    NKWebKit::WpePasteboardStringVector boundaryVector{boundaryStrings, 2};
    if (!ExpectThrowsPreservingErrno<std::runtime_error>(
            [&boundaryVector] { wpe_pasteboard_string_vector_free(&boundaryVector); }, 76) ||
        boundaryVector.strings != boundaryStrings || boundaryVector.length != 2 ||
        boundaryStrings->data != keptData || boundaryStrings->length != 4 ||
        !liveAllocations.contains(keptData)) {
        ::munmap(mapping, pageSize * 2);
        std::fprintf(stderr, "WPE pasteboard string vector free leaked or partially mutated on unwritable element.\n");
        return 1;
    }
    wpe_pasteboard_string_free(boundaryStrings);
    ::munmap(mapping, pageSize * 2);
    if (!liveAllocations.empty()) {
        std::fprintf(stderr, "WPE pasteboard string vector cleanup leaked test allocation.\n");
        return 1;
    }
#endif
    return 0;
}

void* APS5_VABI HeapCallocate(std::size_t count, std::size_t bytes);

struct CustomPasteboardState {
    int getTypesCalls = 0;
    int getStringCalls = 0;
    int writeCalls = 0;
    const char* lastType = nullptr;
    std::uint64_t lastMapLength = 0;
};

void APS5_VABI CustomGetTypes(void* data, NKWebKit::WpePasteboardStringVector* outTypes) {
    auto* state = static_cast<CustomPasteboardState*>(data);
    ++state->getTypesCalls;
    outTypes->strings = static_cast<NKWebKit::WpePasteboardString*>(
        HeapCallocate(1, sizeof(NKWebKit::WpePasteboardString)));
    outTypes->length = 1;
    wpe_pasteboard_string_initialize(outTypes->strings, "custom/type", 11);
}

void APS5_VABI CustomGetString(void* data, const char* type, NKWebKit::WpePasteboardString* outString) {
    auto* state = static_cast<CustomPasteboardState*>(data);
    ++state->getStringCalls;
    state->lastType = type;
    wpe_pasteboard_string_initialize(outString, "custom-value", 12);
}

void APS5_VABI CustomWrite(void* data, NKWebKit::WpePasteboardStringMap* map) {
    auto* state = static_cast<CustomPasteboardState*>(data);
    ++state->writeCalls;
    state->lastMapLength = map->length;
}

int CheckPasteboard() {
    auto* singleton = wpe_pasteboard_get_singleton();
    if (!singleton || singleton != wpe_pasteboard_get_singleton() || !singleton->interface ||
        liveAllocations.size() != 1 || !liveAllocations.contains(singleton)) {
        std::fprintf(stderr, "WPE pasteboard singleton initialization failed.\n");
        return 1;
    }

    wpe_pasteboard_get_types(singleton, nullptr);
    wpe_pasteboard_get_string(singleton, "text/plain", nullptr);

    NKWebKit::WpePasteboardStringVector sentinelTypes{reinterpret_cast<NKWebKit::WpePasteboardString*>(std::uintptr_t{0x2000}), 99};
    wpe_pasteboard_get_types(singleton, &sentinelTypes);
    if (sentinelTypes.strings != reinterpret_cast<NKWebKit::WpePasteboardString*>(std::uintptr_t{0x2000}) ||
        sentinelTypes.length != 99) {
        std::fprintf(stderr, "WPE pasteboard get_types mutated output on empty clipboard.\n");
        return 1;
    }

    NKWebKit::WpePasteboardString sentinelValue{reinterpret_cast<char*>(std::uintptr_t{0x3000}), 77};
    wpe_pasteboard_get_string(singleton, "text/plain", &sentinelValue);
    if (sentinelValue.data != reinterpret_cast<char*>(std::uintptr_t{0x3000}) || sentinelValue.length != 77) {
        std::fprintf(stderr, "WPE pasteboard get_string mutated output on missing key.\n");
        return 1;
    }

    char plainKey[] = "text/plain";
    const char binaryValue[] = {'f', 'i', 'r', 's', 't', '\0', 'b', 'i', 'n'};
    char htmlKey[] = "text/html";
    char htmlValue[] = "<b>hi</b>";
    char duplicateValue[] = "second";
    char emptyKey[] = "application/empty";
    std::array<NKWebKit::WpePasteboardStringPair, 4> pairs{{
        {{plainKey, 10}, {const_cast<char*>(binaryValue), sizeof(binaryValue)}},
        {{htmlKey, 9}, {htmlValue, 9}},
        {{plainKey, 10}, {duplicateValue, 6}},
        {{emptyKey, 17}, {nullptr, 0}},
    }};
    NKWebKit::WpePasteboardStringMap map{pairs.data(), pairs.size()};
    wpe_pasteboard_write(singleton, &map);

    NKWebKit::WpePasteboardStringVector types{};
    wpe_pasteboard_get_types(singleton, &types);
    if (types.length != 3 || !types.strings ||
        types.strings[0].length != 17 || std::memcmp(types.strings[0].data, "application/empty", 18) != 0 ||
        types.strings[1].length != 9 || std::memcmp(types.strings[1].data, "text/html", 10) != 0 ||
        types.strings[2].length != 10 || std::memcmp(types.strings[2].data, "text/plain", 11) != 0) {
        std::fprintf(stderr, "WPE pasteboard get_types returned unexpected keys.\n");
        return 1;
    }
    wpe_pasteboard_string_vector_free(&types);

    NKWebKit::WpePasteboardString plain{};
    wpe_pasteboard_get_string(singleton, "text/plain", &plain);
    if (plain.length != sizeof(binaryValue) || !plain.data ||
        std::memcmp(plain.data, binaryValue, sizeof(binaryValue)) != 0 || plain.data[plain.length] != '\0') {
        std::fprintf(stderr, "WPE pasteboard get_string failed on duplicate/binary value.\n");
        return 1;
    }
    wpe_pasteboard_get_string(singleton, "text/html", &plain);
    if (plain.length != sizeof(binaryValue) || std::memcmp(plain.data, binaryValue, sizeof(binaryValue)) != 0) {
        std::fprintf(stderr, "WPE pasteboard get_string overwrote non-empty output string.\n");
        return 1;
    }
    wpe_pasteboard_string_free(&plain);

    NKWebKit::WpePasteboardString html{};
    wpe_pasteboard_get_string(singleton, "text/html", &html);
    if (html.length != 9 || !html.data || std::memcmp(html.data, "<b>hi</b>", 10) != 0) {
        std::fprintf(stderr, "WPE pasteboard get_string failed on text/html.\n");
        return 1;
    }
    wpe_pasteboard_string_free(&html);

    NKWebKit::WpePasteboardString emptyValue{};
    wpe_pasteboard_get_string(singleton, "application/empty", &emptyValue);
    if (emptyValue.length != 0 || !emptyValue.data || emptyValue.data[0] != '\0') {
        std::fprintf(stderr, "WPE pasteboard get_string failed on zero-length value.\n");
        return 1;
    }
    wpe_pasteboard_string_free(&emptyValue);

    wpe_pasteboard_get_string(singleton, "missing/type", &sentinelValue);
    if (sentinelValue.data != reinterpret_cast<char*>(std::uintptr_t{0x3000}) || sentinelValue.length != 77) {
        std::fprintf(stderr, "WPE pasteboard get_string mutated output on missing key with populated clipboard.\n");
        return 1;
    }

    if (liveAllocations.size() != 1 || !liveAllocations.contains(singleton)) {
        std::fprintf(stderr, "WPE pasteboard round-trip leaked allocations.\n");
        return 1;
    }

    NKWebKit::WpePasteboardStringMap emptyMap{reinterpret_cast<NKWebKit::WpePasteboardStringPair*>(std::uintptr_t{0x1000}), 0};
    wpe_pasteboard_write(singleton, &emptyMap);
    wpe_pasteboard_get_types(singleton, &sentinelTypes);
    if (sentinelTypes.length != 99) {
        std::fprintf(stderr, "WPE pasteboard empty write did not clear entries.\n");
        return 1;
    }

    CustomPasteboardState customState{};
    NKWebKit::WpePasteboardInterface customInterface{nullptr, CustomGetTypes, CustomGetString, CustomWrite, nullptr, nullptr, nullptr, nullptr};
    NKWebKit::WpePasteboard customPasteboard{&customInterface, &customState};
    wpe_pasteboard_write(&customPasteboard, &map);
    NKWebKit::WpePasteboardStringVector customTypes{};
    wpe_pasteboard_get_types(&customPasteboard, &customTypes);
    NKWebKit::WpePasteboardString customString{};
    wpe_pasteboard_get_string(&customPasteboard, "custom/type", &customString);
    if (customState.writeCalls != 1 || customState.lastMapLength != 4 || customState.getTypesCalls != 1 ||
        customState.getStringCalls != 1 || std::strcmp(customState.lastType, "custom/type") != 0 ||
        customTypes.length != 1 || std::memcmp(customTypes.strings[0].data, "custom/type", 12) != 0 ||
        customString.length != 12 || std::memcmp(customString.data, "custom-value", 13) != 0) {
        std::fprintf(stderr, "WPE pasteboard custom interface dispatch failed.\n");
        return 1;
    }
    wpe_pasteboard_string_vector_free(&customTypes);
    wpe_pasteboard_string_free(&customString);

    auto* unmappedPtr = reinterpret_cast<void*>(std::uintptr_t{0x1000});
    if (!ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_types(nullptr, &types); }, 81) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>(
            [&] { wpe_pasteboard_get_types(static_cast<NKWebKit::WpePasteboard*>(unmappedPtr), &types); }, 82) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_string(nullptr, "a", &plain); }, 83) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_write(nullptr, &emptyMap); }, 84)) {
        std::fprintf(stderr, "WPE pasteboard accepted null or unmapped pasteboard.\n");
        return 1;
    }

    NKWebKit::WpePasteboard nullInterfacePasteboard{nullptr, nullptr};
    NKWebKit::WpePasteboard unmappedInterfacePasteboard{static_cast<NKWebKit::WpePasteboardInterface*>(unmappedPtr), nullptr};
    NKWebKit::WpePasteboard forgedDataPasteboard{singleton->interface, &customState};
    NKWebKit::WpePasteboard forgedNullDataPasteboard{singleton->interface, nullptr};
    NKWebKit::WpePasteboardInterface emptyInterface{};
    NKWebKit::WpePasteboard missingSlotsPasteboard{&emptyInterface, nullptr};
    NKWebKit::WpePasteboardInterface dataSlotInterface{};
    dataSlotInterface.getTypes =
        reinterpret_cast<void (APS5_VABI*)(void*, NKWebKit::WpePasteboardStringVector*)>(&customState);
    NKWebKit::WpePasteboard dataSlotPasteboard{&dataSlotInterface, nullptr};
    if (!ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_types(&nullInterfacePasteboard, &types); }, 85) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_types(&unmappedInterfacePasteboard, &types); }, 86) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_types(&forgedDataPasteboard, &types); }, 105) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_string(&forgedDataPasteboard, "a", &plain); }, 106) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_write(&forgedDataPasteboard, &emptyMap); }, 107) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_types(&forgedNullDataPasteboard, &types); }, 108) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_types(&missingSlotsPasteboard, &types); }, 87) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_string(&missingSlotsPasteboard, "a", &plain); }, 88) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_write(&missingSlotsPasteboard, &emptyMap); }, 89) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_types(&dataSlotPasteboard, &types); }, 109)) {
        std::fprintf(stderr, "WPE pasteboard accepted invalid interface, backend data, or vtable slot.\n");
        return 1;
    }

    char keepKey[] = "keep/type";
    char keepVal[] = "keep-value";
    NKWebKit::WpePasteboardStringPair keepPair{{keepKey, 9}, {keepVal, 10}};
    NKWebKit::WpePasteboardStringMap keepMap{&keepPair, 1};
    wpe_pasteboard_write(singleton, &keepMap);

    NKWebKit::WpePasteboardStringMap overflowMap{
        &keepPair, std::numeric_limits<std::uint64_t>::max() / sizeof(NKWebKit::WpePasteboardStringPair) + 1};
    NKWebKit::WpePasteboardStringMap badPairsMap{static_cast<NKWebKit::WpePasteboardStringPair*>(unmappedPtr), 1};
    NKWebKit::WpePasteboardStringPair badKeyPair{{static_cast<char*>(unmappedPtr), 3}, {keepVal, 10}};
    NKWebKit::WpePasteboardStringMap badKeyMap{&badKeyPair, 1};
    NKWebKit::WpePasteboardStringPair badValPair{{keepKey, 9}, {static_cast<char*>(unmappedPtr), 3}};
    NKWebKit::WpePasteboardStringMap badValMap{&badValPair, 1};
    char newKey[] = "new/type";
    char newVal[] = "new-value";
    std::array<NKWebKit::WpePasteboardStringPair, 2> mixedPairs{{
        {{newKey, 8}, {newVal, 9}},
        {{keepKey, 9}, {static_cast<char*>(unmappedPtr), 3}},
    }};
    NKWebKit::WpePasteboardStringMap mixedMap{mixedPairs.data(), mixedPairs.size()};

    if (!ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_string(singleton, nullptr, &plain); }, 90) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>(
            [&] { wpe_pasteboard_get_string(singleton, static_cast<const char*>(unmappedPtr), &plain); }, 91) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_types(singleton, nullptr); }, 92) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>(
            [&] { wpe_pasteboard_get_types(singleton, static_cast<NKWebKit::WpePasteboardStringVector*>(unmappedPtr)); }, 93) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_string(singleton, "keep/type", nullptr); }, 94) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>(
            [&] { wpe_pasteboard_get_string(singleton, "keep/type", static_cast<NKWebKit::WpePasteboardString*>(unmappedPtr)); }, 95) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_write(singleton, nullptr); }, 96) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>(
            [&] { wpe_pasteboard_write(singleton, static_cast<NKWebKit::WpePasteboardStringMap*>(unmappedPtr)); }, 97) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_write(singleton, &overflowMap); }, 98) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_write(singleton, &badPairsMap); }, 99) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_write(singleton, &badKeyMap); }, 100) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_write(singleton, &badValMap); }, 101) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_write(singleton, &mixedMap); }, 110)) {
        std::fprintf(stderr, "WPE pasteboard missed fault case.\n");
        return 1;
    }

    wpe_pasteboard_get_string(singleton, "new/type", &sentinelValue);
    if (sentinelValue.data != reinterpret_cast<char*>(std::uintptr_t{0x3000}) || sentinelValue.length != 77) {
        std::fprintf(stderr, "WPE pasteboard exposed new key after multi-pair write fault.\n");
        return 1;
    }

#ifndef _WIN32
    const long rawPageSize = ::sysconf(_SC_PAGESIZE);
    if (rawPageSize <= 0) return 1;
    const std::size_t pageSize = static_cast<std::size_t>(rawPageSize);
    void* mapping = ::mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED) return 1;
    auto* base = static_cast<unsigned char*>(mapping);
    auto* readonlyTypes = reinterpret_cast<NKWebKit::WpePasteboardStringVector*>(base);
    *readonlyTypes = {};
    auto* readonlyString = reinterpret_cast<NKWebKit::WpePasteboardString*>(base + sizeof(*readonlyTypes));
    *readonlyString = {};
    char* boundaryKey = reinterpret_cast<char*>(base + pageSize - 3);
    std::memcpy(boundaryKey, "bad", 3);
    if (::mprotect(base, pageSize, PROT_READ) != 0 || ::mprotect(base + pageSize, pageSize, PROT_NONE) != 0) {
        ::munmap(mapping, pageSize * 2);
        return 1;
    }
    if (!ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_types(singleton, readonlyTypes); }, 102) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>(
            [&] { wpe_pasteboard_get_string(singleton, "keep/type", readonlyString); }, 103) ||
        !ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_string(singleton, boundaryKey, &plain); }, 104)) {
        ::munmap(mapping, pageSize * 2);
        std::fprintf(stderr, "WPE pasteboard allowed read-only output or unterminated cross-page key.\n");
        return 1;
    }
    ::munmap(mapping, pageSize * 2);

    const std::size_t fileBytes = std::max<std::size_t>(pageSize, 0x10000);
    std::FILE* truncatedFile = std::tmpfile();
    if (!truncatedFile) return 1;
    const int truncatedFd = ::fileno(truncatedFile);
    if (truncatedFd < 0 || ::ftruncate(truncatedFd, static_cast<off_t>(fileBytes)) != 0) {
        std::fclose(truncatedFile);
        return 1;
    }
    void* fileMapping = ::mmap(nullptr, fileBytes + pageSize, PROT_READ | PROT_WRITE, MAP_SHARED, truncatedFd, 0);
    if (fileMapping == MAP_FAILED) {
        std::fclose(truncatedFile);
        return 1;
    }
    auto* fileBase = static_cast<unsigned char*>(fileMapping);
    auto* straddlingTypes = reinterpret_cast<NKWebKit::WpePasteboardStringVector*>(fileBase + fileBytes - sizeof(void*));
    straddlingTypes->strings = reinterpret_cast<NKWebKit::WpePasteboardString*>(std::uintptr_t{0x2000});
    if (!ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_get_types(singleton, straddlingTypes); }, 111) ||
        straddlingTypes->strings != reinterpret_cast<NKWebKit::WpePasteboardString*>(std::uintptr_t{0x2000}) ||
        liveAllocations.size() != 1 || !liveAllocations.contains(singleton)) {
        ::munmap(fileMapping, fileBytes + pageSize);
        std::fclose(truncatedFile);
        std::fprintf(stderr, "WPE pasteboard get_types corrupted output or leaked across truncated file boundary.\n");
        return 1;
    }

    auto* straddlingString = reinterpret_cast<NKWebKit::WpePasteboardString*>(fileBase + fileBytes - sizeof(char*));
    straddlingString->data = nullptr;
    if (!ExpectThrowsPreservingErrno<std::runtime_error>(
            [&] { wpe_pasteboard_get_string(singleton, "keep/type", straddlingString); }, 112) ||
        straddlingString->data != nullptr || liveAllocations.size() != 1 || !liveAllocations.contains(singleton)) {
        ::munmap(fileMapping, fileBytes + pageSize);
        std::fclose(truncatedFile);
        std::fprintf(stderr, "WPE pasteboard get_string corrupted output or leaked across truncated file boundary.\n");
        return 1;
    }

    auto* partialElements = reinterpret_cast<NKWebKit::WpePasteboardString*>(fileBase + fileBytes) - 1;
    *partialElements = {};
    wpe_pasteboard_string_initialize(partialElements, "survive", 7);
    char* keptElementData = partialElements->data;
    NKWebKit::WpePasteboardStringVector partialVector{partialElements, 2};
    if (!ExpectThrowsPreservingErrno<std::runtime_error>([&] { wpe_pasteboard_string_vector_free(&partialVector); }, 113) ||
        partialVector.strings != partialElements || partialVector.length != 2 ||
        partialElements->data != keptElementData || partialElements->length != 7 ||
        !liveAllocations.contains(keptElementData)) {
        wpe_pasteboard_string_free(partialElements);
        ::munmap(fileMapping, fileBytes + pageSize);
        std::fclose(truncatedFile);
        std::fprintf(stderr, "WPE pasteboard string vector free mutated partial element on truncated mapping.\n");
        return 1;
    }
    wpe_pasteboard_string_free(partialElements);
    ::munmap(fileMapping, fileBytes + pageSize);
    std::fclose(truncatedFile);
#endif

    wpe_pasteboard_get_string(singleton, "keep/type", &plain);
    if (plain.length != 10 || !plain.data || std::memcmp(plain.data, "keep-value", 11) != 0) {
        std::fprintf(stderr, "WPE pasteboard did not preserve previous state across fault.\n");
        return 1;
    }
    wpe_pasteboard_string_free(&plain);

    wpe_pasteboard_write(singleton, &emptyMap);
    if (liveAllocations.size() != 1 || !liveAllocations.contains(singleton)) {
        std::fprintf(stderr, "WPE pasteboard leaked allocation after fault cases.\n");
        return 1;
    }
    return 0;
}

} // namespace

namespace {

void* APS5_VABI HeapAllocate(std::size_t bytes) {
    void* pointer = std::malloc(bytes);
    if (pointer) liveAllocations.insert(pointer);
    return pointer;
}
void APS5_VABI HeapFree(void* pointer) {
    if (pointer) {
        ++freeCalls;
        liveAllocations.erase(pointer);
    }
    std::free(pointer);
}
void* APS5_VABI HeapCallocate(std::size_t count, std::size_t bytes) {
    lastCallocSize = count * bytes;
    void* pointer = std::calloc(count, bytes);
    if (pointer) liveAllocations.insert(pointer);
    return pointer;
}
void* APS5_VABI HeapReallocate(void* pointer, std::size_t bytes) {
    void* updated = std::realloc(pointer, bytes);
    if (updated) {
        liveAllocations.erase(pointer);
        liveAllocations.insert(updated);
    }
    return updated;
}
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

std::array<void*, 10> HeapApi() {
    return {reinterpret_cast<void*>(HeapAllocate), reinterpret_cast<void*>(HeapFree),
        reinterpret_cast<void*>(HeapCallocate), reinterpret_cast<void*>(HeapReallocate),
        reinterpret_cast<void*>(UnexpectedAlign), reinterpret_cast<void*>(UnexpectedRealign),
        reinterpret_cast<void*>(UnexpectedPosixAlign)};
}

}

int main() {
    std::array<void*, 10> heapApi = HeapApi();
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    int failures = Check("wpe_key_code_to_unicode", wpe_key_code_to_unicode_nid_postfix, KeyCodeToUnicode,
        sizeof(KeyCodeToUnicode) / sizeof(KeyCodeToUnicode[0]));
    failures += Check("wpe_unicode_to_key_code", wpe_unicode_to_key_code_nid_postfix, UnicodeToKeyCode,
        sizeof(UnicodeToKeyCode) / sizeof(UnicodeToKeyCode[0]));
    failures += CheckPasteboardString();
    failures += CheckPasteboardStringVector();
    failures += CheckPasteboard();
    if (failures != 0) {
        std::fprintf(stderr, "%d WPE key code cases failed\n", failures);
        return EXIT_FAILURE;
    }
    std::printf("Wpe tests passed.\n");
    return EXIT_SUCCESS;
}
