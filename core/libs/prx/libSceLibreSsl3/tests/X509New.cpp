#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {
void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 X509_new check failed at line %u\n", location.line());
    std::abort();
}
int liveAllocations = 0;
void* APS5_VABI Allocate_nid_no_patch(std::size_t size) { ++liveAllocations; void* pxz=std::malloc(size); std::fprintf(stderr,"alloc %p %zu live=%d\n",pxz,size,liveAllocations); return pxz; }
void APS5_VABI Free_nid_no_patch(void* pointer) { if (pointer) --liveAllocations; std::fprintf(stderr,"free %p live=%d\n",pointer,liveAllocations); std::free(pointer); }
void* APS5_VABI Callocate_nid_no_patch(std::size_t count, std::size_t size) { ++liveAllocations; void* pxy=std::calloc(count,size); std::fprintf(stderr,"calloc %p %zu*%zu live=%d\n",pxy,count,size,liveAllocations); return pxy; }
void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI UnexpectedAlign_nid_no_patch(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI UnexpectedRealign_nid_no_patch(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI UnexpectedPosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }
}
int main() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Callocate_nid_no_patch), reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedAlign_nid_no_patch), reinterpret_cast<void*>(UnexpectedRealign_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedPosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    auto* certificate = X509_new_nid_postfix();
    Require(certificate != nullptr && certificate->certInfo != nullptr);
    auto* x509 = reinterpret_cast<LibreSsl3X509*>(certificate);
    Require(x509->references == 1);
    Require(x509->signature != nullptr && certificate->sigAlg != nullptr);
    const auto* info = certificate->certInfo;
    Require(info->version == nullptr && info->serialNumber != nullptr && info->signature != nullptr);
    Require(info->issuer != nullptr && info->validity != nullptr && info->subject != nullptr && info->key != nullptr);
    Require(info->issuerUid == nullptr && info->subjectUid == nullptr && info->extensions == nullptr);
    const auto* validity = static_cast<const LibreSsl3X509Validity*>(info->validity);
    Require(validity->notBefore != nullptr && validity->notAfter != nullptr);
    const auto* notBefore = static_cast<const Asn1String*>(validity->notBefore);
    const auto* notAfter = static_cast<const Asn1String*>(validity->notAfter);
    Require(notBefore->type == -1 && notBefore->flags == 0x40 && notAfter->type == -1 && notAfter->flags == 0x40);
    const auto* name = static_cast<const LibreSslX509Name*>(info->issuer);
    const auto* subject = static_cast<const LibreSslX509Name*>(info->subject);
    Require(name->entries != nullptr && name->bytes != nullptr && name->modified == 1);
    Require(subject->entries != nullptr && subject->bytes != nullptr && subject->modified == 1);
    Require(info->key->algor != nullptr && info->key->publicKey != nullptr && info->key->pkey == nullptr);
    const auto* undefinedObject = LibreSsl3::ObjectByNid(0);
    Require(undefinedObject != nullptr);
    Require(certificate->sigAlg->algorithm == undefinedObject);
    Require(static_cast<const LibreSsl3X509Algor*>(info->signature)->algorithm == undefinedObject);
    Require(info->key->algor->algorithm == undefinedObject);
    Require(reinterpret_cast<const LibreSsl3X509CertInfo*>(info)->encModified == 1);
    const auto* cached = reinterpret_cast<const LibreSslX509*>(certificate);
    Require(cached->pathLength == -1 && cached->proxyPathLength == -1);
    FreeCertificate_nid_no_patch(x509);
    std::fprintf(stderr, "liveAllocations=%d\n", liveAllocations);
    Require(liveAllocations == 0);
    std::puts("libSceLibreSsl3 X509_new tests passed");
}
