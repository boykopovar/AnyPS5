#include "prx/libSceFont/include/Api.hpp"
#include "prx/libSceFont/include/FontTypes.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cmath>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Font style frame check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static bool Near(float value, float expected) {
    return std::fabs(value - expected) < 1e-5f;
}

static void* g_watchedStylePage = nullptr;
static std::size_t g_watchedStylePageSize = 0;
static unsigned g_watchedStyleHooks = 0;

static void ReopenWatchedStylePage(std::uintptr_t address, std::size_t) {
    if (!g_watchedStylePage) return;
    const auto base = reinterpret_cast<std::uintptr_t>(g_watchedStylePage);
    if (address >= base && address < base + g_watchedStylePageSize) {
        ++g_watchedStyleHooks;
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(g_watchedStylePage, g_watchedStylePageSize, PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(g_watchedStylePage, g_watchedStylePageSize, PROT_READ | PROT_WRITE) == 0);
#endif
    }
    errno = 97;
}

static void CheckGuestPointers() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = static_cast<std::size_t>(info.dwPageSize);
    auto* region = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 5, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(region != nullptr);
    DWORD previous = 0;
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* region = static_cast<unsigned char*>(mmap(nullptr, page * 5, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(region != MAP_FAILED);
#endif
    auto* roPage = region + page;
    auto* rw2Page = region + page * 2;
    auto* guardPage = region + page * 3;
    auto* watchedPage = region + page * 4;

    auto* straddlingInit = reinterpret_cast<FontStyleFrame*>(guardPage - 16);
    std::memset(straddlingInit, 0xAA, 16);
#ifdef _WIN32
    Require(VirtualProtect(guardPage, page, PAGE_NOACCESS, &previous) != 0);
#else
    Require(mprotect(guardPage, page, PROT_NONE) == 0);
#endif

    errno = 81;
    Require(sceFontStyleFrameInit(straddlingInit) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 81);
    for (std::size_t i = 0; i < 16; ++i) {
        Require(reinterpret_cast<unsigned char*>(straddlingInit)[i] == 0xAA);
    }

    auto* splitScale = reinterpret_cast<FontStyleFrame*>(roPage - offsetof(FontStyleFrame, scalePixelH));
    Require(sceFontStyleFrameInit(splitScale) == SCE_FONT_OK);
    splitScale->scaleUnit = 7;
    splitScale->scalePixelW = 11.0f;
#ifdef _WIN32
    Require(VirtualProtect(roPage, page, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(roPage, page, PROT_READ) == 0);
#endif
    errno = 82;
    Require(sceFontStyleFrameSetScalePixel(splitScale, 32.0f, 16.0f) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 82);
    Require(splitScale->scaleUnit == 7 && Near(splitScale->scalePixelW, 11.0f) && splitScale->flags1 == 0);

#ifdef _WIN32
    Require(VirtualProtect(roPage, page, PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(roPage, page, PROT_READ | PROT_WRITE) == 0);
#endif
    auto* splitDpi = reinterpret_cast<FontStyleFrame*>(roPage - offsetof(FontStyleFrame, vDpi));
    Require(sceFontStyleFrameInit(splitDpi) == SCE_FONT_OK);
#ifdef _WIN32
    Require(VirtualProtect(roPage, page, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(roPage, page, PROT_READ) == 0);
#endif
    errno = 83;
    Require(sceFontStyleFrameSetResolutionDpi(splitDpi, 144, 144) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 83);
    Require(splitDpi->hDpi == 72);

    FontStyleFrame valid{};
    Require(sceFontStyleFrameInit(&valid) == SCE_FONT_OK);
    Require(sceFontStyleFrameSetScalePixel(&valid, 32.0f, 16.0f) == SCE_FONT_OK);
    Require(sceFontStyleFrameSetEffectWeight(&valid, 1.02f, 1.01f, 0) == SCE_FONT_OK);
    float outW = -5.0f;
    std::uint32_t outH = 999;
    errno = 84;
    Require(sceFontStyleFrameGetScalePixel(&valid, &outW, reinterpret_cast<float*>(roPage)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(Near(outW, -5.0f));
    Require(sceFontStyleFrameGetResolutionDpi(&valid, &outH, reinterpret_cast<std::uint32_t*>(roPage)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(outH == 999);
    Require(sceFontStyleFrameGetEffectWeight(&valid, &outW, nullptr, reinterpret_cast<std::uint32_t*>(roPage)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(Near(outW, -5.0f));
    Require(errno == 84);

    auto* watchedFrame = reinterpret_cast<FontStyleFrame*>(watchedPage);
    std::memset(watchedFrame, 0, sizeof(*watchedFrame));
#ifdef _WIN32
    Require(VirtualProtect(watchedPage, page, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(watchedPage, page, PROT_READ) == 0);
#endif
    g_watchedStylePage = watchedPage;
    g_watchedStylePageSize = page;
    g_watchedStyleHooks = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(ReopenWatchedStylePage);
    errno = 85;
    Require(sceFontStyleFrameInit(watchedFrame) == SCE_FONT_OK);
    Require(errno == 85 && g_watchedStyleHooks >= 1);

#ifdef _WIN32
    Require(VirtualProtect(watchedPage, page, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(watchedPage, page, PROT_READ) == 0);
#endif
    g_watchedStyleHooks = 0;
    errno = 86;
    Require(sceFontStyleFrameSetScalePixel(watchedFrame, 24.0f, 12.0f) == SCE_FONT_OK);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    g_watchedStylePage = nullptr;
    Require(errno == 86 && g_watchedStyleHooks >= 1);
    float gotW = 0.0f;
    float gotH = 0.0f;
    Require(sceFontStyleFrameGetScalePixel(watchedFrame, &gotW, &gotH) == SCE_FONT_OK && Near(gotW, 24.0f) && Near(gotH, 12.0f));

    const auto nearMax = std::numeric_limits<std::uintptr_t>::max() - 4;
    errno = 87;
    Require(sceFontStyleFrameSetScalePixel(reinterpret_cast<FontStyleFrame*>(nearMax), 8.0f, 6.0f) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 87);
    (void)rw2Page;

#ifdef _WIN32
    Require(VirtualFree(region, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(region, page * 5) == 0);
#endif
}

int main() {
    Require(sceFontStyleFrameInit(nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    FontStyleFrame frame{};
    float w = -1.0f;
    float h = -1.0f;
    Require(sceFontStyleFrameSetScalePixel(&frame, 32.0f, 16.0f) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameGetScalePixel(&frame, &w, &h) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameUnsetScale(&frame) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameSetResolutionDpi(&frame, 96, 96) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameSetEffectSlant(&frame, 0.5f) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameUnsetEffectSlant(&frame) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameUnsetEffectWeight(&frame) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameGetScalePoint(&frame, &w, &h) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameGetEffectSlant(&frame, &w) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameGetEffectWeight(&frame, &w, &h, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(w == -1.0f && h == -1.0f);

    Require(sceFontStyleFrameInit(&frame) == SCE_FONT_OK);
    std::uint32_t hDpi = 0;
    std::uint32_t vDpi = 0;
    Require(sceFontStyleFrameGetResolutionDpi(&frame, &hDpi, &vDpi) == SCE_FONT_OK && hDpi == 72 && vDpi == 72);
    Require(sceFontStyleFrameGetResolutionDpi(&frame, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontStyleFrameGetResolutionDpi(&frame, reinterpret_cast<std::uint32_t*>(0x10), &vDpi) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontStyleFrameGetResolutionDpi(&frame, &hDpi, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontStyleFrameGetScalePixel(&frame, &w, &h) == SCE_FONT_ERROR_UNSET_PARAMETER);
    Require(sceFontStyleFrameGetScalePoint(&frame, &w, &h) == SCE_FONT_ERROR_UNSET_PARAMETER);

    Require(sceFontStyleFrameSetScalePixel(&frame, 32.0f, 16.0f) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetScalePixel(&frame, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontStyleFrameGetScalePixel(&frame, reinterpret_cast<float*>(0x10), &h) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontStyleFrameGetScalePixel(&frame, &w, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontStyleFrameGetScalePixel(&frame, &w, &h) == SCE_FONT_OK && Near(w, 32.0f) && Near(h, 16.0f));
    Require(sceFontStyleFrameGetScalePoint(&frame, &w, &h) == SCE_FONT_OK && Near(w, 32.0f) && Near(h, 16.0f));
    Require(sceFontStyleFrameGetScalePoint(&frame, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontStyleFrameGetScalePoint(&frame, reinterpret_cast<float*>(0x10), &h) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontStyleFrameGetScalePoint(&frame, &w, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontStyleFrameSetResolutionDpi(&frame, 144, 0) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetResolutionDpi(&frame, &hDpi, &vDpi) == SCE_FONT_OK && hDpi == 144 && vDpi == 72);
    hDpi = 0;
    vDpi = 0;
    Require(sceFontStyleFrameGetResolutionDpi(&frame, &hDpi, nullptr) == SCE_FONT_OK && hDpi == 144);
    Require(sceFontStyleFrameGetResolutionDpi(&frame, nullptr, &vDpi) == SCE_FONT_OK && vDpi == 72);
    Require(sceFontStyleFrameGetScalePoint(&frame, &w, &h) == SCE_FONT_OK && Near(w, 16.0f) && Near(h, 16.0f));
    Require(sceFontStyleFrameSetScalePoint(&frame, 12.0f, 10.0f) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetScalePixel(&frame, &w, nullptr) == SCE_FONT_OK && Near(w, 24.0f));
    Require(sceFontStyleFrameGetScalePoint(&frame, nullptr, &h) == SCE_FONT_OK && Near(h, 10.0f));
    Require(sceFontStyleFrameUnsetScale(&frame) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetScalePixel(&frame, &w, &h) == SCE_FONT_ERROR_UNSET_PARAMETER);

    float slant = -9.0f;
    Require(sceFontStyleFrameGetEffectSlant(&frame, &slant) == SCE_FONT_ERROR_UNSET_PARAMETER);
    Require(sceFontStyleFrameSetEffectSlant(&frame, 2.0f) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetEffectSlant(&frame, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontStyleFrameGetEffectSlant(&frame, reinterpret_cast<float*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontStyleFrameGetEffectSlant(&frame, &slant) == SCE_FONT_OK && Near(slant, 1.0f));
    Require(sceFontStyleFrameSetEffectSlant(&frame, -3.0f) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetEffectSlant(&frame, &slant) == SCE_FONT_OK && Near(slant, -1.0f));
    Require(sceFontStyleFrameSetEffectSlant(&frame, -0.25f) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetEffectSlant(&frame, &slant) == SCE_FONT_OK && Near(slant, -0.25f));
    Require(sceFontStyleFrameUnsetEffectSlant(&frame) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetEffectSlant(&frame, &slant) == SCE_FONT_ERROR_UNSET_PARAMETER);

    float weightX = -9.0f;
    float weightY = -9.0f;
    std::uint32_t mode = 9;
    Require(sceFontStyleFrameGetEffectWeight(&frame, &weightX, &weightY, &mode) == SCE_FONT_ERROR_UNSET_PARAMETER);
    Require(sceFontStyleFrameSetEffectWeight(&frame, 1.02f, 1.02f, 1) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameGetEffectWeight(&frame, &weightX, &weightY, &mode) == SCE_FONT_ERROR_UNSET_PARAMETER);
    Require(sceFontStyleFrameSetEffectWeight(&frame, 1.5f, 0.5f, 0) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetEffectWeight(&frame, nullptr, nullptr, nullptr) == SCE_FONT_ERROR_INVALID_PARAMETER);
    errno = 71;
    Require(sceFontStyleFrameGetEffectWeight(&frame, reinterpret_cast<float*>(0x10), &weightY, &mode) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontStyleFrameGetEffectWeight(&frame, &weightX, reinterpret_cast<float*>(0x10), &mode) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    errno = 71;
    Require(sceFontStyleFrameGetEffectWeight(&frame, &weightX, &weightY, reinterpret_cast<std::uint32_t*>(0x10)) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    Require(sceFontStyleFrameGetEffectWeight(&frame, &weightX, &weightY, &mode) == SCE_FONT_OK && Near(weightX, 1.04f) && Near(weightY, 0.96f) && mode == 0);
    Require(sceFontStyleFrameSetEffectWeight(&frame, 1.02f, 0.99f, 0) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetEffectWeight(&frame, &weightX, nullptr, nullptr) == SCE_FONT_OK && Near(weightX, 1.02f));
    Require(sceFontStyleFrameUnsetEffectWeight(&frame) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetEffectWeight(&frame, &weightX, &weightY, &mode) == SCE_FONT_ERROR_UNSET_PARAMETER);

    Require(sceFontStyleFrameSetScalePixel(&frame, 8.0f, 6.0f) == SCE_FONT_OK);
    Require(sceFontStyleFrameSetEffectSlant(&frame, 0.5f) == SCE_FONT_OK);
    Require(sceFontStyleFrameSetEffectWeight(&frame, 1.01f, 1.01f, 0) == SCE_FONT_OK);
    Require(sceFontStyleFrameUnsetEffectSlant(&frame) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetScalePixel(&frame, &w, &h) == SCE_FONT_OK && Near(w, 8.0f) && Near(h, 6.0f));
    Require(sceFontStyleFrameGetEffectWeight(&frame, &weightX, nullptr, nullptr) == SCE_FONT_OK && Near(weightX, 1.01f));
    Require(sceFontStyleFrameSetEffectSlant(&frame, 0.5f) == SCE_FONT_OK);
    Require(sceFontStyleFrameUnsetEffectWeight(&frame) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetEffectSlant(&frame, &slant) == SCE_FONT_OK && Near(slant, 0.5f));
    Require(sceFontStyleFrameGetScalePixel(&frame, &w, nullptr) == SCE_FONT_OK && Near(w, 8.0f));
    Require(sceFontStyleFrameUnsetScale(&frame) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetEffectSlant(&frame, &slant) == SCE_FONT_OK && Near(slant, 0.5f));

    Require(sceFontStyleFrameSetScalePoint(&frame, 8.0f, 6.0f) == SCE_FONT_OK);
    Require(sceFontStyleFrameSetEffectWeight(&frame, 1.01f, 1.01f, 0) == SCE_FONT_OK);
    Require(sceFontStyleFrameInit(&frame) == SCE_FONT_OK);
    Require(sceFontStyleFrameGetScalePixel(&frame, &w, &h) == SCE_FONT_ERROR_UNSET_PARAMETER);
    Require(sceFontStyleFrameGetEffectSlant(&frame, &slant) == SCE_FONT_ERROR_UNSET_PARAMETER);
    Require(sceFontStyleFrameGetEffectWeight(&frame, &weightX, &weightY, &mode) == SCE_FONT_ERROR_UNSET_PARAMETER);

    auto* const unmapped = reinterpret_cast<FontStyleFrame*>(0x10);
    errno = 71;
    Require(sceFontStyleFrameInit(unmapped) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameSetScalePixel(unmapped, 8.0f, 6.0f) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameSetScalePoint(unmapped, 8.0f, 6.0f) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameSetResolutionDpi(unmapped, 96, 96) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameSetEffectSlant(unmapped, 0.5f) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameSetEffectWeight(unmapped, 1.01f, 1.01f, 0) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameUnsetScale(unmapped) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameUnsetEffectSlant(unmapped) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameUnsetEffectWeight(unmapped) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameGetScalePixel(unmapped, &w, &h) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameGetScalePoint(unmapped, &w, &h) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameGetResolutionDpi(unmapped, &hDpi, &vDpi) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameGetEffectSlant(unmapped, &slant) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(sceFontStyleFrameGetEffectWeight(unmapped, &weightX, &weightY, &mode) == SCE_FONT_ERROR_INVALID_PARAMETER);
    Require(errno == 71);
    CheckGuestPointers();
    return 0;
}
