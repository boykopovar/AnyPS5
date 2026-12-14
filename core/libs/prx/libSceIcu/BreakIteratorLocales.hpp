#pragma once
#include "prx/libSceIcu/LocaleInstance.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstdint>

extern "C" {
const Icu::Locale* APS5_VABI _ZN6icu_6813BreakIterator19getAvailableLocalesERi_nid_postfix(std::int32_t* count);
Icu::Locale* APS5_VABI _ZNK6icu_6813BreakIterator9getLocaleE18ULocDataLocaleTypeR10UErrorCode_nid_postfix(
    Icu::Locale* result, const void* self, std::int32_t type, std::int32_t* status);
}
