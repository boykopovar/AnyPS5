// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
/*
******************************************************************************
* Copyright (C) 1997-2016, International Business Machines Corporation and
* others. All Rights Reserved.
******************************************************************************
*/
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresbund.cpp

#include "prx/libSceIcu/ExtraHost.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

constexpr std::size_t Icu68ResourceBundleSize = 200;
constexpr std::size_t Icu68ResourceDataEntryOffset = 8;
constexpr std::size_t Icu68ResourceOffset = 172;
constexpr std::uint32_t IntegerType = 7;
constexpr std::uint32_t TypeShift = 28;
constexpr std::uint32_t ValueMask = 0x0fffffff;
constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t ResourceTypeMismatch = 17;

bool CopyIn(void* destination, const void* source, std::size_t bytes, int savedErrno, const char* caller) {
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) NotImplemented_nid_no_patch(caller);
    return copied;
}

void CopyOut(void* destination, const void* source, std::size_t bytes, int savedErrno, const char* caller) {
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!copied) NotImplemented_nid_no_patch(caller);
}

}

extern "C" {

void APS5_VABI ures_close(UResourceBundle* resB) {
    if (!resB) {
        return;
    }
    Icu::ResourceClose(resB);
}

UResourceBundle* APS5_VABI ures_open(const char* packageName, const char* locale, std::int32_t* status) {
    return static_cast<UResourceBundle*>(Icu::ResourceOpen(packageName, locale, status));
}

UResourceBundle* APS5_VABI ures_openDirect_nid_postfix(const char* packageName, const char* locale, std::int32_t* status) {
    return static_cast<UResourceBundle*>(Icu::ResourceOpenDirect(packageName, locale, status));
}

UResourceBundle* APS5_VABI ures_openNoDefault_nid_postfix(const char* packageName, const char* locale, std::int32_t* status) {
    return static_cast<UResourceBundle*>(Icu::ResourceOpenNoDefault(packageName, locale, status));
}

void APS5_VABI ures_openFillIn_nid_postfix(UResourceBundle* r, const char* packageName, const char* localeID, std::int32_t* status) {
    Icu::ResourceOpenFillIn(r, packageName, localeID, status);
}

void APS5_VABI ures_openDirectFillIn_nid_postfix(UResourceBundle* r, const char* packageName, const char* localeID, std::int32_t* status) {
    Icu::ResourceOpenDirectFillIn(r, packageName, localeID, status);
}

UResourceBundle* APS5_VABI ures_getByKey(const UResourceBundle* resB, const char* key, UResourceBundle* fillIn, std::int32_t* status) {
    return static_cast<UResourceBundle*>(Icu::ResourceGetByKey(resB, key, fillIn, status));
}

UResourceBundle* APS5_VABI ures_getByKeyWithFallback_nid_postfix(const UResourceBundle* resB, const char* inKey, UResourceBundle* fillIn, std::int32_t* status) {
    return static_cast<UResourceBundle*>(Icu::ResourceGetByKeyWithFallback(resB, inKey, fillIn, status));
}

UResourceBundle* APS5_VABI ures_getByIndex_nid_postfix(const UResourceBundle* resB, std::int32_t indexR, UResourceBundle* fillIn, std::int32_t* status) {
    return static_cast<UResourceBundle*>(Icu::ResourceGetByIndex(resB, indexR, fillIn, status));
}

UResourceBundle* APS5_VABI ures_getNextResource_nid_postfix(UResourceBundle* resB, UResourceBundle* fillIn, std::int32_t* status) {
    return static_cast<UResourceBundle*>(Icu::ResourceGetNextResource(resB, fillIn, status));
}

const char16_t* APS5_VABI ures_getString_nid_postfix(const UResourceBundle* resB, std::int32_t* len, std::int32_t* status) {
    return Icu::ResourceGetString(resB, len, status);
}

const char16_t* APS5_VABI ures_getStringByKey(const UResourceBundle* resB, const char* key, std::int32_t* len, std::int32_t* status) {
    return Icu::ResourceGetStringByKey(resB, key, len, status);
}

const char16_t* APS5_VABI ures_getStringByKeyWithFallback_nid_postfix(const UResourceBundle* resB, const char* inKey, std::int32_t* len, std::int32_t* status) {
    return Icu::ResourceGetStringByKeyWithFallback(resB, inKey, len, status);
}

const char16_t* APS5_VABI ures_getStringByIndex_nid_postfix(const UResourceBundle* resB, std::int32_t indexS, std::int32_t* len, std::int32_t* status) {
    return Icu::ResourceGetStringByIndex(resB, indexS, len, status);
}

const char16_t* APS5_VABI ures_getNextString_nid_postfix(UResourceBundle* resB, std::int32_t* len, const char** key, std::int32_t* status) {
    return Icu::ResourceGetNextString(resB, len, key, status);
}

const std::uint8_t* APS5_VABI ures_getBinary_nid_postfix(const UResourceBundle* resB, std::int32_t* len, std::int32_t* status) {
    return Icu::ResourceGetBinary(resB, len, status);
}

std::int32_t APS5_VABI ures_getInt_nid_postfix(const UResourceBundle* resB, std::int32_t* status) {
    return Icu::ResourceGetInt(resB, status);
}

const std::int32_t* APS5_VABI ures_getIntVector_nid_postfix(const UResourceBundle* resB, std::int32_t* len, std::int32_t* status) {
    return Icu::ResourceGetIntVector(resB, len, status);
}

std::int32_t APS5_VABI ures_getSize_nid_postfix(const UResourceBundle* resB) {
    return Icu::ResourceGetSize(resB);
}

std::int32_t APS5_VABI ures_getType_nid_postfix(const UResourceBundle* resB) {
    return Icu::ResourceGetType(resB);
}

const char* APS5_VABI ures_getKey_nid_postfix(const UResourceBundle* resB) {
    return Icu::ResourceGetKey(resB);
}

void APS5_VABI ures_getVersion_nid_postfix(const UResourceBundle* resB, std::uint8_t* versionInfo) {
    Icu::ResourceGetVersion(resB, versionInfo);
}

const char* APS5_VABI ures_getVersionNumber_nid_postfix(const UResourceBundle* resB) {
    return Icu::ResourceGetVersionNumber(resB);
}

const char* APS5_VABI ures_getVersionNumberInternal_nid_postfix(const UResourceBundle* resB) {
    return Icu::ResourceGetVersionNumberInternal(resB);
}

void APS5_VABI ures_getVersionByKey_nid_postfix(const UResourceBundle* resB, const char* key, std::uint8_t* versionInfo, std::int32_t* status) {
    Icu::ResourceGetVersionByKey(resB, key, versionInfo, status);
}

const char* APS5_VABI ures_getLocaleByType_nid_postfix(const UResourceBundle* resB, std::int32_t type, std::int32_t* status) {
    return Icu::ResourceGetLocaleByType(resB, type, status);
}

UEnumeration* APS5_VABI ures_getKeywordValues_nid_postfix(const char* path, const char* keyword, std::int32_t* status) {
    return Icu::ResourceGetKeywordValues(path, keyword, status);
}

void APS5_VABI ures_resetIterator_nid_postfix(UResourceBundle* resB) {
    Icu::ResourceResetIterator(resB);
}

UResourceBundle* APS5_VABI ures_findResource_nid_postfix(const char* pathToResource, UResourceBundle* fillIn, std::int32_t* status) {
    return static_cast<UResourceBundle*>(Icu::ResourceFindResource(pathToResource, fillIn, status));
}

UResourceBundle* APS5_VABI ures_findSubResource_nid_postfix(const UResourceBundle* resB, const char* pathToSubResource, UResourceBundle* fillIn, std::int32_t* status) {
    return static_cast<UResourceBundle*>(Icu::ResourceFindSubResource(resB, pathToSubResource, fillIn, status));
}

void APS5_VABI ures_getValueWithFallback_nid_postfix(const UResourceBundle* bundle, const char* path, UResourceBundle* tempFillIn, void* value, std::int32_t* status) {
    Icu::ResourceGetValueWithFallback(bundle, path, tempFillIn, value, status);
}

void APS5_VABI ures_getAllItemsWithFallback_nid_postfix(const UResourceBundle* bundle, const char* path, void* sink, std::int32_t* status) {
    Icu::ResourceGetAllItemsWithFallback(bundle, path, sink, status);
}

std::int32_t APS5_VABI ures_swap_nid_postfix(const void* ds, const void* inData, std::int32_t length, void* outData, std::int32_t* status) {
    return Icu::ResourceSwap(ds, inData, length, outData, status);
}

void APS5_VABI ures_initStackObject_nid_postfix(UResourceBundle* resB) {
    std::memset(resB, 0, Icu68ResourceBundleSize);
}

const char* APS5_VABI ures_getLocaleInternal_nid_postfix(const UResourceBundle* bundle, std::int32_t* status) {
    if (!status) return nullptr;
    const int savedErrno = errno;
    std::int32_t currentStatus;
    CopyIn(&currentStatus, status, sizeof(currentStatus), savedErrno, __func__);
    if (currentStatus > 0) return nullptr;
    if (!bundle) {
        currentStatus = IllegalArgument;
        CopyOut(status, &currentStatus, sizeof(currentStatus), savedErrno, __func__);
        return nullptr;
    }

    const auto address = reinterpret_cast<std::uintptr_t>(bundle);
    if (address > UINTPTR_MAX - Icu68ResourceDataEntryOffset) NotImplemented_nid_no_patch(__func__);
    const void* entry;
    CopyIn(&entry, reinterpret_cast<const void*>(address + Icu68ResourceDataEntryOffset), sizeof(entry), savedErrno,
           __func__);
    const char* name;
    CopyIn(&name, entry, sizeof(name), savedErrno, __func__);
    return name;
}

const char* APS5_VABI ures_getLocale_nid_postfix(const UResourceBundle* bundle, std::int32_t* status) {
    return ures_getLocaleInternal_nid_postfix(bundle, status);
}

std::uint32_t APS5_VABI ures_getUInt_nid_postfix(const UResourceBundle* resB, std::int32_t* status) {
    constexpr std::uint32_t failure = UINT32_MAX;
    if (!status) return failure;

    const int savedErrno = errno;
    std::int32_t currentStatus;
    CopyIn(&currentStatus, status, sizeof(currentStatus), savedErrno, __func__);
    if (currentStatus > 0) return failure;
    if (!resB) {
        currentStatus = IllegalArgument;
        CopyOut(status, &currentStatus, sizeof(currentStatus), savedErrno, __func__);
        return failure;
    }

    std::uint32_t resource;
    const auto* resourceAddress = reinterpret_cast<const std::uint8_t*>(resB) + Icu68ResourceOffset;
    CopyIn(&resource, resourceAddress, sizeof(resource), savedErrno, __func__);
    if ((resource >> TypeShift) != IntegerType) {
        currentStatus = ResourceTypeMismatch;
        CopyOut(status, &currentStatus, sizeof(currentStatus), savedErrno, __func__);
        return failure;
    }
    return resource & ValueMask;
}

}
