#include "prx/libc/include/Api.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "strxfrm fault check failed");
        std::fputc(10, stderr);
        std::abort();
    }
}

static std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    return static_cast<std::size_t>(size);
#endif
}

static unsigned char* ReadableThenUnreadablePages(std::size_t readable) {
    const std::size_t bytes = PageBytes();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes * (readable + 1), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(pages != nullptr);
    std::memset(pages, 'a', bytes * readable);
    DWORD previous = 0;
    Require(VirtualProtect(pages + bytes * readable, bytes, PAGE_NOACCESS, &previous) != 0);
#else
    void* mapped = mmap(nullptr, bytes * (readable + 1), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* pages = static_cast<unsigned char*>(mapped);
    std::memset(pages, 'a', bytes * readable);
    Require(mprotect(pages + bytes * readable, bytes, PROT_NONE) == 0);
#endif
    return pages;
}

static bool Faults(const char* caller, void (*call)()) {
    errno = 71;
    try {
        call();
    } catch (const std::runtime_error& error) {
        const std::string message = error.what();
        return message.starts_with(caller) && message.find("faults on") != std::string::npos && errno == 71;
    }
    return false;
}

static unsigned char* gEnd;
static unsigned char* gFirstEnd;
static std::size_t gPage;

static void NarrowUnreadableSource() { char out[8]; strxfrm_nid_postfix(out, reinterpret_cast<const char*>(gEnd), sizeof(out)); }
static void WideUnreadableSource() { char16_t out[8]; wcsxfrm_nid_postfix(out, reinterpret_cast<const char16_t*>(gEnd), 8); }
static void NarrowNoTerminator() { char out[8]; strxfrm_nid_postfix(out, reinterpret_cast<const char*>(gEnd - 6), sizeof(out)); }
static void WideNoTerminator() { char16_t out[8]; wcsxfrm_nid_postfix(out, reinterpret_cast<const char16_t*>(gEnd - 12), 8); }
static void NarrowUnreadableDestination() { strxfrm_nid_postfix(reinterpret_cast<char*>(gEnd), "abc", 8); }
static void WideUnreadableDestination() { wcsxfrm_nid_postfix(reinterpret_cast<char16_t*>(gEnd), u"abc", 8); }
static void NarrowNullSource() { char out[8]; strxfrm_nid_postfix(out, nullptr, sizeof(out)); }
static void WideNullSource() { char16_t out[8]; wcsxfrm_nid_postfix(out, nullptr, 8); }
static void NarrowNullDestination() { strxfrm_nid_postfix(nullptr, "abc", 8); }

template<class Character>
static void Controls(const Character* abc, const Character* four) {
    using Transform = std::size_t (APS5_VABI *)(Character*, const Character*, std::size_t);
    Transform transform = nullptr;
    if constexpr (sizeof(Character) == 1) transform = reinterpret_cast<Transform>(strxfrm_nid_postfix);
    else transform = reinterpret_cast<Transform>(wcsxfrm_nid_postfix);
    Character out[8];
    const auto fill = [&] { for (auto& value : out) value = static_cast<Character>(0x5a); };
    errno = 71;
    fill();
    Require(transform(out, abc, 8) == 3 && out[0] == abc[0] && out[2] == abc[2] && out[3] == 0 && out[4] == static_cast<Character>(0x5a));
    fill();
    Require(transform(out, abc, 3) == 3 && out[2] == abc[2] && out[3] == static_cast<Character>(0x5a));
    fill();
    Require(transform(out, four, 3) == 4 && out[2] == four[2] && out[3] == static_cast<Character>(0x5a));
    fill();
    Require(transform(nullptr, abc, 0) == 3 && out[0] == static_cast<Character>(0x5a));
    Require(errno == 71);
}

int main(int argc, char** argv) {
    const int only = argc > 1 ? std::atoi(argv[1]) : 0;
    const auto selected = [&](int number) { return only == 0 || only == number; };
    gPage = PageBytes();
    unsigned char* pages = ReadableThenUnreadablePages(2);
    gFirstEnd = pages + gPage;
    gEnd = pages + 2 * gPage;

    if (selected(1)) Require(Faults("strxfrm_nid_postfix", NarrowUnreadableSource));
    if (selected(2)) Require(Faults("wcsxfrm_nid_postfix", WideUnreadableSource));
    if (selected(3)) {
        std::memcpy(gEnd - 6, "abcdef", 6);
        Require(Faults("strxfrm_nid_postfix", NarrowNoTerminator));
    }
    if (selected(4)) {
        std::memcpy(gEnd - 12, u"abcdef", 12);
        Require(Faults("wcsxfrm_nid_postfix", WideNoTerminator));
    }
    if (selected(5)) Require(Faults("strxfrm_nid_postfix", NarrowUnreadableDestination));
    if (selected(6)) Require(Faults("wcsxfrm_nid_postfix", WideUnreadableDestination));
    if (selected(7)) Require(Faults("strxfrm_nid_postfix", NarrowNullSource));
    if (selected(8)) Require(Faults("wcsxfrm_nid_postfix", WideNullSource));
    if (selected(9)) Require(Faults("strxfrm_nid_postfix", NarrowNullDestination));
    if (selected(10)) Controls<char>("abc", "abcd");
    if (selected(11)) Controls<char16_t>(u"abc", u"abcd");
    if (selected(12)) {
        constexpr std::size_t length = 4000;
        std::memset(gFirstEnd - 50, 'x', length);
        std::memset(gFirstEnd - 50 + length, 0, 1);
        Require(gFirstEnd - 50 + length < gEnd);
        std::vector<char> out(length + 8, 'z');
        errno = 71;
        Require(strxfrm_nid_postfix(out.data(), reinterpret_cast<const char*>(gFirstEnd - 50), out.size()) == length);
        Require(out[length - 1] == 'x' && out[length] == 0 && out[length + 1] == 'z' && errno == 71);
    }
    return 0;
}
