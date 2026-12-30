#include "prx/libSceIcu/NumberingSystemBackend.hpp"
#include "prx/libSceIcu/HostEnumeration.hpp"
#include "unicode/locid.h"
#include "unicode/numsys.h"
#include "unicode/strenum.h"
#include "unicode/uenum.h"
#include "unicode/uloc.h"
#include <cstdint>

namespace Icu::NumberingSystemBackend {

bool UseDefaultLocale(const char* locale) {
    UErrorCode status = U_ZERO_ERROR;
    uloc_setDefault(locale, &status);
    return U_SUCCESS(status);
}

void* Open(const char* locale, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    icu::NumberingSystem* system = icu::NumberingSystem::createInstance(icu::Locale(locale), local);
    *status = static_cast<std::int32_t>(local);
    return system;
}

void* OpenByName(const char* name, std::int32_t* status) {
    auto local = static_cast<UErrorCode>(*status);
    icu::NumberingSystem* system = icu::NumberingSystem::createInstanceByName(name, local);
    *status = static_cast<std::int32_t>(local);
    return system;
}

UEnumeration* OpenAvailableNames(std::int32_t* status) {
    return Icu::OpenHostEnumeration(
        status,
        [](UErrorCode* local) -> UEnumeration* {
            icu::StringEnumeration* names = icu::NumberingSystem::getAvailableNames(*local);
            if (U_FAILURE(*local)) {
                delete names;
                return nullptr;
            }
            if (!names) {
                *local = U_MEMORY_ALLOCATION_ERROR;
                return nullptr;
            }
            return uenum_openFromStringEnumeration(names, local);
        },
        "unumsys_openAvailableNames_nid_postfix");
}

void Close(void* system) {
    delete static_cast<icu::NumberingSystem*>(system);
}

const char* GetName(const void* system) {
    return static_cast<const icu::NumberingSystem*>(system)->getName();
}

std::int8_t IsAlgorithmic(const void* system) {
    return static_cast<std::int8_t>(static_cast<const icu::NumberingSystem*>(system)->isAlgorithmic() ? 1 : 0);
}

}
