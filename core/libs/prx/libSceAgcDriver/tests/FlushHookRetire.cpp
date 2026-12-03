#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {

void Require(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::abort();
}

std::atomic<int> calls{0};
std::atomic<bool> entered{false};
std::atomic<bool> release{false};

void BlockingHook(std::uint64_t, std::size_t) {
    calls.fetch_add(1);
    entered.store(true);
    while (!release.load()) std::this_thread::yield();
}

void CountingHook(std::uint64_t, std::size_t) {
    calls.fetch_add(1);
}

}

int main() {
    namespace GuestMemory = AgcDriver::GuestMemory;
    GuestMemory::SetFlushHook(&BlockingHook);
    std::thread reader([] { GuestMemory::FlushGpuWrites(0x1000, 0x40); });
    while (!entered.load()) std::this_thread::yield();
    std::atomic<bool> retired{false};
    std::thread teardown([&] {
        GuestMemory::RetireFlushHook();
        retired.store(true);
        GuestMemory::FlushGpuWrites(0x3000, 0x40);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(!retired.load(), "retiring waits for a hook call in progress");
    release.store(true);
    reader.join();
    teardown.join();
    Require(retired.load(), "retiring returns once the call in progress has");
    Require(calls.load() == 2, "the retiring thread still reaches the hook");
    std::thread late([] { GuestMemory::FlushGpuWrites(0x2000, 0x40); });
    late.join();
    Require(calls.load() == 2, "other threads skip a retired hook");
    calls.store(0);
    GuestMemory::SetFlushHook(&CountingHook);
    std::thread again([] { GuestMemory::FlushGpuWrites(0x2000, 0x40); });
    again.join();
    Require(calls.load() == 1, "installing a hook ends the retirement");
    std::atomic<int> step{0};
    std::thread earlier([&] {
        GuestMemory::RetireFlushHook();
        step.store(1);
        while (step.load() != 2) std::this_thread::yield();
        GuestMemory::FlushGpuWrites(0x4000, 0x40);
    });
    while (step.load() != 1) std::this_thread::yield();
    calls.store(0);
    entered.store(false);
    release.store(false);
    std::thread installer([] { GuestMemory::SetFlushHook(&BlockingHook); });
    installer.join();
    step.store(2);
    while (!entered.load()) std::this_thread::yield();
    std::atomic<bool> retiredAgain{false};
    std::thread later([&] {
        GuestMemory::RetireFlushHook();
        retiredAgain.store(true);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(!retiredAgain.load(), "retiring waits for a call from a thread that retired the previous hook");
    release.store(true);
    earlier.join();
    later.join();
    Require(retiredAgain.load() && calls.load() == 1, "the replacement hook ran once and its retirement returned");
    GuestMemory::SetFlushHook(nullptr);
    std::puts("flush hook retire: ok");
}
