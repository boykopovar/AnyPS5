// Derived from icu4c/source/common/ustring.cpp@049e0d6a420629ac7db77256987d083a563287b5 (ICU 78.1): the search and code point order comparison logic below.
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/ustring.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1998-2016, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/Utf16Search.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>

namespace {

constexpr std::size_t None = std::numeric_limits<std::size_t>::max();

bool Lead(char16_t value) { return value >= 0xd800 && value <= 0xdbff; }
bool Trail(char16_t value) { return value >= 0xdc00 && value <= 0xdfff; }
bool Surrogate(char16_t value) { return value >= 0xd800 && value <= 0xdfff; }

char16_t* At(const char16_t* base, std::size_t index) {
    return index == None ? nullptr : const_cast<char16_t*>(base) + index;
}

std::size_t ScanFirst(Icu::GuestUnitReader& text, char16_t value, std::int32_t count) {
    for (std::size_t index = 0; count < 0 || index < static_cast<std::size_t>(count); ++index) {
        const auto unit = text[index];
        if (unit == value) return index;
        if (count < 0 && unit == 0) return None;
    }
    return None;
}

std::size_t ScanLast(Icu::GuestUnitReader& text, char16_t value, std::int32_t count) {
    if (count >= 0) {
        for (auto index = static_cast<std::size_t>(count); index-- > 0;)
            if (text[index] == value) return index;
        return None;
    }
    std::size_t found = None;
    for (std::size_t index = 0;; ++index) {
        const auto unit = text[index];
        if (unit == value) found = index;
        if (unit == 0) return found;
    }
}

bool AtBoundary(Icu::GuestUnitReader& text, std::size_t match, std::size_t matchLimit, std::size_t limit) {
    if (Trail(text[match]) && match != 0 && Lead(text[match - 1])) return false;
    return !(Lead(text[matchLimit - 1]) && matchLimit != limit && Trail(text[matchLimit]));
}

std::size_t FindFirst(Icu::GuestUnitReader& text, std::int32_t length, Icu::GuestUnitReader& sub, std::int32_t subLength) {
    if (length < 0 && subLength < 0) {
        const auto first = sub[0];
        if (first == 0) return 0;
        if (sub[1] == 0 && !Surrogate(first)) return ScanFirst(text, first, -1);
        for (std::size_t index = 0;;) {
            const auto unit = text[index++];
            if (unit == 0) return None;
            if (unit != first) continue;
            for (std::size_t position = index, needle = 1;; ++position, ++needle) {
                const auto expected = sub[needle];
                if (expected == 0) {
                    if (AtBoundary(text, index - 1, position, None)) return index - 1;
                    break;
                }
                const auto actual = text[position];
                if (actual == 0) return None;
                if (actual != expected) break;
            }
        }
    }
    if (subLength < 0) subLength = sub.Length();
    if (subLength == 0) return 0;
    const auto first = sub[0];
    const auto rest = static_cast<std::size_t>(--subLength);
    if (rest == 0 && !Surrogate(first)) return ScanFirst(text, first, length);
    if (length < 0) {
        for (std::size_t index = 0;;) {
            const auto unit = text[index++];
            if (unit == 0) return None;
            if (unit != first) continue;
            for (std::size_t position = index, needle = 1;; ++position, ++needle) {
                if (needle == rest + 1) {
                    if (AtBoundary(text, index - 1, position, None)) return index - 1;
                    break;
                }
                const auto actual = text[position];
                if (actual == 0) return None;
                if (actual != sub[needle]) break;
            }
        }
    }
    if (length <= subLength) return None;
    const auto limit = static_cast<std::size_t>(length);
    for (std::size_t index = 0; index != limit - rest;) {
        if (text[index++] != first) continue;
        for (std::size_t position = index, needle = 1;; ++position, ++needle) {
            if (needle == rest + 1) {
                if (AtBoundary(text, index - 1, position, limit)) return index - 1;
                break;
            }
            if (text[position] != sub[needle]) break;
        }
    }
    return None;
}

std::size_t FindLast(Icu::GuestUnitReader& text, std::int32_t length, Icu::GuestUnitReader& sub, std::int32_t subLength) {
    if (subLength < 0) subLength = sub.Length();
    if (subLength == 0) return 0;
    const auto subLimit = static_cast<std::size_t>(subLength - 1);
    const auto last = sub[subLimit];
    --subLength;
    if (subLength == 0 && !Surrogate(last)) return length < 0 ? ScanLast(text, last, -1) : ScanLast(text, last, length);
    if (length < 0) length = text.Length();
    if (length <= subLength) return None;
    const auto total = static_cast<std::size_t>(length);
    for (std::size_t limit = total; limit != static_cast<std::size_t>(subLength);) {
        if (text[--limit] != last) continue;
        for (std::size_t position = limit, needle = subLimit;;) {
            if (needle == 0) {
                if (AtBoundary(text, position, limit + 1, total)) return position;
                break;
            }
            if (text[--position] != sub[--needle]) break;
        }
    }
    return None;
}

char16_t* Find(const char16_t* text, std::int32_t count, const char16_t* needle, std::int32_t needleCount, bool last,
               const char* caller) {
    if (!needle || needleCount < -1) return const_cast<char16_t*>(text);
    if (!text || count < -1) return nullptr;
    Icu::GuestUnitReader units(text, caller);
    Icu::GuestUnitReader sub(needle, caller);
    return At(text, last ? FindLast(units, count, sub, needleCount) : FindFirst(units, count, sub, needleCount));
}

bool Paired(Icu::GuestUnitReader& text, char16_t unit, std::size_t position, std::int32_t count) {
    return (unit <= 0xdbff && (count < 0 || position + 1 != static_cast<std::size_t>(count)) && Trail(text[position + 1])) ||
           (Trail(unit) && position != 0 && Lead(text[position - 1]));
}

std::int32_t Compare(const char16_t* first, const char16_t* second, std::int32_t count, const char* function) {
    if (first == second || count == 0) return 0;
    Icu::GuestUnitReader left(first, function);
    Icu::GuestUnitReader right(second, function);
    for (std::size_t position = 0; count < 0 || position < static_cast<std::size_t>(count); ++position) {
        std::int32_t one = left[position];
        std::int32_t two = right[position];
        if (one != two) {
            if (one >= 0xd800 && two >= 0xd800) {
                if (!Paired(left, static_cast<char16_t>(one), position, count)) one -= 0x2800;
                if (!Paired(right, static_cast<char16_t>(two), position, count)) two -= 0x2800;
            }
            return one - two;
        }
        if (one == 0) return 0;
    }
    return 0;
}

} // namespace

namespace Icu {

GuestUnitReader::GuestUnitReader(const char16_t* base, const char* function)
    : base(reinterpret_cast<std::uintptr_t>(base)), function(function) {}

char16_t GuestUnitReader::operator[](std::size_t index) {
    const auto address = base + index * sizeof(char16_t);
    char16_t unit = 0;
    if (address >= first && address < last && last - address >= sizeof(unit)) {
        std::memcpy(&unit, window + (address - first), sizeof(unit));
        return unit;
    }
    const auto page = address - address % sizeof(window);
    if (sizeof(window) - (address - page) < sizeof(unit) || page > UINTPTR_MAX - sizeof(window)) {
        if (!GuestCopyIn_nid_no_patch(&unit, reinterpret_cast<const void*>(address), sizeof(unit))) GuestFault_nid_no_patch(function);
        return unit;
    }
    auto start = address;
    auto end = address + (std::min)(span, page + sizeof(window) - address);
    if (last != 0 && address < first) {
        end = address + sizeof(unit);
        start = end - (std::min)(span, end - page);
    }
    if (!GuestCopyIn_nid_no_patch(window, reinterpret_cast<const void*>(start), end - start)) GuestFault_nid_no_patch(function);
    first = start;
    last = end;
    span = (std::min)(span * 2, sizeof(window));
    std::memcpy(&unit, window + (address - first), sizeof(unit));
    return unit;
}

std::int32_t GuestUnitReader::Length() {
    std::size_t length = 0;
    while ((*this)[length] != 0) {
        if (++length > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max()))
            NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    }
    return static_cast<std::int32_t>(length);
}

void MoveGuestUnits(char16_t* destination, const char16_t* source, std::size_t count, const char* function) {
    const auto to = reinterpret_cast<std::uintptr_t>(destination);
    const auto from = reinterpret_cast<std::uintptr_t>(source);
    if (count > (UINTPTR_MAX - (std::max)(to, from)) / sizeof(char16_t)) GuestFault_nid_no_patch(function);
    const bool backward = to > from && to - from < count * sizeof(char16_t);
    char16_t chunk[GuestChunkUnits];
    for (std::size_t done = 0; done < count;) {
        const auto units = (std::min)(count - done, GuestChunkUnits);
        const auto offset = backward ? count - done - units : done;
        if (!GuestCopyIn_nid_no_patch(chunk, source + offset, units * sizeof(char16_t)) ||
            !GuestCopyOut_nid_no_patch(destination + offset, chunk, units * sizeof(char16_t)))
            GuestFault_nid_no_patch(function);
        done += units;
    }
}

void StoreGuestUnits(char16_t* destination, const char16_t* units, std::size_t count, const char* function) {
    const auto to = reinterpret_cast<std::uintptr_t>(destination);
    if (count > (UINTPTR_MAX - to) / sizeof(char16_t)) GuestFault_nid_no_patch(function);
    for (std::size_t done = 0; done < count;) {
        const auto amount = (std::min)(count - done, GuestChunkUnits);
        if (!GuestCopyOut_nid_no_patch(destination + done, units + done, amount * sizeof(char16_t))) GuestFault_nid_no_patch(function);
        done += amount;
    }
}

} // namespace Icu

extern "C" {

char16_t* APS5_VABI u_memmove_nid_postfix(char16_t* destination, const char16_t* source, std::int32_t count) {
    if (count <= 0) return destination;
    if (!destination || !source) GuestFault_nid_no_patch(__func__);
    Icu::MoveGuestUnits(destination, source, static_cast<std::size_t>(count), __func__);
    return destination;
}

char16_t* APS5_VABI u_memset_nid_postfix(char16_t* destination, char16_t value, std::int32_t count) {
    if (count <= 0) return destination;
    if (!destination) GuestFault_nid_no_patch(__func__);
    const auto total = static_cast<std::size_t>(count);
    char16_t chunk[Icu::GuestChunkUnits];
    std::fill_n(chunk, (std::min)(total, Icu::GuestChunkUnits), value);
    for (std::size_t done = 0; done < total;) {
        const auto units = (std::min)(total - done, Icu::GuestChunkUnits);
        if (!GuestCopyOut_nid_no_patch(destination + done, chunk, units * sizeof(char16_t))) GuestFault_nid_no_patch(__func__);
        done += units;
    }
    return destination;
}

char16_t* APS5_VABI u_memchr_nid_postfix(const char16_t* text, char16_t value, std::int32_t count) {
    if (count <= 0) return nullptr;
    if (Surrogate(value)) return Find(text, count, &value, 1, false, __func__);
    Icu::GuestUnitReader units(text, __func__);
    return At(text, ScanFirst(units, value, count));
}

char16_t* APS5_VABI u_memrchr_nid_postfix(const char16_t* text, char16_t value, std::int32_t count) {
    if (count <= 0) return nullptr;
    if (Surrogate(value)) return Find(text, count, &value, 1, true, __func__);
    Icu::GuestUnitReader units(text, __func__);
    return At(text, ScanLast(units, value, count));
}

char16_t* APS5_VABI u_strchr_nid_postfix(const char16_t* text, char16_t value) {
    if (Surrogate(value)) return Find(text, -1, &value, 1, false, __func__);
    Icu::GuestUnitReader units(text, __func__);
    return At(text, ScanFirst(units, value, -1));
}

char16_t* APS5_VABI u_strrchr_nid_postfix(const char16_t* text, char16_t value) {
    if (Surrogate(value)) return Find(text, -1, &value, 1, true, __func__);
    Icu::GuestUnitReader units(text, __func__);
    return At(text, ScanLast(units, value, -1));
}

char16_t* APS5_VABI u_strFindFirst_nid_postfix(const char16_t* text, std::int32_t count, const char16_t* needle, std::int32_t needleCount) {
    return Find(text, count, needle, needleCount, false, __func__);
}

char16_t* APS5_VABI u_strFindLast_nid_postfix(const char16_t* text, std::int32_t count, const char16_t* needle, std::int32_t needleCount) {
    return Find(text, count, needle, needleCount, true, __func__);
}

std::int32_t APS5_VABI u_strcmpCodePointOrder_nid_postfix(const char16_t* first, const char16_t* second) {
    return Compare(first, second, -1, __func__);
}

std::int32_t APS5_VABI u_strncmpCodePointOrder_nid_postfix(const char16_t* first, const char16_t* second, std::int32_t count) {
    return Compare(first, second, count, __func__);
}

}
