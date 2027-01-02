#include "prx/libSceIcu/CaseMapping.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceIcu/DefaultLocaleName.hpp"
#include "cstring.h"
#include "ucase.h"
#include "ucasemap_imp.h"
#include "unicode/ustring.h"
#include <array>
#include <cstddef>
#include <cstdint>

namespace {

constexpr std::size_t LongestCaseLanguage = 3;

void CheckString(const char16_t* text, std::int32_t length) {
    if (length < -1 || (!text && length != 0)) APS5_INVALID_ARG_EX;
}

class GuestStatus {
public:
    GuestStatus(std::int32_t* address, const char* caller) : address(address), caller(caller) {
        if (!address) APS5_INVALID_ARG_EX;
        if (!GuestCopyIn_nid_no_patch(&incoming, address, sizeof(incoming))) GuestFault_nid_no_patch(caller);
        value = static_cast<UErrorCode>(incoming);
    }

    UErrorCode& Native() { return value; }

    void Publish() {
        const auto outgoing = static_cast<std::int32_t>(value);
        if (outgoing != incoming && !GuestCopyOut_nid_no_patch(address, &outgoing, sizeof(outgoing))) GuestFault_nid_no_patch(caller);
    }

private:
    std::int32_t* address;
    const char* caller;
    std::int32_t incoming = U_ZERO_ERROR;
    UErrorCode value;
};

template <typename TOperation>
auto WithStatus(std::int32_t* error, const char* caller, TOperation operation) {
    GuestStatus status(error, caller);
    const auto result = operation(status.Native());
    status.Publish();
    return result;
}

void WriteMatch(std::int32_t* destination, std::int32_t length, const char* caller) {
    if (!GuestCopyOut_nid_no_patch(destination, &length, sizeof(length))) GuestFault_nid_no_patch(caller);
}

std::int32_t CaseLocale(const char* locale, const char* caller) {
    if (!locale) {
        const char* const name = Icu::DefaultLocaleName();
        return *name ? ucase_getCaseLocale(name) : UCASE_LOC_ROOT;
    }
    std::array<char, LongestCaseLanguage + 2> language{};
    for (std::size_t index = 0; index <= LongestCaseLanguage; ++index) {
        if (!GuestCopyIn_nid_no_patch(&language[index], locale + index, sizeof(char))) GuestFault_nid_no_patch(caller);
        if (!uprv_isASCIILetter(language[index])) break;
    }
    return language[0] ? ucase_getCaseLocale(language.data()) : UCASE_LOC_ROOT;
}

std::int32_t MapInLocale(const char* locale, char16_t* destination, std::int32_t capacity, const char16_t* source,
                         std::int32_t length, UStringCaseMapper* mapper, std::int32_t* error, const char* caller) {
    return WithStatus(error, caller, [&](UErrorCode& status) {
        return ustrcase_mapWithOverlap(CaseLocale(locale, caller), 0, UCASEMAP_BREAK_ITERATOR_NULL destination, capacity, source,
                                       length, mapper, status);
    });
}

bool ReachesEdits(UErrorCode status, const char16_t* source, std::int32_t length, const char16_t* destination,
                  std::int32_t capacity) {
    if (U_FAILURE(status) || capacity < 0 || (!destination && capacity > 0) || !source || length < -1) return false;
    if (length == -1) length = u_strlen(source);
    if (!destination) return true;
    return (source < destination || source >= destination + capacity) && (destination < source || destination >= source + length);
}

std::int32_t MapWithoutOverlap(const char* name, std::int32_t caseLocale, std::uint32_t options, const char16_t* source,
                               std::int32_t length, char16_t* destination, std::int32_t capacity, void* edits,
                               std::int32_t* error, UStringCaseMapper* mapper) {
    return WithStatus(error, name, [&](UErrorCode& status) {
        if (edits && ReachesEdits(status, source, length, destination, capacity)) NotImplemented_nid_no_patch(name);
        return ustrcase_map(caseLocale, options, UCASEMAP_BREAK_ITERATOR_NULL destination, capacity, source, length, mapper,
                            nullptr, status);
    });
}

}

extern "C" {

std::int32_t APS5_VABI u_strFoldCase_nid_postfix(char16_t* destination, std::int32_t capacity, const char16_t* source,
                                                 std::int32_t length, std::uint32_t options, std::int32_t* error) {
    return WithStatus(error, __func__, [&](UErrorCode& status) {
        return u_strFoldCase(destination, capacity, source, length, options, &status);
    });
}

std::int32_t APS5_VABI u_strToLower_nid_postfix(char16_t* destination, std::int32_t capacity, const char16_t* source,
                                                std::int32_t length, const char* locale, std::int32_t* error) {
    return MapInLocale(locale, destination, capacity, source, length, ustrcase_internalToLower, error, __func__);
}

std::int32_t APS5_VABI u_strToUpper_nid_postfix(char16_t* destination, std::int32_t capacity, const char16_t* source,
                                                std::int32_t length, const char* locale, std::int32_t* error) {
    return MapInLocale(locale, destination, capacity, source, length, ustrcase_internalToUpper, error, __func__);
}

std::int32_t APS5_VABI u_strCaseCompare_nid_postfix(const char16_t* first, std::int32_t firstLength, const char16_t* second,
                                                    std::int32_t secondLength, std::uint32_t options, std::int32_t* error) {
    if (!error) return 0;
    return WithStatus(error, __func__, [&](UErrorCode& status) {
        return u_strCaseCompare(first, firstLength, second, secondLength, options, &status);
    });
}

std::int32_t APS5_VABI u_strcasecmp_nid_postfix(const char16_t* first, const char16_t* second, std::uint32_t options) {
    CheckString(first, -1);
    CheckString(second, -1);
    return u_strcasecmp(first, second, options);
}

std::int32_t APS5_VABI u_strncasecmp_nid_postfix(const char16_t* first, const char16_t* second, std::int32_t count,
                                                 std::uint32_t options) {
    CheckString(first, count);
    CheckString(second, count);
    return u_strncasecmp(first, second, count, options);
}

std::int32_t APS5_VABI u_memcasecmp_nid_postfix(const char16_t* first, const char16_t* second, std::int32_t length,
                                                std::uint32_t options) {
    CheckString(first, length);
    CheckString(second, length);
    return u_memcasecmp(first, second, length, options);
}

void APS5_VABI u_caseInsensitivePrefixMatch_nid_postfix(const char16_t* first, std::int32_t firstLength, const char16_t* second,
                                                       std::int32_t secondLength, std::uint32_t options,
                                                       std::int32_t* firstMatch, std::int32_t* secondMatch,
                                                       std::int32_t* error) {
    GuestStatus status(error, __func__);
    if (U_FAILURE(status.Native())) return;
    if (firstMatch && !secondMatch) APS5_INVALID_ARG_EX;
    CheckString(first, firstLength);
    CheckString(second, secondLength);
    std::int32_t firstPrefix = 0;
    std::int32_t secondPrefix = 0;
    u_caseInsensitivePrefixMatch(first, firstLength, second, secondLength, options, firstMatch ? &firstPrefix : nullptr,
                                 firstMatch ? &secondPrefix : nullptr, &status.Native());
    if (firstMatch) {
        WriteMatch(firstMatch, firstPrefix, __func__);
        WriteMatch(secondMatch, secondPrefix, __func__);
    }
    status.Publish();
}

std::int32_t APS5_VABI _ZN6icu_687CaseMap7toLowerEPKcjPKDsiPDsiPNS_5EditsER10UErrorCode_nid_postfix(
    const char* locale, std::uint32_t options, const char16_t* source, std::int32_t length, char16_t* destination,
    std::int32_t capacity, void* edits, std::int32_t* error) {
    return MapWithoutOverlap(__func__, CaseLocale(locale, __func__), options, source, length, destination, capacity, edits, error,
                             ustrcase_internalToLower);
}

std::int32_t APS5_VABI _ZN6icu_687CaseMap7toUpperEPKcjPKDsiPDsiPNS_5EditsER10UErrorCode_nid_postfix(
    const char* locale, std::uint32_t options, const char16_t* source, std::int32_t length, char16_t* destination,
    std::int32_t capacity, void* edits, std::int32_t* error) {
    return MapWithoutOverlap(__func__, CaseLocale(locale, __func__), options, source, length, destination, capacity, edits, error,
                             ustrcase_internalToUpper);
}

std::int32_t APS5_VABI _ZN6icu_687CaseMap4foldEjPKDsiPDsiPNS_5EditsER10UErrorCode_nid_postfix(
    std::uint32_t options, const char16_t* source, std::int32_t length, char16_t* destination, std::int32_t capacity,
    void* edits, std::int32_t* error) {
    return MapWithoutOverlap(__func__, UCASE_LOC_ROOT, options, source, length, destination, capacity, edits, error,
                             ustrcase_internalFold);
}

}
