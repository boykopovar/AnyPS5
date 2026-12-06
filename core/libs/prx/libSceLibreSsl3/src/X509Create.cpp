#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/Api.hpp"
#include <cerrno>

namespace {

class PreservedErrno {
public:
    PreservedErrno() : saved(errno) {}
    ~PreservedErrno() { errno = saved; }
private:
    int saved;
};

}

extern "C" {

LibreSsl3X509* APS5_VABI X509_new_nid_postfix(void) {
    PreservedErrno guard;
    auto* cert = static_cast<LibreSsl3Certificate*>(
        calloc_nid_postfix(1, sizeof(LibreSsl3Certificate)));
    if (!cert) return nullptr;

    auto* certInfo = static_cast<LibreSsl3CertificateInfo*>(
        calloc_nid_postfix(1, sizeof(LibreSsl3CertificateInfo)));
    if (!certInfo) {
        free_nid_postfix(cert);
        return nullptr;
    }

    cert->certInfo = certInfo;
    cert->sigAlg = nullptr;
    return reinterpret_cast<LibreSsl3X509*>(cert);
}

int APS5_VABI X509_set_issuer_name_nid_postfix(LibreSsl3X509* x, void* name) {
    if (!x || !name) return 0;

    PreservedErrno guard;
    auto* cert = reinterpret_cast<LibreSsl3Certificate*>(x);
    LibreSsl3CertificateInfo* certInfo = nullptr;

    if (!GuestCopyIn_nid_no_patch(&certInfo, &cert->certInfo, sizeof(certInfo)))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);

    if (!certInfo) return 0;

    if (!GuestWritable_nid_no_patch(&certInfo->issuer, sizeof(certInfo->issuer)))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);

    if (!GuestCopyOut_nid_no_patch(&certInfo->issuer, &name, sizeof(name)))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);

    return 1;
}

int APS5_VABI X509_set_pubkey_nid_postfix(LibreSsl3X509* x, LibreSsl3EvpPkey* pkey) {
    if (!x || !pkey) return 0;

    PreservedErrno guard;
    auto* cert = reinterpret_cast<LibreSsl3Certificate*>(x);
    LibreSsl3CertificateInfo* certInfo = nullptr;

    if (!GuestCopyIn_nid_no_patch(&certInfo, &cert->certInfo, sizeof(certInfo)))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);

    if (!certInfo) return 0;

    LibreSsl3X509Pubkey* guestKey = nullptr;
    if (!GuestCopyIn_nid_no_patch(&guestKey, &certInfo->key, sizeof(guestKey)))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);

    if (!guestKey) {
        guestKey = static_cast<LibreSsl3X509Pubkey*>(
            calloc_nid_postfix(1, sizeof(LibreSsl3X509Pubkey)));
        if (!guestKey) return 0;

        if (!GuestWritable_nid_no_patch(&certInfo->key, sizeof(certInfo->key))) {
            free_nid_postfix(guestKey);
            return 0;
        }

        if (!GuestCopyOut_nid_no_patch(&certInfo->key, &guestKey, sizeof(guestKey))) {
            free_nid_postfix(guestKey);
            return 0;
        }
    }

    if (!GuestWritable_nid_no_patch(&guestKey->pkey, sizeof(guestKey->pkey)))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);

    void* pkeyPtr = pkey;
    if (!GuestCopyOut_nid_no_patch(&guestKey->pkey, &pkeyPtr, sizeof(pkeyPtr)))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);

    return 1;
}

}
