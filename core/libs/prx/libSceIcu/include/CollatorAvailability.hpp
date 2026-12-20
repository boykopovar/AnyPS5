#pragma once

#include "SceTypes.hpp"

extern "C" {

std::int32_t APS5_VABI ucol_countAvailable_nid_postfix();
const char* APS5_VABI ucol_getAvailable_nid_postfix(std::int32_t localeIndex);

}

struct UEnumeration;

namespace Icu {

UEnumeration* CollationKeywordValues(std::int32_t* status);
UEnumeration* CollationKeywordValuesForLocale(const char* locale, std::int32_t* status);

}
