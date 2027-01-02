#pragma once
#include <cstdint>
#include "prx/libSceIcu/DataInfo.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

namespace Icu {

struct ResourceData {
    void* data;
    const std::int32_t* pRoot;
    const std::uint16_t* p16BitUnits;
    const char* poolBundleKeys;
    std::uint32_t rootRes;
    std::int32_t localKeyLimit;
    const std::uint16_t* poolBundleStrings;
    std::int32_t poolStringIndexLimit;
    std::int32_t poolStringIndex16Limit;
    std::int8_t noFallback;
    std::int8_t isPoolBundle;
    std::int8_t usesPoolBundle;
    std::int8_t useNativeStrcmp;
};

} // namespace Icu

extern "C" {
const char* APS5_VABI locale_getKeywordsStart_nid_postfix(const char* localeID);
std::int32_t APS5_VABI res_countArrayItems_nid_postfix(const Icu::ResourceData* pResData, std::uint32_t res);
const char16_t* APS5_VABI res_getAlias_nid_postfix(const Icu::ResourceData* pResData, std::uint32_t res, std::int32_t* pLength);
std::uint32_t APS5_VABI res_getArrayItem_nid_postfix(const Icu::ResourceData* pResData, std::uint32_t array, std::int32_t indexS);
const std::uint8_t* APS5_VABI res_getBinaryNoTrace_nid_postfix(const Icu::ResourceData* pResData, std::uint32_t res, std::int32_t* pLength);
const std::int32_t* APS5_VABI res_getIntVectorNoTrace_nid_postfix(const Icu::ResourceData* pResData, std::uint32_t res, std::int32_t* pLength);
std::int32_t APS5_VABI res_getPublicType_nid_postfix(std::uint32_t resource);
std::uint32_t APS5_VABI res_getResource_nid_postfix(const Icu::ResourceData* pResData, const char* key);
const char16_t* APS5_VABI res_getStringNoTrace_nid_postfix(const Icu::ResourceData* pResData, std::uint32_t res, std::int32_t* pLength);
std::uint32_t APS5_VABI res_getTableItemByIndex_nid_postfix(const Icu::ResourceData* pResData, std::uint32_t table, std::int32_t indexS, const char** key);
std::uint32_t APS5_VABI res_getTableItemByKey_nid_postfix(const Icu::ResourceData* pResData, std::uint32_t table, std::int32_t* indexS, const char** key);
std::int8_t APS5_VABI _ZNK6icu_6813ResourceArray8getValueEiRNS_13ResourceValueE_nid_postfix(const void* self, std::int32_t index, void* value);
std::int8_t APS5_VABI _ZNK6icu_6813ResourceTable9findValueEPKcRNS_13ResourceValueE_nid_postfix(const void* self, const char* key, void* value);
std::int8_t APS5_VABI _ZNK6icu_6813ResourceTable14getKeyAndValueEiRPKcRNS_13ResourceValueE_nid_postfix(const void* self, std::int32_t index, const char** key, void* value);
void APS5_VABI res_read_nid_postfix(Icu::ResourceData* pResData, const Icu::DataInfo* pInfo, const void* inBytes, std::int32_t length, std::int32_t* errorCode);
int APS5_VABI u_charDigitValue_nid_postfix(std::int32_t character);
int APS5_VABI u_digit_nid_postfix(std::int32_t character, std::int8_t radix);
}
