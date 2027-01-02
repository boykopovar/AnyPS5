#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include "prx/libSceNet/libSceNet.hpp"

static void Require(bool condition, std::source_location where = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "check failed at line %u, sceNet errno %d\n", where.line(), *sceNetErrnoLoc());
        std::abort();
    }
}

static bool Failed(int result, int error) {
    return result == static_cast<int>(0x80410100u | static_cast<unsigned>(error)) && *sceNetErrnoLoc() == error;
}

static bool Untouched(const std::array<std::uint8_t, 0x140>& buffer) {
    for (const auto byte : buffer) {
        if (byte != 0xcc) return false;
    }
    return true;
}

#ifdef __linux__
static std::int32_t ReceiveQueueLength(int socket) {
    std::array<std::uint8_t, 0xa0> buffer{};
    Require(sceNetGetSockInfo(socket, buffer.data(), 1, 0) == 1);
    std::int32_t length = 0;
    std::memcpy(&length, buffer.data() + 0x2c, sizeof(length));
    return length;
}

static void CheckDatagramQueue() {
    const int receiver = sceNetSocket("sockinfo-udp-queue", 2, 2, 0);
    const int sender = sceNetSocket("sockinfo-udp-sender", 2, 2, 0);
    Require(receiver >= 0 && sender >= 0);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(sceNetBind_nid_postfix(receiver, address.data(), address.size()) == 0);
    Require(sceNetBind_nid_postfix(sender, address.data(), address.size()) == 0);
    std::uint32_t addressSize = address.size();
    Require(sceNetGetsockname(receiver, address.data(), &addressSize) == 0);

    const int epoll = sceNetEpollCreate("sockinfo-udp-ready", 0);
    NetEpollEvent event{};
    event.events = 1;
    Require(epoll >= 0 && sceNetEpollControl(epoll, 1, receiver, &event) == 0);
    Require(ReceiveQueueLength(receiver) == 0);
    const char payload[] = "udp bytes";
    Require(sceNetSendto(sender, payload, 0, 0, address.data(), addressSize) == 0);
    Require(sceNetSendto(sender, payload, sizeof(payload), 0, address.data(), addressSize) == sizeof(payload));
    Require(sceNetEpollWait(epoll, &event, 1, 1000000) == 1);
    Require(ReceiveQueueLength(receiver) >= 16);
    char received[sizeof(payload)]{};
    Require(sceNetRecv(receiver, received, sizeof(received), 0x80) == 0);
    Require(sceNetEpollWait(epoll, &event, 1, 1000000) == 1);
    Require(ReceiveQueueLength(receiver) == 16 + sizeof(payload));
    Require(sceNetRecv(receiver, received, sizeof(received), 0x80) == sizeof(payload));
    Require(std::memcmp(received, payload, sizeof(payload)) == 0);
    Require(ReceiveQueueLength(receiver) == 0);

    Require(sceNetGetsockname(sender, address.data(), &addressSize) == 0);
    Require(sceNetConnect(receiver, address.data(), addressSize) == 0);
    Require(sceNetShutdown(receiver, 0) == 0);
    Require(ReceiveQueueLength(receiver) == 0);
    Require(sceNetEpollDestroy(epoll) == 0);
    Require(sceNetSocketClose(sender) == 0 && sceNetSocketClose(receiver) == 0);
}
#endif

int main() {
    Require(sceNetInit_nid_postfix() == 0);
    const int datagram = sceNetSocket("sockinfo-zero-count", 2, 2, 0);
    const int stream = sceNetSocket("sockinfo-zero-count-stream", 2, 1, 0);
    Require(datagram >= 0 && stream >= 0);
    std::array<std::uint8_t, 0x140> buffer;
    buffer.fill(0xcc);
    for (const int socket : {datagram, stream}) {
        Require(sceNetGetSockInfo(socket, buffer.data(), 0, 0) == 0);
        Require(Untouched(buffer));
    }
    Require(sceNetGetSockInfo(datagram, buffer.data(), 1, 0) == 1);
    Require(sceNetSocketClose(stream) == 0);
    buffer.fill(0xcc);
    Require(Failed(sceNetGetSockInfo(stream, buffer.data(), 0, 0), 9));
    Require(Untouched(buffer));
    Require(Failed(sceNetGetSockInfo(datagram, buffer.data(), 0, 1), 22));
    Require(Failed(sceNetGetSockInfo(-1, buffer.data(), 0, 0), 22));
    Require(Untouched(buffer));
    Require(sceNetSocketClose(datagram) == 0);
#ifdef __linux__
    CheckDatagramQueue();
#endif
}
