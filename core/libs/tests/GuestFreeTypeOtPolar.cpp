#include "prx/libSceFreeTypeOt/include/Polar.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string_view>

namespace {

using FreeType::GuestVector;

constexpr std::int64_t Degree = 1 << 16;

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteBytes = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteBytes) ++g_expectedHostWriteHits;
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

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FreeType Ot polar: %s\n", message);
    std::exit(1);
}

template <typename TCall> bool Throws(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    return false;
}

template <typename TCall> bool Overflows(TCall call) {
    try {
        call();
    } catch (const std::runtime_error& error) {
        return std::string_view(error.what()).find("signed 64-bit overflow") != std::string_view::npos;
    }
    return false;
}

std::int64_t Length(std::int64_t x, std::int64_t y) {
    GuestVector vector{x, y};
    return sceFreeTypeOtVectorLength_nid_no_patch(&vector);
}

bool Polar(std::int64_t x, std::int64_t y, std::int64_t length, std::int64_t angle) {
    GuestVector vector{x, y};
    std::int64_t gotLength = -1;
    std::int64_t gotAngle = -1;
    sceFreeTypeOtVectorPolarize_nid_no_patch(&vector, &gotLength, &gotAngle);
    return gotLength == length && gotAngle == angle && vector.x == x && vector.y == y;
}

bool Rotates(GuestVector vector, std::int64_t angle, GuestVector expected) {
    sceFreeTypeOtVectorRotate_nid_no_patch(&vector, angle);
    return vector.x == expected.x && vector.y == expected.y;
}

void Lengths() {
    Require(Length(3 * Degree, 4 * Degree) == 5 * Degree, "a 3-4-5 vector has length 5");
    Require(Length(-300, 400) == 500 && Length(-5, -12) == 13 && Length(1, 1) == 1, "small vectors round to the CORDIC length");
    Require(Length(0x12345, -0x6789) == 79136 && Length(100000000, 3) == 100000002, "the 2.4.11 CORDIC lengths are kept");
    Require(Length(0, -7) == 7 && Length(-9, 0) == 9 && Length(0, 0) == 0, "an axis vector returns the absolute component");
    Require(Length(0, std::numeric_limits<std::int64_t>::max()) == std::numeric_limits<std::int64_t>::max(), "the axis shortcut takes any magnitude");
    Require(Length(527858757, 1038467225) == 1164924484, "lengths above 2^27 keep the FT_LONG64 downscale rounding");
    Require(Length(1LL << 33, 3LL << 32) == 15485724848LL && Length(-(1LL << 34), 5) == 17179869184LL && Length(1LL << 34, 1LL << 34) == 24296004080LL &&
            Length(-8589934599LL, 4294967299LL) == 9603838896LL,
        "components above 32 bits are shifted right by 4, as 2.4.11 normalizes them");
    Require(Overflows([] { Length(1LL << 35, 1LL << 35); }) && Overflows([] { Length(1LL << 36, 1); }), "a downscale product above INT64_MAX throws");
    Require(Overflows([] { Length(std::numeric_limits<std::int64_t>::min(), 0); }) && Overflows([] { Length(5, std::numeric_limits<std::int64_t>::min()); }),
        "an INT64_MIN component throws");
    Require(Throws([] { sceFreeTypeOtVectorLength_nid_no_patch(nullptr); }), "a null vector throws");
    Require(Throws([] { sceFreeTypeOtVectorLength_nid_no_patch(reinterpret_cast<GuestVector*>(0x10)); }), "an unreadable vector throws");
}

void Polarize() {
    Require(Polar(3 * Degree, 4 * Degree, 5 * Degree, 3481920), "a 3-4-5 vector has its CORDIC angle");
    Require(Polar(-64, 0, 64, 180 * Degree) && Polar(0, -64, 64, -90 * Degree), "axis vectors have exact angles");
    Require(Polar(-100, 100, 141, 135 * Degree) && Polar(1000, -1, 1000, -3744), "the length is truncated and the angle padded to 32");
    Require(Polar(527858757, 1038467225, 1164924484, 4132416) && Polar(3LL << 32, -(4LL << 32), 21474836480LL, -3481920) &&
            Polar(-(1LL << 34), 5, 17179869184LL, 180 * Degree),
        "large vectors keep the FT_LONG64 downscale and the shift of 2.4.11");
    GuestVector zero{0, 0};
    std::int64_t length = 11;
    std::int64_t angle = 22;
    sceFreeTypeOtVectorPolarize_nid_no_patch(&zero, &length, &angle);
    Require(length == 11 && angle == 22, "a zero vector leaves both outputs");
    sceFreeTypeOtVectorPolarize_nid_no_patch(&zero, nullptr, nullptr);
    GuestVector vector{3, 4};
    Require(Throws([&] { sceFreeTypeOtVectorPolarize_nid_no_patch(&vector, &length, nullptr); }) && length == 11, "a null angle throws before writing");
    Require(Throws([&] { sceFreeTypeOtVectorPolarize_nid_no_patch(&vector, reinterpret_cast<std::int64_t*>(0x10), &angle); }) && angle == 22, "an unwritable length throws without mutating angle");
    Require(Throws([&] { sceFreeTypeOtVectorPolarize_nid_no_patch(&vector, &length, reinterpret_cast<std::int64_t*>(0x10)); }) && length == 11, "an unwritable angle throws without mutating length");
    GuestVector huge{1LL << 36, 1};
    Require(Overflows([&] { sceFreeTypeOtVectorPolarize_nid_no_patch(&huge, &length, &angle); }) && length == 11 && angle == 22,
        "an overflowing downscale throws before writing");
    GuestVector minimum{std::numeric_limits<std::int64_t>::min(), 1};
    Require(Overflows([&] { sceFreeTypeOtVectorPolarize_nid_no_patch(&minimum, &length, &angle); }) && length == 11 && angle == 22, "an INT64_MIN component throws");
    Require(Throws([&] { sceFreeTypeOtVectorPolarize_nid_no_patch(nullptr, &length, &angle); }), "a null vector throws");
    Require(Throws([&] { sceFreeTypeOtVectorPolarize_nid_no_patch(reinterpret_cast<GuestVector*>(0x10), &length, &angle); }), "an unreadable vector throws");
}

void Rotate() {
    Require(Rotates({Degree, 0}, 90 * Degree, {0, Degree}), "a quarter turn is exact");
    Require(Rotates({Degree, 0}, 30 * Degree, {56756, 32768}), "a 30 degree turn uses the CORDIC");
    Require(Rotates({100, 200}, -45 * Degree, {212, 71}) && Rotates({-640, 64}, 180 * Degree, {640, -64}), "turns round each component");
    Require(Rotates({64, 64}, -270 * Degree, {-64, 64}), "negative turns past a half turn wrap");
    Require(Rotates({Degree, 0}, 30 * Degree + 360 * Degree * 1000000000LL, {56756, 32768}), "whole turns are reduced without looping");
    Require(Rotates({5 * Degree, 0}, 1, {5 * Degree, 0}), "a tiny turn keeps the vector");
    Require(Rotates({7, -9}, 0, {7, -9}) && Rotates({0, 0}, 45 * Degree, {0, 0}), "a zero angle or vector is unchanged");
    Require(Rotates({0x7FFFFFFFFFFFLL, 3}, 0, {0x7FFFFFFFFFFFLL, 3}), "a zero angle takes any magnitude");
    Require(Rotates({1 << 30, 0}, 30 * Degree, {929887680, 536870952}) && Rotates({527858757, 1038467225}, -60 * Degree, {1163268368, 62094564}),
        "large vectors keep the FT_LONG64 downscale rounding");
    Require(Rotates({1LL << 34, 0}, 90 * Degree, {-3248, 17179869184LL}) && Rotates({-(1LL << 35), 0}, 30 * Degree, {-29756405856LL, -17179869984LL}),
        "components above 32 bits are shifted right by 4 before the CORDIC");
    GuestVector overflowing{1LL << 36, 0};
    Require(Overflows([&] { sceFreeTypeOtVectorRotate_nid_no_patch(&overflowing, 30 * Degree); }) && overflowing.x == 1LL << 36 && overflowing.y == 0,
        "an overflowing downscale throws before writing");
    GuestVector minimum{std::numeric_limits<std::int64_t>::min(), 0};
    Require(Overflows([&] { sceFreeTypeOtVectorRotate_nid_no_patch(&minimum, 1); }) && minimum.x == std::numeric_limits<std::int64_t>::min(),
        "an INT64_MIN component throws");
    Require(Throws([] { sceFreeTypeOtVectorRotate_nid_no_patch(nullptr, Degree); }), "a null vector throws");
    Require(Throws([] { sceFreeTypeOtVectorRotate_nid_no_patch(reinterpret_cast<GuestVector*>(0x10), Degree); }), "an unwritable vector throws");
    Require(Throws([] { sceFreeTypeOtVectorRotate_nid_no_patch(nullptr, 0); }) && Throws([] { sceFreeTypeOtVectorRotate_nid_no_patch(reinterpret_cast<GuestVector*>(0x10), 0); }), "a zero angle still reads the vector first");

    GuestVector vector{-1, -1};
    sceFreeTypeOtVectorFromPolar_nid_no_patch(&vector, Degree, 30 * Degree);
    Require(vector.x == 56756 && vector.y == 32768, "FT_Vector_From_Polar rotates the length");
    sceFreeTypeOtVectorFromPolar_nid_no_patch(&vector, -5, 0);
    Require(vector.x == -5 && vector.y == 0, "FT_Vector_From_Polar with no angle stores the length");
    sceFreeTypeOtVectorFromPolar_nid_no_patch(&vector, 1LL << 34, 30 * Degree);
    Require(vector.x == 14878202880LL && vector.y == 8589935040LL, "FT_Vector_From_Polar takes lengths above 32 bits");
    Require(Overflows([&] { sceFreeTypeOtVectorFromPolar_nid_no_patch(&vector, 1LL << 40, 45 * Degree); }) && vector.x == 14878202880LL && vector.y == 8589935040LL,
        "FT_Vector_From_Polar throws for an overflowing downscale before writing");
    Require(Throws([] { sceFreeTypeOtVectorFromPolar_nid_no_patch(nullptr, Degree, 0); }), "FT_Vector_From_Polar throws for a null vector");
    Require(Throws([] { sceFreeTypeOtVectorFromPolar_nid_no_patch(reinterpret_cast<GuestVector*>(0x10), Degree, 0); }), "an unwritable vector throws");
}

void Trigonometry() {
    struct Case {
        std::int64_t angle;
        std::int64_t cosine;
        std::int64_t sine;
        std::int64_t tangent;
        GuestVector unit;
    };
    const std::array<Case, 13> cases{{
        {0, 65536, 0, 0, {65536, -1}},
        {1, 65536, 0, 0, {65536, 0}},
        {Degree, 65526, 1143, 1144, {65526, 1143}},
        {30 * Degree, 56755, 32768, 37837, {56755, 32768}},
        {45 * Degree, 46340, 46340, 65536, {46340, 46340}},
        {60 * Degree, 32768, 56755, 113512, {32768, 56755}},
        {120 * Degree, -32768, 56755, -113512, {-32769, 56755}},
        {180 * Degree, -65536, 0, 0, {-65537, 0}},
        {-30 * Degree, 56755, -32768, -37837, {56755, -32769}},
        {270 * Degree, 0, -65536, -2030355326, {0, -65537}},
        {0x12345, 65523, 1301, 1302, {65523, 1301}},
        {-0x7654321, -3729, -65429, 1149802, {-3730, -65430}},
        {30 * Degree + 360 * Degree * 1000000000LL, 56755, 32768, 37837, {56755, 32768}},
    }};
    for (const Case& test : cases) {
        Require(sceFreeTypeOtCos_nid_no_patch(test.angle) == test.cosine, "FT_Cos follows the 2.4.11 CORDIC and truncates toward zero");
        Require(sceFreeTypeOtSin_nid_no_patch(test.angle) == test.sine, "FT_Sin is the 2.4.11 FT_Cos of the complement");
        Require(sceFreeTypeOtTan_nid_no_patch(test.angle) == test.tangent, "FT_Tan divides the 2.4.11 CORDIC vector");
        GuestVector unit{-7, -7};
        sceFreeTypeOtVectorUnit_nid_no_patch(&unit, test.angle);
        Require(unit.x == test.unit.x && unit.y == test.unit.y, "FT_Vector_Unit shifts the 2.4.11 CORDIC vector right by 12");
    }
    Require(sceFreeTypeOtTan_nid_no_patch(90 * Degree) == -1347442005 && sceFreeTypeOtTan_nid_no_patch(-90 * Degree) == -2030355326,
        "FT_Tan at a quarter turn keeps the 32-bit quotient of the FT_LONG64 FT_DivFix");
    constexpr std::int64_t maximum = std::numeric_limits<std::int64_t>::max();
    constexpr std::int64_t minimum = std::numeric_limits<std::int64_t>::min();
    Require(sceFreeTypeOtCos_nid_no_patch(maximum) == -24550 && sceFreeTypeOtCos_nid_no_patch(16252927) == -24550, "FT_Cos reduces any angle by whole turns");
    Require(sceFreeTypeOtSin_nid_no_patch(minimum + 90 * Degree + 1) == sceFreeTypeOtCos_nid_no_patch(maximum), "FT_Sin takes the smallest angle whose complement fits");
    Require(Overflows([&] { sceFreeTypeOtSin_nid_no_patch(minimum + 90 * Degree); }) && Overflows([&] { sceFreeTypeOtSin_nid_no_patch(minimum); }),
        "FT_Sin throws where the complement overflows");
    Require(sceFreeTypeOtAngleDiff_nid_no_patch(0, 270 * Degree) == -90 * Degree && sceFreeTypeOtAngleDiff_nid_no_patch(350 * Degree, 10 * Degree) == 20 * Degree &&
            sceFreeTypeOtAngleDiff_nid_no_patch(10 * Degree, 350 * Degree) == -20 * Degree && sceFreeTypeOtAngleDiff_nid_no_patch(0, -180 * Degree) == 180 * Degree &&
            sceFreeTypeOtAngleDiff_nid_no_patch(1000 * Degree, -1000 * Degree) == 160 * Degree && sceFreeTypeOtAngleDiff_nid_no_patch(maximum, maximum - 7) == -7,
        "FT_Angle_Diff returns the difference in (-180, 180] degrees");
    Require(Overflows([&] { sceFreeTypeOtAngleDiff_nid_no_patch(minimum, 1); }) && Overflows([&] { sceFreeTypeOtAngleDiff_nid_no_patch(1, minimum); }) &&
            Overflows([&] { sceFreeTypeOtAngleDiff_nid_no_patch(-1, maximum); }),
        "FT_Angle_Diff throws where the difference overflows");
    sceFreeTypeOtVectorUnit_nid_no_patch(nullptr, std::numeric_limits<std::int64_t>::min());
    sceFreeTypeOtVectorUnit_nid_no_patch(reinterpret_cast<GuestVector*>(std::uintptr_t{1}), std::numeric_limits<std::int64_t>::min());
}

void HostWriteAndErrno() {
    const ScopedHostWriteHook hostWriteHook;

    auto expectHostWrite = [](const void* pointer, std::size_t bytes) {
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(pointer);
        g_expectedHostWriteBytes = bytes;
        g_expectedHostWriteHits = 0;
    };

    GuestVector vector{3 * Degree, 4 * Degree};
    std::int64_t length = 11;
    std::int64_t angle = 22;
    auto* badInt64 = reinterpret_cast<std::int64_t*>(std::uintptr_t{0x10});
    auto* badVector = reinterpret_cast<GuestVector*>(std::uintptr_t{0x10});

    expectHostWrite(badInt64, sizeof(std::int64_t));
    errno = 71;
    Require(Throws([&] { sceFreeTypeOtVectorPolarize_nid_no_patch(&vector, badInt64, &angle); }), "polarize bad length throws");
    Require(g_expectedHostWriteHits == 1 && angle == 22 && errno == 71, "polarize bad length opens HostWrite and preserves errno");

    expectHostWrite(badInt64, sizeof(std::int64_t));
    errno = 72;
    Require(Throws([&] { sceFreeTypeOtVectorPolarize_nid_no_patch(&vector, &length, badInt64); }), "polarize bad angle throws");
    Require(g_expectedHostWriteHits == 1 && length == 11 && errno == 72, "polarize bad angle opens HostWrite and preserves errno");

    expectHostWrite(&length, sizeof(length));
    errno = EBUSY;
    sceFreeTypeOtVectorPolarize_nid_no_patch(&vector, &length, &angle);
    Require(length == 5 * Degree && angle == 3481920 && g_expectedHostWriteHits == 2 && errno == EBUSY, "polarize valid length opens HostWrite and preserves errno");

    expectHostWrite(&angle, sizeof(angle));
    errno = EBUSY;
    sceFreeTypeOtVectorPolarize_nid_no_patch(&vector, &length, &angle);
    Require(length == 5 * Degree && angle == 3481920 && g_expectedHostWriteHits == 2 && errno == EBUSY, "polarize valid angle opens HostWrite and preserves errno");

    expectHostWrite(badVector, sizeof(GuestVector));
    errno = 73;
    Require(Throws([&] { sceFreeTypeOtVectorFromPolar_nid_no_patch(badVector, Degree, 30 * Degree); }), "from polar bad vector throws");
    Require(g_expectedHostWriteHits == 1 && errno == 73, "from polar bad vector opens HostWrite and preserves errno");

    GuestVector outVector{-1, -1};
    expectHostWrite(&outVector, sizeof(outVector));
    errno = EBUSY;
    sceFreeTypeOtVectorFromPolar_nid_no_patch(&outVector, Degree, 30 * Degree);
    Require(outVector.x == 56756 && outVector.y == 32768 && g_expectedHostWriteHits == 2 && errno == EBUSY, "from polar valid vector opens HostWrite and preserves errno");

    expectHostWrite(badVector, sizeof(GuestVector));
    errno = 74;
    Require(Throws([&] { sceFreeTypeOtVectorRotate_nid_no_patch(badVector, 90 * Degree); }), "rotate bad vector throws");
    Require(g_expectedHostWriteHits == 0 && errno == 74, "rotate reads the vector before it opens HostWrite, as FreeType 2.4.11 reads vec first");

    static const GuestVector readOnlyVector{7, -9};
    auto* const readOnly = const_cast<GuestVector*>(&readOnlyVector);
    sceFreeTypeOtVectorRotate_nid_no_patch(readOnly, 0);
    Require(readOnlyVector.x == 7 && readOnlyVector.y == -9, "rotate by a zero angle does not write the vector");
    Require(Throws([&] { sceFreeTypeOtVectorRotate_nid_no_patch(readOnly, 90 * Degree); }), "rotate faults on a read-only vector it has to write");

    GuestVector rotVector{Degree, 0};
    expectHostWrite(&rotVector, sizeof(rotVector));
    errno = EBUSY;
    sceFreeTypeOtVectorRotate_nid_no_patch(&rotVector, 90 * Degree);
    Require(rotVector.x == 0 && rotVector.y == Degree && g_expectedHostWriteHits == 2 && errno == EBUSY, "rotate valid vector opens HostWrite and preserves errno");
}

}

int main() {
    Lengths();
    Polarize();
    Rotate();
    Trigonometry();
    HostWriteAndErrno();
    std::puts("Guest FreeType Ot polar tests passed");
    return 0;
}
