#include "prx/libSceIcu/include/Normalizer2ImplStatic.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace {

void Expect(bool condition, const char* what, unsigned value) {
    if (!condition) {
        std::fprintf(stderr, "Normalizer2Impl static check failed: %s at 0x%04x\n", what, value);
        std::abort();
    }
}

}

int main() {
    for (unsigned value = 0; value <= 0xffff; ++value) {
        const auto norm16 = static_cast<std::uint16_t>(value);
        Expect(_ZN6icu_6815Normalizer2Impl25getCCFromNormalYesOrMaybeEt_nid_postfix(norm16) == static_cast<std::uint8_t>(value >> 1), "getCCFromNormalYesOrMaybe", value);
        Expect(_ZN6icu_6815Normalizer2Impl19getCCFromYesOrMaybeEt_nid_postfix(norm16) == (value >= 0xfc00 ? static_cast<std::uint8_t>(value >> 1) : 0), "getCCFromYesOrMaybe", value);
        Expect(_ZN6icu_6815Normalizer2Impl7isInertEt_nid_postfix(norm16) == (value == 1), "isInert", value);
        Expect(_ZN6icu_6815Normalizer2Impl7isJamoLEt_nid_postfix(norm16) == (value == 2), "isJamoL", value);
        Expect(_ZN6icu_6815Normalizer2Impl8isJamoVTEt_nid_postfix(norm16) == (value == 0xfe00), "isJamoVT", value);
    }
    Expect(_ZN6icu_6815Normalizer2Impl19getCCFromYesOrMaybeEt_nid_postfix(0xfbff) == 0, "below MIN_NORMAL_MAYBE_YES", 0xfbff);
    Expect(_ZN6icu_6815Normalizer2Impl19getCCFromYesOrMaybeEt_nid_postfix(0xfde6) == 0xf3, "maybe-yes ccc 243", 0xfde6);
    Expect(_ZN6icu_6815Normalizer2Impl25getCCFromNormalYesOrMaybeEt_nid_postfix(0xfc00 | (230 << 1)) == 0xe6, "ccc 230", 0xfc00 | (230 << 1));
    std::puts("Normalizer2Impl static tests passed");
    return 0;
}
