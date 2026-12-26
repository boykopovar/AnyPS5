/* Derived from Microsoft STL stl/inc/xlocale (7581ffdf333eb8d85f5daf254687a0cc332f9336)
 * https://github.com/microsoft/STL/blob/7581ffdf333eb8d85f5daf254687a0cc332f9336/stl/inc/xlocale */
/* Copyright (c) Microsoft Corporation.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception */
#include "prx/libSceLibcInternal/include/CodecvtWide.hpp"
#include "prx/libc/include/Api.hpp"
#include <algorithm>
#include <cstring>
#include <limits>

namespace {

constexpr int CodecvtOk = 0;
constexpr int CodecvtPartial = 1;
constexpr int CodecvtError = 2;
constexpr std::size_t MultibyteRoom = 4;
constexpr std::size_t StateBytes = 8;

}

extern "C" {

int APS5_VABI _ZNKSt7codecvtIwc9_MbstatetE5do_inERS0_PKcS4_RS4_PwS6_RS6__nid_postfix(const void*, void*, const char* first1, const char* last1, const char** next1, char16_t* first2, char16_t* last2, char16_t** next2) {
    std::uint64_t state[2]{};
    *next1 = first1;
    *next2 = first2;
    while (*next1 != last1) {
        if (*next2 == last2) return CodecvtPartial;
        const auto bytes = static_cast<int>(_Mbrtowc_nid_postfix(reinterpret_cast<std::uint16_t*>(*next2), *next1, static_cast<std::size_t>(last1 - *next1), state));
        if (bytes == -2) return CodecvtPartial;
        if (bytes == -1) return CodecvtError;
        *next1 += bytes == 0 ? 1 : bytes;
        ++*next2;
    }
    return CodecvtOk;
}

int APS5_VABI _ZNKSt7codecvtIwc9_MbstatetE6do_outERS0_PKwS4_RS4_PcS6_RS6__nid_postfix(const void*, void* state, const char16_t* first1, const char16_t* last1, const char16_t** next1, char* first2, char* last2, char** next2) {
    *next1 = first1;
    *next2 = first2;
    while (*next1 != last1 && *next2 != last2) {
        if (last2 - *next2 >= static_cast<std::ptrdiff_t>(MultibyteRoom)) {
            const auto bytes = static_cast<int>(_Wcrtomb_nid_postfix(*next2, **next1, state));
            if (bytes < 0) return CodecvtError;
            ++*next1;
            *next2 += bytes;
            continue;
        }
        char buffer[MultibyteRoom + 2];
        unsigned char saved[StateBytes];
        std::memcpy(saved, state, sizeof(saved));
        const auto bytes = static_cast<int>(_Wcrtomb_nid_postfix(buffer, **next1, state));
        if (bytes < 0) return CodecvtError;
        if (last2 - *next2 < bytes) {
            std::memcpy(state, saved, sizeof(saved));
            break;
        }
        std::memcpy(*next2, buffer, static_cast<std::size_t>(bytes));
        ++*next1;
        *next2 += bytes;
    }
    return *next1 == last1 ? CodecvtOk : CodecvtPartial;
}

int APS5_VABI _ZNKSt7codecvtIwc9_MbstatetE10do_unshiftERS0_PcS3_RS3__nid_postfix(const void*, void* state, char* first2, char* last2, char** next2) {
    *next2 = first2;
    char buffer[MultibyteRoom + 2];
    unsigned char saved[StateBytes];
    std::memcpy(saved, state, sizeof(saved));
    const auto bytes = static_cast<int>(_Wcrtomb_nid_postfix(buffer, 0, state));
    if (bytes <= 0) return CodecvtError;
    const std::ptrdiff_t shift = bytes - 1;
    if (last2 - *next2 < shift) {
        std::memcpy(state, saved, sizeof(saved));
        return CodecvtPartial;
    }
    if (shift > 0) {
        std::memcpy(*next2, buffer, static_cast<std::size_t>(shift));
        *next2 += shift;
    }
    return CodecvtOk;
}

int APS5_VABI _ZNKSt7codecvtIwc9_MbstatetE9do_lengthERS0_PKcS4_m_nid_postfix(const void*, void* state, const char* first1, const char* last1, std::size_t count) {
    const char* next = first1;
    for (; count != 0 && next != last1; --count) {
        std::uint16_t wide = 0;
        const auto bytes = static_cast<int>(_Mbrtowc_nid_postfix(&wide, next, static_cast<std::size_t>(last1 - next), state));
        if (bytes < 0) break;
        next += bytes == 0 ? 1 : bytes;
    }
    return static_cast<int>(std::min<std::ptrdiff_t>(next - first1, std::numeric_limits<std::int32_t>::max()));
}

}
