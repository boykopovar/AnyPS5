#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <stdexcept>

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL SSL_CTX_set_timeout check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireThrows(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::exception&) {
        return;
    }
    Require(false, location);
}

void* APS5_VABI Allocate(std::size_t size) { return std::malloc(size ? size : 1); }
void APS5_VABI Release(void* pointer) { std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { return std::calloc(count ? count : 1, size ? size : 1); }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void InitializeHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

void TestNullContext() {
    errno = 71;
    Require(SSL_CTX_set_timeout_nid_postfix(nullptr, 1234) == 0);
    Require(errno == 71);
}

void TestRealContext() {
    auto* const ctx = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(ctx != nullptr);
    const std::int64_t initial = ctx->sessionTimeout;
    errno = 71;
    Require(SSL_CTX_set_timeout_nid_postfix(ctx, 1234) == initial);
    Require(ctx->sessionTimeout == 1234);
    Require(errno == 71);
    Require(SSL_CTX_set_timeout_nid_postfix(ctx, 0) == 1234);
    Require(ctx->sessionTimeout == 0);
    Require(SSL_CTX_set_timeout_nid_postfix(ctx, -1) == 0);
    Require(ctx->sessionTimeout == -1);
    Require(SSL_CTX_set_timeout_nid_postfix(ctx, std::numeric_limits<std::int64_t>::max()) == -1);
    Require(ctx->sessionTimeout == std::numeric_limits<std::int64_t>::max());
    SSL_CTX_free_nid_postfix(ctx);
}

void TestInaccessibleContext() {
    auto* const inaccessible = reinterpret_cast<LibreSslCtx*>(std::uintptr_t{0x10});
    RequireThrows([&] { SSL_CTX_set_timeout_nid_postfix(inaccessible, 1234); });
}

}

int main() {
    InitializeHeap();
    TestNullContext();
    TestRealContext();
    TestInaccessibleContext();
    std::puts("LibreSSL SSL_CTX_set_timeout tests passed");
    return 0;
}
