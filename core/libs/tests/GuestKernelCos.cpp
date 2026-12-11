#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

struct CosRow {
    std::uint64_t x, y, expected;
};

struct FloatRow {
    std::uint64_t x;
    std::uint32_t sine, cosine;
};

const CosRow CosRows[] = {
    {0x0000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull},
    {0x3e10000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull},
    {0x3fb999999999999aull, 0x0000000000000000ull, 0x3fefd712f9a817c1ull},
    {0xbfb999999999999aull, 0x0000000000000000ull, 0x3fefd712f9a817c1ull},
    {0x3fe0000000000000ull, 0x0000000000000000ull, 0x3fec1528065b7d50ull},
    {0x3fe0000000000000ull, 0x3c80000000000000ull, 0x3fec1528065b7d4full},
    {0x3fe921fb54442d18ull, 0x0000000000000000ull, 0x3fe6a09e667f3bcdull},
    {0x3fe921fb54442d18ull, 0x3c81a62633145c07ull, 0x3fe6a09e667f3bcdull},
    {0xbfe921fb54442d18ull, 0xbc81a62633145c07ull, 0x3fe6a09e667f3bcdull},
    {0x3fd3333333333333ull, 0xbc70000000000000ull, 0x3fee921dd42f09baull},
    {0x3fe3333333333333ull, 0x3eb0000000000000ull, 0x3fea6925091527e2ull},
};

const FloatRow FloatRows[] = {
    {0x0000000000000000ull, 0x00000000u, 0x3f800000u},
    {0x3e10000000000000ull, 0x30800000u, 0x3f800000u},
    {0x3fb999999999999aull, 0x3dcc7576u, 0x3f7eb898u},
    {0xbfb999999999999aull, 0xbdcc7576u, 0x3f7eb898u},
    {0x3fd3333333333333ull, 0x3e974e6du, 0x3f7490efu},
    {0x3fe0000000000000ull, 0x3ef57744u, 0x3f60a940u},
    {0x3fe3333333333333ull, 0x3f108c69u, 0x3f534932u},
    {0x3fe921fb54442d18ull, 0x3f3504f3u, 0x3f3504f3u},
    {0xbfe921fb54442d18ull, 0xbf3504f3u, 0x3f3504f3u},
};

void Require(bool value, const char* name, int row) {
    if (value) return;
    std::fprintf(stderr, "%s failed at row %d\n", name, row);
    std::abort();
}

}

int main() {
    int row = 0;
    for (const CosRow& entry : CosRows) {
        const double result = __kernel_cos_nid_postfix(std::bit_cast<double>(entry.x), std::bit_cast<double>(entry.y));
        Require(std::bit_cast<std::uint64_t>(result) == entry.expected, "__kernel_cos", row++);
    }
    row = 0;
    for (const FloatRow& entry : FloatRows) {
        const double x = std::bit_cast<double>(entry.x);
        Require(std::bit_cast<std::uint32_t>(__kernel_sindf_nid_postfix(x)) == entry.sine, "__kernel_sindf", row);
        Require(std::bit_cast<std::uint32_t>(__kernel_cosdf_nid_postfix(x)) == entry.cosine, "__kernel_cosdf", row++);
    }
    return 0;
}
