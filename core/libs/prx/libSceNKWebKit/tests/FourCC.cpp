#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}


using NKWebKit::WebCoreAbi::OptionalFourCC;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

static void Require(bool value) {
    if (!value) {
        std::fprintf(stderr, "FourCC result or hidden-return ABI mismatch\n");
        std::abort();
    }
}

constexpr std::uint32_t sdkVersionsWithResultPointer[] = {0x05ffffff, 0x05000000, 0x03200000};
constexpr std::uint32_t sdkVersionsWithReturnedValue[] = {0x06000000, 0x08600000, 0x08ffffff, 0x09000000, 0x13400000, 0};

static void CheckWrittenResult(const String& string, bool engaged, std::uint32_t value) {
    struct {
        std::uint32_t before = 0x12345678;
        OptionalFourCC result;
        std::uint32_t after = 0x87654321;
    } storage;
    std::memset(&storage.result, 0xa5, sizeof(storage.result));
    const auto returned = _ZN7WebCore6FourCC10fromStringERKN3WTF6StringE(&storage.result, &string);
    Require(returned == reinterpret_cast<std::uintptr_t>(&storage.result));
    Require(storage.before == 0x12345678 && storage.after == 0x87654321);
    const auto* bytes = reinterpret_cast<const unsigned char*>(&storage.result);
    Require(bytes[0] == static_cast<unsigned char>(engaged));
    for (std::size_t index = 1; index < 4; ++index) Require(bytes[index] == 0xa5);
    if (engaged) {
        std::uint32_t actual;
        std::memcpy(&actual, bytes + 4, sizeof(actual));
        Require(actual == value);
    } else {
        for (std::size_t index = 4; index < sizeof(storage.result); ++index) Require(bytes[index] == 0xa5);
    }
}

static void CheckReturnedResult(const String& string, bool engaged, std::uint32_t value) {
    const auto* const impl = string.impl;
    const auto returned = _ZN7WebCore6FourCC10fromStringERKN3WTF6StringE(const_cast<String*>(&string), reinterpret_cast<const void*>(std::uintptr_t{1}));
    Require(string.impl == impl);
    Require(static_cast<unsigned char>(returned >> 32) == static_cast<unsigned char>(engaged));
    Require(!engaged || static_cast<std::uint32_t>(returned) == value);
}

static void Check(const String& string, bool engaged, std::uint32_t value) {
    for (const auto sdkVersion : sdkVersionsWithResultPointer) {
        ProgramSdkVersion::Set(sdkVersion);
        CheckWrittenResult(string, engaged, value);
    }
    for (const auto sdkVersion : sdkVersionsWithReturnedValue) {
        ProgramSdkVersion::Set(sdkVersion);
        CheckReturnedResult(string, engaged, value);
    }
}

static void Test(const std::u16string& text, bool engaged, std::uint32_t value) {
    for (bool wide : {false, true}) {
        std::string narrow;
        for (auto ch : text) narrow.push_back(static_cast<char>(ch));
        StringImpl impl{4, static_cast<unsigned>(text.size()), wide ? static_cast<const void*>(text.data()) : narrow.data(), wide ? 0u : 4u};
        String string(&impl);
        Check(string, engaged, value);
        string.impl = nullptr;
    }
}

static bool RejectedCall(std::uint32_t sdkVersion, void* first, const void* second) {
    ProgramSdkVersion::Set(sdkVersion);
    errno = 71;
    bool rejected = false;
    try {
        _ZN7WebCore6FourCC10fromStringERKN3WTF6StringE(first, second);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    return rejected && errno == 71;
}

static bool Rejected(const String* string) {
    OptionalFourCC result{};
    return RejectedCall(0x03200000, &result, string) && RejectedCall(0x06000000, const_cast<String*>(string), &result);
}

static bool RejectedResult(OptionalFourCC* result, const String& string) {
    return RejectedCall(0x03200000, result, &string);
}

static unsigned char* MapGuardedPage() {
    const std::size_t pageSize = HostPageSize();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(pages + pageSize, pageSize, PAGE_NOACCESS, &previous) != 0);
#else
    void* mapped = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* pages = static_cast<unsigned char*>(mapped);
    Require(mprotect(pages + pageSize, pageSize, PROT_NONE) == 0);
#endif
    return pages;
}

static void UnmapGuardedPage(unsigned char* pages) {
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, HostPageSize() * 2) == 0);
#endif
}

static void TestGuestPointers() {
    Require(Rejected(nullptr));
    Require(RejectedResult(nullptr, String()));
    Require(Rejected(reinterpret_cast<const String*>(std::uintptr_t{0x10})));
    {
        String unmapped(reinterpret_cast<StringImpl*>(std::uintptr_t{0x10}));
        Require(Rejected(&unmapped));
        unmapped.impl = nullptr;
    }
    StringImpl impl{4, 4, reinterpret_cast<const void*>(std::uintptr_t{0x10}), 4};
    String string(&impl);
    Require(Rejected(&string));
    impl.hashAndFlags = 0;
    Require(Rejected(&string));

    unsigned char* pages = MapGuardedPage();
    const std::size_t pageSize = HostPageSize();
    std::memcpy(pages + pageSize - 4, "mp4a", 4);
    impl.data = pages + pageSize - 4;
    impl.hashAndFlags = 4;
    Check(string, true, 0x6d703461);
    impl.hashAndFlags = 0;
    Require(Rejected(&string));
    const char16_t wide[] = u"mp4a";
    std::memcpy(pages + pageSize - 8, wide, 8);
    impl.data = pages + pageSize - 8;
    Check(string, true, 0x6d703461);
    Require(RejectedResult(reinterpret_cast<OptionalFourCC*>(pages + pageSize), string));
    UnmapGuardedPage(pages);
    string.impl = nullptr;
    std::puts("FourCC::fromString: unreadable strings throw and keep errno, reads stay within the four characters");
}

int main() {
    ProgramSdkVersion::Set(0);
    TestGuestPointers();
    Test(u"avc1", true, 0x61766331);
    Test(u"", false, 0);
    Test(u"abc", false, 0);
    Test(u"abcde", false, 0);
    Test(std::u16string{0, 0x7f, 1, 0x1f}, true, 0x007f3f3f);
    Test(std::u16string{0x80, 0xff, 0x20, 0x7e}, true, 0x3f3f207e);
    for (char16_t ch = 0; ch < 256; ++ch) {
        const std::uint32_t byte = ch && (ch < 32 || ch > 127) ? '?' : ch;
        Test(std::u16string{u'a', ch, u'c', u'1'}, true, 0x61006331 | (byte << 16));
    }
    const char16_t unicode[] = {0x100, 0x20ac, 0xd800, 0xdc00};
    StringImpl impl{4, 4, unicode, 0};
    String wide(&impl);
    Check(wide, true, 0x3f3f3f3f);
    wide.impl = nullptr;
    String nullString;
    Check(nullString, false, 0);
    return 0;
}
