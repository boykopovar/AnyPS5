#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/SslInternal.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {

constexpr std::size_t HeaderBytes = 16;
constexpr std::size_t TailBytes = 512;
constexpr std::uint64_t NoCipherMatch = 0x14fff0b9u;
long liveBlocks = 0;

std::size_t BlockSize(const void* block) {
    std::size_t bytes = 0;
    std::memcpy(&bytes, static_cast<const unsigned char*>(block) - HeaderBytes, sizeof(bytes));
    return bytes;
}

void* APS5_VABI Allocate(std::size_t bytes) {
    auto* block = static_cast<unsigned char*>(std::calloc(1, HeaderBytes + bytes + TailBytes));
    if (!block) return nullptr;
    std::memcpy(block, &bytes, sizeof(bytes));
    ++liveBlocks;
    return block + HeaderBytes;
}

void APS5_VABI Release(void* block) {
    if (!block) return;
    --liveBlocks;
    std::free(static_cast<unsigned char*>(block) - HeaderBytes);
}

void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t bytes) { return Allocate(count * bytes); }

void* APS5_VABI Reallocate(void* block, std::size_t bytes) {
    void* moved = Allocate(bytes);
    if (moved && block) {
        std::memcpy(moved, block, std::min(BlockSize(block), bytes));
        Release(block);
    }
    return moved;
}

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
    std::fprintf(stderr, "LibreSSL3 parent context setter check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireUnmodelled(TAction action, const char* what, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()).find(what) != std::string::npos, location);
        return;
    }
    Require(false, location);
}

void APS5_VABI KeylogLine(const LibreSsl3Ssl*, const char*) {}

class ParentContext {
public:
    explicit ParentContext(const LibreSslMethod* method) : _context(SSL_CTX_new_nid_postfix(method)) {
        Require(_context != nullptr && BlockSize(_context) == sizeof(LibreSslCtx));
        while (ERR_get_error_nid_postfix() != 0) {}
        std::memcpy(_bytes.data(), _context, _bytes.size());
        _blocks = liveBlocks;
    }

    ~ParentContext() { SSL_CTX_free_nid_postfix(_context); }

    ParentContext(const ParentContext&) = delete;
    ParentContext& operator=(const ParentContext&) = delete;

    LibreSsl3SslCtx* Get() const { return reinterpret_cast<LibreSsl3SslCtx*>(_context); }

    bool Unchanged() const {
        const auto* end = reinterpret_cast<const unsigned char*>(_context) + sizeof(LibreSslCtx);
        return liveBlocks == _blocks && std::memcmp(_context, _bytes.data(), _bytes.size()) == 0 &&
               std::all_of(end, end + TailBytes, [](unsigned char byte) { return byte == 0; });
    }

private:
    LibreSslCtx* _context;
    std::array<unsigned char, sizeof(LibreSslCtx)> _bytes{};
    long _blocks = 0;
};

std::array<const LibreSslMethod*, 4> ParentMethods() {
    return {TLS_client_method_nid_postfix(), SSLv23_server_method_nid_postfix(), DTLSv1_client_method_nid_postfix(),
            DTLSv1_server_method_nid_postfix()};
}

void TestParentCiphersuites(const LibreSslMethod* method) {
    const ParentContext context(method);
    for (const char* list : {"BOGUS", "TLS_AES_128_GCM_SHA256:BOGUS", "TLS_AES_128_GCM_SHA256:"}) {
        Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), list) == 0);
        Require(ERR_get_error_nid_postfix() == NoCipherMatch && ERR_get_error_nid_postfix() == 0);
        Require(context.Unchanged());
    }
    for (const char* list : {"", "TLS_AES_128_CCM_SHA256", "AEAD-AES128-CCM-8-SHA256:TLS_AES_128_CCM_8_SHA256"}) {
        Require(SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), list) == 1);
        Require(ERR_get_error_nid_postfix() == 0);
        Require(context.Unchanged());
    }
    for (const char* list : {"TLS_AES_256_GCM_SHA384", "TLS_AES_128_CCM_SHA256:AEAD-CHACHA20-POLY1305-SHA256"}) {
        RequireUnmodelled([&] { SSL_CTX_set_ciphersuites_nid_postfix(context.Get(), list); },
                          "SSL_CTX_set_ciphersuites with TLS 1.3 suites on a libSceLibreSsl context");
        Require(context.Unchanged());
    }
}

void TestParentKeylog(const LibreSslMethod* method) {
    const ParentContext context(method);
    SSL_CTX_set_keylog_callback_nid_postfix(context.Get(), KeylogLine);
    Require(context.Unchanged());
    SSL_CTX_set_keylog_callback_nid_postfix(context.Get(), nullptr);
    Require(context.Unchanged());
}

void TestParentAdd1ChainCert(const LibreSslMethod* method) {
    LibreSslCtx* const context = SSL_CTX_new_nid_postfix(method);
    Require(context != nullptr && context->extraCerts == nullptr);
    context->verifyMode = 1;
    LibreSsl3X509 certificate{};
    certificate.references = 1;
    Require(SSL_CTX_add1_chain_cert_nid_postfix(context, &certificate) == 1);
    Require(context->verifyMode == 1 && context->sidCtxLength == 0);
    const auto* const stack = static_cast<const LibreSslStack*>(context->extraCerts);
    Require(stack != nullptr && stack->num == 1 && stack->data[0] == reinterpret_cast<const char*>(&certificate));
    Require(certificate.references == 2);
    Require(SSL_CTX_clear_chain_certs_nid_postfix(context) == 1);
    Require(context->extraCerts == nullptr && certificate.references == 1);
    SSL_CTX_free_nid_postfix(context);
}

void TestLibreSsl3Context(const LibreSsl3SslMethod* method) {
    auto* context = static_cast<LibreSsl3SslCtx*>(calloc_nid_postfix(1, sizeof(LibreSsl3SslCtx)));
    Require(context != nullptr);
    context->method = method;
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context, "TLS_AES_256_GCM_SHA384") == 1);
    const auto* stack = static_cast<const LibreSslStack*>(context->cipherListTls13);
    Require(stack != nullptr && stack->num == 1);
    Require(SSL_CTX_set_ciphersuites_nid_postfix(context, "") == 1);
    stack = static_cast<const LibreSslStack*>(context->cipherListTls13);
    Require(stack != nullptr && stack->num == 0);
    sk_free_nid_postfix(static_cast<LibreSslStack*>(context->cipherListTls13));
    const LibreSsl3KeylogCallback callback = KeylogLine;
    SSL_CTX_set_keylog_callback_nid_postfix(context, callback);
    Require(std::memcmp(&context->keylogCallback, &callback, sizeof(callback)) == 0);
    SSL_CTX_set_keylog_callback_nid_postfix(context, nullptr);
    Require(context->keylogCallback == nullptr);
    free_nid_postfix(context);
}

}

int main() {
    InitializeHeap();
    for (const LibreSslMethod* method : ParentMethods()) {
        TestParentCiphersuites(method);
        TestParentKeylog(method);
        TestParentAdd1ChainCert(method);
    }
    TestLibreSsl3Context(TLS_method_nid_postfix());
    TestLibreSsl3Context(nullptr);
    std::puts("LibreSSL3 parent context setter tests passed");
}
