#include "prx/libSceIcu/Identified.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "uresdata.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

static_assert(sizeof(Icu::ResourceData) == sizeof(::ResourceData));
static_assert(offsetof(Icu::ResourceData, data) == offsetof(::ResourceData, data));
static_assert(offsetof(Icu::ResourceData, pRoot) == offsetof(::ResourceData, pRoot));
static_assert(offsetof(Icu::ResourceData, p16BitUnits) == offsetof(::ResourceData, p16BitUnits));
static_assert(offsetof(Icu::ResourceData, poolBundleKeys) == offsetof(::ResourceData, poolBundleKeys));
static_assert(offsetof(Icu::ResourceData, rootRes) == offsetof(::ResourceData, rootRes));
static_assert(offsetof(Icu::ResourceData, localKeyLimit) == offsetof(::ResourceData, localKeyLimit));
static_assert(offsetof(Icu::ResourceData, poolBundleStrings) == offsetof(::ResourceData, poolBundleStrings));
static_assert(offsetof(Icu::ResourceData, poolStringIndexLimit) == offsetof(::ResourceData, poolStringIndexLimit));
static_assert(offsetof(Icu::ResourceData, poolStringIndex16Limit) == offsetof(::ResourceData, poolStringIndex16Limit));
static_assert(offsetof(Icu::ResourceData, noFallback) == offsetof(::ResourceData, noFallback));
static_assert(offsetof(Icu::ResourceData, isPoolBundle) == offsetof(::ResourceData, isPoolBundle));
static_assert(offsetof(Icu::ResourceData, usesPoolBundle) == offsetof(::ResourceData, usesPoolBundle));
static_assert(offsetof(Icu::ResourceData, useNativeStrcmp) == offsetof(::ResourceData, useNativeStrcmp));
static_assert(sizeof(Icu::DataInfo) == sizeof(::UDataInfo));

struct PreservedErrno {
    int saved = errno;
    ~PreservedErrno() {
        errno = saved;
    }
};

template <typename T>
T ReadValue(const void* source, const char* caller) {
    T value{};
    if (!source || !GuestCopyIn_nid_no_patch(&value, source, sizeof(T))) {
        GuestFault_nid_no_patch(caller);
    }
    return value;
}

template <typename T>
void WriteValue(void* destination, const T& value, const char* caller) {
    if (!destination) {
        GuestFault_nid_no_patch(caller);
    }
    const GuestArena::HostWrite write(destination, sizeof(T));
    if (!write.Open() || !GuestWritable_nid_no_patch(destination, sizeof(T))) {
        GuestFault_nid_no_patch(caller);
    }
    std::memcpy(destination, &value, sizeof(T));
}

::ResourceData ReadResourceData(const Icu::ResourceData* source, const char* caller) {
    return ReadValue<::ResourceData>(source, caller);
}

bool IsAcceptableInfo(const ::UDataInfo& info) {
    return info.size >= 20 &&
        info.isBigEndian == U_IS_BIG_ENDIAN &&
        info.charsetFamily == U_CHARSET_FAMILY &&
        info.sizeofUChar == U_SIZEOF_UCHAR &&
        info.dataFormat[0] == 0x52 &&
        info.dataFormat[1] == 0x65 &&
        info.dataFormat[2] == 0x73 &&
        info.dataFormat[3] == 0x42 &&
        info.formatVersion[0] >= 1 &&
        info.formatVersion[0] <= 3;
}

bool TableWillSearch(std::uint32_t table) {
    const std::uint32_t type = RES_GET_TYPE(table);
    const std::uint32_t offset = RES_GET_OFFSET(table);
    return (type == URES_TABLE && offset != 0) ||
        type == URES_TABLE16 ||
        (type == URES_TABLE32 && offset != 0);
}

} // namespace

extern "C" {

void APS5_VABI res_read_nid_postfix(
    Icu::ResourceData* pResData,
    const Icu::DataInfo* pInfo,
    const void* inBytes,
    std::int32_t length,
    std::int32_t* errorCode) {
    const PreservedErrno savedErrno;
    const ::ResourceData empty{};
    WriteValue(pResData, empty, __func__);
    const std::int32_t initialStatus = ReadValue<std::int32_t>(errorCode, __func__);
    if (U_FAILURE(static_cast<UErrorCode>(initialStatus))) {
        return;
    }
    const auto info = ReadValue<::UDataInfo>(pInfo, __func__);
    if (IsAcceptableInfo(info)) {
        (void)ReadValue<std::int32_t>(inBytes, __func__);
    }
    ::ResourceData localData{};
    auto localStatus = static_cast<UErrorCode>(initialStatus);
    ::res_read(&localData, &info, inBytes, length, &localStatus);
    WriteValue(pResData, localData, __func__);
    if (static_cast<std::int32_t>(localStatus) != initialStatus) {
        WriteValue(errorCode, static_cast<std::int32_t>(localStatus), __func__);
    }
}

const char16_t* APS5_VABI res_getStringNoTrace_nid_postfix(
    const Icu::ResourceData* pResData,
    std::uint32_t res,
    std::int32_t* pLength) {
    const PreservedErrno savedErrno;
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    std::int32_t localLength = 0;
    const char16_t* result = ::res_getStringNoTrace(&localData, res, &localLength);
    if (pLength) {
        WriteValue(pLength, localLength, __func__);
    }
    return result;
}

const char16_t* APS5_VABI res_getAlias_nid_postfix(
    const Icu::ResourceData* pResData,
    std::uint32_t res,
    std::int32_t* pLength) {
    const PreservedErrno savedErrno;
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    std::int32_t localLength = 0;
    const char16_t* result = ::res_getAlias(&localData, res, &localLength);
    if (pLength) {
        WriteValue(pLength, localLength, __func__);
    }
    return result;
}

const std::uint8_t* APS5_VABI res_getBinaryNoTrace_nid_postfix(
    const Icu::ResourceData* pResData,
    std::uint32_t res,
    std::int32_t* pLength) {
    const PreservedErrno savedErrno;
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    std::int32_t localLength = 0;
    const std::uint8_t* result = ::res_getBinaryNoTrace(&localData, res, &localLength);
    if (pLength) {
        WriteValue(pLength, localLength, __func__);
    }
    return result;
}

const std::int32_t* APS5_VABI res_getIntVectorNoTrace_nid_postfix(
    const Icu::ResourceData* pResData,
    std::uint32_t res,
    std::int32_t* pLength) {
    const PreservedErrno savedErrno;
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    std::int32_t localLength = 0;
    const std::int32_t* result = ::res_getIntVectorNoTrace(&localData, res, &localLength);
    if (pLength) {
        WriteValue(pLength, localLength, __func__);
    }
    return result;
}

std::int32_t APS5_VABI res_countArrayItems_nid_postfix(
    const Icu::ResourceData* pResData,
    std::uint32_t res) {
    const PreservedErrno savedErrno;
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    return ::res_countArrayItems(&localData, res);
}

std::uint32_t APS5_VABI res_getArrayItem_nid_postfix(
    const Icu::ResourceData* pResData,
    std::uint32_t array,
    std::int32_t indexS) {
    const PreservedErrno savedErrno;
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    return ::res_getArrayItem(&localData, array, indexS);
}

std::uint32_t APS5_VABI res_getTableItemByIndex_nid_postfix(
    const Icu::ResourceData* pResData,
    std::uint32_t table,
    std::int32_t indexS,
    const char** key) {
    const PreservedErrno savedErrno;
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    const char* localKey = nullptr;
    const std::uint32_t result = ::res_getTableItemByIndex(&localData, table, indexS, key ? &localKey : nullptr);
    if (result != RES_BOGUS && key) {
        WriteValue(key, localKey, __func__);
    }
    return result;
}

std::uint32_t APS5_VABI res_getTableItemByKey_nid_postfix(
    const Icu::ResourceData* pResData,
    std::uint32_t table,
    std::int32_t* indexS,
    const char** key) {
    const PreservedErrno savedErrno;
    if (!key) {
        return RES_BOGUS;
    }
    const char* localKey = ReadValue<const char*>(key, __func__);
    if (!localKey) {
        return RES_BOGUS;
    }
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    std::int32_t localIndex = -1;
    const char* resolvedKey = localKey;
    const std::uint32_t result = ::res_getTableItemByKey(&localData, table, &localIndex, &resolvedKey);
    if (TableWillSearch(table)) {
        WriteValue(indexS, localIndex, __func__);
    }
    if (result != RES_BOGUS) {
        WriteValue(key, resolvedKey, __func__);
    }
    return result;
}

std::uint32_t APS5_VABI res_getResource_nid_postfix(
    const Icu::ResourceData* pResData,
    const char* key) {
    const PreservedErrno savedErrno;
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    if (!key) {
        return RES_BOGUS;
    }
    return ::res_getResource(&localData, key);
}

}
