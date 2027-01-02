#pragma once
#include "prx/libSceIcu/HashTable.hpp"
#include <cstdint>

extern "C" {
void APS5_VABI _ZN6icu_689HashtableC1Ev_nid_postfix(UHashtableObject* self);
void APS5_VABI _ZN6icu_689HashtableC2Ev_nid_postfix(UHashtableObject* self);
void APS5_VABI _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(UHashtableObject* self, std::int32_t* status);
void APS5_VABI _ZN6icu_689HashtableC2ER10UErrorCode_nid_postfix(UHashtableObject* self, std::int32_t* status);
void APS5_VABI _ZN6icu_689HashtableC1EPFa8UElementS1_ES3_R10UErrorCode_nid_postfix(UHashtableObject* self, UKeyComparator keyComp, UValueComparator valueComp, std::int32_t* status);
void APS5_VABI _ZN6icu_689HashtableC2EPFa8UElementS1_ES3_R10UErrorCode_nid_postfix(UHashtableObject* self, UKeyComparator keyComp, UValueComparator valueComp, std::int32_t* status);
void APS5_VABI _ZN6icu_689HashtableC1EaR10UErrorCode_nid_postfix(UHashtableObject* self, std::int8_t ignoreKeyCase, std::int32_t* status);
void APS5_VABI _ZN6icu_689HashtableC2EaR10UErrorCode_nid_postfix(UHashtableObject* self, std::int8_t ignoreKeyCase, std::int32_t* status);
void APS5_VABI _ZN6icu_689HashtableC1EaiR10UErrorCode_nid_postfix(UHashtableObject* self, std::int8_t ignoreKeyCase, std::int32_t size, std::int32_t* status);
void APS5_VABI _ZN6icu_689HashtableC2EaiR10UErrorCode_nid_postfix(UHashtableObject* self, std::int8_t ignoreKeyCase, std::int32_t size, std::int32_t* status);
void APS5_VABI _ZN6icu_689HashtableD1Ev_nid_postfix(UHashtableObject* self);
void APS5_VABI _ZN6icu_689HashtableD2Ev_nid_postfix(UHashtableObject* self);
void APS5_VABI _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(UHashtableObject* self, UHashFunction keyHash, UKeyComparator keyComp, UValueComparator valueComp, std::int32_t* status);
void APS5_VABI _ZN6icu_689Hashtable8initSizeEPFi8UElementEPFaS1_S1_ES5_iR10UErrorCode_nid_postfix(UHashtableObject* self, UHashFunction keyHash, UKeyComparator keyComp, UValueComparator valueComp, std::int32_t size, std::int32_t* status);
GuestUObjectDeleter APS5_VABI _ZN6icu_689Hashtable15setValueDeleterEPFvPvE_nid_postfix(UHashtableObject* self, GuestUObjectDeleter function);
std::int32_t APS5_VABI _ZNK6icu_689Hashtable5countEv_nid_postfix(const UHashtableObject* self);
void* APS5_VABI _ZNK6icu_689Hashtable3getERKNS_13UnicodeStringE_nid_postfix(const UHashtableObject* self, const void* key);
std::int32_t APS5_VABI _ZNK6icu_689Hashtable4getiERKNS_13UnicodeStringE_nid_postfix(const UHashtableObject* self, const void* key);
void* APS5_VABI _ZN6icu_689Hashtable6removeERKNS_13UnicodeStringE_nid_postfix(UHashtableObject* self, const void* key);
std::int32_t APS5_VABI _ZN6icu_689Hashtable7removeiERKNS_13UnicodeStringE_nid_postfix(UHashtableObject* self, const void* key);
void APS5_VABI _ZN6icu_689Hashtable9removeAllEv_nid_postfix(UHashtableObject* self);
const UHashElement* APS5_VABI _ZNK6icu_689Hashtable4findERKNS_13UnicodeStringE_nid_postfix(const UHashtableObject* self, const void* key);
const UHashElement* APS5_VABI _ZNK6icu_689Hashtable11nextElementERi_nid_postfix(const UHashtableObject* self, std::int32_t* position);
UKeyComparator APS5_VABI _ZN6icu_689Hashtable16setKeyComparatorEPFa8UElementS1_E_nid_postfix(UHashtableObject* self, UKeyComparator keyComp);
UValueComparator APS5_VABI _ZN6icu_689Hashtable18setValueComparatorEPFa8UElementS1_E_nid_postfix(UHashtableObject* self, UValueComparator valueComp);
std::int8_t APS5_VABI _ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(const UHashtableObject* self, const UHashtableObject* that);
}
