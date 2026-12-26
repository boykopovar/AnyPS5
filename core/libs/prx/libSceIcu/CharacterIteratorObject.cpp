// Derived from icu4c/source/common/chariter.cpp and uchriter.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/chariter.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uchriter.cpp
//
// The upstream files' notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2011, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   Copyright (C) 1998-2012, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/CharacterIteratorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cstddef>
#include <cstdint>

namespace {

using Slot = const void*;

char stringCharacterIteratorClassId;

struct Forward {
    const Slot* vtable;
};

struct Base {
    const Slot* vtable;
    std::int32_t textLength;
    std::int32_t pos;
    std::int32_t begin;
    std::int32_t end;
};

struct UChars {
    Base base;
    const char16_t* text;
};

static_assert(sizeof(Forward) == 8);
static_assert(sizeof(Base) == 24 && offsetof(Base, textLength) == 8 && offsetof(Base, end) == 20);
static_assert(sizeof(UChars) == 32 && offsetof(UChars, text) == 24);

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

template <typename TFunction>
Slot At(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

Slot Pure() {
    return At(&__cxa_pure_virtual_nid_postfix);
}

const Vtable<8>& ForwardTable();
const Vtable<27>& BaseTable();
const Vtable<27>& UCharsTable();

template <typename TObject>
TObject Load(const void* self) {
    TObject object{};
    if (!self || !GuestCopyIn_nid_no_patch(&object, self, sizeof(object))) APS5_INVALID_ARG_EX;
    return object;
}

template <typename TObject>
void Store(void* self, const TObject& object) {
    if (!self || !GuestCopyOut_nid_no_patch(self, &object, sizeof(object))) APS5_INVALID_ARG_EX;
}

Base Sized(std::int32_t length) {
    Base base{BaseTable().slots, length, 0, 0, length};
    if (base.textLength < 0) base.textLength = base.end = 0;
    return base;
}

Base Positioned(std::int32_t length, std::int32_t position) {
    Base base{BaseTable().slots, length, position, 0, length};
    if (base.textLength < 0) base.textLength = base.end = 0;
    if (base.pos < 0) {
        base.pos = 0;
    } else if (base.pos > base.end) {
        base.pos = base.end;
    }
    return base;
}

Base Bounded(std::int32_t length, std::int32_t textBegin, std::int32_t textEnd, std::int32_t position) {
    Base base{BaseTable().slots, length, position, textBegin, textEnd};
    if (base.textLength < 0) base.textLength = 0;
    if (base.begin < 0) {
        base.begin = 0;
    } else if (base.begin > base.textLength) {
        base.begin = base.textLength;
    }
    if (base.end < base.begin) {
        base.end = base.begin;
    } else if (base.end > base.textLength) {
        base.end = base.textLength;
    }
    if (base.pos < base.begin) {
        base.pos = base.begin;
    } else if (base.pos > base.end) {
        base.pos = base.end;
    }
    return base;
}

Base Copied(const void* that) {
    auto base = Load<Base>(that);
    base.vtable = BaseTable().slots;
    return base;
}

const char16_t* Text(const Icu::ConstChar16Ptr* text) {
    return Load<Icu::ConstChar16Ptr>(text).pointer;
}

std::int32_t TextLength(const char16_t* text, std::int32_t length) {
    return text ? (length >= 0 ? length : u_strlen_nid_postfix(text)) : 0;
}

void ConstructUChars(void* self, Base base, const char16_t* text) {
    base.vtable = UCharsTable().slots;
    Store(self, UChars{base, text});
}

const void* TypeInfo(const Slot* vtable) {
    const void* typeInfo = nullptr;
    if (!vtable || !GuestCopyIn_nid_no_patch(&typeInfo, vtable - 1, sizeof(typeInfo))) APS5_INVALID_ARG_EX;
    return typeInfo;
}

bool SameType(const Slot* first, const Slot* second) {
    if (first == second) return true;
    const void* typeInfo = TypeInfo(first);
    return typeInfo && typeInfo == TypeInfo(second);
}

void Delete(void* self) {
    uprv_free_nid_postfix(self);
}

const Vtable<8>& ForwardTable() {
    static const Vtable<8> table{0, nullptr,
                                 {At(&_ZN6icu_6824ForwardCharacterIteratorD1Ev_nid_postfix), At(&_ZN6icu_6824ForwardCharacterIteratorD0Ev_nid_postfix),
                                  Pure(), Pure(), Pure(), Pure(), Pure(), Pure()}};
    return table;
}

const Vtable<27>& BaseTable() {
    static const Vtable<27> table{0, nullptr,
                                  {At(&_ZN6icu_6817CharacterIteratorD1Ev_nid_postfix), At(&_ZN6icu_6817CharacterIteratorD0Ev_nid_postfix),
                                   Pure(), Pure(), Pure(), Pure(), Pure(), Pure(), Pure(), Pure(),
                                   At(&_ZN6icu_6817CharacterIterator12firstPostIncEv_nid_postfix), Pure(),
                                   At(&_ZN6icu_6817CharacterIterator14first32PostIncEv_nid_postfix), Pure(), Pure(), Pure(), Pure(), Pure(), Pure(),
                                   Pure(), Pure(), Pure(), Pure(), Pure(), Pure(), Pure(), Pure()}};
    return table;
}

const Vtable<27>& UCharsTable() {
    static const Vtable<27> table{
        0,
        nullptr,
        {At(&_ZN6icu_6822UCharCharacterIteratorD1Ev_nid_postfix), At(&_ZN6icu_6822UCharCharacterIteratorD0Ev_nid_postfix),
         At(&_ZNK6icu_6822UCharCharacterIterator17getDynamicClassIDEv_nid_postfix),
         At(&_ZNK6icu_6822UCharCharacterIteratoreqERKNS_24ForwardCharacterIteratorE_nid_postfix),
         At(&_ZNK6icu_6822UCharCharacterIterator8hashCodeEv_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator11nextPostIncEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator13next32PostIncEv_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator7hasNextEv_nid_postfix),
         At(&_ZNK6icu_6822UCharCharacterIterator5cloneEv_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator5firstEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator12firstPostIncEv_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator7first32Ev_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator14first32PostIncEv_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator4lastEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator6last32Ev_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator8setIndexEi_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator10setIndex32Ei_nid_postfix), At(&_ZNK6icu_6822UCharCharacterIterator7currentEv_nid_postfix),
         At(&_ZNK6icu_6822UCharCharacterIterator9current32Ev_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator4nextEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator6next32Ev_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator8previousEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator10previous32Ev_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator11hasPreviousEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator4moveEiNS_17CharacterIterator7EOriginE_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator6move32EiNS_17CharacterIterator7EOriginE_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix)}};
    return table;
}

}

extern "C" {

void APS5_VABI _ZN6icu_6824ForwardCharacterIteratorC2Ev_nid_postfix(void* self) {
    Store(self, Forward{ForwardTable().slots});
}

void APS5_VABI _ZN6icu_6824ForwardCharacterIteratorC2ERKS0__nid_postfix(void* self, const void*) {
    Store(self, Forward{ForwardTable().slots});
}

void APS5_VABI _ZN6icu_6824ForwardCharacterIteratorD0Ev_nid_postfix(void* self) {
    Delete(self);
}

void APS5_VABI _ZN6icu_6824ForwardCharacterIteratorD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6824ForwardCharacterIteratorD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6817CharacterIteratorC2Ev_nid_postfix(void* self) {
    Store(self, Base{BaseTable().slots, 0, 0, 0, 0});
}

void APS5_VABI _ZN6icu_6817CharacterIteratorC2Ei_nid_postfix(void* self, std::int32_t length) {
    Store(self, Sized(length));
}

void APS5_VABI _ZN6icu_6817CharacterIteratorC2Eii_nid_postfix(void* self, std::int32_t length, std::int32_t position) {
    Store(self, Positioned(length, position));
}

void APS5_VABI _ZN6icu_6817CharacterIteratorC2Eiiii_nid_postfix(void* self, std::int32_t length, std::int32_t textBegin, std::int32_t textEnd,
                                                                 std::int32_t position) {
    Store(self, Bounded(length, textBegin, textEnd, position));
}

void APS5_VABI _ZN6icu_6817CharacterIteratorC2ERKS0__nid_postfix(void* self, const void* that) {
    Store(self, Copied(that));
}

void APS5_VABI _ZN6icu_6817CharacterIteratorD0Ev_nid_postfix(void* self) {
    Delete(self);
}

void APS5_VABI _ZN6icu_6817CharacterIteratorD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6817CharacterIteratorD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorC1Ev_nid_postfix(void* self) {
    ConstructUChars(self, Base{}, nullptr);
}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorC2Ev_nid_postfix(void* self) {
    ConstructUChars(self, Base{}, nullptr);
}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(void* self, const Icu::ConstChar16Ptr* text, std::int32_t length) {
    const auto* units = Text(text);
    ConstructUChars(self, Sized(TextLength(units, length)), units);
}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEi_nid_postfix(void* self, const Icu::ConstChar16Ptr* text, std::int32_t length) {
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(self, text, length);
}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEii_nid_postfix(void* self, const Icu::ConstChar16Ptr* text, std::int32_t length,
                                                                                       std::int32_t position) {
    const auto* units = Text(text);
    ConstructUChars(self, Positioned(TextLength(units, length), position), units);
}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEii_nid_postfix(void* self, const Icu::ConstChar16Ptr* text, std::int32_t length,
                                                                                       std::int32_t position) {
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEii_nid_postfix(self, text, length, position);
}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEiiii_nid_postfix(void* self, const Icu::ConstChar16Ptr* text, std::int32_t length,
                                                                                         std::int32_t textBegin, std::int32_t textEnd, std::int32_t position) {
    const auto* units = Text(text);
    ConstructUChars(self, Bounded(TextLength(units, length), textBegin, textEnd, position), units);
}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorC2ENS_14ConstChar16PtrEiiii_nid_postfix(void* self, const Icu::ConstChar16Ptr* text, std::int32_t length,
                                                                                         std::int32_t textBegin, std::int32_t textEnd, std::int32_t position) {
    _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEiiii_nid_postfix(self, text, length, textBegin, textEnd, position);
}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorC1ERKS0__nid_postfix(void* self, const void* that) {
    const auto source = Load<UChars>(that);
    ConstructUChars(self, source.base, source.text);
}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorC2ERKS0__nid_postfix(void* self, const void* that) {
    _ZN6icu_6822UCharCharacterIteratorC1ERKS0__nid_postfix(self, that);
}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorD0Ev_nid_postfix(void* self) {
    Delete(self);
}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6822UCharCharacterIteratorD2Ev_nid_postfix(void*) {}

void* APS5_VABI _ZNK6icu_6822UCharCharacterIterator5cloneEv_nid_postfix(const void* self) {
    const auto source = Load<UChars>(self);
    void* memory = uprv_malloc_nid_postfix(sizeof(UChars));
    if (!memory) return nullptr;
    ConstructUChars(memory, source.base, source.text);
    return memory;
}

std::int8_t APS5_VABI _ZNK6icu_6822UCharCharacterIteratoreqERKNS_24ForwardCharacterIteratorE_nid_postfix(const void* self, const void* that) {
    if (self == that) return 1;
    const auto first = Load<UChars>(self);
    if (!SameType(first.base.vtable, Load<Forward>(that).vtable)) return 0;
    const auto second = Load<UChars>(that);
    return first.text == second.text && first.base.textLength == second.base.textLength && first.base.pos == second.base.pos &&
           first.base.begin == second.base.begin && first.base.end == second.base.end;
}

const void* APS5_VABI _ZN6icu_6823StringCharacterIterator16getStaticClassIDEv_nid_postfix() {
    return &stringCharacterIteratorClassId;
}

}
