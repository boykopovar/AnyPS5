// SPDX-FileCopyrightText: Copyright (c) 2007-2008 David Schultz <das@FreeBSD.ORG>
// SPDX-License-Identifier: BSD-2-Clause
// Adapted from FreeBSD lib/msun/src/s_csqrt.c and s_csqrtl.c (0dd5a5603e7a): https://github.com/freebsd/freebsd-src/blob/0dd5a5603e7a33d976f8e6015620bbc79839c609/lib/msun/src/s_csqrt.c https://github.com/freebsd/freebsd-src/blob/0dd5a5603e7a33d976f8e6015620bbc79839c609/lib/msun/src/s_csqrtl.c
/*-
 * SPDX-License-Identifier: BSD-2-Clause
 *
 * Copyright (c) 2007-2008 David Schultz <das@FreeBSD.ORG>
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include "prx/libc/include/Api.hpp"
#include <cmath>
#include <limits>

namespace {

template <class T> struct ComplexOf;
template <> struct ComplexOf<double> { using Type = __complex__ double; };
template <> struct ComplexOf<long double> { using Type = __complex__ long double; };
template <class T> using Complex = typename ComplexOf<T>::Type;

double Sqrt(double x) { return sqrt_nid_postfix(x); }
long double Sqrt(long double x) { return sqrtl_nid_postfix(x); }
double Hypot(double x, double y) { return hypot_nid_postfix(x, y); }
long double Hypot(long double x, long double y) { return hypotl_nid_postfix(x, y); }

template <class T> Complex<T> Make(T real, T imaginary) {
    Complex<T> result;
    __real__ result = real;
    __imag__ result = imaginary;
    return result;
}

template <class T> Complex<T> Csqrt(T a, T b) {
    using Limits = std::numeric_limits<T>;
    constexpr int SubnormalShift = (Limits::digits + 1) / 2 * 2;
    if (a == 0 && b == 0) return Make<T>(0, b);
    if (std::isinf(b)) return Make<T>(Limits::infinity(), b);
    if (std::isnan(a)) {
        const T invalid = (b - b) / (b - b);
        return Make<T>(a + invalid, a + invalid);
    }
    if (std::isinf(a)) {
        if (std::signbit(a)) return Make<T>(std::fabs(b - b), std::copysign(a, b));
        return Make<T>(a, std::copysign(b - b, b));
    }
    if (std::isnan(b)) {
        const T invalid = (a - a) / (a - a);
        return Make<T>(b + invalid, b + invalid);
    }
    T scale = 1;
    if (std::fabs(a) >= Limits::max() / 4 || std::fabs(b) >= Limits::max() / 4) {
        if (std::fabs(a) >= 4 * Limits::min()) a /= 4;
        if (std::fabs(b) >= 4 * Limits::min()) b /= 4;
        scale = 2;
    }
    const T scaledRange = std::scalbn(Limits::min(), 2 * SubnormalShift);
    if (std::fabs(a) < scaledRange && std::fabs(b) < scaledRange) {
        a = std::scalbn(a, SubnormalShift);
        b = std::scalbn(b, SubnormalShift);
        scale = std::scalbn(T(1), -SubnormalShift / 2);
    }
    const T root = Sqrt((std::fabs(a) + Hypot(a, b)) / 2);
    if (a >= 0) return Make<T>(scale * root, scale * b / (2 * root));
    return Make<T>(scale * std::fabs(b) / (2 * root), std::copysign(scale * root, b));
}

}

extern "C" {

__complex__ double APS5_VABI csqrt_nid_postfix(__complex__ double z) { return Csqrt<double>(__real__ z, __imag__ z); }
__complex__ long double APS5_VABI csqrtl_nid_postfix(__complex__ long double z) { return Csqrt<long double>(__real__ z, __imag__ z); }

}
