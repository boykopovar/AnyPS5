#include "prx/libSceIcu/LocaleMap.hpp"
#include "prx/libc/include/General.hpp"
#include "locmap.h"
#include "unicode/uloc.h"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <new>
#include <string>

namespace {

std::int32_t ReadStatus(const std::int32_t* error, const char* caller) {
    if (!error) APS5_INVALID_ARG_EX;
    std::int32_t status = 0;
    if (!GuestCopyIn_nid_no_patch(&status, error, sizeof(status))) GuestFault_nid_no_patch(caller);
    return status;
}

void WriteStatus(std::int32_t* error, std::int32_t incoming, UErrorCode status, const char* caller) {
    const auto outgoing = static_cast<std::int32_t>(status);
    if (outgoing != incoming && !GuestCopyOut_nid_no_patch(error, &outgoing, sizeof(outgoing))) GuestFault_nid_no_patch(caller);
}

std::string CopyText(const char* text, const char* caller) {
    std::string copied;
    const int failure = CopyGuestString_nid_no_patch(text, std::numeric_limits<std::size_t>::max(), copied);
    if (failure == 12) throw std::bad_alloc();
    if (failure != 0) GuestFault_nid_no_patch(caller);
    return copied;
}

std::int32_t ConvertToPosix(std::uint32_t hostID, char* posixID, std::int32_t capacity, std::int32_t* error, const char* caller) {
    const auto incoming = ReadStatus(error, caller);
    if (capacity < 0 || (!posixID && capacity > 0)) APS5_INVALID_ARG_EX;
    auto status = static_cast<UErrorCode>(incoming);
    std::array<char, ULOC_FULLNAME_CAPACITY> staged{};
    const auto stagedCapacity = std::min(capacity, static_cast<std::int32_t>(staged.size()));
    const auto length = uprv_convertToPosix(hostID, staged.data(), stagedCapacity, &status);
    if (length > 0) {
        const auto bytes = static_cast<std::size_t>(std::min(length + 1, stagedCapacity));
        if (!GuestCopyOut_nid_no_patch(posixID, staged.data(), bytes)) GuestFault_nid_no_patch(caller);
    }
    WriteStatus(error, incoming, status, caller);
    return length;
}

}

extern "C" {

std::int32_t APS5_VABI uprv_convertToPosix_nid_postfix(std::uint32_t hostID, char* posixID, std::int32_t capacity,
                                                        std::int32_t* error) {
    return ConvertToPosix(hostID, posixID, capacity, error, __func__);
}

std::uint32_t APS5_VABI uprv_convertToLCIDPlatform_nid_postfix(const char* localeID, std::int32_t* error) {
    const auto incoming = ReadStatus(error, __func__);
    auto status = static_cast<UErrorCode>(incoming);
    const auto result = uprv_convertToLCIDPlatform(localeID, &status);
    WriteStatus(error, incoming, status, __func__);
    return result;
}

std::uint32_t APS5_VABI uprv_convertToLCID_nid_postfix(const char* languageID, const char* posixID, std::int32_t* error) {
    const auto incoming = ReadStatus(error, __func__);
    auto status = static_cast<UErrorCode>(incoming);
    std::string language;
    std::string posix;
    if (U_SUCCESS(status) && languageID && posixID) {
        language = CopyText(languageID, __func__);
        if (language.size() >= 2) posix = CopyText(posixID, __func__);
    }
    const auto result = uprv_convertToLCID(language.c_str(), posix.c_str(), &status);
    WriteStatus(error, incoming, status, __func__);
    return result;
}

std::uint32_t APS5_VABI uloc_getLCID_nid_postfix(const char* localeID) {
    if (!localeID) return 0;
    return uloc_getLCID(CopyText(localeID, __func__).c_str());
}

std::int32_t APS5_VABI uloc_getLocaleForLCID_nid_postfix(std::uint32_t hostID, char* locale, std::int32_t capacity,
                                                          std::int32_t* error) {
    return ConvertToPosix(hostID, locale, capacity, error, __func__);
}

}
