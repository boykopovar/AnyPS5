#include "prx/libSceIcu/CurrencyBackend.hpp"
#include "prx/libSceIcu/CurrencyRegistry.hpp"
#include "prx/libSceIcu/HostEnumeration.hpp"
#include "charstr.h"
#include "ureslocs.h"
#include "ulocimp.h"
#include "unicode/ucurr.h"
#include "unicode/udata.h"
#include "unicode/ures.h"
#include "uresimp.h"
#include <cstdint>
#include <cstring>
#include <mutex>
#include <new>
#include <vector>

namespace Icu::CurrencyBackend {

namespace {

template<class TAction>
auto Call(std::int32_t* status, TAction action) {
    struct Result {
        std::int32_t* target;
        UErrorCode local;
        ~Result() { *target = static_cast<std::int32_t>(local); }
    } result{status, static_cast<UErrorCode>(*status)};
    return action(&result.local);
}

bool ReadDate(const UResourceBundle* currency, const char* key, double& date) {
    UErrorCode status = U_ZERO_ERROR;
    const icu::LocalUResourceBundlePointer entry(ures_getByKey(currency, key, nullptr, &status));
    std::int32_t length = 0;
    const std::int32_t* words = ures_getIntVector(entry.getAlias(), &length, &status);
    if (U_FAILURE(status) || length < 2) return false;
    const auto bits = std::uint64_t{static_cast<std::uint32_t>(words[0])} << 32 | static_cast<std::uint32_t>(words[1]);
    date = static_cast<double>(static_cast<std::int64_t>(bits));
    return true;
}

std::vector<const void*> g_registrations;

}

bool HasNames() {
    UErrorCode status = U_ZERO_ERROR;
    UDataMemory* memory = udata_open(U_ICUDATA_CURR, "res", "root", &status);
    if (U_FAILURE(status)) return false;
    udata_close(memory);
    ures_close(ures_openDirect(U_ICUDATA_CURR, "root", &status));
    return U_SUCCESS(status);
}

bool AcceptsLocale(const char* locale) {
    UErrorCode status = U_ZERO_ERROR;
    ulocimp_getName(locale, status);
    return U_SUCCESS(status);
}

bool HasPluralNames(const char16_t* currency, const char* locale) {
    UErrorCode status = U_ZERO_ERROR;
    const auto name = ulocimp_getName(locale, status);
    if (U_FAILURE(status)) return false;
    char code[4]{};
    u_UCharsToChars(currency, code, 3);
    const icu::LocalUResourceBundlePointer bundle(ures_open(U_ICUDATA_CURR, name.data(), &status));
    const icu::LocalUResourceBundlePointer plurals(ures_getByKey(bundle.getAlias(), "CurrencyPlurals", nullptr, &status));
    const icu::LocalUResourceBundlePointer names(ures_getByKeyWithFallback(plurals.getAlias(), code, nullptr, &status));
    return U_SUCCESS(status);
}

bool ReadsMissingDate(const char* locale, double date, std::int32_t index) {
    UErrorCode status = U_ZERO_ERROR;
    auto region = ulocimp_getRegionForSupplementalData(locale, false, status);
    if (U_FAILURE(status)) return false;
    if (const char* variant = std::strchr(region.data(), '_')) {
        region.truncate(static_cast<std::int32_t>(variant - region.data()));
    }
    const icu::LocalUResourceBundlePointer data(ures_openDirect(U_ICUDATA_CURR, "supplementalData", &status));
    const icu::LocalUResourceBundlePointer map(ures_getByKey(data.getAlias(), "CurrencyMap", nullptr, &status));
    const icu::LocalUResourceBundlePointer currencies(ures_getByKey(map.getAlias(), region.data(), nullptr, &status));
    if (U_FAILURE(status)) return false;
    const auto count = ures_getSize(currencies.getAlias());
    if (index > count) return false;
    std::int32_t matches = 0;
    for (std::int32_t position = 0; position < count; ++position) {
        const icu::LocalUResourceBundlePointer currency(
            ures_getByIndex(currencies.getAlias(), position, nullptr, &status));
        double from = 0;
        double to = 0;
        if (!ReadDate(currency.getAlias(), "from", from)) return true;
        const bool ends = ures_getSize(currency.getAlias()) > 2;
        if (ends && !ReadDate(currency.getAlias(), "to", to)) return true;
        if (from <= date && (!ends || date < to) && ++matches == index) return false;
    }
    return false;
}

std::int32_t CountCurrencies(const char* locale, double date, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucurr_countCurrencies(locale, date, local); });
}

std::int32_t ForLocale(const char* locale, char16_t* buffer, std::int32_t capacity, std::int32_t* status) {
    const auto registrations = Icu::KeepCurrencyRegistrations();
    return Call(status, [&](UErrorCode* local) { return ucurr_forLocale(locale, buffer, capacity, local); });
}

std::int32_t ForLocaleAndDate(const char* locale, double date, std::int32_t index, char16_t* buffer,
                              std::int32_t capacity, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) {
        return ucurr_forLocaleAndDate(locale, date, index, buffer, capacity, local);
    });
}

std::int32_t GetDefaultFractionDigits(const char16_t* currency, std::int32_t usage, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) {
        return ucurr_getDefaultFractionDigitsForUsage(currency, static_cast<UCurrencyUsage>(usage), local);
    });
}

double GetRoundingIncrement(const char16_t* currency, std::int32_t usage, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) {
        return ucurr_getRoundingIncrementForUsage(currency, static_cast<UCurrencyUsage>(usage), local);
    });
}

std::int32_t GetNumericCode(const char16_t* currency) {
    return ucurr_getNumericCode(currency);
}

const char16_t* GetPluralName(const char16_t* currency, const char* locale, std::int8_t* isChoiceFormat,
                              const char* pluralCount, std::int32_t* length, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) {
        return ucurr_getPluralName(currency, locale, isChoiceFormat, pluralCount, length, local);
    });
}

bool IsAvailable(const char16_t* currency, double from, double to, std::int32_t* status) {
    return Call(status, [&](UErrorCode* local) { return ucurr_isAvailable(currency, from, to, local) != 0; });
}

const void* Register(const char16_t* currency, const char* locale, std::int32_t* status) {
    const std::lock_guard lock(Icu::hostCurrencyRegistryMutex);
    const void* key = Call(status, [&](UErrorCode* local) { return ucurr_register(currency, locale, local); });
    if (!key) return nullptr;
    try {
        g_registrations.push_back(key);
    } catch (const std::bad_alloc&) {
        UErrorCode removal = U_ZERO_ERROR;
        ucurr_unregister(key, &removal);
        *status = U_MEMORY_ALLOCATION_ERROR;
        return nullptr;
    }
    return key;
}

bool Unregister(const void* key, std::int32_t* status) {
    const std::lock_guard lock(Icu::hostCurrencyRegistryMutex);
    const bool removed = Call(status, [&](UErrorCode* local) { return ucurr_unregister(key, local) != 0; });
    if (removed) std::erase(g_registrations, key);
    return removed;
}

void UnregisterAll() {
    const std::lock_guard lock(Icu::hostCurrencyRegistryMutex);
    for (auto key = g_registrations.rbegin(); key != g_registrations.rend(); ++key) {
        UErrorCode status = U_ZERO_ERROR;
        ucurr_unregister(*key, &status);
    }
    g_registrations.clear();
}

UEnumeration* GetKeywordValuesForLocale(const char* locale, std::int8_t commonlyUsed, std::int32_t* status,
                                        const char* caller) {
    return Icu::OpenHostEnumeration(
        status,
        [&](UErrorCode* local) { return ucurr_getKeywordValuesForLocale("currency", locale, commonlyUsed, local); },
        caller);
}

}
