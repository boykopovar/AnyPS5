#pragma once
#include <cstdint>

namespace Icu::RelativeDateTimeFormatterBackend {

void* Open(const char* locale, void* nfToAdopt, std::int32_t width, std::int32_t capitalizationContext,
           std::int32_t* status);
bool AdoptsNumberFormat(const char* locale, std::int32_t width, std::int32_t capitalizationContext);
void Close(void* formatter);
std::int32_t Format(const void* formatter, double offset, std::int32_t unit, char16_t* result,
                    std::int32_t resultCapacity, std::int32_t* status);
std::int32_t FormatNumeric(const void* formatter, double offset, std::int32_t unit, char16_t* result,
                           std::int32_t resultCapacity, std::int32_t* status);

}
