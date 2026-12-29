#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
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
std::size_t liveAllocations = 0;

void* APS5_VABI Allocate(std::size_t size) {
    void* pointer = std::malloc(size);
    if (pointer) ++liveAllocations;
    return pointer;
}

void APS5_VABI Release(void* pointer) {
    if (!pointer) return;
    --liveAllocations;
    std::free(pointer);
}

void* APS5_VABI Callocate(std::size_t count, std::size_t size) {
    void* pointer = std::calloc(count, size);
    if (pointer) ++liveAllocations;
    return pointer;
}

void* APS5_VABI Reallocate(void* pointer, std::size_t size) {
    if (!pointer) ++liveAllocations;
    return std::realloc(pointer, size);
}

void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) {
    throw std::runtime_error("unexpected aligned allocation");
}

void* APS5_VABI UnexpectedRealign(void*, std::size_t) {
    throw std::runtime_error("unexpected aligned reallocation");
}

int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) {
    throw std::runtime_error("unexpected posix_memalign");
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 SSL_CTX_set0_chain check failed at line %u\n", location.line());
    std::abort();
}
}

int main() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate),
        reinterpret_cast<void*>(UnexpectedAlign), reinterpret_cast<void*>(UnexpectedRealign),
        reinterpret_cast<void*>(UnexpectedPosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());

    static_assert(offsetof(LibreSslCtx, extraCerts) == 40);
    LibreSslCtx context{};
    context.verifyMode = 0x01;
    auto* first = sk_new_nid_postfix(nullptr);
    auto* second = sk_new_nid_postfix(nullptr);
    Require(first != nullptr && second != nullptr);
    Require(SSL_CTX_set0_chain_nid_postfix(&context, first) == 1);
    Require(context.extraCerts == first);
    Require(SSL_CTX_set0_chain_nid_postfix(&context, first) == 0);
    Require(context.extraCerts == first);
    const auto beforeReplacement = liveAllocations;
    Require(SSL_CTX_set0_chain_nid_postfix(&context, second) == 1);
    Require(context.extraCerts == second);
    Require(context.verifyMode == 0x01);
    Require(liveAllocations < beforeReplacement);
    const auto beforeClear = liveAllocations;
    Require(SSL_CTX_set0_chain_nid_postfix(&context, nullptr) == 1);
    Require(context.extraCerts == nullptr);
    Require(context.verifyMode == 0x01);
    Require(liveAllocations < beforeClear);
    Require(SSL_CTX_set0_chain_nid_postfix(nullptr, nullptr) == 0);

    auto* certificate = static_cast<LibreSsl3X509*>(Callocate(1, sizeof(LibreSsl3X509)));
    Require(certificate != nullptr);
    certificate->references = 1;
    certificate->valid = 1;
    auto* stack = sk_new_nid_postfix(nullptr);
    Require(stack != nullptr);
    Require(sk_push_nid_postfix(stack, certificate) == 1);
    Require(SSL_CTX_set0_chain_nid_postfix(&context, stack) == 1);
    Require(context.extraCerts == stack);
    Require(SSL_CTX_set0_chain_nid_postfix(&context, nullptr) == 1);
    Require(context.extraCerts == nullptr);
    Require(liveAllocations == 0);
    std::puts("libSceLibreSsl3 SSL_CTX_set0_chain tests passed");
}
