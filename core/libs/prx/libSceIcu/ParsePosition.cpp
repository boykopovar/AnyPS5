// Derived from icu4c/source/common/parsepos.cpp and unicode/parsepos.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/parsepos.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/parsepos.h
//
// The upstream file's notice, verbatim (parsepos.cpp):
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2003-2003, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/ParsePosition.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/VectorElements.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <memory>

namespace {

using namespace Icu::Elements;

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() {
        errno = saved;
    }
};

struct Vtable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    const void* slots[3];
};

const Vtable& ParsePositionTable() {
    static const Vtable table{
        0,
        nullptr,
        {reinterpret_cast<const void*>(_ZN6icu_6813ParsePositionD1Ev_nid_postfix),
         reinterpret_cast<const void*>(_ZN6icu_6813ParsePositionD0Ev_nid_postfix),
         reinterpret_cast<const void*>(_ZNK6icu_6813ParsePosition17getDynamicClassIDEv_nid_postfix)},
    };
    return table;
}

void Construct(Icu::ParsePosition* self, std::int32_t index, std::int32_t errorIndex, const char* caller) {
    Set(self, Icu::ParsePosition{ParsePositionTable().slots, index, errorIndex}, caller);
}

void Destroy(Icu::ParsePosition* self, const char* caller) {
    Set(self, &Icu::ParsePosition::vtable, static_cast<const void* const*>(ParsePositionTable().slots), caller);
}

void ReleaseMemory(void* memory) {
    ErrnoGuard guard;
    _ZN6icu_687UMemorydlEPv_nid_postfix(memory);
}

}

extern "C" {

void APS5_VABI _ZN6icu_6813ParsePositionC1Ev_nid_postfix(Icu::ParsePosition* self) {
    Construct(self, 0, -1, __func__);
}

void APS5_VABI _ZN6icu_6813ParsePositionC2Ev_nid_postfix(Icu::ParsePosition* self) {
    Construct(self, 0, -1, __func__);
}

void APS5_VABI _ZN6icu_6813ParsePositionC2Ei_nid_postfix(Icu::ParsePosition* self, std::int32_t newIndex) {
    Construct(self, newIndex, -1, __func__);
}

void APS5_VABI _ZN6icu_6813ParsePositionC2ERKS0__nid_postfix(Icu::ParsePosition* self, const Icu::ParsePosition* copy) {
    const auto source = Get(copy, __func__);
    Construct(self, source.index, source.errorIndex, __func__);
}

void APS5_VABI _ZN6icu_6813ParsePositionD0Ev_nid_postfix(Icu::ParsePosition* self) {
    Destroy(self, __func__);
    ReleaseMemory(self);
}

void APS5_VABI _ZN6icu_6813ParsePositionD1Ev_nid_postfix(Icu::ParsePosition* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_6813ParsePositionD2Ev_nid_postfix(Icu::ParsePosition* self) {
    Destroy(self, __func__);
}

Icu::ParsePosition* APS5_VABI _ZN6icu_6813ParsePositionaSERKS0__nid_postfix(Icu::ParsePosition* self,
                                                                         const Icu::ParsePosition* copy) {
    if (!self) GuestFault_nid_no_patch(__func__);
    const auto source = Get(copy, __func__);
    Set(self, &Icu::ParsePosition::index, source.index, __func__);
    Set(self, &Icu::ParsePosition::errorIndex, source.errorIndex, __func__);
    return self;
}

bool APS5_VABI _ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(const Icu::ParsePosition* self,
                                                              const Icu::ParsePosition* copy) {
    const auto left = Get(self, __func__);
    const auto right = Get(copy, __func__);
    return left.index == right.index && left.errorIndex == right.errorIndex;
}

Icu::ParsePosition* APS5_VABI _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(const Icu::ParsePosition* self) {
    const auto source = Get(self, __func__);
    void* raw = nullptr;
    {
        ErrnoGuard guard;
        raw = _ZN6icu_687UMemorynwEm_nid_postfix(sizeof(Icu::ParsePosition));
    }
    if (!raw) return nullptr;
    std::unique_ptr<void, void (*)(void*)> allocated(raw, ReleaseMemory);
    auto* const clone = static_cast<Icu::ParsePosition*>(allocated.get());
    Construct(clone, source.index, source.errorIndex, __func__);
    allocated.release();
    return clone;
}

std::int32_t APS5_VABI _ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(const Icu::ParsePosition* self) {
    return Get(self, &Icu::ParsePosition::index, __func__);
}

std::int32_t APS5_VABI _ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(const Icu::ParsePosition* self) {
    return Get(self, &Icu::ParsePosition::errorIndex, __func__);
}

}
