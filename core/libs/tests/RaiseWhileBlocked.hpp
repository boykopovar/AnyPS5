#pragma once

#include <winsock2.h>
#include <windows.h>

#include "SceTypes.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <thread>
#include <utility>

namespace RaiseWhileBlocked {

constexpr int SigUsr1 = 30;
constexpr int Raises = 5;
constexpr auto DeliveryLimit = std::chrono::seconds(2);
constexpr auto EnterTime = std::chrono::milliseconds(200);

inline std::atomic<int> deliveries{0};

struct BlockedCall {
    std::function<void()> call;
    std::atomic<bool> entered{false};
    std::atomic<bool> returned{false};
};

inline void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::fflush(stderr);
    TerminateProcess(GetCurrentProcess(), 1);
}

inline void APS5_VABI Handler(int, void*) {
    deliveries.fetch_add(1);
}

inline void* APS5_VABI Enter(void* argument) {
    auto& blocked = *static_cast<BlockedCall*>(argument);
    blocked.entered.store(true);
    blocked.call();
    blocked.returned.store(true);
    return nullptr;
}

inline void Run(std::function<void()> call, const std::function<void()>& release) {
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0, "sceKernelInstallExceptionHandler failed");
    BlockedCall blocked{std::move(call)};
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, Enter, &blocked, "blocked in a call") == 0, "scePthreadCreate failed");
    while (!blocked.entered.load()) std::this_thread::yield();
    std::this_thread::sleep_for(EnterTime);
    for (int raise = 1; raise <= Raises; ++raise) {
        Require(!blocked.returned.load(), "the call returned before its release");
        Require(sceKernelRaiseException(thread, SigUsr1) == 0, "sceKernelRaiseException failed");
        const auto deadline = std::chrono::steady_clock::now() + DeliveryLimit;
        while (deliveries.load() < raise) {
            Require(std::chrono::steady_clock::now() < deadline, "a raise did not reach the blocked thread");
            std::this_thread::yield();
        }
    }
    std::this_thread::sleep_for(EnterTime);
    Require(!blocked.returned.load(), "a raise ended the call");
    release();
    Require(scePthreadJoin(thread, nullptr) == 0, "scePthreadJoin failed");
    Require(deliveries.load() == Raises, "a raise ran the handler twice");
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "sceKernelRemoveExceptionHandler failed");
    std::printf("%d raises reached the blocked thread\n", Raises);
}

}
