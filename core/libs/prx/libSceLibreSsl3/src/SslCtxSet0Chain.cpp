#include "prx/libSceLibreSsl3/include/Api.hpp"

extern "C" int APS5_VABI SSL_CTX_set0_chain_nid_postfix(LibreSslCtx* context, LibreSslStack* chain) {
    if (!context) return 0;
    if (!SSL_CTX_clear_chain_certs_nid_postfix(context)) return 0;
    context->extraCerts = chain;
    return 1;
}
