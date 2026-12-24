#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/CipherList.hpp"
#include "prx/libSceLibreSsl3/include/RemovedSuites.hpp"

extern "C" int APS5_VABI SSL_CTX_set_cipher_list_nid_disambig1_nid_postfix(LibreSslCtx* ctx, const char* rules) {
    return LibreSslSetCipherList_nid_no_patch(ctx, rules, RemovedSuites.data(), RemovedSuites.size(), __func__);
}
