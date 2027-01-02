#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "failed: %s\n", message);
    std::abort();
}

int Receive(LibreSsl::Bio* bio, char* output) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    for (;;) {
        const int result = bio->method->read(bio, output, 1);
        if (result >= 0) return result;
        Require((bio->flags & 0xf) == 0x9, "a nonblocking read advertises retry-read");
        Require(std::chrono::steady_clock::now() < deadline, "loopback datagram arrives before the deadline");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void SslSocketBio(int descriptor) {
    LibreSslCtx* context = SSL_CTX_new_nid_postfix(TLS_client_method_nid_postfix());
    LibreSslSsl* ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr && SSL_set_fd_nid_postfix(ssl, descriptor) == 1, "SSL_set_fd takes the socket");
    auto* bio = static_cast<LibreSsl::Bio*>(SSL_get_rbio_nid_postfix(ssl));
    char output = 0;
    Require(bio->method->read(bio, &output, 1) == -1 && bio->flags == 0x9, "an empty SSL_set_fd socket advertises retry-read");
    Require(BIO_write_nid_postfix(bio, "w", 1) == 1 && bio->flags == 0, "BIO_write sends through the SSL_set_fd socket");
    Require(Receive(bio, &output) == 1 && output == 'w', "the SSL_set_fd socket receives the written byte");
    Require(BIO_puts_nid_postfix(bio, "p") == 1, "BIO_puts sends through the SSL_set_fd socket");
    Require(Receive(bio, &output) == 1 && output == 'p', "the SSL_set_fd socket receives the string");
    SSL_free_nid_postfix(ssl);

    ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr && SSL_set_fd_nid_postfix(ssl, descriptor) == 1, "SSL_free leaves the socket open");
    bio = static_cast<LibreSsl::Bio*>(SSL_get_rbio_nid_postfix(ssl));
    Require(BIO_write_nid_postfix(bio, "o", 1) == 1 && Receive(bio, &output) == 1 && output == 'o', "the socket still works after SSL_free");
    SSL_free_nid_postfix(ssl);

    const int owned = sceNetSocket("ssl-owned", 2, 2, 0);
    Require(owned >= 0, "create the owned socket");
    ssl = SSL_new_nid_postfix(context);
    Require(ssl != nullptr && SSL_set_fd_nid_postfix(ssl, owned) == 1, "SSL_set_fd takes the owned socket");
    bio = static_cast<LibreSsl::Bio*>(SSL_get_rbio_nid_postfix(ssl));
    Require(BIO_ctrl_nid_postfix(bio, 9, 1, nullptr) == 1, "set the close flag");
    SSL_free_nid_postfix(ssl);
    Require(sceNetSocketClose(owned) != 0, "SSL_free closed the socket its BIO owned");
    SSL_CTX_free_nid_postfix(context);
}

void NegativeDescriptor(int descriptor) {
    auto* bio = BIO_new_socket_nid_postfix(descriptor, 0);
    Require(bio != nullptr, "create borrowed socket BIO");
    char output = 0;
    bio->flags = 0x4000;
    Require(bio->method->read(bio, &output, 1) == -1 && bio->flags == 0x4009 && *sceNetErrnoLoc() == 35, "an empty socket leaves retry-read and guest EAGAIN");
    int invalid = -1;
    Require(BIO_ctrl_nid_postfix(bio, 104, 0, &invalid) == 1 && bio->flags == 0x4009, "replacing a borrowed descriptor keeps the BIO flags");
    Require(bio->method->read(bio, &output, 1) == -1 && *sceNetErrnoLoc() == 9, "reading a negative descriptor sets guest EBADF");
    Require(bio->flags == 0x4000, "reading a negative descriptor clears only the retry flags");
    *sceNetErrnoLoc() = 35;
    bio->flags |= 0xa;
    Require(bio->method->write(bio, "x", 1) == -1 && *sceNetErrnoLoc() == 9, "writing a negative descriptor sets guest EBADF");
    Require(bio->flags == 0x4000, "writing a negative descriptor clears only the retry flags");
    *sceNetErrnoLoc() = 35;
    bio->flags |= 0xa;
    Require(BIO_puts_nid_postfix(bio, "x") == -1 && *sceNetErrnoLoc() == 9 && bio->flags == 0x4000, "BIO_puts on a negative descriptor clears the retry state");
    Require(BIO_free_nid_postfix(bio) == 1, "free the BIO with a negative descriptor");
}

} // namespace

int main() {
    std::array<void*, 10> heap{};
    ApplicationHeapRegister_nid_no_patch(heap.data());
    const int descriptor = sceNetSocket("bio-retry", 2, 2, 0);
    Require(descriptor >= 0, "create UDP socket");
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(descriptor, address.data(), address.size()) == 0, "bind loopback");
    std::uint32_t addressLength = address.size();
    Require(sceNetGetsockname(descriptor, address.data(), &addressLength) == 0, "read bound port");
    Require(sceNetConnect(descriptor, address.data(), addressLength) == 0, "connect loopback socket to itself");
    const int enabled = 1;
    Require(sceNetSetsockopt(descriptor, 0xffff, 0x1200, &enabled, sizeof(enabled)) == 0, "enable nonblocking I/O");
    auto* bio = BIO_new_socket_nid_postfix(descriptor, 0);
    Require(bio != nullptr, "create socket BIO");
    char output = 0;
    bio->flags = 0x400a;
    Require(bio->method->read(bio, &output, 1) == -1 && *sceNetErrnoLoc() == 35, "empty socket returns guest EAGAIN");
    Require(bio->flags == 0x4009, "read retry replaces write retry and preserves unrelated flags");
    Require(bio->method->write(bio, "x", 1) == 1 && bio->flags == 0x4000, "successful write clears read retry");
    bio->flags |= 0xa;
    Require(Receive(bio, &output) == 1 && output == 'x' && bio->flags == 0x4000, "successful read clears write retry");
    Require(bio->method->write(bio, "", 0) == 0, "send empty datagram");
    *sceNetErrnoLoc() = 35;
    bio->flags |= 0xa;
    Require(Receive(bio, &output) == 0 && bio->flags == 0x4000, "zero-byte receive ignores stale EAGAIN");
    SslSocketBio(descriptor);
    NegativeDescriptor(descriptor);
    Require(sceNetSocketClose(descriptor) == 0, "close underlying descriptor");
    bio->flags |= 0x9;
    Require(bio->method->write(bio, "x", 1) == -1 && bio->flags == 0x4000, "terminal write failure clears retry");
    bio->flags |= 0xa;
    Require(bio->method->read(bio, &output, 1) == -1 && bio->flags == 0x4000, "terminal read failure clears retry");
    Require(BIO_free_nid_postfix(bio) == 1, "free borrowed socket BIO");
}
