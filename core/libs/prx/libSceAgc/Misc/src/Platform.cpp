#include "prx/libSceAgc/Misc/include/Platform.hpp"

#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

int APS5_VABI sceAgcGetIsTrinityMode(bool* isTrinityMode) {
    const bool trinity = false;
    if (!GuestCopyOut_nid_no_patch(isTrinityMode, &trinity, sizeof(trinity))) GuestFault_nid_no_patch(__func__);
    return 0;
}

}
