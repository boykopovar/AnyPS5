// Derived from icu4c/source/common/ustrenum.cpp and unistr.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/ustrenum.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp
//
// The upstream files' notices, verbatim (ustrenum.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (c) 2002-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.
// unistr.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/StringEnumerationObject.hpp"
#include "prx/libSceIcu/Api.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Enumeration.hpp"
#include "prx/libSceIcu/Invariant.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace {

using Slot = const void*;

constexpr std::int32_t MemoryAllocationError = 7;

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr std::int16_t BufferIsReadonly = 8;
constexpr std::int16_t OpenGetBuffer = 16;
constexpr std::int16_t AllStorageFlags = 0x1f;
constexpr int LengthShift = 5;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int16_t LengthIsLarge = static_cast<std::int16_t>(0xffe0);
constexpr std::int32_t StackCapacity = 27;
constexpr std::int32_t MaxCapacity = 0x7ffffff5;
constexpr std::int32_t GrowSize = 128;

constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t CapacityOffset = 16;
constexpr std::size_t ArrayOffset = 24;

constexpr std::size_t DeletingDestructorSlot = 1;
constexpr std::size_t CountSlot = 4;
constexpr std::size_t NextSlot = 5;
constexpr std::size_t UnicodeNextSlot = 6;
constexpr std::size_t StringNextSlot = 7;
constexpr std::size_t ResetSlot = 8;
constexpr std::size_t EqualsSlot = 9;
constexpr std::size_t EnumerationSlots = 11;
constexpr std::size_t StringSlots = 11;

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

struct StringField {
    alignas(8) unsigned char raw[64];
};

struct Base {
    const Slot* vtable;
    StringField unistr;
    char charsBuffer[32];
    char* chars;
    std::int32_t charsCapacity;
};

struct Wrapper {
    Base base;
    UEnumeration* uenum;
};

static_assert(sizeof(StringField) == 64);
static_assert(sizeof(Base) == 120 && offsetof(Base, unistr) == 8 && offsetof(Base, charsBuffer) == 72 && offsetof(Base, chars) == 104 &&
              offsetof(Base, charsCapacity) == 112);
static_assert(sizeof(Wrapper) == 128 && offsetof(Wrapper, uenum) == 120);

char uStringEnumerationClassId;

template <typename TObject>
TObject Read(const void* address, const char* caller) {
    TObject object{};
    if (!address || !GuestCopyIn_nid_no_patch(&object, address, sizeof(object))) GuestFault_nid_no_patch(caller);
    return object;
}

template <typename TObject>
void Write(void* address, const TObject& object, const char* caller) {
    if (!address || !GuestCopyOut_nid_no_patch(address, &object, sizeof(object))) GuestFault_nid_no_patch(caller);
}

template <typename TObject>
TObject ReadAt(const void* object, std::size_t offset, const char* caller) {
    if (!object) GuestFault_nid_no_patch(caller);
    return Read<TObject>(static_cast<const unsigned char*>(object) + offset, caller);
}

template <typename TObject>
void WriteAt(void* object, std::size_t offset, const TObject& value, const char* caller) {
    if (!object) GuestFault_nid_no_patch(caller);
    Write(static_cast<unsigned char*>(object) + offset, value, caller);
}

bool Failed(const std::int32_t* status, const char* caller) {
    return Read<std::int32_t>(status, caller) > 0;
}

template <typename TFunction>
Slot At(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

Slot Pure() {
    return At(&__cxa_pure_virtual_nid_postfix);
}

template <typename TFunction>
TFunction Virtual(const void* object, std::size_t slot, const char* caller) {
    const auto* vtable = Read<const Slot*>(object, caller);
    const auto function = Read<Slot>(vtable + slot, caller);
    if (!function) GuestFault_nid_no_patch(caller);
    return reinterpret_cast<TFunction>(const_cast<void*>(function));
}

const void* TypeInfo(const Slot* vtable, const char* caller) {
    return Read<const void*>(vtable - 1, caller);
}

void* Unistr(const void* self) {
    return const_cast<unsigned char*>(static_cast<const unsigned char*>(self)) + offsetof(Base, unistr);
}

char* CharsBuffer(const void* self) {
    return const_cast<char*>(static_cast<const char*>(self)) + offsetof(Base, charsBuffer);
}

struct Text {
    unsigned char* address;
    StringField raw;
    const char* caller;
};

template <typename T>
T Field(const StringField& string, std::size_t offset) {
    T value{};
    std::memcpy(&value, string.raw + offset, sizeof(value));
    return value;
}

template <typename T>
void SetField(StringField& string, std::size_t offset, T value) {
    std::memcpy(string.raw + offset, &value, sizeof(value));
}

std::int16_t Flags(const StringField& string) {
    return Field<std::int16_t>(string, FlagsOffset);
}

void SetFlags(StringField& string, std::int16_t flags) {
    SetField(string, FlagsOffset, flags);
}

char16_t* Array(const StringField& string) {
    return Field<char16_t*>(string, ArrayOffset);
}

std::int32_t Length(const StringField& string) {
    const std::int16_t flags = Flags(string);
    return flags >= 0 ? flags >> LengthShift : Field<std::int32_t>(string, LongLengthOffset);
}

std::int32_t Capacity(const StringField& string) {
    return (Flags(string) & UsingStackBuffer) ? StackCapacity : Field<std::int32_t>(string, CapacityOffset);
}

void SetLength(StringField& string, std::int32_t length) {
    if (length <= MaxShortLength) {
        SetFlags(string, static_cast<std::int16_t>((Flags(string) & AllStorageFlags) | (length << LengthShift)));
    } else {
        SetFlags(string, static_cast<std::int16_t>(Flags(string) | LengthIsLarge));
        SetField(string, LongLengthOffset, length);
    }
}

bool Writable(const StringField& string) {
    return !(Flags(string) & (OpenGetBuffer | IsBogus));
}

Text LoadText(void* address, const char* caller) {
    return {static_cast<unsigned char*>(address), Read<StringField>(address, caller), caller};
}

void StoreText(const Text& text) {
    Write(text.address, text.raw, text.caller);
}

char16_t* Units(const Text& text) {
    if (Flags(text.raw) & UsingStackBuffer) return reinterpret_cast<char16_t*>(text.address + StackOffset);
    return Array(text.raw);
}

std::vector<char16_t> ReadGuestUnits(const char16_t* units, std::int32_t count, const char* caller) {
    std::vector<char16_t> result(static_cast<std::size_t>(std::max(count, 0)));
    if (!result.empty() && !GuestCopyIn_nid_no_patch(result.data(), units, result.size() * sizeof(char16_t))) GuestFault_nid_no_patch(caller);
    return result;
}

std::vector<char16_t> ReadStackUnits(const StringField& string, std::int32_t count, const char* caller) {
    if (count < 0 || count > StackCapacity) GuestFault_nid_no_patch(caller);
    std::vector<char16_t> result(static_cast<std::size_t>(count));
    if (count > 0) std::memcpy(result.data(), string.raw + StackOffset, result.size() * sizeof(char16_t));
    return result;
}

void WriteUnits(Text& text, std::int32_t start, const char16_t* units, std::int32_t count) {
    if (count <= 0) return;
    if (Flags(text.raw) & UsingStackBuffer) {
        if (start < 0 || count > StackCapacity - start) GuestFault_nid_no_patch(text.caller);
        std::memcpy(text.raw.raw + StackOffset + static_cast<std::size_t>(start) * sizeof(char16_t), units, static_cast<std::size_t>(count) * sizeof(char16_t));
    } else if (!GuestCopyOut_nid_no_patch(Array(text.raw) + start, units, static_cast<std::size_t>(count) * sizeof(char16_t))) {
        GuestFault_nid_no_patch(text.caller);
    }
}

std::int32_t* ReferenceCount(const char16_t* array) {
    return reinterpret_cast<std::int32_t*>(const_cast<char16_t*>(array)) - 1;
}

std::int32_t References(const char16_t* array, std::int32_t delta, const char* caller) {
    const auto references = Icu::UnicodeStringReferences_nid_no_patch(array, delta);
    if (!references) GuestFault_nid_no_patch(caller);
    return *references;
}

std::int32_t RefCount(const StringField& string, const char* caller) {
    return References(Array(string), 0, caller);
}

void AddRef(const StringField& string, const char* caller) {
    References(Array(string), 1, caller);
}

std::int32_t RemoveRef(char16_t* array, const char* caller) {
    return References(array, -1, caller);
}

void ReleaseArray(const StringField& string, const char* caller) {
    if ((Flags(string) & RefCounted) && RemoveRef(Array(string), caller) == 0) uprv_free_nid_postfix(ReferenceCount(Array(string)));
}

void SetToBogus(Text& text) {
    ReleaseArray(text.raw, text.caller);
    SetFlags(text.raw, IsBogus);
    SetField<char16_t*>(text.raw, ArrayOffset, nullptr);
    SetField<std::int32_t>(text.raw, CapacityOffset, 0);
}

bool BufferWritable(const StringField& string, const char* caller) {
    const std::int16_t flags = Flags(string);
    return !(flags & (OpenGetBuffer | IsBogus | BufferIsReadonly)) && (!(flags & RefCounted) || RefCount(string, caller) == 1);
}

bool Allocate(Text& text, std::int32_t capacity) {
    if (capacity <= StackCapacity) {
        SetFlags(text.raw, UsingStackBuffer);
        return true;
    }
    if (capacity <= MaxCapacity) {
        std::size_t bytes = sizeof(std::int32_t) + (static_cast<std::size_t>(capacity) + 1) * sizeof(char16_t);
        bytes = (bytes + 15) & ~std::size_t{15};
        auto* memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
        if (memory) {
            Write(memory, std::int32_t{1}, text.caller);
            SetField(text.raw, ArrayOffset, reinterpret_cast<char16_t*>(memory + 1));
            SetField(text.raw, CapacityOffset, static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t)));
            SetFlags(text.raw, RefCounted);
            return true;
        }
    }
    SetFlags(text.raw, IsBogus);
    SetField<char16_t*>(text.raw, ArrayOffset, nullptr);
    SetField<std::int32_t>(text.raw, CapacityOffset, 0);
    return false;
}

std::int32_t GrowCapacity(std::int32_t newLength) {
    const std::int32_t growSize = (newLength >> 2) + GrowSize;
    return growSize <= MaxCapacity - newLength ? newLength + growSize : MaxCapacity;
}

bool CloneArrayIfNeeded(Text& text, std::int32_t newCapacity, std::int32_t growCapacity = -1, bool copyArray = true, std::int32_t** bufferToDelete = nullptr) {
    if (newCapacity == -1) newCapacity = Capacity(text.raw);
    if (!Writable(text.raw)) return false;
    const std::int16_t flags = Flags(text.raw);
    if (!(flags & BufferIsReadonly) && !((flags & RefCounted) && RefCount(text.raw, text.caller) > 1) && newCapacity <= Capacity(text.raw)) return true;
    if (growCapacity < 0) {
        growCapacity = newCapacity;
    } else if (newCapacity <= StackCapacity && growCapacity > StackCapacity) {
        growCapacity = StackCapacity;
    }
    const StringField saved = text.raw;
    const std::int32_t oldLength = Length(saved);
    const bool copyStack = (flags & UsingStackBuffer) && copyArray && growCapacity > StackCapacity;
    char16_t* oldArray = (flags & UsingStackBuffer) ? nullptr : Array(saved);
    if (Allocate(text, growCapacity) || (newCapacity < growCapacity && Allocate(text, newCapacity))) {
        if (copyArray) {
            const std::int32_t minLength = std::min(oldLength, Capacity(text.raw));
            if (copyStack) {
                const auto old = ReadStackUnits(saved, minLength, text.caller);
                WriteUnits(text, 0, old.data(), minLength);
            } else if (oldArray) {
                const auto old = ReadGuestUnits(oldArray, minLength, text.caller);
                WriteUnits(text, 0, old.data(), minLength);
            }
            SetLength(text.raw, minLength);
        } else {
            SetFlags(text.raw, static_cast<std::int16_t>(Flags(text.raw) & AllStorageFlags));
        }
        if ((flags & RefCounted) && RemoveRef(oldArray, text.caller) == 0) {
            if (bufferToDelete) {
                *bufferToDelete = ReferenceCount(oldArray);
            } else {
                uprv_free_nid_postfix(ReferenceCount(oldArray));
            }
        }
        return true;
    }
    if (!(flags & UsingStackBuffer)) SetField(text.raw, ArrayOffset, oldArray);
    SetFlags(text.raw, flags);
    SetToBogus(text);
    return false;
}

void Append(Text& text, const char16_t* units, std::int32_t count) {
    if (!Writable(text.raw) || count == 0 || !units) return;
    if (count < 0 && (count = u_strlen_nid_postfix(units)) == 0) return;
    const std::int32_t oldLength = Length(text.raw);
    std::int32_t newLength = 0;
    if (__builtin_add_overflow(oldLength, count, &newLength)) {
        SetToBogus(text);
        return;
    }
    const auto source = ReadGuestUnits(units, count, text.caller);
    if ((newLength <= Capacity(text.raw) && BufferWritable(text.raw, text.caller)) || CloneArrayIfNeeded(text, newLength, GrowCapacity(newLength))) {
        WriteUnits(text, oldLength, source.data(), count);
        SetLength(text.raw, newLength);
    }
}

void SetTo(Text& text, const char16_t* units, std::int32_t count) {
    if (Flags(text.raw) & IsBogus) SetFlags(text.raw, UsingStackBuffer);
    if (!Writable(text.raw)) return;
    const std::int32_t oldLength = Length(text.raw);
    if ((Flags(text.raw) & BufferIsReadonly) && count == 0) {
        SetField(text.raw, ArrayOffset, Array(text.raw) + oldLength);
        SetField(text.raw, CapacityOffset, Field<std::int32_t>(text.raw, CapacityOffset) - oldLength);
        SetLength(text.raw, 0);
        return;
    }
    if (oldLength == 0) {
        Append(text, units, count);
        return;
    }
    if (!units) {
        count = 0;
    } else if (count < 0) {
        count = u_strlen_nid_postfix(units);
    }
    const auto source = ReadGuestUnits(units, count, text.caller);
    std::int32_t* bufferToDelete = nullptr;
    if (!CloneArrayIfNeeded(text, count, GrowCapacity(count), false, &bufferToDelete)) return;
    WriteUnits(text, 0, source.data(), count);
    SetLength(text.raw, count);
    if (bufferToDelete) uprv_free_nid_postfix(bufferToDelete);
}

void Assign(void* destination, const void* source, const char* caller) {
    if (destination == source) return;
    Text text = LoadText(destination, caller);
    const auto from = Read<StringField>(source, caller);
    const std::int16_t flags = Flags(from);
    if (flags & IsBogus) {
        SetToBogus(text);
        StoreText(text);
        return;
    }
    ReleaseArray(text.raw, caller);
    if ((flags >> LengthShift) == 0) {
        SetFlags(text.raw, UsingStackBuffer);
        StoreText(text);
        return;
    }
    SetFlags(text.raw, flags);
    switch (flags & AllStorageFlags) {
    case UsingStackBuffer: {
        const auto units = ReadStackUnits(from, flags >> LengthShift, caller);
        WriteUnits(text, 0, units.data(), static_cast<std::int32_t>(units.size()));
        break;
    }
    case RefCounted:
        AddRef(from, caller);
        SetField(text.raw, ArrayOffset, Array(from));
        SetField(text.raw, CapacityOffset, Field<std::int32_t>(from, CapacityOffset));
        if (flags < 0) SetField(text.raw, LongLengthOffset, Field<std::int32_t>(from, LongLengthOffset));
        break;
    case BufferIsReadonly:
    case 0: {
        const std::int32_t length = Length(from);
        if (Allocate(text, length)) {
            const auto units = ReadGuestUnits(Array(from), length, caller);
            WriteUnits(text, 0, units.data(), length);
            SetLength(text.raw, length);
            break;
        }
        [[fallthrough]];
    }
    default:
        SetFlags(text.raw, IsBogus);
        SetField<char16_t*>(text.raw, ArrayOffset, nullptr);
        SetField<std::int32_t>(text.raw, CapacityOffset, 0);
        break;
    }
    StoreText(text);
}

const char16_t* TerminatedBuffer(Text& text) {
    if (!Writable(text.raw)) return nullptr;
    const std::int32_t length = Length(text.raw);
    constexpr char16_t terminator = 0;
    if (length < Capacity(text.raw)) {
        if (Flags(text.raw) & BufferIsReadonly) {
            if (Read<char16_t>(Array(text.raw) + length, text.caller) == 0) return Array(text.raw);
        } else if (!(Flags(text.raw) & RefCounted) || RefCount(text.raw, text.caller) == 1) {
            WriteUnits(text, length, &terminator, 1);
            StoreText(text);
            return Units(text);
        }
    }
    if (length < std::numeric_limits<std::int32_t>::max() && CloneArrayIfNeeded(text, length + 1)) {
        WriteUnits(text, length, &terminator, 1);
        StoreText(text);
        return Units(text);
    }
    StoreText(text);
    return nullptr;
}

std::int32_t CharsLength(const char* chars, const char* caller) {
    std::int32_t length = 0;
    while (Read<char>(chars + length, caller) != 0) {
        if (length == std::numeric_limits<std::int32_t>::max()) GuestFault_nid_no_patch(caller);
        ++length;
    }
    return length;
}

void EnsureCharsCapacity(void* self, std::int32_t capacity, std::int32_t* status, const char* caller) {
    if (Failed(status, caller)) return;
    const auto charsCapacity = ReadAt<std::int32_t>(self, offsetof(Base, charsCapacity), caller);
    if (capacity <= charsCapacity) return;
    const std::int64_t grown = std::int64_t{charsCapacity} + charsCapacity / 2;
    if (grown <= std::numeric_limits<std::int32_t>::max() && capacity < grown) capacity = static_cast<std::int32_t>(grown);
    char* chars = ReadAt<char*>(self, offsetof(Base, chars), caller);
    if (chars != CharsBuffer(self)) uprv_free_nid_postfix(chars);
    chars = static_cast<char*>(uprv_malloc_nid_postfix(static_cast<std::size_t>(capacity)));
    if (!chars) {
        WriteAt(self, offsetof(Base, chars), CharsBuffer(self), caller);
        WriteAt(self, offsetof(Base, charsCapacity), static_cast<std::int32_t>(sizeof(Base::charsBuffer)), caller);
        Write(status, MemoryAllocationError, caller);
    } else {
        WriteAt(self, offsetof(Base, chars), chars, caller);
        WriteAt(self, offsetof(Base, charsCapacity), capacity, caller);
    }
}

void* SetChars(void* self, const char* chars, std::int32_t length, std::int32_t* status, const char* caller) {
    if (Failed(status, caller) || !chars) return nullptr;
    if (length < 0) length = CharsLength(chars, caller);
    Text text = LoadText(Unistr(self), caller);
    if (length < std::numeric_limits<std::int32_t>::max() && CloneArrayIfNeeded(text, length + 1)) {
        SetFlags(text.raw, static_cast<std::int16_t>((Flags(text.raw) | OpenGetBuffer) & AllStorageFlags));
        std::vector<char> bytes(static_cast<std::size_t>(length));
        if (!bytes.empty() && !GuestCopyIn_nid_no_patch(bytes.data(), chars, bytes.size())) GuestFault_nid_no_patch(caller);
        std::vector<char16_t> units(bytes.size() + 1, 0);
        std::transform(bytes.begin(), bytes.end(), units.begin(), [](char c) { return static_cast<char16_t>(static_cast<std::uint8_t>(c)); });
        WriteUnits(text, 0, units.data(), length + 1);
        SetLength(text.raw, std::min(length, Capacity(text.raw)));
        SetFlags(text.raw, static_cast<std::int16_t>(Flags(text.raw) & ~OpenGetBuffer));
        StoreText(text);
        return Unistr(self);
    }
    StoreText(text);
    Write(status, MemoryAllocationError, caller);
    return nullptr;
}

const void* StringNext(void* self, std::int32_t* status, const char* caller) {
    return Virtual<const void*(APS5_VABI*)(void*, std::int32_t*)>(self, StringNextSlot, caller)(self, status);
}

void Construct(void* self, const Slot* vtable, const char* caller);

void Destroy(void* self, const char* caller);

void DestroyWrapper(void* self, const char* caller);

const Vtable<StringSlots>& StringTable() {
    static const Vtable<StringSlots> table{
        0,
        nullptr,
        {At(&_ZN6icu_6813UnicodeStringD1Ev_nid_postfix), At(&_ZN6icu_6813UnicodeStringD0Ev_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix), At(&_ZNK6icu_6813UnicodeString14extractBetweenEiiRS0__nid_postfix),
         At(&_ZN6icu_6813UnicodeString20handleReplaceBetweenEiiRKS0__nid_postfix), At(&_ZN6icu_6813UnicodeString4copyEiii_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString11hasMetaDataEv_nid_postfix), At(&_ZNK6icu_6813UnicodeString5cloneEv_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString9getLengthEv_nid_postfix), At(&_ZNK6icu_6813UnicodeString9getCharAtEi_nid_postfix),
         At(&_ZNK6icu_6813UnicodeString11getChar32AtEi_nid_postfix)}};
    return table;
}

const Vtable<EnumerationSlots>& BaseTable() {
    static const Vtable<EnumerationSlots> table{
        0,
        nullptr,
        {At(&_ZN6icu_6817StringEnumerationD1Ev_nid_postfix), At(&_ZN6icu_6817StringEnumerationD0Ev_nid_postfix),
         At(&_ZNK6icu_687UObject17getDynamicClassIDEv_nid_postfix), At(&_ZNK6icu_6817StringEnumeration5cloneEv_nid_postfix), Pure(),
         At(&_ZN6icu_6817StringEnumeration4nextEPiR10UErrorCode_nid_postfix), At(&_ZN6icu_6817StringEnumeration5unextEPiR10UErrorCode_nid_postfix),
         At(&_ZN6icu_6817StringEnumeration5snextER10UErrorCode_nid_postfix), Pure(), At(&_ZNK6icu_6817StringEnumerationeqERKS0__nid_postfix),
         At(&_ZNK6icu_6817StringEnumerationneERKS0__nid_postfix)}};
    return table;
}

const Vtable<EnumerationSlots>& WrapperTable() {
    static const Vtable<EnumerationSlots> table{
        0,
        nullptr,
        {At(&_ZN6icu_6818UStringEnumerationD1Ev_nid_postfix), At(&_ZN6icu_6818UStringEnumerationD0Ev_nid_postfix),
         At(&_ZNK6icu_6818UStringEnumeration17getDynamicClassIDEv_nid_postfix), At(&_ZNK6icu_6817StringEnumeration5cloneEv_nid_postfix),
         At(&_ZNK6icu_6818UStringEnumeration5countER10UErrorCode_nid_postfix), At(&_ZN6icu_6818UStringEnumeration4nextEPiR10UErrorCode_nid_postfix),
         At(&_ZN6icu_6817StringEnumeration5unextEPiR10UErrorCode_nid_postfix), At(&_ZN6icu_6818UStringEnumeration5snextER10UErrorCode_nid_postfix),
         At(&_ZN6icu_6818UStringEnumeration5resetER10UErrorCode_nid_postfix), At(&_ZNK6icu_6817StringEnumerationeqERKS0__nid_postfix),
         At(&_ZNK6icu_6817StringEnumerationneERKS0__nid_postfix)}};
    return table;
}

void Construct(void* self, const Slot* vtable, const char* caller) {
    WriteAt(self, offsetof(Base, vtable), vtable, caller);
    WriteAt<const Slot*>(self, offsetof(Base, unistr), StringTable().slots, caller);
    WriteAt(self, offsetof(Base, unistr) + FlagsOffset, UsingStackBuffer, caller);
    WriteAt(self, offsetof(Base, chars), CharsBuffer(self), caller);
    WriteAt(self, offsetof(Base, charsCapacity), static_cast<std::int32_t>(sizeof(Base::charsBuffer)), caller);
}

void Destroy(void* self, const char* caller) {
    WriteAt<const Slot*>(self, offsetof(Base, vtable), BaseTable().slots, caller);
    char* chars = ReadAt<char*>(self, offsetof(Base, chars), caller);
    if (chars && chars != CharsBuffer(self)) uprv_free_nid_postfix(chars);
    ReleaseArray(Read<StringField>(Unistr(self), caller), caller);
}

void DestroyWrapper(void* self, const char* caller) {
    WriteAt<const Slot*>(self, offsetof(Base, vtable), WrapperTable().slots, caller);
    uenum_close_nid_postfix(ReadAt<UEnumeration*>(self, offsetof(Wrapper, uenum), caller));
    Destroy(self, caller);
}

void* Context(UEnumeration* enumeration, const char* caller) {
    return ReadAt<void*>(enumeration, offsetof(UEnumeration, context), caller);
}

void DeleteObject(void* object, const char* caller) {
    if (object) Virtual<void(APS5_VABI*)(void*)>(object, DeletingDestructorSlot, caller)(object);
}

void APS5_VABI WrappedClose(UEnumeration* enumeration) {
    DeleteObject(Context(enumeration, __func__), __func__);
    uprv_free_nid_postfix(enumeration);
}

std::int32_t APS5_VABI WrappedCount(UEnumeration* enumeration, std::int32_t* status) {
    void* object = Context(enumeration, __func__);
    return Virtual<std::int32_t(APS5_VABI*)(const void*, std::int32_t*)>(object, CountSlot, __func__)(object, status);
}

const char16_t* APS5_VABI WrappedUnicodeNext(UEnumeration* enumeration, std::int32_t* resultLength, std::int32_t* status) {
    void* object = Context(enumeration, __func__);
    return Virtual<const char16_t*(APS5_VABI*)(void*, std::int32_t*, std::int32_t*)>(object, UnicodeNextSlot, __func__)(object, resultLength, status);
}

const char* APS5_VABI WrappedNext(UEnumeration* enumeration, std::int32_t* resultLength, std::int32_t* status) {
    void* object = Context(enumeration, __func__);
    return Virtual<const char*(APS5_VABI*)(void*, std::int32_t*, std::int32_t*)>(object, NextSlot, __func__)(object, resultLength, status);
}

void APS5_VABI WrappedReset(UEnumeration* enumeration, std::int32_t* status) {
    void* object = Context(enumeration, __func__);
    Virtual<void(APS5_VABI*)(void*, std::int32_t*)>(object, ResetSlot, __func__)(object, status);
}

}

const void* const* Icu::UnicodeStringVtable_nid_no_patch() {
    return StringTable().slots;
}

std::optional<std::int32_t> Icu::UnicodeStringReferences_nid_no_patch(const char16_t* array, std::int32_t delta) {
    if (!array) return std::nullopt;
    auto* count = reinterpret_cast<std::int32_t*>(const_cast<char16_t*>(array)) - 1;
    if (reinterpret_cast<std::uintptr_t>(count) % std::atomic_ref<std::int32_t>::required_alignment != 0) return std::nullopt;
    if (delta == 0) {
        if (!GuestReadable_nid_no_patch(count, sizeof(*count))) return std::nullopt;
        return std::atomic_ref<std::int32_t>(*count).load(std::memory_order_acquire);
    }
    const GuestArena::HostWrite guard(count, sizeof(*count));
    if (!guard.Open() || !GuestWritable_nid_no_patch(count, sizeof(*count))) return std::nullopt;
    return std::atomic_ref<std::int32_t>(*count).fetch_add(delta) + delta;
}

extern "C" {

void APS5_VABI _ZN6icu_6817StringEnumerationC2Ev_nid_postfix(void* self) {
    Construct(self, BaseTable().slots, __func__);
}

void APS5_VABI _ZN6icu_6817StringEnumerationD2Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_6817StringEnumerationD1Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_6817StringEnumerationD0Ev_nid_postfix(void* self) {
    Destroy(self, __func__);
    uprv_free_nid_postfix(self);
}

void* APS5_VABI _ZNK6icu_6817StringEnumeration5cloneEv_nid_postfix(const void*) {
    return nullptr;
}

const char* APS5_VABI _ZN6icu_6817StringEnumeration4nextEPiR10UErrorCode_nid_postfix(void* self, std::int32_t* resultLength, std::int32_t* status) {
    const void* string = StringNext(self, status, __func__);
    if (Failed(status, __func__) || !string) return nullptr;
    Assign(Unistr(self), string, __func__);
    const auto text = Read<StringField>(Unistr(self), __func__);
    const std::int32_t length = Length(text);
    EnsureCharsCapacity(self, length + 1, status, __func__);
    if (Failed(status, __func__)) return nullptr;
    if (resultLength) Write(resultLength, length, __func__);
    char* chars = ReadAt<char*>(self, offsetof(Base, chars), __func__);
    const auto capacity = ReadAt<std::int32_t>(self, offsetof(Base, charsCapacity), __func__);
    if (capacity < 0 || (capacity > 0 && !chars)) return chars;
    const char16_t* units = (Flags(text) & UsingStackBuffer) ? reinterpret_cast<const char16_t*>(static_cast<unsigned char*>(Unistr(self)) + StackOffset) : Array(text);
    if (length <= capacity) u_UCharsToChars_nid_postfix(units, chars, length);
    if (length < capacity) Write(chars + length, '\0', __func__);
    return chars;
}

const char16_t* APS5_VABI _ZN6icu_6817StringEnumeration5unextEPiR10UErrorCode_nid_postfix(void* self, std::int32_t* resultLength, std::int32_t* status) {
    const void* string = StringNext(self, status, __func__);
    if (Failed(status, __func__) || !string) return nullptr;
    Assign(Unistr(self), string, __func__);
    Text text = LoadText(Unistr(self), __func__);
    if (resultLength) Write(resultLength, Length(text.raw), __func__);
    return TerminatedBuffer(text);
}

const void* APS5_VABI _ZN6icu_6817StringEnumeration5snextER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    std::int32_t length = 0;
    const char* chars = Virtual<const char*(APS5_VABI*)(void*, std::int32_t*, std::int32_t*)>(self, NextSlot, __func__)(self, &length, status);
    return SetChars(self, chars, length, status, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6817StringEnumerationeqERKS0__nid_postfix(const void* self, const void* that) {
    const auto* first = Read<const Slot*>(self, __func__);
    const auto* second = Read<const Slot*>(that, __func__);
    if (first == second) return 1;
    const void* typeInfo = TypeInfo(first, __func__);
    return typeInfo && typeInfo == TypeInfo(second, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6817StringEnumerationneERKS0__nid_postfix(const void* self, const void* that) {
    return !Virtual<std::int8_t(APS5_VABI*)(const void*, const void*)>(self, EqualsSlot, __func__)(self, that);
}

void APS5_VABI _ZN6icu_6817StringEnumeration19ensureCharsCapacityEiR10UErrorCode_nid_postfix(void* self, std::int32_t capacity, std::int32_t* status) {
    EnsureCharsCapacity(self, capacity, status, __func__);
}

void* APS5_VABI _ZN6icu_6817StringEnumeration8setCharsEPKciR10UErrorCode_nid_postfix(void* self, const char* chars, std::int32_t length, std::int32_t* status) {
    return SetChars(self, chars, length, status, __func__);
}

void APS5_VABI _ZN6icu_6818UStringEnumerationC2EP12UEnumeration_nid_postfix(void* self, UEnumeration* enumeration) {
    Construct(self, WrapperTable().slots, __func__);
    WriteAt(self, offsetof(Wrapper, uenum), enumeration, __func__);
}

void APS5_VABI _ZN6icu_6818UStringEnumerationC1EP12UEnumeration_nid_postfix(void* self, UEnumeration* enumeration) {
    _ZN6icu_6818UStringEnumerationC2EP12UEnumeration_nid_postfix(self, enumeration);
}

void APS5_VABI _ZN6icu_6818UStringEnumerationD2Ev_nid_postfix(void* self) {
    DestroyWrapper(self, __func__);
}

void APS5_VABI _ZN6icu_6818UStringEnumerationD1Ev_nid_postfix(void* self) {
    DestroyWrapper(self, __func__);
}

void APS5_VABI _ZN6icu_6818UStringEnumerationD0Ev_nid_postfix(void* self) {
    DestroyWrapper(self, __func__);
    uprv_free_nid_postfix(self);
}

std::int32_t APS5_VABI _ZNK6icu_6818UStringEnumeration5countER10UErrorCode_nid_postfix(const void* self, std::int32_t* status) {
    return uenum_count_nid_postfix(ReadAt<UEnumeration*>(self, offsetof(Wrapper, uenum), __func__), status);
}

const char* APS5_VABI _ZN6icu_6818UStringEnumeration4nextEPiR10UErrorCode_nid_postfix(void* self, std::int32_t* resultLength, std::int32_t* status) {
    return uenum_next_nid_postfix(ReadAt<UEnumeration*>(self, offsetof(Wrapper, uenum), __func__), resultLength, status);
}

const void* APS5_VABI _ZN6icu_6818UStringEnumeration5snextER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    std::int32_t length = 0;
    const char16_t* units = uenum_unext_nid_postfix(ReadAt<UEnumeration*>(self, offsetof(Wrapper, uenum), __func__), &length, status);
    if (!units || Failed(status, __func__)) return nullptr;
    Text text = LoadText(Unistr(self), __func__);
    SetTo(text, units, length);
    StoreText(text);
    return Unistr(self);
}

void APS5_VABI _ZN6icu_6818UStringEnumeration5resetER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    uenum_reset_nid_postfix(ReadAt<UEnumeration*>(self, offsetof(Wrapper, uenum), __func__), status);
}

const void* APS5_VABI _ZNK6icu_6818UStringEnumeration17getDynamicClassIDEv_nid_postfix(const void*) {
    return _ZN6icu_6818UStringEnumeration16getStaticClassIDEv_nid_postfix();
}

const void* APS5_VABI _ZN6icu_6818UStringEnumeration16getStaticClassIDEv_nid_postfix() {
    return &uStringEnumerationClassId;
}

void* APS5_VABI _ZN6icu_6818UStringEnumeration16fromUEnumerationEP12UEnumerationR10UErrorCode_nid_postfix(UEnumeration* enumeration, std::int32_t* status) {
    if (Failed(status, __func__)) {
        uenum_close_nid_postfix(enumeration);
        return nullptr;
    }
    void* self = uprv_malloc_nid_postfix(sizeof(Wrapper));
    if (!self) {
        Write(status, MemoryAllocationError, __func__);
        uenum_close_nid_postfix(enumeration);
        return nullptr;
    }
    _ZN6icu_6818UStringEnumerationC1EP12UEnumeration_nid_postfix(self, enumeration);
    return self;
}

UEnumeration* APS5_VABI uenum_openFromStringEnumeration_nid_postfix(void* adopted, std::int32_t* status) {
    UEnumeration* result = nullptr;
    if (!Failed(status, __func__) && adopted) {
        result = static_cast<UEnumeration*>(uprv_malloc_nid_postfix(sizeof(UEnumeration)));
        if (!result) {
            Write(status, MemoryAllocationError, __func__);
        } else {
            Write(result, UEnumeration{nullptr, adopted, &WrappedClose, &WrappedCount, &WrappedUnicodeNext, &WrappedNext, &WrappedReset}, __func__);
        }
    }
    if (!result) DeleteObject(adopted, __func__);
    return result;
}

}
