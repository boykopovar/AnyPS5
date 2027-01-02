#include <winsock2.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"
#include "prx/libkernel/Socket/include/SocketBorrow.hpp"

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
static constexpr int ReceiveTimeoutOption = 0x1006;
static constexpr int UnreadRequest = 0x4004667f;
static constexpr int ConnectionReset = 54;

using Address = std::array<unsigned char, 16>;

struct Connection {
    int closing;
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
    connection.closing = g_net ? sceNetSocket("close", 2, 1, 0) : socket_nid_postfix(2, 1, 0);
    Require(connection.closing >= 0);
    Require((g_net ? sceNetConnect(connection.closing, address.data(), address.size())
        : connect_nid_postfix(connection.closing, address.data(), address.size())) == 0);
    connection.peer = accept_nid_postfix(listener, nullptr, nullptr);
    Require(connection.peer >= 0);
    Require(close_nid_postfix(listener) == 0);
    const std::array<std::int64_t, 2> timeout{5, 0};
    Require(setsockopt_nid_postfix(connection.peer, SocketLevel, ReceiveTimeoutOption, timeout.data(), sizeof(timeout)) == 0);
    return connection;
}

static void LeaveUnread(const Connection& connection, std::size_t length) {
    const std::vector<char> unread(length, 'u');
    Require(send_nid_postfix(connection.peer, unread.data(), unread.size(), 0) == static_cast<std::int64_t>(unread.size()));
    int queued = 0;
    for (int attempt = 0; attempt < 2000 && queued < static_cast<int>(length); ++attempt) {
        Require(ioctl_nid_postfix(connection.closing, UnreadRequest, &queued) == 0);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Require(queued == static_cast<int>(length));
}

static void SendLast(const Connection& connection) {
    const std::string last = "last";
    Require((g_net ? sceNetSend(connection.closing, last.data(), last.size(), 0)
        : send_nid_postfix(connection.closing, last.data(), last.size(), 0)) == 4);
}

static void Close(int descriptor) {
    Require((g_net ? sceNetSocketClose(descriptor) : close_nid_postfix(descriptor)) == 0);
}

static void CheckDelivered(std::size_t unread) {
    const auto connection = Connect();
    LeaveUnread(connection, unread);
    SendLast(connection);
    Close(connection.closing);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    std::array<char, 8> received{};
    Require(recv_nid_postfix(connection.peer, received.data(), received.size(), 0) == 4);
    Require(std::string(received.data(), 4) == "last");
    Require(recv_nid_postfix(connection.peer, received.data(), received.size(), 0) == 0);
    Require(close_nid_postfix(connection.peer) == 0);
}

static void CheckAborted() {
    const auto connection = Connect();
    LeaveUnread(connection, 16);
    const std::array<int, 2> linger{1, 0};
    Require(setsockopt_nid_postfix(connection.closing, SocketLevel, LingerOption, linger.data(), sizeof(linger)) == 0);
    Close(connection.closing);
    char byte = 0;
    Require(recv_nid_postfix(connection.peer, &byte, 1, 0) < 0 && *__error_nid_postfix() == ConnectionReset);
    Require(close_nid_postfix(connection.peer) == 0);
}

static void CheckBorrowed() {
    const SOCKET listener = ::socket(AF_INET, SOCK_STREAM, 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int size = sizeof(address);
    Require(::bind(listener, reinterpret_cast<sockaddr*>(&address), size) == 0 && ::listen(listener, 1) == 0);
    Require(::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &size) == 0);
    const SOCKET reader = ::socket(AF_INET, SOCK_STREAM, 0);
    Require(::connect(reader, reinterpret_cast<sockaddr*>(&address), size) == 0);
    const SOCKET writer = ::accept(listener, nullptr, nullptr);
    Require(writer != INVALID_SOCKET);
    std::shared_ptr<void> owner;
    const int descriptor = KernelBorrowSocketNative_nid_no_patch(reader, 2, 1, false, &owner);
    Require(descriptor >= 0 && ::send(writer, "data", 4, 0) == 4);
    GuestPollDescriptor entry{descriptor, 1, 0};
    Require(poll_nid_postfix(&entry, 1, 5000) == 1);
    Require(KernelReleaseBorrowedSocket_nid_no_patch(descriptor, &owner));
    owner.reset();
    u_long queued = 0;
    Require(::ioctlsocket(reader, FIONREAD, &queued) == 0 && queued == 4);
    for (const SOCKET native : {listener, reader, writer}) ::closesocket(native);
}

int main() {
    Require(sceNetInit_nid_postfix() == 0);
    for (const bool net : {false, true}) {
        g_net = net;
        CheckDelivered(16);
        CheckDelivered(50000);
    }
    g_net = false;
    CheckAborted();
    CheckBorrowed();
    return 0;
}
