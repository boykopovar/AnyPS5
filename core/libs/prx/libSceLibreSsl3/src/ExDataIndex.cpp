#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/SslInternal.hpp"

extern "C" int APS5_VABI SSL_get_ex_new_index_nid_disambig1_nid_postfix(std::int64_t argl, void* argp, LibreSslExNew newFunction, LibreSslExDup dupFunction, LibreSslExFree freeFunction) {
    return LibreSslNewSslExIndex_nid_no_patch(argl, argp, newFunction, dupFunction, freeFunction);
}

extern "C" int APS5_VABI SSL_CTX_get_ex_new_index_nid_disambig1_nid_postfix(std::int64_t argl, void* argp, LibreSslExNew newFunction, LibreSslExDup dupFunction, LibreSslExFree freeFunction) {
    return LibreSslNewSslContextExIndex_nid_no_patch(argl, argp, newFunction, dupFunction, freeFunction);
}
