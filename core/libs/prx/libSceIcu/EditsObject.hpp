#pragma once
#include "prx/libc/include/General.hpp"
#include <cstdint>

struct UEditsObject {
    std::uint16_t* array;
    std::int32_t capacity;
    std::int32_t length;
    std::int32_t delta;
    std::int32_t numChanges;
    std::int32_t errorCode;
    std::uint16_t stackArray[100];
};

struct UEditsIteratorObject {
    const std::uint16_t* array;
    std::int32_t index;
    std::int32_t length;
    std::int32_t remaining;
    std::int8_t onlyChanges;
    std::int8_t coarse;
    std::int8_t dir;
    std::int8_t changed;
    std::int32_t oldLength;
    std::int32_t newLength;
    std::int32_t srcIndex;
    std::int32_t replIndex;
    std::int32_t destIndex;
};

extern "C" {

void APS5_VABI _ZN6icu_685EditsD1Ev_nid_postfix(UEditsObject* self);
void APS5_VABI _ZN6icu_685EditsD2Ev_nid_postfix(UEditsObject* self);
UEditsObject* APS5_VABI _ZN6icu_685EditsaSERKS0__nid_postfix(UEditsObject* self, const UEditsObject* other);
UEditsObject* APS5_VABI _ZN6icu_685EditsaSEOS0__nid_postfix(UEditsObject* self, UEditsObject* source);
UEditsObject* APS5_VABI _ZN6icu_685Edits9copyArrayERKS0__nid_postfix(UEditsObject* self, const UEditsObject* other);
UEditsObject* APS5_VABI _ZN6icu_685Edits9moveArrayERS0__nid_postfix(UEditsObject* self, UEditsObject* source);
void APS5_VABI _ZN6icu_685Edits12releaseArrayEv_nid_postfix(UEditsObject* self);
void APS5_VABI _ZN6icu_685Edits5resetEv_nid_postfix(UEditsObject* self);
void APS5_VABI _ZN6icu_685Edits12addUnchangedEi_nid_postfix(UEditsObject* self, std::int32_t unchangedLength);
void APS5_VABI _ZN6icu_685Edits10addReplaceEii_nid_postfix(UEditsObject* self, std::int32_t oldLength, std::int32_t newLength);
void APS5_VABI _ZN6icu_685Edits6appendEi_nid_postfix(UEditsObject* self, std::int32_t unit);
std::int8_t APS5_VABI _ZN6icu_685Edits9growArrayEv_nid_postfix(UEditsObject* self);
UEditsObject* APS5_VABI _ZN6icu_685Edits14mergeAndAppendERKS0_S2_R10UErrorCode_nid_postfix(UEditsObject* self, const UEditsObject* ab, const UEditsObject* bc, std::int32_t* status);
std::int32_t APS5_VABI _ZNK6icu_685Edits8lastUnitEv_nid_postfix(const UEditsObject* self);
std::int8_t APS5_VABI _ZNK6icu_685Edits10hasChangesEv_nid_postfix(const UEditsObject* self);
std::int8_t APS5_VABI _ZNK6icu_685Edits11copyErrorToER10UErrorCode_nid_postfix(const UEditsObject* self, std::int32_t* status);

void APS5_VABI _ZN6icu_685Edits8IteratorC1Ev_nid_postfix(UEditsIteratorObject* self);
void APS5_VABI _ZN6icu_685Edits8IteratorC2Ev_nid_postfix(UEditsIteratorObject* self);
void APS5_VABI _ZN6icu_685Edits8IteratorC1EPKtiaa_nid_postfix(UEditsIteratorObject* self, const std::uint16_t* array, std::int32_t length, std::int8_t onlyChanges, std::int8_t coarse);
void APS5_VABI _ZN6icu_685Edits8IteratorC2EPKtiaa_nid_postfix(UEditsIteratorObject* self, const std::uint16_t* array, std::int32_t length, std::int8_t onlyChanges, std::int8_t coarse);
std::int32_t APS5_VABI _ZN6icu_685Edits8Iterator10readLengthEi_nid_postfix(UEditsIteratorObject* self, std::int32_t head);
void APS5_VABI _ZN6icu_685Edits8Iterator17updateNextIndexesEv_nid_postfix(UEditsIteratorObject* self);
void APS5_VABI _ZN6icu_685Edits8Iterator21updatePreviousIndexesEv_nid_postfix(UEditsIteratorObject* self);
std::int8_t APS5_VABI _ZN6icu_685Edits8Iterator6noNextEv_nid_postfix(UEditsIteratorObject* self);
std::int8_t APS5_VABI _ZN6icu_685Edits8Iterator4nextEaR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int8_t onlyChanges, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_685Edits8Iterator8previousER10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t* status);
std::int32_t APS5_VABI _ZN6icu_685Edits8Iterator9findIndexEiaR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t position, std::int8_t findSource, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_685Edits8Iterator15findSourceIndexEiR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t position, std::int32_t* status);
std::int8_t APS5_VABI _ZN6icu_685Edits8Iterator20findDestinationIndexEiR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t position, std::int32_t* status);
std::int32_t APS5_VABI _ZN6icu_685Edits8Iterator31destinationIndexFromSourceIndexEiR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t position, std::int32_t* status);
std::int32_t APS5_VABI _ZN6icu_685Edits8Iterator31sourceIndexFromDestinationIndexEiR10UErrorCode_nid_postfix(UEditsIteratorObject* self, std::int32_t position, std::int32_t* status);
std::int8_t APS5_VABI _ZNK6icu_685Edits8Iterator9hasChangeEv_nid_postfix(const UEditsIteratorObject* self);
std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator9oldLengthEv_nid_postfix(const UEditsIteratorObject* self);
std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator9newLengthEv_nid_postfix(const UEditsIteratorObject* self);
std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator11sourceIndexEv_nid_postfix(const UEditsIteratorObject* self);
std::int32_t APS5_VABI _ZNK6icu_685Edits8Iterator16replacementIndexEv_nid_postfix(const UEditsIteratorObject* self);

}
