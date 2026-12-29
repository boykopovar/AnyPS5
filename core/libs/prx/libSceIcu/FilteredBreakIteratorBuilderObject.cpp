// Derived from icu4c/source/common/filteredbrk.cpp and uvector.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/filteredbrk.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uvector.cpp
//
// The upstream files' notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2014-2015, International Business Machines Corporation and
//   others. All Rights Reserved.
//   Copyright (C) 1999-2013, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/FilteredBreakIteratorBuilderObject.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/unistr.h"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace {

using Slot = const void*;
using Strings = std::vector<icu::UnicodeString>;
using Icu::Normalizer2Guest::Status;

constexpr std::size_t StringSize = 64;
constexpr std::size_t StringFlagsOffset = 8;
constexpr std::size_t StringStackOffset = 10;
constexpr std::size_t StringLengthOffset = 12;
constexpr std::size_t StringArrayOffset = 24;
constexpr std::int32_t StringStackCapacity = 27;
constexpr std::int16_t StringBogus = 1;
constexpr std::int16_t StringStackBuffer = 2;
constexpr int StringLengthShift = 5;
constexpr std::size_t BuilderSlots = 6;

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

const Vtable<BuilderSlots>& FilteredTable();
const Vtable<BuilderSlots>& SimpleTable();

std::mutex registryMutex;
std::unordered_map<const void*, std::unique_ptr<Strings>> registry;
std::unordered_set<const void*> destroyed;

Strings& Find(const void* self, const char* caller) {
    std::lock_guard lock(registryMutex);
    const auto found = registry.find(self);
    if (found == registry.end()) GuestFault_nid_no_patch(caller);
    return *found->second;
}

void Write(void* destination, const void* source, std::size_t bytes, const char* caller) {
    if (!destination || !GuestCopyOut_nid_no_patch(destination, source, bytes)) GuestFault_nid_no_patch(caller);
}

void Read(void* destination, const void* source, std::size_t bytes, const char* caller) {
    if (!source || !GuestCopyIn_nid_no_patch(destination, source, bytes)) GuestFault_nid_no_patch(caller);
}

icu::UnicodeString ReadString(const void* object, const char* caller) {
    unsigned char raw[StringSize];
    Read(raw, object, sizeof(raw), caller);
    std::int16_t flags = 0;
    std::memcpy(&flags, raw + StringFlagsOffset, sizeof(flags));
    icu::UnicodeString result;
    if (flags & StringBogus) {
        result.setToBogus();
        return result;
    }
    std::int32_t length = flags >> StringLengthShift;
    if (flags < 0) std::memcpy(&length, raw + StringLengthOffset, sizeof(length));
    if (length < 0) GuestFault_nid_no_patch(caller);
    if (length == 0) return result;
    if (flags & StringStackBuffer) {
        if (length > StringStackCapacity) GuestFault_nid_no_patch(caller);
        char16_t units[StringStackCapacity];
        std::memcpy(units, raw + StringStackOffset, static_cast<std::size_t>(length) * sizeof(char16_t));
        result.setTo(units, length);
        return result;
    }
    const char16_t* array = nullptr;
    std::memcpy(&array, raw + StringArrayOffset, sizeof(array));
    std::vector<char16_t> units(static_cast<std::size_t>(length));
    Read(units.data(), array, units.size() * sizeof(char16_t), caller);
    result.setTo(units.data(), length);
    return result;
}

void ConstructSimple(void* self, std::int32_t* error, const char* caller) {
    Status status(error, caller);
    unsigned char object[Icu::SimpleFilteredBreakIteratorBuilderSize]{};
    const Slot* table = SimpleTable().slots;
    std::memcpy(object, &table, sizeof(table));
    Write(self, object, sizeof(object), caller);
    std::lock_guard lock(registryMutex);
    registry[self] = std::make_unique<Strings>();
    destroyed.erase(self);
}

void DestroySimple(void* self, const char* caller) {
    std::lock_guard lock(registryMutex);
    const auto found = registry.find(self);
    if (found != registry.end()) {
        destroyed.insert(self);
        registry.erase(found);
        return;
    }
    if (destroyed.count(self) == 0) GuestFault_nid_no_patch(caller);
}

void ForgetSimple(void* self) {
    std::lock_guard lock(registryMutex);
    destroyed.erase(self);
}

void* CreateEmpty(std::int32_t* error, const char* caller) {
    Status status(error, caller);
    if (U_FAILURE(status.Native())) return nullptr;
    void* memory = uprv_malloc_nid_postfix(Icu::SimpleFilteredBreakIteratorBuilderSize);
    if (!memory) {
        status.Native() = U_MEMORY_ALLOCATION_ERROR;
        status.Store();
        return nullptr;
    }
    try {
        ConstructSimple(memory, error, caller);
    } catch (...) {
        uprv_free_nid_postfix(memory);
        throw;
    }
    return memory;
}

}

extern "C" {

void APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilderC2Ev_nid_postfix(void* self) {
    const Slot* table = FilteredTable().slots;
    Write(self, &table, sizeof(table), __func__);
}

void APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilderD0Ev_nid_postfix(void* self) {
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilderD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilderD2Ev_nid_postfix(void*) {}

void* APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilder19createEmptyInstanceER10UErrorCode_nid_postfix(std::int32_t* status) {
    return CreateEmpty(status, __func__);
}

void* APS5_VABI _ZN6icu_6828FilteredBreakIteratorBuilder14createInstanceER10UErrorCode_nid_postfix(std::int32_t* status) {
    return CreateEmpty(status, __func__);
}

void APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilderC1ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    ConstructSimple(self, status, __func__);
}

void APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilderC2ER10UErrorCode_nid_postfix(void* self, std::int32_t* status) {
    ConstructSimple(self, status, __func__);
}

void APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD0Ev_nid_postfix(void* self) {
    DestroySimple(self, __func__);
    ForgetSimple(self);
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD1Ev_nid_postfix(void* self) {
    DestroySimple(self, __func__);
}

void APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilderD2Ev_nid_postfix(void* self) {
    DestroySimple(self, __func__);
}

std::int8_t APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilder18suppressBreakAfterERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
    void* self, const void* string, std::int32_t* error) {
    Status status(error, __func__);
    if (U_FAILURE(status.Native())) return 0;
    icu::UnicodeString value = ReadString(string, __func__);
    Strings& strings = Find(self, __func__);
    if (std::find(strings.begin(), strings.end(), value) != strings.end()) return 0;
    const auto at = std::upper_bound(strings.begin(), strings.end(), value,
                                     [](const icu::UnicodeString& key, const icu::UnicodeString& element) { return key.compare(element) < 0; });
    strings.insert(at, std::move(value));
    return 1;
}

std::int8_t APS5_VABI _ZN6icu_6834SimpleFilteredBreakIteratorBuilder20unsuppressBreakAfterERKNS_13UnicodeStringER10UErrorCode_nid_postfix(
    void* self, const void* string, std::int32_t* error) {
    Status status(error, __func__);
    if (U_FAILURE(status.Native())) return 0;
    const icu::UnicodeString value = ReadString(string, __func__);
    Strings& strings = Find(self, __func__);
    const auto found = std::find(strings.begin(), strings.end(), value);
    if (found == strings.end()) return 0;
    strings.erase(found);
    return 1;
}

}

namespace {

const Vtable<BuilderSlots>& FilteredTable() {
    static const Vtable<BuilderSlots> table{0,
                                            nullptr,
                                            {At(&_ZN6icu_6828FilteredBreakIteratorBuilderD1Ev_nid_postfix),
                                             At(&_ZN6icu_6828FilteredBreakIteratorBuilderD0Ev_nid_postfix),
                                             At(&_ZNK6icu_687UObject17getDynamicClassIDEv_nid_postfix), At(&__cxa_pure_virtual_nid_postfix),
                                             At(&__cxa_pure_virtual_nid_postfix), At(&__cxa_pure_virtual_nid_postfix)}};
    return table;
}

const Vtable<BuilderSlots>& SimpleTable() {
    static const Vtable<BuilderSlots> table{
        0,
        nullptr,
        {At(&_ZN6icu_6834SimpleFilteredBreakIteratorBuilderD1Ev_nid_postfix),
         At(&_ZN6icu_6834SimpleFilteredBreakIteratorBuilderD0Ev_nid_postfix), At(&_ZNK6icu_687UObject17getDynamicClassIDEv_nid_postfix),
         At(&_ZN6icu_6834SimpleFilteredBreakIteratorBuilder18suppressBreakAfterERKNS_13UnicodeStringER10UErrorCode_nid_postfix),
         At(&_ZN6icu_6834SimpleFilteredBreakIteratorBuilder20unsuppressBreakAfterERKNS_13UnicodeStringER10UErrorCode_nid_postfix),
         At(&_ZN6icu_6834SimpleFilteredBreakIteratorBuilder5buildEPNS_13BreakIteratorER10UErrorCode_nid_postfix)}};
    return table;
}

}
