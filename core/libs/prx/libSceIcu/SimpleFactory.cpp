// Derived from icu4c/source/common/serv.cpp and unistr.cpp@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/serv.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unistr.cpp
//
// The upstream files' notices, verbatim (serv.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2001-2014, International Business Machines Corporation.
//   All Rights Reserved.
// unistr.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1999-2016, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/SimpleFactory.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/HashTable.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/unistr.h"
#include "unicode/uobject.h"

namespace U_ICU_NAMESPACE {
class SimpleFactory {
public:
    static UClassID U_EXPORT2 getStaticClassID();
};
}
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using Slot = const void*;
using DeletingDtorFn = void (APS5_VABI*)(void*);
using CurrentIdFn = void* (APS5_VABI*)(const void*, void*);
using CloneInstanceFn = void* (APS5_VABI*)(const void*, void*);

constexpr std::size_t DeletingDtorSlot = 1;
constexpr std::size_t KeyCurrentIdSlot = 5;
constexpr std::size_t ServiceCloneInstanceSlot = 14;

constexpr std::int16_t IsBogus = 1;
constexpr std::int16_t UsingStackBuffer = 2;
constexpr std::int16_t RefCounted = 4;
constexpr std::int16_t OpenGetBuffer = 16;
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

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() noexcept { errno = saved; }
};

struct GuestUnicodeString {
    alignas(8) unsigned char raw[64]{};
};

struct GuestSimpleFactory {
    const Slot* vtable;
    void* instance;
    GuestUnicodeString id;
    std::int8_t visible;
    std::uint8_t padding[7]{};
};

static_assert(sizeof(GuestUnicodeString) == 64);
static_assert(sizeof(GuestSimpleFactory) == 88);
static_assert(offsetof(GuestSimpleFactory, instance) == 8);
static_assert(offsetof(GuestSimpleFactory, id) == 16);
static_assert(offsetof(GuestSimpleFactory, visible) == 80);

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

template <typename T>
T Load(const void* address, const char* caller) {
    T value{};
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyIn_nid_no_patch(&value, address, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unreadable guest memory");
    }
    return value;
}

template <typename T>
void Store(void* address, const T& value, const char* caller) {
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, sizeof(value)) || !GuestCopyOut_nid_no_patch(address, &value, sizeof(value))) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest memory");
    }
}

template <typename T>
std::vector<T> LoadArray(const T* address, std::size_t count, const char* caller) {
    std::vector<T> result(count);
    if (count == 0) return result;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
        throw std::invalid_argument(std::string(caller) + ": array size overflow");
    }
    const std::size_t bytes = count * sizeof(T);
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, bytes) || !GuestCopyIn_nid_no_patch(result.data(), address, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unreadable guest array");
    }
    return result;
}

template <typename T>
void StoreArray(T* address, const T* values, std::size_t count, const char* caller) {
    if (count == 0) return;
    if (count > std::numeric_limits<std::size_t>::max() / sizeof(T)) {
        throw std::invalid_argument(std::string(caller) + ": array size overflow");
    }
    const std::size_t bytes = count * sizeof(T);
    const ErrnoGuard savedErrno;
    if (!ValidSpan(address, bytes) || !GuestCopyOut_nid_no_patch(address, values, bytes)) {
        throw std::invalid_argument(std::string(caller) + ": unwritable guest array");
    }
}

template <typename T>
T Field(const GuestUnicodeString& str, std::size_t offset) {
    T value{};
    std::memcpy(&value, str.raw + offset, sizeof(value));
    return value;
}

template <typename T>
void SetField(GuestUnicodeString& str, std::size_t offset, T value) {
    std::memcpy(str.raw + offset, &value, sizeof(value));
}

void ReleaseGuestUnicodeString(GuestUnicodeString& str, const char* caller) {
    const auto flags = Field<std::int16_t>(str, FlagsOffset);
    if (!(flags & RefCounted)) return;
    auto* array = Field<char16_t*>(str, ArrayOffset);
    if (!array) return;
    auto* refCount = reinterpret_cast<std::int32_t*>(array) - 1;
    const auto refs = Load<std::int32_t>(refCount, caller) - 1;
    Store(refCount, refs, caller);
    if (refs == 0) uprv_free_nid_postfix(refCount);
}

void APS5_VABI GuestStringCompleteDestructor(void* self) {
    if (!self) return;
    auto str = Load<GuestUnicodeString>(self, __func__);
    ReleaseGuestUnicodeString(str, __func__);
    SetField<std::int16_t>(str, FlagsOffset, UsingStackBuffer);
    SetField<char16_t*>(str, ArrayOffset, nullptr);
    SetField<std::int32_t>(str, CapacityOffset, 0);
    Store(self, str, __func__);
}

void APS5_VABI GuestStringDeletingDestructor(void* self) {
    if (!self) return;
    GuestStringCompleteDestructor(self);
    uprv_free_nid_postfix(self);
}

const Slot* UnicodeStringVtable() {
    static const struct {
        std::ptrdiff_t offsetToTop;
        const void* typeInfo;
        Slot slots[3];
    } table{0, nullptr,
            {reinterpret_cast<Slot>(&GuestStringCompleteDestructor),
             reinterpret_cast<Slot>(&GuestStringDeletingDestructor),
             reinterpret_cast<Slot>(&_ZNK6icu_6813UnicodeString17getDynamicClassIDEv_nid_postfix)}};
    return table.slots;
}

bool AssignGuestUnicodeString(void* address, const icu::UnicodeString& source, bool releaseExisting, const char* caller) {
    auto str = releaseExisting ? Load<GuestUnicodeString>(address, caller) : GuestUnicodeString{};
    Slot existingVtable = releaseExisting ? Field<Slot>(str, 0) : nullptr;
    if (releaseExisting) ReleaseGuestUnicodeString(str, caller);
    std::memset(str.raw, 0, sizeof(str.raw));
    SetField<Slot>(str, 0, existingVtable ? existingVtable : UnicodeStringVtable());
    if (source.isBogus()) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        Store(address, str, caller);
        return true;
    }
    const std::int32_t length = source.length();
    if (length == 0) {
        SetField<std::int16_t>(str, FlagsOffset, UsingStackBuffer);
        Store(address, str, caller);
        return true;
    }
    const char16_t* units = source.getBuffer();
    if (length <= StackCapacity) {
        SetField<std::int16_t>(str, FlagsOffset, static_cast<std::int16_t>(UsingStackBuffer | (length << LengthShift)));
        std::memcpy(str.raw + StackOffset, units, static_cast<std::size_t>(length) * sizeof(char16_t));
        Store(address, str, caller);
        return true;
    }
    if (length > MaxCapacity) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        Store(address, str, caller);
        return false;
    }
    std::size_t bytes = sizeof(std::int32_t) + (static_cast<std::size_t>(length) + 1) * sizeof(char16_t);
    bytes = (bytes + 15) & ~std::size_t{15};
    auto* memory = static_cast<std::int32_t*>(uprv_malloc_nid_postfix(bytes));
    if (!memory) {
        SetField<std::int16_t>(str, FlagsOffset, IsBogus);
        Store(address, str, caller);
        return false;
    }
    Store(memory, std::int32_t{1}, caller);
    auto* array = reinterpret_cast<char16_t*>(memory + 1);
    StoreArray(array, units, static_cast<std::size_t>(length), caller);
    const char16_t nul = u'\0';
    Store(array + length, nul, caller);
    const auto capacity = static_cast<std::int32_t>((bytes - sizeof(std::int32_t)) / sizeof(char16_t));
    if (length <= MaxShortLength) {
        SetField<std::int16_t>(str, FlagsOffset, static_cast<std::int16_t>(RefCounted | (length << LengthShift)));
    } else {
        SetField<std::int16_t>(str, FlagsOffset, static_cast<std::int16_t>(RefCounted | LengthIsLarge));
        SetField<std::int32_t>(str, LongLengthOffset, length);
    }
    SetField<std::int32_t>(str, CapacityOffset, capacity);
    SetField<char16_t*>(str, ArrayOffset, array);
    Store(address, str, caller);
    return true;
}

icu::UnicodeString ReadGuestString(const void* address, const char* caller) {
    const auto raw = Load<GuestUnicodeString>(address, caller);
    const auto flags = Field<std::int16_t>(raw, FlagsOffset);
    icu::UnicodeString result;
    if (flags & OpenGetBuffer) return result;
    if (flags & IsBogus) {
        result.setToBogus();
        return result;
    }
    const std::int32_t length = flags >= 0 ? (flags >> LengthShift) : Field<std::int32_t>(raw, LongLengthOffset);
    if (length < 0) throw std::invalid_argument(std::string(caller) + ": negative UnicodeString length");
    if (length == 0) return result;
    if (flags & UsingStackBuffer) {
        if (length > StackCapacity) throw std::invalid_argument(std::string(caller) + ": invalid stack UnicodeString length");
        char16_t chars[StackCapacity];
        std::memcpy(chars, raw.raw + StackOffset, static_cast<std::size_t>(length) * sizeof(char16_t));
        result.setTo(chars, length);
        return result;
    }
    const auto* array = Field<const char16_t*>(raw, ArrayOffset);
    if (!array) throw std::invalid_argument(std::string(caller) + ": null UnicodeString buffer");
    const std::vector<char16_t> units = LoadArray(array, static_cast<std::size_t>(length), caller);
    result.setTo(units.data(), length);
    return result;
}

const Slot* SimpleFactoryVtable() {
    static const struct {
        std::ptrdiff_t offsetToTop;
        const void* typeInfo;
        Slot slots[6];
    } table{0, nullptr,
            {reinterpret_cast<Slot>(&_ZN6icu_6813SimpleFactoryD1Ev_nid_postfix),
             reinterpret_cast<Slot>(&_ZN6icu_6813SimpleFactoryD0Ev_nid_postfix),
             reinterpret_cast<Slot>(&_ZNK6icu_6813SimpleFactory17getDynamicClassIDEv_nid_postfix),
             reinterpret_cast<Slot>(&_ZNK6icu_6813SimpleFactory6createERKNS_13ICUServiceKeyEPKNS_10ICUServiceER10UErrorCode_nid_postfix),
             reinterpret_cast<Slot>(&_ZNK6icu_6813SimpleFactory16updateVisibleIDsERNS_9HashtableER10UErrorCode_nid_postfix),
             reinterpret_cast<Slot>(&_ZNK6icu_6813SimpleFactory14getDisplayNameERKNS_13UnicodeStringERKNS_6LocaleERS1__nid_postfix)}};
    return table.slots;
}

template <typename Fn>
Fn LoadVtableSlot(const void* self, std::size_t slotIndex, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null object");
    const Slot vtable = Load<Slot>(self, caller);
    if (!vtable) throw std::invalid_argument(std::string(caller) + ": null vtable");
    const auto base = reinterpret_cast<std::uintptr_t>(vtable);
    const std::size_t offset = slotIndex * sizeof(Slot);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - base) {
        throw std::invalid_argument(std::string(caller) + ": vtable offset overflow");
    }
    const Slot slot = Load<Slot>(reinterpret_cast<const Slot*>(vtable) + slotIndex, caller);
    if (!slot) throw std::invalid_argument(std::string(caller) + ": null vtable slot");
    return reinterpret_cast<Fn>(const_cast<void*>(slot));
}

void* GuestIdField(void* self) {
    return static_cast<char*>(self) + offsetof(GuestSimpleFactory, id);
}

const void* GuestIdField(const void* self) {
    return static_cast<const char*>(self) + offsetof(GuestSimpleFactory, id);
}

void ConstructImpl(void* self, void* instanceToAdopt, const void* id, std::int8_t visible, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null SimpleFactory");
    if (!id) throw std::invalid_argument(std::string(caller) + ": null id");
    const icu::UnicodeString hostId = ReadGuestString(id, caller);
    GuestSimpleFactory guest{};
    guest.vtable = SimpleFactoryVtable();
    guest.instance = instanceToAdopt;
    guest.visible = visible;
    Store(self, guest, caller);
    AssignGuestUnicodeString(GuestIdField(self), hostId, false, caller);
}

void DestroyImpl(void* self, const char* caller) {
    if (!self) return;
    auto guest = Load<GuestSimpleFactory>(self, caller);
    if (guest.instance) {
        const auto dtor = LoadVtableSlot<DeletingDtorFn>(guest.instance, DeletingDtorSlot, caller);
        dtor(guest.instance);
        guest.instance = nullptr;
    }
    ReleaseGuestUnicodeString(guest.id, caller);
    SetField<std::int16_t>(guest.id, FlagsOffset, UsingStackBuffer);
    SetField<char16_t*>(guest.id, ArrayOffset, nullptr);
    SetField<std::int32_t>(guest.id, CapacityOffset, 0);
    Store(self, guest, caller);
}

void* CreateImpl(const void* self, const void* key, const void* service, std::int32_t* error, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null SimpleFactory");
    return Icu::Normalizer2Guest::WithStatus<void*>(error, caller, [&](UErrorCode& status) -> void* {
        if (U_FAILURE(status)) return nullptr;
        if (!key) throw std::invalid_argument(std::string(caller) + ": null ICUServiceKey");
        const auto currentId = LoadVtableSlot<CurrentIdFn>(key, KeyCurrentIdSlot, caller);
        GuestUnicodeString temp{};
        AssignGuestUnicodeString(&temp, icu::UnicodeString(), false, caller);
        const icu::UnicodeString factoryId = ReadGuestString(GuestIdField(self), caller);
        void* returned = currentId(key, &temp);
        const icu::UnicodeString keyCurrent = ReadGuestString(returned ? returned : &temp, caller);
        GuestUnicodeString updatedTemp = Load<GuestUnicodeString>(&temp, caller);
        ReleaseGuestUnicodeString(updatedTemp, caller);
        if (factoryId != keyCurrent) return nullptr;
        if (!service) throw std::invalid_argument(std::string(caller) + ": null ICUService");
        const auto clone = LoadVtableSlot<CloneInstanceFn>(service, ServiceCloneInstanceSlot, caller);
        const auto guest = Load<GuestSimpleFactory>(self, caller);
        return clone(service, guest.instance);
    });
}

void UpdateVisibleIdsImpl(const void* self, void* hashtable, std::int32_t* error, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null SimpleFactory");
    if (!hashtable) throw std::invalid_argument(std::string(caller) + ": null Hashtable");
    const auto guest = Load<GuestSimpleFactory>(self, caller);
    UHashtable* hash = Load<UHashtable*>(hashtable, caller);
    if (!hash) throw std::invalid_argument(std::string(caller) + ": null UHashtable");
    const icu::UnicodeString idHost = ReadGuestString(GuestIdField(self), caller);
    if (guest.visible) {
        if (!error) throw std::invalid_argument(std::string(caller) + ": null status");
        std::int32_t incoming = 0;
        {
            const ErrnoGuard savedErrno;
            if (!GuestCopyIn_nid_no_patch(&incoming, error, sizeof(incoming))) {
                throw std::invalid_argument(std::string(caller) + ": unreadable status");
            }
        }
        if (incoming > 0) return;
        void* keyCopy = uprv_malloc_nid_postfix(sizeof(GuestUnicodeString));
        if (!keyCopy) {
            const std::int32_t memErr = U_MEMORY_ALLOCATION_ERROR;
            Store(error, memErr, caller);
            return;
        }
        if (!AssignGuestUnicodeString(keyCopy, idHost, false, caller)) {
            GuestStringDeletingDestructor(keyCopy);
            const std::int32_t memErr = U_MEMORY_ALLOCATION_ERROR;
            Store(error, memErr, caller);
            return;
        }
        uhash_put_nid_postfix(hash, keyCopy, const_cast<void*>(self), error);
    } else {
        GuestUnicodeString lookupKey{};
        AssignGuestUnicodeString(&lookupKey, idHost, false, caller);
        uhash_remove_nid_postfix(hash, &lookupKey);
        ReleaseGuestUnicodeString(lookupKey, caller);
    }
}

void* GetDisplayNameImpl(const void* self, const void* id, void* result, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null SimpleFactory");
    if (!id) throw std::invalid_argument(std::string(caller) + ": null id");
    if (!result) throw std::invalid_argument(std::string(caller) + ": null result");
    const auto guest = Load<GuestSimpleFactory>(self, caller);
    const icu::UnicodeString factoryId = ReadGuestString(GuestIdField(self), caller);
    const icu::UnicodeString targetId = ReadGuestString(id, caller);
    icu::UnicodeString out;
    if (guest.visible && factoryId == targetId) {
        out = factoryId;
    } else {
        out.setToBogus();
    }
    AssignGuestUnicodeString(result, out, true, caller);
    return result;
}

}

extern "C" {

void APS5_VABI _ZN6icu_6817ICUServiceFactoryD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6817ICUServiceFactoryD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6817ICUServiceFactoryD0Ev_nid_postfix(void* self) {
    if (!self) return;
    _ZN6icu_6817ICUServiceFactoryD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6813SimpleFactoryC2EPNS_7UObjectERKNS_13UnicodeStringEa_nid_postfix(
    void* self, void* instanceToAdopt, const void* id, std::int8_t visible) {
    ConstructImpl(self, instanceToAdopt, id, visible, __func__);
}

void APS5_VABI _ZN6icu_6813SimpleFactoryC1EPNS_7UObjectERKNS_13UnicodeStringEa_nid_postfix(
    void* self, void* instanceToAdopt, const void* id, std::int8_t visible) {
    ConstructImpl(self, instanceToAdopt, id, visible, __func__);
}

void APS5_VABI _ZN6icu_6813SimpleFactoryD2Ev_nid_postfix(void* self) {
    DestroyImpl(self, __func__);
}

void APS5_VABI _ZN6icu_6813SimpleFactoryD1Ev_nid_postfix(void* self) {
    DestroyImpl(self, __func__);
}

void APS5_VABI _ZN6icu_6813SimpleFactoryD0Ev_nid_postfix(void* self) {
    if (!self) return;
    DestroyImpl(self, __func__);
    uprv_free_nid_postfix(self);
}

void* APS5_VABI _ZNK6icu_6813SimpleFactory6createERKNS_13ICUServiceKeyEPKNS_10ICUServiceER10UErrorCode_nid_postfix(
    const void* self, const void* key, const void* service, std::int32_t* error) {
    return CreateImpl(self, key, service, error, __func__);
}

void APS5_VABI _ZNK6icu_6813SimpleFactory16updateVisibleIDsERNS_9HashtableER10UErrorCode_nid_postfix(
    const void* self, void* hashtable, std::int32_t* error) {
    UpdateVisibleIdsImpl(self, hashtable, error, __func__);
}

void* APS5_VABI _ZNK6icu_6813SimpleFactory14getDisplayNameERKNS_13UnicodeStringERKNS_6LocaleERS1__nid_postfix(
    const void* self, const void* id, const void*, void* result) {
    return GetDisplayNameImpl(self, id, result, __func__);
}

const void* APS5_VABI _ZN6icu_6813SimpleFactory16getStaticClassIDEv_nid_postfix() {
    return icu::SimpleFactory::getStaticClassID();
}

const void* APS5_VABI _ZNK6icu_6813SimpleFactory17getDynamicClassIDEv_nid_postfix(const void*) {
    return icu::SimpleFactory::getStaticClassID();
}

}
