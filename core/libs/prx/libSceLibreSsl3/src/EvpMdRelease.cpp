#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/PkeyContext.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstdint>

namespace {

constexpr std::uint64_t KeepKeyContext = 0x400;

bool ReleaseKeyContext(const EvpMdContext& context) {
    if (!context.pkeyContext || (context.flags & KeepKeyContext)) return true;
    auto* keyContext = static_cast<LibreSsl3PkeyContext*>(context.pkeyContext);
    const LibreSsl3PkeyMethod* method = nullptr;
    int keyType = 0;
    const int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&method, &keyContext->method, sizeof(method)) &&
        (!method || GuestCopyIn_nid_no_patch(&keyType, &method->keyType, sizeof(keyType)));
    errno = savedErrno;
    if (!readable) GuestFault_nid_no_patch(__func__);
    if (!method || FindNativePkeyMethod_nid_no_patch(keyType) != method) return false;
    EVP_PKEY_CTX_free_nid_postfix(keyContext);
    return true;
}

}

extern "C" {

int APS5_VABI EVP_MD_CTX_cleanup_nid_disambig1_nid_postfix(LibreSsl3::DigestContext* context) {
    if (!context) return 1;
    return LibreSslMdCtxCleanup_nid_no_patch(reinterpret_cast<EvpMdContext*>(context), ReleaseKeyContext, __func__);
}

void APS5_VABI EVP_MD_CTX_destroy_nid_disambig1_nid_postfix(LibreSsl3::DigestContext* context) {
    LibreSslMdCtxDestroy_nid_no_patch(reinterpret_cast<EvpMdContext*>(context), ReleaseKeyContext, __func__);
}

}
