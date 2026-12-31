#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestFreeType.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRIGONOMETRY_H

#include <bit>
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

#ifdef _WIN32

namespace Reference {

constexpr std::int64_t TrigScale = 0xDBD95B16LL;
constexpr int TrigSafeMsb = 29;
constexpr std::int64_t AnglePi4 = 45LL << 16;
constexpr std::int64_t AnglePi2 = 90LL << 16;
constexpr std::int64_t AnglePi = 180LL << 16;
constexpr std::int64_t Angle2Pi = 360LL << 16;
constexpr std::int64_t ArctanTable[23] = {1740967, 919879, 466945, 234379, 117304, 58666, 29335, 14668, 7334, 3667, 1833, 917,
                                          458, 229, 115, 57, 29, 14, 7, 4, 2, 1};

std::int64_t Downscale(std::int64_t value) {
    int sign = 1;
    if (value < 0) {
        value = -value;
        sign = -1;
    }
    value = static_cast<std::int64_t>((static_cast<std::uint64_t>(value) * static_cast<std::uint64_t>(TrigScale) + 0x40000000ULL) >> 32);
    return sign < 0 ? -value : value;
}

int Prenorm(GuestVector& vector) {
    const std::uint64_t x = vector.x < 0 ? 0 - static_cast<std::uint64_t>(vector.x) : static_cast<std::uint64_t>(vector.x);
    const std::uint64_t y = vector.y < 0 ? 0 - static_cast<std::uint64_t>(vector.y) : static_cast<std::uint64_t>(vector.y);
    const std::uint32_t low = static_cast<std::uint32_t>(x | y);
    int shift = 31 - std::countl_zero(low);
    if (shift <= TrigSafeMsb) {
        shift = TrigSafeMsb - shift;
        vector.x = static_cast<std::int64_t>(static_cast<std::uint64_t>(vector.x) << shift);
        vector.y = static_cast<std::int64_t>(static_cast<std::uint64_t>(vector.y) << shift);
    } else {
        shift -= TrigSafeMsb;
        vector.x >>= shift;
        vector.y >>= shift;
        shift = -shift;
    }
    return shift;
}

void PseudoRotate(GuestVector& vector, std::int64_t theta) {
    std::int64_t x = vector.x;
    std::int64_t y = vector.y;
    while (theta < -AnglePi4) {
        const std::int64_t temp = y;
        y = -x;
        x = temp;
        theta += AnglePi2;
    }
    while (theta > AnglePi4) {
        const std::int64_t temp = -y;
        y = x;
        x = temp;
        theta -= AnglePi2;
    }
    std::int64_t b = 1;
    for (int i = 1; i < 23; ++i, b <<= 1) {
        const std::int64_t xShifted = (x + b) >> i;
        const std::int64_t yShifted = (y + b) >> i;
        if (theta < 0) {
            const std::int64_t temp = x + yShifted;
            y -= xShifted;
            x = temp;
            theta += ArctanTable[i - 1];
        } else {
            const std::int64_t temp = x - yShifted;
            y += xShifted;
            x = temp;
            theta -= ArctanTable[i - 1];
        }
    }
    vector = {x, y};
}

void PseudoPolarize(GuestVector& vector) {
    std::int64_t x = vector.x;
    std::int64_t y = vector.y;
    std::int64_t theta = 0;
    if (y > x) {
        if (y > -x) {
            theta = AnglePi2;
            const std::int64_t temp = y;
            y = -x;
            x = temp;
        } else {
            theta = y > 0 ? AnglePi : -AnglePi;
            x = -x;
            y = -y;
        }
    } else if (y < -x) {
        theta = -AnglePi2;
        const std::int64_t temp = -y;
        y = x;
        x = temp;
    }
    std::int64_t b = 1;
    for (int i = 1; i < 23; ++i, b <<= 1) {
        const std::int64_t xShifted = (x + b) >> i;
        const std::int64_t yShifted = (y + b) >> i;
        if (y > 0) {
            const std::int64_t temp = x + yShifted;
            y -= xShifted;
            x = temp;
            theta += ArctanTable[i - 1];
        } else {
            const std::int64_t temp = x - yShifted;
            y += xShifted;
            x = temp;
            theta -= ArctanTable[i - 1];
        }
    }
    if (theta >= 0) {
        theta = (theta + 8) & ~std::int64_t{15};
    } else {
        theta = -((-theta + 8) & ~std::int64_t{15});
    }
    vector = {x, theta};
}

std::int64_t HostAngle(std::int64_t angle) {
    const std::int32_t normalized = static_cast<std::int32_t>(angle % Angle2Pi);
    return normalized == 0 && angle != 0 ? Angle2Pi : normalized;
}

std::int64_t Length(const GuestVector& input) {
    GuestVector vector = input;
    if (vector.x == 0) return vector.y < 0 ? -vector.y : vector.y;
    if (vector.y == 0) return vector.x < 0 ? -vector.x : vector.x;
    const int shift = Prenorm(vector);
    PseudoPolarize(vector);
    vector.x = Downscale(vector.x);
    if (shift > 0) return (vector.x + (1LL << (shift - 1))) >> shift;
    return static_cast<std::int64_t>(static_cast<std::uint32_t>(vector.x) << -shift);
}

GuestVector Rotate(GuestVector vector, std::int64_t angle) {
    const std::int64_t normalized = HostAngle(angle);
    if (normalized == 0 || (vector.x == 0 && vector.y == 0)) return vector;
    const int shift = Prenorm(vector);
    PseudoRotate(vector, normalized);
    vector.x = Downscale(vector.x);
    vector.y = Downscale(vector.y);
    if (shift > 0) {
        const std::int64_t half = std::int64_t{1} << (shift - 1);
        vector.x = (vector.x + half - (vector.x < 0)) >> shift;
        vector.y = (vector.y + half - (vector.y < 0)) >> shift;
    } else {
        const int left = -shift;
        vector.x = static_cast<std::int64_t>(static_cast<std::uint64_t>(vector.x) << left);
        vector.y = static_cast<std::int64_t>(static_cast<std::uint64_t>(vector.y) << left);
    }
    return vector;
}

void Polarize(const GuestVector& input, std::int64_t& length, std::int64_t& angle) {
    GuestVector vector = input;
    if (vector.x == 0 && vector.y == 0) return;
    const int shift = Prenorm(vector);
    PseudoPolarize(vector);
    vector.x = Downscale(vector.x);
    length = shift >= 0 ? (vector.x >> shift) : static_cast<std::int64_t>(static_cast<std::uint32_t>(vector.x) << -shift);
    angle = vector.y;
}

GuestVector FromPolar(std::int64_t length, std::int64_t angle) {
    return Rotate(GuestVector{length, 0}, angle);
}

}

static std::int64_t ReferenceLength(const GuestVector& vector) {
    return Reference::Length(vector);
}

static GuestVector ReferenceRotate(const GuestVector& vector, std::int64_t angle) {
    return Reference::Rotate(vector, angle);
}

static void ReferencePolarize(const GuestVector& vector, std::int64_t& length, std::int64_t& angle) {
    Reference::Polarize(vector, length, angle);
}

static GuestVector ReferenceFromPolar(std::int64_t length, std::int64_t angle) {
    return Reference::FromPolar(length, angle);
}

#else

static std::int64_t ReferenceLength(const GuestVector& vector) {
    FT_Vector native{static_cast<FT_Pos>(vector.x), static_cast<FT_Pos>(vector.y)};
    return FT_Vector_Length(&native);
}

static GuestVector ReferenceRotate(const GuestVector& vector, std::int64_t angle) {
    FT_Vector native{static_cast<FT_Pos>(vector.x), static_cast<FT_Pos>(vector.y)};
    FT_Vector_Rotate(&native, static_cast<FT_Angle>(angle));
    return {native.x, native.y};
}

static void ReferencePolarize(const GuestVector& vector, std::int64_t& length, std::int64_t& angle) {
    FT_Vector native{static_cast<FT_Pos>(vector.x), static_cast<FT_Pos>(vector.y)};
    FT_Fixed nativeLength = length;
    FT_Angle nativeAngle = angle;
    FT_Vector_Polarize(&native, &nativeLength, &nativeAngle);
    length = nativeLength;
    angle = nativeAngle;
}

static GuestVector ReferenceFromPolar(std::int64_t length, std::int64_t angle) {
    FT_Vector native{11, 13};
    FT_Vector_From_Polar(&native, static_cast<FT_Fixed>(length), static_cast<FT_Angle>(angle));
    return {native.x, native.y};
}

#endif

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
            Require(FT_Vector_Length_nid_postfix(&guest) == ReferenceLength(guest));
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
                FT_Vector_Rotate_nid_postfix(&guest, angle);
                const GuestVector expected = ReferenceRotate(GuestVector{x, y}, angle);
                Require(guest.x == expected.x && guest.y == expected.y);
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
            *lengthPtr = 3;
            *anglePtr = 5;
            std::int64_t expectedLength = 3;
            std::int64_t expectedAngle = 5;
            FT_Vector_Polarize_nid_postfix(&guest, lengthPtr.get(), anglePtr.get());
            ReferencePolarize(guest, expectedLength, expectedAngle);
            Require(*lengthPtr == expectedLength && *anglePtr == expectedAngle);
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
            FT_Vector_From_Polar_nid_postfix(&guest, length, angle);
            const GuestVector expected = ReferenceFromPolar(length, angle);
            Require(guest.x == expected.x && guest.y == expected.y);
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
            const GuestVector expected = ReferenceRotate(input, reference);
            FT_Vector_Rotate_nid_postfix(&actual, angle);
            Require(actual.x == expected.x && actual.y == expected.y);
        }
        for (const std::int64_t length : {0, 1, -1, 12345, -54321}) {
            GuestVector actual{11, 13};
            const GuestVector expected = ReferenceFromPolar(length, reference);
            FT_Vector_From_Polar_nid_postfix(&actual, length, angle);
            Require(actual.x == expected.x && actual.y == expected.y);
        }
    }
    FT_Vector_Rotate_nid_postfix(nullptr, std::numeric_limits<std::int64_t>::max());
    FT_Vector_From_Polar_nid_postfix(nullptr, 64, std::numeric_limits<std::int64_t>::min());
}

static void TestWideValues() {
    const struct {
        std::int64_t x;
        std::int64_t y;
        std::int64_t length;
    } lengths[] = {
        {0, 0x80000000LL, 0x80000000LL},
        {0x80000000LL, 0, 0x80000000LL},
        {0x40000001LL, 0x40000002LL, 1518500248LL},
        {-0x80000001LL, 0x40000001LL, 2400959712LL},
        {0x100000001LL, 0x100000002LL, 9LL},
        {(1LL << 40) + 1, 1, 1},
    };
    for (const auto& value : lengths) {
        const GuestVector vector{value.x, value.y};
        Require(FT_Vector_Length_nid_postfix(&vector) == value.length);
#ifndef _WIN32
        FT_Vector native{static_cast<FT_Pos>(value.x), static_cast<FT_Pos>(value.y)};
        Require(FT_Vector_Length_nid_postfix(&vector) == FT_Vector_Length(&native));
#endif
    }
    const struct {
        std::int64_t x;
        std::int64_t y;
        std::int64_t angle;
        std::int64_t rx;
        std::int64_t ry;
    } rotations[] = {
        {0x80000000LL, 0, 0, 0x80000000LL, 0},
        {0x80000000LL, 0, 90 << 16, -64, 2147483652LL},
        {0x40000001LL, 0x40000002LL, 90 << 16, -1073741854LL, 1073741790LL},
        {-0x80000001LL, 0x40000001LL, 45 << 16, -2277750228LL, -759250560LL},
        {0x100000001LL, 0x100000002LL, 90 << 16, -8, 10},
        {0, 0x80000000LL, -90 << 16, 2147483652LL, 64},
        {(1LL << 40) + 1, 0, 90 << 16, 0, 1},
    };
    for (const auto& value : rotations) {
        GuestVector vector{value.x, value.y};
        FT_Vector_Rotate_nid_postfix(&vector, value.angle);
        Require(vector.x == value.rx && vector.y == value.ry);
#ifndef _WIN32
        FT_Vector native{static_cast<FT_Pos>(value.x), static_cast<FT_Pos>(value.y)};
        FT_Vector_Rotate(&native, static_cast<FT_Angle>(value.angle));
        Require(vector.x == native.x && vector.y == native.y);
#endif
    }
    const struct {
        std::int64_t x;
        std::int64_t y;
        std::int64_t length;
        std::int64_t angle;
    } polarized[] = {
        {0x80000000LL, 0, 2147483652LL, 0},
        {0x40000001LL, 0x40000002LL, 1518500248LL, 2949120},
        {-0x80000001LL, 0x40000001LL, 2400959712LL, 10055520},
        {0x100000001LL, 0x100000002LL, 9LL, 2949120},
        {0, 0x80000000LL, 2147483652LL, 5898240},
        {(1LL << 40) + 1, 1, 1, 2949120},
        {(1LL << 40) + 1, 0, 1, 0},
    };
    for (const auto& value : polarized) {
        const GuestVector vector{value.x, value.y};
        std::int64_t length = 3;
        std::int64_t angle = 5;
        FT_Vector_Polarize_nid_postfix(&vector, &length, &angle);
        Require(length == value.length && angle == value.angle);
#ifndef _WIN32
        FT_Vector native{static_cast<FT_Pos>(value.x), static_cast<FT_Pos>(value.y)};
        FT_Fixed nativeLength = 3;
        FT_Angle nativeAngle = 5;
        FT_Vector_Polarize(&native, &nativeLength, &nativeAngle);
        Require(length == nativeLength && angle == nativeAngle);
#endif
    }
    const struct {
        std::int64_t length;
        std::int64_t angle;
        std::int64_t x;
        std::int64_t y;
    } fromPolar[] = {
        {0x80000000LL, 0, 0x80000000LL, 0},
        {0x80000000LL, 90 << 16, -64, 2147483652LL},
        {0x40000001LL, 90 << 16, -32, 1073741826LL},
        {-0x80000001LL, 90 << 16, 64, -2147483652LL},
        {0, 90 << 16, 0, 0},
        {(1LL << 40) + 1, 90 << 16, 0, 1},
        {(1LL << 40) + 1, 0, (1LL << 40) + 1, 0},
    };
    for (const auto& value : fromPolar) {
        GuestVector vector{11, 13};
        FT_Vector_From_Polar_nid_postfix(&vector, value.length, value.angle);
        Require(vector.x == value.x && vector.y == value.y);
#ifndef _WIN32
        FT_Vector native{11, 13};
        FT_Vector_From_Polar(&native, static_cast<FT_Fixed>(value.length), static_cast<FT_Angle>(value.angle));
        Require(vector.x == native.x && vector.y == native.y);
#endif
    }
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

static void TestWideOverflowThrows() {
    const GuestVector minimum{std::numeric_limits<std::int64_t>::min(), 1};
    RequireThrows(FT_Vector_Length_nid_postfix(&minimum));
    const GuestVector zeroMsb{1LL << 32, 1LL << 32};
    RequireThrows(FT_Vector_Length_nid_postfix(&zeroMsb));
    GuestVector rotateMinimum{std::numeric_limits<std::int64_t>::min(), 0};
    RequireThrows(FT_Vector_Rotate_nid_postfix(&rotateMinimum, 90 << 16));
    std::int64_t length = 3;
    std::int64_t angle = 5;
    RequireThrows(FT_Vector_Polarize_nid_postfix(&minimum, &length, &angle));
    Require(length == 3 && angle == 5);
    GuestVector fromPolar{11, 13};
    RequireThrows(FT_Vector_From_Polar_nid_postfix(&fromPolar, std::numeric_limits<std::int64_t>::min(), 90 << 16));
    Require(fromPolar.x == 11 && fromPolar.y == 13);
}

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
    TestWideValues();
    TestWideOverflowThrows();
    TestGuestPointers();
}
