// © 2016 and later: Unicode, Inc. and others.
// License & terms of use: http://www.unicode.org/copyright.html
/*
******************************************************************************
* Copyright (C) 1997-2016, International Business Machines Corporation and
* others. All Rights Reserved.
******************************************************************************
*/
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresbund.cpp
// https://github.com/unicode-org/icu/blob/84e1f26ea77152936e70d53178a816dbfbf69989/icu4c/source/common/uresdata.cpp

#include "prx/libSceIcu/include/LegacyExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "unicode/ures.h"
#include "uresimp.h"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

constexpr std::int32_t IllegalArgument = 1;
constexpr std::int32_t ResourceTypeMismatch = 17;
constexpr std::uint32_t TypeShift = 28;
constexpr std::uint32_t SignBit = 0x08000000u;
constexpr std::uint32_t SignExtension = 0xf0000000u;
constexpr std::uint32_t MagnitudeMask = 0x07ffffffu;
constexpr std::int32_t IntegerType = 7;
constexpr std::int32_t PublicTypes[16] = { 0, 1, 2, 3, 2, 2, 0, 7, 8, 8, -1, -1, -1, -1, 14, -1 };

void ReadGuest(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!readable) throw std::invalid_argument(std::string(caller) + ": unreadable guest memory");
}

void WriteGuest(void* destination, const void* source, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool writable = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    if (!writable) throw std::invalid_argument(std::string(caller) + ": unwritable guest memory");
}

void RequireWritable(void* address, std::size_t bytes, const char* caller) {
    if (!address) return;
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(address, bytes);
    errno = savedErrno;
    if (!writable) throw std::invalid_argument(std::string(caller) + ": unwritable guest output");
}

void RequireBundle(const UResourceBundle* bundle, const char* caller) {
    if (!bundle) return;
    std::array<std::uint8_t, sizeof(UResourceBundle)> scratch{};
    ReadGuest(scratch.data(), bundle, scratch.size(), caller);
}

template <typename TValue>
TValue ReadField(const void* base, std::size_t offset, const char* caller) {
    TValue value{};
    const auto* address = static_cast<const std::uint8_t*>(base) + offset;
    ReadGuest(&value, address, sizeof(value), caller);
    return value;
}

std::int32_t ReadStatus(const std::int32_t* status, const char* caller) {
    std::int32_t value = 0;
    ReadGuest(&value, status, sizeof(value), caller);
    return value;
}

void WriteStatus(std::int32_t* status, std::int32_t value, const char* caller) {
    WriteGuest(status, &value, sizeof(value), caller);
}

const char* EntryName(const UResourceBundle* bundle, std::size_t entryOffset, const char* caller) {
    const void* entry = ReadField<const void*>(bundle, entryOffset, caller);
    if (!entry) throw std::invalid_argument(std::string(caller) + ": null resource data entry");
    return ReadField<const char*>(entry, offsetof(UResourceDataEntry, fName), caller);
}

} // namespace

extern "C" {

std::int32_t APS5_VABI ures_getType_nid_postfix(const UResourceBundle* resB) {
    if (!resB) return -1;
    const std::uint32_t resource = ReadField<std::uint32_t>(resB, offsetof(UResourceBundle, fRes), __func__);
    return PublicTypes[resource >> TypeShift];
}

std::int32_t APS5_VABI ures_getSize_nid_postfix(const UResourceBundle* resB) {
    if (!resB) return 0;
    return ReadField<std::int32_t>(resB, offsetof(UResourceBundle, fSize), __func__);
}

const char* APS5_VABI ures_getKey_nid_postfix(const UResourceBundle* resB) {
    if (!resB) return nullptr;
    return ReadField<const char*>(resB, offsetof(UResourceBundle, fKey), __func__);
}

std::int32_t APS5_VABI ures_getInt_nid_postfix(const UResourceBundle* resB, std::int32_t* status) {
    constexpr std::int32_t failure = static_cast<std::int32_t>(0xffffffffu);
    if (!status) return failure;
    const std::int32_t currentStatus = ReadStatus(status, __func__);
    if (currentStatus > 0) return failure;
    if (!resB) {
        WriteStatus(status, IllegalArgument, __func__);
        return failure;
    }
    const std::uint32_t resource = ReadField<std::uint32_t>(resB, offsetof(UResourceBundle, fRes), __func__);
    if (static_cast<std::int32_t>(resource >> TypeShift) != IntegerType) {
        WriteStatus(status, ResourceTypeMismatch, __func__);
        return failure;
    }
    const std::uint32_t value = (resource & SignBit) ? (resource | SignExtension) : (resource & MagnitudeMask);
    return static_cast<std::int32_t>(value);
}

const char* APS5_VABI ures_getLocaleByType_nid_postfix(
    const UResourceBundle* resB, std::int32_t type, std::int32_t* status) {
    if (!status) return nullptr;
    const std::int32_t currentStatus = ReadStatus(status, __func__);
    if (currentStatus > 0) return nullptr;
    if (!resB) {
        WriteStatus(status, IllegalArgument, __func__);
        return nullptr;
    }
    if (type == 0) return EntryName(resB, offsetof(UResourceBundle, fData), __func__);
    if (type == 1) return EntryName(resB, offsetof(UResourceBundle, fValidLocaleDataEntry), __func__);
    WriteStatus(status, IllegalArgument, __func__);
    return nullptr;
}

const char16_t* APS5_VABI ures_getString_nid_postfix(
    const UResourceBundle* resB, std::int32_t* length, std::int32_t* status) {
    RequireBundle(resB, __func__);
    RequireWritable(length, sizeof(std::int32_t), __func__);
    RequireWritable(status, sizeof(std::int32_t), __func__);
    const GuestArena::HostWrite lengthWrite(length, length ? sizeof(std::int32_t) : 0u);
    const GuestArena::HostWrite statusWrite(status, status ? sizeof(std::int32_t) : 0u);
    return reinterpret_cast<const char16_t*>(ures_getString(resB, length, reinterpret_cast<UErrorCode*>(status)));
}

const char16_t* APS5_VABI ures_getStringByIndex_nid_postfix(const UResourceBundle* resB, std::int32_t index,
    std::int32_t* length, std::int32_t* status) {
    RequireBundle(resB, __func__);
    RequireWritable(length, sizeof(std::int32_t), __func__);
    RequireWritable(status, sizeof(std::int32_t), __func__);
    const GuestArena::HostWrite lengthWrite(length, length ? sizeof(std::int32_t) : 0u);
    const GuestArena::HostWrite statusWrite(status, status ? sizeof(std::int32_t) : 0u);
    return reinterpret_cast<const char16_t*>(
        ures_getStringByIndex(resB, index, length, reinterpret_cast<UErrorCode*>(status)));
}

const std::uint8_t* APS5_VABI ures_getBinary_nid_postfix(
    const UResourceBundle* resB, std::int32_t* length, std::int32_t* status) {
    RequireBundle(resB, __func__);
    RequireWritable(length, sizeof(std::int32_t), __func__);
    RequireWritable(status, sizeof(std::int32_t), __func__);
    const GuestArena::HostWrite lengthWrite(length, length ? sizeof(std::int32_t) : 0u);
    const GuestArena::HostWrite statusWrite(status, status ? sizeof(std::int32_t) : 0u);
    return ures_getBinary(resB, length, reinterpret_cast<UErrorCode*>(status));
}

const std::int32_t* APS5_VABI ures_getIntVector_nid_postfix(
    const UResourceBundle* resB, std::int32_t* length, std::int32_t* status) {
    RequireBundle(resB, __func__);
    RequireWritable(length, sizeof(std::int32_t), __func__);
    RequireWritable(status, sizeof(std::int32_t), __func__);
    const GuestArena::HostWrite lengthWrite(length, length ? sizeof(std::int32_t) : 0u);
    const GuestArena::HostWrite statusWrite(status, status ? sizeof(std::int32_t) : 0u);
    return ures_getIntVector(resB, length, reinterpret_cast<UErrorCode*>(status));
}

UResourceBundle* APS5_VABI ures_getByIndex_nid_postfix(const UResourceBundle* resB, std::int32_t index,
    UResourceBundle* fillIn, std::int32_t* status) {
    RequireBundle(resB, __func__);
    RequireBundle(fillIn, __func__);
    RequireWritable(fillIn, sizeof(UResourceBundle), __func__);
    RequireWritable(status, sizeof(std::int32_t), __func__);
    const GuestArena::HostWrite fillWrite(fillIn, fillIn ? sizeof(UResourceBundle) : 0u);
    const GuestArena::HostWrite statusWrite(status, status ? sizeof(std::int32_t) : 0u);
    return ures_getByIndex(resB, index, fillIn, reinterpret_cast<UErrorCode*>(status));
}

const char* APS5_VABI ures_getVersionNumberInternal_nid_postfix(const UResourceBundle* resB) {
    RequireBundle(resB, __func__);
    return ures_getVersionNumberInternal(resB);
}

}
