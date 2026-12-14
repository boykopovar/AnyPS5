#pragma once
#include <cstdint>
#include <string>

struct UEnumeration;

namespace Icu::PluralRulesBackend {

void* OpenForType(const char* locale, std::int32_t type, std::int32_t* status);
void Close(void* rules);
UEnumeration* GetKeywords(const void* rules, std::int32_t* status);
std::int32_t SelectWithFormat(const void* rules, double number, const void* format, std::int32_t capacity,
                              std::u16string& keyword, std::int32_t* status);

}
