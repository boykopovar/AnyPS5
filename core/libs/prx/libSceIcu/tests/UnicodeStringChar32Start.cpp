#include "prx/libSceIcu/libSceIcu.hpp"
#include "unicode/unistr.h"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <source_location>
#include <string>
#include <type_traits>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static_assert(std::is_same_v<decltype(&_ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix),
                             std::int32_t (APS5_VABI*)(const void*, std::int32_t)>);

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "UnicodeString::getChar32Start check failed at line %u\n", location.line());
    std::abort();
}

struct alignas(8) GuestString {
    std::array<unsigned char, 64> Raw{};
};

GuestString Stack(const std::u16string& text) {
    GuestString result;
    const auto flags = static_cast<std::int16_t>((text.size() << 5) | 2);
    std::memcpy(result.Raw.data() + 8, &flags, sizeof(flags));
    std::memcpy(result.Raw.data() + 10, text.data(), text.size() * sizeof(char16_t));
    return result;
}

GuestString Heap(const std::u16string& text, bool large) {
    GuestString result;
    const auto length = static_cast<std::int32_t>(text.size());
    const auto flags = static_cast<std::int16_t>(large ? 0xffe0 : length << 5);
    const char16_t* storage = text.data();
    std::memcpy(result.Raw.data() + 8, &flags, sizeof(flags));
    std::memcpy(result.Raw.data() + 12, &length, sizeof(length));
    std::memcpy(result.Raw.data() + 24, &storage, sizeof(storage));
    return result;
}

void Check(const GuestString& guest, const icu::UnicodeString& expected) {
    const auto saved = guest.Raw;
    const auto length = expected.length();
    for (std::int32_t offset = -2; offset <= length + 2; ++offset) {
        errno = 73;
        Require(_ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(&guest, offset) == expected.getChar32Start(offset));
        Require(errno == 73);
    }
    for (const auto offset : {std::numeric_limits<std::int32_t>::min(), std::numeric_limits<std::int32_t>::max()}) {
        Require(_ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(&guest, offset) == expected.getChar32Start(offset));
    }
    Require(guest.Raw == saved);
}

template<class TCall>
void Rejects(TCall call) {
    errno = 73;
    try {
        call();
    } catch (const std::exception&) {
        Require(errno == 73);
        return;
    }
    Require(false);
}

void InvalidMemory() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const auto page = static_cast<std::size_t>(info.dwPageSize);
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous));
#else
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* memory = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE,
                                                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    const auto empty = Stack(u"");
    std::memcpy(memory + page - sizeof(empty), &empty, sizeof(empty));
    Require(_ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(memory + page - sizeof(empty), 0) == 0);
    for (std::size_t available = 0; available < sizeof(empty); ++available) {
        if (available) std::memcpy(memory + page - available, &empty, available);
        Rejects([&] { _ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(memory + page - available, 0); });
    }
    const std::u16string text = u"abc";
    auto partial = Heap(text, false);
    const auto* storage = reinterpret_cast<const char16_t*>(memory + page - sizeof(char16_t));
    std::memcpy(partial.Raw.data() + 24, &storage, sizeof(storage));
    Rejects([&] { _ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(&partial, 0); });
#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE));
#else
    Require(munmap(memory, page * 2) == 0);
#endif
}

}

int main() {
    const std::u16string malformed{char16_t{0xdc00}, u'a', char16_t{0xd800}, char16_t{0xd801}, char16_t{0xdc01}, char16_t{0xdc02}};
    std::u16string large(1100, u'x');
    large[255] = 0xd83d;
    large[256] = 0xde00;
    const std::vector<std::u16string> texts{u"", u"a", u"a\U0001f600b", u"\U00010000\U0010ffff", malformed,
                                          std::u16string(27, u'z'), std::u16string(28, u'z'), large};
    for (const auto& text : texts) {
        const icu::UnicodeString expected(text.data(), static_cast<std::int32_t>(text.size()));
        if (text.size() <= 27) Check(Stack(text), expected);
        if (text.size() <= 0x3ff) Check(Heap(text, false), expected);
        Check(Heap(text, true), expected);
    }
    const auto pair = Stack(u"a\U0001f600b");
    Require(_ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(&pair, 2) == 1);
    Require(_ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(&pair, 3) == 3);
    Require(_ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(&pair, 4) == 0);
    for (const auto flags : {std::int16_t{1}, std::int16_t{16}}) {
        GuestString state;
        std::memset(state.Raw.data(), 0xa5, state.Raw.size());
        std::memcpy(state.Raw.data() + 8, &flags, sizeof(flags));
        icu::UnicodeString expected;
        if (flags == 1) expected.setToBogus();
        else expected.getBuffer(0);
        Check(state, expected);
    }
    Rejects([&] { _ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(nullptr, 0); });
    const auto* bad = reinterpret_cast<const char16_t*>(std::uintptr_t{0x10});
    Rejects([&] { _ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(bad, 0); });
    const std::u16string text = u"abc";
    auto dangling = Heap(text, false);
    std::memcpy(dangling.Raw.data() + 24, &bad, sizeof(bad));
    Rejects([&] { _ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(&dangling, 0); });
    auto negative = Heap(text, true);
    const std::int32_t minusOne = -1;
    std::memcpy(negative.Raw.data() + 12, &minusOne, sizeof(minusOne));
    Rejects([&] { _ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(&negative, 0); });
    auto oversized = Stack(u"");
    const std::int16_t flags = (28 << 5) | 2;
    std::memcpy(oversized.Raw.data() + 8, &flags, sizeof(flags));
    Rejects([&] { _ZNK6icu_6813UnicodeString14getChar32StartEi_nid_postfix(&oversized, 0); });
    InvalidMemory();
}
