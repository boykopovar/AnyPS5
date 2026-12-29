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
#include <initializer_list>
#include <limits>
#include <source_location>

namespace {

constexpr std::size_t HeaderBytes = 16;
constexpr std::size_t TailBytes = 128;

std::size_t BlockSize(const void* block) {
    std::size_t bytes = 0;
    std::memcpy(&bytes, static_cast<const unsigned char*>(block) - HeaderBytes, sizeof(bytes));
    return bytes;
}

void* APS5_VABI Allocate(std::size_t bytes) {
    auto* block = static_cast<unsigned char*>(std::calloc(1, HeaderBytes + bytes + TailBytes));
    if (!block) return nullptr;
    std::memcpy(block, &bytes, sizeof(bytes));
    return block + HeaderBytes;
}

void APS5_VABI Release(void* block) {
    if (block) std::free(static_cast<unsigned char*>(block) - HeaderBytes);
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
    std::fprintf(stderr, "LibreSSL3 parent client random check failed at line %u\n", location.line());
    std::abort();
}

void TestParentConnection() {
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    Require(context != nullptr);
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr && ssl->s3 != nullptr && BlockSize(ssl) == sizeof(LibreSslSsl));
    const auto* ssl3 = reinterpret_cast<const LibreSsl3Ssl*>(ssl);
    std::array<unsigned char, 48> out;
    out.fill(0xEE);
    Require(SSL_get_client_random_nid_postfix(ssl3, out.data(), 32) == 32);
    Require(std::all_of(out.begin(), out.begin() + 32, [](unsigned char byte) { return byte == 0; }));

    auto* state = static_cast<unsigned char*>(ssl->s3);
    for (std::size_t index = 0; index < SslLayout::Ssl3InternalPointer; ++index)
        state[index] = static_cast<unsigned char>(index * 5 + 1);
    const std::size_t limits[] = {0, 1, 16, 31, 32, 33, std::numeric_limits<std::size_t>::max()};
    for (int handshakeState : {SslLayout::StateBefore | SslLayout::StateConnect, SslLayout::StateConnectHelloA, SslLayout::StateOk}) {
        ssl->internal->state = handshakeState;
        for (std::size_t limit : limits) {
            out.fill(0xEE);
            const std::size_t copied = std::min<std::size_t>(limit, 32);
            Require(SSL_get_client_random_nid_postfix(ssl3, nullptr, limit) == 32);
            Require(SSL_get_client_random_nid_postfix(ssl3, out.data(), limit) == copied);
            for (std::size_t index = 0; index < out.size(); ++index)
                Require(out[index] == (index < copied ? state[SslLayout::Ssl3ClientRandom + index] : 0xEE));
        }
    }
    Require(TailUntouched(ssl));
    SSL_free_nid_postfix(ssl);
    SSL_CTX_free_nid_postfix(context);
}

void TestLibreSsl3Connection(const LibreSsl3SslMethod* method) {
    auto* ssl = static_cast<LibreSsl3Ssl*>(calloc_nid_postfix(1, sizeof(LibreSsl3Ssl)));
    auto* state = static_cast<LibreSsl3Ssl3State*>(calloc_nid_postfix(1, sizeof(LibreSsl3Ssl3State)));
    Require(ssl != nullptr && state != nullptr);
    ssl->method = method;
    ssl->s3 = state;
    for (std::size_t index = 0; index < sizeof(state->clientRandom); ++index)
        state->clientRandom[index] = static_cast<unsigned char>(0x80 + index);
    std::array<unsigned char, 32> out{};
    Require(SSL_get_client_random_nid_postfix(ssl, out.data(), out.size()) == 32);
    Require(std::memcmp(out.data(), state->clientRandom, out.size()) == 0);
    free_nid_postfix(state);
    free_nid_postfix(ssl);
}

}

int main() {
    InitializeHeap();
    TestParentConnection();
    TestLibreSsl3Connection(TLS_method_nid_postfix());
    TestLibreSsl3Connection(nullptr);
    std::puts("LibreSSL3 parent client random tests passed");
}
