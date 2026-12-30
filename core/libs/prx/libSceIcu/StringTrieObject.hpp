#pragma once

#include "prx/libSceIcu/include/LegacyExports.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

struct GuestAppendable;

template<typename Unit>
struct StringTrieObject {
    void* owned;
    const Unit* units;
    const Unit* position;
    std::int32_t remaining;
};

struct BytesTrieIteratorObject {
    const std::uint8_t* units;
    const std::uint8_t* position;
    const std::uint8_t* initialPosition;
    std::int32_t remaining;
    std::int32_t initialRemaining;
    void* string;
    std::int32_t maxLength;
    std::int32_t value;
    void* stack;
};

struct UCharsTrieIteratorObject {
    const char16_t* units;
    const char16_t* position;
    const char16_t* initialPosition;
    std::int32_t remaining;
    std::int32_t initialRemaining;
    std::int8_t skipValue;
    alignas(8) std::byte string[64];
    std::int32_t maxLength;
    std::int32_t value;
    void* stack;
};

using BytesTrieObject = StringTrieObject<std::uint8_t>;
using UCharsTrieObject = StringTrieObject<char16_t>;

static_assert(offsetof(BytesTrieObject, units) == 8 && offsetof(BytesTrieObject, position) == 16 && offsetof(BytesTrieObject, remaining) == 24 && sizeof(BytesTrieObject) == 32);
static_assert(offsetof(UCharsTrieObject, units) == 8 && offsetof(UCharsTrieObject, position) == 16 && offsetof(UCharsTrieObject, remaining) == 24 && sizeof(UCharsTrieObject) == 32);
static_assert(offsetof(BytesTrieIteratorObject, string) == 32 && offsetof(BytesTrieIteratorObject, stack) == 48 && sizeof(BytesTrieIteratorObject) == 56);
static_assert(offsetof(UCharsTrieIteratorObject, string) == 40 && offsetof(UCharsTrieIteratorObject, stack) == 112 && sizeof(UCharsTrieIteratorObject) == 120);

}

extern "C" {

void APS5_VABI _ZN6icu_689BytesTrieC1EPKv_nid_postfix(Icu::BytesTrieObject* self, const void* units);
void APS5_VABI _ZN6icu_689BytesTrieC2EPvPKv_nid_postfix(Icu::BytesTrieObject* self, void* owned, const void* units);
void APS5_VABI _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(Icu::BytesTrieObject* self, const Icu::BytesTrieObject* other);
void APS5_VABI _ZN6icu_689BytesTrieD1Ev_nid_postfix(Icu::BytesTrieObject* self);
void APS5_VABI _ZN6icu_689BytesTrieD2Ev_nid_postfix(Icu::BytesTrieObject* self);
std::uint64_t APS5_VABI _ZNK6icu_689BytesTrie10getState64Ev_nid_postfix(const Icu::BytesTrieObject* self);
Icu::BytesTrieObject* APS5_VABI _ZN6icu_689BytesTrie14resetToState64Em_nid_postfix(Icu::BytesTrieObject* self, std::uint64_t state);
std::int32_t APS5_VABI _ZNK6icu_689BytesTrie7currentEv_nid_postfix(const Icu::BytesTrieObject* self);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie5firstEi_nid_postfix(Icu::BytesTrieObject* self, std::int32_t unit);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie4nextEi_nid_postfix(Icu::BytesTrieObject* self, std::int32_t unit);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie4nextEPKci_nid_postfix(Icu::BytesTrieObject* self, const char* text, std::int32_t length);
std::int32_t APS5_VABI _ZNK6icu_689BytesTrie12getNextBytesERNS_8ByteSinkE_nid_postfix(const Icu::BytesTrieObject* self, Icu::LocaleByteSink* sink);
void APS5_VABI _ZN6icu_689BytesTrie4stopEv_nid_postfix(Icu::BytesTrieObject* self);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie9readValueEPKhi_nid_postfix(const std::uint8_t* position, std::int32_t lead);
const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipValueEPKhi_nid_postfix(const std::uint8_t* position, std::int32_t lead);
const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie11jumpByDeltaEPKh_nid_postfix(const std::uint8_t* position);
const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipDeltaEPKh_nid_postfix(const std::uint8_t* position);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie10branchNextEPKhii_nid_postfix(Icu::BytesTrieObject* self, const std::uint8_t* position, std::int32_t length, std::int32_t unit);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie8nextImplEPKhi_nid_postfix(Icu::BytesTrieObject* self, const std::uint8_t* position, std::int32_t unit);
const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie25findUniqueValueFromBranchEPKhiaRi_nid_postfix(const std::uint8_t* position, std::int32_t length, std::int8_t haveUniqueValue, std::int32_t* uniqueValue);
std::int8_t APS5_VABI _ZN6icu_689BytesTrie15findUniqueValueEPKhaRi_nid_postfix(const std::uint8_t* position, std::int8_t haveUniqueValue, std::int32_t* uniqueValue);
void APS5_VABI _ZN6icu_689BytesTrie18getNextBranchBytesEPKhiRNS_8ByteSinkE_nid_postfix(const std::uint8_t* position, std::int32_t length, Icu::LocaleByteSink* sink);
void APS5_VABI _ZN6icu_689BytesTrie6appendERNS_8ByteSinkEi_nid_postfix(Icu::LocaleByteSink* sink, std::int32_t unit);
Icu::BytesTrieIteratorObject* APS5_VABI _ZN6icu_689BytesTrie8IteratoraSERKS1__nid_postfix(Icu::BytesTrieIteratorObject* self, const Icu::BytesTrieIteratorObject* other);

void APS5_VABI _ZN6icu_6810UCharsTrieC1ERKS0__nid_postfix(Icu::UCharsTrieObject* self, const Icu::UCharsTrieObject* other);
void APS5_VABI _ZN6icu_6810UCharsTrieC2ERKS0__nid_postfix(Icu::UCharsTrieObject* self, const Icu::UCharsTrieObject* other);
void APS5_VABI _ZN6icu_6810UCharsTrieD1Ev_nid_postfix(Icu::UCharsTrieObject* self);
void APS5_VABI _ZN6icu_6810UCharsTrieD2Ev_nid_postfix(Icu::UCharsTrieObject* self);
Icu::UCharsTrieObject* APS5_VABI _ZN6icu_6810UCharsTrie14resetToState64Em_nid_postfix(Icu::UCharsTrieObject* self, std::uint64_t state);
std::int32_t APS5_VABI _ZNK6icu_6810UCharsTrie7currentEv_nid_postfix(const Icu::UCharsTrieObject* self);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie5firstEi_nid_postfix(Icu::UCharsTrieObject* self, std::int32_t unit);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie17firstForCodePointEi_nid_postfix(Icu::UCharsTrieObject* self, std::int32_t codePoint);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie4nextEi_nid_postfix(Icu::UCharsTrieObject* self, std::int32_t unit);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie16nextForCodePointEi_nid_postfix(Icu::UCharsTrieObject* self, std::int32_t codePoint);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie4nextENS_14ConstChar16PtrEi_nid_postfix(Icu::UCharsTrieObject* self, const char16_t* const* text, std::int32_t length);
std::int32_t APS5_VABI _ZNK6icu_6810UCharsTrie13getNextUCharsERNS_10AppendableE_nid_postfix(const Icu::UCharsTrieObject* self, Icu::GuestAppendable* output);
void APS5_VABI _ZN6icu_6810UCharsTrie4stopEv_nid_postfix(Icu::UCharsTrieObject* self);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(const char16_t* position, std::int32_t lead);
const char16_t* APS5_VABI _ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(const char16_t* position);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(std::int32_t node);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie10branchNextEPKDsii_nid_postfix(Icu::UCharsTrieObject* self, const char16_t* position, std::int32_t length, std::int32_t unit);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie8nextImplEPKDsi_nid_postfix(Icu::UCharsTrieObject* self, const char16_t* position, std::int32_t unit);
const char16_t* APS5_VABI _ZN6icu_6810UCharsTrie25findUniqueValueFromBranchEPKDsiaRi_nid_postfix(const char16_t* position, std::int32_t length, std::int8_t haveUniqueValue, std::int32_t* uniqueValue);
std::int8_t APS5_VABI _ZN6icu_6810UCharsTrie15findUniqueValueEPKDsaRi_nid_postfix(const char16_t* position, std::int8_t haveUniqueValue, std::int32_t* uniqueValue);
void APS5_VABI _ZN6icu_6810UCharsTrie19getNextBranchUCharsEPKDsiRNS_10AppendableE_nid_postfix(const char16_t* position, std::int32_t length, Icu::GuestAppendable* output);
const void* APS5_VABI _ZNK6icu_6810UCharsTrie8Iterator9getStringEv_nid_postfix(const Icu::UCharsTrieIteratorObject* self);

}
