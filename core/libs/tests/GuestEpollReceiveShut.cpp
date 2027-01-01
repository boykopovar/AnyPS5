#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"

#define Require(condition) RequireAt((condition), __LINE__)

static bool g_net = false;
static int g_type = 1;

static void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d with %s sockets of type %d, errno %d\n", line, g_net ? "libSceNet" : "libkernel", g_type, *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

static constexpr std::uint32_t Readable = 1;
static constexpr std::uint32_t Writable = 2;
static constexpr int WaitMicroseconds = 3000000;

using Address = std::array<unsigned char, 16>;

struct Connection {
    int socket;
    int peer;
};

static Address Bind(int descriptor) {
    Address address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(descriptor, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(descriptor, address.data(), &size) == 0);
    return address;
}

static Connection Connect() {
    Connection connection{};
    connection.peer = socket_nid_postfix(2, g_type, 0);
    Require(connection.peer >= 0);
    const auto address = Bind(connection.peer);
    if (g_type == 1) Require(listen_nid_postfix(connection.peer, 1) == 0);
    connection.socket = g_net ? sceNetSocket("shut", 2, g_type, 0) : socket_nid_postfix(2, g_type, 0);
    Require(connection.socket >= 0);
    Require((g_net ? sceNetConnect(connection.socket, address.data(), address.size())
        : connect_nid_postfix(connection.socket, address.data(), address.size())) == 0);
    if (g_type == 1) {
        const int listener = connection.peer;
        connection.peer = accept_nid_postfix(listener, nullptr, nullptr);
        Require(connection.peer >= 0);
        Require(close_nid_postfix(listener) == 0);
    }
    return connection;
}

static int Watch(int descriptor, std::uint32_t events) {
    const int epoll = sceNetEpollCreate("shut", 0);
    Require(epoll >= 0);
    NetEpollEvent event{};
    event.events = events;
    Require(sceNetEpollControl(epoll, 1, descriptor, &event) == 0);
    return epoll;
}

static void Shut(int descriptor, int how) {
    Require((g_net ? sceNetShutdown(descriptor, how) : shutdown_nid_postfix(descriptor, how)) == 0);
}

static void Close(const Connection& connection, int epoll) {
    Require(sceNetEpollDestroy(epoll) == 0);
    Require((g_net ? sceNetSocketClose(connection.socket) : close_nid_postfix(connection.socket)) == 0);
    Require(close_nid_postfix(connection.peer) == 0);
}

static void CheckWakes(int how) {
    const auto connection = Connect();
    const int epoll = Watch(connection.socket, Readable);
    NetEpollEvent event{};
    Require(sceNetEpollWait(epoll, &event, 1, 0) == 0);
    std::thread shutting([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Shut(connection.socket, how);
    });
    const auto started = std::chrono::steady_clock::now();
    const int ready = sceNetEpollWait(epoll, &event, 1, WaitMicroseconds);
    const auto waited = std::chrono::steady_clock::now() - started;
    shutting.join();
    Require(ready == 1);
    Require(waited < std::chrono::microseconds(WaitMicroseconds) * 2 / 3);
    Require((event.events & Readable) != 0);
    Close(connection, epoll);
}

static void CheckSendShut() {
    const auto connection = Connect();
    Shut(connection.socket, 1);
    const int epoll = Watch(connection.socket, Readable);
    NetEpollEvent event{};
    Require(sceNetEpollWait(epoll, &event, 1, 0) == 0);
    Close(connection, epoll);
}

static void CheckWriteOnly() {
    const auto connection = Connect();
    Shut(connection.socket, 0);
    const int epoll = Watch(connection.socket, Writable);
    NetEpollEvent event{};
    Require(sceNetEpollWait(epoll, &event, 1, WaitMicroseconds) == 1);
    Require(event.events == Writable);
    Close(connection, epoll);
}

int main() {
    Require(sceNetInit_nid_postfix() == 0);
    for (const int type : {1, 2}) {
        for (const bool net : {false, true}) {
            g_type = type;
            g_net = net;
            CheckWakes(0);
            CheckWakes(2);
            CheckSendShut();
            CheckWriteOnly();
        }
    }
    return 0;
}
