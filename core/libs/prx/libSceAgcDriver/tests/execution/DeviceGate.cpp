#include "prx/libSceAgcDriver/Execution/include/Driver/DeviceAccess.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::VulkanDevice;
using AgcDriver::DriverDetail::DevicePointer;
using AgcDriver::DriverDetail::DeviceUseGate;
using namespace std::chrono_literals;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

bool Within(const std::atomic<bool>& flag, std::chrono::milliseconds limit) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!flag.load()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

bool StaysFalse(const std::atomic<bool>& flag) {
    std::this_thread::sleep_for(60ms);
    return !flag.load();
}

void SharedHoldersOverlap() {
    DeviceUseGate gate;
    constexpr int holders = 4;
    std::atomic<int> inside{0};
    std::atomic<int> peak{0};
    std::atomic<bool> release{false};
    std::vector<std::thread> pool;
    for (int index = 0; index < holders; ++index) pool.emplace_back([&] {
        std::shared_lock lock(gate);
        const int now = inside.fetch_add(1) + 1;
        int seen = peak.load();
        while (now > seen && !peak.compare_exchange_weak(seen, now)) {}
        while (!release.load()) std::this_thread::sleep_for(1ms);
        inside.fetch_sub(1);
    });
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    while (inside.load() < holders && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(1ms);
    release.store(true);
    for (auto& thread : pool) thread.join();
    Require(peak.load() == holders, "shared holders overlapped " + std::to_string(peak.load()) + " at a time instead of " + std::to_string(holders));
}

void ReplacementWaitsForUsers() {
    DeviceUseGate gate;
    gate.lock_shared();
    std::atomic<bool> replacing{false};
    std::atomic<bool> replaced{false};
    std::thread writer([&] {
        replacing.store(true);
        std::unique_lock lock(gate);
        replaced.store(true);
    });
    Require(Within(replacing, 5s), "the replacing thread did not start");
    Require(StaysFalse(replaced), "a replacement ran while a user held the gate");
    gate.unlock_shared();
    Require(Within(replaced, 5s), "a replacement did not run after the last user left");
    writer.join();
}

void ReplacementBlocksNewUsers() {
    DeviceUseGate gate;
    gate.lock_shared();
    std::atomic<bool> writerEntered{false};
    std::atomic<bool> writerDone{false};
    std::atomic<bool> lateUserEntered{false};
    std::atomic<bool> lateUserEarly{false};
    std::atomic<bool> writerMayLeave{false};
    std::thread writer([&] {
        std::unique_lock lock(gate);
        writerEntered.store(true);
        while (!writerMayLeave.load()) std::this_thread::sleep_for(1ms);
        writerDone.store(true);
    });
    const auto waiting = std::chrono::steady_clock::now() + 5s;
    while (!gate.ReplacementPending() && std::chrono::steady_clock::now() < waiting) std::this_thread::sleep_for(1ms);
    Require(gate.ReplacementPending(), "the replacement did not start waiting for the current user");
    std::thread late([&] {
        std::shared_lock lock(gate);
        if (!writerDone.load()) lateUserEarly.store(true);
        lateUserEntered.store(true);
    });
    Require(StaysFalse(lateUserEntered), "a user entered while a replacement was waiting for the current users");
    gate.unlock_shared();
    Require(Within(writerEntered, 5s), "the replacement did not run once the current user left");
    Require(StaysFalse(lateUserEntered), "a user entered during a replacement");
    writerMayLeave.store(true);
    Require(Within(lateUserEntered, 5s), "a user stayed blocked after the replacement finished");
    writer.join();
    late.join();
    Require(!lateUserEarly.load(), "a user entered while a replacement was in progress");
}

void ReplacementsExclude() {
    DeviceUseGate gate;
    gate.lock();
    std::atomic<bool> second{false};
    std::thread other([&] {
        std::unique_lock lock(gate);
        second.store(true);
    });
    Require(StaysFalse(second), "two replacements ran at once");
    gate.unlock();
    Require(Within(second, 5s), "a second replacement stayed blocked");
    other.join();
}

void StressKeepsExclusion() {
    DeviceUseGate gate;
    std::atomic<int> users{0};
    std::atomic<int> replacers{0};
    std::atomic<bool> broken{false};
    std::atomic<std::uint64_t> entries{0};
    std::atomic<std::uint64_t> replacements{0};
    std::atomic<bool> stop{false};
    std::vector<std::thread> pool;
    for (int index = 0; index < 4; ++index) pool.emplace_back([&] {
        while (!stop.load()) {
            std::shared_lock lock(gate);
            users.fetch_add(1);
            if (replacers.load() != 0) broken.store(true);
            entries.fetch_add(1);
            users.fetch_sub(1);
        }
    });
    for (int index = 0; index < 2; ++index) pool.emplace_back([&] {
        while (!stop.load()) {
            std::unique_lock lock(gate);
            if (replacers.fetch_add(1) != 0 || users.load() != 0) broken.store(true);
            replacements.fetch_add(1);
            replacers.fetch_sub(1);
            lock.unlock();
            std::this_thread::sleep_for(100us);
        }
    });
    const auto deadline = std::chrono::steady_clock::now() + 1500ms;
    while (std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(5ms);
    stop.store(true);
    for (auto& thread : pool) thread.join();
    Require(!broken.load(), "a user and a replacement or two replacements overlapped");
    Require(entries.load() > 0 && replacements.load() > 0, "the stress made no progress: " + std::to_string(entries.load()) + " uses, " + std::to_string(replacements.load()) + " replacements");
}

void PointerAgrees() {
    DevicePointer pointer;
    Require(!pointer && pointer == nullptr && pointer.Load() == nullptr, "an empty pointer reported a device");
    auto* raw = reinterpret_cast<VulkanDevice*>(0x1000);
    const auto first = std::shared_ptr<VulkanDevice>(std::shared_ptr<void>(new int(0)), raw);
    pointer = first;
    Require(static_cast<bool>(pointer) && !(pointer == nullptr), "a stored device was not reported");
    Require(pointer.Load() == first && pointer.operator->() == raw, "a stored device was not returned by Load and the arrow");
    std::shared_ptr<VulkanDevice> converted = pointer;
    Require(converted == first, "the conversion to a shared pointer returned another device");
    auto* other = reinterpret_cast<VulkanDevice*>(0x2000);
    const auto second = std::shared_ptr<VulkanDevice>(std::shared_ptr<void>(new int(0)), other);
    pointer = second;
    Require(pointer.Load() == second && pointer.operator->() == other, "a replaced device was not returned");
    Require(first.use_count() == 1 || first.use_count() == 2, "the replaced device is still retained");
    pointer.Reset();
    Require(!pointer && pointer == nullptr && pointer.Load() == nullptr && pointer.operator->() == nullptr, "a reset pointer reported a device");
    pointer = nullptr;
    Require(pointer == nullptr, "assigning null kept a device");
}

void PointerSwitchesUnderReaders() {
    DevicePointer pointer;
    auto* first = reinterpret_cast<VulkanDevice*>(0x1000);
    auto* second = reinterpret_cast<VulkanDevice*>(0x2000);
    const auto a = std::shared_ptr<VulkanDevice>(std::shared_ptr<void>(new int(0)), first);
    const auto b = std::shared_ptr<VulkanDevice>(std::shared_ptr<void>(new int(0)), second);
    pointer = a;
    std::atomic<bool> stop{false};
    std::atomic<bool> broken{false};
    std::vector<std::thread> pool;
    for (int index = 0; index < 3; ++index) pool.emplace_back([&] {
        while (!stop.load()) {
            const auto loaded = pointer.Load();
            auto* arrow = pointer.operator->();
            if (loaded.get() != first && loaded.get() != second) broken.store(true);
            if (arrow != first && arrow != second) broken.store(true);
            if (!pointer) broken.store(true);
            std::this_thread::yield();
        }
    });
    for (int index = 0; index < 4000; ++index) pointer = (index & 1) ? a : b;
    stop.store(true);
    for (auto& thread : pool) thread.join();
    Require(!broken.load(), "a reader saw a device that was never stored");
}

void ConcurrentAssignmentsAgree() {
    for (int round = 0; round < 200; ++round) {
        DevicePointer pointer;
        auto* first = reinterpret_cast<VulkanDevice*>(0x1000);
        auto* second = reinterpret_cast<VulkanDevice*>(0x2000);
        const auto a = std::shared_ptr<VulkanDevice>(std::shared_ptr<void>(new int(0)), first);
        const auto b = std::shared_ptr<VulkanDevice>(std::shared_ptr<void>(new int(0)), second);
        std::atomic<bool> go{false};
        std::thread one([&] {
            while (!go.load()) {}
            for (int index = 0; index < 50; ++index) pointer = a;
        });
        std::thread two([&] {
            while (!go.load()) {}
            for (int index = 0; index < 50; ++index) pointer = b;
        });
        go.store(true);
        one.join();
        two.join();
        Require(pointer.Load().get() == pointer.operator->(), "concurrent assignments left the arrow and Load on different devices");
        Require(static_cast<bool>(pointer) && !(pointer == nullptr), "concurrent assignments left no device");
    }
}

}

int main() {
    try {
        SharedHoldersOverlap();
        ReplacementWaitsForUsers();
        ReplacementBlocksNewUsers();
        ReplacementsExclude();
        StressKeepsExclusion();
        PointerAgrees();
        PointerSwitchesUnderReaders();
        ConcurrentAssignmentsAgree();
        std::cout << "The device gate and pointer kept their exclusion and visibility rules\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
