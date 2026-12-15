#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <source_location>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 EVP_MD_CTX check failed at line %u\n", location.line());
    std::abort();
}

constexpr std::size_t ContextSize = 48;

const void* Digest(const void* digest, unsigned char fill) {
    alignas(8) std::array<unsigned char, ContextSize> context;
    std::memset(context.data(), fill, context.size());
    std::memcpy(context.data(), &digest, sizeof(digest));
    std::array<unsigned char, ContextSize> before = context;
    const void* result = EVP_MD_CTX_md_nid_postfix(context.data());
    Require(context == before);
    return result;
}

void TestDigest() {
    const std::array<std::int32_t, 4> sha256 {672, 668, 32, 0};
    const std::array<std::int32_t, 4> sha1 {64, 65, 20, 0};
    Require(Digest(sha256.data(), 0xA5) == sha256.data());
    Require(Digest(sha1.data(), 0x00) == sha1.data());
    Require(Digest(nullptr, 0xA5) == nullptr);
    Require(EVP_MD_CTX_md_nid_postfix(nullptr) == nullptr);
}

void TestUnreadable() {
    errno = 71;
    bool threw = false;
    try {
        EVP_MD_CTX_md_nid_postfix(reinterpret_cast<const void*>(std::uintptr_t{0x10}));
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw && errno == 71);
}

void TestAdd1ChainCertZeroRefRollsBackStack() {
    LibreSsl3SslCtx context{};
    LibreSsl3X509 cert{};
    context.extraCerts = nullptr;
    cert.references = 0;
    Require(SSL_CTX_add1_chain_cert_nid_postfix(&context, &cert) == 0);
    Require(context.extraCerts == nullptr);
    Require(cert.references == 0);
}

void TestAdd1ChainCertPushThrowRollsBackRef() {
    LibreSslStack badStack{};
    badStack.num = -1;
    LibreSsl3SslCtx context{};
    context.extraCerts = &badStack;
    LibreSsl3X509 cert{};
    cert.references = 2;
    bool threw = false;
    try {
        SSL_CTX_add1_chain_cert_nid_postfix(&context, &cert);
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw);
    Require(cert.references == 2);
    Require(context.extraCerts == &badStack);
}

void TestAdd1ChainCertUnreadableContextPreservesErrnoAndRefs() {
    LibreSsl3X509 cert{};
    cert.references = 2;
    errno = 71;
    bool threw = false;
    try {
        SSL_CTX_add1_chain_cert_nid_postfix(
            reinterpret_cast<LibreSsl3SslCtx*>(std::uintptr_t{0x10}), &cert);
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw);
    Require(errno == 71);
    Require(cert.references == 2);
}

void TestAdd1ChainCertSuccess() {
    std::array<char*, 4> slots{};
    LibreSslStack stack{0, slots.data(), 0, static_cast<int>(slots.size()), nullptr};
    LibreSsl3SslCtx context{};
    context.extraCerts = &stack;
    LibreSsl3X509 cert{};
    cert.references = 1;
    Require(SSL_CTX_add1_chain_cert_nid_postfix(&context, &cert) == 1);
    Require(context.extraCerts == &stack);
    Require(stack.num == 1);
    Require(static_cast<const void*>(slots[0]) == &cert);
    Require(cert.references == 2);
}

}

int main() {
    TestDigest();
    TestUnreadable();
    TestAdd1ChainCertZeroRefRollsBackStack();
    TestAdd1ChainCertPushThrowRollsBackRef();
    TestAdd1ChainCertUnreadableContextPreservesErrnoAndRefs();
    TestAdd1ChainCertSuccess();
    std::puts("LibreSSL3 EVP_MD_CTX tests passed");
}
