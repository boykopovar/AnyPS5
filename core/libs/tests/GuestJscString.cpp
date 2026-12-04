#include "prx/libSceJsc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <algorithm>
#include <array>
#include <cerrno>
#include <codecvt>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <locale>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif



static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "JavaScriptCore string check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static void Unicode() {
    std::u32string scalars;
    for (char32_t codepoint = 1; codepoint <= 0x10FFFF; ++codepoint) {
        if (codepoint < 0xD800 || codepoint > 0xDFFF) scalars.push_back(codepoint);
    }
    std::codecvt_utf8<char32_t> encode;
    std::codecvt_utf8_utf16<char16_t> decode;
    std::mbstate_t state{};
    const char32_t* readScalars = nullptr;
    std::string utf8(scalars.size() * 4, '\0');
    char* writtenBytes = nullptr;
    Require(encode.out(state, scalars.data(), scalars.data() + scalars.size(), readScalars,
        utf8.data(), utf8.data() + utf8.size(), writtenBytes) == std::codecvt_base::ok);
    Require(readScalars == scalars.data() + scalars.size());
    utf8.resize(writtenBytes - utf8.data());
    state = {};
    const char* readBytes = nullptr;
    std::u16string utf16(utf8.size(), 0);
    char16_t* writtenUnits = nullptr;
    Require(decode.in(state, utf8.data(), utf8.data() + utf8.size(), readBytes,
        utf16.data(), utf16.data() + utf16.size(), writtenUnits) == std::codecvt_base::ok);
    Require(readBytes == utf8.data() + utf8.size());
    utf16.resize(writtenUnits - utf16.data());
    auto* string = JSStringCreateWithUTF8CString_nid_postfix(utf8.c_str());
    Require(JSStringGetLength_nid_postfix(string) == utf16.size());
    const auto* characters = JSStringGetCharactersPtr_nid_postfix(string);
    Require(std::equal(utf16.begin(), utf16.end(), characters));
    const std::vector<std::uint16_t> units(utf16.begin(), utf16.end());
    auto* other = JSStringCreateWithCharacters_nid_postfix(units.data(), units.size());
    Require(JSStringIsEqual(string, other));
    Require(JSStringGetMaximumUTF8CStringSize_nid_postfix(string) == utf16.size() * 3 + 1);
    std::vector<char> buffer(utf8.size() + 2, '?');
    Require(JSStringGetUTF8CString_nid_postfix(string, buffer.data(), buffer.size() - 1) == utf8.size() + 1);
    Require(std::memcmp(buffer.data(), utf8.c_str(), utf8.size() + 1) == 0);
    Require(buffer.back() == '?');
    JSStringRelease_nid_postfix(other);
    JSStringRelease_nid_postfix(string);
}

static void Boundaries() {
    const char text[] = "A\xC2\xA2\xE2\x82\xAC\xF0\x9F\x98\x80Z";
    auto* string = JSStringCreateWithUTF8CString_nid_postfix(text);
    Require(JSStringGetLength_nid_postfix(string) == 6);
    const std::array<std::size_t, 6> complete{0, 1, 3, 6, 10, 11};
    for (std::size_t capacity = 1; capacity <= sizeof(text) + 1; ++capacity) {
        std::array<char, 32> buffer;
        buffer.fill('?');
        std::size_t expected = 0;
        for (const auto length : complete) {
            if (length < capacity) expected = length;
        }
        Require(JSStringGetUTF8CString_nid_postfix(string, buffer.data(), capacity) == expected + 1);
        Require(std::memcmp(buffer.data(), text, expected) == 0 && buffer[expected] == '\0');
        for (auto index = expected + 1; index < buffer.size(); ++index) Require(buffer[index] == '?');
    }
    char unchanged = '!';
    Require(JSStringGetUTF8CString_nid_postfix(string, &unchanged, 0) == 0 && unchanged == '!');
    Require(JSStringGetUTF8CString_nid_postfix(string, nullptr, 10) == 0);
    Require(JSStringGetUTF8CString_nid_postfix(nullptr, &unchanged, 1) == 0 && unchanged == '!');
    errno = 71;
    Require(JSStringGetUTF8CString_nid_postfix(string, reinterpret_cast<char*>(std::uintptr_t{0x10}), 16) == 0 && errno == 71);
    Require(JSStringGetLength_nid_postfix(nullptr) == 0 && JSStringGetCharactersPtr_nid_postfix(nullptr) == nullptr);
    Require(JSStringIsEqual(nullptr, nullptr) && !JSStringIsEqual(nullptr, string));
    Require(JSStringIsEqualToUTF8CString(string, text));
    Require(!JSStringIsEqualToUTF8CString(string, "a"));
    JSStringRelease_nid_postfix(string);
}

static void ChunkBoundaries() {
    const std::vector<std::uint16_t> units(8193, 'x');
    auto* string = JSStringCreateWithCharacters_nid_postfix(units.data(), units.size());
    std::vector<char> buffer(units.size() + 2, '?');
    Require(JSStringGetUTF8CString_nid_postfix(string, buffer.data(), buffer.size()) == units.size() + 1);
    Require(std::all_of(buffer.begin(), buffer.begin() + units.size(), [](char unit) { return unit == 'x'; }));
    Require(buffer[units.size()] == '\0' && buffer.back() == '?');
    JSStringRelease_nid_postfix(string);
}

static void Invalid() {
    const auto* unavailable = reinterpret_cast<const std::uint16_t*>(std::uintptr_t{1});
    for (const auto count : {std::size_t{2147483636}, static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()),
        static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()) + 1,
        static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()), std::size_t{1} << 32,
        std::numeric_limits<std::size_t>::max()}) {
        bool threw = false;
        try {
            JSStringCreateWithCharacters_nid_postfix(unavailable, count);
        } catch (const std::length_error&) {
            threw = true;
        }
        Require(threw);
        auto* nullCharacters = JSStringCreateWithCharacters_nid_postfix(nullptr, count);
        Require(JSStringGetLength_nid_postfix(nullCharacters) == 0 && JSStringGetCharactersPtr_nid_postfix(nullCharacters) == nullptr);
        Require(JSStringIsEqualToUTF8CString(nullCharacters, nullptr));
        JSStringRelease_nid_postfix(nullCharacters);
    }
    auto* empty = JSStringCreateWithUTF8CString_nid_postfix("");
    Require(JSStringGetLength_nid_postfix(empty) == 0);
    auto* nullString = JSStringCreateWithCharacters_nid_postfix(nullptr, 0);
    Require(JSStringGetLength_nid_postfix(nullString) == 0 && JSStringGetCharactersPtr_nid_postfix(nullString) == nullptr);
    Require(!JSStringIsEqual(empty, nullString));
    Require(JSStringIsEqualToUTF8CString(nullString, "\xFF"));
    JSStringRelease_nid_postfix(nullString);
    for (const auto* invalid : {"\x80", "\xC0\x80", "\xC1\xBF", "\xE0\x80\x80", "\xED\xA0\x80", "\xF0\x80\x80\x80", "\xF4\x90\x80\x80", "\xF5\x80\x80\x80", "\xFF", "x\xC2", "x\xE2\x82", "x\xF0\x9F\x98", "\xE2!"}) {
        auto* string = JSStringCreateWithUTF8CString_nid_postfix(invalid);
        Require(JSStringGetLength_nid_postfix(string) == 0 && JSStringGetCharactersPtr_nid_postfix(string) == nullptr);
        Require(!JSStringIsEqual(string, empty));
        Require(JSStringIsEqualToUTF8CString(string, "\xFF"));
        char buffer = '!';
        Require(JSStringGetUTF8CString_nid_postfix(string, &buffer, 1) == 1 && buffer == '\0');
        JSStringRelease_nid_postfix(string);
    }
    for (const auto& units : std::vector<std::vector<std::uint16_t>>{{0xD800}, {0xDC00}, {'x', 0xD800}, {'x', 0xDC00, 'y'}, {'x', 0xD800, 'y'}}) {
        auto* string = JSStringCreateWithCharacters_nid_postfix(units.data(), units.size());
        Require(JSStringGetLength_nid_postfix(string) == units.size());
        Require(std::equal(units.begin(), units.end(), JSStringGetCharactersPtr_nid_postfix(string)));
        std::array<char, 16> buffer;
        buffer.fill('?');
        const std::size_t prefix = units[0] == 'x' ? 1 : 0;
        Require(JSStringGetUTF8CString_nid_postfix(string, buffer.data(), buffer.size()) == 0);
        Require(buffer[prefix] == '\0' && buffer[prefix + 1] == '?');
        if (prefix == 1) Require(buffer[0] == 'x');
        buffer.fill('?');
        Require(JSStringGetUTF8CString_nid_postfix(string, buffer.data(), prefix + 1) == 0);
        Require(buffer[prefix] == '\0' && buffer[prefix + 1] == '?');
        JSStringRelease_nid_postfix(string);
    }
    {
        const std::vector<std::uint16_t> units{'x', 'y', 0xD800};
        auto* string = JSStringCreateWithCharacters_nid_postfix(units.data(), units.size());
        std::array<char, 8> buffer;
        buffer.fill('?');
        Require(JSStringGetUTF8CString_nid_postfix(string, buffer.data(), 2) == 2);
        Require(buffer[0] == 'x' && buffer[1] == '\0' && buffer[2] == '?');
        buffer.fill('?');
        Require(JSStringGetUTF8CString_nid_postfix(string, buffer.data(), 3) == 0);
        Require(buffer[0] == 'x' && buffer[1] == 'y' && buffer[2] == '\0' && buffer[3] == '?');
        JSStringRelease_nid_postfix(string);
    }
    {
        const std::vector<std::uint16_t> units{0xD83D, 0xDE00, 0xDBFF, 0xDFFF, 0xD800, 0xDC00, 'z'};
        auto* string = JSStringCreateWithCharacters_nid_postfix(units.data(), units.size());
        std::array<char, 16> buffer;
        buffer.fill('?');
        Require(JSStringGetUTF8CString_nid_postfix(string, buffer.data(), buffer.size()) == 14);
        Require(std::memcmp(buffer.data(), "\xF0\x9F\x98\x80\xF4\x8F\xBF\xBF\xF0\x90\x80\x80z", 14) == 0 && buffer[14] == '?');
        JSStringRelease_nid_postfix(string);
    }
    JSStringRelease_nid_postfix(empty);
}

static void NullText() {
    auto* nullText = JSStringCreateWithUTF8CString_nid_postfix(nullptr);
    Require(JSStringGetLength_nid_postfix(nullText) == 0 && JSStringGetCharactersPtr_nid_postfix(nullText) == nullptr);
    Require(JSStringGetMaximumUTF8CStringSize_nid_postfix(nullText) == 1);
    char buffer = '!';
    Require(JSStringGetUTF8CString_nid_postfix(nullText, &buffer, 1) == 1 && buffer == '\0');
    auto* malformed = JSStringCreateWithUTF8CString_nid_postfix("\xFF");
    auto* nullCharacters = JSStringCreateWithCharacters_nid_postfix(nullptr, 0);
    auto* empty = JSStringCreateWithUTF8CString_nid_postfix("");
    const std::array<std::uint16_t, 1> unit{'x'};
    auto* emptyCharacters = JSStringCreateWithCharacters_nid_postfix(unit.data(), 0);
    auto* text = JSStringCreateWithUTF8CString_nid_postfix("null");
    Require(JSStringIsEqual(nullText, malformed) && JSStringIsEqual(nullText, nullCharacters));
    Require(!JSStringIsEqual(nullText, empty) && !JSStringIsEqual(nullText, emptyCharacters));
    Require(JSStringGetCharactersPtr_nid_postfix(emptyCharacters) != nullptr && JSStringIsEqual(empty, emptyCharacters));
    Require(JSStringIsEqualToUTF8CString(nullText, nullptr));
    Require(JSStringIsEqualToUTF8CString(malformed, nullptr));
    Require(JSStringIsEqualToUTF8CString(nullCharacters, nullptr));
    Require(!JSStringIsEqualToUTF8CString(empty, nullptr));
    Require(!JSStringIsEqualToUTF8CString(emptyCharacters, nullptr));
    Require(!JSStringIsEqualToUTF8CString(text, nullptr));
    Require(!JSStringIsEqualToUTF8CString(nullptr, nullptr));
    Require(!JSStringIsEqualToUTF8CString(nullptr, ""));
    Require(JSStringIsEqualToUTF8CString(nullText, "\xC0\x80"));
    Require(!JSStringIsEqualToUTF8CString(nullText, ""));
    const char* const unmapped = reinterpret_cast<const char*>(0x10);
    auto* unmappedText = JSStringCreateWithUTF8CString_nid_postfix(unmapped);
    Require(JSStringGetLength_nid_postfix(unmappedText) == 0 && JSStringGetCharactersPtr_nid_postfix(unmappedText) == nullptr);
    Require(!JSStringIsEqualToUTF8CString(text, unmapped));
    auto* unmappedChars = JSStringCreateWithCharacters_nid_postfix(reinterpret_cast<const std::uint16_t*>(0x10), 10);
    Require(JSStringGetLength_nid_postfix(unmappedChars) == 0 && JSStringGetCharactersPtr_nid_postfix(unmappedChars) == nullptr);
    JSStringRelease_nid_postfix(unmappedText);
    JSStringRelease_nid_postfix(unmappedChars);
    for (auto* string : {nullText, malformed, nullCharacters, empty, emptyCharacters, text}) JSStringRelease_nid_postfix(string);
}

template<typename Call> static bool Faults(Call call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

static void NullHandles() {
    errno = 71;
    Require(Faults([] { JSStringRetain_nid_postfix(nullptr); }) && errno == 71);
    Require(Faults([] { JSStringRelease_nid_postfix(nullptr); }));
    Require(Faults([] { JSStringGetMaximumUTF8CStringSize_nid_postfix(nullptr); }));
    errno = 71;
    Require(JSStringGetLength_nid_postfix(nullptr) == 0 && errno == 71);
    errno = 71;
    Require(JSStringGetCharactersPtr_nid_postfix(nullptr) == nullptr && errno == 71);
}

static void UnmappedHandles() {
    auto* const unmapped = reinterpret_cast<GuestJSString*>(std::uintptr_t{0x10});
    errno = 71;
    Require(Faults([unmapped] { JSStringRetain_nid_postfix(unmapped); }) && errno == 71);
    errno = 71;
    Require(JSStringGetLength_nid_postfix(unmapped) == 0 && errno == 71);
    errno = 71;
    Require(JSStringGetCharactersPtr_nid_postfix(unmapped) == nullptr && errno == 71);
    auto* string = JSStringCreateWithUTF8CString_nid_postfix("ok");
    errno = 71;
    Require(JSStringRetain_nid_postfix(string) == string && errno == 71);
    errno = 71;
    Require(JSStringGetLength_nid_postfix(string) == 2 && errno == 71);
    errno = 71;
    const auto* characters = JSStringGetCharactersPtr_nid_postfix(string);
    Require(characters != nullptr && characters[0] == 'o' && characters[1] == 'k' && errno == 71);
    JSStringRelease_nid_postfix(string);
    JSStringRelease_nid_postfix(string);
}

static void References() {
    auto* string = JSStringCreateWithUTF8CString_nid_postfix("wrap");
    Require(string->references.load() == 1);
    Require(JSStringRetain_nid_postfix(string) == string && string->references.load() == 2);
    JSStringRelease_nid_postfix(string);
    Require(string->references.load() == 1);
    string->references.store(std::numeric_limits<std::uint32_t>::max());
    Require(JSStringRetain_nid_postfix(string) == string && string->references.load() == 0);
    JSStringRelease_nid_postfix(string);
    Require(string->references.load() == std::numeric_limits<std::uint32_t>::max());
    Require(JSStringIsEqualToUTF8CString(string, "wrap"));
    string->references.store(1);
    JSStringRelease_nid_postfix(string);
}

static void Limits() {
    constexpr std::size_t utf8Limit = std::numeric_limits<std::int32_t>::max();
    constexpr std::size_t utf16Limit = 2147483635;
    for (const std::size_t length : {std::size_t{0}, std::size_t{1}, utf16Limit, utf16Limit + 1, utf8Limit}) {
        Require(GuestJSStringValidLength<char8_t>(length));
    }
    for (const std::size_t length : {utf8Limit + 1, std::size_t{std::numeric_limits<std::uint32_t>::max()},
        std::size_t{1} << 32, std::numeric_limits<std::size_t>::max()}) {
        Require(!GuestJSStringValidLength<char8_t>(length));
    }
    for (const std::size_t length : {std::size_t{0}, std::size_t{1}, utf16Limit}) {
        Require(GuestJSStringValidLength<char16_t>(length));
    }
    for (const std::size_t length : {utf16Limit + 1, utf8Limit, utf8Limit + 1, std::numeric_limits<std::size_t>::max()}) {
        Require(!GuestJSStringValidLength<char16_t>(length));
    }
}

static void MaximumSize() {
    for (const auto* text : {"", "a", "\xC2\xA2", "\xE2\x82\xAC", "\xF0\x9F\x98\x80", "abc\xF0\x9F\x98\x80"}) {
        auto* string = JSStringCreateWithUTF8CString_nid_postfix(text);
        Require(JSStringGetMaximumUTF8CStringSize_nid_postfix(string) == JSStringGetLength_nid_postfix(string) * 3 + 1);
        JSStringRelease_nid_postfix(string);
    }
    std::vector<std::uint16_t> units(1000, 'u');
    auto* string = JSStringCreateWithCharacters_nid_postfix(units.data(), units.size());
    Require(JSStringGetMaximumUTF8CStringSize_nid_postfix(string) == 3001);
    JSStringRelease_nid_postfix(string);
}

static void Ownership() {
    std::array<std::uint16_t, 4> units{'A', 0, 0x03A9, 'B'};
    auto* string = JSStringCreateWithCharacters_nid_postfix(units.data(), units.size());
    units.fill('?');
    const auto* pointer = JSStringGetCharactersPtr_nid_postfix(string);
    Require(pointer[0] == 'A' && pointer[1] == 0 && pointer[2] == 0x03A9 && pointer[3] == 'B');
    std::array<char, 10> buffer{};
    Require(JSStringGetUTF8CString_nid_postfix(string, buffer.data(), buffer.size()) == 6);
    const std::array<char, 6> expected{'A', 0, static_cast<char>(0xCE), static_cast<char>(0xA9), 'B', 0};
    Require(std::equal(expected.begin(), expected.end(), buffer.begin()));
    auto* retained = JSStringRetain_nid_postfix(string);
    Require(retained == string);
    JSStringRelease_nid_postfix(string);
    Require(JSStringGetCharactersPtr_nid_postfix(retained) == pointer && JSStringGetLength_nid_postfix(retained) == 4);
    std::vector<std::thread> threads;
    for (unsigned index = 0; index < 4; ++index) {
        threads.emplace_back([retained] {
            for (unsigned count = 0; count < 5000; ++count) {
                Require(JSStringRetain_nid_postfix(retained) == retained);
                Require(JSStringGetLength_nid_postfix(retained) == 4);
                JSStringRelease_nid_postfix(retained);
            }
        });
    }
    for (auto& thread : threads) thread.join();
    JSStringRelease_nid_postfix(retained);
}

static std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

struct MappedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 0;
    std::size_t totalBytes = 0;

    explicit MappedPages(std::size_t count) : pageSize(PageSize()), totalBytes(pageSize * count) {
#ifdef _WIN32
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, totalBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
#else
        void* mapped = mmap(nullptr, totalBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
#endif
    }

    ~MappedPages() {
        if (!base) return;
#ifdef _WIN32
        Require(VirtualFree(base, 0, MEM_RELEASE) != 0);
#else
        Require(munmap(base, totalBytes) == 0);
#endif
    }

    unsigned char* Page(std::size_t index) const {
        return base + index * pageSize;
    }

    void ProtectNoAccess(std::size_t index) const {
        ProtectRange(Page(index), pageSize, false, false);
    }

    void ProtectReadOnly(std::size_t index) const {
        ProtectRange(Page(index), pageSize, true, false);
    }

    void ProtectReadWrite(std::size_t index) const {
        ProtectRange(Page(index), pageSize, true, true);
    }

    static void ProtectRange(void* address, std::size_t bytes, bool readable, bool writable) {
#ifdef _WIN32
        DWORD mode = PAGE_NOACCESS;
        if (readable && writable) mode = PAGE_READWRITE;
        else if (readable) mode = PAGE_READONLY;
        DWORD previous = 0;
        Require(VirtualProtect(address, bytes, mode, &previous) != 0);
#else
        int mode = PROT_NONE;
        if (readable) mode |= PROT_READ;
        if (writable) mode |= PROT_WRITE;
        Require(mprotect(address, bytes, mode) == 0);
#endif
    }
};

struct AccessHookState {
    std::uintptr_t targetStart = 0;
    std::uintptr_t targetEnd = 0;
    void* page = nullptr;
    std::size_t pageSize = 0;
    unsigned hits = 0;
};

static AccessHookState* activeReadHook = nullptr;
static AccessHookState* activeWriteHook = nullptr;

static void TestReadHook(std::uintptr_t address, std::size_t bytes) {
    if (!activeReadHook || bytes == 0) return;
    if (address < activeReadHook->targetEnd && address + bytes > activeReadHook->targetStart) {
        ++activeReadHook->hits;
        MappedPages::ProtectRange(activeReadHook->page, activeReadHook->pageSize, true, true);
    }
}

static void TestWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (!activeWriteHook || bytes == 0) return;
    if (address < activeWriteHook->targetEnd && address + bytes > activeWriteHook->targetStart) {
        ++activeWriteHook->hits;
        MappedPages::ProtectRange(activeWriteHook->page, activeWriteHook->pageSize, true, true);
    }
}

static void GuestPointerHardening() {
    MappedPages pages(4);
    const std::size_t pageSize = pages.pageSize;
    pages.ProtectNoAccess(1);

    auto* guardHandle = reinterpret_cast<GuestJSString*>(pages.Page(1));
    auto* valid = JSStringCreateWithUTF8CString_nid_postfix("ok");
    std::array<char, 8> output;
    output.fill('?');

    errno = 71;
    Require(Faults([guardHandle] { JSStringRelease_nid_postfix(guardHandle); }) && errno == 71);
    errno = 71;
    Require(Faults([guardHandle] { JSStringGetMaximumUTF8CStringSize_nid_postfix(guardHandle); }) && errno == 71);
    errno = 71;
    Require(JSStringGetUTF8CString_nid_postfix(guardHandle, output.data(), output.size()) == 0 && errno == 71);
    Require(output[0] == '?');
    errno = 71;
    Require(!JSStringIsEqual(guardHandle, valid) && errno == 71);
    errno = 71;
    Require(!JSStringIsEqual(valid, guardHandle) && errno == 71);
    errno = 71;
    Require(!JSStringIsEqual(guardHandle, guardHandle) && errno == 71);
    Require(JSStringIsEqual(valid, valid));
    errno = 71;
    Require(!JSStringIsEqualToUTF8CString(guardHandle, nullptr) && errno == 71);
    errno = 71;
    Require(!JSStringIsEqualToUTF8CString(guardHandle, "ok") && errno == 71);

    auto* roHandle = reinterpret_cast<GuestJSString*>(pages.Page(2));
    std::memset(pages.Page(2), 0, sizeof(GuestJSString));
    pages.ProtectReadOnly(2);
    errno = 71;
    Require(Faults([roHandle] { JSStringRetain_nid_postfix(roHandle); }) && errno == 71);
    errno = 71;
    Require(Faults([roHandle] { JSStringRelease_nid_postfix(roHandle); }) && errno == 71);
    pages.ProtectReadWrite(2);

    std::memset(pages.Page(0), 'a', pageSize);
    errno = 71;
    auto* truncatedUtf8 = JSStringCreateWithUTF8CString_nid_postfix(reinterpret_cast<const char*>(pages.Page(0)));
    Require(errno == 71 && JSStringGetLength_nid_postfix(truncatedUtf8) == 0 && JSStringGetCharactersPtr_nid_postfix(truncatedUtf8) == nullptr);
    JSStringRelease_nid_postfix(truncatedUtf8);

    auto* utf16Units = reinterpret_cast<std::uint16_t*>(pages.Page(0));
    const std::size_t unitsPerPage = pageSize / sizeof(std::uint16_t);
    for (std::size_t i = 0; i < unitsPerPage; ++i) utf16Units[i] = 'b';
    errno = 71;
    auto* truncatedUtf16 = JSStringCreateWithCharacters_nid_postfix(utf16Units, unitsPerPage + 1);
    Require(errno == 71 && JSStringGetLength_nid_postfix(truncatedUtf16) == 0 && JSStringGetCharactersPtr_nid_postfix(truncatedUtf16) == nullptr);
    JSStringRelease_nid_postfix(truncatedUtf16);

    auto* trappedChars = reinterpret_cast<std::uint16_t*>(pages.Page(2));
    trappedChars[0] = 'h';
    trappedChars[1] = 'i';
    pages.ProtectNoAccess(2);
    AccessHookState readState{
        reinterpret_cast<std::uintptr_t>(trappedChars),
        reinterpret_cast<std::uintptr_t>(trappedChars) + 2 * sizeof(std::uint16_t),
        pages.Page(2),
        pageSize,
        0,
    };
    activeReadHook = &readState;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&TestReadHook);
    auto* fromTrappedChars = JSStringCreateWithCharacters_nid_postfix(trappedChars, 2);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    activeReadHook = nullptr;
    Require(readState.hits == 1);
    Require(JSStringIsEqualToUTF8CString(fromTrappedChars, "hi"));
    JSStringRelease_nid_postfix(fromTrappedChars);

    auto* trappedUtf8 = reinterpret_cast<char*>(pages.Page(2));
    std::memcpy(trappedUtf8, "hi", 3);
    pages.ProtectNoAccess(2);
    AccessHookState utf8ReadState{
        reinterpret_cast<std::uintptr_t>(trappedUtf8),
        reinterpret_cast<std::uintptr_t>(trappedUtf8) + 3,
        pages.Page(2),
        pageSize,
        0,
    };
    activeReadHook = &utf8ReadState;
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&TestReadHook);
    auto* fromTrappedUtf8 = JSStringCreateWithUTF8CString_nid_postfix(trappedUtf8);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    activeReadHook = nullptr;
    Require(utf8ReadState.hits == 1);
    Require(JSStringIsEqualToUTF8CString(fromTrappedUtf8, "hi"));
    JSStringRelease_nid_postfix(fromTrappedUtf8);

    auto* watchedOut = reinterpret_cast<char*>(pages.Page(3));
    std::memset(watchedOut, '?', 8);
    pages.ProtectReadOnly(3);
    AccessHookState writeState{
        reinterpret_cast<std::uintptr_t>(watchedOut),
        reinterpret_cast<std::uintptr_t>(watchedOut) + 3,
        pages.Page(3),
        pageSize,
        0,
    };
    activeWriteHook = &writeState;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&TestWriteHook);
    Require(JSStringGetUTF8CString_nid_postfix(valid, watchedOut, 8) == 3);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    activeWriteHook = nullptr;
    Require(writeState.hits == 1);
    Require(std::memcmp(watchedOut, "ok", 3) == 0 && watchedOut[3] == '?');

    JSStringRelease_nid_postfix(valid);
}

int main() {
    Unicode();
    Boundaries();
    ChunkBoundaries();
    Invalid();
    NullText();
    NullHandles();
    UnmappedHandles();
    References();
    Limits();
    MaximumSize();
    Ownership();
    GuestPointerHardening();
}
