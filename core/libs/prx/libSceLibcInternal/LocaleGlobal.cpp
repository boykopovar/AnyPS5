#include "prx/libSceLibcInternal/include/LocaleLeftovers.hpp"

extern "C" {

void APS5_VABI _ZNSt6locale16_SetgloballocaleEPv_nid_postfix(void* locale) {
    LocaleSetGlobal_nid_no_patch(static_cast<GuestLocale::Implementation*>(locale));
}

}
