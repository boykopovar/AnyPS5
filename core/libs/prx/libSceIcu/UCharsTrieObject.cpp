// Derived from icu4c/source/common/unicode/ucharstrie.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/ucharstrie.h
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2010-2012, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/UCharsTrieObject.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include <cstddef>
#include <cstdint>

static_assert(offsetof(Icu::UCharsTrieObject, ownedArray) == 0);
static_assert(offsetof(Icu::UCharsTrieObject, uchars) == 8);
static_assert(offsetof(Icu::UCharsTrieObject, pos) == 16);
static_assert(offsetof(Icu::UCharsTrieObject, remainingMatchLength) == 24);
static_assert(sizeof(Icu::UCharsTrieObject) == 32);

namespace {

constexpr std::int32_t MinTwoUnitValueLead = 0x4000;
constexpr std::int32_t ThreeUnitValueLead = 0x7fff;
constexpr std::int32_t MinTwoUnitDeltaLead = 0xfc00;
constexpr std::int32_t ThreeUnitDeltaLead = 0xffff;
constexpr std::int32_t IntermediateValue = 3;
constexpr std::int32_t State64RemainingShift = 59;
constexpr std::uint64_t State64PosMask = (std::uint64_t{1} << State64RemainingShift) - 1;
constexpr std::size_t IteratorStringOffset = 40;

template<class TValue>
TValue Load(const TValue* source, const char* function) {
    TValue value;
    GuestCopyInOrThrow(&value, source, sizeof(value), function);
    return value;
}

template<class TValue>
void Store(TValue* destination, const TValue& value, const char* function) {
    GuestCopyOutOrThrow(destination, &value, sizeof(value), function);
}

std::int32_t Pair(const char16_t* pos, const char* function) {
    char16_t units[2];
    GuestCopyInOrThrow(units, pos, sizeof(units), function);
    return static_cast<std::int32_t>((static_cast<std::uint32_t>(units[0]) << 16) | units[1]);
}

void Copy(Icu::UCharsTrieObject* self, const Icu::UCharsTrieObject* other, const char* function) {
    Icu::UCharsTrieObject copy = Load(other, function);
    copy.ownedArray = nullptr;
    Store(self, copy, function);
}

}

extern "C" {

void APS5_VABI _ZN6icu_6810UCharsTrieC1ERKS0__nid_postfix(Icu::UCharsTrieObject* self, const Icu::UCharsTrieObject* other) {
    Copy(self, other, __func__);
}

void APS5_VABI _ZN6icu_6810UCharsTrieC2ERKS0__nid_postfix(Icu::UCharsTrieObject* self, const Icu::UCharsTrieObject* other) {
    Copy(self, other, __func__);
}

Icu::UCharsTrieObject* APS5_VABI _ZN6icu_6810UCharsTrie14resetToState64Em_nid_postfix(Icu::UCharsTrieObject* self, std::uint64_t state) {
    Icu::UCharsTrieObject trie = Load(self, __func__);
    trie.remainingMatchLength = static_cast<std::int32_t>(state >> State64RemainingShift) - 2;
    trie.pos = trie.uchars + (state & State64PosMask);
    Store(self, trie, __func__);
    return self;
}

void APS5_VABI _ZN6icu_6810UCharsTrie4stopEv_nid_postfix(Icu::UCharsTrieObject* self) {
    Store<const char16_t*>(&self->pos, nullptr, __func__);
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(const char16_t* pos, std::int32_t leadUnit) {
    if (leadUnit < MinTwoUnitValueLead) return leadUnit;
    if (leadUnit < ThreeUnitValueLead) return ((leadUnit - MinTwoUnitValueLead) << 16) | Load(pos, __func__);
    return Pair(pos, __func__);
}

const char16_t* APS5_VABI _ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(const char16_t* pos) {
    const std::int32_t delta = Load(pos++, __func__);
    if (delta < MinTwoUnitDeltaLead) return pos + delta;
    if (delta == ThreeUnitDeltaLead) return pos + 2 + Pair(pos, __func__);
    return pos + 1 + (((delta - MinTwoUnitDeltaLead) << 16) | Load(pos, __func__));
}

std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(std::int32_t node) {
    return IntermediateValue - (node >> 15);
}

const void* APS5_VABI _ZNK6icu_6810UCharsTrie8Iterator9getStringEv_nid_postfix(const void* self) {
    return static_cast<const std::uint8_t*>(self) + IteratorStringOffset;
}

}
