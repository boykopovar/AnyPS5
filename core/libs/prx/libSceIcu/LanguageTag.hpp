#pragma once

#include <cstdint>
#include <string>

namespace Icu {

bool PrepareLanguageTag(const char* locale, bool strict, std::string& canonical, std::string& output,
                        std::int32_t& error);
void ConvertLanguageTag(const std::string& canonical, bool strict, std::string& output, std::int32_t& status);

}
