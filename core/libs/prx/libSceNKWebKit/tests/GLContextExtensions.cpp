#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <source_location>
#include <string>
#include <type_traits>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "GLContext extension check failed at line %u\n", location.line());
        std::abort();
    }
}

using Query = bool (APS5_VABI *)(const char*, const char*);
static_assert(std::is_same_v<decltype(&_ZN7WebCore9GLContext20isExtensionSupportedEPKcS2_), Query>);
constexpr Query IsSupported = &_ZN7WebCore9GLContext20isExtensionSupportedEPKcS2_;

void RequireThrows(const char* list, const char* extension) {
    bool threw = false;
    try {
        IsSupported(list, extension);
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw);
}

unsigned char* MapGuardedPage() {
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(pages + 4096, 4096, PAGE_NOACCESS, &previous) != 0);
#else
    void* mapped = mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* pages = static_cast<unsigned char*>(mapped);
    Require(mprotect(pages + 4096, 4096, PROT_NONE) == 0);
#endif
    return pages;
}

void UnmapGuardedPage(unsigned char* pages) {
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, 8192) == 0);
#endif
}

}

int main() {
    try {
        Require(IsSupported("EXT_x", "EXT_x"));
        Require(IsSupported("EXT_a EXT_x EXT_z", "EXT_x"));
        Require(IsSupported("EXT_a EXT_x EXT_z", "EXT_a"));
        Require(IsSupported("EXT_a EXT_x EXT_z", "EXT_z"));
        Require(!IsSupported("EXT_xy", "EXT_x"));
        Require(!IsSupported("EXT_xy EXT_z", "EXT_x"));
        Require(IsSupported("EXT_xy EXT_x", "EXT_x"));
        Require(IsSupported("PREFIX_EXT_x", "EXT_x"));
        Require(!IsSupported("EXT_X", "EXT_x"));
        Require(!IsSupported("", "EXT_x"));
        Require(!IsSupported("EXT_a EXT_z", "EXT_x"));
        Require(!IsSupported("EXT_x\tEXT_z", "EXT_x"));
        Require(IsSupported("  EXT_x  EXT_z ", "EXT_x"));
        Require(IsSupported("EXT_a EXT_z", "EXT_a EXT_z"));
        Require(!IsSupported(nullptr, "EXT_x"));
        Require(!IsSupported(nullptr, nullptr));
        Require(!IsSupported(nullptr, ""));
        Require(IsSupported("", ""));
        Require(IsSupported(" ", ""));
        Require(IsSupported(" EXT_x", ""));
        const std::string longPrefix = "EXT_x " + std::string(70000, 'a');
        Require(IsSupported(longPrefix.c_str(), "EXT_x"));
        const std::string longSuffix = std::string(70000, 'a') + " EXT_x";
        Require(IsSupported(longSuffix.c_str(), "EXT_x"));
        const std::string longMissing(70000, 'a');
        Require(!IsSupported(longMissing.c_str(), "EXT_x"));
        alignas(4096) char straddlingList[8192 + 8] = {};
        std::memset(straddlingList, 'a', sizeof(straddlingList) - 1);
        std::memcpy(straddlingList + 4093, " EXT_x ", 7);
        Require(IsSupported(straddlingList, "EXT_x"));
        Require(!IsSupported("aaa", "aa"));
        Require(IsSupported("aa", "aa"));
        Require(IsSupported("aaaa", "aa"));
        Require(!IsSupported("aaab", "aa"));
        Require(IsSupported("xaa", "aa"));
        Require(IsSupported("xaa ", "aa"));
        Require(!IsSupported("aaa a", "aa"));
        const std::string strideChunk(4096, 'a');
        Require(IsSupported(strideChunk.c_str(), "aa"));
        unsigned char* guarded = MapGuardedPage();
        std::memcpy(guarded, "EXT_x ", 6);
        std::memset(guarded + 6, 'a', 4096 - 6);
        RequireThrows(reinterpret_cast<const char*>(guarded), "EXT_x");
        UnmapGuardedPage(guarded);
        RequireThrows("EXT_x", nullptr);
        RequireThrows("", nullptr);
        RequireThrows("EXT_x", "");
        RequireThrows("EXT_x ", "");
        RequireThrows("\tEXT_x", "");
        RequireThrows("EXT_x", reinterpret_cast<const char*>(1));
        RequireThrows("EXT_x EXT_z", reinterpret_cast<const char*>(0xdeadbeefull));
        RequireThrows(reinterpret_cast<const char*>(1), "EXT_x");
        RequireThrows(reinterpret_cast<const char*>(0xdeadbeefull), "EXT_x");
        RequireThrows(reinterpret_cast<const char*>(1), "");
    } catch (const std::exception& error) {
        std::fprintf(stderr, "GLContext extension query unexpectedly threw: %s\n", error.what());
        return 1;
    }
}
