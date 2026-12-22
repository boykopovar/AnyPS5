#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

namespace Icu {

struct UCharsTrieObject {
    char16_t* ownedArray;
    const char16_t* uchars;
    const char16_t* pos;
    std::int32_t remainingMatchLength;
};

}

extern "C" {
void APS5_VABI _ZN6icu_6810UCharsTrieC1ERKS0__nid_postfix(Icu::UCharsTrieObject* self, const Icu::UCharsTrieObject* other);
void APS5_VABI _ZN6icu_6810UCharsTrieC2ERKS0__nid_postfix(Icu::UCharsTrieObject* self, const Icu::UCharsTrieObject* other);
Icu::UCharsTrieObject* APS5_VABI _ZN6icu_6810UCharsTrie14resetToState64Em_nid_postfix(Icu::UCharsTrieObject* self, std::uint64_t state);
void APS5_VABI _ZN6icu_6810UCharsTrie4stopEv_nid_postfix(Icu::UCharsTrieObject* self);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie9readValueEPKDsi_nid_postfix(const char16_t* pos, std::int32_t leadUnit);
const char16_t* APS5_VABI _ZN6icu_6810UCharsTrie11jumpByDeltaEPKDs_nid_postfix(const char16_t* pos);
std::int32_t APS5_VABI _ZN6icu_6810UCharsTrie11valueResultEi_nid_postfix(std::int32_t node);
const void* APS5_VABI _ZNK6icu_6810UCharsTrie8Iterator9getStringEv_nid_postfix(const void* self);
}
