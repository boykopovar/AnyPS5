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
static constexpr int Eintr = 4;
static constexpr int Eagain = 35;
static constexpr int Interruptions = 3;
#ifdef _WIN32
static constexpr int RaisesPerInterruption = 1;
#else
static constexpr int RaisesPerInterruption = 4;
#endif
static constexpr auto BlockedTime = std::chrono::milliseconds(105);
static constexpr short Readable = 1;

static std::string_view mode;
static int receiver = -1;
static std::atomic<int> deliveries{0};
static std::atomic<int> interruptions{0};
static std::atomic<bool> waiting{false};
static std::atomic<bool> finish{false};
static std::atomic<int> result{-2};

static void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%.*s: %s\n", static_cast<int>(mode.size()), mode.data(), message);
        std::exit(1);
    }
}

static bool WithoutDescriptors() {
    return mode == "--poll-empty" || mode == "--select-empty";
}

static void APS5_VABI Handler(int, void*) {
    *__error_nid_postfix() = Eagain;
    deliveries.fetch_add(1);
}

static int WaitOnce() {
    if (mode == "--poll-empty") return poll_nid_postfix(nullptr, 0, 60000);
    if (mode == "--select-empty") return select_nid_postfix(0, nullptr, nullptr, nullptr, nullptr);
    if (mode == "--poll") {
        GuestPollDescriptor entry{receiver, Readable, 0};
        return poll_nid_postfix(&entry, 1, -1);
    }
    std::array<std::uint64_t, 16> set{};
    const auto word = static_cast<std::size_t>(receiver) / 64;
    const auto bit = std::uint64_t{1} << (receiver % 64);
    set[word] = bit;
    int ready = 0;
    if (mode == "--select") ready = select_nid_postfix(receiver + 1, set.data(), nullptr, nullptr, nullptr);
    else {
        GuestSignalSet mask{};
        ready = pselect_nid_postfix(receiver + 1, set.data(), nullptr, nullptr, nullptr, mode == "--pselect-mask" ? &mask : nullptr);
    }
    const int error = *__error_nid_postfix();
    Require(set[word] == bit, "the call changed its descriptor set");
    *__error_nid_postfix() = error;
    return ready;
}

static void* APS5_VABI Waiter(void*) {
    waiting.store(true);
    for (;;) {
        const int ready = WaitOnce();
        if (ready < 0) {
            Require(*__error_nid_postfix() == Eintr, "the call failed with an error other than EINTR");
            interruptions.fetch_add(1);
            if (!finish.load()) continue;
        }
        result.store(ready);
        return nullptr;
    }
}

template <typename TCondition>
static bool Within(std::chrono::milliseconds limit, TCondition condition) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!condition() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return condition();
}

int main(int argc, char** argv) {
    mode = argc > 1 ? argv[1] : "--poll";
    Require(WithoutDescriptors() || mode == "--poll" || mode == "--select" || mode == "--pselect" || mode == "--pselect-mask", "unknown mode");
    receiver = socket_nid_postfix(2, 2, 17);
    const int sender = socket_nid_postfix(2, 2, 17);
    Require(receiver >= 0 && sender >= 0, "create UDP sockets");
    std::array<std::uint8_t, 16> address{16, 2, 0, 0, 127, 0, 0, 1};
    std::uint32_t size = address.size();
    Require(bind_nid_postfix(receiver, address.data(), size) == 0, "bind receiver");
    Require(getsockname_nid_postfix(receiver, address.data(), &size) == 0, "get receiver address");
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "install handler");
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Waiter, nullptr, "poll waiter") == 0, "create waiter");
    while (!waiting.load()) std::this_thread::yield();
    int raised = 0;
    for (int interruption = 1; interruption <= Interruptions; ++interruption) {
        for (int attempt = 0; attempt < RaisesPerInterruption && interruptions.load() < interruption; ++attempt) {
            std::this_thread::sleep_for(BlockedTime);
            Require(result.load() == -2 && interruptions.load() == interruption - 1, "the call returned before the raise");
            if (interruption == Interruptions && WithoutDescriptors()) finish.store(true);
            Require(sceKernelRaiseException(thread, SigUsr1) == 0, "raise");
            ++raised;
            Require(Within(std::chrono::seconds(2), [&] { return deliveries.load() == raised; }), "the handler did not run while the thread was blocked");
            Within(std::chrono::seconds(1), [&] { return interruptions.load() == interruption; });
        }
        Require(interruptions.load() == interruption, "the call did not return EINTR after the handler ran");
    }
    if (!WithoutDescriptors()) {
        const char message[] = "wake";
        Require(sendto_nid_postfix(sender, message, sizeof(message), 0, address.data(), size) == sizeof(message), "send datagram");
    }
    Require(scePthreadJoin(thread, nullptr) == 0, "join waiter");
    Require(result.load() == (WithoutDescriptors() ? -1 : 1), "the last call's result");
    Require(deliveries.load() == raised, "handler count");
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "remove handler");
    Require(close_nid_postfix(receiver) == 0 && close_nid_postfix(sender) == 0, "close sockets");
}
