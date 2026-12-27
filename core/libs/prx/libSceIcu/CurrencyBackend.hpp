#pragma once
#include <cstdint>

struct UEnumeration;

namespace Icu::CurrencyBackend {

bool HasNames();
bool AcceptsLocale(const char* locale);
bool HasPluralNames(const char16_t* currency, const char* locale);
bool ReadsMissingDate(const char* locale, double date, std::int32_t index);
std::int32_t CountCurrencies(const char* locale, double date, std::int32_t* status);
std::int32_t ForLocale(const char* locale, char16_t* buffer, std::int32_t capacity, std::int32_t* status);
std::int32_t ForLocaleAndDate(const char* locale, double date, std::int32_t index, char16_t* buffer,
                              std::int32_t capacity, std::int32_t* status);
std::int32_t GetDefaultFractionDigits(const char16_t* currency, std::int32_t usage, std::int32_t* status);
double GetRoundingIncrement(const char16_t* currency, std::int32_t usage, std::int32_t* status);
std::int32_t GetNumericCode(const char16_t* currency);
const char16_t* GetPluralName(const char16_t* currency, const char* locale, std::int8_t* isChoiceFormat,
                              const char* pluralCount, std::int32_t* length, std::int32_t* status);
bool IsAvailable(const char16_t* currency, double from, double to, std::int32_t* status);
const void* Register(const char16_t* currency, const char* locale, std::int32_t* status);
bool Unregister(const void* key, std::int32_t* status);
void UnregisterAll();
UEnumeration* GetKeywordValuesForLocale(const char* locale, std::int8_t commonlyUsed, std::int32_t* status,
                                        const char* caller);

}
