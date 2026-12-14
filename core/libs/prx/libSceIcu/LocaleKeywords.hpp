#pragma once
#include "prx/libSceIcu/LocaleInstance.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
void* APS5_VABI _ZNK6icu_686Locale14createKeywordsER10UErrorCode_nid_postfix(const Icu::Locale* self, std::int32_t* status);
void* APS5_VABI _ZNK6icu_686Locale21createUnicodeKeywordsER10UErrorCode_nid_postfix(const Icu::Locale* self, std::int32_t* status);
}
