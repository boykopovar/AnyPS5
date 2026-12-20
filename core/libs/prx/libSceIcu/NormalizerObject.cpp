// Derived from icu4c/source/common/normlzr.cpp and unistr.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/normlzr.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unistr.cpp
//
// The upstream files' notices, verbatim (normlzr.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   COPYRIGHT:
//   Copyright (c) 1996-2012, International Business Machines Corporation and
//   others. All Rights Reserved.
// unistr.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/NormalizerObject.hpp"
#include "prx/libSceIcu/CharacterIteratorObject.hpp"
#include "prx/libSceIcu/ClassIds.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "normalizer2impl.h"
#include "uprops.h"
#include "unicode/normalizer2.h"
#include "unicode/unorm.h"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

using Slot = const void*;

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr std::int16_t ReadonlyAlias = 8;
constexpr std::int16_t AllStorageFlags = 0x1f;
constexpr int LengthShift = 5;
constexpr std::int32_t MaxShortLength = 0x3ff;
constexpr std::int16_t LengthIsLarge = static_cast<std::int16_t>(0xffe0);
constexpr std::int32_t StackCapacity = 27;
constexpr std::int32_t MaxCapacity = 0x7ffffff5;

constexpr std::size_t FlagsOffset = 8;
constexpr std::size_t StackOffset = 10;
constexpr std::size_t LongLengthOffset = 12;
constexpr std::size_t CapacityOffset = 16;
constexpr std::size_t ArrayOffset = 24;

constexpr std::size_t UCharsSize = 32;
constexpr std::size_t DeletingDestructorSlot = 1;
constexpr std::size_t EqualsSlot = 3;
constexpr std::size_t CloneSlot = 8;

struct String {
    alignas(8) unsigned char raw[64];
};

struct Object {
    const Slot* vtable;
    icu::FilteredNormalizer2* filtered;
    const icu::Normalizer2* normalizer;
    std::int32_t mode;
    std::int32_t options;
    void* text;
    std::int32_t currentIndex;
    std::int32_t nextIndex;
    String buffer;
    std::int32_t bufferPos;
};

struct Text {
    const Slot* vtable;
    std::int32_t textLength;
    std::int32_t pos;
    std::int32_t begin;
    std::int32_t end;
};

static_assert(sizeof(String) == 64);
static_assert(sizeof(Object) == 120 && offsetof(Object, mode) == 24 && offsetof(Object, text) == 32 && offsetof(Object, nextIndex) == 44 &&
              offsetof(Object, buffer) == 48 && offsetof(Object, bufferPos) == 112);
static_assert(sizeof(Text) == 24 && offsetof(Text, begin) == 16 && offsetof(Text, end) == 20);

template <std::size_t Count>
struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Slot slots[Count];
};

template <typename TObject>
TObject Load(const void* address) {
    TObject object{};
    if (!address || !GuestCopyIn_nid_no_patch(&object, address, sizeof(object))) APS5_INVALID_ARG_EX;
    return object;
}

template <typename TObject>
void Store(void* address, const TObject& object) {
    if (!address || !GuestWritable_nid_no_patch(address, sizeof(object)) || !GuestCopyOut_nid_no_patch(address, &object, sizeof(object)))
        APS5_INVALID_ARG_EX;
}

template <typename TFunction>
Slot At(TFunction function) {
    return reinterpret_cast<Slot>(function);
}

template <typename TFunction>
TFunction Virtual(const void* object, std::size_t slot) {
    const auto* vtable = Load<const Slot*>(object);
    const auto function = Load<Slot>(vtable + slot);
    if (!function) APS5_INVALID_ARG_EX;
    return reinterpret_cast<TFunction>(const_cast<void*>(function));
}

template <typename T>
T Field(const String& string, std::size_t offset) {
    T value{};
    std::memcpy(&value, string.raw + offset, sizeof(value));
    return value;
}

template <typename T>
void SetField(String& string, std::size_t offset, T value) {
    std::memcpy(string.raw + offset, &value, sizeof(value));
}

std::int16_t Flags(const String& string) {
    return Field<std::int16_t>(string, FlagsOffset);
}

void SetFlags(String& string, std::int16_t flags) {
    SetField(string, FlagsOffset, flags);
}

char16_t* Array(const String& string) {
    return Field<char16_t*>(string, ArrayOffset);
}

std::int32_t Length(const String& string) {
    const std::int16_t flags = Flags(string);
    return flags >= 0 ? flags >> LengthShift : Field<std::int32_t>(string, LongLengthOffset);
}

void SetLength(String& string, std::int32_t length) {
    if (length <= MaxShortLength) {
        SetFlags(string, static_cast<std::int16_t>((Flags(string) & AllStorageFlags) | (length << LengthShift)));
    } else {
        SetFlags(string, static_cast<std::int16_t>(Flags(string) | LengthIsLarge));
        SetField(string, LongLengthOffset, length);
    }
}

void SetBogus(String& string) {
    SetFlags(string, IsBogus);
    SetField<char16_t*>(string, ArrayOffset, nullptr);
    SetField<std::int32_t>(string, CapacityOffset, 0);
}

std::int32_t* ReferenceCount(const String& string) {
    return reinterpret_cast<std::int32_t*>(Array(string)) - 1;
}

std::int32_t AddToReferenceCount(std::int32_t* count, std::int32_t delta) {
    if (reinterpret_cast<std::uintptr_t>(count) % std::atomic_ref<std::int32_t>::required_alignment != 0) APS5_INVALID_ARG_EX;
    const GuestArena::HostWrite guard(count, sizeof(*count));
    if (!guard.Open() || !GuestWritable_nid_no_patch(count, sizeof(*count))) APS5_INVALID_ARG_EX;
    return std::atomic_ref<std::int32_t>(*count).fetch_add(delta, std::memory_order_acq_rel) + delta;
}

void AddReference(const String& string) {
    AddToReferenceCount(ReferenceCount(string), 1);
}

void Release(const String& string) {
    if (!(Flags(string) & RefCounted)) return;
    std::int32_t* count = ReferenceCount(string);
    if (AddToReferenceCount(count, -1) == 0) uprv_free_nid_postfix(count);
}

std::vector<char16_t> Units(const String& string) {
    const std::int32_t length = Length(string);
    if (length <= 0) return {};
    std::vector<char16_t> units(static_cast<std::size_t>(length));
    if (Flags(string) & UsingStackBuffer) {
        if (length > StackCapacity) APS5_INVALID_ARG_EX;
        std::memcpy(units.data(), string.raw + StackOffset, units.size() * sizeof(char16_t));
    } else if (!GuestCopyIn_nid_no_patch(units.data(), Array(string), units.size() * sizeof(char16_t))) {
        APS5_INVALID_ARG_EX;
    }
    return units;
}

bool Allocate(String& string, std::int32_t capacity) {
    if (capacity <= StackCapacity) {
        SetFlags(string, UsingStackBuffer);
        return true;
    }
    if (capacity <= MaxCapacity) {
        std::size_t bytes = sizeof(std::int32_t) + (static_cast<std::size_t>(capacity) + 1) * sizeof(char16_t);
        bytes = (bytes + 15) & ~std::size_t{15};
        auto* memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
        if (memory) {
            Store(memory, std::int32_t{1});
            SetField(string, ArrayOffset, reinterpret_cast<char16_t*>(memory + 1));
            SetField(string, CapacityOffset, static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t)));
            SetFlags(string, RefCounted);
            return true;
        }
    }
    SetBogus(string);
    return false;
}

String EmptyString() {
    String string{};
    SetFlags(string, UsingStackBuffer);
    return string;
}

String CopyString(const String& source) {
    String string = EmptyString();
    const std::int16_t flags = Flags(source);
    if (flags & IsBogus) {
        SetBogus(string);
        return string;
    }
    if ((flags >> LengthShift) == 0) return string;
    SetFlags(string, flags);
    switch (flags & AllStorageFlags) {
    case UsingStackBuffer: {
        const std::int32_t length = flags >> LengthShift;
        if (length < 0 || length > StackCapacity) APS5_INVALID_ARG_EX;
        std::memcpy(string.raw + StackOffset, source.raw + StackOffset, static_cast<std::size_t>(length) * sizeof(char16_t));
        break;
    }
    case RefCounted:
        AddReference(source);
        SetField(string, ArrayOffset, Array(source));
        SetField(string, CapacityOffset, Field<std::int32_t>(source, CapacityOffset));
        if (flags < 0) SetField(string, LongLengthOffset, Field<std::int32_t>(source, LongLengthOffset));
        break;
    case ReadonlyAlias:
    case 0: {
        const std::vector<char16_t> units = Units(source);
        const auto length = static_cast<std::int32_t>(units.size());
        if (Allocate(string, length)) {
            if (Flags(string) & UsingStackBuffer) {
                std::memcpy(string.raw + StackOffset, units.data(), units.size() * sizeof(char16_t));
            } else if (!units.empty() && !GuestCopyOut_nid_no_patch(Array(string), units.data(), units.size() * sizeof(char16_t))) {
                APS5_INVALID_ARG_EX;
            }
            SetLength(string, length);
        }
        break;
    }
    default:
        SetBogus(string);
        break;
    }
    return string;
}

bool SameString(const String& first, const String& second) {
    if (Flags(first) & IsBogus) return (Flags(second) & IsBogus) != 0;
    return !(Flags(second) & IsBogus) && Length(first) == Length(second) && Units(first) == Units(second);
}

void RemoveString(String& string) {
    if (Flags(string) & IsBogus) {
        SetFlags(string, UsingStackBuffer);
    } else {
        SetFlags(string, static_cast<std::int16_t>(Flags(string) & AllStorageFlags));
    }
}

void* CloneText(const void* text) {
    return Virtual<void* (APS5_VABI*)(const void*)>(text, CloneSlot)(text);
}

void DeleteText(void* text) {
    if (text) Virtual<void (APS5_VABI*)(void*)>(text, DeletingDestructorSlot)(text);
}

bool SameText(const void* first, const void* second) {
    return Virtual<std::int8_t (APS5_VABI*)(const void*, const void*)>(first, EqualsSlot)(first, second) != 0;
}

UNormalizationMode HostMode(std::int32_t mode) {
    return mode >= UNORM_NONE && mode <= UNORM_FCD ? static_cast<UNormalizationMode>(mode) : UNORM_NONE;
}

void Init(Object& object) {
    UErrorCode status = U_ZERO_ERROR;
    object.normalizer = icu::Normalizer2Factory::getInstance(HostMode(object.mode), status);
    if (object.options & UNORM_UNICODE_3_2) {
        object.filtered = nullptr;
        const icu::UnicodeSet* unicode32 = icu::uniset_getUnicode32Instance(status);
        if (U_SUCCESS(status)) object.filtered = new icu::FilteredNormalizer2(*object.normalizer, *unicode32);
        object.normalizer = object.filtered;
    }
    if (U_FAILURE(status)) {
        status = U_ZERO_ERROR;
        object.normalizer = icu::Normalizer2Factory::getNoopInstance(status);
    }
}

const Vtable<3>& Table();

Object Fresh(std::int32_t mode, std::int32_t options) {
    Object object{};
    object.vtable = Table().slots;
    object.mode = mode;
    object.options = options;
    object.buffer = EmptyString();
    return object;
}

void Finish(void* self, Object& object) {
    if (!GuestWritable_nid_no_patch(self, sizeof(object))) APS5_INVALID_ARG_EX;
    auto* previous = object.filtered;
    Init(object);
    Store(self, object);
    if (object.filtered != previous) delete previous;
}

template <typename TAcquire>
void Construct(void* self, Object object, TAcquire acquire) {
    Store(self, object);
    try {
        acquire(object);
        Finish(self, object);
    } catch (...) {
        delete object.filtered;
        DeleteText(object.text);
        Release(object.buffer);
        throw;
    }
}

void ConstructFromUChars(void* self, const Icu::ConstChar16Ptr* text, std::int32_t length, std::int32_t mode) {
    Construct(self, Fresh(mode, 0), [&](Object& object) {
        void* iterator = uprv_malloc_nid_postfix(UCharsSize);
        if (!iterator) return;
        try {
            _ZN6icu_6822UCharCharacterIteratorC1ENS_14ConstChar16PtrEi_nid_postfix(iterator, text, length);
        } catch (...) {
            uprv_free_nid_postfix(iterator);
            throw;
        }
        object.text = iterator;
    });
}

void ConstructFromIterator(void* self, const void* iterator, std::int32_t mode) {
    Construct(self, Fresh(mode, 0), [&](Object& object) { object.text = CloneText(iterator); });
}

void ConstructCopy(void* self, const void* that) {
    const auto source = Load<Object>(that);
    Construct(self, Fresh(source.mode, source.options), [&](Object& object) {
        object.text = CloneText(source.text);
        object.currentIndex = source.currentIndex;
        object.nextIndex = source.nextIndex;
        object.buffer = CopyString(source.buffer);
        object.bufferPos = source.bufferPos;
    });
}

void Destroy(void* self) {
    const auto object = Load<Object>(self);
    delete object.filtered;
    DeleteText(object.text);
    Release(object.buffer);
}

const Vtable<3>& Table() {
    static const Vtable<3> table{0,
                                 nullptr,
                                 {At(&_ZN6icu_6810NormalizerD1Ev_nid_postfix), At(&_ZN6icu_6810NormalizerD0Ev_nid_postfix),
                                  At(&_ZNK6icu_6810Normalizer17getDynamicClassIDEv_nid_postfix)}};
    return table;
}

}

extern "C" {

void APS5_VABI _ZN6icu_6810NormalizerC1ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(void* self, const Icu::ConstChar16Ptr* text,
                                                                                            std::int32_t length, std::int32_t mode) {
    ConstructFromUChars(self, text, length, mode);
}

void APS5_VABI _ZN6icu_6810NormalizerC2ENS_14ConstChar16PtrEi18UNormalizationMode_nid_postfix(void* self, const Icu::ConstChar16Ptr* text,
                                                                                            std::int32_t length, std::int32_t mode) {
    ConstructFromUChars(self, text, length, mode);
}

void APS5_VABI _ZN6icu_6810NormalizerC1ERKNS_17CharacterIteratorE18UNormalizationMode_nid_postfix(void* self, const void* iterator,
                                                                                                std::int32_t mode) {
    ConstructFromIterator(self, iterator, mode);
}

void APS5_VABI _ZN6icu_6810NormalizerC2ERKNS_17CharacterIteratorE18UNormalizationMode_nid_postfix(void* self, const void* iterator,
                                                                                                std::int32_t mode) {
    ConstructFromIterator(self, iterator, mode);
}

void APS5_VABI _ZN6icu_6810NormalizerC1ERKS0__nid_postfix(void* self, const void* that) {
    ConstructCopy(self, that);
}

void APS5_VABI _ZN6icu_6810NormalizerC2ERKS0__nid_postfix(void* self, const void* that) {
    ConstructCopy(self, that);
}

void APS5_VABI _ZN6icu_6810NormalizerD0Ev_nid_postfix(void* self) {
    Destroy(self);
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6810NormalizerD1Ev_nid_postfix(void* self) {
    Destroy(self);
}

void APS5_VABI _ZN6icu_6810NormalizerD2Ev_nid_postfix(void* self) {
    Destroy(self);
}

void* APS5_VABI _ZNK6icu_6810Normalizer5cloneEv_nid_postfix(const void* self) {
    Load<Object>(self);
    void* memory = uprv_malloc_nid_postfix(sizeof(Object));
    if (!memory) return nullptr;
    try {
        ConstructCopy(memory, self);
    } catch (...) {
        uprv_free_nid_postfix(memory);
        throw;
    }
    return memory;
}

std::int8_t APS5_VABI _ZNK6icu_6810NormalizereqERKS0__nid_postfix(const void* self, const void* that) {
    if (self == that) return 1;
    const auto first = Load<Object>(self);
    const auto second = Load<Object>(that);
    return first.mode == second.mode && first.options == second.options && SameText(first.text, second.text) &&
           SameString(first.buffer, second.buffer) && first.bufferPos == second.bufferPos && first.nextIndex == second.nextIndex;
}

std::int32_t APS5_VABI _ZNK6icu_6810Normalizer8getIndexEv_nid_postfix(const void* self) {
    const auto object = Load<Object>(self);
    return object.bufferPos < Length(object.buffer) ? object.currentIndex : object.nextIndex;
}

std::int32_t APS5_VABI _ZNK6icu_6810Normalizer10startIndexEv_nid_postfix(const void* self) {
    return Load<Text>(Load<Object>(self).text).begin;
}

std::int32_t APS5_VABI _ZNK6icu_6810Normalizer8endIndexEv_nid_postfix(const void* self) {
    return Load<Text>(Load<Object>(self).text).end;
}

void APS5_VABI _ZN6icu_6810Normalizer7setModeE18UNormalizationMode_nid_postfix(void* self, std::int32_t mode) {
    auto object = Load<Object>(self);
    object.mode = mode;
    Finish(self, object);
}

std::int32_t APS5_VABI _ZNK6icu_6810Normalizer8getUModeEv_nid_postfix(const void* self) {
    return Load<Object>(self).mode;
}

void APS5_VABI _ZN6icu_6810Normalizer9setOptionEia_nid_postfix(void* self, std::int32_t option, std::int8_t value) {
    auto object = Load<Object>(self);
    if (value) {
        object.options |= option;
    } else {
        object.options &= ~option;
    }
    Finish(self, object);
}

std::int8_t APS5_VABI _ZNK6icu_6810Normalizer9getOptionEi_nid_postfix(const void* self, std::int32_t option) {
    return (Load<Object>(self).options & option) != 0;
}

void APS5_VABI _ZN6icu_6810Normalizer4initEv_nid_postfix(void* self) {
    auto object = Load<Object>(self);
    Finish(self, object);
}

void APS5_VABI _ZN6icu_6810Normalizer11clearBufferEv_nid_postfix(void* self) {
    auto object = Load<Object>(self);
    RemoveString(object.buffer);
    object.bufferPos = 0;
    Store(self, object);
}

}
