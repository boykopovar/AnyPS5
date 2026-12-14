#pragma once
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
void APS5_VABI _ZN6icu_6817StringTrieBuilderC2Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6817StringTrieBuilderD0Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6817StringTrieBuilderD1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6817StringTrieBuilderD2Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6817StringTrieBuilder5buildE22UStringTrieBuildOptioniR10UErrorCode_nid_postfix(void*, std::int32_t, std::int32_t, std::int32_t*);
void APS5_VABI _ZN6icu_6817StringTrieBuilder20createCompactBuilderEiR10UErrorCode_nid_postfix(void*, std::int32_t, std::int32_t*);
void APS5_VABI _ZN6icu_6817StringTrieBuilder20deleteCompactBuilderEv_nid_postfix(void*);
std::int8_t APS5_VABI _ZN6icu_6817StringTrieBuilder10equalNodesEPKvS2__nid_postfix(const void*, const void*);
std::int32_t APS5_VABI _ZN6icu_6817StringTrieBuilder8hashNodeEPKv_nid_postfix(const void*);
void* APS5_VABI _ZN6icu_6817StringTrieBuilder17makeBranchSubNodeEiiiiR10UErrorCode_nid_postfix(void*, std::int32_t, std::int32_t, std::int32_t, std::int32_t,
                                                                                                 std::int32_t*);
void* APS5_VABI _ZN6icu_6817StringTrieBuilder8makeNodeEiiiR10UErrorCode_nid_postfix(void*, std::int32_t, std::int32_t, std::int32_t, std::int32_t*);
void* APS5_VABI _ZN6icu_6817StringTrieBuilder18registerFinalValueEiR10UErrorCode_nid_postfix(void*, std::int32_t, std::int32_t*);
void* APS5_VABI _ZN6icu_6817StringTrieBuilder12registerNodeEPNS0_4NodeER10UErrorCode_nid_postfix(void*, void*, std::int32_t*);
std::int32_t APS5_VABI _ZN6icu_6817StringTrieBuilder18writeBranchSubNodeEiiii_nid_postfix(void*, std::int32_t, std::int32_t, std::int32_t, std::int32_t);
std::int32_t APS5_VABI _ZN6icu_6817StringTrieBuilder9writeNodeEiii_nid_postfix(void*, std::int32_t, std::int32_t, std::int32_t);

void APS5_VABI _ZN6icu_6817UCharsTrieBuilderC1ER10UErrorCode_nid_postfix(void*, std::int32_t*);
void APS5_VABI _ZN6icu_6817UCharsTrieBuilderC2ER10UErrorCode_nid_postfix(void*, std::int32_t*);
void APS5_VABI _ZN6icu_6817UCharsTrieBuilderD0Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6817UCharsTrieBuilderD1Ev_nid_postfix(void*);
void APS5_VABI _ZN6icu_6817UCharsTrieBuilderD2Ev_nid_postfix(void*);
void* APS5_VABI _ZN6icu_6817UCharsTrieBuilder3addERKNS_13UnicodeStringEiR10UErrorCode_nid_postfix(void*, const void*, std::int32_t, std::int32_t*);
void* APS5_VABI _ZN6icu_6817UCharsTrieBuilder5buildE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(void*, std::int32_t, std::int32_t*);
void APS5_VABI _ZN6icu_6817UCharsTrieBuilder11buildUCharsE22UStringTrieBuildOptionR10UErrorCode_nid_postfix(void*, std::int32_t, std::int32_t*);
void* APS5_VABI _ZN6icu_6817UCharsTrieBuilder18buildUnicodeStringE22UStringTrieBuildOptionRNS_13UnicodeStringER10UErrorCode_nid_postfix(void*, std::int32_t, void*, std::int32_t*);
std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder17countElementUnitsEiii_nid_postfix(const void*, std::int32_t, std::int32_t, std::int32_t);
void* APS5_VABI _ZNK6icu_6817UCharsTrieBuilder21createLinearMatchNodeEiiiPNS_17StringTrieBuilder4NodeE_nid_postfix(const void*, std::int32_t, std::int32_t,
                                                                                                                     std::int32_t, void*);
std::int8_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder14ensureCapacityEi_nid_postfix(void*, std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder22getElementStringLengthEi_nid_postfix(const void*, std::int32_t);
char16_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder14getElementUnitEii_nid_postfix(const void*, std::int32_t, std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder15getElementValueEi_nid_postfix(const void*, std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder21getLimitOfLinearMatchEiii_nid_postfix(const void*, std::int32_t, std::int32_t, std::int32_t);
std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder31getMaxBranchLinearSubNodeLengthEv_nid_postfix(const void*);
std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder23getMaxLinearMatchLengthEv_nid_postfix(const void*);
std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder17getMinLinearMatchEv_nid_postfix(const void*);
std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder26indexOfElementWithNextUnitEiiDs_nid_postfix(const void*, std::int32_t, std::int32_t, char16_t);
std::int8_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder23matchNodesCanHaveValuesEv_nid_postfix(const void*);
std::int32_t APS5_VABI _ZNK6icu_6817UCharsTrieBuilder23skipElementsBySomeUnitsEiii_nid_postfix(const void*, std::int32_t, std::int32_t, std::int32_t);
std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder5writeEPKDsi_nid_postfix(void*, const char16_t*, std::int32_t);
std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder5writeEi_nid_postfix(void*, std::int32_t);
std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder12writeDeltaToEi_nid_postfix(void*, std::int32_t);
std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder17writeElementUnitsEiii_nid_postfix(void*, std::int32_t, std::int32_t, std::int32_t);
std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder18writeValueAndFinalEia_nid_postfix(void*, std::int32_t, std::int8_t);
std::int32_t APS5_VABI _ZN6icu_6817UCharsTrieBuilder17writeValueAndTypeEaii_nid_postfix(void*, std::int8_t, std::int32_t, std::int32_t);
}
