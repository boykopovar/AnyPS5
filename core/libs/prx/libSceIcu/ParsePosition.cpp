// Derived from icu4c/source/common/unicode/parsepos.h and parsepos.cpp@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/unicode/parsepos.h
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/parsepos.cpp
//
// The upstream parsepos.h notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1997-2005, International Business Machines Corporation and others. All Rights Reserved.
//
// The upstream parsepos.cpp notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 2003-2003, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/ParsePosition.hpp"
#include "prx/libSceIcu/Configuration.hpp"
#include "prx/libSceIcu/include/RttiClassIds.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>

namespace {

struct Table {
    std::ptrdiff_t offsetToTop;
    const void* typeInfo;
    const void* slots[3];
};

const Table& PositionTable() {
    static const Table table{0, nullptr,
                             {reinterpret_cast<const void*>(&_ZN6icu_6813ParsePositionD1Ev_nid_postfix), reinterpret_cast<const void*>(&_ZN6icu_6813ParsePositionD0Ev_nid_postfix),
                              reinterpret_cast<const void*>(&_ZNK6icu_6813ParsePosition17getDynamicClassIDEv_nid_postfix)}};
    return table;
}

struct Indices {
    std::int32_t index = 0;
    std::int32_t errorIndex = -1;
};

void Require(bool copied, int savedErrno, const char* caller) {
    errno = savedErrno;
    if (!copied) NotImplemented_nid_no_patch(caller);
}

Indices Load(const Icu::ParsePosition* self, const char* caller) {
    const int savedErrno = errno;
    Icu::ParsePosition object{};
    Require(GuestCopyIn_nid_no_patch(&object, self, sizeof(object)), savedErrno, caller);
    return {object.index, object.errorIndex};
}

void Construct(Icu::ParsePosition* self, Indices value, const char* caller) {
    const int savedErrno = errno;
    const Icu::ParsePosition object{PositionTable().slots, value.index, value.errorIndex};
    Require(GuestCopyOut_nid_no_patch(self, &object, sizeof(object)), savedErrno, caller);
}

}

extern "C" {

void APS5_VABI _ZN6icu_6813ParsePositionC1Ev_nid_postfix(Icu::ParsePosition* self) {
    Construct(self, {}, __func__);
}

void APS5_VABI _ZN6icu_6813ParsePositionC2Ev_nid_postfix(Icu::ParsePosition* self) {
    Construct(self, {}, __func__);
}

void APS5_VABI _ZN6icu_6813ParsePositionC2Ei_nid_postfix(Icu::ParsePosition* self, std::int32_t index) {
    Construct(self, {index}, __func__);
}

void APS5_VABI _ZN6icu_6813ParsePositionC2ERKS0__nid_postfix(Icu::ParsePosition* self, const Icu::ParsePosition* other) {
    Construct(self, Load(other, __func__), __func__);
}

void APS5_VABI _ZN6icu_6813ParsePositionD0Ev_nid_postfix(Icu::ParsePosition* self) {
    uprv_free_nid_postfix(self);
}

void APS5_VABI _ZN6icu_6813ParsePositionD1Ev_nid_postfix(Icu::ParsePosition*) {
}

void APS5_VABI _ZN6icu_6813ParsePositionD2Ev_nid_postfix(Icu::ParsePosition*) {
}

Icu::ParsePosition* APS5_VABI _ZN6icu_6813ParsePositionaSERKS0__nid_postfix(Icu::ParsePosition* self, const Icu::ParsePosition* other) {
    const auto value = Load(other, __func__);
    const int savedErrno = errno;
    Require(GuestCopyOut_nid_no_patch(reinterpret_cast<unsigned char*>(self) + offsetof(Icu::ParsePosition, index), &value, sizeof(value)), savedErrno, __func__);
    return self;
}

std::int8_t APS5_VABI _ZNK6icu_6813ParsePositioneqERKS0__nid_postfix(const Icu::ParsePosition* self, const Icu::ParsePosition* other) {
    const auto left = Load(self, __func__);
    const auto right = Load(other, __func__);
    return left.index == right.index && left.errorIndex == right.errorIndex ? 1 : 0;
}

Icu::ParsePosition* APS5_VABI _ZNK6icu_6813ParsePosition5cloneEv_nid_postfix(const Icu::ParsePosition* self) {
    const auto value = Load(self, __func__);
    auto* copy = static_cast<Icu::ParsePosition*>(uprv_malloc_nid_postfix(sizeof(Icu::ParsePosition)));
    if (copy) Construct(copy, value, __func__);
    return copy;
}

std::int32_t APS5_VABI _ZNK6icu_6813ParsePosition8getIndexEv_nid_postfix(const Icu::ParsePosition* self) {
    return Load(self, __func__).index;
}

std::int32_t APS5_VABI _ZNK6icu_6813ParsePosition13getErrorIndexEv_nid_postfix(const Icu::ParsePosition* self) {
    return Load(self, __func__).errorIndex;
}

}
