#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>
#include <optional>

struct UEnumeration;

extern "C" {
void APS5_VABI _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6817StringEnumerationD0Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6817StringEnumerationD1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6817StringEnumerationD2Ev_nid_postfix(void*);
void* APS5_VABI _ZNK6icu_6817StringEnumeration5cloneEv_nid_postfix(const void*);
const char* APS5_VABI _ZN6icu_6817StringEnumeration4nextEPiR10UErrorCode_nid_postfix(void*, std::int32_t*, std::int32_t*);
const char16_t* APS5_VABI _ZN6icu_6817StringEnumeration5unextEPiR10UErrorCode_nid_postfix(void*, std::int32_t*, std::int32_t*);
const void* APS5_VABI _ZN6icu_6817StringEnumeration5snextER10UErrorCode_nid_postfix(void*, std::int32_t*);
std::int8_t APS5_VABI _ZNK6icu_6817StringEnumerationeqERKS0__nid_postfix(const void*, const void*);
std::int8_t APS5_VABI _ZNK6icu_6817StringEnumerationneERKS0__nid_postfix(const void*, const void*);
void APS5_VABI _ZN6icu_6817StringEnumeration19ensureCharsCapacityEiR10UErrorCode_nid_postfix(void*, std::int32_t, std::int32_t*);
void* APS5_VABI _ZN6icu_6817StringEnumeration8setCharsEPKciR10UErrorCode_nid_postfix(void*, const char*, std::int32_t, std::int32_t*);

void APS5_VABI _ZN6icu_6818UStringEnumerationC1EP12UEnumeration_nid_postfix(void*, UEnumeration*);
void APS5_VABI _ZN6icu_6818UStringEnumerationC2EP12UEnumeration_nid_postfix(void*, UEnumeration*);
void APS5_VABI _ZN6icu_6818UStringEnumerationD0Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6818UStringEnumerationD1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6818UStringEnumerationD2Ev_nid_postfix(void*);
std::int32_t APS5_VABI _ZNK6icu_6818UStringEnumeration5countER10UErrorCode_nid_postfix(const void*, std::int32_t*);
const char* APS5_VABI _ZN6icu_6818UStringEnumeration4nextEPiR10UErrorCode_nid_postfix(void*, std::int32_t*, std::int32_t*);
const void* APS5_VABI _ZN6icu_6818UStringEnumeration5snextER10UErrorCode_nid_postfix(void*, std::int32_t*);
void APS5_VABI _ZN6icu_6818UStringEnumeration5resetER10UErrorCode_nid_postfix(void*, std::int32_t*);
const void* APS5_VABI _ZNK6icu_6818UStringEnumeration17getDynamicClassIDEv_nid_postfix(const void*);
const void* APS5_VABI _ZN6icu_6818UStringEnumeration16getStaticClassIDEv_nid_postfix();
void* APS5_VABI _ZN6icu_6818UStringEnumeration16fromUEnumerationEP12UEnumerationR10UErrorCode_nid_postfix(UEnumeration*, std::int32_t*);

UEnumeration* APS5_VABI uenum_openFromStringEnumeration_nid_postfix(void*, std::int32_t*);
}

namespace Icu {

const void* const* UnicodeStringVtable_nid_no_patch();
std::optional<std::int32_t> UnicodeStringReferences_nid_no_patch(const char16_t* array, std::int32_t delta);

}
