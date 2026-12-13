#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

void Require(bool value, const char* what, int row) {
    if (value) return;
    std::fprintf(stderr, "failed: %s (row %d)\n", what, row);
    std::abort();
}

struct Row {
    std::uint64_t x, y;
    int iy;
    std::uint64_t result;
};

const Row Rows[] = {
    {0x3fe0000000000000ull, 0x0000000000000000ull, 0, 0x3fdeaee8744b05f0ull},
    {0xbfe921fb54442d18ull, 0x0000000000000000ull, 0, 0xbfe6a09e667f3bccull},
    {0x3ee4f8b588e368f1ull, 0x0000000000000000ull, 0, 0x3ee4f8b588e1e8a2ull},
    {0x3fd0000000000000ull, 0x3c32725dd1d243acull, 1, 0x3fcfaaeed4f31577ull},
    {0xbfe3333333333333ull, 0xbc82725dd1d243acull, 1, 0xbfe2118d17a54159ull},
    {0x3fe921fb54442d18ull, 0x3c81a62633145c07ull, 1, 0x3fe6a09e667f3bcdull},
    {0x3fb999999999999aull, 0x0000000000000000ull, 1, 0x3fb98eaecb8bcb2cull},
    {0x0000000000000000ull, 0x0000000000000000ull, 0, 0x0000000000000000ull},
};

double Ulp(double value) {
    return std::nextafter(std::fabs(value), INFINITY) - std::fabs(value);
}

}

int main() {
    int row = 0;
    for (const Row& entry : Rows) {
        const double result = __kernel_sin_nid_postfix(std::bit_cast<double>(entry.x), std::bit_cast<double>(entry.y), entry.iy);
        Require(std::bit_cast<std::uint64_t>(result) == entry.result, "FreeBSD k_sin.c result bits", row);
        ++row;
    }
    for (int step = -1000; step <= 1000; ++step) {
        const double x = 0.785398 * step / 1000.0;
        const double result = __kernel_sin_nid_postfix(x, 0.0, 0);
        Require(std::fabs(result - std::sin(x)) <= Ulp(std::sin(x)), "within one ulp of sin", step);
    }
    const double nan = __kernel_sin_nid_postfix(NAN, 0.0, 0);
    Require(std::isnan(nan), "NaN propagates", 0);
    std::puts("ok");
    return 0;
}
