#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <mutex>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr std::uint32_t Threads = 8;
constexpr std::uint32_t Side = 256;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t TileR64KBX = 0x1b;
constexpr std::uint32_t Type2D = 9;
constexpr std::size_t BlockBytes = 0x60000;
constexpr std::size_t Images = 8;

std::atomic<std::uint32_t> registryChurnFlushes{0};
std::atomic<std::uintptr_t> registryChurnAddress{0};
std::atomic<bool> registryChurnFirstFlush{false};
std::atomic<bool> registryChurnWaiterQueued{false};
std::atomic<bool> registryChurnReleaseWaiter{false};
std::atomic<bool> registryChurnWaiterAcquired{false};
std::atomic<std::chrono::steady_clock::rep> registryChurnInvalidatedAt{0};

void RegistryChurnSelected() {
    if (registryChurnFlushes.fetch_add(1, std::memory_order_relaxed) != 0) return;
    GuestAllocations::GuestAllocationsInvalidate_nid_postfix(registryChurnAddress.load(std::memory_order_relaxed), 0x1000);
    registryChurnInvalidatedAt.store(std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
    registryChurnFirstFlush.store(true, std::memory_order_release);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!registryChurnWaiterQueued.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
}

alignas(256) constexpr std::array<std::uint32_t, 7> StoreCode{
    0x7e040300, 0x7e060280, 0x7e0202ff, 0x12345678u, 0xf0200108, 0x00020102, 0xbf810000,
};

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("idle store resume: " + what);
}

std::array<std::uint32_t, 8> TextureDescriptor(const std::uint32_t* texels) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((Side - 1u) & 3u) << 30u),
        ((Side - 1u) >> 2u) | ((Side - 1u) << 14u),
        0xfacu | (TileR64KBX << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

std::vector<std::uint32_t> StoreCommands(const std::uint32_t* texels) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto texture = TextureDescriptor(texels);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    std::vector<std::uint32_t> words;
    const auto registers = [&](const std::uint32_t first, const std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{Threads, 1, 1};
    registers(0x207, shape);
    const auto address = reinterpret_cast<std::uintptr_t>(StoreCode.data());
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{static_cast<std::uint32_t>(userData.size()) << 1u};
    registers(0x213, resource);
    registers(0x240, userData);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x41u});
    return words;
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_NO_OPPORTUNISTIC_REAP", "1");
#else
    setenv("APS5_NO_OPPORTUNISTIC_REAP", "1", 1);
#endif
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        std::vector<std::uint32_t> storage((Images * BlockBytes + 0x10000u) / 4u);
        struct ShutdownGuard {
            ~ShutdownGuard() { try { AgcDriverShutdown_nid_postfix(); } catch (...) {} }
        } shutdown;
        auto* first = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(storage.data()) + 0xffffu) & ~std::uintptr_t{0xffffu});
        std::vector<std::uint32_t> churnStorage(0x20000u / sizeof(std::uint32_t));
        auto* churn = reinterpret_cast<std::uint32_t*>((reinterpret_cast<std::uintptr_t>(churnStorage.data()) + 0xffffu) & ~std::uintptr_t{0xffffu});
        {
            GuestAllocations::Mutation mutation;
            mutation.Add(first, Images * BlockBytes, true, true, true);
            mutation.Add(churn, 0x1000, true, true, false);
        }
        const auto submit = [](std::vector<std::uint32_t>& words) {
            Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
            check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
        };
        const auto within = [](const auto& done, std::chrono::milliseconds limit) {
            const auto deadline = std::chrono::steady_clock::now() + limit;
            while (!done() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return done();
        };
        const auto dormant = [] { return AgcDriver::DriverDetail::queue0Dormant.load(std::memory_order_relaxed) && AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding() == 0; };
        const auto pending = [] { return AgcDriver::Graphics::StorageTexture::AnyPending(); };

        std::vector<std::vector<std::uint32_t>> stores;
        for (std::size_t image = 0; image < Images; ++image) stores.push_back(StoreCommands(first + image * (BlockBytes / 4u)));
        for (auto& store : stores) submit(store);
        check(within([&] { return pending() && dormant(); }, std::chrono::seconds(2)), "queue 0 did not wait over the pending storage results");

        auto& gpuMutex = AgcDriver::GuestMemory::GpuMutex();
        bool handedOff = false;
        for (int round = 0; round < 40 && !handedOff; ++round) {
            if (!pending()) {
                for (auto& store : stores) submit(store);
                check(within([&] { return pending() && dormant(); }, std::chrono::seconds(2)), "queue 0 did not wait over storage results submitted again");
            }
            gpuMutex.lock();
            if (!pending() || !within([&] { return gpuMutex.Waiters() == 1; }, std::chrono::milliseconds(300))
                || AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding() != 0) {
                gpuMutex.unlock();
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
                continue;
            }
            std::atomic<int> first{-1};
            std::atomic<std::uint32_t> waitersAtFirst{0};
            std::atomic<bool> pendingAtFirst{false};
            std::atomic<bool> release{false};
            const auto blocked = [&](int index) {
                std::lock_guard held(gpuMutex);
                int none = -1;
                if (!first.compare_exchange_strong(none, index)) return;
                pendingAtFirst.store(pending(), std::memory_order_relaxed);
                waitersAtFirst.store(gpuMutex.Waiters(), std::memory_order_release);
                while (!release.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::microseconds(100));
            };
            std::thread one(blocked, 0);
            std::thread two(blocked, 1);
            const bool counted = within([&] { return gpuMutex.Waiters() >= 3; }, std::chrono::seconds(2));
            const bool alone = gpuMutex.Waiters() == 3;
            gpuMutex.unlock();
            const bool held = within([&] { return waitersAtFirst.load(std::memory_order_acquire) != 0; }, std::chrono::seconds(2));
            bool returned = false;
            const bool yielded = counted && alone && held && waitersAtFirst.load() == 1 && pendingAtFirst.load();
            if (yielded) {
                const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(25);
                while (!returned && std::chrono::steady_clock::now() < until) {
                    returned = gpuMutex.Waiters() > 1;
                    std::this_thread::sleep_for(std::chrono::microseconds(200));
                }
            }
            release.store(true, std::memory_order_release);
            one.join();
            two.join();
            check(counted, "queue 0 and two threads were not all counted as blocked on the GPU mutex");
            check(held, "neither blocked thread took the GPU mutex after it was released");
            check(!returned, "queue 0 came back for the GPU mutex while a thread blocked on it since before the store yielded had not had it");
            handedOff = yielded;
        }
        check(handedOff, "queue 0 never stored a piece ahead of two threads blocked on the GPU mutex");
        check(within([&] { return !pending(); }, std::chrono::seconds(2)), "the idle store did not resume after the blocked threads had the GPU mutex");

        bool quietWindowObserved = false;
        bool churnMapped = true;
        const auto quietRoundsDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        const auto quietRoundsLeft = [&] {
            return std::clamp(std::chrono::duration_cast<std::chrono::milliseconds>(quietRoundsDeadline - std::chrono::steady_clock::now()),
                std::chrono::milliseconds(0), std::chrono::milliseconds(2000));
        };
        for (int round = 0; round < 40 && !quietWindowObserved && std::chrono::steady_clock::now() < quietRoundsDeadline; ++round) {
            if (!churnMapped) {
                GuestAllocations::Mutation mutation;
                mutation.Add(churn, 0x1000, true, true, false);
                churnMapped = true;
            }
            for (auto& store : stores) submit(store);
            if (!within([&] { return pending() && dormant(); }, quietRoundsLeft())) {
                check(within([&] { return !pending(); }, std::chrono::seconds(2)), "storage results submitted for the registry-churn handoff stayed pending while queue 0 was not waiting over them");
                continue;
            }
            registryChurnFlushes.store(0, std::memory_order_relaxed);
            registryChurnAddress.store(reinterpret_cast<std::uintptr_t>(churn), std::memory_order_relaxed);
            registryChurnFirstFlush.store(false, std::memory_order_relaxed);
            registryChurnWaiterQueued.store(false, std::memory_order_relaxed);
            registryChurnReleaseWaiter.store(false, std::memory_order_relaxed);
            registryChurnWaiterAcquired.store(false, std::memory_order_relaxed);
            AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(&RegistryChurnSelected);
            std::thread registryWaiter;
            const bool firstFlushSelected = within([&] { return registryChurnFirstFlush.load(std::memory_order_acquire); }, std::chrono::seconds(2));
            bool waiterCounted = false;
            bool waiterAcquired = false;
            bool resumedTooEarly = false;
            if (firstFlushSelected) {
                registryWaiter = std::thread([&] {
                    std::lock_guard held(gpuMutex);
                    registryChurnWaiterAcquired.store(true, std::memory_order_release);
                    while (!registryChurnReleaseWaiter.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::microseconds(100));
                });
                waiterCounted = within([&] { return gpuMutex.Waiters() == 1; }, std::chrono::seconds(2));
                registryChurnWaiterQueued.store(true, std::memory_order_release);
                waiterAcquired = within([&] { return registryChurnWaiterAcquired.load(std::memory_order_acquire); }, std::chrono::seconds(2));
                if (waiterAcquired) {
                    {
                        GuestAllocations::Mutation mutation;
                        mutation.Remove(churn);
                    }
                    churnMapped = false;
                    const auto removedAt = std::chrono::steady_clock::now();
                    const auto invalidatedAt = std::chrono::steady_clock::time_point{std::chrono::steady_clock::duration{registryChurnInvalidatedAt.load(std::memory_order_relaxed)}};
                    const bool removedBeforeQuiet = removedAt - invalidatedAt < std::chrono::milliseconds(48);
                    const auto checkAt = removedAt + std::chrono::milliseconds(48);
                    auto lastSampleAt = std::chrono::steady_clock::time_point{};
                    std::size_t quietWindowSamples = 0;
                    bool committerWaited = false;
                    while (removedBeforeQuiet && std::chrono::steady_clock::now() < checkAt) {
                        const auto waiters = gpuMutex.Waiters();
                        const bool committerBusy = waiters != 0 && AgcDriver::DriverDetail::DrawPipeline::Queue0().Outstanding() != 0;
                        const auto observedAt = std::chrono::steady_clock::now();
                        if (observedAt >= checkAt) break;
                        ++quietWindowSamples;
                        lastSampleAt = observedAt;
                        if (committerBusy) committerWaited = true;
                        else if (waiters != 0) resumedTooEarly = true;
                    }
                    quietWindowObserved = quietWindowSamples != 0 && !committerWaited
                        && checkAt - lastSampleAt <= std::chrono::microseconds(100);
                    registryChurnReleaseWaiter.store(true, std::memory_order_release);
                    registryWaiter.join();
                }
            }
            registryChurnWaiterQueued.store(true, std::memory_order_release);
            registryChurnReleaseWaiter.store(true, std::memory_order_release);
            if (registryWaiter.joinable()) registryWaiter.join();
            AgcDriver::Graphics::StorageTexture::SetFlushSelectedHookForTest(nullptr);
            check(firstFlushSelected && waiterCounted && waiterAcquired, "registry-churn handoff did not reach the blocked GPU mutex waiter");
            check(!resumedTooEarly, "queue 0 attempted to resume the idle store before the guest allocation registry had been quiet for 50 ms");
            check(within([&] { return !pending(); }, std::chrono::seconds(2)), "the idle store did not resume after the guest allocation registry settled");
        }
        check(quietWindowObserved, "no registry-churn round in 40 rounds or 8 s changed the registry again within the quiet period and then observed the GPU-mutex waiters continuously until the check time while the queue 0 draw committer had nothing outstanding");

        for (auto& store : stores) submit(store);
        check(within([&] { return pending() && dormant(); }, std::chrono::seconds(2)), "queue 0 did not wait over the storage results submitted for the contended store");

        std::atomic<bool> contend{true};
        std::atomic<std::uint64_t> holds{0};
        std::thread contender([&] {
            while (contend.load(std::memory_order_relaxed)) {
                std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
                holds.fetch_add(1, std::memory_order_relaxed);
            }
        });
        const bool storedUnderContention = within([&] { return !pending(); }, std::chrono::milliseconds(1000));
        contend.store(false, std::memory_order_relaxed);
        contender.join();
        check(holds.load() != 0, "the contending thread never held the GPU mutex");
        check(within([&] { return !pending(); }, std::chrono::seconds(2)),
            "an idle store that yielded to a thread blocked on the GPU mutex left results pending while queue 0 stayed idle");
        check(storedUnderContention, "the idle store did not finish while another thread kept taking the GPU mutex");

        AgcDriverWaitIdle_nid_postfix();
        AgcDriverShutdown_nid_postfix();
        {
            GuestAllocations::Mutation mutation;
            mutation.Remove(first);
        }
        std::puts("idle store resume tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
