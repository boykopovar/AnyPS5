// Derived from icu4c/source/common/uinvchar.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uinvchar.cpp
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2010, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/ucnv.h"
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>

namespace {

constexpr std::array<std::uint32_t, 4> InvariantChars{0xfffffbff, 0xffffffe5, 0x87fffffe, 0x87fffffe};
constexpr std::size_t PageBytes = 4096;

bool Invariant(char16_t unit) {
    return unit <= 0x7f && (InvariantChars[unit >> 5] & (1u << (unit & 0x1f))) != 0;
}

void CopyIn(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!ok) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
}

void CopyOut(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!ok) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
}

void RequireWritable(void* destination, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestWritable_nid_no_patch(destination, bytes);
    errno = savedErrno;
    if (!ok) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
}

std::string ReadEncodedText(const char* source, std::optional<std::size_t> count, const char* caller) {
    constexpr auto maxLength = static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max());
    const auto limit = count.value_or(maxLength);
    const auto base = reinterpret_cast<std::uintptr_t>(source);
    std::array<char, 4096> chunk;
    std::string input;
    while (input.size() < limit) {
        if (input.size() > std::numeric_limits<std::uintptr_t>::max() - base) NotImplemented_nid_no_patch(caller);
        const auto address = base + input.size();
        const auto bytes = std::min(limit - input.size(), chunk.size() - address % chunk.size());
        if (!GuestCopyIn_nid_no_patch(chunk.data(), reinterpret_cast<const void*>(address), bytes))
            NotImplemented_nid_no_patch(caller);
        const auto end = std::find(chunk.begin(), chunk.begin() + bytes, '\0');
        input.append(chunk.data(), static_cast<std::size_t>(end - chunk.begin()));
        if (end != chunk.begin() + bytes) return input;
    }
    if (!count) NotImplemented_nid_no_patch(caller);
    return input;
}

std::u16string DecodeDefault(const std::string& input, std::optional<std::size_t> count, const char* caller) {
    if (input.empty()) return std::u16string(1, 0);
    const auto capacity = count.value_or(0x0fffffff);
    std::int32_t acquiredStatus = U_ZERO_ERROR;
    std::unique_ptr<UConverter, decltype(&u_releaseDefaultConverter_nid_postfix)> converter(
        u_getDefaultConverter_nid_postfix(&acquiredStatus), u_releaseDefaultConverter_nid_postfix);
    if (!converter) return std::u16string(1, 0);

    ucnv_resetToUnicode(converter.get());
    UErrorCode status;
    std::u16string output;
    std::array<char16_t, 2048> chunk;
    const char* current = input.data();
    const char* end = current + input.size();
    do {
        status = U_ZERO_ERROR;
        auto* next = chunk.data();
        const auto available = std::min(chunk.size(), capacity - output.size());
        ucnv_toUnicode(converter.get(), &next, chunk.data() + available, &current, end, nullptr, true, &status);
        output.append(chunk.data(), static_cast<std::size_t>(next - chunk.data()));
    } while (status == U_BUFFER_OVERFLOW_ERROR && output.size() < capacity);
    if (!count && output.size() == capacity) NotImplemented_nid_no_patch(caller);
    if (output.size() < capacity) output.push_back(0);
    if (U_FAILURE(status) && status != U_BUFFER_OVERFLOW_ERROR) output.front() = 0;
    return output;
}

char16_t* CopyDecodedText(char16_t* destination, const char* source, std::optional<std::size_t> count, const char* caller) {
    const auto output = DecodeDefault(ReadEncodedText(source, count, caller), count, caller);
    if (!GuestCopyOut_nid_no_patch(destination, output.data(), output.size() * sizeof(char16_t)))
        NotImplemented_nid_no_patch(caller);
    return destination;
}

}

extern "C" {

void APS5_VABI u_charsToUChars_nid_postfix(const char* chars, char16_t* units, std::int32_t length) {
    if (length > 0 && (!chars || !units)) APS5_INVALID_ARG_EX;
    if (length <= 0) return;
    const auto total = static_cast<std::size_t>(length);
    RequireWritable(units, total * sizeof(char16_t), __func__);
    std::array<char, PageBytes> in;
    std::array<char16_t, PageBytes> out;
    for (std::size_t offset = 0; offset < total; offset += in.size()) {
        const auto count = std::min(in.size(), total - offset);
        CopyIn(in.data(), chars + offset, count, __func__);
        for (std::size_t index = 0; index < count; ++index) out[index] = static_cast<std::uint8_t>(in[index]);
        CopyOut(units + offset, out.data(), count * sizeof(char16_t), __func__);
    }
}

void APS5_VABI u_UCharsToChars_nid_postfix(const char16_t* units, char* chars, std::int32_t length) {
    if (length > 0 && (!units || !chars)) APS5_INVALID_ARG_EX;
    if (length <= 0) return;
    const auto total = static_cast<std::size_t>(length);
    RequireWritable(chars, total, __func__);
    std::array<char16_t, PageBytes> in;
    std::array<char, PageBytes> out;
    for (std::size_t offset = 0; offset < total; offset += in.size()) {
        const auto count = std::min(in.size(), total - offset);
        CopyIn(in.data(), units + offset, count * sizeof(char16_t), __func__);
        for (std::size_t index = 0; index < count; ++index) out[index] = Invariant(in[index]) ? static_cast<char>(in[index]) : 0;
        CopyOut(chars + offset, out.data(), count, __func__);
    }
}

char16_t* APS5_VABI u_uastrcpy_nid_postfix(char16_t* units, const char* chars) {
    if (!units || !chars) APS5_INVALID_ARG_EX;
    return CopyDecodedText(units, chars, std::nullopt, __func__);
}

char16_t* APS5_VABI u_uastrncpy_nid_postfix(char16_t* units, const char* chars, std::int32_t length) {
    if (length < 0) {
        if (!units) APS5_INVALID_ARG_EX;
        const char16_t terminator = 0;
        if (!GuestCopyOut_nid_no_patch(units, &terminator, sizeof(terminator))) NotImplemented_nid_no_patch(__func__);
        return units;
    }
    if (length > 0 && (!units || !chars)) APS5_INVALID_ARG_EX;
    if (length <= 0) return units;
    return CopyDecodedText(units, chars, static_cast<std::size_t>(length), __func__);
}

}
