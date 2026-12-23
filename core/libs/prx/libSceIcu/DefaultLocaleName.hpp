#pragma once

#include <cstdint>
#include <string>

namespace Icu {
const char* DefaultLocaleName();
bool DefaultLocaleId(const char* locale);
std::string CanonicalLocaleName(const char* locale);
std::string ResolveDefaultLocaleId(const char* locale, std::int32_t* status);
} // namespace Icu
