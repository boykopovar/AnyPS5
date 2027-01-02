#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"

#ifdef _WIN32
#include "prx/libkernel/Socket/include/SocketError.hpp"

static_assert(GuestSockets::AlreadyReported(WSAECONNRESET, WSAETIMEDOUT) && GuestSockets::AlreadyReported(WSAECONNREFUSED, WSAECONNREFUSED));
static_assert(!GuestSockets::AlreadyReported(WSAECONNRESET, 0) && !GuestSockets::AlreadyReported(WSAECONNRESET, WSAECONNREFUSED));
#endif

#define Require(condition) RequireAt((condition), __LINE__)

static bool g_net = false;

static void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d with %s sockets, errno %d\n", line, g_net ? "libSceNet" : "libkernel", *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

static constexpr int SocketLevel = 0xffff;
static constexpr int LingerOption = 0x80;
static constexpr int ErrorOption = 0x1007;
static constexpr int ConnectionReset = 54;
static constexpr int Peek = 2;
static constexpr int WaitAll = 0x40;
static constexpr short Readable = 1;

using Address = std::array<unsigned char, 16>;

struct Connection {
    int socket;
    int peer;
};

static Connection Connect() {
    const int listener = socket_nid_postfix(2, 1, 0);
    Require(listener >= 0);
    Address address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(listener, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(listener, address.data(), &size) == 0);
    Require(listen_nid_postfix(listener, 1) == 0);
    Connection connection{};
    connection.socket = g_net ? sceNetSocket("reset", 2, 1, 0) : socket_nid_postfix(2, 1, 0);
    Require(connection.socket >= 0);
    Require((g_net ? sceNetConnect(connection.socket, address.data(), address.size())
        : connect_nid_postfix(connection.socket, address.data(), address.size())) == 0);
    connection.peer = accept_nid_postfix(listener, nullptr, nullptr);
    Require(connection.peer >= 0);
    Require(close_nid_postfix(listener) == 0);
    return connection;
}

static int PendingError(int descriptor) {
    int error = -1;
    std::uint32_t size = sizeof(error);
    Require((g_net ? sceNetGetsockopt(descriptor, SocketLevel, ErrorOption, &error, &size)
        : getsockopt_nid_postfix(descriptor, SocketLevel, ErrorOption, &error, &size)) == 0);
    return error;
}

static std::int64_t Receive(int call, int descriptor, int flags) {
    std::array<char, 8> received{};
    if (call == 0) return g_net ? sceNetRecv(descriptor, received.data(), received.size(), flags)
        : recv_nid_postfix(descriptor, received.data(), received.size(), flags);
    if (call == 1) return g_net ? sceNetRecvfrom(descriptor, received.data(), received.size(), flags, nullptr, nullptr)
        : recvfrom_nid_postfix(descriptor, received.data(), received.size(), flags, nullptr, nullptr);
    if (g_net) {
        NetIovec part{received.data(), static_cast<int>(received.size())};
        NetMsghdr message{nullptr, 0, &part, 1, nullptr, 0, 0};
        return sceNetRecvmsg(descriptor, &message, flags);
    }
    KernelIovec part{received.data(), received.size()};
    GuestMsghdr message{nullptr, 0, &part, 1, nullptr, 0, 0};
    return recvmsg_nid_postfix(descriptor, &message, flags);
}

static void WaitReadable(int descriptor) {
    GuestPollDescriptor entry{descriptor, Readable, 0};
    Require(poll_nid_postfix(&entry, 1, 5000) == 1);
}

static void Close(int descriptor) {
    Require((g_net ? sceNetSocketClose(descriptor) : close_nid_postfix(descriptor)) == 0);
}

static void CheckReset() {
    const auto connection = Connect();
    Require(PendingError(connection.socket) == 0);
    const std::array<int, 2> linger{1, 0};
    Require(setsockopt_nid_postfix(connection.peer, SocketLevel, LingerOption, linger.data(), sizeof(linger)) == 0);
    Require(close_nid_postfix(connection.peer) == 0);
    WaitReadable(connection.socket);
    Require(PendingError(connection.socket) == ConnectionReset);
    Require(PendingError(connection.socket) == 0);
    Close(connection.socket);
}

static void CheckOrderlyClose() {
    const auto connection = Connect();
    Require(send_nid_postfix(connection.peer, "data", 4, 0) == 4);
    Require(close_nid_postfix(connection.peer) == 0);
    WaitReadable(connection.socket);
    Require(PendingError(connection.socket) == 0);
    std::array<char, 8> received{};
    Require(recv_nid_postfix(connection.socket, received.data(), received.size(), 0) == 4);
    Require(recv_nid_postfix(connection.socket, received.data(), received.size(), 0) == 0);
    Require(PendingError(connection.socket) == 0);
    Close(connection.socket);
}

static void CheckReceiveShut() {
    const auto connection = Connect();
    Require(send_nid_postfix(connection.peer, "data", 4, 0) == 4);
    WaitReadable(connection.socket);
    Require((g_net ? sceNetShutdown(connection.socket, 0) : shutdown_nid_postfix(connection.socket, 0)) == 0);
    Require(PendingError(connection.socket) == 0);
    for (const int flags : {Peek, 0, WaitAll, 0})
        for (int call = 0; call < 3; ++call) Require(Receive(call, connection.socket, flags) == 0);
    Require(PendingError(connection.socket) == 0);
    Close(connection.socket);
    Require(close_nid_postfix(connection.peer) == 0);
}

int main() {
    Require(sceNetInit_nid_postfix() == 0);
    for (const bool net : {false, true}) {
        g_net = net;
        CheckReset();
        CheckOrderlyClose();
        CheckReceiveShut();
    }
    return 0;
}
