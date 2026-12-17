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

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::exit(1);
    }
}

enum class Wait { KernelRecvfrom, NetRecvfrom, NetEpoll };

static Wait mode = Wait::KernelRecvfrom;
static int receiver = -1;
static int epoll = -1;
static std::atomic<int> deliveries{0};
static std::atomic<int> waiting{0};
static std::atomic<std::int64_t> received{-2};

static void APS5_VABI Handler(int, void*) {
    deliveries.fetch_add(1);
}

static void* APS5_VABI Receiver(void*) {
    waiting.store(1);
    std::array<char, 16> buffer{};
    std::int64_t result = -1;
    if (mode == Wait::KernelRecvfrom) result = recvfrom_nid_postfix(receiver, buffer.data(), buffer.size(), 0, nullptr, nullptr);
    else if (mode == Wait::NetRecvfrom) result = sceNetRecvfrom(receiver, buffer.data(), buffer.size(), 0, nullptr, nullptr);
    else {
        NetEpollEvent ready{};
        result = sceNetEpollWait(epoll, &ready, 1, -1);
    }
    received.store(result);
    return nullptr;
}

int main(int argc, char** argv) {
    const std::string_view name = argc > 1 ? argv[1] : "";
    if (name == "--net-recvfrom") mode = Wait::NetRecvfrom;
    else if (name == "--net-epoll") mode = Wait::NetEpoll;
    else Require(name.empty() || name == "--kernel-recvfrom", "unknown mode");
    receiver = mode == Wait::KernelRecvfrom ? socket_nid_postfix(2, 2, 17) : sceNetSocket("raise-receiver", 2, 2, 17);
    const int sender = sceNetSocket("raise-sender", 2, 2, 17);
    Require(receiver >= 0 && sender >= 0, "create UDP sockets");
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    Require((mode == Wait::KernelRecvfrom ? bind_nid_postfix(receiver, address.data(), address.size()) :
        sceNetBind_nid_postfix(receiver, address.data(), address.size())) == 0, "bind receiver");
    std::uint32_t size = address.size();
    Require((mode == Wait::KernelRecvfrom ? getsockname_nid_postfix(receiver, address.data(), &size) :
        sceNetGetsockname(receiver, address.data(), &size)) == 0, "get receiver address");
    if (mode == Wait::NetEpoll) {
        epoll = sceNetEpollCreate("raise-epoll", 0);
        Require(epoll >= 0, "create epoll");
        NetEpollEvent registration{};
        registration.events = 1;
        Require(sceNetEpollControl(epoll, 1, receiver, &registration) == 0, "register receiver");
    }
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "install handler");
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
    Require((mode == Wait::KernelRecvfrom ? close_nid_postfix(receiver) : sceNetSocketClose(receiver)) == 0, "close receiver");
    Require(sceNetSocketClose(sender) == 0, "close sender");
}
