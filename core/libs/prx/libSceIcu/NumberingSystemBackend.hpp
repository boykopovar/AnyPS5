#pragma once
#include <cstdint>

struct UEnumeration;

namespace Icu::NumberingSystemBackend {

bool UseDefaultLocale(const char* locale);
void* Open(const char* locale, std::int32_t* status);
void* OpenByName(const char* name, std::int32_t* status);
UEnumeration* OpenAvailableNames(std::int32_t* status);
void Close(void* system);
const char* GetName(const void* system);
std::int8_t IsAlgorithmic(const void* system);

}
