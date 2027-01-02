#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestCpu.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <algorithm>
#include <bit>
#include <cerrno>
#include <cfenv>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <initializer_list>
#include <source_location>
#include <span>
#include <stdexcept>
#include <xmmintrin.h>

static_assert(sizeof(GuestFloatingPointEnvironment) == 32);
extern "C" {

struct LibcFloatConstant { std::uint32_t bits[4]; };
extern LibcFloatConstant _FInf_nid_postfix;
extern LibcFloatConstant _FNan_nid_postfix;
extern LibcFloatConstant _FDenorm_nid_postfix;
extern LibcFloatConstant _FSnan_nid_postfix;
union SonyDconst { unsigned short _Word[8]; float _Float; double _Double; long double _Long_double; };
extern SonyDconst _Inf_nid_postfix;
extern SonyDconst _Denorm_nid_postfix;
extern SonyDconst _Hugeval_nid_postfix;
extern SonyDconst _Nan_nid_postfix;
extern SonyDconst _Snan_nid_postfix;
extern SonyDconst _LDenorm_nid_postfix;
extern SonyDconst _LInf_nid_postfix;
extern SonyDconst _LNan_nid_postfix;
extern SonyDconst _LSnan_nid_postfix;
extern int signgam_nid_postfix;

struct DinkumwareFloatCharacteristics {
    int digits;
    int mantissaDigits;
    int maxExponent10;
    int maxExponent;
    int minExponent10;
    int minExponent;
    alignas(16) unsigned char epsilon[16];
    alignas(16) unsigned char max[16];
    alignas(16) unsigned char min[16];
};
extern DinkumwareFloatCharacteristics _Flt_nid_postfix;
extern DinkumwareFloatCharacteristics _Dbl_nid_postfix;
extern DinkumwareFloatCharacteristics _Ldbl_nid_postfix;
}
static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (value) return;
    std::fprintf(stderr, "%s:%u: requirement failed\n", location.file_name(), location.line());
    std::abort();
}
template <typename TAction>
static bool GuestFaults(const char* function, TAction action) {
    constexpr const char* suffix = " called with an input the console module faults on";
    try {
        action();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t functionLength = std::strlen(function);
        return std::strncmp(message, function, functionLength) == 0
            && std::strncmp(message + functionLength, suffix, std::strlen(suffix)) == 0;
    }
    return false;
}
constexpr int StandardExceptions = FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW | FE_INEXACT;

static void CheckLdexpSpecialValues() {
    constexpr double infinity = std::numeric_limits<double>::infinity();
    Require(ldexp_nid_postfix(1., 10) == 1024. && ldexp_nid_postfix(-1.5, 3) == -12. && ldexp_nid_postfix(3., -1) == 1.5);
    Require(ldexp_nid_postfix(5., 0) == 5.);
    Require(std::bit_cast<std::uint64_t>(ldexp_nid_postfix(0., 1000)) == 0);
    Require(std::bit_cast<std::uint64_t>(ldexp_nid_postfix(-0., -1000)) == 0x8000000000000000ull);
    Require(ldexp_nid_postfix(infinity, -5) == infinity && ldexp_nid_postfix(-infinity, -5) == -infinity);
    Require(std::isnan(ldexp_nid_postfix(std::numeric_limits<double>::quiet_NaN(), 3)));
    Require(ldexp_nid_postfix(1., 2000) == infinity && ldexp_nid_postfix(-1., 2000) == -infinity);
    Require(std::bit_cast<std::uint64_t>(ldexp_nid_postfix(1., -2000)) == 0);
    Require(std::bit_cast<std::uint64_t>(ldexp_nid_postfix(-1., -2000)) == 0x8000000000000000ull);
    Require(std::bit_cast<std::uint64_t>(ldexp_nid_postfix(1., -1074)) == 1);
    Require(ldexp_nid_postfix(0x1p-1074, 1074) == 1.);
}

static void CheckLdexpRoundingModes() {
    static constexpr struct {
        std::uint64_t bits;
        int exponent;
        std::uint64_t expected;
        int exceptions;
        int error;
    } cases[] = {
        {0x3ff0000000000000ull, 1024, 0x7ff0000000000000ull, FE_OVERFLOW | FE_INEXACT, ERANGE},
        {0xbff0000000000000ull, 1024, 0xfff0000000000000ull, FE_OVERFLOW | FE_INEXACT, ERANGE},
        {0x0000000000000001ull, 2098, 0x7ff0000000000000ull, FE_OVERFLOW | FE_INEXACT, ERANGE},
        {0x3ff0000000000000ull, -1080, 0x0000000000000000ull, FE_UNDERFLOW | FE_INEXACT, ERANGE},
        {0xbff0000000000000ull, -1080, 0x8000000000000000ull, FE_UNDERFLOW | FE_INEXACT, ERANGE},
        {0x4008000000000000ull, -1075, 0x0000000000000002ull, 0, 0},
        {0x4014000000000000ull, -1075, 0x0000000000000002ull, 0, 0},
        {0x3ff8000000000000ull, -1074, 0x0000000000000002ull, 0, 0},
        {0x3ff0000000000001ull, -1023, 0x0008000000000000ull, 0, 0},
        {0x3ff0000000000000ull, 3, 0x4020000000000000ull, 0, 0},
    };
    const int savedError = errno;
    const int saved = std::fegetround();
    for (const int mode : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO}) {
        for (const auto& item : cases) {
            Require(std::fesetround(mode) == 0 && std::feclearexcept(FE_ALL_EXCEPT) == 0);
            errno = 97;
            const std::uint64_t result = std::bit_cast<std::uint64_t>(ldexp_nid_postfix(std::bit_cast<double>(item.bits), item.exponent));
            const int exceptions = std::fetestexcept(FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW | FE_INEXACT);
            const int error = errno;
            Require(std::fesetround(saved) == 0);
            Require(result == item.expected && exceptions == item.exceptions && error == (item.error != 0 ? item.error : 97));
        }
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    errno = savedError;
}

static void CheckSquareRoot() {
    Require(sqrt_nid_postfix(4.) == 2. && sqrtf_nid_postfix(6.25f) == 2.5f);
    Require(std::bit_cast<std::uint64_t>(sqrt_nid_postfix(2.)) == 0x3ff6a09e667f3bcdull);
    Require(std::bit_cast<std::uint32_t>(sqrtf_nid_postfix(2.f)) == 0x3fb504f3u);
    Require(std::bit_cast<std::uint64_t>(sqrt_nid_postfix(0x1p-1074)) == 0x1e60000000000000ull);
    Require(std::bit_cast<std::uint64_t>(sqrt_nid_postfix(-0.)) == 0x8000000000000000ull);
    Require(std::bit_cast<std::uint32_t>(sqrtf_nid_postfix(-0.f)) == 0x80000000u);
    Require(sqrt_nid_postfix(INFINITY) == INFINITY && sqrtf_nid_postfix(INFINITY) == INFINITY);
    Require(std::isnan(sqrt_nid_postfix(-1.)) && std::isnan(sqrtf_nid_postfix(-1.f)));
}

static void CheckExactOperations() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    Require(fabs_nid_postfix(-3.5) == 3.5 && fabs_nid_postfix(-INFINITY) == INFINITY);
    Require(std::bit_cast<std::uint64_t>(fabs_nid_postfix(-0.)) == 0);
    Require(std::isnan(fabs_nid_postfix(-nan)) && !std::signbit(fabs_nid_postfix(-nan)));
    Require(fabsf_nid_postfix(-3.5f) == 3.5f && fabsf_nid_postfix(-INFINITY) == INFINITY);
    Require(std::bit_cast<std::uint32_t>(fabsf_nid_postfix(-0.f)) == 0);
    Require(std::isnan(fabsf_nid_postfix(-static_cast<float>(nan))) && !std::signbit(fabsf_nid_postfix(-static_cast<float>(nan))));
    Require(fabsl_nid_postfix(-3.5L) == 3.5L && fabsl_nid_postfix(-INFINITY) == INFINITY);
    Require(std::isnan(fabsl_nid_postfix(-static_cast<long double>(nan))) && !std::signbit(fabsl_nid_postfix(-static_cast<long double>(nan))));
    Require(trunc_nid_postfix(2.7) == 2. && trunc_nid_postfix(-2.7) == -2.);
    Require(std::bit_cast<std::uint64_t>(trunc_nid_postfix(-0.5)) == 0x8000000000000000ull);
    Require(trunc_nid_postfix(4503599627370497.) == 4503599627370497. && trunc_nid_postfix(-1e300) == -1e300);
    Require(trunc_nid_postfix(-INFINITY) == -INFINITY && std::isnan(trunc_nid_postfix(nan)));
    Require(ceil_nid_postfix(2.2) == 3. && ceil_nid_postfix(-2.7) == -2. && ceil_nid_postfix(5.) == 5.);
    Require(std::bit_cast<std::uint64_t>(ceil_nid_postfix(-0.5)) == 0x8000000000000000ull);
    Require(std::bit_cast<std::uint64_t>(ceil_nid_postfix(-0.)) == 0x8000000000000000ull && ceil_nid_postfix(0x1p-1074) == 1.);
    Require(ceil_nid_postfix(4503599627370495.5) == 4503599627370496. && ceil_nid_postfix(-1e300) == -1e300);
    Require(ceil_nid_postfix(INFINITY) == INFINITY && ceil_nid_postfix(-INFINITY) == -INFINITY && std::isnan(ceil_nid_postfix(nan)));
    Require(std::fesetround(FE_DOWNWARD) == 0);
    const bool ceilIgnoresRounding = ceil_nid_postfix(2.2) == 3. && ceil_nid_postfix(-2.7) == -2.;
    Require(std::fesetround(FE_TONEAREST) == 0 && ceilIgnoresRounding);
    Require(floor_nid_postfix(2.7) == 2. && floor_nid_postfix(-2.2) == -3. && floor_nid_postfix(5.) == 5.);
    Require(std::bit_cast<std::uint64_t>(floor_nid_postfix(-0.5)) == 0xbff0000000000000ull);
    Require(std::bit_cast<std::uint64_t>(floor_nid_postfix(-0.)) == 0x8000000000000000ull && floor_nid_postfix(-0x1p-1074) == -1.);
    Require(std::bit_cast<std::uint64_t>(floor_nid_postfix(0.5)) == 0);
    Require(floor_nid_postfix(4503599627370495.5) == 4503599627370495. && floor_nid_postfix(-1e300) == -1e300);
    Require(floor_nid_postfix(INFINITY) == INFINITY && floor_nid_postfix(-INFINITY) == -INFINITY && std::isnan(floor_nid_postfix(nan)));
    Require(std::fesetround(FE_UPWARD) == 0);
    const bool floorIgnoresRounding = floor_nid_postfix(2.7) == 2. && floor_nid_postfix(-2.2) == -3.;
    Require(std::fesetround(FE_TONEAREST) == 0 && floorIgnoresRounding);
    Require(fma_nid_postfix(2., 3., 4.) == 10.);
    volatile double tenth = 0.1;
    Require(fma_nid_postfix(tenth, 10., -1.) == 0x1p-54);
    Require(fma_nid_postfix(0x1p1023, 2., -0x1p1023) == 0x1p1023);
    Require(std::isnan(fma_nid_postfix(INFINITY, 0., 1.)));
    Require(fdim_nid_postfix(4.0, 1.0) == 3.0 && fdim_nid_postfix(1.0, 4.0) == 0.0);
    Require(fdim_nid_postfix(4.0, 4.0) == 0.0 && !std::signbit(fdim_nid_postfix(1.0, 4.0)));
    Require(std::isnan(fdim_nid_postfix(std::numeric_limits<double>::quiet_NaN(), 1.0)));
    Require(std::isnan(fdim_nid_postfix(1.0, std::numeric_limits<double>::quiet_NaN())));
    Require(fdimf_nid_postfix(4.0f, 1.0f) == 3.0f && fdimf_nid_postfix(1.0f, 4.0f) == 0.0f);
    Require(fdimf_nid_postfix(4.0f, 4.0f) == 0.0f && !std::signbit(fdimf_nid_postfix(1.0f, 4.0f)));
    Require(std::isnan(fdimf_nid_postfix(std::numeric_limits<float>::quiet_NaN(), 1.0f)));
    Require(fmaf_nid_postfix(2.f, 3.f, 4.f) == 10.f);
    volatile float tenthFloat = 0.1f;
    Require(fmaf_nid_postfix(tenthFloat, 10.f, -1.f) != 0.f);
    Require(std::isnan(fmaf_nid_postfix(INFINITY, 0.f, 1.f)));
}

static void CheckRandomStateAndClassificationGuestPointers() {
    const auto rejectsKeepingErrno = [](auto call) {
        errno = 71;
        bool caught = false;
        try { call(); }
        catch (const std::invalid_argument&) { caught = true; }
        return caught && errno == 71;
    };
    static const unsigned int readOnlyState = 1;
    Require(rejectsKeepingErrno([] { rand_r_nid_postfix(reinterpret_cast<unsigned int*>(std::uintptr_t{0x10})); }));
    Require(rejectsKeepingErrno([] { rand_r_nid_postfix(const_cast<unsigned int*>(&readOnlyState)); }));
    Require(*static_cast<const volatile unsigned int*>(&readOnlyState) == 1u);
    Require(rejectsKeepingErrno([] { _Dtest_nid_postfix(reinterpret_cast<const double*>(std::uintptr_t{0x10})); }));
    Require(rejectsKeepingErrno([] { _FDtest_nid_postfix(reinterpret_cast<const float*>(std::uintptr_t{0x10})); }));
    static const double readOnlyDouble = 1.0;
    static const float readOnlyFloat = 0.0f;
    Require(_Dtest_nid_postfix(&readOnlyDouble) == -1 && _FDtest_nid_postfix(&readOnlyFloat) == 0);
    unsigned int state = 16807u;
    Require(rand_r_nid_postfix(&state) == 282475249 && state == 282475249u);
}

static void CheckNearbyint() {
    std::feclearexcept(FE_ALL_EXCEPT);
    const double zero = nearbyint_nid_postfix(0.5);
    Require(zero == 0.0 && !std::signbit(zero));
    Require(nearbyint_nid_postfix(1.5) == 2.0 && nearbyint_nid_postfix(2.5) == 2.0);
    Require(nearbyint_nid_postfix(2.7) == 3.0 && nearbyint_nid_postfix(-2.7) == -3.0);
    Require(std::bit_cast<std::uint64_t>(nearbyint_nid_postfix(-0.5)) == 0x8000000000000000ull);
    Require(nearbyint_nid_postfix(0x1p53) == 0x1p53);
    Require(nearbyint_nid_postfix(INFINITY) == INFINITY && nearbyint_nid_postfix(-INFINITY) == -INFINITY);
    Require(std::isnan(nearbyint_nid_postfix(NAN)));
    Require(std::fetestexcept(FE_INEXACT) != 0);
    for (const double exact : {1.0, -3.0, 0x1p52, 1e300}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(nearbyint_nid_postfix(exact) == exact);
        Require(std::fetestexcept(FE_INEXACT) == 0);
    }
    for (const float exact : {1.0f, -3.0f, 0x1p23f, 3e38f}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(nearbyintf_nid_postfix(exact) == exact);
        Require(std::fetestexcept(FE_INEXACT) == 0);
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    std::uint16_t savedControl;
    asm volatile("fnstcw %0" : "=m"(savedControl));
    const unsigned savedMxcsr = _mm_getcsr();
    Require(std::fesetround(FE_UPWARD) == 0);
    _mm_setcsr((_mm_getcsr() & ~0x6000u) | 0x0000u);
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(nearbyintf_nid_postfix(2.5f) == 2.0f);
    Require(std::fetestexcept(FE_INEXACT) != 0);
    Require(std::fesetround(FE_TONEAREST) == 0);
    _mm_setcsr((_mm_getcsr() & ~0x6000u) | 0x4000u);
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(nearbyintf_nid_postfix(2.5f) == 3.0f);
    Require(std::fetestexcept(FE_INEXACT) != 0);
    struct RoundingCase {
        unsigned mode;
        std::uint32_t positiveHalf;
        std::uint32_t negativeHalf;
        std::uint32_t positiveTwoHalf;
        std::uint32_t negativeTwoHalf;
    };
    struct RoundingValue {
        float input;
        std::uint32_t expected;
    };
    for (const auto& test : {RoundingCase{0x0000u, 0x00000000u, 0x80000000u, 0x40000000u, 0xc0000000u},
                             RoundingCase{0x2000u, 0x00000000u, 0xbf800000u, 0x40000000u, 0xc0400000u},
                             RoundingCase{0x4000u, 0x3f800000u, 0x80000000u, 0x40400000u, 0xc0000000u},
                             RoundingCase{0x6000u, 0x00000000u, 0x80000000u, 0x40000000u, 0xc0000000u}}) {
        Require(std::fesetround(FE_TONEAREST) == 0);
        _mm_setcsr((_mm_getcsr() & ~0x6000u) | test.mode);
        for (const auto& value : {RoundingValue{0.5f, test.positiveHalf}, RoundingValue{-0.5f, test.negativeHalf},
                                  RoundingValue{2.5f, test.positiveTwoHalf}, RoundingValue{-2.5f, test.negativeTwoHalf}}) {
            std::feclearexcept(FE_ALL_EXCEPT);
            Require(std::bit_cast<std::uint32_t>(nearbyintf_nid_postfix(value.input)) == value.expected);
            Require(std::fetestexcept(FE_INEXACT) != 0);
        }
        for (const float zeroValue : {0.0f, -0.0f}) {
            std::feclearexcept(FE_ALL_EXCEPT);
            Require(std::bit_cast<std::uint32_t>(nearbyintf_nid_postfix(zeroValue)) == std::bit_cast<std::uint32_t>(zeroValue));
        }
    }
    asm volatile("fldcw %0" :: "m"(savedControl));
    _mm_setcsr(savedMxcsr);
    for (const auto& [input, expected] : {std::pair{0xff800001u, 0xffc00001u}, std::pair{0x7f800001u, 0x7fc00001u}}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::bit_cast<std::uint32_t>(nearbyintf_nid_postfix(std::bit_cast<float>(input))) == expected);
        Require(std::fetestexcept(FE_INVALID) != 0);
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(std::bit_cast<std::uint32_t>(nearbyintf_nid_postfix(std::bit_cast<float>(0x7fc00000u))) == 0x7fc00000u);
    Require(std::fetestexcept(FE_INVALID) == 0);
}

static std::uint16_t X87ControlWord() {
    std::uint16_t control;
    asm volatile("fnstcw %0" : "=m"(control));
    return control;
}

static std::uint16_t X87StatusWord() {
    std::uint16_t status;
    asm volatile("fnstsw %0" : "=m"(status));
    return status;
}

static void CheckFegetenv() {
    const std::uint16_t savedControl = X87ControlWord();
    const unsigned savedCsr = _mm_getcsr();
    const std::uint16_t control = 0x0f7e;
    const unsigned csr = 0x7fa0;
    asm volatile("fnclex");
    asm volatile("fldcw %0" : : "m"(control));
    _mm_setcsr(csr);
    volatile long double zero = 0.0L;
    volatile long double quotient = 1.0L / zero;
    (void)quotient;
    const std::uint16_t status = X87StatusWord();
    Require((status & 0x04) != 0 && (status & 0x01) == 0);

    GuestFloatingPointEnvironment environment;
    std::memset(&environment, 0xcc, sizeof(environment));
    Require(fegetenv_nid_postfix(&environment) == 0);
    const std::uint16_t controlAfter = X87ControlWord();
    const unsigned csrAfter = _mm_getcsr();

    asm volatile("fnclex");
    asm volatile("fldcw %0" : : "m"(savedControl));
    _mm_setcsr(savedCsr);

    Require((environment.control & 0xffff) == control);
    Require((environment.status & 0xffff) == status);
    Require(environment.mxcsr == csr);
    Require(controlAfter == control);
    Require(csrAfter == csr);
    bool threw = false;
    try { fegetenv_nid_postfix(nullptr); } catch (...) { threw = true; }
    Require(threw);

    auto* const unmapped = reinterpret_cast<GuestFloatingPointEnvironment*>(0x10);
    const unsigned csrBefore = _mm_getcsr();
    const std::uint16_t controlBefore = X87ControlWord();
    threw = false;
    try { fegetenv_nid_postfix(unmapped); } catch (const std::invalid_argument&) { threw = true; }
    Require(threw);
    threw = false;
    try { feholdexcept_nid_postfix(unmapped); } catch (const std::invalid_argument&) { threw = true; }
    Require(threw && _mm_getcsr() == csrBefore && X87ControlWord() == controlBefore);
    threw = false;
    try { fesetenv_nid_postfix(unmapped); } catch (const std::invalid_argument&) { threw = true; }
    Require(threw && _mm_getcsr() == csrBefore && X87ControlWord() == controlBefore);
    threw = false;
    try { feupdateenv_nid_postfix(unmapped); } catch (const std::invalid_argument&) { threw = true; }
    Require(threw && _mm_getcsr() == csrBefore && X87ControlWord() == controlBefore);
}

static void CheckRemquoGuestPointers() {
    const auto rejectsKeepingErrno = [](auto call) {
        errno = 71;
        bool caught = false;
        try { call(); }
        catch (const std::invalid_argument&) { caught = true; }
        return caught && errno == 71;
    };
    static const int readOnlyQuotient = 7;
    auto* const unmappedQuotient = reinterpret_cast<int*>(std::uintptr_t{0x10});
    Require(rejectsKeepingErrno([&] { remquo_nid_postfix(7.0, 3.0, unmappedQuotient); }));
    Require(rejectsKeepingErrno([&] { remquo_nid_postfix(INFINITY, 3.0, const_cast<int*>(&readOnlyQuotient)); }));
    Require(rejectsKeepingErrno([&] { remquof_nid_postfix(7.0f, 3.0f, unmappedQuotient); }));
    Require(rejectsKeepingErrno([&] { remquof_nid_postfix(7.0f, 0.0f, const_cast<int*>(&readOnlyQuotient)); }));
    Require(*static_cast<const volatile int*>(&readOnlyQuotient) == 7);
}

static void CheckSincosErrno() {
    double sine = 5.0;
    double cosine = 5.0;
    float sineFloat = 5.0f;
    float cosineFloat = 5.0f;
    errno = 0;
    sincos_nid_postfix(INFINITY, &sine, &cosine);
    Require(std::isnan(sine) && std::isnan(cosine) && errno == EDOM);
    errno = 0;
    sincosf_nid_postfix(INFINITY, &sineFloat, &cosineFloat);
    Require(std::isnan(sineFloat) && std::isnan(cosineFloat) && errno == EDOM);
    errno = 0;
    sincos_nid_postfix(0.0, &sine, &cosine);
    Require(sine == 0.0 && cosine == 1.0 && errno == 0);
    sincosf_nid_postfix(0.0f, &sineFloat, &cosineFloat);
    Require(sineFloat == 0.0f && cosineFloat == 1.0f && errno == 0);
}

static void CheckSincosGuestPointers() {
    const auto rejectsFaultingInput = [](auto call) {
        bool caught = false;
        try { call(); }
        catch (const std::runtime_error& error) {
            caught = std::strstr(error.what(), "called with an input the console module faults on") != nullptr;
        }
        return caught;
    };
    static const double readOnlySine = 7.0;
    static const double readOnlyCosine = 9.0;
    auto* const unmappedDouble = reinterpret_cast<double*>(std::uintptr_t{0x10});
    auto* const unmappedFloat = reinterpret_cast<float*>(std::uintptr_t{0x10});
    double sine = 5.0;
    double cosine = 5.0;
    float sineFloat = 5.0f;
    float cosineFloat = 5.0f;
    Require(rejectsFaultingInput([&] { sincos_nid_postfix(7.0, unmappedDouble, &cosine); }));
    Require(rejectsFaultingInput([&] { sincos_nid_postfix(7.0, &sine, unmappedDouble); }));
    Require(rejectsFaultingInput([&] { sincosf_nid_postfix(7.0f, unmappedFloat, &cosineFloat); }));
    Require(rejectsFaultingInput([&] { sincosf_nid_postfix(7.0f, &sineFloat, unmappedFloat); }));
    Require(rejectsFaultingInput([&] { sincos_nid_postfix(7.0, nullptr, &cosine); }));
    Require(rejectsFaultingInput([&] { sincosf_nid_postfix(7.0f, &sineFloat, nullptr); }));
    Require(rejectsFaultingInput([&] { sincos_nid_postfix(INFINITY, unmappedDouble, &cosine); }));
    Require(rejectsFaultingInput([&] { sincosf_nid_postfix(INFINITY, unmappedFloat, &cosineFloat); }));
    Require(rejectsFaultingInput([&] { sincos_nid_postfix(7.0, const_cast<double*>(&readOnlySine), &cosine); }));
    Require(rejectsFaultingInput([&] { sincos_nid_postfix(7.0, &sine, const_cast<double*>(&readOnlyCosine)); }));
    Require(readOnlySine == 7.0 && readOnlyCosine == 9.0);
}

template<typename Bits>
struct ModfCase { Bits input, fraction, integral; unsigned flags; };

template<typename Float, typename Bits, std::size_t Count, typename Call>
static void CheckModfCases(const ModfCase<Bits> (&cases)[Count], Call call) {
    std::fenv_t saved;
    std::fegetenv(&saved);
    const auto savedCsr = _mm_getcsr();
    int* error = __error_nid_postfix();
    const int savedError = *error;
    const int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    for (unsigned mode = 0; mode < 4; ++mode) {
        for (unsigned denorm = 0; denorm < 4; ++denorm) {
            const unsigned control = 0x1f80u | (mode << 13u) | ((denorm & 1u) != 0 ? 0x40u : 0u) | ((denorm & 2u) != 0 ? 0x8000u : 0u);
            for (const unsigned sticky : {0u, 5u, 32u}) {
                for (const auto& item : cases) {
                    std::fesetenv(FE_DFL_ENV);
                    std::fesetround(rounding[mode]);
                    std::uint32_t environment[7];
                    asm volatile("fnstenv %0" : "=m"(environment));
                    environment[1] = (environment[1] & ~63u) | sticky;
                    asm volatile("fldenv %0" : : "m"(environment));
                    _mm_setcsr(control | sticky);
                    const auto beforeControl = X87ControlWord();
                    *error = 97;
                    Float integral = 77;
                    const auto fraction = std::bit_cast<Bits>(call(std::bit_cast<Float>(item.input), &integral));
                    const auto integralBits = std::bit_cast<Bits>(integral);
                    const auto csr = _mm_getcsr();
                    const auto x87Status = X87StatusWord();
                    const auto x87Control = X87ControlWord();
                    if (fraction != item.fraction || integralBits != item.integral || csr != (control | sticky | item.flags) || (x87Status & 63u) != sticky || x87Control != beforeControl || *error != 97) {
                        std::fprintf(stderr, "modf width=%zu input=%llx round=%u denorm=%u sticky=%u fraction=%llx integral=%llx csr=%x x87=%x\n", sizeof(Float), static_cast<unsigned long long>(item.input), mode, denorm, sticky, static_cast<unsigned long long>(fraction), static_cast<unsigned long long>(integralBits), csr, x87Status);
                        Require(false);
                    }
                }
            }
        }
    }
    std::fesetenv(&saved);
    _mm_setcsr(savedCsr);
    *error = savedError;
}

static void CheckModfDecomposition() {
    constexpr ModfCase<std::uint64_t> doubles[] = {
        {0x00000000ull, 0x00000000ull, 0x0000000000000000ull, 0u},
        {0x8000000000000000ull, 0x8000000000000000ull, 0x8000000000000000ull, 0u},
        {0x00000001ull, 0x00000001ull, 0x0000000000000000ull, 0u},
        {0x8000000000000001ull, 0x8000000000000001ull, 0x8000000000000000ull, 0u},
        {0xfffffffffffffull, 0xfffffffffffffull, 0x0000000000000000ull, 0u},
        {0x800fffffffffffffull, 0x800fffffffffffffull, 0x8000000000000000ull, 0u},
        {0x10000000000000ull, 0x10000000000000ull, 0x0000000000000000ull, 0u},
        {0x8010000000000000ull, 0x8010000000000000ull, 0x8000000000000000ull, 0u},
        {0x3fe0000000000000ull, 0x3fe0000000000000ull, 0x0000000000000000ull, 0u},
        {0x3ff0000000000000ull, 0x00000000ull, 0x3ff0000000000000ull, 0u},
        {0xbff0000000000000ull, 0x8000000000000000ull, 0xbff0000000000000ull, 0u},
        {0x4028000000000000ull, 0x00000000ull, 0x4028000000000000ull, 0u},
        {0x7fefffffffffffffull, 0x00000000ull, 0x7fefffffffffffffull, 0u},
        {0xffefffffffffffffull, 0x8000000000000000ull, 0xffefffffffffffffull, 0u},
        {0x7ff0000000000000ull, 0x00000000ull, 0x7ff0000000000000ull, 0u},
        {0xfff0000000000000ull, 0x8000000000000000ull, 0xfff0000000000000ull, 0u},
        {0x7ff0000000000001ull, 0x7ff0000000000001ull, 0x7ff0000000000001ull, 0u},
        {0xfff0000000000001ull, 0xfff0000000000001ull, 0xfff0000000000001ull, 0u},
        {0x7ff8000000001234ull, 0x7ff8000000001234ull, 0x7ff8000000001234ull, 0u},
        {0xfff8000000001234ull, 0xfff8000000001234ull, 0xfff8000000001234ull, 0u},
        {0x3ff4000000000000ull, 0x3fd0000000000000ull, 0x3ff0000000000000ull, 0u},
        {0xbff4000000000000ull, 0xbfd0000000000000ull, 0xbff0000000000000ull, 0u},
        {0x3ff8000000000000ull, 0x3fe0000000000000ull, 0x3ff0000000000000ull, 0u},
        {0xbff8000000000000ull, 0xbfe0000000000000ull, 0xbff0000000000000ull, 0u},
        {0x4006000000000000ull, 0x3fe8000000000000ull, 0x4000000000000000ull, 0u},
        {0xc006000000000000ull, 0xbfe8000000000000ull, 0xc000000000000000ull, 0u},
        {0x3fe8000000000000ull, 0x3fe8000000000000ull, 0x0000000000000000ull, 0u},
        {0xbfe8000000000000ull, 0xbfe8000000000000ull, 0x8000000000000000ull, 0u},
        {0x3fffffffffffffffull, 0x3feffffffffffffeull, 0x3ff0000000000000ull, 0u},
        {0xbfffffffffffffffull, 0xbfeffffffffffffeull, 0xbff0000000000000ull, 0u},
        {0x4320000000000001ull, 0x3fe0000000000000ull, 0x4320000000000000ull, 0u},
        {0xc320000000000001ull, 0xbfe0000000000000ull, 0xc320000000000000ull, 0u},
    };
    constexpr ModfCase<std::uint32_t> floats[] = {
        {0x00000000u, 0x00000000u, 0x00000000u, 0u},
        {0x80000000u, 0x80000000u, 0x80000000u, 0u},
        {0x00000001u, 0x00000001u, 0x00000000u, 0u},
        {0x80000001u, 0x80000001u, 0x80000000u, 0u},
        {0x007fffffu, 0x007fffffu, 0x00000000u, 0u},
        {0x807fffffu, 0x807fffffu, 0x80000000u, 0u},
        {0x00800000u, 0x00800000u, 0x00000000u, 0u},
        {0x80800000u, 0x80800000u, 0x80000000u, 0u},
        {0x3f000000u, 0x3f000000u, 0x00000000u, 0u},
        {0x3f800000u, 0x00000000u, 0x3f800000u, 0u},
        {0xbf800000u, 0x80000000u, 0xbf800000u, 0u},
        {0x41400000u, 0x00000000u, 0x41400000u, 0u},
        {0x7f7fffffu, 0x00000000u, 0x7f7fffffu, 0u},
        {0xff7fffffu, 0x80000000u, 0xff7fffffu, 0u},
        {0x7f800000u, 0x00000000u, 0x7f800000u, 0u},
        {0xff800000u, 0x80000000u, 0xff800000u, 0u},
        {0x7f800001u, 0x7f800001u, 0x7f800001u, 1u},
        {0xff800001u, 0xff800001u, 0xff800001u, 1u},
        {0x7fc01234u, 0x7fc01234u, 0x7fc01234u, 0u},
        {0xffc01234u, 0xffc01234u, 0xffc01234u, 0u},
        {0x3fa00000u, 0x3e800000u, 0x3f800000u, 0u},
        {0xbfa00000u, 0xbe800000u, 0xbf800000u, 0u},
        {0x3fc00000u, 0x3f000000u, 0x3f800000u, 0u},
        {0xbfc00000u, 0xbf000000u, 0xbf800000u, 0u},
        {0x40300000u, 0x3f400000u, 0x40000000u, 0u},
        {0xc0300000u, 0xbf400000u, 0xc0000000u, 0u},
        {0x3f400000u, 0x3f400000u, 0x00000000u, 0u},
        {0xbf400000u, 0xbf400000u, 0x80000000u, 0u},
        {0x3fffffffu, 0x3f7ffffeu, 0x3f800000u, 0u},
        {0xbfffffffu, 0xbf7ffffeu, 0xbf800000u, 0u},
        {0x4a800001u, 0x3f000000u, 0x4a800000u, 0u},
        {0xca800001u, 0xbf000000u, 0xca800000u, 0u},
    };
    CheckModfCases<double>(doubles, modf_nid_postfix);
    CheckModfCases<float>(floats, modff_nid_postfix);
}

static bool ExtendedBits(long double value, std::uint64_t mantissa, std::uint16_t signExponent) {
    unsigned char bytes[sizeof(long double)]{};
    std::memcpy(bytes, &value, sizeof(value));
    std::uint64_t actualMantissa = 0;
    std::uint16_t actualSignExponent = 0;
    std::memcpy(&actualMantissa, bytes, 8);
    std::memcpy(&actualSignExponent, bytes + 8, 2);
    return actualMantissa == mantissa && actualSignExponent == signExponent;
}

static void CheckNanConversions() {
    struct MeasuredNan {
        const char* text;
        std::uint64_t bits;
        std::size_t used;
        std::size_t sequenceUsed;
        bool extendedMeasured;
        bool wideDoubleMeasured;
        bool wideOtherMeasured;
        std::uint32_t singleBits;
        std::size_t singleUsed;
    };
    static constexpr MeasuredNan cases[] = {
        {"nan", 0x7ff8000000000000ull, 3, 3, true, true, true, 0x7fc00000u, 3},
        {"NAN", 0x7ff8000000000000ull, 3, 3, false, false, false, 0x7fc00000u, 3},
        {"nan()", 0x7ff8000000000000ull, 5, 5, false, false, false, 0x7fc00000u, 5},
        {"nan(1)", 0x7ff8000000000001ull, 6, 6, true, true, true, 0x7fc00001u, 6},
        {"nan(0x10)", 0x7ff8000000000010ull, 9, 9, false, false, false, 0x7fc00010u, 9},
        {"nan(abc)", 0x7ff8000000000abcull, 8, 8, false, false, false, 0x7fc00abcu, 8},
        {"nan(", 0x7ff8000000000000ull, 3, 3, true, true, true, 0x7fc00000u, 3},
        {"-nan", 0xfff8000000000000ull, 4, 4, true, true, true, 0xffc00000u, 4},
        {"+nan(5)", 0x7ff8000000000005ull, 7, 7, false, false, false, 0x7fc00005u, 7},
        {"nan(10)", 0x7ff8000000000010ull, 7, 7, false, false, false, 0x7fc00010u, 7},
        {"nan(xyz)", 0x7ff8000000000000ull, 8, 8, false, false, false, 0x7fc00000u, 8},
        {"nan(_)", 0x7ff8000000000000ull, 6, 6, false, false, false, 0x7fc00000u, 6},
        {"nan(12", 0x7ff8000000000012ull, 3, 3, false, false, false, 0x7fc00012u, 3},
        {"-nan(5)", 0xfff8000000000005ull, 7, 7, false, false, false, 0xffc00005u, 7},
        {"nan(0x8000000000000)", 0x7ff8000000000000ull, 20, 20, false, false, false, 0x7fc00001u, 20},
        {"nan(0x10000000000000)", 0x7ff8000000000001ull, 21, 21, true, true, false, 0x7fc00001u, 21},
        {"nan(0x400000)", 0x7ff8000000400000ull, 13, 13, false, false, false, 0x7fc00000u, 13},
        {"NaN(0X1F)", 0x7ff800000000001full, 9, 9, false, false, false, 0x7fc0001fu, 9},
        {"nan(0x)", 0x7ff8000000000000ull, 7, 7, false, false, false, 0x7fc00000u, 7},
        {"nan(123abc)", 0x7ff8000000123abcull, 11, 11, true, true, false, 0x7fd23abcu, 11},
        {"nan(1x2)", 0x7ff8000000000000ull, 8, 8, true, true, false, 0x7fc00000u, 8},
        {"nan(0x1g)", 0x7ff8000000000000ull, 9, 9, true, true, false, 0x7fc00000u, 9},
        {"nan(g1)", 0x7ff8000000000000ull, 7, 7, true, true, false, 0x7fc00000u, 7},
        {"nan(0x0x1)", 0x7ff8000000000000ull, 10, 10, true, true, false, 0x7fc00000u, 10},
        {"nan(fffffffffffff)", 0x7fffffffffffffffull, 18, 18, true, true, false, 0x7fffffffu, 18},
        {"nan(1fffffffffffff)", 0x7fffffffffffffffull, 19, 19, true, true, false, 0x7fffffffu, 19},
        {"nan(10000000000000)", 0x7ff8000000000001ull, 19, 19, true, true, false, 0x7fc00001u, 19},
        {"nan(20000000000000)", 0x7ff8000000000001ull, 19, 19, true, true, false, 0x7fc00001u, 19},
        {"nan(0x20000000000000)", 0x7ff8000000000001ull, 21, 21, true, true, false, 0x7fc00001u, 21},
        {"nan(ffffffffffffffff)", 0x7fffffffffffffffull, 21, 21, true, true, false, 0x7fffffffu, 21},
        {"nan(10000000000000000)", 0x7ff8000000000001ull, 22, 22, true, true, false, 0x7fc00001u, 22},
        {"nan(0X)", 0x7ff8000000000000ull, 7, 7, true, true, false, 0x7fc00000u, 7},
        {"nan(-1)", 0x7ff8000000000000ull, 7, 3, true, true, false, 0x7fc00000u, 7},
        {"nan(+1)", 0x7ff8000000000000ull, 7, 3, true, true, false, 0x7fc00000u, 7},
        {"nan( 1)", 0x7ff8000000000001ull, 7, 3, true, true, false, 0x7fc00001u, 7},
        {"nan(1 )", 0x7ff8000100000000ull, 7, 3, true, true, false, 0x7fc00001u, 7},
        {"nan(0)", 0x7ff8000000000001ull, 6, 6, true, true, false, 0x7fc00001u, 6},
        {"nan(00001)", 0x7ff8000000000001ull, 10, 10, true, true, false, 0x7fc00001u, 10},
        {"nan(0x0001)", 0x7ff8000000000001ull, 11, 11, true, true, false, 0x7fc00001u, 11},
        {"nan(8000000000000)", 0x7ff8000000000000ull, 18, 18, true, true, false, 0x7fc00001u, 18},
        {"nan(7ffffffffffff)", 0x7fffffffffffffffull, 18, 18, true, true, false, 0x7fffffffu, 18},
        {"nan(123", 0x7ff8000000000123ull, 3, 3, true, true, false, 0x7fc00123u, 3},
        {"nan(1)x", 0x7ff8000000000001ull, 6, 6, true, true, false, 0x7fc00001u, 6},
        {"-nan(1)", 0xfff8000000000001ull, 7, 7, true, true, false, 0xffc00001u, 7},
        {"nan(abcdefABCDEF)", 0x7ff8abcdefabcdefull, 17, 17, true, true, false, 0x7fcdefabu, 17},
        {"nan(0xABCDEF)", 0x7ff8000000abcdefull, 13, 13, true, true, false, 0x7febcdefu, 13},
        {"nan(9)", 0x7ff8000000000009ull, 6, 6, true, true, false, 0x7fc00009u, 6},
        {"nan(1_2)", 0x7ff8000000000000ull, 8, 8, true, true, false, 0x7fc00000u, 8},
        {"nan(_1)", 0x7ff8000000000000ull, 7, 7, true, true, false, 0x7fc00000u, 7},
        {"nan(1)(2)", 0x7ff8000000000001ull, 6, 6, true, true, false, 0x7fc00001u, 6},
        {"+nan", 0x7ff8000000000000ull, 4, 4, true, true, true, 0x7fc00000u, 4},
        {"NaN", 0x7ff8000000000000ull, 3, 3, true, true, true, 0x7fc00000u, 3},
        {"-NAN(5)", 0xfff8000000000005ull, 7, 7, true, true, true, 0xffc00005u, 7},
        {"nan(5)", 0x7ff8000000000005ull, 6, 6, true, true, true, 0x7fc00005u, 6},
        {"-nan(abc)", 0xfff8000000000abcull, 9, 9, true, true, true, 0xffc00abcu, 9},
        {"  -nan", 0xfff8000000000000ull, 6, 6, true, true, true, 0xffc00000u, 6},
        {"nan(12 x", 0x7ff8000000000000ull, 3, 3, true, true, true, 0x7fc00000u, 3},
        {"nan(12x", 0x7ff8000000000000ull, 3, 3, true, true, true, 0x7fc00000u, 3},
        {"nan(1", 0x7ff8000000000001ull, 3, 3, true, true, true, 0x7fc00001u, 3},
        {"nan(a b)", 0x7ff8000a0000000bull, 8, 3, true, true, true, 0x7fc0000au, 8},
        {"nan(ab)", 0x7ff80000000000abull, 7, 7, true, true, true, 0x7fc000abu, 7},
        {"nanx", 0x7ff8000000000000ull, 3, 3, true, true, true, 0x7fc00000u, 3},
        {"-nan()", 0xfff8000000000000ull, 6, 6, true, true, true, 0xffc00000u, 6},
        {"nan(0x8000000000001)", 0x7ff8000000000001ull, 20, 20, true, true, true, 0x7fc00001u, 20},
    };
    bool correct = true;
    for (const auto& test : cases) {
        char* end = nullptr;
        const auto value = std::bit_cast<std::uint64_t>(strtod_nid_postfix(test.text, &end));
        if (value != test.bits || end != test.text + test.used) {
            std::fprintf(stderr, "strtod(\"%s\") = 0x%016llx\n", test.text, static_cast<unsigned long long>(value));
            correct = false;
        }
        if (std::bit_cast<std::uint64_t>(atof_nid_postfix(test.text)) != test.bits) {
            std::fprintf(stderr, "atof(\"%s\")\n", test.text);
            correct = false;
        }
        const auto single = std::bit_cast<std::uint32_t>(strtof_nid_postfix(test.text, &end));
        if (single != test.singleBits || end != test.text + test.singleUsed) {
            std::fprintf(stderr, "strtof(\"%s\") = 0x%08x\n", test.text, static_cast<unsigned>(single));
            correct = false;
        }
        if (test.extendedMeasured) {
            const long double extended = strtold_nid_postfix(test.text, &end);
            if (!ExtendedBits(extended, 0xc000000000000000ull, 0x7fff) || end != test.text + test.sequenceUsed) {
                std::fprintf(stderr, "strtold(\"%s\")\n", test.text);
                correct = false;
            }
        }
        char16_t wide[64] = {};
        for (std::size_t i = 0; test.text[i] != 0; ++i) wide[i] = static_cast<unsigned char>(test.text[i]);
        char16_t* wideEnd = nullptr;
        const auto wideSingle = std::bit_cast<std::uint32_t>(wcstof_nid_postfix(wide, &wideEnd));
        if (wideSingle != test.singleBits || wideEnd != wide + test.singleUsed) {
            std::fprintf(stderr, "wcstof(\"%s\") = 0x%08x\n", test.text, static_cast<unsigned>(wideSingle));
            correct = false;
        }
        if (test.wideDoubleMeasured) {
            const auto wideValue = std::bit_cast<std::uint64_t>(wcstod_nid_postfix(wide, &wideEnd));
            if (wideValue != test.bits || wideEnd != wide + test.used) {
                std::fprintf(stderr, "wcstod(\"%s\") = 0x%016llx\n", test.text, static_cast<unsigned long long>(wideValue));
                correct = false;
            }
        }
        if (test.wideOtherMeasured) {
            const long double wideExtended = wcstold_nid_postfix(wide, &wideEnd);
            if (!ExtendedBits(wideExtended, 0xc000000000000000ull, 0x7fff) || wideEnd != wide + test.sequenceUsed) {
                std::fprintf(stderr, "wcstold(\"%s\")\n", test.text);
                correct = false;
            }
        }
    }
    Require(correct);
    for (const char* text : {"nan(1 ", "nan(12 \t"}) {
        bool threw = false;
        try { strtod_nid_postfix(text, nullptr); } catch (...) { threw = true; }
        Require(threw);
    }
    struct PlainNan { const char* text; std::uint64_t bits; std::size_t used; };
    for (const PlainNan& plain : {PlainNan{"nan(1 2)", 0x7ff8000100000002ull, 8}, PlainNan{"nan( \0)", 0x7ff8000000000000ull, 3}}) {
        char* end = nullptr;
        Require(std::bit_cast<std::uint64_t>(strtod_nid_postfix(plain.text, &end)) == plain.bits && end == plain.text + plain.used);
    }
}

static void CheckFloatUnderflowErrno() {
    struct WideUnderflow { const char16_t* text; std::uint64_t bits; int error; };
    for (const WideUnderflow& test : {WideUnderflow{u"1e-310", 0x000012688b70e62bull, ERANGE}, WideUnderflow{u"-4.9406564584124654e-324", 0x8000000000000001ull, ERANGE},
             WideUnderflow{u"1e-330", 0, ERANGE}, WideUnderflow{u"2.2250738585072014e-308", 0x0010000000000000ull, 0}, WideUnderflow{u"0x1p-1074", 1, 0},
             WideUnderflow{u"0x1.8p-1075", 1, ERANGE}, WideUnderflow{u"-0x1.000001p-1075", 0x8000000000000001ull, ERANGE}}) {
        errno = 0;
        Require(std::bit_cast<std::uint64_t>(wcstod_nid_postfix(test.text, nullptr)) == test.bits && errno == test.error);
    }
    char* end = nullptr;
    errno = 7;
    Require(strtod_nid_postfix("1e-310", &end) == 1e-310 && errno == ERANGE);
    Require(strtod_nid_postfix("-4.9406564584124654e-324", &end) == -0x1p-1074 && errno == ERANGE);
    errno = 7;
    Require(strtof_nid_postfix("1e-40", &end) == 1e-40f && errno == ERANGE);
    errno = 7;
    Require(strtold_nid_postfix("1e-4940", &end) == 1e-4940L && errno == 7);
    Require(strtod_nid_postfix("1e-330", &end) == 0.0 && errno == ERANGE);
    errno = 0;
    Require(strtof_nid_postfix("1e-46", &end) == 0.0f && errno == ERANGE);
    errno = 0;
    Require(strtod_nid_postfix("1e400", &end) == HUGE_VAL && errno == ERANGE);
    errno = 0;
    Require(strtod_nid_postfix("2.2250738585072014e-308", &end) == 0x1p-1022 && errno == 0);
    Require(strtod_nid_postfix("0x1.8p-1075", &end) == 0x1p-1074 && errno == ERANGE);
    errno = 0;
    Require(strtod_nid_postfix("-0x1.000001p-1075", &end) == -0x1p-1074 && errno == ERANGE);
    errno = 0;
    Require(strtod_nid_postfix("0x1p-1074", &end) == 0x1p-1074 && strtod_nid_postfix("0x1.8p-1074", &end) == 0x1p-1073 && errno == 0);
    Require(strtod_nid_postfix("0x1p-1076", &end) == 0.0 && errno == ERANGE);
    errno = 0;
    Require(strtod_nid_postfix("0x1p+1100", &end) == HUGE_VAL && errno == ERANGE);
    errno = 7;
    Require(strtold_nid_postfix("0x1p-16446", &end) == 0.0L && strtold_nid_postfix("0x1p+20000", &end) == HUGE_VALL && errno == 7);
    Require(strtof_nid_postfix("0x1p-149", &end) == 0x1p-149f && strtof_nid_postfix("0x1.8p-149", &end) == 0x1p-148f && strtof_nid_postfix("0x1.000001p-149", &end) == 0x1p-149f && errno == 7);
    Require(strtof_nid_postfix("1.40129846432481707092372958328991613128026194187651577175706828388979108268586060148663818836212158203125e-45", &end) == 0x1p-149f && strtof_nid_postfix("1.17549435e-38", &end) == 0x1p-126f && errno == 7);
    Require(strtof_nid_postfix("0x1p-150", &end) == 0.0f && errno == ERANGE);
    errno = 7;
    Require(strtof_nid_postfix("0x1.8p-150", &end) == 0x1p-149f && errno == ERANGE);
    errno = 7;
    Require(strtof_nid_postfix("-0x0.0000018p-126", &end) == -0x1p-149f && errno == ERANGE);
    errno = 7;
    Require(strtof_nid_postfix("0x1.4p-149", &end) == 0x1p-149f && strtof_nid_postfix("0x1.cp-149", &end) == 0x1p-148f && errno == 7);
    errno = 7;
    Require(strtof_nid_postfix("0x1p+200", &end) == HUGE_VALF && errno == ERANGE);
    errno = 7;
    Require(strtof_nid_postfix("1e-40", &end) == 1e-40f && errno == ERANGE);
    errno = 7;
    Require(strtof_nid_postfix("-1e-45", &end) == -0x1p-149f && errno == ERANGE);
    errno = 7;
    Require(strtof_nid_postfix("3e-45", &end) == 0x1p-148f && errno == ERANGE);
    Require(strtof_nid_postfix("1e39", &end) == HUGE_VALF && errno == ERANGE);
    errno = 0;
}

static void CheckLdexpfErrno() {
    constexpr struct {
        std::uint32_t input;
        int exponent;
        std::uint32_t expected;
    } cases[] = {
        {0x3f800000u, 200, 0x7f800000u},
        {0x101e8e30u, 1262, 0x7f800000u},
        {0xbf800000u, 128, 0xff800000u},
        {0x3f800000u, -200, 0x00000000u},
        {0x3f800000u, -2000, 0x00000000u},
        {0x3f800000u, -149, 0x00000001u},
        {0x3fc00000u, -149, 0x00000002u},
        {0x00000200u, 5, 0x00004000u},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(ldexpf_nid_postfix(std::bit_cast<float>(item.input), item.exponent)) == item.expected);
        Require(errno == 1234);
    }
}

static void CheckFloatScalingEnvironment() {
    constexpr struct {
        std::uint32_t input;
        int exponent;
        std::array<std::uint32_t, 4> bits;
        std::array<unsigned, 4> flags;
    } cases[] = {
        {0x00000000u, INT_MIN, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x80000000u, INT_MAX, {0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x00000001u, 0, {0x00000001u, 0x00000001u, 0x00000001u, 0x00000001u}, {0x02u, 0x02u, 0x02u, 0x02u}},
        {0x00000001u, 128, {0x35000000u, 0x35000000u, 0x35000000u, 0x35000000u}, {0x02u, 0x02u, 0x02u, 0x02u}},
        {0x00000001u, INT_MIN, {0x00000000u, 0x00000000u, 0x00000001u, 0x00000000u}, {0x32u, 0x32u, 0x32u, 0x32u}},
        {0x80000001u, INT_MAX, {0xff800000u, 0xff800000u, 0xff7fffffu, 0xff7fffffu}, {0x2au, 0x2au, 0x2au, 0x2au}},
        {0x007fffffu, -1, {0x00400000u, 0x003fffffu, 0x00400000u, 0x003fffffu}, {0x32u, 0x32u, 0x32u, 0x32u}},
        {0x00800000u, -1, {0x00400000u, 0x00400000u, 0x00400000u, 0x00400000u}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x00800000u, -150, {0x00000000u, 0x00000000u, 0x00000001u, 0x00000000u}, {0x30u, 0x30u, 0x30u, 0x30u}},
        {0x3f800000u, -149, {0x00000001u, 0x00000001u, 0x00000001u, 0x00000001u}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x3f800000u, -150, {0x00000000u, 0x00000000u, 0x00000001u, 0x00000000u}, {0x30u, 0x30u, 0x30u, 0x30u}},
        {0x3f800000u, 128, {0x7f800000u, 0x7f7fffffu, 0x7f800000u, 0x7f7fffffu}, {0x28u, 0x28u, 0x28u, 0x28u}},
        {0x3f800000u, INT_MAX, {0x7f800000u, 0x7f7fffffu, 0x7f800000u, 0x7f7fffffu}, {0x28u, 0x28u, 0x28u, 0x28u}},
        {0xbfc00000u, -149, {0x80000002u, 0x80000002u, 0x80000001u, 0x80000001u}, {0x30u, 0x30u, 0x30u, 0x30u}},
        {0xbfc00000u, -150, {0x80000001u, 0x80000001u, 0x80000000u, 0x80000000u}, {0x30u, 0x30u, 0x30u, 0x30u}},
        {0xbfc00000u, 128, {0xff800000u, 0xff800000u, 0xff7fffffu, 0xff7fffffu}, {0x28u, 0x28u, 0x28u, 0x28u}},
        {0x3f800001u, -126, {0x00800001u, 0x00800001u, 0x00800001u, 0x00800001u}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x7f7fffffu, 1, {0x7f800000u, 0x7f7fffffu, 0x7f800000u, 0x7f7fffffu}, {0x28u, 0x28u, 0x28u, 0x28u}},
        {0xff7fffffu, 1, {0xff800000u, 0xff800000u, 0xff7fffffu, 0xff7fffffu}, {0x28u, 0x28u, 0x28u, 0x28u}},
        {0x7f800000u, INT_MIN, {0x7f800000u, 0x7f800000u, 0x7f800000u, 0x7f800000u}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0xff800000u, INT_MAX, {0xff800000u, 0xff800000u, 0xff800000u, 0xff800000u}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x7fc00123u, 128, {0x7fc00123u, 0x7fc00123u, 0x7fc00123u, 0x7fc00123u}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x7f800123u, 0, {0x7fc00123u, 0x7fc00123u, 0x7fc00123u, 0x7fc00123u}, {0x01u, 0x01u, 0x01u, 0x01u}},
        {0xff800456u, INT_MAX, {0xffc00456u, 0xffc00456u, 0xffc00456u, 0xffc00456u}, {0x01u, 0x01u, 0x01u, 0x01u}},
    };
    const auto saved = GuestCpu::X87Environment();
    const auto savedMxcsr = GuestCpu::Mxcsr();
    for (auto scale : {ldexpf_nid_postfix, scalbnf_nid_postfix}) {
        for (unsigned precision : {0u, 0x200u, 0x300u}) {
            for (unsigned rounding = 0; rounding != 4; ++rounding) {
                for (unsigned sseRounding = 0; sseRounding != 4; ++sseRounding) {
                    for (unsigned denorm = 0; denorm != 4; ++denorm) {
                        for (unsigned sticky : {0u, 0x25u}) {
                            for (const auto& item : cases) {
                                const auto control = static_cast<std::uint16_t>(0x7fu | precision | (rounding << 10));
                                GuestCpu::X87ClearExceptions();
                                GuestCpu::SetX87Control(control);
                                GuestCpu::SetX87Status(static_cast<std::uint16_t>((GuestCpu::X87Status() & ~0x3fu) | sticky));
                                const unsigned mxcsr = 0x1f80u | (sseRounding << 13) | ((denorm & 1u) ? 0x40u : 0u)
                                    | ((denorm & 2u) ? 0x8000u : 0u) | (sticky ? 0x12u : 0u);
                                GuestCpu::SetMxcsr(mxcsr);
                                errno = 97;
                                const auto bits = std::bit_cast<std::uint32_t>(scale(std::bit_cast<float>(item.input), item.exponent));
                                const auto status = GuestCpu::X87Status();
                                Require(bits == item.bits[rounding]);
                                Require((status & 0x3fu) == (item.flags[rounding] | sticky));
                                Require(GuestCpu::X87Control() == control);
                                Require(GuestCpu::Mxcsr() == mxcsr);
                                Require(errno == 97);
                            }
                        }
                    }
                }
            }
        }
    }
    GuestCpu::SetX87Environment(saved);
    GuestCpu::SetMxcsr(savedMxcsr);
}

static void CheckDoubleScalingEnvironment() {
    constexpr struct {
        std::uint64_t input;
        int exponent;
        std::array<std::uint64_t, 4> bits;
        std::array<unsigned, 4> flags;
    } cases[] = {
        {0x0000000000000000ull, INT_MIN, {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x8000000000000000ull, INT_MAX, {0x8000000000000000ull, 0x8000000000000000ull, 0x8000000000000000ull, 0x8000000000000000ull}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x0000000000000001ull, 0, {0x0000000000000001ull, 0x0000000000000001ull, 0x0000000000000001ull, 0x0000000000000001ull}, {0x02u, 0x02u, 0x02u, 0x02u}},
        {0x0000000000000001ull, 1024, {0x3cd0000000000000ull, 0x3cd0000000000000ull, 0x3cd0000000000000ull, 0x3cd0000000000000ull}, {0x02u, 0x02u, 0x02u, 0x02u}},
        {0x0000000000000001ull, INT_MIN, {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000001ull, 0x0000000000000000ull}, {0x32u, 0x32u, 0x32u, 0x32u}},
        {0x8000000000000001ull, INT_MAX, {0xfff0000000000000ull, 0xfff0000000000000ull, 0xffefffffffffffffull, 0xffefffffffffffffull}, {0x2au, 0x2au, 0x2au, 0x2au}},
        {0x000fffffffffffffull, -1, {0x0008000000000000ull, 0x0007ffffffffffffull, 0x0008000000000000ull, 0x0007ffffffffffffull}, {0x32u, 0x32u, 0x32u, 0x32u}},
        {0x0010000000000000ull, -1, {0x0008000000000000ull, 0x0008000000000000ull, 0x0008000000000000ull, 0x0008000000000000ull}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x0010000000000000ull, -1075, {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000001ull, 0x0000000000000000ull}, {0x30u, 0x30u, 0x30u, 0x30u}},
        {0x3ff0000000000000ull, -1074, {0x0000000000000001ull, 0x0000000000000001ull, 0x0000000000000001ull, 0x0000000000000001ull}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x3ff0000000000000ull, -1075, {0x0000000000000000ull, 0x0000000000000000ull, 0x0000000000000001ull, 0x0000000000000000ull}, {0x30u, 0x30u, 0x30u, 0x30u}},
        {0x3ff0000000000000ull, 1024, {0x7ff0000000000000ull, 0x7fefffffffffffffull, 0x7ff0000000000000ull, 0x7fefffffffffffffull}, {0x28u, 0x28u, 0x28u, 0x28u}},
        {0x3ff0000000000000ull, INT_MAX, {0x7ff0000000000000ull, 0x7fefffffffffffffull, 0x7ff0000000000000ull, 0x7fefffffffffffffull}, {0x28u, 0x28u, 0x28u, 0x28u}},
        {0xbff8000000000000ull, -1074, {0x8000000000000002ull, 0x8000000000000002ull, 0x8000000000000001ull, 0x8000000000000001ull}, {0x30u, 0x30u, 0x30u, 0x30u}},
        {0xbff8000000000000ull, -1075, {0x8000000000000001ull, 0x8000000000000001ull, 0x8000000000000000ull, 0x8000000000000000ull}, {0x30u, 0x30u, 0x30u, 0x30u}},
        {0xbff8000000000000ull, 1024, {0xfff0000000000000ull, 0xfff0000000000000ull, 0xffefffffffffffffull, 0xffefffffffffffffull}, {0x28u, 0x28u, 0x28u, 0x28u}},
        {0x3ff0000000000001ull, -1022, {0x0010000000000001ull, 0x0010000000000001ull, 0x0010000000000001ull, 0x0010000000000001ull}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x7fefffffffffffffull, 1, {0x7ff0000000000000ull, 0x7fefffffffffffffull, 0x7ff0000000000000ull, 0x7fefffffffffffffull}, {0x28u, 0x28u, 0x28u, 0x28u}},
        {0xffefffffffffffffull, 1, {0xfff0000000000000ull, 0xfff0000000000000ull, 0xffefffffffffffffull, 0xffefffffffffffffull}, {0x28u, 0x28u, 0x28u, 0x28u}},
        {0x7ff0000000000000ull, INT_MIN, {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0xfff0000000000000ull, INT_MAX, {0xfff0000000000000ull, 0xfff0000000000000ull, 0xfff0000000000000ull, 0xfff0000000000000ull}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x7ff8000000000123ull, 1024, {0x7ff8000000000123ull, 0x7ff8000000000123ull, 0x7ff8000000000123ull, 0x7ff8000000000123ull}, {0x00u, 0x00u, 0x00u, 0x00u}},
        {0x7ff0000000000123ull, 0, {0x7ff8000000000123ull, 0x7ff8000000000123ull, 0x7ff8000000000123ull, 0x7ff8000000000123ull}, {0x01u, 0x01u, 0x01u, 0x01u}},
        {0xfff0000000000456ull, INT_MAX, {0xfff8000000000456ull, 0xfff8000000000456ull, 0xfff8000000000456ull, 0xfff8000000000456ull}, {0x01u, 0x01u, 0x01u, 0x01u}},
    };
    const auto saved = GuestCpu::X87Environment();
    const auto savedMxcsr = GuestCpu::Mxcsr();
    for (auto scale : {scalbn_nid_postfix}) {
        for (unsigned precision : {0u, 0x200u, 0x300u}) {
            for (unsigned rounding = 0; rounding != 4; ++rounding) {
                for (unsigned sseRounding = 0; sseRounding != 4; ++sseRounding) {
                    for (unsigned denorm = 0; denorm != 4; ++denorm) {
                        for (unsigned sticky : {0u, 0x25u}) {
                            for (const auto& item : cases) {
                                const auto control = static_cast<std::uint16_t>(0x7fu | precision | (rounding << 10));
                                GuestCpu::X87ClearExceptions();
                                GuestCpu::SetX87Control(control);
                                GuestCpu::SetX87Status(static_cast<std::uint16_t>((GuestCpu::X87Status() & ~0x3fu) | sticky));
                                const unsigned mxcsr = 0x1f80u | (sseRounding << 13) | ((denorm & 1u) ? 0x40u : 0u)
                                    | ((denorm & 2u) ? 0x8000u : 0u) | (sticky ? 0x12u : 0u);
                                GuestCpu::SetMxcsr(mxcsr);
                                errno = 97;
                                const auto bits = std::bit_cast<std::uint64_t>(scale(std::bit_cast<double>(item.input), item.exponent));
                                const auto status = GuestCpu::X87Status();
                                Require(bits == item.bits[rounding]);
                                Require((status & 0x3fu) == (item.flags[rounding] | sticky));
                                Require(GuestCpu::X87Control() == control);
                                Require(GuestCpu::Mxcsr() == mxcsr);
                                Require(errno == 97);
                            }
                        }
                    }
                }
            }
        }
    }
    GuestCpu::SetX87Environment(saved);
    GuestCpu::SetMxcsr(savedMxcsr);
}

static void CheckAtanfConsoleBits() {
    constexpr std::uint32_t cases[][2] = {
        {0x3e80000bu, 0x3e7adbc5u}, {0x3e0007c9u, 0x3dfebd2au}, {0xbdccce4cu, 0xbdcc2090u},
        {0x3ef00334u, 0x3ee07046u}, {0x3f40077eu, 0x3f24c148u}, {0x3fa009a5u, 0x3f656b6au},
        {0x4080055cu, 0x3fa9b5a8u}, {0xbf12345eu, 0xbf04d718u}, {0x3f800000u, 0x3f490fdbu},
        {0x4c800000u, 0x3fc90fdbu}, {0xcc800000u, 0xbfc90fdbu}, {0x7f800000u, 0x3fc90fdbu},
        {0xff800000u, 0xbfc90fdbu}, {0x7fc00001u, 0x7fc00001u}, {0x80000000u, 0x80000000u},
        {0x00000001u, 0x00000001u}, {0x39000000u, 0x39000000u},
    };
    for (const auto& [input, expected] : cases) {
        Require(std::bit_cast<std::uint32_t>(atanf_nid_postfix(std::bit_cast<float>(input))) == expected);
    }
}

static void CheckAtan2fConsoleBits() {
    constexpr std::uint32_t cases[][3] = {
        {0x3d6f53e1u, 0x3fb6a73eu, 0x3d279f68u}, {0x3e587cf9u, 0x3f8f2054u, 0x3e3f5992u}, {0xbe8d427du, 0x3e57a3bau, 0xbf6b3a09u},
        {0x40162421u, 0xbd5afe7bu, 0x3fcbfa85u}, {0xc0d9c130u, 0xbd9ebbffu, 0xbfca8510u}, {0xbe077b06u, 0x40786368u, 0xbd0b9407u},
        {0xbe51a574u, 0xbdf4773fu, 0xc006505au}, {0x3fe6cdabu, 0xbf7fff9bu, 0x4004f006u}, {0x3f800000u, 0x3f800000u, 0x3f490fdbu},
        {0x40000000u, 0x3f800000u, 0x3f8db70du}, {0x00000000u, 0xbf800000u, 0x40490fdbu}, {0x80000000u, 0xbf800000u, 0xc0490fdbu},
        {0x3f800000u, 0x00000000u, 0x3fc90fdbu}, {0xbf800000u, 0x80000000u, 0xbfc90fdbu}, {0x7f800000u, 0x7f800000u, 0x3f490fdbu},
        {0xff800000u, 0xff800000u, 0xc016cbe4u}, {0x3f800000u, 0xff800000u, 0x40490fdbu}, {0xbf800000u, 0x7f800000u, 0x80000000u},
        {0x7f800000u, 0x3f000000u, 0x3fc90fdbu}, {0x4e000000u, 0x3f800001u, 0x3fc90fdbu}, {0x30000000u, 0xc0000000u, 0x40490fdbu},
        {0x7fc00000u, 0xffc00001u, 0x7fc00000u}, {0x3f800000u, 0x7fc00002u, 0x7fc00002u},
    };
    for (const auto& [y, x, expected] : cases) {
        Require(std::bit_cast<std::uint32_t>(atan2f_nid_postfix(std::bit_cast<float>(y), std::bit_cast<float>(x))) == expected);
    }
}

static void CheckHypotSpecialValue() {
    Require(std::bit_cast<std::uint64_t>(hypot_nid_postfix(INFINITY, std::bit_cast<double>(0x7ff0000000000001ull))) == 0x7ff0000000000000ull);
    Require(std::bit_cast<std::uint64_t>(hypot_nid_postfix(std::bit_cast<double>(0x7ff0000000000001ull), INFINITY)) == 0x7ff0000000000000ull);
    Require(std::bit_cast<std::uint64_t>(hypot_nid_postfix(-INFINITY, std::bit_cast<double>(0x7ff0000000000001ull))) == 0x7ff0000000000000ull);
    Require(std::bit_cast<std::uint64_t>(hypot_nid_postfix(std::bit_cast<double>(0x7ff0000000000001ull), -INFINITY)) == 0x7ff0000000000000ull);
}

static void CheckAsinfErrno() {
    for (const float input : {2.0f, -2.0f, std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
        errno = 0;
        std::feclearexcept(FE_ALL_EXCEPT);
        (void)asinf_nid_postfix(input);
        Require(errno == EDOM && std::fetestexcept(FE_INVALID) != 0);
    }
    for (const float input : {1.0f, -1.0f, 0.5f, 0.0f}) {
        errno = 1234;
        (void)asinf_nid_postfix(input);
        Require(errno == 1234);
    }
}

static void CheckAsinfConsoleBits() {
    constexpr std::uint32_t cases[][2] = {
        {0x3f000000u, 0x3f060a92u}, {0x3f800000u, 0x3fc90fdbu}, {0xbf800000u, 0xbfc90fdbu},
        {0x3b3a82dau, 0x3b3a82eau}, {0xbb753808u, 0xbb75382du}, {0x3f0008fbu, 0x3f0614f1u},
        {0xbf001216u, 0xbf061f75u}, {0x3f7fffffu, 0x3fc9048au}, {0x39000000u, 0x39000000u},
        {0x80000000u, 0x80000000u}, {0x00000001u, 0x00000001u}, {0x40000000u, 0xffc00000u},
        {0x7fc00001u, 0x7fc00001u},
    };
    for (const auto& [input, expected] : cases) {
        Require(std::bit_cast<std::uint32_t>(asinf_nid_postfix(std::bit_cast<float>(input))) == expected);
    }
}

static void CheckExp2Errno() {
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    double result = exp2_nid_postfix(1024.0);
    Require(errno == ERANGE);
    Require(std::isinf(result) && result > 0);
    Require(std::fetestexcept(FE_OVERFLOW | FE_INEXACT) == (FE_OVERFLOW | FE_INEXACT));
}

static void CheckPowfUnderflowFlag() {
    constexpr struct {
        float x;
        float y;
        std::uint32_t expected;
    } cases[] = {{2.0f, -1075.0f, 0x00000000u}, {0.5f, 1024.0f, 0x00000000u}, {-2.0f, -1075.0f, 0x80000000u}, {1.5f, -1075.0f, 0x00000000u}};
    for (const auto& item : cases) {
        errno = 0;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::bit_cast<std::uint32_t>(powf_nid_postfix(item.x, item.y)) == item.expected);
        Require(errno == ERANGE && std::fetestexcept(FE_UNDERFLOW) != 0);
    }
    errno = 1234;
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(std::bit_cast<std::uint32_t>(powf_nid_postfix(2.0f, -140.0f)) == 0x00000200u);
    Require(errno == 1234 && std::fetestexcept(FE_UNDERFLOW) == 0);
    constexpr struct {
        float x;
        float y;
        std::uint32_t expected;
        int flags;
    } subnormals[] = {{2.0f, -149.0f, 0x00000001u, 0}, {-2.0f, -141.0f, 0x80000100u, 0}, {3.0f, -90.0f, 0x00000052u, FE_UNDERFLOW | FE_INEXACT}};
    for (const auto& item : subnormals) {
        errno = 1234;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::bit_cast<std::uint32_t>(powf_nid_postfix(item.x, item.y)) == item.expected);
        Require(errno == 1234 && std::fetestexcept(FE_UNDERFLOW | FE_INEXACT) == item.flags);
    }
    constexpr struct {
        float x;
        float y;
        std::uint32_t expected;
        int error;
        int flags;
    } largeExponents[] = {
        {0.5f, 3.0e7f, 0x00000000u, ERANGE, FE_UNDERFLOW | FE_INEXACT},
        {0.5f, 0x1p27f, 0x00000000u, ERANGE, FE_UNDERFLOW | FE_INEXACT},
        {0.5f, 0x1.000002p27f, 0x00000000u, 1234, FE_UNDERFLOW | FE_INEXACT},
        {0.5f, 3.0e8f, 0x00000000u, 1234, FE_UNDERFLOW | FE_INEXACT},
        {2.0f, -3.0e8f, 0x00000000u, 1234, FE_UNDERFLOW | FE_INEXACT},
        {2.0f, 3.0e8f, 0x7f800000u, 1234, FE_OVERFLOW | FE_INEXACT},
        {0.5f, -3.0e8f, 0x7f800000u, 1234, FE_OVERFLOW | FE_INEXACT},
        {0.5f, 0x1.fffffep127f, 0x00000000u, 1234, FE_UNDERFLOW | FE_INEXACT},
        {-2.0f, -3.0e8f, 0x00000000u, 1234, FE_UNDERFLOW | FE_INEXACT},
    };
    for (const auto& item : largeExponents) {
        errno = 1234;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::bit_cast<std::uint32_t>(powf_nid_postfix(item.x, item.y)) == item.expected);
        Require(errno == item.error && std::fetestexcept(FE_ALL_EXCEPT) == item.flags);
    }
}

static void CheckPowfSpecialValue() {
    constexpr struct {
        std::uint32_t x;
        std::uint32_t y;
        std::uint32_t expected;
        int error;
    } cases[] = {
        {0x3f9e2cf9u, 0xbf5a98dcu, 0x3f55ab48u, 0}, {0x3fad4946u, 0x40c1ad7au, 0x40c82840u, 0}, {0x3f1467ddu, 0x40b9b6f1u, 0x3d2d08eeu, 0},
        {0x3fda2303u, 0x3f002254u, 0x3fa724dau, 0}, {0x3ff3e78du, 0xc1db422eu, 0x32b5d534u, 0}, {0x3f8d3e01u, 0x3f9f7952u, 0x3f90b3f4u, 0},
        {0x3f800000u, 0x7f800001u, 0x7fc00001u, 0}, {0x3f800000u, 0x7fc00000u, 0x7fc00000u, 0}, {0x3f800000u, 0x7f800000u, 0xffc00000u, 0},
        {0xbf800000u, 0xff800000u, 0xffc00000u, 0}, {0x3f800000u, 0x40000000u, 0x3f800000u, 0}, {0x40000000u, 0x00000000u, 0x3f800000u, 0},
        {0x7fc00001u, 0x00000000u, 0x3f800000u, 0}, {0x40000000u, 0x3f000000u, 0x3fb504f3u, 0}, {0x40800000u, 0x3f000000u, 0x40000000u, 0},
        {0xc0000000u, 0x40400000u, 0xc1000000u, 0}, {0xc0000000u, 0x3fc00000u, 0xffc00000u, EDOM}, {0xbf800000u, 0x3fc00000u, 0xffc00000u, EDOM},
        {0x00000000u, 0xc0000000u, 0x7f800000u, 0}, {0x80000000u, 0xc0400000u, 0xff800000u, 0}, {0x42c80000u, 0x42c80000u, 0x7f800000u, ERANGE},
        {0x3c23d70au, 0x42c80000u, 0x00000000u, ERANGE}, {0x40000000u, 0x43000000u, 0x7f800000u, ERANGE}, {0x40000000u, 0xc3160000u, 0x00000000u, ERANGE},
        {0x40000000u, 0xc3150000u, 0x00000001u, 0}, {0x40000000u, 0x4e000000u, 0x7f800000u, 0}, {0x3f000000u, 0x4e000000u, 0x00000000u, 0},
        {0xc0000000u, 0x4f000000u, 0x7f800000u, 0}, {0x7f800000u, 0xbf800000u, 0x00000000u, 0}, {0xff800000u, 0x40400000u, 0xff800000u, 0},
        {0x7fc00001u, 0xffc00002u, 0x7fc00001u, 0}, {0xffc00002u, 0x7fc00001u, 0xffc00002u, 0}, {0x7f800001u, 0x7fc00003u, 0x7fc00001u, 0},
        {0x7fc00003u, 0x7f800001u, 0x7fc00003u, 0}, {0xff800002u, 0x7fc00003u, 0xffc00002u, 0}, {0x7fc00003u, 0xff800002u, 0x7fc00003u, 0},
        {0x7f800001u, 0xff800002u, 0x7fc00001u, 0}, {0xff800002u, 0x7f800001u, 0xffc00002u, 0}, {0x7fffffffu, 0xffffffffu, 0x7fffffffu, 0},
        {0x7f800001u, 0x00000000u, 0x3f800000u, 0}, {0xff800002u, 0x80000000u, 0x3f800000u, 0}, {0xff800002u, 0x7f800000u, 0xffc00002u, 0},
        {0xff800000u, 0xff800002u, 0xffc00002u, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(powf_nid_postfix(std::bit_cast<float>(item.x), std::bit_cast<float>(item.y))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}

struct RestoreFloatingPointState {
    std::fenv_t environment;
    int error = errno;
    RestoreFloatingPointState() { Require(std::fegetenv(&environment) == 0); }
    ~RestoreFloatingPointState() { Require(std::fesetenv(&environment) == 0); errno = error; }
};

static void CheckExpRangeStatus() {
    const RestoreFloatingPointState saved;
    constexpr std::uint64_t infinity = 0x7ff0000000000000ull;
    constexpr std::uint64_t largest = infinity - 1;
    constexpr std::uint64_t sign = 0x8000000000000000ull;
    constexpr std::uint64_t two = 0x4000000000000000ull;
    constexpr unsigned inexact = 0x20, overflow = 0x08 | inexact, underflow = 0x10 | inexact;
    for (const int mode : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO}) {
        Require(std::fesetround(mode) == 0);
        const auto control = GuestCpu::X87Control();
        for (const unsigned denorm : {0u, 0x40u, 0x8000u, 0x8040u}) {
            const unsigned mxcsr = (GuestCpu::Mxcsr() & ~0x807fu) | denorm | 0x04u;
            const auto check = [&](auto function, auto input, std::uint64_t bits, unsigned sse, unsigned x87, int error,
                                   std::source_location where = std::source_location::current()) {
                GuestCpu::SetX87Status(static_cast<std::uint16_t>((GuestCpu::X87Status() & ~0x3fu) | 0x01u));
                GuestCpu::SetMxcsr(mxcsr);
                errno = 37;
                const double result = function(input);
                Require(std::bit_cast<std::uint64_t>(result) == bits, where);
                Require(GuestCpu::Mxcsr() == (mxcsr | sse), where);
                Require((GuestCpu::X87Status() & 0x3fu) == (0x01u | x87), where);
                Require(GuestCpu::X87Control() == control, where);
                Require(errno == error, where);
            };
            const bool gradual = (denorm & 0x8000u) == 0;
            const bool tinyRoundUp = mode == FE_UPWARD && gradual;
            check(exp_nid_postfix, 710.0, infinity, overflow, overflow, ERANGE);
            check(exp_nid_postfix, -746.0, tinyRoundUp, underflow, underflow, ERANGE);
            check(exp_nid_postfix, -745.0, tinyRoundUp || (mode == FE_TONEAREST && gradual), underflow, 0, 37);
            check(exp_nid_postfix, std::numeric_limits<double>::infinity(), infinity, 0, 0, 37);
            for (const double x : {-746.0, 746.0}) check(cosh_nid_postfix, x, infinity, overflow, overflow, ERANGE);
            const bool nearest = mode == FE_TONEAREST;
            check(sinh_nid_postfix, 746.0, nearest || mode == FE_UPWARD ? infinity : largest, overflow, overflow, ERANGE);
            check(sinh_nid_postfix, -746.0, sign | (nearest || mode == FE_DOWNWARD ? infinity : largest), overflow, overflow, ERANGE);
            const bool subnormalOperand = tinyRoundUp && (denorm & 0x40u) == 0;
            check(erfc_nid_postfix, 27.9, subnormalOperand, underflow | (subnormalOperand ? 0x02u : 0u), underflow, ERANGE);
            check(erfc_nid_postfix, 28.0, 0, 0, 0, 37);
            check(erfcf_nid_postfix, 28.0f, 0, 0, 0, 37);
            const double belowOne = mode == FE_DOWNWARD || mode == FE_TOWARDZERO ? 0x1.fffffep-1 : 1.0;
            const double aboveOne = mode == FE_UPWARD ? 0x1.000002p0 : 1.0;
            for (const float x : {0x1.fffffep-57f, 0x1p-56f, 0x1.fffffep-55f, 0x1p-54f}) {
                check(erfcf_nid_postfix, x, std::bit_cast<std::uint64_t>(belowOne), inexact, 0, 37);
                check(erfcf_nid_postfix, -x, std::bit_cast<std::uint64_t>(aboveOne), inexact, 0, 37);
            }
            for (const double x : {-6.0, -0x1.bffffffffffffp+4, -28.0}) {
                check(erfc_nid_postfix, x, two, x > -28.0 ? inexact : 0, 0, 37);
            }
            for (const float x : {-6.0f, -0x1.bffffep+4f, -28.0f}) {
                check(erfcf_nid_postfix, x, two, x > -28.0f ? inexact : 0, 0, 37);
            }
        }
    }
}

static void CheckExp2OverflowRounding() {
    const RestoreFloatingPointState saved;
    constexpr int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
    for (const int mode : modes) {
        Require(std::fesetround(mode) == 0);
        errno = 0;
        Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
        const double result = exp2_nid_postfix(1024.0);
        Require(errno == ERANGE);
        Require(std::isinf(result) && result > 0);
        Require(std::fetestexcept(FE_OVERFLOW | FE_INEXACT) == (FE_OVERFLOW | FE_INEXACT));
        errno = 0;
        Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
        const float resultf = exp2f_nid_postfix(128.0f);
        Require(errno == ERANGE);
        Require(std::isinf(resultf) && resultf > 0);
        Require(std::fetestexcept(FE_OVERFLOW | FE_INEXACT) == (FE_OVERFLOW | FE_INEXACT));
    }
}

static void CheckExpCoshOverflowRounding() {
    const RestoreFloatingPointState saved;
    constexpr int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
    constexpr double arguments[] = {709.9, 711.0, -711.0};
    for (const int mode : modes) {
        Require(std::fesetround(mode) == 0);
        for (std::size_t index = 0; index < std::size(arguments); ++index) {
            errno = 0;
            Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
            const double result = index == 0 ? exp_nid_postfix(arguments[index]) : cosh_nid_postfix(arguments[index]);
            Require(errno == ERANGE);
            Require(std::isinf(result) && result > 0);
            Require(std::fetestexcept(FE_OVERFLOW | FE_INEXACT) == (FE_OVERFLOW | FE_INEXACT));
        }
        errno = 0;
        const double underflow = exp_nid_postfix(-745.2);
        Require(errno == ERANGE);
        Require(std::bit_cast<std::uint64_t>(underflow) == (mode == FE_UPWARD ? 1u : 0u));
        errno = 0;
        const double finite = cosh_nid_postfix(710.4);
        Require(errno == 0 && std::isfinite(finite) && finite > 0x1p1023);
    }
}

static void CheckNearbyintSubnormals() {
    const RestoreFloatingPointState saved;
    const auto check = [](auto round, auto tiny, auto one) {
        using Bits = decltype(tiny);
        using Value = decltype(one);
        constexpr Bits sign = Bits{1} << (sizeof(Bits) * 8 - 1);
        for (const auto direction : {0u, 0x2000u, 0x4000u, 0x6000u}) {
            for (const auto control : {0x1f84u, 0x1fc4u, 0x9f84u, 0x9fc4u}) {
                const bool daz = (control & 0x40) != 0;
                for (const Bits s : {Bits{0}, sign}) {
                    asm volatile("fnclex");
                    _mm_setcsr(control | direction);
                    errno = 37;
                    const Value result = round(std::bit_cast<Value>(s | tiny));
                    Bits expected = s;
                    if (!daz && s && direction == 0x2000) expected = std::bit_cast<Bits>(-one);
                    if (!daz && !s && direction == 0x4000) expected = std::bit_cast<Bits>(one);
                    Require(std::bit_cast<Bits>(result) == expected);
                    Require(errno == 37);
                    Require(_mm_getcsr() == (control | direction | (daz ? 0u : 0x20u)));
                    Require((X87StatusWord() & 0x3f) == 0);
                }
            }
        }
    };
    for (const auto bits : {1u, 0x007fffffu}) check(nearbyintf_nid_postfix, bits, 1.0f);
    for (const auto bits : {1ull, 0x000fffffffffffffull}) check(nearbyint_nid_postfix, bits, 1.0);
}

static void CheckNearbyintEnvironment() {
    const RestoreFloatingPointState saved;
    const struct {
        int mode;
        double positiveHalf, negativeHalf, positiveTwoHalf, negativeTwoHalf;
    } modes[] = {
        {FE_TONEAREST, 0.0, -0.0, 2.0, -2.0},
        {FE_UPWARD, 1.0, -0.0, 3.0, -2.0},
        {FE_DOWNWARD, 0.0, -1.0, 2.0, -3.0},
        {FE_TOWARDZERO, 0.0, -0.0, 2.0, -2.0},
    };
    for (const auto& mode : modes) {
        Require(std::fesetround(mode.mode) == 0);
        const double cases[][2] = {
            {0.5, mode.positiveHalf}, {-0.5, mode.negativeHalf},
            {2.5, mode.positiveTwoHalf}, {-2.5, mode.negativeTwoHalf},
        };
        for (const auto& [input, expected] : cases) {
            Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
            Require(std::feraiseexcept(FE_DIVBYZERO) == 0);
            errno = 1234;
            Require(std::bit_cast<std::uint64_t>(nearbyint_nid_postfix(input)) == std::bit_cast<std::uint64_t>(expected));
            Require(std::fetestexcept(FE_DIVBYZERO | FE_INEXACT) == (FE_DIVBYZERO | FE_INEXACT));
            Require(std::fegetround() == mode.mode && errno == 1234);
        }
        for (const double input : {0.0, -0.0, 2.0, -2.0, 0x1p52, -0x1p52, 0x1p53, -0x1p53,
                                   std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity()}) {
            Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
            Require(std::feraiseexcept(FE_DIVBYZERO | FE_INEXACT) == 0);
            Require(std::bit_cast<std::uint64_t>(nearbyint_nid_postfix(input)) == std::bit_cast<std::uint64_t>(input));
            Require(std::fetestexcept(FE_DIVBYZERO | FE_INEXACT) == (FE_DIVBYZERO | FE_INEXACT));
            Require(std::fegetround() == mode.mode);
        }
        const std::uint64_t nanCases[][2] = {
            {0x7ff0000000000001ull, 0x7ff8000000000001ull},
            {0xfff4000000000123ull, 0xfffc000000000123ull},
            {0x7ff8000000000456ull, 0x7ff8000000000456ull},
        };
        for (const auto& [input, expected] : nanCases) {
            Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
            Require(std::feraiseexcept(FE_DIVBYZERO) == 0);
            Require(std::bit_cast<std::uint64_t>(nearbyint_nid_postfix(std::bit_cast<double>(input))) == expected);
            Require(std::fetestexcept(FE_DIVBYZERO) != 0);
            if ((input & 0x0008000000000000ull) == 0) Require(std::fetestexcept(FE_INVALID) != 0);
            Require(std::fegetround() == mode.mode);
        }
    }
}

static void CheckAcosfErrno() {
    constexpr std::uint32_t domain[][2] = {
        {0x40000000u, 0xffc00000u}, {0xc0000000u, 0xffc00000u}, {0x7f800000u, 0xffc00000u}, {0xff800000u, 0xffc00000u},
        {0x3f800001u, 0xffc00000u}, {0x7fc00000u, 0x7fc00000u}, {0xffc00000u, 0xffc00000u},
    };
    for (const auto& [input, expected] : domain) {
        errno = 0;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::bit_cast<std::uint32_t>(acosf_nid_postfix(std::bit_cast<float>(input))) == expected);
        Require(errno == EDOM && std::fetestexcept(FE_INVALID) != 0);
    }
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(std::bit_cast<std::uint32_t>(acosf_nid_postfix(0.5f)) == 0x3f860a92u);
    Require(errno == 0 && std::fetestexcept(FE_INVALID) == 0);
}

static void CheckFmodfErrno() {
    const RestoreFloatingPointState saved;
    const struct { std::uint32_t dividend; std::uint32_t divisor; std::uint32_t expected; bool invalid; bool nan; } cases[] = {
        {0x3f800000u, 0x00000000u, 0u, true, true}, {0x3f800000u, 0x80000000u, 0u, true, true},
        {0x7f800000u, 0x40000000u, 0u, true, true}, {0x7fc00000u, 0x40000000u, 0u, true, true},
        {0x3f800000u, 0x7f800000u, 0x3f800000u, false, false}, {0xbf800000u, 0x7f800000u, 0xbf800000u, false, false},
        {0x41280000u, 0x40000000u, 0x3f000000u, false, false}, {0xc1280000u, 0x40000000u, 0xbf000000u, false, false},
        {0x41280000u, 0xc0000000u, 0x3f000000u, false, false}, {0xc1280000u, 0xc0000000u, 0xbf000000u, false, false},
        {0x00000000u, 0x40000000u, 0x00000000u, false, false}, {0x80000000u, 0x40000000u, 0x80000000u, false, false},
        {0x00000000u, 0x80000000u, 0u, true, true},
        {0x3f800000u, 0x7fc00001u, 0u, true, true},
        {0x00000000u, 0x7fc00001u, 0u, true, true},
        {0x7f800001u, 0x40000000u, 0u, true, true},
        {0x3f800000u, 0x7f800001u, 0u, true, true},
        {0x00000003u, 0x00000002u, 0x00000001u, false, false},
        {0x00800001u, 0x00800000u, 0x00000001u, false, false},
        {0x80000001u, 0x3f800000u, 0x80000001u, false, false},
        {0x40000000u, 0xc0000000u, 0x00000000u, false, false},
        {0xc0000000u, 0x40000000u, 0x80000000u, false, false},
        {0x7f7fffffu, 0x00000001u, 0x00000000u, false, false},
        {0xff7ffffeu, 0x00000003u, 0x80000001u, false, false},
        {0x00800000u, 0x00400000u, 0x00000000u, false, false},
    };
    for (const auto& test : cases) {
        std::feclearexcept(FE_ALL_EXCEPT);
        *__error_nid_postfix() = 73;
        const float result = fmodf_nid_postfix(std::bit_cast<float>(test.dividend), std::bit_cast<float>(test.divisor));
        const std::uint32_t bits = std::bit_cast<std::uint32_t>(result);
        const int invalid = std::fetestexcept(FE_INVALID) != 0;
        const bool nan = std::isnan(result);
        if (nan != test.nan || (!nan && bits != test.expected) || invalid != test.invalid || *__error_nid_postfix() != (test.nan ? EDOM : 73)) {
            std::fprintf(stderr, "Guest fmodf failed for %08x and %08x: got %08x, invalid %d, errno %d\n",
                test.dividend, test.divisor, bits, invalid, *__error_nid_postfix());
            std::abort();
        }
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    std::feraiseexcept(FE_DIVBYZERO);
    *__error_nid_postfix() = 73;
    (void)fmodf_nid_postfix(1.0f, 0.0f);
    if (*__error_nid_postfix() != EDOM || std::fetestexcept(FE_DIVBYZERO) == 0) {
        std::fprintf(stderr, "Guest fmodf dropped the floating-point environment\n");
        std::abort();
    }
}

static void CheckScalbnErrno() {
    constexpr struct {
        int exponent;
        std::uint64_t expected;
    } doubles[] = {
        {2000, 0x7ff0000000000000ull},
        {-2000, 0x0000000000000000ull},
        {-1074, 0x0000000000000001ull},
        {-1075, 0x0000000000000000ull},
        {200, 0x4c70000000000000ull},
    };
    for (const auto& item : doubles) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(scalbn_nid_postfix(1.0, item.exponent)) == item.expected);
        Require(errno == 1234);
    }
    constexpr struct {
        int exponent;
        std::uint32_t expected;
    } floats[] = {
        {2000, 0x7f800000u},
        {200, 0x7f800000u},
        {-200, 0x00000000u},
        {-2000, 0x00000000u},
        {10, 0x44800000u},
    };
    for (const auto& item : floats) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(scalbnf_nid_postfix(1.0f, item.exponent)) == item.expected);
        Require(errno == 1234);
    }
    constexpr struct {
        long double value;
        int exponent;
        std::uint64_t mantissa;
        std::uint16_t signExponent;
    } longDoubles[] = {
        {1.0L, 16384, 0x8000000000000000ull, 0x7fff},
        {-1.0L, 20000, 0x8000000000000000ull, 0xffff},
        {1.0L, -16446, 0, 0},
        {1.0L, -20000, 0, 0},
        {0x1p-16445L, -1, 0, 0},
        {1.0L, -16445, 1, 0},
        {3.0L, 4, 0xc000000000000000ull, 0x4004},
    };
    for (const auto& item : longDoubles) {
        errno = 1234;
        Require(ExtendedBits(scalbnl_nid_postfix(item.value, item.exponent), item.mantissa, item.signExponent));
        Require(errno == 1234);
    }
}

static void CheckLongDouble() {
    Require(ExtendedBits(acosl_nid_postfix(-1.0L), 0xc90fdaa22168c235ull, 0x4000));
    Require(ExtendedBits(acosl_nid_postfix(0.0L), 0xc90fdaa22168c235ull, 0x3fff));
    Require(ExtendedBits(acosl_nid_postfix(1.0L), 0, 0));
    Require(std::isnan(acosl_nid_postfix(1.5L)) && std::isnan(acosl_nid_postfix(-2.0L)));

    int exponent = 77;
    Require(frexpl_nid_postfix(8.0L, &exponent) == 0.5L && exponent == 4);
    Require(frexpl_nid_postfix(-3.0L, &exponent) == -0.75L && exponent == 2);
    Require(frexpl_nid_postfix(0.375L, &exponent) == 0.75L && exponent == -1);
    long double smallest = 0;
    const std::uint64_t one = 1;
    std::memcpy(&smallest, &one, sizeof(one));
    Require(ExtendedBits(frexpl_nid_postfix(smallest, &exponent), 0x8000000000000000ull, 0x3ffe) && exponent == -16444);
    exponent = 77;
    Require(ExtendedBits(frexpl_nid_postfix(-0.0L, &exponent), 0, 0x8000) && exponent == 0);
    exponent = 77;
    Require(frexpl_nid_postfix(INFINITY, &exponent) == INFINITY && exponent == 77);
    Require(frexpl_nid_postfix(-INFINITY, &exponent) == -INFINITY && exponent == 77);
    Require(std::isnan(frexpl_nid_postfix(NAN, &exponent)) && exponent == 77);
    Require(ceill_nid_postfix(2.2L) == 3.0L && ceill_nid_postfix(-2.7L) == -2.0L);
    Require(floorl_nid_postfix(2.7L) == 2.0L && floorl_nid_postfix(-2.2L) == -3.0L);
    Require(ceill_nid_postfix(2.0L) == 2.0L && floorl_nid_postfix(-2.0L) == -2.0L);
    Require(std::isnan(ceill_nid_postfix(NAN)) && std::isnan(floorl_nid_postfix(NAN)));
}

static void CheckNearbyintl() {
    std::feclearexcept(FE_ALL_EXCEPT);
    const long double zero = nearbyintl_nid_postfix(0.5L);
    Require(zero == 0.0L && !std::signbit(zero));
    Require(nearbyintl_nid_postfix(1.5L) == 2.0L && nearbyintl_nid_postfix(2.5L) == 2.0L);
    Require(nearbyintl_nid_postfix(2.7L) == 3.0L && nearbyintl_nid_postfix(-2.7L) == -3.0L);
    Require(ExtendedBits(nearbyintl_nid_postfix(-0.5L), 0, 0x8000));
    Require(nearbyintl_nid_postfix(0x1p200L) == 0x1p200L);
    Require(nearbyintl_nid_postfix(INFINITY) == INFINITY && nearbyintl_nid_postfix(-INFINITY) == -INFINITY);
    Require(std::isnan(nearbyintl_nid_postfix(NAN)));
    Require(std::fetestexcept(FE_INEXACT) == 0);
}

static void CheckFmodFinite() {
    const RestoreFloatingPointState saved;
    constexpr std::uint64_t cases[][3] = {
        {1, 2, 1},
        {0x8000000000000003ull, 2, 0x8000000000000001ull},
        {0x8000000000000004ull, 0x8000000000000002ull, 0x8000000000000000ull},
        {0x0010000000000001ull, 0x0010000000000000ull, 1},
        {0x001fffffffffffffull, 0x0010000000000000ull, 0x000fffffffffffffull},
        {0x0020000000000001ull, 0x000fffffffffffffull, 4},
        {0x3ff0000000000000ull, 3, 1},
        {0x7fefffffffffffffull, 5, 2},
        {0xc00c000000000000ull, 0xbff4000000000000ull, 0xbff0000000000000ull},
    };
    for (const auto& [x, y, expected] : cases) {
        for (const auto mode : {0x1f84u, 0x3fc4u, 0xdf84u, 0xffc4u}) {
            for (const unsigned sticky : {0u, 5u, 0x3fu}) {
                std::uint32_t environment[7];
                asm volatile("fnstenv %0" : "=m"(environment));
                environment[1] = (environment[1] & ~0x3fu) | sticky;
                asm volatile("fldenv %0" : : "m"(environment));
                Require((X87StatusWord() & 0x3f) == sticky);
                _mm_setcsr(mode);
                errno = 37;
                const auto result = fmod_nid_postfix(std::bit_cast<double>(x), std::bit_cast<double>(y));
                Require(std::bit_cast<std::uint64_t>(result) == expected);
                Require(errno == 37);
                Require(_mm_getcsr() == mode);
                Require((X87StatusWord() & 0x3f) == sticky);
            }
        }
    }
}

static void CheckFmodErrno() {
    errno = 0;
    (void)fmod_nid_postfix(1.0, 0.0);
    Require(errno == EDOM);
    Require(fmod_nid_postfix(1e300, 3.0) == std::fmod(1e300, 3.0));
}

static long double MakeExtended(std::uint64_t mantissa, std::uint16_t signExponent) {
    unsigned char bytes[sizeof(long double)]{};
    std::memcpy(bytes, &mantissa, 8);
    std::memcpy(bytes + 8, &signExponent, 2);
    long double value = 0;
    std::memcpy(&value, bytes, sizeof(value));
    return value;
}

static void CheckExp2ConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t expected;
        int error;
    } cases[] = {
        {0x0000000000000000ull, 0x3ff0000000000000ull, 0}, {0x8000000000000000ull, 0x3ff0000000000000ull, 0},
        {0x3c8fffffffffffffull, 0x3ff0000000000000ull, 0}, {0x3c90000000000000ull, 0x3ff0000000000000ull, 0},
        {0xbc90000000000000ull, 0x3ff0000000000000ull, 0}, {0x3ff0000000000000ull, 0x4000000000000000ull, 0},
        {0xbff0000000000000ull, 0x3fe0000000000000ull, 0}, {0x3fe0000000000000ull, 0x3ff6a09e667f3bcdull, 0},
        {0x4024000000000000ull, 0x4090000000000000ull, 0}, {0xc024000000000000ull, 0x3f50000000000000ull, 0},
        {0x408ff80000000000ull, 0x7fe0000000000000ull, 0}, {0x408fffffffffffffull, 0x7feffffffffffd3aull, 0},
        {0x4090000000000000ull, 0x7ff0000000000000ull, ERANGE}, {0xc08ff00000000000ull, 0x0010000000000000ull, 0},
        {0xc08ff40000000000ull, 0x000b504f333f9de6ull, 0}, {0xc090c80000000000ull, 0x0000000000000001ull, 0},
        {0xc090ca0000000000ull, 0x0000000000000001ull, 0}, {0xc090cbffffffffffull, 0x0000000000000001ull, 0},
        {0xc090cc0000000000ull, 0x0000000000000000ull, ERANGE}, {0x7fefffffffffffffull, 0x7ff0000000000000ull, ERANGE},
        {0xffefffffffffffffull, 0x0000000000000000ull, ERANGE}, {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0},
        {0xfff0000000000000ull, 0x0000000000000000ull, 0}, {0x7ff8000000000001ull, 0x7ff8000000000001ull, 0},
        {0xfff8000000000002ull, 0xfff8000000000002ull, 0}, {0x401c2caf278dc3f3ull, 0x40607dc899331269ull, 0},
        {0x404ac26689a8dc7aull, 0x4346ec6938394318ull, 0}, {0xbf887a99bea50fb1ull, 0x3fefbc6911ca1674ull, 0},
        {0x3ff790fb0ae85390ull, 0x400634ce999c9effull, 0}, {0x3fc07bc20a0c887eull, 0x3ff17e6da512eccaull, 0},
        {0x4033ddceb4331e0aull, 0x412d2ba2089de518ull, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(exp2_nid_postfix(std::bit_cast<double>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}

static void CheckLogfNegativeFlags() {
    for (const std::uint32_t bits : {0xbf800000u, 0x80000001u, 0xff7fffffu, 0xff800000u, 0xff812345u, 0xffc00000u, 0xffc12345u}) {
        asm volatile("fnclex");
        _mm_setcsr(_mm_getcsr() & ~0x3fu);
        *__error_nid_postfix() = 0;
        const float result = logf_nid_postfix(std::bit_cast<float>(bits));
        Require(std::isnan(result) && ((_mm_getcsr() | X87StatusWord()) & 0x3d) == 0x01 && *__error_nid_postfix() == 33);
    }
    asm volatile("fnclex");
    _mm_setcsr(_mm_getcsr() & ~0x3fu);
    *__error_nid_postfix() = 0;
    Require(std::isnan(logf_nid_postfix(std::bit_cast<float>(0x7fc12345u))));
    Require(((_mm_getcsr() | X87StatusWord()) & 0x3f) == 0 && *__error_nid_postfix() == 0);
}

static void CheckLogEdgeFlags() {
    for (const double input : {-1.0, -std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::quiet_NaN()}) {
        errno = 0;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::isnan(log_nid_postfix(input)) && errno == EDOM && std::fetestexcept(FE_INVALID) != 0);
    }
}

static void CheckLogConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t expected;
        int error;
    } cases[] = {
        {0x0000000000000000ull, 0xfff0000000000000ull, ERANGE}, {0x8000000000000000ull, 0xfff0000000000000ull, ERANGE},
        {0x0000000000000001ull, 0xc0874385446d71c3ull, 0}, {0x000fffffffffffffull, 0xc086232bdd7abcd2ull, 0},
        {0x0010000000000000ull, 0xc086232bdd7abcd2ull, 0}, {0x3ff0000000000000ull, 0x0000000000000000ull, 0},
        {0x3fefffffffffffffull, 0xbca0000000000000ull, 0}, {0x3ff0000000000001ull, 0x3cafffffffffffffull, 0},
        {0x3ff00000fffffffeull, 0x3eaffffeffc00aafull, 0}, {0x3ff6a09e00000000ull, 0x3fd62e41dd1274ceull, 0},
        {0x3fe6a09e00000000ull, 0xbfd62e4420e1ff10ull, 0}, {0x4000000000000000ull, 0x3fe62e42fefa39efull, 0},
        {0x4024000000000000ull, 0x40026bb1bbb55516ull, 0}, {0x7fefffffffffffffull, 0x40862e42fefa39efull, 0},
        {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0}, {0xbff0000000000000ull, 0xfff8000000000000ull, EDOM},
        {0xfff0000000000000ull, 0xfff8000000000000ull, EDOM}, {0xbfe0000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull, 0}, {0xfff8000000000002ull, 0xfff8000000000002ull, EDOM},
        {0x3fcbf0cfff3ac077ull, 0xbff859e4e1f045dcull, 0}, {0x3f08b0c25bca18b0ull, 0xc023ed400c16d9eeull, 0},
        {0x402d5e682f6c8da9ull, 0x40057e89190b1e8eull, 0}, {0x40881f30b22704c7ull, 0x401a986d082edef0ull, 0},
        {0x4025398ccfd724ccull, 0x4002e56c809c7c6aull, 0}, {0x401231605052b9ceull, 0x3ff83c5b860d2a7eull, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(log_nid_postfix(std::bit_cast<double>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}

static void CheckPowGuestStatus() {
    const RestoreFloatingPointState saved;
    constexpr struct {
        double base;
        double exponent;
        std::uint64_t bits;
        int error;
        unsigned mxcsr;
        unsigned x87;
    } cases[] = {
        {-1.0, 0.5, 0xfff8000000000000ull, EDOM, 1, 1},
        {-2.0, 3.5, 0xfff8000000000000ull, EDOM, 1, 1},
        {2.0, 1024.0, 0x7ff0000000000000ull, ERANGE, 0x28, 0x28},
        {-2.0, -1075.0, 0x8000000000000000ull, ERANGE, 0x30, 0x30},
        {1.1, 1e10, 0x7ff0000000000000ull, 37, 0x28, 0},
        {0.0, -1.0, 0x7ff0000000000000ull, 37, 4, 0},
        {2.0, -1074.0, 1, 37, 2, 0},
        {0x1p-1074, 0x1.0000000000001p0, 1, 37, 0x22, 0x30},
    };
    Require(std::fesetround(FE_TONEAREST) == 0);
    for (const auto& test : cases) {
        asm volatile("fnclex");
        _mm_setcsr(0x1f84);
        errno = 37;
        const double result = pow_nid_postfix(test.base, test.exponent);
        Require(std::bit_cast<std::uint64_t>(result) == test.bits && errno == test.error);
        Require(_mm_getcsr() == (0x1f84u | test.mxcsr));
        Require((X87StatusWord() & 0x3fu) == test.x87);
    }
    Require(std::fesetround(FE_DOWNWARD) == 0);
    asm volatile("fnclex");
    _mm_setcsr(0x3f80);
    errno = 37;
    const double result = pow_nid_postfix(0x1p-1074, 0x1.0000000000001p0);
    Require(std::bit_cast<std::uint64_t>(result) == 0 && errno == 37);
    Require(_mm_getcsr() == 0x3fa2 && (X87StatusWord() & 0x3fu) == 0x30);
}

static void CheckPowRangeFlags() {
    constexpr int over = FE_OVERFLOW | FE_INEXACT, under = FE_UNDERFLOW | FE_INEXACT;
    constexpr struct {
        double x;
        double y;
        std::uint64_t expected;
        int error;
        int flags;
    } cases[] = {
        {2.0, 1e300, 0x7ff0000000000000ull, 0, 0}, {0.5, -1e300, 0x7ff0000000000000ull, 0, 0}, {2.0, -1e300, 0, 0, 0}, {0.5, 1e300, 0, 0, 0},
        {1.1, 1e10, 0x7ff0000000000000ull, 0, over}, {0.9, 1e10, 0, 0, under}, {1.1, -1e10, 0, 0, under}, {-1.1, -1e10, 0, 0, under},
        {2.0, 1024.0, 0x7ff0000000000000ull, ERANGE, over}, {-2.0, 1025.0, 0xfff0000000000000ull, ERANGE, over},
        {2.0, -1075.0, 0, ERANGE, under}, {-2.0, -1075.0, 0x8000000000000000ull, ERANGE, under}, {10.0, -400.0, 0, ERANGE, under},
    };
    for (const auto& item : cases) {
        errno = 1234;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::bit_cast<std::uint64_t>(pow_nid_postfix(item.x, item.y)) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
        Require(std::fetestexcept(FE_OVERFLOW | FE_UNDERFLOW | FE_INEXACT) == item.flags);
    }
}

static void CheckPowConsoleBits() {
    constexpr struct {
        std::uint64_t x;
        std::uint64_t y;
        std::uint64_t expected;
        int error;
    } cases[] = {
        {0x4000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
        {0x7ff8000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
        {0x3ff0000000000000ull, 0x7ff8000000000000ull, 0x7ff8000000000000ull, 0},
        {0x7ff8000000000000ull, 0x3ff0000000000000ull, 0x7ff8000000000000ull, 0},
        {0xbff0000000000000ull, 0x7ff0000000000000ull, 0xfff8000000000000ull, 0},
        {0xbff0000000000000ull, 0xfff0000000000000ull, 0xfff8000000000000ull, 0},
        {0x3fe0000000000000ull, 0x7ff0000000000000ull, 0x0000000000000000ull, 0},
        {0x4000000000000000ull, 0xfff0000000000000ull, 0x0000000000000000ull, 0},
        {0x4000000000000000ull, 0x3ff0000000000000ull, 0x4000000000000000ull, 0},
        {0x4000000000000000ull, 0xbff0000000000000ull, 0x3fe0000000000000ull, 0},
        {0x4008000000000000ull, 0x4000000000000000ull, 0x4022000000000000ull, 0},
        {0x4010000000000000ull, 0x3fe0000000000000ull, 0x4000000000000000ull, 0},
        {0xc010000000000000ull, 0x3fe0000000000000ull, 0xfff8000000000000ull, EDOM},
        {0xbff0000000000000ull, 0x3fe0000000000000ull, 0xfff8000000000000ull, EDOM},
        {0xc020000000000000ull, 0x4008000000000000ull, 0xc080000000000000ull, 0},
        {0xc020000000000000ull, 0x4000000000000000ull, 0x4050000000000000ull, 0},
        {0x0000000000000000ull, 0xbff0000000000000ull, 0x7ff0000000000000ull, 0},
        {0x8000000000000000ull, 0xbff0000000000000ull, 0xfff0000000000000ull, 0},
        {0x8000000000000000ull, 0x4008000000000000ull, 0x8000000000000000ull, 0},
        {0xfff0000000000000ull, 0x4008000000000000ull, 0xfff0000000000000ull, 0},
        {0xfff0000000000000ull, 0x3fe0000000000000ull, 0x7ff0000000000000ull, 0},
        {0x4000000000000000ull, 0x4090000000000000ull, 0x7ff0000000000000ull, ERANGE},
        {0x4000000000000000ull, 0x408ff80000000000ull, 0x7fe0000000000000ull, 0},
        {0x4000000000000000ull, 0xc090c80000000000ull, 0x0000000000000001ull, 0},
        {0x4000000000000000ull, 0xc090cc0000000000ull, 0x0000000000000000ull, ERANGE},
        {0xc000000000000000ull, 0xc090cc0000000000ull, 0x8000000000000000ull, ERANGE},
        {0x4024000000000000ull, 0x4073400000000000ull, 0x7fe1ccf385ebc8a0ull, 0},
        {0x4024000000000000ull, 0x4073500000000000ull, 0x7ff0000000000000ull, ERANGE},
        {0x3ff0000000000001ull, 0x41e65a0bc0000000ull, 0x3ff00000b2d061e7ull, 0},
        {0x3fefffffffffffffull, 0x4415af1d78b58c40ull, 0x0000000000000000ull, 0},
        {0x3ff8000000000000ull, 0x4415af1d78b58c40ull, 0x7ff0000000000000ull, 0},
        {0x3fe0000000000000ull, 0xc415af1d78b58c40ull, 0x7ff0000000000000ull, 0},
        {0x0000000000004000ull, 0x3fe0000000000000ull, 0x1ed0000000000000ull, 0},
        {0x3feafced736ee4feull, 0xc0361f9e443ea358ull, 0x4045a8e0115e099aull, 0},
        {0x4020c8a6b98feb33ull, 0xc04fb31e9d251450ull, 0x33c584ca7f0d8a62ull, 0},
        {0x3ffaa8c75ac92f7cull, 0x4035319a10c8dee4ull, 0x40e86e36977bcdeeull, 0},
        {0x4021c28586753c01ull, 0x401dc8b81f794880ull, 0x4165fe6822ba5fe2ull, 0},
        {0x4018b0117d5d403cull, 0x40529e2d085a832eull, 0x4c274a3831ef8852ull, 0},
        {0x40203852c518da08ull, 0xc04961929b871429ull, 0x365a3a0c99ab236eull, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(pow_nid_postfix(std::bit_cast<double>(item.x), std::bit_cast<double>(item.y))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
    for (const double y : {-0.25, 0.75, -1.5}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        const double huge = pow_nid_postfix(1e300, y);
        Require(std::fetestexcept(FE_OVERFLOW) != 0 && std::isfinite(huge));
        std::feclearexcept(FE_ALL_EXCEPT);
        const double below = pow_nid_postfix(std::ldexp(1.0, 970), y);
        Require(std::fetestexcept(FE_OVERFLOW) == 0 && std::isfinite(below));
    }
}

static void CheckExpConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t expected;
        int error;
    } cases[] = {
        {0x0000000000000000ull, 0x3ff0000000000000ull, 0}, {0x8000000000000000ull, 0x3ff0000000000000ull, 0},
        {0x3e2fffffffffffffull, 0x3ff0000001000000ull, 0}, {0x3e30000000000000ull, 0x3ff0000001000000ull, 0},
        {0x3fd62e42fefa39efull, 0x3ff6a09e667f3bccull, 0}, {0x3fd62e4300000000ull, 0x3ff6a09e66dbc8daull, 0},
        {0x3ff0a2b1ffffffffull, 0x4006a09e0d126a08ull, 0}, {0x3ff0a2b200000000ull, 0x4006a09e0d126a0aull, 0},
        {0x3ff0000000000000ull, 0x4005bf0a8b145769ull, 0}, {0xbff0000000000000ull, 0x3fd78b56362cef38ull, 0},
        {0x4024000000000000ull, 0x40d5829dcf950560ull, 0}, {0xc024000000000000ull, 0x3f07cd79b5647c9aull, 0},
        {0x40862e42fefa39efull, 0x7fefffffffffff2aull, 0}, {0x40862e42fefa39f0ull, 0x7ff0000000000000ull, ERANGE},
        {0xc086232bdd7abcd2ull, 0x001000000000007cull, 0}, {0xc086232bdd7abcd3ull, 0x000ffffffffffe7cull, 0},
        {0xc0874910d52d3051ull, 0x0000000000000001ull, 0}, {0xc0874910d52d3052ull, 0x0000000000000000ull, ERANGE},
        {0x7fefffffffffffffull, 0x7ff0000000000000ull, ERANGE}, {0xffefffffffffffffull, 0x0000000000000000ull, ERANGE},
        {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0}, {0xfff0000000000000ull, 0x0000000000000000ull, 0},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull, 0}, {0x4033ddceb4331e0aull, 0x41b94d703f21e868ull, 0},
        {0x401ce991ff636adcull, 0x4095866363930ec4ull, 0}, {0xc05c538238a89dfaull, 0x35b731b89f8aa7a0ull, 0},
        {0xbfcc83b6d471607dull, 0x3fe99c0d1b777558ull, 0}, {0x3fb6d36f6d11ceb0ull, 0x3ff17dfdd6f97518ull, 0},
        {0x4046b271a77d0918ull, 0x440677f14023ea1cull, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(exp_nid_postfix(std::bit_cast<double>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}

static void CheckErfConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t error;
        std::uint64_t complement;
        int complementErrno;
    } cases[] = {
        {0x0000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0},
        {0x8000000000000000ull, 0x8000000000000000ull, 0x3ff0000000000000ull, 0},
        {0x0000000000000001ull, 0x0000000000000001ull, 0x3ff0000000000000ull, 0},
        {0x007fffffffffffffull, 0x00820dd750429b6cull, 0x3ff0000000000000ull, 0},
        {0x0080000000000000ull, 0x00820dd750429b6dull, 0x3ff0000000000000ull, 0},
        {0x3c6fffffffffffffull, 0x3c720dd750429b6cull, 0x3ff0000000000000ull, 0},
        {0x3c70000000000000ull, 0x3c720dd750429b6dull, 0x3ff0000000000000ull, 0},
        {0x3e2fffffffffffffull, 0x3e320dd750429b6cull, 0x3feffffffdbe4516ull, 0},
        {0x3e30000000000000ull, 0x3e320dd750429b6dull, 0x3feffffffdbe4516ull, 0},
        {0x3fcfffffffffffffull, 0x3fd1af54e232d608ull, 0x3fe728558ee694fcull, 0},
        {0x3fd0000000000000ull, 0x3fd1af54e232d609ull, 0x3fe728558ee694fcull, 0},
        {0x3feaffffffffffffull, 0x3fe88d1cd474a2e0ull, 0x3fcdcb8cae2d7480ull, 0},
        {0x3feb000000000000ull, 0x3fe88d1cd474a2e0ull, 0x3fcdcb8cae2d747eull, 0},
        {0xbfeb000000000000ull, 0xbfe88d1cd474a2e0ull, 0x3ffc468e6a3a5170ull, 0},
        {0x3ff0000000000000ull, 0x3feaf767a741088bull, 0x3fc4226162fbddd5ull, 0},
        {0x3ff3ffffffffffffull, 0x3fed8865d98abe00ull, 0x3fb3bcd133aa0fffull, 0},
        {0x3ff4000000000000ull, 0x3fed8865d98abe00ull, 0x3fb3bcd133aa0ffcull, 0},
        {0x4006db6cffffffffull, 0x3fefff9031ef839bull, 0x3f0bf3841f194ad8ull, 0},
        {0x4006db6d00000000ull, 0x3fefff9031ef839bull, 0x3f0bf3841f194ac3ull, 0},
        {0x4006db6e00000000ull, 0x3fefff903243cbcdull, 0x3f0bf36f0d0cbb06ull, 0},
        {0x4017ffffffffffffull, 0x3ff0000000000000ull, 0x3c78cf81557d2101ull, 0},
        {0x4018000000000000ull, 0x3ff0000000000000ull, 0x3c78cf81557d20b7ull, 0},
        {0xc018000000000000ull, 0xbff0000000000000ull, 0x4000000000000000ull, 0},
        {0x4024000000000000ull, 0x3ff0000000000000ull, 0x36a7d8a7f2a8a2d0ull, 0},
        {0x403bffffffffffffull, 0x3ff0000000000000ull, 0x0000000000000000ull, ERANGE},
        {0x403c000000000000ull, 0x3ff0000000000000ull, 0x0000000000000000ull, 0},
        {0xc03c000000000000ull, 0xbff0000000000000ull, 0x4000000000000000ull, 0},
        {0x7fefffffffffffffull, 0x3ff0000000000000ull, 0x0000000000000000ull, 0},
        {0x7ff0000000000000ull, 0x3ff0000000000000ull, 0x0000000000000000ull, 0},
        {0xfff0000000000000ull, 0xbff0000000000000ull, 0x4000000000000000ull, 0},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull, 0x7ff8000000000001ull, 0},
        {0x400ff61d33b37096ull, 0x3feffffff7632d41ull, 0x3e5139a57ee24a43ull, 0},
        {0x3ff6c0af626eed43ull, 0x3fee94f29b14a377ull, 0x3fa6b0d64eb5c894ull, 0},
        {0x400fbae9bd32efceull, 0x3feffffff51582c8ull, 0x3e55d4fa70605759ull, 0},
        {0x3fa3ce527a209e11ull, 0x3fa65664b6c29cccull, 0x3fee9a99b493d633ull, 0},
    };
    for (const auto& item : cases) {
        const double x = std::bit_cast<double>(item.input);
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(erf_nid_postfix(x)) == item.error && errno == 1234);
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(erfc_nid_postfix(x)) == item.complement);
        Require(errno == (item.complementErrno != 0 ? item.complementErrno : 1234));
    }
    for (const std::uint64_t input : {0x403c000000000000ull, 0x4060000000000000ull, 0x7fefffffffffffffull}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::bit_cast<std::uint64_t>(erfc_nid_postfix(std::bit_cast<double>(input))) == 0 && std::fetestexcept(FE_UNDERFLOW) == 0);
    }
}

static void CheckErfSaturationRounding() {
    const RestoreFloatingPointState saved;
    constexpr int modes[] = {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO};
    for (const int mode : modes) {
        Require(std::fesetround(mode) == 0);
        for (const double x : {6.0, 0x1.bffffffffffffp+4, 28.0, 40.0}) {
            std::feclearexcept(FE_ALL_EXCEPT);
            Require(std::bit_cast<std::uint64_t>(erf_nid_postfix(x)) == 0x3ff0000000000000ull && std::fetestexcept(FE_ALL_EXCEPT) == 0);
            std::feclearexcept(FE_ALL_EXCEPT);
            Require(std::bit_cast<std::uint64_t>(erf_nid_postfix(-x)) == 0xbff0000000000000ull && std::fetestexcept(FE_ALL_EXCEPT) == 0);
            std::feclearexcept(FE_ALL_EXCEPT);
            Require(std::bit_cast<std::uint64_t>(erfc_nid_postfix(-x)) == 0x4000000000000000ull && std::fetestexcept(FE_ALL_EXCEPT) == (x < 28.0 ? FE_INEXACT : 0));
        }
    }
}

static void CheckLog10EdgeFlags() {
    for (const double input : {-1.0, -std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::quiet_NaN()}) {
        errno = 0;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::isnan(log10_nid_postfix(input)) && errno == EDOM && std::fetestexcept(FE_INVALID) != 0);
    }
    for (const double input : {0.0, -0.0}) {
        errno = 1234;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(log10_nid_postfix(input) == -std::numeric_limits<double>::infinity() && errno == 1234 && std::fetestexcept(FE_DIVBYZERO) == 0);
    }
}
static void CheckLog10ConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t expected;
        int error;
    } cases[] = {
        {0x0000000000000000ull, 0xfff0000000000000ull, 0}, {0x8000000000000000ull, 0xfff0000000000000ull, 0},
        {0x0000000000000001ull, 0xc07434e6420f4374ull, 0}, {0x8000000000000001ull, 0xfff8000000000000ull, EDOM},
        {0x000fffffffffffffull, 0xc0733a7146f72a42ull, 0}, {0x0010000000000000ull, 0xc0733a7146f72a42ull, 0},
        {0x3ff0000000000000ull, 0x0000000000000000ull, 0}, {0x3fefffffffffffffull, 0xbc8bcb7b1526e50full, 0},
        {0x3ff0000000000001ull, 0x3c9bcb7b1526e50dull, 0}, {0x3ff00000fffffffeull, 0x3e9bcb7a36937eb6ull, 0},
        {0x3ff6a09e00000000ull, 0x3fc3441254d07a4eull, 0}, {0x4024000000000000ull, 0x3ff0000000000000ull, 0},
        {0x408f400000000000ull, 0x4008000000000000ull, 0}, {0x3fb999999999999aull, 0xbff0000000000000ull, 0},
        {0x7fefffffffffffffull, 0x40734413509f79ffull, 0}, {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0},
        {0xbff0000000000000ull, 0xfff8000000000000ull, EDOM}, {0xfff0000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull, 0}, {0xfff8000000000002ull, 0xfff8000000000002ull, EDOM},
        {0x4003a67d5567227bull, 0x3fd8fa5a3b281494ull, 0}, {0x4047f462f020acdeull, 0x3ffae2ff9b87b792ull, 0},
        {0x3ff9e926ec917ab6ull, 0x3fcacc4f022be644ull, 0}, {0x40bb970e057a80b2ull, 0x400ecabc9e60637cull, 0},
        {0x4052444de3537dcfull, 0x3ffdd1cefbc9b58cull, 0}, {0x401d69da29dc587bull, 0x3febba41e2e308e6ull, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(log10_nid_postfix(std::bit_cast<double>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}

static void CheckExpm1ConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t expected;
        int error;
    } cases[] = {
        {0x0000000000000000ull, 0x0000000000000000ull, 0}, {0x8000000000000000ull, 0x8000000000000000ull, 0},
        {0x3c8fffffffffffffull, 0x3c8fffffffffffffull, 0}, {0x3c90000000000000ull, 0x3c90000000000000ull, 0},
        {0x3fd62e42fefa39efull, 0x3fda827999fcef32ull, 0}, {0x3fd62e4300000000ull, 0x3fda82799b6f2366ull, 0},
        {0x3ff0a2b1ffffffffull, 0x3ffd413c1a24d411ull, 0}, {0x3ff0a2b200000000ull, 0x3ffd413c1a24d414ull, 0},
        {0xbfd0000000000000ull, 0xbfcc5041854df7d4ull, 0}, {0xbfe0000000000000ull, 0xbfd92e9a0720d3ecull, 0},
        {0x3ff0000000000000ull, 0x3ffb7e151628aed2ull, 0}, {0xbff0000000000000ull, 0xbfe43a54e4e98864ull, 0},
        {0x4043687a00000000ull, 0x436fffd8395c0c41ull, 0}, {0xc043687a00000000ull, 0xbff0000000000000ull, 0},
        {0x4049000000000000ull, 0x44719103e4080b45ull, 0}, {0x40862e42fefa39efull, 0x7fefffffffffff2aull, 0},
        {0x40862e42fefa39f0ull, 0x7ff0000000000000ull, ERANGE}, {0xc08f400000000000ull, 0xbff0000000000000ull, 0},
        {0x7fefffffffffffffull, 0x7ff0000000000000ull, ERANGE}, {0xffefffffffffffffull, 0xbff0000000000000ull, 0},
        {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0}, {0xfff0000000000000ull, 0xbff0000000000000ull, 0},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull, 0}, {0xfff8000000000002ull, 0xfff8000000000002ull, 0},
        {0x3fc78b9e474afed8ull, 0x3fc9d99e60806b35ull, 0}, {0xbf887a99bea50fb1ull, 0xbf88554c5b9d0cbbull, 0},
        {0x3ff790fb0ae85390ull, 0x400ae5103402894bull, 0}, {0xbf840fe48e07e54dull, 0xbf83f6d1bcda4943ull, 0},
        {0xbfbb1276066a31c7ull, 0xbfb9b098289dab68ull, 0}, {0x3fc07bc20a0c887eull, 0x3fc197828317c86cull, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(expm1_nid_postfix(std::bit_cast<double>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}

template<typename TFloat, typename TBits>
static void CheckNexttowardCases(TFloat (APS5_VABI *next)(TFloat, long double), std::span<const std::array<std::uint64_t, 6>> cases) {
    for (const auto& item : cases) {
        Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
        errno = 97;
        const auto result = std::bit_cast<TBits>(next(std::bit_cast<TFloat>(static_cast<TBits>(item[0])), MakeExtended(item[2], static_cast<std::uint16_t>(item[1]))));
        const int exceptions = std::fetestexcept(FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW | FE_INEXACT);
        const int error = errno;
        Require(result == static_cast<TBits>(item[3]));
        Require(exceptions == (((item[4] & 0x01u) ? FE_INVALID : 0) | ((item[4] & 0x08u) ? FE_OVERFLOW : 0) | ((item[4] & 0x10u) ? FE_UNDERFLOW : 0) | ((item[4] & 0x20u) ? FE_INEXACT : 0)));
        Require(error == (item[5] != 0 ? static_cast<int>(item[5]) : 97));
    }
}

static void CheckNexttowardAndNextafterlBits() {
    const RestoreFloatingPointState saved;
    static constexpr std::array<std::uint64_t, 6> doubles[] = {
        {0x0000000000000001ull, 0x4000, 0xc000000000000000ull, 0x0000000000000000ull, 0x30, ERANGE},
        {0x0000000000000001ull, 0xc000, 0xc000000000000000ull, 0x0000000000000002ull, 0x30, ERANGE},
        {0x00000000ffffffffull, 0x4000, 0xc000000000000000ull, 0x00000000fffffffeull, 0x30, ERANGE},
        {0x0000000100000000ull, 0x4000, 0xc000000000000000ull, 0x0000000100000001ull, 0x30, ERANGE},
        {0x3ff0000000000000ull, 0x4000, 0x8000000000000000ull, 0x3ff0000000000001ull, 0, 0},
        {0x3ff0000000000000ull, 0x0000, 0x0000000000000000ull, 0x3fefffffffffffffull, 0, 0},
        {0x3ff0000000000000ull, 0x3fff, 0x8000000000000001ull, 0x3ff0000000000001ull, 0, 0},
        {0x3ff0000000000000ull, 0x3fff, 0x8000000000000000ull, 0x3ff0000000000000ull, 0, 0},
        {0x0000000000000000ull, 0xc000, 0xc000000000000000ull, 0x8000000000000001ull, 0x30, 0},
        {0x8000000000000000ull, 0x4000, 0xc000000000000000ull, 0x0000000000000001ull, 0x30, 0},
        {0x8000000000000000ull, 0x0000, 0x0000000000000000ull, 0x0000000000000000ull, 0, 0},
        {0x0010000000000000ull, 0x0000, 0x0000000000000000ull, 0x000fffffffffffffull, 0x30, ERANGE},
        {0x7fefffffffffffffull, 0x7fff, 0x8000000000000000ull, 0x7ff0000000000000ull, 0x28, ERANGE},
        {0xffefffffffffffffull, 0xffff, 0x8000000000000000ull, 0xfff0000000000000ull, 0x28, ERANGE},
        {0x7ff0000000000000ull, 0x0000, 0x0000000000000000ull, 0x7fefffffffffffffull, 0, 0},
        {0x7ff0000000000001ull, 0x3fff, 0x8000000000000000ull, 0x7ff8000000000001ull, 0x01, 0},
        {0x3ff0000000000000ull, 0x7fff, 0xc000000000000123ull, 0x7ff8000000000000ull, 0, 0},
        {0x3ff0000000000000ull, 0x7fff, 0x8000000000000001ull, 0x7ff8000000000000ull, 0x01, 0},
        {0xfff8000000000456ull, 0x7fff, 0xc000000000000123ull, 0xfff8000000000456ull, 0, 0},
    };
    static constexpr std::array<std::uint64_t, 6> floats[] = {
        {0x00000001u, 0x4000, 0xc000000000000000ull, 0x00000002u, 0x30, ERANGE},
        {0x00000001u, 0xc000, 0xc000000000000000ull, 0x00000000u, 0x30, ERANGE},
        {0x3f800000u, 0x4000, 0x8000000000000000ull, 0x3f800001u, 0, 0},
        {0x3f800000u, 0x3fff, 0x8000000000000001ull, 0x3f800001u, 0, 0},
        {0x3f800000u, 0x3fff, 0x8000000000000000ull, 0x3f800000u, 0, 0},
        {0x00000000u, 0xc000, 0xc000000000000000ull, 0x80000001u, 0x30, 0},
        {0x80000000u, 0x0000, 0x0000000000000000ull, 0x00000000u, 0, 0},
        {0x00800000u, 0x0000, 0x0000000000000000ull, 0x007fffffu, 0x30, ERANGE},
        {0x7f7fffffu, 0x7fff, 0x8000000000000000ull, 0x7f800000u, 0x28, ERANGE},
        {0x7f800000u, 0x0000, 0x0000000000000000ull, 0x7f7fffffu, 0, 0},
        {0x7f800001u, 0x3fff, 0x8000000000000000ull, 0x7fc00001u, 0x01, 0},
        {0x3f800000u, 0x7fff, 0xc000000000000123ull, 0x7fc00000u, 0, 0},
        {0x3f800000u, 0x7fff, 0x8000000000000001ull, 0x7fc00000u, 0x01, 0},
    };
    CheckNexttowardCases<double, std::uint64_t>(nexttoward_nid_postfix, doubles);
    CheckNexttowardCases<float, std::uint32_t>(nexttowardf_nid_postfix, floats);
    static constexpr struct {
        std::uint16_t xExponent;
        std::uint64_t xMantissa;
        std::uint16_t yExponent;
        std::uint64_t yMantissa;
        std::uint16_t exponent;
        std::uint64_t mantissa;
        unsigned flags;
        int error;
    } extended[] = {
        {0x3fff, 0x8000000000000000ull, 0x4000, 0x8000000000000000ull, 0x3fff, 0x8000000000000001ull, 0, 0},
        {0x3fff, 0x8000000000000000ull, 0x0000, 0x0000000000000000ull, 0x3ffe, 0xffffffffffffffffull, 0, 0},
        {0x0000, 0x0000000000000000ull, 0xc000, 0xc000000000000000ull, 0x8000, 0x0000000000000001ull, 0x30, 0},
        {0x8000, 0x0000000000000000ull, 0x0000, 0x0000000000000000ull, 0x0000, 0x0000000000000000ull, 0, 0},
        {0x0000, 0x0000000000000001ull, 0x0000, 0x0000000000000000ull, 0x0000, 0x0000000000000000ull, 0, 0},
        {0x0001, 0x8000000000000000ull, 0x0000, 0x0000000000000000ull, 0x0000, 0x7fffffffffffffffull, 0x30, ERANGE},
        {0x0000, 0x7fffffffffffffffull, 0x3fff, 0x8000000000000000ull, 0x0001, 0x8000000000000000ull, 0, 0},
        {0x7ffe, 0xffffffffffffffffull, 0x7fff, 0x8000000000000000ull, 0x7fff, 0x8000000000000000ull, 0x28, ERANGE},
        {0x7fff, 0x8000000000000000ull, 0x0000, 0x0000000000000000ull, 0x7ffe, 0xffffffffffffffffull, 0, 0},
        {0x7fff, 0x8000000000000001ull, 0x3fff, 0x8000000000000000ull, 0x7fff, 0xc000000000000001ull, 0x01, 0},
        {0x3fff, 0x8000000000000000ull, 0x7fff, 0xc000000000000123ull, 0x7fff, 0xc000000000000123ull, 0, 0},
        {0x3fff, 0xffffffffffffffffull, 0x4000, 0x8000000000000000ull, 0x4000, 0x8000000000000000ull, 0, 0},
        {0x4000, 0x8000000000000000ull, 0x3fff, 0x8000000000000000ull, 0x3fff, 0xffffffffffffffffull, 0, 0},
    };
    for (const auto next : {nextafterl_nid_postfix, nexttowardl_nid_postfix}) {
        for (const auto& item : extended) {
            Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
            errno = 97;
            const long double result = next(MakeExtended(item.xMantissa, item.xExponent), MakeExtended(item.yMantissa, item.yExponent));
            const int exceptions = std::fetestexcept(FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW | FE_INEXACT);
            const int error = errno;
            Require(ExtendedBits(result, item.mantissa, item.exponent));
            Require(exceptions == (((item.flags & 0x01u) ? FE_INVALID : 0) | ((item.flags & 0x08u) ? FE_OVERFLOW : 0) | ((item.flags & 0x10u) ? FE_UNDERFLOW : 0) | ((item.flags & 0x20u) ? FE_INEXACT : 0)));
            Require(error == (item.error != 0 ? item.error : 97));
        }
    }
}

static void CheckNextafterConsoleBits() {
    constexpr struct {
        std::uint64_t x;
        std::uint64_t y;
        std::uint64_t expected;
        int expectedErrno;
    } cases[] = {
        {0x0000000000000000ull, 0x3ff0000000000000ull, 0x0000000000000001ull, 0},
        {0x8000000000000000ull, 0xbff0000000000000ull, 0x8000000000000001ull, 0},
        {0x0000000000000001ull, 0x0000000000000000ull, 0x0000000000000000ull, ERANGE},
        {0x8000000000000001ull, 0x3ff0000000000000ull, 0x8000000000000000ull, ERANGE},
        {0x0010000000000000ull, 0x0000000000000000ull, 0x000fffffffffffffull, ERANGE},
        {0x000fffffffffffffull, 0x3ff0000000000000ull, 0x0010000000000000ull, 0},
        {0x7fefffffffffffffull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, ERANGE},
        {0xffefffffffffffffull, 0xfff0000000000000ull, 0xfff0000000000000ull, ERANGE},
        {0x7ff0000000000000ull, 0x0000000000000000ull, 0x7fefffffffffffffull, 0},
        {0x3ff0000000000000ull, 0x4000000000000000ull, 0x3ff0000000000001ull, 0},
        {0x3ff0000000000000ull, 0x3ff0000000000000ull, 0x3ff0000000000000ull, 0},
        {0x8000000000000000ull, 0x0000000000000000ull, 0x0000000000000000ull, 0},
        {0x7ff0000000000001ull, 0x3ff0000000000000ull, 0x7ff8000000000001ull, 0},
        {0x3ff0000000000000ull, 0xfff8000000000123ull, 0xfff8000000000123ull, 0},
        {0x7ff8000000000123ull, 0xfff8000000000456ull, 0x7ff8000000000123ull, 0},
        {0xfff8000000000456ull, 0x7ff0000000000001ull, 0xfff8000000000456ull, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(nextafter_nid_postfix(std::bit_cast<double>(item.x), std::bit_cast<double>(item.y))) == item.expected);
        Require(errno == (item.expectedErrno != 0 ? item.expectedErrno : 1234));
    }
    constexpr struct {
        std::uint32_t x;
        std::uint32_t y;
        std::uint32_t expected;
        int expectedErrno;
    } floatCases[] = {
        {0x00000000u, 0x3f800000u, 0x00000001u, 0},
        {0x80000000u, 0xbf800000u, 0x80000001u, 0},
        {0x00000001u, 0x00000000u, 0x00000000u, ERANGE},
        {0x80000001u, 0x3f800000u, 0x80000000u, ERANGE},
        {0x00800000u, 0x00000000u, 0x007fffffu, ERANGE},
        {0x007fffffu, 0x3f800000u, 0x00800000u, 0},
        {0x7f7fffffu, 0x7f800000u, 0x7f800000u, ERANGE},
        {0xff7fffffu, 0xff800000u, 0xff800000u, ERANGE},
        {0x7f800000u, 0x00000000u, 0x7f7fffffu, 0},
        {0x3f800000u, 0x40000000u, 0x3f800001u, 0},
        {0x3f800000u, 0x3f800000u, 0x3f800000u, 0},
        {0x80000000u, 0x00000000u, 0x00000000u, 0},
        {0x7f800001u, 0x3f800000u, 0x7fc00001u, 0},
        {0x3f800000u, 0xffc00123u, 0xffc00123u, 0},
        {0x7fc00123u, 0xffc00456u, 0x7fc00123u, 0},
        {0xffc00456u, 0x7f800001u, 0xffc00456u, 0},
    };
    for (const auto& item : floatCases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(nextafterf_nid_postfix(std::bit_cast<float>(item.x), std::bit_cast<float>(item.y))) == item.expected);
        Require(errno == (item.expectedErrno != 0 ? item.expectedErrno : 1234));
    }
}

static void CheckLog1pReductionRounding() {
    const RestoreFloatingPointState saved;
    const unsigned savedCsr = _mm_getcsr();
    const struct {
        std::uint64_t input;
        std::uint64_t result[4];
    } cases[] = {
        {0x3fefffffffffffffull, {0x3fe62e42fefa39efull, 0x3fe62e42fefa39eeull, 0x3fe62e42fefa39f0ull, 0x3fe62e42fefa39eeull}},
    };
    const int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    double (APS5_VABI * volatile call)(double) = log1p_nid_postfix;
    for (unsigned mode = 0; mode != 4; ++mode) {
        for (unsigned denorm = 0; denorm != 4; ++denorm) {
            const unsigned control = 0x1f80u | (mode << 13u) | ((denorm & 1u) ? 0x40u : 0u) | ((denorm & 2u) ? 0x8000u : 0u);
            for (std::uint16_t sticky : {0u, 5u, 32u}) {
                for (const auto& item : cases) {
                    Require(std::fesetenv(FE_DFL_ENV) == 0 && std::fesetround(rounding[mode]) == 0);
                    Require(fesetexceptflag_nid_postfix(&sticky, 0x3f) == 0);
                    _mm_setcsr(control | sticky);
                    GuestFloatingPointEnvironment before;
                    Require(fegetenv_nid_postfix(&before) == 0 && (before.status & 0x3fu) == sticky);
                    errno = 1234;
                    const auto result = std::bit_cast<std::uint64_t>(call(std::bit_cast<double>(item.input)));
                    const int error = errno;
                    GuestFloatingPointEnvironment after;
                    Require(fegetenv_nid_postfix(&after) == 0);
                    if (result != item.result[mode] || after.mxcsr != (control | sticky | 0x20u) || (after.status & 0x3fu) != sticky || after.control != before.control || error != 1234) {
                        std::fprintf(stderr, "log1p reduction: input=%016llx mode=%u denorm=%u sticky=%u bits=%016llx csr=%x x87=%x errno=%d\n", static_cast<unsigned long long>(item.input), mode, denorm, sticky, static_cast<unsigned long long>(result), after.mxcsr, after.status, error);
                        Require(false);
                    }
                }
            }
        }
    }
    _mm_setcsr(savedCsr);
}

static void CheckLog1pConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t expected;
        int error;
    } cases[] = {
        {0x0000000000000000ull, 0x0000000000000000ull, 0}, {0x8000000000000000ull, 0x8000000000000000ull, 0},
        {0x3c8fffffffffffffull, 0x3c8fffffffffffffull, 0}, {0x3c90000000000000ull, 0x3c90000000000000ull, 0},
        {0x3e1fffffffffffffull, 0x3e1fffffff7fffffull, 0}, {0x3e20000000000000ull, 0x3e1fffffff800000ull, 0},
        {0xbe20000000000000ull, 0xbe20000000400000ull, 0}, {0x3fda8279ffffffffull, 0x3fd62e43471c5d9dull, 0},
        {0x3fda827a00000000ull, 0x3fd62e43471c5d9eull, 0}, {0xbfd2bec400000000ull, 0xbfd62e4420e1ff10ull, 0},
        {0xbfd2bec3ffffffffull, 0xbfd62e4420e1ff0full, 0}, {0x3ff0000000000000ull, 0x3fe62e42fefa39efull, 0},
        {0xbfe0000000000000ull, 0xbfe62e42fefa39efull, 0}, {0xbfefffffffffffffull, 0xc0425e4f7b2737faull, 0},
        {0xbff0000000000000ull, 0xfff0000000000000ull, 0}, {0xbff0000000000001ull, 0xfff8000000000000ull, EDOM},
        {0xc000000000000000ull, 0xfff8000000000000ull, EDOM}, {0x433fffffffffffffull, 0x40425e4f7b2737faull, 0},
        {0x4340000000000000ull, 0x40425e4f7b2737faull, 0}, {0x7fefffffffffffffull, 0x40862e42fefa39efull, 0},
        {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0}, {0xfff0000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull, 0}, {0xfff8000000000002ull, 0xfff8000000000002ull, EDOM},
        {0x3f0f5ab6d3865ccaull, 0x3f0f5a7962a0216cull, 0}, {0x3fe8683f0ace287cull, 0x3fe223b9ede79242ull, 0},
        {0x3f5f8cd247124706ull, 0x3f5f850e039f6187ull, 0}, {0x40298faede87074bull, 0x4004fc71ddb00cc0ull, 0},
        {0x404b621796f08648ull, 0x401015adbb851c70ull, 0}, {0x3f21ecf9339d7420ull, 0x3f21eca8e0601790ull, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(log1p_nid_postfix(std::bit_cast<double>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}

static void CheckTanhConsoleBits() {
    constexpr std::uint64_t cases[][2] = {
        {0x0000000000000000ull, 0x0000000000000000ull}, {0x8000000000000000ull, 0x8000000000000000ull},
        {0x3e2fffffffffffffull, 0x3e2fffffffffffffull}, {0x3e30000000000000ull, 0x3e30000000000000ull},
        {0xbe30000000000000ull, 0xbe30000000000000ull}, {0x3fefffffffffffffull, 0x3fe85efab514f394ull},
        {0x3ff0000000000000ull, 0x3fe85efab514f394ull}, {0xbff0000000000000ull, 0xbfe85efab514f394ull},
        {0x3fe0000000000000ull, 0x3fdd9353d7568af3ull}, {0x4035ffffffffffffull, 0x3ff0000000000000ull},
        {0x4036000000000000ull, 0x3ff0000000000000ull}, {0xc036000000000000ull, 0xbff0000000000000ull},
        {0x4049000000000000ull, 0x3ff0000000000000ull}, {0x7fefffffffffffffull, 0x3ff0000000000000ull},
        {0x7ff0000000000000ull, 0x3ff0000000000000ull}, {0xfff0000000000000ull, 0xbff0000000000000ull},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull}, {0xfff8000000000002ull, 0xfff8000000000002ull},
        {0x3f927ed0db8370b1ull, 0x3f927e4d1092a580ull}, {0x3f95d74e4cee78bfull, 0x3f95d67547d523a0ull},
        {0x3f18f1b062cb523cull, 0x3f18f1b06187faaeull}, {0x3f937129f25ae835ull, 0x3f937090dd8c9cb3ull},
        {0x3facb0d89f8aa91cull, 0x3faca92afe31a32bull}, {0x3f07f462f020acdeull, 0x3f07f462efd91530ull},
    };
    for (const auto& [input, expected] : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(tanh_nid_postfix(std::bit_cast<double>(input))) == expected && errno == 1234);
    }
}

static void CheckSinhMsunBits() {
    constexpr std::uint64_t cases[][2] = {
        {0x0000000000000000ull, 0x0000000000000000ull}, {0x8000000000000000ull, 0x8000000000000000ull},
        {0x3e2fffffffffffffull, 0x3e2fffffffffffffull}, {0x3e30000000000000ull, 0x3e30000000000000ull},
        {0xbe30000000000000ull, 0xbe30000000000000ull}, {0x3ff0000000000000ull, 0x3ff2cd9fc44eb982ull},
        {0xbff0000000000000ull, 0xbff2cd9fc44eb982ull}, {0x3fefffffffffffffull, 0x3ff2cd9fc44eb982ull},
        {0x4035ffffffffffffull, 0x41dab5adb9c435e5ull}, {0xc035ffffffffffffull, 0xc1dab5adb9c435e5ull},
        {0x0000000000000001ull, 0x0000000000000001ull}, {0x7ff0000000000000ull, 0x7ff0000000000000ull},
        {0xfff0000000000000ull, 0xfff0000000000000ull},
        {0xbfd6a0128184d680ull, 0xbfd719794d320780ull}, {0xbfbdff8696a49900ull, 0xbfbe111cd84473d7ull},
        {0xbfd6d8bb6b4dca00ull, 0xbfd755bf29c06d04ull}, {0xbfcd8f04fd096d80ull, 0xbfcdd2743062c130ull},
        {0xbfdaafb23b684980ull, 0xbfdb7764637ce2b1ull}, {0x4030fc47aee85be4ull, 0x4166b421a358e13dull},
        {0x3ff0ed5ed6534a20ull, 0x3ff444323b77d92aull}, {0x402e263f514d91a0ull, 0x413ae005c1e986f0ull},
        {0x402dc690717af4e8ull, 0x41364b45352a81bdull}, {0x403270a47f0a53e2ull, 0x41884ea3c3c84121ull},
        {0xc012535983b8e876ull, 0xc04868fc3820124dull}, {0xc0304bcc37b4b009ull, 0xc156ca0b8a37acd3ull},
        {0xc01a5966b21f1396ull, 0xc076ae9222cc12f7ull}, {0xc02ddcff626eb852ull, 0xc1374ae500e7533full},
        {0xc020ed9a3019cd6eull, 0xc0a2854d2aab8a5full},
        {0x4035dab76b89b207ull, 0x41d716f7bb9c87dbull}, {0x4035d187a12d7d23ull, 0x41d6469c55754089ull},
        {0x403527ff77fdabb1ull, 0x41c6f9a671b8ec60ull}, {0x4035deab000d3561ull, 0x41d772ea071259caull},
        {0xc035232f2cb69934ull, 0xc1c68c16c49344beull},
    };
    for (const auto& [input, expected] : cases) {
        const std::uint64_t result = std::bit_cast<std::uint64_t>(sinh_nid_postfix(std::bit_cast<double>(input)));
        if (result != expected) {
            std::fprintf(stderr, "Guest sinh failed for %016llx: got %016llx, expected %016llx\n", static_cast<unsigned long long>(input), static_cast<unsigned long long>(result), static_cast<unsigned long long>(expected));
            std::abort();
        }
    }
}

static void CheckSinhLargeArguments() {
    constexpr std::uint64_t cases[][2] = {
        {0x4036000000000000ull, 0x41dab5adb9c43600ull}, {0x4036000000000001ull, 0x41dab5adb9c4361aull},
        {0x4059000000000000ull, 0x48e3494a9b171bf5ull}, {0x4062c00000000000ull, 0x4d652cac29822593ull},
        {0x40862e41ffffffffull, 0x7fdffc045692fc9eull}, {0x40862e4200000000ull, 0x7fdffc045693009eull},
        {0x40862e4200000001ull, 0x7fdffc045693049cull}, {0x40862e42ffffffffull, 0x7fe000020b8c410bull},
        {0x4086330000000000ull, 0x7fecee0e3df7d1f2ull},
        {0x408633cdffffffffull, 0x7feffdc12c49df1bull}, {0x408633ce00000000ull, 0x7feffdc12c49e31bull},
        {0x408633ce8fb9e87dull, 0x7fefffffffbffd3cull}, {0x408633ce8fb9f87dull, 0x7feffffffffffd3bull},
        {0x408633ce8fb9f87eull, 0x7ff0000000000000ull}, {0x408633ce8fba087dull, 0x7ff0000000000000ull},
        {0x408633ceffffffffull, 0x7ff0000000000000ull}, {0x408633cf00000000ull, 0x7ff0000000000000ull},
        {0x7fefffffffffffffull, 0x7ff0000000000000ull},
    };
    for (const auto& [input, expected] : cases) {
        for (const std::uint64_t sign : {std::uint64_t{0}, std::uint64_t{1} << 63}) {
            const std::uint64_t result = std::bit_cast<std::uint64_t>(sinh_nid_postfix(std::bit_cast<double>(input | sign)));
            if (result != (expected | sign)) {
                std::fprintf(stderr, "Guest sinh failed for %016llx: got %016llx, expected %016llx\n", static_cast<unsigned long long>(input | sign), static_cast<unsigned long long>(result), static_cast<unsigned long long>(expected | sign));
                std::abort();
            }
        }
    }
}

static void CheckSinhOverflowErrno() {
    constexpr int sentinel = 1234;
    for (const std::uint64_t sign : {std::uint64_t{0}, std::uint64_t{1} << 63}) {
        for (const std::uint64_t input : {0x408633ce8fb9f87eull, 0x408633ceffffffffull, 0x408633cf00000000ull, 0x7fefffffffffffffull}) {
            errno = sentinel;
            const std::uint64_t result = std::bit_cast<std::uint64_t>(sinh_nid_postfix(std::bit_cast<double>(input | sign)));
            if (result != (0x7ff0000000000000ull | sign) || errno != ERANGE) {
                std::fprintf(stderr, "Guest sinh overflow failed for %016llx: got %016llx, errno %d\n", static_cast<unsigned long long>(input | sign), static_cast<unsigned long long>(result), errno);
                std::abort();
            }
        }
        for (const std::uint64_t input : {0x408633ce8fb9e87dull, 0x7ff0000000000000ull, 0x3ff0000000000000ull, 0ull}) {
            errno = sentinel;
            sinh_nid_postfix(std::bit_cast<double>(input | sign));
            if (errno != sentinel) {
                std::fprintf(stderr, "Guest sinh changed errno for %016llx: errno %d\n", static_cast<unsigned long long>(input | sign), errno);
                std::abort();
            }
        }
    }
}

static bool AsinhWithinUlps(std::uint64_t result, std::uint64_t expected, std::uint64_t ulps) {
    return ((result ^ expected) >> 63) == 0 && (result > expected ? result - expected : expected - result) <= ulps;
}

static void CheckAsinhMsunBits() {
    constexpr std::uint64_t cases[][2] = {
        {0x0000000000000000ull, 0x0000000000000000ull}, {0x0000000000000001ull, 0x0000000000000001ull},
        {0x000fffffffffffffull, 0x000fffffffffffffull}, {0x3c90000000000000ull, 0x3c90000000000000ull},
        {0x3e2ffffffffffffeull, 0x3e2ffffffffffffeull}, {0x3e2fffffffffffffull, 0x3e2fffffffffffffull},
        {0x3e30000000000000ull, 0x3e30000000000000ull}, {0x3e30000000000001ull, 0x3e30000000000001ull},
        {0x3fe0000000000000ull, 0x3fdecc2caec5160aull}, {0x3ff0000000000000ull, 0x3fec34366179d427ull},
        {0x3ffffffffffffffeull, 0x3ff719218313d086ull}, {0x3fffffffffffffffull, 0x3ff719218313d087ull},
        {0x4000000000000000ull, 0x3ff719218313d087ull}, {0x4000000000000001ull, 0x3ff719218313d088ull},
        {0x40000000ffffffffull, 0x3ff71922680cf8fbull},
        {0x40000000022b9b89ull, 0x3ff719218504c3dbull}, {0x400000003975b451ull, 0x3ff71921b67892afull},
        {0x41b0000027529ad0ull, 0x403419ecb987ee2bull}, {0x41b00000c4233f8eull, 0x403419ecc354f82full},
        {0x41b00000f8114bd4ull, 0x403419ecc693d8c6ull}, {0x3fc858aceb437920ull, 0x3fc833b16e1536cfull},
        {0x3fcfb2fb91be23b8ull, 0x3fcf623e1dc2a7a9ull}, {0x3fd3d86039728f38ull, 0x3fd38a4bb16cd986ull},
        {0x3fd4f018ee15f210ull, 0x3fd494d053c63f5aull}, {0x3fd604e5888b9750ull, 0x3fd59b3a3e84d0f4ull},
        {0x3fd7781dc03644bcull, 0x3fd6f902e56b239full}, {0x3fd93948915edbd0ull, 0x3fd89cd215ce473aull},
        {0x3fdbd5bf8a15f854ull, 0x3fdb0650596801feull}, {0x3fded53018738f74ull, 0x3fddbff057eac993ull},
        {0x3ff11a74b868ac6full, 0x3fedbcdc2899ca28ull}, {0x3ff3070681bd56f0ull, 0x3ff0251226fd5bb4ull},
        {0x3ff55fe87b9ca7c4ull, 0x3ff19a41c3590934ull},
    };
    for (const auto& [input, expected] : cases) {
        for (const std::uint64_t sign : {std::uint64_t{0}, std::uint64_t{1} << 63}) {
            const std::uint64_t result = std::bit_cast<std::uint64_t>(asinh_nid_postfix(std::bit_cast<double>(input | sign)));
            if (result != (expected | sign)) {
                std::fprintf(stderr, "Guest asinh failed for %016llx: got %016llx, expected %016llx\n", static_cast<unsigned long long>(input | sign), static_cast<unsigned long long>(result), static_cast<unsigned long long>(expected | sign));
                std::abort();
            }
        }
    }
}

static void CheckAsinhLargeArguments() {
    constexpr std::uint64_t cases[][2] = {
        {0x4000000100000000ull, 0x3ff71922680cf8fcull}, {0x4000000100000001ull, 0x3ff71922680cf8fdull},
        {0x4008000000000000ull, 0x3ffd185b507edc0eull}, {0x4024000000000000ull, 0x4007fc5c506d2bdbull},
        {0x408f400000000000ull, 0x401e67530a363e15ull}, {0x41affffffffffffeull, 0x403419ecb712c481ull},
        {0x41afffffffffffffull, 0x403419ecb712c481ull}, {0x41b0000000000000ull, 0x403419ecb712c481ull},
        {0x41b00000ffffffffull, 0x403419ecc712c401ull}, {0x41b0000100000000ull, 0x403419ecc712c400ull},
        {0x41b0000100000001ull, 0x403419ecc712c400ull}, {0x4202a05f20000000ull, 0x4037b810429a7c2aull},
        {0x54b249ad2594c37dull, 0x406cde73f84a4f2cull}, {0x7fefffffffffffffull, 0x408633ce8fb9f87dull},
    };
    for (const auto& [input, expected] : cases) {
        for (const std::uint64_t sign : {std::uint64_t{0}, std::uint64_t{1} << 63}) {
            const std::uint64_t result = std::bit_cast<std::uint64_t>(asinh_nid_postfix(std::bit_cast<double>(input | sign)));
            if (!AsinhWithinUlps(result, expected | sign, 4)) {
                std::fprintf(stderr, "Guest asinh failed for %016llx: got %016llx, expected %016llx\n", static_cast<unsigned long long>(input | sign), static_cast<unsigned long long>(result), static_cast<unsigned long long>(expected | sign));
                std::abort();
            }
        }
    }
    Require(asinh_nid_postfix(std::numeric_limits<double>::infinity()) == std::numeric_limits<double>::infinity());
    Require(asinh_nid_postfix(-std::numeric_limits<double>::infinity()) == -std::numeric_limits<double>::infinity());
    Require(std::isnan(asinh_nid_postfix(std::numeric_limits<double>::quiet_NaN())));
}

static void CheckRoundingNaNConsoleBits() {
    constexpr std::uint64_t cases[][2] = {
        {0x7ff0000000000001ull, 0x7ff8000000000001ull}, {0xfff4000000000123ull, 0xfffc000000000123ull}, {0x7ff8000000000456ull, 0x7ff8000000000456ull},
        {0x7ff0000000000000ull, 0x7ff0000000000000ull}, {0xfff0000000000000ull, 0xfff0000000000000ull},
    };
    constexpr std::uint32_t floatCases[][2] = {
        {0x7f800001u, 0x7fc00001u}, {0xffa00123u, 0xffe00123u}, {0x7fc00456u, 0x7fc00456u}, {0x7f800000u, 0x7f800000u}, {0xff800000u, 0xff800000u},
    };
    for (const auto function : {trunc_nid_postfix, ceil_nid_postfix, floor_nid_postfix, nearbyint_nid_postfix}) {
        for (const auto& [input, expected] : cases) {
            Require(std::bit_cast<std::uint64_t>(function(std::bit_cast<double>(input))) == expected);
        }
    }
    for (const auto function : {truncf_nid_postfix, ceilf_nid_postfix, floorf_nid_postfix, nearbyintf_nid_postfix}) {
        for (const auto& [input, expected] : floatCases) {
            Require(std::bit_cast<std::uint32_t>(function(std::bit_cast<float>(input))) == expected);
        }
    }
}

static bool AcoshWithinUlps(std::uint64_t result, std::uint64_t expected, std::uint64_t ulps) {
    return ((result ^ expected) >> 63) == 0 && (result > expected ? result - expected : expected - result) <= ulps;
}

static void CheckAcoshMsunBits() {
    constexpr std::uint64_t cases[][2] = {
        {0x3ff0000000000000ull, 0x0000000000000000ull}, {0x3ff0000000000001ull, 0x3e56a09e667f3bcdull},
        {0x3ff0000000000002ull, 0x3e5fffffffffffffull}, {0x3ff8000000000000ull, 0x3feecc2caec5160aull},
        {0x3fffffffffffffffull, 0x3ff5124271980434ull}, {0x4000000000000000ull, 0x3ff5124271980434ull},
        {0x4000000000000001ull, 0x3ff5124271980436ull}, {0x40000000ffffffffull, 0x3ff5124399326c3cull},
        {0x40000000fbde15b0ull, 0x3ff51243946cd958ull}, {0x400000000418a99eull, 0x3ff512427652e85bull},
        {0x4000000049cdc80bull, 0x3ff51242c6d0ac08ull}, {0x41affffe1875063dull, 0x403419eca7d66c3full},
        {0x41affffed8c77cb7ull, 0x403419ecadd9003cull}, {0x41affffe82caf2bbull, 0x403419ecab291bd0ull},
        {0x41afffffffffffffull, 0x403419ecb712c481ull}, {0x41b0000000000000ull, 0x403419ecb712c480ull},
        {0x41b00000fbde15b0ull, 0x403419ecc6d0a55full}, {0x41b0000027529ad0ull, 0x403419ecb987ee2aull},
        {0x41b00000271687b2ull, 0x403419ecb9842cf8ull}, {0x3ff06becd269ef68ull, 0x3fcd51cd72fe08a8ull},
        {0x3ff0a687f2435ebeull, 0x3fd2304f9f133c75ull}, {0x3ff0eb7905f7151dull, 0x3fd599403c5a8239ull},
        {0x3ff1161ccb04e92dull, 0x3fd773f6216285ceull}, {0x3ff16bc6d36377daull, 0x3fdac7072b54095cull},
        {0x3ff209220864e706ull, 0x3fdff38800c252f2ull}, {0x3ff713d9f1ce8636ull, 0x3fed163d290d3144ull},
        {0x3ff805f34a0230c9ull, 0x3feed6cf40d76ca6ull}, {0x3ff8b19d1d5f320aull, 0x3ff000fba85d5e4full},
        {0x3ff989c5a79473bfull, 0x3ff0b3aed39a99a3ull}, {0x3ffa1b81b29136c8ull, 0x3ff126bd6ee075c6ull},
        {0x3ffb4967a0d80962ull, 0x3ff208ddd2415adaull},
    };
    for (const auto& [input, expected] : cases) {
        const std::uint64_t result = std::bit_cast<std::uint64_t>(acosh_nid_postfix(std::bit_cast<double>(input)));
        if (result != expected) {
            std::fprintf(stderr, "Guest acosh failed for %016llx: got %016llx, expected %016llx\n", static_cast<unsigned long long>(input), static_cast<unsigned long long>(result), static_cast<unsigned long long>(expected));
            std::abort();
        }
    }
}

static void CheckAcoshLargeArguments() {
    constexpr std::uint64_t cases[][2] = {
        {0x4000000100000000ull, 0x3ff5124399326c3dull}, {0x4000000100000001ull, 0x3ff5124399326c3eull},
        {0x4008000000000000ull, 0x3ffc34366179d426ull}, {0x4024000000000000ull, 0x4007f21ed1ce05d4ull},
        {0x408f400000000000ull, 0x401e6752e8a84ed4ull}, {0x4202a05f20000000ull, 0x4037b810429a7c2aull},
        {0x54b249ad2594c37dull, 0x406cde73f84a4f2cull}, {0x7fefffffffffffffull, 0x408633ce8fb9f87dull},
    };
    for (const auto& [input, expected] : cases) {
        const std::uint64_t result = std::bit_cast<std::uint64_t>(acosh_nid_postfix(std::bit_cast<double>(input)));
        if (!AcoshWithinUlps(result, expected, 4)) {
            std::fprintf(stderr, "Guest acosh failed for %016llx: got %016llx, expected %016llx\n", static_cast<unsigned long long>(input), static_cast<unsigned long long>(result), static_cast<unsigned long long>(expected));
            std::abort();
        }
    }
}

static void CheckAcoshDomainErrno() {
    constexpr int sentinel = 1234;
    for (const std::uint64_t input : {0x3fe0000000000000ull, 0x3fefffffffffffffull, 0x0000000000000000ull, 0x8000000000000000ull, 0xbff0000000000000ull, 0xfff0000000000000ull, 0xffefffffffffffffull}) {
        errno = sentinel;
        const double result = acosh_nid_postfix(std::bit_cast<double>(input));
        if (!std::isnan(result) || errno != EDOM) {
            std::fprintf(stderr, "Guest acosh domain failed for %016llx: errno %d\n", static_cast<unsigned long long>(input), errno);
            std::abort();
        }
    }
    for (const std::uint64_t input : {0x3ff0000000000000ull, 0x4000000000000000ull, 0x7ff0000000000000ull, 0x7ff8000000000000ull, 0x7fefffffffffffffull}) {
        errno = sentinel;
        const double result = acosh_nid_postfix(std::bit_cast<double>(input));
        if (errno != sentinel || (input == 0x3ff0000000000000ull && std::bit_cast<std::uint64_t>(result) != 0) || (input == 0x7ff0000000000000ull && result != std::numeric_limits<double>::infinity()) || (input == 0x7ff8000000000000ull && !std::isnan(result))) {
            std::fprintf(stderr, "Guest acosh changed errno or result for %016llx: errno %d\n", static_cast<unsigned long long>(input), errno);
            std::abort();
        }
    }
}

static void CheckAcoshNaNInputs() {
    constexpr int sentinel = 1234;
    constexpr struct {
        std::uint64_t input;
        std::uint64_t expected;
        int error;
    } cases[] = {
        {0x7ff8000000000000ull, 0x7ff8000000000000ull, sentinel}, {0x7ff8000000000123ull, 0x7ff8000000000123ull, sentinel},
        {0x7ff0000000000001ull, 0x7ff8000000000001ull, sentinel}, {0x7ff4000000000000ull, 0x7ffc000000000000ull, sentinel},
        {0xfff8000000000000ull, 0xfff8000000000000ull, EDOM}, {0xfff8000000000123ull, 0xfff8000000000123ull, EDOM},
        {0xfff0000000000001ull, 0xfff8000000000001ull, EDOM}, {0xfff4000000000000ull, 0xfffc000000000000ull, EDOM},
    };
    for (const auto& item : cases) {
        errno = sentinel;
        const double result = acosh_nid_postfix(std::bit_cast<double>(item.input));
        if (std::bit_cast<std::uint64_t>(result) != item.expected || errno != item.error) {
            std::fprintf(stderr, "Guest acosh NaN failed for %016llx: got %016llx, expected %016llx, errno %d, expected %d\n", static_cast<unsigned long long>(item.input), static_cast<unsigned long long>(std::bit_cast<std::uint64_t>(result)), static_cast<unsigned long long>(item.expected), errno, item.error);
            std::abort();
        }
    }
}

template<typename T, typename UInt>
static void CheckNextafterEnvironment(T (APS5_VABI *next)(T, T), UInt sign, UInt one, UInt minimum, UInt maximum, UInt infinity) {
    const RestoreFloatingPointState saved;
    const auto savedControl = _mm_getcsr();
    const struct {
        UInt x, y, normalResult, dazResult;
        unsigned normalFlags, dazFlags;
        int normalError, dazError;
    } cases[] = {
        {0, one, 1, 0, 0x32, 0, 97, 97},
        {sign, sign | one, sign | 1, 0, 0x32, 0, 97, 97},
        {1, 0, 0, 0, 0x32, 0, ERANGE, 97},
        {1, one, 2, 2, 0x32, 0, ERANGE, 97},
        {sign | 1, sign | one, sign | 2, sign | 2, 0x32, 0, ERANGE, 97},
        {minimum, 0, minimum - 1, minimum - 1, 0x30, 0x30, ERANGE, ERANGE},
        {maximum, infinity, infinity, infinity, 0x28, 0x28, ERANGE, ERANGE},
        {1, 1, 1, 1, 0x02, 0, 97, 97},
        {one, one + 1, one + 1, one + 1, 0, 0, 97, 97},
    };
    for (unsigned denorm = 0; denorm != 4; ++denorm) {
        const unsigned control = 0x1f80u | ((denorm & 1u) ? 0x40u : 0u) | ((denorm & 2u) ? 0x8000u : 0u);
        const bool daz = (denorm & 1u) != 0;
        for (const auto& item : cases) {
            Require(std::fesetround(FE_TONEAREST) == 0);
            Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
            errno = 97;
            _mm_setcsr(control);
            const auto result = std::bit_cast<UInt>(next(std::bit_cast<T>(item.x), std::bit_cast<T>(item.y)));
            const auto flags = _mm_getcsr() & 0x3fu;
            const int exceptions = std::fetestexcept(FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW | FE_INEXACT);
            const int error = errno;
            const auto expectedFlags = daz ? item.dazFlags : item.normalFlags;
            Require(result == (daz ? item.dazResult : item.normalResult));
            Require(flags == expectedFlags);
            const int expectedExceptions = ((expectedFlags & 0x01u) ? FE_INVALID : 0) |
                                           ((expectedFlags & 0x04u) ? FE_DIVBYZERO : 0) |
                                           ((expectedFlags & 0x08u) ? FE_OVERFLOW : 0) |
                                           ((expectedFlags & 0x10u) ? FE_UNDERFLOW : 0) |
                                           ((expectedFlags & 0x20u) ? FE_INEXACT : 0);
            Require(exceptions == expectedExceptions);
            Require(error == (daz ? item.dazError : item.normalError));
        }
    }
    constexpr int rounding[] = {FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    for (const int mode : rounding) {
        Require(std::fesetround(mode) == 0);
        const unsigned control = (_mm_getcsr() & 0x6000u) | 0x1f80u;
        errno = 97;
        Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
        _mm_setcsr(control);
        Require(std::bit_cast<UInt>(next(std::bit_cast<T>(maximum), std::bit_cast<T>(infinity))) == (mode == FE_UPWARD ? infinity : maximum));
        Require((_mm_getcsr() & 0x3fu) == 0x28u);
        Require(errno == ERANGE);
        errno = 97;
        Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
        _mm_setcsr(control);
        Require(std::bit_cast<UInt>(next(std::bit_cast<T>(UInt{1}), std::bit_cast<T>(one))) == 2);
        Require((_mm_getcsr() & 0x3fu) == 0x32u);
        Require(errno == (mode == FE_UPWARD ? 97 : ERANGE));
    }
    _mm_setcsr(savedControl);
}

static void CheckExpm1ScalingRounding() {
    const RestoreFloatingPointState saved;
    const unsigned savedCsr = _mm_getcsr();
    const struct {
        std::uint64_t input;
        std::uint64_t result[4];
    } cases[] = {
        {0x407ff33f4d52628cull, {0x6e06c8c735268691ull, 0x6e06c8c73526868full, 0x6e06c8c735268691ull, 0x6e06c8c735268690ull}},
        {0x407eff5467ccdb38ull, {0x6ca6e270fe0a802eull, 0x6ca6e270fe0a802cull, 0x6ca6e270fe0a802eull, 0x6ca6e270fe0a802cull}},
    };
    const int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    double (APS5_VABI * volatile call)(double) = expm1_nid_postfix;
    for (unsigned mode = 0; mode != 4; ++mode) {
        for (unsigned denorm = 0; denorm != 4; ++denorm) {
            const unsigned control = 0x1f80u | (mode << 13u) | ((denorm & 1u) ? 0x40u : 0u) | ((denorm & 2u) ? 0x8000u : 0u);
            for (std::uint16_t sticky : {0u, 5u, 32u}) {
                for (const auto& item : cases) {
                    Require(std::fesetenv(FE_DFL_ENV) == 0 && std::fesetround(rounding[mode]) == 0);
                    Require(fesetexceptflag_nid_postfix(&sticky, 0x3f) == 0);
                    _mm_setcsr(control | sticky);
                    GuestFloatingPointEnvironment before;
                    Require(fegetenv_nid_postfix(&before) == 0 && (before.status & 0x3fu) == sticky);
                    errno = 1234;
                    const auto result = std::bit_cast<std::uint64_t>(call(std::bit_cast<double>(item.input)));
                    const int error = errno;
                    GuestFloatingPointEnvironment after;
                    Require(fegetenv_nid_postfix(&after) == 0);
                    if (result != item.result[mode] || after.mxcsr != (control | sticky | 0x20u) || (after.status & 0x3fu) != sticky || after.control != before.control || error != 1234) {
                        std::fprintf(stderr, "expm1 scaling: input=%016llx mode=%u denorm=%u sticky=%u bits=%016llx csr=%x x87=%x errno=%d\n", static_cast<unsigned long long>(item.input), mode, denorm, sticky, static_cast<unsigned long long>(result), after.mxcsr, after.status, error);
                        Require(false);
                    }
                }
            }
        }
    }
    _mm_setcsr(savedCsr);
}
static void CheckTanhSaturationEnvironment() {
    const RestoreFloatingPointState saved;
    const unsigned savedCsr = _mm_getcsr();
    const std::uint64_t inputs[] = {0x4036000000000000ull, 0x4036000000000001ull, 0x403c000000000000ull, 0x7fefffffffffffffull, 0x7ff0000000000000ull};
    const int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    double (APS5_VABI * volatile call)(double) = tanh_nid_postfix;
    for (unsigned mode = 0; mode != 4; ++mode) {
        for (unsigned denorm = 0; denorm != 4; ++denorm) {
            const unsigned control = 0x1f80u | (mode << 13u) | ((denorm & 1u) ? 0x40u : 0u) | ((denorm & 2u) ? 0x8000u : 0u);
            for (unsigned sticky : {0u, 5u, 32u}) {
                for (std::uint64_t sign : {0ull, 0x8000000000000000ull}) {
                    for (std::uint64_t magnitude : inputs) {
                        Require(std::fesetenv(FE_DFL_ENV) == 0 && std::fesetround(rounding[mode]) == 0);
                        errno = 1234;
                        _mm_setcsr(control | sticky);
                        const auto result = std::bit_cast<std::uint64_t>(call(std::bit_cast<double>(magnitude | sign)));
                        const unsigned csr = _mm_getcsr();
                        const int flags = std::fetestexcept(FE_ALL_EXCEPT);
                        const int error = errno;
                        const int expectedFlags = ((sticky & 1u) ? FE_INVALID : 0) | ((sticky & 4u) ? FE_DIVBYZERO : 0) | ((sticky & 32u) ? FE_INEXACT : 0);
                        if (result != (0x3ff0000000000000ull | sign) || csr != (control | sticky) || flags != expectedFlags || error != 1234) {
                            std::fprintf(stderr, "tanh saturation: input=%016llx mode=%u denorm=%u sticky=%u bits=%016llx csr=%x flags=%x errno=%d\n", static_cast<unsigned long long>(magnitude | sign), mode, denorm, sticky, static_cast<unsigned long long>(result), csr, flags, error);
                            Require(false);
                        }
                    }
                }
            }
        }
    }
    _mm_setcsr(savedCsr);
}
static void CheckAtanhDomainEnvironment() {
    const RestoreFloatingPointState saved;
    const unsigned savedCsr = _mm_getcsr();
    const struct {
        std::uint64_t input;
        std::uint64_t result;
        unsigned raised;
        int error;
    } cases[] = {
        {0x3ff0000000000000ull, 0x7ff0000000000000ull, 4u, ERANGE},
        {0xbff0000000000000ull, 0xfff0000000000000ull, 4u, ERANGE},
        {0x3ff0000000000001ull, 0xfff8000000000000ull, 1u, EDOM},
        {0xbff0000000000001ull, 0xfff8000000000000ull, 1u, EDOM},
        {0x4000000000000000ull, 0xfff8000000000000ull, 1u, EDOM},
        {0xc000000000000000ull, 0xfff8000000000000ull, 1u, EDOM},
        {0x7ff0000000000000ull, 0xfff8000000000000ull, 1u, EDOM},
        {0xfff0000000000000ull, 0xfff8000000000000ull, 1u, EDOM},
        {0x7ff8000000001234ull, 0x7ff8000000001234ull, 1u, EDOM},
        {0xfff8000000001234ull, 0xfff8000000001234ull, 1u, EDOM},
        {0x7ff0000000000001ull, 0x7ff8000000000001ull, 1u, EDOM},
        {0xfff0000000000001ull, 0xfff8000000000001ull, 1u, EDOM},
    };
    const int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    double (APS5_VABI * volatile call)(double) = atanh_nid_postfix;
    for (unsigned mode = 0; mode != 4; ++mode) {
        for (unsigned denorm = 0; denorm != 4; ++denorm) {
            const unsigned control = 0x1f80u | (mode << 13u) | ((denorm & 1u) ? 0x40u : 0u) | ((denorm & 2u) ? 0x8000u : 0u);
            for (std::uint16_t sticky : {0u, 5u, 32u}) {
                for (const auto& item : cases) {
                    Require(std::fesetenv(FE_DFL_ENV) == 0 && std::fesetround(rounding[mode]) == 0);
                    Require(fesetexceptflag_nid_postfix(&sticky, 0x3f) == 0);
                    _mm_setcsr(control | sticky);
                    GuestFloatingPointEnvironment before;
                    Require(fegetenv_nid_postfix(&before) == 0 && (before.status & 0x3fu) == sticky);
                    errno = 1234;
                    const auto result = std::bit_cast<std::uint64_t>(call(std::bit_cast<double>(item.input)));
                    const int error = errno;
                    GuestFloatingPointEnvironment after;
                    Require(fegetenv_nid_postfix(&after) == 0);
                    if (result != item.result || after.mxcsr != (control | sticky | item.raised) || (after.status & 0x3fu) != (sticky | item.raised) || after.control != before.control || error != item.error) {
                        std::fprintf(stderr, "atanh domain: input=%016llx mode=%u denorm=%u sticky=%u bits=%016llx csr=%x x87=%x errno=%d\n", static_cast<unsigned long long>(item.input), mode, denorm, sticky, static_cast<unsigned long long>(result), after.mxcsr, after.status, error);
                        Require(false);
                    }
                }
            }
        }
    }
    _mm_setcsr(savedCsr);
}

static void CheckAtanhConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t expected;
        int error;
    } cases[] = {
        {0x0000000000000000ull, 0x0000000000000000ull, 0}, {0x8000000000000000ull, 0x8000000000000000ull, 0},
        {0x3e2fffffffffffffull, 0x3e2fffffffffffffull, 0}, {0x3e30000000000000ull, 0x3e30000000000000ull, 0},
        {0xbe30000000000000ull, 0xbe30000000000000ull, 0}, {0x3fdfffffffffffffull, 0x3fe193ea7aad030aull, 0},
        {0x3fe0000000000000ull, 0x3fe193ea7aad030aull, 0}, {0xbfe0000000000000ull, 0xbfe193ea7aad030aull, 0},
        {0x3fefffffffffffffull, 0x4032b708872320e2ull, 0}, {0xbfefffffffffffffull, 0xc032b708872320e2ull, 0},
        {0x3ff0000000000000ull, 0x7ff0000000000000ull, ERANGE}, {0xbff0000000000000ull, 0xfff0000000000000ull, ERANGE},
        {0x3ff0000000000001ull, 0xfff8000000000000ull, EDOM}, {0xc000000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x7ff0000000000000ull, 0xfff8000000000000ull, EDOM}, {0xfff0000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull, EDOM}, {0xfff8000000000002ull, 0xfff8000000000002ull, EDOM},
        {0x3f03a67d5567227bull, 0x3f03a67d558ea76eull, 0}, {0x3faa28c4621dd8d7ull, 0x3faa2e9a77f5a83full, 0},
        {0x3f4742fce55398bbull, 0x3f4742fd26e249ceull, 0}, {0x3f2cf9c68a297d4aull, 0x3f2cf9c69214cc60ull, 0},
        {0x3fc796d8c6ddd135ull, 0x3fc7dca409c1ba11ull, 0}, {0x3f73b85b718bdc38ull, 0x3f73b8656ddda145ull, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(atanh_nid_postfix(std::bit_cast<double>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}
static void CheckAtanhEdgeFlags() {
    for (const double input : {2.0, -2.0, std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(), -std::numeric_limits<double>::quiet_NaN()}) {
        errno = 0;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::isnan(atanh_nid_postfix(input)) && errno == EDOM && std::fetestexcept(FE_INVALID) != 0);
    }
}

static void CheckHypotConsoleBits() {
    constexpr struct {
        std::uint64_t x;
        std::uint64_t y;
        std::uint64_t expected;
    } cases[] = {
        {0x4008000000000000ull, 0xc010000000000000ull, 0x4014000000000000ull},
        {0x0000000000000000ull, 0x8000000000000000ull, 0x0000000000000000ull},
        {0x3ff0000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull},
        {0x0000000000000001ull, 0x0000000000000001ull, 0x0000000000000001ull},
        {0x000fffffffffffffull, 0x0000000000000003ull, 0x000fffffffffffffull},
        {0x20b0000000000000ull, 0x20afffffffffffffull, 0x20b6a09e667f3bccull},
        {0x3ff0000000000000ull, 0x3c3fffffffffffffull, 0x3ff0000000000000ull},
        {0x3ff0000000000000ull, 0x3c40000000000001ull, 0x3ff0000000000000ull},
        {0x5f30000000000001ull, 0x5f30000000000000ull, 0x5f36a09e667f3bcdull},
        {0x7fe0000000000000ull, 0x7fe0000000000000ull, 0x7fe6a09e667f3bcdull},
        {0x7fe6a09e667f3bccull, 0x7fe6a09e667f3bccull, 0x7fefffffffffffffull},
        {0x7fe6a09e667f3bcdull, 0xffe6a09e667f3bcdull, 0x7ff0000000000000ull},
        {0x7fefffffffffffffull, 0x7c90000000000000ull, 0x7fefffffffffffffull},
        {0x7ff0000000000000ull, 0x7ff8000000000123ull, 0x7ff0000000000000ull},
        {0xfff8000000000123ull, 0xfff0000000000000ull, 0x7ff0000000000000ull},
        {0x7ff8000000000123ull, 0x3ff0000000000000ull, 0x7ff8000000000123ull},
        {0xfff8000000000002ull, 0x7ff8000000000001ull, 0x7ff8000000000002ull},
        {0x7ff8000000000001ull, 0xfff8000000000002ull, 0x7ff8000000000001ull},
        {0x3f3248d38a1f56f4ull, 0x3f99e5bdab7504d1ull, 0x3f99e624f1413604ull},
        {0xbf6255dae03360b5ull, 0xbf58dcd1c7ac8390ull, 0x3f6626fab3b5c07dull},
        {0x3fe8e3e3428b7d2eull, 0xbfb3d190ce6b97f0ull, 0x3fe9035eec2d0175ull},
        {0x3f01bebbf0557b6dull, 0x3fdbdb5984b3498cull, 0x3fdbdb59861d01f3ull},
        {0x40ab31016b06c517ull, 0x3f21950db8ad595cull, 0x40ab31016b06c51cull},
        {0x4093ddc11a2e2b93ull, 0xc0095f93495aa618ull, 0x4093ddc527348f7full},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(hypot_nid_postfix(std::bit_cast<double>(item.x), std::bit_cast<double>(item.y))) == item.expected && errno == 1234);
        Require(std::bit_cast<std::uint64_t>(hypot_nid_postfix(std::bit_cast<double>(item.y), std::bit_cast<double>(item.x))) == item.expected || std::isnan(std::bit_cast<double>(item.expected)));
    }
}
static void CheckFmodEdgeFlags() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double infinity = std::numeric_limits<double>::infinity();
    constexpr double one = 1.0;
    const std::pair<double, double> cases[] = {{0.0, nan}, {one, -nan}, {nan, one}, {-nan, 0.0}, {one, 0.0}, {infinity, one}, {-infinity, -2.0}};
    for (const auto& [x, y] : cases) {
        errno = 0;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::isnan(fmod_nid_postfix(x, y)) && errno == EDOM && std::fetestexcept(FE_INVALID) != 0);
        errno = 0;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::isnan(fmodf_nid_postfix(static_cast<float>(x), static_cast<float>(y))) && errno == EDOM && std::fetestexcept(FE_INVALID) != 0);
    }
}

static void CheckFmodConsoleBits() {
    constexpr struct {
        std::uint64_t x;
        std::uint64_t y;
        std::uint64_t expected;
        int expectedErrno;
    } cases[] = {
        {0x3ff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, EDOM},
        {0xbff0000000000000ull, 0x8000000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x7ff0000000000000ull, 0x4000000000000000ull, 0xfff8000000000000ull, EDOM},
        {0xfff0000000000000ull, 0x7ff0000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x7ff8000000000123ull, 0x4000000000000000ull, 0x7ff8000000000123ull, EDOM},
        {0xfff8000000000123ull, 0x0000000000000000ull, 0xfff8000000000123ull, EDOM},
        {0x3ff0000000000000ull, 0x7ff8000000000456ull, 0x7ff8000000000456ull, EDOM},
        {0x7ff8000000000123ull, 0xfff8000000000456ull, 0xfff8000000000456ull, EDOM},
        {0x7ff4000000000000ull, 0x4000000000000000ull, 0x7ffc000000000000ull, EDOM},
        {0x3ff0000000000000ull, 0x7ff4000000000000ull, 0x7ffc000000000000ull, EDOM},
        {0x7ff0000000000000ull, 0x7ff8000000000456ull, 0x7ff8000000000456ull, EDOM},
        {0x3ff0000000000000ull, 0x7ff0000000000000ull, 0x3ff0000000000000ull, 0},
        {0x4016000000000000ull, 0x4000000000000000ull, 0x3ff8000000000000ull, 0},
        {0x0000000000000000ull, 0x8000000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x0000000000000003ull, 0x0000000000000002ull, 0x0000000000000001ull, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(fmod_nid_postfix(std::bit_cast<double>(item.x), std::bit_cast<double>(item.y))) == item.expected);
        Require(errno == (item.expectedErrno != 0 ? item.expectedErrno : 1234));
    }
    constexpr struct {
        std::uint32_t x;
        std::uint32_t y;
        std::uint32_t expected;
        int expectedErrno;
    } floatCases[] = {
        {0x3f800000u, 0x00000000u, 0xffc00000u, EDOM},
        {0xbf800000u, 0x80000000u, 0xffc00000u, EDOM},
        {0x7f800000u, 0x40000000u, 0xffc00000u, EDOM},
        {0xff800000u, 0x7f800000u, 0xffc00000u, EDOM},
        {0x7fc00123u, 0x40000000u, 0x7fc00123u, EDOM},
        {0xffc00123u, 0x00000000u, 0xffc00123u, EDOM},
        {0x3f800000u, 0x7fc00456u, 0x7fc00456u, EDOM},
        {0x7fc00123u, 0xffc00456u, 0xffc00456u, EDOM},
        {0x7fa00000u, 0x40000000u, 0x7fe00000u, EDOM},
        {0x3f800000u, 0x7fa00000u, 0x7fe00000u, EDOM},
        {0x7f800000u, 0x7fc00456u, 0x7fc00456u, EDOM},
        {0x3f800000u, 0x7f800000u, 0x3f800000u, 0},
        {0x40b00000u, 0x40000000u, 0x3fc00000u, 0},
        {0x00000000u, 0x80000000u, 0xffc00000u, EDOM},
        {0x00000003u, 0x00000002u, 0x00000001u, 0},
    };
    for (const auto& item : floatCases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(fmodf_nid_postfix(std::bit_cast<float>(item.x), std::bit_cast<float>(item.y))) == item.expected);
        Require(errno == (item.expectedErrno != 0 ? item.expectedErrno : 1234));
    }
}
static void CheckHypotfConsoleBits() {
    constexpr struct {
        std::uint32_t x;
        std::uint32_t y;
        std::uint32_t expected;
    } cases[] = {
        {0x40400000u, 0xc0800000u, 0x40a00000u},
        {0x00000000u, 0x80000000u, 0x00000000u},
        {0x3f800000u, 0x00000000u, 0x3f800000u},
        {0x00000001u, 0x00000001u, 0x00000001u},
        {0x007fffffu, 0x00000003u, 0x007fffffu},
        {0x26800000u, 0x267fffffu, 0x26b504f3u},
        {0x3f800000u, 0x307fffffu, 0x3f800000u},
        {0x3f800000u, 0x30800001u, 0x3f800000u},
        {0x58800001u, 0x58800000u, 0x58b504f4u},
        {0x7f000000u, 0x7f000000u, 0x7f3504f3u},
        {0x7f3504f3u, 0x7f3504f3u, 0x7f7fffffu},
        {0x7f3504f4u, 0xff3504f4u, 0x7f800000u},
        {0x7f7fffffu, 0x73000000u, 0x7f7fffffu},
        {0x7f800000u, 0x7fc00123u, 0x7f800000u},
        {0xffc00123u, 0xff800000u, 0x7f800000u},
        {0x7fc00123u, 0x3f800000u, 0x7fc00123u},
        {0xffc00002u, 0x7fc00001u, 0x7fc00002u},
        {0x7fc00001u, 0xffc00002u, 0x7fc00001u},
        {0xbc059eb6u, 0x39413c60u, 0x3c05a772u},
        {0x3f700f06u, 0x452dc68bu, 0x452dc68bu},
        {0xb9b28c49u, 0xb9416ea5u, 0x39cb0f61u},
        {0x4056e15fu, 0x4379cdefu, 0x4379d3b5u},
        {0x3f750592u, 0x3a7fa6a3u, 0x3f75059bu},
        {0xc3a8012eu, 0x47264372u, 0x472644c5u},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(hypotf_nid_postfix(std::bit_cast<float>(item.x), std::bit_cast<float>(item.y))) == item.expected && errno == 1234);
        Require(std::bit_cast<std::uint32_t>(hypotf_nid_postfix(std::bit_cast<float>(item.y), std::bit_cast<float>(item.x))) == item.expected || std::isnan(std::bit_cast<float>(item.expected)));
    }
}
static void CheckTrigDomainFlags() {
    const RestoreFloatingPointState saved;
    const auto check = [](auto function, auto input, auto expected, bool domain, unsigned invalid) {
        asm volatile("fnclex");
        _mm_setcsr(0x1f84);
        errno = 37;
        const auto result = function(input);
        const auto mxcsr = _mm_getcsr() & 0x3f;
        const auto status = X87StatusWord() & 0x3f;
        Require(std::bit_cast<decltype(expected)>(result) == expected);
        Require(errno == (domain ? EDOM : 37));
        Require(mxcsr == (4u | invalid));
        Require(status == (domain ? 1 : 0));
    };
    const auto checkPair = [](auto function, auto input, auto expected) {
        decltype(input) sine, cosine;
        asm volatile("fnclex");
        _mm_setcsr(0x1f84);
        errno = 37;
        function(input, &sine, &cosine);
        Require(std::bit_cast<decltype(expected)>(sine) == expected);
        Require(std::bit_cast<decltype(expected)>(cosine) == expected);
        Require(errno == EDOM);
        Require((_mm_getcsr() & 0x3f) == 5);
        Require((X87StatusWord() & 0x3f) == 1);
    };
    checkPair(sincos_nid_postfix, std::numeric_limits<double>::infinity(), 0xfff8000000000000ull);
    checkPair(sincos_nid_postfix, std::bit_cast<double>(0x7ff0000000000042ull), 0x7ff8000000000042ull);
    checkPair(sincosf_nid_postfix, -std::numeric_limits<float>::infinity(), 0xffc00000u);
    for (auto function : {sin_nid_postfix, cos_nid_postfix, tan_nid_postfix}) {
        check(function, std::numeric_limits<double>::infinity(), 0xfff8000000000000ull, true, 1);
        check(function, -std::numeric_limits<double>::infinity(), 0xfff8000000000000ull, true, 1);
        check(function, std::bit_cast<double>(0x7ff0000000000001ull), 0x7ff8000000000001ull, true, 1);
        check(function, std::bit_cast<double>(0x7ff0000100000000ull), 0x7ff8000100000000ull, false, 1);
        check(function, std::bit_cast<double>(0x7ff8000000000001ull), 0x7ff8000000000001ull, false, 0);
    }
    for (auto function : {sinf_nid_postfix, cosf_nid_postfix, tanf_nid_postfix}) {
        check(function, std::numeric_limits<float>::infinity(), 0xffc00000u, true, 1);
        check(function, -std::numeric_limits<float>::infinity(), 0xffc00000u, true, 1);
        check(function, std::bit_cast<float>(0x7f800001u), 0x7fc00001u, false, 1);
        check(function, std::bit_cast<float>(0x7fc00001u), 0x7fc00001u, false, 0);
    }
}

static void CheckTrigConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t sine;
        std::uint64_t cosine;
        std::uint64_t tangent;
        int error;
    } cases[] = {
        {0x0000000000000000ull, 0x0000000000000000ull, 0x3ff0000000000000ull, 0x0000000000000000ull, 0},
        {0x8000000000000000ull, 0x8000000000000000ull, 0x3ff0000000000000ull, 0x8000000000000000ull, 0},
        {0x3e3fffffffffffffull, 0x3e3fffffffffffffull, 0x3ff0000000000000ull, 0x3e3fffffffffffffull, 0},
        {0x3fe921fb54442d18ull, 0x3fe6a09e667f3bccull, 0x3fe6a09e667f3bcdull, 0x3fefffffffffffffull, 0},
        {0x3ff921fb54442d18ull, 0x3ff0000000000000ull, 0x3c91a62633145c07ull, 0x434d02967c31cdb5ull, 0},
        {0x400921fb54442d18ull, 0x3ca1a62633145c07ull, 0xbff0000000000000ull, 0xbca1a62633145c07ull, 0},
        {0xc00921fb54442d18ull, 0xbca1a62633145c07ull, 0xbff0000000000000ull, 0x3ca1a62633145c07ull, 0},
        {0x401921fb54442d18ull, 0xbcb1a62633145c07ull, 0x3ff0000000000000ull, 0xbcb1a62633145c07ull, 0},
        {0x4012d97c7f3321d2ull, 0xbff0000000000000ull, 0xbcaa79394c9e8a0aull, 0x4333570efd768923ull, 0},
        {0x412e848000000000ull, 0xbfd6664b2568d867ull, 0x3fedf9df9906d32cull, 0xbfd7e9768ab734c0ull, 0},
        {0x4139000000000000ull, 0x3fd065dff07cc910ull, 0xbfeeee8b0ce93021ull, 0xbfd0f6d7d15bc5b1ull, 0},
        {0x7e37e43c8800759cull, 0xbfea2c16b010e385ull, 0xbfe2699022adc4c1ull, 0x3ff6be411f37ac77ull, 0},
        {0x7fefffffffffffffull, 0x3f7452fc98b34e97ull, 0xbfefffe62ecfab75ull, 0xbf74530cfe729484ull, 0},
        {0xffefffffffffffffull, 0xbf7452fc98b34e97ull, 0xbfefffe62ecfab75ull, 0x3f74530cfe729484ull, 0},
        {0x7ff0000000000000ull, 0xfff8000000000000ull, 0xfff8000000000000ull, 0xfff8000000000000ull, EDOM},
        {0xfff0000000000000ull, 0xfff8000000000000ull, 0xfff8000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x7ff0000054442d18ull, 0x7ff8000054442d18ull, 0x7ff8000054442d18ull, 0x7ff8000054442d18ull, EDOM},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull, 0x7ff8000000000001ull, 0x7ff8000000000001ull, 0},
        {0x3fdada3603b109ebull, 0x3fda124ac129e754ull, 0x3fed397712faa550ull, 0x3fdc8c2adf939d0aull, 0},
        {0xbfba382e79c9f161ull, 0xbfba2c73e99f121cull, 0x3fefd51240491c33ull, 0xbfba4fc011ff9a31ull, 0},
        {0x4079ab389c31a606ull, 0x3fe7fbf5be09b71cull, 0xbfe52f138550db6full, 0xbff21d74a8b63e76ull, 0},
        {0xbfd6066a236944ecull, 0xbfd597c69592a402ull, 0x3fee1faa6b709b8bull, 0xbfd6f0152b51d55cull, 0},
        {0xbfcdf9356ad39d8full, 0xbfcdb34648619610ull, 0x3fef206c15f26ee6ull, 0xbfce889b662f705full, 0},
        {0x40557a01c7c97d05ull, 0xbfec45eb63779e2eull, 0xbfddf9b1098520ebull, 0x3ffe2ecb59bfb87eull, 0},
    };
    for (const auto& item : cases) {
        const double x = std::bit_cast<double>(item.input);
        const int expected = item.error != 0 ? item.error : 1234;
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(sin_nid_postfix(x)) == item.sine && errno == expected);
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(cos_nid_postfix(x)) == item.cosine && errno == expected);
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(tan_nid_postfix(x)) == item.tangent && errno == expected);
    }
}




static void CheckLog2EdgeFlags() {
    for (const double input : {-1.0, -std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::quiet_NaN()}) {
        errno = 0;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::isnan(log2_nid_postfix(input)) && errno == EDOM && std::fetestexcept(FE_INVALID) != 0);
    }
    for (const double input : {0.0, -0.0}) {
        errno = 1234;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(log2_nid_postfix(input) == -std::numeric_limits<double>::infinity() && errno == 1234 && std::fetestexcept(FE_DIVBYZERO) == 0);
    }
}
static void CheckLog2ConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t expected;
        int error;
    } cases[] = {
        {0x0000000000000000ull, 0xfff0000000000000ull, 0}, {0x8000000000000000ull, 0xfff0000000000000ull, 0},
        {0x0000000000000001ull, 0xc090c80000000000ull, 0}, {0x8000000000000001ull, 0xfff8000000000000ull, EDOM},
        {0x000fffffffffffffull, 0xc08ff00000000000ull, 0}, {0x0010000000000000ull, 0xc08ff00000000000ull, 0},
        {0x3ff0000000000000ull, 0x0000000000000000ull, 0}, {0x3fefffffffffffffull, 0xbca71547652b82feull, 0},
        {0x3ff0000000000001ull, 0x3cb71547652b82fdull, 0}, {0x3ff00000fffffffeull, 0x3eb71546ac5324fbull, 0},
        {0x3ff6a09e00000000ull, 0x3fdffffe5dc146d0ull, 0}, {0x4024000000000000ull, 0x400a934f0979a371ull, 0},
        {0x4020000000000000ull, 0x4008000000000000ull, 0}, {0x3fd0000000000000ull, 0xc000000000000000ull, 0},
        {0x7fefffffffffffffull, 0x4090000000000000ull, 0}, {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0},
        {0xbff0000000000000ull, 0xfff8000000000000ull, EDOM}, {0xfff0000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull, 0}, {0xfff8000000000002ull, 0xfff8000000000002ull, EDOM},
        {0x3f3738a98e70dc5cull, 0xc026ecdca3e646fcull, 0}, {0x3ff6e68ed8bdd52full, 0x3fe08dd74b2b1990ull, 0},
        {0x3f2b147b0942849aull, 0xc0287b4fe8effe10ull, 0}, {0x3fe318aee27b543aull, 0xbfe7d5278168f30eull, 0},
        {0x3fbdbeed4cb253bcull, 0xc008d7d45ccba59eull, 0}, {0x3fece143fc9534f6ull, 0xbfc2f1cb5ae7bbf1ull, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(log2_nid_postfix(std::bit_cast<double>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}


static void CheckAsinl() {
    const struct { std::uint64_t inputMantissa; std::uint16_t inputSignExponent; std::uint64_t outputMantissa; std::uint16_t outputSignExponent; } cases[] = {
        {0, 0x0000, 0, 0x0000}, {0, 0x8000, 0, 0x8000},
        {0x8000000000000000ull, 0x3fd7, 0x8000000000000000ull, 0x3fd7}, {0x8000000000000000ull, 0xbfd7, 0x8000000000000000ull, 0xbfd7},
        {0x8000000000000000ull, 0x3ffd, 0x815f4e705c3e68f3ull, 0x3ffd}, {0x8000000000000000ull, 0xbffd, 0x815f4e705c3e68f3ull, 0xbffd},
        {0xcccccccccccccccdull, 0x3ffb, 0xcd2493b01bc41e02ull, 0x3ffb},
        {0x8000000000000000ull, 0x3ffe, 0x860a91c16b9b2c23ull, 0x3ffe}, {0x8000000000000000ull, 0xbffe, 0x860a91c16b9b2c23ull, 0xbffe},
        {0xc000000000000000ull, 0xbffe, 0xd91a98ae3406e041ull, 0xbffe}, {0xe666666666666666ull, 0x3ffe, 0x8f549b82fd0b8fa3ull, 0x3fff},
        {0xf333333333333333ull, 0x3ffe, 0xa06a08acf9a04f78ull, 0x3fff}, {0xfd70a3d70a3d70a4ull, 0xbffe, 0xb6f1e3799ea8ecc3ull, 0xbfff},
        {0xffffffffffffffffull, 0x3ffe, 0xc90fdaa16c63cf01ull, 0x3fff},
        {0x8000000000000000ull, 0x3fff, 0xc90fdaa22168c235ull, 0x3fff}, {0x8000000000000000ull, 0xbfff, 0xc90fdaa22168c235ull, 0xbfff},
    };
    for (const auto& test : cases) {
        *__error_nid_postfix() = 12345;
        const long double result = asinl_nid_postfix(MakeExtended(test.inputMantissa, test.inputSignExponent));
        if (!ExtendedBits(result, test.outputMantissa, test.outputSignExponent) || *__error_nid_postfix() != 12345) {
            std::fprintf(stderr, "Guest asinl failed for %016llx:%04x\n", static_cast<unsigned long long>(test.inputMantissa), test.inputSignExponent);
            std::abort();
        }
    }
    Require(std::fabs(asinl_nid_postfix(0.5L) - 0.523598775598298873077107230547L) <= 0x1p-64L);
    const long double domainErrors[] = {
        1.5L, -2.0L, MakeExtended(0x8000000000000001ull, 0x3fff), MakeExtended(0x8000000000000001ull, 0xbfff),
        std::numeric_limits<long double>::max(), std::numeric_limits<long double>::infinity(), -std::numeric_limits<long double>::infinity(),
        std::numeric_limits<long double>::quiet_NaN(),
    };
    for (const long double input : domainErrors) {
        std::feclearexcept(FE_ALL_EXCEPT);
        *__error_nid_postfix() = 0;
        Require(std::isnan(asinl_nid_postfix(input)) && *__error_nid_postfix() == EDOM && std::fetestexcept(FE_INVALID) != 0);
    }
    *__error_nid_postfix() = 0;
}

static bool ExtendedBitsAt53Bits(long double (APS5_VABI* function)(long double), std::uint64_t inputMantissa, std::uint16_t inputSignExponent,
                                 std::uint64_t outputMantissa, std::uint16_t outputSignExponent) {
    const long double input = MakeExtended(inputMantissa, inputSignExponent);
    const std::uint16_t saved = X87ControlWord();
    const auto control = static_cast<std::uint16_t>((saved & ~0x0300u) | 0x0200u);
    asm volatile("fldcw %0" : : "m"(control) : "memory");
    const long double result = function(input);
    const std::uint16_t after = X87ControlWord();
    asm volatile("fldcw %0" : : "m"(saved) : "memory");
    return after == control && ExtendedBits(result, outputMantissa, outputSignExponent);
}

static void CheckAcosl() {
    const struct { std::uint64_t inputMantissa; std::uint16_t inputSignExponent; std::uint64_t outputMantissa; std::uint16_t outputSignExponent; } cases[] = {
        {0, 0x0000, 0xc90fdaa22168c235ull, 0x3fff}, {0, 0x8000, 0xc90fdaa22168c235ull, 0x3fff},
        {0x8000000000000000ull, 0x3fbd, 0xc90fdaa22168c235ull, 0x3fff}, {0x8000000000000000ull, 0x3fbe, 0xc90fdaa22168c235ull, 0x3fff},
        {0x8000000000000000ull, 0xbfbe, 0xc90fdaa22168c235ull, 0x3fff},
        {0x8000000000000000ull, 0x3ffd, 0xa8b807060a5927f8ull, 0x3fff}, {0x8000000000000000ull, 0xbffd, 0xe967ae3e38785c72ull, 0x3fff},
        {0xcccccccccccccccdull, 0x3ffb, 0xbc3d91671fac8055ull, 0x3fff},
        {0x8000000000000000ull, 0x3ffe, 0x860a91c16b9b2c23ull, 0x3fff}, {0x8000000000000000ull, 0xbffe, 0x860a91c16b9b2c23ull, 0x4000},
        {0xc000000000000000ull, 0x3ffe, 0xb9051c960ecaa429ull, 0x3ffe}, {0xc000000000000000ull, 0xbffe, 0x9ace937c9db6192bull, 0x4000},
        {0xe666666666666666ull, 0x3ffe, 0xe6ecfc7c9174ca46ull, 0x3ffd}, {0xfd70a3d70a3d70a4ull, 0xbffe, 0xc000df0de008d77cull, 0x4000},
        {0xffffffffffffffffull, 0x3ffe, 0xb504f333f9de6484ull, 0x3fdf}, {0xffffffffffffffffull, 0xbffe, 0xc90fdaa1c6e6489bull, 0x4000},
        {0x8000000000000000ull, 0x3fff, 0, 0x0000}, {0x8000000000000000ull, 0xbfff, 0xc90fdaa22168c235ull, 0x4000},
        {0xc1d51c773e6f53e1ull, 0x3ffd, 0x975d54d5f258ea8aull, 0x3fff}, {0xcdd3484f06240dc9ull, 0xbffe, 0xa04e976af0cf72f5ull, 0x4000},
        {0xaabe336043197207ull, 0x3ffd, 0x9d8ae5f7320d25aaull, 0x3fff}, {0x848f5ad972ed8af4ull, 0x3ffe, 0x83647f790cc185e8ull, 0x3fff},
    };
    for (const auto& test : cases) {
        *__error_nid_postfix() = 12345;
        const long double result = acosl_nid_postfix(MakeExtended(test.inputMantissa, test.inputSignExponent));
        if (!ExtendedBits(result, test.outputMantissa, test.outputSignExponent) || *__error_nid_postfix() != 12345) {
            std::fprintf(stderr, "Guest acosl failed for %016llx:%04x\n", static_cast<unsigned long long>(test.inputMantissa), test.inputSignExponent);
            std::abort();
        }
    }
    const long double domainErrors[] = {
        1.5L, -2.0L, MakeExtended(0x8000000000000001ull, 0x3fff), MakeExtended(0x8000000000000001ull, 0xbfff),
        std::numeric_limits<long double>::max(), std::numeric_limits<long double>::infinity(), -std::numeric_limits<long double>::infinity(),
        std::numeric_limits<long double>::quiet_NaN(),
    };
    for (const long double input : domainErrors) {
        std::feclearexcept(FE_ALL_EXCEPT);
        *__error_nid_postfix() = 0;
        Require(std::isnan(acosl_nid_postfix(input)) && *__error_nid_postfix() == EDOM && std::fetestexcept(FE_INVALID) != 0);
    }
    const int rounding = std::fegetround();
    std::fesetround(FE_DOWNWARD);
    const long double downward[] = {acosl_nid_postfix(MakeExtended(0xa6f97bbf48a499f5ull, 0xbffe)), acosl_nid_postfix(-0.75L), acosl_nid_postfix(-1.0L)};
    std::fesetround(rounding);
    Require(ExtendedBits(downward[0], 0x9201704b764da194ull, 0x4000) && ExtendedBits(downward[1], 0x9ace937c9db6192aull, 0x4000) && ExtendedBits(downward[2], 0xc90fdaa22168c234ull, 0x4000));
    *__error_nid_postfix() = 0;
    const struct { std::uint64_t inputMantissa; std::uint16_t inputSignExponent; std::uint64_t outputMantissa; std::uint16_t outputSignExponent; } at53Bits[] = {
        {0x8000000000000000ull, 0x3fbd, 0xc90fdaa22168c000ull, 0x3fff}, {0x8000000000000000ull, 0x3ffd, 0xa8b807060a592800ull, 0x3fff},
        {0x8000000000000000ull, 0xbffd, 0xe967ae3e38786000ull, 0x3fff}, {0xc000000000000000ull, 0x3ffe, 0xb9051c960ecaa800ull, 0x3ffe},
        {0xc000000000000000ull, 0xbffe, 0x9ace937c9db61800ull, 0x4000}, {0x8000000000000000ull, 0xbfff, 0xc90fdaa22168c000ull, 0x4000},
    };
    for (const auto& test : at53Bits) {
        if (!ExtendedBitsAt53Bits(acosl_nid_postfix, test.inputMantissa, test.inputSignExponent, test.outputMantissa, test.outputSignExponent)) {
            std::fprintf(stderr, "Guest acosl at 53 bits failed for %016llx:%04x\n", static_cast<unsigned long long>(test.inputMantissa), test.inputSignExponent);
            std::abort();
        }
    }
}

static void CheckAtanl() {
    const struct { std::uint64_t inputMantissa; std::uint16_t inputSignExponent; std::uint64_t outputMantissa; std::uint16_t outputSignExponent; } cases[] = {
        {0, 0x0000, 0, 0x0000}, {0, 0x8000, 0, 0x8000},
        {0x8000000000000000ull, 0x3fde, 0x8000000000000000ull, 0x3fde}, {0x8000000000000000ull, 0x3fdf, 0x8000000000000000ull, 0x3fdf},
        {0x8000000000000000ull, 0x3ffc, 0xfeadd4d5617b6e33ull, 0x3ffb}, {0xcccccccccccccccdull, 0x3ffb, 0xcc1f1417166261d7ull, 0x3ffb},
        {0x8000000000000000ull, 0x3ffd, 0xfadbafc96406eb15ull, 0x3ffc}, {0x8000000000000000ull, 0xbffd, 0xfadbafc96406eb15ull, 0xbffc},
        {0xe000000000000000ull, 0x3ffd, 0xd327761e611fe5b6ull, 0x3ffd}, {0xb000000000000000ull, 0x3ffe, 0x9a2f80e671bdda20ull, 0x3ffe},
        {0x8000000000000000ull, 0x3ffe, 0xed63382b0dda7b45ull, 0x3ffd}, {0x8000000000000000ull, 0xbffe, 0xed63382b0dda7b45ull, 0xbffd},
        {0xc000000000000000ull, 0x3ffe, 0xa4bc7d1934f70924ull, 0x3ffe}, {0xe666666666666666ull, 0x3ffe, 0xbb99c540301df2f0ull, 0x3ffe},
        {0xfd70a3d70a3d70a4ull, 0xbffe, 0xc7c687b990a33ac9ull, 0xbffe}, {0xffffffffffffffffull, 0x3ffe, 0xc90fdaa22168c234ull, 0x3ffe},
        {0x9800000000000000ull, 0xbfff, 0xdef3876a1cff365dull, 0xbffe}, {0x9c00000000000000ull, 0x4000, 0x973ab94419d2a08cull, 0x3fff},
        {0x8000000000000000ull, 0xc03f, 0xc90fdaa22168c234ull, 0xbfff}, {0x8000000000000000ull, 0x4040, 0xc90fdaa22168c235ull, 0x3fff},
        {0x8000000000000000ull, 0x7fff, 0xc90fdaa22168c235ull, 0x3fff}, {0x8000000000000000ull, 0xffff, 0xc90fdaa22168c235ull, 0xbfff},
        {0xc000000000000000ull, 0x7fff, 0xc000000000000000ull, 0x7fff},
        {0xcefbbcebcab6d1feull, 0x3ffe, 0xae0f39209d8d55b0ull, 0x3ffe}, {0xcdd3484f06240dc9ull, 0xc000, 0xa2796a67b776da3aull, 0xbfff},
        {0xaabe336043197207ull, 0x3ffd, 0xa4ce1189200a69d9ull, 0x3ffd}, {0xef160152f75d188cull, 0x3fff, 0x8a24f59a3321c1eeull, 0x3fff},
    };
    for (const auto& test : cases) {
        *__error_nid_postfix() = 12345;
        const long double result = atanl_nid_postfix(MakeExtended(test.inputMantissa, test.inputSignExponent));
        if (!ExtendedBits(result, test.outputMantissa, test.outputSignExponent) || *__error_nid_postfix() != 12345) {
            std::fprintf(stderr, "Guest atanl failed for %016llx:%04x\n", static_cast<unsigned long long>(test.inputMantissa), test.inputSignExponent);
            std::abort();
        }
    }
    *__error_nid_postfix() = 0;
    const struct { std::uint64_t inputMantissa; std::uint16_t inputSignExponent; std::uint64_t outputMantissa; std::uint16_t outputSignExponent; } at53Bits[] = {
        {0x8000000000000000ull, 0x3ffd, 0xfadbafc96406e800ull, 0x3ffc}, {0x8000000000000000ull, 0x3ffe, 0xed63382b0dda7800ull, 0x3ffd},
        {0xc000000000000000ull, 0x3ffe, 0xa4bc7d1934f70800ull, 0x3ffe}, {0xfd70a3d70a3d70a4ull, 0xbffe, 0xc7c687b990a33800ull, 0xbffe},
        {0x9800000000000000ull, 0xbfff, 0xdef3876a1cff3800ull, 0xbffe}, {0x9c00000000000000ull, 0x4000, 0x973ab94419d2a000ull, 0x3fff},
        {0x8000000000000000ull, 0x4040, 0xc90fdaa22168c000ull, 0x3fff}, {0x8000000000000000ull, 0xc040, 0xc90fdaa22168c000ull, 0xbfff},
        {0x8000000000000000ull, 0xffff, 0xc90fdaa22168c000ull, 0xbfff},
    };
    for (const auto& test : at53Bits) {
        if (!ExtendedBitsAt53Bits(atanl_nid_postfix, test.inputMantissa, test.inputSignExponent, test.outputMantissa, test.outputSignExponent)) {
            std::fprintf(stderr, "Guest atanl at 53 bits failed for %016llx:%04x\n", static_cast<unsigned long long>(test.inputMantissa), test.inputSignExponent);
            std::abort();
        }
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(ExtendedBitsAt53Bits(atanl_nid_postfix, 0, 0x0000, 0, 0x0000) && std::fetestexcept(FE_INEXACT) == 0);
}

static bool Atan2lBitsAt53Bits(long double y, long double x, std::uint64_t mantissa, std::uint16_t signExponent) {
    const std::uint16_t saved = X87ControlWord();
    const auto control = static_cast<std::uint16_t>((saved & ~0x0300u) | 0x0200u);
    asm volatile("fldcw %0" : : "m"(control) : "memory");
    const long double result = atan2l_nid_postfix(y, x);
    const std::uint16_t after = X87ControlWord();
    asm volatile("fldcw %0" : : "m"(saved) : "memory");
    return after == control && ExtendedBits(result, mantissa, signExponent);
}

static void CheckAtan2l() {
    const long double infinity = std::numeric_limits<long double>::infinity();
    const long double nan = std::numeric_limits<long double>::quiet_NaN();
    const struct { long double y; long double x; std::uint64_t mantissa; std::uint16_t signExponent; } cases[] = {
        {0.0L, 1.0L, 0, 0x0000}, {-0.0L, 1.0L, 0, 0x8000}, {0.0L, 2.0L, 0, 0x0000}, {-0.0L, 2.0L, 0, 0x8000},
        {0.0L, 0.0L, 0, 0x0000}, {-0.0L, 0.0L, 0, 0x8000},
        {0.0L, -2.0L, 0xc90fdaa22168c235ull, 0x4000}, {-0.0L, -2.0L, 0xc90fdaa22168c235ull, 0xc000},
        {0.0L, -0.0L, 0xc90fdaa22168c235ull, 0x4000}, {-0.0L, -0.0L, 0xc90fdaa22168c235ull, 0xc000},
        {2.0L, 0.0L, 0xc90fdaa22168c235ull, 0x3fff}, {-2.0L, 0.0L, 0xc90fdaa22168c235ull, 0xbfff},
        {2.0L, -0.0L, 0xc90fdaa22168c235ull, 0x3fff}, {-2.0L, -0.0L, 0xc90fdaa22168c235ull, 0xbfff},
        {infinity, 2.0L, 0xc90fdaa22168c235ull, 0x3fff}, {-infinity, 2.0L, 0xc90fdaa22168c235ull, 0xbfff},
        {infinity, -2.0L, 0xc90fdaa22168c235ull, 0x3fff}, {-infinity, -2.0L, 0xc90fdaa22168c235ull, 0xbfff},
        {infinity, 1.0L, 0xc90fdaa22168c235ull, 0x3fff}, {-infinity, 1.0L, 0xc90fdaa22168c235ull, 0xbfff},
        {infinity, infinity, 0xc90fdaa22168c235ull, 0x3ffe}, {-infinity, infinity, 0xc90fdaa22168c235ull, 0xbffe},
        {infinity, -infinity, 0x96cbe3f9990e91a8ull, 0x4000}, {-infinity, -infinity, 0x96cbe3f9990e91a8ull, 0xc000},
        {2.0L, infinity, 0, 0x0000}, {-2.0L, infinity, 0, 0x8000},
        {2.0L, -infinity, 0xc90fdaa22168c235ull, 0x4000}, {-2.0L, -infinity, 0xc90fdaa22168c235ull, 0xc000},
        {0.0L, infinity, 0, 0x0000}, {-0.0L, infinity, 0, 0x8000},
        {0.5L, 1.0L, 0xed63382b0dda7b45ull, 0x3ffd}, {-0.5L, 1.0L, 0xed63382b0dda7b45ull, 0xbffd},
        {1.0L, 2.0L, 0xed63382b0dda7b45ull, 0x3ffd}, {-1.0L, 2.0L, 0xed63382b0dda7b45ull, 0xbffd},
        {1.0L, -2.0L, 0xab63739cbfad72ccull, 0x4000}, {-1.0L, -2.0L, 0xab63739cbfad72ccull, 0xc000},
        {3.0L, 4.0L, 0xa4bc7d1934f70924ull, 0x3ffe}, {-3.0L, 4.0L, 0xa4bc7d1934f70924ull, 0xbffe},
        {3.0L, -4.0L, 0x9fe0bb5bd42affecull, 0x4000}, {-3.0L, -4.0L, 0x9fe0bb5bd42affecull, 0xc000},
        {1.0L, -10.0L, 0xc2aee20168b5af26ull, 0x4000},
        {1.0L, 14.0L, 0x9209a5e9b53c23ccull, 0x3ffb}, {1.0L, 18.0L, 0xe35266901da5dbb0ull, 0x3ffa},
        {-43.0L, 10.0L, 0xabd079e5a0d6b46eull, 0xbfff}, {-42.0L, 8.0L, 0xb0f83635495c46b8ull, 0xbfff},
        {1.0L, -37.0L, 0xc75526a7bc208db6ull, 0x4000}, {1.0L, -28.0L, 0xc6c6f5b3c45bcf19ull, 0x4000},
        {-44.0L, -7.0L, 0xdd419eba488e212eull, 0xbfff}, {-44.0L, -6.0L, 0xda68d37fc3e36443ull, 0xbfff},
        {0x1p67L, 2.0L, 0xc90fdaa22168c235ull, 0x3fff}, {0x1p68L, 2.0L, 0xc90fdaa22168c235ull, 0x3fff},
        {-0x1p67L, 2.0L, 0xc90fdaa22168c235ull, 0xbfff}, {-0x1p68L, 2.0L, 0xc90fdaa22168c235ull, 0xbfff},
        {0x1p67L, -2.0L, 0xc90fdaa22168c235ull, 0x3fff}, {0x1p68L, -2.0L, 0xc90fdaa22168c235ull, 0x3fff},
        {-0x1p67L, -2.0L, 0xc90fdaa22168c235ull, 0xbfff}, {-0x1p68L, -2.0L, 0xc90fdaa22168c235ull, 0xbfff},
        {1.0L, -0x1p66L, 0xc90fdaa22168c235ull, 0x4000}, {1.0L, -0x1p67L, 0xc90fdaa22168c235ull, 0x4000},
        {-1.0L, -0x1p66L, 0xc90fdaa22168c235ull, 0xc000}, {-1.0L, -0x1p67L, 0xc90fdaa22168c235ull, 0xc000},
        {1.0L, 0x1p66L, 0x8000000000000000ull, 0x3fbd}, {1.0L, 0x1p67L, 0x8000000000000000ull, 0x3fbc},
        {0x1p-16445L, 1.5L, 0x0000000000000001ull, 0x0000}, {0x1p-16445L, -1.5L, 0xc90fdaa22168c235ull, 0x4000},
        {-0x1p-16445L, 3.0L, 0, 0x8000}, {0x1p-16440L, 3.0L, 0x000000000000000bull, 0x0000},
        {1.0L, 0x1p-16445L, 0xc90fdaa22168c235ull, 0x3fff}, {1.0L, -0x1p-16445L, 0xc90fdaa22168c235ull, 0x3fff},
        {0x1p-100L, 2.0L, 0x8000000000000000ull, 0x3f9a}, {-0x1p-100L, 2.0L, 0x8000000000000000ull, 0xbf9a},
        {1.0L, 0x1p-100L, 0xc90fdaa22168c235ull, 0x3fff}, {-1.0L, 0x1p-100L, 0xc90fdaa22168c235ull, 0xbfff},
        {1.0L, -0x1p-100L, 0xc90fdaa22168c235ull, 0x3fff}, {-1.0L, -0x1p-100L, 0xc90fdaa22168c235ull, 0xbfff},
        {0x1p-100L, -1.0L, 0xc90fdaa22168c235ull, 0x4000}, {-0x1p-100L, -1.0L, 0xc90fdaa22168c235ull, 0xc000},
        {0x1p-100L, 1.0L, 0x8000000000000000ull, 0x3f9b}, {0x1p-100L, 0x1p100L, 0x8000000000000000ull, 0x3f37},
    };
    for (const auto& test : cases) {
        *__error_nid_postfix() = 12345;
        const long double result = atan2l_nid_postfix(test.y, test.x);
        if (!ExtendedBits(result, test.mantissa, test.signExponent) || *__error_nid_postfix() != 12345) {
            std::fprintf(stderr, "Guest atan2l failed for %La, %La\n", test.y, test.x);
            std::abort();
        }
    }
    Require(Atan2lBitsAt53Bits(3.0L, 4.0L, 0xa4bc7d1934f70800ull, 0x3ffe) && Atan2lBitsAt53Bits(1.0L, -2.0L, 0xab63739cbfad7000ull, 0x4000));
    Require(Atan2lBitsAt53Bits(-3.0L, -4.0L, 0x9fe0bb5bd42b0000ull, 0xc000) && Atan2lBitsAt53Bits(1.0L, -37.0L, 0xc75526a7bc209000ull, 0x4000));
    Require(Atan2lBitsAt53Bits(-43.0L, 10.0L, 0xabd079e5a0d6b800ull, 0xbfff) && Atan2lBitsAt53Bits(0x1p67L, -2.0L, 0xc90fdaa22168c800ull, 0x3fff));
    Require(std::isnan(atan2l_nid_postfix(nan, 1.0L)) && std::isnan(atan2l_nid_postfix(1.0L, nan)));
    Require(std::isnan(atan2l_nid_postfix(nan, infinity)) && std::isnan(atan2l_nid_postfix(infinity, nan)) && std::isnan(atan2l_nid_postfix(nan, nan)));
}

static void CheckExp2l() {
    const struct { std::uint64_t inputMantissa; std::uint16_t inputSignExponent; std::uint64_t outputMantissa; std::uint16_t outputSignExponent; } cases[] = {
        {0, 0x0000, 0x8000000000000000ull, 0x3fff}, {0, 0x8000, 0x8000000000000000ull, 0x3fff},
        {0x8000000000000000ull, 0x3fbd, 0x8000000000000000ull, 0x3fff}, {0x8000000000000000ull, 0x3fbe, 0x8000000000000000ull, 0x3fff},
        {0x8000000000000000ull, 0x3ffe, 0xb504f333f9de6484ull, 0x3fff}, {0x8000000000000000ull, 0xbfff, 0x8000000000000000ull, 0x3ffe},
        {0xa000000000000000ull, 0x4000, 0xb504f333f9de6484ull, 0x4001}, {0xc90fdaa22168c235ull, 0x4000, 0x8d331bf3337c1a6eull, 0x4002},
        {0x8000000000000000ull, 0x400c, 0x8000000000000000ull, 0x5fff}, {0xfffe000000000000ull, 0x400c, 0xb504f333f9de6484ull, 0x7ffe},
        {0x8000000000000000ull, 0x400d, 0x8000000000000000ull, 0x7fff}, {0x8000000000000000ull, 0xc00c, 0x8000000000000000ull, 0x1fff},
        {0xfff8000000000000ull, 0xc00c, 0x8000000000000000ull, 0x0001}, {0x8000000000000000ull, 0xc00d, 0x2000000000000000ull, 0x0000},
        {0x807b000000000000ull, 0xc00d, 0x0000000000000001ull, 0x0000}, {0x807c000000000000ull, 0xc00d, 0, 0x0000},
        {0x807e000000000000ull, 0xc00d, 0, 0x0000}, {0x8000000000000000ull, 0x7fff, 0x8000000000000000ull, 0x7fff},
        {0x8000000000000000ull, 0xffff, 0, 0x0000}, {0xc000000000000000ull, 0x7fff, 0xc000000000000000ull, 0x7fff},
        {0xc11f6531eb66d9a7ull, 0xbffd, 0xc51a6af3304157efull, 0x3ffe}, {0xf30567547a34c162ull, 0x3ffe, 0xf728f2c7a229ee69ull, 0x3fff},
        {0x9e0edcc1206967ceull, 0x4001, 0xf57475578cb79c00ull, 0x4003}, {0xa42a5f87d0a7deddull, 0x3ffd, 0x9fdb53724de13c8full, 0x3fff},
    };
    for (const auto& test : cases) {
        *__error_nid_postfix() = 12345;
        const long double result = exp2l_nid_postfix(MakeExtended(test.inputMantissa, test.inputSignExponent));
        if (!ExtendedBits(result, test.outputMantissa, test.outputSignExponent) || *__error_nid_postfix() != 12345) {
            std::fprintf(stderr, "Guest exp2l failed for %016llx:%04x\n", static_cast<unsigned long long>(test.inputMantissa), test.inputSignExponent);
            std::abort();
        }
    }
    *__error_nid_postfix() = 0;
    const struct { std::uint64_t inputMantissa; std::uint16_t inputSignExponent; std::uint64_t outputMantissa; std::uint16_t outputSignExponent; } at53Bits[] = {
        {0xc000000000000000ull, 0x3ffe, 0xd744ea8956fc0000ull, 0x3fff}, {0x8000000000000000ull, 0x3ffe, 0xb504f2289304d000ull, 0x3fff},
        {0xc90fdaa22168c235ull, 0x4000, 0x8c3344cf06c56800ull, 0x4002}, {0xc11f6531eb66d9a7ull, 0xbffd, 0xc51a6b38147d1000ull, 0x3ffe},
        {0xf30567547a34c162ull, 0x3ffe, 0xf72892019972a000ull, 0x3fff}, {0x9e0edcc1206967ceull, 0x4001, 0xe6d5b29a7f6f4800ull, 0x4003},
        {0xa42a5f87d0a7deddull, 0x3ffd, 0x9fdb536691df9800ull, 0x3fff}, {0xfffe000000000000ull, 0x400c, 0xb504f51e61c60000ull, 0x7ffe},
        {0xfff8000000000000ull, 0xc00c, 0x7fecbd8f80fea800ull, 0x0000},
    };
    for (const auto& test : at53Bits) {
        if (!ExtendedBitsAt53Bits(exp2l_nid_postfix, test.inputMantissa, test.inputSignExponent, test.outputMantissa, test.outputSignExponent)) {
            std::fprintf(stderr, "Guest exp2l at 53 bits failed for %016llx:%04x\n", static_cast<unsigned long long>(test.inputMantissa), test.inputSignExponent);
            std::abort();
        }
    }
}

static void CheckCbrtfConsoleBits() {
    constexpr std::uint32_t cases[][2] = {
        {0x00000123u, 0x28059605u}, {0x00400327u, 0x2a4b334bu}, {0x3f000555u, 0x3f4b32c7u}, {0x3fc00778u, 0x3f9287e5u},
        {0x42000999u, 0x404b3509u}, {0x7e000bbcu, 0x544b362au}, {0xbf400dddu, 0xbf689d01u}, {0x80201002u, 0xaa215ff8u},
        {0x00000000u, 0x00000000u}, {0x80000000u, 0x80000000u}, {0x00000001u, 0x26a14518u}, {0x007fffffu, 0x2a7fffffu},
        {0x00800000u, 0x2a800000u}, {0x3f800000u, 0x3f800000u}, {0x41000000u, 0x40000000u}, {0xc1000000u, 0xc0000000u},
        {0x7f7fffffu, 0x54cb2ff5u}, {0x7f800000u, 0x7f800000u}, {0xff800000u, 0xff800000u}, {0x7fc00001u, 0x7fc00001u},
        {0xffc00002u, 0xffc00002u},
    };
    for (const auto& [input, expected] : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(cbrtf_nid_postfix(std::bit_cast<float>(input))) == expected && errno == 1234);
    }
}

struct X87Call { long double result; std::uint16_t control; std::uint16_t x87Flags; unsigned sseFlags; };

template<typename Call>
static X87Call CallAtControlWord(std::uint16_t control, Call call) {
    const std::uint16_t savedControl = X87ControlWord();
    const unsigned savedCsr = _mm_getcsr();
    asm volatile("fnclex");
    asm volatile("fldcw %0" : : "m"(control));
    _mm_setcsr(0x1f80);
    const long double result = call();
    const X87Call outcome{result, X87ControlWord(), static_cast<std::uint16_t>(X87StatusWord() & 0x3f), _mm_getcsr() & 0x3f};
    asm volatile("fnclex");
    asm volatile("fldcw %0" : : "m"(savedControl));
    _mm_setcsr(savedCsr);
    return outcome;
}

static void CheckCbrtlConsoleBits() {
    struct Case { std::uint64_t inputMantissa; std::uint16_t inputSignExponent; std::uint64_t outputMantissa; std::uint16_t outputSignExponent; std::uint16_t x87Flags; unsigned sseFlags; };
    const Case extended[] = {
        {0xd800000000000000ull, 0x4003, 0xc000000000000000ull, 0x4000, 0x20, 0x20}, {0xd800000000000000ull, 0xc003, 0xc000000000000000ull, 0xc000, 0x20, 0x20},
        {0x8000000000000000ull, 0x4000, 0xa14517cc6b945711ull, 0x3fff, 0x20, 0x20}, {0xa000000000000000ull, 0x4002, 0x89e24209c3827654ull, 0x4000, 0x20, 0x20},
        {0x0000000000000001ull, 0x0000, 0xa14517cc6b945711ull, 0x2a95, 0x22, 0x20}, {0xffffffffffffffffull, 0x7ffe, 0xa14517cc6b945711ull, 0x5554, 0x20, 0x20},
        {0x8659809ec6db32bcull, 0x401d, 0x82151d1b393fd44dull, 0x4009, 0x20, 0x20}, {0xbd15357afb7986bdull, 0x4020, 0x91c70e7b9838a077ull, 0x400a, 0x20, 0x20},
        {0xcf76fe67ae88c153ull, 0xc00b, 0x965b32c8c1d51019ull, 0xc003, 0x20, 0x20}, {0xa69c3c7f2132c2d6ull, 0x4015, 0xb0153af818af832full, 0x4006, 0x20, 0x20},
        {0x9949610354ae1362ull, 0x4021, 0xab421a4bf7053065ull, 0x400a, 0x20, 0x20}, {0xe62954cd7699f167ull, 0x3fe2, 0xc41b843c989056a9ull, 0x3ff5, 0x20, 0x20},
        {0x0000000000000000ull, 0x0000, 0x0000000000000000ull, 0x0000, 0x00, 0x00}, {0x0000000000000000ull, 0x8000, 0x0000000000000000ull, 0x8000, 0x00, 0x00},
        {0x8000000000000000ull, 0x7fff, 0x8000000000000000ull, 0x7fff, 0x00, 0x00}, {0x8000000000000000ull, 0xffff, 0x8000000000000000ull, 0xffff, 0x00, 0x00},
        {0xc000000000000001ull, 0x7fff, 0xc000000000000001ull, 0x7fff, 0x00, 0x00},
    };
    const Case doublePrecision[] = {
        {0x8000000000000000ull, 0x4000, 0xa14517cc6b945800ull, 0x3fff, 0x20, 0x20}, {0xd800000000000000ull, 0xc003, 0xc000000000000000ull, 0xc000, 0x20, 0x20},
        {0x0000000000000001ull, 0x0000, 0xa14517cc6b945800ull, 0x2a95, 0x22, 0x20}, {0x7fffffffffffffffull, 0x0000, 0xa14517cc6b945800ull, 0x2aaa, 0x22, 0x20},
        {0xd82f8566779298d8ull, 0xb21c, 0x986f23ff4a11e000ull, 0xbb5e, 0x20, 0x20}, {0xf8d1d07800000000ull, 0x2284, 0xc94503ff4f674800ull, 0x362b, 0x20, 0x20},
        {0x88e06c5dd95a24c0ull, 0x4020, 0x82e49bff760a1800ull, 0x400a, 0x20, 0x20}, {0xc000000000000001ull, 0x7fff, 0xc000000000000001ull, 0x7fff, 0x00, 0x00},
    };
    const auto check = [](std::uint16_t control, const auto& cases) {
        for (const Case& test : cases) {
            *__error_nid_postfix() = 12345;
            const X87Call call = CallAtControlWord(control, [&] { return cbrtl_nid_postfix(MakeExtended(test.inputMantissa, test.inputSignExponent)); });
            if (!ExtendedBits(call.result, test.outputMantissa, test.outputSignExponent) || call.control != control || call.x87Flags != test.x87Flags || call.sseFlags != test.sseFlags || *__error_nid_postfix() != 12345) {
                std::fprintf(stderr, "Guest cbrtl failed for %016llx:%04x with control word %04x\n", static_cast<unsigned long long>(test.inputMantissa), test.inputSignExponent, control);
                std::abort();
            }
        }
    };
    check(0x037f, extended);
    check(0x027f, doublePrecision);
}

static void CheckHypotlConsoleBits() {
    struct Expected { std::uint64_t mantissa; std::uint16_t signExponent; std::uint16_t x87Flags; };
    struct Case { std::uint64_t xMantissa; std::uint16_t xSignExponent; std::uint64_t yMantissa; std::uint16_t ySignExponent; Expected extended; Expected doublePrecision; };
    const Case cases[] = {
        {0xc000000000000000ull, 0x4000, 0x8000000000000000ull, 0x4001, {0xa000000000000000ull, 0x4001, 0x00}, {0xa000000000000000ull, 0x4001, 0x00}},
        {0xffffffffffffffffull, 0x7ffe, 0xffffffffffffffffull, 0x7ffe, {0x8000000000000000ull, 0x7fff, 0x28}, {0x8000000000000000ull, 0x7fff, 0x28}},
        {0xffffffffffffffffull, 0x7ffd, 0xffffffffffffffffull, 0x7ffd, {0xb504f333f9de6484ull, 0x7ffe, 0x20}, {0xb504f333f9de6800ull, 0x7ffe, 0x20}},
        {0x8000000000000000ull, 0x7000, 0xc000000000000000ull, 0x7001, {0xca62c1d6d2da9490ull, 0x7001, 0x20}, {0xca62c1d6d2da9800ull, 0x7001, 0x20}},
        {0x8000000000000000ull, 0x0100, 0xc000000000000000ull, 0x0101, {0xca62c1d6d2da9490ull, 0x0101, 0x20}, {0xca62c1d6d2da9800ull, 0x0101, 0x20}},
        {0x8000000000000000ull, 0x0001, 0x8000000000000000ull, 0x0001, {0xb504f333f9de6484ull, 0x0001, 0x20}, {0xb504f333f9de6800ull, 0x0001, 0x20}},
        {0x8000000000000000ull, 0x3fff, 0x8000000000000000ull, 0x3f9b, {0x8000000000000000ull, 0x3fff, 0x20}, {0x8000000000000000ull, 0x3fff, 0x20}},
        {0xb504f333f9de6484ull, 0x3fff, 0x8000000000000000ull, 0x3fe0, {0xb504f333f9de6485ull, 0x3fff, 0x20}, {0xb504f333f9de6800ull, 0x3fff, 0x20}},
        {0xcce56ce05f6cdac4ull, 0xbfdd, 0xdc86e8ada6c48b60ull, 0xbff3, {0xdc86e8ada6ca7e5cull, 0x3ff3, 0x20}, {0xdc86e8ada6ca8000ull, 0x3ff3, 0x20}},
        {0xcf60e4336a5ee9f5ull, 0x3ff1, 0xc2bb0393d4243f62ull, 0x3ff2, {0xdc9db48c47121f38ull, 0x3ff2, 0x20}, {0xdc9db48c47122000ull, 0x3ff2, 0x20}},
        {0x8e0412b10b328599ull, 0x4021, 0xa5e56711d52bca5eull, 0xc00f, {0x8e0412b11140db2full, 0x4021, 0x20}, {0x8e0412b11140e000ull, 0x4021, 0x20}},
        {0x9f6238ecb845578aull, 0xbfd9, 0x97bf0c39555930eaull, 0x3fe8, {0x97bf0c3aa428cb0bull, 0x3fe8, 0x20}, {0x97bf0c3aa428c800ull, 0x3fe8, 0x20}},
        {0xef49df1b6b66f9c5ull, 0x401e, 0xfe63a94b5f780114ull, 0xc006, {0xef49df1b6b6780fdull, 0x401e, 0x20}, {0xef49df1b6b678000ull, 0x401e, 0x20}},
        {0xcceddc08359cab33ull, 0x4018, 0xe4234da9b58ee241ull, 0xc00d, {0xccedde0428dd7f3aull, 0x4018, 0x20}, {0xccedde0428dd8000ull, 0x4018, 0x20}},
        {0x8000000000000000ull, 0x7fff, 0xc000000000000001ull, 0x7fff, {0x8000000000000000ull, 0x7fff, 0x00}, {0x8000000000000000ull, 0x7fff, 0x00}},
        {0xc000000000000001ull, 0x7fff, 0x8000000000000000ull, 0xffff, {0x8000000000000000ull, 0x7fff, 0x00}, {0x8000000000000000ull, 0x7fff, 0x00}},
        {0xc000000000000001ull, 0xffff, 0x8000000000000000ull, 0x3fff, {0xc000000000000001ull, 0x7fff, 0x00}, {0xc000000000000001ull, 0x7fff, 0x00}},
        {0x0000000000000000ull, 0x8000, 0x0000000000000000ull, 0x8000, {0x0000000000000000ull, 0x0000, 0x00}, {0x0000000000000000ull, 0x0000, 0x00}},
        {0x0000000000000003ull, 0x0000, 0x0000000000000004ull, 0x0000, {0xc000000000000000ull, 0xffff, 0x01}, {0xc000000000000000ull, 0xffff, 0x01}},
        {0x0000300000000000ull, 0x0000, 0x0000400000000000ull, 0x8000, {0xc000000000000000ull, 0xffff, 0x01}, {0xc000000000000000ull, 0xffff, 0x01}},
        {0x095f2ce63cfd8f12ull, 0x8024, 0x000000000005f660ull, 0x8000, {0xc000000000000000ull, 0xffff, 0x01}, {0xc000000000000000ull, 0xffff, 0x01}},
        {0x0000000000000000ull, 0x0000, 0x0000000000000003ull, 0x0000, {0xc000000000000000ull, 0xffff, 0x01}, {0xc000000000000000ull, 0xffff, 0x01}},
        {0x0000000000000003ull, 0x0000, 0x0000000000000000ull, 0x8000, {0x0000000000000003ull, 0x0000, 0x00}, {0x0000000000000003ull, 0x0000, 0x00}},
        {0x0000000000000001ull, 0x0000, 0xffffffffffffffffull, 0x0047, {0xc000000000000000ull, 0xffff, 0x01}, {0xc000000000000000ull, 0xffff, 0x01}},
    };
    for (const Case& test : cases) {
        for (const auto& [control, expected] : {std::pair{std::uint16_t{0x037f}, test.extended}, std::pair{std::uint16_t{0x027f}, test.doublePrecision}}) {
            *__error_nid_postfix() = 12345;
            const X87Call call = CallAtControlWord(control, [&] { return hypotl_nid_postfix(MakeExtended(test.xMantissa, test.xSignExponent), MakeExtended(test.yMantissa, test.ySignExponent)); });
            if (!ExtendedBits(call.result, expected.mantissa, expected.signExponent) || call.control != control || call.x87Flags != expected.x87Flags || call.sseFlags != 0 || *__error_nid_postfix() != 12345) {
                std::fprintf(stderr, "Guest hypotl failed for %016llx:%04x, %016llx:%04x with control word %04x\n", static_cast<unsigned long long>(test.xMantissa), test.xSignExponent, static_cast<unsigned long long>(test.yMantissa), test.ySignExponent, control);
                std::abort();
            }
        }
    }
}

static void CheckIntegerConversions() {
    for (const long long numerator : {4294967301LL, -4294967301LL}) {
        for (const long long denominator : {3LL, -3LL}) {
            const auto result = lldiv_nid_postfix(numerator, denominator);
            Require(result.quot == numerator / denominator && result.rem == numerator % denominator);
            Require(result.quot * denominator + result.rem == numerator);
            const auto wide = ldiv_nid_postfix(numerator, denominator);
            Require(wide.quot == result.quot && wide.rem == result.rem);
        }
    }
    const auto extreme = ldiv_nid_postfix(INT64_MIN, 2);
    Require(extreme.quot == INT64_MIN / 2 && extreme.rem == 0);
    Require(GuestFaults("lldiv_nid_postfix", [] { static_cast<void>(lldiv_nid_postfix(INT64_MIN, -1)); }));
    Require(GuestFaults("ldiv_nid_postfix", [] { static_cast<void>(ldiv_nid_postfix(INT64_MIN, -1)); }));
    Require(GuestFaults("imaxdiv_nid_postfix", [] { static_cast<void>(imaxdiv_nid_postfix(INT64_MIN, -1)); }));
    struct SignedCase {
        const char* text;
        int base;
        std::int64_t value;
        std::size_t consumed;
        int error;
    };
    const SignedCase signedCases[] = {
        {"-42tail", 10, -42, 3, 0},
        {"2147483648!", 10, INT64_C(2147483648), 10, 0},
        {"-2147483649!", 10, -INT64_C(2147483649), 11, 0},
        {"4294967296!", 10, INT64_C(4294967296), 10, 0},
        {"9223372036854775807!", 10, INT64_MAX, 19, 0},
        {"-9223372036854775808!", 10, INT64_MIN, 20, 0},
        {"9223372036854775808!", 10, INT64_MAX, 19, 34},
        {"-9223372036854775809!", 10, INT64_MIN, 20, 34},
        {"18446744073709551616000!", 10, INT64_MAX, 23, 34},
        {" \t+0x100000000z", 0, INT64_C(4294967296), 14, 0},
        {"-0x8000000000000000!", 0, INT64_MIN, 19, 0},
        {"0x8000000000000000!", 16, INT64_MAX, 18, 34},
        {"0100000000000!", 0, INT64_C(8589934592), 13, 0},
        {"100000000000000000000000000000000!", 2, INT64_C(4294967296), 33, 0},
        {"0b101", 0, 0, 1, 0},
        {"0b101", 2, 0, 1, 0},
        {" -0B1!", 0, 0, 3, 0},
        {"0b2", 0, 0, 1, 0},
        {"0b101", 16, 0xb101, 5, 0},
        {" -0xz!", 0, 0, 0, 0},
        {"0xg", 16, 0, 0, 0},
        {"0x", 16, 0, 0, 0},
        {"z!", 36, 35, 1, 0},
        {"", 10, 0, 0, 0},
        {" \t+!", 10, 0, 0, 0},
        {"123!", 10, 123, 3, 0}
    };
    for (const auto& test : signedCases) {
        char* end = nullptr;
        *__error_nid_postfix() = 0;
        const auto value = strtol_nid_postfix(test.text, &end, test.base);
        if (value != test.value || end != test.text + test.consumed || *__error_nid_postfix() != test.error) {
            std::fprintf(stderr, "Guest strtol failed for '%s' in base %d\n", test.text, test.base);
            std::abort();
        }
        *__error_nid_postfix() = 0;
        const auto maxValue = strtoimax_nid_postfix(test.text, &end, test.base);
        if (maxValue != test.value || end != test.text + test.consumed || *__error_nid_postfix() != test.error) {
            std::fprintf(stderr, "Guest strtoimax failed for '%s' in base %d\n", test.text, test.base);
            std::abort();
        }
    }
    struct UnsignedCase {
        const char* text;
        int base;
        std::uint64_t value;
        std::size_t consumed;
        int error;
    };
    const UnsignedCase unsignedCases[] = {
        {"4294967296!", 10, UINT64_C(4294967296), 10, 0},
        {"9223372036854775808!", 10, UINT64_C(9223372036854775808), 19, 0},
        {"18446744073709551615!", 10, UINT64_MAX, 20, 0},
        {"18446744073709551616!", 10, UINT64_MAX, 20, 34},
        {"18446744073709551616000!", 10, UINT64_MAX, 23, 34},
        {"-1!", 10, UINT64_MAX, 2, 0},
        {"-4294967296!", 10, UINT64_MAX - UINT64_C(4294967295), 11, 0},
        {"-18446744073709551615!", 10, 1, 21, 0},
        {"-18446744073709551616!", 10, UINT64_MAX, 21, 34},
        {"-18446744073709551616000!", 10, UINT64_MAX, 24, 34},
        {" \t+0xffffffffffffffffz", 0, UINT64_MAX, 21, 0},
        {"0x10000000000000000!", 16, UINT64_MAX, 19, 34},
        {"-0x10000000000000000!", 0, UINT64_MAX, 20, 34},
        {"-0x10000000000000000!", 16, UINT64_MAX, 20, 34},
        {"0100000000000!", 0, UINT64_C(8589934592), 13, 0},
        {"100000000000000000000000000000000!", 2, UINT64_C(4294967296), 33, 0},
        {"0b101", 0, 0, 1, 0},
        {"0B11", 2, 0, 1, 0},
        {" +0b1!", 2, 0, 3, 0},
        {"0b101", 16, 0xb101, 5, 0},
        {" +0Xg!", 0, 0, 0, 0},
        {"0x!", 16, 0, 0, 0},
        {"z!", 36, 35, 1, 0},
        {"0!", 10, 0, 1, 0},
        {"", 10, 0, 0, 0},
        {"words", 10, 0, 0, 0},
        {" \t-!", 10, 0, 0, 0},
        {"123!", 10, 123, 3, 0}
    };
    const auto checkUnsigned = [&](auto parse, const char* name) {
        for (const auto& test : unsignedCases) {
            for (const int saved : {0, 13, ERANGE}) {
                const int expectedError = test.error != 0 ? test.error : saved;
                char* end = nullptr;
                *__error_nid_postfix() = saved;
                const auto value = parse(test.text, &end, test.base);
                if (value != test.value || end != test.text + test.consumed || *__error_nid_postfix() != expectedError) {
                    std::fprintf(stderr, "Guest %s failed for '%s' in base %d with incoming errno %d\n", name, test.text, test.base, saved);
                    std::abort();
                }
                *__error_nid_postfix() = saved;
                Require(parse(test.text, nullptr, test.base) == test.value && *__error_nid_postfix() == expectedError);
            }
        }
    };
    checkUnsigned(strtoul_nid_postfix, "strtoul");
    checkUnsigned(strtoull_nid_postfix, "strtoull");
    checkUnsigned(strtoumax_nid_postfix, "strtoumax");
    checkUnsigned(strtouq_nid_postfix, "strtouq");
    checkUnsigned(_Stoul_nid_postfix, "_Stoul");
    checkUnsigned(_Stoull_nid_postfix, "_Stoull");
    for (const int base : {0, 2}) {
        const char text[] = " -0B11";
        char* end = nullptr;
        Require(strtoll_nid_postfix(text, &end, base) == 0 && end == text + 3);
        Require(strtoull_nid_postfix(text, &end, base) == 0 && end == text + 3);
        Require(strtoumax_nid_postfix(text, &end, base) == 0 && end == text + 3);
        Require(_Stoull_nid_postfix(text, &end, base) == 0 && end == text + 3);
        Require(_Stoul_nid_postfix(text, &end, base) == 0 && end == text + 3);
    }
    Require(atol_nid_postfix(" \t-4294967296tail") == -INT64_C(4294967296));
    Require(atol_nid_postfix("9223372036854775807") == INT64_MAX && atol_nid_postfix("+12") == 12);
    Require(atol_nid_postfix("0x10") == 0 && atol_nid_postfix("010") == 10 && atol_nid_postfix("") == 0);
    Require(atoll_nid_postfix("-9223372036854775808") == INT64_MIN && atoll_nid_postfix("4294967297x") == 4294967297LL);
    Require(atoll_nid_postfix("  -0012") == -12 && atoll_nid_postfix("z1") == 0);
    *__error_nid_postfix() = 13;
    Require(strtol_nid_postfix("-4294967296", nullptr, 10) == -INT64_C(4294967296));
    Require(*__error_nid_postfix() == 13);
    Require(strtoul_nid_postfix("4294967296", nullptr, 10) == UINT64_C(4294967296));
    Require(*__error_nid_postfix() == 13);
    Require(_Stoul_nid_postfix("4294967296", nullptr, 10) == UINT64_C(4294967296));
    Require(*__error_nid_postfix() == 13);
    Require(_Stoul_nid_postfix("18446744073709551615", nullptr, 10) == UINT64_MAX);
    Require(_Stoul_nid_postfix("-1", nullptr, 10) == UINT64_MAX && *__error_nid_postfix() == 13);
    for (const int base : {-1, 1, 37}) {
        const char text[] = " 12";
        const auto rejects = [&](auto parse, int error) {
            char* end = nullptr;
            *__error_nid_postfix() = 0;
            Require(parse(text, &end, base) == 0 && end == text && *__error_nid_postfix() == error);
        };
        rejects(strtol_nid_postfix, EINVAL);
        rejects(strtoul_nid_postfix, EINVAL);
        rejects(strtoll_nid_postfix, EINVAL);
        rejects(strtoull_nid_postfix, EINVAL);
        rejects(strtoimax_nid_postfix, 0);
        rejects(strtoumax_nid_postfix, 0);
        rejects(_Stoull_nid_postfix, 0);
        rejects(_Stoul_nid_postfix, 0);
    }
    *__error_nid_postfix() = 0;
    Require(atoi_nid_postfix("9223372036854775808") == 0 && atoi_nid_postfix("4294967297") == 1 && atoi_nid_postfix("-9223372036854775809") == -1);
    Require(atol_nid_postfix("9223372036854775808") == INT64_MIN && atoll_nid_postfix("-9223372036854775809") == INT64_MAX && *__error_nid_postfix() == 0);
    Require(atol_nid_postfix("99999999999999999999") == -1 && *__error_nid_postfix() == ERANGE);
    *__error_nid_postfix() = 0;
}

static void CheckConversionEndPointers() {
    const auto rejects = [](auto call) {
        try {
            call();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    auto** const unmapped = reinterpret_cast<char**>(std::uintptr_t{0x10});
    static char* const readOnly = nullptr;
    auto** const readOnlyEnd = const_cast<char**>(&readOnly);
    *__error_nid_postfix() = 71;
    Require(rejects([&] { strtod_nid_postfix("1.5", unmapped); }) && *__error_nid_postfix() == 71);
    Require(rejects([&] { strtof_nid_postfix("1.5", unmapped); }));
    Require(rejects([&] { strtold_nid_postfix("1.5", unmapped); }));
    Require(rejects([&] { strtod_nid_postfix("nan(5)", unmapped); }));
    Require(rejects([&] { strtof_nid_postfix("nan(5)", unmapped); }));
    Require(rejects([&] { strtod_nid_postfix("1.5", readOnlyEnd); }));
    Require(rejects([&] { strtol_nid_postfix("12", unmapped, 10); }));
    Require(rejects([&] { strtoul_nid_postfix("12", unmapped, 10); }));
    Require(rejects([&] { strtoll_nid_postfix("12", unmapped, 10); }));
    Require(rejects([&] { strtoull_nid_postfix("12", unmapped, 10); }));
    Require(rejects([&] { strtoimax_nid_postfix("12", unmapped, 10); }));
    Require(rejects([&] { strtoumax_nid_postfix("12", unmapped, 10); }));
    Require(rejects([&] { _Stoul_nid_postfix("12", unmapped, 10); }));
    Require(rejects([&] { _Stoull_nid_postfix("12", unmapped, 10); }));
    Require(rejects([&] { strtol_nid_postfix("12", unmapped, 1); }));
    Require(rejects([&] { strtol_nid_postfix("0b1", unmapped, 0); }));
    Require(rejects([&] { strtol_nid_postfix("12", readOnlyEnd, 10); }));
}

static bool Near(double value, double expected, double tolerance) { return std::abs(value - expected) <= tolerance * std::abs(expected); }

static void CheckAsin() {
    const double pi = 3.14159265358979323846;
    const double pi_2 = pi / 2;
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double infinity = std::numeric_limits<double>::infinity();

    Require(asin_nid_postfix(0.) == 0.);
    Require(std::signbit(asin_nid_postfix(-0.)));
    Require(Near(asin_nid_postfix(1.), pi_2, 1e-15));
    Require(Near(asin_nid_postfix(-1.), -pi_2, 1e-15));
    Require(std::isnan(asin_nid_postfix(2.0)) && std::signbit(asin_nid_postfix(2.0)));
    Require(std::isnan(asin_nid_postfix(-2.0)) && std::signbit(asin_nid_postfix(-2.0)));
    Require(std::isnan(asin_nid_postfix(infinity)) && std::signbit(asin_nid_postfix(infinity)));
    Require(std::isnan(asin_nid_postfix(-infinity)) && std::signbit(asin_nid_postfix(-infinity)));
    Require(std::isnan(asin_nid_postfix(nan)));
    Require(Near(asin_nid_postfix(0.5), pi/6, 1e-15));
    Require(Near(asin_nid_postfix(-0.5), -pi/6, 1e-15));
    Require(Near(asin_nid_postfix(1./std::sqrt(2)), pi/4, 1e-15));
    Require(asin_nid_postfix(1e-300) == 1e-300);
    Require(asin_nid_postfix(-1e-300) == -1e-300);
    std::feclearexcept(FE_ALL_EXCEPT);
    errno = 0;
    asin_nid_postfix(2.0);

    Require(std::fetestexcept(FE_INVALID));
    Require(errno == EDOM);
    std::feclearexcept(FE_ALL_EXCEPT);
    errno = 0;
    asin_nid_postfix(nan);

    Require(std::fetestexcept(FE_INVALID) && errno == EDOM);
}

static void CheckTrigfConsoleBits() {
    constexpr struct {
        std::uint32_t input;
        std::uint32_t sine;
        std::uint32_t cosine;
        std::uint32_t tangent;
        int error;
    } cases[] = {
        {0x3e801d5au, 0x3e7d9057u, 0x3f780703u, 0x3e82db72u, 0}, {0x3fc00321u, 0x3f7f5c46u, 0x3d90acbbu, 0x4161edb0u, 0},
        {0x40400556u, 0x3e102d3eu, 0xbf7d7328u, 0xbe11a09du, 0}, {0x40c00781u, 0xbe8e9c41u, 0x3f75de78u, 0xbe947c92u, 0},
        {0x412009acu, 0xbf0bc6b7u, 0xbf56790du, 0x3f26d71eu, 0}, {0x47000bbbu, 0x3eb0df2fu, 0x3f703d5au, 0x3ebc799eu, 0},
        {0x4e000de0u, 0xbf664722u, 0x3edfade4u, 0xc003c6abu, 0}, {0x5f001006u, 0xbe0ecf11u, 0x3f7d7f8cu, 0xbe1037deu, 0},
        {0x7e001112u, 0x3eabd0cbu, 0x3f7127beu, 0x3eb6645du, 0}, {0xc0400556u, 0xbe102d3eu, 0xbf7d7328u, 0x3e11a09du, 0},
        {0x00000000u, 0x00000000u, 0x3f800000u, 0x00000000u, 0}, {0x80000000u, 0x80000000u, 0x3f800000u, 0x80000000u, 0},
        {0x39000000u, 0x39000000u, 0x3f800000u, 0x39000000u, 0}, {0x3f490fdbu, 0x3f3504f3u, 0x3f3504f3u, 0x3f800000u, 0},
        {0x40490fdbu, 0xb3bbbd2eu, 0xbf800000u, 0x33bbbd2fu, 0}, {0x4dc90fdbu, 0xbf3d5f98u, 0x3f2c42b6u, 0xbf8cb742u, 0},
        {0x7f7fffffu, 0xbf0599b3u, 0x3f5a5f96u, 0xbf1c9ecau, 0}, {0xff7fffffu, 0x3f0599b3u, 0x3f5a5f96u, 0x3f1c9ecau, 0},
        {0x7f800000u, 0xffc00000u, 0xffc00000u, 0xffc00000u, EDOM}, {0xff800000u, 0xffc00000u, 0xffc00000u, 0xffc00000u, EDOM},
        {0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0},
    };
    for (const auto& item : cases) {
        const float x = std::bit_cast<float>(item.input);
        const int expected = item.error != 0 ? item.error : 1234;
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(sinf_nid_postfix(x)) == item.sine && errno == expected);
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(cosf_nid_postfix(x)) == item.cosine && errno == expected);
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(tanf_nid_postfix(x)) == item.tangent && errno == expected);
        float sine = 0.0f;
        float cosine = 0.0f;
        sincosf_nid_postfix(x, &sine, &cosine);

        Require(std::bit_cast<std::uint32_t>(sine) == item.sine && std::bit_cast<std::uint32_t>(cosine) == item.cosine);
    }
}

static void CheckRemainderFlags() {
    const RestoreFloatingPointState saved;
    const auto check = [](auto function, auto one, auto infinity, auto quiet, auto signaling) {
        using Value = decltype(one);
        using Bits = decltype(infinity);
        const auto run = [function](Value x, Value y, bool daz, Bits bits, int error, unsigned mx, unsigned x87) {
            asm volatile("fnclex");
            const auto control = daz ? 0x9fc4u : 0x1f84u;
            _mm_setcsr(control);
            errno = 37;
            const auto result = function(x, y);
            Require(std::bit_cast<Bits>(result) == bits);
            Require(errno == error);
            Require(_mm_getcsr() == (control | mx));
            Require((X87StatusWord() & 0x3f) == x87);
        };
        constexpr Bits sign = Bits{1} << (sizeof(Bits) * 8 - 1);
        const Value tiny = std::bit_cast<Value>(Bits{1});
        run(one, 0, false, sign | quiet, EDOM, 1, 1);
        run(std::bit_cast<Value>(infinity), one, false, sign | quiet, EDOM, 1, 1);
        run(one, std::bit_cast<Value>(signaling), false, quiet | 1, 37, 1, 1);
        run(std::bit_cast<Value>(quiet), 0, false, quiet, 37, 0, 0);
        run(std::bit_cast<Value>(quiet), std::bit_cast<Value>(signaling), false, quiet | 1, 37, 1, 1);
        run(std::bit_cast<Value>(quiet), tiny, false, quiet, 37, 2, 2);
        run(std::bit_cast<Value>(quiet), tiny, true, quiet, 37, 0, 2);
        run(one, tiny, false, 0, 37, 2, 2);
        run(one, tiny, true, 0, EDOM, 1, 3);
        run(-tiny, tiny, true, sign, EDOM, 1, 3);
        run(tiny, one, true, 1, 37, 0, 2);
    };
    check(remainder_nid_postfix, 1.0, 0x7ff0000000000000ull, 0x7ff8000000000000ull, 0x7ff0000000000001ull);
    check(remainderf_nid_postfix, 1.0f, 0x7f800000u, 0x7fc00000u, 0x7f800001u);
}

static void CheckRemainderf() {
    Require(remainderf_nid_postfix(5.0f, 2.0f) == 1.0f && remainderf_nid_postfix(7.0f, 2.0f) == -1.0f);
    Require(remainderf_nid_postfix(-5.0f, 2.0f) == -1.0f && remainderf_nid_postfix(5.5f, 2.0f) == -0.5f);
    Require(remainderf_nid_postfix(6.0f, 3.0f) == 0.0f && !std::signbit(remainderf_nid_postfix(6.0f, 3.0f)));
    Require(remainderf_nid_postfix(-6.0f, 3.0f) == 0.0f && std::signbit(remainderf_nid_postfix(-6.0f, 3.0f)));
    Require(remainderf_nid_postfix(3.0f, INFINITY) == 3.0f);
    Require(std::isnan(remainderf_nid_postfix(1.0f, 0.0f)) && std::isnan(remainderf_nid_postfix(INFINITY, 2.0f)));
    Require(std::isnan(remainderf_nid_postfix(NAN, 2.0f)) && std::isnan(remainderf_nid_postfix(2.0f, NAN)));
}

static void CheckExtendedLogStatus() {
    const RestoreFloatingPointState saved;
    for (auto logarithm : {logl_nid_postfix, log2l_nid_postfix, log10l_nid_postfix}) {
        for (long double x : {0.0L, -0.0L, -1.0L, -std::numeric_limits<long double>::infinity(), 1.0L}) {
            const unsigned flags = x == 0 ? 4u : x < 0 ? 1u : 0u;
            asm volatile("fnclex");
            _mm_setcsr(0x1fa0);
            errno = 37;
            const auto result = logarithm(x);
            Require((X87StatusWord() & 0x3fu) == flags);
            Require(_mm_getcsr() == (0x1fa0u | flags));
            if (x == 0) Require(errno == ERANGE && result == -INFINITY);
            else if (x < 0) Require(errno == EDOM && std::isnan(result));
            else Require(errno == 37 && result == 0);
        }
    }
}

static void CheckExtendedMath() {
    Require(ExtendedBits(atanl_nid_postfix(INFINITY), 0xc90fdaa22168c235ull, 0x3fff));
    Require(std::fabs(atanl_nid_postfix(1.0L) - 0.785398163397448309616L) < 1e-18L);
    Require(std::fabs(sinl_nid_postfix(0.5L) - 0.479425538604203000273L) < 1e-18L);
    Require(std::fabs(cosl_nid_postfix(0.5L) - 0.877582561890372716116L) < 1e-18L);
    Require(std::fabs(tanl_nid_postfix(0.5L) - 0.546302489843790513255L) < 1e-18L);
    Require(std::fabs(sinhl_nid_postfix(1.0L) - 1.17520119364380145688L) < 1e-18L);
    Require(std::fabs(coshl_nid_postfix(1.0L) - 1.54308063481524377848L) < 1e-18L);
    Require(std::fabs(tanhl_nid_postfix(0.5L) - 0.462117157260009758502L) < 1e-18L);
    Require(std::fabs(expl_nid_postfix(1.0L) - 2.71828182845904523536L) < 1e-18L);
    Require(std::fabs(logl_nid_postfix(2.0L) - 0.693147180559945309417L) < 1e-18L);
    Require(sinl_nid_postfix(0.0L) == 0.0L && std::signbit(sinl_nid_postfix(-0.0L)) && cosl_nid_postfix(0.0L) == 1.0L);
    Require(std::isnan(sinl_nid_postfix(INFINITY)) && std::isnan(cosl_nid_postfix(-INFINITY)) && std::isnan(tanl_nid_postfix(INFINITY)));
    Require(sinhl_nid_postfix(-INFINITY) == -INFINITY && coshl_nid_postfix(-INFINITY) == INFINITY && tanhl_nid_postfix(INFINITY) == 1.0L);
    Require(sinhl_nid_postfix(11358.0L) == INFINITY && std::isfinite(sinhl_nid_postfix(11356.0L)) && std::isfinite(coshl_nid_postfix(11356.0L)));
    Require(expl_nid_postfix(0.0L) == 1.0L && expl_nid_postfix(-INFINITY) == 0.0L && expl_nid_postfix(11357.0L) == INFINITY);
    Require(exp2l_nid_postfix(10.0L) == 1024.0L && exp2l_nid_postfix(-16446.0L) == 0.0L && exp2l_nid_postfix(16384.0L) == INFINITY);
    Require(ExtendedBits(exp2l_nid_postfix(-16445.0L), 1, 0) && ExtendedBits(exp2l_nid_postfix(-16444.0L), 2, 0));
    Require(logl_nid_postfix(1.0L) == 0.0L && logl_nid_postfix(0.0L) == -INFINITY && std::isnan(logl_nid_postfix(-1.0L)));
    Require(std::fabs(log10l_nid_postfix(1000.0L) - 3.0L) < 1e-18L && log10l_nid_postfix(1.0L) == 0.0L);
    Require(log10l_nid_postfix(0.0L) == -INFINITY && std::isnan(log10l_nid_postfix(-1.0L)));
    Require(powl_nid_postfix(2.0L, 64.0L) == 18446744073709551616.0L && powl_nid_postfix(-2.0L, 3.0L) == -8.0L);
    Require(powl_nid_postfix(0.0L, -1.0L) == INFINITY && powl_nid_postfix(1.0L, NAN) == 1.0L && std::isnan(powl_nid_postfix(-2.0L, 0.5L)));
    Require(ldexpl_nid_postfix(1.0L, 16383) == 0x1p16383L && ldexpl_nid_postfix(1.0L, 16384) == INFINITY && ldexpl_nid_postfix(3.0L, -2) == 0.75L);
    Require(ExtendedBits(ldexpl_nid_postfix(1.0L, -16445), 1, 0) && ldexpl_nid_postfix(1.0L, -16446) == 0.0L);
    const int errorBeforeLdexpl = errno;
    errno = 97;
    Require(ldexpl_nid_postfix(1.0L, 16384) == INFINITY && ldexpl_nid_postfix(1.0L, -16446) == 0.0L && errno == 97);
    errno = errorBeforeLdexpl;
    Require(truncl_nid_postfix(2.7L) == 2.0L && truncl_nid_postfix(-2.7L) == -2.0L && ExtendedBits(truncl_nid_postfix(-0.5L), 0, 0x8000));
    Require(truncl_nid_postfix(9223372036854775807.5L) == 9223372036854775807.0L && truncl_nid_postfix(-INFINITY) == -INFINITY);
    Require(logb_nid_postfix(8.0) == 3.0 && logb_nid_postfix(0.75) == -1.0 && logb_nid_postfix(0x1p-1074) == -1074.0);
    Require(logb_nid_postfix(0.0) == -INFINITY && logb_nid_postfix(-INFINITY) == INFINITY && std::isnan(logb_nid_postfix(NAN)));
    Require(remainder_nid_postfix(5.0, 3.0) == -1.0 && remainder_nid_postfix(7.0, 2.0) == -1.0 && remainder_nid_postfix(5.0, 2.0) == 1.0);
    Require(std::signbit(remainder_nid_postfix(-4.0, 2.0)) && remainder_nid_postfix(1.0, INFINITY) == 1.0);
    Require(std::isnan(remainder_nid_postfix(1.0, 0.0)) && std::isnan(remainder_nid_postfix(INFINITY, 1.0)));
}

static void CheckExp2fConsoleBits() {
    constexpr struct {
        std::uint32_t input;
        std::uint32_t expected;
        int error;
    } cases[] = {
        {0x3d00010bu, 0x3f82cd8du, 0}, {0x3f000303u, 0x3fb5066du, 0}, {0x40a0051bu, 0x42000e29u, 0}, {0x42f0070cu, 0x7b813a1bu, 0},
        {0xbf400909u, 0x3f183437u, 0}, {0xc2f00b14u, 0x037c3073u, 0}, {0x00000000u, 0x3f800000u, 0}, {0x80000000u, 0x3f800000u, 0},
        {0x33000000u, 0x3f800000u, 0}, {0x3f800000u, 0x40000000u, 0}, {0x42fe0000u, 0x7f000000u, 0}, {0x42ffffffu, 0x7f7fffa7u, 0},
        {0x43000000u, 0x7f800000u, ERANGE}, {0x7f7fffffu, 0x7f800000u, ERANGE}, {0x7f800000u, 0x7f800000u, 0}, {0xff800000u, 0x00000000u, 0},
        {0xc2fc0000u, 0x00800000u, 0}, {0xc3150000u, 0x00000001u, 0}, {0xc315ffffu, 0x00000001u, 0}, {0xc3160000u, 0x00000000u, ERANGE},
        {0xc3160001u, 0x00000000u, ERANGE}, {0xff7fffffu, 0x00000000u, ERANGE}, {0x7fc00001u, 0x7fc00001u, 0}, {0xffc00002u, 0xffc00002u, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(exp2f_nid_postfix(std::bit_cast<float>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}

static void CheckCoshProductConsole() {
    const RestoreFloatingPointState saved;
    Require(std::fesetenv(FE_DFL_ENV) == 0);
    const struct {
        double x;
        std::uint64_t results[4];
        int flags[4];
        int errors[4];
    } cases[] = {
        {0.0, {0x3ff0000000000000, 0x4000000000000000, 0x3fe0000000000000, 0}, {}, {}},
        {1.0, {0x3ff8b07551d9f550, 0x4008b07551d9f550, 0x3fe8b07551d9f550, 0},
            {FE_INEXACT, FE_INEXACT, FE_INEXACT, 0}, {}},
        {-1.0, {0x3ff8b07551d9f550, 0x4008b07551d9f550, 0x3fe8b07551d9f550, 0},
            {FE_INEXACT, FE_INEXACT, FE_INEXACT, 0}, {}},
        {10.0, {0x40c5829dd053712d, 0x40d5829dd053712d, 0x40b5829dd053712d, 0},
            {FE_INEXACT, FE_INEXACT, FE_INEXACT, 0}, {}},
        {88.0, {0x47cf1056dc7bf22d, 0x47df1056dc7bf22d, 0x47bf1056dc7bf22d, 0},
            {FE_INEXACT, FE_INEXACT, FE_INEXACT, 0}, {}},
        {89.0, {0x47e51c2cc3433802, 0x47f51c2cc3433802, 0x47d51c2cc3433802, 0},
            {FE_INEXACT, FE_INEXACT, FE_INEXACT, 0}, {}},
        {700.0, {0x7efd945df4f8ec8f, 0x7f0d945df4f8ec8f, 0x7eed945df4f8ec8f, 0},
            {FE_INEXACT, FE_INEXACT, FE_INEXACT, 0}, {}},
        {710.0, {0x7fe3e21a464507f9, 0x7ff0000000000000, 0x7fd3e21a464507f9, 0},
            {FE_INEXACT, FE_OVERFLOW | FE_INEXACT, FE_INEXACT, 0}, {0, ERANGE, 0, 0}},
        {std::numeric_limits<double>::infinity(), {0x7ff0000000000000, 0x7ff0000000000000, 0x7ff0000000000000, 0x7ff8000000000000},
            {0, 0, 0, FE_INVALID}, {0, 0, 0, EDOM}},
        {std::numeric_limits<double>::quiet_NaN(), {0x7ff8000000000000, 0x7ff8000000000000, 0x7ff8000000000000, 0x7ff8000000000000}, {}, {}},
    };
    constexpr double factors[]{1.0, 2.0, 0.5, 0.0};
    constexpr int reportedFlags = FE_INVALID | FE_OVERFLOW | FE_DIVBYZERO | FE_INEXACT;
    for (const auto& item : cases) {
        for (std::size_t index = 0; index < std::size(factors); ++index) {
            Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
            errno = 0;
            const auto result = std::bit_cast<std::uint64_t>(_Cosh_nid_postfix(item.x, factors[index]));
            const int error = errno;
            const int flags = std::fetestexcept(reportedFlags);
            const bool matches = result == item.results[index] && error == item.errors[index] && flags == item.flags[index];
            if (!matches) {
                std::fprintf(stderr, "_Cosh(%a, %a): result %016llx expected %016llx, errno %d expected %d, flags %x expected %x\n",
                    item.x, factors[index], static_cast<unsigned long long>(result), static_cast<unsigned long long>(item.results[index]),
                    error, item.errors[index], flags, item.flags[index]);
            }
            Require(matches);
        }
    }
}

static void CheckHyperbolic() {
    const double infinity = std::numeric_limits<double>::infinity();
    Require(_Cosh_nid_postfix(0.0, 2.0) == 2.0);
    Require(Near(_Cosh_nid_postfix(1.0, 2.0), 3.0861612696304874, 1e-15));
    Require(Near(_Cosh_nid_postfix(-1.0, -2.0), -3.0861612696304874, 1e-15));
    Require(std::isinf(_Cosh_nid_postfix(infinity, -1.0)) && std::signbit(_Cosh_nid_postfix(infinity, -1.0)));
    Require(std::isnan(_Cosh_nid_postfix(infinity, 0.0)));
    Require(Near(_Cosh_nid_postfix(711.0, 1e-300), 0x1.2190c08e2f1a4p+28, 1e-15));
    Require(_Cosh_nid_postfix(720.0, 0.0) == 0.0 && !std::signbit(_Cosh_nid_postfix(720.0, 0.0)));
    Require(_Cosh_nid_postfix(720.0, -0.0) == 0.0 && std::signbit(_Cosh_nid_postfix(720.0, -0.0)));
    errno = 0;
    Require(std::isinf(_Cosh_nid_postfix(710.0, 2.0)) && errno == ERANGE);
    errno = 0;
    Require(std::isnan(_Cosh_nid_postfix(infinity, 0.0)) && errno == EDOM);
    errno = 0;
    Require(std::isinf(_Cosh_nid_postfix(infinity, 1.0)) && std::isnan(_Cosh_nid_postfix(std::numeric_limits<double>::quiet_NaN(), 1.0)) && errno == 0);
    Require(Near(_Cosh_nid_postfix(710.0, 1.0), std::bit_cast<double>(0x7fe3e21a464507f9ull), 1e-15) && errno == 0);
    Require(_Sinh_nid_postfix(0.0, 2.0) == 0.0 && !std::signbit(_Sinh_nid_postfix(0.0, 2.0)) && std::signbit(_Sinh_nid_postfix(-0.0, 2.0)));
    Require(Near(_Sinh_nid_postfix(1.0, 2.0), 2.3504023872876028, 1e-15));
    Require(Near(_Sinh_nid_postfix(-1.0, 2.0), -2.3504023872876028, 1e-15));
    Require(Near(_Sinh_nid_postfix(20.0, 0.5), 121291298.85244757, 1e-15));
    Require(Near(_Sinh_nid_postfix(711.0, 1e-300), 0x1.2190c08e2f1a4p+28, 1e-15));
    Require(Near(_Sinh_nid_postfix(-711.0, 1e-300), -0x1.2190c08e2f1a4p+28, 1e-15));
    Require(_Sinh_nid_postfix(720.0, 0.0) == 0.0 && !std::signbit(_Sinh_nid_postfix(720.0, 0.0)));
    Require(std::signbit(_Sinh_nid_postfix(-720.0, 0.0)) && std::signbit(_Sinh_nid_postfix(720.0, -0.0)));
    errno = 0;
    Require(std::isinf(_Sinh_nid_postfix(710.0, 2.0)) && errno == ERANGE);
    errno = 0;
    Require(std::isinf(_Sinh_nid_postfix(-710.0, 2.0)) && std::signbit(_Sinh_nid_postfix(-710.0, 2.0)) && errno == ERANGE);
    errno = 0;
    Require(std::isnan(_Sinh_nid_postfix(infinity, 0.0)) && errno == EDOM);
    errno = 0;
    Require(std::isnan(_Sinh_nid_postfix(0.0, infinity)) && errno == EDOM);
    errno = 0;
    Require(std::isinf(_Sinh_nid_postfix(infinity, 1.0)) && std::signbit(_Sinh_nid_postfix(-infinity, 2.0)) && std::isinf(_Sinh_nid_postfix(1.0, infinity)));
    Require(std::isnan(_Sinh_nid_postfix(std::numeric_limits<double>::quiet_NaN(), 1.0)) && std::isnan(_Sinh_nid_postfix(1.0, std::numeric_limits<double>::quiet_NaN())) && errno == 0);
    Require(Near(_Sinh_nid_postfix(710.0, 1.0), std::bit_cast<double>(0x7fe3e21a464507f9ull), 1e-15) && errno == 0);
    Require(sinh_nid_postfix(0.) == 0. && std::signbit(sinh_nid_postfix(-0.)));
    Require(cosh_nid_postfix(0.) == 1. && coshf_nid_postfix(0.f) == 1.f);
    Require(asinh_nid_postfix(0.) == 0. && std::signbit(asinh_nid_postfix(-0.)) && std::signbit(asinhf_nid_postfix(-0.f)));
    Require(acosh_nid_postfix(1.) == 0. && acoshf_nid_postfix(1.f) == 0.f);
    Require(atanh_nid_postfix(0.) == 0. && atanh_nid_postfix(1.) == infinity && atanh_nid_postfix(-1.) == -infinity);
    Require(std::isnan(acosh_nid_postfix(0.5)) && std::isnan(acoshf_nid_postfix(0.5f)) && std::isnan(atanh_nid_postfix(2.)));
    Require(Near(sinh_nid_postfix(1.), 1.1752011936438014, 1e-15));
    for (const double x : {1., -1.}) {
        errno = 7;
        Require(std::bit_cast<std::uint64_t>(cosh_nid_postfix(x)) == 0x3ff8b07551d9f550ull && errno == 7);
    }
    for (const auto& [x, expected] : {std::pair{0x1p-56, 0x1p+0}, std::pair{0x1.3333333333333p-2, 0x1.0b9b4e0b6ec4cp+0},
             std::pair{0x1.5e66666666666p+4, 0x1.82afcca727c18p+30}, std::pair{0x1.68p+4, 0x1.604b68cf05f66p+31},
             std::pair{-0x1.91p+6, 0x1.8c39b9134bac4p+143}, std::pair{-0x1.63p+9, 0x1.3e21a464507fap+1023},
             std::pair{0x1.633ce8fb9aa5dp+9, 0x1.ffffffec77d3ap+1023}}) {
        errno = 7;
        Require(std::bit_cast<std::uint64_t>(cosh_nid_postfix(x)) == std::bit_cast<std::uint64_t>(expected) && errno == 7);
    }
    errno = 7;
    Require(std::isinf(cosh_nid_postfix(0x1.633d70a3d70a4p+9)) && errno == ERANGE);
    errno = 7;
    Require(std::isinf(cosh_nid_postfix(-INFINITY)) && std::isnan(cosh_nid_postfix(NAN)) && errno == 7);
    Require(Near(coshf_nid_postfix(1.f), 1.5430806348152437, 1e-6));
    Require(Near(asinh_nid_postfix(1.), 0.881373587019543, 1e-15));
    Require(Near(asinhf_nid_postfix(1.f), 0.881373587019543, 1e-6));
    Require(Near(acosh_nid_postfix(2.), 1.3169578969248166, 1e-15));
    Require(Near(acoshf_nid_postfix(2.f), 1.3169578969248166, 1e-6));
    Require(Near(atanh_nid_postfix(0.5), 0.5493061443340549, 1e-15));
    Require(sinh_nid_postfix(1e-300) == 1e-300 && asinh_nid_postfix(1e-300) == 1e-300 && atanh_nid_postfix(1e-300) == 1e-300);
    Require(std::isfinite(cosh_nid_postfix(710.4)) && std::isfinite(sinh_nid_postfix(-710.4)) && sinh_nid_postfix(-710.4) < 0.);
    Require(Near(asinh_nid_postfix(-1e300), -691.4686750787736, 1e-15));
    Require(Near(acosh_nid_postfix(1e300), 691.4686750787736, 1e-15));
}

static void CheckAsinhfMsunBoundaries() {
    Require(std::bit_cast<std::uint32_t>(asinhf_nid_postfix(0.0f)) == 0x00000000u);
    Require(std::bit_cast<std::uint32_t>(asinhf_nid_postfix(-0.0f)) == 0x80000000u);
    for (const std::uint32_t bits : {0x317fffffu, 0x31800000u, 0x3fffffffu, 0x40000000u,
                                     0x40000001u, 0x4d800000u, 0x4d800001u, 0x7f7fffffu}) {
        const float x = std::bit_cast<float>(bits);
        Require(Near(asinhf_nid_postfix(x), std::asinh(static_cast<double>(x)), 1e-6));
        Require(Near(asinhf_nid_postfix(-x), std::asinh(-static_cast<double>(x)), 1e-6));
    }
    Require(std::isinf(asinhf_nid_postfix(INFINITY)) && asinhf_nid_postfix(INFINITY) > 0.0f);
    Require(std::isinf(asinhf_nid_postfix(-INFINITY)) && asinhf_nid_postfix(-INFINITY) < 0.0f);
    Require(std::isnan(asinhf_nid_postfix(std::numeric_limits<float>::quiet_NaN())));
    Require(std::bit_cast<std::uint32_t>(asinhf_nid_postfix(0x1.ab8ef4p+1f)) == 0x3ff5dff0u);
    Require(std::bit_cast<std::uint32_t>(asinhf_nid_postfix(-0x1.4f2858p+6f)) == 0xc0a3e33eu);
}

static void CheckAcoshfDomainEnvironment() {
    const RestoreFloatingPointState saved;
    const unsigned savedCsr = _mm_getcsr();
    const struct {
        std::uint32_t input;
        std::uint32_t result;
        unsigned raised;
        unsigned x87Raised;
        int error;
    } cases[] = {
        {0x00000000u, 0xffc00000u, 1u, 1u, EDOM},
        {0x80000000u, 0xffc00000u, 1u, 1u, EDOM},
        {0x3f000000u, 0xffc00000u, 1u, 1u, EDOM},
        {0x3f7fffffu, 0xffc00000u, 1u, 1u, EDOM},
        {0xbf800000u, 0xffc00000u, 1u, 1u, EDOM},
        {0xff800000u, 0xffc00000u, 1u, 1u, EDOM},
        {0xffc00001u, 0xffc00001u, 1u, 1u, EDOM},
        {0xff800001u, 0xffc00001u, 1u, 1u, EDOM},
        {0x3f800000u, 0x00000000u, 0u, 0u, 1234},
        {0x7f800000u, 0x7f800000u, 0u, 0u, 1234},
        {0x7fc00001u, 0x7fc00001u, 0u, 0u, 1234},
        {0x7f800001u, 0x7fc00001u, 1u, 0u, 1234},
    };
    const int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    float (APS5_VABI * volatile call)(float) = acoshf_nid_postfix;
    for (unsigned mode = 0; mode != 4; ++mode) {
        for (unsigned denorm = 0; denorm != 4; ++denorm) {
            const unsigned control = 0x1f80u | (mode << 13u) | ((denorm & 1u) ? 0x40u : 0u) | ((denorm & 2u) ? 0x8000u : 0u);
            for (std::uint16_t sticky : {0u, 5u, 32u}) {
                for (const auto& item : cases) {
                    Require(std::fesetenv(FE_DFL_ENV) == 0 && std::fesetround(rounding[mode]) == 0);
                    Require(fesetexceptflag_nid_postfix(&sticky, 0x3f) == 0);
                    _mm_setcsr(control | sticky);
                    GuestFloatingPointEnvironment before;
                    Require(fegetenv_nid_postfix(&before) == 0 && (before.status & 0x3fu) == sticky);
                    errno = 1234;
                    const auto result = std::bit_cast<std::uint32_t>(call(std::bit_cast<float>(item.input)));
                    const int error = errno;
                    GuestFloatingPointEnvironment after;
                    Require(fegetenv_nid_postfix(&after) == 0);
                    if (result != item.result || after.mxcsr != (control | sticky | item.raised) || (after.status & 0x3fu) != (sticky | item.x87Raised) || after.control != before.control || error != item.error) {
                        std::fprintf(stderr, "acoshf domain: input=%08llx mode=%u denorm=%u sticky=%u bits=%08llx csr=%x x87=%x errno=%d\n", static_cast<unsigned long long>(item.input), mode, denorm, sticky, static_cast<unsigned long long>(result), after.mxcsr, after.status, error);
                        Require(false);
                    }
                }
            }
        }
    }
    _mm_setcsr(savedCsr);
}

static void CheckAcoshfMsunBoundaries() {
    Require(acoshf_nid_postfix(1.0f) == 0.0f && !std::signbit(acoshf_nid_postfix(1.0f)));
    errno = EINTR;
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(std::isnan(acoshf_nid_postfix(0.5f)) && errno == EDOM && (std::fetestexcept(FE_INVALID) & FE_INVALID) != 0);
    for (const std::uint32_t bits : {0x3f800001u, 0x3fffffffu, 0x40000000u, 0x40000001u,
                                     0x4d7fffffu, 0x4d800000u, 0x4d800001u, 0x7f7fffffu}) {
        const float x = std::bit_cast<float>(bits);
        Require(Near(acoshf_nid_postfix(x), std::acosh(static_cast<double>(x)), 1e-6));
    }
    Require(std::isinf(acoshf_nid_postfix(INFINITY)) && acoshf_nid_postfix(INFINITY) > 0.0f);
    Require(std::isnan(acoshf_nid_postfix(-INFINITY)));
    Require(std::isnan(acoshf_nid_postfix(std::numeric_limits<float>::quiet_NaN())));
    const RestoreFloatingPointState saved;
    const unsigned savedCsr = _mm_getcsr();
    const struct {
        std::uint32_t input;
        std::uint32_t result[4];
        unsigned raised;
    } cases[] = {
        {0x3f800000u, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}, 0u},
        {0x3f800001u, {0x39ffffffu, 0x39ffffffu, 0x3a000001u, 0x39ffffffu}, 32u},
        {0x3fffffffu, {0x3fa89213u, 0x3fa89212u, 0x3fa89214u, 0x3fa89212u}, 32u},
        {0x40000000u, {0x3fa89214u, 0x3fa89213u, 0x3fa89214u, 0x3fa89213u}, 32u},
        {0x40000001u, {0x3fa89215u, 0x3fa89214u, 0x3fa89215u, 0x3fa89214u}, 32u},
        {0x40000002u, {0x3fa89216u, 0x3fa89215u, 0x3fa89217u, 0x3fa89215u}, 32u},
        {0x40000003u, {0x3fa89217u, 0x3fa89217u, 0x3fa89218u, 0x3fa89217u}, 32u},
        {0x4d7fffffu, {0x41a0cf66u, 0x41a0cf65u, 0x41a0cf66u, 0x41a0cf65u}, 32u},
        {0x4d800000u, {0x41a0cf66u, 0x41a0cf64u, 0x41a0cf66u, 0x41a0cf64u}, 32u},
        {0x4d800001u, {0x41a0cf66u, 0x41a0cf65u, 0x41a0cf67u, 0x41a0cf65u}, 32u},
        {0x4d8050f2u, {0x41a0d473u, 0x41a0d472u, 0x41a0d474u, 0x41a0d472u}, 32u},
        {0x7f7fffffu, {0x42b2d4fcu, 0x42b2d4fbu, 0x42b2d4fdu, 0x42b2d4fbu}, 32u},
    };
    const int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    float (APS5_VABI * volatile call)(float) = acoshf_nid_postfix;
    for (unsigned mode = 0; mode != 4; ++mode) {
        for (unsigned denorm = 0; denorm != 4; ++denorm) {
            const unsigned control = 0x1f80u | (mode << 13u) | ((denorm & 1u) ? 0x40u : 0u) | ((denorm & 2u) ? 0x8000u : 0u);
            for (std::uint16_t sticky : {0u, 5u, 32u}) {
                for (const auto& item : cases) {
                    Require(std::fesetenv(FE_DFL_ENV) == 0 && std::fesetround(rounding[mode]) == 0);
                    Require(fesetexceptflag_nid_postfix(&sticky, 0x3f) == 0);
                    _mm_setcsr(control | sticky);
                    GuestFloatingPointEnvironment before;
                    Require(fegetenv_nid_postfix(&before) == 0 && (before.status & 0x3fu) == sticky);
                    errno = 1234;
                    const auto result = std::bit_cast<std::uint32_t>(call(std::bit_cast<float>(item.input)));
                    const int error = errno;
                    GuestFloatingPointEnvironment after;
                    Require(fegetenv_nid_postfix(&after) == 0);
                    if (result != item.result[mode] || after.mxcsr != (control | sticky | item.raised) || (after.status & 0x3fu) != sticky || after.control != before.control || error != 1234) {
                        std::fprintf(stderr, "acoshf positive: input=%08llx mode=%u denorm=%u sticky=%u bits=%08llx expected=%08llx csr=%x x87=%x errno=%d\n", static_cast<unsigned long long>(item.input), mode, denorm, sticky, static_cast<unsigned long long>(result), static_cast<unsigned long long>(item.result[mode]), after.mxcsr, after.status, error);
                        Require(false);
                    }
                }
            }
        }
    }
    _mm_setcsr(savedCsr);

}

static void CheckCoshfTinyFlags() {
    for (const std::uint32_t magnitude : {0x00000001u, 0x007fffffu, 0x00800000u, 0x0f000000u, 0x32ffffffu, 0x33000000u, 0x34000000u, 0x35400000u, 0x39000000u, 0x397fffffu}) {
        for (const std::uint32_t sign : {0u, 0x80000000u}) {
            asm volatile("fnclex");
            _mm_setcsr(_mm_getcsr() & ~0x3fu);
            *__error_nid_postfix() = 0;
            Require(std::bit_cast<std::uint32_t>(coshf_nid_postfix(std::bit_cast<float>(magnitude | sign))) == 0x3f800000u);
            Require(((_mm_getcsr() | X87StatusWord()) & 0x3d) == 0x20);
            Require(*__error_nid_postfix() == 0);
        }
    }
    for (const float zero : {0.0f, -0.0f}) {
        asm volatile("fnclex");
        _mm_setcsr(_mm_getcsr() & ~0x3fu);
        Require(coshf_nid_postfix(zero) == 1.0f);
        Require(((_mm_getcsr() | X87StatusWord()) & 0x3f) == 0);
    }
    asm volatile("fnclex");
    _mm_setcsr(_mm_getcsr() & ~0x3fu);
}

static void CheckCoshfMsunBoundaries() {
    static constexpr struct {
        std::uint32_t input;
        std::uint32_t output;
    } cases[] = {
        {0x00000000u, 0x3f800000u},
        {0x80000000u, 0x3f800000u},
        {0x00000001u, 0x3f800000u},
        {0x397fffffu, 0x3f800000u},
        {0x39800000u, 0x3f800000u},
        {0x3eb17217u, 0x3f87c3b6u},
        {0x3eb17218u, 0x3f87c3b6u},
        {0x3f800000u, 0x3fc583aau},
        {0xbf800000u, 0x3fc583aau},
        {0x410fffffu, 0x457d389cu},
        {0x41100000u, 0x457d38acu},
        {0x42b17216u, 0x7effff04u},
        {0x42b17217u, 0x7effff84u},
        {0x42b17218u, 0x7f000002u},
        {0x42b2d4fbu, 0x7f7fff6cu},
        {0x42b2d4fcu, 0x7f7fffecu},
        {0xc2b2d4fcu, 0x7f7fffecu},
    };
    for (const auto& test : cases)
        Require(std::bit_cast<std::uint32_t>(coshf_nid_postfix(std::bit_cast<float>(test.input))) == test.output);
    Require(std::bit_cast<std::uint32_t>(coshf_nid_postfix(std::bit_cast<float>(0x42b2d4fdu))) == 0x7f800000u);
    Require(std::bit_cast<std::uint32_t>(coshf_nid_postfix(INFINITY)) == 0x7f800000u);
    Require(std::bit_cast<std::uint32_t>(coshf_nid_postfix(-INFINITY)) == 0x7f800000u);
    Require(std::bit_cast<std::uint32_t>(coshf_nid_postfix(std::bit_cast<float>(0x7fc12345u))) == 0x7fc12345u);
    const auto clearFlags = [] {
        asm volatile("fnclex");
        _mm_setcsr(_mm_getcsr() & ~0x3fu);
    };
    for (const std::uint32_t bits : {0x42b2d4fdu, 0x42b30000u, 0xc2b30000u, 0x42b40000u, 0x7f7fffffu}) {
        clearFlags();
        *__error_nid_postfix() = 0;
        Require(std::bit_cast<std::uint32_t>(coshf_nid_postfix(std::bit_cast<float>(bits))) == 0x7f800000u);
        Require(*__error_nid_postfix() == 34);
        Require((X87StatusWord() & 0x3f) == 0x28 && (_mm_getcsr() & 0x3f) == 0x28);
    }
    for (const std::uint32_t bits : {0x42b2d4fcu, 0x7f800000u, 0xff800000u, 0x7fc00000u}) {
        clearFlags();
        *__error_nid_postfix() = 0;
        static_cast<void>(coshf_nid_postfix(std::bit_cast<float>(bits)));
        Require(*__error_nid_postfix() == 0 && (X87StatusWord() & 0x08) == 0 && (_mm_getcsr() & 0x08) == 0);
    }
    clearFlags();
}

struct MeasuredScaledSine {
    float x;
    float y;
    std::uint32_t bits;
};

constexpr MeasuredScaledSine MeasuredScaledSines[] = {
    {0x1.c34368p-1f, 0x1.fffffep+127f, 0x7f7fffffu},
    {0x1p+3f, 0x1.5af1d8p+66f, 0x65fc7f3bu},
    {0x1p+3f, 0x1p-140f, 0x000ba800u},
    {0x1p+3f, 0x1p-149f, 0x00000800u},
    {0x1.4p+3f, 0x1p-140f, 0x00560000u},
    {0x1.4p+3f, 0x1p-149f, 0x00002000u},
    {0x1.4p+4f, 0x1p-140f, 0x07678000u},
    {0x1.4p+4f, 0x1p-149f, 0x03000000u},
    {0x1.9p+5f, 0x1p-140f, 0x1d0c8000u},
    {0x1.9p+5f, 0x1p-149f, 0x18800000u},
    {0x1.6p+6f, 0x1p-140f, 0x38788000u},
    {0x1.6p+6f, 0x1p-149f, 0x34000000u},
    {0x1.68p+6f, 0x1p-140f, 0x39e58000u},
    {0x1.68p+6f, 0x1p-149f, 0x35800000u},
    {0x1.9p+6f, 0x1.16c2p-133f, 0x44a80180u},
    {0x1.9p+6f, 0x1p-140f, 0x411a4000u},
    {0x1.9p+6f, 0x1p-149f, 0x3c800000u},
    {0x1.2cp+7f, 0x1p-140f, 0x65298000u},
    {0x1.2cp+7f, 0x1p-149f, 0x60800000u},
    {0x1.68p+7f, 0x1p-140f, 0x7ace0000u},
    {0x1.68p+7f, 0x1p-149f, 0x76800000u},
    {0x1.74e9c2p+7f, 0x1p-140f, 0x7f800000u},
    {0x1.74e9c4p+7f, 0x1p-140f, 0x7f800000u},
    {0x1.74e9c6p+7f, 0x1p-140f, 0x7f800000u},
    {0x1.7cp+7f, 0x1p-149f, 0x7d800000u},
    {0x1.8163c8p+7f, 0x1p-149f, 0x7f800000u},
    {0x1.8163cap+7f, 0x1p-149f, 0x7f800000u},
    {0x1.8163ccp+7f, 0x1p-149f, 0x7f800000u},
};

static void CheckScaledSineBits() {
    const struct {
        float x;
        float y;
        float expected;
    } cases[] = {
        {-0x1.004c8ep-15f, 3.0f, -0x1.8072d4p-14f},
        {0x1.1c89aep-18f, 3.0f, 0x1.aace84p-17f},
        {-0x1.6a06eap-2f, 3.0f, -0x1.153648p+0f},
        {-0x1.99be9p-2f, 2.0f, -0x1.a4c436p-1f},
        {0x1.913af8p-1f, 0.5f, 0x1.bb939ep-2f},
        {0x1p+2f, 1.0f, 0x1.b4a37ep+4f},
        {0x1.1d374cp+2f, 0.5f, 0x1.58b1e6p+4f},
        {-0x1.b81f22p+4f, 0.5f, -0x1.9b9826p+37f},
        {0x1.b265fep+5f, 3.0f, 0x1.e56528p+78f},
        {0x1.64dcc6p+6f, 0.5f, 0x1.a3072p+126f},
    };
    for (const auto& test : cases)
        Require(std::bit_cast<std::uint32_t>(_FSinh_nid_postfix(test.x, test.y)) == std::bit_cast<std::uint32_t>(test.expected));

    const RestoreFloatingPointState saved;
    for (const unsigned control : {0x1f80u, 0x1fc0u, 0x9f80u, 0x9fc0u}) {
        _mm_setcsr(control);
        errno = 37;
        for (const std::uint32_t bits : {0x00000001u, 0x000116c2u, 0x003671f7u, 0x007fffffu, 0x00800000u}) {
            const auto x = std::bit_cast<float>(bits);
            Require(std::bit_cast<std::uint32_t>(_FSinh_nid_postfix(x, 1.0f)) == bits);
            Require(std::bit_cast<std::uint32_t>(_FSinh_nid_postfix(-x, 1.0f)) == (bits | 0x80000000u));
        }
        Require(errno == 37);
        const auto tiny = std::bit_cast<float>(0x000116c2u);
        Require(std::bit_cast<std::uint32_t>(_FSinh_nid_postfix(tiny, 0.5f)) == (control == 0x1f80u ? 0x00008b61u : 0u));
        Require(std::bit_cast<std::uint32_t>(_FSinh_nid_postfix(tiny, 2.0f)) == (control == 0x1f80u ? 0x00022d84u : 0u));
    }
}

static void CheckScaledCosineBits() {
    const struct {
        float x;
        std::array<std::uint32_t, 3> bits;
    } cases[] = {
        {0.0f, {0x3f800000u, 0x40000000u, 0x3f000000u}},
        {-0.0f, {0x3f800000u, 0x40000000u, 0x3f000000u}},
        {0.5f, {0x3f90560cu, 0x4010560cu, 0x3f10560cu}},
        {1.0f, {0x3fc583aau, 0x404583aau, 0x3f4583aau}},
        {-1.0f, {0x3fc583aau, 0x404583aau, 0x3f4583aau}},
        {2.0f, {0x4070c7d0u, 0x40f0c7d0u, 0x3ff0c7d0u}},
        {10.0f, {0x462c14eeu, 0x46ac14eeu, 0x45ac14eeu}},
        {88.0f, {0x7e7882b7u, 0x7ef882b7u, 0x7df882b7u}},
        {89.0f, {0x7f28e166u, 0x7f800000u, 0x7ea8e166u}},
        {90.0f, {0x7f800000u, 0x7f800000u, 0x7f658848u}},
        {1e-20f, {0x3f800000u, 0x40000000u, 0x3f000000u}},
        {3.0f, {0x41211525u, 0x41a11525u, 0x40a11525u}},
    };
    const float scales[] = {1.0f, 2.0f, 0.5f};
    const int rounding = std::fegetround();
    Require(std::fesetround(FE_TONEAREST) == 0);
    for (const auto& test : cases) {
        for (std::size_t index = 0; index < test.bits.size(); ++index) {
            const auto result = std::bit_cast<std::uint32_t>(_FCosh_nid_postfix(test.x, scales[index]));
            if (result != test.bits[index])
                std::fprintf(stderr, "_FCosh(%a, %a): got %08x, console %08x\n", static_cast<double>(test.x),
                    static_cast<double>(scales[index]), result, test.bits[index]);
            Require(result == test.bits[index]);
        }
    }
    Require(std::fesetround(rounding) == 0);
}

static void CheckLog10fLog2fConsoleBits() {
    constexpr struct {
        std::uint32_t input;
        std::uint32_t log10;
        std::uint32_t log2;
        int error;
    } cases[] = {
        {0x0000a53cu, 0xc220e895u, 0xc305a1b2u, 0}, {0x3f7f1a73u, 0xbac7bc3bu, 0xbba5e066u, 0}, {0x3f810f30u, 0x3b6a94c3u, 0x3c42d0beu, 0},
        {0x40400990u, 0x3ef45450u, 0x3fcae940u, 0}, {0x3f800000u, 0x00000000u, 0x00000000u, 0}, {0x42c80000u, 0x40000000u, 0x40d49a78u, 0},
        {0x40000000u, 0x3e9a209bu, 0x3f800000u, 0}, {0x41000000u, 0x3f6730e8u, 0x40400000u, 0}, {0x00000001u, 0xc23369f4u, 0xc3150000u, 0},
        {0x00800000u, 0xc217b818u, 0xc2fc0000u, 0}, {0x7f7fffffu, 0x421a209bu, 0x43000000u, 0}, {0x7f800000u, 0x7f800000u, 0x7f800000u, 0},
        {0x00000000u, 0xff800000u, 0xff800000u, 0}, {0x80000000u, 0xff800000u, 0xff800000u, 0}, {0x80000001u, 0xffc00000u, 0xffc00000u, EDOM},
        {0xbf800000u, 0xffc00000u, 0xffc00000u, EDOM}, {0xff800000u, 0xffc00000u, 0xffc00000u, EDOM}, {0x7fc00001u, 0x7fc00001u, 0x7fc00001u, 0},
        {0xffc00002u, 0xffc00002u, 0xffc00002u, EDOM}, {0x3f800001u, 0x335e5bd8u, 0x3438aa3au, 0}, {0x3f7fffffu, 0xb2de5bd9u, 0xb3b8aa3cu, 0},
    };
    for (const auto& item : cases) {
        const float x = std::bit_cast<float>(item.input);
        const int expected = item.error != 0 ? item.error : 1234;
        const bool invalid = item.error == EDOM;
        errno = 1234;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::bit_cast<std::uint32_t>(log10f_nid_postfix(x)) == item.log10 && errno == expected);
        Require((std::fetestexcept(FE_INVALID) != 0) == invalid && std::fetestexcept(FE_DIVBYZERO) == 0);
        errno = 1234;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::bit_cast<std::uint32_t>(log2f_nid_postfix(x)) == item.log2 && errno == expected);
        Require((std::fetestexcept(FE_INVALID) != 0) == invalid && std::fetestexcept(FE_DIVBYZERO) == 0);
    }
}

static void CheckBinaryExpScaling() {
    const RestoreFloatingPointState saved;
    auto check = []<typename T>(auto exponential, auto versionedScale, T one) {
        using Bits = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
        constexpr auto minimum = std::numeric_limits<T>::min_exponent - std::numeric_limits<T>::digits;
        constexpr auto maximum = std::numeric_limits<T>::max_exponent;
        constexpr auto infinity = std::numeric_limits<T>::infinity();
        auto run = [&](T x, T multiplier, std::int64_t offset, short kind, T expected, unsigned flags) {
            asm volatile("fnclex");
            const auto initial = (_mm_getcsr() & ~0x3fu) | 4u;
            _mm_setcsr(initial);
            errno = 37;
            const auto result = exponential(&x, multiplier, offset);
            Require(result == kind && std::bit_cast<Bits>(x) == std::bit_cast<Bits>(expected));
            Require(_mm_getcsr() == (initial | flags));
            Require((X87StatusWord() & 0x3fu) == flags);
            Require(errno == (flags ? ERANGE : 37));
        };
        Require(std::fesetround(FE_TONEAREST) == 0);
        const auto boundary = std::bit_cast<Bits>(std::numeric_limits<T>::epsilon() / 4);
        for (Bits input : {static_cast<Bits>(boundary - 1), boundary, static_cast<Bits>(boundary + 1)}) {
            for (auto initial : {0x1f84u, 0x9fc4u}) {
                auto value = std::bit_cast<T>(input);
                asm volatile("fnclex");
                _mm_setcsr(initial);
                errno = 37;
                const auto kind = exponential(&value, std::numeric_limits<T>::denorm_min(), 0);
                const bool multiply = input >= boundary;
                const bool flushed = multiply && initial == 0x9fc4u;
                const unsigned expected = flushed ? 0x30u : multiply ? 0x22u : 0x20u;
                Require(_mm_getcsr() == (initial | expected));
                Require((X87StatusWord() & 0x3fu) == (flushed ? 0x30u : 0u));
                Require(errno == (flushed ? ERANGE : 37) && kind == (flushed ? 0 : -1));
                Require(std::bit_cast<Bits>(value) == (flushed ? 0u : 1u));
            }
        }
        for (auto mode : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO}) {
            Require(std::fesetround(mode) == 0);
            for (auto flush : {0u, 0x8040u}) {
                _mm_setcsr((_mm_getcsr() & ~0x8040u) | flush);
                for (auto y : {one, -one}) {
                    const T zero = std::copysign(T(0), y);
                    const T tiny = std::copysign(std::numeric_limits<T>::denorm_min(), y);
                    const bool away = y > 0 ? mode == FE_UPWARD : mode == FE_DOWNWARD;
                    run(0, y, maximum, 1, std::copysign(infinity, y), 0x28);
                    run(0, y, minimum - 2, 0, zero, 0x30);
                    run(0, y, minimum - 1, away ? -1 : 0, away ? tiny : zero, away ? 0u : 0x30u);
                    run(0, y, minimum, -1, tiny, 0);
                    run(0, tiny, -minimum, -1, y, 0);
                    T scaled = y;
                    Require(versionedScale(&scaled, minimum - 1) == 0);
                    Require(std::bit_cast<Bits>(scaled) == std::bit_cast<Bits>(zero));
                }
                if (!flush) {
                    const auto tiny = std::numeric_limits<T>::denorm_min();
                    for (auto x : {T(-30000), -infinity, infinity, T(30000)}) {
                        const unsigned flags = x == T(30000) ? 0x28u : 0u;
                        asm volatile("fnclex");
                        const auto initial = (_mm_getcsr() & ~0x3fu) | 4u;
                        _mm_setcsr(initial);
                        errno = 37;
                        auto value = x;
                        const auto kind = exponential(&value, tiny, 0);
                        Require(kind == (x > 0) && value == (x > 0 ? infinity : T(0)));
                        Require(_mm_getcsr() == (initial | flags | 2u));
                        Require((X87StatusWord() & 0x3fu) == flags && errno == (flags ? ERANGE : 37));
                    }
                }
                for (int step = 0; step <= 3; ++step) {
                    const bool wraps = step < 3;
                    run(2, one, std::numeric_limits<std::int64_t>::max() - step, wraps ? 0 : 1,
                        wraps ? T(0) : infinity, wraps ? 0x30u : 0x28u);
                    run(-2, one, std::numeric_limits<std::int64_t>::min() + step, wraps ? 1 : 0,
                        wraps ? infinity : T(0), wraps ? 0x28u : 0x30u);
                }
            }
        }
    };
    check(_Exp_nid_postfix, _ZNSt8__sce_v27_DscaleEPdl_nid_postfix, 1.0);
    check(_FExp_nid_postfix, _ZNSt8__sce_v28_FDscaleEPfl_nid_postfix, 1.0f);
}

static void CheckScaledHyperbolic() {
    const int rounding = std::fegetround();
    Require(std::fesetround(FE_TONEAREST) == 0);
    unsigned checks = 0;
    for (bool sine : {true, false}) {
        const auto function = sine ? _FSinh_nid_postfix : _FCosh_nid_postfix;
        const char* name = sine ? "_FSinh" : "_FCosh";
        const auto checkValue = [&](float x, float y) {
            const long double value = sine ? std::sinh(static_cast<long double>(x)) : std::cosh(static_cast<long double>(x));
            float expected = static_cast<float>(value * static_cast<long double>(y));
            bool exact = expected == 0.0f || std::isinf(expected);
            for (const auto& measured : MeasuredScaledSines) {
                if ((sine || measured.x >= 8.675f) && measured.x == std::fabs(x) && measured.y == std::fabs(y)) {
                    const bool negative = sine ? std::signbit(x) != std::signbit(y) : std::signbit(y);
                    expected = std::bit_cast<float>(measured.bits | (negative ? 0x80000000u : 0u));
                    exact = true;
                }
            }
            std::feclearexcept(FE_ALL_EXCEPT);
            errno = 12345;
            const float result = function(x, y);
            const auto actualBits = std::bit_cast<std::uint32_t>(result);
            const auto expectedBits = std::bit_cast<std::uint32_t>(expected);
            const auto distance = actualBits > expectedBits ? actualBits - expectedBits : expectedBits - actualBits;
            if ((exact ? actualBits != expectedBits : !std::isfinite(result) || distance > 2) ||
                (std::isfinite(expected) && (std::fetestexcept(FE_OVERFLOW | FE_INVALID) != 0 || errno != 12345))) {
                std::fprintf(stderr, "%s(%a, %a): got %08x, expected %08x, errno %d, flags %x\n",
                    name, static_cast<double>(x), static_cast<double>(y), actualBits, expectedBits, errno, std::fetestexcept(StandardExceptions));
                std::abort();
            }
            ++checks;
        };
        checkValue(90.0f, 1e-20f);
        checkValue(100.0f, 1e-40f);
        const float magnitudes[] = {0.0f, 0x1p-126f, 0.001f, 0.5f, 1.0f, 4.0f, 7.0f, 8.0f, 10.0f, 20.0f, 50.0f, 88.0f, 90.0f, 100.0f, 150.0f, 180.0f, 190.0f, 193.0f};
        const float scales[] = {0.0f, 0x1p-149f, 0x1p-140f, 0x1p-126f, 1e-20f, 0.5f, 1.0f, 1e20f, std::numeric_limits<float>::max()};
        for (float magnitude : magnitudes) {
            for (float scale : scales) {
                for (float xSign : {1.0f, -1.0f}) {
                    for (float ySign : {1.0f, -1.0f}) checkValue(magnitude * xSign, scale * ySign);
                }
            }
        }
        for (float scale : scales) {
            if (scale == 0.0f) continue;
            for (long double target : {static_cast<long double>(std::numeric_limits<float>::max()), 0x1p-150L}) {
                if (!sine && target < scale) continue;
                const long double ratio = target / static_cast<long double>(scale);
                const float boundary = static_cast<float>(sine ? std::asinh(ratio) : std::acosh(ratio));
                float magnitude = std::nextafter(std::nextafter(boundary, -INFINITY), -INFINITY);
                for (unsigned neighbor = 0; neighbor != 5; ++neighbor) {
                    for (float xSign : {1.0f, -1.0f}) {
                        for (float ySign : {1.0f, -1.0f}) checkValue(magnitude * xSign, scale * ySign);
                    }
                    magnitude = std::nextafter(magnitude, INFINITY);
                }
            }
        }
        const auto checkSpecial = [&](float x, float y, std::uint32_t expectedBits, int error, int flags) {
            std::feclearexcept(FE_ALL_EXCEPT);
            std::feraiseexcept(FE_DIVBYZERO);
            errno = 12345;
            const float result = function(x, y);
            const int raised = std::fetestexcept(StandardExceptions);
            if (std::bit_cast<std::uint32_t>(result) != expectedBits || errno != error || raised != (FE_DIVBYZERO | flags)) {
                std::fprintf(stderr, "%s special (%a, %a): got %08x, expected %08x, errno %d, flags %x\n",
                    name, static_cast<double>(x), static_cast<double>(y), std::bit_cast<std::uint32_t>(result), expectedBits, errno, raised);
                std::abort();
            }
            ++checks;
        };
        const float infinity = std::numeric_limits<float>::infinity();
        for (float sign : {1.0f, -1.0f}) {
            checkSpecial(sign * infinity, 0.0f, 0x7fc00000u, EDOM, FE_INVALID);
            checkSpecial(sign * 100.0f, 0.0f, sine && sign < 0 ? 0x80000000u : 0u, 12345, 0);
            checkSpecial(sign * 100.0f, -0.0f, sine && sign < 0 ? 0u : 0x80000000u, 12345, 0);
            checkSpecial(sign * 1.0f, infinity, sine && sign < 0 ? 0xff800000u : 0x7f800000u, 12345, 0);
        }
        for (std::uint32_t bits : {0x7fc12345u, 0xffc54321u, 0x7fa12345u, 0xffa54321u}) {
            const float nan = std::bit_cast<float>(bits);
            checkSpecial(nan, 0.0f, bits, 12345, 0);
            checkSpecial(infinity, nan, bits, 12345, 0);
            checkSpecial(nan, std::bit_cast<float>(0x7fc99999u), bits, 12345, 0);
        }
        checkSpecial(0.0f, infinity, sine ? 0x7fc00000u : 0x7f800000u, sine ? EDOM : 12345, sine ? FE_INVALID : 0);
        checkSpecial(1.0f, std::numeric_limits<float>::max(), 0x7f800000u, 12345, FE_OVERFLOW | FE_INEXACT);
        checkSpecial(100.0f, 1.0f, 0x7f800000u, ERANGE, FE_OVERFLOW | FE_INEXACT);
        for (int mode : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO}) {
            Require(std::fesetround(mode) == 0);
            checkSpecial(std::numeric_limits<float>::max(), 0x1p-149f, 0x7f800000u, ERANGE, FE_OVERFLOW | FE_INEXACT);
        }
        Require(std::fesetround(FE_TONEAREST) == 0);
        if (sine) checkSpecial(0x1p-126f, 0x1p-149f, 0u, 12345, FE_UNDERFLOW | FE_INEXACT);
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(std::fesetround(rounding) == 0);
    std::printf("Scaled hyperbolic checks: %u\n", checks);
}

static void CheckSinhf() {
    const float infinity = std::numeric_limits<float>::infinity();
    const struct { std::uint32_t input; std::uint32_t output; } cases[] = {
        {0x00000000u, 0x00000000u}, {0x80000000u, 0x80000000u}, {0x00000001u, 0x00000001u}, {0x39000000u, 0x39000000u},
        {0x3e800000u, 0x3e815667u}, {0xbf000000u, 0xbf056680u}, {0x3f800000u, 0x3f966cfeu}, {0xbf800000u, 0xbf966cfeu},
        {0x40000000u, 0x40681e7bu}, {0x41100000u, 0x457d38acu}, {0xc1a00000u, 0xcd675844u}, {0x42b17217u, 0x7effff84u},
        {0x42b20000u, 0x7f28e166u}, {0xc2b20000u, 0xff28e166u}, {0x42b2d4fcu, 0x7f7fffecu},
        {0x7f800000u, 0x7f800000u}, {0xff800000u, 0xff800000u},
    };
    for (const auto& test : cases) {
        *__error_nid_postfix() = 12345;
        const float result = sinhf_nid_postfix(std::bit_cast<float>(test.input));
        if (std::bit_cast<std::uint32_t>(result) != test.output || *__error_nid_postfix() != 12345) {
            std::fprintf(stderr, "Guest sinhf failed for %08x\n", test.input);
            std::abort();
        }
    }
    Require(std::isnan(sinhf_nid_postfix(std::numeric_limits<float>::quiet_NaN())) && *__error_nid_postfix() == 12345);
    Require(Near(sinhf_nid_postfix(1.f), 1.1752011936438014, 1e-6) && Near(sinhf_nid_postfix(-2.f), -3.626860407847019, 1e-6));
    Require(Near(sinhf_nid_postfix(0.25f), 0.25261231680816831, 1e-6) && Near(sinhf_nid_postfix(20.f), 242582597.70489514, 1e-6));
    for (const std::uint32_t input : {0x42b2d4fdu, 0x42c80000u, 0x7f7fffffu}) {
        for (const std::uint32_t sign : {0u, 0x80000000u}) {
            std::feclearexcept(FE_ALL_EXCEPT);
            *__error_nid_postfix() = 0;
            const float result = sinhf_nid_postfix(std::bit_cast<float>(input | sign));
            Require(result == (sign != 0 ? -infinity : infinity) && *__error_nid_postfix() == ERANGE);
            Require(std::fetestexcept(FE_OVERFLOW) != 0);
        }
    }
    *__error_nid_postfix() = 0;
}

static void CheckAtanhf() {
    const struct { std::uint32_t input; std::uint32_t output; } cases[] = {
        {0x00000000u, 0x00000000u}, {0x80000000u, 0x80000000u}, {0x00000001u, 0x00000001u}, {0x0da24260u, 0x0da24260u},
        {0x31000000u, 0x31000000u}, {0xb1000000u, 0xb1000000u}, {0x31800000u, 0x31800000u}, {0x35800000u, 0x35800000u},
        {0x3dcccccdu, 0x3dcd7c9eu}, {0x3e800000u, 0x3e82c578u}, {0xbe800000u, 0xbe82c578u}, {0x3eaaaaaau, 0x3eb17217u},
        {0x3eaaaaabu, 0x3eb17218u}, {0x3effffffu, 0x3f0c9f53u}, {0x3f000000u, 0x3f0c9f54u}, {0xbf000000u, 0xbf0c9f54u},
        {0x3f199999u, 0x3f317217u}, {0x3f19999au, 0x3f317218u}, {0x3f400000u, 0x3f791396u}, {0xbf400000u, 0xbf791396u},
        {0x3f666666u, 0x3fbc71afu}, {0x3f7fffefu, 0x40e7ed6du}, {0x3f7fffffu, 0x410aa123u}, {0xbf7fffffu, 0xc10aa123u},
    };
    for (const auto& test : cases) {
        *__error_nid_postfix() = 12345;
        const float result = atanhf_nid_postfix(std::bit_cast<float>(test.input));
        if (std::bit_cast<std::uint32_t>(result) != test.output || *__error_nid_postfix() != 12345) {
            std::fprintf(stderr, "Guest atanhf failed for %08x\n", test.input);
            std::abort();
        }
    }
    for (const std::uint32_t input : {0x3f800000u, 0xbf800000u}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        *__error_nid_postfix() = 0;
        const float result = atanhf_nid_postfix(std::bit_cast<float>(input));
        Require(std::bit_cast<std::uint32_t>(result) == (input | 0x7f800000u) && *__error_nid_postfix() == ERANGE);
        Require(std::fetestexcept(FE_DIVBYZERO) != 0);
    }
    for (const std::uint32_t input : {0x3f800001u, 0xbf800001u, 0x3fc00000u, 0xbfc00000u, 0x7f7fffffu, 0x7f800000u, 0xff800000u, 0x7fc00000u, 0xffc00000u}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        *__error_nid_postfix() = 0;
        Require(std::isnan(atanhf_nid_postfix(std::bit_cast<float>(input))) && *__error_nid_postfix() == EDOM);
        Require(std::fetestexcept(FE_INVALID) != 0);
    }
    for (const std::uint32_t input : {0x3f800001u, 0x40000000u, 0x7f800000u, 0xff800000u}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        *__error_nid_postfix() = 0;
        Require(std::bit_cast<std::uint32_t>(atanhf_nid_postfix(std::bit_cast<float>(input))) == 0xffc00000u && *__error_nid_postfix() == EDOM);
        Require(std::fetestexcept(FE_INVALID) != 0 && std::fetestexcept(FE_DIVBYZERO) == 0);
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    *__error_nid_postfix() = 0;
    Require(std::bit_cast<std::uint32_t>(atanhf_nid_postfix(std::bit_cast<float>(0x7fc00001u))) == 0x7fc00001u && *__error_nid_postfix() == EDOM);
    Require(std::fetestexcept(FE_INVALID) != 0);
    *__error_nid_postfix() = 0;
}

static void CheckLog1pf() {
    const struct { std::uint32_t input; double expected; } cases[] = {
        {0x00000000u, 0.0}, {0x80000000u, -0.0}, {0x00000001u, 0x1p-149},
        {0x33800000u, 0x1p-24}, {0xb3800000u, -0x1p-24},
        {0x3e4ccccdu, 0.1823215567939546}, {0x3f000000u, 0.4054651081081644},
        {0x3f800000u, 0.6931471805599453}, {0x41200000u, 2.3978952727983707},
        {0xbf7fffffu, -16.63553227383404},
    };
    for (const auto& test : cases) {
        const float input = std::bit_cast<float>(test.input);
        const float result = log1pf_nid_postfix(input);
        Require(std::abs(static_cast<double>(result) - test.expected) <= std::max(1e-45, std::abs(test.expected) * 2e-7));
        if (input == 0.0f) Require(std::signbit(result) == std::signbit(input));
    }
    Require(std::isinf(log1pf_nid_postfix(-1.0f)) && log1pf_nid_postfix(-1.0f) < 0.0f);
    Require(std::isnan(log1pf_nid_postfix(-2.0f)));
    Require(log1pf_nid_postfix(std::numeric_limits<float>::infinity()) == std::numeric_limits<float>::infinity());
    Require(std::isnan(log1pf_nid_postfix(std::numeric_limits<float>::quiet_NaN())));
}

static void CheckLog1pfBitExact() {
    const struct { std::uint32_t input; std::uint32_t expected; } cases[] = {
        {0x00000000u, 0x00000000u},
        {0x80000000u, 0x80000000u},
        {0x00000001u, 0x00000001u},
        {0x80000001u, 0x80000001u},
        {0x337fffffu, 0x337fffffu},
        {0x33800000u, 0x33800000u},
        {0x33800001u, 0x33800001u},
        {0xb37fffffu, 0xb37fffffu},
        {0xb3800000u, 0xb3800000u},
        {0xb3800001u, 0xb3800001u},
        {0xb3000001u, 0xb3000001u},
        {0xb7904001u, 0xb7904052u},
        {0xb7ffffffu, 0xb800007fu},
        {0xb8000000u, 0xb8000080u},
        {0xb8000001u, 0xb8000081u},
        {0x37ffffffu, 0x37fffeffu},
        {0x38000000u, 0x37ffff00u},
        {0x38000001u, 0x37ffff02u},
        {0xbe95f618u, 0xbeb17216u},
        {0xbe95f619u, 0xbeb17217u},
        {0xbe95f61au, 0xbeb17218u},
        {0xbea00000u, 0xbebfd7d2u},
        {0xbf000000u, 0xbf317218u},
        {0xbf400000u, 0xbfb17218u},
        {0xbf7ffffeu, 0xc17f1402u},
        {0xbf7fffffu, 0xc1851592u},
        {0x3ed413cfu, 0x3eb1721au},
        {0x3ed413d0u, 0x3eb1721au},
        {0x3ed413d1u, 0x3eb1721bu},
        {0x3f800000u, 0x3f317218u},
        {0x40000000u, 0x3f8c9f54u},
        {0x40400000u, 0x3fb17218u},
        {0x59ffffffu, 0x4212f27cu},
        {0x5a000000u, 0x4212f27cu},
        {0x5a000001u, 0x4212f27cu},
        {0x7f7fffffu, 0x42b17218u},
    };
    for (const auto& test : cases) {
        const std::uint32_t result = std::bit_cast<std::uint32_t>(log1pf_nid_postfix(std::bit_cast<float>(test.input)));
        Require(result == test.expected);
    }
}

static void CheckFloatClassification() {
    Require(_FInf_nid_postfix.bits[0] == 0x7f800000u && _FNan_nid_postfix.bits[0] == 0x7fc00000u);
    for (int word = 1; word < 4; ++word) Require(_FInf_nid_postfix.bits[word] == 0 && _FNan_nid_postfix.bits[word] == 0);
    const struct { std::uint32_t bits; short code; } cases[] = {
        {0x00000000u, 0}, {0x80000000u, 0}, {0x00000001u, -2}, {0x807fffffu, -2}, {0x00800000u, -1},
        {0xbf800000u, -1}, {0x7f7fffffu, -1}, {0x7f800000u, 1}, {0xff800000u, 1}, {0x7f800001u, 2},
        {0x7fc00000u, 2}, {0xff810000u, 2}, {0x7f810000u, 2},
    };
    for (const auto& test : cases) {
        float value;
        std::memcpy(&value, &test.bits, sizeof(value));
        if (_FDtest_nid_postfix(&value) != test.code) {
            std::fprintf(stderr, "Guest _FDtest failed for %08x\n", test.bits);
            std::abort();
        }
        if (__fpclassifyf_nid_postfix(value) != test.code) {
            std::fprintf(stderr, "Guest __fpclassifyf failed for %08x\n", test.bits);
            std::abort();
        }
    }
    Require(_FDtest_nid_postfix(reinterpret_cast<const float*>(&_FInf_nid_postfix)) == 1);
    Require(_FDtest_nid_postfix(reinterpret_cast<const float*>(&_FNan_nid_postfix)) == 2);
}

static void RequireBytes(const void* constant, std::initializer_list<unsigned char> expected) {
    unsigned char bytes[16];
    std::memcpy(bytes, constant, sizeof(bytes));
    int index = 0;
    for (const unsigned char byte : expected) Require(bytes[index++] == byte);
    while (index < 16) Require(bytes[index++] == 0);
}

static void CheckLogfConsoleBits() {
    constexpr struct {
        std::uint32_t input;
        std::uint32_t expected;
        int error;
    } cases[] = {
        {0x00000983u, 0xc2bef664u, 0}, {0x3e003791u, 0xc004f9cfu, 0}, {0x3f7f0a10u, 0xbb76666fu, 0}, {0x3f81086bu, 0x3c03adacu, 0},
        {0x40400de0u, 0x3f8ca894u, 0}, {0x5f00a041u, 0x422eb14eu, 0}, {0x3f800000u, 0x00000000u, 0}, {0x40000000u, 0x3f317218u, 0},
        {0x00000001u, 0xc2ce8ed0u, 0}, {0x00800000u, 0xc2aeac50u, 0}, {0x7f7fffffu, 0x42b17218u, 0}, {0x7f800000u, 0x7f800000u, 0},
        {0x3f800001u, 0x33ffffffu, 0}, {0x3f7fffffu, 0xb3800000u, 0}, {0x7fc00001u, 0x7fc00001u, 0},
        {0x00000000u, 0xff800000u, ERANGE}, {0x80000000u, 0xff800000u, ERANGE}, {0x80000001u, 0xffc00000u, EDOM},
        {0xbf800000u, 0xffc00000u, EDOM}, {0xff800000u, 0xffc00000u, EDOM}, {0xffc00002u, 0xffc00002u, EDOM},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(logf_nid_postfix(std::bit_cast<float>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}

static void CheckFrexpfEnvironment() {
    constexpr struct {
        std::uint32_t input;
        std::uint32_t fraction;
        int exponent;
    } cases[] = {
        {0x00000000u, 0x00000000u, 0}, {0x80000000u, 0x80000000u, 0},
        {0x00000001u, 0x3f000000u, -148}, {0x80000001u, 0xbf000000u, -148},
        {0x007fffffu, 0x3f7ffffeu, -126}, {0x807fffffu, 0xbf7ffffeu, -126},
        {0x00800000u, 0x3f000000u, -125}, {0x80800000u, 0xbf000000u, -125},
        {0x3f000000u, 0x3f000000u, 0}, {0x3f800000u, 0x3f000000u, 1},
        {0xbf800000u, 0xbf000000u, 1}, {0x41400000u, 0x3f400000u, 4},
        {0x7f7fffffu, 0x3f7fffffu, 128}, {0xff7fffffu, 0xbf7fffffu, 128},
        {0x7f800000u, 0x7f800000u, 0}, {0xff800000u, 0xff800000u, 0},
        {0x7f800001u, 0x7f800001u, 0}, {0xff800001u, 0xff800001u, 0},
        {0x7fc01234u, 0x7fc01234u, 0}, {0xffc01234u, 0xffc01234u, 0},
    };
    std::fenv_t saved;
    Require(std::fegetenv(&saved) == 0);
    const unsigned savedCsr = _mm_getcsr();
    constexpr int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    const int savedError = *__error_nid_postfix();
    for (unsigned mode = 0; mode != 4; ++mode) {
        for (unsigned denorm = 0; denorm != 4; ++denorm) {
            const unsigned control = 0x1f80u | (mode << 13) | ((denorm & 1u) ? 0x40u : 0u) | ((denorm & 2u) ? 0x8000u : 0u);
            for (const unsigned sticky : {0u, 5u, 32u}) {
                for (const auto& item : cases) {
                    Require(std::fesetenv(FE_DFL_ENV) == 0);
                    Require(std::fesetround(rounding[mode]) == 0);
                    *__error_nid_postfix() = 97;
                    _mm_setcsr(control | sticky);
                    int exponent = 77;
                    const auto fraction = std::bit_cast<std::uint32_t>(frexpf_nid_postfix(std::bit_cast<float>(item.input), &exponent));
                    const unsigned after = _mm_getcsr();
                    const bool subnormal = (item.input & 0x7fffffffu) != 0 && (item.input & 0x7fffffffu) < 0x00800000u;
                    const bool flushed = subnormal && (denorm & 1u) != 0;
                    const unsigned flags = sticky | (subnormal && !flushed ? 2u : 0u);
                    const auto expectedFraction = flushed ? (item.input & 0x80000000u) | 0x3f000000u : item.fraction;
                    const int expectedExponent = flushed ? -151 : item.exponent;
                    if (fraction != expectedFraction || exponent != expectedExponent || after != (control | flags) || *__error_nid_postfix() != 97) {
                        std::fprintf(stderr, "frexpf input=%08x mode=%u denorm=%u sticky=%u fraction=%08x exponent=%d csr=%x\n", item.input, mode, denorm, sticky, fraction, exponent, after);
                        std::abort();
                    }
                }
            }
        }
    }
    Require(std::fesetenv(&saved) == 0);
    _mm_setcsr(savedCsr);
    *__error_nid_postfix() = savedError;
}

static void CheckDinkumwareConstants() {
    RequireBytes(&_Inf_nid_postfix, {0, 0, 0, 0, 0, 0, 0xf0, 0x7f});
    RequireBytes(&_Denorm_nid_postfix, {1});
    RequireBytes(&_Hugeval_nid_postfix, {0, 0, 0, 0, 0, 0, 0xf0, 0x7f});
    RequireBytes(&_Nan_nid_postfix, {0, 0, 0, 0, 0, 0, 0xf8, 0x7f});
    RequireBytes(&_Snan_nid_postfix, {1, 0, 0, 0, 0, 0, 0xf0, 0x7f});
    RequireBytes(&_FDenorm_nid_postfix, {1});
    RequireBytes(&_FSnan_nid_postfix, {1, 0, 0x80, 0x7f});
    RequireBytes(&_LDenorm_nid_postfix, {1});
    RequireBytes(&_LInf_nid_postfix, {0, 0, 0, 0, 0, 0, 0, 0x80, 0xff, 0x7f});
    RequireBytes(&_LNan_nid_postfix, {0, 0, 0, 0, 0, 0, 0, 0xc0, 0xff, 0x7f});
    RequireBytes(&_LSnan_nid_postfix, {1, 0, 0, 0, 0, 0, 0, 0x80, 0xff, 0x7f});
    Require(_Dtest_nid_postfix(&_Denorm_nid_postfix._Double) == -2 && _Denorm_nid_postfix._Double == std::numeric_limits<double>::denorm_min());
    Require(_Dtest_nid_postfix(&_Hugeval_nid_postfix._Double) == 1 && _Hugeval_nid_postfix._Double == HUGE_VAL);
    Require(_Dtest_nid_postfix(&_Nan_nid_postfix._Double) == 2 && _Dtest_nid_postfix(&_Snan_nid_postfix._Double) == 2);
    Require(_FDtest_nid_postfix(reinterpret_cast<const float*>(&_FDenorm_nid_postfix)) == -2);
    Require(_FDtest_nid_postfix(reinterpret_cast<const float*>(&_FSnan_nid_postfix)) == 2);
    Require(_LDenorm_nid_postfix._Long_double == std::numeric_limits<long double>::denorm_min());
    Require(_LInf_nid_postfix._Long_double == std::numeric_limits<long double>::infinity());
    Require(std::isnan(_LNan_nid_postfix._Long_double) && std::isnan(_LSnan_nid_postfix._Long_double));
}

static void CheckMissingClassificationExports() {
    const float infinity = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Require(isnanf_nid_postfix(nan) == 1);
    Require(isnanf_nid_postfix(infinity) == 0 && isnanf_nid_postfix(-infinity) == 0);
    Require(isnanf_nid_postfix(0.f) == 0 && isnanf_nid_postfix(-1.f) == 0);

    const long double negativeNan = std::copysign(std::numeric_limits<long double>::quiet_NaN(), -1.L);
    Require(__signbitl_nid_postfix(0.L) == 0 && __signbitl_nid_postfix(-0.L) == 0x8000);
    Require(__signbitl_nid_postfix(1.L) == 0 && __signbitl_nid_postfix(-1.L) == 0x8000);
    Require(__signbitl_nid_postfix(std::numeric_limits<long double>::infinity()) == 0);
    Require(__signbitl_nid_postfix(-std::numeric_limits<long double>::infinity()) == 0x8000);
    Require(__signbitl_nid_postfix(negativeNan) == 0x8000);
    Require(__signbit_nid_postfix(0.0) == 0 && __signbit_nid_postfix(-0.0) == 0x8000 && __signbit_nid_postfix(-1e-310) == 0x8000);
    Require(__signbit_nid_postfix(std::copysign(std::numeric_limits<double>::quiet_NaN(), -1.0)) == 0x8000);
    Require(__signbitf_nid_postfix(1.f) == 0 && __signbitf_nid_postfix(-0.f) == 0x8000 && __signbitf_nid_postfix(-infinity) == 0x8000);
    Require(__signbitf_nid_postfix(nan) == 0 && __signbitf_nid_postfix(std::copysign(nan, -1.f)) == 0x8000);
}

static void CheckFloatMathExports() {
    Require(ceilf_nid_postfix(2.25f) == 3.f && ceilf_nid_postfix(-2.25f) == -2.f);
    Require(floorf_nid_postfix(2.75f) == 2.f && floorf_nid_postfix(-2.25f) == -3.f);
    Require(truncf_nid_postfix(2.75f) == 2.f && truncf_nid_postfix(-2.75f) == -2.f);
    Require(ceilf_nid_postfix(2.f) == 2.f && floorf_nid_postfix(-2.f) == -2.f && truncf_nid_postfix(2.f) == 2.f);
    Require(std::bit_cast<std::uint32_t>(ceilf_nid_postfix(-0.f)) == 0x80000000u);
    Require(std::bit_cast<std::uint32_t>(floorf_nid_postfix(-0.f)) == 0x80000000u);
    Require(std::bit_cast<std::uint32_t>(truncf_nid_postfix(-0.f)) == 0x80000000u);
    Require(ceilf_nid_postfix(std::numeric_limits<float>::infinity()) == std::numeric_limits<float>::infinity());
    Require(floorf_nid_postfix(-std::numeric_limits<float>::infinity()) == -std::numeric_limits<float>::infinity());
    Require(std::isnan(ceilf_nid_postfix(std::numeric_limits<float>::quiet_NaN())));

    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double infinity = std::numeric_limits<double>::infinity();
    Require(isnan_nid_postfix(nan) == 1 && isnan_nid_postfix(infinity) == 0 && isnan_nid_postfix(0.0) == 0);
    Require(isnan_nid_postfix(-nan) == 1 && isnan_nid_postfix(-1.0) == 0);
    Require(isinf_nid_postfix(infinity) == 1 && isinf_nid_postfix(-infinity) == 1);
    Require(isinf_nid_postfix(nan) == 0 && isinf_nid_postfix(1.0) == 0);
}

static void CheckIntegerAbsAndDivision() {
    for (auto function : {labs_nid_postfix, llabs_nid_postfix, imaxabs_nid_postfix}) {
        Require(function(-5) == 5 && function(7) == 7 && function(0) == 0);
        Require(function(-0x100000000ll) == 0x100000000ll);
        Require(function(INT64_MAX) == INT64_MAX && function(INT64_MIN) == INT64_MIN);
    }
    const auto small = imaxdiv_nid_postfix(-7, 2);
    Require(small.quot == -3 && small.rem == -1);
    const auto large = imaxdiv_nid_postfix(0x123456789abll, -0x1000);
    Require(large.quot == -0x12345678ll && large.rem == 0x9abll);
}

static void CheckFrexpEnvironment() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t fraction;
        int exponent;
    } cases[] = {
        {0x0000000000000000ull, 0x0000000000000000ull, 0},
        {0x8000000000000000ull, 0x8000000000000000ull, 0},
        {0x0000000000000001ull, 0x3fe0000000000000ull, -1073},
        {0x8000000000000001ull, 0xbfe0000000000000ull, -1073},
        {0x000fffffffffffffull, 0x3feffffffffffffeull, -1022},
        {0x800fffffffffffffull, 0xbfeffffffffffffeull, -1022},
        {0x0010000000000000ull, 0x3fe0000000000000ull, -1021},
        {0x8010000000000000ull, 0xbfe0000000000000ull, -1021},
        {0x3fe0000000000000ull, 0x3fe0000000000000ull, 0},
        {0x3ff0000000000000ull, 0x3fe0000000000000ull, 1},
        {0xbff0000000000000ull, 0xbfe0000000000000ull, 1},
        {0x4028000000000000ull, 0x3fe8000000000000ull, 4},
        {0x7fefffffffffffffull, 0x3fefffffffffffffull, 1024},
        {0xffefffffffffffffull, 0xbfefffffffffffffull, 1024},
        {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0},
        {0xfff0000000000000ull, 0xfff0000000000000ull, 0},
        {0x7ff0000000000001ull, 0x7ff0000000000001ull, 0},
        {0xfff0000000000001ull, 0xfff0000000000001ull, 0},
        {0x7ff8000000001234ull, 0x7ff8000000001234ull, 0},
        {0xfff8000000001234ull, 0xfff8000000001234ull, 0},
    };
    std::fenv_t saved;
    Require(std::fegetenv(&saved) == 0);
    const unsigned savedCsr = _mm_getcsr();
    constexpr int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    const int savedError = *__error_nid_postfix();
    for (unsigned mode = 0; mode != 4; ++mode) {
        for (unsigned denorm = 0; denorm != 4; ++denorm) {
            const unsigned control = 0x1f80u | (mode << 13) | ((denorm & 1u) ? 0x40u : 0u) | ((denorm & 2u) ? 0x8000u : 0u);
            for (const unsigned sticky : {0u, 5u, 32u}) {
                for (const auto& item : cases) {
                    Require(std::fesetenv(FE_DFL_ENV) == 0);
                    Require(std::fesetround(rounding[mode]) == 0);
                    *__error_nid_postfix() = 97;
                    _mm_setcsr(control | sticky);
                    int exponent = 77;
                    const auto fraction = std::bit_cast<std::uint64_t>(frexp_nid_postfix(std::bit_cast<double>(item.input), &exponent));
                    const unsigned after = _mm_getcsr();
                    const bool subnormal = (item.input & 0x7fffffffffffffffull) != 0 && (item.input & 0x7fffffffffffffffull) < 0x0010000000000000ull;
                    const bool flushed = subnormal && (denorm & 1u) != 0;
                    const unsigned flags = sticky | (subnormal && !flushed ? 2u : 0u);
                    const auto expectedFraction = flushed ? (item.input & 0x8000000000000000ull) | 0x3fe0000000000000ull : item.fraction;
                    const int expectedExponent = flushed ? -1076 : item.exponent;
                    if (fraction != expectedFraction || exponent != expectedExponent || after != (control | flags) || *__error_nid_postfix() != 97) {
                        std::fprintf(stderr, "frexp input=%016llx mode=%u denorm=%u sticky=%u fraction=%016llx exponent=%d csr=%x\n", static_cast<unsigned long long>(item.input), mode, denorm, sticky, static_cast<unsigned long long>(fraction), exponent, after);
                        std::abort();
                    }
                }
            }
        }
    }
    Require(std::fesetenv(&saved) == 0);
    _mm_setcsr(savedCsr);
    *__error_nid_postfix() = savedError;
}

static void CheckScaling() {
    Require(scalbnl_nid_postfix(3.0L, 4) == 48.0L && scalbnl_nid_postfix(1.0L, -16445) == 0x1p-16445L);
    Require(scalbnl_nid_postfix(1.0L, 16384) == std::numeric_limits<long double>::infinity());
    Require(significandf_nid_postfix(12.0f) == 1.5f && significandf_nid_postfix(-0.375f) == -1.5f);
    Require(significandf_nid_postfix(0x1p-149f) == 1.0f);
    Require(std::signbit(significandf_nid_postfix(-0.0f)) && significandf_nid_postfix(-0.0f) == 0.0f);
    Require(significandf_nid_postfix(std::numeric_limits<float>::infinity()) == std::numeric_limits<float>::infinity());
    Require(std::isnan(significandf_nid_postfix(std::numeric_limits<float>::quiet_NaN())));
    Require(significand_nid_postfix(12.0) == 1.5 && significand_nid_postfix(-0.375) == -1.5);
    Require(significand_nid_postfix(0x1p-1074) == 1.0);
    Require(std::signbit(significand_nid_postfix(-0.0)) && significand_nid_postfix(-0.0) == 0.0);
    Require(significand_nid_postfix(std::numeric_limits<double>::infinity()) == std::numeric_limits<double>::infinity());
    Require(std::isnan(significand_nid_postfix(std::numeric_limits<double>::quiet_NaN())));
}

static bool Near(long double actual, long double expected) {
    return std::fabs(actual - expected) <= std::fabs(expected) * 1e-17L;
}

static void CheckAcosfSubnormalFlags() {
    const RestoreFloatingPointState saved;
    for (unsigned mode : {0x1f84u, 0x1fc4u, 0x9f84u, 0x9fc4u}) {
        for (unsigned rounding : {0u, 0x2000u, 0x4000u, 0x6000u}) {
            const auto expected = (rounding & 0x2000u) ? 0x3fc90fdau : 0x3fc90fdbu;
            for (std::uint32_t bits : {1u, 0x807fffffu, 0x00800000u}) {
                asm volatile("fnclex");
                _mm_setcsr(mode | rounding);
                errno = 37;
                const float result = acosf_nid_postfix(std::bit_cast<float>(bits));
                Require(std::bit_cast<std::uint32_t>(result) == expected && errno == 37);
                Require(_mm_getcsr() == (mode | rounding | 0x20u));
                Require((X87StatusWord() & 0x3fu) == 0);
            }
        }
    }
}

static void CheckAcosfMsun() {
    Require(std::bit_cast<std::uint32_t>(acosf_nid_postfix(std::bit_cast<float>(0x3d58d031u))) == 0x3fc2488au);
    Require(std::bit_cast<std::uint32_t>(acosf_nid_postfix(std::bit_cast<float>(0x3f00b99au))) == 0x3f859f4fu);
    Require(std::bit_cast<std::uint32_t>(acosf_nid_postfix(std::bit_cast<float>(0xbf00b99au))) == 0x40064033u);
    Require(std::bit_cast<std::uint32_t>(acosf_nid_postfix(1.0f)) == 0u);
    Require(std::bit_cast<std::uint32_t>(acosf_nid_postfix(-1.0f)) == 0x40490fdbu);
    Require(std::bit_cast<std::uint32_t>(acosf_nid_postfix(std::bit_cast<float>(0x32800000u))) == 0x3fc90fdbu);
}

struct ExtendedBitCase {
    std::uint64_t inputMantissa;
    std::uint16_t inputSignExponent;
    std::uint64_t outputMantissa;
    std::uint16_t outputSignExponent;
};

template <std::size_t Count>
static void RequireExtendedBitCases(const char* name, long double(APS5_VABI* function)(long double), const ExtendedBitCase (&cases)[Count]) {
    for (const ExtendedBitCase& test : cases) {
        const long double input = MakeExtended(test.inputMantissa, test.inputSignExponent);
        if (!ExtendedBits(function(input), test.outputMantissa, test.outputSignExponent)) {
            std::fprintf(stderr, "Guest %s failed for %La\n", name, input);
            std::abort();
        }
    }
}

static bool RaisesOnly(long double (APS5_VABI* function)(long double), long double input, int flag, std::uint64_t mantissa, std::uint16_t signExponent, int error = 0) {
    std::feclearexcept(FE_ALL_EXCEPT);
    *__error_nid_postfix() = 0;
    const long double result = function(input);
    return ExtendedBits(result, mantissa, signExponent) && std::fetestexcept(flag) != 0 && *__error_nid_postfix() == error;
}

static void CheckTinySinhl() {
    const RestoreFloatingPointState saved;
    constexpr long double cutoff = 0x1p-33L;
    for (const long double magnitude : {0x1p-79L, MakeExtended(0xffffffffffffffffull, 0x3fdd), cutoff, 0x1.8p-33L}) {
        const int flags = FE_DIVBYZERO | (magnitude < cutoff ? 0 : FE_INEXACT);
        for (const long double input : {magnitude, -magnitude}) {
            Require(std::feclearexcept(FE_ALL_EXCEPT) == 0);
            Require(std::feraiseexcept(FE_DIVBYZERO) == 0);
            Require(sinhl_nid_postfix(input) == input);
            Require(std::fetestexcept(FE_ALL_EXCEPT) == flags);
        }
    }
}

static void CheckLongDoubleExponentialHyperbolic() {
    const long double infinity = std::numeric_limits<long double>::infinity();
    const long double nan = std::numeric_limits<long double>::quiet_NaN();
    constexpr std::uint64_t one = 0x8000000000000000ull;
    Require(ExtendedBits(expl_nid_postfix(-infinity), 0, 0));
    Require(ExtendedBits(expl_nid_postfix(infinity), one, 0x7fff));
    Require(std::isnan(expl_nid_postfix(nan)) && std::isnan(expl_nid_postfix(-nan)));
    Require(ExtendedBits(expl_nid_postfix(0.0L), one, 0x3fff) && ExtendedBits(expl_nid_postfix(-0.0L), one, 0x3fff));
    Require(ExtendedBits(expl_nid_postfix(MakeExtended(one, 0x3fb4)), one, 0x3fff));
    Require(ExtendedBits(expl_nid_postfix(MakeExtended(one, 0x3fb3)), one, 0x3fff));
    Require(ExtendedBits(expl_nid_postfix(MakeExtended(0xb17217f7d1cf79abull, 0x400c)), 0xffffffffffffcd88ull, 0x7ffe));
    Require(ExtendedBits(expl_nid_postfix(MakeExtended(0xb21dfe7f09e2baa9ull, 0xc00c)), 1, 0));
    Require(RaisesOnly(expl_nid_postfix, MakeExtended(0xb17217f7d1cf79acull, 0x400c), FE_OVERFLOW, one, 0x7fff, ERANGE));
    Require(RaisesOnly(expl_nid_postfix, MakeExtended(0xb21dfe7f09e2baaaull, 0xc00c), FE_UNDERFLOW, 0, 0, ERANGE));
    Require(RaisesOnly(expl_nid_postfix, 20000.0L, FE_OVERFLOW, one, 0x7fff, ERANGE));
    Require(RaisesOnly(expl_nid_postfix, -20000.0L, FE_UNDERFLOW, 0, 0, ERANGE));
    Require(ExtendedBits(sinhl_nid_postfix(0.0L), 0, 0) && ExtendedBits(sinhl_nid_postfix(-0.0L), 0, 0x8000));
    Require(std::isnan(sinhl_nid_postfix(nan)));
    CheckTinySinhl();
    Require(std::isnan(coshl_nid_postfix(nan)));
    Require(ExtendedBits(coshl_nid_postfix(0.0L), one, 0x3fff) && ExtendedBits(coshl_nid_postfix(-0.0L), one, 0x3fff));
    *__error_nid_postfix() = 12345;
    Require(ExtendedBits(sinhl_nid_postfix(infinity), one, 0x7fff) && ExtendedBits(sinhl_nid_postfix(-infinity), one, 0xffff));
    Require(ExtendedBits(coshl_nid_postfix(infinity), one, 0x7fff) && ExtendedBits(coshl_nid_postfix(-infinity), one, 0x7fff));
    Require(*__error_nid_postfix() == 12345);
    const long double lastFinite = MakeExtended(0xb174ddc031aec0e9ull, 0x400c);
    for (const long double input : {lastFinite, -lastFinite}) {
        Require(std::isfinite(sinhl_nid_postfix(input)) && *__error_nid_postfix() == 12345);
        Require(std::isfinite(coshl_nid_postfix(input)) && *__error_nid_postfix() == 12345);
    }
    const long double firstOverflow = MakeExtended(0xb174ddc031aec0eaull, 0x400c);
    for (const long double input : {firstOverflow, 12000.0L}) {
        Require(RaisesOnly(sinhl_nid_postfix, input, FE_OVERFLOW, one, 0x7fff, ERANGE));
        Require(RaisesOnly(sinhl_nid_postfix, -input, FE_OVERFLOW, one, 0xffff, ERANGE));
        Require(RaisesOnly(coshl_nid_postfix, input, FE_OVERFLOW, one, 0x7fff, ERANGE));
        Require(RaisesOnly(coshl_nid_postfix, -input, FE_OVERFLOW, one, 0x7fff, ERANGE));
    }
    Require(ExtendedBits(tanhl_nid_postfix(infinity), one, 0x3fff) && ExtendedBits(tanhl_nid_postfix(-infinity), one, 0xbfff));
    Require(std::isnan(tanhl_nid_postfix(nan)));
    Require(ExtendedBits(tanhl_nid_postfix(0.0L), 0, 0) && ExtendedBits(tanhl_nid_postfix(-0.0L), 0, 0x8000));
    Require(RaisesOnly(tanhl_nid_postfix, 100.0L, FE_INEXACT, one, 0x3fff));
    Require(RaisesOnly(tanhl_nid_postfix, -100.0L, FE_INEXACT, one, 0xbfff));
    Require(ExtendedBits(tanhl_nid_postfix(MakeExtended(one, 0x3fb0)), one, 0x3fb0));
    Require(ExtendedBits(tanhl_nid_postfix(MakeExtended(one, 0xbfb0)), one, 0xbfb0));
    const ExtendedBitCase explCases[] = {
        {0x8000000000000000ull, 0x3fff, 0xadf85458a2bb4a9bull, 0x4000}, {0x8000000000000000ull, 0xbfff, 0xbc5ab1b16779be36ull, 0x3ffd},
        {0x8000000000000000ull, 0x3ffe, 0xd3094c70f034de4dull, 0x3fff}, {0x998ee0327ad43a68ull, 0x4003, 0xced063cb23a929e1ull, 0x401a},
        {0xa200000000000000ull, 0xc003, 0xdc9ef0f13e51d695ull, 0x3fe1}, {0xaf08000000000000ull, 0x4008, 0x861276c1dc729570ull, 0x43f1},
        {0xb172000000000000ull, 0x400c, 0xfa13dba329dd768dull, 0x7ffe}, {0xb172147ae147ae14ull, 0x400c, 0xff212516b14a9f13ull, 0x7ffe},
        {0xb21d99999999999aull, 0xc00c, 0x0000000000000001ull, 0x0000}, {0xb21df5c28f5c28f6ull, 0xc00c, 0x0000000000000001ull, 0x0000},
        {0xf000000000000000ull, 0x4000, 0xaa159685133737a3ull, 0x4004}, {0xba60000000000000ull, 0xc008, 0xb165ec0dd639d81eull, 0x3bcb},
        {0x9c42666666666666ull, 0x400b, 0xf02fd10a51380d76ull, 0x5c2c}, {0x9c4599999999999aull, 0xc00b, 0xb6e653cda16c6d83ull, 0x23d0},
        {0x8000000000000000ull, 0x3fb3, 0x8000000000000000ull, 0x3fff}, {0x8000000000000000ull, 0x3fb2, 0x8000000000000000ull, 0x3fff},
        {0x8533333333333333ull, 0x4004, 0x83c200fad1f6abd4ull, 0x402f}, {0x999999999999999aull, 0xbffd, 0xbda6434e1be02747ull, 0x3ffe},
        {0xffff333333333333ull, 0x400b, 0xaa7c4b7c7b118b5full, 0x6e29}, {0x8000666666666666ull, 0xc00c, 0x9d5d02d926da8e6aull, 0x11d4},
        {0xabe2cccccccccccdull, 0x400c, 0xc9990b7517c873feull, 0x7dfd},
    };
    const ExtendedBitCase sinhlCases[] = {
        {0x8000000000000000ull, 0x3ffe, 0x8566807f31dcb652ull, 0x3ffe}, {0x8000000000000000ull, 0xbffe, 0x8566807f31dcb652ull, 0xbffe},
        {0x8000000000000000ull, 0x3fff, 0x966cfe2275cc12d4ull, 0x3fff}, {0xa000000000000000ull, 0x4000, 0xc19b466d85b696a0ull, 0x4001},
        {0xa000000000000000ull, 0x4003, 0xe758445b47401fcaull, 0x401a}, {0xff9999999999999aull, 0xc004, 0x91d64684b01d4611ull, 0xc05a},
        {0x8000000000000000ull, 0x4005, 0xa12cc167acbe6903ull, 0x405a}, {0xc880000000000000ull, 0x4005, 0xc61cdc89a5d620abull, 0x408e},
        {0xb172000000000000ull, 0x400c, 0xfa13dba329dd768dull, 0x7ffd}, {0xb174000000000000ull, 0x400c, 0xce2773666cc8cc68ull, 0x7ffe},
        {0xb174cccccccccccdull, 0x400c, 0xfbcc14c61aab4f91ull, 0x7ffe}, {0xa2425ff75e14fc32ull, 0x3f9b, 0xa2425ff75e14fc32ull, 0x3f9b},
        {0x8000000000000000ull, 0x3fd7, 0x8000000000000000ull, 0x3fd7}, {0x83126e978d4fdf3bull, 0x3ff5, 0x831270060e4f15eaull, 0x3ff5},
        {0xc000000000000000ull, 0x3ffe, 0xd283596e9e347f2full, 0x3ffe}, {0xe99999999999999aull, 0xc001, 0xb909937906bafce5ull, 0xc008},
        {0xa000000000000000ull, 0x4004, 0xd11069cbcb97545aull, 0x4037}, {0xc800000000000000ull, 0x4002, 0x8306292b260271efull, 0x4010},
        {0x8000000000000000ull, 0x3fde, 0x8000000000000000ull, 0x3fde}, {0x8000000000000000ull, 0x3fdd, 0x8000000000000000ull, 0x3fdd},
    };
    const ExtendedBitCase coshlCases[] = {
        {0x8000000000000000ull, 0x3ffe, 0x90560c3157468323ull, 0x3fff}, {0x8000000000000000ull, 0xbffe, 0x90560c3157468323ull, 0x3fff},
        {0x8000000000000000ull, 0x3fff, 0xc583aa8ecfaa8261ull, 0x3fff}, {0xa000000000000000ull, 0x4000, 0xc43bb72598551b35ull, 0x4001},
        {0xa000000000000000ull, 0x4003, 0xe758445b47402058ull, 0x401a}, {0xff9999999999999aull, 0xc004, 0x91d64684b01d4611ull, 0x405a},
        {0xa2425ff75e14fc32ull, 0x3f9b, 0x8000000000000000ull, 0x3fff}, {0x8000000000000000ull, 0x3fd7, 0x8000000000000000ull, 0x3fff},
        {0x83126e978d4fdf3bull, 0x3ff5, 0x80000431bdee0aafull, 0x3fff}, {0xc000000000000000ull, 0x3ffe, 0xa5b82e8f2eb53c3dull, 0x3fff},
        {0xe99999999999999aull, 0xc001, 0xb9099e8a70f7929aull, 0x4008}, {0xc800000000000000ull, 0x4002, 0x8306292b35a3e88full, 0x4010},
        {0x8000000000000000ull, 0x3fde, 0x8000000000000000ull, 0x3fff}, {0x8000000000000000ull, 0x3fdd, 0x8000000000000000ull, 0x3fff},
        {0x0000000000000000ull, 0x0000, 0x8000000000000000ull, 0x3fff}, {0x8000000000000000ull, 0xc000, 0xf0c7d06f96cde14aull, 0x4000},
    };
    const ExtendedBitCase tanhlCases[] = {
        {0x83126e978d4fdf3bull, 0x3ff5, 0x83126bba8b670fe3ull, 0x3ff5}, {0xcccccccccccccccdull, 0x3ffc, 0xca1cc1859d2c7ec0ull, 0x3ffc},
        {0xf5c28f5c28f5c28full, 0x3ffc, 0xf125cc3a759cc292ull, 0x3ffc}, {0x851eb851eb851eb8ull, 0x3ffd, 0x823306284c6aa0c6ull, 0x3ffd},
        {0x8000000000000000ull, 0x3ffe, 0xec9a9ebab4579b29ull, 0x3ffd}, {0xa000000000000000ull, 0x3fff, 0xd9291ddb596f713bull, 0x3ffe},
        {0xbeb851eb851eb852ull, 0x3fff, 0xe7404a52f6b0b074ull, 0x3ffe}, {0xc000000000000000ull, 0x3fff, 0xe7b7cbc36fabbb07ull, 0x3ffe},
        {0xc000000000000000ull, 0x4000, 0xfebbe888d057ff10ull, 0x3ffe}, {0xf000000000000000ull, 0xc001, 0xfffff5bc51e399caull, 0xbffe},
        {0x9f9999999999999aull, 0x4004, 0x8000000000000000ull, 0x3fff}, {0xa000000000000000ull, 0x4004, 0x8000000000000000ull, 0x3fff},
        {0xc800000000000000ull, 0x4005, 0x8000000000000000ull, 0x3fff}, {0x8000000000000000ull, 0x3fb9, 0x8000000000000000ull, 0x3fb9},
        {0xc4cccccccccccccdull, 0x4002, 0xffffffffd270971bull, 0x3ffe}, {0xe666666666666666ull, 0xbffe, 0xb75f4c16b302e4b0ull, 0xbffe},
        {0x8ccccccccccccccdull, 0x4000, 0xf9ca4d40c82167e1ull, 0x3ffe}, {0xbd70a3d70a3d70a4ull, 0x3ffd, 0xb53e66d849b3833eull, 0x3ffd},
        {0xa3d70a3d70a3d70aull, 0x3ffe, 0x909d41d0ffe32b0full, 0x3ffe}, {0xae147ae147ae147bull, 0x3ffe, 0x976dd0aa544fda8full, 0x3ffe},
        {0xbae147ae147ae148ull, 0x3ffe, 0x9f8135f3af2114fdull, 0x3ffe}, {0xc51eb851eb851eb8ull, 0x3ffe, 0xa59d2b207775bb77ull, 0x3ffe},
        {0xd1eb851eb851eb85ull, 0x3ffe, 0xacd1611af2569ac9ull, 0x3ffe}, {0xdeb851eb851eb852ull, 0x3ffe, 0xb38d414aa3f61a37ull, 0x3ffe},
        {0xf0a3d70a3d70a3d7ull, 0x3ffe, 0xbc37868b90aa5375ull, 0x3ffe},
    };
    RequireExtendedBitCases("expl", expl_nid_postfix, explCases);
    RequireExtendedBitCases("sinhl", sinhl_nid_postfix, sinhlCases);
    RequireExtendedBitCases("coshl", coshl_nid_postfix, coshlCases);
    RequireExtendedBitCases("tanhl", tanhl_nid_postfix, tanhlCases);
    Require(ExtendedBitsAt53Bits(expl_nid_postfix, 0x998ee0327ad43a68ull, 0x4003, 0xced063cb23a92800ull, 0x401a));
    Require(ExtendedBitsAt53Bits(sinhl_nid_postfix, 0xa000000000000000ull, 0x4000, 0xbed27f7337a23800ull, 0x4001));
    Require(ExtendedBitsAt53Bits(coshl_nid_postfix, 0x8000000000000000ull, 0x3ffc, 0x81005560b6db7800ull, 0x3fff));
    Require(ExtendedBitsAt53Bits(tanhl_nid_postfix, 0xbd70a3d70a3d70a4ull, 0x3ffd, 0xb53dad0a7672c000ull, 0x3ffd));
}

static void CheckExtendedExpStatus() {
    const RestoreFloatingPointState saved;
    Require(std::fesetround(FE_TONEAREST) == 0);
    for (const auto multiplier : {MakeExtended(0x8000000000000237ull, 0x7fff), MakeExtended(1, 0)}) {
        asm volatile("fnclex");
        _mm_setcsr(0x1f84);
        errno = 37;
        long double value = 0.0L;
        const auto kind = _LExp_nid_postfix(&value, multiplier, 0);
        Require((X87StatusWord() & 0x3fu) == 0 && _mm_getcsr() == 0x1f84 && errno == 37);
        if (ExtendedBits(multiplier, 1, 0)) Require(kind == -1 && ExtendedBits(value, 1, 0));
        else Require(kind == 2 && ExtendedBits(value, 0x8000000000000237ull, 0x7fff));
    }
    const auto tiny = MakeExtended(1, 0);
    const auto infinity = std::numeric_limits<long double>::infinity();
    for (auto multiplier : {0.0L, infinity}) {
        asm volatile("fnclex");
        _mm_setcsr(0x1f84);
        errno = 37;
        long double value = tiny;
        const auto kind = _LExp_nid_postfix(&value, multiplier, 0);
        Require((X87StatusWord() & 0x3fu) == 2 && _mm_getcsr() == 0x1f84 && errno == 37);
        Require(kind == (multiplier == 0.0L ? 0 : 1) && value == multiplier);
    }
    for (auto x : {infinity, -infinity, 1.0L}) {
        asm volatile("fnclex");
        _mm_setcsr(0x1f84);
        errno = 37;
        long double value = x;
        const auto kind = _LExp_nid_postfix(&value, tiny, 0);
        Require((X87StatusWord() & 0x3fu) == (x == 1.0L ? 0x32u : 2u));
        Require(_mm_getcsr() == 0x1f84 && errno == 37);
        if (x == 1.0L) Require(kind == -1 && ExtendedBits(value, 2, 0));
        else if (x > 0) Require(kind == 1 && value == infinity);
        else Require(kind == 0 && value == 0.0L);
    }
    for (auto x : {30000.0L, -30000.0L, std::numeric_limits<long double>::min()}) {
        asm volatile("fnclex");
        _mm_setcsr(0x1f84);
        errno = 37;
        long double value = x;
        const auto kind = _LExp_nid_postfix(&value, tiny, 0);
        const auto flags = X87StatusWord() & 0x3fu;
        if (x == 30000.0L) {
            Require(flags == 0x2a && _mm_getcsr() == 0x1fac && errno == ERANGE);
            Require(kind == 1 && value == infinity);
        } else if (x < 0) {
            Require(flags == 2 && _mm_getcsr() == 0x1f84 && errno == 37);
            Require(kind == 0 && value == 0.0L);
        } else {
            Require(flags == 0x20 && _mm_getcsr() == 0x1f84 && errno == 37);
            Require(kind == -1 && ExtendedBits(value, 1, 0));
        }
    }
    for (int step = 0; step <= 3; ++step) {
        for (auto x : {2.0L, -2.0L}) {
            const auto offset = x > 0 ? std::numeric_limits<std::int64_t>::max() - step
                                      : std::numeric_limits<std::int64_t>::min() + step;
            const bool overflow = (x > 0) == (step == 3);
            asm volatile("fnclex");
            _mm_setcsr(0x1f84);
            errno = 37;
            long double value = x;
            const auto kind = _LExp_nid_postfix(&value, 1.0L, offset);
            Require(kind == (overflow ? 1 : 0) && value == (overflow ? infinity : 0.0L));
            Require((X87StatusWord() & 0x3fu) == (overflow ? 0x28u : 0x30u));
            Require(_mm_getcsr() == (overflow ? 0x1facu : 0x1fb4u) && errno == ERANGE);
        }
    }
    for (auto exponential : {expl_nid_postfix, expm1l_nid_postfix}) {
        for (long double x : {20000.0L, -20000.0L, 0.0L}) {
            const unsigned flags = x > 0 ? 0x28u : x < 0 ? 0x30u : 0u;
            asm volatile("fnclex");
            _mm_setcsr(0x1f84);
            errno = 37;
            const auto result = exponential(x);
            Require(_mm_getcsr() == (0x1f84u | flags));
            Require((X87StatusWord() & 0x3fu) == flags);
            Require(errno == (x == 0 ? 37 : ERANGE));
            const long double offset = exponential == expm1l_nid_postfix ? 1.0L : 0.0L;
            Require(result == (x > 0 ? INFINITY : x < 0 ? -offset : 1.0L - offset));
        }
    }
}

static void CheckLongDoubleExpm1() {
    const long double infinity = std::numeric_limits<long double>::infinity();
    const long double nan = std::numeric_limits<long double>::quiet_NaN();
    constexpr std::uint64_t one = 0x8000000000000000ull;
    Require(ExtendedBits(expm1l_nid_postfix(infinity), one, 0x7fff) && ExtendedBits(expm1l_nid_postfix(-infinity), one, 0xbfff));
    Require(std::isnan(expm1l_nid_postfix(nan)) && std::isnan(expm1l_nid_postfix(-nan)));
    Require(RaisesOnly(expm1l_nid_postfix, MakeExtended(0xb17217f7d1cf79acull, 0x400c), FE_OVERFLOW, one, 0x7fff, ERANGE));
    Require(RaisesOnly(expm1l_nid_postfix, 20000.0L, FE_OVERFLOW, one, 0x7fff, ERANGE));
    Require(RaisesOnly(expm1l_nid_postfix, -64.0L, FE_INEXACT, one, 0xbfff));
    Require(RaisesOnly(expm1l_nid_postfix, -20000.0L, FE_UNDERFLOW, one, 0xbfff, ERANGE));
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(ExtendedBits(expm1l_nid_postfix(MakeExtended(one, 0x3fbd)), one, 0x3fbd) && ExtendedBits(expm1l_nid_postfix(MakeExtended(one, 0xbfbd)), one, 0xbfbd));
    Require(std::fetestexcept(FE_ALL_EXCEPT) == 0);
    Require(RaisesOnly(expm1l_nid_postfix, MakeExtended(one + 1, 0x3fbd), FE_INEXACT, one + 1, 0x3fbd));
    Require(RaisesOnly(expm1l_nid_postfix, 0.3L, FE_INEXACT, 0xb320b1918352b48cull, 0x3ffd));
    const ExtendedBitCase cases[] = {
        {0x0000000000000000ull, 0x0000, 0x0000000000000000ull, 0x0000}, {0x0000000000000000ull, 0x8000, 0x0000000000000000ull, 0x8000},
        {0x0000000000000001ull, 0x0000, 0x0000000000000001ull, 0x0000}, {0x8000000000000000ull, 0x3faf, 0x8000000000000000ull, 0x3faf},
        {0x8000000000000000ull, 0xbfaf, 0x8000000000000000ull, 0xbfaf}, {0x8000000000000000ull, 0x3fb4, 0x8000000000000000ull, 0x3fb4},
        {0x8000000000000000ull, 0xbfb4, 0x8000000000000000ull, 0xbfb4}, {0x8000000000000000ull, 0x3fb5, 0x8000000000000000ull, 0x3fb5},
        {0x8000000000000000ull, 0xbfb5, 0x8000000000000000ull, 0xbfb5}, {0xc000000000000000ull, 0x3fb5, 0xc000000000000000ull, 0x3fb5},
        {0x8000000000000000ull, 0x3feb, 0x8000040000155556ull, 0x3feb}, {0x8000000000000000ull, 0xbfeb, 0xfffff800002aaaaaull, 0xbfea},
        {0x8000000000000000ull, 0x3ff7, 0x8040155aabbbe945ull, 0x3ff7}, {0xfffffffffffffff0ull, 0x3ff7, 0x808055801116c305ull, 0x3ff8},
        {0x8000000000000000ull, 0x3ff8, 0x808055801116c30dull, 0x3ff8}, {0x8000000000000000ull, 0xbff8, 0xff00aa55776c1a01ull, 0xbff7},
        {0xcccccccccccccccdull, 0x3ffa, 0xd201a422a432a72full, 0x3ffa}, {0xcccccccccccccccdull, 0xbffa, 0xc7c3a7ac6cad07d3ull, 0xbffa},
        {0xa9e1b089a0275000ull, 0x3ffc, 0xb8c9356e0461335aull, 0x3ffc}, {0xa9e1b089a0274fffull, 0x3ffc, 0xb8c9356e04613359ull, 0x3ffc},
        {0xa9e1b089a0275001ull, 0x3ffc, 0xb8c9356e0461335bull, 0x3ffc}, {0xa9e1b089a0275000ull, 0xbffc, 0x9c89b4c0b6a995e0ull, 0xbffc},
        {0xa9e1b089a0274fffull, 0xbffc, 0x9c89b4c0b6a995e0ull, 0xbffc}, {0xa9e1b089a0275001ull, 0xbffc, 0x9c89b4c0b6a995e1ull, 0xbffc},
        {0xcccccccccccccccdull, 0x3ffc, 0xe2b767962b233a06ull, 0x3ffc}, {0x999999999999999aull, 0x3ffd, 0xb320b1918352b48cull, 0x3ffd},
        {0xb1758e219652bd3cull, 0x3ffd, 0xd418b20d78ef2005ull, 0x3ffd}, {0x8000000000000000ull, 0x3ffe, 0xa61298e1e069bc96ull, 0x3ffe},
        {0xcccccccccccccccdull, 0xbffc, 0xb99ea53d33d4d524ull, 0xbffc}, {0x8000000000000000ull, 0xbffe, 0xc974d039069f6018ull, 0xbffd},
        {0xb16f0068db8bac71ull, 0xbffe, 0xfffce86c41f4e29full, 0xbffd}, {0x8000000000000000ull, 0xbfff, 0xa1d2a7274c4320e5ull, 0xbffe},
        {0x8000000000000000ull, 0xc000, 0xdd5aaab880fc68c0ull, 0xbffe}, {0xc000000000000000ull, 0xc000, 0xf341279998a7a89bull, 0xbffe},
        {0x9000000000000000ull, 0xc001, 0xfd27f5f72d477d18ull, 0xbffe}, {0xb000000000000000ull, 0xc001, 0xfef42b5a53588d79ull, 0xbffe},
        {0xc000000000000000ull, 0xc001, 0xff5d8d7077615951ull, 0xbffe}, {0xa000000000000000ull, 0xc002, 0xfffd0650c953706dull, 0xbffe},
        {0xf000000000000000ull, 0xc003, 0xffffffffffe5a91full, 0xbffe}, {0xb400000000000000ull, 0xc004, 0xffffffffffffffffull, 0xbffe},
        {0xfff5c28f5c28f5c3ull, 0xc004, 0x8000000000000000ull, 0xbfff}, {0x8000000000000000ull, 0xc005, 0x8000000000000000ull, 0xbfff},
        {0xffffffffffffffffull, 0xc004, 0x8000000000000000ull, 0xbfff}, {0x8100000000000000ull, 0xc005, 0x8000000000000000ull, 0xbfff},
        {0xc800000000000000ull, 0xc005, 0x8000000000000000ull, 0xbfff}, {0x9c40000000000000ull, 0xc00d, 0x8000000000000000ull, 0xbfff},
        {0xaecccccccccccccdull, 0x4004, 0x842051c784fb2fe0ull, 0x403e}, {0xb000000000000000ull, 0x4004, 0xb25a0e369bc18ff3ull, 0x403e},
        {0xb133333333333333ull, 0x4004, 0xf0bfedaa68c93916ull, 0x403e}, {0xb09999999999999aull, 0x4005, 0xa7ba2417e4ba7140ull, 0x407e},
        {0xb100000000000000ull, 0x4005, 0xccdcc38aaff13e4bull, 0x407e}, {0xb19999999999999aull, 0x4005, 0x8a44836037e4bd8bull, 0x407f},
        {0xb333333333333333ull, 0xbffd, 0x97331f698e08f0c1ull, 0xbffd}, {0xb333333333333333ull, 0xbffe, 0x80dfc9188aaaf8e1ull, 0xbffe},
        {0x8000000000000000ull, 0x3fff, 0xdbf0a8b145769535ull, 0x3fff}, {0xa000000000000000ull, 0x4001, 0x9369c4cb819c78fbull, 0x4006},
        {0xa000000000000000ull, 0x4003, 0xe758445347402011ull, 0x401b}, {0xac00000000000000ull, 0x4004, 0x833951e4f5c38a01ull, 0x403d},
        {0xb200000000000000ull, 0x4004, 0x9306b422ed43b412ull, 0x403f}, {0xfff5c28f5c28f5c3ull, 0x4004, 0x9f923440a6097534ull, 0x405b},
        {0x8000000000000000ull, 0x4005, 0xa12cc167acbe6903ull, 0x405b}, {0x8c00000000000000ull, 0x4005, 0xfdfe90ce21d82398ull, 0x4063},
        {0xb000000000000000ull, 0x4005, 0xf882b6e3df9169eeull, 0x407d}, {0xc800000000000000ull, 0x4005, 0x9a4a54d8b8dfa566ull, 0x408f},
        {0xfa00000000000000ull, 0x4008, 0xcf391bcd76b9d6bfull, 0x45a1}, {0xabe0000000000000ull, 0x400c, 0xc838961a26b2addaull, 0x7dfc},
        {0xb170000000000000ull, 0x400c, 0x97ae01b5ed4a38fcull, 0x7ffe}, {0xb17217f7d1cf79abull, 0x400c, 0xffffffffffffcd88ull, 0x7ffe},
        {0xb17217f7d1cf79aaull, 0x400c, 0xffffffffffff8d88ull, 0x7ffe}, {0xb17217f50c0719ccull, 0x400c, 0xffff4e8e25877b50ull, 0x7ffe},
        {0xb1720ce0b04ffc8eull, 0x400c, 0xfd3e0c0cf4868d74ull, 0x7ffe}, {0x8000000000000000ull, 0xffff, 0x8000000000000000ull, 0xbfff},
    };
    RequireExtendedBitCases("expm1l", expm1l_nid_postfix, cases);
    Require(ExtendedBitsAt53Bits(expm1l_nid_postfix, 0xcccccccccccccccdull, 0x3ffa, 0xd201a422a432a000ull, 0x3ffa));
    Require(ExtendedBitsAt53Bits(expm1l_nid_postfix, 0x999999999999999aull, 0x3ffd, 0xb320b1918352b800ull, 0x3ffd));
    Require(ExtendedBitsAt53Bits(expm1l_nid_postfix, 0x8000000000000000ull, 0xbffe, 0xc974d039069f6000ull, 0xbffd));
    Require(ExtendedBitsAt53Bits(expm1l_nid_postfix, 0xa000000000000000ull, 0x4001, 0x9369c4cb819c7800ull, 0x4006));
    Require(ExtendedBitsAt53Bits(expm1l_nid_postfix, 0x8c00000000000000ull, 0x4005, 0xfdfe90ce21d82800ull, 0x4063));
}

static void CheckLongDoubleErf() {
    constexpr std::uint64_t one = 0x8000000000000000ull;
    const ExtendedBitCase erflCases[] = {
        {0x0000000000000000ull, 0x0000, 0x0000000000000000ull, 0x0000}, {0x0000000000000000ull, 0x8000, 0x0000000000000000ull, 0x8000},
        {0x0000000000000001ull, 0x0000, 0x0000000000000001ull, 0x0000}, {0x0000000000000001ull, 0x8000, 0x0000000000000001ull, 0x8000},
        {0x8000000000000000ull, 0x0003, 0x906eba8214db688eull, 0x0003}, {0x8000000000000000ull, 0x0009, 0x906eba8214db688eull, 0x0009},
        {0x8000000000000000ull, 0x000a, 0x906eba8214db688eull, 0x000a}, {0x8000000000000000ull, 0x800a, 0x906eba8214db688eull, 0x800a},
        {0x8000000000000000ull, 0x3fd7, 0x906eba8214db688eull, 0x3fd7}, {0x8000000000000000ull, 0xbfdb, 0x906eba8214db688eull, 0xbfdb},
        {0x8000000000000000ull, 0x3fdc, 0x906eba8214db688eull, 0x3fdc}, {0x8000000000000000ull, 0x3fdd, 0x906eba8214db688eull, 0x3fdd},
        {0x8000000000000000ull, 0xbfdd, 0x906eba8214db688eull, 0xbfdd}, {0xffffffffffffffffull, 0x3fdc, 0x906eba8214db688dull, 0x3fdd},
        {0xcccccccccccccccdull, 0x3ffb, 0xe652f5127d999cf6ull, 0x3ffb}, {0x8000000000000000ull, 0x3ffe, 0x853f7ae0c76e915eull, 0x3ffe},
        {0x999999999999999aull, 0xbffd, 0xa841c440ef507cf4ull, 0xbffd}, {0xc000000000000000ull, 0x3ffe, 0xb60e4bace872fb62ull, 0x3ffe},
        {0xd7ffffffffffffffull, 0x3ffe, 0xc468e6a3a51702deull, 0x3ffe}, {0xd800000000000000ull, 0x3ffe, 0xc468e6a3a51702dfull, 0x3ffe},
        {0xd800000000000000ull, 0xbffe, 0xc468e6a3a51702dfull, 0xbffe}, {0xe666666666666666ull, 0x3ffe, 0xcc022d3645172d86ull, 0x3ffe},
        {0x8000000000000000ull, 0x3fff, 0xd7bb3d3a08445637ull, 0x3ffe}, {0x8ccccccccccccccdull, 0xbfff, 0xe1551e939815fd97ull, 0xbffe},
        {0x9fffffffffffffffull, 0x3fff, 0xec432ecc55f00406ull, 0x3ffe}, {0xa000000000000000ull, 0x3fff, 0xec432ecc55f00406ull, 0x3ffe},
        {0xa000000000000000ull, 0xbfff, 0xec432ecc55f00406ull, 0xbffe}, {0xc000000000000000ull, 0x3fff, 0xf752aab89bd6fd8full, 0x3ffe},
        {0x8000000000000000ull, 0x4000, 0xfecd70a13caf1997ull, 0x3ffe}, {0xa000000000000000ull, 0xc000, 0xffe5547a64df5362ull, 0xbffe},
        {0xb6db8bac710cafffull, 0x4000, 0xfffc819b3ab2eca0ull, 0x3ffe}, {0xb6db8bac710cb000ull, 0x4000, 0xfffc819b3ab2eca0ull, 0x3ffe},
        {0xb6db8bac710cb001ull, 0x4000, 0xfffc819b3ab2eca0ull, 0x3ffe}, {0xc000000000000000ull, 0x4000, 0xfffe8d6209afcbddull, 0x3ffe},
        {0x9000000000000000ull, 0xc001, 0xffffffff27d180e9ull, 0xbffe}, {0xc000000000000000ull, 0x4001, 0xfffffffffffffe73ull, 0x3ffe},
        {0xdfffffffffffffffull, 0x4001, 0x8000000000000000ull, 0x3fff}, {0xe000000000000000ull, 0x4001, 0x8000000000000000ull, 0x3fff},
        {0xe000000000000000ull, 0xc001, 0x8000000000000000ull, 0xbfff}, {0x8000000000000000ull, 0x4002, 0x8000000000000000ull, 0x3fff},
        {0xc800000000000000ull, 0x4005, 0x8000000000000000ull, 0x3fff}, {0x9c40000000000000ull, 0xc00c, 0x8000000000000000ull, 0xbfff},
        {0x8000000000000000ull, 0x7e7f, 0x8000000000000000ull, 0x3fff}, {0x8000000000000000ull, 0x7fff, 0x8000000000000000ull, 0x3fff},
        {0x8000000000000000ull, 0xffff, 0x8000000000000000ull, 0xbfff}, {0xc000000000000000ull, 0x7fff, 0xc000000000000000ull, 0x7fff},
        {0xc000000000000000ull, 0xffff, 0xc000000000000000ull, 0xffff},
    };
    const ExtendedBitCase erfclCases[] = {
        {0x0000000000000000ull, 0x0000, 0x8000000000000000ull, 0x3fff}, {0x0000000000000000ull, 0x8000, 0x8000000000000000ull, 0x3fff},
        {0x0000000000000001ull, 0x0000, 0x8000000000000000ull, 0x3fff}, {0x8000000000000000ull, 0x3fd7, 0xffffffffff000000ull, 0x3ffe},
        {0x8000000000000000ull, 0xbfdc, 0x8000000010000000ull, 0x3fff}, {0x8000000000000000ull, 0x3fdd, 0xffffffffb7c8a2bfull, 0x3ffe},
        {0x8000000000000000ull, 0xbfdd, 0x80000000241baea1ull, 0x3fff}, {0xffffffffffffffffull, 0x3fdc, 0xffffffffc0000000ull, 0x3ffe},
        {0xcccccccccccccccdull, 0x3ffb, 0xe335a15db04ccc61ull, 0x3ffe}, {0xffffffffffffffffull, 0x3ffc, 0xb942ac7734a7ddbfull, 0x3ffe},
        {0x8000000000000000ull, 0x3ffd, 0xb942ac7734a7ddbfull, 0x3ffe}, {0x8000000000000000ull, 0xbffd, 0xa35ea9c465ac1120ull, 0x3fff},
        {0x999999999999999aull, 0x3ffd, 0xabdf1ddf8857c186ull, 0x3ffe}, {0x8000000000000000ull, 0xbffe, 0xc29fbd7063b748afull, 0x3fff},
        {0xc000000000000000ull, 0x3ffe, 0x93e368a62f1a093bull, 0x3ffd}, {0xd7ffffffffffffffull, 0x3ffe, 0xee5c65716ba3f488ull, 0x3ffc},
        {0xd800000000000000ull, 0x3ffe, 0xee5c65716ba3f485ull, 0x3ffc}, {0xd800000000000000ull, 0xbffe, 0xe2347351d28b8170ull, 0x3fff},
        {0xe666666666666666ull, 0x3ffe, 0xcff74b26eba349e6ull, 0x3ffc}, {0x8000000000000000ull, 0x3fff, 0xa1130b17deeea726ull, 0x3ffc},
        {0x8ccccccccccccccdull, 0xbfff, 0xf0aa8f49cc0afeccull, 0x3fff}, {0x9fffffffffffffffull, 0x3fff, 0x9de6899d507fdfd2ull, 0x3ffb},
        {0xa000000000000000ull, 0x3fff, 0x9de6899d507fdfceull, 0x3ffb}, {0xa000000000000000ull, 0xbfff, 0xf62197662af80203ull, 0x3fff},
        {0xc000000000000000ull, 0x3fff, 0x8ad554764290270cull, 0x3ffa}, {0x8000000000000000ull, 0x4000, 0x9947af61a873346cull, 0x3ff7},
        {0xa000000000000000ull, 0xc000, 0xfff2aa3d326fa9b1ull, 0x3fff}, {0xb6db8bac710cafffull, 0x4000, 0xdf99315344d81415ull, 0x3ff0},
        {0xb6db8bac710cb000ull, 0x4000, 0xdf99315344d813feull, 0x3ff0}, {0xb6db8bac710cb001ull, 0x4000, 0xdf99315344d813eaull, 0x3ff0},
        {0xc000000000000000ull, 0x4000, 0xb94efb281a11505full, 0x3fef}, {0x9000000000000000ull, 0xc001, 0xffffffff93e8c074ull, 0x3fff},
        {0xc000000000000000ull, 0x4001, 0xc67c0aabe905b0d4ull, 0x3fc7}, {0xdfffffffffffffffull, 0x4001, 0xca51409b7d398aecull, 0x3fb4},
        {0xe000000000000000ull, 0x4001, 0xca51409b7d398a92ull, 0x3fb4}, {0xa000000000000000ull, 0x4002, 0xbec53f9545167ce9ull, 0x3f6a},
        {0xd000000000000000ull, 0x4003, 0x9425ff0e6f511d75ull, 0x3c2a}, {0xc800000000000000ull, 0x4004, 0xddb4c7bd058dd25cull, 0x31e1},
        {0xc800000000000000ull, 0x4005, 0xbf54533bddd43963ull, 0x079c}, {0xd7ffffffffffffffull, 0x4005, 0x0000000000000000ull, 0x0000},
        {0xd800000000000000ull, 0x4005, 0x0000000000000000ull, 0x0000}, {0xc800000000000000ull, 0x4006, 0x0000000000000000ull, 0x0000},
        {0x9c40000000000000ull, 0x400c, 0x0000000000000000ull, 0x0000}, {0xdfffffffffffffffull, 0xc001, 0x8000000000000000ull, 0x4000},
        {0xe000000000000000ull, 0xc001, 0x8000000000000000ull, 0x4000}, {0xe000000000000001ull, 0xc001, 0x8000000000000000ull, 0x4000},
        {0x8000000000000000ull, 0xc002, 0x8000000000000000ull, 0x4000}, {0xc800000000000000ull, 0xc005, 0x8000000000000000ull, 0x4000},
        {0xd600000000000000ull, 0xc005, 0x8000000000000000ull, 0x4000}, {0xd800000000000000ull, 0xc005, 0x8000000000000000ull, 0x4000},
        {0x9c40000000000000ull, 0xc00c, 0x8000000000000000ull, 0x4000}, {0x8000000000000000ull, 0x7fff, 0x0000000000000000ull, 0x0000},
        {0x8000000000000000ull, 0xffff, 0x8000000000000000ull, 0x4000}, {0xc000000000000000ull, 0x7fff, 0xc000000000000000ull, 0x7fff},
        {0xc000000000000000ull, 0xffff, 0xc000000000000000ull, 0xffff},
    };
    RequireExtendedBitCases("erfl", erfl_nid_postfix, erflCases);
    RequireExtendedBitCases("erfcl", erfcl_nid_postfix, erfclCases);
    Require(RaisesOnly(erfl_nid_postfix, 10.0L, FE_INEXACT, one, 0x3fff));
    Require(RaisesOnly(erfcl_nid_postfix, -10.0L, FE_INEXACT, one, 0x4000));
    Require(RaisesOnly(erfcl_nid_postfix, 200.0L, FE_UNDERFLOW, 0, 0));
    std::feclearexcept(FE_ALL_EXCEPT);
    const long double tinyResult = erfl_nid_postfix(0x1p-16380L);
    Require(ExtendedBits(tinyResult, 0x906eba8214db688eull, 0x0003) && std::fetestexcept(FE_UNDERFLOW) == 0);
    Require(ExtendedBitsAt53Bits(erfl_nid_postfix, 0x8000000000000000ull, 0x3ffe, 0x853f7ae0c76e9000ull, 0x3ffe));
    Require(ExtendedBitsAt53Bits(erfl_nid_postfix, 0xc000000000000000ull, 0x4000, 0xfffe8dc39ec65000ull, 0x3ffe));
    Require(ExtendedBitsAt53Bits(erfl_nid_postfix, 0x8000000000000000ull, 0x3fff, 0xd7bb3d3a08445800ull, 0x3ffe));
    Require(ExtendedBitsAt53Bits(erfcl_nid_postfix, 0x999999999999999aull, 0x3ffd, 0xabdf1ddf8857c000ull, 0x3ffe));
    Require(ExtendedBitsAt53Bits(erfcl_nid_postfix, 0xc000000000000000ull, 0x4000, 0xb91e309cd6d1a000ull, 0x3fef));
    Require(ExtendedBitsAt53Bits(erfcl_nid_postfix, 0x8000000000000000ull, 0xbfff, 0xebdd9e9d04223000ull, 0x3fff));
}

static void CheckLongDoubleHyperbolic() {
    const long double infinity = std::numeric_limits<long double>::infinity();
    const long double nan = std::numeric_limits<long double>::quiet_NaN();
    Require(_LCosh_nid_postfix(0.0L, 2.0L) == 2.0L);
    Require(Near(_LCosh_nid_postfix(1.0L, 2.0L), 3.08616126963048755696L));
    Require(Near(_LCosh_nid_postfix(-1.0L, -2.0L), -3.08616126963048755696L));
    Require(std::isinf(_LCosh_nid_postfix(infinity, -1.0L)) && std::signbit(_LCosh_nid_postfix(infinity, -1.0L)));
    Require(std::isnan(_LCosh_nid_postfix(infinity, 0.0L)));
    Require(std::isnan(_LCosh_nid_postfix(nan, 1.0L)));
    Require(_LCosh_nid_postfix(720.0L, 0.0L) == 0.0L && !std::signbit(_LCosh_nid_postfix(720.0L, 0.0L)));
    Require(_LCosh_nid_postfix(720.0L, -0.0L) == 0.0L && std::signbit(_LCosh_nid_postfix(720.0L, -0.0L)));
    Require(Near(_LCosh_nid_postfix(11357.0L, 0x1p-16000L), 0xc.e2773666cc8cc68p+380L));
    Require(Near(_LCosh_nid_postfix(-11357.0L, 0x1p-16000L), 0xc.e2773666cc8cc68p+380L));
    Require(Near(_LCosh_nid_postfix(11360.0L, 0x1p-16384L), 0x8.165ba1f5c0ff231p+1L));
    Require(std::isinf(_LCosh_nid_postfix(11360.0L, 1.0L)));
    Require(_LSinh_nid_postfix(0.0L, 2.0L) == 0.0L && !std::signbit(_LSinh_nid_postfix(0.0L, 2.0L)));
    Require(_LSinh_nid_postfix(0.0L, -2.0L) == 0.0L && std::signbit(_LSinh_nid_postfix(0.0L, -2.0L)));
    Require(Near(_LSinh_nid_postfix(1.0L, 2.0L), 2.35040238728760291376L));
    Require(Near(_LSinh_nid_postfix(-1.0L, -2.0L), 2.35040238728760291376L));
    Require(Near(_LSinh_nid_postfix(1.0L, -2.0L), -2.35040238728760291376L));
    Require(std::isinf(_LSinh_nid_postfix(infinity, -1.0L)) && std::signbit(_LSinh_nid_postfix(infinity, -1.0L)));
    Require(std::isinf(_LSinh_nid_postfix(-infinity, -1.0L)) && !std::signbit(_LSinh_nid_postfix(-infinity, -1.0L)));
    Require(std::isnan(_LSinh_nid_postfix(infinity, 0.0L)));
    Require(std::isnan(_LSinh_nid_postfix(nan, 1.0L)));
    Require(_LSinh_nid_postfix(720.0L, 0.0L) == 0.0L && !std::signbit(_LSinh_nid_postfix(720.0L, 0.0L)));
    Require(_LSinh_nid_postfix(720.0L, -0.0L) == 0.0L && std::signbit(_LSinh_nid_postfix(720.0L, -0.0L)));
    Require(_LSinh_nid_postfix(-720.0L, 0.0L) == 0.0L && std::signbit(_LSinh_nid_postfix(-720.0L, 0.0L)));
    Require(_LSinh_nid_postfix(-720.0L, -0.0L) == 0.0L && !std::signbit(_LSinh_nid_postfix(-720.0L, -0.0L)));
    Require(Near(_LSinh_nid_postfix(11357.0L, 0x1p-16000L), 0xc.e2773666cc8cc68p+380L));
    Require(Near(_LSinh_nid_postfix(-11357.0L, 0x1p-16000L), -0xc.e2773666cc8cc68p+380L));
    Require(Near(_LSinh_nid_postfix(11357.0L, -0x1p-16000L), -0xc.e2773666cc8cc68p+380L));
    Require(Near(_LSinh_nid_postfix(-11357.0L, -0x1p-16000L), 0xc.e2773666cc8cc68p+380L));
    Require(Near(_LSinh_nid_postfix(11360.0L, 0x1p-16384L), 0x8.165ba1f5c0ff231p+1L));
    Require(Near(_LSinh_nid_postfix(-11360.0L, 0x1p-16384L), -0x8.165ba1f5c0ff231p+1L));
    Require(std::isinf(_LSinh_nid_postfix(11360.0L, 1.0L)));
    Require(std::isinf(_LSinh_nid_postfix(-11360.0L, 1.0L)) && std::signbit(_LSinh_nid_postfix(-11360.0L, 1.0L)));
}

static void CheckExtendedSquareRootStatus() {
    const RestoreFloatingPointState saved;
    for (long double x : {-1.0L, -std::numeric_limits<long double>::infinity(), MakeExtended(1, 0x8000)}) {
        const unsigned expected = ExtendedBits(x, 1, 0x8000) ? 3u : 1u;
        asm volatile("fnclex");
        _mm_setcsr(0x1f84);
        errno = 37;
        const auto result = sqrtl_nid_postfix(x);
        Require((X87StatusWord() & 0x3fu) == expected);
        Require(_mm_getcsr() == 0x1f85 && errno == EDOM);
        Require(ExtendedBits(result, 0xc000000000000000ull, 0xffff));
    }
    asm volatile("fnclex");
    _mm_setcsr(0x1f80);
    errno = 37;
    Require(ExtendedBits(sqrtl_nid_postfix(-0.0L), 0, 0x8000));
    Require((X87StatusWord() & 0x3fu) == 0 && _mm_getcsr() == 0x1f80 && errno == 37);
}

static void CheckLongDoubleFunctions() {
    const long double infinity = std::numeric_limits<long double>::infinity();
    const long double nan = std::numeric_limits<long double>::quiet_NaN();
    Require(acoshl_nid_postfix(1.0L) == 0.0L && std::isnan(acoshl_nid_postfix(0.5L)));
    Require(asinhl_nid_postfix(-0.0L) == 0.0L && std::signbit(asinhl_nid_postfix(-0.0L)));
    Require(atanhl_nid_postfix(1.0L) == infinity && Near(atanhl_nid_postfix(0.5L), 0.5493061443340548456976226L));
    Require(Near(atan2l_nid_postfix(1.0L, 1.0L), 0.7853981633974483096156608L) && Near(atan2l_nid_postfix(0.0L, -1.0L), 3.1415926535897932384626434L));
    Require(cbrtl_nid_postfix(-27.0L) == -3.0L && Near(cbrtl_nid_postfix(0x1p-16443L) * cbrtl_nid_postfix(0x1p-16443L) * cbrtl_nid_postfix(0x1p-16443L), 0x1p-16443L));
    Require(erfl_nid_postfix(0.0L) == 0.0L && erfl_nid_postfix(infinity) == 1.0L && erfcl_nid_postfix(0.0L) == 1.0L);
    Require(erfcl_nid_postfix(infinity) == 0.0L && erfcl_nid_postfix(-infinity) == 2.0L);
    Require(expm1l_nid_postfix(0.0L) == 0.0L && expm1l_nid_postfix(-infinity) == -1.0L);
    Require(log1pl_nid_postfix(0.0L) == 0.0L && log1pl_nid_postfix(-1.0L) == -infinity);
    Require(log2l_nid_postfix(8.0L) == 3.0L && log2l_nid_postfix(0x1p-16445L) == -16445.0L);
    Require(lgammal_nid_postfix(1.0L) == 0.0L && lgammal_nid_postfix(2.0L) == 0.0L && lgammal_nid_postfix(0.0L) == infinity);
    Require(tgammal_nid_postfix(5.0L) == 24.0L && Near(tgammal_nid_postfix(0.5L), 1.7724538509055160272981675L));
    Require(tgammaf_nid_postfix(5.0f) == 24.0f && std::abs(tgammaf_nid_postfix(0.5f) - 1.77245385f) < 1e-6f);
    Require(tgammaf_nid_postfix(1.0f) == 1.0f && tgammaf_nid_postfix(2.0f) == 1.0f && tgammaf_nid_postfix(3.0f) == 2.0f);
    Require(std::isinf(tgammaf_nid_postfix(0.0f)) && std::isnan(tgammaf_nid_postfix(-1.0f)));
    for (const float pole : {-1.0f, -2.0f, -710.0f, -std::numeric_limits<float>::infinity()}) Require(std::bit_cast<std::uint32_t>(tgammaf_nid_postfix(pole)) == 0xffc00000u);
    const float negativeGammaUnderflow = tgammaf_nid_postfix(-4260.884765625f);
    const float positiveGammaUnderflow = tgammaf_nid_postfix(-4261.2f);
    Require(negativeGammaUnderflow == 0.0f && std::signbit(negativeGammaUnderflow));
    Require(positiveGammaUnderflow == 0.0f && !std::signbit(positiveGammaUnderflow));
    for (const float x : {171.63002f, 200.0f, 3.0e38f}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::isinf(tgammaf_nid_postfix(x)) && std::fetestexcept(FE_DIVBYZERO) != 0 && std::fetestexcept(FE_OVERFLOW) == 0);
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(std::isinf(tgammaf_nid_postfix(171.62999f)) && std::fetestexcept(FE_OVERFLOW) != 0 && std::fetestexcept(FE_DIVBYZERO) == 0);
    for (const float x : {-190.00002f, -191.5f, -4261.2f}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(tgammaf_nid_postfix(x) == 0.0f && std::fetestexcept(FE_UNDERFLOW) == 0);
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(tgammaf_nid_postfix(-189.5f) == 0.0f && std::fetestexcept(FE_UNDERFLOW) != 0);
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(std::isnan(tgammaf_nid_postfix(std::numeric_limits<float>::quiet_NaN())) && std::fetestexcept(FE_INVALID) == 0);
    for (const float x : {0.0f, -0.0f, -INFINITY, INFINITY, 40.0f, 1.0e5f, 3.0e38f, -4261.2f, 0.5f}) {
        errno = 7;
        static_cast<void>(tgammaf_nid_postfix(x));
        Require(errno == 7);
    }
    for (const float x : {-1.0f, -2.0f, -1.0e5f, -3.0e38f}) {
        errno = 7;
        Require(std::isnan(tgammaf_nid_postfix(x)) && errno == EDOM);
    }
    Require(hypotl_nid_postfix(3.0L, -4.0L) == 5.0L && hypotl_nid_postfix(nan, -infinity) == infinity);

    Require(hypot3f_nid_postfix(3.0f, -4.0f, 12.0f) == 13.0f && hypot3f_nid_postfix(0.0f, 3.0f, -4.0f) == 5.0f);
    Require(hypot3f_nid_postfix(2.0f, 0.0f, 0.0f) == 2.0f && hypot3f_nid_postfix(-2.0f, 3.0f, 6.0f) == 7.0f);
    Require(hypot3_nid_postfix(1.0, 2.0, 2.0) == 3.0 && hypot3_nid_postfix(12.0, 3.0, 4.0) == 13.0);
    Require(hypot3l_nid_postfix(2.0L, -3.0L, 6.0L) == 7.0L);
    const double payload = std::bit_cast<double>(0x7ff8000000000123ull);
    Require(std::bit_cast<std::uint64_t>(hypot3_nid_postfix(1.0, payload, std::numeric_limits<double>::infinity())) == 0x7ff8000000000123ull);
    Require(std::isnan(hypot3f_nid_postfix(std::numeric_limits<float>::infinity(), 1.0f, std::numeric_limits<float>::quiet_NaN())));
    Require(hypot3l_nid_postfix(-infinity, 1.0L, 2.0L) == infinity && hypot3_nid_postfix(1.0, -std::numeric_limits<double>::infinity(), 0.0) == std::numeric_limits<double>::infinity());
    Require(hypot3_nid_postfix(0x1p1000, 0x1p1000, 0x1p1000) == std::hypot(0x1p1000, std::hypot(0x1p1000, 0x1p1000)));

    Require(j0f_nid_postfix(0.0f) == 1.0f && j1f_nid_postfix(0.0f) == 0.0f && jnf_nid_postfix(2, 0.0f) == 0.0f);
    Require(std::fabs(j0f_nid_postfix(2.5f) - static_cast<float>(-0.048383776468198)) < 1e-6f);
    const struct { std::uint32_t input; std::uint32_t output; } j0fCases[] = {
        {0x3f800001u, 0x3f43e3fdu},
        {0x3f800005u, 0x3f43e3f9u},
        {0x3f800009u, 0x3f43e3f6u},
        {0x00000000u, 0x3f800000u},
        {0x00000001u, 0x3f800000u},
        {0x00000002u, 0x3f800000u},
        {0x31ffffffu, 0x3f800000u},
        {0x32000000u, 0x3f800000u},
        {0x32000001u, 0x3f800000u},
        {0x38ffffffu, 0x3f800000u},
        {0x39000000u, 0x3f800000u},
        {0x39000001u, 0x3f800000u},
        {0x3f7fffffu, 0x3f43e3ffu},
        {0x3f800000u, 0x3f43e3ffu},
        {0x3fffffffu, 0x3e6543a4u},
        {0x40000000u, 0x3e6543a2u},
        {0x40000001u, 0x3e654397u},
        {0x4036db67u, 0xbe54e37eu},
        {0x4036db68u, 0xbe54e383u},
        {0x4036db69u, 0xbe54e38bu},
        {0x4036d916u, 0xbe54d506u},
        {0x4036d917u, 0xbe54d50eu},
        {0x4036d918u, 0xbe54d513u},
        {0x409173eau, 0xbe9e9b6au},
        {0x409173ebu, 0xbe9e9b65u},
        {0x409173ecu, 0xbe9e9b62u},
        {0x40f71c57u, 0x3e6c031eu},
        {0x40f71c58u, 0x3e6c0317u},
        {0x40f71c59u, 0x3e6c0311u},
        {0x40ffffffu, 0x3e2fc543u},
        {0x41000000u, 0x3e2fc53cu},
        {0x41000001u, 0x3e2fc52du},
        {0x4cffffffu, 0xb88ca7e7u},
        {0x4d000000u, 0xb6bff8d0u},
        {0x4d000001u, 0xb76f96d3u},
        {0x57ffffffu, 0x322f6f80u},
        {0x58000000u, 0x32f9dd24u},
        {0x58000001u, 0xb2a5adf1u},
        {0x5f7fffffu, 0x2e89caf5u},
        {0x5f800000u, 0xaf0cfbe2u},
        {0x5f800001u, 0xaf4c2fceu},
        {0x7effffffu, 0x9f0d3ccfu},
        {0x7f000000u, 0x1f8f85b0u},
        {0x7f000001u, 0x9e732ee7u},
        {0x7f7ffffeu, 0x9f4b77acu},
        {0x7f7fffffu, 0x1e3f4fecu},
        {0x7f800000u, 0x00000000u},
        {0x3f80000du, 0x3f43e3f2u},
        {0x3f800011u, 0x3f43e3efu},
        {0x3f800015u, 0x3f43e3ebu},
        {0x3f800019u, 0x3f43e3e8u},
        {0x3f80001du, 0x3f43e3e4u},
        {0x3f800021u, 0x3f43e3e1u},
        {0x3f800025u, 0x3f43e3ddu},
        {0x3f800029u, 0x3f43e3dau},
        {0x3f80002du, 0x3f43e3d6u},
        {0x7fc00123u, 0x7fc00123u},
        {0x7f800123u, 0x7fc00123u},
    };
    bool j0fPassed = true;
    for (const auto& test : j0fCases) {
        for (const std::uint32_t sign : {0u, 0x80000000u}) {
            const auto input = test.input | sign;
            const auto expected = test.output | (test.input > 0x7f800000u ? sign : 0u);
            errno = 12345;
            *__error_nid_postfix() = 12345;
            const auto result = std::bit_cast<std::uint32_t>(j0f_nid_postfix(std::bit_cast<float>(input)));
            if (result != expected || errno != 12345 || *__error_nid_postfix() != 12345) {
                std::fprintf(stderr, "Guest j0f failed for %08x: %08x expected %08x\n", input, result, expected);
                j0fPassed = false;
            }
        }
    }
    Require(j0fPassed);
    Require(std::fabs(jnf_nid_postfix(3, 4.0f) - static_cast<float>(0.430171473875622)) < 1e-6f);
    Require(y0f_nid_postfix(0.0f) == -std::numeric_limits<float>::infinity() && y1f_nid_postfix(0.0f) == -std::numeric_limits<float>::infinity());
    Require(ynf_nid_postfix(2, 0.0f) == -std::numeric_limits<float>::infinity());
    Require(std::fabs(ynf_nid_postfix(2, 3.0f) - static_cast<float>(-0.160400393484924)) < 1e-6f);
    Require(std::isnan(y0f_nid_postfix(-1.0f)));
}

static void CheckLgammaLargeFractions() {
    const RestoreFloatingPointState saved;
    constexpr struct {
        std::uint64_t bits;
        int sign;
    } cases[] = {
        {0xc310000000000001ull, -1}, {0xc310000000000003ull, -1},
        {0xc310000000000005ull, 1}, {0xc310000000000007ull, 1},
        {0xc31fffffffffffffull, 1}, {0xc320000000000001ull, -1},
        {0xc32fffffffffffffull, 1},
    };
    for (const int mode : {FE_TONEAREST, FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO}) {
        Require(std::fesetround(mode) == 0);
        for (const auto& test : cases) {
            for (const auto call : {lgamma_r_nid_postfix, gamma_r_nid_postfix}) {
                int sign = 0;
                asm volatile("fnclex");
                _mm_setcsr(_mm_getcsr() & ~0x3fu);
                errno = 37;
                const double result = call(std::bit_cast<double>(test.bits), &sign);
                Require(std::isfinite(result) && result < 0);
                Require(sign == test.sign && errno == 37);
                Require(((_mm_getcsr() | X87StatusWord()) & 0x05u) == 0);
            }
        }
    }
}

static void CheckLgammaNanFlags() {
    static constexpr std::uint64_t Quiet = 0x0008000000000000ull;
    for (const std::uint64_t bits : {0x7ff8000000000000ull, 0xfff8000000000000ull, 0x7ff8000000000123ull, 0xfff8000000000123ull, 0x7ff0000000000123ull, 0xfff0000000000123ull}) {
        const volatile double input = std::bit_cast<double>(bits);
        for (int entry = 0; entry < 3; ++entry) {
            int sign = 7;
            signgam_nid_postfix = 7;
            asm volatile("fnclex");
            _mm_setcsr(_mm_getcsr() & ~0x3fu);
            *__error_nid_postfix() = 0;
            const double result = entry == 0 ? lgamma_nid_postfix(input) : entry == 1 ? gamma_nid_postfix(input) : lgamma_r_nid_postfix(input, &sign);
            const unsigned flags = (_mm_getcsr() | X87StatusWord()) & 0x3f;
            Require(std::bit_cast<std::uint64_t>(result) == (bits | Quiet));
            Require(flags == ((bits & Quiet) != 0 ? 0u : 0x01u));
            Require(*__error_nid_postfix() == 0);
            Require((entry == 2 ? sign : signgam_nid_postfix) == 1);
        }
    }
    asm volatile("fnclex");
    _mm_setcsr(_mm_getcsr() & ~0x3fu);
}

static void CheckTrueGammaPoles() {
    const RestoreFloatingPointState saved;
    const auto check = [](auto function, auto value, auto expected) {
        asm volatile("fnclex");
        _mm_setcsr(0x1f84);
        errno = 37;
        const auto result = function(value);
        Require(std::bit_cast<decltype(expected)>(result) == expected);
        Require(errno == EDOM);
        Require(_mm_getcsr() == 0x1f85);
        Require((X87StatusWord() & 0x3f) == 1);
    };
    for (const double value : {-1.0, -2.0, -171.0, -0x1p53, -0x1p1023}) {
        check(tgamma_nid_postfix, value, 0xfff8000000000000ull);
    }
    for (const float value : {-1.0f, -2.0f, -171.0f, -0x1p24f, -0x1p127f}) {
        check(tgammaf_nid_postfix, value, 0xffc00000u);
    }
}

static void CheckTrueGammaRounding() {
    struct Case {
        std::uint64_t argument;
        std::uint64_t results[4];
        unsigned flags[4];
    };
    constexpr Case cases[] = {
        {0x3fb999999999999aull, {0x402306ea7b280d87ull, 0x402306ea7b280d87ull, 0x402306ea7b280d88ull, 0x402306ea7b280d87ull}, {0x20, 0x20, 0x20, 0x20}},
        {0x3ff762d86356be3full, {0x3fec56dc82a74aefull, 0x3fec56dc82a74aeeull, 0x3fec56dc82a74aefull, 0x3fec56dc82a74aeeull}, {0x20, 0x20, 0x20, 0x20}},
        {0x4008000000000000ull, {0x4000000000000000ull, 0x4000000000000000ull, 0x4000000000000001ull, 0x4000000000000000ull}, {0x20, 0x20, 0x20, 0x20}},
        {0x4018000000000000ull, {0x405e000000000000ull, 0x405dffffffffffffull, 0x405e000000000001ull, 0x405e000000000000ull}, {0x20, 0x20, 0x20, 0x20}},
        {0x4040400000000000ull, {0x4721d8e421e2396cull, 0x4721d8e421e2396bull, 0x4721d8e421e2396cull, 0x4721d8e421e2396bull}, {0x20, 0x20, 0x20, 0x20}},
        {0x4055400000000000ull, {0x5a33958df4743d96ull, 0x5a33958df4743d96ull, 0x5a33958df4743d97ull, 0x5a33958df4743d96ull}, {0x20, 0x20, 0x20, 0x20}},
        {0x4065740000000000ull, {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull, 0x7ff0000000000000ull}, {0x20, 0x20, 0x20, 0x20}},
        {0xbfb999999999999aull, {0xc0255f61032f6358ull, 0xc0255f61032f6358ull, 0xc0255f61032f6355ull, 0xc0255f61032f6358ull}, {0x20, 0x20, 0x20, 0x20}},
        {0xbfd0000000000000ull, {0xc0139b4e8b50f62bull, 0xc0139b4e8b50f62cull, 0xc0139b4e8b50f62bull, 0xc0139b4e8b50f62cull}, {0x20, 0x20, 0x20, 0x20}},
        {0xbfe0000000000000ull, {0xc00c5bf891b4ef6aull, 0xc00c5bf891b4ef6bull, 0xc00c5bf891b4ef69ull, 0xc00c5bf891b4ef6aull}, {0x20, 0x20, 0x20, 0x20}},
        {0xc065500000000000ull, {0x8017d2374dfcdb9dull, 0x8017d2374dfcdb9cull, 0x8017d2374dfcd5a9ull, 0x8017d2374dfcdb9dull}, {0x20, 0x20, 0x20, 0x20}},
        {0xc065700000000000ull, {0x0000238ee05c87a0ull, 0x0000238ee05c87a0ull, 0x0000238ee05c8797ull, 0x0000238ee05c87a0ull}, {0x20, 0x20, 0x20, 0x20}},
        {0xc065f00000000000ull, {0x000000000000a6a0ull, 0x000000000000a6a0ull, 0x000000000000a6a0ull, 0x000000000000a6a0ull}, {0x20, 0x20, 0x20, 0x20}},
    };
    const unsigned saved = _mm_getcsr();
    const int savedErrno = errno;
    for (const auto& sample : cases) {
        for (unsigned mode = 0; mode < 4; ++mode) {
            errno = 37;
            _mm_setcsr(0x1f80u | (mode << 13));
            const double result = tgamma_nid_postfix(std::bit_cast<double>(sample.argument));
            const unsigned status = _mm_getcsr();
            _mm_setcsr(saved);
            Require(std::bit_cast<std::uint64_t>(result) == sample.results[mode]);
            Require((status & 0x3fu) == sample.flags[mode]);
            Require(errno == 37);
        }
    }
    constexpr struct {
        float argument;
        std::uint32_t results[4];
        unsigned flags;
    } floatCases[] = {
        {3.0f, {0x40000000u, 0x40000000u, 0x40000001u, 0x40000000u}, 0x20},
        {6.0f, {0x42f00000u, 0x42efffffu, 0x42f00001u, 0x42f00000u}, 0x20},
        {85.0f, {0x7f800000u, 0x7f7fffffu, 0x7f800000u, 0x7f7fffffu}, 0x28},
        {171.625f, {0x7f800000u, 0x7f7fffffu, 0x7f800000u, 0x7f7fffffu}, 0x28},
        {171.62999f, {0x7f800000u, 0x7f7fffffu, 0x7f800000u, 0x7f7fffffu}, 0x28},
        {171.63f, {0x7f800000u, 0x7f800000u, 0x7f800000u, 0x7f800000u}, 0x04},
        {-170.5f, {0x80000000u, 0x80000001u, 0x80000000u, 0x80000000u}, 0x30},
        {-188.5f, {0x80000000u, 0x80000001u, 0x80000000u, 0x80000000u}, 0x30},
        {-189.5f, {0x00000000u, 0x00000000u, 0x00000001u, 0x00000000u}, 0x30},
    };
    for (const auto& sample : floatCases) {
        for (unsigned mode = 0; mode < 4; ++mode) {
            errno = 37;
            _mm_setcsr(0x1f80u | (mode << 13));
            const float result = tgammaf_nid_postfix(sample.argument);
            const unsigned status = _mm_getcsr();
            _mm_setcsr(saved);
            Require(std::bit_cast<std::uint32_t>(result) == sample.results[mode]);
            Require((status & 0x3fu) == sample.flags);
            Require(errno == 37);
        }
    }
    errno = savedErrno;
}

static void CheckDoubleClassification() {
    const struct { std::uint64_t bits; short code; } cases[] = {
        {0x0000000000000000ull, 0}, {0x8000000000000000ull, 0},
        {0x0000000000000001ull, -2}, {0x800fffffffffffffull, -2},
        {0x0010000000000000ull, -1}, {0xbff0000000000000ull, -1}, {0x7fefffffffffffffull, -1},
        {0x7ff0000000000000ull, 1}, {0xfff0000000000000ull, 1},
        {0x7ff0000000000001ull, 2}, {0x7ff8000000000000ull, 2}, {0xfff8000000000000ull, 2},
    };
    for (const auto& test : cases) {
        double value;
        std::memcpy(&value, &test.bits, sizeof(value));
        if (_Dtest_nid_postfix(&value) != test.code) {
            std::fprintf(stderr, "Guest _Dtest failed for %016llx\n", static_cast<unsigned long long>(test.bits));
            std::abort();
        }
    }
}

static void CheckFloorAndCeilWithDenormalsAreZero() {
    const auto saved = _mm_getcsr();
    for (const bool denormalsAreZero : {false, true}) {
        _mm_setcsr(0x1f80u | (denormalsAreZero ? 0x40u : 0u));
        const std::uint64_t up = std::bit_cast<std::uint64_t>(ceil_nid_postfix(std::bit_cast<double>(std::uint64_t{1})));
        const std::uint64_t upNegative = std::bit_cast<std::uint64_t>(ceil_nid_postfix(std::bit_cast<double>(0x8000000000000001ull)));
        const std::uint64_t down = std::bit_cast<std::uint64_t>(floor_nid_postfix(std::bit_cast<double>(0x800fffffffffffffull)));
        const std::uint64_t downPositive = std::bit_cast<std::uint64_t>(floor_nid_postfix(std::bit_cast<double>(0x000fffffffffffffull)));
        const std::uint32_t upSingle = std::bit_cast<std::uint32_t>(ceilf_nid_postfix(std::bit_cast<float>(0x007fffffu)));
        const std::uint32_t upSingleNegative = std::bit_cast<std::uint32_t>(ceilf_nid_postfix(std::bit_cast<float>(0x80000001u)));
        const std::uint32_t downSingle = std::bit_cast<std::uint32_t>(floorf_nid_postfix(std::bit_cast<float>(0x80000001u)));
        const std::uint32_t downSinglePositive = std::bit_cast<std::uint32_t>(floorf_nid_postfix(std::bit_cast<float>(0x00000001u)));
        const bool inexact = (_mm_getcsr() & 0x20u) != 0;
        _mm_setcsr(saved);
        Require(up == 0x3ff0000000000000ull && upNegative == 0x8000000000000000ull && down == 0xbff0000000000000ull && downPositive == 0);
        Require(upSingle == 0x3f800000u && upSingleNegative == 0x80000000u && downSingle == 0xbf800000u && downSinglePositive == 0);
        Require(inexact == !denormalsAreZero);
    }
}

static void CheckDoubleRounding(double value, std::int64_t expected, bool invalid) {
    for (const bool useLlround : {false, true}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        errno = 12345;
        const std::int64_t result = useLlround ? llround_nid_postfix(value) : lround_nid_postfix(value);
        Require(result == expected);
        Require((std::fetestexcept(FE_INVALID) != 0) == invalid);
        Require(errno == 12345);
    }
}

static void CheckIlogbReadsTheBits() {
    const auto saved = _mm_getcsr();
    for (const bool denormalsAreZero : {false, true}) {
        _mm_setcsr(0x1f80u | (denormalsAreZero ? 0x40u : 0u));
        const int smallest = ilogb_nid_postfix(std::bit_cast<double>(std::uint64_t{1}));
        const int largestSubnormal = ilogb_nid_postfix(std::bit_cast<double>(0x800fffffffffffffull));
        const int smallestSingle = ilogbf_nid_postfix(std::bit_cast<float>(0x80000001u));
        const int largestSubnormalSingle = ilogbf_nid_postfix(std::bit_cast<float>(0x007fffffu));
        const int signaling = ilogb_nid_postfix(std::bit_cast<double>(0x7ff0000000000001ull));
        const int signalingSingle = ilogbf_nid_postfix(std::bit_cast<float>(0x7f800001u));
        const int zero = ilogb_nid_postfix(-0.0);
        const unsigned flags = _mm_getcsr() & 0x3fu;
        _mm_setcsr(saved);
        Require(smallest == -1074 && largestSubnormal == -1023 && smallestSingle == -149 && largestSubnormalSingle == -127);
        Require(signaling == INT_MAX && signalingSingle == INT_MAX && zero == INT_MIN && flags == 0);
    }
}

static void CheckFloatRounding(float value, std::int64_t expected, bool invalid) {
    for (const bool useLlround : {false, true}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        errno = 12345;
        const std::int64_t result = useLlround ? llroundf_nid_postfix(value) : lroundf_nid_postfix(value);
        Require(result == expected);
        Require((std::fetestexcept(FE_INVALID) != 0) == invalid);
        Require(errno == 12345);
    }
}

static void CheckLroundRoundingModes() {
    const RestoreFloatingPointState saved;
    static constexpr int modes[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    static constexpr struct {
        std::uint64_t bits;
        std::int64_t expected[4];
        bool inexact;
    } doubles[] = {
        {0x3fdfffffffffffffull, {0, 0, 0, 0}, false},
        {0x3fe0000000000000ull, {1, 0, 1, 0}, true},
        {0x4004000000000000ull, {3, 2, 3, 2}, true},
        {0xc004000000000000ull, {-3, -3, -2, -2}, true},
        {0xc084c80000000000ull, {-665, -665, -665, -665}, true},
        {0xc084cc0000000000ull, {-666, -666, -665, -665}, true},
        {0x4330000000000001ull, {4503599627370497, 4503599627370497, 4503599627370498, 4503599627370497}, true},
        {0x4340000000000000ull, {9007199254740992, 9007199254740992, 9007199254740994, 9007199254740992}, true},
        {0x0000000000000000ull, {0, 0, 0, 0}, false},
    };
    static constexpr struct {
        std::uint32_t bits;
        std::int64_t expected[4];
        bool inexact;
    } floats[] = {
        {0x3effffffu, {0, 0, 0, 0}, false},
        {0x3f000000u, {1, 0, 1, 0}, true},
        {0x40200000u, {3, 2, 3, 2}, true},
        {0xc0200000u, {-3, -3, -2, -2}, true},
        {0xc4264000u, {-665, -665, -665, -665}, true},
        {0x59f24f21u, {8525493439561728, 8525493439561728, 8525493976432640, 8525493439561728}, true},
        {0x00000000u, {0, 0, 0, 0}, false},
    };
    for (int mode = 0; mode != 4; ++mode) {
        for (const bool useLlround : {false, true}) {
            for (const auto& item : doubles) {
                const double value = std::bit_cast<double>(item.bits);
                Require(std::fesetround(modes[mode]) == 0 && std::feclearexcept(FE_ALL_EXCEPT) == 0);
                const std::int64_t result = useLlround ? llround_nid_postfix(value) : lround_nid_postfix(value);
                const int exceptions = std::fetestexcept(FE_INVALID | FE_INEXACT);
                Require(std::fesetround(FE_TONEAREST) == 0);
                Require(result == item.expected[mode] && exceptions == (item.inexact ? FE_INEXACT : 0));
            }
            for (const auto& item : floats) {
                const float value = std::bit_cast<float>(item.bits);
                Require(std::fesetround(modes[mode]) == 0 && std::feclearexcept(FE_ALL_EXCEPT) == 0);
                const std::int64_t result = useLlround ? llroundf_nid_postfix(value) : lroundf_nid_postfix(value);
                const int exceptions = std::fetestexcept(FE_INVALID | FE_INEXACT);
                Require(std::fesetround(FE_TONEAREST) == 0);
                Require(result == item.expected[mode] && exceptions == (item.inexact ? FE_INEXACT : 0));
            }
        }
    }
}

struct TrigonometryCase {
    std::uint64_t mantissa;
    std::uint16_t signExponent;
    struct Result {
        std::uint64_t mantissa;
        std::uint16_t signExponent;
    } results[3];
};

static void CheckLongDoubleTrigonometry() {
    using LongDoubleFunction = long double (APS5_VABI *)(long double);
    const LongDoubleFunction functions[] = {sinl_nid_postfix, cosl_nid_postfix, tanl_nid_postfix};
    const long double infinity = std::numeric_limits<long double>::infinity();
    const long double nan = std::numeric_limits<long double>::quiet_NaN();
    Require(ExtendedBits(sinl_nid_postfix(0.0L), 0, 0) && ExtendedBits(sinl_nid_postfix(-0.0L), 0, 0x8000));
    Require(ExtendedBits(tanl_nid_postfix(0.0L), 0, 0) && ExtendedBits(tanl_nid_postfix(-0.0L), 0, 0x8000));
    Require(ExtendedBits(cosl_nid_postfix(0.0L), 0x8000000000000000ull, 0x3fff) && ExtendedBits(cosl_nid_postfix(-0.0L), 0x8000000000000000ull, 0x3fff));
    const long double tiny = MakeExtended(1, 0);
    Require(ExtendedBits(sinl_nid_postfix(tiny), 1, 0) && ExtendedBits(sinl_nid_postfix(-tiny), 1, 0x8000));
    Require(ExtendedBits(tanl_nid_postfix(tiny), 1, 0) && ExtendedBits(tanl_nid_postfix(-tiny), 1, 0x8000));
    Require(ExtendedBits(cosl_nid_postfix(tiny), 0x8000000000000000ull, 0x3fff));
    for (const LongDoubleFunction function : functions) {
        for (const long double input : {infinity, -infinity}) {
            std::feclearexcept(FE_ALL_EXCEPT);
            *__error_nid_postfix() = 12345;
            Require(std::isnan(function(input)) && std::fetestexcept(FE_INVALID) != 0 && *__error_nid_postfix() == 12345);
        }
        Require(std::isnan(function(nan)) && std::isnan(function(-nan)));
    }
    const TrigonometryCase cases[] = {
        {0x8000000000000000ull, 0x3ffe, {{0xf57743a2582f7f44ull, 0x3ffd}, {0xe0a94032dbea7ceeull, 0x3ffe}, {0x8bda7adf9a3a5219ull, 0x3ffe}}},
        {0x8000000000000000ull, 0x3fff, {{0xd76aa47848677021ull, 0x3ffe}, {0x8a51407da8345c92ull, 0x3ffe}, {0xc75922e5f71d2dc5ull, 0x3fff}}},
        {0x8000000000000000ull, 0x4000, {{0xe8c7b7568da22efdull, 0x3ffe}, {0xd51132ba9b902522ull, 0xbffd}, {0x8bd7b1704a87c1dbull, 0xc000}}},
        {0xc000000000000000ull, 0x4000, {{0x9081c36db6aada79ull, 0x3ffc}, {0xfd7025f42f2e9308ull, 0xbffe}, {0x91f7b892a5c37866ull, 0xbffc}}},
        {0x9000000000000000ull, 0xc001, {{0xfa3f69ee3a040354ull, 0x3ffe}, {0xd7dadaa2c1eb52fdull, 0xbffc}, {0x946506315faca600ull, 0xc001}}},
        {0xb333333333333333ull, 0x3ffe, {{0xa4eb734a30cdc2a7ull, 0x3ffe}, {0xc3ccb294fcec930cull, 0x3ffe}, {0xd7a03617e3c572a6ull, 0x3ffe}}},
        {0x999999999999999aull, 0xbffd, {{0x974e6cadd5d19c2bull, 0xbffd}, {0xf490eea1784dd2c9ull, 0x3ffe}, {0x9e61522714ccbdccull, 0xbffd}}},
        {0x999999999999999aull, 0x3fff, {{0xee9a1d10d2ae246aull, 0x3ffe}, {0xb986f4a1dbce99b1ull, 0x3ffd}, {0xa49e21d658b26b2cull, 0x4000}}},
        {0xa000000000000000ull, 0x4000, {{0x9935786e7e558405ull, 0x3ffe}, {0xcd17bf7c2c5be958ull, 0xbffe}, {0xbf3cda7005d8a565ull, 0xbffe}}},
        {0xc800000000000000ull, 0x4005, {{0x81a12dbc626dc038ull, 0xbffe}, {0xdcc0edfb32fefb20ull, 0x3ffe}, {0x9653a6b15ae9bd7cull, 0xbffe}}},
        {0xc0e6b645a1cac083ull, 0x400c, {{0xb43eac484b8de7c6ull, 0xbffe}, {0xb5ca61ddf13ccd3bull, 0x3ffe}, {0xfdd2c1b191917a13ull, 0xbffe}}},
        {0x9b66666666666666ull, 0xc005, {{0xbe98e598fb253c77ull, 0xbffe}, {0xaae7ce497015c131ull, 0xbffe}, {0x8ebf88f235c29989ull, 0x3fff}}},
        {0xa2425ff75e14fc32ull, 0x3f9b, {{0xa2425ff75e14fc32ull, 0x3f9b}, {0x8000000000000000ull, 0x3fff}, {0xa2425ff75e14fc32ull, 0x3f9b}}},
        {0x9502f90000000000ull, 0x4020, {{0xf99a63c4b5271a66ull, 0xbffd}, {0xdf84c480e498cc19ull, 0x3ffe}, {0x8ef0007a21fa82f2ull, 0xbffe}}},
        {0x9502f90000000000ull, 0xc020, {{0xf99a63c4b5271a66ull, 0x3ffd}, {0xdf84c480e498cc19ull, 0x3ffe}, {0x8ef0007a21fa82f2ull, 0x3ffe}}},
        {0xde0b6b3a76400000ull, 0x403a, {{0xfe333cc682e96d39ull, 0xbffe}, {0xf26d039603acd38cull, 0x3ffb}, {0x86377fdeb0569285ull, 0xc002}}},
        {0x8ac7230489e80000ull, 0x403e, {{0xed5402fb8152e223ull, 0xbffe}, {0xbff39204a4b1ae2eull, 0xbffd}, {0x9e4240c88410a8a2ull, 0x4000}}},
        {0xe5f4c8d0a2c28f5cull, 0x4023, {{0xd3dc7648c9cc2cd6ull, 0xbffd}, {0xe90e1f51ae37fc8eull, 0xbffe}, {0xe8b82baa21930f73ull, 0x3ffd}}},
        {0xbf21e44003acdd2dull, 0x43e3, {{0xb5412e861ddef8ecull, 0x3ffe}, {0xb4c8a3d095a93267ull, 0xbffe}, {0x805558d665b191bcull, 0xbfff}}},
        {0xbf21e44003acdd2dull, 0xc3e3, {{0xb5412e861ddef8ecull, 0xbffe}, {0xb4c8a3d095a93267ull, 0xbffe}, {0x805558d665b191bcull, 0x3fff}}},
        {0xf38db1f9dd3dac05ull, 0x4cf8, {{0xc2f9afe0adbddf48ull, 0xbffe}, {0xa5e4b533a97eac09ull, 0xbffe}, {0x967065652b917a33ull, 0x3fff}}},
        {0xd1ba8323fe558c61ull, 0x73e6, {{0x90de0837a745738aull, 0x3ffe}, {0xd31143593ff9dec5ull, 0x3ffe}, {0xafb4fff78a51d56bull, 0x3ffe}}},
        {0xd1ba8323fe558c61ull, 0xf3e6, {{0x90de0837a745738aull, 0xbffe}, {0xd31143593ff9dec5ull, 0x3ffe}, {0xafb4fff78a51d56bull, 0xbffe}}},
        {0xffffffffffffffffull, 0x7ffe, {{0xfdfd9d4b6d0e5f7cull, 0x3ffe}, {0x800bbd0061d4f543ull, 0xbffc}, {0xfde654994ce86fdbull, 0xc001}}},
        {0xc90fdaa22168c235ull, 0x3ffe, {{0xb504f333f9de6484ull, 0x3ffe}, {0xb504f333f9de6484ull, 0x3ffe}, {0x8000000000000000ull, 0x3fff}}},
        {0xc90fdaa22168c234ull, 0x3ffe, {{0xb504f333f9de6484ull, 0x3ffe}, {0xb504f333f9de6485ull, 0x3ffe}, {0xfffffffffffffffeull, 0x3ffe}}},
        {0xc90fdaa22168c234ull, 0xbffe, {{0xb504f333f9de6484ull, 0xbffe}, {0xb504f333f9de6485ull, 0x3ffe}, {0xfffffffffffffffeull, 0xbffe}}},
        {0xcccccccccccccccdull, 0x3ffe, {{0xb7a4a615fff665dbull, 0x3ffe}, {0xb25b5ef38cc32a6full, 0x3ffe}, {0x83cb323c9db05471ull, 0x3fff}}},
        {0xc90fdaa21fffffffull, 0x4018, {{0xb4611adea7f5cd1full, 0xbff1}, {0xfffffff01ce9abb2ull, 0x3ffe}, {0xb4611ae9d9a8376full, 0xbff1}}},
        {0xc90fdaa200000000ull, 0x4018, {{0x85a302c14d5a039cull, 0xbff6}, {0xffffdd1e994afed9ull, 0x3ffe}, {0x85a314f6a015a8e4ull, 0xbff6}}},
        {0xc90fdaa2ffffffffull, 0x4018, {{0xde957d09bb9a9fe5ull, 0x3ff8}, {0xfff9f3b0d49bdb28ull, 0x3ffe}, {0xde9abf5e50450e03ull, 0x3ff8}}},
        {0x8000000000000000ull, 0x0001, {{0x8000000000000000ull, 0x0001}, {0x8000000000000000ull, 0x3fff}, {0x8000000000000000ull, 0x0001}}},
        {0xa000000000000000ull, 0x0001, {{0xa000000000000000ull, 0x0001}, {0x8000000000000000ull, 0x3fff}, {0xa000000000000000ull, 0x0001}}},
        {0xc90fdaa22168c235ull, 0x3fff, {{0x8000000000000000ull, 0x3fff}, {0xece675d1fc8f8cbbull, 0xbfbd}, {0x8a51e04daabda35full, 0xc040}}},
        {0xc90fdaa22168c235ull, 0xbfff, {{0x8000000000000000ull, 0xbfff}, {0xece675d1fc8f8cbbull, 0xbfbd}, {0x8a51e04daabda35full, 0x4040}}},
        {0xc90fdaa22168c235ull, 0x4000, {{0xece675d1fc8f8cbbull, 0xbfbe}, {0x8000000000000000ull, 0xbfff}, {0xece675d1fc8f8cbbull, 0x3fbe}}},
        {0x96cbe3f9990e91a8ull, 0x4001, {{0x8000000000000000ull, 0xbfff}, {0xd8d66c2ebeb5d4c6ull, 0x3fc0}, {0x971e224f6c0521c6ull, 0xc03d}}},
        {0x96cbe3f9990e91a8ull, 0xc001, {{0x8000000000000000ull, 0x3fff}, {0xd8d66c2ebeb5d4c6ull, 0x3fc0}, {0x971e224f6c0521c6ull, 0x403d}}},
        {0xc90fdaa22168c235ull, 0x4001, {{0xece675d1fc8f8cbbull, 0x3fbf}, {0x8000000000000000ull, 0x3fff}, {0xece675d1fc8f8cbbull, 0x3fbf}}},
        {0xfb53d14aa9c2f2c2ull, 0x4001, {{0x8000000000000000ull, 0x3fff}, {0xa0804d19eecdbfa9ull, 0xbfbd}, {0xcc29165941e7936eull, 0xc040}}},
        {0xfb53d14aa9c2f2c2ull, 0xc001, {{0x8000000000000000ull, 0xbfff}, {0xa0804d19eecdbfa9ull, 0xbfbd}, {0xcc29165941e7936eull, 0x4040}}},
        {0xafeddf4ddd3ba9eeull, 0x4002, {{0x8000000000000000ull, 0xbfff}, {0xb0b658e8430264dcull, 0xbfc0}, {0xb96e6d3a6649930eull, 0x403d}}},
        {0xafeddf4ddd3ba9eeull, 0xc002, {{0x8000000000000000ull, 0x3fff}, {0xb0b658e8430264dcull, 0xbfc0}, {0xb96e6d3a6649930eull, 0xc03d}}},
        {0x9d1462ceaa19d7b9ull, 0x4006, {{0xe6ebf3f3f2afda0eull, 0xbfc4}, {0x8000000000000000ull, 0x3fff}, {0xe6ebf3f3f2afda0eull, 0xbfc4}}},
        {0xbfbf88503fa2f219ull, 0x4013, {{0x8000000000000000ull, 0xbfff}, {0xfd8a9ae013a84a53ull, 0xbfd1}, {0x813dbfc5ab21e438ull, 0x402c}}},
        {0xbfbf88503fa2f219ull, 0xc013, {{0x8000000000000000ull, 0x3fff}, {0xfd8a9ae013a84a53ull, 0xbfd1}, {0x813dbfc5ab21e438ull, 0xc02c}}},
        {0xc90fe7331f12e44bull, 0x4013, {{0x8000000000000000ull, 0x3fff}, {0xa1d35dafce09a9beull, 0x3fd2}, {0xca7d520df81c615cull, 0x402b}}},
        {0xc90fe7331f12e44bull, 0xc013, {{0x8000000000000000ull, 0xbfff}, {0xa1d35dafce09a9beull, 0x3fd2}, {0xca7d520df81c615cull, 0xc02b}}},
        {0xc90fdaa4181064caull, 0x4020, {{0x8000000000000000ull, 0x3fff}, {0xc262407b6660996full, 0x3fdd}, {0xa892df6cdbb26a04ull, 0x4020}}},
        {0xc90fdaa4181064caull, 0xc020, {{0x8000000000000000ull, 0xbfff}, {0xc262407b6660996full, 0x3fdd}, {0xa892df6cdbb26a04ull, 0xc020}}},
        {0xb6dd60e7c7cdf3fbull, 0x4027, {{0xfffffffffffff36aull, 0xbffe}, {0xa08c77fb421a56aaull, 0xbfe5}, {0xcc199d55f80d9712ull, 0x4018}}},
        {0xb6dd60e7c7cdf3fbull, 0xc027, {{0xfffffffffffff36aull, 0x3ffe}, {0xa08c77fb421a56aaull, 0xbfe5}, {0xcc199d55f80d9712ull, 0xc018}}},
        {0xc90fdaa22168c28dull, 0x403b, {{0xffdb921c8ba030f9ull, 0xbffe}, {0x888d728222aae2e1ull, 0x3ffa}, {0xefd5373c35468ce8ull, 0xc003}}},
        {0xc90fdaa22168c28dull, 0xc03b, {{0xffdb921c8ba030f9ull, 0x3ffe}, {0x888d728222aae2e1ull, 0x3ffa}, {0xefd5373c35468ce8ull, 0x4003}}},
        {0x9e9c2224714f9850ull, 0x4063, {{0xdfe4ba9066492516ull, 0xbffe}, {0xf841705cf082bca4ull, 0x3ffd}, {0xe6e0bc0ada6a14ceull, 0xbfff}}},
        {0x9e9c2224714f9850ull, 0xc063, {{0xdfe4ba9066492516ull, 0x3ffe}, {0xf841705cf082bca4ull, 0x3ffd}, {0xe6e0bc0ada6a14ceull, 0x3fff}}},
        {0xe5cfae1f975c21f4ull, 0x414b, {{0x8bbddcbf03b85291ull, 0xbffb}, {0xff6742fa70ad6f11ull, 0x3ffe}, {0x8c116e848bc53d13ull, 0xbffb}}},
        {0xe5cfae1f975c21f4ull, 0xc14b, {{0x8bbddcbf03b85291ull, 0x3ffb}, {0xff6742fa70ad6f11ull, 0x3ffe}, {0x8c116e848bc53d13ull, 0x3ffb}}},
        {0xc90fdaa22168c235ull, 0x5387, {{0xe105dd82b3b1045eull, 0x3ffe}, {0xf42302b76cbafeadull, 0xbffd}, {0xebf51581decbfac7ull, 0xbfff}}},
        {0xc90fdaa22168c235ull, 0xd387, {{0xe105dd82b3b1045eull, 0xbffe}, {0xf42302b76cbafeadull, 0xbffd}, {0xebf51581decbfac7ull, 0x3fff}}},
    };
    for (const TrigonometryCase& test : cases) {
        const long double input = MakeExtended(test.mantissa, test.signExponent);
        for (int index = 0; index < 3; index++) {
            if (!ExtendedBits(functions[index](input), test.results[index].mantissa, test.results[index].signExponent)) {
                std::fprintf(stderr, "Guest trigonometric function %d failed for %La\n", index, input);
                std::abort();
            }
        }
    }
}

static void CheckLongDoubleRounding(long double value, std::int64_t expected, bool invalid) {
    std::feclearexcept(FE_ALL_EXCEPT);
    errno = 12345;
    const std::int64_t result = llroundl_nid_postfix(value);
    if (result != expected || (std::fetestexcept(FE_INVALID) != 0) != invalid || errno != 12345) {
        std::fprintf(stderr, "llroundl failed for %La: expected %lld, got %lld\n", value,
            static_cast<long long>(expected), static_cast<long long>(result));
        std::abort();
    }
}

static void CheckNoConversionZero() {
    for (const char* text : {"", " ", "-", " -", "+", "-.", "+.", "-x", "-.e1", "-e5", "- 1", "  -."}) {
        char* end = nullptr;
        const double parsed = strtod_nid_postfix(text, &end);
        Require(parsed == 0. && !std::signbit(parsed) && end == text);
        const bool negative = std::strchr(text, '-') != nullptr;
        const bool loneSign = negative && text[std::strlen(text) - 1] == '-';
        const float parsedFloat = strtof_nid_postfix(text, &end);
        Require(parsedFloat == 0.f && std::signbit(parsedFloat) == (negative && !loneSign) && end == text);
        const long double parsedLong = strtold_nid_postfix(text, &end);
        Require(parsedLong == 0.L && std::signbit(parsedLong) == negative && end == text);
        Require(!std::signbit(atof_nid_postfix(text)));
    }
    for (const char* text : {"-i", "-in", "-N", "-nax"}) {
        char* end = nullptr;
        const float parsedFloat = strtof_nid_postfix(text, &end);
        Require(parsedFloat == 0.f && std::signbit(parsedFloat) && end == text);
        Require(!std::signbit(strtold_nid_postfix(text, nullptr)));
    }
    struct SignedNan { const char* text; std::uint32_t bits; };
    for (const SignedNan& signedNan : {SignedNan{"-nan", 0xffc00000u}, SignedNan{"-NAN", 0xffc00000u}, SignedNan{" -nan(5)", 0xffc00005u}}) {
        const char* const text = signedNan.text;
        char* end = nullptr;
        const float parsedFloat = strtof_nid_postfix(text, &end);
        Require(std::bit_cast<std::uint32_t>(parsedFloat) == signedNan.bits && end == text + std::strlen(text));
    }
    Require(std::bit_cast<std::uint32_t>(strtof_nid_postfix("nan", nullptr)) == 0x7fc00000u);
    char* end = nullptr;
    const char negativeZero[] = "-0.0x";
    const double parsed = strtod_nid_postfix(negativeZero, &end);
    Require(parsed == 0. && std::signbit(parsed) && end == negativeZero + 4);
    for (const char* text : {"-0", "-.0", "-0e5", "-0x0p0", "-0x"}) {
        const double keptDouble = strtod_nid_postfix(text, &end);
        Require(keptDouble == 0. && std::signbit(keptDouble) && end != text);
        const float keptFloat = strtof_nid_postfix(text, &end);
        Require(keptFloat == 0.f && std::signbit(keptFloat) && end != text);
        const long double keptLong = strtold_nid_postfix(text, nullptr);
        Require(keptLong == 0.L && std::signbit(keptLong));
    }
    Require(strtod_nid_postfix("-inf", nullptr) == -std::numeric_limits<double>::infinity());
    Require(std::isnan(atof_nid_postfix("nan")));
    const double noEndPointer = strtod_nid_postfix("-.", nullptr);
    Require(noEndPointer == 0. && !std::signbit(noEndPointer));
    const char16_t wide[] = u"-.";
    char16_t* wideEnd = nullptr;
    const char16_t wideKept[] = u" -0.0x";
    const double keptWide = wcstod_nid_postfix(wideKept, &wideEnd);
    Require(keptWide == 0. && std::signbit(keptWide) && wideEnd == wideKept + 5);
    const double parsedWide = wcstod_nid_postfix(wide, &wideEnd);
    Require(parsedWide == 0. && !std::signbit(parsedWide) && wideEnd == wide);
    const float parsedWideFloat = wcstof_nid_postfix(wide, &wideEnd);
    Require(parsedWideFloat == 0.f && std::signbit(parsedWideFloat) && wideEnd == wide);
    const long double parsedWideLong = wcstold_nid_postfix(wide, &wideEnd);
    Require(parsedWideLong == 0.L && std::signbit(parsedWideLong) && wideEnd == wide);
}

template<typename TValue, std::size_t TBytes>
static void RequireCharacteristic(const unsigned char (&constant)[16], TValue expected) {
    TValue value;
    std::memcpy(&value, constant, sizeof(value));
    Require(value == expected);
    for (std::size_t index = TBytes; index < 16; ++index) Require(constant[index] == 0);
}

template<typename TValue, std::size_t TBytes>
static void RequireCharacteristics(const DinkumwareFloatCharacteristics& table, const int (&integers)[6]) {
    const int fields[] = {table.digits, table.mantissaDigits, table.maxExponent10, table.maxExponent, table.minExponent10, table.minExponent};
    for (int index = 0; index < 6; ++index) Require(fields[index] == integers[index]);
    RequireCharacteristic<TValue, TBytes>(table.epsilon, std::numeric_limits<TValue>::epsilon());
    RequireCharacteristic<TValue, TBytes>(table.max, std::numeric_limits<TValue>::max());
    RequireCharacteristic<TValue, TBytes>(table.min, std::numeric_limits<TValue>::min());
}

static void CheckDinkumwareFloatCharacteristics() {
    static_assert(sizeof(DinkumwareFloatCharacteristics) == 80 && offsetof(DinkumwareFloatCharacteristics, epsilon) == 32);
    RequireCharacteristics<float, 4>(_Flt_nid_postfix, {FLT_DIG, FLT_MANT_DIG, FLT_MAX_10_EXP, FLT_MAX_EXP, FLT_MIN_10_EXP, FLT_MIN_EXP});
    RequireCharacteristics<double, 8>(_Dbl_nid_postfix, {DBL_DIG, DBL_MANT_DIG, DBL_MAX_10_EXP, DBL_MAX_EXP, DBL_MIN_10_EXP, DBL_MIN_EXP});
    RequireCharacteristics<long double, 10>(_Ldbl_nid_postfix, {18, 64, 4932, 16384, -4931, -16381});
    for (const auto* table : {&_Flt_nid_postfix, &_Dbl_nid_postfix, &_Ldbl_nid_postfix})
        for (std::size_t index = 24; index < 32; ++index) Require(reinterpret_cast<const unsigned char*>(table)[index] == 0);
}

static void CheckCbrtConsoleBits() {
    constexpr std::uint64_t cases[][2] = {
        {0x0000000000000000ull, 0x0000000000000000ull}, {0x8000000000000000ull, 0x8000000000000000ull},
        {0x0000000000000001ull, 0x2990000000000000ull}, {0x8000000000000001ull, 0xa990000000000000ull},
        {0x000fffffffffffffull, 0x2aa428a2f98d728aull}, {0x0010000000000000ull, 0x2aa428a2f98d728bull},
        {0x3ff0000000000000ull, 0x3ff0000000000000ull}, {0xbff0000000000000ull, 0xbff0000000000000ull},
        {0x4020000000000000ull, 0x4000000000000000ull}, {0xc03b000000000000ull, 0xc008000000000000ull},
        {0x408f400000000000ull, 0x4024000000000000ull}, {0x4000000000000000ull, 0x3ff428a2f98d728bull},
        {0x3fe0000000000000ull, 0x3fe965fea53d6e3dull}, {0x7fefffffffffffffull, 0x554428a2f98d728bull},
        {0xffefffffffffffffull, 0xd54428a2f98d728bull}, {0x7ff0000000000000ull, 0x7ff0000000000000ull},
        {0xfff0000000000000ull, 0xfff0000000000000ull}, {0x7ff8000000000001ull, 0x7ff8000000000001ull},
        {0xfff8000000000002ull, 0xfff8000000000002ull}, {0x3ffa0ccfe147c94dull, 0x3ff2d29f09b6d6a3ull},
        {0xbf840fe48e07e54dull, 0xbfcb634d0e8f50ffull}, {0x3fa7d31e3ec31ee2ull, 0x3fd70508d1167185ull},
        {0xc050f6b81592ae3full, 0xc01050a4409443faull}, {0xc0506b7f30c60f3cull, 0xc0102385f7679661ull},
        {0xc039809ec6db32bcull, 0xc0078c3d13f2e055ull},
    };
    for (const auto& [input, expected] : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(cbrt_nid_postfix(std::bit_cast<double>(input))) == expected && errno == 1234);
    }
}

static void CheckLogbConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t expected;
    } cases[] = {
        {0x0000000000000000ull, 0xfff0000000000000ull},
        {0x8000000000000000ull, 0xfff0000000000000ull},
        {0x0000000000000001ull, 0xc090c80000000000ull},
        {0x8000000000000001ull, 0xc090c80000000000ull},
        {0x000fffffffffffffull, 0xc08ff80000000000ull},
        {0x0010000000000000ull, 0xc08ff00000000000ull},
        {0x3fe8000000000000ull, 0xbff0000000000000ull},
        {0x4020000000000000ull, 0x4008000000000000ull},
        {0xc020000000000000ull, 0x4008000000000000ull},
        {0x7fefffffffffffffull, 0x408ff80000000000ull},
        {0x7ff0000000000000ull, 0x7ff0000000000000ull},
        {0xfff0000000000000ull, 0x7ff0000000000000ull},
        {0x7ff0000000000001ull, 0x7ff8000000000001ull},
        {0xfff4000000000123ull, 0xfffc000000000123ull},
        {0x7ff8000000000456ull, 0x7ff8000000000456ull},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(logb_nid_postfix(std::bit_cast<double>(item.input))) == item.expected && errno == 1234);
    }
    constexpr struct {
        std::uint32_t input;
        std::uint32_t expected;
    } floatCases[] = {
        {0x00000000u, 0xff800000u},
        {0x80000000u, 0xff800000u},
        {0x00000001u, 0xc3150000u},
        {0x80000001u, 0xc3150000u},
        {0x007fffffu, 0xc2fe0000u},
        {0x00800000u, 0xc2fc0000u},
        {0x3f400000u, 0xbf800000u},
        {0x41000000u, 0x40400000u},
        {0xc1000000u, 0x40400000u},
        {0x7f7fffffu, 0x42fe0000u},
        {0x7f800000u, 0x7f800000u},
        {0xff800000u, 0x7f800000u},
        {0x7f800001u, 0x7fc00001u},
        {0xffa00123u, 0xffe00123u},
        {0x7fc00456u, 0x7fc00456u},
    };
    for (const auto& item : floatCases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(logbf_nid_postfix(std::bit_cast<float>(item.input))) == item.expected && errno == 1234);
    }
}
static void CheckExpfConsoleBits() {
    constexpr struct {
        std::uint32_t input;
        std::uint32_t expected;
        int error;
    } cases[] = {
        {0x3c0001e7u, 0x3f810104u, 0}, {0x3f000306u, 0x3fd30bcau, 0}, {0x4020050du, 0x4142fae2u, 0}, {0x42a00707u, 0x792d17d8u, 0},
        {0xbf40091eu, 0x3ef1d16au, 0}, {0xc2a00b0bu, 0x05bbd45eu, 0}, {0x00000000u, 0x3f800000u, 0}, {0x80000000u, 0x3f800000u, 0},
        {0x00000001u, 0x3f800000u, 0}, {0x38800000u, 0x3f800200u, 0}, {0x3f800000u, 0x402df854u, 0}, {0x42b17217u, 0x7f7fff84u, 0},
        {0x42b17218u, 0x7f800000u, ERANGE}, {0x7f7fffffu, 0x7f800000u, ERANGE}, {0x7f800000u, 0x7f800000u, 0}, {0xff800000u, 0x00000000u, 0},
        {0xc2aeac50u, 0x007fffe6u, 0}, {0xc2b00000u, 0x0041edc4u, 0}, {0xc2cff1b5u, 0x00000000u, 0}, {0xc2cff1b6u, 0x00000000u, ERANGE},
        {0xff7fffffu, 0x00000000u, ERANGE}, {0x7fc00001u, 0x7fc00001u, 0}, {0xffc00002u, 0xffc00002u, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(expf_nid_postfix(std::bit_cast<float>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}


static void CheckTanhfConsoleBits() {
    constexpr std::uint32_t cases[][2] = {
        {0x3c00012cu, 0x3c000082u}, {0x3e000327u, 0x3dfeb2ffu}, {0x3f000555u, 0x3eeca303u}, {0x3fc007c2u, 0x3f67ba9au},
        {0x40801412u, 0x3f7fd443u}, {0xbf400dddu, 0xbf22a163u}, {0xc0101094u, 0xbf7a62ccu}, {0x3a000c01u, 0x3a000c01u},
        {0x00000000u, 0x00000000u}, {0x80000000u, 0x80000000u}, {0x00000001u, 0x00000001u}, {0x39000000u, 0x39000000u},
        {0x3f800000u, 0x3f42f7d6u}, {0xbf800000u, 0xbf42f7d6u}, {0x41100000u, 0x3f800000u}, {0x410fffffu, 0x3f7fffffu},
        {0xc1100000u, 0xbf800000u}, {0x7f7fffffu, 0x3f800000u}, {0x7f800000u, 0x3f800000u}, {0xff800000u, 0xbf800000u},
        {0x7fc00001u, 0x7fc00001u}, {0xffc00002u, 0xffc00002u},
    };
    for (const auto& [input, expected] : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(tanhf_nid_postfix(std::bit_cast<float>(input))) == expected && errno == 1234);
    }
}

static void CheckTanhfEnvironment() {
    const unsigned saved = _mm_getcsr();
    constexpr unsigned inexact = _MM_EXCEPT_INEXACT;
    constexpr unsigned denormal = _MM_EXCEPT_DENORM;
    constexpr struct {
        unsigned magnitude;
        unsigned result;
        unsigned flags;
    } cases[] = {
        {0, 0, 0}, {1, 1, denormal | inexact}, {0x007fffff, 0x007fffff, denormal | inexact},
        {0x00800000, 0x00800000, inexact}, {0x397fffff, 0x397fffff, inexact},
        {0x41100000, 0x3f800000, 0}, {0x41100001, 0x3f800000, 0},
        {0x7f7fffff, 0x3f800000, 0}, {0x7f800000, 0x3f800000, 0},
    };
    for (const auto& item : cases) {
        for (unsigned sign : {0u, 0x80000000u}) {
            for (unsigned rounding : {0u, 0x2000u, 0x4000u, 0x6000u}) {
                for (unsigned mode : {0u, 0x40u, 0x8000u, 0x8040u}) {
                    const unsigned control = 0x1f80u | _MM_EXCEPT_DIV_ZERO | rounding | mode;
                    const unsigned raised = (mode & 0x40u) && (item.flags & denormal) ? 0u : item.flags;
                    *__error_nid_postfix() = 1234;
                    _mm_setcsr(control);
                    const float result = tanhf_nid_postfix(std::bit_cast<float>(item.magnitude | sign));
                    const unsigned status = _mm_getcsr();
                    Require(std::bit_cast<std::uint32_t>(result) == (item.result | sign));
                    Require(status == (control | raised) && *__error_nid_postfix() == 1234);
                }
            }
        }
    }
    _mm_setcsr(saved);
}

static void CheckAsinfAtanfEnvironment() {
    const unsigned saved = _mm_getcsr();
    constexpr unsigned inexact = _MM_EXCEPT_INEXACT;
    constexpr unsigned denormal = _MM_EXCEPT_DENORM;
    constexpr struct {
        unsigned magnitude;
        unsigned result;
        unsigned flags;
    } cases[] = {
        {0, 0, 0},
        {1, 1, denormal | inexact},
        {0x007fffff, 0x007fffff, denormal | inexact},
        {0x00800000, 0x00800000, inexact},
        {0x397fffff, 0x397fffff, inexact},
    };
    for (const auto& item : cases) {
        for (unsigned sign : {0u, 0x80000000u}) {
            for (unsigned rounding : {0u, 0x2000u, 0x4000u, 0x6000u}) {
                for (unsigned mode : {0u, 0x40u, 0x8000u, 0x8040u}) {
                    const unsigned control = 0x1f80u | _MM_EXCEPT_DIV_ZERO | rounding | mode;
                    const unsigned raised = (mode & 0x40u) && (item.flags & denormal) ? 0u : item.flags;
                    *__error_nid_postfix() = 1234;
                    _mm_setcsr(control);
                    const float asinfResult = asinf_nid_postfix(std::bit_cast<float>(item.magnitude | sign));
                    const unsigned asinfStatus = _mm_getcsr();
                    Require(std::bit_cast<std::uint32_t>(asinfResult) == (item.result | sign));
                    Require(asinfStatus == (control | raised) && *__error_nid_postfix() == 1234);

                    *__error_nid_postfix() = 1234;
                    _mm_setcsr(control);
                    const float atanfResult = atanf_nid_postfix(std::bit_cast<float>(item.magnitude | sign));
                    const unsigned atanfStatus = _mm_getcsr();
                    Require(std::bit_cast<std::uint32_t>(atanfResult) == (item.result | sign));
                    Require(atanfStatus == (control | raised) && *__error_nid_postfix() == 1234);
                }
            }
        }
    }
    _mm_setcsr(saved);
}

static void CheckExpm1fConsoleBits() {
    constexpr struct {
        std::uint32_t input;
        std::uint32_t expected;
        int error;
    } cases[] = {
        {0x3c00012cu, 0x3c008184u, 0}, {0x3e000327u, 0x3e085ba4u, 0}, {0x3eb17218u, 0x3ed413cdu, 0}, {0x3eb17219u, 0x3ed413ceu, 0},
        {0x3f000555u, 0x3f261b64u, 0}, {0x3f851591u, 0x3fea09e4u, 0}, {0x3f851592u, 0x3fea09e6u, 0}, {0x40801412u, 0x4256eda6u, 0},
        {0x41a00707u, 0x4de823d5u, 0}, {0x42a00707u, 0x792d17d8u, 0}, {0xbe800d0du, 0xbe629660u, 0}, {0xbf400dddu, 0xbf071989u, 0},
        {0xc0101094u, 0xbf650b8bu, 0}, {0xc1800f0fu, 0xbf7ffffeu, 0}, {0x32ffffffu, 0x32ffffffu, 0}, {0x33000000u, 0x33000000u, 0},
        {0x00000000u, 0x00000000u, 0}, {0x80000000u, 0x80000000u, 0}, {0x00000001u, 0x00000001u, 0}, {0x3f800000u, 0x3fdbf0a8u, 0},
        {0xbf800000u, 0xbf21d2a7u, 0}, {0x42b17217u, 0x7f7fff84u, 0}, {0x42b17218u, 0x7f800000u, ERANGE}, {0x42b17220u, 0x7f800000u, ERANGE},
        {0x7f7fffffu, 0x7f800000u, ERANGE}, {0x7f800000u, 0x7f800000u, 0}, {0xff800000u, 0xbf800000u, 0}, {0xc195b843u, 0xbf800000u, 0},
        {0xc195b844u, 0xbf800000u, 0}, {0xc2000000u, 0xbf800000u, 0}, {0xff7fffffu, 0xbf800000u, 0}, {0x4195b844u, 0x4cfffff9u, 0},
        {0x7fc00001u, 0x7fc00001u, 0}, {0xffc00002u, 0xffc00002u, 0},
    };
    for (const auto& item : cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(expm1f_nid_postfix(std::bit_cast<float>(item.input))) == item.expected);
        Require(errno == (item.error != 0 ? item.error : 1234));
    }
}



static void CheckRemainderConsoleBits() {
    constexpr struct {
        std::uint64_t x;
        std::uint64_t y;
        std::uint64_t expected;
        int quotient;
        int expectedErrno;
    } cases[] = {
        {0x4016000000000000ull, 0x4008000000000000ull, 0xbfe0000000000000ull, 2, 0},
        {0xc01c000000000000ull, 0x4008000000000000ull, 0xbff0000000000000ull, -2, 0},
        {0x401c000000000000ull, 0xc000000000000000ull, 0xbff0000000000000ull, -4, 0},
        {0xc010000000000000ull, 0x4000000000000000ull, 0x8000000000000000ull, -2, 0},
        {0x7fefffffffffffffull, 0x3ff0000000000001ull, 0x3ef8000000000000ull, 0, 0},
        {0x7fe0000000000000ull, 0x0000000000000003ull, 0x8000000000000001ull, 3, 0},
        {0x0000000000000007ull, 0x0000000000000002ull, 0x8000000000000001ull, 4, 0},
        {0x3ff0000000000000ull, 0x7ff0000000000000ull, 0x3ff0000000000000ull, 0, 0},
        {0x3ff0000000000000ull, 0x0000000000000000ull, 0xfff8000000000000ull, 0, EDOM},
        {0xfff0000000000000ull, 0x3ff0000000000000ull, 0xfff8000000000000ull, 0, EDOM},
        {0x7ff8000000000123ull, 0x0000000000000000ull, 0x7ff8000000000123ull, 0, 0},
        {0x3ff0000000000000ull, 0x7ff8000000000456ull, 0x7ff8000000000456ull, 0, 0},
        {0x7ff8000000000123ull, 0xfff8000000000456ull, 0xfff8000000000456ull, 0, 0},
        {0xfff8000000000456ull, 0x7ff8000000000123ull, 0xfff8000000000456ull, 0, 0},
        {0x7ff0000000000001ull, 0x3ff0000000000000ull, 0x7ff8000000000001ull, 0, 0},
    };
    for (const auto& item : cases) {
        const double x = std::bit_cast<double>(item.x);
        const double y = std::bit_cast<double>(item.y);
        const int expectedErrno = item.expectedErrno != 0 ? item.expectedErrno : 1234;
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(remainder_nid_postfix(x, y)) == item.expected && errno == expectedErrno);
        int quotient = 77;
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(remquo_nid_postfix(x, y, &quotient)) == item.expected && errno == expectedErrno);
        Require(std::isnan(std::bit_cast<double>(item.expected)) || quotient == item.quotient);
    }
    constexpr struct {
        std::uint32_t x;
        std::uint32_t y;
        std::uint32_t expected;
        int quotient;
        int expectedErrno;
    } floatCases[] = {
        {0x40b00000u, 0x40400000u, 0xbf000000u, 2, 0},
        {0xc0e00000u, 0x40400000u, 0xbf800000u, -2, 0},
        {0x40e00000u, 0xc0000000u, 0xbf800000u, -4, 0},
        {0xc0800000u, 0x40000000u, 0x80000000u, -2, 0},
        {0x7f7fffffu, 0x3f800001u, 0x3ac00000u, 0, 0},
        {0x7f000000u, 0x00000003u, 0x00000001u, 5, 0},
        {0x00000007u, 0x00000002u, 0x80000001u, 4, 0},
        {0x3f800000u, 0x7f800000u, 0x3f800000u, 0, 0},
        {0x3f800000u, 0x00000000u, 0xffc00000u, 0, EDOM},
        {0xff800000u, 0x3f800000u, 0xffc00000u, 0, EDOM},
        {0x7fc00123u, 0x00000000u, 0x7fc00123u, 0, 0},
        {0x3f800000u, 0x7fc00456u, 0x7fc00456u, 0, 0},
        {0x7fc00123u, 0xffc00456u, 0xffc00456u, 0, 0},
        {0xffc00456u, 0x7fc00123u, 0xffc00456u, 0, 0},
        {0x7f800001u, 0x3f800000u, 0x7fc00001u, 0, 0},
    };
    for (const auto& item : floatCases) {
        const float x = std::bit_cast<float>(item.x);
        const float y = std::bit_cast<float>(item.y);
        const int expectedErrno = item.expectedErrno != 0 ? item.expectedErrno : 1234;
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(remainderf_nid_postfix(x, y)) == item.expected && errno == expectedErrno);
        int quotient = 77;
        errno = 1234;
        Require(std::bit_cast<std::uint32_t>(remquof_nid_postfix(x, y, &quotient)) == item.expected && errno == expectedErrno);
        Require(std::isnan(std::bit_cast<float>(item.expected)) || quotient == item.quotient);
    }
}

static void CheckAtanConsoleBits() {
    constexpr std::uint64_t atanCases[][2] = {
        {0x0000000000000000ull, 0x0000000000000000ull}, {0x8000000000000000ull, 0x8000000000000000ull},
        {0x3e3fffffffffffffull, 0x3e3fffffffffffffull}, {0x3fdbffffffffffffull, 0x3fda64eec3cc23fcull},
        {0x3fdc000000000000ull, 0x3fda64eec3cc23fdull}, {0x3fe6000000000000ull, 0x3fe345f01cce37bbull},
        {0xbff0000000000000ull, 0xbfe921fb54442d18ull}, {0x3ff3000000000000ull, 0x3febde70ed439fe7ull},
        {0x4003800000000000ull, 0x3ff2e75728833a54ull}, {0xc010000000000000ull, 0xbff5368c951e9cfdull},
        {0x4410000000000000ull, 0x3ff921fb54442d18ull}, {0x7ff0000000000000ull, 0x3ff921fb54442d18ull},
        {0xfff0000000000000ull, 0xbff921fb54442d18ull}, {0x3fad508ceb7f682cull, 0x3fad485dbf410edfull},
        {0x3fa082f78cc13f61ull, 0x3fa08180a68db531ull}, {0x3faeddbbe09a8750ull, 0x3faed42ea4a74ad3ull},
        {0x3fac3936c3cca451ull, 0x3fac31e8af531a27ull},
    };
    for (const auto& [input, expected] : atanCases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(atan_nid_postfix(std::bit_cast<double>(input))) == expected && errno == 1234);
    }
    constexpr std::uint64_t atan2Cases[][3] = {
        {0x0000000000000000ull, 0xbff0000000000000ull, 0x400921fb54442d18ull}, {0x8000000000000000ull, 0xbff0000000000000ull, 0xc00921fb54442d18ull},
        {0x3ff0000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull}, {0x7ff0000000000000ull, 0x7ff0000000000000ull, 0x3fe921fb54442d18ull},
        {0xfff0000000000000ull, 0xfff0000000000000ull, 0xc002d97c7f3321d2ull}, {0x3ff0000000000000ull, 0xfff0000000000000ull, 0x400921fb54442d18ull},
        {0xbff0000000000000ull, 0x7ff0000000000000ull, 0x8000000000000000ull}, {0x4400000000000000ull, 0x3ff8000000000000ull, 0x3ff921fb54442d18ull},
        {0x3c00000000000000ull, 0xc000000000000000ull, 0x400921fb54442d18ull}, {0x4008000000000000ull, 0x3ff0000000000000ull, 0x3ff3fc176b7a8560ull},
        {0xc000000000000000ull, 0xc008000000000000ull, 0xc0046dc09ec29433ull}, {0x3fe774163fc8a61cull, 0xbfa03b1919b0841eull, 0x3ff9d308efab3d4eull},
        {0x3f89168e4bb7028dull, 0xbf770218cd6ae2acull, 0x40000181c1e22d3cull}, {0x4001cb803efd1d84ull, 0x403006a063c24f8eull, 0x3fc1a744f5606d17ull},
        {0x40482af634e7d295ull, 0xbfc02d27b8b994d8ull, 0x3ff92cb0ec26f870ull}, {0xbf7313a5e3168694ull, 0x406689afeebd4e09ull, 0xbefb15f897fdbebbull},
        {0xbfc6d4284a7ef189ull, 0xbfa287cd540b2831ull, 0xbffc560b5133f96cull},
        {0x7ff0000000000001ull, 0x7ff8000000000456ull, 0x7ff8000000000001ull}, {0x7ff8000000000456ull, 0xfff4000000000123ull, 0x7ff8000000000456ull},
        {0x7ff8000000000123ull, 0xfff8000000000456ull, 0x7ff8000000000123ull}, {0xfff8000000000456ull, 0x7ff8000000000123ull, 0xfff8000000000456ull},
        {0x3ff0000000000000ull, 0x7ff0000000000001ull, 0x7ff8000000000001ull}, {0xfff4000000000123ull, 0x4000000000000000ull, 0xfffc000000000123ull},
    };
    for (const auto& [y, x, expected] : atan2Cases) {
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(atan2_nid_postfix(std::bit_cast<double>(y), std::bit_cast<double>(x))) == expected && errno == 1234);
    }
    Require(std::isnan(atan_nid_postfix(std::numeric_limits<double>::quiet_NaN())));
    Require(std::isnan(atan2_nid_postfix(std::numeric_limits<double>::quiet_NaN(), 1.0)) && std::isnan(atan2_nid_postfix(1.0, std::numeric_limits<double>::quiet_NaN())));
}

static void CheckAsinEdgeFlags() {
    for (const double input : {2.0, -2.0, std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(), -std::numeric_limits<double>::quiet_NaN()}) {
        errno = 0;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::isnan(asin_nid_postfix(input)) && errno == EDOM && std::fetestexcept(FE_INVALID) != 0);
    }
}

static void CheckTinyInverseTrigFlags() {
    for (const auto function : {asin_nid_postfix, atan_nid_postfix}) {
        for (const double input : {0.0, -0.0, 0x1p-30, -0x1p-30,
                                   std::numeric_limits<double>::denorm_min(), -std::numeric_limits<double>::denorm_min()}) {
            const auto bits = std::bit_cast<std::uint64_t>(input);
            const int expected = (bits << 1) == 0 ? 0 : FE_INEXACT;
            errno = 1234;
            std::feclearexcept(FE_ALL_EXCEPT);
            const auto result = std::bit_cast<std::uint64_t>(function(input));
            Require(result == bits && errno == 1234 && std::fetestexcept(StandardExceptions) == expected);
        }
    }
}

static void CheckAcosEdgeFlags() {
    for (const double input : {2.0, -2.0, std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(), -std::numeric_limits<double>::quiet_NaN()}) {
        errno = 0;
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::isnan(acos_nid_postfix(input)) && errno == EDOM && std::fetestexcept(FE_INVALID) != 0);
    }
}

static void CheckAsinConsoleBits() {
    constexpr struct {
        std::uint64_t input;
        std::uint64_t arcsine;
        std::uint64_t arccosine;
        int error;
    } cases[] = {
        {0x0000000000000000ull, 0x0000000000000000ull, 0x3ff921fb54442d18ull, 0},
        {0x8000000000000000ull, 0x8000000000000000ull, 0x3ff921fb54442d18ull, 0},
        {0x3c5fffffffffffffull, 0x3c5fffffffffffffull, 0x3ff921fb54442d18ull, 0},
        {0x3c60000000000001ull, 0x3c60000000000001ull, 0x3ff921fb54442d18ull, 0},
        {0x3e4fffffffffffffull, 0x3e4fffffffffffffull, 0x3ff921fb50442d18ull, 0},
        {0x3fdfffffffffffffull, 0x3fe0c152382d7365ull, 0x3ff0c152382d7366ull, 0},
        {0x3fe0000000000000ull, 0x3fe0c152382d7366ull, 0x3ff0c152382d7366ull, 0},
        {0xbfe0000000000000ull, 0xbfe0c152382d7366ull, 0x4000c152382d7366ull, 0},
        {0x3fef332fffffffffull, 0x3ff58c24298fce5aull, 0x3fccaeb955a2f5f1ull, 0},
        {0x3fef333300000000ull, 0x3ff58c2ae9ab49eaull, 0x3fccae8354c71975ull, 0},
        {0x3fefffffffffffffull, 0x3ff921fb50442d18ull, 0x3e50000000000000ull, 0},
        {0x3ff0000000000000ull, 0x3ff921fb54442d18ull, 0x0000000000000000ull, 0},
        {0xbff0000000000000ull, 0xbff921fb54442d18ull, 0x400921fb54442d18ull, 0},
        {0x3ff0000000000001ull, 0xfff8000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x4000000000000000ull, 0xfff8000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x7ff0000000000000ull, 0xfff8000000000000ull, 0xfff8000000000000ull, EDOM},
        {0xfff0000000000000ull, 0xfff8000000000000ull, 0xfff8000000000000ull, EDOM},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull, 0x7ff8000000000001ull, EDOM},
        {0xfff8000000000002ull, 0xfff8000000000002ull, 0xfff8000000000002ull, EDOM},
        {0x3fef4102aaf38ef0ull, 0x3ff5abc7e3600d9dull, 0x3fcbb19b8720fbddull, 0},
        {0x3fe1d8de839010b5ull, 0x3fe2eeb7b354f40full, 0x3fef553ef5336622ull, 0},
        {0x3fef65cb5053bcb7ull, 0x3ff605fae8f77005ull, 0x3fc8e0035a65e897ull, 0},
        {0x3fde7903ac7bb90aull, 0x3fdfc2a6add69bbfull, 0x3ff13151a8ce8628ull, 0},
        {0xbfdf8699dc276e9cull, 0xbfe07b672130013dull, 0x4000afd7726e16dbull, 0},
        {0x3fe7a9958a59ff39ull, 0x3feaa1d4c5dfa9c2ull, 0x3fe7a221e2a8b06eull, 0},
    };
    for (const auto& item : cases) {
        const double x = std::bit_cast<double>(item.input);
        const int expected = item.error != 0 ? item.error : 1234;
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(asin_nid_postfix(x)) == item.arcsine && errno == expected);
        errno = 1234;
        Require(std::bit_cast<std::uint64_t>(acos_nid_postfix(x)) == item.arccosine && errno == expected);
    }
}

static void CheckRoundFlagsAndSignalingNans() {
    constexpr int Flags = FE_INVALID | FE_DIVBYZERO | FE_OVERFLOW | FE_UNDERFLOW | FE_INEXACT;
    const auto raised = [] {
        const int flags = std::fetestexcept(FE_ALL_EXCEPT) & Flags;
        std::feclearexcept(FE_ALL_EXCEPT);
        return flags;
    };
    const auto wide = [](std::uint64_t bits) { return std::bit_cast<double>(bits); };
    const auto narrow = [](std::uint32_t bits) { return std::bit_cast<float>(bits); };
    const auto round = [](std::uint64_t bits) { return std::bit_cast<std::uint64_t>(round_nid_postfix(std::bit_cast<double>(bits))); };
    const auto roundf = [](std::uint32_t bits) { return std::bit_cast<std::uint32_t>(roundf_nid_postfix(std::bit_cast<float>(bits))); };
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(round(0x4004000000000000ull) == 0x4008000000000000ull && round(0xc004000000000000ull) == 0xc008000000000000ull && raised() == 0);
    Require(round(0x3fe0000000000000ull) == 0x3ff0000000000000ull && round(0x3fdfffffffffffffull) == 0 && round(0xbfd0000000000000ull) == 0x8000000000000000ull && raised() == 0);
    Require(round(0x8000000000000000ull) == 0x8000000000000000ull && round(0x4330000000000000ull) == 0x4330000000000000ull && raised() == 0);
    Require(round(0x4340000000000000ull) == 0x4340000000000000ull && raised() == FE_INEXACT);
    Require(round(0xc340000000000001ull) == 0xc340000000000001ull && raised() == FE_INEXACT);
    Require(round(0x7ff4000000000000ull) == 0x7ff4000000000000ull && raised() == 0);
    Require(roundf(0x40200000u) == 0x40400000u && roundf(0xc0200000u) == 0xc0400000u && roundf(0x3f000000u) == 0x3f800000u && roundf(0x3e800000u) == 0 && raised() == 0);
    Require(roundf(0x80000000u) == 0x80000000u && roundf(0x4b000000u) == 0x4b000000u && raised() == 0);
    Require(roundf(0x4b800000u) == 0x4b800000u && raised() == FE_INEXACT);
    Require(roundf(0xcb800001u) == 0xcb800001u && raised() == FE_INEXACT);
    Require(roundf(0x7fa00000u) == 0x7fa00000u && raised() == 0);
    Require(std::bit_cast<std::uint64_t>(fdim_nid_postfix(wide(0x7ff4000000000000ull), 1.0)) == 0x7ff4000000000000ull && raised() == 0);
    Require(std::bit_cast<std::uint64_t>(fdim_nid_postfix(1.0, wide(0x7ff4000000000000ull))) == 0x7ff4000000000000ull && raised() == 0);
    Require(std::bit_cast<std::uint64_t>(fdim_nid_postfix(0x1p-68, 1.0)) == 0 && raised() == FE_INEXACT);
    Require(std::bit_cast<std::uint32_t>(fdimf_nid_postfix(narrow(0x7fa00000u), 1.0f)) == 0x7fa00000u && raised() == 0);
    Require(std::bit_cast<std::uint32_t>(fdimf_nid_postfix(1.0f, narrow(0x7fa00000u))) == 0x7fa00000u && raised() == 0);
    Require(std::bit_cast<std::uint32_t>(fdimf_nid_postfix(0x1p-66f, 1.0f)) == 0 && raised() == FE_INEXACT);
}

static void CheckFdimFlags() {
    const double infinity = std::numeric_limits<double>::infinity();
    const double nan = std::numeric_limits<double>::quiet_NaN();
    for (const double same : {infinity, -infinity}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::bit_cast<std::uint64_t>(fdim_nid_postfix(same, same)) == 0 && std::fetestexcept(FE_INVALID) != 0);
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::bit_cast<std::uint32_t>(fdimf_nid_postfix(static_cast<float>(same), static_cast<float>(same))) == 0 && std::fetestexcept(FE_INVALID) != 0);
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(fdim_nid_postfix(3.0, 1.0) == 2.0 && fdim_nid_postfix(1.0, 3.0) == 0.0 && fdim_nid_postfix(infinity, 1.0) == infinity && fdim_nid_postfix(-infinity, 1.0) == 0.0);
    Require(fdimf_nid_postfix(3.0f, 1.0f) == 2.0f && fdimf_nid_postfix(1.0f, 3.0f) == 0.0f);
    Require(std::isnan(fdim_nid_postfix(nan, 1.0)) && std::isnan(fdim_nid_postfix(1.0, nan)) && std::isnan(fdimf_nid_postfix(1.0f, std::numeric_limits<float>::quiet_NaN())));
    Require(std::fetestexcept(FE_INVALID) == 0);
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(std::bit_cast<std::uint64_t>(fdim_nid_postfix(-1e308, 1e308)) == 0 && std::fetestexcept(FE_OVERFLOW | FE_INEXACT) == (FE_OVERFLOW | FE_INEXACT));
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(fdim_nid_postfix(1e308, -1e308) == infinity && std::fetestexcept(FE_OVERFLOW | FE_INEXACT) == (FE_OVERFLOW | FE_INEXACT));
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(std::bit_cast<std::uint32_t>(fdimf_nid_postfix(-3e38f, 3e38f)) == 0 && std::fetestexcept(FE_OVERFLOW | FE_INEXACT) == (FE_OVERFLOW | FE_INEXACT));
}

static void CheckExpm1OverflowEnvironment() {
    const RestoreFloatingPointState saved;
    const unsigned savedCsr = _mm_getcsr();
    const std::uint64_t inputs[] = {0x40862e42fefa39f0ull, 0x40862e42fefa39f1ull, 0x408f400000000000ull, 0x7fefffffffffffffull, 0x7ff0000000000000ull};
    const int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    double (APS5_VABI * volatile call)(double) = expm1_nid_postfix;
    for (unsigned mode = 0; mode != 4; ++mode) {
        for (unsigned denorm = 0; denorm != 4; ++denorm) {
            const unsigned control = 0x1f80u | (mode << 13u) | ((denorm & 1u) ? 0x40u : 0u) | ((denorm & 2u) ? 0x8000u : 0u);
            for (unsigned sticky : {0u, 5u, 32u}) {
                for (std::uint64_t input : inputs) {
                    Require(std::fesetenv(FE_DFL_ENV) == 0 && std::fesetround(rounding[mode]) == 0);
                    const int seedFlags = ((sticky & 1u) ? FE_INVALID : 0) | ((sticky & 4u) ? FE_DIVBYZERO : 0) | ((sticky & 32u) ? FE_INEXACT : 0);
                    Require(std::feraiseexcept(seedFlags) == 0);
                    _mm_setcsr(control | sticky);
                    GuestFloatingPointEnvironment before;
                    Require(fegetenv_nid_postfix(&before) == 0);
                    errno = 1234;
                    const auto result = std::bit_cast<std::uint64_t>(call(std::bit_cast<double>(input)));
                    const int error = errno;
                    GuestFloatingPointEnvironment after;
                    Require(fegetenv_nid_postfix(&after) == 0);
                    const unsigned raised = input == 0x7ff0000000000000ull ? 0u : 0x28u;
                    const int expectedError = raised == 0 ? 1234 : ERANGE;
                    if (result != 0x7ff0000000000000ull || after.mxcsr != (control | sticky | raised) || (after.status & 0x3fu) != ((before.status & 0x3fu) | raised) || after.control != before.control || error != expectedError) {
                        std::fprintf(stderr, "expm1 overflow: input=%016llx mode=%u denorm=%u sticky=%u bits=%016llx csr=%x x87=%x errno=%d\n", static_cast<unsigned long long>(input), mode, denorm, sticky, static_cast<unsigned long long>(result), after.mxcsr, after.status, error);
                        Require(false);
                    }
                }
            }
        }
    }
    _mm_setcsr(savedCsr);
}

static void CheckLog1pDomainEnvironment() {
    const RestoreFloatingPointState saved;
    const unsigned savedCsr = _mm_getcsr();
    const struct {
        std::uint64_t input;
        std::uint64_t result;
        unsigned sseRaised;
        unsigned x87Raised;
        bool domain;
    } cases[] = {
        {0xbff0000000000000ull, 0xfff0000000000000ull, 0, 0, false},
        {0xbff0000000000001ull, 0xfff8000000000000ull, 1, 1, true},
        {0xc000000000000000ull, 0xfff8000000000000ull, 1, 1, true},
        {0xffefffffffffffffull, 0xfff8000000000000ull, 1, 1, true},
        {0xfff0000000000000ull, 0xfff8000000000000ull, 1, 1, true},
        {0xfff8000000000001ull, 0xfff8000000000001ull, 1, 1, true},
        {0xfff0000000000001ull, 0xfff8000000000001ull, 1, 1, true},
        {0x7ff8000000000001ull, 0x7ff8000000000001ull, 0, 0, false},
        {0x7ff0000000000001ull, 0x7ff8000000000001ull, 1, 0, false},
    };
    const int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
    double (APS5_VABI * volatile call)(double) = log1p_nid_postfix;
    for (unsigned mode = 0; mode != 4; ++mode) {
        for (unsigned denorm = 0; denorm != 4; ++denorm) {
            const unsigned control = 0x1f80u | (mode << 13u) | ((denorm & 1u) ? 0x40u : 0u) | ((denorm & 2u) ? 0x8000u : 0u);
            for (unsigned sticky : {0u, 5u, 32u}) {
                for (const auto& item : cases) {
                    Require(std::fesetenv(FE_DFL_ENV) == 0 && std::fesetround(rounding[mode]) == 0);
                    const int seedFlags = ((sticky & 1u) ? FE_INVALID : 0) | ((sticky & 4u) ? FE_DIVBYZERO : 0) | ((sticky & 32u) ? FE_INEXACT : 0);
                    Require(std::feraiseexcept(seedFlags) == 0);
                    _mm_setcsr(control | sticky);
                    GuestFloatingPointEnvironment before;
                    Require(fegetenv_nid_postfix(&before) == 0);
                    errno = 1234;
                    const auto result = std::bit_cast<std::uint64_t>(call(std::bit_cast<double>(item.input)));
                    const int error = errno;
                    GuestFloatingPointEnvironment after;
                    Require(fegetenv_nid_postfix(&after) == 0);
                    if (result != item.result || after.mxcsr != (control | sticky | item.sseRaised) || (after.status & 0x3fu) != ((before.status & 0x3fu) | item.x87Raised) || after.control != before.control || error != (item.domain ? EDOM : 1234)) {
                        std::fprintf(stderr, "log1p domain: input=%016llx mode=%u denorm=%u sticky=%u bits=%016llx csr=%x x87=%x errno=%d\n", static_cast<unsigned long long>(item.input), mode, denorm, sticky, static_cast<unsigned long long>(result), after.mxcsr, after.status, error);
                        Require(false);
                    }
                }
            }
        }
    }
    _mm_setcsr(savedCsr);
}

template<typename Call>
static bool RejectsKeepingErrno(Call call) {
    errno = 71;
    bool caught = false;
    try { call(); }
    catch (const std::invalid_argument&) { caught = true; }
    return caught && errno == 71;
}

static void CheckFrexpModfGuestPointers() {
    static const int readOnlyExponent = 7;
    static const double readOnlyDouble = 7.0;
    static const float readOnlyFloat = 7.0f;
    auto* const unmappedExponent = reinterpret_cast<int*>(std::uintptr_t{0x10});
    auto* const lockedExponent = const_cast<int*>(&readOnlyExponent);
    Require(RejectsKeepingErrno([&] { frexp_nid_postfix(12.0, unmappedExponent); }));
    Require(RejectsKeepingErrno([&] { frexp_nid_postfix(0.0, lockedExponent); }));
    Require(RejectsKeepingErrno([&] { frexpf_nid_postfix(12.0f, unmappedExponent); }));
    Require(RejectsKeepingErrno([&] { frexpf_nid_postfix(INFINITY, lockedExponent); }));
    Require(RejectsKeepingErrno([&] { frexpl_nid_postfix(12.0L, unmappedExponent); }));
    Require(RejectsKeepingErrno([&] { frexpl_nid_postfix(0.375L, lockedExponent); }));
    Require(RejectsKeepingErrno([&] { modf_nid_postfix(2.5, reinterpret_cast<double*>(std::uintptr_t{0x10})); }));
    Require(RejectsKeepingErrno([&] { modf_nid_postfix(0.5, const_cast<double*>(&readOnlyDouble)); }));
    Require(RejectsKeepingErrno([&] { modff_nid_postfix(2.5f, reinterpret_cast<float*>(std::uintptr_t{0x10})); }));
    Require(RejectsKeepingErrno([&] { modff_nid_postfix(0x1p30f, const_cast<float*>(&readOnlyFloat)); }));
    const unsigned savedCsr = _mm_getcsr();
    _mm_setcsr(savedCsr & ~63u);
    Require(RejectsKeepingErrno([&] { modff_nid_postfix(std::bit_cast<float>(0x7fa00000u), reinterpret_cast<float*>(std::uintptr_t{0x10})); }));
    const unsigned rejectedCsr = _mm_getcsr();
    _mm_setcsr(savedCsr);
    Require((rejectedCsr & 63u) == 0);
    Require(*static_cast<const volatile int*>(&readOnlyExponent) == 7);
    Require(*static_cast<const volatile double*>(&readOnlyDouble) == 7.0);
    Require(*static_cast<const volatile float*>(&readOnlyFloat) == 7.0f);
    int exponent = 0;
    Require(frexp_nid_postfix(12.0, &exponent) == 0.75 && exponent == 4);
    Require(frexpf_nid_postfix(12.0f, &exponent) == 0.75f && exponent == 4);
    Require(frexpl_nid_postfix(12.0L, &exponent) == 0.75L && exponent == 4);
    double whole = 0.0;
    Require(modf_nid_postfix(-2.5, &whole) == -0.5 && whole == -2.0);
    float wholeFloat = 0.0f;
    Require(modff_nid_postfix(-2.5f, &wholeFloat) == -0.5f && wholeFloat == -2.0f);
}

int main() {
    CheckExpfConsoleBits();
    CheckFdimFlags();
    CheckRoundFlagsAndSignalingNans();
    CheckRemainderConsoleBits();
    CheckRandomStateAndClassificationGuestPointers();
    CheckFloatClassification();
    CheckDinkumwareConstants();
    CheckNoConversionZero();
    CheckMissingClassificationExports();
    CheckFloatMathExports();
    CheckIntegerConversions();
    CheckConversionEndPointers();
    CheckCbrtfConsoleBits();
    CheckCbrtlConsoleBits();
    CheckHypotlConsoleBits();
    CheckExtendedLogStatus();
    CheckExtendedMath();
    CheckAcosl();
    CheckAtanl();
    CheckAtan2l();
    CheckExp2l();
    CheckTrigfConsoleBits();
    Require(atof_nid_postfix(" -12.5tail") == -12.5);
    char* end = nullptr;
    const char input[] = "0x1.8p+2 remainder";
    Require(strtof_nid_postfix(input, &end) == 6.f && end == input + 8);
    const char invalid[] = "invalid";
    Require(strtof_nid_postfix(invalid, &end) == 0.f && end == invalid);
    *__error_nid_postfix() = 0;
    Require(std::isinf(strtof_nid_postfix("1e1000", nullptr)));
    Require(*__error_nid_postfix() == 34);
    Require(strtold_nid_postfix("1.0000000000000000001!", &end) > 1.L && *end == '!');
    CheckNanConversions();
    CheckModfDecomposition();
    Require(fmodf_nid_postfix(5.5f, 2.f) == 1.5f);
    Require(fmodf_nid_postfix(-5.5f, 2.f) == -1.5f);
    Require(std::signbit(fmodf_nid_postfix(-4.f, 2.f)));
    Require(std::isnan(fmodf_nid_postfix(1.f, 0.f)));
    int quo = 0;
    Require(remquo_nid_postfix(7.0, 3.0, &quo) == 1.0 && (quo & 7) == 2);
    Require(remquo_nid_postfix(-7.0, 3.0, &quo) == -1.0 && (quo & 7) == ((-2) & 7));
    int quof = 0;
    Require(remquof_nid_postfix(7.0f, 3.0f, &quof) == 1.0f && (quof & 7) == 2);
    Require(remquof_nid_postfix(-7.0f, 3.0f, &quof) == -1.0f && (quof & 7) == ((-2) & 7));
    Require(std::bit_cast<std::uint32_t>(nanf_nid_postfix(nullptr)) == 0x7fc00000u);
    Require(std::bit_cast<std::uint32_t>(nanf_nid_postfix("")) == 0x7fc00000u);
    Require(std::bit_cast<std::uint32_t>(nanf_nid_postfix("123")) == 0x7fc00000u);
    Require(!std::signbit(nanf_nid_postfix("")));
    Require(std::bit_cast<std::uint64_t>(nan_nid_postfix(nullptr)) == 0x7ff8000000000000ull);
    Require(std::bit_cast<std::uint64_t>(nan_nid_postfix("")) == 0x7ff8000000000000ull);
    Require(std::bit_cast<std::uint64_t>(nan_nid_postfix("123")) == 0x7ff8000000000000ull);
    Require(!std::signbit(nan_nid_postfix("")));
    Require(std::abs(asinf_nid_postfix(0.5f) - 0.5235988f) < 0.000001f);
    Require(std::abs(acosf_nid_postfix(0.5f) - 1.0471976f) < 0.000001f);
    Require(std::abs(atan2f_nid_postfix(1.f, -1.f) - 2.3561945f) < 0.000001f);
    Require(tanf_nid_postfix(0.f) == 0.f);
    unsigned int randomState = 1;
    Require(rand_r_nid_postfix(&randomState) == 16807 && randomState == 16807u);
    Require(rand_r_nid_postfix(&randomState) == 282475249 && rand_r_nid_postfix(&randomState) == 1622650073);
    randomState = 0;
    Require(rand_r_nid_postfix(&randomState) == 0x2ae1b767 && randomState == 0x2ae1b767u);
    randomState = 0x7fffffffu;
    Require(rand_r_nid_postfix(&randomState) == 0 && randomState == 0u);
    randomState = 0x7ffffffeu;
    Require(rand_r_nid_postfix(&randomState) == 2147466840 && randomState == 2147466840u);
    randomState = 0xffffffffu;
    Require(rand_r_nid_postfix(&randomState) == 2147466840 && randomState == 2147466840u);
    randomState = 0x3039u;
    Require(rand_r_nid_postfix(&randomState) == 0xc5dee2f && rand_r_nid_postfix(&randomState) == 0x6ac05600);
    randomState = 0x80000000u;
    Require(rand_r_nid_postfix(&randomState) == 0x7fffbe58 && rand_r_nid_postfix(&randomState) == 0x6f29c50e);
    srand_nid_postfix(1);
    Require(rand_nid_postfix() == 408024109 && rand_nid_postfix() == 11635919 && rand_nid_postfix() == 196474438);
    srand_nid_postfix(0);
    Require(rand_nid_postfix() == 0 && rand_nid_postfix() == 408024109);
    srand_nid_postfix(0xffffffffu);
    Require(rand_nid_postfix() == 876841727 && rand_nid_postfix() == 830605684);
    srand_nid_postfix(0x2au);
    Require(rand_nid_postfix() == 0x3d720f6e && rand_nid_postfix() == 0x3800fec1 && rand_nid_postfix() == 0xf6ada53);
    srand_nid_postfix(0x7fffffffu);
    Require(rand_nid_postfix() == 0xdf8cb69 && rand_nid_postfix() == 0x30ba327f && rand_nid_postfix() == 0x2ebfb7d2);
    srand_nid_postfix(0x80000000u);
    Require(rand_nid_postfix() == 0x264abf96 && rand_nid_postfix() == 0x1919cb21 && rand_nid_postfix() == 0x39c42149);
    for (int step = 0; step < 1000; ++step) Require(static_cast<unsigned int>(rand_nid_postfix()) <= 0x3fffffffu);
    bool threw = false;
    try { rand_r_nid_postfix(nullptr); } catch (...) { threw = true; }
    Require(threw);
    Require(hypot_nid_postfix(3.0, 4.0) == 5.0 && hypot_nid_postfix(-3.0, -4.0) == 5.0 && hypotf_nid_postfix(3.f, -4.f) == 5.f);
    Require(copysign_nid_postfix(1.0, 2.0) == 1.0 && copysign_nid_postfix(1.0, -2.0) == -1.0);
    Require(copysign_nid_postfix(-1.0, 2.0) == 1.0 && copysign_nid_postfix(-1.0, -2.0) == -1.0);
    Require(std::bit_cast<std::uint64_t>(copysign_nid_postfix(0.0, -1.0)) == 0x8000000000000000ull);
    Require(std::bit_cast<std::uint64_t>(copysign_nid_postfix(-0.0, 1.0)) == 0);
    Require(copysign_nid_postfix(INFINITY, -1.0) == -INFINITY && copysign_nid_postfix(-INFINITY, 1.0) == INFINITY);
    Require(std::isnan(copysign_nid_postfix(std::numeric_limits<double>::quiet_NaN(), -1.0)) && std::signbit(copysign_nid_postfix(std::numeric_limits<double>::quiet_NaN(), -1.0)));
    Require(std::isnan(copysign_nid_postfix(std::numeric_limits<double>::quiet_NaN(), 1.0)) && !std::signbit(copysign_nid_postfix(std::numeric_limits<double>::quiet_NaN(), 1.0)));
    Require(copysignf_nid_postfix(1.0f, 2.0f) == 1.0f && copysignf_nid_postfix(1.0f, -2.0f) == -1.0f);
    Require(std::bit_cast<std::uint32_t>(copysignf_nid_postfix(0.0f, -1.0f)) == 0x80000000u);
    Require(std::bit_cast<std::uint32_t>(copysignf_nid_postfix(-0.0f, 1.0f)) == 0);
    Require(std::abs(hypot_nid_postfix(1e308, 1e308) / 1.4142135623730951e308 - 1.0) < 1e-15);
    Require(std::abs(hypotf_nid_postfix(2e38f, 2e38f) / 2.8284271e38f - 1.f) < 1e-6f);
    Require(std::isinf(hypot_nid_postfix(std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN())));
    Require(std::isinf(hypotf_nid_postfix(std::numeric_limits<float>::quiet_NaN(), -std::numeric_limits<float>::infinity())));
    Require(std::isnan(hypot_nid_postfix(1.0, std::numeric_limits<double>::quiet_NaN())));
    for (const bool signalingFirst : {true, false}) {
        const float signaling = std::bit_cast<float>(std::uint32_t{0x7f800001});
        const float infinity = std::numeric_limits<float>::infinity();
        std::feclearexcept(FE_ALL_EXCEPT);
        const float result = signalingFirst ? hypotf_nid_postfix(signaling, infinity) : hypotf_nid_postfix(infinity, signaling);
        Require(std::isinf(result) && result > 0.f && std::fetestexcept(FE_INVALID) != 0);
    }
    Require(log10f_nid_postfix(100.f) == 2.f);
    Require(log1p_nid_postfix(0.) == 0. && std::signbit(log1p_nid_postfix(-0.)));
    Require(log1p_nid_postfix(-1.) == -std::numeric_limits<double>::infinity() && std::isnan(log1p_nid_postfix(-2.)));
    Require(log1p_nid_postfix(std::numeric_limits<double>::infinity()) == std::numeric_limits<double>::infinity());
    Require(log1p_nid_postfix(1e-300) == 1e-300 && log1pf_nid_postfix(1e-30f) == 1e-30f);
    Require(std::abs(log1p_nid_postfix(1.) - 0.6931471805599453) < 1e-16);
    Require(std::abs(log1p_nid_postfix(1e-10) - 9.9999999995e-11) < 1e-25);
    Require(std::abs(log1pf_nid_postfix(1.f) - 0.6931472f) < 1e-7f && std::isnan(log1pf_nid_postfix(-2.f)));
    Require(expm1_nid_postfix(0.) == 0. && std::signbit(expm1_nid_postfix(-0.)));
    Require(expm1_nid_postfix(1e-300) == 1e-300 && expm1_nid_postfix(-1000.) == -1.);
    Require(expm1_nid_postfix(-std::numeric_limits<double>::infinity()) == -1.);
    Require(std::abs(expm1_nid_postfix(1.) - 1.718281828459045) < 1e-15);
    Require(std::abs(expm1_nid_postfix(1e-10) - 1.00000000005e-10) < 1e-25);
    Require(expm1f_nid_postfix(0.f) == 0.f && std::signbit(expm1f_nid_postfix(-0.f)) && expm1f_nid_postfix(-1000.f) == -1.f);
    Require(std::abs(expm1f_nid_postfix(1.f) - 1.7182818f) < 1e-6f && std::isinf(expm1f_nid_postfix(std::numeric_limits<float>::infinity())));
    Require(erff_nid_postfix(0.f) == 0.f && std::signbit(erff_nid_postfix(-0.f)) && erff_nid_postfix(10.f) == 1.f && erff_nid_postfix(-10.f) == -1.f);
    Require(std::abs(erff_nid_postfix(0.5f) - 0.5204999f) < 1e-6f && std::isnan(erff_nid_postfix(std::numeric_limits<float>::quiet_NaN())));
    Require(erf_nid_postfix(0.) == 0. && std::signbit(erf_nid_postfix(-0.)) && erf_nid_postfix(10.) == 1. && erf_nid_postfix(-10.) == -1.);
    Require(std::abs(erf_nid_postfix(0.5) - 0.5204998778130465) < 1e-15 && std::isnan(erf_nid_postfix(std::numeric_limits<double>::quiet_NaN())));
    Require(erfc_nid_postfix(0.) == 1. && erfc_nid_postfix(100.) == 0. && erfc_nid_postfix(-100.) == 2.);
    Require(std::abs(erfc_nid_postfix(0.5) - 0.47950012218695346) < 1e-15 && std::isnan(erfc_nid_postfix(std::numeric_limits<double>::quiet_NaN())));
    Require(erfcf_nid_postfix(0.f) == 1.f && erfcf_nid_postfix(100.f) == 0.f && erfcf_nid_postfix(-100.f) == 2.f);
    Require(std::abs(erfcf_nid_postfix(0.5f) - 0.47950012f) < 1e-6f && std::isnan(erfcf_nid_postfix(std::numeric_limits<float>::quiet_NaN())));
    Require(lgamma_nid_postfix(1.) == 0. && lgamma_nid_postfix(2.) == 0. && std::isinf(lgamma_nid_postfix(0.)));
    Require(std::abs(lgamma_nid_postfix(0.5) - 0.5723649429247001) < 1e-15 && std::abs(lgamma_nid_postfix(10.) - 12.801827480081469) < 1e-13);
    Require(std::abs(lgamma_nid_postfix(-0.5) - 1.2655121234846454) < 1e-15);
    CheckLgammaLargeFractions();
    CheckLgammaNanFlags();
    CheckTrueGammaPoles();
    CheckTrueGammaRounding();
    Require(tgamma_nid_postfix(1.) == 1. && tgamma_nid_postfix(2.) == 1. && tgamma_nid_postfix(3.) == 2.);
    Require(std::abs(tgamma_nid_postfix(0.5) - 1.7724538509055160) < 1e-15);
    errno = 0;
    Require(std::isnan(tgamma_nid_postfix(-1.)));
    Require(errno == EDOM);
    errno = 0;
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(std::isinf(tgamma_nid_postfix(200.)));
    Require(std::fetestexcept(FE_DIVBYZERO | FE_OVERFLOW) == FE_DIVBYZERO);
    Require(errno == 0);
    const double negativeDoubleGammaUnderflow = tgamma_nid_postfix(-190.5);
    const double positiveDoubleGammaUnderflow = tgamma_nid_postfix(-191.5);
    Require(negativeDoubleGammaUnderflow == 0.0 && std::signbit(negativeDoubleGammaUnderflow));
    Require(positiveDoubleGammaUnderflow == 0.0 && !std::signbit(positiveDoubleGammaUnderflow));
    Require(errno == 0);
    {
        struct Case { std::uint32_t input, expected[4]; int sign; };
        constexpr Case cases[] = {
            {0x01b2c176u, {0x42ab3b87u, 0x42ab3b87u, 0x42ab3b86u, 0x42ab3b86u}, 1},
            {0xb52680dcu, {0x4164b08eu, 0x4164b08fu, 0x4164b091u, 0x4164b090u}, -1},
            {0x40642084u, {0x3fa2eadcu, 0x3fa2eadbu, 0x3fa2eadcu, 0x3fa2eadbu}, 1},
            {0x4124a496u, {0x41575aa5u, 0x41575aa2u, 0x41575aa6u, 0x41575aa2u}, 1},
            {0xbe4ccccdu, {0x3fe178c0u, 0x3fe178beu, 0x3fe178c2u, 0x3fe178c1u}, -1},
            {0x3ec00000u, {0x3f5cf26au, 0x3f5cf26au, 0x3f5cf26bu, 0x3f5cf26au}, 1},
            {0xbd000000u, {0x405f0384u, 0x405f0383u, 0x405f0387u, 0x405f0384u}, -1},
            {0x3fcccccdu, {0xbde69682u, 0xbde69683u, 0xbde69682u, 0xbde69682u}, 1},
            {0xc0200000u, {0xbd665fc8u, 0xbd665fc0u, 0xbd665fd0u, 0xbd665fc0u}, -1},
            {0xc0500000u, {0xbf1f86fbu, 0xbf1f86fau, 0xbf1f86fau, 0xbf1f86f8u}, 1},
        };
        constexpr int rounding[] = {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO};
        std::fenv_t savedEnvironment;
        Require(std::fegetenv(&savedEnvironment) == 0);
        for (const auto& item : cases) {
            const float input = std::bit_cast<float>(item.input);
            for (unsigned mode = 0; mode < 4; ++mode) {
                Require(std::fesetround(rounding[mode]) == 0);
                for (const auto call : {lgammaf_r_nid_postfix, gammaf_r_nid_postfix}) {
                    int sign = 0;
                    Require(std::bit_cast<std::uint32_t>(call(input, &sign)) == item.expected[mode]);
                    Require(sign == item.sign);
                }
                for (const auto call : {lgammaf_nid_postfix, gammaf_nid_postfix}) {
                    signgam_nid_postfix = 0;
                    Require(std::bit_cast<std::uint32_t>(call(input)) == item.expected[mode]);
                    Require(signgam_nid_postfix == item.sign);
                }
            }
        }
        const unsigned previous = _mm_getcsr();
        _mm_setcsr(0x9fc0);
        int sign = 0;
        const float tiny = lgammaf_r_nid_postfix(std::bit_cast<float>(0x80000001u), &sign);
        const unsigned flags = _mm_getcsr();
        _mm_setcsr(previous);
        Require(std::bit_cast<std::uint32_t>(tiny) == 0x42d2b77cu && sign == -1 && flags == 0x9fe0);
        Require(std::fesetenv(&savedEnvironment) == 0);
    }
    int rSign = 7;
    Require(lgamma_r_nid_postfix(1., &rSign) == 0. && rSign == 1);
    rSign = 7;
    Require(std::abs(lgamma_r_nid_postfix(-0.5, &rSign) - 1.2655121234846454) < 1e-15 && rSign == -1);
    Require(lgammaf_nid_postfix(1.f) == 0.f && lgammaf_nid_postfix(2.f) == 0.f);
    Require(std::abs(lgammaf_nid_postfix(0.5f) - 0.57236494f) < 1e-6f);
    signgam_nid_postfix = 7;
    Require(lgammaf_nid_postfix(-0.5f) > 0.f && signgam_nid_postfix == -1);
    rSign = 7;
    Require(lgammaf_r_nid_postfix(1.f, &rSign) == 0.f && rSign == 1);
    rSign = 7;
    Require(lgammaf_r_nid_postfix(-0.5f, &rSign) > 0.f && rSign == -1);
    signgam_nid_postfix = 7;
    Require(gamma_nid_postfix(1.) == 0. && signgam_nid_postfix == 1);
    signgam_nid_postfix = 7;
    Require(gamma_nid_postfix(-0.5) > 0. && signgam_nid_postfix == -1);
    rSign = 7;
    Require(gamma_r_nid_postfix(1., &rSign) == 0. && rSign == 1);
    rSign = 7;
    Require(gamma_r_nid_postfix(-0.5, &rSign) > 0. && rSign == -1);
    signgam_nid_postfix = 7;
    Require(gammaf_nid_postfix(1.f) == 0.f && signgam_nid_postfix == 1);
    signgam_nid_postfix = 7;
    Require(gammaf_nid_postfix(-0.5f) > 0.f && signgam_nid_postfix == -1);
    rSign = 7;
    Require(gammaf_r_nid_postfix(1.f, &rSign) == 0.f && rSign == 1);
    rSign = 7;
    Require(gammaf_r_nid_postfix(-0.5f, &rSign) > 0.f && rSign == -1);
    threw = false;
    try { lgamma_r_nid_postfix(1.0, nullptr); } catch (const std::invalid_argument&) { threw = true; }
    Require(threw);
    auto* const unwritableSign = reinterpret_cast<int*>(std::uintptr_t{0x10});
    for (const auto call : {+[](int* sign) { lgamma_r_nid_postfix(-0.5, sign); }, +[](int* sign) { lgammaf_r_nid_postfix(-0.5f, sign); }, +[](int* sign) { gamma_r_nid_postfix(-0.5, sign); }, +[](int* sign) { gammaf_r_nid_postfix(-0.5f, sign); }}) {
        threw = false;
        try { call(unwritableSign); } catch (const std::invalid_argument&) { threw = true; }
        Require(threw);
    }
    threw = false;
    try { lgammaf_r_nid_postfix(1.0f, nullptr); } catch (const std::invalid_argument&) { threw = true; }
    Require(threw);
    threw = false;
    try { gamma_r_nid_postfix(1.0, nullptr); } catch (const std::invalid_argument&) { threw = true; }
    Require(threw);
    threw = false;
    try { gammaf_r_nid_postfix(1.0f, nullptr); } catch (const std::invalid_argument&) { threw = true; }
    Require(threw);
    rSign = 7;
    Require(std::isinf(lgamma_r_nid_postfix(-0., &rSign)) && rSign == 1);
    rSign = 7;
    Require(std::isinf(lgammaf_r_nid_postfix(-0.f, &rSign)) && rSign == 1);
    rSign = 7;
    Require(std::isinf(gamma_r_nid_postfix(-0., &rSign)) && rSign == 1);
    rSign = 7;
    Require(std::isinf(gammaf_r_nid_postfix(-0.f, &rSign)) && rSign == 1);
    signgam_nid_postfix = 7;
    Require(std::isinf(lgammaf_nid_postfix(-0.f)) && signgam_nid_postfix == 1);
    signgam_nid_postfix = 7;
    Require(std::isinf(gamma_nid_postfix(-0.)) && signgam_nid_postfix == 1);
    signgam_nid_postfix = 7;
    Require(std::isinf(gammaf_nid_postfix(-0.f)) && signgam_nid_postfix == 1);
    errno = 0;
    rSign = 7;
    lgamma_r_nid_postfix(-0., &rSign);
    Require(errno == ERANGE && rSign == 1);
    errno = 0;
    rSign = 7;
    lgamma_r_nid_postfix(0., &rSign);
    Require(errno == ERANGE && rSign == 1);
    errno = 0;
    rSign = 7;
    lgamma_r_nid_postfix(-1., &rSign);
    Require(errno == ERANGE && rSign == 1);
    errno = 0;
    rSign = 7;
    lgamma_r_nid_postfix(1., &rSign);
    Require(errno == 0 && rSign == 1);
    for (const auto& [x, expected] : {std::pair{0x1.e97d6b65a9a8p-6, 0x1.bf4123529a945p+1}, std::pair{-0x1.29785f8d2e515p-18, 0x1.8a72cff372f2dp+3},
             std::pair{0x1.cc45ed4a1ad64p+4, 0x1.0c710c7554999p+6}, std::pair{-0x1.1dc0db2702a34p+4, -0x1.0fec7b0f2460fp+5},
             std::pair{0x1.88ee17a02fb5dp+6, 0x1.5f04eea9d0cb8p+8}, std::pair{-0x1.64cad57bc7f78p+19, -0x1.16c8a26d71699p+23},
             std::pair{0x1.861b7e0ac7da2p+24, 0x1.877de051bc34ep+28}}) {
        Require(std::bit_cast<std::uint64_t>(lgamma_nid_postfix(x)) == std::bit_cast<std::uint64_t>(expected));
    }
    for (const auto& [x, error] : {std::pair{0.0, ERANGE}, std::pair{-3.0, ERANGE}, std::pair{-1e308, ERANGE}, std::pair{1e308, 0}, std::pair{-std::numeric_limits<double>::infinity(), 0}}) {
        errno = 0;
        Require(std::isinf(lgamma_nid_postfix(x)) && errno == error);
    }
    for (const double sign : {1.0, -1.0}) {
        std::feclearexcept(FE_ALL_EXCEPT);
        Require(std::abs(lgamma_nid_postfix(sign * std::numeric_limits<double>::denorm_min()) - 744.44007192138122) < 1e-12);
        Require(std::abs(lgamma_nid_postfix(sign * 0x1p-1025) - 710.47586007394398) < 1e-12);
        Require(std::abs(lgamma_nid_postfix(sign * 0x1p-1022) - 708.39641853226408) < 1e-12);
        Require(std::abs(lgamma_nid_postfix(sign * 0x1p-57) - 39.509389291916882) < 1e-13);
        Require(std::fetestexcept(FE_OVERFLOW | FE_DIVBYZERO | FE_INVALID) == 0);
    }
    const auto gammaSign = [](double x) {
        signgam_nid_postfix = 7;
        lgamma_nid_postfix(x);

        return signgam_nid_postfix;
    };
    Require(gammaSign(0.5) == 1 && gammaSign(10.) == 1 && gammaSign(0.) == 1 && gammaSign(-0.) == 1);
    Require(gammaSign(-0.5) == -1 && gammaSign(-1.5) == 1 && gammaSign(-2.5) == -1 && gammaSign(-0x1p-80) == -1);
    Require(gammaSign(-1.) == 1 && gammaSign(-2.) == 1 && gammaSign(-0x1p60) == 1 && gammaSign(-4503599627370495.5) == 1);
    Require(gammaSign(INFINITY) == 1 && gammaSign(-INFINITY) == 1 && gammaSign(NAN) == 1);
    const auto gammaErrno = [](std::uint64_t bits) {
        errno = 0;
        lgamma_nid_postfix(std::bit_cast<double>(bits));
        return errno;
    };
    for (const std::uint64_t pole : {0x0000000000000000ull, 0x8000000000000000ull, 0xbff0000000000000ull, 0xc000000000000000ull, 0xc330000000000000ull, 0xff76c8e5ca239029ull})
        Require(gammaErrno(pole) == ERANGE);
    for (const std::uint64_t other : {0x3fe0000000000000ull, 0xc004000000000000ull, 0xc32fffffffffffffull, 0x7f76c8e5ca239029ull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000000ull})
        Require(gammaErrno(other) == 0);
    Require(llroundl_nid_postfix(2.5L) == 3 && llroundl_nid_postfix(-2.5L) == -3 && llroundl_nid_postfix(0.49999999999999999L) == 0);
    Require(llroundl_nid_postfix(9007199254740993.0L) == 9007199254740993LL && llroundl_nid_postfix(-1e30L) == INT64_MIN);
    for (const int mode : {FE_TONEAREST, FE_DOWNWARD, FE_UPWARD, FE_TOWARDZERO}) {
        Require(std::fesetround(mode) == 0);
        CheckLongDoubleRounding(9223372036854775807.0L, INT64_MAX, false);
        CheckLongDoubleRounding(9223372036854775806.5L, INT64_MAX, false);
        CheckLongDoubleRounding(9223372036854775806.0L, INT64_MAX - 1, false);
        CheckLongDoubleRounding(-0x1p63L, INT64_MIN, false);
        CheckLongDoubleRounding(-9223372036854775807.5L, INT64_MIN, false);
        CheckLongDoubleRounding(-9223372036854775807.0L, INT64_MIN + 1, false);
        for (const long double value : {9223372036854775807.5L, 0x1p63L, -9223372036854775809.0L,
            std::numeric_limits<long double>::infinity(), -std::numeric_limits<long double>::infinity(),
            std::numeric_limits<long double>::quiet_NaN()}) {
            CheckLongDoubleRounding(value, INT64_MIN, true);
        }
    }
    Require(std::fesetround(FE_TONEAREST) == 0);
    Require(logbf_nid_postfix(8.f) == 3.f && logbf_nid_postfix(-0.75f) == -1.f);
    Require(logbf_nid_postfix(std::numeric_limits<float>::denorm_min()) == -149.f);
    Require(logbf_nid_postfix(0.f) == -std::numeric_limits<float>::infinity());
    Require(logbf_nid_postfix(-std::numeric_limits<float>::infinity()) == std::numeric_limits<float>::infinity());
    Require(std::isnan(logbf_nid_postfix(std::numeric_limits<float>::quiet_NaN())));
    Require(ilogb_nid_postfix(8.0) == 3 && ilogb_nid_postfix(-0.75) == -1 && ilogb_nid_postfix(1.0) == 0);
    Require(ilogb_nid_postfix(1024.0) == 10 && ilogb_nid_postfix(0.125) == -3);
    Require(ilogbf_nid_postfix(8.f) == 3 && ilogbf_nid_postfix(-0.75f) == -1 && ilogbf_nid_postfix(1.f) == 0);
    Require(ilogbf_nid_postfix(1024.f) == 10 && ilogbf_nid_postfix(0.125f) == -3);
    Require(ilogb_nid_postfix(0.0) == INT_MIN && ilogb_nid_postfix(-0.0) == INT_MIN);
    Require(ilogb_nid_postfix(std::numeric_limits<double>::infinity()) == INT_MAX);
    Require(ilogb_nid_postfix(-std::numeric_limits<double>::infinity()) == INT_MAX);
    Require(ilogb_nid_postfix(std::numeric_limits<double>::quiet_NaN()) == INT_MAX);
    Require(ilogbf_nid_postfix(0.f) == INT_MIN && ilogbf_nid_postfix(-0.f) == INT_MIN);
    Require(ilogbf_nid_postfix(std::numeric_limits<float>::infinity()) == INT_MAX);
    Require(ilogbf_nid_postfix(std::numeric_limits<float>::quiet_NaN()) == INT_MAX);
    Require(ilogbf_nid_postfix(std::numeric_limits<float>::denorm_min()) == -149);
    Require(exp2_nid_postfix(-3.) == 0.125);
    Require(ldexp_nid_postfix(0.75, 4) == 12.);
    CheckLdexpSpecialValues();
    CheckLdexpRoundingModes();
    CheckSquareRoot();
    CheckExp2Errno();
    CheckExpRangeStatus();
    CheckExp2OverflowRounding();
    CheckExpCoshOverflowRounding();
    CheckFloorAndCeilWithDenormalsAreZero();
    CheckExactOperations();
    CheckIlogbReadsTheBits();
    CheckNearbyint();
    CheckNearbyintSubnormals();
    CheckNearbyintEnvironment();
    CheckFegetenv();
    CheckRemquoGuestPointers();
    CheckSincosErrno();
    CheckSincosGuestPointers();
    CheckLongDouble();
    CheckScalbnErrno();
    CheckAtanConsoleBits();
    CheckNearbyintl();
    CheckCbrtConsoleBits();
    CheckAsinConsoleBits();
    CheckAcosEdgeFlags();
    CheckAsinEdgeFlags();
    CheckTinyInverseTrigFlags();
    CheckPowConsoleBits();
    CheckPowGuestStatus();
    CheckPowRangeFlags();
    CheckLogConsoleBits();
    CheckLogfNegativeFlags();
    CheckLogEdgeFlags();
    CheckLog10ConsoleBits();
    CheckLog10EdgeFlags();
    CheckLogbConsoleBits();
    CheckExp2ConsoleBits();
    CheckExpm1ConsoleBits();
    CheckLog1pConsoleBits();
    CheckNextafterConsoleBits();
    CheckNexttowardAndNextafterlBits();
    CheckRemainderFlags();
    CheckRemainderf();
    CheckLroundRoundingModes();
    CheckTanhConsoleBits();
    CheckSinhMsunBits();
    CheckSinhLargeArguments();
    CheckSinhOverflowErrno();
    CheckAsinhMsunBits();
    CheckAsinhLargeArguments();
    CheckRoundingNaNConsoleBits();
    CheckNextafterEnvironment(nextafterf_nid_postfix, 0x80000000u, 0x3f800000u, 0x00800000u, 0x7f7fffffu, 0x7f800000u);
    CheckNextafterEnvironment(nextafter_nid_postfix, std::uint64_t{0x8000000000000000ull}, std::uint64_t{0x3ff0000000000000ull}, std::uint64_t{0x0010000000000000ull}, std::uint64_t{0x7fefffffffffffffull}, std::uint64_t{0x7ff0000000000000ull});
    CheckExpm1ScalingRounding();
    CheckLog1pReductionRounding();
    CheckTanhSaturationEnvironment();
    CheckFmodConsoleBits();
    CheckFmodEdgeFlags();
    CheckHypotfConsoleBits();
    CheckTrigDomainFlags();
    CheckTrigConsoleBits();
    CheckAtanhConsoleBits();
    CheckAtanhDomainEnvironment();
    CheckAtanhEdgeFlags();
    CheckExpm1OverflowEnvironment();
    CheckLog1pDomainEnvironment();
    CheckHypotConsoleBits();
    CheckPowConsoleBits();
    CheckExpConsoleBits();
    CheckErfConsoleBits();
    CheckErfSaturationRounding();
    CheckLog10ConsoleBits();
    CheckAcoshMsunBits();
    CheckAcoshLargeArguments();
    CheckAcoshDomainErrno();
    CheckAcoshNaNInputs();
    CheckLog10EdgeFlags();
    CheckLog2ConsoleBits();
    CheckLog2EdgeFlags();
    CheckAsinl();
    CheckTanhfConsoleBits();
    CheckTanhfEnvironment();
    CheckAsinfAtanfEnvironment();
    CheckExpm1fConsoleBits();
    Require(scalbn_nid_postfix(0.75, -2) == 0.1875);
    Require(scalbnf_nid_postfix(0.75f, 4) == 12.f);
    Require(nextafterf_nid_postfix(1.f, 2.f) == 0x1.000002p0f && nextafterf_nid_postfix(1.f, 0.f) == 0x1.fffffep-1f);
    Require(nextafterf_nid_postfix(0.f, 1.f) == std::numeric_limits<float>::denorm_min());
    Require(nextafterf_nid_postfix(0.f, -1.f) == -std::numeric_limits<float>::denorm_min());
    Require(nextafterf_nid_postfix(std::numeric_limits<float>::denorm_min(), -1.f) == 0.f);
    Require(nextafterf_nid_postfix(1.f, 1.f) == 1.f && !std::signbit(nextafterf_nid_postfix(-0.f, 0.f)));
    Require(nextafterf_nid_postfix(std::numeric_limits<float>::max(), std::numeric_limits<float>::infinity()) == std::numeric_limits<float>::infinity());
    Require(std::isnan(nextafterf_nid_postfix(std::numeric_limits<float>::quiet_NaN(), 1.f)) && std::isnan(nextafterf_nid_postfix(1.f, std::numeric_limits<float>::quiet_NaN())));
    Require(nextafter_nid_postfix(1.0, 2.0) == 0x1.0000000000001p0 && nextafter_nid_postfix(1.0, 0.0) == 0x1.fffffffffffffp-1);
    Require(nextafter_nid_postfix(0.0, 1.0) == std::numeric_limits<double>::denorm_min());
    Require(nextafter_nid_postfix(0.0, -1.0) == -std::numeric_limits<double>::denorm_min());
    Require(nextafter_nid_postfix(std::numeric_limits<double>::denorm_min(), -1.0) == 0.0);
    Require(nextafter_nid_postfix(1.0, 1.0) == 1.0 && !std::signbit(nextafter_nid_postfix(-0.0, 0.0)));
    Require(nextafter_nid_postfix(std::numeric_limits<double>::max(), std::numeric_limits<double>::infinity()) == std::numeric_limits<double>::infinity());
    Require(std::isnan(nextafter_nid_postfix(std::numeric_limits<double>::quiet_NaN(), 1.0)) && std::isnan(nextafter_nid_postfix(1.0, std::numeric_limits<double>::quiet_NaN())));
    int exponent = 0;
    Require(frexp_nid_postfix(12., &exponent) == 0.75 && exponent == 4);
    Require(frexpf_nid_postfix(-12.f, &exponent) == -0.75f && exponent == 4);
    Require(lround_nid_postfix(4294967296.5) == INT64_C(4294967297));
    Require(lround_nid_postfix(-2.5) == -3);
    Require(lroundf_nid_postfix(4294967296.f) == INT64_C(4294967296));
    Require(lroundf_nid_postfix(2.5f) == 3);
    Require(llround_nid_postfix(-4294967296.5) == -INT64_C(4294967297));
    Require(llroundf_nid_postfix(2.5f) == 3 && llroundf_nid_postfix(-2.5f) == -3 && llroundf_nid_postfix(-0.4f) == 0);
    Require(llroundf_nid_postfix(8589934592.f) == INT64_C(8589934592) && llroundf_nid_postfix(-0x1p62f) == -(INT64_C(1) << 62));
    Require(llroundf_nid_postfix(0.49999997f) == 0 && llroundf_nid_postfix(16777215.f) == 16777215);
    Require(lround_nid_postfix(0.49999999999999994) == 0 && lround_nid_postfix(-0.49999999999999994) == 0);
    constexpr double kTwo63 = 9223372036854775808.0;
    constexpr double kTwo63Below = 9223372036854774784.0;
    constexpr float kTwo63f = 9223372036854775808.f;
    constexpr float kTwo63fBelow = 9223371487098961920.f;
    CheckDoubleRounding(-kTwo63, INT64_MIN, false);
    CheckDoubleRounding(kTwo63Below, INT64_C(9223372036854774784), false);
    CheckDoubleRounding(-kTwo63Below, -INT64_C(9223372036854774784), false);
    CheckDoubleRounding(4503599627370497.0, INT64_C(4503599627370497), false);
    CheckFloatRounding(-kTwo63f, INT64_MIN, false);
    CheckFloatRounding(kTwo63fBelow, INT64_C(9223371487098961920), false);
    CheckFloatRounding(-kTwo63fBelow, -INT64_C(9223371487098961920), false);
    for (const double value : {kTwo63, -9223374235878031360.0, 1e30, -1e30, std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN()}) {
        CheckDoubleRounding(value, INT64_MIN, true);
        CheckFloatRounding(static_cast<float>(value), INT64_MIN, true);
    }
    CheckFloatRounding(kTwo63f, INT64_MIN, true);
    std::feclearexcept(FE_ALL_EXCEPT);
    const auto infinity = std::numeric_limits<float>::infinity();
    const auto nan = std::numeric_limits<float>::quiet_NaN();
    Require(__isinff_nid_postfix(infinity) == 1 && __isinff_nid_postfix(-infinity) == 1);
    Require(__isinff_nid_postfix(nan) == 0 && __isinff_nid_postfix(1.f) == 0);
    Require(__isinf_nid_postfix(std::numeric_limits<double>::infinity()) == 1 && __isinf_nid_postfix(-std::numeric_limits<double>::infinity()) == 1);
    Require(__isinf_nid_postfix(std::numeric_limits<double>::quiet_NaN()) == 0 && __isinf_nid_postfix(std::numeric_limits<double>::max()) == 0);
    Require(__isinf_nid_postfix(0.) == 0 && __isinf_nid_postfix(1e308 * 10) == 1);
    Require(__isfinitef_nid_postfix(0.f) == 1 && __isfinitef_nid_postfix(infinity) == 0);
    Require(__isfinitef_nid_postfix(nan) == 0);
    std::feclearexcept(FE_ALL_EXCEPT);
    std::feraiseexcept(FE_DIVBYZERO);
    for (const long double value : {0.0L, -0.0L, 1.0L, -1.0L, std::numeric_limits<long double>::denorm_min(),
                                  -std::numeric_limits<long double>::denorm_min(), std::numeric_limits<long double>::min(),
                                  std::numeric_limits<long double>::max(), std::numeric_limits<long double>::lowest(),
                                  0x1p1024L, -0x1p1024L, 0x1p-16382L}) {
        Require(__isfinitel_nid_postfix(value) == 1);
    }
    for (const long double value : {std::numeric_limits<long double>::infinity(), -std::numeric_limits<long double>::infinity(),
                                  std::numeric_limits<long double>::quiet_NaN(), -std::numeric_limits<long double>::quiet_NaN(),
                                  std::numeric_limits<long double>::signaling_NaN(), -std::numeric_limits<long double>::signaling_NaN()}) {
        Require(__isfinitel_nid_postfix(value) == 0);
    }
    Require(std::fetestexcept(FE_ALL_EXCEPT) == FE_DIVBYZERO);
    std::feclearexcept(FE_ALL_EXCEPT);
    Require(__isnormalf_nid_postfix(1.f) == 1 && __isnormalf_nid_postfix(0.f) == 0);
    Require(__isnormalf_nid_postfix(std::numeric_limits<float>::denorm_min()) == 0);
    Require(__isnormal_nid_postfix(1.) == 1 && __isnormal_nid_postfix(0.) == 0);
    Require(__isnormal_nid_postfix(std::numeric_limits<double>::denorm_min()) == 0);
    struct DoubleClassification { std::uint64_t bits; int finite; int nan; int normal; int inf; };
    for (const auto& item : {
             DoubleClassification{0x7ff0000000000001ull, 0, 1, 0, 0},
             DoubleClassification{0x7ff8000000000001ull, 0, 1, 0, 0},
             DoubleClassification{0x0ull, 1, 0, 0, 0},
             DoubleClassification{0x1ull, 1, 0, 0, 0},
             DoubleClassification{0x000fffffffffffffull, 1, 0, 0, 0},
             DoubleClassification{0x0010000000000000ull, 1, 0, 1, 0},
             DoubleClassification{0x7fefffffffffffffull, 1, 0, 1, 0},
             DoubleClassification{0x7ff0000000000000ull, 0, 0, 0, 1}
         }) {
        for (const std::uint64_t sign : {std::uint64_t{0}, std::uint64_t{0x8000000000000000ull}}) {
            volatile double input = std::bit_cast<double>(item.bits | sign);
            Require(std::bit_cast<std::uint64_t>(static_cast<double>(input)) == (item.bits | sign));
            const decltype(&__isfinite_nid_postfix) classifiers[] = {
                __isfinite_nid_postfix, __isnan_nid_postfix, __isnormal_nid_postfix, isnan_nid_postfix, __isinf_nid_postfix, isinf_nid_postfix
            };
            const int expected[] = {item.finite, item.nan, item.normal, item.nan, item.inf, item.inf};
            for (std::size_t i = 0; i < std::size(classifiers); ++i) {
                for (const int flags : {0, FE_DIVBYZERO}) {
                    std::feclearexcept(FE_ALL_EXCEPT);
                    if (flags != 0) std::feraiseexcept(flags);
                    errno = 12345;
                    const int result = classifiers[i](input);
                    const int actualFlags = std::fetestexcept(FE_ALL_EXCEPT);
                    Require(result == expected[i]);
                    Require(actualFlags == flags);
                    Require(errno == 12345);
                }
            }
        }
    }
    struct FloatClassification { std::uint32_t bits; int finite; int nan; int normal; int inf; };
    for (const auto& item : {
             FloatClassification{0x7f800001u, 0, 1, 0, 0},
             FloatClassification{0x7fc00001u, 0, 1, 0, 0},
             FloatClassification{0x0u, 1, 0, 0, 0},
             FloatClassification{0x1u, 1, 0, 0, 0},
             FloatClassification{0x007fffffu, 1, 0, 0, 0},
             FloatClassification{0x00800000u, 1, 0, 1, 0},
             FloatClassification{0x7f7fffffu, 1, 0, 1, 0},
             FloatClassification{0x7f800000u, 0, 0, 0, 1}
         }) {
        for (const std::uint32_t sign : {std::uint32_t{0}, std::uint32_t{0x80000000u}}) {
            volatile float input = std::bit_cast<float>(item.bits | sign);
            Require(std::bit_cast<std::uint32_t>(static_cast<float>(input)) == (item.bits | sign));
            const decltype(&__isfinitef_nid_postfix) classifiers[] = {
                __isfinitef_nid_postfix, __isnanf_nid_postfix, __isnormalf_nid_postfix, isnanf_nid_postfix, __isinff_nid_postfix
            };
            const int expected[] = {item.finite, item.nan, item.normal, item.nan, item.inf};
            for (std::size_t i = 0; i < std::size(classifiers); ++i) {
                for (const int flags : {0, FE_DIVBYZERO}) {
                    std::feclearexcept(FE_ALL_EXCEPT);
                    if (flags != 0) std::feraiseexcept(flags);
                    errno = 12345;
                    const int result = classifiers[i](input);
                    const int actualFlags = std::fetestexcept(FE_ALL_EXCEPT);
                    Require(result == expected[i]);
                    Require(actualFlags == flags);
                    Require(errno == 12345);
                }
            }
        }
    }
    struct DoubleCategory { std::uint64_t bits; int code; };
    for (const auto& item : {
             DoubleCategory{0x7ff0000000000001ull, 2},
             DoubleCategory{0x7ff8000000000001ull, 2},
             DoubleCategory{0x7fffffffffffffffull, 2},
             DoubleCategory{0x7ff0000000000000ull, 1},
             DoubleCategory{0x0ull, 0},
             DoubleCategory{0x1ull, -2},
             DoubleCategory{0x000fffffffffffffull, -2},
             DoubleCategory{0x0010000000000000ull, -1},
             DoubleCategory{0x3ff0000000000000ull, -1},
             DoubleCategory{0x7fefffffffffffffull, -1}
         }) {
        for (const std::uint64_t sign : {std::uint64_t{0}, std::uint64_t{0x8000000000000000ull}}) {
            volatile double input = std::bit_cast<double>(item.bits | sign);
            for (int classifier = 0; classifier < 3; ++classifier) {
                for (const int flags : {0, FE_DIVBYZERO}) {
                    const double value = input;
                    std::feclearexcept(FE_ALL_EXCEPT);
                    if (flags != 0) std::feraiseexcept(flags);
                    errno = 12345;
                    const int result = classifier == 0 ? _Dclass_nid_postfix(value)
                        : classifier == 1 ? __fpclassifyd_nid_postfix(value)
                        : _Dtest_nid_postfix(&value);
                    const int actualFlags = std::fetestexcept(FE_ALL_EXCEPT);
                    Require(result == item.code);
                    Require(actualFlags == flags);
                    Require(errno == 12345);
                }
            }
        }
    }
    struct FloatCategory { std::uint32_t bits; int code; };
    for (const auto& item : {
             FloatCategory{0x7f800001u, 2},
             FloatCategory{0x7fc00001u, 2},
             FloatCategory{0x7fffffffu, 2},
             FloatCategory{0x7f800000u, 1},
             FloatCategory{0x0u, 0},
             FloatCategory{0x1u, -2},
             FloatCategory{0x007fffffu, -2},
             FloatCategory{0x00800000u, -1},
             FloatCategory{0x3f800000u, -1},
             FloatCategory{0x7f7fffffu, -1}
         }) {
        for (const std::uint32_t sign : {std::uint32_t{0}, std::uint32_t{0x80000000u}}) {
            volatile float input = std::bit_cast<float>(item.bits | sign);
            for (int classifier = 0; classifier < 3; ++classifier) {
                for (const int flags : {0, FE_DIVBYZERO}) {
                    const float value = input;
                    std::feclearexcept(FE_ALL_EXCEPT);
                    if (flags != 0) std::feraiseexcept(flags);
                    errno = 12345;
                    const int result = classifier == 0 ? _FDclass_nid_postfix(value)
                        : classifier == 1 ? __fpclassifyf_nid_postfix(value)
                        : _FDtest_nid_postfix(&value);
                    const int actualFlags = std::fetestexcept(FE_ALL_EXCEPT);
                    Require(result == item.code);
                    Require(actualFlags == flags);
                    Require(errno == 12345);
                }
            }
        }
    }
    std::feclearexcept(FE_ALL_EXCEPT);
    CheckAsin();
    const auto quotient = div_nid_postfix(7, 2);
    CheckAsinfErrno();
    CheckAsinfConsoleBits();
    Require(quotient.quot == 3 && quotient.rem == 1);
    const auto negativeNumerator = div_nid_postfix(-7, 2);
    Require(negativeNumerator.quot == -3 && negativeNumerator.rem == -1);
    const auto negativeDenominator = div_nid_postfix(7, -2);
    Require(negativeDenominator.quot == -3 && negativeDenominator.rem == 1);
    const auto minimum = div_nid_postfix(std::numeric_limits<int>::min(), 10);
    Require(minimum.quot == -214748364 && minimum.rem == -8);
    Require(GuestFaults("div_nid_postfix", [] { static_cast<void>(div_nid_postfix(std::numeric_limits<int>::min(), -1)); }));
    CheckPowfSpecialValue();
    CheckPowfUnderflowFlag();
    Require(abs_nid_postfix(0) == 0);
    CheckAcosfErrno();
    CheckAcosfSubnormalFlags();
    CheckAcosfMsun();
    Require(abs_nid_postfix(42) == 42);
    Require(abs_nid_postfix(-42) == 42);
    Require(abs_nid_postfix(std::numeric_limits<int>::max()) == std::numeric_limits<int>::max());
    Require(abs_nid_postfix(std::numeric_limits<int>::min()) == std::numeric_limits<int>::min());
    Require(__powisf2_nid_postfix(2.0f, 10) == 1024.0f);
    Require(__powisf2_nid_postfix(2.0f, -10) == 0.0009765625f);
    Require(__powisf2_nid_postfix(-2.0f, 3) == -8.0f);
    Require(__powisf2_nid_postfix(-2.0f, -3) == -0.125f);
    Require(__powisf2_nid_postfix(-2.0f, 4) == 16.0f);
    Require(__powisf2_nid_postfix(0.0f, 0) == 1.0f);
    Require(__powisf2_nid_postfix(std::numeric_limits<float>::quiet_NaN(), 0) == 1.0f);
    Require(std::isnan(__powisf2_nid_postfix(std::numeric_limits<float>::quiet_NaN(), 1)));
    Require(__powisf2_nid_postfix(-1.0f, std::numeric_limits<int>::min()) == 1.0f);
    Require(__powisf2_nid_postfix(-1.0f, std::numeric_limits<int>::max()) == -1.0f);
    Require(__powisf2_nid_postfix(2.0f, std::numeric_limits<int>::min()) == 0.0f);
    Require(std::isinf(__powisf2_nid_postfix(0.0f, -1)));
    Require(std::signbit(__powisf2_nid_postfix(-0.0f, 3)));
    Require(std::isinf(__powisf2_nid_postfix(-0.0f, -3)) && std::signbit(__powisf2_nid_postfix(-0.0f, -3)));
    Require(__powisf2_nid_postfix(2.0f, -127) == 0x1p-127f);
    Require(__powidf2_nid_postfix(2.0, 10) == 1024.0);
    Require(__powidf2_nid_postfix(2.0, -10) == 0.0009765625);
    Require(__powidf2_nid_postfix(-2.0, 3) == -8.0);
    Require(__powidf2_nid_postfix(-2.0, -3) == -0.125);
    Require(__powidf2_nid_postfix(-2.0, 4) == 16.0);
    Require(__powidf2_nid_postfix(0.0, 0) == 1.0);
    Require(__powidf2_nid_postfix(std::numeric_limits<double>::quiet_NaN(), 0) == 1.0);
    Require(std::isnan(__powidf2_nid_postfix(std::numeric_limits<double>::quiet_NaN(), 1)));
    Require(__powidf2_nid_postfix(-1.0, std::numeric_limits<int>::min()) == 1.0);
    Require(__powidf2_nid_postfix(-1.0, std::numeric_limits<int>::max()) == -1.0);
    Require(__powidf2_nid_postfix(2.0, std::numeric_limits<int>::min()) == 0.0);
    Require(std::isinf(__powidf2_nid_postfix(0.0, -1)));
    Require(std::signbit(__powidf2_nid_postfix(-0.0, 3)));
    Require(std::isinf(__powidf2_nid_postfix(-0.0, -3)) && std::signbit(__powidf2_nid_postfix(-0.0, -3)));
    Require(__powidf2_nid_postfix(2.0, -127) == 0x1p-127);
    CheckHyperbolic();
    CheckCoshProductConsole();
    CheckAcoshfDomainEnvironment();
    CheckAcoshfMsunBoundaries();
    CheckCoshfMsunBoundaries();
    CheckCoshfTinyFlags();
    CheckExp2fConsoleBits();
    CheckAsinhfMsunBoundaries();
    CheckScaledCosineBits();
    CheckBinaryExpScaling();
    CheckScaledHyperbolic();
    CheckScaledSineBits();
    CheckLog10fLog2fConsoleBits();
    CheckSinhf();
    CheckAtanhf();
    CheckLogfConsoleBits();
    CheckLog1pf();
    CheckLog1pfBitExact();
    CheckHypotSpecialValue();
    CheckAtanfConsoleBits();
    CheckAtan2fConsoleBits();
    CheckFloatUnderflowErrno();
    CheckLdexpfErrno();
    CheckFloatScalingEnvironment();
    CheckDoubleScalingEnvironment();
    CheckFmodFinite();
    CheckFmodErrno();
    CheckFmodfErrno();
    CheckDoubleClassification();
    CheckIntegerAbsAndDivision();
    CheckFrexpEnvironment();
    CheckScaling();
    CheckExtendedSquareRootStatus();
    CheckLongDoubleFunctions();
    CheckLongDoubleHyperbolic();
    CheckLongDoubleTrigonometry();
    CheckLongDoubleExponentialHyperbolic();
    CheckExtendedExpStatus();
    CheckLongDoubleExpm1();
    CheckLongDoubleErf();
    CheckDinkumwareFloatCharacteristics();
    CheckFrexpfEnvironment();
    CheckFrexpModfGuestPointers();
}
