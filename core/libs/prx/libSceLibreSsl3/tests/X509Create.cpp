#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/General.hpp"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <unordered_set>

namespace {

void Expect(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::abort();
}

std::unordered_set<void*> allocations;

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    void* result = std::malloc(size ? size : 1);
    Expect(result != nullptr, "malloc");
    Expect(allocations.insert(result).second, "track allocation");
    return result;
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    if (!pointer) return;
    Expect(allocations.erase(pointer) == 1, "free tracked allocation");
    std::free(pointer);
}

void* APS5_VABI Calloc_nid_no_patch(std::size_t count, std::size_t size) {
    const std::size_t total = count * size;
    void* result = Allocate_nid_no_patch(total);
    if (result && total > 0) std::memset(result, 0, total);
    return result;
}

void* APS5_VABI Reallocate_nid_no_patch(void*, std::size_t) { throw std::runtime_error("unexpected realloc"); }
void* APS5_VABI Align_nid_no_patch(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned alloc"); }
void* APS5_VABI Realign_nid_no_patch(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned realloc"); }
int APS5_VABI PosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void TestX509New() {
    LibreSsl3X509* x509 = X509_new_nid_postfix();
    Expect(x509 != nullptr, "X509_new returns non-null");

    auto* cert = reinterpret_cast<LibreSsl3Certificate*>(x509);
    Expect(cert->certInfo != nullptr, "X509_new allocates certInfo");
    Expect(cert->certInfo->issuer == nullptr, "X509_new initializes issuer to null");
    Expect(cert->certInfo->key == nullptr, "X509_new initializes key to null");

    free_nid_postfix(const_cast<LibreSsl3CertificateInfo*>(cert->certInfo));
    free_nid_postfix(cert);
    Expect(allocations.empty(), "TestX509New frees all allocations");
}

void TestX509SetIssuerName() {
    LibreSsl3X509* x509 = X509_new_nid_postfix();
    Expect(x509 != nullptr, "X509_new for issuer test");

    int fakeIssuer = 42;
    Expect(X509_set_issuer_name_nid_postfix(nullptr, &fakeIssuer) == 0, "X509_set_issuer_name rejects null x509");
    Expect(X509_set_issuer_name_nid_postfix(x509, nullptr) == 0, "X509_set_issuer_name rejects null name");
    Expect(X509_set_issuer_name_nid_postfix(x509, &fakeIssuer) == 1, "X509_set_issuer_name succeeds");

    auto* cert = reinterpret_cast<LibreSsl3Certificate*>(x509);
    Expect(cert->certInfo->issuer == &fakeIssuer, "X509_set_issuer_name stores issuer pointer");

    free_nid_postfix(const_cast<LibreSsl3CertificateInfo*>(cert->certInfo));
    free_nid_postfix(cert);
    Expect(allocations.empty(), "TestX509SetIssuerName frees all allocations");
}

void TestX509SetPubkey() {
    LibreSsl3X509* x509 = X509_new_nid_postfix();
    Expect(x509 != nullptr, "X509_new for pubkey test");

    int fakePkeyObj = 99;
    auto* fakePkey = reinterpret_cast<LibreSsl3EvpPkey*>(&fakePkeyObj);
    Expect(X509_set_pubkey_nid_postfix(nullptr, fakePkey) == 0, "X509_set_pubkey rejects null x509");
    Expect(X509_set_pubkey_nid_postfix(x509, nullptr) == 0, "X509_set_pubkey rejects null pkey");
    Expect(X509_set_pubkey_nid_postfix(x509, fakePkey) == 1, "X509_set_pubkey succeeds");

    auto* cert = reinterpret_cast<LibreSsl3Certificate*>(x509);
    Expect(cert->certInfo->key != nullptr, "X509_set_pubkey allocates X509_PUBKEY");
    Expect(X509_get_X509_PUBKEY_nid_postfix(cert) == cert->certInfo->key, "X509_get_X509_PUBKEY matches key");
    Expect(X509_get0_pubkey_nid_postfix(cert) == fakePkey, "X509_get0_pubkey returns set pkey");

    int secondPkeyObj = 100;
    auto* secondPkey = reinterpret_cast<LibreSsl3EvpPkey*>(&secondPkeyObj);
    LibreSsl3X509Pubkey* existingKey = cert->certInfo->key;
    Expect(X509_set_pubkey_nid_postfix(x509, secondPkey) == 1, "X509_set_pubkey updates existing key");
    Expect(cert->certInfo->key == existingKey, "X509_set_pubkey reuses allocated X509_PUBKEY");
    Expect(X509_get0_pubkey_nid_postfix(cert) == secondPkey, "X509_get0_pubkey returns updated pkey");

    free_nid_postfix(cert->certInfo->key);
    free_nid_postfix(const_cast<LibreSsl3CertificateInfo*>(cert->certInfo));
    free_nid_postfix(cert);
    Expect(allocations.empty(), "TestX509SetPubkey frees all allocations");
}

}

int main() {
    std::array<void*, 10> api{
        reinterpret_cast<void*>(Allocate_nid_no_patch),
        reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Calloc_nid_no_patch),
        reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(Align_nid_no_patch),
        reinterpret_cast<void*>(Realign_nid_no_patch),
        reinterpret_cast<void*>(PosixAlign_nid_no_patch),
    };
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestX509New();
    TestX509SetIssuerName();
    TestX509SetPubkey();
    return 0;
}
