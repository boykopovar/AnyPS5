#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

constexpr std::size_t BreakIteratorSize = 328;
constexpr std::size_t RuleBasedBreakIteratorSize = 648;

}

extern "C" {

void APS5_VABI _ZN6icu_6813BreakIteratorC2Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6813BreakIteratorC2ERKS0__nid_postfix(void* self, const void* other);
void APS5_VABI _ZN6icu_6813BreakIteratorC2ERKNS_6LocaleES3__nid_postfix(void* self, const void* valid, const void* actual);
void APS5_VABI _ZN6icu_6813BreakIteratorD0Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6813BreakIteratorD1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6813BreakIteratorD2Ev_nid_postfix(void* self);
void* APS5_VABI _ZN6icu_6813BreakIteratoraSERKS0__nid_postfix(void* self, const void* other);
std::int32_t APS5_VABI _ZNK6icu_6813BreakIterator13getRuleStatusEv_nid_postfix(const void* self);
std::int32_t APS5_VABI _ZN6icu_6813BreakIterator16getRuleStatusVecEPiiR10UErrorCode_nid_postfix(void* self, std::int32_t* fillIn,
                                                                                               std::int32_t capacity,
                                                                                               std::int32_t* status);
const char* APS5_VABI _ZNK6icu_6813BreakIterator11getLocaleIDE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(const void* self,
                                                                                                          std::int32_t type,
                                                                                                          std::int32_t* status);

void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC2Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC1ERKS0__nid_postfix(void* self, const void* other);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC2ERKS0__nid_postfix(void* self, const void* other);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC1ERKNS_13UnicodeStringER11UParseErrorR10UErrorCode_nid_postfix(
    void* self, const void* rules, void* parseError, std::int32_t* status);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC2ERKNS_13UnicodeStringER11UParseErrorR10UErrorCode_nid_postfix(
    void* self, const void* rules, void* parseError, std::int32_t* status);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC1EPKhjR10UErrorCode_nid_postfix(void* self, const std::uint8_t* compiledRules,
                                                                                 std::uint32_t ruleLength, std::int32_t* status);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorC2EPKhjR10UErrorCode_nid_postfix(void* self, const std::uint8_t* compiledRules,
                                                                                 std::uint32_t ruleLength, std::int32_t* status);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorD0Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorD1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIteratorD2Ev_nid_postfix(void* self);
void* APS5_VABI _ZN6icu_6822RuleBasedBreakIteratoraSERKS0__nid_postfix(void* self, const void* other);
std::int8_t APS5_VABI _ZNK6icu_6822RuleBasedBreakIteratoreqERKNS_13BreakIteratorE_nid_postfix(const void* self, const void* other);
void* APS5_VABI _ZNK6icu_6822RuleBasedBreakIterator5cloneEv_nid_postfix(const void* self);
std::int32_t APS5_VABI _ZNK6icu_6822RuleBasedBreakIterator8hashCodeEv_nid_postfix(const void* self);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIterator7setTextERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text);
std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator5firstEv_nid_postfix(void* self);
std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator4lastEv_nid_postfix(void* self);
std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator8previousEv_nid_postfix(void* self);
std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator4nextEv_nid_postfix(void* self);
std::int32_t APS5_VABI _ZNK6icu_6822RuleBasedBreakIterator7currentEv_nid_postfix(const void* self);
std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator9followingEi_nid_postfix(void* self, std::int32_t offset);
std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator9precedingEi_nid_postfix(void* self, std::int32_t offset);
std::int8_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator10isBoundaryEi_nid_postfix(void* self, std::int32_t offset);
std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator4nextEi_nid_postfix(void* self, std::int32_t count);
std::int32_t APS5_VABI _ZNK6icu_6822RuleBasedBreakIterator13getRuleStatusEv_nid_postfix(const void* self);
std::int32_t APS5_VABI _ZN6icu_6822RuleBasedBreakIterator16getRuleStatusVecEPiiR10UErrorCode_nid_postfix(void* self, std::int32_t* fillIn,
                                                                                                        std::int32_t capacity,
                                                                                                        std::int32_t* status);
const void* APS5_VABI _ZNK6icu_6822RuleBasedBreakIterator17getDynamicClassIDEv_nid_postfix(const void* self);
void* APS5_VABI _ZN6icu_6822RuleBasedBreakIterator17createBufferCloneEPvRiR10UErrorCode_nid_postfix(void* self, void* stackBuffer,
                                                                                                    std::int32_t* bufferSize,
                                                                                                    std::int32_t* status);
const std::uint8_t* APS5_VABI _ZN6icu_6822RuleBasedBreakIterator14getBinaryRulesERj_nid_postfix(void* self, std::uint32_t* length);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIterator9dumpCacheEv_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6822RuleBasedBreakIterator10dumpTablesEv_nid_postfix(void* self);

}
