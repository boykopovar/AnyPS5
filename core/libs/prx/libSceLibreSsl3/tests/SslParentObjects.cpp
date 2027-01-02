#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/SslInternal.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <stdexcept>
#include <string>

namespace {

constexpr std::size_t HeaderBytes = 16;
constexpr std::size_t TailBytes = 128;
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

bool TailUntouched(const void* block) {
    const auto* end = static_cast<const unsigned char*>(block) + BlockSize(block);
    return std::all_of(end, end + TailBytes, [](unsigned char byte) { return byte == 0; });
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 parent object check failed at line %u\n", location.line());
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

bool Bounds(const LibreSslCtx* context, std::uint16_t low, std::uint16_t high) {
    return context->internal->minVersion == low && context->internal->maxVersion == high;
}

bool Untouched(const LibreSslCtx* context) {
    return TailUntouched(context) && TailUntouched(context->internal);
}

void TestParentClientBounds() {
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr && BlockSize(context) == sizeof(LibreSslCtx));
    auto* context3 = reinterpret_cast<LibreSsl3SslCtx*>(context);
    Require(Bounds(context, 0x0301, 0x0303));

    Require(SSL_CTX_set_min_proto_version_nid_postfix(context3, 0x0303) == 1);
    Require(Bounds(context, 0x0303, 0x0303) && Untouched(context));
    Require(SSL_CTX_set_max_proto_version_nid_postfix(context3, 0x0304) == 1);
    Require(Bounds(context, 0x0303, 0x0303));
    Require(SSL_CTX_set_min_proto_version_nid_postfix(context3, 0x0304) == 0);
    Require(SSL_CTX_set_max_proto_version_nid_postfix(context3, 0x0302) == 0);
    Require(Bounds(context, 0x0303, 0x0303));
    Require(SSL_CTX_set_min_proto_version_nid_postfix(context3, 0) == 1);
    Require(Bounds(context, 0x0301, 0x0303));
    Require(SSL_CTX_set_max_proto_version_nid_postfix(context3, 0x0302) == 1);
    Require(Bounds(context, 0x0301, 0x0302) && Untouched(context));

    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr);
    Require(SslLayout::Read<std::uint16_t>(ssl->internal, SslLayout::InternalMinVersion) == 0x0301);
    Require(SslLayout::Read<std::uint16_t>(ssl->internal, SslLayout::InternalMaxVersion) == 0x0302);
    SSL_set_connect_state_nid_postfix(ssl);
    RequireUnmodelled([&] { SSL_do_handshake_nid_postfix(ssl); }, "TLS 1.2 is disabled");
    SSL_free_nid_postfix(ssl);

    Require(SSL_CTX_set_max_proto_version_nid_postfix(context3, 0) == 1);
    Require(Bounds(context, 0x0301, 0x0303) && Untouched(context));
    SSL_CTX_free_nid_postfix(context);
}

void TestParentServerAndDatagramBounds() {
    LibreSslCtx* server = SSL_CTX_new_nid_postfix(SSLv23_server_method_nid_postfix());
    Require(server != nullptr);
    Require(SSL_CTX_set_min_proto_version_nid_postfix(reinterpret_cast<LibreSsl3SslCtx*>(server), 0x0302) == 1);
    Require(Bounds(server, 0x0302, 0x0303) && Untouched(server));
    SSL_CTX_free_nid_postfix(server);

    for (const LibreSslMethod* method : {DTLSv1_client_method_nid_postfix(), DTLSv1_server_method_nid_postfix()}) {
        LibreSslCtx* datagram = SSL_CTX_new_nid_postfix(method);
        Require(datagram != nullptr);
        auto* datagram3 = reinterpret_cast<LibreSsl3SslCtx*>(datagram);
        Require(Bounds(datagram, 0xFEFF, 0xFEFF));
        Require(SSL_CTX_set_min_proto_version_nid_postfix(datagram3, 0xFEFD) == 0);
        Require(SSL_CTX_set_min_proto_version_nid_postfix(datagram3, 0x0303) == 0);
        Require(SSL_CTX_set_max_proto_version_nid_postfix(datagram3, 0x0302) == 0);
        Require(Bounds(datagram, 0xFEFF, 0xFEFF) && Untouched(datagram));
        Require(SSL_CTX_set_max_proto_version_nid_postfix(datagram3, 0xFEFD) == 1);
        Require(Bounds(datagram, 0xFEFF, 0xFEFF));
        Require(SSL_CTX_set_min_proto_version_nid_postfix(datagram3, 0xFEFF) == 1);
        Require(SSL_CTX_set_max_proto_version_nid_postfix(datagram3, 0xFEFF) == 1);
        Require(SSL_CTX_set_min_proto_version_nid_postfix(datagram3, 0) == 1);
        Require(Bounds(datagram, 0xFEFF, 0xFEFF) && Untouched(datagram));
        SSL_CTX_free_nid_postfix(datagram);
    }
}

void TestParentQuicTransportParameters() {
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr);
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr && BlockSize(ssl) == sizeof(LibreSslSsl));
    auto* ssl3 = reinterpret_cast<LibreSsl3Ssl*>(ssl);
    const long baseline = liveBlocks;
    const std::uint8_t parameters[] = {1, 2, 3, 4};
    RequireUnmodelled([&] { SSL_set_quic_transport_params_nid_postfix(ssl3, parameters, sizeof(parameters)); },
                      "SSL_set_quic_transport_params on a libSceLibreSsl connection");
    RequireUnmodelled([&] { SSL_set_quic_transport_params_nid_postfix(ssl3, nullptr, 0); },
                      "SSL_set_quic_transport_params on a libSceLibreSsl connection");
    Require(liveBlocks == baseline && TailUntouched(ssl));
    SSL_free_nid_postfix(ssl);
    SSL_CTX_free_nid_postfix(context);
}

void TestLibreSsl3Connection(const LibreSsl3SslMethod* method) {
    auto* ssl = static_cast<LibreSsl3Ssl*>(calloc_nid_postfix(1, sizeof(LibreSsl3Ssl)));
    Require(ssl != nullptr);
    ssl->method = method;
    const std::uint8_t parameters[] = {5, 6, 7};
    Require(SSL_set_quic_transport_params_nid_postfix(ssl, parameters, sizeof(parameters)) == 1);
    Require(ssl->quicTransportParams != nullptr && ssl->quicTransportParamsLength == sizeof(parameters));
    Require(std::memcmp(ssl->quicTransportParams, parameters, sizeof(parameters)) == 0);
    free_nid_postfix(ssl->quicTransportParams);
    free_nid_postfix(ssl);
}

void TestLibreSsl3Context() {
    auto* context = static_cast<LibreSsl3SslCtx*>(calloc_nid_postfix(1, sizeof(LibreSsl3SslCtx)));
    Require(context != nullptr);
    context->method = TLS_method_nid_postfix();
    context->minTlsVersion = 0x0301;
    context->maxTlsVersion = 0x0304;
    Require(SSL_CTX_set_min_proto_version_nid_postfix(context, 0x0303) == 1);
    Require(context->minTlsVersion == 0x0303 && context->minProtoVersion == 0x0303 && context->maxTlsVersion == 0x0304);
    Require(SSL_CTX_set_max_proto_version_nid_postfix(context, 0x0304) == 1);
    Require(context->maxTlsVersion == 0x0304 && context->maxProtoVersion == 0x0304);
    free_nid_postfix(context);
}

}

int main() {
    InitializeHeap();
    TestParentClientBounds();
    TestParentServerAndDatagramBounds();
    TestParentQuicTransportParameters();
    TestLibreSsl3Connection(TLS_method_nid_postfix());
    TestLibreSsl3Connection(nullptr);
    TestLibreSsl3Context();
    std::puts("LibreSSL3 parent object tests passed");
}
