#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>

namespace {

constexpr std::int32_t Tls12Version = 0x0303;
constexpr std::int32_t Tls13Version = 0x0304;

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
    std::fprintf(stderr, "LibreSSL3 SSL_version check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

template<typename TAction>
void RequireUnreadableGuest(TAction action, std::source_location location = std::source_location::current()) {
    errno = 71;
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    Require(rejected && errno == 71, location);
}

void TestParentSslLifecycle() {
    ERR_clear_error_nid_postfix();
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr);
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr);
    const int methodVersion = ssl->version;
    Require(methodVersion != 0);
    errno = 71;
    Require(SSL_version_nid_disambig1_nid_postfix(ssl) == methodVersion);
    Require(errno == 71);
    ssl->version = Tls12Version;
    Require(SSL_version_nid_disambig1_nid_postfix(ssl) == Tls12Version);
    ssl->version = Tls13Version;
    Require(SSL_version_nid_disambig1_nid_postfix(ssl) == Tls13Version);
    SSL_free_nid_postfix(ssl);
    SSL_CTX_free_nid_postfix(context);
}

void TestGuestPointers() {
    auto* bad = reinterpret_cast<const LibreSslSsl*>(std::uintptr_t{0x10});
    RequireInvalidArgument([&] { SSL_version_nid_disambig1_nid_postfix(nullptr); });
    RequireUnreadableGuest([&] { SSL_version_nid_disambig1_nid_postfix(bad); });
}

}

int main() {
    InitializeHeap();
    TestParentSslLifecycle();
    TestGuestPointers();
    std::puts("LibreSSL3 SSL_version tests passed");
}
