#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Reference.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstddef>

namespace {

struct RestoreErrno {
    int saved = errno;
    ~RestoreErrno() { errno = saved; }
};

class CertRefGuard {
public:
    explicit CertRefGuard(LibreSsl3X509* certificate) : certificate(certificate) {}
    ~CertRefGuard() {
        if (certificate) Release_nid_no_patch(certificate->references);
    }
    CertRefGuard(const CertRefGuard&) = delete;
    CertRefGuard& operator=(const CertRefGuard&) = delete;
    void Dismiss() { certificate = nullptr; }

private:
    LibreSsl3X509* certificate;
};

class StackGuard {
public:
    explicit StackGuard(LibreSslStack* stack) : stack(stack) {}
    ~StackGuard() {
        if (stack) sk_free_nid_postfix(stack);
    }
    StackGuard(const StackGuard&) = delete;
    StackGuard& operator=(const StackGuard&) = delete;
    void Dismiss() { stack = nullptr; }

private:
    LibreSslStack* stack;
};

}

extern "C" int APS5_VABI SSL_CTX_add1_chain_cert_nid_postfix(LibreSsl3SslCtx* context, LibreSsl3X509* certificate) {
    if (!context || !certificate) return 0;

    void* extraCerts = nullptr;
    {
        const RestoreErrno restoreErrno;
        const GuestArena::HostWrite write(&context->extraCerts, sizeof(context->extraCerts));
        if (!write.Open() ||
            !GuestCopyIn_nid_no_patch(&extraCerts, &context->extraCerts, sizeof(extraCerts)) ||
            !GuestWritable_nid_no_patch(&context->extraCerts, sizeof(context->extraCerts))) {
            GuestFault_nid_no_patch(__func__);
        }
    }

    const int retained = X509_up_ref_nid_postfix(certificate);
    CertRefGuard refGuard(certificate);
    if (!retained) return 0;

    auto* stack = static_cast<LibreSslStack*>(extraCerts);
    const bool createdStack = (stack == nullptr);
    if (!stack) {
        stack = sk_new_nid_postfix(nullptr);
        if (!stack) return 0;
    }
    StackGuard stackGuard(createdStack ? stack : nullptr);

    if (!sk_push_nid_postfix(stack, certificate)) return 0;

    if (createdStack) {
        const RestoreErrno restoreErrno;
        const GuestArena::HostWrite write(&context->extraCerts, sizeof(context->extraCerts));
        if (!write.Open() ||
            !GuestCopyOut_nid_no_patch(&context->extraCerts, &stack, sizeof(stack))) {
            GuestFault_nid_no_patch(__func__);
        }
    }

    stackGuard.Dismiss();
    refGuard.Dismiss();
    return 1;
}
