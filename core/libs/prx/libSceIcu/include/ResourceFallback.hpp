#pragma once

#include "SceTypes.hpp"

struct UResourceBundle;

extern "C" {

UResourceBundle* APS5_VABI ures_openDirect_nid_postfix(const char* path, const char* localeID, std::int32_t* status);
void APS5_VABI ures_resetIterator_nid_postfix(UResourceBundle* bundle);
UResourceBundle* APS5_VABI ures_getNextResource_nid_postfix(UResourceBundle* bundle, UResourceBundle* fillIn, std::int32_t* status);
const char16_t* APS5_VABI ures_getNextString_nid_postfix(UResourceBundle* bundle, std::int32_t* length, const char** key,
    std::int32_t* status);
UResourceBundle* APS5_VABI ures_getByKey_nid_postfix(const UResourceBundle* bundle, const char* key,
    UResourceBundle* fillIn, std::int32_t* status);
const char16_t* APS5_VABI ures_getStringByKey_nid_postfix(const UResourceBundle* bundle, const char* key,
    std::int32_t* length, std::int32_t* status);
UResourceBundle* APS5_VABI ures_getByKeyWithFallback_nid_postfix(const UResourceBundle* bundle, const char* key,
    UResourceBundle* fillIn, std::int32_t* status);
void APS5_VABI ures_getValueWithFallback_nid_postfix(const UResourceBundle* bundle, const char* path, UResourceBundle* fillIn,
    void* value, std::int32_t* status);
void APS5_VABI ures_getAllItemsWithFallback_nid_postfix(const UResourceBundle* bundle, const char* path, void* sink,
    std::int32_t* status);
const char* APS5_VABI ures_getVersionNumber_nid_postfix(const UResourceBundle* bundle);
void APS5_VABI ures_getVersion_nid_postfix(const UResourceBundle* bundle, std::uint8_t* version);

}
