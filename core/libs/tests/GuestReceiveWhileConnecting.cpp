#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <vector>
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"

#define Require(condition) RequireAt((condition), __LINE__)

static bool g_net = false;

static void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d with %s sockets, errno %d\n", line, g_net ? "libSceNet" : "libkernel", *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

static constexpr int SocketLevel = 0xffff;
static constexpr int NonBlockingOption = 0x1200;
static constexpr int ReceiveTimeoutOption = 0x1006;
static constexpr int ErrorOption = 0x1007;
static constexpr int DontWait = 0x80;
static constexpr int Peek = 0x2;
static constexpr int WouldBlock = 35;
static constexpr int NotConnected = 57;
static constexpr int ConnectionRefused = 61;

using Address = std::array<unsigned char, 16>;

static int Open() {
    const int descriptor = g_net ? sceNetSocket("receive", 2, 1, 0) : socket_nid_postfix(2, 1, 0);
    Require(descriptor >= 0);
    return descriptor;
}

static void Close(int descriptor) {
    Require((g_net ? sceNetSocketClose(descriptor) : close_nid_postfix(descriptor)) == 0);
}

static void SetNonBlocking(int descriptor, int enabled) {
    Require(setsockopt_nid_postfix(descriptor, SocketLevel, NonBlockingOption, &enabled, sizeof(enabled)) == 0);
}

static int LastError() {
    return g_net ? *sceNetErrnoLoc() : *__error_nid_postfix();
}

static std::int64_t Receive(int descriptor, int flags) {
    char byte = 0;
    return g_net ? sceNetRecv(descriptor, &byte, 1, flags) : recv_nid_postfix(descriptor, &byte, 1, flags);
}

static std::int64_t ReceiveFrom(int descriptor) {
    char byte = 0;
    return g_net ? sceNetRecvfrom(descriptor, &byte, 1, 0, nullptr, nullptr) : recvfrom_nid_postfix(descriptor, &byte, 1, 0, nullptr, nullptr);
}

static std::int64_t ReceiveMessage(int descriptor) {
    char byte = 0;
    NetIovec vector{};
    vector.base = &byte;
    vector.length = 1;
    NetMsghdr message{};
    message.iov = &vector;
    message.iov_length = 1;
    return g_net ? sceNetRecvmsg(descriptor, &message, 0) : recvmsg_nid_postfix(descriptor, reinterpret_cast<GuestMsghdr*>(&message), 0);
}

static bool ReceiveFails(int descriptor, int flags, int error) {
    return Receive(descriptor, flags) < 0 && LastError() == error;
}

static Address Bind(int descriptor) {
    Address address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(descriptor, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(descriptor, address.data(), &size) == 0);
    return address;
}

static int StartConnect(const Address& address) {
    const int descriptor = Open();
    SetNonBlocking(descriptor, 1);
    connect_nid_postfix(descriptor, address.data(), address.size());
    return descriptor;
}

static bool ConnectEnds(int descriptor, int milliseconds) {
    GuestPollDescriptor entry{descriptor, 4, 0};
    return poll_nid_postfix(&entry, 1, milliseconds) == 1;
}

static int StartRefused() {
    const int unused = Open();
    const auto address = Bind(unused);
    Close(unused);
    const int descriptor = StartConnect(address);
    Require(ConnectEnds(descriptor, 5000));
    return descriptor;
}

static void CheckUnconnected() {
    const int socket = Open();
    Require(ReceiveFails(socket, 0, NotConnected));
    Require(ReceiveFails(socket, DontWait, NotConnected));
    Require(ReceiveFrom(socket) < 0 && LastError() == NotConnected);
    Require(ReceiveMessage(socket) < 0 && LastError() == NotConnected);
    Close(socket);
}

static void CheckRefused() {
    int socket = StartRefused();
#ifdef _WIN32
    Require((g_net ? sceNetSend(socket, "x", 1, 0) : send_nid_postfix(socket, "x", 1, 0)) < 0);
    Require(ReceiveFails(socket, Peek, ConnectionRefused));
    Require(ReceiveFails(socket, Peek | DontWait, ConnectionRefused));
#endif
    Require(ReceiveFails(socket, 0, ConnectionRefused));
#ifdef _WIN32
    Require(Receive(socket, 0) == 0 && Receive(socket, DontWait) == 0);
#endif
    int error = -1;
    std::uint32_t size = sizeof(error);
    Require(getsockopt_nid_postfix(socket, SocketLevel, ErrorOption, &error, &size) == 0 && error == 0);
    Close(socket);

    socket = StartRefused();
    Require(getsockopt_nid_postfix(socket, SocketLevel, ErrorOption, &error, &size) == 0 && error == ConnectionRefused);
#ifdef _WIN32
    Require(Receive(socket, DontWait) == 0);
#endif
    Close(socket);

    socket = StartRefused();
    SetNonBlocking(socket, 0);
    Require(ReceiveFails(socket, DontWait, ConnectionRefused));
    Close(socket);
}

#ifndef __APPLE__
struct HeldConnection {
    int listener;
    int pending = -1;
    std::vector<int> queued;
};

static HeldConnection HoldConnection() {
    HeldConnection held{Open()};
    const auto address = Bind(held.listener);
    Require(listen_nid_postfix(held.listener, 1) == 0);
    for (int count = 0; count < 16 && held.pending < 0; ++count) {
        const int socket = StartConnect(address);
        if (ConnectEnds(socket, 100)) held.queued.push_back(socket);
        else held.pending = socket;
    }
    Require(held.pending >= 0);
    return held;
}

static int Accept(int listener) {
    const int accepted = g_net ? sceNetAccept(listener, nullptr, nullptr) : accept_nid_postfix(listener, nullptr, nullptr);
    Require(accepted >= 0);
    return accepted;
}

static void CheckOneTimeout() {
    const auto held = HoldConnection();
    SetNonBlocking(held.pending, 0);
    const std::array<std::int64_t, 2> limit{1, 500000};
    Require(setsockopt_nid_postfix(held.pending, SocketLevel, ReceiveTimeoutOption, limit.data(), sizeof(limit)) == 0);
    std::vector<int> accepted;
    std::thread server([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
        for (std::size_t index = 0; index <= held.queued.size(); ++index) accepted.push_back(Accept(held.listener));
    });
    const auto start = std::chrono::steady_clock::now();
    Require(ReceiveFails(held.pending, 0, WouldBlock));
    const auto waited = std::chrono::steady_clock::now() - start;
    Require(ConnectEnds(held.pending, 0));
    server.join();
    Require(waited >= std::chrono::milliseconds(1400) && waited < std::chrono::milliseconds(1750));
    for (const int socket : accepted) Close(socket);
    for (const int socket : held.queued) Close(socket);
    Close(held.pending);
    Close(held.listener);
}

static void CheckPending() {
    const auto [listener, pending, queued] = HoldConnection();
    Require(ReceiveFails(pending, 0, WouldBlock));
    Require(ReceiveFails(pending, DontWait, WouldBlock));
    SetNonBlocking(pending, 0);
    Require(ReceiveFails(pending, DontWait, WouldBlock));
    std::thread server([listener = listener, &queued = queued] {
        for (std::size_t index = 0; index <= queued.size(); ++index) {
            const int accepted = Accept(listener);
            Require((g_net ? sceNetSend(accepted, "x", 1, 0) : send_nid_postfix(accepted, "x", 1, 0)) == 1);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            Close(accepted);
        }
    });
    Require(Receive(pending, 0) == 1);
    Require(Receive(pending, 0) == 0);
    server.join();
    for (const int socket : queued) Close(socket);
    Close(pending);
    Close(listener);
}
#endif

static void CheckTimeout() {
    if (g_net) return;
    const int socket = Open();
    const std::array<std::int64_t, 2> limit{2, 0};
    Require(setsockopt_nid_postfix(socket, SocketLevel, ReceiveTimeoutOption, limit.data(), sizeof(limit)) == 0);
    const auto start = std::chrono::steady_clock::now();
    Require(ReceiveFails(socket, 0, NotConnected));
    Require(std::chrono::steady_clock::now() - start < std::chrono::seconds(1));
    Close(socket);
}

int main() {
    for (const bool net : {false, true}) {
        g_net = net;
        CheckUnconnected();
        CheckTimeout();
        CheckRefused();
#ifndef __APPLE__
        CheckPending();
        CheckOneTimeout();
#endif
    }
    return 0;
}
