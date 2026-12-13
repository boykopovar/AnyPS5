// Derived from icu4c/source/common/servnotf.cpp and servnotf.h@049e0d6a420629ac7db77256987d083a563287b5:
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/servnotf.cpp
// https://github.com/unicode-org/icu/blob/049e0d6a420629ac7db77256987d083a563287b5/icu4c/source/common/servnotf.h
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2001-2012, International Business Machines Corporation and
//   others. All Rights Reserved.

#include "prx/libSceIcu/Notifier.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/Normalizer2Guest.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <mutex>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

using Slot = const void*;
using AcceptsListenerFn = std::int8_t (APS5_VABI*)(const void*, const void*);
using NotifyListenerFn = void (APS5_VABI*)(const void*, void*);

constexpr std::size_t AcceptsListenerSlot = 5;
constexpr std::size_t NotifyListenerSlot = 6;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() noexcept { errno = saved; }
};

struct GuestICUNotifier {
    const Slot* vtable;
    void* listeners;
};

static_assert(sizeof(GuestICUNotifier) == 16);
static_assert(offsetof(GuestICUNotifier, listeners) == 8);

std::recursive_mutex& NotifyMutex() {
    static std::recursive_mutex mutex;
    return mutex;
}

std::unordered_map<const void*, std::vector<const void*>>& ListenerMap() {
    static std::unordered_map<const void*, std::vector<const void*>> map;
    return map;
}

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
Fn LoadVtableSlot(const void* self, std::size_t slotIndex, const char* caller) {
    const auto guest = Load<GuestICUNotifier>(self, caller);
    if (!guest.vtable) throw std::invalid_argument(std::string(caller) + ": null ICUNotifier vtable");
    const auto base = reinterpret_cast<std::uintptr_t>(guest.vtable);
    const std::size_t offset = slotIndex * sizeof(Slot);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - base) {
        throw std::invalid_argument(std::string(caller) + ": vtable offset overflow");
    }
    const Slot slot = Load<Slot>(guest.vtable + slotIndex, caller);
    if (!slot) throw std::invalid_argument(std::string(caller) + ": null vtable slot");
    return reinterpret_cast<Fn>(const_cast<void*>(slot));
}

void PureVirtualStub(const void*) {
    throw std::invalid_argument("pure virtual ICUNotifier method called");
}

const Slot* NotifierVtable() {
    static const struct {
        std::ptrdiff_t offsetToTop;
        const void* typeInfo;
        Slot slots[7];
    } table{0, nullptr,
            {reinterpret_cast<Slot>(&_ZN6icu_6811ICUNotifierD1Ev_nid_postfix),
             reinterpret_cast<Slot>(&_ZN6icu_6811ICUNotifierD0Ev_nid_postfix),
             reinterpret_cast<Slot>(&_ZN6icu_6811ICUNotifier11addListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix),
             reinterpret_cast<Slot>(&_ZN6icu_6811ICUNotifier14removeListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix),
             reinterpret_cast<Slot>(&_ZN6icu_6811ICUNotifier13notifyChangedEv_nid_postfix),
             reinterpret_cast<Slot>(&PureVirtualStub),
             reinterpret_cast<Slot>(&PureVirtualStub)}};
    return table.slots;
}

void ConstructImpl(void* self, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null ICUNotifier");
    GuestICUNotifier guest{NotifierVtable(), nullptr};
    Store(self, guest, caller);
    std::lock_guard<std::recursive_mutex> lock(NotifyMutex());
    ListenerMap().erase(self);
}

void DestroyImpl(void* self, const char* caller) {
    if (!self) return;
    {
        std::lock_guard<std::recursive_mutex> lock(NotifyMutex());
        ListenerMap().erase(self);
    }
    auto guest = Load<GuestICUNotifier>(self, caller);
    guest.listeners = nullptr;
    Store(self, guest, caller);
}

void AddListenerImpl(void* self, const void* listener, std::int32_t* error, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null ICUNotifier");
    Icu::Normalizer2Guest::WithStatus<int>(error, caller, [&](UErrorCode& status) {
        if (U_FAILURE(status)) return 0;
        if (!listener) {
            status = U_ILLEGAL_ARGUMENT_ERROR;
            return 0;
        }
        const auto accepts = LoadVtableSlot<AcceptsListenerFn>(self, AcceptsListenerSlot, caller);
        if (!accepts(self, listener)) return 0;
        std::lock_guard<std::recursive_mutex> lock(NotifyMutex());
        auto& list = ListenerMap()[self];
        if (std::find(list.begin(), list.end(), listener) == list.end()) {
            list.push_back(listener);
        }
        return 0;
    });
}

void RemoveListenerImpl(void* self, const void* listener, std::int32_t* error, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null ICUNotifier");
    Icu::Normalizer2Guest::WithStatus<int>(error, caller, [&](UErrorCode& status) {
        if (U_FAILURE(status)) return 0;
        if (!listener) {
            status = U_ILLEGAL_ARGUMENT_ERROR;
            return 0;
        }
        std::lock_guard<std::recursive_mutex> lock(NotifyMutex());
        auto& map = ListenerMap();
        const auto it = map.find(self);
        if (it == map.end()) return 0;
        auto& list = it->second;
        const auto elem = std::find(list.begin(), list.end(), listener);
        if (elem != list.end()) {
            list.erase(elem);
            if (list.empty()) map.erase(it);
        }
        return 0;
    });
}

void NotifyChangedImpl(void* self, const char* caller) {
    if (!self) throw std::invalid_argument(std::string(caller) + ": null ICUNotifier");
    std::lock_guard<std::recursive_mutex> lock(NotifyMutex());
    const auto it = ListenerMap().find(self);
    if (it == ListenerMap().end()) return;
    const auto notify = LoadVtableSlot<NotifyListenerFn>(self, NotifyListenerSlot, caller);
    const std::vector<const void*> snapshot = it->second;
    for (const void* listener : snapshot) {
        notify(self, const_cast<void*>(listener));
    }
}

}

extern "C" {

void APS5_VABI _ZN6icu_6811ICUNotifierC2Ev_nid_postfix(void* self) {
    ConstructImpl(self, __func__);
}

void APS5_VABI _ZN6icu_6811ICUNotifierD2Ev_nid_postfix(void* self) {
    DestroyImpl(self, __func__);
}

void APS5_VABI _ZN6icu_6811ICUNotifierD1Ev_nid_postfix(void* self) {
    DestroyImpl(self, __func__);
}

void APS5_VABI _ZN6icu_6811ICUNotifierD0Ev_nid_postfix(void* self) {
    if (!self) return;
    DestroyImpl(self, __func__);
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6811ICUNotifier11addListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(
    void* self, const void* listener, std::int32_t* error) {
    AddListenerImpl(self, listener, error, __func__);
}

void APS5_VABI _ZN6icu_6811ICUNotifier14removeListenerEPKNS_13EventListenerER10UErrorCode_nid_postfix(
    void* self, const void* listener, std::int32_t* error) {
    RemoveListenerImpl(self, listener, error, __func__);
}

void APS5_VABI _ZN6icu_6811ICUNotifier13notifyChangedEv_nid_postfix(void* self) {
    NotifyChangedImpl(self, __func__);
}

}
