#include "prx/libSceIcu/LocaleInstance.hpp"
#include "unicode/locid.h"

bool Icu::ReplaceLocaleAliases(const char* name, std::string& replaced) {
    const icu::Locale canonical = icu::Locale::createCanonical(name);
    if (canonical.isBogus()) return false;
    replaced = canonical.getName();
    return true;
}
