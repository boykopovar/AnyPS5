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

#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/include/StringPiece.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {

using Piece = Icu::Abi::StringPiece;

template<typename TValue>
TValue& Require(TValue* value) {
    if (!value) throw std::invalid_argument("StringPiece: null pointer");
    return *value;
}

void Set(Piece* text, const char* source) {
    Require(text).pointer = source;
    text->length = source ? std::bit_cast<std::int32_t>(static_cast<std::uint32_t>(std::strlen(source))) : 0;
}

void Slice(Piece* text, const Piece* source, std::int32_t position, std::int32_t count, bool hasCount) {
    const auto length = Require(source).length;
    if (position < 0) position = 0;
    else if (position > length) position = length;
    if (!source->pointer && length != 0) throw std::invalid_argument("StringPiece: null slice buffer");
    if (hasCount) {
        if (count < 0) count = 0;
        else if (count > length - position) count = length - position;
    } else count = length - position;
    Require(text).pointer = source->pointer ? source->pointer + position : nullptr;
    text->length = count;
}

void Read(void* output, const void* input, std::size_t count) {
    if (!GuestCopyIn_nid_no_patch(output, input, count)) throw std::invalid_argument("ICU StringPiece: unreadable input");
}

void ReadBytes(void* output, const char* data, std::size_t offset, std::size_t count) {
    const auto base = reinterpret_cast<std::uintptr_t>(data);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - base) throw std::invalid_argument("ICU StringPiece: address overflow");
    Read(output, reinterpret_cast<const void*>(base + offset), count);
}

}

extern "C" {

void APS5_VABI _ZN6icu_6811StringPieceC1EPKc_nid_postfix(Piece* text, const char* source) {
    Set(text, source);
}

void APS5_VABI _ZN6icu_6811StringPieceC2EPKc_nid_postfix(Piece* text, const char* source) {
    Set(text, source);
}

void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_i_nid_postfix(Piece* text, const Piece* source, std::int32_t position) {
    Slice(text, source, position, 0, false);
}

void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_i_nid_postfix(Piece* text, const Piece* source, std::int32_t position) {
    Slice(text, source, position, 0, false);
}

void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_ii_nid_postfix(Piece* text, const Piece* source, std::int32_t position, std::int32_t count) {
    Slice(text, source, position, count, true);
}

void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_ii_nid_postfix(Piece* text, const Piece* source, std::int32_t position, std::int32_t count) {
    Slice(text, source, position, count, true);
}

void APS5_VABI _ZN6icu_6811StringPiece3setEPKc_nid_postfix(Piece* text, const char* source) {
    Set(text, source);
}

std::int32_t APS5_VABI _ZN6icu_6811StringPiece7compareES0__nid_postfix(const Piece* text, Piece other) {
    const auto length = Require(text).length;
    std::int32_t index = 0;
    for (; index < length; ++index) {
        if (index == other.length) return 1;
        if (!text->pointer || !other.pointer) throw std::invalid_argument("StringPiece: null comparison buffer");
        const auto first = static_cast<std::int8_t>(text->pointer[index]);
        const auto second = static_cast<std::int8_t>(other.pointer[index]);
        if (first != second) return first < second ? -1 : 1;
    }
    return index < other.length ? -1 : 0;
}

std::int8_t APS5_VABI _ZN6icu_68eqERKNS_11StringPieceES2__nid_postfix(const Icu::StringPiece* left, const Icu::StringPiece* right) {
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

}
