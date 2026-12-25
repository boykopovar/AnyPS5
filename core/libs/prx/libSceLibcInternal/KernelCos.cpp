/* Derived from FreeBSD lib/msun/src/k_cos.c (release/11.4.0) */
/*
 * ====================================================
 * Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
 *
 * Developed at SunSoft, a Sun Microsystems, Inc. business.
 * Permission to use, copy, modify, and distribute this
 * software is freely granted, provided that this notice
 * is preserved.
 * ====================================================
 */
/* Derived from FreeBSD lib/msun/src/k_cosf.c and k_sinf.c (release/11.4.0) */
/* k_cosf.c -- float version of k_cos.c
 * Conversion to float by Ian Lance Taylor, Cygnus Support, ian@cygnus.com.
 * Debugged and optimized by Bruce D. Evans.
 */
/* k_sinf.c -- float version of k_sin.c
 * Conversion to float by Ian Lance Taylor, Cygnus Support, ian@cygnus.com.
 * Optimized by Bruce D. Evans.
 */
/*
 * ====================================================
 * Copyright (C) 1993 by Sun Microsystems, Inc. All rights reserved.
 *
 * Developed at SunPro, a Sun Microsystems, Inc. business.
 * Permission to use, copy, modify, and distribute this
 * software is freely granted, provided that this notice
 * is preserved.
 * ====================================================
 */
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

namespace {

constexpr double C1 = 4.16666666666666019037e-02;
constexpr double C2 = -1.38888888888741095749e-03;
constexpr double C3 = 2.48015872894767294178e-05;
constexpr double C4 = -2.75573143513906633035e-07;
constexpr double C5 = 2.08757232129817482790e-09;
constexpr double C6 = -1.13596475577881948265e-11;

constexpr double CosfC0 = -0x1ffffffd0c5e81.0p-54;
constexpr double CosfC1 = 0x155553e1053a42.0p-57;
constexpr double CosfC2 = -0x16c087e80f1e27.0p-62;
constexpr double CosfC3 = 0x199342e0ee5069.0p-68;

constexpr double SinfS1 = -0x15555554cbac77.0p-55;
constexpr double SinfS2 = 0x111110896efbb2.0p-59;
constexpr double SinfS3 = -0x1a00f9e2cae774.0p-65;
constexpr double SinfS4 = 0x16cd878c3b46a7.0p-71;

}

extern "C" {

double APS5_VABI __kernel_cos_nid_postfix(double x, double y) {
    const double z = x * x;
    double w = z * z;
    const double r = z * (C1 + z * (C2 + z * C3)) + w * w * (C4 + z * (C5 + z * C6));
    const double hz = 0.5 * z;
    w = 1.0 - hz;
    return w + (((1.0 - w) - hz) + (z * r - x * y));
}

float APS5_VABI __kernel_cosdf_nid_postfix(double x) {
    const double z = x * x;
    const double w = z * z;
    const double r = CosfC2 + z * CosfC3;
    return static_cast<float>(((1.0 + z * CosfC0) + w * CosfC1) + (w * z) * r);
}

float APS5_VABI __kernel_sindf_nid_postfix(double x) {
    const double z = x * x;
    const double w = z * z;
    const double r = SinfS3 + z * SinfS4;
    const double s = z * x;
    return static_cast<float>((x + s * (SinfS1 + z * SinfS2)) + s * w * r);
}

}
