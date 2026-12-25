// Derived from FreeType src/base/ftcalc.c (FreeType 2.4.11, commit c6a66b49e64e9a21c013f23c867d238cf1aa98cb).
// Copyright 1996-2006, 2008, 2012 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeType/include/Api.hpp"

#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

[[noreturn]] void SignedOverflow(const char* function) {
    throw std::runtime_error(std::string(function) + ": signed 64-bit overflow, undefined in FreeType 2.4.11, is not implemented");
}

}

extern "C" {

int APS5_VABI ft_corner_is_flat_nid_postfix(std::int64_t in_x, std::int64_t in_y, std::int64_t out_x, std::int64_t out_y) {
    const char* const function = __func__;
    const auto checked = [function](__int128 value) {
        if (value < std::numeric_limits<std::int64_t>::min() || value > std::numeric_limits<std::int64_t>::max()) SignedOverflow(function);
        return value;
    };
    const auto length = [&checked](__int128 x, __int128 y) {
        return checked(checked(x < 0 ? -x : x) + checked(y < 0 ? -y : y));
    };
    const __int128 dIn = length(in_x, in_y);
    const __int128 dOut = length(out_x, out_y);
    const __int128 dCorner = length(checked(static_cast<__int128>(out_x) + in_x), checked(static_cast<__int128>(out_y) + in_y));
    return checked(dIn + dOut) - dCorner < (dCorner >> 4) ? 1 : 0;
}

int APS5_VABI ft_corner_orientation_nid_postfix(std::int64_t in_x, std::int64_t in_y, std::int64_t out_x, std::int64_t out_y) {
    const auto negate = [](std::int64_t value) { return static_cast<std::int64_t>(0 - static_cast<std::uint64_t>(value)); };
    if (in_y == 0) return static_cast<int>(in_x >= 0 ? out_y : negate(out_y));
    if (in_x == 0) return static_cast<int>(in_y >= 0 ? negate(out_x) : out_x);
    if (out_y == 0) return static_cast<int>(out_x >= 0 ? in_y : negate(in_y));
    if (out_x == 0) return static_cast<int>(out_y >= 0 ? negate(in_x) : in_x);
    const auto delta = static_cast<std::int64_t>(
        static_cast<std::uint64_t>(in_x) * static_cast<std::uint64_t>(out_y) -
        static_cast<std::uint64_t>(in_y) * static_cast<std::uint64_t>(out_x)
    );
    return (delta > 0) - (delta < 0);
}

}
