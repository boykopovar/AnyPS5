#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

long allocations = 0;

void* APS5_VABI Allocate(std::size_t size) { void* p = std::malloc(size ? size : 1); if (p) ++allocations; return p; }
void APS5_VABI Release(void* pointer) { if (pointer) --allocations; std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { void* p = std::calloc(count ? count : 1, size ? size : 1); if (p) ++allocations; return p; }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void RegisterHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

template<typename T>
T* NewGuest() {
    auto* value = static_cast<T*>(calloc_nid_postfix(1, sizeof(T)));
    Require(value != nullptr, "guest allocation");
    return value;
}

void Run() {
    const long baseline = allocations;

    auto* certificate = NewGuest<LibreSslX509>();
    certificate->references = 1;
    auto* session = NewGuest<LibreSslSession>();
    session->references = 1;
    session->peer = certificate;
    auto* ssl = NewGuest<LibreSslSsl>();
    ssl->session = session;

    Require(SSL_get1_session_nid_postfix(ssl) == session, "the session is returned");
    Require(session->references == 2, "the session reference is taken");

    Require(SSL_get_peer_certificate_nid_postfix(ssl) == certificate, "the peer certificate is returned");
    Require(certificate->references == 2, "the peer certificate reference is taken");

    ssl->session = nullptr;
    Require(SSL_get1_session_nid_postfix(ssl) == nullptr, "a connection without a session has none");
    Require(SSL_get_peer_certificate_nid_postfix(ssl) == nullptr, "a connection without a session has no peer certificate");

    Require(SSL_get_peer_certificate_nid_postfix(nullptr) == nullptr, "a null connection has no peer certificate");

    ssl->session = session;
    session->peer = nullptr;
    Require(SSL_get_peer_certificate_nid_postfix(ssl) == nullptr, "a session without a peer has no peer certificate");

    ssl->session = nullptr;
    free_nid_postfix(ssl);
    free_nid_postfix(session);
    free_nid_postfix(certificate);
    Require(allocations == baseline, "the fixtures are released");
}

}

int main() {
    RegisterHeap();
    try {
        Run();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "session accessors threw: %s\n", error.what());
        return 1;
    }
    std::puts("libSceLibreSsl session accessor tests passed");
    return 0;
}
