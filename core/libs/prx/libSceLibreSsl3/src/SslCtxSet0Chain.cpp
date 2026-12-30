#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cerrno>

extern "C" int APS5_VABI SSL_CTX_set0_chain_nid_postfix(LibreSslCtx* context, LibreSslStack* chain) {
    if (!context) return 0;
    LibreSslCtx current{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&current, context, sizeof(current));
    errno = savedErrno;
    if (!copied) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (chain && current.extraCerts == chain) return 0;
    if (!SSL_CTX_clear_chain_certs_nid_postfix(context)) return 0;
    const int writeErrno = errno;
    const bool wrote = GuestCopyOut_nid_no_patch(&context->extraCerts, &chain, sizeof(chain));
    errno = writeErrno;
    if (!wrote) NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    return 1;
}
