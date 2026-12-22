#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Ssl.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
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
    std::fprintf(stderr, "LibreSSL3 SSL context getter check failed at line %u\n", location.line());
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

void TestGetVersion() {
    struct VersionCase {
        std::int32_t value;
        const char* name;
    };
    const VersionCase cases[]{
        {0x0301, "TLSv1"},
        {0x0302, "TLSv1.1"},
        {0x0303, "TLSv1.2"},
        {0x0304, "TLSv1.3"},
        {0xfeff, "DTLSv1"},
        {0xfefd, "DTLSv1.2"},
        {0, "unknown"},
        {0x7fff, "unknown"},
    };
    for (const auto& test : cases) {
        LibreSsl3Ssl ssl{};
        ssl.version = test.value;
        errno = 71;
        Require(std::strcmp(SSL_get_version_nid_postfix(&ssl), test.name) == 0);
        Require(errno == 71);
    }
    RequireInvalidArgument([] { SSL_get_version_nid_postfix(nullptr); });
    auto* bad = reinterpret_cast<const LibreSsl3Ssl*>(std::uintptr_t{0x10});
    RequireUnreadableGuest([&] { SSL_get_version_nid_postfix(bad); });
}

void TestGetVerifyMode() {
    LibreSsl3SslCtx native{};
    native.method = TLS_method_nid_postfix();
    native.verifyMode = 0x55;
    errno = 71;
    Require(SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(&native) == 0x55);
    Require(errno == 71);

    LibreSslCtx parent{};
    parent.method = TLS_client_method_nid_postfix();
    parent.verifyMode = 0x2a;
    Require(SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(
        reinterpret_cast<const LibreSsl3SslCtx*>(&parent)) == 0x2a);

    RequireInvalidArgument([] { SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(nullptr); });
    auto* bad = reinterpret_cast<const LibreSsl3SslCtx*>(std::uintptr_t{0x10});
    RequireUnreadableGuest([&] { SSL_CTX_get_verify_mode_nid_disambig1_nid_postfix(bad); });
}

void TestSetQuicMethod() {
    LibreSsl3SslCtx context{};
    context.method = TLS_method_nid_postfix();
    int marker = 0;
    errno = 71;
    Require(SSL_CTX_set_quic_method_nid_postfix(&context, &marker) == 1);
    Require(context.quicMethod == &marker);
    Require(errno == 71);

    Require(SSL_CTX_set_quic_method_nid_postfix(&context, nullptr) == 1);
    Require(context.quicMethod == nullptr);

    context.quicMethod = &marker;
    LibreSsl3SslMethod dtls = *TLS_method_nid_postfix();
    dtls.dtls = 1;
    context.method = &dtls;
    Require(SSL_CTX_set_quic_method_nid_postfix(&context, nullptr) == 0);
    Require(context.quicMethod == &marker);

    context.method = nullptr;
    RequireInvalidArgument([&] { SSL_CTX_set_quic_method_nid_postfix(&context, nullptr); });
    RequireInvalidArgument([] { SSL_CTX_set_quic_method_nid_postfix(nullptr, nullptr); });
}

}

int main() {
    InitializeHeap();
    TestGetVersion();
    TestGetVerifyMode();
    TestSetQuicMethod();
    std::puts("LibreSSL3 SSL context getter tests passed");
}
