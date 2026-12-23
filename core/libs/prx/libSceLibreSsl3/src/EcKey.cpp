#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>

extern "C" {

void APS5_VABI EC_KEY_set_asn1_flag_nid_postfix(EcKey* key, int flag) {
    if (key == nullptr) GuestFault_nid_no_patch(__func__);
    const int savedErrno = errno;
    EcGroup* group = nullptr;
    bool copied = GuestCopyIn_nid_no_patch(&group, &key->group, sizeof(group));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(__func__);
    if (!group) return;
    const std::int32_t value = flag;
    copied = GuestCopyOut_nid_no_patch(&group->asn1Flag, &value, sizeof(value));
    errno = savedErrno;
    if (!copied) GuestFault_nid_no_patch(__func__);
}

}
