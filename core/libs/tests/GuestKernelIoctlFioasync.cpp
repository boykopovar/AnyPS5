#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>

static constexpr int GetFlags = 3;
static constexpr int Stream = 1;
static constexpr int Datagram = 2;
static constexpr int AsyncFlag = 0x40;
static constexpr std::uint64_t AsyncRequest = 0x8004667d;
static constexpr int GuestEfault = 14;

static void Require(bool condition, const char* kind, const char* check) {
    if (condition) return;
    std::fprintf(stderr, "%s: %s (errno %d)\n", kind, check, *__error_nid_postfix());
    std::abort();
}

static void CheckAsync(int descriptor, const char* kind) {
    Require((fcntl_nid_postfix(descriptor, GetFlags) & AsyncFlag) == 0, kind, "O_ASYNC starts clear");
    int on = 1;
    Require(ioctl_nid_postfix(descriptor, AsyncRequest, &on) == 0, kind, "FIOASYNC set returns 0");
    Require((fcntl_nid_postfix(descriptor, GetFlags) & AsyncFlag) != 0, kind, "O_ASYNC follows set");
    int off = 0;
    Require(_ioctl_nid_postfix(descriptor, AsyncRequest, &off) == 0, kind, "FIOASYNC clear returns 0");
    Require((fcntl_nid_postfix(descriptor, GetFlags) & AsyncFlag) == 0, kind, "O_ASYNC follows clear");
    Require(ioctl_nid_postfix(descriptor, AsyncRequest, &off) == 0, kind, "FIOASYNC clear unset returns 0");
    Require((fcntl_nid_postfix(descriptor, GetFlags) & AsyncFlag) == 0, kind, "O_ASYNC stays clear");
    Require(ioctl_nid_postfix(descriptor, AsyncRequest, nullptr) == -1 && *__error_nid_postfix() == GuestEfault,
        kind, "FIOASYNC with a null flag fails with EFAULT");
}

static void CheckPipes() {
    int descriptors[2] = {-1, -1};
    Require(pipe_nid_postfix(descriptors) == 0, "pipe", "creation succeeds");
    CheckAsync(descriptors[0], "pipe read end");
    CheckAsync(descriptors[1], "pipe write end");
    for (const int descriptor : descriptors) Require(close_nid_postfix(descriptor) == 0, "pipe", "close succeeds");
}

static void CheckSockets() {
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    const int listener = socket_nid_postfix(2, Stream, 0);
    Require(listener >= 0, "stream listener", "creation succeeds");
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0, "stream listener", "bind succeeds");
    Require(listen_nid_postfix(listener, 4) == 0, "stream listener", "listen succeeds");
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0, "stream listener", "getsockname succeeds");
    const int client = socket_nid_postfix(2, Stream, 0);
    Require(client >= 0, "stream client", "creation succeeds");
    Require(connect_nid_postfix(client, address.data(), address.size()) == 0, "stream client", "connect succeeds");
    const int accepted = accept_nid_postfix(listener, nullptr, nullptr);
    Require(accepted >= 0, "stream listener", "accept succeeds");
    CheckAsync(client, "connected stream socket");
    CheckAsync(accepted, "accepted stream socket");
    const int datagram = socket_nid_postfix(2, Datagram, 0);
    Require(datagram >= 0, "datagram socket", "creation succeeds");
    CheckAsync(datagram, "datagram socket");
    for (const int descriptor : {listener, client, accepted, datagram})
        Require(close_nid_postfix(descriptor) == 0, "socket", "close succeeds");
}

int main() {
    CheckPipes();
    CheckSockets();
    return 0;
}
