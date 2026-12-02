#include "prx/libSceFont/include/Api.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>

namespace {

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "GuestFontControl check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

template<typename Call>
bool Throws(Call call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

}

int main() {
    Require(Throws([] { sceFontControl(0x46fa00, nullptr, 0); }));
    Require(Throws([] { sceFontControl(0, nullptr, 0); }));
    Require(Throws([] { sceFontControl(-1, nullptr, 0); }));
    std::puts("GuestFontControl passed");
    return 0;
}
