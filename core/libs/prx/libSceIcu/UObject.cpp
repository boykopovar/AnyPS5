// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
/*
******************************************************************************
*
*   Copyright (C) 2002-2012, International Business Machines
*   Corporation and others.  All Rights Reserved.
*
******************************************************************************
*   file name:  uobject.h
*   encoding:   UTF-8
*   tab size:   8 (not used)
*   indentation:4
*
*   created on: 2002jun26
*   created by: Markus W. Scherer
*/
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uobject.cpp

#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libc/include/General.hpp"

namespace {

using Destroy = void (APS5_VABI*)(void*);
using ClassId = const void* (APS5_VABI*)(const void*);

struct ObjectTable {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    Destroy destroy;
    Destroy dispose;
    ClassId classId;
};

static_assert(offsetof(ObjectTable, destroy) == 16);
static_assert(offsetof(ObjectTable, dispose) == 24);
static_assert(offsetof(ObjectTable, classId) == 32);

} // namespace

extern "C" {

void* APS5_VABI _ZN6icu_687UMemorynwEm_nid_postfix(std::size_t size) {
    return uprv_malloc_nid_postfix(size);
}

void* APS5_VABI _ZN6icu_687UMemorynaEm_nid_postfix(std::size_t size) {
    return uprv_malloc_nid_postfix(size);
}

void APS5_VABI _ZN6icu_687UMemorydlEPv_nid_postfix(void* memory) {
    if (memory) uprv_free_nid_postfix(memory);
}

void APS5_VABI _ZN6icu_687UMemorydaEPv_nid_postfix(void* memory) {
    if (memory) uprv_free_nid_postfix(memory);
}

void* APS5_VABI _ZN6icu_687UMemoryaSERKS0__nid_postfix(void* self, const void*) {
    return self;
}

void APS5_VABI _ZN6icu_687UObjectC1Ev_nid_postfix(void* self) {
    static const ObjectTable table = {0, nullptr, _ZN6icu_687UObjectD1Ev_nid_postfix,
        _ZN6icu_687UObjectD0Ev_nid_postfix, _ZNK6icu_687UObject17getDynamicClassIDEv_nid_postfix};
    const auto* addressPoint = &table.destroy;
    if (!GuestCopyOut_nid_no_patch(self, &addressPoint, sizeof(addressPoint))) APS5_INVALID_ARG_EX;
}

void APS5_VABI _ZN6icu_687UObjectD0Ev_nid_postfix(void* self) {
    _ZN6icu_687UObjectD1Ev_nid_postfix(self);
    _ZN6icu_687UMemorydlEPv_nid_postfix(self);
}

void APS5_VABI _ZN6icu_687UObjectD1Ev_nid_postfix(void* self) {
    _ZN6icu_687UObjectD2Ev_nid_postfix(self);
}

void APS5_VABI _ZN6icu_687UObjectD2Ev_nid_postfix(void*) {}

const void* APS5_VABI _ZNK6icu_687UObject17getDynamicClassIDEv_nid_postfix(const void*) {
    return nullptr;
}

}
