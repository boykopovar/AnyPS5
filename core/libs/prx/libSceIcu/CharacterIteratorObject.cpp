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
#include "prx/libSceIcu/StringIteratorObjects.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/utf16.h"
#include <algorithm>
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

char uCharIteratorClassId;

template <class Result>
Result FirstAndAdvance(void* self, std::size_t next) {
    using Move = std::int32_t (APS5_VABI*)(void*, std::int32_t, std::int32_t);
    using Read = Result (APS5_VABI*)(void*);
    const auto* table = Load<Forward>(self).vtable;
    if (!table) APS5_INVALID_ARG_EX;
    const auto move = Load<Move>(table + 24);
    if (!move) APS5_INVALID_ARG_EX;
    move(self, 0, 0);
    table = Load<Forward>(self).vtable;
    if (!table) APS5_INVALID_ARG_EX;
    const auto read = Load<Read>(table + next);
    if (!read) APS5_INVALID_ARG_EX;
    return read(self);
}

constexpr char16_t Done = 0xffff;

struct Cursor {
    UChars object;
    std::int32_t pos;

    explicit Cursor(const void* self) : object(Load<UChars>(self)), pos(object.base.pos) {
        if (object.base.begin < 0 || object.base.begin > pos || pos > object.base.end || object.base.end > object.base.textLength)
            APS5_INVALID_ARG_EX;
    }

    void Publish(void* self) const {
        Store(static_cast<unsigned char*>(self) + offsetof(Base, pos), pos);
    }

    char16_t Unit(std::int32_t index) const {
        if (index < object.base.begin || index >= object.base.end) return Done;
        const auto address = reinterpret_cast<std::uintptr_t>(object.text);
        const auto offset = sizeof(char16_t) * static_cast<std::size_t>(index);
        if (!address || address > UINTPTR_MAX - offset) APS5_INVALID_ARG_EX;
        return Load<char16_t>(reinterpret_cast<const void*>(address + offset));
    }

    void Align() {
        if (U16_IS_TRAIL(Unit(pos)) && pos > object.base.begin && U16_IS_LEAD(Unit(pos - 1))) --pos;
    }

    std::int32_t Read(bool advance) {
        if (pos == object.base.end) return Done;
        const auto first = Unit(pos);
        if (U16_IS_LEAD(first) && pos + 1 < object.base.end) {
            const auto second = Unit(pos + 1);
            if (U16_IS_TRAIL(second)) {
                if (advance) pos += 2;
                return U16_GET_SUPPLEMENTARY(first, second);
            }
        }
        if (advance) ++pos;
        return first;
    }

    std::int32_t Back() {
        if (pos == object.base.begin) return Done;
        const auto last = Unit(--pos);
        if (U16_IS_TRAIL(last) && pos > object.base.begin) {
            const auto first = Unit(pos - 1);
            if (U16_IS_LEAD(first)) {
                --pos;
                return U16_GET_SUPPLEMENTARY(first, last);
            }
        }
        return last;
    }
};

}

extern "C" {

char16_t APS5_VABI _ZN6icu_6817CharacterIterator12firstPostIncEv_nid_postfix(void* self) {
    return FirstAndAdvance<char16_t>(self, 5);
}

std::int32_t APS5_VABI _ZN6icu_6817CharacterIterator14first32PostIncEv_nid_postfix(void* self) {
    return FirstAndAdvance<std::int32_t>(self, 6);
}

void* APS5_VABI _ZN6icu_6817CharacterIteratoraSERKS0__nid_postfix(void* self, const void* that) {
    auto source = Load<Base>(that);
    source.vtable = Load<Forward>(self).vtable;
    Store(self, source);
    return self;
}

void* APS5_VABI _ZN6icu_6822UCharCharacterIteratoraSERKS0__nid_postfix(void* self, const void* that) {
    auto source = Load<UChars>(that);
    source.base.vtable = Load<Forward>(self).vtable;
    Store(self, source);
    return self;
}

std::int32_t APS5_VABI _ZNK6icu_6817CharacterIterator10startIndexEv_nid_postfix(const void* self) {
    return Load<Base>(self).begin;
}

std::int32_t APS5_VABI _ZNK6icu_6817CharacterIterator8endIndexEv_nid_postfix(const void* self) {
    return Load<Base>(self).end;
}

const void* APS5_VABI _ZN6icu_6822UCharCharacterIterator16getStaticClassIDEv_nid_postfix() {
    return &uCharIteratorClassId;
}

const void* APS5_VABI _ZNK6icu_6822UCharCharacterIterator17getDynamicClassIDEv_nid_postfix(const void*) {
    return &uCharIteratorClassId;
}

std::int32_t APS5_VABI _ZNK6icu_6822UCharCharacterIterator8hashCodeEv_nid_postfix(const void* self) {
    const auto object = Load<UChars>(self);
    const auto hash = ustr_hashUCharsN_nid_postfix(reinterpret_cast<const std::uint16_t*>(object.text), object.base.textLength);
    return hash ^ object.base.pos ^ object.base.begin ^ object.base.end;
}

void APS5_VABI _ZN6icu_6822UCharCharacterIterator7setTextENS_14ConstChar16PtrEi_nid_postfix(void* self, const Icu::ConstChar16Ptr* text, std::int32_t length) {
    const auto* units = Text(text);
    auto base = Sized(units ? length : 0);
    base.vtable = Load<Forward>(self).vtable;
    Store(self, UChars{base, units});
}

std::int8_t APS5_VABI _ZN6icu_6822UCharCharacterIterator7hasNextEv_nid_postfix(void* self) {
    const auto base = Load<Base>(self);
    return base.pos < base.end;
}

std::int8_t APS5_VABI _ZN6icu_6822UCharCharacterIterator11hasPreviousEv_nid_postfix(void* self) {
    const auto base = Load<Base>(self);
    return base.pos > base.begin;
}

char16_t APS5_VABI _ZNK6icu_6822UCharCharacterIterator7currentEv_nid_postfix(const void* self) {
    const Cursor cursor(self);
    return cursor.Unit(cursor.pos);
}

std::int32_t APS5_VABI _ZNK6icu_6822UCharCharacterIterator9current32Ev_nid_postfix(const void* self) {
    Cursor cursor(self);
    cursor.Align();
    return cursor.Read(false);
}

char16_t APS5_VABI _ZN6icu_6822UCharCharacterIterator5firstEv_nid_postfix(void* self) {
    Cursor cursor(self);
    cursor.pos = cursor.object.base.begin;
    const auto value = cursor.Unit(cursor.pos);
    cursor.Publish(self);
    return value;
}

char16_t APS5_VABI _ZN6icu_6822UCharCharacterIterator12firstPostIncEv_nid_postfix(void* self) {
    Cursor cursor(self);
    cursor.pos = cursor.object.base.begin;
    const auto value = cursor.pos < cursor.object.base.end ? cursor.Unit(cursor.pos++) : Done;
    cursor.Publish(self);
    return value;
}

char16_t APS5_VABI _ZN6icu_6822UCharCharacterIterator4lastEv_nid_postfix(void* self) {
    Cursor cursor(self);
    cursor.pos = cursor.object.base.end;
    const auto value = cursor.pos > cursor.object.base.begin ? cursor.Unit(--cursor.pos) : Done;
    cursor.Publish(self);
    return value;
}

char16_t APS5_VABI _ZN6icu_6822UCharCharacterIterator4nextEv_nid_postfix(void* self) {
    Cursor cursor(self);
    if (cursor.pos < cursor.object.base.end) ++cursor.pos;
    const auto value = cursor.Unit(cursor.pos);
    cursor.Publish(self);
    return value;
}

char16_t APS5_VABI _ZN6icu_6822UCharCharacterIterator11nextPostIncEv_nid_postfix(void* self) {
    Cursor cursor(self);
    const auto value = cursor.pos < cursor.object.base.end ? cursor.Unit(cursor.pos++) : Done;
    cursor.Publish(self);
    return value;
}

char16_t APS5_VABI _ZN6icu_6822UCharCharacterIterator8previousEv_nid_postfix(void* self) {
    Cursor cursor(self);
    const auto value = cursor.pos > cursor.object.base.begin ? cursor.Unit(--cursor.pos) : Done;
    cursor.Publish(self);
    return value;
}

std::int32_t APS5_VABI _ZN6icu_6822UCharCharacterIterator7first32Ev_nid_postfix(void* self) {
    Cursor cursor(self);
    cursor.pos = cursor.object.base.begin;
    const auto value = cursor.Read(false);
    cursor.Publish(self);
    return value;
}

std::int32_t APS5_VABI _ZN6icu_6822UCharCharacterIterator14first32PostIncEv_nid_postfix(void* self) {
    Cursor cursor(self);
    cursor.pos = cursor.object.base.begin;
    const auto value = cursor.Read(true);
    cursor.Publish(self);
    return value;
}

std::int32_t APS5_VABI _ZN6icu_6822UCharCharacterIterator6last32Ev_nid_postfix(void* self) {
    Cursor cursor(self);
    cursor.pos = cursor.object.base.end;
    const auto value = cursor.Back();
    cursor.Publish(self);
    return value;
}

std::int32_t APS5_VABI _ZN6icu_6822UCharCharacterIterator6next32Ev_nid_postfix(void* self) {
    Cursor cursor(self);
    cursor.Read(true);
    const auto value = cursor.Read(false);
    cursor.Publish(self);
    return value;
}

std::int32_t APS5_VABI _ZN6icu_6822UCharCharacterIterator13next32PostIncEv_nid_postfix(void* self) {
    Cursor cursor(self);
    const auto value = cursor.Read(true);
    cursor.Publish(self);
    return value;
}

std::int32_t APS5_VABI _ZN6icu_6822UCharCharacterIterator10previous32Ev_nid_postfix(void* self) {
    Cursor cursor(self);
    const auto value = cursor.Back();
    cursor.Publish(self);
    return value;
}

char16_t APS5_VABI _ZN6icu_6822UCharCharacterIterator8setIndexEi_nid_postfix(void* self, std::int32_t position) {
    Cursor cursor(self);
    cursor.pos = std::clamp(position, cursor.object.base.begin, cursor.object.base.end);
    const auto value = cursor.Unit(cursor.pos);
    cursor.Publish(self);
    return value;
}

std::int32_t APS5_VABI _ZN6icu_6822UCharCharacterIterator10setIndex32Ei_nid_postfix(void* self, std::int32_t position) {
    Cursor cursor(self);
    cursor.pos = std::clamp(position, cursor.object.base.begin, cursor.object.base.end);
    cursor.Align();
    const auto value = cursor.Read(false);
    cursor.Publish(self);
    return value;
}

std::int32_t APS5_VABI _ZN6icu_6822UCharCharacterIterator4moveEiNS_17CharacterIterator7EOriginE_nid_postfix(void* self, std::int32_t delta, std::int32_t origin) {
    Cursor cursor(self);
    if (origin == 0) cursor.pos = cursor.object.base.begin;
    else if (origin == 2) cursor.pos = cursor.object.base.end;
    else if (origin != 1) return cursor.pos;
    const auto next = static_cast<std::int64_t>(cursor.pos) + delta;
    cursor.pos = static_cast<std::int32_t>(std::clamp<std::int64_t>(next, cursor.object.base.begin, cursor.object.base.end));
    cursor.Publish(self);
    return cursor.pos;
}

std::int32_t APS5_VABI _ZN6icu_6822UCharCharacterIterator6move32EiNS_17CharacterIterator7EOriginE_nid_postfix(void* self, std::int32_t delta, std::int32_t origin) {
    Cursor cursor(self);
    if (origin == 0) cursor.pos = cursor.object.base.begin;
    else if (origin == 2) cursor.pos = cursor.object.base.end;
    else if (origin != 1) return cursor.pos;
    while (delta > 0 && cursor.pos < cursor.object.base.end) {
        cursor.Read(true);
        --delta;
    }
    while (delta < 0 && cursor.pos > cursor.object.base.begin) {
        cursor.Back();
        ++delta;
    }
    cursor.Publish(self);
    return cursor.pos;
}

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
