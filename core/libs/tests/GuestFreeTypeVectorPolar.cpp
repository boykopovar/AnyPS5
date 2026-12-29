#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestFreeType.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRIGONOMETRY_H

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <memory>
#include <stdexcept>
#include <utility>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace FreeType;

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "FreeType vector check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static void TestAtan2() {
    for (const std::int64_t x : {0, 1, -1, 64, -64, 0x10000, -0x10000, 12345, -54321, 0x7fffffff, -0x7fffffff}) {
        for (const std::int64_t y : {0, 1, -1, 64, -64, 0x10000, -0x10000, 12345, -54321, 0x7fffffff, -0x7fffffff}) {
            const std::int64_t expected = x < 0 && y == 0 ? 180 << 16 : FT_Atan2(static_cast<FT_Fixed>(x), static_cast<FT_Fixed>(y));
            Require(FT_Atan2_nid_postfix(x, y) == expected);
        }
    }
    const struct {
        std::int64_t x;
        std::int64_t y;
        std::int64_t angle;
    } measured[] = {{0x10000, 0, 0},
                    {0, 0x10000, 90 << 16},
                    {-0x10000, 0, 180 << 16},
                    {0, -0x10000, -90 << 16},
                    {0x10000, 0x10000, 45 << 16},
                    {0x10000, -0x10000, -45 << 16},
                    {-0x10000, 0x10000, 135 << 16},
                    {-0x10000, -0x10000, -135 << 16},
                    {0, 0, 0},
                    {0x7fffffff, 0x7fffffff, 45 << 16},
                    {-0x7fffffff - 1, 0, 180 << 16},
                    {0x80000000, 0, 0},
                    {0, 0x7fffffffffffffff, 90 << 16}};
    for (const auto& value : measured) Require(FT_Atan2_nid_postfix(value.x, value.y) == value.angle);
    constexpr std::int64_t wideX = -0x100000000LL;
    constexpr std::int64_t wideY = 0x100000000LL;
    Require(FT_Atan2_nid_postfix(wideX, wideY) == (135 << 16));
    Require(FT_Atan2_nid_postfix(wideY, wideX) == -(45 << 16));
    constexpr std::int64_t large = 1LL << 60;
    Require(FT_Atan2_nid_postfix(large, large + 1) == (45 << 16));
    Require(FT_Atan2_nid_postfix(-large, large + 1) == (135 << 16));
    Require(FT_Atan2_nid_postfix(large, -large - 1) == -(45 << 16));
    Require(FT_Atan2_nid_postfix(-large, -large - 1) == -(135 << 16));
}

static void TestLength() {
    for (const std::int64_t x : {0, 1, -1, 64, -64, 0x10000, -0x10000, 12345, -54321, 0x7fffffff, -0x7fffffff}) {
        for (const std::int64_t y : {0, 1, -1, 64, -64, 0x10000, -0x10000, 12345, -54321, 0x7fffffff, -0x7fffffff}) {
            const GuestVector guest{x, y};
            FT_Vector native{static_cast<FT_Pos>(x), static_cast<FT_Pos>(y)};
            Require(FT_Vector_Length_nid_postfix(&guest) == FT_Vector_Length(&native));
        }
    }
    Require(FT_Vector_Length_nid_postfix(nullptr) == FT_Vector_Length(nullptr));
}

static void TestRotate() {
    const std::int64_t angles[] = {0, 1, -1, 0x10000, -0x10000, 45 << 16, 90 << 16, 180 << 16, 270 << 16, 360 << 16, 725 << 16, -90 << 16, 0x7fffffff};
    for (const std::int64_t x : {0, 1, -1, 64, -64, 0x10000, -0x10000, 12345, -54321, 0x7fffffff, -0x7fffffff}) {
        for (const std::int64_t y : {0, 64, -640, 0x10000, 777777}) {
            for (const std::int64_t angle : angles) {
                GuestVector guest{x, y};
                FT_Vector native{static_cast<FT_Pos>(x), static_cast<FT_Pos>(y)};
                FT_Vector_Rotate_nid_postfix(&guest, angle);
                FT_Vector_Rotate(&native, static_cast<FT_Angle>(angle));
                Require(guest.x == native.x && guest.y == native.y);
            }
        }
    }
    FT_Vector_Rotate_nid_postfix(nullptr, 90 << 16);
}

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

static void TestPolarize() {
    auto lengthPtr = std::make_unique<std::int64_t>(3);
    auto anglePtr = std::make_unique<std::int64_t>(5);
    for (const std::int64_t x : {0, 1, -1, 64, -64, 0x10000, -0x10000, 12345, -54321, 0x7fffffff, -0x7fffffff}) {
        for (const std::int64_t y : {0, 1, -1, 64, -64, 0x10000, -0x10000, 12345, -54321, 0x7fffffff, -0x7fffffff}) {
            const GuestVector guest{x, y};
            FT_Vector native{static_cast<FT_Pos>(x), static_cast<FT_Pos>(y)};
            *lengthPtr = 3;
            *anglePtr = 5;
            FT_Fixed nativeLength = 3;
            FT_Angle nativeAngle = 5;
            FT_Vector_Polarize_nid_postfix(&guest, lengthPtr.get(), anglePtr.get());
            FT_Vector_Polarize(&native, &nativeLength, &nativeAngle);
            Require(*lengthPtr == nativeLength && *anglePtr == nativeAngle);
        }
    }
    *lengthPtr = 3;
    *anglePtr = 5;
    const GuestVector vector{64, 64};
    FT_Vector_Polarize_nid_postfix(nullptr, lengthPtr.get(), anglePtr.get());
    FT_Vector_Polarize_nid_postfix(&vector, nullptr, anglePtr.get());
    FT_Vector_Polarize_nid_postfix(&vector, lengthPtr.get(), nullptr);
    Require(*lengthPtr == 3 && *anglePtr == 5);
}

static void TestFromPolar() {
    const std::int64_t angles[] = {0, 1, -1, 0x10000, 45 << 16, 90 << 16, 180 << 16, 270 << 16, 360 << 16, 725 << 16, -90 << 16};
    for (const std::int64_t length : {0, 1, -1, 64, -64, 0x10000, -0x10000, 12345, -54321, 0x7fffffff, -0x7fffffff}) {
        for (const std::int64_t angle : angles) {
            GuestVector guest{11, 13};
            FT_Vector native{11, 13};
            FT_Vector_From_Polar_nid_postfix(&guest, length, angle);
            FT_Vector_From_Polar(&native, static_cast<FT_Fixed>(length), static_cast<FT_Angle>(angle));
            Require(guest.x == native.x && guest.y == native.y);
        }
    }
    FT_Vector_From_Polar_nid_postfix(nullptr, 64, 0);
}

static void TestAccumulatedAngles() {
    constexpr std::int64_t turn = 360ll << 16;
    const std::pair<std::int64_t, FT_Angle> angles[] = {
        {turn * 1000 + (45ll << 16), 45 << 16},
        {-turn * 1000 - (45ll << 16), -(45 << 16)},
        {turn * 1000, 360 << 16}, {-turn * 1000, -(360 << 16)},
        {turn * 100000000000ll + (90ll << 16), 90 << 16},
        {-turn * 100000000000ll - (90ll << 16), -(90 << 16)},
        {std::numeric_limits<std::int64_t>::max(), 16252927},
        {std::numeric_limits<std::int64_t>::min(), -16252928}};
    for (const auto& [angle, reference] : angles) {
        for (const GuestVector input : {GuestVector{12345, -54321}, GuestVector{123456789, 987654321}}) {
            auto actual = input;
            FT_Vector expected{static_cast<FT_Pos>(input.x), static_cast<FT_Pos>(input.y)};
            FT_Vector_Rotate(&expected, reference);
            FT_Vector_Rotate_nid_postfix(&actual, angle);
            Require(actual.x == expected.x && actual.y == expected.y);
        }
        for (const std::int64_t length : {0, 1, -1, 12345, -54321}) {
            GuestVector actual{11, 13};
            FT_Vector expected{};
            FT_Vector_From_Polar(&expected, static_cast<FT_Fixed>(length), reference);
            FT_Vector_From_Polar_nid_postfix(&actual, length, angle);
            Require(actual.x == expected.x && actual.y == expected.y);
        }
    }
    FT_Vector_Rotate_nid_postfix(nullptr, std::numeric_limits<std::int64_t>::max());
    FT_Vector_From_Polar_nid_postfix(nullptr, 64, std::numeric_limits<std::int64_t>::min());
}

template<class TCall>
static void RequireRuntimeErrorKeepingErrno(TCall call, int line) {
    errno = 71;
    bool threw = false;
    try {
        call();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Check(threw && errno == 71, line);
}
#define RequireThrows(call) RequireRuntimeErrorKeepingErrno([&] { call; }, __LINE__)

static void TestGuestPointers() {
#ifdef _WIN32
    const std::size_t pageSize = 4096;
    auto* page = static_cast<char*>(VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(page != nullptr);
#else
    const std::size_t pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
    void* mapping = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapping != MAP_FAILED);
    auto* page = static_cast<char*>(mapping);
#endif
    const GuestVector input{12345, -54321};
    const GuestVector zero{0, 0};
    const std::int64_t marker = 0x5a5a;
    std::memcpy(page, &input, sizeof(input));
    std::memcpy(page + 64, &zero, sizeof(zero));
    std::memcpy(page + 128, &marker, sizeof(marker));
#ifdef _WIN32
    DWORD oldProtect = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
    Require(mprotect(page, pageSize, PROT_READ) == 0);
#endif
    auto* readOnlyVector = reinterpret_cast<GuestVector*>(page);
    auto* readOnlyZero = reinterpret_cast<GuestVector*>(page + 64);
    auto* readOnlyValue = reinterpret_cast<std::int64_t*>(page + 128);
    auto* unmappedVector = reinterpret_cast<GuestVector*>(std::uintptr_t{0x10});
    auto* unmappedValue = reinterpret_cast<std::int64_t*>(std::uintptr_t{0x10});

    FT_Vector native{static_cast<FT_Pos>(input.x), static_cast<FT_Pos>(input.y)};
    Require(FT_Vector_Length_nid_postfix(readOnlyVector) == FT_Vector_Length(&native));
    RequireThrows(FT_Vector_Length_nid_postfix(unmappedVector));

    RequireThrows(FT_Vector_Rotate_nid_postfix(unmappedVector, 90 << 16));
    RequireThrows(FT_Vector_Rotate_nid_postfix(readOnlyVector, 90 << 16));
    RequireThrows(FT_Vector_From_Polar_nid_postfix(unmappedVector, 64, 0));
    RequireThrows(FT_Vector_From_Polar_nid_postfix(readOnlyVector, 64, 0));
    Require(std::memcmp(readOnlyVector, &input, sizeof(input)) == 0);

    auto lengthPtr = std::make_unique<std::int64_t>(3);
    auto anglePtr = std::make_unique<std::int64_t>(5);
    auto& length = *lengthPtr;
    auto& angle = *anglePtr;
    RequireThrows(FT_Vector_Polarize_nid_postfix(unmappedVector, &length, &angle));
    {
        const ScopedHostWriteHook hook;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnlyValue);
        g_expectedHostWriteSize = sizeof(std::int64_t);
        g_expectedHostWriteHits = 0;
        RequireThrows(FT_Vector_Polarize_nid_postfix(readOnlyVector, readOnlyValue, &angle));
        Require(g_expectedHostWriteHits == 1);
    }
    RequireThrows(FT_Vector_Polarize_nid_postfix(readOnlyVector, &length, unmappedValue));
    Require(length == 3 && angle == 5 && *readOnlyValue == marker);
    FT_Vector_Polarize_nid_postfix(readOnlyZero, readOnlyValue, unmappedValue);
    FT_Vector_Polarize_nid_postfix(readOnlyVector, &length, &angle);
    FT_Fixed nativeLength = 0;
    FT_Angle nativeAngle = 0;
    FT_Vector_Polarize(&native, &nativeLength, &nativeAngle);
    Require(length == nativeLength && angle == nativeAngle);
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, pageSize) == 0);
#endif
}

int main() {
    TestAtan2();
    TestLength();
    TestRotate();
    TestPolarize();
    TestFromPolar();
    TestAccumulatedAngles();
    TestGuestPointers();
}
