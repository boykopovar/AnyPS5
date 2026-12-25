#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libc/libc.hpp"
#include <cstring>

namespace {

template <typename T>
T* NewObject() {
    return static_cast<T*>(calloc_nid_postfix(1, sizeof(T)));
}

struct NameBuffer {
    std::size_t length;
    char* data;
    std::size_t capacity;
};

LibreSslX509Name* NewName() {
    auto* name = NewObject<LibreSslX509Name>();
    if (!name) return nullptr;
    name->entries = sk_new_nid_postfix(nullptr);
    if (!name->entries) {
        free_nid_postfix(name);
        return nullptr;
    }
    name->bytes = NewObject<NameBuffer>();
    if (!name->bytes) {
        sk_free_nid_postfix(reinterpret_cast<LibreSslStack*>(name->entries));
        free_nid_postfix(name);
        return nullptr;
    }
    name->modified = 1;
    return name;
}

LibreSsl3X509Algor* NewAlgorithm() {
    auto* algorithm = NewObject<LibreSsl3X509Algor>();
    if (!algorithm) return nullptr;
    algorithm->algorithm = const_cast<LibreSslAsn1Object*>(LibreSsl3::ObjectByNid(0));
    if (!algorithm->algorithm) {
        free_nid_postfix(algorithm);
        return nullptr;
    }
    return algorithm;
}

}

extern "C" LibreSsl3Certificate* APS5_VABI X509_new_nid_postfix() {
    auto* certificate = static_cast<LibreSsl3Certificate*>(calloc_nid_postfix(1, sizeof(LibreSsl3Certificate)));
    if (!certificate) return nullptr;
    auto cleanup = [&]() {
        FreeCertificate_nid_no_patch(reinterpret_cast<LibreSsl3X509*>(certificate));
        return nullptr;
    };
    auto* info = NewObject<LibreSsl3CertificateInfo>();
    if (!info) return cleanup();
    certificate->certInfo = info;
    auto* x509 = reinterpret_cast<LibreSsl3X509*>(certificate);
    x509->references = 1;

    x509->signature = NewObject<Asn1String>();
    if (!x509->signature) return cleanup();
    static_cast<Asn1String*>(x509->signature)->type = 3;
    certificate->sigAlg = NewAlgorithm();
    if (!certificate->sigAlg) return cleanup();

    info->version = nullptr;
    info->serialNumber = NewObject<Asn1String>();
    if (!info->serialNumber) return cleanup();
    static_cast<Asn1String*>(info->serialNumber)->type = 2;
    info->signature = NewAlgorithm();
    if (!info->signature) return cleanup();
    info->issuer = NewName();
    if (!info->issuer) return cleanup();
    info->validity = NewObject<LibreSsl3X509Validity>();
    if (!info->validity) return cleanup();
    auto* validity = static_cast<LibreSsl3X509Validity*>(info->validity);
    validity->notBefore = NewObject<Asn1String>();
    if (!validity->notBefore) return cleanup();
    static_cast<Asn1String*>(validity->notBefore)->type = -1;
    static_cast<Asn1String*>(validity->notBefore)->flags = 0x40;
    validity->notAfter = NewObject<Asn1String>();
    if (!validity->notAfter) return cleanup();
    static_cast<Asn1String*>(validity->notAfter)->type = -1;
    static_cast<Asn1String*>(validity->notAfter)->flags = 0x40;
    info->subject = NewName();
    if (!info->subject) return cleanup();
    auto* key = NewObject<LibreSsl3X509Pubkey>();
    if (!key) return cleanup();
    info->key = key;
    key->algor = NewAlgorithm();
    if (!key->algor) return cleanup();
    key->publicKey = NewObject<LibreSsl3Asn1String>();
    if (!key->publicKey) return cleanup();
    key->publicKey->type = 3;
    info->issuerUid = nullptr;
    info->subjectUid = nullptr;
    info->extensions = nullptr;
    reinterpret_cast<LibreSsl3X509CertInfo*>(info)->encModified = 1;
    auto* cached = reinterpret_cast<LibreSslX509*>(certificate);
    cached->pathLength = -1;
    cached->proxyPathLength = -1;
    return certificate;
}
