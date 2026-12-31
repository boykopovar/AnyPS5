#include "SceTypes.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

static constexpr int SigUsr1 = 30;
static constexpr int Raisers = 2;
static constexpr int RaisesPerRaiser = 500;
static constexpr int Raises = Raisers * RaisesPerRaiser;

static std::atomic<int> deliveries{0};
static std::atomic<bool> started{false};
static std::atomic<bool> stop{false};

static void Require(bool value) { if (!value) std::abort(); }

static void APS5_VABI Handler(int, void*) { deliveries.fetch_add(1); }

static void* APS5_VABI Spinning(void*) {
    started.store(true);
    while (!stop.load()) {}
    return nullptr;
}

int main() {
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0);
    Pthread target = nullptr;
    Require(scePthreadCreate(&target, nullptr, Spinning, nullptr, "spinning") == 0);
    while (!started.load()) std::this_thread::yield();
    const auto raise = [target] {
        for (int count = 0; count < RaisesPerRaiser; ++count) Require(sceKernelRaiseException(target, SigUsr1) == 0);
    };
    std::thread second(raise);
    raise();
    second.join();
    int delivered = deliveries.load();
    auto progress = std::chrono::steady_clock::now();
    while (delivered < Raises && std::chrono::steady_clock::now() - progress < std::chrono::seconds(10)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (deliveries.load() == delivered) continue;
        delivered = deliveries.load();
        progress = std::chrono::steady_clock::now();
    }
    std::printf("%d of %d raises delivered\n", delivered, Raises);
    std::fflush(stdout);
    if (delivered != Raises) std::_Exit(1);
    stop.store(true);
    Require(scePthreadJoin(target, nullptr) == 0);
    Require(deliveries.load() == Raises);
}
