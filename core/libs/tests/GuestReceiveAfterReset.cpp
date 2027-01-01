#include "prx/libSceNet/libSceNet.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/libkernel.hpp"
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <type_traits>

namespace {

constexpr int Inet = 2;
constexpr int Stream = 1;
constexpr int SocketLevel = 0xffff;
constexpr int PendingError = 0x1007;
constexpr int Linger = 0x80;
constexpr int NonBlocking = 0x1200;
constexpr int Peek = 0x2;
constexpr int WaitAll = 0x40;
constexpr int DontWait = 0x80;
constexpr short Readable = 0x1;
constexpr int WouldBlock = -35;
constexpr int BrokenPipe = -32;
constexpr int InProgress = -36;
constexpr int ConnectionRefused = -61;
constexpr int ConnectionReset = -54;
using Address = std::array<std::uint8_t, 16>;

int Net(std::int64_t result) { return result < 0 ? -*sceNetErrnoLoc() : static_cast<int>(result); }
int Kernel(std::int64_t result) { return result < 0 ? -*__error_nid_postfix() : static_cast<int>(result); }

struct NetCalls {
    static constexpr const char* Name = "libSceNet";
    static int Open() { return Net(sceNetSocket("reset", Inet, Stream, 0)); }
    static int Close(int s) { return Net(sceNetSocketClose(s)); }
    static int EndSending(int s) { return Net(sceNetShutdown(s, 1)); }
    static int StopBlocking(int s) { const int on = 1; return Net(sceNetSetsockopt(s, SocketLevel, NonBlocking, &on, sizeof(on))); }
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
    static int EndSending(int s) { return Kernel(shutdown_nid_postfix(s, 1)); }
    static int StopBlocking(int s) { const int on = 1; return Kernel(setsockopt_nid_postfix(s, SocketLevel, NonBlocking, &on, sizeof(on))); }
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
void CheckOrderlyEnd(bool ownEndFirst, int way) {
    const char* const name = ownEndFirst ? "both ends shut" : "peer closes";
    const auto [client, server] = Connected<TCalls>();
    char bytes[4]{};
    int pending = -1;
    Require(KernelCalls::Send(server, bytes, 2) == 2 && (!ownEndFirst || TCalls::EndSending(client) == 0) && KernelCalls::Close(server) == 0);
    Expect(TCalls::Name, name, way, "bytes before the end", 2, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(TCalls::Name, name, way, "peek at the end", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), Peek));
    Expect(TCalls::Name, name, way, "receive at the end", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    if (!ownEndFirst) Require(TCalls::EndSending(client) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Expect(TCalls::Name, name, way, "receive after both ends", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(TCalls::Name, name, way, "SO_ERROR call after both ends", 0, TCalls::Option(client, pending));
    Expect(TCalls::Name, name, way, "SO_ERROR after both ends", 0, pending);
    Require(TCalls::Close(client) == 0);
}

template <typename TCalls>
void CheckResetFoundBySend(bool afterEnd, int way) {
    const char* const name = afterEnd ? "send behind the peer's end" : "peer resets";
    const auto [client, server] = Connected<TCalls>();
    char bytes[4]{};
    if (afterEnd) {
        Require(KernelCalls::Close(server) == 0);
        Expect(TCalls::Name, name, way, "receive at the end", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    } else {
        Reset(server);
    }
    int sent = 0;
    for (int attempt = 0; attempt < 5000 && sent >= 0; ++attempt) {
        sent = TCalls::Send(client, bytes, sizeof(bytes));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Expect(TCalls::Name, name, way, "send", BrokenPipe, sent);
    Expect(TCalls::Name, name, way, "first receive behind a send", ConnectionReset, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(TCalls::Name, name, way, "second receive behind a send", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Require(TCalls::Close(client) == 0);
}

#ifndef _WIN32
template <typename TCalls>
void CheckBytesBeforeReset(bool sends, int way) {
    const char* const name = sends ? "send behind bytes and a reset" : "bytes and a reset";
    const auto [client, server] = Connected<TCalls>();
    char bytes[4]{};
    Require(KernelCalls::Send(server, bytes, 2) == 2);
    Reset(server);
    int sent = sends ? 0 : BrokenPipe;
    for (int attempt = 0; attempt < 5000 && sent >= 0; ++attempt) {
        sent = TCalls::Send(client, bytes, sizeof(bytes));
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Expect(TCalls::Name, name, way, "send", BrokenPipe, sent);
    if constexpr (std::is_same_v<TCalls, NetCalls>) Expect(TCalls::Name, name, way, "empty receive", 0, TCalls::Receive(way, client, bytes, 0, 0));
    Expect(TCalls::Name, name, way, "bytes before the reset", 2, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(TCalls::Name, name, way, "first receive behind them", ConnectionReset, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(TCalls::Name, name, way, "second receive behind them", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Require(TCalls::Close(client) == 0);
}
#endif

template <typename TCalls>
void CheckOneSendBehindEnd(int way) {
    const char* const name = "one send behind the peer's end";
    const auto [client, server] = Connected<TCalls>();
    char bytes[4]{};
    int pending = -1;
    Require(KernelCalls::Close(server) == 0);
    Expect(TCalls::Name, name, way, "receive at the end", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(TCalls::Name, name, way, "send", 1, TCalls::Send(client, bytes, 1));
    int peeked = 0;
    for (int attempt = 0; attempt < 200 && peeked == 0; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        peeked = TCalls::Receive(way, client, bytes, sizeof(bytes), Peek);
    }
    Expect(TCalls::Name, name, way, "peek", ConnectionReset, peeked);
    Expect(TCalls::Name, name, way, "first receive", ConnectionReset, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(TCalls::Name, name, way, "second receive", 0, TCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(TCalls::Name, name, way, "SO_ERROR call behind them", 0, TCalls::Option(client, pending));
    Expect(TCalls::Name, name, way, "SO_ERROR behind them", 0, pending);
    Require(TCalls::Close(client) == 0);
}

template <typename TCalls>
void CheckPendingErrorFirst() {
    char bytes[4]{};
    int pending = -1;
    const int unused = TCalls::Open();
    Require(unused >= 0);
    Expect(TCalls::Name, "new socket", 0, "SO_ERROR call", 0, TCalls::Option(unused, pending));
    Expect(TCalls::Name, "new socket", 0, "SO_ERROR", 0, pending);
    Require(TCalls::Close(unused) == 0);

    const char* const name = "one send behind the peer's end";
    const auto [client, server] = Connected<TCalls>();
    Require(KernelCalls::Close(server) == 0 && TCalls::Send(client, bytes, 1) == 1);
    for (int attempt = 0; attempt < 200 && pending == 0; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Require(TCalls::Option(client, pending) == 0);
    }
    Expect(TCalls::Name, name, 0, "SO_ERROR before a receive", -ConnectionReset, pending);
    Expect(TCalls::Name, name, 0, "receive behind SO_ERROR", 0, TCalls::Receive(0, client, bytes, sizeof(bytes), 0));
    Require(TCalls::Close(client) == 0);
}

template <typename TCalls>
void CheckRefusedConnect() {
    Address address{16, Inet, 0, 0, 127, 0, 0, 1};
    const int closed = KernelCalls::Open();
    Require(closed >= 0 && KernelCalls::Bind(closed, address) == 0 && KernelCalls::LocalName(closed, address) == 0);
    const int client = TCalls::Open();
    Require(client >= 0 && TCalls::StopBlocking(client) == 0);
    const int started = TCalls::Connect(client, address);
    int pending = 0;
    if (started == InProgress) {
        for (int attempt = 0; attempt < 5000 && pending == 0; ++attempt) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            Require(TCalls::Option(client, pending) == 0);
        }
        Expect(TCalls::Name, "refused connect", 0, "SO_ERROR", -ConnectionRefused, pending);
    } else {
        Expect(TCalls::Name, "refused connect", 0, "connect", ConnectionRefused, started);
    }
    Expect(TCalls::Name, "refused connect", 0, "second SO_ERROR call", 0, TCalls::Option(client, pending));
    Expect(TCalls::Name, "refused connect", 0, "second SO_ERROR", 0, pending);
    Require(TCalls::Close(client) == 0 && KernelCalls::Close(closed) == 0);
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

void CheckUnwritableMessage(bool afterWaitAll) {
    const char* const name = afterWaitAll ? "recvmsg without a writable buffer behind MSG_WAITALL" : "recvmsg without a writable buffer";
    char bytes[4]{};
    int client = -1;
    if (afterWaitAll) {
        const auto streams = Connected<KernelCalls>();
        client = streams.client;
        Require(KernelCalls::Send(streams.server, bytes, 2) == 2 && KernelCalls::Receive(0, client, bytes, 1, Peek) == 1);
        int received = 0;
        std::thread reader([&] { received = KernelCalls::Receive(0, client, bytes, sizeof(bytes), WaitAll); });
        while (!KernelCalls::Drained(client)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Reset(streams.server);
        reader.join();
        Require(received == 2);
    } else {
        client = ResetStream<KernelCalls>(false);
    }
    Expect(KernelCalls::Name, name, 2, "first receive", ConnectionReset, KernelCalls::Receive(2, client, reinterpret_cast<void*>(16), sizeof(bytes), 0));
    Expect(KernelCalls::Name, name, 2, "second receive", 0, KernelCalls::Receive(2, client, bytes, sizeof(bytes), 0));
    Require(KernelCalls::Close(client) == 0);
}

#ifdef __linux__
int PassedOn(int socket, bool closes = false) {
    int pair[2]{};
    char byte = 1;
    std::array<std::uint32_t, 6> control{20, SocketLevel, 1, 0, static_cast<std::uint32_t>(socket), 0};
    KernelIovec part{&byte, 1};
    GuestMsghdr message{nullptr, 0, &part, 1, control.data(), sizeof(control), 0};
    Require(socketpair_nid_postfix(1, Stream, 0, pair) == 0 && Kernel(sendmsg_nid_postfix(pair[0], &message, 0)) == 1);
    if (closes) Require(KernelCalls::Close(socket) == 0);
    control = {};
    message.controlLength = sizeof(control);
    Require(Kernel(recvmsg_nid_postfix(pair[1], &message, 0)) == 1 && control[0] == 20 && KernelCalls::Close(pair[0]) == 0 && KernelCalls::Close(pair[1]) == 0);
    return static_cast<int>(control[4]);
}

void CheckPassedOn(bool resets, bool receivedFirst) {
    const char* const name = resets ? "peer resets, socket passed on before" : "both ends shut, socket passed on before";
    const auto [client, server] = Connected<KernelCalls>();
    constexpr int NoSigpipe = 0x800;
    int option = 1;
    std::uint32_t size = sizeof(option);
    Require(setsockopt_nid_postfix(client, SocketLevel, NoSigpipe, &option, sizeof(option)) == 0);
    const int received = PassedOn(client);
    option = 0;
    Require(getsockopt_nid_postfix(received, SocketLevel, NoSigpipe, &option, &size) == 0);
    Expect(KernelCalls::Name, name, receivedFirst, "SO_NOSIGPIPE of the received descriptor", NoSigpipe, option);
    const int first = receivedFirst ? received : client;
    const int second = receivedFirst ? client : received;
    const int expected = resets ? ConnectionReset : 0;
    char bytes[4]{};
    if (resets) Reset(server);
    else Require(KernelCalls::EndSending(first) == 0 && KernelCalls::Close(server) == 0);
    Expect(KernelCalls::Name, name, receivedFirst, "peek of the first descriptor", expected, KernelCalls::Receive(0, first, bytes, sizeof(bytes), Peek));
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Expect(KernelCalls::Name, name, receivedFirst, "peek of the other descriptor", expected, KernelCalls::Receive(0, second, bytes, sizeof(bytes), Peek));
    Expect(KernelCalls::Name, name, receivedFirst, "receive of the first descriptor", expected, KernelCalls::Receive(0, first, bytes, sizeof(bytes), 0));
    Expect(KernelCalls::Name, name, receivedFirst, "receive of the other descriptor", 0, KernelCalls::Receive(0, second, bytes, sizeof(bytes), 0));
    Require(KernelCalls::Close(client) == 0 && KernelCalls::Close(received) == 0);
}

void CheckClosedWhilePassed() {
    const char* const name = "both ends shut, first descriptor closed before the other arrives";
    const auto [client, server] = Connected<KernelCalls>();
    Require(KernelCalls::EndSending(client) == 0);
    const int received = PassedOn(client, true);
    char bytes[4]{};
    Require(KernelCalls::Close(server) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Expect(KernelCalls::Name, name, 0, "receive", 0, KernelCalls::Receive(0, received, bytes, sizeof(bytes), 0));
    Require(KernelCalls::Close(received) == 0);
}

void CheckAbort(bool abortFirst, int way) {
    const char* const name = abortFirst ? "abort, then the peer closes" : "peer closes, then abort";
    const auto [client, server] = Connected<NetCalls>();
    char bytes[4]{};
    int pending = -1;
    if (!abortFirst) {
        Require(KernelCalls::Close(server) == 0);
        Expect(NetCalls::Name, name, way, "receive at the end", 0, NetCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    }
    Require(Net(sceNetSocketAbort(client, 0)) == 0);
    if (abortFirst) Require(KernelCalls::Close(server) == 0);
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    Expect(NetCalls::Name, name, way, "peek behind them", 0, NetCalls::Receive(way, client, bytes, sizeof(bytes), Peek));
    Expect(NetCalls::Name, name, way, "receive behind them", 0, NetCalls::Receive(way, client, bytes, sizeof(bytes), 0));
    Expect(NetCalls::Name, name, way, "SO_ERROR call behind them", 0, NetCalls::Option(client, pending));
    Expect(NetCalls::Name, name, way, "SO_ERROR behind them", 0, pending);
    Require(NetCalls::Close(client) == 0);
}
#endif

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
        CheckOneSendBehindEnd<NetCalls>(way);
        CheckOneSendBehindEnd<KernelCalls>(way);
        for (const bool first : {false, true}) {
            CheckResetFoundBySend<NetCalls>(first, way);
            CheckResetFoundBySend<KernelCalls>(first, way);
            CheckOrderlyEnd<NetCalls>(first, way);
            CheckOrderlyEnd<KernelCalls>(first, way);
#ifndef _WIN32
            CheckBytesBeforeReset<NetCalls>(first, way);
            CheckBytesBeforeReset<KernelCalls>(first, way);
#endif
        }
    }
    for (const bool afterWaitAll : {false, true}) CheckUnwritableMessage(afterWaitAll);
#ifdef __linux__
    for (const bool first : {false, true})
        for (int way = 0; way < 3; ++way) CheckAbort(first, way);
    for (const bool resets : {false, true})
        for (const bool receivedFirst : {false, true}) CheckPassedOn(resets, receivedFirst);
    CheckClosedWhilePassed();
#endif
    CheckPendingErrorFirst<NetCalls>();
    CheckPendingErrorFirst<KernelCalls>();
    CheckRefusedConnect<NetCalls>();
    CheckRefusedConnect<KernelCalls>();
    if (failures == 0) std::puts("receive after reset tests passed");
    return failures != 0;
}
