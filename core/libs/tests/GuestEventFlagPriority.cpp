#include "SceTypes.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" int APS5_Test_GetEventFlagWaiterCount(KernelEventFlag handle);

static constexpr int SCE_OK = 0;
static constexpr std::uint32_t AttrFifo = 0x01;
static constexpr std::uint32_t AttrPriority = 0x02;
static constexpr std::uint32_t AttrMulti = 0x20;
static constexpr std::uint32_t WaitAnd = 0x01;
static constexpr std::uint32_t WaitOr = 0x02;
static constexpr std::uint32_t WaitClearAll = 0x10;

static void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "event flag priority: %s\n", message);
    std::fflush(stderr);
    std::_Exit(1);
}

static std::mutex wokenMutex;
static std::vector<int> woken;

struct Waiter {
    KernelEventFlag flag = nullptr;
    int name = 0;
    int priority = 0;
    std::uint64_t bits = 1;
    std::uint32_t mode = WaitOr | WaitClearAll;
    Pthread thread = nullptr;
    int result = -1;
};

static std::vector<int> Woken() {
    std::lock_guard lock(wokenMutex);
    return woken;
}

static void* APS5_VABI Wait(void* argument) {
    auto& waiter = *static_cast<Waiter*>(argument);
    Require(scePthreadSetprio(scePthreadSelf(), waiter.priority) == SCE_OK, "setting a priority failed");
    KernelUseconds timeout = 10000000;
    waiter.result = sceKernelWaitEventFlag(waiter.flag, waiter.bits, waiter.mode, nullptr, &timeout);
    std::lock_guard lock(wokenMutex);
    woken.push_back(waiter.name);
    return nullptr;
}

template <typename TCondition>
static bool Eventually(TCondition condition) {
    for (int i = 0; i < 5000 && !condition(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return condition();
}

static void ExpectOrder(std::uint32_t attribute, const std::vector<int>& expected, const char* message) {
    woken.clear();
    KernelEventFlag flag = nullptr;
    Require(sceKernelCreateEventFlag(&flag, "priority", attribute | AttrMulti, 0, nullptr) == SCE_OK, "creating the flag failed");
    Waiter waiters[]{{flag, 0, 700}, {flag, 1, 500}, {flag, 2, 600}, {flag, 3, 500}, {flag, 4, 400, 4, WaitAnd}};
    int queued = 0;
    for (auto& waiter : waiters) {
        Require(scePthreadCreate(&waiter.thread, nullptr, Wait, &waiter, "waiter") == SCE_OK, "creating a waiter failed");
        ++queued;
        Require(Eventually([&] { return APS5_Test_GetEventFlagWaiterCount(flag) == queued; }), "a waiter did not start to wait");
    }
    Require(scePthreadSetprio(waiters[0].thread, 400) == SCE_OK, "changing the priority of a queued waiter failed");
    for (std::size_t count = 1; count <= expected.size(); ++count) {
        Require(sceKernelSetEventFlag(flag, 1) == SCE_OK, "setting the flag failed");
        Require(Eventually([&] { return Woken().size() == count; }), "a set did not wake one waiter");
    }
    Require(Woken() == expected, message);
    Require(sceKernelSetEventFlag(flag, 4) == SCE_OK, "setting the last bit failed");
    for (auto& waiter : waiters) Require(scePthreadJoin(waiter.thread, nullptr) == SCE_OK && waiter.result == SCE_OK, "a waiter failed");
    Require(sceKernelDeleteEventFlag(flag) == SCE_OK, "deleting the flag failed");
}

int main() {
    ExpectOrder(AttrPriority, {1, 3, 2, 0}, "TH_PRIO did not wake the waiters by priority, equal ones in arrival order");
    ExpectOrder(AttrFifo, {0, 1, 2, 3}, "TH_FIFO did not wake the waiters in arrival order");
    ExpectOrder(0, {0, 1, 2, 3}, "no order attribute did not wake the waiters in arrival order");
    return 0;
}
