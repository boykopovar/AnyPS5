// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
// Copyright (C) 2009-2013, International Business Machines
// Corporation and others. All Rights Reserved.
//
// Copyright 2004 and onwards Google Inc.
//
// Author: wilsonh@google.com (Wilson Hsieh)
//
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/stringpiece.cpp

#include "prx/libSceIcu/include/StringPiece.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {

class GuestChars {
public:
    GuestChars(const char* data, const char* caller) : base(reinterpret_cast<std::uintptr_t>(data)), name(caller) {}

    char At(std::int64_t index) {
        const auto address = base + static_cast<std::uintptr_t>(index);
        const auto page = address & ~(PageBytes - 1);
        if (!loaded || page != start) {
            if (!GuestCopyIn_nid_no_patch(bytes.data(), reinterpret_cast<const void*>(page), PageBytes)) GuestFault_nid_no_patch(name);
            start = page;
            loaded = true;
        }
        return bytes[address - page];
    }

private:
    static constexpr std::uintptr_t PageBytes = 4096;
    std::uintptr_t base;
    const char* name;
    std::array<char, PageBytes> bytes{};
    std::uintptr_t start = 0;
    bool loaded = false;
};

template <typename T>
T ReadField(const Icu::StringPiece* self, std::size_t offset, const char* caller) {
    const auto base = reinterpret_cast<std::uintptr_t>(self);
    if (!self || offset > UINTPTR_MAX - base) GuestFault_nid_no_patch(caller);
    T value{};
    if (!GuestCopyIn_nid_no_patch(&value, reinterpret_cast<const void*>(base + offset), sizeof(value))) GuestFault_nid_no_patch(caller);
    return value;
}

constexpr auto PieceFields = offsetof(Icu::StringPiece, length) + sizeof(Icu::StringPiece::length);

void StorePiece(Icu::StringPiece* self, Icu::StringPiece value, const char* caller) {
    if (!GuestCopyOut_nid_no_patch(self, &value, PieceFields)) GuestFault_nid_no_patch(caller);
}

void SetText(Icu::StringPiece* self, const char* text, const char* caller) {
    std::int64_t length = 0;
    if (text) {
        GuestChars bytes(text, caller);
        while (bytes.At(length) != 0) ++length;
    }
    StorePiece(self, {text, static_cast<std::int32_t>(length)}, caller);
}

void SetSlice(Icu::StringPiece* self, const Icu::StringPiece* source, std::int32_t position, std::int32_t length, const char* caller) {
    Icu::StringPiece value{};
    if (!GuestCopyIn_nid_no_patch(&value, source, PieceFields)) GuestFault_nid_no_patch(caller);
    StorePiece(self, value.Substr_nid_no_patch(position, length), caller);
}

}

extern "C" {

void APS5_VABI _ZN6icu_6811StringPieceC1EPKc_nid_postfix(Icu::StringPiece* self, const char* text) {
    SetText(self, text, __func__);
}

void APS5_VABI _ZN6icu_6811StringPieceC2EPKc_nid_postfix(Icu::StringPiece* self, const char* text) {
    SetText(self, text, __func__);
}

void APS5_VABI _ZN6icu_6811StringPiece3setEPKc_nid_postfix(Icu::StringPiece* self, const char* text) {
    SetText(self, text, __func__);
}

void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* source, std::int32_t position) {
    SetSlice(self, source, position, INT32_MAX, __func__);
}

void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* source, std::int32_t position) {
    SetSlice(self, source, position, INT32_MAX, __func__);
}

void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* source, std::int32_t position, std::int32_t length) {
    SetSlice(self, source, position, length, __func__);
}

void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* source, std::int32_t position, std::int32_t length) {
    SetSlice(self, source, position, length, __func__);
}

std::int32_t APS5_VABI _ZN6icu_6811StringPiece7compareES0__nid_postfix(Icu::StringPiece* self, Icu::StringPiece other) {
    const auto length = ReadField<std::int32_t>(self, offsetof(Icu::StringPiece, length), __func__);
    if (length <= 0) return other.length > 0 ? -1 : 0;
    if (other.length == 0) return 1;
    GuestChars left(ReadField<const char*>(self, offsetof(Icu::StringPiece, data), __func__), __func__);
    GuestChars right(other.data, __func__);
    for (std::int32_t i = 0; i < length; ++i) {
        if (i == other.length) return 1;
        const auto a = static_cast<std::int8_t>(left.At(i));
        const auto b = static_cast<std::int8_t>(right.At(i));
        if (a != b) return a < b ? -1 : 1;
    }
    return length < other.length ? -1 : 0;
}

}

extern "C" std::int32_t APS5_VABI _ZN6icu_6811StringPiece4findES0_i_nid_postfix(Icu::StringPiece* self, Icu::StringPiece needle,
                                                                                std::int32_t offset) {
    const auto length = ReadField<std::int32_t>(self, offsetof(Icu::StringPiece, length), __func__);
    if (length == 0 && needle.length == 0) return 0;
    if (offset >= length) return -1;
    if (needle.length <= 0) return offset;
    GuestChars text(ReadField<const char*>(self, offsetof(Icu::StringPiece, data), __func__), __func__);
    GuestChars pattern(needle.data, __func__);
    for (std::int64_t position = offset; position < length; ++position) {
        std::int64_t matched = 0;
        while (matched < needle.length && text.At(position + matched) == pattern.At(matched)) ++matched;
        if (matched == needle.length) return static_cast<std::int32_t>(position);
    }
    return -1;
}

namespace {

void Read(void* output, const void* input, std::size_t count) {
    if (!GuestCopyIn_nid_no_patch(output, input, count)) throw std::invalid_argument("ICU StringPiece: unreadable input");
}

void ReadBytes(void* output, const char* data, std::size_t offset, std::size_t count) {
    const auto base = reinterpret_cast<std::uintptr_t>(data);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - base) throw std::invalid_argument("ICU StringPiece: address overflow");
    Read(output, reinterpret_cast<const void*>(base + offset), count);
}

}

extern "C" std::int8_t APS5_VABI _ZN6icu_68eqERKNS_11StringPieceES2__nid_postfix(const Icu::StringPiece* left, const Icu::StringPiece* right) {
    Icu::StringPiece a{}, b{};
    constexpr auto fields = offsetof(Icu::StringPiece, length) + sizeof(a.length);
    Read(&a, left, fields);
    Read(&b, right, fields);
    if (a.length != b.length) return 0;
    if (a.length == 0) return 1;
    if (a.length < 0) throw std::invalid_argument("ICU StringPiece: negative length");

    const auto last = static_cast<std::size_t>(a.length - 1);
    char lastA, lastB;
    ReadBytes(&lastA, a.data, last, 1);
    ReadBytes(&lastB, b.data, last, 1);
    if (lastA != lastB) return 0;
    std::array<char, 1024> first, second;
    for (std::size_t offset = 0; offset < last;) {
        const auto count = std::min(first.size(), last - offset);
        ReadBytes(first.data(), a.data, offset, count);
        ReadBytes(second.data(), b.data, offset, count);
        if (std::memcmp(first.data(), second.data(), count) != 0) return 0;
        offset += count;
    }
    return 1;
}
