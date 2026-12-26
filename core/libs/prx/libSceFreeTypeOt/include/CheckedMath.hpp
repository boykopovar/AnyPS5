// Derived from FreeType src/base/ftcalc.c (FreeType 2.4.11, commit c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// https://github.com/freetype/freetype/blob/c6a66b49e64e9a21c013f23c867d238cf1aa98cb/src/base/ftcalc.c
// Copyright 1996-2006, 2008, 2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#pragma once

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

namespace FreeType::Checked {

inline std::int64_t Narrow(__int128 value, const char* function) {
    if (value < std::numeric_limits<std::int64_t>::min() || value > std::numeric_limits<std::int64_t>::max()) {
        throw std::runtime_error(std::string(function) + ": signed 64-bit overflow, undefined in FreeType 2.4.11, is not implemented");
    }
    return static_cast<std::int64_t>(value);
}

inline std::int64_t Absolute(std::int64_t value, const char* function) {
    return Narrow(value < 0 ? -static_cast<__int128>(value) : value, function);
}

inline std::int64_t MulFix(std::int64_t a, std::int64_t b, const char* function) {
    const std::int64_t x = Absolute(a, function);
    const std::int64_t y = Absolute(b, function);
    const std::int64_t result = Narrow(static_cast<__int128>(x) * y + 0x8000, function) >> 16;
    return (a < 0) != (b < 0) ? -result : result;
}

inline std::int64_t MulDiv(std::int64_t a, std::int64_t b, std::int64_t c, const char* function) {
    const std::int64_t x = Absolute(a, function);
    const std::int64_t y = Absolute(b, function);
    const std::int64_t z = Absolute(c, function);
    const std::int64_t result = z > 0 ? Narrow(static_cast<__int128>(x) * y + (z >> 1), function) / z : 0x7FFFFFFF;
    return ((a < 0) != (b < 0)) != (c < 0) ? -result : result;
}

inline std::int64_t DivFix(std::int64_t a, std::int64_t b, const char* function) {
    const std::int64_t x = Absolute(a, function);
    const std::int64_t y = Absolute(b, function);
    const std::int64_t quotient = y > 0 ? Narrow(static_cast<__int128>(x) * 0x10000 + (y >> 1), function) / y : 0x7FFFFFFF;
    const std::int64_t result = static_cast<std::uint32_t>(quotient);
    return (a < 0) != (b < 0) ? -result : result;
}

inline std::int64_t Add(std::int64_t a, std::int64_t b, const char* function) {
    return Narrow(static_cast<__int128>(a) + b, function);
}

inline std::int64_t Sub(std::int64_t a, std::int64_t b, const char* function) {
    return Narrow(static_cast<__int128>(a) - b, function);
}

inline std::int64_t Mul(std::int64_t a, std::int64_t b, const char* function) {
    return Narrow(static_cast<__int128>(a) * b, function);
}

}
