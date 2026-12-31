#include "prx/libSceIcu/LocaleMap.hpp"
#include "prx/libc/include/General.hpp"
#include "locmap.h"
#include "unicode/uloc.h"
#include <cstdint>

namespace {

UErrorCode LoadStatus(std::int32_t* error, const char* function) {
    if (!error) APS5_INVALID_ARG_EX;
    std::int32_t raw = 0;
    if (!GuestCopyIn_nid_no_patch(&raw, error, sizeof(raw))) GuestFault_nid_no_patch(function);
    return static_cast<UErrorCode>(raw);
}

void StoreStatus(std::int32_t* error, UErrorCode status, const char* function) {
    const auto raw = static_cast<std::int32_t>(status);
    if (!GuestCopyOut_nid_no_patch(error, &raw, sizeof(raw))) GuestFault_nid_no_patch(function);
}

}

extern "C" {

std::int32_t APS5_VABI uprv_convertToPosix_nid_postfix(std::uint32_t hostID, char* posixID, std::int32_t capacity,
                                                        std::int32_t* error) {
    auto status = LoadStatus(error, __func__);
    if (capacity < 0 || (!posixID && capacity > 0)) APS5_INVALID_ARG_EX;
    char preflight = 0;
    const std::int32_t result = uprv_convertToPosix(hostID, posixID ? posixID : &preflight, capacity, &status);
    StoreStatus(error, status, __func__);
    return result;
}

std::uint32_t APS5_VABI uprv_convertToLCIDPlatform_nid_postfix(const char* localeID, std::int32_t* error) {
    auto status = LoadStatus(error, __func__);
    const std::uint32_t result = uprv_convertToLCIDPlatform(localeID, &status);
    StoreStatus(error, status, __func__);
    return result;
}

std::uint32_t APS5_VABI uprv_convertToLCID_nid_postfix(const char* languageID, const char* posixID, std::int32_t* error) {
    auto status = LoadStatus(error, __func__);
    const std::uint32_t result = uprv_convertToLCID(languageID, posixID, &status);
    StoreStatus(error, status, __func__);
    return result;
}

std::uint32_t APS5_VABI uloc_getLCID_nid_postfix(const char* localeID) {
    return uloc_getLCID(localeID);
}

std::int32_t APS5_VABI uloc_getLocaleForLCID_nid_postfix(std::uint32_t hostID, char* locale, std::int32_t capacity,
                                                          std::int32_t* error) {
    return uprv_convertToPosix_nid_postfix(hostID, locale, capacity, error);
}

}
