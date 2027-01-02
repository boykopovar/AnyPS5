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
    std::fprintf(stderr, "LibreSSL3 parent connection setter check failed at line %u\n", location.line());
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

template<typename T>
T InternalField(const LibreSslSsl* ssl, std::size_t offset) {
    return SslLayout::Read<T>(ssl->internal, offset);
}

void APS5_VABI InfoLine(const LibreSsl3Ssl*, int, int) {}

constexpr std::uint8_t TwoProtocols[] = {2, 'h', '2', 8, 'h', 't', 't', 'p', '/', '1', '.', '1'};
constexpr std::uint8_t OneProtocol[] = {8, 'h', 't', 't', 'p', '/', '1', '.', '1'};
constexpr std::uint8_t UnprefixedName[] = {'h', '2'};
constexpr std::uint8_t EmptyName[] = {0};
constexpr std::uint8_t TruncatedName[] = {2, 'h', '2', 9, 'h', 't', 't', 'p'};

void TestParentAlpnProtocols() {
    const long baseline = liveBlocks;
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr);
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr && BlockSize(ssl) == sizeof(LibreSslSsl));
    auto* ssl3 = reinterpret_cast<LibreSsl3Ssl*>(ssl);
    Require(InternalField<void*>(ssl, SslLayout::InternalAlpnList) == nullptr);

    Require(SSL_set_alpn_protos_nid_postfix(ssl3, TwoProtocols, sizeof(TwoProtocols)) == 0);
    const auto* list = InternalField<const std::uint8_t*>(ssl, SslLayout::InternalAlpnList);
    Require(list != nullptr && list != TwoProtocols && std::memcmp(list, TwoProtocols, sizeof(TwoProtocols)) == 0);
    Require(InternalField<unsigned int>(ssl, SslLayout::InternalAlpnListLength) == sizeof(TwoProtocols));
    Require(TailUntouched(ssl));
    const long withList = liveBlocks;

    Require(SSL_set_alpn_protos_nid_postfix(ssl3, OneProtocol, sizeof(OneProtocol)) == 0);
    list = InternalField<const std::uint8_t*>(ssl, SslLayout::InternalAlpnList);
    Require(list != nullptr && std::memcmp(list, OneProtocol, sizeof(OneProtocol)) == 0);
    Require(InternalField<unsigned int>(ssl, SslLayout::InternalAlpnListLength) == sizeof(OneProtocol));
    Require(liveBlocks == withList && TailUntouched(ssl));

    SSL_set_connect_state_nid_postfix(ssl);
    RequireUnmodelled([&] { SSL_do_handshake_nid_postfix(ssl); }, "an ALPN protocol list is set");

    Require(SSL_set_alpn_protos_nid_postfix(ssl3, nullptr, 0) == 0);
    Require(InternalField<void*>(ssl, SslLayout::InternalAlpnList) == nullptr);
    Require(InternalField<unsigned int>(ssl, SslLayout::InternalAlpnListLength) == 0);
    Require(liveBlocks == withList - 1 && TailUntouched(ssl));

    Require(SSL_set_alpn_protos_nid_postfix(ssl3, TwoProtocols, sizeof(TwoProtocols)) == 0);
    SSL_free_nid_postfix(ssl);
    SSL_CTX_free_nid_postfix(context);
    Require(liveBlocks == baseline);
}

template<typename TLength>
void RequireContextAlpnRules(LibreSsl3SslCtx* context, std::uint8_t* const& list, const TLength& length) {
    Require(SSL_CTX_set_alpn_protos_nid_disambig1_nid_postfix(context, TwoProtocols, sizeof(TwoProtocols)) == 0);
    const auto* const stored = list;
    Require(stored != nullptr && stored != TwoProtocols);
    Require(SSL_CTX_set_alpn_protos_nid_disambig1_nid_postfix(context, UnprefixedName, sizeof(UnprefixedName)) == 1);
    Require(SSL_CTX_set_alpn_protos_nid_disambig1_nid_postfix(context, EmptyName, sizeof(EmptyName)) == 1);
    Require(SSL_CTX_set_alpn_protos_nid_disambig1_nid_postfix(context, TruncatedName, sizeof(TruncatedName)) == 1);
    Require(list == stored && length == sizeof(TwoProtocols) && std::memcmp(list, TwoProtocols, sizeof(TwoProtocols)) == 0);
    Require(SSL_CTX_set_alpn_protos_nid_disambig1_nid_postfix(context, nullptr, sizeof(TwoProtocols)) == 0);
    Require(list == nullptr && length == 0);
    Require(SSL_CTX_set_alpn_protos_nid_disambig1_nid_postfix(context, OneProtocol, sizeof(OneProtocol)) == 0);
    Require(list != nullptr && length == sizeof(OneProtocol) && std::memcmp(list, OneProtocol, sizeof(OneProtocol)) == 0);
    Require(SSL_CTX_set_alpn_protos_nid_disambig1_nid_postfix(context, OneProtocol, 0) == 0);
    Require(list == nullptr && length == 0);
}

void TestContextAlpnProtocols() {
    const long baseline = liveBlocks;
    for (const LibreSslMethod* method : {TLS_client_method_nid_postfix(), SSLv23_server_method_nid_postfix(),
                                         DTLSv1_client_method_nid_postfix(), DTLSv1_server_method_nid_postfix()}) {
        LibreSslCtx* context = SSL_CTX_new_nid_postfix(method);
        Require(context != nullptr);
        RequireContextAlpnRules(reinterpret_cast<LibreSsl3SslCtx*>(context), context->internal->alpnClientProtoList,
                                context->internal->alpnClientProtoListLen);
        Require(TailUntouched(context) && TailUntouched(context->internal));
        SSL_CTX_free_nid_postfix(context);
    }
    auto* context = static_cast<LibreSsl3SslCtx*>(calloc_nid_postfix(1, sizeof(LibreSsl3SslCtx)));
    Require(context != nullptr);
    context->method = TLS_method_nid_postfix();
    RequireContextAlpnRules(context, context->alpnClientProtoList, context->alpnClientProtoListLength);
    free_nid_postfix(context);
    Require(liveBlocks == baseline);
}

void TestParentInfoCallback() {
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr);
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr && ssl->internal->infoCallback == nullptr);
    auto* ssl3 = reinterpret_cast<LibreSsl3Ssl*>(ssl);
    SSL_set_info_callback_nid_postfix(ssl3, InfoLine);
    Require(ssl->internal->infoCallback == reinterpret_cast<void*>(&InfoLine));
    Require(TailUntouched(ssl));
    SSL_set_info_callback_nid_postfix(ssl3, nullptr);
    Require(ssl->internal->infoCallback == nullptr);
    SSL_free_nid_postfix(ssl);
    SSL_CTX_free_nid_postfix(context);
}

void TestParentQuic() {
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr);
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr);
    LibreSsl::Bio* bio = BIO_new_nid_postfix(BIO_s_mem_nid_postfix());
    Require(bio != nullptr);
    SSL_set_bio_nid_postfix(ssl, bio, bio);
    Require(ssl->rbio == bio);
    Require(SSL_is_quic_nid_postfix(reinterpret_cast<const LibreSsl3Ssl*>(ssl)) == 0);
    SSL_free_nid_postfix(ssl);
    SSL_CTX_free_nid_postfix(context);
}

void TestLibreSsl3Connection(const LibreSsl3SslMethod* method) {
    auto* ssl = static_cast<LibreSsl3Ssl*>(calloc_nid_postfix(1, sizeof(LibreSsl3Ssl)));
    Require(ssl != nullptr);
    ssl->method = method;
    Require(SSL_set_alpn_protos_nid_postfix(ssl, OneProtocol, sizeof(OneProtocol)) == 0);
    Require(ssl->alpnClientProtoList != nullptr && ssl->alpnClientProtoListLength == sizeof(OneProtocol));
    Require(std::memcmp(ssl->alpnClientProtoList, OneProtocol, sizeof(OneProtocol)) == 0);
    SSL_set_info_callback_nid_postfix(ssl, InfoLine);
    Require(ssl->infoCallback == reinterpret_cast<void*>(&InfoLine));
    Require(SSL_is_quic_nid_postfix(ssl) == 0);
    const int quicMethod = 0;
    ssl->quicMethod = &quicMethod;
    Require(SSL_is_quic_nid_postfix(ssl) == 1);
    Require(SSL_set_alpn_protos_nid_postfix(ssl, nullptr, 0) == 0);
    Require(ssl->alpnClientProtoList == nullptr && ssl->alpnClientProtoListLength == 0);
    free_nid_postfix(ssl);
}

}

int main() {
    InitializeHeap();
    TestParentAlpnProtocols();
    TestContextAlpnProtocols();
    TestParentInfoCallback();
    TestParentQuic();
    TestLibreSsl3Connection(TLS_method_nid_postfix());
    TestLibreSsl3Connection(nullptr);
    std::puts("LibreSSL3 parent connection setter tests passed");
}
