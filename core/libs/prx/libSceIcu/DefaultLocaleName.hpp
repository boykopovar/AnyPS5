#pragma once

#include <cstdint>
#include <mutex>
#include <string>

namespace Icu {
inline std::mutex hostDefaultLocaleMutex;
const char* DefaultLocaleName();
bool DefaultLocaleId(const char* locale);
std::string CanonicalLocaleName(const char* locale);
std::string ResolveDefaultLocaleId(const char* locale, std::int32_t* status);
} // namespace Icu
