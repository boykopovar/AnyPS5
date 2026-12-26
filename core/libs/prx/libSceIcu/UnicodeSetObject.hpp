#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

struct USet;

namespace Icu {
const USet* UnicodeSetObject(const void* object);
void ApplyIntPropertyValue(void* object, std::int32_t property, std::int32_t value, std::int32_t& status);
}

extern "C" {

void APS5_VABI _ZN6icu_6811ReplaceableC2ERKS0__nid_postfix(void* self, const void*);
void APS5_VABI _ZN6icu_6811ReplaceableD0Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6811ReplaceableD1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6811ReplaceableD2Ev_nid_postfix(void*);
std::int8_t APS5_VABI _ZNK6icu_6811Replaceable11hasMetaDataEv_nid_postfix(const void*);
void* APS5_VABI _ZNK6icu_6811Replaceable5cloneEv_nid_postfix(const void*);
char16_t APS5_VABI _ZNK6icu_6811Replaceable6charAtEi_nid_postfix(const void* self, std::int32_t offset);
std::int32_t APS5_VABI _ZNK6icu_6811Replaceable8char32AtEi_nid_postfix(const void* self, std::int32_t offset);
void APS5_VABI _ZN6icu_6810UnicodeSetC1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6810UnicodeSetC2Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6810UnicodeSetC1Eii_nid_postfix(void*, std::int32_t, std::int32_t);
void APS5_VABI _ZN6icu_6810UnicodeSetC2Eii_nid_postfix(void*, std::int32_t, std::int32_t);
void APS5_VABI _ZN6icu_6810UnicodeSetC1ERKS0__nid_postfix(void*, const void*);
void APS5_VABI _ZN6icu_6810UnicodeSetC2ERKS0__nid_postfix(void*, const void*);
void APS5_VABI _ZN6icu_6810UnicodeSetC1ERKS0_a_nid_postfix(void*, const void*, std::int8_t);
void APS5_VABI _ZN6icu_6810UnicodeSetC2ERKS0_a_nid_postfix(void*, const void*, std::int8_t);
void APS5_VABI _ZN6icu_6810UnicodeSetC1EPKtiNS0_14ESerializationER10UErrorCode_nid_postfix(void*, const std::uint16_t*, std::int32_t, std::int32_t,
                                                                                           std::int32_t*);
void APS5_VABI _ZN6icu_6810UnicodeSetC2EPKtiNS0_14ESerializationER10UErrorCode_nid_postfix(void*, const std::uint16_t*, std::int32_t, std::int32_t,
                                                                                           std::int32_t*);
void APS5_VABI _ZN6icu_6810UnicodeSetD0Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6810UnicodeSetD1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6810UnicodeSetD2Ev_nid_postfix(void*);
void* APS5_VABI _ZN6icu_6810UnicodeSetaSERKS0__nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet8copyFromERKS0_a_nid_postfix(void*, const void*, std::int8_t);
void* APS5_VABI _ZNK6icu_6810UnicodeSet5cloneEv_nid_postfix(const void*);
void* APS5_VABI _ZNK6icu_6810UnicodeSet13cloneAsThawedEv_nid_postfix(const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet10createFromERKNS_13UnicodeStringE_nid_postfix(const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet13createFromAllERKNS_13UnicodeStringE_nid_postfix(const void*);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSeteqERKS0__nid_postfix(const void*, const void*);
std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet8hashCodeEv_nid_postfix(const void*);
std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet4sizeEv_nid_postfix(const void*);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet7isEmptyEv_nid_postfix(const void*);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet8containsEi_nid_postfix(const void*, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet8containsEii_nid_postfix(const void*, std::int32_t, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet8containsERKNS_13UnicodeStringE_nid_postfix(const void*, const void*);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet11containsAllERKS0__nid_postfix(const void*, const void*);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet11containsAllERKNS_13UnicodeStringE_nid_postfix(const void*, const void*);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet12containsNoneEii_nid_postfix(const void*, std::int32_t, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet12containsNoneERKS0__nid_postfix(const void*, const void*);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet12containsNoneERKNS_13UnicodeStringE_nid_postfix(const void*, const void*);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet17matchesIndexValueEh_nid_postfix(const void*, std::uint8_t);
void APS5_VABI _ZNK6icu_6810UnicodeSet13addMatchSetToERS0__nid_postfix(const void*, void*);
std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet7indexOfEi_nid_postfix(const void*, std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet6charAtEi_nid_postfix(const void*, std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet13getRangeCountEv_nid_postfix(const void*);
std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet13getRangeStartEi_nid_postfix(const void*, std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet11getRangeEndEi_nid_postfix(const void*, std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet13findCodePointEi_nid_postfix(const void*, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet10hasStringsEv_nid_postfix(const void*);
std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet11stringsSizeEv_nid_postfix(const void*);
std::int8_t APS5_VABI _ZNK6icu_6810UnicodeSet15stringsContainsERKNS_13UnicodeStringE_nid_postfix(const void*, const void*);
std::int32_t APS5_VABI _ZNK6icu_6810UnicodeSet9serializeEPtiR10UErrorCode_nid_postfix(const void*, std::uint16_t*, std::int32_t, std::int32_t*);
std::int32_t APS5_VABI _ZN6icu_6810UnicodeSet11getSingleCPERKNS_13UnicodeStringE_nid_postfix(const void*);
std::int32_t APS5_VABI _ZN6icu_6810UnicodeSet12nextCapacityEi_nid_postfix(std::int32_t);
std::int8_t APS5_VABI _ZN6icu_6810UnicodeSet16resemblesPatternERKNS_13UnicodeStringEi_nid_postfix(const void*, std::int32_t);
std::int8_t APS5_VABI _ZN6icu_6810UnicodeSet24resemblesPropertyPatternERKNS_13UnicodeStringEi_nid_postfix(const void*, std::int32_t);
void* APS5_VABI _ZN6icu_6810UnicodeSet3setEii_nid_postfix(void*, std::int32_t, std::int32_t);
void* APS5_VABI _ZN6icu_6810UnicodeSet3addEi_nid_postfix(void*, std::int32_t);
void* APS5_VABI _ZN6icu_6810UnicodeSet3addEii_nid_postfix(void*, std::int32_t, std::int32_t);
void* APS5_VABI _ZN6icu_6810UnicodeSet3addERKNS_13UnicodeStringE_nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet6retainEi_nid_postfix(void*, std::int32_t);
void* APS5_VABI _ZN6icu_6810UnicodeSet6retainEii_nid_postfix(void*, std::int32_t, std::int32_t);
void* APS5_VABI _ZN6icu_6810UnicodeSet6removeEi_nid_postfix(void*, std::int32_t);
void* APS5_VABI _ZN6icu_6810UnicodeSet6removeEii_nid_postfix(void*, std::int32_t, std::int32_t);
void* APS5_VABI _ZN6icu_6810UnicodeSet6removeERKNS_13UnicodeStringE_nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet10complementEv_nid_postfix(void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet10complementEi_nid_postfix(void*, std::int32_t);
void* APS5_VABI _ZN6icu_6810UnicodeSet10complementEii_nid_postfix(void*, std::int32_t, std::int32_t);
void* APS5_VABI _ZN6icu_6810UnicodeSet10complementERKNS_13UnicodeStringE_nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet6addAllERKS0__nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet9retainAllERKS0__nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet9removeAllERKS0__nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet13complementAllERKS0__nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet6addAllERKNS_13UnicodeStringE_nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet9retainAllERKNS_13UnicodeStringE_nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet9removeAllERKNS_13UnicodeStringE_nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet13complementAllERKNS_13UnicodeStringE_nid_postfix(void*, const void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet16removeAllStringsEv_nid_postfix(void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet5clearEv_nid_postfix(void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet7compactEv_nid_postfix(void*);
void* APS5_VABI _ZN6icu_6810UnicodeSet6freezeEv_nid_postfix(void*);
void APS5_VABI _ZN6icu_6810UnicodeSet10setToBogusEv_nid_postfix(void*);

void APS5_VABI _ZN6icu_6818UnicodeSetIteratorC1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6818UnicodeSetIteratorC2Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6818UnicodeSetIteratorC1ERKNS_10UnicodeSetE_nid_postfix(void*, const void*);
void APS5_VABI _ZN6icu_6818UnicodeSetIteratorC2ERKNS_10UnicodeSetE_nid_postfix(void*, const void*);
void APS5_VABI _ZN6icu_6818UnicodeSetIteratorD0Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6818UnicodeSetIteratorD1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6818UnicodeSetIteratorD2Ev_nid_postfix(void*);
std::int8_t APS5_VABI _ZN6icu_6818UnicodeSetIterator4nextEv_nid_postfix(void*);
std::int8_t APS5_VABI _ZN6icu_6818UnicodeSetIterator9nextRangeEv_nid_postfix(void*);
void APS5_VABI _ZN6icu_6818UnicodeSetIterator5resetEv_nid_postfix(void*);
void APS5_VABI _ZN6icu_6818UnicodeSetIterator5resetERKNS_10UnicodeSetE_nid_postfix(void*, const void*);
void APS5_VABI _ZN6icu_6818UnicodeSetIterator9loadRangeEi_nid_postfix(void*, std::int32_t);
const void* APS5_VABI _ZN6icu_6818UnicodeSetIterator16getStaticClassIDEv_nid_postfix();
const void* APS5_VABI _ZNK6icu_6818UnicodeSetIterator17getDynamicClassIDEv_nid_postfix(const void*);

void APS5_VABI _ZN6icu_6814UnicodeFunctorD0Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6814UnicodeFunctorD1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6814UnicodeFunctorD2Ev_nid_postfix(void*);
void* APS5_VABI _ZNK6icu_6814UnicodeFunctor9toMatcherEv_nid_postfix(const void*);
void* APS5_VABI _ZNK6icu_6814UnicodeFunctor10toReplacerEv_nid_postfix(const void*);
void APS5_VABI _ZN6icu_6813UnicodeFilterD0Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6813UnicodeFilterD1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6813UnicodeFilterD2Ev_nid_postfix(void*);
void* APS5_VABI _ZNK6icu_6813UnicodeFilter9toMatcherEv_nid_postfix(const void*);
void APS5_VABI _ZN6icu_6813UnicodeFilter7setDataEPKNS_23TransliterationRuleDataE_nid_postfix(void*, const void*);
void APS5_VABI _ZN6icu_6814UnicodeMatcherD0Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6814UnicodeMatcherD1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6814UnicodeMatcherD2Ev_nid_postfix(void*);
void APS5_VABI _ZThn8_N6icu_6810UnicodeSetD0Ev_nid_postfix(void*);
void APS5_VABI _ZThn8_N6icu_6810UnicodeSetD1Ev_nid_postfix(void*);
std::int8_t APS5_VABI _ZThn8_NK6icu_6810UnicodeSet17matchesIndexValueEh_nid_postfix(const void*, std::uint8_t);
void APS5_VABI _ZThn8_NK6icu_6810UnicodeSet13addMatchSetToERS0__nid_postfix(const void*, void*);
void APS5_VABI _ZThn8_N6icu_6813UnicodeFilterD0Ev_nid_postfix(void*);
void APS5_VABI _ZThn8_N6icu_6813UnicodeFilterD1Ev_nid_postfix(void*);
std::int32_t APS5_VABI _ZN6icu_6810UnicodeSet7matchesERKNS_11ReplaceableERiia_nid_postfix(void*, const void*, std::int32_t*, std::int32_t, std::int8_t);
std::int32_t APS5_VABI _ZN6icu_6810UnicodeSet9matchRestERKNS_11ReplaceableEiiRKNS_13UnicodeStringE_nid_postfix(const void*, std::int32_t, std::int32_t, const void*);
std::int32_t APS5_VABI _ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(void*, const void*, std::int32_t*, std::int32_t, std::int8_t);
std::int32_t APS5_VABI _ZThn8_N6icu_6810UnicodeSet7matchesERKNS_11ReplaceableERiia_nid_postfix(void*, const void*, std::int32_t*, std::int32_t, std::int8_t);
std::int32_t APS5_VABI _ZThn8_N6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(void*, const void*, std::int32_t*, std::int32_t, std::int8_t);
void APS5_VABI _ZN6icu_6810UnicodeSet3addEPKiia_nid_postfix(void*, const std::int32_t*, std::int32_t, std::int8_t);
void APS5_VABI _ZN6icu_6810UnicodeSet6retainEPKiia_nid_postfix(void*, const std::int32_t*, std::int32_t, std::int8_t);
void APS5_VABI _ZN6icu_6810UnicodeSet11exclusiveOrEPKiia_nid_postfix(void*, const std::int32_t*, std::int32_t, std::int8_t);
void APS5_VABI _ZN6icu_6810UnicodeSet11applyFilterEPFaiPvES1_PKS0_R10UErrorCode_nid_postfix(void*, std::int8_t (APS5_VABI*)(std::int32_t, void*), void*,
                                                                                         const void*, std::int32_t*);
}
