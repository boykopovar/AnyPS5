#include "prx/libSceIcu/CurrencyBackend.hpp"
#include "prx/libSceIcu/HostEnumeration.hpp"
#include "charstr.h"
#include "ulocimp.h"
#include "unicode/localpointer.h"
#include "unicode/ucurr.h"
#include "unicode/ures.h"
#include "ureslocs.h"
#include <cstdint>
#include <optional>

namespace Icu::CurrencyBackend {

namespace {

template<class TAction>
auto Call(std::int32_t* status, TAction action) {
    auto local = static_cast<UErrorCode>(*status);
    const auto result = action(&local);
    *status = static_cast<std::int32_t>(local);
    return result;
}

UCurrencyUsage Usage(std::int32_t usage) {
    return usage == UCURR_USAGE_STANDARD || usage == UCURR_USAGE_CASH ? static_cast<UCurrencyUsage>(usage) : UCURR_USAGE_COUNT;
}

std::optional<double> Date(const UResourceBundle* currency, const char* key, UErrorCode& status) {
    const icu::LocalUResourceBundlePointer field(ures_getByKey(currency, key, nullptr, &status));
    std::int32_t length = 0;
    const std::int32_t* words = ures_getIntVector(field.getAlias(), &length, &status);
    if (U_FAILURE(status) || !words) return std::nullopt;
    return static_cast<double>(static_cast<std::int64_t>(static_cast<std::uint64_t>(static_cast<std::uint32_t>(words[0])) << 32 |
                                                         static_cast<std::uint32_t>(words[1])));
}

}

std::int32_t ForLocale(const char* locale, char16_t* buffer, std::int32_t capacity, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucurr_forLocale(locale, buffer, capacity, local); });
}

const void* Register(const char16_t* isoCode, const char* locale, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucurr_register(isoCode, locale, local); });
}

std::int8_t Unregister(const void* key, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucurr_unregister(key, local); });
}

const char16_t* GetName(const char16_t* currency, const char* locale, std::int32_t nameStyle, std::int8_t* isChoiceFormat,
                        std::int32_t* length, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) {
        return ucurr_getName(currency, locale, static_cast<UCurrNameStyle>(nameStyle), isChoiceFormat, length, local);
    });
}

const char16_t* GetPluralName(const char16_t* currency, const char* locale, std::int8_t* isChoiceFormat,
                              const char* pluralCount, std::int32_t* length, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) {
        return ucurr_getPluralName(currency, locale, isChoiceFormat, pluralCount, length, local);
    });
}

std::int32_t GetFractionDigits(const char16_t* currency, std::int32_t usage, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucurr_getDefaultFractionDigitsForUsage(currency, Usage(usage), local); });
}

double GetRoundingIncrement(const char16_t* currency, std::int32_t usage, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucurr_getRoundingIncrementForUsage(currency, Usage(usage), local); });
}

UEnumeration* OpenIsoCurrencies(std::uint32_t currencyType, std::int32_t* status, const char* caller) {
    return OpenHostEnumeration(status, [&](UErrorCode* local) { return ucurr_openISOCurrencies(currencyType, local); }, caller);
}

std::int8_t IsAvailable(const char16_t* isoCode, double from, double to, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucurr_isAvailable(isoCode, from, to, local); });
}

namespace {

bool ScanReadsMissingDate(const char* locale, double date, std::optional<std::int32_t> index, UErrorCode& status) {
    const icu::CharString region = ulocimp_getRegionForSupplementalData(locale, false, status);
    const icu::LocalUResourceBundlePointer data(ures_openDirect(U_ICUDATA_CURR, "supplementalData", &status));
    const icu::LocalUResourceBundlePointer map(ures_getByKey(data.getAlias(), "CurrencyMap", nullptr, &status));
    const icu::LocalUResourceBundlePointer currencies(ures_getByKey(map.getAlias(), region.data(), nullptr, &status));
    if (U_FAILURE(status)) return false;
    const std::int32_t size = ures_getSize(currencies.getAlias());
    if (index && (*index <= 0 || *index > size)) return false;
    std::int32_t matches = 0;
    for (std::int32_t position = 0; position < size && matches != index; ++position) {
        const icu::LocalUResourceBundlePointer currency(ures_getByIndex(currencies.getAlias(), position, nullptr, &status));
        const auto from = Date(currency.getAlias(), "from", status);
        if (!from) return true;
        bool valid = *from <= date;
        if (ures_getSize(currency.getAlias()) > 2) {
            const auto to = Date(currency.getAlias(), "to", status);
            if (!to) return true;
            valid = valid && date < *to;
        }
        if (valid) ++matches;
    }
    return false;
}

}

bool ReadsMissingDate(const char* locale, double date, std::optional<std::int32_t> index, std::int32_t* status) {
    UErrorCode local = U_ZERO_ERROR;
    const bool missing = ScanReadsMissingDate(locale, date, index, local);
    if (local != U_MEMORY_ALLOCATION_ERROR) return missing;
    *status = static_cast<std::int32_t>(local);
    return false;
}

std::int32_t CountCurrencies(const char* locale, double date, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucurr_countCurrencies(locale, date, local); });
}

std::int32_t ForLocaleAndDate(const char* locale, double date, std::int32_t index, char16_t* buffer, std::int32_t capacity,
                              std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucurr_forLocaleAndDate(locale, date, index, buffer, capacity, local); });
}

UEnumeration* GetKeywordValuesForLocale(const char* locale, std::int8_t commonlyUsed, std::int32_t* status, const char* caller) {
    return OpenHostEnumeration(
        status,
        [&](UErrorCode* local) { return ucurr_getKeywordValuesForLocale("currency", locale, commonlyUsed, local); }, caller);
}

std::int32_t GetNumericCode(const char16_t* currency) {
    return ucurr_getNumericCode(currency);
}

}
