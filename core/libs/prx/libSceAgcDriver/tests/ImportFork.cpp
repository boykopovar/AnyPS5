#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libkernel_sys/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#ifndef _WIN32
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

constexpr int ChildExit = 80;

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "gpu import fork: %s\n", message);
    std::abort();
}

void WaitFor(const std::atomic<bool>& flag) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!flag.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline)
        std::this_thread::yield();
    Require(flag.load(std::memory_order_acquire), "timed out waiting for the import worker");
}

#ifndef _WIN32
std::atomic<bool> importPinnedEntered{false};
std::atomic<bool> importPinnedRelease{false};
std::atomic<bool> importPinWaiterCalled{false};

void PausePinnedImport() {
    importPinnedEntered.store(true, std::memory_order_release);
    while (!importPinnedRelease.load(std::memory_order_acquire)) std::this_thread::yield();
}

bool OpenImportGate(std::uintptr_t, std::size_t) {
    importPinWaiterCalled.store(true, std::memory_order_release);
    importPinnedRelease.store(true, std::memory_order_release);
    return false;
}

void RunPromotedImportFork() {
    void* block = GuestHeap::GuestHeapAllocate_nid_postfix(64);
    Require(block != nullptr, "allocating the imported guest block");
    GuestAllocations::Mapped mapped;
    {
        const auto range = GuestAllocations::GuestAllocationsLookup_nid_postfix(reinterpret_cast<std::uintptr_t>(block), false);
        Require(range != nullptr, "looking up the mapped range");
        mapped.push_back(range);
    }
    AgcDriver::Graphics::Context context{};
    context.hostImportAlignment = 64;
    importPinnedEntered.store(false, std::memory_order_release);
    importPinnedRelease.store(false, std::memory_order_release);
    importPinWaiterCalled.store(false, std::memory_order_release);
    AgcDriver::Graphics::SetImportPinnedHookForTests(&PausePinnedImport);
    std::thread importer([&] {
        static_cast<void>(AgcDriver::Graphics::ImportMappedRanges(context, mapped, GuestAllocations::GuestAllocationsGeneration_nid_postfix(), false));
    });
    WaitFor(importPinnedEntered);
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(&OpenImportGate);
    const int child = fork_nid_postfix();
    if (child == 0) ::_exit(ChildExit);
    importPinnedRelease.store(true, std::memory_order_release);
    importer.join();
    AgcDriver::Graphics::SetImportPinnedHookForTests(nullptr);
    GuestAllocations::GuestAllocationsSetPinWaiter_nid_postfix(nullptr);
    Require(child > 0, "forking with a promoted import");
    int status = 0;
    Require(waitpid_nid_postfix(child, &status, 0) == child, "reaping the promoted import child");
    Require(WIFEXITED(status) && WEXITSTATUS(status) == ChildExit, "promoted import child exit status");
    Require(importPinWaiterCalled.load(std::memory_order_acquire), "fork did not wait for the promoted import reference");
    GuestHeap::GuestHeapFree_nid_postfix(block);
}

std::atomic<bool> importsHeld{false};
std::atomic<bool> importsRelease{false};

void RunImportsMutexChild() {
    importsHeld.store(false, std::memory_order_release);
    importsRelease.store(false, std::memory_order_release);
    std::thread holding([] {
        AgcDriver::Graphics::LockHostImportsForTests();
        importsHeld.store(true, std::memory_order_release);
        while (!importsRelease.load(std::memory_order_acquire)) std::this_thread::yield();
        AgcDriver::Graphics::UnlockHostImportsForTests();
    });
    WaitFor(importsHeld);
    const int child = fork_nid_postfix();
    if (child == 0) {
        static_cast<void>(AgcDriver::Graphics::HostImportFramesEnded());
        ::_exit(ChildExit);
    }
    importsRelease.store(true, std::memory_order_release);
    holding.join();
    Require(child > 0, "forking while another thread holds the imports mutex");
    int status = 0;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    for (;;) {
        const int waited = waitpid_nid_postfix(child, &status, WNOHANG);
        if (waited == child) break;
        if (waited < 0 || std::chrono::steady_clock::now() >= deadline) {
            ::kill(child, SIGKILL);
            Require(waitpid_nid_postfix(child, &status, 0) == child, "reaping the blocked imports mutex child");
            Require(false, "the fork child could not acquire the imports mutex");
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    Require(WIFEXITED(status) && WEXITSTATUS(status) == ChildExit, "imports mutex child exit status");
}
#endif

}

int main() {
#ifndef _WIN32
    RunPromotedImportFork();
    RunImportsMutexChild();
    std::puts("gpu import fork checks passed");
#else
    std::puts("gpu import fork checks skipped on Windows");
#endif
    return 0;
}
