#include "prx/libSceFont/include/Api.hpp"
#include "prx/libSceFont/include/FontTypes.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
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
        std::fprintf(stderr, "Font support glyphs check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

int main() {
    alignas(16) std::uint16_t validTable[4] = {0x0F1F, 0xF200, 0x0F03, 0xF8F0};
    alignas(16) std::uint16_t badTag[4] = {0x0F1E, 0xF200, 0x0F03, 0xF8F0};
    alignas(16) std::uint16_t badKind[4] = {0x0F1F, 0xF200, 0x0F02, 0xF8F0};
    Require(sceFontSupportGlyphs(nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontSupportGlyphs(reinterpret_cast<const FontGlyphSupport*>(badTag)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontSupportGlyphs(reinterpret_cast<const FontGlyphSupport*>(badKind)) == SCE_FONT_ERROR_FATAL);

    const auto* unreadable = reinterpret_cast<const FontGlyphSupport*>(std::uintptr_t{0x10});
    errno = 71;
    Require(sceFontSupportGlyphs(unreadable) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);

#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const auto page = static_cast<std::size_t>(info.dwPageSize);
    auto* memory = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(memory != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0);
    const auto page = static_cast<std::size_t>(pageSize);
    auto* memory = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED);
    Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    auto* partial = memory + page - 4;
    std::memcpy(partial, validTable, 4);
    errno = 71;
    Require(sceFontSupportGlyphs(reinterpret_cast<const FontGlyphSupport*>(partial)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);

    auto* exact = memory + page - sizeof(std::array<std::uint16_t, 3>);
    std::memcpy(exact, validTable, sizeof(std::array<std::uint16_t, 3>));
    Require(sceFontSupportGlyphs(reinterpret_cast<const FontGlyphSupport*>(exact)) == SCE_FONT_OK);
    Require(sceFontSupportGlyphs(reinterpret_cast<const FontGlyphSupport*>(validTable)) == SCE_FONT_OK);

#ifdef _WIN32
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(memory, page * 2) == 0);
#endif
    std::puts("Font support glyphs guest pointer tests passed");
}
