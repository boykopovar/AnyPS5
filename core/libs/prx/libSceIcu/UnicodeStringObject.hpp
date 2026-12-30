#pragma once

#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libSceIcu/include/StringPiece.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

struct UnicodeString {
    const void* const* methods;
    union {
        struct {
            std::int16_t flags;
            char16_t buffer[27];
        } stack;
        struct {
            std::int16_t flags;
            std::int32_t length;
            std::int32_t capacity;
            char16_t* array;
        } heap;
    };
};

static_assert(sizeof(UnicodeString) == 64);
static_assert(offsetof(UnicodeString, stack.buffer) == 10);
static_assert(offsetof(UnicodeString, heap.length) == 12);
static_assert(offsetof(UnicodeString, heap.capacity) == 16);
static_assert(offsetof(UnicodeString, heap.array) == 24);

std::int32_t AddToStringReferenceCount(char16_t* array, std::int32_t delta, const char* function);

}

extern "C" {

std::int8_t APS5_VABI _ZN6icu_6813UnicodeString10padLeadingEiDs_nid_postfix(Icu::UnicodeString* self, std::int32_t targetLength, char16_t unit);
std::int8_t APS5_VABI _ZN6icu_6813UnicodeString11padTrailingEiDs_nid_postfix(Icu::UnicodeString* self, std::int32_t targetLength, char16_t unit);
void APS5_VABI _ZN6icu_6813UnicodeString10setToBogusEv_nid_postfix(Icu::UnicodeString* self);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString12fastCopyFromERKS0__nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* text);
void APS5_VABI _ZN6icu_6813UnicodeString12releaseArrayEv_nid_postfix(Icu::UnicodeString* self);
char16_t* APS5_VABI _ZN6icu_6813UnicodeString13getArrayStartEv_nid_postfix(Icu::UnicodeString* self);
void APS5_VABI _ZN6icu_6813UnicodeString13releaseBufferEi_nid_postfix(Icu::UnicodeString* self, std::int32_t length);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString13removeBetweenEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t limit);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString13retainBetweenEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t limit);
void APS5_VABI _ZN6icu_6813UnicodeString14copyFieldsFromERS0_a_nid_postfix(Icu::UnicodeString* self, Icu::UnicodeString* source, std::int8_t sourceBecomesBogus);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString14findAndReplaceERKS0_S2__nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* oldText, const Icu::UnicodeString* newText);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString14findAndReplaceEiiRKS0_iiS2_ii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* oldText, std::int32_t oldStart, std::int32_t oldLength, const Icu::UnicodeString* newText, std::int32_t newStart, std::int32_t newLength);
const char16_t* APS5_VABI _ZN6icu_6813UnicodeString19getTerminatedBufferEv_nid_postfix(Icu::UnicodeString* self);
void APS5_VABI _ZN6icu_6813UnicodeString20handleReplaceBetweenEiiRKS0__nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t limit, const Icu::UnicodeString* text);
void APS5_VABI _ZN6icu_6813UnicodeString4copyEiii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t limit, std::int32_t destination);
void APS5_VABI _ZN6icu_6813UnicodeString4swapERS0__nid_postfix(Icu::UnicodeString* self, Icu::UnicodeString* other);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString5setToEDs_nid_postfix(Icu::UnicodeString* self, char16_t unit);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString5setToEPDsii_nid_postfix(Icu::UnicodeString* self, char16_t* buffer, std::int32_t length, std::int32_t capacity);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString5setToEaNS_14ConstChar16PtrEi_nid_postfix(Icu::UnicodeString* self, std::int8_t terminated, const char16_t* const* pointer, std::int32_t length);
void APS5_VABI _ZN6icu_6813UnicodeString6addRefEv_nid_postfix(Icu::UnicodeString* self);
std::int32_t APS5_VABI _ZN6icu_6813UnicodeString9removeRefEv_nid_postfix(Icu::UnicodeString* self);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6appendEDs_nid_postfix(Icu::UnicodeString* self, char16_t unit);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeStringpLEDs_nid_postfix(Icu::UnicodeString* self, char16_t unit);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6appendEi_nid_postfix(Icu::UnicodeString* self, std::int32_t codePoint);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeStringpLEi_nid_postfix(Icu::UnicodeString* self, std::int32_t codePoint);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6appendERKS0_ii_nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* text, std::int32_t textStart, std::int32_t textLength);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString8doAppendERKS0_ii_nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* text, std::int32_t textStart, std::int32_t textLength);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString8doAppendEPKDsii_nid_postfix(Icu::UnicodeString* self, const char16_t* text, std::int32_t textStart, std::int32_t textLength);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6insertEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t codePoint);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6removeEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString6removeEv_nid_postfix(Icu::UnicodeString* self);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7replaceEiiDs_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char16_t unit);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7replaceEiii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, std::int32_t codePoint);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7replaceEiiRKS0__nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* text);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7replaceEiiPKDsii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString9doReplaceEiiPKDsii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7replaceEiiRKS0_ii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* text, std::int32_t textStart, std::int32_t textLength);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString9doReplaceEiiRKS0_ii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* text, std::int32_t textStart, std::int32_t textLength);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString7reverseEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString9doReverseEii_nid_postfix(Icu::UnicodeString* self, std::int32_t start, std::int32_t length);
void APS5_VABI _ZN6icu_6813UnicodeString7unBogusEv_nid_postfix(Icu::UnicodeString* self);
std::int8_t APS5_VABI _ZN6icu_6813UnicodeString8allocateEi_nid_postfix(Icu::UnicodeString* self, std::int32_t capacity);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString8copyFromERKS0_a_nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* text, std::int8_t fast);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeStringaSERKS0__nid_postfix(Icu::UnicodeString* self, const Icu::UnicodeString* text);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeStringaSEOS0__nid_postfix(Icu::UnicodeString* self, Icu::UnicodeString* source);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString8foldCaseEj_nid_postfix(Icu::UnicodeString* self, std::uint32_t options);
void* APS5_VABI _ZN6icu_6813UnicodeString8fromUTF8ENS_11StringPieceE_nid_postfix(void* result, Icu::StringPiece text);
void* APS5_VABI _ZN6icu_6813UnicodeString9fromUTF32EPKii_nid_postfix(void* result, const std::int32_t* text, std::int32_t length);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString9setToUTF8ENS_11StringPieceE_nid_postfix(Icu::UnicodeString* self, Icu::StringPiece text);
void APS5_VABI _ZN6icu_6813UnicodeString8setArrayEPDsii_nid_postfix(Icu::UnicodeString* self, char16_t* array, std::int32_t length, std::int32_t capacity);
char16_t* APS5_VABI _ZN6icu_6813UnicodeString9getBufferEi_nid_postfix(Icu::UnicodeString* self, std::int32_t minimumCapacity);
Icu::UnicodeString* APS5_VABI _ZN6icu_6813UnicodeString9setCharAtEiDs_nid_postfix(Icu::UnicodeString* self, std::int32_t offset, char16_t unit);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EDni_nid_postfix(void* self, std::nullptr_t, std::int32_t);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EDni_nid_postfix(void* self, std::nullptr_t, std::int32_t);
void APS5_VABI _ZN6icu_6813UnicodeStringC1Ev_nid_postfix(void* self);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EDn_nid_postfix(void* self, std::nullptr_t);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EDnii_nid_postfix(void* self, std::nullptr_t, std::int32_t, std::int32_t);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EDs_nid_postfix(void* self, char16_t unit);
void APS5_VABI _ZN6icu_6813UnicodeStringC1Ei_nid_postfix(void* self, std::int32_t codePoint);
void APS5_VABI _ZN6icu_6813UnicodeStringC1Eiii_nid_postfix(void* self, std::int32_t capacity, std::int32_t codePoint, std::int32_t count);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EOS0__nid_postfix(Icu::UnicodeString* self, Icu::UnicodeString* source);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EPDsii_nid_postfix(void* self, char16_t* buffer, std::int32_t length, std::int32_t capacity);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EPKDs_nid_postfix(void* self, const char16_t* text);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EPKDsi_nid_postfix(void* self, const char16_t* text, std::int32_t length);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EPKc_nid_postfix(void* self, const char* text);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EPKci_nid_postfix(void* self, const char* text, std::int32_t length);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EPKciNS0_10EInvariantE_nid_postfix(void* self, const char* text, std::int32_t length, std::int32_t);
void APS5_VABI _ZN6icu_6813UnicodeStringC1ERKS0__nid_postfix(void* self, const Icu::UnicodeString* text);
void APS5_VABI _ZN6icu_6813UnicodeStringC1ERKS0_i_nid_postfix(void* self, const Icu::UnicodeString* text, std::int32_t start);
void APS5_VABI _ZN6icu_6813UnicodeStringC1ERKS0_ii_nid_postfix(void* self, const Icu::UnicodeString* text, std::int32_t start, std::int32_t length);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EaNS_14ConstChar16PtrEi_nid_postfix(void* self, std::int8_t terminated, const char16_t* const* text, std::int32_t length);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EDs_nid_postfix(void* self, char16_t unit);
void APS5_VABI _ZN6icu_6813UnicodeStringC2Ei_nid_postfix(void* self, std::int32_t codePoint);
void APS5_VABI _ZN6icu_6813UnicodeStringC2Eiii_nid_postfix(void* self, std::int32_t capacity, std::int32_t codePoint, std::int32_t count);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EOS0__nid_postfix(Icu::UnicodeString* self, Icu::UnicodeString* source);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EPDsii_nid_postfix(void* self, char16_t* buffer, std::int32_t length, std::int32_t capacity);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EPKDs_nid_postfix(void* self, const char16_t* text);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EPKDsi_nid_postfix(void* self, const char16_t* text, std::int32_t length);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EPKc_nid_postfix(void* self, const char* text);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EPKci_nid_postfix(void* self, const char* text, std::int32_t length);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EPKciNS0_10EInvariantE_nid_postfix(void* self, const char* text, std::int32_t length, std::int32_t);
void APS5_VABI _ZN6icu_6813UnicodeStringC2ERKS0__nid_postfix(void* self, const Icu::UnicodeString* text);
void APS5_VABI _ZN6icu_6813UnicodeStringC2ERKS0_i_nid_postfix(void* self, const Icu::UnicodeString* text, std::int32_t start);
void APS5_VABI _ZN6icu_6813UnicodeStringC2ERKS0_ii_nid_postfix(void* self, const Icu::UnicodeString* text, std::int32_t start, std::int32_t length);
void APS5_VABI _ZN6icu_6813UnicodeStringC2EaNS_14ConstChar16PtrEi_nid_postfix(void* self, std::int8_t terminated, const char16_t* const* text, std::int32_t length);
void APS5_VABI _ZN6icu_6813UnicodeStringC1EPtii_nid_postfix(void* self, std::uint16_t* buffer, std::int32_t length, std::int32_t capacity);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString10doHashCodeEv_nid_postfix(const Icu::UnicodeString* self);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString10isWritableEv_nid_postfix(const Icu::UnicodeString* self);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString16isBufferWritableEv_nid_postfix(const Icu::UnicodeString* self);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString11hasMetaDataEv_nid_postfix(const Icu::UnicodeString*);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString8refCountEv_nid_postfix(const Icu::UnicodeString* self);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString10unescapeAtERi_nid_postfix(const Icu::UnicodeString* self, std::int32_t* offset);
void* APS5_VABI _ZNK6icu_6813UnicodeString8unescapeEv_nid_postfix(void* result, const Icu::UnicodeString* self);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString11caseCompareEiiPKDsiij_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength, std::uint32_t options);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString13doCaseCompareEiiPKDsiij_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength, std::uint32_t options);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString11lastIndexOfEPKDsiiii_nid_postfix(const Icu::UnicodeString* self, const char16_t* text, std::int32_t textStart, std::int32_t textLength, std::int32_t start, std::int32_t length);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7indexOfEDs_nid_postfix(const Icu::UnicodeString* self, char16_t unit);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString13doLastIndexOfEDsii_nid_postfix(const Icu::UnicodeString* self, char16_t unit, std::int32_t start, std::int32_t length);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString13doLastIndexOfEiii_nid_postfix(const Icu::UnicodeString* self, std::int32_t codePoint, std::int32_t start, std::int32_t length);
void* APS5_VABI _ZNK6icu_6813UnicodeString13tempSubStringEii_nid_postfix(void* result, const Icu::UnicodeString* self, std::int32_t start, std::int32_t length);
void APS5_VABI _ZNK6icu_6813UnicodeString14extractBetweenEiiRS0__nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t limit, Icu::UnicodeString* target);
void APS5_VABI _ZNK6icu_6813UnicodeString7extractEiiRS0__nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, Icu::UnicodeString* target);
void APS5_VABI _ZNK6icu_6813UnicodeString9doExtractEiiPDsi_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char16_t* target, std::int32_t targetStart);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString23doCompareCodePointOrderEiiPKDsii_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength);
void* APS5_VABI _ZNK6icu_6813UnicodeString5cloneEv_nid_postfix(const Icu::UnicodeString* self);
void APS5_VABI _ZNK6icu_6813UnicodeString6toUTF8ERNS_8ByteSinkE_nid_postfix(const Icu::UnicodeString* self, Icu::LocaleByteSink* sink);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString6toUTF8EiiPci_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char* target, std::int32_t capacity);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7extractEiiPcj_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char* target, std::uint32_t capacity);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7toUTF32EPiiR10UErrorCode_nid_postfix(const Icu::UnicodeString* self, std::int32_t* target, std::int32_t capacity, std::int32_t* status);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7extractENS_9Char16PtrEiR10UErrorCode_nid_postfix(const Icu::UnicodeString* self, char16_t* const* pointer, std::int32_t capacity, std::int32_t* status);
std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString7extractEiiPciNS0_10EInvariantE_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, char* target, std::int32_t capacity, std::int32_t);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareENS_14ConstChar16PtrEi_nid_postfix(const Icu::UnicodeString* self, const char16_t* const* text, std::int32_t textLength);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareEiiRKS0__nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* text);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString7compareEiiRKS0_ii_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const Icu::UnicodeString* text, std::int32_t textStart, std::int32_t textLength);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString9doCompareEiiPKDsii_nid_postfix(const Icu::UnicodeString* self, std::int32_t start, std::int32_t length, const char16_t* text, std::int32_t textStart, std::int32_t textLength);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeString8doEqualsERKS0_i_nid_postfix(const Icu::UnicodeString* self, const Icu::UnicodeString* text, std::int32_t length);
void APS5_VABI _ZNK6icu_6813UnicodeString8pinIndexERi_nid_postfix(const Icu::UnicodeString* self, std::int32_t* index);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeStringeqERKS0__nid_postfix(const Icu::UnicodeString* self, const Icu::UnicodeString* text);
std::int8_t APS5_VABI _ZNK6icu_6813UnicodeStringneERKS0__nid_postfix(const Icu::UnicodeString* self, const Icu::UnicodeString* text);
std::int8_t APS5_VABI _ZN6icu_6813UnicodeString18cloneArrayIfNeededEiiaPPia_nid_postfix(Icu::UnicodeString* self, std::int32_t newCapacity, std::int32_t growCapacity, std::int8_t copyContent, std::int32_t** bufferToDelete, std::int8_t forceClone);

}
