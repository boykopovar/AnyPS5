#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

void* APS5_VABI Allocate(std::size_t bytes) { return std::malloc(bytes ? bytes : 1); }
void APS5_VABI Release(void* block) { std::free(block); }
void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t bytes) { return std::calloc(count ? count : 1, bytes ? bytes : 1); }
void* APS5_VABI Reallocate(void* block, std::size_t bytes) { return std::realloc(block, bytes ? bytes : 1); }
void* APS5_VABI Align(std::size_t, std::size_t) { return nullptr; }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { return nullptr; }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { return 12; }

void InitializeHeap() {
    void* const api[10]{
        reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Release), reinterpret_cast<void*>(&AllocateZeroed),
        reinterpret_cast<void*>(&Reallocate), reinterpret_cast<void*>(&Align), reinterpret_cast<void*>(&Realign),
        reinterpret_cast<void*>(&PosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(api);
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 session getter check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireNotImplemented(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    Require(false, location);
}

template<typename T>
T* NewGuest() {
    auto* value = static_cast<T*>(calloc_nid_postfix(1, sizeof(T)));
    Require(value != nullptr);
    return value;
}

constexpr int VerifyPeer = 1;

void TestVerifyingParentConnectionWithoutSession() {
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr);
    SSL_CTX_set_verify_nid_postfix(context, VerifyPeer, nullptr);
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr && ssl->verifyMode == VerifyPeer && ssl->session == nullptr);
    auto* ssl3 = reinterpret_cast<LibreSsl3Ssl*>(ssl);
    errno = 71;
    Require(SSL_get1_session_nid_disambig1_nid_postfix(ssl3) == nullptr);
    Require(SSL_get_peer_certificate_nid_disambig1_nid_postfix(ssl3) == nullptr);
    Require(errno == 71);
    SSL_free_nid_postfix(ssl);
    SSL_CTX_free_nid_postfix(context);
}

void TestParentConnectionWithSession() {
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr);
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr && ssl->verifyMode == 0 && ssl->error == 0);
    auto* certificate = NewGuest<LibreSslX509>();
    certificate->references = 1;
    auto* session = NewGuest<LibreSslSession>();
    session->references = 1;
    session->peer = certificate;
    ssl->session = session;
    auto* ssl3 = reinterpret_cast<LibreSsl3Ssl*>(ssl);
    RequireNotImplemented([&] { SSL_get1_session_nid_disambig1_nid_postfix(ssl3); });
    RequireNotImplemented([&] { SSL_get_peer_certificate_nid_disambig1_nid_postfix(ssl3); });
    Require(session->references == 1 && certificate->references == 1);
    session->peer = nullptr;
    Require(SSL_get_peer_certificate_nid_disambig1_nid_postfix(ssl3) == nullptr);
    RequireNotImplemented([&] { SSL_get1_session_nid_disambig1_nid_postfix(ssl3); });
    Require(session->references == 1);
    ssl->session = nullptr;
    free_nid_postfix(session);
    free_nid_postfix(certificate);
    SSL_free_nid_postfix(ssl);
    SSL_CTX_free_nid_postfix(context);
}

void TestLibreSsl3Connection() {
    auto* ssl = NewGuest<LibreSsl3Ssl>();
    ssl->method = TLS_method_nid_postfix();
    Require(SSL_get1_session_nid_disambig1_nid_postfix(ssl) == nullptr);
    Require(SSL_get_peer_certificate_nid_disambig1_nid_postfix(ssl) == nullptr);
    auto* session = NewGuest<LibreSsl3SslSession>();
    session->references = 1;
    ssl->session = session;
    Require(SSL_get1_session_nid_disambig1_nid_postfix(ssl) == session);
    Require(session->references == 2);
    Require(SSL_get_peer_certificate_nid_disambig1_nid_postfix(ssl) == nullptr);
    auto* certificate = NewGuest<LibreSsl3X509>();
    certificate->references = 1;
    session->peerCert = certificate;
    Require(SSL_get_peer_certificate_nid_disambig1_nid_postfix(ssl) == certificate);
    Require(certificate->references == 2);
    session->peerCert = nullptr;
    certificate->references = 1;
    free_nid_postfix(certificate);
    free_nid_postfix(session);
    free_nid_postfix(ssl);
}

}

int main() {
    InitializeHeap();
    TestVerifyingParentConnectionWithoutSession();
    TestParentConnectionWithSession();
    TestLibreSsl3Connection();
    std::puts("LibreSSL3 session getter tests passed");
}
