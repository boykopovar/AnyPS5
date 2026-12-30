#pragma once

#include "prx/libSceIcu/UnicodeStringObject.hpp"
#include <cstddef>
#include <cstdint>

namespace Icu {

struct StringCharacterIterator {
    const void* const* methods;
    std::int32_t textLength;
    std::int32_t position;
    std::int32_t begin;
    std::int32_t end;
    const char16_t* text;
    UnicodeString string;
};

struct UnicodeStringAppendable {
    const void* const* methods;
    UnicodeString* string;
};

static_assert(offsetof(StringCharacterIterator, text) == 24 && offsetof(StringCharacterIterator, string) == 32 && sizeof(StringCharacterIterator) == 96);
static_assert(sizeof(UnicodeStringAppendable) == 16);

}

extern "C" {

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1Ev_nid_postfix(Icu::StringCharacterIterator* self);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEi_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text, std::int32_t position);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEiii_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text, std::int32_t begin, std::int32_t end, std::int32_t position);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKS0__nid_postfix(Icu::StringCharacterIterator* self, const Icu::StringCharacterIterator* other);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(Icu::StringCharacterIterator* self);
void APS5_VABI _ZN6icu_6823UnicodeStringAppendableC1ERKS0__nid_postfix(Icu::UnicodeStringAppendable* self, const Icu::UnicodeStringAppendable* other);
void APS5_VABI _ZN6icu_6823UnicodeStringAppendableD1Ev_nid_postfix(Icu::UnicodeStringAppendable*);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2Ev_nid_postfix(Icu::StringCharacterIterator* self);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKNS_13UnicodeStringE_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKNS_13UnicodeStringEi_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text, std::int32_t position);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKNS_13UnicodeStringEiii_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text, std::int32_t begin, std::int32_t end, std::int32_t position);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKS0__nid_postfix(Icu::StringCharacterIterator* self, const Icu::StringCharacterIterator* other);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorD2Ev_nid_postfix(Icu::StringCharacterIterator* self);
void APS5_VABI _ZN6icu_6823UnicodeStringAppendableC2ERKS0__nid_postfix(Icu::UnicodeStringAppendable* self, const Icu::UnicodeStringAppendable* other);
void APS5_VABI _ZN6icu_6823UnicodeStringAppendableD2Ev_nid_postfix(Icu::UnicodeStringAppendable*);
void APS5_VABI _ZN6icu_6823StringCharacterIteratorD0Ev_nid_postfix(Icu::StringCharacterIterator* self);
void APS5_VABI _ZN6icu_6823StringCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(Icu::StringCharacterIterator* self, Icu::UnicodeString* result);
void APS5_VABI _ZN6icu_6823StringCharacterIterator7setTextERKNS_13UnicodeStringE_nid_postfix(Icu::StringCharacterIterator* self, const Icu::UnicodeString* text);
const void* APS5_VABI _ZNK6icu_6823StringCharacterIterator17getDynamicClassIDEv_nid_postfix(const Icu::StringCharacterIterator*);
Icu::StringCharacterIterator* APS5_VABI _ZNK6icu_6823StringCharacterIterator5cloneEv_nid_postfix(const Icu::StringCharacterIterator* self);
void APS5_VABI _ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(Icu::StringCharacterIterator* self, Icu::UnicodeString* result);
void APS5_VABI _ZN6icu_6823UnicodeStringAppendableC2ERNS_13UnicodeStringE_nid_postfix(Icu::UnicodeStringAppendable* self, Icu::UnicodeString* string);
void APS5_VABI _ZN6icu_6823UnicodeStringAppendableD0Ev_nid_postfix(Icu::UnicodeStringAppendable* self);
std::int8_t APS5_VABI _ZN6icu_6823UnicodeStringAppendable14appendCodeUnitEDs_nid_postfix(Icu::UnicodeStringAppendable* self, char16_t unit);
std::int8_t APS5_VABI _ZN6icu_6823UnicodeStringAppendable15appendCodePointEi_nid_postfix(Icu::UnicodeStringAppendable* self, std::int32_t codePoint);
std::int8_t APS5_VABI _ZN6icu_6823UnicodeStringAppendable12appendStringEPKDsi_nid_postfix(Icu::UnicodeStringAppendable* self, const char16_t* text, std::int32_t length);
std::int8_t APS5_VABI _ZN6icu_6823UnicodeStringAppendable21reserveAppendCapacityEi_nid_postfix(Icu::UnicodeStringAppendable* self, std::int32_t capacity);
char16_t* APS5_VABI _ZN6icu_6823UnicodeStringAppendable15getAppendBufferEiiPDsiPi_nid_postfix(Icu::UnicodeStringAppendable* self, std::int32_t minimum, std::int32_t hint, char16_t* scratch, std::int32_t scratchCapacity, std::int32_t* resultCapacity);

}
