#include "prx/libSceIcu/LocaleBuilder.hpp"
#include "charstr.h"
#include "ulocimp.h"
#include <cstring>

bool Icu::LocaleKeywordNames(const char* name, std::vector<std::string>& keywords, std::int32_t& status) {
    keywords.clear();
    const char* variantStart = std::strchr(name, '@');
    if (!variantStart) return true;
    const char* assignment = std::strchr(name, '=');
    if (!assignment || assignment < variantStart) {
        status = U_INVALID_FORMAT_ERROR;
        return false;
    }
    UErrorCode error = static_cast<UErrorCode>(status);
    const icu::CharString list = ulocimp_getKeywords(variantStart + 1, '@', false, error);
    status = error;
    if (U_FAILURE(error)) return false;
    for (const char* key = list.data(); key < list.data() + list.length(); key += std::strlen(key) + 1) {
        keywords.emplace_back(key);
    }
    return true;
}
