#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include FT_OUTLINE_H

#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace FreeType;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "FreeType outline storage check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static std::uintptr_t g_expectedHostWriteAddress = 0;
static std::size_t g_expectedHostWriteSize = 0;
static std::size_t g_expectedHostWriteHits = 0;

static void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

static void Compare(GuestLibrary& library, FT_Library native, std::uint32_t points, std::int32_t contours) {
    auto guestPtr = std::make_unique<GuestOutline>(GuestOutline{1, 2, nullptr, nullptr, nullptr, 3});
    auto& guest = *guestPtr;
    FT_Outline expected{1, 2, nullptr, nullptr, nullptr, 3};
    const int guestError = FT_Outline_New_nid_postfix(&library, points, contours, &guest);
    const int nativeError = FT_Outline_New(native, points, contours, &expected);
    Require(guestError == nativeError);
    Require(guest.n_points == expected.n_points && guest.n_contours == expected.n_contours && guest.flags == expected.flags);
    Require((guest.points == nullptr) == (expected.points == nullptr));
    Require((guest.tags == nullptr) == (expected.tags == nullptr));
    Require((guest.contours == nullptr) == (expected.contours == nullptr));
    for (std::uint32_t index = 0; nativeError == 0 && index < points; ++index) {
        Require(guest.points[index].x == 0 && guest.points[index].y == 0 && guest.tags[index] == 0);
    }
    for (std::int32_t index = 0; nativeError == 0 && index < contours; ++index) Require(guest.contours[index] == 0);
    Require(FT_Outline_Done_nid_postfix(&library, &guest) == FT_Outline_Done(native, &expected));
    Require(FT_Outline_Done_nid_postfix(&library, &guest) == FT_Outline_Done(native, &expected));
    Require(guest.n_points == 0 && guest.n_contours == 0 && guest.flags == 0);
    Require(!guest.points && !guest.tags && !guest.contours);
}

int main() {
    GuestLibrary library{};
    FT_Library native = nullptr;
    Require(FT_Init_FreeType(&library.host) == 0 && FT_Init_FreeType(&native) == 0);
    for (const std::uint32_t points : {0u, 1u, 7u, 65535u, 65536u, 0xFFFFFFFFu}) {
        for (const std::int32_t contours : {std::numeric_limits<std::int32_t>::min(), -2, -1, 0, 1, 3, 7, 8, 65535}) {
            Compare(library, native, points, contours);
        }
    }
    auto outlinePtr = std::make_unique<GuestOutline>();
    auto& outline = *outlinePtr;
    Require(FT_Outline_New_nid_postfix(nullptr, 3, 1, &outline) == FT_Err_Invalid_Library_Handle);
    Require(FT_Outline_New_nid_postfix(&library, 3, 1, nullptr) == FT_Err_Invalid_Argument);
    Require(FT_Outline_Done_nid_postfix(nullptr, &outline) == FT_Err_Invalid_Library_Handle);
    Require(FT_Outline_Done_nid_postfix(&library, nullptr) == FT_Err_Invalid_Outline);
    auto* const unmapped = reinterpret_cast<GuestOutline*>(0x10);
    errno = 71;
    Require(FT_Outline_New_nid_postfix(&library, 3, 1, unmapped) == FT_Err_Invalid_Argument);
    Require(FT_Outline_Done_nid_postfix(&library, unmapped) == FT_Err_Invalid_Outline);
    Require(errno == 71);

    alignas(std::max_align_t) std::array<std::byte, 64> misalignedStorage{};
    auto* const misaligned = reinterpret_cast<GuestLibrary*>(misalignedStorage.data() + 1);
    auto* const unreadableLibrary = reinterpret_cast<GuestLibrary*>(std::uintptr_t{1});
    for (const auto [handle, done] : {std::pair{unreadableLibrary, false}, std::pair{unreadableLibrary, true}, std::pair{misaligned, false}, std::pair{misaligned, true}}) {
        auto keptPtr = std::make_unique<GuestOutline>(GuestOutline{1, 2, nullptr, nullptr, nullptr, 3});
        auto& kept = *keptPtr;
        const char* const name = done ? "FT_Outline_Done_nid_postfix" : "FT_Outline_New_nid_postfix";
        errno = 71;
        bool refused = false;
        try {
            if (done) FT_Outline_Done_nid_postfix(handle, &kept);
            else FT_Outline_New_nid_postfix(handle, 3, 1, &kept);
        } catch (const std::runtime_error& error) {
            refused = std::string(error.what()).starts_with(std::string(name) + " called with an input the console module faults on");
        }
        Require(refused && errno == 71);
        Require(kept.n_points == 2 && kept.n_contours == 1 && kept.flags == 3);
    }

    GuestLibrary uninitialized{};
    auto untouchedPtr = std::make_unique<GuestOutline>(GuestOutline{1, 2, nullptr, nullptr, nullptr, 3});
    auto& untouched = *untouchedPtr;
    Require(FT_Outline_New_nid_postfix(&uninitialized, 3, 1, &untouched) == FT_Err_Invalid_Argument);
    Require(untouched.n_points == 2 && untouched.n_contours == 1 && untouched.flags == 3);
    Require(FT_Outline_Done_nid_postfix(&uninitialized, &untouched) == FT_Err_Invalid_Argument);
    Require(untouched.n_points == 2 && untouched.n_contours == 1 && untouched.flags == 3);

    GuestVector borrowedPoints[2]{};
    unsigned char borrowedTags[2]{};
    std::uint16_t borrowedContours[1]{1};
    auto borrowedPtr = std::make_unique<GuestOutline>(GuestOutline{1, 2, borrowedPoints, borrowedTags, borrowedContours, 0});
    auto& borrowed = *borrowedPtr;
    Require(FT_Outline_Done_nid_postfix(&library, &borrowed) == 0);
    Require(borrowed.n_points == 0 && !borrowed.points && borrowedContours[0] == 1);

#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = info.dwPageSize;
    auto* roOutline = static_cast<GuestOutline*>(VirtualAlloc(nullptr, page, MEM_COMMIT | MEM_RESERVE, PAGE_READONLY));
    Require(roOutline != nullptr);
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* roOutline = static_cast<GuestOutline*>(mmap(nullptr, page, PROT_READ, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(roOutline != MAP_FAILED);
#endif
    {
        const ScopedHostWriteHook hook;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(roOutline);
        g_expectedHostWriteSize = sizeof(GuestOutline);
        g_expectedHostWriteHits = 0;
        errno = 0x56;
        Require(FT_Outline_Done_nid_postfix(&library, roOutline) == FT_Err_Invalid_Outline);
        Require(g_expectedHostWriteHits == 1 && errno == 0x56);
    }
#ifdef _WIN32
    Require(VirtualFree(roOutline, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(roOutline, page) == 0);
#endif
    Require(FT_Done_FreeType(library.host) == 0 && FT_Done_FreeType(native) == 0);
}
