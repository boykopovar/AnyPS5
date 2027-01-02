#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>
#include "prx/libSceNet/libSceNet.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/libkernel.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"

#define Require(condition) RequireAt((condition), __LINE__)

static bool g_net = false;

static void RequireAt(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "failed at line %d with %s sockets, errno %d\n", line, g_net ? "libSceNet" : "libkernel", *__error_nid_postfix());
    std::fflush(stderr);
    std::_Exit(1);
}

static int Open(int type) {
    const int protocol = type == 1 ? 6 : 17;
    return g_net ? sceNetSocket("kevent", 2, type, protocol) : socket_nid_postfix(2, type, protocol);
}

static int Accept(int listener) {
    return g_net ? sceNetAccept(listener, nullptr, nullptr) : accept_nid_postfix(listener, nullptr, nullptr);
}

static void Send(int descriptor, const char* text) {
    const auto length = std::strlen(text);
    const std::int64_t sent = g_net ? sceNetSend(descriptor, text, length, 0) : send_nid_postfix(descriptor, text, length, 0);
    Require(sent == static_cast<std::int64_t>(length));
}

static std::int64_t Receive(int descriptor, char* buffer, std::size_t length) {
    return g_net ? sceNetRecv(descriptor, buffer, length, 0) : recv_nid_postfix(descriptor, buffer, length, 0);
}

static std::int64_t Peek(int descriptor, char* buffer, std::size_t length) {
    constexpr int MessagePeek = 2;
    return g_net ? sceNetRecv(descriptor, buffer, length, MessagePeek) : recv_nid_postfix(descriptor, buffer, length, MessagePeek);
}

static int Shutdown(int descriptor, int how) {
    return g_net ? sceNetShutdown(descriptor, how) : shutdown_nid_postfix(descriptor, how);
}

static int Close(int descriptor) {
    return g_net ? sceNetSocketClose(descriptor) : close_nid_postfix(descriptor);
}

static std::array<unsigned char, 16> BindLoopback(int descriptor) {
    std::array<unsigned char, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require(bind_nid_postfix(descriptor, address.data(), address.size()) == 0);
    std::uint32_t size = address.size();
    Require(getsockname_nid_postfix(descriptor, address.data(), &size) == 0 && size == address.size());
    return address;
}

static int Wait(KernelEqueue queue, KernelEvent& event, KernelUseconds microseconds) {
    int count = 0;
    event = {};
    const int result = sceKernelWaitEqueue(queue, &event, 1, &count, &microseconds);
    Require((result == 0 && count == 1) || (result == SCE_KERNEL_ERROR_ETIMEDOUT && count == 0));
    return count;
}

static int Change(int queue, int descriptor, std::int16_t filter, std::uint16_t flags, std::uint32_t fflags = 0, std::int64_t data = 0) {
    KernelEvent change{};
    change.ident = static_cast<std::uintptr_t>(descriptor);
    change.filter = filter;
    change.flags = flags;
    change.fflags = fflags;
    change.data = data;
    return kevent_nid_postfix(queue, &change, 1, nullptr, 0, nullptr);
}

static int Collect(int queue, KernelEvent& event, std::int64_t milliseconds) {
    const KernelTimespec limit{milliseconds / 1000, (milliseconds % 1000) * 1000000};
    event = {};
    return kevent_nid_postfix(queue, nullptr, 0, &event, 1, &limit);
}

static constexpr KernelUseconds Long = 5000000;

struct Pair {
    int client;
    int server;
};

static Pair Connect(int listener, const std::array<unsigned char, 16>& address) {
    const int client = Open(1);
    Require(client >= 0 && connect_nid_postfix(client, address.data(), address.size()) == 0);
    const int server = Accept(listener);
    Require(server >= 0);
    return {client, server};
}

static void CheckDatagramReads() {
    KernelEqueue queue{};
    Require(sceKernelCreateEqueue(&queue, "net") == 0);
    const int receiver = Open(2);
    const int sender = Open(2);
    Require(receiver >= 0 && sender >= 0);
    const auto address = BindLoopback(receiver);
    Require(connect_nid_postfix(sender, address.data(), address.size()) == 0);
    int marker = 0;
    Require(sceKernelAddReadEvent(queue, receiver, 0, &marker) == 0);
    KernelEvent event{};
    Require(Wait(queue, event, 20000) == 0);
    std::thread late([sender] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Send(sender, "ping");
    });
    Require(Wait(queue, event, Long) == 1);
    late.join();
    Require(event.ident == static_cast<std::uintptr_t>(receiver) && event.filter == EVFILT_READ && event.data == 4 && event.udata == &marker);
    Require((event.flags & EV_EOF) == 0);
    char received[8]{};
    Require(Receive(receiver, received, sizeof(received)) == 4);
    Require(Wait(queue, event, 20000) == 0);
    Require(sceKernelDeleteReadEvent(queue, receiver) == 0);
    Send(sender, "late");
    Require(Wait(queue, event, 20000) == 0);
    Require(Close(receiver) == 0 && Close(sender) == 0 && sceKernelDeleteEqueue(queue) == 0);
}

static void CheckStream() {
    const int queue = kqueue_nid_postfix();
    const int listener = Open(1);
    Require(queue >= 0 && listener >= 0);
    const auto address = BindLoopback(listener);
    Require(listen_nid_postfix(listener, 4) == 0);
    Require(Change(queue, listener, EVFILT_READ, EV_ADD) == 0);
    KernelEvent event{};
    Require(Collect(queue, event, 20) == 0);
    const int client = Open(1);
    Require(client >= 0 && connect_nid_postfix(client, address.data(), address.size()) == 0);
    Require(Collect(queue, event, 5000) == 1 && event.ident == static_cast<std::uintptr_t>(listener) && event.data == 1);
    const int server = Accept(listener);
    Require(server >= 0 && Change(queue, listener, EVFILT_READ, EV_DELETE) == 0);

    Require(Change(queue, client, EVFILT_WRITE, EV_ADD) == 0);
    Require(Collect(queue, event, 5000) == 1 && event.filter == EVFILT_WRITE && event.data > 0 && (event.flags & EV_EOF) == 0);
    Require(Shutdown(client, 1) == 0);
    Require(Collect(queue, event, 5000) == 1 && event.filter == EVFILT_WRITE && (event.flags & EV_EOF) != 0);
    Require(Change(queue, client, EVFILT_WRITE, EV_DELETE) == 0);
    Require(Change(queue, server, EVFILT_READ, EV_ADD) == 0);
    Require(Collect(queue, event, 5000) == 1 && event.ident == static_cast<std::uintptr_t>(server) && (event.flags & EV_EOF) != 0 && event.data == 0);
    Require(Change(queue, server, EVFILT_READ, EV_DELETE) == 0);

    constexpr std::uint32_t LowWaterMark = 1;
    Require(Change(queue, client, EVFILT_READ, EV_ADD, LowWaterMark, 4) == 0);
    Send(server, "abc");
    Require(Collect(queue, event, 50) == 0);
    Send(server, "de");
    Require(Collect(queue, event, 5000) == 1 && event.data == 5);
    char received[8]{};
    Require(Receive(client, received, sizeof(received)) == 5);
    std::thread late([client] {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Require(Shutdown(client, 0) == 0);
    });
    Require(Collect(queue, event, 5000) == 1 && (event.flags & EV_EOF) != 0);
    late.join();
    Require(Close(client) == 0 && Close(server) == 0 && Close(listener) == 0 && close_nid_postfix(queue) == 0);
}

static void CheckClose() {
    const int queue = kqueue_nid_postfix();
    const int listener = Open(1);
    const auto address = BindLoopback(listener);
    Require(queue >= 0 && listen_nid_postfix(listener, 4) == 0);
    const auto [client, server] = Connect(listener, address);
    Require(Change(queue, client, EVFILT_WRITE, EV_ADD) == 0 && Change(queue, client, EVFILT_READ, EV_ADD) == 0);
    KernelEvent event{};
    Require(Collect(queue, event, 5000) == 1);
    Require(Close(client) == 0);
    Require(Collect(queue, event, 50) == 0);
    Require(Change(queue, client, EVFILT_WRITE, EV_DELETE) == -1 && *__error_nid_postfix() == 9);
    const int reused = Open(1);
    Require(reused == client);
    Require(Change(queue, reused, EVFILT_WRITE, EV_DELETE) == -1 && *__error_nid_postfix() == 2);
    Require(Close(reused) == 0 && Close(server) == 0 && Close(listener) == 0 && close_nid_postfix(queue) == 0);
}

static void ExpectEdge(int queue, int descriptor, std::int64_t data) {
    KernelEvent event{};
    Require(Collect(queue, event, 5000) == 1 && event.ident == static_cast<std::uintptr_t>(descriptor) && event.data == data);
    Require(Collect(queue, event, 20) == 0);
}

static void CheckStreamEdges() {
    const int queue = kqueue_nid_postfix();
    const int listener = Open(1);
    const auto address = BindLoopback(listener);
    Require(queue >= 0 && listen_nid_postfix(listener, 4) == 0);
    const auto [client, server] = Connect(listener, address);
    Require(Change(queue, client, EVFILT_READ, EV_ADD | EV_CLEAR) == 0);
    KernelEvent event{};
    Require(Collect(queue, event, 20) == 0);
    Send(server, "one");
    ExpectEdge(queue, client, 3);
    Send(server, "two");
    ExpectEdge(queue, client, 6);
    char received[8]{};
    Require(Receive(client, received, sizeof(received)) == 6 && std::memcmp(received, "onetwo", 6) == 0);
    Send(server, "sixsix");
    ExpectEdge(queue, client, 6);
    Require(Peek(client, received, sizeof(received)) == 6);
    Require(Collect(queue, event, 20) == 0);
    Require(Receive(client, received, 4) == 4);
    Require(Collect(queue, event, 20) == 0);
    Send(server, "a");
    ExpectEdge(queue, client, 3);
    Require(Shutdown(server, 1) == 0);
    Require(Collect(queue, event, 5000) == 1 && (event.flags & EV_EOF) != 0);
    Require(Collect(queue, event, 20) == 0);
    Require(Close(client) == 0 && Close(server) == 0 && Close(listener) == 0 && close_nid_postfix(queue) == 0);
}

static void CheckListenerEdges() {
    const int queue = kqueue_nid_postfix();
    const int listener = Open(1);
    const auto address = BindLoopback(listener);
    Require(queue >= 0 && listen_nid_postfix(listener, 4) == 0);
    Require(Change(queue, listener, EVFILT_READ, EV_ADD | EV_CLEAR) == 0);
    std::array<Pair, 3> pairs{};
    for (auto& pair : pairs) {
        pair.client = Open(1);
        Require(pair.client >= 0 && connect_nid_postfix(pair.client, address.data(), address.size()) == 0);
        ExpectEdge(queue, listener, 1);
        pair.server = Accept(listener);
        Require(pair.server >= 0);
    }
    for (const auto& pair : pairs) Require(Close(pair.client) == 0 && Close(pair.server) == 0);
    Require(Close(listener) == 0 && close_nid_postfix(queue) == 0);
}

static void CheckDatagramEdges() {
    const int queue = kqueue_nid_postfix();
    const int receiver = Open(2);
    const int sender = Open(2);
    Require(queue >= 0 && receiver >= 0 && sender >= 0);
    const auto address = BindLoopback(receiver);
    Require(connect_nid_postfix(sender, address.data(), address.size()) == 0);
    Require(Change(queue, receiver, EVFILT_READ, EV_ADD | EV_CLEAR) == 0);
    KernelEvent event{};
    char received[8]{};
    for (const char* text : {"first", "again", "abc"}) {
        Send(sender, text);
        Require(Collect(queue, event, 5000) == 1 && event.ident == static_cast<std::uintptr_t>(receiver));
        Require(Collect(queue, event, 20) == 0);
        const auto length = static_cast<std::int64_t>(std::strlen(text));
        Require(Receive(receiver, received, sizeof(received)) == length);
    }
    Send(sender, "longer");
    Require(Collect(queue, event, 5000) == 1);
    Require(Receive(receiver, received, 2) == 2);
    Send(sender, "b");
    Require(Collect(queue, event, 5000) == 1 && event.data == 1);
    Require(Collect(queue, event, 20) == 0);
    Require(Receive(receiver, received, sizeof(received)) == 1 && received[0] == 'b');
    Require(Close(receiver) == 0 && Close(sender) == 0 && close_nid_postfix(queue) == 0);
}

static void CheckWriteEdges() {
    constexpr int SetStatusFlags = 4;
    constexpr int NonBlocking = 4;
    constexpr int WouldBlock = 35;
    const int queue = kqueue_nid_postfix();
    const int listener = Open(1);
    const auto address = BindLoopback(listener);
    Require(queue >= 0 && listen_nid_postfix(listener, 4) == 0);
    const auto [client, server] = Connect(listener, address);
    Require(fcntl_nid_postfix(client, SetStatusFlags, NonBlocking) == 0 && fcntl_nid_postfix(server, SetStatusFlags, NonBlocking) == 0);
    Require(Change(queue, client, EVFILT_WRITE, EV_ADD | EV_CLEAR) == 0);
    KernelEvent event{};
    Require(Collect(queue, event, 5000) == 1 && event.filter == EVFILT_WRITE && event.data > 0);
    Require(Collect(queue, event, 20) == 0);
    static std::array<char, 65536> chunk{};
    std::int64_t queued = 0;
    for (int refused = 0; refused < 5;) {
        const std::int64_t sent = send_nid_postfix(client, chunk.data(), chunk.size(), 0);
        if (sent > 0) {
            queued += sent;
            refused = 0;
            continue;
        }
        Require(*__error_nid_postfix() == WouldBlock);
        ++refused;
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    while (Collect(queue, event, 20) == 1) {}
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (queued > 0) {
        const std::int64_t got = recv_nid_postfix(server, chunk.data(), chunk.size(), 0);
        if (got > 0) queued -= got;
        else Require(got == -1 && *__error_nid_postfix() == WouldBlock && std::chrono::steady_clock::now() < deadline);
    }
    Require(Collect(queue, event, 5000) == 1 && event.filter == EVFILT_WRITE && event.data > 0);
    Require(Close(client) == 0 && Close(server) == 0 && Close(listener) == 0 && close_nid_postfix(queue) == 0);
}

int main() {
    for (const bool net : {false, true}) {
        g_net = net;
        CheckDatagramReads();
        CheckStream();
        CheckClose();
        CheckStreamEdges();
        CheckListenerEdges();
        CheckDatagramEdges();
        CheckWriteEdges();
    }
    return 0;
}
