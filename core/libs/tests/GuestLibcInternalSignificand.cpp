#include "prx/libSceLibcInternal/include/MathInternals.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <bit>
#include <cerrno>
#include <cfenv>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal significand: %s\n", message);
    std::abort();
}

struct MeasuredDouble {
    std::uint64_t input;
    std::uint64_t expected;
    const char* message;
};

struct MeasuredFloat {
    std::uint32_t input;
    std::uint32_t expected;
    bool inexact;
    const char* message;
};

constexpr MeasuredDouble MeasuredDoubles[] = {
    {0x3ff0000000000000ull, 0x3ff0000000000000ull, "measured double one"},
    {0x0000000000100000ull, 0x3ff0000000000000ull, "measured double subnormal 0x100000"},
    {0x000000000007ffffull, 0x3ffffffc00000000ull, "measured double largest subnormal"},
    {0x0000000000000001ull, 0x3ff0000000000000ull, "measured double least subnormal"},
    {0x0000000000000000ull, 0x0000000000000000ull, "measured double positive zero"},
    {0x8000000000000000ull, 0x8000000000000000ull, "measured double negative zero"},
    {0x7ff0000000000000ull, 0x7ff0000000000000ull, "measured double positive infinity"},
    {0xfff0000000000000ull, 0xfff0000000000000ull, "measured double negative infinity"},
    {0x7ff8000000000000ull, 0x7ff8000000000000ull, "measured double quiet NaN"},
    {0xfff8000000000000ull, 0xfff8000000000000ull, "measured double negative quiet NaN"},
    {0xc018000000000000ull, 0xbff8000000000000ull, "measured double negative six"},
    {0x3fb999999999999aull, 0x3ff999999999999aull, "measured double one tenth"},
};

constexpr MeasuredFloat MeasuredFloats[] = {
    {0x3f800000u, 0x3f800000u, false, "measured float one"},
    {0x00000001u, 0x3f800000u, false, "measured float least subnormal"},
    {0x007fffffu, 0x3ffffffeu, false, "measured float largest subnormal"},
    {0x00000000u, 0x00000000u, false, "measured float positive zero"},
    {0x80000000u, 0x80000000u, false, "measured float negative zero"},
    {0x7f800000u, 0x7f800000u, true, "measured float positive infinity"},
    {0xff800000u, 0xff800000u, true, "measured float negative infinity"},
    {0x7fc00000u, 0x7fc00000u, true, "measured float quiet NaN"},
    {0xffc00000u, 0xffc00000u, true, "measured float negative quiet NaN"},
    {0xc0c00000u, 0xbfc00000u, false, "measured float negative six"},
};

void CheckMeasuredDouble(const MeasuredDouble& item) {
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    const double result = sceLibcInternalSignificand_nid_no_patch(std::bit_cast<double>(item.input));
    Require(std::bit_cast<std::uint64_t>(result) == item.expected, item.message);
    Require(std::fetestexcept(FE_INVALID | FE_DIVBYZERO | FE_INEXACT) == 0, item.message);
    Require(errno == 0, item.message);
}

void CheckMeasuredFloat(const MeasuredFloat& item) {
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    const float result = sceLibcInternalSignificandF_nid_no_patch(std::bit_cast<float>(item.input));
    Require(std::bit_cast<std::uint32_t>(result) == item.expected, item.message);
    Require((std::fetestexcept(FE_INEXACT) != 0) == item.inexact, item.message);
    Require(std::fetestexcept(FE_INVALID | FE_DIVBYZERO) == 0, item.message);
    Require(errno == 0, item.message);
}

}

int main() {
    Require(sceLibcInternalSignificand_nid_no_patch(12.0) == 1.5, "double normal value");
    Require(sceLibcInternalSignificand_nid_no_patch(-0.375) == -1.5, "double negative normal value");
    Require(sceLibcInternalSignificand_nid_no_patch(0x1p-1074) == 1.0, "double least subnormal");
    Require(sceLibcInternalSignificand_nid_no_patch(-0x1p-1074) == -1.0, "double negative least subnormal");
    Require(sceLibcInternalSignificand_nid_no_patch(0.0) == 0.0 && !std::signbit(sceLibcInternalSignificand_nid_no_patch(0.0)), "double positive zero");
    Require(sceLibcInternalSignificand_nid_no_patch(-0.0) == 0.0 && std::signbit(sceLibcInternalSignificand_nid_no_patch(-0.0)), "double negative zero");
    Require(sceLibcInternalSignificand_nid_no_patch(std::numeric_limits<double>::infinity()) == std::numeric_limits<double>::infinity(), "double positive infinity");
    Require(sceLibcInternalSignificand_nid_no_patch(-std::numeric_limits<double>::infinity()) == -std::numeric_limits<double>::infinity(), "double negative infinity");
    Require(std::isnan(sceLibcInternalSignificand_nid_no_patch(std::numeric_limits<double>::quiet_NaN())), "double NaN");

    Require(sceLibcInternalSignificandF_nid_no_patch(12.0f) == 1.5f, "float normal value");
    Require(sceLibcInternalSignificandF_nid_no_patch(-0.375f) == -1.5f, "float negative normal value");
    Require(sceLibcInternalSignificandF_nid_no_patch(0x1p-149f) == 1.0f, "float least subnormal");
    Require(sceLibcInternalSignificandF_nid_no_patch(-0x1p-149f) == -1.0f, "float negative least subnormal");
    Require(sceLibcInternalSignificandF_nid_no_patch(0.0f) == 0.0f && !std::signbit(sceLibcInternalSignificandF_nid_no_patch(0.0f)), "float positive zero");
    Require(sceLibcInternalSignificandF_nid_no_patch(-0.0f) == 0.0f && std::signbit(sceLibcInternalSignificandF_nid_no_patch(-0.0f)), "float negative zero");
    Require(sceLibcInternalSignificandF_nid_no_patch(std::numeric_limits<float>::infinity()) == std::numeric_limits<float>::infinity(), "float positive infinity");
    Require(sceLibcInternalSignificandF_nid_no_patch(-std::numeric_limits<float>::infinity()) == -std::numeric_limits<float>::infinity(), "float negative infinity");
    Require(std::isnan(sceLibcInternalSignificandF_nid_no_patch(std::numeric_limits<float>::quiet_NaN())), "float NaN");

    for (const auto& item : MeasuredDoubles) CheckMeasuredDouble(item);
    for (const auto& item : MeasuredFloats) CheckMeasuredFloat(item);

    std::puts("libc internal significand checks passed");
    return 0;
}
