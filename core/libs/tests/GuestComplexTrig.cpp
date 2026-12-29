#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cmath>
#include <cstdlib>

namespace {

void Require(bool condition) {
    if (!condition) std::abort();
}

__complex__ double Make(double real, double imaginary) {
    __complex__ double result;
    __real__ result = real;
    __imag__ result = imaginary;
    return result;
}

bool Close(double value, double expected) {
    return std::fabs(value - expected) <= 1e-14 * std::fabs(expected);
}

bool Near(__complex__ double value, double real, double imaginary) {
    constexpr double tolerance = 1e-12;
    return std::fabs(__real__ value - real) < tolerance && std::fabs(__imag__ value - imaginary) < tolerance;
}

}

int main() {
    const double pi = std::acos(-1.0);
    const __complex__ double zero = Make(0.0, 0.0);
    const __complex__ double one = Make(1.0, 0.0);
    const __complex__ double i = Make(0.0, 1.0);

    Require(Near(cacos_nid_postfix(zero), pi / 2, 0.0));
    Require(Near(casin_nid_postfix(zero), 0.0, 0.0));
    Require(Near(catan_nid_postfix(zero), 0.0, 0.0));
    Require(Near(ccos_nid_postfix(zero), 1.0, 0.0));
    Require(Near(csin_nid_postfix(zero), 0.0, 0.0));
    Require(Near(ctan_nid_postfix(zero), 0.0, 0.0));
    Require(Near(ccosh_nid_postfix(zero), 1.0, 0.0));
    Require(Near(csinh_nid_postfix(zero), 0.0, 0.0));
    Require(Near(ctanh_nid_postfix(zero), 0.0, 0.0));
    Require(Near(cacosh_nid_postfix(one), 0.0, 0.0));
    Require(Near(cexp_nid_postfix(zero), 1.0, 0.0));
    Require(Near(clog_nid_postfix(one), 0.0, 0.0));
    Require(Near(csqrt_nid_postfix(Make(-4.0, 0.0)), 0.0, 2.0));
    Require(Near(cexp_nid_postfix(Make(0.0, pi)), -1.0, 0.0));
    Require(Near(csin_nid_postfix(i), 0.0, std::sinh(1.0)));
    Require(Near(clog_nid_postfix(Make(-1.0, 0.0)), 0.0, pi));
    struct Logarithm {
        double x;
        double y;
        double real;
        double imaginary;
    };
    for (const Logarithm& logarithm : {Logarithm{1.0, 2.140527919234565e-113, 2.290929886511328e-226, 2.140527919234565e-113},
                                       Logarithm{-4.4683417560330284e-126, 1.0, 9.983039024354164e-252, 1.5707963267948966},
                                       Logarithm{-4.1447581995199045e-28, -1.0, 8.58951026624374e-56, -1.5707963267948966},
                                       Logarithm{0.6, 0.8, 2.2204460492503132e-17, 0.9272952180016123},
                                       Logarithm{-0.28, 0.96, -2.6645352591003756e-17, 1.8545904360032246},
                                       Logarithm{0.5403023058681398, 0.8414709848078965, 2.4228383963033683e-17, 1.0},
                                       Logarithm{-0.8011436155469337, -0.5984721441039564, -4.836084537015055e-17, -2.5},
                                       Logarithm{0.9999999999999999, 1e-08, -6.102230246251566e-17, 1e-08},
                                       Logarithm{0.93030200452232636, 0.36679446566520901, -1.6955763147152913e-10, 0.3755609779960376},
                                       Logarithm{1e308, 1e308, 709.542782232446, 0.7853981633974483},
                                       Logarithm{1.7976931348623157e308, 1.7976931348623157e308, 710.1292864836639, 0.7853981633974483},
                                       Logarithm{4e-320, 3e-320, -735.2178029785398, 0.6435011087932844},
                                       Logarithm{1e-300, 2e-300, -689.9708089419967, 1.1071487177940904},
                                       Logarithm{3.0, 4.0, 1.6094379124341003, 0.9272952180016122}}) {
        const __complex__ double value = clog_nid_postfix(Make(logarithm.x, logarithm.y));
        Require(Close(__real__ value, logarithm.real) && Close(__imag__ value, logarithm.imaginary));
    }
    const __complex__ double logZero = clog_nid_postfix(Make(-0.0, 0.0));
    Require(std::isinf(__real__ logZero) && __real__ logZero < 0 && Close(__imag__ logZero, pi));
    const __complex__ double logInfiniteNan = clog_nid_postfix(Make(HUGE_VAL, std::nan("")));
    Require(std::isinf(__real__ logInfiniteNan) && __real__ logInfiniteNan > 0 && std::isnan(__imag__ logInfiniteNan));
    const __complex__ double logNanInfinite = clog_nid_postfix(Make(std::nan(""), -HUGE_VAL));
    Require(std::isinf(__real__ logNanInfinite) && __real__ logNanInfinite > 0 && std::isnan(__imag__ logNanInfinite));
    const __complex__ double logNegativeInfinite = clog_nid_postfix(Make(-HUGE_VAL, -2.0));
    Require(std::isinf(__real__ logNegativeInfinite) && Close(__imag__ logNegativeInfinite, -pi));
    Require(Near(cpow_nid_postfix(Make(2.0, 0.0), Make(2.0, 0.0)), 4.0, 0.0));
    Require(Near(cpow_nid_postfix(i, Make(2.0, 0.0)), -1.0, 0.0));
    Require(Near(csqrt_nid_postfix(Make(-4.0, -0.0)), 0.0, -2.0));
    const __complex__ double point = Make(0.5, 0.25);
    Require(Near(casinh_nid_postfix(point), 0.49267568342077056, 0.2243284526346675));
    Require(Near(catanh_nid_postfix(point), 0.5003700000525311, 0.3143981432077165));
    const __complex__ double negative = Make(-0.5, -0.75);
    Require(Near(casinh_nid_postfix(negative), -0.6063349998873513, -0.6822039655834323));
    Require(Near(catanh_nid_postfix(negative), -0.3104282830771958, -0.7232206661240675));

    Require(Near(ctanh_nid_postfix(one + i), 1.0839233273386946, 0.2717525853195118));
    Require(Near(ctanh_nid_postfix(Make(-3.0, -2.0)), -1.00323862735361, 0.003764025641504249));
    for (const double x : {15.0, 21.5, 22.0, 22.5, 40.0, 300.0}) {
        for (const double y : {1.0, -2.5}) {
            const double denominator = std::cosh(2 * x) + std::cos(2 * y);
            const __complex__ double value = ctanh_nid_postfix(Make(x, y));
            Require(Close(__real__ value, std::sinh(2 * x) / denominator));
            Require(Close(__imag__ value, std::sin(2 * y) / denominator));
            const __complex__ double mirrored = ctan_nid_postfix(Make(y, x));
            Require(Close(__real__ mirrored, std::sin(2 * y) / denominator));
            Require(Close(__imag__ mirrored, std::sinh(2 * x) / denominator));
        }
    }
    for (const double x : {711.0, 1000.0, 1e5, 1e300}) {
        const __complex__ double positive = ctanh_nid_postfix(Make(x, 1.0));
        Require(__real__ positive == 1.0 && __imag__ positive == 0.0 && !std::signbit(__imag__ positive));
        const __complex__ double negativeReal = ctanh_nid_postfix(Make(-x, -1.0));
        Require(__real__ negativeReal == -1.0 && __imag__ negativeReal == 0.0 && std::signbit(__imag__ negativeReal));
        const __complex__ double tangent = ctan_nid_postfix(Make(1.0, x));
        Require(__real__ tangent == 0.0 && __imag__ tangent == 1.0);
    }
    const double hugeImaginary = 1e30;
    Require(Near(ctanh_nid_postfix(Make(1.0, hugeImaginary)), 0.7616220083332145, -0.003918950207184144));
    Require(Near(ctan_nid_postfix(Make(hugeImaginary, 1.0)), -0.003918950207184144, 0.7616220083332145));
    const __complex__ double hugeBoth = ctanh_nid_postfix(Make(30.0, hugeImaginary));
    Require(__real__ hugeBoth == 1.0 && std::fabs(__imag__ hugeBoth / -3.2683020199668726e-28 - 1) < 1e-12);
    const double infinity = HUGE_VAL;
    const double nan = std::nan("");
    const __complex__ double atInfinity = ctanh_nid_postfix(Make(-infinity, 2.0));
    Require(__real__ atInfinity == -1.0 && __imag__ atInfinity == 0.0 && std::signbit(__imag__ atInfinity));
    const __complex__ double bothInfinite = ctanh_nid_postfix(Make(infinity, infinity));
    Require(__real__ bothInfinite == 1.0 && __imag__ bothInfinite == 0.0);
    const __complex__ double nanReal = ctanh_nid_postfix(Make(nan, -0.0));
    Require(std::isnan(__real__ nanReal) && __imag__ nanReal == 0.0 && std::signbit(__imag__ nanReal));
    const __complex__ double infiniteImaginary = ctanh_nid_postfix(Make(1.0, infinity));
    Require(std::isnan(__real__ infiniteImaginary) && std::isnan(__imag__ infiniteImaginary));

    Require(Near(catanh_nid_postfix(Make(3.0, 4.0)), 0.1175009073114339, 1.4099210495965755));
    Require(Near(catanh_nid_postfix(Make(-0.25, 2.0)), -0.04954423214593717, 1.1121113339878292));
    Require(Near(catan_nid_postfix(Make(5.0, -0.5)), 1.375233603310382, -0.01905684134697106));
    struct Large {
        double x;
        double y;
        double real;
    };
    for (const Large& large : {Large{1e20, 1.0, 1e-20}, Large{-1e30, -2.0, -1e-30}, Large{-8.048749835924716e+49, -1.0, -1.2424289739216509e-50},
                               Large{1e300, 1.0, 1e-300}, Large{1.0, 1e150, 1e-300}, Large{1e300, 1e300, 5e-301},
                               Large{0x1.fffffffffffffp+485, 0x1.fffffffffffffp+511, 1.1113793747425386e-162}}) {
        const __complex__ double hyperbolic = catanh_nid_postfix(Make(large.x, large.y));
        Require(Close(__real__ hyperbolic, large.real) && Close(__imag__ hyperbolic, std::copysign(pi / 2, large.y)));
        const __complex__ double circular = catan_nid_postfix(Make(large.y, large.x));
        Require(Close(__imag__ circular, large.real) && Close(__real__ circular, std::copysign(pi / 2, large.y)));
    }
    const __complex__ double tiny = Make(1e-12, -1e-12);
    const __complex__ double tinyResult = catanh_nid_postfix(tiny);
    Require(__real__ tinyResult == __real__ tiny && __imag__ tinyResult == __imag__ tiny);
    const __complex__ double nearOne = catanh_nid_postfix(Make(1.0, 1e-30));
    Require(Close(__real__ nearOne, (std::log(2.0) - std::log(1e-30)) / 2) && Close(__imag__ nearOne, pi / 4));
    const __complex__ double infiniteReal = catanh_nid_postfix(Make(infinity, 1.0));
    Require(__real__ infiniteReal == 0.0 && Close(__imag__ infiniteReal, pi / 2));
    const __complex__ double infiniteImaginaryArc = catanh_nid_postfix(Make(2.0, -infinity));
    Require(__real__ infiniteImaginaryArc == 0.0 && Close(__imag__ infiniteImaginaryArc, -pi / 2));
    const __complex__ double infiniteNan = catanh_nid_postfix(Make(infinity, nan));
    Require(__real__ infiniteNan == 0.0 && std::isnan(__imag__ infiniteNan));

    Require(Near(cacos_nid_postfix(Make(-0.5, 3.0)), 1.7278009215838388, -1.8301947623375088));
    Require(Near(casinh_nid_postfix(Make(2.0, -0.75)), 1.4925210319880218, -0.3267704027823274));
    Require(Near(cacosh_nid_postfix(Make(-3.0, 0.5)), 1.7789904938267687, 2.9669461885043438));
    struct Small {
        __complex__ double (APS5_VABI* function)(__complex__ double);
        double x;
        double y;
        double real;
        double imaginary;
    };
    for (const Small& small : {Small{cacos_nid_postfix, 1.0000000171256545, 8.90447606042488e-273, 4.811381373109857e-269, -0.00018507109121216418},
                               Small{cacosh_nid_postfix, -1.1473276323882705e-255, -1.5542024766188596e-77, 1.5542024766188596e-77, -1.5707963267948966},
                               Small{casinh_nid_postfix, 6.893083138767318e-156, 1.0, 2.6254681751579696e-78, 1.5707963267948966},
                               Small{casin_nid_postfix, 1.0, 4.595663159569067e-264, 1.5707963267948966, 2.143749789403854e-132},
                               Small{catan_nid_postfix, 1.3165213440503372e-34, -1.2240878432285997e+251, 1.5707963267948966, -8.169348348092768e-252}}) {
        const __complex__ double value = small.function(Make(small.x, small.y));
        Require(Close(__real__ value, small.real) && Close(__imag__ value, small.imaginary));
    }
    const __complex__ double tinyArcsine = casin_nid_postfix(Make(-0.0, 1e-9));
    Require(__real__ tinyArcsine == 0.0 && std::signbit(__real__ tinyArcsine) && __imag__ tinyArcsine == 1e-9);
    const double big = 1e300;
    const __complex__ double largeHyperbolic = casinh_nid_postfix(Make(big, -big));
    Require(Close(__real__ largeHyperbolic, std::log(2.0) + std::log(std::hypot(big, big))) && Close(__imag__ largeHyperbolic, -pi / 4));
    const __complex__ double largeCosine = cacos_nid_postfix(Make(0.0, big));
    Require(Close(__real__ largeCosine, pi / 2) && Close(__imag__ largeCosine, -(std::log(2.0) + std::log(big))));
    const __complex__ double largeSine = casin_nid_postfix(Make(-big, 1.0));
    Require(Close(__real__ largeSine, -pi / 2) && Close(__imag__ largeSine, std::log(2.0) + std::log(big)));
    const __complex__ double largeHyperbolicCosine = cacosh_nid_postfix(Make(-big, -big));
    Require(Close(__real__ largeHyperbolicCosine, std::log(2.0) + std::log(std::hypot(big, big))) && Close(__imag__ largeHyperbolicCosine, -3 * pi / 4));
    const __complex__ double cosineAtOne = cacos_nid_postfix(Make(1.0, -0.0));
    Require(__real__ cosineAtOne == 0.0 && __imag__ cosineAtOne == 0.0 && !std::signbit(__imag__ cosineAtOne));
    const __complex__ double cosineNan = cacos_nid_postfix(Make(infinity, nan));
    Require(std::isnan(__real__ cosineNan) && std::isinf(__imag__ cosineNan));
    const __complex__ double sineNan = casinh_nid_postfix(Make(nan, -infinity));
    Require(std::isinf(__real__ sineNan) && std::isnan(__imag__ sineNan));
    const __complex__ double coshLarge = ccosh_nid_postfix(Make(-800.0, 0.0));
    Require(__real__ coshLarge == infinity && __imag__ coshLarge == 0 && std::signbit(__imag__ coshLarge));
    const __complex__ double sinhLarge = csinh_nid_postfix(Make(800.0, 0.0));
    Require(__real__ sinhLarge == infinity && __imag__ sinhLarge == 0 && !std::signbit(__imag__ sinhLarge));
    const __complex__ double expLarge = cexp_nid_postfix(Make(800.0, 0.0));
    Require(__real__ expLarge == infinity && __imag__ expLarge == 0 && !std::signbit(__imag__ expLarge));
    const __complex__ double cosLarge = ccos_nid_postfix(Make(0.0, 800.0));
    Require(__real__ cosLarge == infinity && __imag__ cosLarge == 0 && std::signbit(__imag__ cosLarge));
    const __complex__ double sinLarge = csin_nid_postfix(Make(0.0, 800.0));
    Require(__real__ sinLarge == 0 && __imag__ sinLarge == infinity);
    const double scaledImaginary = std::ldexp(1.0, -1000);
    const double hyperbolicScaled = std::ldexp(exp_nid_postfix(400.0), -1001) * exp_nid_postfix(400.0);
    const __complex__ double sinhScaled = csinh_nid_postfix(Make(-800.0, scaledImaginary));
    Require(__real__ sinhScaled == -infinity && Close(__imag__ sinhScaled, hyperbolicScaled));
    const __complex__ double coshScaled = ccosh_nid_postfix(Make(-800.0, scaledImaginary));
    Require(__real__ coshScaled == infinity && Close(__imag__ coshScaled, -hyperbolicScaled));
    const __complex__ double expScaled = cexp_nid_postfix(Make(1000.0, scaledImaginary));
    Require(__real__ expScaled == infinity && Close(__imag__ expScaled, std::ldexp(exp_nid_postfix(500.0), -1000) * exp_nid_postfix(500.0)));
    const __complex__ double expHugeImaginary = cexp_nid_postfix(Make(0.0, std::ldexp(1.0, 70)));
    Require(Close(__real__ expHugeImaginary, 0.06031484922481978513) && Close(__imag__ expHugeImaginary, -0.99817940219330675996));
    const __complex__ double expInfinities = cexp_nid_postfix(Make(-infinity, infinity));
    Require(__real__ expInfinities == 0 && __imag__ expInfinities == 0);
    const __complex__ double sinhInfinities = csinh_nid_postfix(Make(infinity, infinity));
    Require(std::isinf(__real__ sinhInfinities) && std::isnan(__imag__ sinhInfinities));
    const double maximum = std::numeric_limits<double>::max();
    const __complex__ double rootLarge = csqrt_nid_postfix(Make(-maximum, -maximum));
    Require(Close(__real__ rootLarge, 0x1.d203138f6c828p+510) && Close(__imag__ rootLarge, -0x1.19435caffa9f8p+512));
    const double smallest = std::numeric_limits<double>::denorm_min();
    const __complex__ double rootSmall = csqrt_nid_postfix(Make(0.0, -smallest));
    Require(Close(__real__ rootSmall, 0x1.6a09e667f3bcdp-538) && Close(__imag__ rootSmall, -0x1.6a09e667f3bcdp-538));
    const __complex__ double rootNearCut = csqrt_nid_postfix(Make(-std::numeric_limits<double>::min(), smallest));
    Require(Close(__real__ rootNearCut, 0x1p-564) && Close(__imag__ rootNearCut, 0x1p-511));
    const __complex__ double rootZero = csqrt_nid_postfix(Make(-0.0, -0.0));
    Require(__real__ rootZero == 0 && !std::signbit(__real__ rootZero) && __imag__ rootZero == 0 && std::signbit(__imag__ rootZero));
    const __complex__ double rootInfinite = csqrt_nid_postfix(Make(nan, -infinity));
    Require(__real__ rootInfinite == infinity && __imag__ rootInfinite == -infinity);
    const __complex__ double rootNegativeInfinite = csqrt_nid_postfix(Make(-infinity, -1.0));
    Require(__real__ rootNegativeInfinite == 0 && __imag__ rootNegativeInfinite == -infinity);
    const __complex__ double rootNan = csqrt_nid_postfix(Make(1.0, nan));
    Require(std::isnan(__real__ rootNan) && std::isnan(__imag__ rootNan));
    return 0;
}
