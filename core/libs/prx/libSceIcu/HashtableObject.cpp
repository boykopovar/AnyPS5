// Derived from icu4c/source/common/hash.h@84e1f26ea77152936e70d53178a816dbfbf69989 (ICU 68.2):
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/hash.h
//
// The upstream file's notice, verbatim:
//   © 2016 and later: Unicode, Inc. and others.
//   License & terms of use: http://www.unicode.org/copyright.html
//   Copyright (C) 1997-2014, International Business Machines
//   Corporation and others.  All Rights Reserved.

#include "prx/libSceIcu/HashtableObject.hpp"
#include "prx/libSceIcu/libSceIcu.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

static_assert(offsetof(UHashtable, elements) == 0);
static_assert(offsetof(UHashtable, keyHasher) == 8);
static_assert(offsetof(UHashtable, keyComparator) == 16);
static_assert(offsetof(UHashtable, valueComparator) == 24);
static_assert(offsetof(UHashtable, keyDeleter) == 32);
static_assert(offsetof(UHashtable, valueDeleter) == 40);
static_assert(offsetof(UHashtable, count) == 48);
static_assert(offsetof(UHashtable, length) == 52);
static_assert(offsetof(UHashtable, highWaterMark) == 56);
static_assert(offsetof(UHashtable, lowWaterMark) == 60);
static_assert(offsetof(UHashtable, highWaterRatio) == 64);
static_assert(offsetof(UHashtable, lowWaterRatio) == 68);
static_assert(offsetof(UHashtable, primeIndex) == 72);
static_assert(offsetof(UHashtable, allocated) == 73);
static_assert(sizeof(UHashtable) == 80);
static_assert(offsetof(UHashtableObject, hash) == 0);
static_assert(offsetof(UHashtableObject, hashObj) == 8);
static_assert(sizeof(UHashtableObject) == 88);

namespace {

UHashtableObject* Object(UHashtableObject* self, const char* function) {
    if (!self) throw std::invalid_argument(std::string(function) + ": null Hashtable");
    const int savedErrno = errno;
    bool writable = false;
    {
        const GuestArena::HostWrite guard(self, sizeof(*self));
        writable = guard.Open() && GuestWritable_nid_no_patch(self, sizeof(*self));
    }
    errno = savedErrno;
    if (!writable) throw std::invalid_argument(std::string(function) + ": unwritable Hashtable");
    return self;
}

UHashtable* Hash(const UHashtableObject* self, const char* function) {
    UHashtable* hash = nullptr;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&hash, self, sizeof(hash));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(function) + ": unreadable Hashtable");
    return hash;
}

void SetHash(UHashtableObject* self, UHashtable* hash, const char* function) {
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(self, &hash, sizeof(hash));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(function) + ": unwritable Hashtable");
}

UHashFunction Hasher(bool ignoreKeyCase) {
    return ignoreKeyCase ? &uhash_hashCaselessUnicodeString_nid_postfix : &uhash_hashUnicodeString_nid_postfix;
}

UKeyComparator Comparator(bool ignoreKeyCase) {
    return ignoreKeyCase ? &uhash_compareCaselessUnicodeString_nid_postfix : &uhash_compareUnicodeString_nid_postfix;
}

void Init(UHashtableObject* self, UHashFunction keyHash, UKeyComparator keyComp, UValueComparator valueComp, std::int32_t* status, const char* function) {
    if (Icu::Failure(status)) return;
    uhash_init_nid_postfix(&Object(self, function)->hashObj, keyHash, keyComp, valueComp, status);
    if (Icu::Failure(status)) return;
    SetHash(self, &self->hashObj, function);
    uhash_setKeyDeleter_nid_postfix(&self->hashObj, uprv_deleteUObject_nid_postfix);
}

void InitSize(UHashtableObject* self, UHashFunction keyHash, UKeyComparator keyComp, UValueComparator valueComp, std::int32_t size, std::int32_t* status, const char* function) {
    if (Icu::Failure(status)) return;
    uhash_initSize_nid_postfix(&Object(self, function)->hashObj, keyHash, keyComp, valueComp, size, status);
    if (Icu::Failure(status)) return;
    SetHash(self, &self->hashObj, function);
    uhash_setKeyDeleter_nid_postfix(&self->hashObj, uprv_deleteUObject_nid_postfix);
}

void Construct(UHashtableObject* self, std::int32_t* status, const char* function) {
    SetHash(self, nullptr, function);
    Init(self, Hasher(false), Comparator(false), nullptr, status, function);
}

void ConstructDefault(UHashtableObject* self, const char* function) {
    std::int32_t status = 0;
    Construct(self, &status, function);
}

void ConstructCase(UHashtableObject* self, std::int8_t ignoreKeyCase, std::int32_t* status, const char* function) {
    SetHash(self, nullptr, function);
    Init(self, Hasher(ignoreKeyCase != 0), Comparator(ignoreKeyCase != 0), nullptr, status, function);
}

void ConstructCaseSize(UHashtableObject* self, std::int8_t ignoreKeyCase, std::int32_t size, std::int32_t* status, const char* function) {
    SetHash(self, nullptr, function);
    InitSize(self, Hasher(ignoreKeyCase != 0), Comparator(ignoreKeyCase != 0), nullptr, size, status, function);
}

void Destroy(UHashtableObject* self, const char* function) {
    UHashtable* hash = Hash(self, function);
    if (hash) uhash_close_nid_postfix(hash);
}

}

extern "C" {

void APS5_VABI _ZN6icu_689HashtableC1Ev_nid_postfix(UHashtableObject* self) {
    ConstructDefault(self, __func__);
}

void APS5_VABI _ZN6icu_689HashtableC2Ev_nid_postfix(UHashtableObject* self) {
    ConstructDefault(self, __func__);
}

void APS5_VABI _ZN6icu_689HashtableC1ER10UErrorCode_nid_postfix(UHashtableObject* self, std::int32_t* status) {
    Construct(self, status, __func__);
}

void APS5_VABI _ZN6icu_689HashtableC2ER10UErrorCode_nid_postfix(UHashtableObject* self, std::int32_t* status) {
    Construct(self, status, __func__);
}

void APS5_VABI _ZN6icu_689HashtableC1EPFa8UElementS1_ES3_R10UErrorCode_nid_postfix(UHashtableObject* self, UKeyComparator keyComp, UValueComparator valueComp, std::int32_t* status) {
    SetHash(self, nullptr, __func__);
    Init(self, Hasher(false), keyComp, valueComp, status, __func__);
}

void APS5_VABI _ZN6icu_689HashtableC2EPFa8UElementS1_ES3_R10UErrorCode_nid_postfix(UHashtableObject* self, UKeyComparator keyComp, UValueComparator valueComp, std::int32_t* status) {
    SetHash(self, nullptr, __func__);
    Init(self, Hasher(false), keyComp, valueComp, status, __func__);
}

void APS5_VABI _ZN6icu_689HashtableC1EaR10UErrorCode_nid_postfix(UHashtableObject* self, std::int8_t ignoreKeyCase, std::int32_t* status) {
    ConstructCase(self, ignoreKeyCase, status, __func__);
}

void APS5_VABI _ZN6icu_689HashtableC2EaR10UErrorCode_nid_postfix(UHashtableObject* self, std::int8_t ignoreKeyCase, std::int32_t* status) {
    ConstructCase(self, ignoreKeyCase, status, __func__);
}

void APS5_VABI _ZN6icu_689HashtableC1EaiR10UErrorCode_nid_postfix(UHashtableObject* self, std::int8_t ignoreKeyCase, std::int32_t size, std::int32_t* status) {
    ConstructCaseSize(self, ignoreKeyCase, size, status, __func__);
}

void APS5_VABI _ZN6icu_689HashtableC2EaiR10UErrorCode_nid_postfix(UHashtableObject* self, std::int8_t ignoreKeyCase, std::int32_t size, std::int32_t* status) {
    ConstructCaseSize(self, ignoreKeyCase, size, status, __func__);
}

void APS5_VABI _ZN6icu_689HashtableD1Ev_nid_postfix(UHashtableObject* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_689HashtableD2Ev_nid_postfix(UHashtableObject* self) {
    Destroy(self, __func__);
}

void APS5_VABI _ZN6icu_689Hashtable4initEPFi8UElementEPFaS1_S1_ES5_R10UErrorCode_nid_postfix(UHashtableObject* self, UHashFunction keyHash, UKeyComparator keyComp, UValueComparator valueComp, std::int32_t* status) {
    Init(self, keyHash, keyComp, valueComp, status, __func__);
}

void APS5_VABI _ZN6icu_689Hashtable8initSizeEPFi8UElementEPFaS1_S1_ES5_iR10UErrorCode_nid_postfix(UHashtableObject* self, UHashFunction keyHash, UKeyComparator keyComp, UValueComparator valueComp, std::int32_t size, std::int32_t* status) {
    InitSize(self, keyHash, keyComp, valueComp, size, status, __func__);
}

GuestUObjectDeleter APS5_VABI _ZN6icu_689Hashtable15setValueDeleterEPFvPvE_nid_postfix(UHashtableObject* self, GuestUObjectDeleter function) {
    return uhash_setValueDeleter_nid_postfix(Hash(self, __func__), function);
}

std::int32_t APS5_VABI _ZNK6icu_689Hashtable5countEv_nid_postfix(const UHashtableObject* self) {
    return uhash_count_nid_postfix(Hash(self, __func__));
}

void* APS5_VABI _ZNK6icu_689Hashtable3getERKNS_13UnicodeStringE_nid_postfix(const UHashtableObject* self, const void* key) {
    return uhash_get_nid_postfix(Hash(self, __func__), key);
}

std::int32_t APS5_VABI _ZNK6icu_689Hashtable4getiERKNS_13UnicodeStringE_nid_postfix(const UHashtableObject* self, const void* key) {
    return uhash_geti_nid_postfix(Hash(self, __func__), key);
}

void* APS5_VABI _ZN6icu_689Hashtable6removeERKNS_13UnicodeStringE_nid_postfix(UHashtableObject* self, const void* key) {
    return uhash_remove_nid_postfix(Hash(self, __func__), key);
}

std::int32_t APS5_VABI _ZN6icu_689Hashtable7removeiERKNS_13UnicodeStringE_nid_postfix(UHashtableObject* self, const void* key) {
    return uhash_removei_nid_postfix(Hash(self, __func__), key);
}

void APS5_VABI _ZN6icu_689Hashtable9removeAllEv_nid_postfix(UHashtableObject* self) {
    uhash_removeAll_nid_postfix(Hash(self, __func__));
}

const UHashElement* APS5_VABI _ZNK6icu_689Hashtable4findERKNS_13UnicodeStringE_nid_postfix(const UHashtableObject* self, const void* key) {
    return uhash_find_nid_postfix(Hash(self, __func__), key);
}

const UHashElement* APS5_VABI _ZNK6icu_689Hashtable11nextElementERi_nid_postfix(const UHashtableObject* self, std::int32_t* position) {
    return uhash_nextElement_nid_postfix(Hash(self, __func__), position);
}

UKeyComparator APS5_VABI _ZN6icu_689Hashtable16setKeyComparatorEPFa8UElementS1_E_nid_postfix(UHashtableObject* self, UKeyComparator keyComp) {
    return uhash_setKeyComparator_nid_postfix(Hash(self, __func__), keyComp);
}

UValueComparator APS5_VABI _ZN6icu_689Hashtable18setValueComparatorEPFa8UElementS1_E_nid_postfix(UHashtableObject* self, UValueComparator valueComp) {
    return uhash_setValueComparator_nid_postfix(Hash(self, __func__), valueComp);
}

std::int8_t APS5_VABI _ZNK6icu_689Hashtable6equalsERKS0__nid_postfix(const UHashtableObject* self, const UHashtableObject* that) {
    return uhash_equals_nid_postfix(Hash(self, __func__), Hash(that, __func__));
}

}
