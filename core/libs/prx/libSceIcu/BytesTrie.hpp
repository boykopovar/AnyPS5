#pragma once

#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libSceIcu/include/StringPiece.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

struct BytesTrie {
    void* ownedArray;
    const std::uint8_t* bytes;
    const std::uint8_t* position;
    std::int32_t remainingMatchLength;
};

static_assert(sizeof(BytesTrie) == 32 && offsetof(BytesTrie, remainingMatchLength) == 24);

struct BytesTrieIterator {
    const std::uint8_t* bytes;
    const std::uint8_t* position;
    const std::uint8_t* initialPosition;
    std::int32_t remainingMatchLength;
    std::int32_t initialRemainingMatchLength;
    void* string;
    std::int32_t maximumLength;
    std::int32_t value;
    void* stack;
};

static_assert(sizeof(BytesTrieIterator) == 56 && offsetof(BytesTrieIterator, stack) == 48);

} // namespace Icu

extern "C" {

void APS5_VABI _ZN6icu_689BytesTrieC1EPKv_nid_postfix(Icu::BytesTrie* self, const void* bytes);
void APS5_VABI _ZN6icu_689BytesTrieC2EPvPKv_nid_postfix(Icu::BytesTrie* self, void* adopted, const void* bytes);
void APS5_VABI _ZN6icu_689BytesTrieC2ERKS0__nid_postfix(Icu::BytesTrie* self, const Icu::BytesTrie* other);
void APS5_VABI _ZN6icu_689BytesTrieD1Ev_nid_postfix(Icu::BytesTrie* self);
void APS5_VABI _ZN6icu_689BytesTrieD2Ev_nid_postfix(Icu::BytesTrie* self);
std::uint64_t APS5_VABI _ZNK6icu_689BytesTrie10getState64Ev_nid_postfix(const Icu::BytesTrie* self);
Icu::BytesTrie* APS5_VABI _ZN6icu_689BytesTrie14resetToState64Em_nid_postfix(Icu::BytesTrie* self, std::uint64_t state);
std::int32_t APS5_VABI _ZNK6icu_689BytesTrie7currentEv_nid_postfix(const Icu::BytesTrie* self);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie5firstEi_nid_postfix(Icu::BytesTrie* self, std::int32_t byte);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie4nextEi_nid_postfix(Icu::BytesTrie* self, std::int32_t byte);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie4nextEPKci_nid_postfix(Icu::BytesTrie* self, const char* text, std::int32_t length);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie8nextImplEPKhi_nid_postfix(Icu::BytesTrie* self, const std::uint8_t* position, std::int32_t byte);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie10branchNextEPKhii_nid_postfix(Icu::BytesTrie* self, const std::uint8_t* position, std::int32_t length, std::int32_t byte);
void APS5_VABI _ZN6icu_689BytesTrie4stopEv_nid_postfix(Icu::BytesTrie* self);
std::int32_t APS5_VABI _ZN6icu_689BytesTrie9readValueEPKhi_nid_postfix(const std::uint8_t* position, std::int32_t lead);
const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipValueEPKhi_nid_postfix(const std::uint8_t* position, std::int32_t lead);
const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie11jumpByDeltaEPKh_nid_postfix(const std::uint8_t* position);
const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie9skipDeltaEPKh_nid_postfix(const std::uint8_t* position);
std::int8_t APS5_VABI _ZN6icu_689BytesTrie15findUniqueValueEPKhaRi_nid_postfix(const std::uint8_t* position, std::int8_t known, std::int32_t* value);
const std::uint8_t* APS5_VABI _ZN6icu_689BytesTrie25findUniqueValueFromBranchEPKhiaRi_nid_postfix(const std::uint8_t* position, std::int32_t length, std::int8_t known,
                                                                                                      std::int32_t* value);
std::int32_t APS5_VABI _ZNK6icu_689BytesTrie12getNextBytesERNS_8ByteSinkE_nid_postfix(const Icu::BytesTrie* self, Icu::LocaleByteSink* sink);
void APS5_VABI _ZN6icu_689BytesTrie18getNextBranchBytesEPKhiRNS_8ByteSinkE_nid_postfix(const std::uint8_t* position, std::int32_t length, Icu::LocaleByteSink* sink);
void APS5_VABI _ZN6icu_689BytesTrie6appendERNS_8ByteSinkEi_nid_postfix(Icu::LocaleByteSink* sink, std::int32_t byte);
Icu::BytesTrieIterator* APS5_VABI _ZN6icu_689BytesTrie8IteratoraSERKS1__nid_postfix(Icu::BytesTrieIterator* self, const Icu::BytesTrieIterator* other);

}
