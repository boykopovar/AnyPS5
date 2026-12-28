#pragma once

#include "prx/libSceIcu/include/Char16Ptr.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

struct Appendable;

struct UCharsTrie {
    char16_t* ownedArray;
    const char16_t* units;
    const char16_t* position;
    std::int32_t remainingMatchLength;
};

static_assert(sizeof(UCharsTrie) == 32 && offsetof(UCharsTrie, remainingMatchLength) == 24);

}

extern "C" {

void APS5_VABI _ZN6icu_6810UCharsTrieC1ERKS0__nid_postfix(Icu::UCharsTrie* self, const Icu::UCharsTrie* other);
void APS5_VABI _ZN6icu_6810UCharsTrieC2ERKS0__nid_postfix(Icu::UCharsTrie* self, const Icu::UCharsTrie* other);
void APS5_VABI _ZN6icu_6810UCharsTrieD1Ev_nid_postfix(Icu::UCharsTrie* self);
void APS5_VABI _ZN6icu_6810UCharsTrieD2Ev_nid_postfix(Icu::UCharsTrie* self);
Icu::UCharsTrie* APS5_VABI _ZN6icu_6810UCharsTrie14resetToState64Em_nid_postfix(Icu::UCharsTrie* self, std::uint64_t state);
std::int32_t APS5_VABI _ZNK6icu_6810UCharsTrie7currentEv_nid_postfix(const Icu::UCharsTrie* self);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie5firstEi_nid_postfix(Icu::UCharsTrie* self, std::int32_t unit);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie17firstForCodePointEi_nid_postfix(Icu::UCharsTrie* self, std::int32_t codePoint);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie4nextEi_nid_postfix(Icu::UCharsTrie* self, std::int32_t unit);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie16nextForCodePointEi_nid_postfix(Icu::UCharsTrie* self, std::int32_t codePoint);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie4nextENS_14ConstChar16PtrEi_nid_postfix(Icu::UCharsTrie* self, const Icu::ConstChar16Ptr* text, std::int32_t length);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie8nextImplEPKDsi_nid_postfix(Icu::UCharsTrie* self, const char16_t* position, std::int32_t unit);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie10branchNextEPKDsii_nid_postfix(Icu::UCharsTrie* self, const char16_t* position, std::int32_t length, std::int32_t unit);
void APS5_VABI _ZN6icu_6810UCharsTrie4stopEv_nid_postfix(Icu::UCharsTrie* self);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(const char16_t* position, std::int32_t lead);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(std::int32_t node);
const char16_t* APS5_VABI _ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(const char16_t* position);
std::int8_t APS5_VABI _ZN6icu_6810UCharsTrie15findUniqueValueEPKDsaRi_nid_postfix(const char16_t* position, std::int8_t known, std::int32_t* value);
const char16_t* APS5_VABI _ZN6icu_6810UCharsTrie25findUniqueValueFromBranchEPKDsiaRi_nid_postfix(const char16_t* position, std::int32_t length, std::int8_t known,
                                                                                                  std::int32_t* value);
std::int32_t APS5_VABI _ZNK6icu_6810UCharsTrie13getNextUCharsERNS_10AppendableE_nid_postfix(const Icu::UCharsTrie* self, Icu::Appendable* output);
void APS5_VABI _ZN6icu_6810UCharsTrie19getNextBranchUCharsEPKDsiRNS_10AppendableE_nid_postfix(const char16_t* position, std::int32_t length, Icu::Appendable* output);

}
