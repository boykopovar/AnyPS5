#include "prx/libSceNet/libSceNet.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {

constexpr int Inet = 2;
constexpr int Stream = 1;
constexpr int SocketLevel = 0xffff;
constexpr int PendingError = 0x1007;
constexpr int Linger = 0x80;
constexpr int Peek = 0x2;
constexpr int WaitAll = 0x40;
constexpr int DontWait = 0x80;
constexpr short Readable = 0x1;
constexpr int WouldBlock = -35;
constexpr int BrokenPipe = -32;
constexpr int ConnectionReset = -54;
using Address = std::array<std::uint8_t, 16>;

int Net(std::int64_t result) { return result < 0 ? -*sceNetErrnoLoc() : static_cast<int>(result); }
int Kernel(std::int64_t result) { return result < 0 ? -*__error_nid_postfix() : static_cast<int>(result); }

struct NetCalls {
    static constexpr const char* Name = "libSceNet";
    static int Open() { return Net(sceNetSocket("reset", Inet, Stream, 0)); }
    static int Close(int s) { return Net(sceNetSocketClose(s)); }
    static int Bind(int s, const Address& address) { return Net(sceNetBind_nid_postfix(s, address.data(), address.size())); }
    static int Listen(int s) { return Net(sceNetListen(s, 1)); }
    static int Accept(int s) { return Net(sceNetAccept(s, nullptr, nullptr)); }
    static int Connect(int s, const Address& address) { return Net(sceNetConnect(s, address.data(), address.size())); }
    static int LocalName(int s, Address& address) { std::uint32_t size = address.size(); return Net(sceNetGetsockname(s, address.data(), &size)); }
    static int Option(int s, int& value) { std::uint32_t size = sizeof(value); return Net(sceNetGetsockopt(s, SocketLevel, PendingError, &value, &size)); }
    static int Send(int s, const void* data, std::size_t size) { return Net(sceNetSend(s, data, size, 0)); }
    static int Receive(int way, int s, void* data, std::size_t size, int flags) {
        if (way == 0) return Net(sceNetRecv(s, data, size, flags));
        if (way == 1) return Net(sceNetRecvfrom(s, data, size, flags, nullptr, nullptr));
        NetIovec part{data, size};
        NetMsghdr message{nullptr, 0, &part, 1, nullptr, 0, 0};
        return Net(sceNetRecvmsg(s, &message, flags));
    }
    static bool Drained(int s) { char byte; return Receive(0, s, &byte, 1, Peek | DontWait) == WouldBlock; }
};

struct KernelCalls {
    static constexpr const char* Name = "libkernel";
    static int Open() { return Kernel(socket_nid_postfix(Inet, Stream, 0)); }
    static int Close(int s) { return Kernel(close_nid_postfix(s)); }
    static int Bind(int s, const Address& address) { return Kernel(bind_nid_postfix(s, address.data(), address.size())); }
    static int Listen(int s) { return Kernel(listen_nid_postfix(s, 1)); }
    static int Accept(int s) { return Kernel(accept_nid_postfix(s, nullptr, nullptr)); }
    static int Connect(int s, const Address& address) { return Kernel(connect_nid_postfix(s, address.data(), address.size())); }
    static int LocalName(int s, Address& address) { std::uint32_t size = address.size(); return Kernel(getsockname_nid_postfix(s, address.data(), &size)); }
    static int Option(int s, int& value) { std::uint32_t size = sizeof(value); return Kernel(getsockopt_nid_postfix(s, SocketLevel, PendingError, &value, &size)); }
    static int Send(int s, const void* data, std::size_t size) { return Kernel(send_nid_postfix(s, data, size, 0x20000)); }
    static int Receive(int way, int s, void* data, std::size_t size, int flags) {
        if (way == 0) return Kernel(recv_nid_postfix(s, data, size, flags));
        if (way == 1) return Kernel(recvfrom_nid_postfix(s, data, size, flags, nullptr, nullptr));
        KernelIovec part{data, size};
        GuestMsghdr message{nullptr, 0, &part, 1, nullptr, 0, 0};
        return Kernel(recvmsg_nid_postfix(s, &message, flags));
    }
    static bool Drained(int s) { GuestPollDescriptor entry{s, Readable, 0}; return poll_nid_postfix(&entry, 1, 0) == 0; }
};

int failures = 0;

void Expect(const char* library, const char* cause, int way, const char* what, int expected, int actual) {
    if (expected == actual) return;
    ++failures;
    std::fprintf(stderr, "%s, %s, receive call %d, %s: expected %d, got %d\n", library, cause, way, what, expected, actual);
}

void Require(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "receive after reset: setup failed at line %d\n", line);
    std::abort();
}
#define Require(value) Require((value), __LINE__)


struct Streams {
    int client;
    int server;
};

template <typename TCalls>
Streams Connected() {
    Address address{16, Inet, 0, 0, 127, 0, 0, 1};
    const int listener = KernelCalls::Open();
    Require(listener >= 0 && KernelCalls::Bind(listener, address) == 0 && KernelCalls::Listen(listener) == 0 && KernelCalls::LocalName(listener, address) == 0);
    const int client = TCalls::Open();
    Require(client >= 0 && TCalls::Connect(client, address) == 0);
    const int server = KernelCalls::Accept(listener);
    Require(server >= 0 && KernelCalls::Close(listener) == 0);
    return {client, server};
}

void Reset(int server) {
    const int zero[2]{1, 0};
    Require(setsockopt_nid_postfix(server, SocketLevel, Linger, zero, sizeof(zero)) == 0 && KernelCalls::Close(server) == 0);
}

template <typename TCalls>
int ResetStream(bool bySending) {
    const auto [client, server] = Connected<TCalls>();
    if (!bySending) {
        Reset(server);
        return client;
    }
    const char bytes[4]{};
    Require(KernelCalls::Close(server) == 0);
    int sent = 0;
    for (int attempt = 0; attempt < 5000 && sent >= 0; ++attempt) {
        sent = TCalls::Send(client, bytes, sizeof(bytes));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Require(sent == BrokenPipe);
    return client;
}

template <typename TCalls>
void Check(bool bySending, int way) {
    const char* const name = bySending ? "send to a closed peer" : "peer resets";
    char bytes[4]{};
    int pending = -1;

    int client = ResetStream<TCalls>(bySending);
    Expect(TCalls::Name, name, way, "first receive", ConnectionReset, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(TCalls::Name, name, way, "second receive", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(TCalls::Name, name, way, "peek behind them", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), Peek));
    Expect(TCalls::Name, name, way, "SO_ERROR call behind them", 0, TCalls::Option(client, pending));
    Expect(TCalls::Name, name, way, "SO_ERROR behind them", 0, pending);
    Expect(TCalls::Name, name, way, "send behind them", BrokenPipe, TCalls::Send(client, bytes, sizeof(bytes)));
    Require(TCalls::Close(client) == 0);

    client = ResetStream<TCalls>(bySending);
    Expect(TCalls::Name, name, way, "first peek", ConnectionReset, TCalls::Receive(way, client, bytes, sizeof(bytes), Peek));
    Expect(TCalls::Name, name, way, "second peek", ConnectionReset, TCalls::Receive(way, client, bytes, sizeof(bytes), Peek));
    Expect(TCalls::Name, name, way, "SO_ERROR call after a peek", 0, TCalls::Option(client, pending));
    Expect(TCalls::Name, name, way, "SO_ERROR after a peek", -ConnectionReset, pending);
    Expect(TCalls::Name, name, way, "receive after SO_ERROR", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Require(TCalls::Close(client) == 0);
}

template <typename TCalls>
void CheckWaitAll(int way) {
    const auto [client, server] = Connected<TCalls>();
    char bytes[4]{};
    Require(KernelCalls::Send(server, bytes, 2) == 2 && TCalls::Receive(0, client, bytes, 1, Peek) == 1);
    int received = 0;
    std::thread reader([&, client = client] { received = TCalls::Receive(way, client, bytes, sizeof(bytes), WaitAll); });
    while (!TCalls::Drained(client)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Reset(server);
    reader.join();
    Expect(TCalls::Name, "peer resets", way, "MSG_WAITALL with half of the bytes", 2, received);
    Expect(TCalls::Name, "peer resets", way, "first receive behind it", ConnectionReset, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(TCalls::Name, "peer resets", way, "second receive behind it", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Require(TCalls::Close(client) == 0);
}

}

int main() {
    for (const bool bySending : {false, true})
        for (int way = 0; way < 3; ++way) {
            Check<NetCalls>(bySending, way);
            Check<KernelCalls>(bySending, way);
        }
    for (int way = 0; way < 3; ++way) {
        CheckWaitAll<NetCalls>(way);
        CheckWaitAll<KernelCalls>(way);
    }
    if (failures == 0) std::puts("receive after reset tests passed");
    return failures != 0;
}
