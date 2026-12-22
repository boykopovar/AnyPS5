// Derived from icu4c/source/common/unicode/bytestrie.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/bytestrie.h
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2010-2012, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/BytesTrieObject.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include <cstddef>
#include <cstdint>

static_assert(offsetof(Icu::BytesTrieObject, ownedArray) == 0);
static_assert(offsetof(Icu::BytesTrieObject, bytes) == 8);
static_assert(offsetof(Icu::BytesTrieObject, pos) == 16);
static_assert(offsetof(Icu::BytesTrieObject, remainingMatchLength) == 24);
static_assert(sizeof(Icu::BytesTrieObject) == 32);

namespace {

constexpr std::int32_t MinTwoByteValueLead = 0x51;
constexpr std::int32_t MinThreeByteValueLead = 0x6c;
constexpr std::int32_t FourByteValueLead = 0x7e;
constexpr std::int32_t MinTwoByteDeltaLead = 0xc0;
constexpr std::int32_t MinThreeByteDeltaLead = 0xf0;
constexpr std::int32_t FourByteDeltaLead = 0xfe;
constexpr std::int32_t State64RemainingShift = 59;
constexpr std::uint64_t State64PosMask = (std::uint64_t{1} << State64RemainingShift) - 1;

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

}

extern "C" {

void APS5_VABI _ZN6icu_689BytesTrieC1EPKv_nid_postfix(Icu::BytesTrieObject* self, const void* trieBytes) {
    Store(self, {nullptr, static_cast<const std::uint8_t*>(trieBytes), static_cast<const std::uint8_t*>(trieBytes), -1}, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrieC2EPvPKv_nid_postfix(Icu::BytesTrieObject* self, void* adoptBytes, const void* trieBytes) {
    Store(self, {static_cast<std::uint8_t*>(adoptBytes), static_cast<const std::uint8_t*>(trieBytes), static_cast<const std::uint8_t*>(trieBytes), -1}, __func__);
}

void APS5_VABI _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(Icu::BytesTrieObject* self, const Icu::BytesTrieObject* other) {
    Icu::BytesTrieObject copy = Load(other, __func__);
    copy.ownedArray = nullptr;
    Store(self, copy, __func__);
}

std::uint64_t APS5_VABI _ZNK6icu_689BytesTrie10getState64Ev_nid_postfix(const Icu::BytesTrieObject* self) {
    const Icu::BytesTrieObject trie = Load(self, __func__);
    return (static_cast<std::uint64_t>(trie.remainingMatchLength + 2) << State64RemainingShift) |
           (reinterpret_cast<std::uintptr_t>(trie.pos) - reinterpret_cast<std::uintptr_t>(trie.bytes));
}

Icu::BytesTrieObject* APS5_VABI _ZN6icu_689BytesTrie14resetToState64Em_nid_postfix(Icu::BytesTrieObject* self, std::uint64_t state) {
    Icu::BytesTrieObject trie = Load(self, __func__);
    trie.remainingMatchLength = static_cast<std::int32_t>(state >> State64RemainingShift) - 2;
    trie.pos = trie.bytes + (state & State64PosMask);
    Store(self, trie, __func__);
    return self;
}

void APS5_VABI _ZN6icu_689BytesTrie4stopEv_nid_postfix(Icu::BytesTrieObject* self) {
    Store<const std::uint8_t*>(&self->pos, nullptr, __func__);
}

const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipValueEPKhi_nid_postfix(const std::uint8_t* pos, std::int32_t leadByte) {
    if (leadByte < MinTwoByteValueLead << 1) return pos;
    if (leadByte < MinThreeByteValueLead << 1) return pos + 1;
    if (leadByte < FourByteValueLead << 1) return pos + 2;
    return pos + 3 + ((leadByte >> 1) & 1);
}

const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipDeltaEPKh_nid_postfix(const std::uint8_t* pos) {
    const std::int32_t delta = Load(pos++, __func__);
    if (delta < MinTwoByteDeltaLead) return pos;
    if (delta < MinThreeByteDeltaLead) return pos + 1;
    if (delta < FourByteDeltaLead) return pos + 2;
    return pos + 3 + (delta & 1);
}

}
