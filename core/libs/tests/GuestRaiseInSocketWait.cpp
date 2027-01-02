#include "prx/libkernel/Time/include/TimedWait.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include "SceTypes.hpp"
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>
#include <vector>

static constexpr int SigUsr1 = 30;
static constexpr int Raises = 3;
static constexpr int ReadRounds = 20;
static constexpr int DontWait = 0x80;
static constexpr int SolSocket = 0xFFFF;
static constexpr int SoSceSndtimeo = 0x1105;
static constexpr int SoSceRcvtimeo = 0x1106;
static constexpr std::int64_t NetTryAgain = static_cast<int>(0x80410123);
static constexpr auto ExpiringTimeout = std::chrono::milliseconds(1000);
static constexpr auto LongTimeout = std::chrono::seconds(10);
static constexpr auto EndLimit = std::chrono::seconds(5);
static constexpr std::size_t SentBytes = 4 << 20;

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

enum class Wait { KernelRecvfrom, KernelRecvfromRead, NetRecvfrom, NetTimed, NetExpired, NetEnded, NetSend, NetAccept, NetEpoll };

static Wait mode = Wait::KernelRecvfrom;
static int receiver = -1;
static int epoll = -1;
static std::atomic<int> deliveries{0};
static std::atomic<int> waiting{0};
static std::atomic<std::int64_t> received{-2};
static std::atomic<int> handlerReads{0};
static std::atomic<bool> finish{true};
static std::int64_t senderStart = 0;

static bool KernelSocket() {
    return mode == Wait::KernelRecvfrom || mode == Wait::KernelRecvfromRead;
}

static void APS5_VABI Handler(int, void*) {
    if (mode == Wait::KernelRecvfromRead) {
        std::array<char, 16> buffer{};
        if (recvfrom_nid_postfix(receiver, buffer.data(), buffer.size(), DontWait, nullptr, nullptr) > 0) handlerReads.fetch_add(1);
    }
    deliveries.fetch_add(1);
}

static void* APS5_VABI Receiver(void*) {
    waiting.store(1);
    std::array<char, 16> buffer{};
    std::int64_t result = -1;
    if (KernelSocket()) result = recvfrom_nid_postfix(receiver, buffer.data(), buffer.size(), 0, nullptr, nullptr);
    else if (mode != Wait::NetEpoll) result = sceNetRecvfrom(receiver, buffer.data(), buffer.size(), 0, nullptr, nullptr);
    else {
        NetEpollEvent ready{};
        result = sceNetEpollWait(epoll, &ready, 1, -1);
    }
    received.store(result);
    while (!finish.load()) std::this_thread::yield();
    return nullptr;
}

template <typename TCondition>
static bool Within2Seconds(TCondition condition) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!condition() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return condition();
}

static void ReadInHandlerRound(int sender, const std::array<std::uint8_t, 16>& address) {
    const char message[] = "wake";
    const auto send = [&] { return sceNetSendto(sender, message, sizeof(message), 0, address.data(), address.size()) == sizeof(message); };
    waiting.store(0);
    received.store(-2);
    finish.store(false);
    const int readsBefore = handlerReads.load();
    const int deliveriesBefore = deliveries.load();
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Receiver, nullptr, "socket waiter") == 0, "create waiter");
    while (waiting.load() == 0) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    std::atomic<bool> raised{false};
    bool sent = false;
    std::thread datagram([&] {
#ifdef _WIN32
        while (TimedWait::DeliveryDrainPending() == 0 && !raised.load()) std::this_thread::yield();
#else
        while (!raised.load()) std::this_thread::yield();
#endif
        sent = send();
    });
    const int raise = sceKernelRaiseException(thread, SigUsr1);
    const bool delivered = Within2Seconds([&] { return deliveries.load() > deliveriesBefore; });
    raised.store(true);
    datagram.join();
    Require(raise == 0, "raise");
    Require(sent, "send datagram");
    Require(delivered, "handler did not run while a datagram arrived");
    if (handlerReads.load() != readsBefore) {
        Require(received.load() == -2, "waiter returned without the datagram its handler read");
        Require(sceKernelRaiseException(thread, SigUsr1) == 0, "raise after the handler read the datagram");
        Require(Within2Seconds([&] { return deliveries.load() > deliveriesBefore + 1; }), "no raise reached the waiter after its handler read the datagram");
        Require(send(), "send second datagram");
    }
    Require(Within2Seconds([] { return received.load() != -2; }), "waiter did not return");
    finish.store(true);
    Require(scePthreadJoin(thread, nullptr) == 0, "join waiter");
    Require(received.load() == static_cast<std::int64_t>(sizeof(message)), "waiter result");
}

static void ExpiringRound() {
    finish.store(false);
    const auto start = std::chrono::steady_clock::now();
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Receiver, nullptr, "socket waiter") == 0, "create waiter");
    while (received.load() == -2) {
        Require(std::chrono::steady_clock::now() < start + 5 * ExpiringTimeout, "every raise started the time-out again");
        Require(sceKernelRaiseException(thread, SigUsr1) == 0, "raise");
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    const auto waited = std::chrono::steady_clock::now() - start;
    finish.store(true);
    Require(scePthreadJoin(thread, nullptr) == 0, "join waiter");
    Require(received.load() == NetTryAgain, "waiter result after its time-out");
    Require(waited >= ExpiringTimeout, "waiter returned before its time-out");
    Require(deliveries.load() > 0, "no handler ran");
}

static char StreamByte(std::int64_t position) {
    return static_cast<char>((position % 251) ^ (position / 251 % 241));
}

static void* APS5_VABI Sender(void* argument) {
    std::vector<char> bytes(SentBytes);
    for (std::size_t index = 0; index < bytes.size(); ++index) bytes[index] = StreamByte(senderStart + static_cast<std::int64_t>(index));
    waiting.store(1);
    std::int64_t total = 0;
    while (total < static_cast<std::int64_t>(bytes.size())) {
        const auto sent = sceNetSend(*static_cast<const int*>(argument), bytes.data() + total, bytes.size() - static_cast<std::size_t>(total), 0);
        if (sent <= 0) {
            total = sent;
            break;
        }
        total += sent;
    }
    received.store(total);
    return nullptr;
}

static void RaiseWhileWaiting(Pthread thread) {
    while (waiting.load() == 0) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    for (int raise = 1; raise <= Raises; ++raise) {
        Require(received.load() == -2, "waiter returned before its event");
        Require(sceKernelRaiseException(thread, SigUsr1) == 0, "raise");
        Require(Within2Seconds([&] { return deliveries.load() >= raise; }), "handler did not run while the waiter was blocked");
    }
    Require(received.load() == -2, "waiter returned before its event");
}

struct Ended {
    std::int64_t result;
    long long milliseconds;
};

struct End {
    const char* name;
    bool queued;
    bool closes;
    int (*run)(int);
};

static Ended EndedReceive(bool raise, const End& end) {
    receiver = sceNetSocket("raise-receiver", 2, 2, 17);
    const int sender = sceNetSocket("raise-sender", 2, 2, 17);
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    const int microseconds = static_cast<int>(std::chrono::microseconds(LongTimeout).count());
    Require(receiver >= 0 && sender >= 0 && sceNetBind_nid_postfix(receiver, address.data(), address.size()) == 0 &&
        sceNetGetsockname(receiver, address.data(), &size) == 0 && sceNetSetsockopt(receiver, SolSocket, SoSceRcvtimeo, &microseconds, sizeof(microseconds)) == 0, "open the receiver");
    waiting.store(0);
    deliveries.store(0);
    received.store(-2);
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Receiver, nullptr, "socket waiter") == 0, "create waiter");
    if (raise) RaiseWhileWaiting(thread);
    else {
        while (waiting.load() == 0) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    const char message[] = "wake";
    if (end.queued) Require(sceNetSendto(sender, message, sizeof(message), 0, address.data(), address.size()) == sizeof(message), "send datagram");
    const auto start = std::chrono::steady_clock::now();
    const int done = end.run(receiver);
    while (received.load() == -2 && std::chrono::steady_clock::now() < start + EndLimit) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const Ended ended{received.load(), std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count()};
    if (ended.result == -2) return ended;
    Require(scePthreadJoin(thread, nullptr) == 0, "join waiter");
    Require((end.closes ? done : sceNetSocketClose(receiver)) == 0 && sceNetSocketClose(sender) == 0, "close the sockets");
    return ended;
}

static bool EndsAlike(const End& end, std::int64_t plain, std::int64_t raised) {
#ifdef _WIN32
    constexpr std::int64_t Datagram = 5;
    constexpr std::int64_t BrokenPipe = static_cast<std::int32_t>(0x80410120u);
    if (end.queued) return (plain == Datagram || plain == BrokenPipe) && (raised == Datagram || raised == BrokenPipe);
#else
    static_cast<void>(end);
#endif
    return raised == plain;
}

static void EndedRounds() {
    const std::array<End, 4> ends{{
        {"close", false, true, [](int s) { return sceNetSocketClose(s); }},
        {"close behind a datagram", true, true, [](int s) { return sceNetSocketClose(s); }},
        {"abort", false, false, [](int s) { return sceNetSocketAbort(s, 0); }},
        {"shutdown", false, false, [](int s) { return sceNetShutdown(s, 0); }},
    }};
    bool right = true;
    for (const auto& end : ends) {
        const auto plain = EndedReceive(false, end);
        Require(plain.result != -2, "a receive without a raise did not end");
        const auto raised = EndedReceive(true, end);
        std::fprintf(stderr, "%s: without a raise %lld after %lld ms, after %d raises %lld after %lld ms\n", end.name,
            static_cast<long long>(plain.result), plain.milliseconds, Raises, static_cast<long long>(raised.result), raised.milliseconds);
        right = right && EndsAlike(end, plain.result, raised.result);
        if (raised.result == -2) break;
    }
    Require(right, "a receive that a handler interrupted did not end as the plain one (-2: still waiting)");
}

static void* APS5_VABI Acceptor(void* argument) {
    waiting.store(1);
    received.store(sceNetAccept(*static_cast<const int*>(argument), nullptr, nullptr));
    return nullptr;
}

static void AcceptRound() {
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    int listener = sceNetSocket("raise-listener", 2, 1, 6);
    const int client = sceNetSocket("raise-client", 2, 1, 6);
    const int microseconds = static_cast<int>(std::chrono::microseconds(LongTimeout).count());
    Require(listener >= 0 && client >= 0 && sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0 &&
        sceNetGetsockname(listener, address.data(), &size) == 0, "open the listener");
    Require(sceNetSetsockopt(listener, SolSocket, SoSceRcvtimeo, &microseconds, sizeof(microseconds)) == 0, "set the listener's time-out");
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Acceptor, &listener, "acceptor") == 0, "create acceptor");
    RaiseWhileWaiting(thread);
    Require(sceNetConnect(client, address.data(), address.size()) == 0, "connect the client");
    Require(scePthreadJoin(thread, nullptr) == 0, "join acceptor");
    const int accepted = static_cast<int>(received.load());
    Require(accepted >= 0, "acceptor result");
    Require(sceNetSocketClose(accepted) == 0 && sceNetSocketClose(client) == 0 && sceNetSocketClose(listener) == 0, "close the sockets");
}

static void SendRound() {
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    const int listener = sceNetSocket("raise-listener", 2, 1, 6);
    int sender = sceNetSocket("raise-stream", 2, 1, 6);
    Require(listener >= 0 && sender >= 0 && sceNetBind_nid_postfix(listener, address.data(), address.size()) == 0 && sceNetListen(listener, 1) == 0 &&
        sceNetGetsockname(listener, address.data(), &size) == 0 && sceNetConnect(sender, address.data(), address.size()) == 0, "connect the stream");
    const int reader = sceNetAccept(listener, nullptr, nullptr);
    Require(reader >= 0, "accept the stream");
    const int microseconds = static_cast<int>(std::chrono::microseconds(LongTimeout).count());
    Require(sceNetSetsockopt(sender, SolSocket, SoSceSndtimeo, &microseconds, sizeof(microseconds)) == 0, "set the send time-out");

    std::vector<char> bytes(65536);
    std::int64_t filled = 0;
    for (auto last = std::chrono::steady_clock::now(); std::chrono::steady_clock::now() < last + std::chrono::milliseconds(300);) {
        for (std::size_t index = 0; index < bytes.size(); ++index) bytes[index] = StreamByte(filled + static_cast<std::int64_t>(index));
        const auto sent = sceNetSend(sender, bytes.data(), bytes.size(), DontWait);
        if (sent > 0) {
            filled += sent;
            last = std::chrono::steady_clock::now();
        } else {
            Require(sent == NetTryAgain, "fill the stream");
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    }
    senderStart = filled;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Sender, &sender, "stream sender") == 0, "create sender");
    RaiseWhileWaiting(thread);
    const auto length = filled + static_cast<std::int64_t>(SentBytes);
    for (std::int64_t position = 0; position < length;) {
        const auto read = sceNetRecv(reader, bytes.data(), bytes.size(), 0);
        Require(read > 0, "read the stream");
        for (std::int64_t index = 0; index < read; ++index) Require(bytes[static_cast<std::size_t>(index)] == StreamByte(position + index), "the stream lost or repeated bytes");
        position += read;
        Require(position <= length, "the stream holds too many bytes");
    }
    Require(scePthreadJoin(thread, nullptr) == 0, "join sender");
    Require(received.load() == static_cast<std::int64_t>(SentBytes), "sender result");
    Require(sceNetSocketClose(reader) == 0 && sceNetSocketClose(sender) == 0 && sceNetSocketClose(listener) == 0, "close the stream");
}

int main(int argc, char** argv) {
    const std::string_view name = argc > 1 ? argv[1] : "";
    if (name == "--net-recvfrom") mode = Wait::NetRecvfrom;
    else if (name == "--net-timed") mode = Wait::NetTimed;
    else if (name == "--net-expired") mode = Wait::NetExpired;
    else if (name == "--net-ended") mode = Wait::NetEnded;
    else if (name == "--net-send") mode = Wait::NetSend;
    else if (name == "--net-accept") mode = Wait::NetAccept;
    else if (name == "--net-epoll") mode = Wait::NetEpoll;
    else if (name == "--kernel-recvfrom-read") mode = Wait::KernelRecvfromRead;
    else Require(name.empty() || name == "--kernel-recvfrom", "unknown mode");
    if (mode == Wait::NetSend || mode == Wait::NetAccept || mode == Wait::NetEnded) {
        Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "install handler");
        if (mode == Wait::NetSend) SendRound();
        else if (mode == Wait::NetAccept) AcceptRound();
        else EndedRounds();
        Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "remove handler");
        return 0;
    }
    receiver = KernelSocket() ? socket_nid_postfix(2, 2, 17) : sceNetSocket("raise-receiver", 2, 2, 17);
    const int sender = sceNetSocket("raise-sender", 2, 2, 17);
    Require(receiver >= 0 && sender >= 0, "create UDP sockets");
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require((KernelSocket() ? bind_nid_postfix(receiver, address.data(), address.size()) :
        sceNetBind_nid_postfix(receiver, address.data(), address.size())) == 0, "bind receiver");
    std::uint32_t size = address.size();
    Require((KernelSocket() ? getsockname_nid_postfix(receiver, address.data(), &size) :
        sceNetGetsockname(receiver, address.data(), &size)) == 0, "get receiver address");
    if (mode == Wait::NetTimed || mode == Wait::NetExpired) {
        const auto wait = mode == Wait::NetTimed ? std::chrono::microseconds(LongTimeout) : std::chrono::microseconds(ExpiringTimeout);
        const int microseconds = static_cast<int>(wait.count());
        Require(sceNetSetsockopt(receiver, SolSocket, SoSceRcvtimeo, &microseconds, sizeof(microseconds)) == 0, "set the receive time-out");
    }
    if (mode == Wait::NetEpoll) {
        epoll = sceNetEpollCreate("raise-epoll", 0);
        Require(epoll >= 0, "create epoll");
        NetEpollEvent registration{};
        registration.events = 1;
        Require(sceNetEpollControl(epoll, 1, receiver, &registration) == 0, "register receiver");
    }
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "install handler");
    if (mode == Wait::KernelRecvfromRead) {
        for (int round = 0; round < ReadRounds; ++round) ReadInHandlerRound(sender, address);
        Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "remove handler");
        Require(close_nid_postfix(receiver) == 0, "close receiver");
        Require(sceNetSocketClose(sender) == 0, "close sender");
        return 0;
    }
    if (mode == Wait::NetExpired) {
        ExpiringRound();
        Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "remove handler");
        Require(sceNetSocketClose(receiver) == 0, "close receiver");
        Require(sceNetSocketClose(sender) == 0, "close sender");
        return 0;
    }
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Receiver, nullptr, "socket waiter") == 0, "create waiter");
    RaiseWhileWaiting(thread);
    const char message[] = "wake";
    Require(sceNetSendto(sender, message, sizeof(message), 0, address.data(), address.size()) == sizeof(message), "send datagram");
    Require(scePthreadJoin(thread, nullptr) == 0, "join waiter");
    Require(received.load() == (mode == Wait::NetEpoll ? 1 : static_cast<std::int64_t>(sizeof(message))), "waiter result");
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "remove handler");
    if (epoll >= 0) Require(sceNetEpollDestroy(epoll) == 0, "destroy epoll");
    Require((KernelSocket() ? close_nid_postfix(receiver) : sceNetSocketClose(receiver)) == 0, "close receiver");
    Require(sceNetSocketClose(sender) == 0, "close sender");
}
