#include "prx/libSceIcu/GuestUnicodeString.hpp"
#include "prx/libSceIcu/include/LegacyExports.hpp"

extern "C" {

std::int32_t APS5_VABI _ZNK6icu_6813UnicodeString14getChar32LimitEi_nid_postfix(const void* self, std::int32_t offset) {
    icu::UnicodeString text;
    Icu::ReadGuestUnicodeString_nid_no_patch(text, self, __func__);
    return text.getChar32Limit(offset);
}

}
