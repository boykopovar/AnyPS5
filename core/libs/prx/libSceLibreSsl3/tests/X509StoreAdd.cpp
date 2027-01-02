#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>

namespace {

struct Stack {
    std::int32_t num;
    char** data;
    std::int32_t sorted;
    std::int32_t numAlloc;
    int (APS5_VABI* comp)(const void*, const void*);
};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 store add check failed at line %u\n", location.line());
    std::abort();
}

struct TestCertificate {
    LibreSslX509Name subject{};
    unsigned char encoding[4]{0x30, 0x02, 0x05, 0x00};
    LibreSslX509CertInfo info{};
    LibreSslX509 certificate{};

    TestCertificate(const char* name, unsigned char tag) {
        subject.canonEnc = reinterpret_cast<unsigned char*>(const_cast<char*>(name));
        subject.canonEnclen = static_cast<int>(std::strlen(name));
        encoding[2] = tag;
        info.subject = &subject;
        info.enc.enc = encoding;
        info.enc.len = sizeof(encoding);
        certificate.certificateInfo = &info;
        certificate.references = 1;
    }
};

struct TestCrl {
    LibreSslX509Name issuer{};
    LibreSslX509CrlInfo info{};
    LibreSslX509Crl crl{};

    TestCrl(const char* name, unsigned char hashByte) {
        issuer.canonEnc = reinterpret_cast<unsigned char*>(const_cast<char*>(name));
        issuer.canonEnclen = static_cast<int>(std::strlen(name));
        info.issuer = &issuer;
        crl.crl = &info;
        crl.references = 1;
        std::memset(crl.sha1Hash, hashByte, sizeof(crl.sha1Hash));
    }
};

int ObjectCount(const LibreSslX509Store* store) {
    return static_cast<const Stack*>(store->objects)->num;
}

void ReleaseObjects(LibreSslX509Store* store) {
    auto* objects = static_cast<Stack*>(store->objects);
    for (int index = 0; index < objects->num; ++index) free_nid_postfix(objects->data[index]);
    objects->num = 0;
    X509_STORE_free_nid_postfix(store);
}

void CheckCertificates() {
    ERR_clear_error_nid_postfix();
    auto* store = X509_STORE_new_nid_postfix();
    Require(store != nullptr);
    TestCertificate first("subject a", 0x05);
    Require(X509_STORE_add_cert_nid_disambig1_nid_postfix(store, &first.certificate) == 1);
    Require(first.certificate.references == 2);
    Require(X509_STORE_add_cert_nid_disambig1_nid_postfix(store, &first.certificate) == 1);
    Require(first.certificate.references == 2);
    Require(ObjectCount(store) == 1);
    Require(ERR_peek_error_nid_postfix() == 0);

    TestCertificate copy("subject a", 0x05);
    Require(X509_STORE_add_cert_nid_disambig1_nid_postfix(store, &copy.certificate) == 1);
    Require(copy.certificate.references == 1);
    Require(ObjectCount(store) == 1);
    Require(ERR_peek_error_nid_postfix() == 0);

    TestCertificate other("subject a", 0x06);
    Require(X509_STORE_add_cert_nid_disambig1_nid_postfix(store, &other.certificate) == 1);
    Require(other.certificate.references == 2);
    Require(ObjectCount(store) == 2);
    Require(X509_STORE_add_cert_nid_disambig1_nid_postfix(store, nullptr) == 0);
    Require(ERR_peek_error_nid_postfix() == 0);
    ReleaseObjects(store);
}

void CheckCrls() {
    ERR_clear_error_nid_postfix();
    auto* store = X509_STORE_new_nid_postfix();
    Require(store != nullptr);
    TestCrl first("issuer a", 0x11);
    Require(X509_STORE_add_crl_nid_disambig1_nid_postfix(store, &first.crl) == 1);
    Require(X509_STORE_add_crl_nid_disambig1_nid_postfix(store, &first.crl) == 1);
    Require(first.crl.references == 2);
    TestCrl copy("issuer a", 0x11);
    Require(X509_STORE_add_crl_nid_disambig1_nid_postfix(store, &copy.crl) == 1);
    Require(copy.crl.references == 1);
    Require(ObjectCount(store) == 1);
    TestCrl newer("issuer a", 0x22);
    Require(X509_STORE_add_crl_nid_disambig1_nid_postfix(store, &newer.crl) == 1);
    Require(ObjectCount(store) == 2);
    Require(X509_STORE_add_crl_nid_disambig1_nid_postfix(store, nullptr) == 0);
    Require(ERR_peek_error_nid_postfix() == 0);
    ReleaseObjects(store);
}

void CheckEarlierErrorKept() {
    ERR_clear_error_nid_postfix();
    auto* store = X509_STORE_new_nid_postfix();
    Require(store != nullptr);
    TestCertificate first("subject b", 0x05);
    Require(X509_STORE_add_cert_nid_disambig1_nid_postfix(store, &first.certificate) == 1);
    Require(X509_STORE_add_cert_nid_postfix(store, &first.certificate) == 0);
    const std::uint64_t earlier = ERR_peek_error_nid_postfix();
    Require(earlier != 0);
    Require(X509_STORE_add_cert_nid_disambig1_nid_postfix(store, &first.certificate) == 1);
    Require(ERR_get_error_nid_postfix() == earlier);
    Require(ERR_get_error_nid_postfix() == 0);
    ReleaseObjects(store);
}

}

int main() {
    std::array<void*, 10> api{};
    ApplicationHeapRegister_nid_no_patch(api.data());
    CheckCertificates();
    CheckCrls();
    CheckEarlierErrorKept();
    return 0;
}
