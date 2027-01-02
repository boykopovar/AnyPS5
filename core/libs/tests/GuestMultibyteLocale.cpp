#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

constexpr auto Invalid = static_cast<std::size_t>(-1);
constexpr auto Incomplete = static_cast<std::size_t>(-2);

static void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

static std::size_t Decode(const char* text, std::size_t count, std::uint16_t& value) {
    unsigned char state[16]{};
    value = 0xcccc;
    *__error_nid_postfix() = 0;
    return mbrtowc_nid_postfix(&value, text, count, state);
}

static void CheckDecoding() {
    std::uint16_t value = 0;
    Require(_Getmbcurmax_nid_postfix() == 3, "three bytes per character at most");
    Require(Decode("A", 1, value) == 1 && value == 'A', "ASCII");
    Require(Decode("\xc3\xa9", 2, value) == 2 && value == 0xe9, "two bytes");
    Require(Decode("\xe2\x82\xac", 3, value) == 3 && value == 0x20ac, "three bytes");
    Require(Decode("\xed\xa0\x80", 3, value) == 3 && value == 0xd800, "an encoded surrogate decodes");
    Require(Decode("\xef\xbf\xbf", 3, value) == 3 && value == 0xffff, "U+FFFF decodes");
    Require(Decode("\xc1\xbf", 2, value) == 2 && value == 0x7f, "an overlong form decodes");
    Require(Decode("\xc0\x80", 2, value) == 0 && value == 0, "an overlong NUL ends the string");
    Require(Decode("\xf0\x9f\x98\x80", 4, value) == Invalid && *__error_nid_postfix() == 86, "four-byte forms are rejected");
    Require(Decode("\x80", 1, value) == Invalid && *__error_nid_postfix() == 86, "a lone continuation byte");
    Require(Decode("\xe9", 1, value) == Incomplete, "a Latin-1 byte starts a three-byte form");
    Require(Decode("\xe9" "A", 2, value) == Invalid, "the Latin-1 byte is not followed by a continuation");
    Require(Decode("\xc3", 0, value) == Incomplete, "no bytes");
}

static void CheckState() {
    unsigned char state[16]{};
    std::uint16_t value = 0;
    Require(mbrtowc_nid_postfix(&value, "\xe2", 1, state) == Incomplete && !mbsinit_nid_postfix(state), "a partial character is pending");
    Require(mbrtowc_nid_postfix(&value, "\x82", 1, state) == Incomplete, "still pending");
    Require(mbrtowc_nid_postfix(&value, "\xac", 1, state) == 1 && value == 0x20ac && mbsinit_nid_postfix(state), "the last byte completes it");
    Require(mbrtowc_nid_postfix(&value, "\xc3", 1, state) == Incomplete, "pending again");
    Require(mbrtowc_nid_postfix(&value, "A", 1, state) == Invalid && !mbsinit_nid_postfix(state), "an error leaves the state pending");
    unsigned char pending[16];
    std::memcpy(pending, state, sizeof(pending));
    value = 0x7777;
    Require(mbrtowc_nid_postfix(&value, nullptr, 0, state) == Incomplete && std::memcmp(state, pending, sizeof(pending)) == 0,
        "a null string with no bytes to read is incomplete and leaves a pending state");
    *__error_nid_postfix() = 0;
    Require(mbrtowc_nid_postfix(&value, nullptr, 1, state) == Invalid && *__error_nid_postfix() == 86 && value == 0x7777
            && std::memcmp(state, pending, sizeof(pending)) == 0,
        "a null string in a pending state is an error and keeps the state");
    Require(mbrlen_nid_postfix(nullptr, 0, state) == 0 && mbsinit_nid_postfix(state), "mbrlen with a null string resets the state");
    unsigned char initial[16]{};
    Require(mbrtowc_nid_postfix(&value, nullptr, 0, state) == Incomplete && std::memcmp(state, initial, sizeof(initial)) == 0,
        "a null string with no bytes to read is incomplete in the initial state");
    Require(mbrtowc_nid_postfix(&value, nullptr, 1, state) == 0 && value == 0x7777 && std::memcmp(state, initial, sizeof(initial)) == 0,
        "a null string in the initial state converts nothing");
    Require(mbsinit_nid_postfix(nullptr) == 1, "a null state is initial");

    mbtowc_nid_postfix(nullptr, nullptr, 0);
    Require(mbtowc_nid_postfix(&value, "\xc3", 1) == -1, "mbtowc reports a partial character as -1");
    Require(mbtowc_nid_postfix(&value, "\xa9", 1) == 1 && value == 0xe9, "mbtowc keeps the partial character");
    Require(mbtowc_nid_postfix(&value, "\xe2\x82\xac", 8) == 3 && value == 0x20ac, "mbtowc limits the count to three bytes");
    mbtowc_nid_postfix(&value, "\xc3", 1);

    Require(mbtowc_nid_postfix(nullptr, nullptr, 0) == 0 && mbtowc_nid_postfix(&value, "A", 1) == 1, "a null string resets mbtowc");
    Require(mblen_nid_postfix("\xc3", 1) == -1 && mblen_nid_postfix("\xa9", 1) == -1, "mblen keeps no state");
    Require(mblen_nid_postfix("\xe2\x82\xac", 3) == 3 && mblen_nid_postfix(nullptr, 0) == 0, "mblen");
}

static void CheckEncoding() {
    char bytes[4] = {};
    Require(wcrtomb_nid_postfix(bytes, 0x7f, nullptr) == 1 && bytes[0] == 0x7f, "one byte");
    Require(wcrtomb_nid_postfix(bytes, 0xe9, nullptr) == 2 && std::memcmp(bytes, "\xc3\xa9", 2) == 0, "two bytes");
    Require(wcrtomb_nid_postfix(bytes, 0xdc00, nullptr) == 3 && std::memcmp(bytes, "\xed\xb0\x80", 3) == 0, "a surrogate is encoded alone");
    Require(wcrtomb_nid_postfix(nullptr, 0x20ac, nullptr) == 1, "a null buffer");
    Require(wctomb_nid_postfix(bytes, 0xffff) == 3 && std::memcmp(bytes, "\xef\xbf\xbf", 3) == 0 && wctomb_nid_postfix(nullptr, 1) == 0, "wctomb");
}

static void CheckStrings() {
    const char text[] = "a\xc3\xa9\xe2\x82\xac" "b";
    std::uint16_t wide[8];
    std::memset(wide, 0xcc, sizeof(wide));
    Require(mbstowcs_nid_postfix(wide, text, 8) == 4 && wide[1] == 0xe9 && wide[2] == 0x20ac && wide[4] == 0, "mbstowcs");
    Require(mbstowcs_nid_postfix(nullptr, text, 0) == 4, "mbstowcs counts characters");
    std::memset(wide, 0xcc, sizeof(wide));
    Require(mbstowcs_nid_postfix(wide, "a\xff", 8) == Invalid && wide[0] == 'a' && wide[1] == 0xcccc, "mbstowcs stops at an invalid byte");

    unsigned char state[16]{};
    const char* cursor = text;
    std::memset(wide, 0xcc, sizeof(wide));
    Require(mbsrtowcs_nid_postfix(wide, &cursor, 2, state) == 2 && cursor == text + 3, "mbsrtowcs advances by whole characters");
    cursor = text;
    std::memset(wide, 0xcc, sizeof(wide));
    Require(mbsrtowcs_nid_postfix(wide, &cursor, 0, state) == 0 && wide[0] == 0 && cursor == text, "mbsrtowcs clears the first element");
    const char invalid[] = "ab\xff";
    cursor = invalid;
    *__error_nid_postfix() = 0;
    Require(mbsrtowcs_nid_postfix(wide, &cursor, 8, state) == Invalid && cursor == invalid + 2 && *__error_nid_postfix() == 86, "mbsrtowcs points at the invalid byte");

    const std::uint16_t source[] = {'a', 0xe9, 0x20ac, 0};
    char narrow[8];
    std::memset(narrow, 'x', sizeof(narrow));
    Require(wcstombs_nid_postfix(narrow, source, 8) == 6 && std::memcmp(narrow, "a\xc3\xa9\xe2\x82\xac\0", 7) == 0, "wcstombs");
    std::memset(narrow, 'x', sizeof(narrow));
    Require(wcstombs_nid_postfix(narrow, source, 4) == 4 && std::memcmp(narrow, "a\xc3\xa9\xe2x", 5) == 0, "wcstombs fills the capacity mid-character");
    Require(wcstombs_nid_postfix(nullptr, source, 0) == 6, "wcstombs counts bytes");
}

static void CheckZeroCapacity() {
    const std::uint16_t empty[] = {0};
    const std::uint16_t source[] = {'a', 0xe9, 0x20ac, 0};
    char destination[8];
    char unchanged[8];
    std::memset(unchanged, 'x', sizeof(unchanged));
    for (const auto* text : {empty, source}) {
        std::memcpy(destination, unchanged, sizeof(destination));
        *__error_nid_postfix() = 7;
        Require(wcstombs_nid_postfix(destination, text, 0) == 0, "zero capacity converts no bytes");
        Require(std::memcmp(destination, unchanged, sizeof(destination)) == 0, "zero capacity leaves destination untouched");
        Require(*__error_nid_postfix() == 7, "zero capacity preserves errno");
    }
    for (const auto capacity : {std::size_t{0}, std::size_t{1}}) {
        *__error_nid_postfix() = 7;
        Require(wcstombs_nid_postfix(nullptr, source, capacity) == 6, "null destination counts all bytes independently of capacity");
        Require(*__error_nid_postfix() == 7, "length query preserves errno");
    }
    Require(wcstombs_nid_postfix(nullptr, empty, 0) == 0, "empty length query");
#ifdef _WIN32
    SYSTEM_INFO information{};
    GetSystemInfo(&information);
    const auto pageSize = static_cast<std::size_t>(information.dwPageSize);
    auto* inaccessible = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
    Require(inaccessible != nullptr, "allocate inaccessible source page");
#else
    const auto nativePageSize = sysconf(_SC_PAGESIZE);
    Require(nativePageSize > 0, "query source page size");
    const auto pageSize = static_cast<std::size_t>(nativePageSize);
    auto* inaccessible = mmap(nullptr, pageSize, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(inaccessible != MAP_FAILED, "allocate inaccessible source page");
#endif
    std::memcpy(destination, unchanged, sizeof(destination));
    std::fputs("checking wcstombs zero-capacity source access\n", stderr);
    *__error_nid_postfix() = 7;
    Require(wcstombs_nid_postfix(destination, static_cast<const std::uint16_t*>(inaccessible), 0) == 0,
        "zero capacity does not read source");
    Require(std::memcmp(destination, unchanged, sizeof(destination)) == 0, "inaccessible source leaves destination untouched");
    Require(*__error_nid_postfix() == 7, "inaccessible source with zero capacity preserves errno");
#ifdef _WIN32
    Require(VirtualFree(inaccessible, 0, MEM_RELEASE) != 0, "release source page");
#else
    Require(munmap(inaccessible, pageSize) == 0, "release source page");
#endif
}

static void CheckMbrlen() {
    unsigned char state[16]{};
    Require(mbrlen_nid_postfix("A", 1, state) == 1, "mbrlen counts an ASCII byte");
    Require(mbrlen_nid_postfix("\xc3\xa9", 2, state) == 2, "mbrlen counts a two-byte form");
    Require(mbrlen_nid_postfix("\xe2\x82\xac" "A", 4, state) == 3 && mbsinit_nid_postfix(state), "mbrlen counts one three-byte form");
    Require(mbrlen_nid_postfix("", 1, state) == 0 && mbsinit_nid_postfix(state), "mbrlen returns 0 for a NUL byte");
    Require(mbrlen_nid_postfix("A", 0, state) == Incomplete && mbsinit_nid_postfix(state), "mbrlen of no bytes is incomplete");
    Require(mbrlen_nid_postfix("\xe2\x82", 2, state) == Incomplete && !mbsinit_nid_postfix(state), "mbrlen keeps a partial form pending");
    Require(mbrlen_nid_postfix("\xac", 1, state) == 1 && mbsinit_nid_postfix(state), "mbrlen counts only the byte that completes the form");
    *__error_nid_postfix() = 0;
    Require(mbrlen_nid_postfix("\x80", 1, state) == Invalid && *__error_nid_postfix() == 86, "mbrlen rejects a lone continuation byte with EILSEQ");
    Require(mbrlen_nid_postfix(nullptr, 0, state) == 0 && mbsinit_nid_postfix(state), "mbrlen with a null string resets the state");

    std::uint16_t value = 0;
    Require(mbrlen_nid_postfix("\xe2", 1, nullptr) == Incomplete, "mbrlen keeps a partial form in its own internal state");
    Require(mbrtowc_nid_postfix(&value, "A", 1, nullptr) == 1 && value == 'A', "mbrtowc does not share mbrlen's internal state");
    Require(mbrlen_nid_postfix("\x82\xac", 2, nullptr) == 2, "mbrlen completes the form from its internal state");
}

static void CheckDinkumwareHelpers() {
    unsigned char state[16]{};
    unsigned char referenceState[16]{};
    std::uint16_t value = 0;
    std::uint16_t reference = 0;
    Require(_Mbrtowc_nid_postfix(&value, "\xe2\x82\xac", 3, state) == mbrtowc_nid_postfix(&reference, "\xe2\x82\xac", 3, referenceState),
        "_Mbrtowc matches mbrtowc for a three-byte form");
    Require(value == reference && value == 0x20ac, "_Mbrtowc decodes the character");
    std::memset(state, 0, sizeof(state));
    std::memset(referenceState, 0, sizeof(referenceState));
    Require(_Mbrtowc_nid_postfix(&value, "\xe2", 1, state) == mbrtowc_nid_postfix(&reference, "\xe2", 1, referenceState),
        "_Mbrtowc matches mbrtowc for an incomplete form");
    Require(_Mbrtowc_nid_postfix(nullptr, nullptr, 0, nullptr) == mbrtowc_nid_postfix(nullptr, nullptr, 0, nullptr),
        "_Mbrtowc matches mbrtowc for a null string and state");

    char encoded[8]{};
    char referenceEncoded[8]{};
    const auto encodedLength = _Wcrtomb_nid_postfix(encoded, 0x20ac, nullptr);
    Require(encodedLength == wcrtomb_nid_postfix(referenceEncoded, 0x20ac, nullptr), "_Wcrtomb matches wcrtomb");
    Require(encodedLength == 3 && std::memcmp(encoded, referenceEncoded, encodedLength) == 0, "_Wcrtomb encodes the character");
    Require(_Wcrtomb_nid_postfix(nullptr, 'A', nullptr) == 1, "_Wcrtomb accepts a null destination");
}

static std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO information{};
    GetSystemInfo(&information);
    return static_cast<std::size_t>(information.dwPageSize);
#else
    const auto size = sysconf(_SC_PAGESIZE);
    Require(size > 0, "query page size");
    return static_cast<std::size_t>(size);
#endif
}

static void* MapInaccessible() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, PageSize(), MEM_RESERVE | MEM_COMMIT, PAGE_NOACCESS);
    Require(page != nullptr, "allocate inaccessible page");
#else
    void* page = mmap(nullptr, PageSize(), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED, "allocate inaccessible page");
#endif
    return page;
}

static void* MapReadOnly(const void* contents, std::size_t size) {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, PageSize(), MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(page != nullptr, "allocate read-only page");
    if (contents) std::memcpy(page, contents, size);
    DWORD previous = 0;
    Require(VirtualProtect(page, PageSize(), PAGE_READONLY, &previous) != 0, "protect read-only page");
#else
    void* page = mmap(nullptr, PageSize(), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED, "allocate read-only page");
    if (contents) std::memcpy(page, contents, size);
    Require(mprotect(page, PageSize(), PROT_READ) == 0, "protect read-only page");
#endif
    return page;
}

static const char** MapWritableStraddlingSlot(const char* contents) {
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, PageSize() * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr, "allocate the writable straddling page pair");
#else
    auto* pages = static_cast<unsigned char*>(mmap(nullptr, PageSize() * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(pages != MAP_FAILED, "allocate the writable straddling page pair");
#endif
    auto* slot = reinterpret_cast<const char**>(pages + PageSize() - sizeof(const char*) / 2);
    std::memcpy(slot, &contents, sizeof(contents));
    return slot;
}

static const char** MapStraddlingSlot(const char* contents) {
    auto* slot = MapWritableStraddlingSlot(contents);
    auto* pages = reinterpret_cast<unsigned char*>(slot) - (PageSize() - sizeof(const char*) / 2);
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(pages + PageSize(), PageSize(), PAGE_READONLY, &previous) != 0, "protect the second page read-only");
#else
    Require(mprotect(pages + PageSize(), PageSize(), PROT_READ) == 0, "protect the second page read-only");
#endif
    return slot;
}

static void ReleaseStraddlingSlot(const char** slot) {
    auto* pages = reinterpret_cast<unsigned char*>(slot) - (PageSize() - sizeof(const char*) / 2);
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0, "release the straddling page pair");
#else
    Require(munmap(pages, PageSize() * 2) == 0, "release the straddling page pair");
#endif
}

static void ReleasePage(void* page) {
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0, "release page");
#else
    Require(munmap(page, PageSize()) == 0, "release page");
#endif
}

static void CheckCheckedRanges() {
    std::uint16_t wide[4];
    const char* text = "ab";
    unsigned char state[16]{};

    const auto faults = [](auto call) {
        try {
            call();
        } catch (const std::runtime_error& error) {
            return std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
        }
        return false;
    };

    void* inaccessible = MapInaccessible();
    const char* unreadable = static_cast<const char*>(inaccessible);
    Require(faults([&] { mbstowcs_nid_postfix(wide, unreadable, 4); }),
        "mbstowcs faults on an unreadable source");

    auto* unreadableSlot = reinterpret_cast<const char**>(inaccessible);
    Require(faults([&] { mbsrtowcs_nid_postfix(wide, unreadableSlot, 4, state); }),
        "mbsrtowcs faults on an unreadable source slot");

    auto* readOnlyWide = static_cast<std::uint16_t*>(MapReadOnly(nullptr, 0));
    Require(faults([&] { mbstowcs_nid_postfix(readOnlyWide, text, 4); }),
        "mbstowcs faults on a read-only destination");
    Require(faults([&] { mbsrtowcs_nid_postfix(readOnlyWide, &text, 4, state); }),
        "mbsrtowcs faults on a read-only destination");
    Require(faults([&] { mbsrtowcs_nid_postfix(readOnlyWide, &text, 0, state); }),
        "mbsrtowcs faults on a read-only destination without capacity");

    void* slotPage = MapReadOnly(&text, sizeof(text));
    auto* readOnlySlot = static_cast<const char**>(slotPage);
    std::memset(wide, 0xcc, sizeof(wide));
    std::memset(state, 0, sizeof(state));
    Require(faults([&] { mbsrtowcs_nid_postfix(wide, readOnlySlot, 4, state); }),
        "mbsrtowcs faults on a read-only source slot");
    Require(wide[0] == 'a' && wide[1] == 'b', "mbsrtowcs converted before the slot write failed");

    const char* finished = "ab";
    std::memset(state, 0, sizeof(state));
    Require(mbsrtowcs_nid_postfix(wide, &finished, 4, state) == 2 && finished == nullptr,
        "mbsrtowcs publishes a null source slot at the terminator");
    Require(mbsrtowcs_nid_postfix(wide, &finished, 4, state) == 0 && finished == nullptr && mbsinit_nid_postfix(state),
        "mbsrtowcs treats a finished source slot as terminal");

    const char* lengthCursor = text;
    std::memset(state, 0, sizeof(state));
    Require(mbsrtowcs_nid_postfix(nullptr, &lengthCursor, 8, state) == 2 && lengthCursor == text,
        "mbsrtowcs leaves the source slot alone on a length query");

    void* lengthSlotPage = MapReadOnly(&text, sizeof(text));
    auto* readOnlyLengthSlot = static_cast<const char**>(lengthSlotPage);
    Require(mbsrtowcs_nid_postfix(nullptr, readOnlyLengthSlot, 8, state) == 2 && *readOnlyLengthSlot == text,
        "mbsrtowcs completes a length query through a read-only source slot");

    auto* straddlingSlot = MapStraddlingSlot(text);
    const char* entrySlot = nullptr;
    std::memcpy(&entrySlot, straddlingSlot, sizeof(entrySlot));
    std::memset(wide, 0xcc, sizeof(wide));
    std::memset(state, 0, sizeof(state));
    Require(faults([&] { mbsrtowcs_nid_postfix(wide, straddlingSlot, 4, state); }),
        "mbsrtowcs faults on a source slot that straddles a read-only page");
    Require(std::memcmp(straddlingSlot, &entrySlot, sizeof(entrySlot)) == 0,
        "mbsrtowcs leaves a straddling source slot unchanged");
    Require(wide[0] == 'a' && wide[1] == 'b', "mbsrtowcs keeps the converted output when the slot write fails");

    auto* writableStraddlingSlot = MapWritableStraddlingSlot(text);
    std::memset(state, 0, sizeof(state));
    Require(mbsrtowcs_nid_postfix(wide, writableStraddlingSlot, 4, state) == 2,
        "mbsrtowcs writes a source slot that straddles two writable pages");
    const char* straddlingValue = nullptr;
    std::memcpy(&straddlingValue, writableStraddlingSlot, sizeof(straddlingValue));
    Require(straddlingValue == nullptr, "mbsrtowcs publishes the slot across the page boundary");

    std::uint32_t supplementary = 0;
    std::memset(state, 0, sizeof(state));
    Require(mbrtoc32_nid_postfix(&supplementary, "\xf0\x90", 2, state) == Incomplete,
        "mbrtoc32 keeps a split supplementary form pending");
    const char* splitRemainder = "\x80\x80" "a";
    const char* splitCursor = splitRemainder;
    std::memset(wide, 0xcc, sizeof(wide));
    Require(mbsrtowcs_nid_postfix(wide, &splitCursor, 4, state) == 2 && splitCursor == nullptr && wide[1] == 'a',
        "mbsrtowcs continues past a split supplementary value");

    ReleasePage(inaccessible);
    ReleasePage(readOnlyWide);
    ReleasePage(slotPage);
    ReleasePage(lengthSlotPage);
    ReleaseStraddlingSlot(straddlingSlot);
    ReleaseStraddlingSlot(writableStraddlingSlot);
}

static std::uintptr_t RefusalLimit = 0;
static std::size_t RefusalCalls = 0;

static void RefuseReadsPastLimit(std::uintptr_t address, std::size_t bytes) {
    ++RefusalCalls;
    if (address > RefusalLimit || bytes > RefusalLimit - address) throw std::runtime_error("read past the refusal limit");
}

static void CheckBlockReadRefusal() {
    const char text[] = "abcdefg";
    RefusalLimit = reinterpret_cast<std::uintptr_t>(text) + sizeof(text);
    RefusalCalls = 0;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(RefuseReadsPastLimit);
    std::uint16_t wide[16]{};
    std::size_t converted = 0;
    bool threw = false;
    try {
        converted = mbstowcs_nid_postfix(wide, text, 16);
    } catch (...) {
        threw = true;
    }
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(!threw, "a refused speculative read does not fail the conversion");
    Require(converted == 7, "a refused speculative read still converts every character");
    Require(RefusalCalls > 0, "the conversion reads its bytes through the host-read hook");
    Require(wide[0] == 'a' && wide[6] == 'g' && wide[7] == 0, "the converted text is complete");
}

static std::uintptr_t WriteRefusalStart = 0;
static std::uintptr_t WriteRefusalEnd = 0;
static std::size_t WriteRefusalCount = 0;

static void RefuseSecondWriteToRange(std::uintptr_t address, std::size_t bytes) {
    if (address < WriteRefusalEnd && WriteRefusalStart < address + bytes) {
        if (++WriteRefusalCount > 1) throw std::runtime_error("write refused");
    }
}

static void CheckPendingStateSurvivesRefusedOutput() {
    unsigned char state[16]{};
    std::uint16_t scratch = 0;
    Require(mbrtowc_nid_postfix(&scratch, "\xc3", 1, state) == Incomplete, "the lead byte is pending");
    unsigned char entry[16];
    std::memcpy(entry, state, sizeof(entry));
    static std::uint16_t wide[2] = {0x7777, 0x7777};
    const char text[] = "\xa9";
    const char* cursor = text;
    WriteRefusalStart = reinterpret_cast<std::uintptr_t>(wide);
    WriteRefusalEnd = WriteRefusalStart + sizeof(wide);
    WriteRefusalCount = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RefuseSecondWriteToRange);
    bool faulted = false;
    try {
        static_cast<void>(mbsrtowcs_nid_postfix(wide, &cursor, 1, state));
    } catch (const std::runtime_error&) {
        faulted = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(faulted, "a refused converted output faults");
    Require(std::memcmp(entry, state, sizeof(entry)) == 0, "the fault keeps the pending state");
    const char* again = text;
    Require(mbsrtowcs_nid_postfix(wide, &again, 1, state) == 1 && wide[0] == 0x00e9, "the retry completes the character");
}

int main() {
    CheckDecoding();
    CheckState();
    CheckMbrlen();
    CheckEncoding();
    CheckStrings();
    CheckZeroCapacity();
    CheckCheckedRanges();
    CheckDinkumwareHelpers();
    CheckBlockReadRefusal();
    CheckPendingStateSurvivesRefusedOutput();
    return 0;
}
