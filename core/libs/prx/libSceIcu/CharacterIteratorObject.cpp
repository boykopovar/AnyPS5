// Derived from icu4c/source/common/chariter.cpp, uchriter.cpp, schriter.cpp and unistr.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/chariter.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uchriter.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/schriter.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp
//
// The upstream files' notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2011, International Business Machines
//   Corporation and others.  All Rights Reserved.
//   Copyright (C) 1998-2012, International Business Machines Corporation and
//   others. All Rights Reserved.
// unistr.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/CharacterIteratorObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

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

struct Unistr {
    alignas(8) unsigned char raw[64];
};

struct Strings {
    UChars base;
    Unistr text;
};

static_assert(sizeof(Forward) == 8);
static_assert(sizeof(Base) == 24 && offsetof(Base, textLength) == 8 && offsetof(Base, end) == 20);
static_assert(sizeof(UChars) == 32 && offsetof(UChars, text) == 24);
static_assert(sizeof(Unistr) == 64);
static_assert(sizeof(Strings) == 96 && offsetof(Strings, text) == 32);

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t ShortString = 2;
constexpr std::int16_t LongString = 4;
constexpr std::int16_t ReadonlyAlias = 8;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr std::int16_t AllStorageFlags = 0x1f;
constexpr std::int16_t LengthIsLarge = static_cast<std::int16_t>(0xffe0);
constexpr int LengthShift = 5;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int32_t StackCapacity = 27;
constexpr std::int32_t MaxCapacity = 0x7ffffff5;
constexpr std::int32_t GrowSize = 128;

constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t CapacityOffset = 16;
constexpr std::size_t ArrayOffset = 24;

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
const Vtable<27>& StringsTable();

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

void RequireWritable(void* self, std::size_t bytes) {
    if (!self || !GuestWritable_nid_no_patch(self, bytes)) APS5_INVALID_ARG_EX;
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

template <typename TValue>
TValue Get(const Unistr& string, std::size_t offset) {
    TValue value{};
    std::memcpy(&value, string.raw + offset, sizeof(value));
    return value;
}

template <typename TValue>
void Put(Unistr& string, std::size_t offset, TValue value) {
    std::memcpy(string.raw + offset, &value, sizeof(value));
}

std::int16_t Flags(const Unistr& string) {
    return Get<std::int16_t>(string, FlagsOffset);
}

void SetFlags(Unistr& string, std::int32_t flags) {
    Put(string, FlagsOffset, static_cast<std::int16_t>(flags));
}

std::int32_t Length(const Unistr& string) {
    const std::int16_t flags = Flags(string);
    return flags >= 0 ? flags >> LengthShift : Get<std::int32_t>(string, LongLengthOffset);
}

void SetLength(Unistr& string, std::int32_t length) {
    if (length <= MaxShortLength) {
        SetFlags(string, (Flags(string) & AllStorageFlags) | (length << LengthShift));
    } else {
        SetFlags(string, Flags(string) | LengthIsLarge);
        Put(string, LongLengthOffset, length);
    }
}

char16_t* Array(const Unistr& string) {
    return Get<char16_t*>(string, ArrayOffset);
}

void SetBogus(Unistr& string) {
    SetFlags(string, IsBogus);
    Put<char16_t*>(string, ArrayOffset, nullptr);
    Put<std::int32_t>(string, CapacityOffset, 0);
}

Unistr EmptyString() {
    Unistr string{};
    Put(string, 0, Icu::UnicodeStringVtable_nid_no_patch());
    SetFlags(string, ShortString);
    return string;
}

const char16_t* Buffer(const void* address, const Unistr& string) {
    const std::int16_t flags = Flags(string);
    if (flags & (IsBogus | OpenGetBuffer)) return nullptr;
    if (flags & ShortString) return reinterpret_cast<const char16_t*>(static_cast<const unsigned char*>(address) + StackOffset);
    return Array(string);
}

std::vector<char16_t> Units(const Unistr& string, std::int32_t length) {
    if (length < 0 || ((Flags(string) & ShortString) && length > StackCapacity)) APS5_INVALID_ARG_EX;
    std::vector<char16_t> units(static_cast<std::size_t>(length));
    if (units.empty()) return units;
    if (Flags(string) & ShortString) {
        std::memcpy(units.data(), string.raw + StackOffset, units.size() * sizeof(char16_t));
    } else if (!GuestCopyIn_nid_no_patch(units.data(), Array(string), units.size() * sizeof(char16_t))) {
        APS5_INVALID_ARG_EX;
    }
    return units;
}

void WriteUnits(Unistr& string, const std::vector<char16_t>& units) {
    if (units.empty()) return;
    if (Flags(string) & ShortString) {
        std::memcpy(string.raw + StackOffset, units.data(), units.size() * sizeof(char16_t));
    } else if (!GuestCopyOut_nid_no_patch(Array(string), units.data(), units.size() * sizeof(char16_t))) {
        APS5_INVALID_ARG_EX;
    }
}

std::int32_t* ReferenceCount(const Unistr& string) {
    return reinterpret_cast<std::int32_t*>(Array(string)) - 1;
}

std::int32_t References(const Unistr& string, std::int32_t delta) {
    const auto references = Icu::UnicodeStringReferences_nid_no_patch(Array(string), delta);
    if (!references) APS5_INVALID_ARG_EX;
    return *references;
}

void Release(const Unistr& string) {
    if ((Flags(string) & LongString) && References(string, -1) == 0) uprv_free_nid_postfix(ReferenceCount(string));
}

template <typename TObject>
void Publish(void* self, const TObject& object, const Unistr& added, const Unistr& replaced) {
    try {
        Store(self, object);
    } catch (...) {
        Release(added);
        throw;
    }
    Release(replaced);
}

bool Allocate(Unistr& string, std::int32_t capacity) {
    if (capacity <= StackCapacity) {
        SetFlags(string, ShortString);
        return true;
    }
    if (capacity <= MaxCapacity) {
        std::size_t bytes = sizeof(std::int32_t) + (static_cast<std::size_t>(capacity) + 1) * sizeof(char16_t);
        bytes = (bytes + 15) & ~std::size_t{15};
        if (auto* memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes))) {
            Store(memory, std::int32_t{1});
            Put(string, ArrayOffset, reinterpret_cast<char16_t*>(memory + 1));
            Put(string, CapacityOffset, static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t)));
            SetFlags(string, LongString);
            return true;
        }
    }
    SetBogus(string);
    return false;
}

std::int32_t GrowCapacity(std::int32_t length) {
    const std::int32_t growSize = (length >> 2) + GrowSize;
    return growSize <= MaxCapacity - length ? length + growSize : MaxCapacity;
}

Unistr CopyFrom(Unistr& target, const void* source) {
    const auto from = Load<Unistr>(source);
    const std::int16_t flags = Flags(from);
    const Unistr previous = target;
    if (flags & IsBogus) {
        SetBogus(target);
        return previous;
    }
    if ((flags >> LengthShift) == 0) {
        SetFlags(target, ShortString);
        return previous;
    }
    switch (flags & AllStorageFlags) {
    case ShortString: {
        const auto units = Units(from, flags >> LengthShift);
        SetFlags(target, flags);
        WriteUnits(target, units);
        return previous;
    }
    case LongString:
        References(from, 1);
        SetFlags(target, flags);
        Put(target, ArrayOffset, Array(from));
        Put(target, CapacityOffset, Get<std::int32_t>(from, CapacityOffset));
        if (flags < 0) Put(target, LongLengthOffset, Get<std::int32_t>(from, LongLengthOffset));
        return previous;
    case ReadonlyAlias:
    case 0: {
        const std::int32_t length = Length(from);
        const auto units = length <= MaxCapacity ? Units(from, length) : std::vector<char16_t>{};
        Release(previous);
        if (Allocate(target, length)) {
            WriteUnits(target, units);
            SetLength(target, length);
        }
        return Unistr{};
    }
    default:
        SetBogus(target);
        return previous;
    }
}

void Assign(void* target, const void* source) {
    if (target == source) return;
    auto string = Load<Unistr>(target);
    RequireWritable(target, sizeof(string));
    const Unistr previous = CopyFrom(string, source);
    Publish(target, string, string, previous);
}

bool SameText(const Unistr& first, const Unistr& second) {
    if (Flags(first) & IsBogus) return Flags(second) & IsBogus;
    const std::int32_t length = Length(first);
    return !(Flags(second) & IsBogus) && length == Length(second) && Units(first, length) == Units(second, length);
}

Unistr Temporary(const char16_t* text, std::int32_t length) {
    Unistr string{};
    SetFlags(string, ShortString);
    if (!text || length == 0 || (length < 0 && (length = u_strlen_nid_postfix(text)) == 0)) return string;
    if (length > MaxCapacity) {
        SetBogus(string);
        return string;
    }
    std::vector<char16_t> units(static_cast<std::size_t>(length));
    if (!GuestCopyIn_nid_no_patch(units.data(), text, units.size() * sizeof(char16_t))) APS5_INVALID_ARG_EX;
    if (length > StackCapacity) {
        const std::int32_t growCapacity = GrowCapacity(length);
        if (!Allocate(string, growCapacity) && !(length < growCapacity && Allocate(string, length))) return string;
    }
    WriteUnits(string, units);
    SetLength(string, length);
    return string;
}

void Move(void* target, const Unistr& source) {
    auto string = Load<Unistr>(target);
    const Unistr previous = string;
    const std::int16_t flags = Flags(source);
    SetFlags(string, flags);
    if (flags & ShortString) {
        WriteUnits(string, Units(source, flags >> LengthShift));
    } else {
        Put(string, ArrayOffset, Array(source));
        Put(string, CapacityOffset, Get<std::int32_t>(source, CapacityOffset));
        if (flags < 0) Put(string, LongLengthOffset, Get<std::int32_t>(source, LongLengthOffset));
    }
    Publish(target, string, source, previous);
}

unsigned char* TextOf(void* self) {
    return static_cast<unsigned char*>(self) + offsetof(Strings, text);
}

const unsigned char* TextOf(const void* self) {
    return static_cast<const unsigned char*>(self) + offsetof(Strings, text);
}

void ConstructStrings(void* self, Base base, const void* source) {
    if (!self) APS5_INVALID_ARG_EX;
    Unistr text = EmptyString();
    CopyFrom(text, source);
    base.vtable = StringsTable().slots;
    Publish(self, Strings{UChars{base, Buffer(TextOf(self), text)}, text}, text, Unistr{});
}

const char16_t* SourceBuffer(const void* source, std::int32_t& length) {
    const auto string = Load<Unistr>(source);
    const char16_t* buffer = Buffer(source, string);
    length = TextLength(buffer, Length(string));
    return buffer;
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

const Vtable<27>& StringsTable() {
    static const Vtable<27> table{
        0,
        nullptr,
        {At(&_ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix), At(&_ZN6icu_6823StringCharacterIteratorD0Ev_nid_postfix),
         At(&_ZNK6icu_6823StringCharacterIterator17getDynamicClassIDEv_nid_postfix),
         At(&_ZNK6icu_6823StringCharacterIteratoreqERKNS_24ForwardCharacterIteratorE_nid_postfix),
         At(&_ZNK6icu_6822UCharCharacterIterator8hashCodeEv_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator11nextPostIncEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator13next32PostIncEv_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator7hasNextEv_nid_postfix),
         At(&_ZNK6icu_6823StringCharacterIterator5cloneEv_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator5firstEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator12firstPostIncEv_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator7first32Ev_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator14first32PostIncEv_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator4lastEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator6last32Ev_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator8setIndexEi_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator10setIndex32Ei_nid_postfix), At(&_ZNK6icu_6822UCharCharacterIterator7currentEv_nid_postfix),
         At(&_ZNK6icu_6822UCharCharacterIterator9current32Ev_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator4nextEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator6next32Ev_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator8previousEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator10previous32Ev_nid_postfix), At(&_ZN6icu_6822UCharCharacterIterator11hasPreviousEv_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator4moveEiNS_17CharacterIterator7EOriginE_nid_postfix),
         At(&_ZN6icu_6822UCharCharacterIterator6move32EiNS_17CharacterIterator7EOriginE_nid_postfix),
         At(&_ZN6icu_6823StringCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix)}};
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

void APS5_VABI _ZN6icu_6822UCharCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(void* self, void* result) {
    const auto source = Load<UChars>(self);
    Load<Unistr>(result);
    Move(result, Temporary(source.text, source.base.textLength));
}

const void* APS5_VABI _ZN6icu_6823StringCharacterIterator16getStaticClassIDEv_nid_postfix() {
    return &stringCharacterIteratorClassId;
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1Ev_nid_postfix(void* self) {
    Store(self, Strings{UChars{Base{StringsTable().slots, 0, 0, 0, 0}, nullptr}, EmptyString()});
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2Ev_nid_postfix(void* self) {
    _ZN6icu_6823StringCharacterIteratorC1Ev_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text) {
    std::int32_t length = 0;
    SourceBuffer(text, length);
    ConstructStrings(self, Sized(length), text);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text) {
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringE_nid_postfix(self, text);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEi_nid_postfix(void* self, const void* text, std::int32_t position) {
    std::int32_t length = 0;
    SourceBuffer(text, length);
    ConstructStrings(self, Positioned(length, position), text);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKNS_13UnicodeStringEi_nid_postfix(void* self, const void* text, std::int32_t position) {
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEi_nid_postfix(self, text, position);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEiii_nid_postfix(void* self, const void* text, std::int32_t textBegin,
                                                                                          std::int32_t textEnd, std::int32_t position) {
    std::int32_t length = 0;
    SourceBuffer(text, length);
    ConstructStrings(self, Bounded(length, textBegin, textEnd, position), text);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKNS_13UnicodeStringEiii_nid_postfix(void* self, const void* text, std::int32_t textBegin,
                                                                                          std::int32_t textEnd, std::int32_t position) {
    _ZN6icu_6823StringCharacterIteratorC1ERKNS_13UnicodeStringEiii_nid_postfix(self, text, textBegin, textEnd, position);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC1ERKS0__nid_postfix(void* self, const void* that) {
    ConstructStrings(self, Load<Strings>(that).base.base, TextOf(that));
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorC2ERKS0__nid_postfix(void* self, const void* that) {
    _ZN6icu_6823StringCharacterIteratorC1ERKS0__nid_postfix(self, that);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorD0Ev_nid_postfix(void* self) {
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(self);
    Delete(self);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(void* self) {
    Release(Load<Strings>(self).text);
}

void APS5_VABI _ZN6icu_6823StringCharacterIteratorD2Ev_nid_postfix(void* self) {
    _ZN6icu_6823StringCharacterIteratorD1Ev_nid_postfix(self);
}

void* APS5_VABI _ZN6icu_6823StringCharacterIteratoraSERKS0__nid_postfix(void* self, const void* that) {
    const auto source = Load<Strings>(that);
    auto object = Load<Strings>(self);
    RequireWritable(self, sizeof(object));
    object.base.base.textLength = source.base.base.textLength;
    object.base.base.pos = source.base.base.pos;
    object.base.base.begin = source.base.base.begin;
    object.base.base.end = source.base.base.end;
    Unistr added{};
    Unistr previous{};
    if (self != that) {
        previous = CopyFrom(object.text, TextOf(that));
        added = object.text;
    }
    object.base.text = Buffer(TextOf(self), object.text);
    Publish(self, object, added, previous);
    return self;
}

std::int8_t APS5_VABI _ZNK6icu_6823StringCharacterIteratoreqERKNS_24ForwardCharacterIteratorE_nid_postfix(const void* self, const void* that) {
    if (self == that) return 1;
    const auto first = Load<Strings>(self);
    if (!SameType(first.base.base.vtable, Load<Forward>(that).vtable)) return 0;
    const auto second = Load<Strings>(that);
    return SameText(first.text, second.text) && first.base.base.pos == second.base.base.pos && first.base.base.begin == second.base.base.begin &&
           first.base.base.end == second.base.base.end;
}

void* APS5_VABI _ZNK6icu_6823StringCharacterIterator5cloneEv_nid_postfix(const void* self) {
    const auto source = Load<Strings>(self);
    void* memory = uprv_malloc_nid_postfix(sizeof(Strings));
    if (!memory) return nullptr;
    try {
        ConstructStrings(memory, source.base.base, TextOf(self));
    } catch (...) {
        uprv_free_nid_postfix(memory);
        throw;
    }
    return memory;
}

void APS5_VABI _ZN6icu_6823StringCharacterIterator7setTextERKNS_13UnicodeStringE_nid_postfix(void* self, const void* text) {
    auto object = Load<Strings>(self);
    RequireWritable(self, sizeof(object));
    Unistr added{};
    Unistr previous{};
    if (TextOf(self) != text) {
        previous = CopyFrom(object.text, text);
        added = object.text;
    }
    const char16_t* buffer = Buffer(TextOf(self), object.text);
    std::int32_t length = Length(object.text);
    if (!buffer || length < 0) length = 0;
    object.base.text = buffer;
    object.base.base.textLength = object.base.base.end = length;
    object.base.base.pos = object.base.base.begin = 0;
    Publish(self, object, added, previous);
}

void APS5_VABI _ZN6icu_6823StringCharacterIterator7getTextERNS_13UnicodeStringE_nid_postfix(void* self, void* result) {
    Assign(result, TextOf(static_cast<const void*>(self)));
}

const void* APS5_VABI _ZNK6icu_6823StringCharacterIterator17getDynamicClassIDEv_nid_postfix(const void*) {
    return &stringCharacterIteratorClassId;
}

}
