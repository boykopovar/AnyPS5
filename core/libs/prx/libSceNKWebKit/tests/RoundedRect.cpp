#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "RoundedRect check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static WebCore::LayoutRect MakeRect(int x, int y, int width, int height) {
    WebCore::LayoutRect rect{};
    rect.m_location.m_x.m_value = x;
    rect.m_location.m_y.m_value = y;
    rect.m_size.m_width.m_value = width;
    rect.m_size.m_height.m_value = height;
    return rect;
}

static WebCore::RoundedRect::Radii MakeRadii(int seed) {
    WebCore::RoundedRect::Radii radii{};
    radii.m_topLeft.m_width.m_value = seed + 1;
    radii.m_topLeft.m_height.m_value = seed + 2;
    radii.m_topRight.m_width.m_value = seed + 3;
    radii.m_topRight.m_height.m_value = seed + 4;
    radii.m_bottomLeft.m_width.m_value = seed + 5;
    radii.m_bottomLeft.m_height.m_value = seed + 6;
    radii.m_bottomRight.m_width.m_value = seed + 7;
    radii.m_bottomRight.m_height.m_value = seed + 8;
    return radii;
}

static void CheckEqual(const WebCore::RoundedRect& actual, const WebCore::LayoutRect& rect, const WebCore::RoundedRect::Radii& radii) {
    Require(actual.m_rect.m_location.m_x.m_value == rect.m_location.m_x.m_value);
    Require(actual.m_rect.m_location.m_y.m_value == rect.m_location.m_y.m_value);
    Require(actual.m_rect.m_size.m_width.m_value == rect.m_size.m_width.m_value);
    Require(actual.m_rect.m_size.m_height.m_value == rect.m_size.m_height.m_value);
    Require(actual.m_radii.m_topLeft.m_width.m_value == radii.m_topLeft.m_width.m_value);
    Require(actual.m_radii.m_topLeft.m_height.m_value == radii.m_topLeft.m_height.m_value);
    Require(actual.m_radii.m_topRight.m_width.m_value == radii.m_topRight.m_width.m_value);
    Require(actual.m_radii.m_topRight.m_height.m_value == radii.m_topRight.m_height.m_value);
    Require(actual.m_radii.m_bottomLeft.m_width.m_value == radii.m_bottomLeft.m_width.m_value);
    Require(actual.m_radii.m_bottomLeft.m_height.m_value == radii.m_bottomLeft.m_height.m_value);
    Require(actual.m_radii.m_bottomRight.m_width.m_value == radii.m_bottomRight.m_width.m_value);
    Require(actual.m_radii.m_bottomRight.m_height.m_value == radii.m_bottomRight.m_height.m_value);
}

int main() {
    const auto rect = MakeRect(-11, 17, 83, 29);
    const auto radii = MakeRadii(40);

    WebCore::RoundedRect c1{};
    _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS0_5RadiiE(&c1, rect, radii);
    CheckEqual(c1, rect, radii);

    const auto secondRect = MakeRect(101, -203, 307, 409);
    const auto secondRadii = MakeRadii(-20);
    WebCore::RoundedRect c2{};
    _ZN7WebCore11RoundedRectC2ERKNS_10LayoutRectERKNS0_5RadiiE(&c2, secondRect, secondRadii);
    CheckEqual(c2, secondRect, secondRadii);

    struct GuardedPages {
        unsigned char* base = nullptr;
        std::size_t pageSize = 4096;

        GuardedPages() {
#ifdef _WIN32
            SYSTEM_INFO info{};
            GetSystemInfo(&info);
            pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
            base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            Require(base != nullptr);
            DWORD oldProtect = 0;
            Require(VirtualProtect(base, pageSize, PAGE_READONLY, &oldProtect) != 0);
            Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
            const long size = sysconf(_SC_PAGESIZE);
            pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
            void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(mapped != MAP_FAILED);
            base = static_cast<unsigned char*>(mapped);
            Require(mprotect(base, pageSize, PROT_READ) == 0);
            Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
        }

        ~GuardedPages() {
            if (!base) return;
#ifdef _WIN32
            VirtualFree(base, 0, MEM_RELEASE);
#else
            munmap(base, pageSize * 3);
#endif
        }

        unsigned char* ReadOnly() const { return base; }
        unsigned char* Guard() const { return base + pageSize * 2; }
    };

    auto requireThrows = [](auto&& fn) {
        bool threw = false;
        try {
            fn();
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
    };

    GuardedPages pages;
    auto* guardSelf = reinterpret_cast<WebCore::RoundedRect*>(pages.Guard());
    auto* roSelf = reinterpret_cast<WebCore::RoundedRect*>(pages.ReadOnly());
    auto* straddlingSelf = reinterpret_cast<WebCore::RoundedRect*>(pages.Guard() - sizeof(WebCore::LayoutRect));
    const auto* guardRect = reinterpret_cast<const WebCore::LayoutRect*>(pages.Guard());
    const auto* guardRadii = reinterpret_cast<const WebCore::RoundedRect::Radii*>(pages.Guard());

    WebCore::RoundedRect target = c1;
    errno = EAGAIN;
    requireThrows([&] { _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS0_5RadiiE(nullptr, rect, radii); });
    requireThrows([&] { _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS0_5RadiiE(guardSelf, rect, radii); });
    requireThrows([&] { _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS0_5RadiiE(roSelf, rect, radii); });
    requireThrows([&] { _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS0_5RadiiE(straddlingSelf, rect, radii); });
    requireThrows([&] { _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS0_5RadiiE(&target, *guardRect, radii); });
    requireThrows([&] { _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS0_5RadiiE(&target, rect, *guardRadii); });
    requireThrows([&] { _ZN7WebCore11RoundedRectC2ERKNS_10LayoutRectERKNS0_5RadiiE(nullptr, secondRect, secondRadii); });
    requireThrows([&] { _ZN7WebCore11RoundedRectC2ERKNS_10LayoutRectERKNS0_5RadiiE(guardSelf, secondRect, secondRadii); });
    requireThrows([&] { _ZN7WebCore11RoundedRectC2ERKNS_10LayoutRectERKNS0_5RadiiE(roSelf, secondRect, secondRadii); });
    requireThrows([&] { _ZN7WebCore11RoundedRectC2ERKNS_10LayoutRectERKNS0_5RadiiE(&target, *guardRect, secondRadii); });
    requireThrows([&] { _ZN7WebCore11RoundedRectC2ERKNS_10LayoutRectERKNS0_5RadiiE(&target, secondRect, *guardRadii); });
    CheckEqual(target, rect, radii);
    Require(errno == EAGAIN);
    return 0;
}
