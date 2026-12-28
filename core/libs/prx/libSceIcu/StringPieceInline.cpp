// Derived from icu4c/source/common/unicode/stringpiece.h and stringpiece.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/stringpiece.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/stringpiece.cpp
//
// The upstream stringpiece.h notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2009-2013, International Business Machines
//   Corporation and others. All Rights Reserved.
//
//   Copyright 2001 and onwards Google Inc.
//   Author: Sanjay Ghemawat
//
// The upstream stringpiece.cpp notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2009-2013, International Business Machines
//   Corporation and others. All Rights Reserved.
//
//   Copyright 2004 and onwards Google Inc.
//
//   Author: wilsonh@google.com (Wilson Hsieh)

#include "prx/libSceIcu/include/StringPieceInline.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cstring>
#include <limits>
#include <stdexcept>

namespace {

constexpr auto Fields = offsetof(Icu::StringPiece, length) + sizeof(Icu::StringPiece::length);
static_assert(Fields == 12);

Icu::StringPiece Load(const Icu::StringPiece* self) {
    Icu::StringPiece value{};
    if (!GuestCopyIn_nid_no_patch(&value, self, Fields)) throw std::invalid_argument("ICU StringPiece: unreadable input");
    return value;
}

void Store(Icu::StringPiece* self, const char* data, std::int32_t length) {
    const Icu::StringPiece value{data, length};
    if (!GuestCopyOut_nid_no_patch(self, &value, Fields)) throw std::invalid_argument("ICU StringPiece: unwritable output");
}

const char* Advance(const char* data, std::int32_t count) {
    return reinterpret_cast<const char*>(reinterpret_cast<std::uintptr_t>(data) + static_cast<std::uintptr_t>(static_cast<std::intptr_t>(count)));
}

constexpr std::size_t BlockBytes = 256;

struct Block {
    char bytes[BlockBytes];

    void Load(std::uintptr_t address, std::size_t count) {
        if (!GuestCopyIn_nid_no_patch(bytes, reinterpret_cast<const void*>(address), count)) throw std::invalid_argument("ICU StringPiece: unreadable text");
    }
};

std::size_t ReadableTogether(std::uintptr_t address) {
    constexpr std::uintptr_t pageBytes = 4096;
    return std::min(BlockBytes, static_cast<std::size_t>(pageBytes - address % pageBytes));
}

std::int32_t TextLength(const char* text) {
    if (!text) return 0;
    const auto start = reinterpret_cast<std::uintptr_t>(text);
    Block block;
    for (auto address = start;;) {
        const auto count = ReadableTogether(address);
        block.Load(address, count);
        if (const void* end = std::memchr(block.bytes, 0, count)) return static_cast<std::int32_t>(address - start + (static_cast<const char*>(end) - block.bytes));
        address += count;
    }
}

Icu::StringPiece Part(const Icu::StringPiece* self, std::int32_t position, std::int32_t length) {
    const auto value = Load(self);
    if (position < 0) {
        position = 0;
    } else if (position > value.length) {
        position = value.length;
    }
    if (length < 0) {
        length = 0;
    } else if (length > value.length - position) {
        length = value.length - position;
    }
    return {Advance(value.data, position), length};
}

void StorePart(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t position, std::int32_t length) {
    const auto part = Part(other, position, length);
    Store(self, part.data, part.length);
}

}

extern "C" {

void APS5_VABI _ZN6icu_6811StringPieceC1Ev_nid_postfix(Icu::StringPiece* self) {
    Store(self, nullptr, 0);
}

void APS5_VABI _ZN6icu_6811StringPieceC2Ev_nid_postfix(Icu::StringPiece* self) {
    Store(self, nullptr, 0);
}

void APS5_VABI _ZN6icu_6811StringPieceC1EPKci_nid_postfix(Icu::StringPiece* self, const char* data, std::int32_t length) {
    Store(self, data, length);
}

void APS5_VABI _ZN6icu_6811StringPieceC2EPKci_nid_postfix(Icu::StringPiece* self, const char* data, std::int32_t length) {
    Store(self, data, length);
}

void APS5_VABI _ZN6icu_6811StringPieceC1EDn_nid_postfix(Icu::StringPiece* self, std::nullptr_t) {
    Store(self, nullptr, 0);
}

void APS5_VABI _ZN6icu_6811StringPieceC2EDn_nid_postfix(Icu::StringPiece* self, std::nullptr_t) {
    Store(self, nullptr, 0);
}

void APS5_VABI _ZN6icu_6811StringPiece5clearEv_nid_postfix(Icu::StringPiece* self) {
    Store(self, nullptr, 0);
}

const char* APS5_VABI _ZNK6icu_6811StringPiece4dataEv_nid_postfix(const Icu::StringPiece* self) {
    return Load(self).data;
}

std::int32_t APS5_VABI _ZNK6icu_6811StringPiece6lengthEv_nid_postfix(const Icu::StringPiece* self) {
    return Load(self).length;
}

std::int32_t APS5_VABI _ZNK6icu_6811StringPiece4sizeEv_nid_postfix(const Icu::StringPiece* self) {
    return Load(self).length;
}

void APS5_VABI _ZN6icu_6811StringPiece13remove_prefixEi_nid_postfix(Icu::StringPiece* self, std::int32_t count) {
    if (count < 0) return;
    const auto value = Load(self);
    if (count > value.length) count = value.length;
    Store(self, Advance(value.data, count), value.length - count);
}

void APS5_VABI _ZN6icu_6811StringPiece3setEPKci_nid_postfix(Icu::StringPiece* self, const char* data, std::int32_t length) {
    Store(self, data, length);
}

Icu::StringPiece APS5_VABI _ZNK6icu_6811StringPiece6substrEii_nid_postfix(const Icu::StringPiece* self, std::int32_t position, std::int32_t length) {
    return Part(self, position, length);
}

void APS5_VABI _ZN6icu_6811StringPieceC1EPKc_nid_postfix(Icu::StringPiece* self, const char* text) {
    Store(self, text, TextLength(text));
}

void APS5_VABI _ZN6icu_6811StringPieceC2EPKc_nid_postfix(Icu::StringPiece* self, const char* text) {
    Store(self, text, TextLength(text));
}

void APS5_VABI _ZN6icu_6811StringPiece3setEPKc_nid_postfix(Icu::StringPiece* self, const char* text) {
    Store(self, text, TextLength(text));
}

void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t position) {
    StorePart(self, other, position, std::numeric_limits<std::int32_t>::max());
}

void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_i_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t position) {
    StorePart(self, other, position, std::numeric_limits<std::int32_t>::max());
}

void APS5_VABI _ZN6icu_6811StringPieceC1ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t position, std::int32_t length) {
    StorePart(self, other, position, length);
}

void APS5_VABI _ZN6icu_6811StringPieceC2ERKS0_ii_nid_postfix(Icu::StringPiece* self, const Icu::StringPiece* other, std::int32_t position, std::int32_t length) {
    StorePart(self, other, position, length);
}

std::int32_t APS5_VABI _ZN6icu_6811StringPiece7compareES0__nid_postfix(Icu::StringPiece* self, Icu::StringPiece other) {
    const auto value = Load(self);
    const auto left = reinterpret_cast<std::uintptr_t>(value.data);
    const auto right = reinterpret_cast<std::uintptr_t>(other.data);
    Block first;
    Block second;
    std::int32_t index = 0;
    while (index < value.length) {
        if (index == other.length) return 1;
        const auto offset = static_cast<std::uintptr_t>(index);
        auto count = std::min({ReadableTogether(left + offset), ReadableTogether(right + offset), static_cast<std::size_t>(value.length - index)});
        if (other.length > index) count = std::min(count, static_cast<std::size_t>(other.length - index));
        first.Load(left + offset, count);
        second.Load(right + offset, count);
        for (std::size_t at = 0; at < count; ++at) {
            const auto a = static_cast<signed char>(first.bytes[at]);
            const auto b = static_cast<signed char>(second.bytes[at]);
            if (a != b) return a < b ? -1 : 1;
        }
        index += static_cast<std::int32_t>(count);
    }
    return index < other.length ? -1 : 0;
}

}
