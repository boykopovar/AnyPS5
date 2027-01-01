#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cerrno>

namespace {
struct PkeyHeader {
    int type;
};
}

extern "C" int APS5_VABI EVP_PKEY_id_nid_postfix(const void* value) {
    if (!value) GuestFault_nid_no_patch(__func__);
    PkeyHeader header{};
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&header, value, sizeof(header));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(__func__);
    return header.type;
}
