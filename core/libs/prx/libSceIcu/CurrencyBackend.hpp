#pragma once

#include <cstdint>
#include <optional>

struct UEnumeration;

namespace Icu::CurrencyBackend {

std::int32_t ForLocale(const char* locale, char16_t* buffer, std::int32_t capacity, std::int32_t* status);
const void* Register(const char16_t* isoCode, const char* locale, std::int32_t* status);
std::int8_t Unregister(const void* key, std::int32_t* status);
const char16_t* GetName(const char16_t* currency, const char* locale, std::int32_t nameStyle, std::int8_t* isChoiceFormat,
                        std::int32_t* length, std::int32_t* status);
const char16_t* GetPluralName(const char16_t* currency, const char* locale, std::int8_t* isChoiceFormat,
                              const char* pluralCount, std::int32_t* length, std::int32_t* status);
std::int32_t GetFractionDigits(const char16_t* currency, std::int32_t usage, std::int32_t* status);
double GetRoundingIncrement(const char16_t* currency, std::int32_t usage, std::int32_t* status);
UEnumeration* OpenIsoCurrencies(std::uint32_t currencyType, std::int32_t* status, const char* caller);
std::int8_t IsAvailable(const char16_t* isoCode, double from, double to, std::int32_t* status);
bool ReadsMissingDate(const char* locale, double date, std::optional<std::int32_t> index, std::int32_t* status);
std::int32_t CountCurrencies(const char* locale, double date, std::int32_t* status);
std::int32_t ForLocaleAndDate(const char* locale, double date, std::int32_t index, char16_t* buffer, std::int32_t capacity,
                              std::int32_t* status);
UEnumeration* GetKeywordValuesForLocale(const char* locale, std::int8_t commonlyUsed, std::int32_t* status, const char* caller);
std::int32_t GetNumericCode(const char16_t* currency);

}
