#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

struct Row {
    std::uint64_t x, y;
    int iy;
    std::uint64_t expected;
};

const Row Rows[] = {
    {0x0000000000000000ull, 0x0000000000000000ull, 0, 0x0000000000000000ull},
    {0x3e10000000000000ull, 0x0000000000000000ull, 0, 0x3e10000000000000ull},
    {0x3fb999999999999aull, 0x0000000000000000ull, 0, 0x3fb98eaecb8bcb2cull},
    {0xbfb999999999999aull, 0x0000000000000000ull, 0, 0xbfb98eaecb8bcb2cull},
    {0x3fe0000000000000ull, 0x0000000000000000ull, 0, 0x3fdeaee8744b05f0ull},
    {0x3fe0000000000000ull, 0x3c80000000000000ull, 1, 0x3fdeaee8744b05f0ull},
    {0x3fe921fb54442d18ull, 0x0000000000000000ull, 0, 0x3fe6a09e667f3bccull},
    {0x3fe921fb54442d18ull, 0x3c81a62633145c07ull, 1, 0x3fe6a09e667f3bcdull},
    {0xbfe921fb54442d18ull, 0xbc81a62633145c07ull, 1, 0xbfe6a09e667f3bcdull},
    {0x3fd3333333333333ull, 0xbc70000000000000ull, 1, 0x3fd2e9cd95baba33ull},
    {0x3fe3333333333333ull, 0x3eb0000000000000ull, 1, 0x3fe2118ebb7c4b96ull},
    {0x3fe3333333333333ull, 0x3eb0000000000000ull, 0, 0x3fe2118d17a54159ull},
};

}

int main() {
    int row = 0;
    for (const Row& entry : Rows) {
        const double result = __kernel_sin_nid_postfix(std::bit_cast<double>(entry.x), std::bit_cast<double>(entry.y), entry.iy);
        if (std::bit_cast<std::uint64_t>(result) != entry.expected) {
            std::fprintf(stderr, "__kernel_sin row %d: got %016llx, expected %016llx\n", row, static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(result)), static_cast<unsigned long long>(entry.expected));
            std::abort();
        }
        ++row;
    }
    return 0;
}
