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

static constexpr int SigUsr1 = 30;
static constexpr int Raises = 3;
static constexpr int ReadRounds = 20;
static constexpr int DontWait = 0x80;

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

enum class Wait { KernelRecvfrom, KernelRecvfromRead, NetRecvfrom, NetEpoll };

static Wait mode = Wait::KernelRecvfrom;
static int receiver = -1;
static int epoll = -1;
static std::atomic<int> deliveries{0};
static std::atomic<int> waiting{0};
static std::atomic<std::int64_t> received{-2};
static std::atomic<int> handlerReads{0};
static std::atomic<bool> finish{true};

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
    else if (mode == Wait::NetRecvfrom) result = sceNetRecvfrom(receiver, buffer.data(), buffer.size(), 0, nullptr, nullptr);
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
        while (TimedWait::DeliveryDrainPending() == 0 && !raised.load()) std::this_thread::yield();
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

int main(int argc, char** argv) {
    const std::string_view name = argc > 1 ? argv[1] : "";
    if (name == "--net-recvfrom") mode = Wait::NetRecvfrom;
    else if (name == "--net-epoll") mode = Wait::NetEpoll;
    else if (name == "--kernel-recvfrom-read") mode = Wait::KernelRecvfromRead;
    else Require(name.empty() || name == "--kernel-recvfrom", "unknown mode");
    receiver = KernelSocket() ? socket_nid_postfix(2, 2, 17) : sceNetSocket("raise-receiver", 2, 2, 17);
    const int sender = sceNetSocket("raise-sender", 2, 2, 17);
    Require(receiver >= 0 && sender >= 0, "create UDP sockets");
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require((KernelSocket() ? bind_nid_postfix(receiver, address.data(), address.size()) :
        sceNetBind_nid_postfix(receiver, address.data(), address.size())) == 0, "bind receiver");
    std::uint32_t size = address.size();
    Require((KernelSocket() ? getsockname_nid_postfix(receiver, address.data(), &size) :
        sceNetGetsockname(receiver, address.data(), &size)) == 0, "get receiver address");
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
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Receiver, nullptr, "socket waiter") == 0, "create waiter");
    while (waiting.load() == 0) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    for (int raise = 1; raise <= Raises; ++raise) {
        Require(received.load() == -2, "waiter returned before the datagram");
        Require(sceKernelRaiseException(thread, SigUsr1) == 0, "raise");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (deliveries.load() < raise && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        Require(deliveries.load() == raise, "handler did not run while the waiter was blocked");
    }
    Require(received.load() == -2, "waiter returned before the datagram");
    const char message[] = "wake";
    Require(sceNetSendto(sender, message, sizeof(message), 0, address.data(), address.size()) == sizeof(message), "send datagram");
    Require(scePthreadJoin(thread, nullptr) == 0, "join waiter");
    Require(received.load() == (mode == Wait::NetEpoll ? 1 : static_cast<std::int64_t>(sizeof(message))), "waiter result");
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "remove handler");
    if (epoll >= 0) Require(sceNetEpollDestroy(epoll) == 0, "destroy epoll");
    Require((KernelSocket() ? close_nid_postfix(receiver) : sceNetSocketClose(receiver)) == 0, "close receiver");
    Require(sceNetSocketClose(sender) == 0, "close sender");
}
