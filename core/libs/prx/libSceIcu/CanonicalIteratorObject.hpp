#pragma once
#include "prx/libSceIcu/HashtableObject.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
void APS5_VABI _ZN6icu_6813UnicodeStringD2Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6813UnicodeStringD1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6813UnicodeStringD0Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6817CanonicalIteratorC1ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(void* self, const void* source, std::int32_t* status);
void APS5_VABI _ZN6icu_6817CanonicalIteratorC2ERKNS_13UnicodeStringER10UErrorCode_nid_postfix(void* self, const void* source, std::int32_t* status);
void APS5_VABI _ZN6icu_6817CanonicalIteratorD2Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6817CanonicalIteratorD1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6817CanonicalIteratorD0Ev_nid_postfix(void* self);
void* APS5_VABI _ZNK6icu_6817CanonicalIterator17getDynamicClassIDEv_nid_postfix(const void* self);
void* APS5_VABI _ZN6icu_6817CanonicalIterator9getSourceEv_nid_postfix(void* output, void* self);
void APS5_VABI _ZN6icu_6817CanonicalIterator5resetEv_nid_postfix(void* self);
void* APS5_VABI _ZN6icu_6817CanonicalIterator4nextEv_nid_postfix(void* output, void* self);
void APS5_VABI _ZN6icu_6817CanonicalIterator9setSourceERKNS_13UnicodeStringER10UErrorCode_nid_postfix(void* self, const void* newSource, std::int32_t* status);
void APS5_VABI _ZN6icu_6817CanonicalIterator11cleanPiecesEv_nid_postfix(void* self);
void* APS5_VABI _ZN6icu_6817CanonicalIterator14getEquivalentsERKNS_13UnicodeStringERiR10UErrorCode_nid_postfix(void* self, const void* segment, std::int32_t* resultLength, std::int32_t* status);
UHashtableObject* APS5_VABI _ZN6icu_6817CanonicalIterator15getEquivalents2EPNS_9HashtableEPKDsiR10UErrorCode_nid_postfix(void* self, UHashtableObject* fillinResult, const char16_t* segment, std::int32_t segLen, std::int32_t* status);
UHashtableObject* APS5_VABI _ZN6icu_6817CanonicalIterator7extractEPNS_9HashtableEiPKDsiiR10UErrorCode_nid_postfix(void* self, UHashtableObject* fillinResult, std::int32_t comp, const char16_t* segment, std::int32_t segLen, std::int32_t segmentPos, std::int32_t* status);
void APS5_VABI _ZN6icu_6817CanonicalIterator7permuteERNS_13UnicodeStringEaPNS_9HashtableER10UErrorCode_nid_postfix(void* source, std::int8_t skipZeros, UHashtableObject* result, std::int32_t* status);
}
