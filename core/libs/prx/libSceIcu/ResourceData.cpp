#include "prx/libSceIcu/Identified.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "cstring.h"
#include "uinvchar.h"
#include "uresdata.h"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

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

void ReadBytes(void* destination, const void* source, std::size_t size, const char* caller) {
    if (size == 0) {
        return;
    }
    if (!source || !GuestCopyIn_nid_no_patch(destination, source, size)) {
        GuestFault_nid_no_patch(caller);
    }
}

template <typename T>
T ReadValue(const void* source, const char* caller) {
    T value{};
    ReadBytes(&value, source, sizeof(T), caller);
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

std::string ReadGuestCString(const char* source, const char* caller) {
    if (!source) {
        GuestFault_nid_no_patch(caller);
    }
    std::string result;
    for (std::size_t offset = 0;; ++offset) {
        const char ch = ReadValue<char>(source + offset, caller);
        if (ch == '\0') {
            return result;
        }
        result.push_back(ch);
    }
}

std::vector<char16_t> ReadGuestU16String(const char16_t* source, char16_t first, const char* caller) {
    if (!source) {
        GuestFault_nid_no_patch(caller);
    }
    std::vector<char16_t> result;
    result.push_back(first);
    if (first == 0) {
        return result;
    }
    for (std::size_t offset = 1;; ++offset) {
        const char16_t unit = ReadValue<char16_t>(source + offset, caller);
        result.push_back(unit);
        if (unit == 0) {
            return result;
        }
    }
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

const char* ResolveKey16(const ::ResourceData& data, std::uint16_t keyOffset, const char* caller) {
    if (static_cast<std::int32_t>(keyOffset) < data.localKeyLimit) {
        if (!data.pRoot) {
            GuestFault_nid_no_patch(caller);
        }
        return reinterpret_cast<const char*>(data.pRoot) + keyOffset;
    }
    if (!data.poolBundleKeys) {
        GuestFault_nid_no_patch(caller);
    }
    return data.poolBundleKeys + (static_cast<std::int32_t>(keyOffset) - data.localKeyLimit);
}

const char* ResolveKey32(const ::ResourceData& data, std::int32_t keyOffset, const char* caller) {
    if (keyOffset >= 0) {
        if (!data.pRoot) {
            GuestFault_nid_no_patch(caller);
        }
        return reinterpret_cast<const char*>(data.pRoot) + keyOffset;
    }
    if (!data.poolBundleKeys) {
        GuestFault_nid_no_patch(caller);
    }
    return data.poolBundleKeys + (keyOffset & 0x7fffffff);
}

int CompareTableKeys(bool useNativeStrcmp, const char* left, const char* right) {
    if (useNativeStrcmp) {
        return std::strcmp(left, right);
    }
    return uprv_compareInvCharsAsAscii(left, right);
}

std::uint32_t MakeResource16ViaIcu(const ::ResourceData& localData, std::uint16_t item16) {
    const std::uint16_t hostArray[2] = {1, item16};
    ::ResourceData hostData = localData;
    hostData.p16BitUnits = hostArray;
    return ::res_getArrayItem(&hostData, URES_MAKE_RESOURCE(URES_ARRAY16, 0), 0);
}

std::uint32_t FindTableItemByKey(
    const ::ResourceData& localData,
    std::uint32_t table,
    const std::string& hostKey,
    std::int32_t& outIndex,
    const char*& outKey,
    const char* caller) {
    const std::uint32_t offset = RES_GET_OFFSET(table);
    switch (RES_GET_TYPE(table)) {
    case URES_TABLE: {
        if (offset == 0) {
            break;
        }
        if (!localData.pRoot) {
            GuestFault_nid_no_patch(caller);
        }
        const auto* base = reinterpret_cast<const std::uint16_t*>(localData.pRoot + offset);
        const std::int32_t length = ReadValue<std::uint16_t>(base, caller);
        const std::uint16_t* keys = base + 1;
        std::int32_t start = 0;
        std::int32_t limit = length;
        while (start < limit) {
            const std::int32_t mid = start + (limit - start) / 2;
            const std::uint16_t keyOffset = ReadValue<std::uint16_t>(keys + mid, caller);
            const char* guestKeyPtr = ResolveKey16(localData, keyOffset, caller);
            const std::string tableKey = ReadGuestCString(guestKeyPtr, caller);
            const int cmp = CompareTableKeys(localData.useNativeStrcmp != 0, hostKey.c_str(), tableKey.c_str());
            if (cmp < 0) {
                limit = mid;
            } else if (cmp > 0) {
                start = mid + 1;
            } else {
                outIndex = mid;
                outKey = guestKeyPtr;
                const auto* items = reinterpret_cast<const std::uint32_t*>(keys + length + (~length & 1));
                return ReadValue<std::uint32_t>(items + mid, caller);
            }
        }
        outIndex = -1;
        return RES_BOGUS;
    }
    case URES_TABLE16: {
        if (!localData.p16BitUnits) {
            GuestFault_nid_no_patch(caller);
        }
        const std::uint16_t* base = localData.p16BitUnits + offset;
        const std::int32_t length = ReadValue<std::uint16_t>(base, caller);
        const std::uint16_t* keys = base + 1;
        std::int32_t start = 0;
        std::int32_t limit = length;
        while (start < limit) {
            const std::int32_t mid = start + (limit - start) / 2;
            const std::uint16_t keyOffset = ReadValue<std::uint16_t>(keys + mid, caller);
            const char* guestKeyPtr = ResolveKey16(localData, keyOffset, caller);
            const std::string tableKey = ReadGuestCString(guestKeyPtr, caller);
            const int cmp = CompareTableKeys(localData.useNativeStrcmp != 0, hostKey.c_str(), tableKey.c_str());
            if (cmp < 0) {
                limit = mid;
            } else if (cmp > 0) {
                start = mid + 1;
            } else {
                outIndex = mid;
                outKey = guestKeyPtr;
                const std::uint16_t item16 = ReadValue<std::uint16_t>(keys + length + mid, caller);
                return MakeResource16ViaIcu(localData, item16);
            }
        }
        outIndex = -1;
        return RES_BOGUS;
    }
    case URES_TABLE32: {
        if (offset == 0) {
            break;
        }
        if (!localData.pRoot) {
            GuestFault_nid_no_patch(caller);
        }
        const std::int32_t* base = localData.pRoot + offset;
        const std::int32_t length = ReadValue<std::int32_t>(base, caller);
        const std::int32_t* keys = base + 1;
        std::int32_t start = 0;
        std::int32_t limit = length;
        while (start < limit) {
            const std::int32_t mid = start + (limit - start) / 2;
            const std::int32_t keyOffset = ReadValue<std::int32_t>(keys + mid, caller);
            const char* guestKeyPtr = ResolveKey32(localData, keyOffset, caller);
            const std::string tableKey = ReadGuestCString(guestKeyPtr, caller);
            const int cmp = CompareTableKeys(localData.useNativeStrcmp != 0, hostKey.c_str(), tableKey.c_str());
            if (cmp < 0) {
                limit = mid;
            } else if (cmp > 0) {
                start = mid + 1;
            } else {
                outIndex = mid;
                outKey = guestKeyPtr;
                return ReadValue<std::uint32_t>(
                    keys + static_cast<std::size_t>(length) + static_cast<std::size_t>(mid),
                    caller);
            }
        }
        outIndex = -1;
        return RES_BOGUS;
    }
    default:
        break;
    }
    return RES_BOGUS;
}

struct GuestTable {
    const std::uint16_t* keys16;
    const std::int32_t* keys32;
    const std::uint16_t* items16;
    const std::uint32_t* items32;
    std::int32_t length;
};

struct GuestArray {
    const std::uint16_t* items16;
    const std::uint32_t* items32;
    std::int32_t length;
};

constexpr std::size_t ValueDataOffset = 8;
constexpr std::size_t ValueResourceOffset = 72;

::ResourceData ReadValueData(const void* value, const char* caller) {
    if (!value) {
        GuestFault_nid_no_patch(caller);
    }
    return ReadValue<::ResourceData>(static_cast<const std::uint8_t*>(value) + ValueDataOffset, caller);
}

void WriteValueResource(void* value, std::uint32_t resource, const char* caller) {
    if (!value) {
        GuestFault_nid_no_patch(caller);
    }
    WriteValue(static_cast<std::uint8_t*>(value) + ValueResourceOffset, resource, caller);
}

const char* KeyAt(const GuestTable& table, const ::ResourceData& data, std::int32_t index, const char* caller) {
    if (table.keys16) {
        return ResolveKey16(data, ReadValue<std::uint16_t>(table.keys16 + index, caller), caller);
    }
    if (table.keys32) {
        return ResolveKey32(data, ReadValue<std::int32_t>(table.keys32 + index, caller), caller);
    }
    GuestFault_nid_no_patch(caller);
}

std::uint32_t ItemAt(
    const std::uint16_t* items16,
    const std::uint32_t* items32,
    const ::ResourceData& data,
    std::int32_t index,
    const char* caller) {
    if (items16) {
        return MakeResource16ViaIcu(data, ReadValue<std::uint16_t>(items16 + index, caller));
    }
    if (items32) {
        return ReadValue<std::uint32_t>(items32 + index, caller);
    }
    GuestFault_nid_no_patch(caller);
}

std::int32_t FindKey(const GuestTable& table, const ::ResourceData& data, const std::string& wanted, const char* caller) {
    std::int32_t start = 0;
    std::int32_t limit = table.length;
    while (start < limit) {
        const std::int32_t mid = start + (limit - start) / 2;
        const std::string tableKey = ReadGuestCString(KeyAt(table, data, mid, caller), caller);
        const int cmp = CompareTableKeys(data.useNativeStrcmp != 0, wanted.c_str(), tableKey.c_str());
        if (cmp < 0) {
            limit = mid;
        } else if (cmp > 0) {
            start = mid + 1;
        } else {
            return mid;
        }
    }
    return -1;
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
    ::ResourceData localData{};
    auto localStatus = static_cast<UErrorCode>(initialStatus);
    if (!IsAcceptableInfo(info)) {
        ::res_read(&localData, &info, nullptr, length, &localStatus);
    } else {
        std::int32_t headerWords[8]{};
        headerWords[0] = ReadValue<std::int32_t>(inBytes, __func__);
        const bool isV10 = info.formatVersion[0] == 1 && info.formatVersion[1] == 0;
        const bool validMinLen = length < 0 || (length / 4) >= (isV10 ? 1 : 6);
        const bool rootIsTable = URES_IS_TABLE(RES_GET_TYPE(static_cast<std::uint32_t>(headerWords[0])));
        std::int32_t indexLength = 0;
        if (!isV10 && validMinLen && rootIsTable) {
            const auto* guestRoot = static_cast<const std::int32_t*>(inBytes);
            headerWords[1] = ReadValue<std::int32_t>(guestRoot + 1, __func__);
            indexLength = headerWords[1] & 0xff;
            if (indexLength > URES_INDEX_MAX_TABLE_LENGTH &&
                (length < 0 || length >= ((1 + indexLength) << 2))) {
                bool lengthFitsBundle = true;
                if (length >= 0) {
                    headerWords[1 + URES_INDEX_BUNDLE_TOP] =
                        ReadValue<std::int32_t>(guestRoot + 1 + URES_INDEX_BUNDLE_TOP, __func__);
                    lengthFitsBundle = length >= (headerWords[1 + URES_INDEX_BUNDLE_TOP] << 2);
                }
                if (lengthFitsBundle) {
                    headerWords[1 + URES_INDEX_KEYS_TOP] =
                        ReadValue<std::int32_t>(guestRoot + 1 + URES_INDEX_KEYS_TOP, __func__);
                    if (indexLength > URES_INDEX_ATTRIBUTES) {
                        headerWords[1 + URES_INDEX_ATTRIBUTES] =
                            ReadValue<std::int32_t>(guestRoot + 1 + URES_INDEX_ATTRIBUTES, __func__);
                    }
                    const std::int32_t attributes = indexLength > URES_INDEX_ATTRIBUTES
                        ? headerWords[1 + URES_INDEX_ATTRIBUTES]
                        : 0;
                    const bool usesOrIsPool =
                        (attributes & (URES_ATT_IS_POOL_BUNDLE | URES_ATT_USES_POOL_BUNDLE)) != 0;
                    if (indexLength > URES_INDEX_16BIT_TOP &&
                        (!usesOrIsPool || indexLength > URES_INDEX_POOL_CHECKSUM)) {
                        headerWords[1 + URES_INDEX_16BIT_TOP] =
                            ReadValue<std::int32_t>(guestRoot + 1 + URES_INDEX_16BIT_TOP, __func__);
                    }
                }
            }
        }
        ::res_read(&localData, &info, headerWords, length, &localStatus);
        const auto* guestRoot = static_cast<const std::int32_t*>(inBytes);
        localData.pRoot = guestRoot;
        if (U_SUCCESS(localStatus) &&
            !isV10 &&
            indexLength > URES_INDEX_16BIT_TOP &&
            headerWords[1 + URES_INDEX_16BIT_TOP] > headerWords[1 + URES_INDEX_KEYS_TOP]) {
            localData.p16BitUnits = reinterpret_cast<const std::uint16_t*>(
                guestRoot + headerWords[1 + URES_INDEX_KEYS_TOP]);
        }
    }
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
    const std::uint32_t offset = RES_GET_OFFSET(res);
    const char16_t* result = nullptr;
    std::int32_t localLength = 0;
    if (RES_GET_TYPE(res) == URES_STRING_V2) {
        const char16_t* guestPtr = nullptr;
        if (static_cast<std::int32_t>(offset) < localData.poolStringIndexLimit) {
            if (!localData.poolBundleStrings) {
                GuestFault_nid_no_patch(__func__);
            }
            guestPtr = reinterpret_cast<const char16_t*>(localData.poolBundleStrings) + offset;
        } else {
            if (!localData.p16BitUnits) {
                GuestFault_nid_no_patch(__func__);
            }
            guestPtr = reinterpret_cast<const char16_t*>(localData.p16BitUnits) +
                static_cast<std::ptrdiff_t>(
                    static_cast<std::int64_t>(offset) - static_cast<std::int64_t>(localData.poolStringIndexLimit));
        }
        const char16_t first = ReadValue<char16_t>(guestPtr, __func__);
        std::vector<char16_t> hostUnits;
        if (!U16_IS_TRAIL(first)) {
            hostUnits = ReadGuestU16String(guestPtr, first, __func__);
        } else if (first < 0xdfef) {
            hostUnits = {first};
        } else if (first < 0xdfff) {
            hostUnits = {first, ReadValue<char16_t>(guestPtr + 1, __func__)};
        } else {
            hostUnits = {
                first,
                ReadValue<char16_t>(guestPtr + 1, __func__),
                ReadValue<char16_t>(guestPtr + 2, __func__)
            };
        }
        ::ResourceData hostData{};
        hostData.p16BitUnits = reinterpret_cast<const std::uint16_t*>(hostUnits.data());
        const char16_t* hostResult = ::res_getStringNoTrace(
            &hostData,
            URES_MAKE_RESOURCE(URES_STRING_V2, 0),
            &localLength);
        result = guestPtr + (hostResult - hostUnits.data());
    } else if (res == offset) {
        if (res == 0) {
            result = ::res_getStringNoTrace(&localData, res, &localLength);
        } else {
            if (!localData.pRoot) {
                GuestFault_nid_no_patch(__func__);
            }
            const std::int32_t hostWords[2] = {0, ReadValue<std::int32_t>(localData.pRoot + res, __func__)};
            ::ResourceData hostData{};
            hostData.pRoot = hostWords;
            (void)::res_getStringNoTrace(&hostData, 1u, &localLength);
            result = reinterpret_cast<const char16_t*>(localData.pRoot + res + 1);
        }
    } else {
        result = ::res_getStringNoTrace(&localData, res, &localLength);
    }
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
    const std::uint32_t offset = RES_GET_OFFSET(res);
    const char16_t* result = nullptr;
    std::int32_t localLength = 0;
    if (RES_GET_TYPE(res) == URES_ALIAS && offset != 0) {
        if (!localData.pRoot) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::int32_t hostWords[2] = {0, ReadValue<std::int32_t>(localData.pRoot + offset, __func__)};
        ::ResourceData hostData{};
        hostData.pRoot = hostWords;
        (void)::res_getAlias(&hostData, URES_MAKE_RESOURCE(URES_ALIAS, 1), &localLength);
        result = reinterpret_cast<const char16_t*>(localData.pRoot + offset + 1);
    } else {
        result = ::res_getAlias(&localData, res, &localLength);
    }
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
    const std::uint32_t offset = RES_GET_OFFSET(res);
    const std::uint8_t* result = nullptr;
    std::int32_t localLength = 0;
    if (RES_GET_TYPE(res) == URES_BINARY && offset != 0) {
        if (!localData.pRoot) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::int32_t hostWords[2] = {0, ReadValue<std::int32_t>(localData.pRoot + offset, __func__)};
        ::ResourceData hostData{};
        hostData.pRoot = hostWords;
        (void)::res_getBinaryNoTrace(&hostData, URES_MAKE_RESOURCE(URES_BINARY, 1), &localLength);
        result = reinterpret_cast<const std::uint8_t*>(localData.pRoot + offset + 1);
    } else {
        result = ::res_getBinaryNoTrace(&localData, res, &localLength);
    }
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
    const std::uint32_t offset = RES_GET_OFFSET(res);
    const std::int32_t* result = nullptr;
    std::int32_t localLength = 0;
    if (RES_GET_TYPE(res) == URES_INT_VECTOR && offset != 0) {
        if (!localData.pRoot) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::int32_t hostWords[2] = {0, ReadValue<std::int32_t>(localData.pRoot + offset, __func__)};
        ::ResourceData hostData{};
        hostData.pRoot = hostWords;
        (void)::res_getIntVectorNoTrace(&hostData, URES_MAKE_RESOURCE(URES_INT_VECTOR, 1), &localLength);
        result = localData.pRoot + offset + 1;
    } else {
        result = ::res_getIntVectorNoTrace(&localData, res, &localLength);
    }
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
    const std::uint32_t type = RES_GET_TYPE(res);
    const std::uint32_t offset = RES_GET_OFFSET(res);
    if ((type == URES_ARRAY || type == URES_TABLE32) && offset != 0) {
        if (!localData.pRoot) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::int32_t hostWords[2] = {0, ReadValue<std::int32_t>(localData.pRoot + offset, __func__)};
        ::ResourceData hostData{};
        hostData.pRoot = hostWords;
        return ::res_countArrayItems(&hostData, URES_MAKE_RESOURCE(type, 1));
    }
    if (type == URES_TABLE && offset != 0) {
        if (!localData.pRoot) {
            GuestFault_nid_no_patch(__func__);
        }
        alignas(std::int32_t) const std::uint16_t hostUnits[4] = {
            0, 0, ReadValue<std::uint16_t>(localData.pRoot + offset, __func__), 0
        };
        ::ResourceData hostData{};
        hostData.pRoot = reinterpret_cast<const std::int32_t*>(hostUnits);
        return ::res_countArrayItems(&hostData, URES_MAKE_RESOURCE(URES_TABLE, 1));
    }
    if (type == URES_ARRAY16 || type == URES_TABLE16) {
        if (!localData.p16BitUnits) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::uint16_t hostUnit = ReadValue<std::uint16_t>(localData.p16BitUnits + offset, __func__);
        ::ResourceData hostData{};
        hostData.p16BitUnits = &hostUnit;
        return ::res_countArrayItems(&hostData, URES_MAKE_RESOURCE(type, 0));
    }
    return ::res_countArrayItems(&localData, res);
}

std::uint32_t APS5_VABI res_getArrayItem_nid_postfix(
    const Icu::ResourceData* pResData,
    std::uint32_t array,
    std::int32_t indexS) {
    const PreservedErrno savedErrno;
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    if (indexS < 0) {
        return RES_BOGUS;
    }
    const std::uint32_t type = RES_GET_TYPE(array);
    const std::uint32_t offset = RES_GET_OFFSET(array);
    if (type == URES_ARRAY && offset != 0) {
        if (!localData.pRoot) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::int32_t length = ReadValue<std::int32_t>(localData.pRoot + offset, __func__);
        if (indexS < length) {
            const std::int32_t item = ReadValue<std::int32_t>(
                localData.pRoot + static_cast<std::size_t>(offset) + 1 + static_cast<std::size_t>(indexS),
                __func__);
            const std::int32_t hostWords[3] = {0, 1, item};
            ::ResourceData hostData{};
            hostData.pRoot = hostWords;
            return ::res_getArrayItem(&hostData, URES_MAKE_RESOURCE(URES_ARRAY, 1), 0);
        }
        return RES_BOGUS;
    }
    if (type == URES_ARRAY16) {
        if (!localData.p16BitUnits) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::int32_t length = ReadValue<std::uint16_t>(localData.p16BitUnits + offset, __func__);
        if (indexS < length) {
            const std::uint16_t item = ReadValue<std::uint16_t>(localData.p16BitUnits + offset + 1 + indexS, __func__);
            return MakeResource16ViaIcu(localData, item);
        }
        return RES_BOGUS;
    }
    return RES_BOGUS;
}

std::uint32_t APS5_VABI res_getTableItemByIndex_nid_postfix(
    const Icu::ResourceData* pResData,
    std::uint32_t table,
    std::int32_t indexS,
    const char** key) {
    const PreservedErrno savedErrno;
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    if (indexS < 0) {
        return RES_BOGUS;
    }
    const std::uint32_t type = RES_GET_TYPE(table);
    const std::uint32_t offset = RES_GET_OFFSET(table);
    const char* localKey = nullptr;
    std::uint32_t result = RES_BOGUS;
    if (type == URES_TABLE && offset != 0) {
        if (!localData.pRoot) {
            GuestFault_nid_no_patch(__func__);
        }
        const auto* base = reinterpret_cast<const std::uint16_t*>(localData.pRoot + offset);
        const std::int32_t length = ReadValue<std::uint16_t>(base, __func__);
        if (indexS < length) {
            const std::uint16_t* keys = base + 1;
            const auto* items = reinterpret_cast<const std::uint32_t*>(keys + length + (~length & 1));
            if (key) {
                const std::uint16_t keyOffset = ReadValue<std::uint16_t>(keys + indexS, __func__);
                localKey = ResolveKey16(localData, keyOffset, __func__);
            }
            result = ReadValue<std::uint32_t>(items + indexS, __func__);
        }
    } else if (type == URES_TABLE16) {
        if (!localData.p16BitUnits) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::uint16_t* base = localData.p16BitUnits + offset;
        const std::int32_t length = ReadValue<std::uint16_t>(base, __func__);
        if (indexS < length) {
            const std::uint16_t* keys = base + 1;
            if (key) {
                const std::uint16_t keyOffset = ReadValue<std::uint16_t>(keys + indexS, __func__);
                localKey = ResolveKey16(localData, keyOffset, __func__);
            }
            const std::uint16_t item16 = ReadValue<std::uint16_t>(keys + length + indexS, __func__);
            result = MakeResource16ViaIcu(localData, item16);
        }
    } else if (type == URES_TABLE32 && offset != 0) {
        if (!localData.pRoot) {
            GuestFault_nid_no_patch(__func__);
        }
        const std::int32_t* base = localData.pRoot + offset;
        const std::int32_t length = ReadValue<std::int32_t>(base, __func__);
        if (indexS < length) {
            const std::int32_t* keys = base + 1;
            if (key) {
                const std::int32_t keyOffset = ReadValue<std::int32_t>(keys + indexS, __func__);
                localKey = ResolveKey32(localData, keyOffset, __func__);
            }
            result = ReadValue<std::uint32_t>(
                keys + static_cast<std::size_t>(length) + static_cast<std::size_t>(indexS),
                __func__);
        }
    }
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
    const char* guestKey = ReadValue<const char*>(key, __func__);
    if (!guestKey) {
        return RES_BOGUS;
    }
    const std::string hostKey = ReadGuestCString(guestKey, __func__);
    const ::ResourceData localData = ReadResourceData(pResData, __func__);
    std::int32_t localIndex = -1;
    const char* resolvedKey = guestKey;
    const std::uint32_t result = FindTableItemByKey(localData, table, hostKey, localIndex, resolvedKey, __func__);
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
    const std::string hostKey = ReadGuestCString(key, __func__);
    std::int32_t localIndex = -1;
    const char* resolvedKey = key;
    return FindTableItemByKey(localData, localData.rootRes, hostKey, localIndex, resolvedKey, __func__);
}

std::int8_t APS5_VABI _ZNK6icu_6813ResourceArray8getValueEiRNS_13ResourceValueE_nid_postfix(const void* self, std::int32_t index, void* value) {
    const PreservedErrno savedErrno;
    const auto array = ReadValue<GuestArray>(self, __func__);
    if (index < 0 || index >= array.length) return 0;
    ::ResourceData data = ReadValueData(value, __func__);
    std::uint32_t item = ItemAt(array.items16, array.items32, data, index, __func__);
    WriteValueResource(value, item, __func__);
    return 1;
}

std::int8_t APS5_VABI _ZNK6icu_6813ResourceTable14getKeyAndValueEiRPKcRNS_13ResourceValueE_nid_postfix(const void* self, std::int32_t index, const char** key, void* value) {
    const PreservedErrno savedErrno;
    const auto table = ReadValue<GuestTable>(self, __func__);
    if (index < 0 || index >= table.length) return 0;
    ::ResourceData data = ReadValueData(value, __func__);
    const char* found = KeyAt(table, data, index, __func__);
    std::uint32_t item = ItemAt(table.items16, table.items32, data, index, __func__);
    WriteValue(key, found, __func__);
    WriteValueResource(value, item, __func__);
    return 1;
}

std::int8_t APS5_VABI _ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(const void* self, const char* key, void* value) {
    const PreservedErrno savedErrno;
    const auto table = ReadValue<GuestTable>(self, __func__);
    if (table.length <= 0) return 0;
    const std::string wanted = ReadGuestCString(key, __func__);
    ::ResourceData data = ReadValueData(value, __func__);
    std::int32_t index = FindKey(table, data, wanted, __func__);
    if (index == -1) return 0;
    std::uint32_t item = ItemAt(table.items16, table.items32, data, index, __func__);
    WriteValueResource(value, item, __func__);
    return 1;
}

}
