#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceJsc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>
#include <initializer_list>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "OpaqueJSString check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static String Latin1(std::string_view text) {
    return _ZN3WTF10StringImpl6createEPKhj(reinterpret_cast<const unsigned char*>(text.data()), static_cast<unsigned>(text.size()));
}

static String UTF16(std::u16string_view text) {
    return _ZN3WTF10StringImpl6createEPKDsj(text.data(), static_cast<unsigned>(text.size()));
}

static unsigned char* MapReadOnlyPage(const String& value) {
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr);
    std::memcpy(page, &value, sizeof(value));
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* page = static_cast<unsigned char*>(mapped);
    std::memcpy(page, &value, sizeof(value));
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
    return page;
}

static void UnmapPage(unsigned char* page) {
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, 4096) == 0);
#endif
}

static unsigned char* MapReadOnlyBytes(const void* data, std::size_t size) {
    Require(size <= 4096);
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr);
    std::memcpy(page, data, size);
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* page = static_cast<unsigned char*>(mapped);
    std::memcpy(page, data, size);
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
    return page;
}

static void Expect(const GuestJSString* string, std::u16string_view expected) {
    Require(string);
    Require(!string->nullString);
    Require(string->references.load() == 1);
    Require(JSStringGetLength_nid_postfix(string) == expected.size());
    const auto* characters = JSStringGetCharactersPtr_nid_postfix(string);
    for (std::size_t i = 0; i < expected.size(); ++i) Require(characters[i] == expected[i]);
}

static StringImpl g_mutatedImpl{};
static bool g_mutateImpl = false;

static void MutatingReadHook(std::uintptr_t address, std::size_t) {
    if (!g_mutateImpl || address != reinterpret_cast<std::uintptr_t>(g_mutatedImpl.data)) return;
    g_mutateImpl = false;
    g_mutatedImpl.data = reinterpret_cast<const void*>(std::uintptr_t{0x10});
}

static void ExpectCopy(const String& copy, std::u16string_view expected, bool latin1) {
    Require(copy.impl && copy.impl->length == expected.size());
    Require(copy.impl->refCount == 2);
    Require(((copy.impl->hashAndFlags & 4) != 0) == latin1);
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const auto unit = latin1 ? static_cast<const unsigned char*>(copy.impl->data)[i] : static_cast<const char16_t*>(copy.impl->data)[i];
        Require(unit == expected[i]);
    }
}

static void CheckIsolatedCopy(NKWebKit::OpaqueJSStringPtr source, std::u16string_view expected, bool latin1) {
    Expect(source.ptr, expected);
    const String first = _ZNK14OpaqueJSString6stringEv(source.ptr);
    const String second = _ZNK14OpaqueJSString6stringEv(source.ptr);
    Expect(source.ptr, expected);
    ExpectCopy(first, expected, latin1);
    ExpectCopy(second, expected, latin1);
    Require(first.impl != second.impl && first.impl->data != second.impl->data);
    Require(first.impl->data != source.ptr->characters.data() && second.impl->data != source.ptr->characters.data());

    source.ptr->characters[0] = '!';
    JSStringRelease_nid_postfix(source.ptr);
    source.ptr = nullptr;
    ExpectCopy(first, expected, latin1);
    ExpectCopy(second, expected, latin1);
}

static void CheckString() {
    {
        const String latin1 = Latin1(std::string_view("a\0\xe9", 3));
        CheckIsolatedCopy(_ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(&latin1), std::u16string_view(u"a\0\u00e9", 3), true);
    }
    {
        String wide = UTF16(u"caf\u00e9");
        CheckIsolatedCopy(_ZN14OpaqueJSString9tryCreateEON3WTF6StringE(&wide), u"caf\u00e9", false);
        Require(!wide.impl);
    }
    CheckIsolatedCopy(NKWebKit::OpaqueJSStringPtr(JSStringCreateWithUTF8CString_nid_postfix("abc")), u"abc", true);
    CheckIsolatedCopy(NKWebKit::OpaqueJSStringPtr(JSStringCreateWithUTF8CString_nid_postfix("caf\xc3\xa9")), u"caf\u00e9", false);
    {
        constexpr std::uint16_t units[] = {0x41, 0, 0xd800, 0x42, 0xdc00};
        constexpr char16_t expected[] = {u'A', 0, 0xd800, u'B', 0xdc00};
        CheckIsolatedCopy(NKWebKit::OpaqueJSStringPtr(JSStringCreateWithCharacters_nid_postfix(units, 5)), {expected, 5}, false);
    }
    {
        const std::uint16_t terminator = 0;
        NKWebKit::OpaqueJSStringPtr nullString(JSStringCreateWithCharacters_nid_postfix(nullptr, 0));
        Require(nullString.ptr && nullString.ptr->nullString);
        Require(!_ZNK14OpaqueJSString6stringEv(nullString.ptr).impl);
        NKWebKit::OpaqueJSStringPtr empty(JSStringCreateWithCharacters_nid_postfix(&terminator, 0));
        Expect(empty.ptr, u"");
        const String copy = _ZNK14OpaqueJSString6stringEv(empty.ptr);
        Require(copy.impl && copy.impl->length == 0 && copy.impl == Latin1("").impl);
    }
    for (const GuestJSString* handle : {static_cast<const GuestJSString*>(nullptr), reinterpret_cast<const GuestJSString*>(std::uintptr_t{0x10})}) {
        bool threw = false;
        try {
            _ZNK14OpaqueJSString6stringEv(handle);
        } catch (const GuestFaultError&) {
            threw = true;
        }
        Require(threw);
    }
}

int main() {
    CheckString();
    {
        String null;
        Require(!_ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(&null).ptr);
        Require(!_ZN14OpaqueJSString9tryCreateEON3WTF6StringE(&null).ptr);
    }
    {
        String empty = Latin1("");
        auto result = _ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(&empty);
        Expect(result.ptr, u"");
    }
    {
        String latin1 = Latin1("caf\xe9");
        auto result = _ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(&latin1);
        Expect(result.ptr, u"café");
        Require(latin1.impl && latin1.impl->length == 4);
    }
    {
        String wide = UTF16(u"あ\U0001F600");
        auto result = _ZN14OpaqueJSString9tryCreateEON3WTF6StringE(&wide);
        Expect(result.ptr, u"あ\U0001F600");
        Require(!wide.impl);
        JSStringRetain_nid_postfix(result.ptr);
        JSStringRelease_nid_postfix(result.ptr);
        Require(result.ptr->references.load() == 1);
    }
    bool threw = false;
    try {
        _ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(nullptr);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
    {
        String source = Latin1("abc");
        StringImpl* const impl = source.impl;
        const unsigned before = impl->refCount;
        bool constThrew = false;
        try {
            _ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(reinterpret_cast<const String*>(std::uintptr_t{0x10}));
        } catch (const std::invalid_argument&) {
            constThrew = true;
        }
        Require(constThrew);
        bool moveThrew = false;
        try {
            _ZN14OpaqueJSString9tryCreateEON3WTF6StringE(reinterpret_cast<String*>(std::uintptr_t{0x10}));
        } catch (const std::invalid_argument&) {
            moveThrew = true;
        }
        Require(moveThrew);
        unsigned char* page = MapReadOnlyPage(source);
        auto* readOnly = reinterpret_cast<const String*>(page);
        auto result = _ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(readOnly);
        Expect(result.ptr, u"abc");
        bool unwritableThrew = false;
        try {
            _ZN14OpaqueJSString9tryCreateEON3WTF6StringE(const_cast<String*>(readOnly));
        } catch (const std::invalid_argument&) {
            unwritableThrew = true;
        }
        Require(unwritableThrew);
        StringImpl* stored = nullptr;
        std::memcpy(&stored, page, sizeof(stored));
        Require(stored == impl);
        UnmapPage(page);
        Require(source.impl == impl && impl->refCount == before);
    }
    {
        StringImpl* const badImpl = reinterpret_cast<StringImpl*>(std::uintptr_t{0x10});
        alignas(String) unsigned char raw[sizeof(String)];
        std::memcpy(raw, &badImpl, sizeof(badImpl));
        auto* badString = reinterpret_cast<const String*>(raw);
        bool implThrew = false;
        try {
            _ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(badString);
        } catch (const std::invalid_argument&) {
            implThrew = true;
        }
        Require(implThrew);
        bool implMoveThrew = false;
        try {
            _ZN14OpaqueJSString9tryCreateEON3WTF6StringE(const_cast<String*>(badString));
        } catch (const std::invalid_argument&) {
            implMoveThrew = true;
        }
        Require(implMoveThrew);
        StringImpl fake{};
        fake.refCount = 4;
        fake.length = 3;
        fake.data = reinterpret_cast<const void*>(std::uintptr_t{0x10});
        fake.hashAndFlags = 4;
        String badCharacters{&fake};
        bool charactersThrew = false;
        try {
            _ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(&badCharacters);
        } catch (const std::invalid_argument&) {
            charactersThrew = true;
        }
        Require(charactersThrew);
    }
    {
        g_mutatedImpl = StringImpl{};
        g_mutatedImpl.refCount = 4;
        g_mutatedImpl.length = 3;
        g_mutatedImpl.data = "abc";
        g_mutatedImpl.hashAndFlags = 4;
        String mutableString{&g_mutatedImpl};
        g_mutateImpl = true;
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&MutatingReadHook);
        auto result = _ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(&mutableString);
        GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
        g_mutateImpl = false;
        Expect(result.ptr, u"abc");
    }
    {
        StringImpl huge{};
        huge.refCount = 4;
        huge.length = 0x7ffffff3;
        huge.data = reinterpret_cast<const void*>(std::uintptr_t{0x10});
        huge.hashAndFlags = 0;
        String hugeString{&huge};
        bool hugeThrew = false;
        try {
            _ZN14OpaqueJSString9tryCreateERKN3WTF6StringE(&hugeString);
        } catch (const std::invalid_argument&) {
            hugeThrew = true;
        }
        Require(hugeThrew);
    }
    {
        StringImpl readOnlyHeader{};
        readOnlyHeader.refCount = 4;
        readOnlyHeader.length = 3;
        readOnlyHeader.data = "abc";
        readOnlyHeader.hashAndFlags = 4;
        unsigned char* page = MapReadOnlyBytes(&readOnlyHeader, sizeof(readOnlyHeader));
        String readOnlyImpl{reinterpret_cast<StringImpl*>(page)};
        bool headerThrew = false;
        try {
            _ZN14OpaqueJSString9tryCreateEON3WTF6StringE(&readOnlyImpl);
        } catch (const std::invalid_argument&) {
            headerThrew = true;
        }
        Require(headerThrew);
        Require(readOnlyImpl.impl == reinterpret_cast<StringImpl*>(page));
        readOnlyImpl.impl = nullptr;
        UnmapPage(page);
    }
    return 0;
}
