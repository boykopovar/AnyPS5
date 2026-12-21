#include "prx/libSceLibcInternal/include/MathInternals.hpp"
#include "prx/libc/include/Api.hpp"
#include <bit>
#include <cfenv>
#include <cstdint>
#include <limits>

namespace {

int NegateExponent(int exponent) {
    return exponent == std::numeric_limits<int>::min() ? exponent : -exponent;
}

bool IsInfinityOrQuietNaN(float x) {
    const std::uint32_t magnitude = std::bit_cast<std::uint32_t>(x) & 0x7fffffffu;
    return magnitude == 0x7f800000u || (magnitude > 0x7f800000u && (magnitude & 0x00400000u) != 0);
}

void RaiseInexact() {
    volatile float one = 1.0f;
    const volatile float rounded = one + 0x1p-24f;
    (void)rounded;
}

}

extern "C" {

double APS5_VABI sceLibcInternalSignificand_nid_no_patch(double x) {
    return scalbn_nid_postfix(x, NegateExponent(ilogb_nid_postfix(x)));
}
APS5_EXPORT("Az3tTyAy380", sceLibcInternalSignificand_nid_no_patch);

float APS5_VABI sceLibcInternalSignificandF_nid_no_patch(float x) {
    const float result = scalbnf_nid_postfix(x, NegateExponent(ilogbf_nid_postfix(x)));
    if (IsInfinityOrQuietNaN(x) && std::fegetround() == FE_TONEAREST) RaiseInexact();
    return result;
}
APS5_EXPORT("L2YaHYQdmHw", sceLibcInternalSignificandF_nid_no_patch);

}
