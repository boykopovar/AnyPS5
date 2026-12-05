/*
 * (C) 1999 Lars Knoll (knoll@kde.org)
 * Copyright (C) 2004-2019 Apple Inc. All rights reserved.
 * Copyright (C) 2007-2009 Torch Mobile, Inc.
 *
 * Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/text/WTFString.cpp
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 */

/*
 *  Copyright (C) 2003-2019 Apple Inc. All rights reserved.
 *
 *  Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/dtoa.cpp
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU Library General Public
 *  License as published by the Free Software Foundation; either
 *  version 2 of the License, or (at your option) any later version.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public License
 *  along with this library; see the file COPYING.LIB.  If not, write to
 *  the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 *  Boston, MA 02110-1301, USA.
 *
 */

// Copyright 2010 the V8 project authors. All rights reserved.
//
// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WTF/wtf/dtoa/double-conversion.cc
// Redistribution and use in source and binary forms, with or without
// modification, are permitted provided that the following conditions are
// met:
//
//     * Redistributions of source code must retain the above copyright
//       notice, this list of conditions and the following disclaimer.
//     * Redistributions in binary form must reproduce the above
//       copyright notice, this list of conditions and the following
//       disclaimer in the documentation and/or other materials provided
//       with the distribution.
//     * Neither the name of Google Inc. nor the names of its
//       contributors may be used to endorse or promote products derived
//       from this software without specific prior written permission.
//
// THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
// "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
// LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
// A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT
// OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
// SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT
// LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE,
// DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY
// THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
// (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
// OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

#include "prx/libSceNKWebKit/include/WtfStringNumberExports.hpp"
#include "prx/libSceNKWebKit/include/DoubleConversionExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <string>
#include <system_error>

namespace {

using NKWebKit::WtfAbi::DoubleConversionStringBuilder;
using NKWebKit::WtfAbi::DoubleToStringConverter;
using NKWebKit::WtfAbi::String;

constexpr std::size_t NumberToStringBufferSize = 124;
constexpr unsigned MinPrecisionDigits = 1;
constexpr unsigned MaxPrecisionDigits = 100;
constexpr int EmitPositiveExponentSign = 1;
constexpr int EmitTrailingDecimalPoint = 2;
constexpr int EmitTrailingZeroAfterPoint = 4;
constexpr int UniqueZero = 8;
constexpr unsigned TruncateTrailingZerosPolicy = 1;

struct Decimal {
    std::string digits;
    int decimalPoint;
    bool sign;
};

const DoubleToStringConverter& Converter() {
    return *_ZN3WTF17double_conversion23DoubleToStringConverter19EcmaScriptConverterEv();
}

template<typename TValue, typename... TArguments>
Decimal Scientific(TValue value, TArguments... arguments) {
    std::array<char, 1024> text;
    const auto result = std::to_chars(text.data(), text.data() + text.size(), value, std::chars_format::scientific, arguments...);
    if (result.ec != std::errc()) NotImplemented_nid_no_patch(__func__);
    Decimal decimal{{}, 0, std::signbit(value)};
    const char* cursor = text.data();
    if (*cursor == '-') ++cursor;
    for (; cursor != result.ptr && *cursor != 'e'; ++cursor) {
        if (*cursor != '.') decimal.digits += *cursor;
    }
    if (cursor == result.ptr) NotImplemented_nid_no_patch(__func__);
    const char* exponentStart = cursor + 1;
    if (exponentStart != result.ptr && *exponentStart == '+') ++exponentStart;
    int exponent = 0;
    if (std::from_chars(exponentStart, result.ptr, exponent).ec != std::errc()) NotImplemented_nid_no_patch(__func__);
    decimal.decimalPoint = exponent + 1;
    return decimal;
}

Decimal Shortest(double value, bool single) {
    if (value == 0) return {"0", 1, std::signbit(value)};
    Decimal decimal = single ? Scientific(static_cast<float>(value)) : Scientific(value);
    while (decimal.digits.size() > 1 && decimal.digits.back() == '0') decimal.digits.pop_back();
    return decimal;
}

Decimal Counted(double value, unsigned count) {
    if (value == 0) return {"0", 1, std::signbit(value)};
    Decimal decimal = Scientific(value, 800);
    if (decimal.digits.size() <= count) return decimal;
    const bool roundUp = decimal.digits[count] >= '5';
    decimal.digits.resize(count);
    if (roundUp) {
        std::size_t index = count;
        while (index > 0 && decimal.digits[index - 1] == '9') decimal.digits[--index] = '0';
        if (index == 0) {
            decimal.digits[0] = '1';
            ++decimal.decimalPoint;
        } else {
            ++decimal.digits[index - 1];
        }
    }
    return decimal;
}

void AddSign(std::string& out, const Decimal& decimal, double value, int flags) {
    if (decimal.sign && (value != 0.0 || !(flags & UniqueZero))) out += '-';
}

bool HandleSpecialValues(double value, const DoubleToStringConverter& converter, std::string& out) {
    if (std::isinf(value)) {
        if (!converter.infinitySymbol) return false;
        if (value < 0) out += '-';
        out += converter.infinitySymbol;
        return true;
    }
    if (!converter.nanSymbol) return false;
    out += converter.nanSymbol;
    return true;
}

void CreateExponentialRepresentation(const std::string& digits, int exponent, const DoubleToStringConverter& converter, std::string& out) {
    out += digits[0];
    if (digits.size() != 1) {
        out += '.';
        out.append(digits, 1, std::string::npos);
    }
    out += converter.exponentCharacter;
    if (exponent < 0) {
        out += '-';
        exponent = -exponent;
    } else if (converter.flags & EmitPositiveExponentSign) {
        out += '+';
    }
    out += std::to_string(exponent);
}

void CreateDecimalRepresentation(const std::string& digits, int decimalPoint, int digitsAfterPoint, const DoubleToStringConverter& converter, std::string& out) {
    const int length = static_cast<int>(digits.size());
    if (decimalPoint <= 0) {
        out += '0';
        if (digitsAfterPoint > 0) {
            out += '.';
            out.append(static_cast<std::size_t>(-decimalPoint), '0');
            out += digits;
            const int remaining = digitsAfterPoint - (-decimalPoint) - length;
            if (remaining > 0) out.append(static_cast<std::size_t>(remaining), '0');
        }
    } else if (decimalPoint >= length) {
        out += digits;
        out.append(static_cast<std::size_t>(decimalPoint - length), '0');
        if (digitsAfterPoint > 0) {
            out += '.';
            out.append(static_cast<std::size_t>(digitsAfterPoint), '0');
        }
    } else {
        out.append(digits, 0, static_cast<std::size_t>(decimalPoint));
        out += '.';
        out.append(digits, static_cast<std::size_t>(decimalPoint), std::string::npos);
        const int remaining = digitsAfterPoint - (length - decimalPoint);
        if (remaining > 0) out.append(static_cast<std::size_t>(remaining), '0');
    }
    if (digitsAfterPoint == 0) {
        if (converter.flags & EmitTrailingDecimalPoint) out += '.';
        if (converter.flags & EmitTrailingZeroAfterPoint) out += '0';
    }
}

std::string ToShortest(double value, bool single) {
    const DoubleToStringConverter& converter = Converter();
    std::string out;
    if (!std::isfinite(value)) {
        HandleSpecialValues(value, converter, out);
        return out;
    }
    const Decimal decimal = Shortest(value, single);
    AddSign(out, decimal, value, converter.flags);
    const int exponent = decimal.decimalPoint - 1;
    const int length = static_cast<int>(decimal.digits.size());
    if (converter.decimalInShortestLow <= exponent && exponent < converter.decimalInShortestHigh)
        CreateDecimalRepresentation(decimal.digits, decimal.decimalPoint, std::max(0, length - decimal.decimalPoint), converter, out);
    else
        CreateExponentialRepresentation(decimal.digits, exponent, converter, out);
    return out;
}

std::string ToPrecision(double value, unsigned precision) {
    const DoubleToStringConverter& converter = Converter();
    std::string out;
    if (!std::isfinite(value)) {
        HandleSpecialValues(value, converter, out);
        return out;
    }
    if (precision < MinPrecisionDigits || precision > MaxPrecisionDigits) return out;
    Decimal decimal = Counted(value, precision);
    AddSign(out, decimal, value, converter.flags);
    const int count = static_cast<int>(precision);
    const int exponent = decimal.decimalPoint - 1;
    const int extraZero = (converter.flags & EmitTrailingZeroAfterPoint) ? 1 : 0;
    if (-decimal.decimalPoint + 1 > converter.maxLeadingPaddingZeroesInPrecisionMode
        || decimal.decimalPoint - count + extraZero > converter.maxTrailingPaddingZeroesInPrecisionMode) {
        decimal.digits.resize(precision, '0');
        CreateExponentialRepresentation(decimal.digits, exponent, converter, out);
    } else {
        CreateDecimalRepresentation(decimal.digits, decimal.decimalPoint, std::max(0, count - decimal.decimalPoint), converter, out);
    }
    return out;
}

void TruncateTrailingZeros(std::string& text) {
    const std::size_t length = text.size();
    std::size_t decimalPointPosition = 0;
    for (; decimalPointPosition < length; ++decimalPointPosition) {
        if (text[decimalPointPosition] == '.') break;
    }
    if (decimalPointPosition == length) return;
    std::size_t pastMantissa = decimalPointPosition + 1;
    for (; pastMantissa < length; ++pastMantissa) {
        if (text[pastMantissa] == 'e') break;
    }
    std::size_t truncatedLength = pastMantissa;
    for (; truncatedLength > decimalPointPosition + 1; --truncatedLength) {
        if (text[truncatedLength - 1] != '0') break;
    }
    if (truncatedLength == pastMantissa) return;
    if (truncatedLength == decimalPointPosition + 1) truncatedLength = decimalPointPosition;
    text.erase(truncatedLength, pastMantissa - truncatedLength);
}

std::string ToFixed(double value, unsigned decimalPlaces) {
    std::array<char, NumberToStringBufferSize> buffer{};
    DoubleConversionStringBuilder builder{{buffer.data(), static_cast<int>(buffer.size())}, 0};
    if (!_ZNK3WTF17double_conversion23DoubleToStringConverter7ToFixedEdiPNS0_13StringBuilderE(&Converter(), value, static_cast<int>(decimalPlaces), &builder))
        return {};
    return {buffer.data(), static_cast<std::size_t>(builder.position)};
}

String MakeString(const std::string& text) {
    if (text.size() >= NumberToStringBufferSize) NotImplemented_nid_no_patch(__func__);
    String result;
    _ZN3WTF6StringC1EPKcj(&result, text.c_str(), static_cast<unsigned>(text.size()));
    return result;
}

}  // namespace

extern "C" {

String APS5_VABI _ZN3WTF6String6numberEd(double number) {
    return MakeString(ToShortest(number, false));
}

String APS5_VABI _ZN3WTF6String6numberEf(float number) {
    return MakeString(ToShortest(number, true));
}

String APS5_VABI _ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(double number, unsigned precision, unsigned policy) {
    std::string text = ToPrecision(number, precision);
    if (policy == TruncateTrailingZerosPolicy) TruncateTrailingZeros(text);
    return MakeString(text);
}

String APS5_VABI _ZN3WTF6String28numberToStringFixedPrecisionEfjNS_29TrailingZerosTruncatingPolicyE(float number, unsigned precision, unsigned policy) {
    return _ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(number, precision, policy);
}

String APS5_VABI _ZN3WTF6String24numberToStringFixedWidthEdj(double number, unsigned decimalPlaces) {
    return MakeString(ToFixed(number, decimalPlaces));
}

}
