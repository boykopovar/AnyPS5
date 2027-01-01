#include "prx/libSceAgcDriver/Eq/include/Event.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/KernelErrors.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <set>
#include <source_location>
#include <vector>

namespace {

constexpr KernelEqueue Kept = 1;
constexpr KernelEqueue Reopened = 2;
constexpr KernelEqueue FirstClosed = 100;
constexpr KernelEqueue ClosedCount = 1000;
constexpr int ComputeQueue = 0x20;

std::set<KernelEqueue> g_open;
std::vector<KernelEqueue> g_triggered;
std::function<void()> g_afterTrigger;
std::byte g_queueStorage{};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "closed equeue registration check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::exit(1);
}

std::vector<KernelEqueue> Deliver(std::uint32_t queue) {
    g_triggered.clear();
    AgcDriverDeliverEopInterrupt(queue, 0);
    return g_triggered;
}

void Open(KernelEqueue eq, int id) {
    g_open.insert(eq);
    Require(sceAgcDriverAddEqEvent(eq, id, nullptr) == 0);
}

}

KernelEqueueRef EqueuePin_nid_postfix(KernelEqueue eq) {
    if (!g_open.contains(eq)) return {};
    return KernelEqueueRef(KernelEqueueRef{}, reinterpret_cast<KernelEqueuePrivate*>(&g_queueStorage));
}

int APS5_VABI EqueueAddEvent_nid_postfix(KernelEqueue eq, const KernelEqueueEvent&) {
    return g_open.contains(eq) ? EQUEUE_OK : SCE_KERNEL_ERROR_EBADF;
}

int APS5_VABI EqueueTriggerEvent_nid_postfix(KernelEqueue eq, uintptr_t, int16_t, void*) {
    g_triggered.push_back(eq);
    const int result = g_open.contains(eq) ? EQUEUE_OK : SCE_KERNEL_ERROR_EBADF;
    if (g_afterTrigger) g_afterTrigger();
    return result;
}

int APS5_VABI EqueueDeleteEvent_nid_postfix(KernelEqueue eq, uintptr_t, int16_t) {
    return g_open.contains(eq) ? EQUEUE_OK : SCE_KERNEL_ERROR_EBADF;
}

int main() {
    using Queues = std::vector<KernelEqueue>;

    Open(Kept, 0);
    Open(Kept, ComputeQueue);
    for (KernelEqueue eq = FirstClosed; eq < FirstClosed + ClosedCount; ++eq) {
        Open(eq, 0);
        Open(eq, ComputeQueue);
        g_open.erase(eq);
    }
    Require(std::ranges::count(Deliver(0), Kept) == 1);
    Require(Deliver(0) == Queues{Kept});
    Require(Deliver(ComputeQueue) == Queues{Kept});

    Open(Reopened, 0);
    g_open.erase(Reopened);
    g_afterTrigger = [] {
        if (g_triggered.back() == Reopened && !g_open.contains(Reopened)) Open(Reopened, 0);
    };
    Require(Deliver(0) == Queues{Kept, Reopened});
    g_afterTrigger = nullptr;
    Require(Deliver(0) == Queues{Kept, Reopened});

    Require(sceAgcDriverDeleteEqEvent(Kept, 0) == 0);
    Require(Deliver(0) == Queues{Reopened});
    Require(Deliver(ComputeQueue) == Queues{Kept});
    return 0;
}
