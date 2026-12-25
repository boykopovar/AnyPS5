#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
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
static constexpr int Unset = -2;

static KernelEqueue equeue = 0;
static std::atomic<int> deliveries{0};
static std::atomic<bool> waiting{false};
static std::atomic<int> result{Unset};
static std::atomic<int> count{Unset};
static std::atomic<std::uintptr_t> ident{0};

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::fflush(stderr);
        std::_Exit(1);
    }
}

static void APS5_VABI Handler(int, void*) {
    deliveries.fetch_add(1);
}

static void* APS5_VABI Waiter(void*) {
    KernelEvent event{};
    int ready = Unset;
    waiting.store(true);
    const int returned = sceKernelWaitEqueue(equeue, &event, 1, &ready, nullptr);
    ident.store(sceKernelGetEventId(&event));
    count.store(ready);
    result.store(returned);
    return nullptr;
}

template <typename TCondition>
static bool Within2Seconds(TCondition condition) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!condition() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return condition();
}

template <typename TWake>
static void RaiseThenWake(int descriptor, TWake wake) {
    Require(sceKernelCreateEqueue(&equeue, "raise waiter") == 0, "create equeue");
    Require(sceKernelAddReadEvent(equeue, descriptor, 1, nullptr) == 0, "add read event");
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Waiter, nullptr, "equeue waiter") == 0, "create waiter");
    Require(Within2Seconds([] { return waiting.load(); }), "the waiter did not start");
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    for (int raise = 1; raise <= Raises; ++raise) {
        Require(sceKernelRaiseException(thread, SigUsr1) == 0, "raise");
        Require(Within2Seconds([&] { return deliveries.load() == raise; }), "the handler did not run while the thread waited on the equeue");
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        Require(result.load() == Unset, "the wait returned before its event");
    }
    Require(wake(), "make the descriptor readable");
    Require(Within2Seconds([] { return result.load() != Unset; }), "the wait missed its event");
    Require(scePthreadJoin(thread, nullptr) == 0, "join waiter");
    Require(result.load() == 0 && count.load() == 1 && ident.load() == static_cast<std::uintptr_t>(descriptor), "wait result");
    Require(sceKernelDeleteEqueue(equeue) == 0, "delete equeue");
}

static void WaitOnSocket() {
    const int receiver = socket_nid_postfix(2, 2, 17);
    const int sender = socket_nid_postfix(2, 2, 17);
    Require(receiver >= 0 && sender >= 0, "create UDP sockets");
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(bind_nid_postfix(receiver, address.data(), size) == 0, "bind receiver");
    Require(getsockname_nid_postfix(receiver, address.data(), &size) == 0, "get receiver address");
    const char message[] = "wake";
    RaiseThenWake(receiver, [&] { return sendto_nid_postfix(sender, message, sizeof(message), 0, address.data(), address.size()) == sizeof(message); });
    Require(close_nid_postfix(receiver) == 0 && close_nid_postfix(sender) == 0, "close sockets");
}

static void WaitOnPipe() {
    int pipes[2]{};
    Require(pipe_nid_postfix(pipes) == 0, "create pipe");
    RaiseThenWake(pipes[0], [&] { return write_nid_postfix(pipes[1], "w", 1) == 1; });
    Require(close_nid_postfix(pipes[0]) == 0 && close_nid_postfix(pipes[1]) == 0, "close pipe");
}

int main(int argc, char** argv) {
    const std::string_view mode = argc > 1 ? argv[1] : "--socket";
    Require(mode == "--socket" || mode == "--pipe", "unknown mode");
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "install handler");
    if (mode == "--socket") WaitOnSocket();
    else WaitOnPipe();
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "remove handler");
    return 0;
}
