#include "prx/libSceIcu/ExtraHost.hpp"
#include "prx/libSceIcu/RecoveredSignatures.hpp"
#include "prx/libSceIcu/Status.hpp"
#include "prx/libc/include/General.hpp"
#include <cstdint>

extern "C" {

void APS5_VABI unumsys_close_nid_postfix(UNumberingSystem* unumsys) {
    if (!unumsys) return;
    Icu::NumberingSystemClose(unumsys);
}

const char* APS5_VABI unumsys_getName_nid_postfix(const UNumberingSystem* unumsys) {
    return Icu::NumberingSystemGetName(unumsys);
}

std::int8_t APS5_VABI unumsys_isAlgorithmic_nid_postfix(const UNumberingSystem* unumsys) {
    return Icu::NumberingSystemIsAlgorithmic(unumsys);
}

UNumberingSystem* APS5_VABI unumsys_open_nid_postfix(const char* locale, std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    return static_cast<UNumberingSystem*>(Icu::NumberingSystemOpen(locale, status));
}

UEnumeration* APS5_VABI unumsys_openAvailableNames_nid_postfix(std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    return Icu::NumberingSystemOpenAvailableNames(status);
}

UNumberingSystem* APS5_VABI unumsys_openByName_nid_postfix(const char* name, std::int32_t* status) {
    if (Icu::Failure(status)) return nullptr;
    return static_cast<UNumberingSystem*>(Icu::NumberingSystemOpenByName(name, status));
}

}
