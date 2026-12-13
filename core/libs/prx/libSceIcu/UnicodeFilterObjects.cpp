// Derived from icu4c/source/common/unifunct.cpp and unifilt.cpp@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unifunct.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/unifilt.cpp
//
// The upstream files' notices, verbatim (unifunct.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (c) 2002-2004, International Business Machines
//   Corporation and others.  All Rights Reserved.
// unifilt.cpp:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (c) 2001-2012, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/UnicodeFilterObjects.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/General.hpp"
#include "unicode/unimatch.h"
#include "unicode/utf16.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

namespace {

using Slot = const void*;
using FilterContainsFn = std::int8_t (APS5_VABI*)(const void*, std::int32_t);
using ReplaceableChar32AtFn = std::int32_t (APS5_VABI*)(const void*, std::int32_t);

constexpr std::size_t UnicodeMatcherOffset = sizeof(Slot);
constexpr std::size_t FilterContainsSlot = 7;
constexpr std::size_t ReplaceableChar32AtSlot = 10;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() noexcept { errno = saved; }
};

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

template <typename Fn>
Fn LoadVtableSlot(const void* object, std::size_t slotIndex, const char* caller) {
    if (!object) throw std::invalid_argument(std::string(caller) + ": null guest object");
    const Slot vtable = Load<Slot>(object, caller);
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

void* FilterToMatcherImpl(const void* self, const char* caller) {
    if (!self) return nullptr;
    const auto address = reinterpret_cast<std::uintptr_t>(self);
    if (UnicodeMatcherOffset > std::numeric_limits<std::uintptr_t>::max() - address) {
        throw std::invalid_argument(std::string(caller) + ": UnicodeMatcher offset overflow");
    }
    return const_cast<void*>(reinterpret_cast<const void*>(address + UnicodeMatcherOffset));
}

std::int32_t FilterMatchesImpl(void* self, const void* text, std::int32_t* offset, std::int32_t limit,
                               std::int8_t incremental, const char* caller) {
    if (!offset) throw std::invalid_argument(std::string(caller) + ": null offset");
    const auto contains = LoadVtableSlot<FilterContainsFn>(self, FilterContainsSlot, caller);
    const auto char32At = LoadVtableSlot<ReplaceableChar32AtFn>(text, ReplaceableChar32AtSlot, caller);
    std::int32_t current = Load<std::int32_t>(offset, caller);
    if (current < limit) {
        const std::int32_t c = char32At(text, current);
        if (contains(self, c)) {
            current += U16_LENGTH(c);
            Store(offset, current, caller);
            return icu::U_MATCH;
        }
    }
    if (current > limit) {
        const std::int32_t c = char32At(text, current);
        if (contains(self, c)) {
            --current;
            if (current >= 0) {
                current -= U16_LENGTH(char32At(text, current)) - 1;
            }
            Store(offset, current, caller);
            return icu::U_MATCH;
        }
    }
    if (incremental && current == limit) {
        return icu::U_PARTIAL_MATCH;
    }
    return icu::U_MISMATCH;
}

}

extern "C" {

void APS5_VABI _ZN6icu_6814UnicodeFunctorD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6814UnicodeFunctorD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6814UnicodeFunctorD0Ev_nid_postfix(void* self) {
    if (!self) return;
    _ZN6icu_6814UnicodeFunctorD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

void* APS5_VABI _ZNK6icu_6814UnicodeFunctor9toMatcherEv_nid_postfix(const void*) {
    return nullptr;
}

void* APS5_VABI _ZNK6icu_6814UnicodeFunctor10toReplacerEv_nid_postfix(const void*) {
    return nullptr;
}

void APS5_VABI _ZN6icu_6814UnicodeMatcherD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6814UnicodeMatcherD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6814UnicodeMatcherD0Ev_nid_postfix(void* self) {
    if (!self) return;
    _ZN6icu_6814UnicodeMatcherD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6813UnicodeFilterD2Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6813UnicodeFilterD1Ev_nid_postfix(void*) {}

void APS5_VABI _ZN6icu_6813UnicodeFilterD0Ev_nid_postfix(void* self) {
    if (!self) return;
    _ZN6icu_6813UnicodeFilterD1Ev_nid_postfix(self);
    uprv_free_nid_postfix(self);
}

void* APS5_VABI _ZNK6icu_6813UnicodeFilter9toMatcherEv_nid_postfix(const void* self) {
    return FilterToMatcherImpl(self, __func__);
}

void APS5_VABI _ZN6icu_6813UnicodeFilter7setDataEPKNS_23TransliterationRuleDataE_nid_postfix(void*, const void*) {}

std::int32_t APS5_VABI _ZN6icu_6813UnicodeFilter7matchesERKNS_11ReplaceableERiia_nid_postfix(
    void* self, const void* text, std::int32_t* offset, std::int32_t limit, std::int8_t incremental) {
    return FilterMatchesImpl(self, text, offset, limit, incremental, __func__);
}

}
