#include "prx/libSceFreeTypeOt/include/Polar.hpp"
#include "prx/libc/include/GuestArena.hpp"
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
    Require(Throws([] { sceFreeTypeOtVectorLength_nid_no_patch(nullptr); }), "a null vector throws");
    Require(Throws([] { sceFreeTypeOtVectorLength_nid_no_patch(reinterpret_cast<GuestVector*>(0x10)); }), "an unreadable vector throws");
}

void Polarize() {
    Require(Polar(3 * Degree, 4 * Degree, 5 * Degree, 3481920), "a 3-4-5 vector has its CORDIC angle");
    Require(Polar(-64, 0, 64, 180 * Degree) && Polar(0, -64, 64, -90 * Degree), "axis vectors have exact angles");
    Require(Polar(-100, 100, 141, 135 * Degree) && Polar(1000, -1, 1000, -3744), "the length is truncated and the angle padded to 32");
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
    Require(Throws([] { sceFreeTypeOtVectorRotate_nid_no_patch(nullptr, Degree); }), "a null vector throws");
    Require(Throws([] { sceFreeTypeOtVectorRotate_nid_no_patch(reinterpret_cast<GuestVector*>(0x10), Degree); }), "an unwritable vector throws");
    Require(Throws([] { sceFreeTypeOtVectorRotate_nid_no_patch(nullptr, 0); }) && Throws([] { sceFreeTypeOtVectorRotate_nid_no_patch(reinterpret_cast<GuestVector*>(0x10), 0); }), "a zero angle still reads the vector first");

    GuestVector vector{-1, -1};
    sceFreeTypeOtVectorFromPolar_nid_no_patch(&vector, Degree, 30 * Degree);
    Require(vector.x == 56756 && vector.y == 32768, "FT_Vector_From_Polar rotates the length");
    sceFreeTypeOtVectorFromPolar_nid_no_patch(&vector, -5, 0);
    Require(vector.x == -5 && vector.y == 0, "FT_Vector_From_Polar with no angle stores the length");
    Require(Throws([] { sceFreeTypeOtVectorFromPolar_nid_no_patch(nullptr, Degree, 0); }), "FT_Vector_From_Polar throws for a null vector");
    Require(Throws([] { sceFreeTypeOtVectorFromPolar_nid_no_patch(reinterpret_cast<GuestVector*>(0x10), Degree, 0); }), "an unwritable vector throws");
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
    HostWriteAndErrno();
    std::puts("Guest FreeType Ot polar tests passed");
    return 0;
}
