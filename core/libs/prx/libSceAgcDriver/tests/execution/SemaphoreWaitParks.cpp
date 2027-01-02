#include "../WatchedBlock.hpp"
#include "TestEnvironment.hpp"
#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/PacketObserver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <limits>
#include <mutex>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t ImageWidth = 1024;
constexpr std::chrono::seconds HangLimit{5};
constexpr std::chrono::seconds ArrivalLimit{10};
constexpr std::uint32_t Waiting = 0xe0000000u;
constexpr std::uint32_t SignalOne = 0xc0100000u;

alignas(256) std::array<std::uint32_t, 15> SpinCode{0xf4080200u, 0xfa000000u, 0xbe840381u, 0x9304ff04u, 0x0019660du, 0x8004ff04u, 0x3c6ef35fu, 0x80828102u, 0xbf078002u, 0xbf85fff9u, 0xbf8cc07fu, 0x7e000204u, 0xe0700000u, 0x80020000u, 0xbf810000u};
alignas(256) std::array<std::uint32_t, 8> LoadCode{0x7e000280u, 0x7e020280u, 0xf0000108u, 0x00010200u, 0xbf8c3f70u, 0xe0700000u, 0x80000200u, 0xbf810000u};

using Buffer = std::array<std::uint32_t, 4>;

struct Slot {
    alignas(256) Buffer output{};
    alignas(256) Buffer before{};
    alignas(256) Buffer behind{};
    alignas(256) Buffer spin{};
    alignas(256) std::uint64_t semaphore = 0;
    alignas(256) volatile std::uint32_t graphics = 0;
    alignas(256) volatile std::uint32_t label = 0;
    alignas(256) volatile std::uint32_t first = 0;
    alignas(256) volatile std::uint32_t second = 0;
    alignas(4096) std::array<std::uint32_t, ImageWidth> texels{};
};

class GuestBlock {
public:
    GuestBlock() : block(AllocateWatched(BlockBytes, BlockBytes)) {
        if (block != nullptr) GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    void Release() {
        GuestAllocations::Mutation().Remove(block);
        ReleaseWatched(block, BlockBytes);
        block = nullptr;
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    explicit operator bool() const { return block != nullptr; }
    Slot& Data() { return *static_cast<Slot*>(block); }

private:
    void* block = nullptr;
};

class SemaphoreArrivals final : public AgcDriver::IPacketObserver {
public:
    void BeforePacket(const AgcDriver::ObservedPacket& packet) override {
        if (((packet.words[0] >> 8u) & 0xffu) != 0x39u || (packet.words[3] >> 29u) != 7u) return;
        arrived.fetch_add(1, std::memory_order_acq_rel);
        const auto deadline = std::chrono::steady_clock::now() + ArrivalLimit;
        while (held.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    void AfterWork(std::uint32_t, AgcDriver::WorkOutcome) override {}
    void EndSubmission(std::uint32_t, std::uint64_t) override {}

    void Expect(bool hold) {
        arrived.store(0, std::memory_order_release);
        held.store(hold, std::memory_order_release);
    }

    void Open() { held.store(false, std::memory_order_release); }
    std::uint32_t Arrived() const { return arrived.load(std::memory_order_acquire); }

private:
    std::atomic<std::uint32_t> arrived{0};
    std::atomic<bool> held{false};
};

using Words = std::vector<std::uint32_t>;

struct Commands {
    Words graphics;
    Words waiter;
    Words other;
};

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

Buffer Descriptor(const Buffer& target) {
    return {Low(target.data()), High(target.data()) & 0xffffu, sizeof(target), 0x31016facu};
}

void SetShaderRegister(Words& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

void Dispatch(Words& words, const void* code, std::span<const std::uint32_t> userData) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(code));
    SetShaderRegister(words, 0x20c, static_cast<std::uint32_t>(address >> 8u));
    SetShaderRegister(words, 0x20d, static_cast<std::uint32_t>(address >> 40u) & 0xffu);
    for (const std::uint32_t offset : {0x207u, 0x208u, 0x209u}) SetShaderRegister(words, offset, 1);
    SetShaderRegister(words, 0x212, 0);
    SetShaderRegister(words, 0x213, static_cast<std::uint32_t>(userData.size()) << 1u);
    std::uint32_t offset = 0x240;
    for (const auto value : userData) SetShaderRegister(words, offset++, value);
    words.insert(words.end(), {0xc0031500u, 1, 1, 1, 0x8041u});
}

void Spin(Words& words, Slot& slot) {
    slot.spin = Descriptor(slot.output);
    const std::array<std::uint32_t, 3> userData{Low(slot.spin.data()), High(slot.spin.data()), 1u};
    Dispatch(words, SpinCode.data(), userData);
}

void Load(Words& words, const Buffer& target, const std::array<std::uint32_t, ImageWidth>& texels) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels.data()));
    const auto buffer = Descriptor(target);
    std::array<std::uint32_t, 12> userData{};
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    userData[4] = static_cast<std::uint32_t>(address >> 8u);
    userData[5] = static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (20u << 20u) | (((ImageWidth - 1u) & 3u) << 30u);
    userData[6] = (ImageWidth - 1u) >> 2u;
    userData[7] = 0xfacu | (9u << 28u);
    Dispatch(words, LoadCode.data(), userData);
}

void Semaphore(Words& words, const std::uint64_t& semaphore, std::uint32_t control) {
    words.insert(words.end(), {0xc0023900u, Low(&semaphore), High(&semaphore), control});
}

void WriteData(Words& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(target), High(target), value});
}

void WaitEqual(Words& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0053c00u, 0x13u, Low(target), High(target), value, 0xffffffffu, 0x19u});
}

void Submit(std::uint32_t queue, Words& words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    const auto result = queue == 0 ? sceAgcDriverSubmitDcb(&packet) : sceAgcDriverSubmitAcb(queue, &packet);
    Require(result == 0, "semaphore wait: submission failed");
}

void Signal(std::uint64_t& semaphore) {
    std::atomic_ref<std::uint64_t>(semaphore).fetch_add(1, std::memory_order_acq_rel);
}

std::uint64_t Value(std::uint64_t& semaphore) {
    return std::atomic_ref<std::uint64_t>(semaphore).load(std::memory_order_acquire);
}

std::size_t Awaiting(const std::uint64_t& semaphore) {
    std::array<AgcDriver::AwaitedWait, 64> waits{};
    const auto count = std::min(AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size()), waits.size());
    return static_cast<std::size_t>(std::count_if(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& wait) {
        return wait.address == reinterpret_cast<std::uintptr_t>(&semaphore) && wait.reference == 0 && wait.mask == std::numeric_limits<std::uint64_t>::max() && wait.function == 4 && wait.bytes == sizeof(std::uint64_t);
    }));
}

bool Awaited(const volatile void* target) {
    std::array<AgcDriver::AwaitedWait, 64> waits{};
    const auto count = std::min(AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size()), waits.size());
    return std::any_of(waits.begin(), waits.begin() + static_cast<std::ptrdiff_t>(count), [&](const auto& wait) { return wait.address == reinterpret_cast<std::uintptr_t>(target); });
}

AgcDriver::UnsettledState State() {
    AgcDriver::UnsettledState state;
    AgcDriverUnsettledState_nid_postfix(&state);
    return state;
}

template <typename Done>
bool Within(std::chrono::steady_clock::duration limit, Done done) {
    const auto deadline = std::chrono::steady_clock::now() + limit;
    while (!done()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

template <typename Done>
void Arrive(Done done, const char* message) {
    Require(Within(ArrivalLimit, done), message);
}

void CheckLaterQueueZeroRuns(Slot& slot, Commands& commands, SemaphoreArrivals& arrivals) {
    arrivals.Expect(false);
    Semaphore(commands.waiter, slot.semaphore, Waiting);
    WriteData(commands.waiter, &slot.first, 1);
    Submit(0x20, commands.waiter);
    Arrive([&] { return arrivals.Arrived() == 1; }, "semaphore wait: queue 0x20 did not reach its semaphore");
    Semaphore(commands.graphics, slot.semaphore, SignalOne);
    WriteData(commands.graphics, &slot.graphics, 1);
    Submit(0, commands.graphics);
    const bool ran = Within(HangLimit, [&] { return slot.graphics == 1 && slot.first == 1; });
    if (!ran) Signal(slot.semaphore);
    AgcDriverWaitIdle_nid_postfix();
    Require(ran, "semaphore wait: queue 0 stayed held behind the earlier submission of queue 0x20, which waits for the semaphore queue 0 signals");
    Require(Value(slot.semaphore) == 0, "semaphore wait: queue 0x20 did not take the semaphore queue 0 signalled");
}

void CheckHeldQueueSignals(Slot& slot, Commands& commands, SemaphoreArrivals& arrivals) {
    arrivals.Expect(true);
    WaitEqual(commands.graphics, &slot.label, 1);
    WriteData(commands.graphics, &slot.graphics, 1);
    Submit(0, commands.graphics);
    Arrive([&] { return Awaited(&slot.label); }, "semaphore wait: queue 0 did not reach its wait on queue 0x21");
    Spin(commands.waiter, slot);
    Semaphore(commands.waiter, slot.semaphore, Waiting);
    WriteData(commands.waiter, &slot.label, 1);
    Submit(0x21, commands.waiter);
    Arrive([&] { return arrivals.Arrived() == 1; }, "semaphore wait: queue 0x21 did not reach its semaphore");
    Semaphore(commands.other, slot.semaphore, SignalOne);
    Submit(0x20, commands.other);
    Arrive([] { return State().orderHolders == 1; }, "semaphore wait: queue 0x20 was not held in order behind queue 0");
    Require(State().completionsPending, "semaphore wait: the dispatch before the semaphore of queue 0x21 left no completion pending");
    arrivals.Open();
    const bool ran = Within(HangLimit, [&] { return slot.graphics == 1; });
    if (!ran) Signal(slot.semaphore);
    AgcDriverWaitIdle_nid_postfix();
    Require(ran, "semaphore wait: queue 0x20 stayed held in order behind queue 0, which waits for queue 0x21, which waits for the semaphore queue 0x20 signals");
    Require(slot.output[0] != 0, "semaphore wait: the dispatch before the semaphore of queue 0x21 did not run");
}

void CheckSideQueueSignalsQueueZero(Slot& slot, Commands& commands, SemaphoreArrivals& arrivals) {
    arrivals.Expect(false);
    Semaphore(commands.graphics, slot.semaphore, Waiting);
    WriteData(commands.graphics, &slot.graphics, 1);
    Submit(0, commands.graphics);
    Arrive([&] { return arrivals.Arrived() == 1; }, "semaphore wait: queue 0 did not reach its semaphore");
    Semaphore(commands.waiter, slot.semaphore, SignalOne);
    Submit(0x20, commands.waiter);
    const bool ran = Within(HangLimit, [&] { return slot.graphics == 1; });
    if (!ran) Signal(slot.semaphore);
    AgcDriverWaitIdle_nid_postfix();
    Require(ran, "semaphore wait: queue 0x20 stayed held in order behind queue 0, which waits for the semaphore queue 0x20 signals");
}

void CheckEarlierLabelLands(Slot& slot, Commands& commands, SemaphoreArrivals& arrivals) {
    arrivals.Expect(false);
    Spin(commands.graphics, slot);
    WriteData(commands.graphics, &slot.label, 1);
    Semaphore(commands.graphics, slot.semaphore, Waiting);
    WriteData(commands.graphics, &slot.graphics, 1);
    Submit(0, commands.graphics);
    const bool landed = Within(HangLimit, [&] { return slot.label == 1; });
    const bool passed = slot.graphics != 0;
    Signal(slot.semaphore);
    const bool ran = Within(HangLimit, [&] { return slot.graphics == 1; });
    AgcDriverWaitIdle_nid_postfix();
    Require(landed, "semaphore wait: the label queue 0 wrote before its semaphore did not land while the queue waited");
    Require(!passed && ran, "semaphore wait: queue 0 did not wait for the title's signal");
}

void CheckOneSignalReleasesOneWaiter(Slot& slot, Commands& commands, SemaphoreArrivals& arrivals) {
    arrivals.Expect(false);
    Semaphore(commands.waiter, slot.semaphore, Waiting);
    WriteData(commands.waiter, &slot.first, 1);
    Submit(0x20, commands.waiter);
    Semaphore(commands.other, slot.semaphore, Waiting);
    WriteData(commands.other, &slot.second, 1);
    Submit(0x21, commands.other);
    Arrive([&] { return arrivals.Arrived() == 2; }, "semaphore wait: queues 0x20 and 0x21 did not reach the semaphore");
    const bool both = Within(HangLimit, [&] { return Awaiting(slot.semaphore) == 2; });
    Signal(slot.semaphore);
    const bool one = Within(HangLimit, [&] { return slot.first + slot.second == 1; });
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const auto passed = slot.first + slot.second;
    const auto left = Value(slot.semaphore);
    const auto waiting = Awaiting(slot.semaphore);
    Signal(slot.semaphore);
    const bool rest = Within(HangLimit, [&] { return slot.first == 1 && slot.second == 1; });
    AgcDriverWaitIdle_nid_postfix();
    Require(both, "semaphore wait: queues 0x20 and 0x21 are not both parked on the semaphore");
    Require(one && passed == 1 && left == 0, "semaphore wait: one signal released " + std::to_string(passed) + " waiters and left " + std::to_string(left));
    Require(waiting == 1, "semaphore wait: " + std::to_string(waiting) + " queues are parked on the semaphore after one of two passed it");
    Require(rest && Value(slot.semaphore) == 0 && Awaiting(slot.semaphore) == 0, "semaphore wait: the second signal did not release the second waiter");
}

void CheckLaterWorkReadsTheTitlesStores(Slot& slot, Commands& commands, SemaphoreArrivals& arrivals) {
    arrivals.Expect(false);
    slot.texels[0] = 1;
    Load(commands.waiter, slot.before, slot.texels);
    Semaphore(commands.waiter, slot.semaphore, Waiting);
    Load(commands.waiter, slot.behind, slot.texels);
    WriteData(commands.waiter, &slot.first, 1);
    Submit(0x20, commands.waiter);
    Arrive([&] { return arrivals.Arrived() == 1; }, "semaphore wait: queue 0x20 did not reach its semaphore behind a dispatch");
    slot.texels[0] = 2;
    Signal(slot.semaphore);
    const bool ran = Within(HangLimit, [&] { return slot.first == 1; });
    AgcDriverWaitIdle_nid_postfix();
    Require(ran, "semaphore wait: queue 0x20 did not go on after the title's signal");
    Require(slot.before[0] == 1, "semaphore wait: the dispatch before the semaphore loaded " + std::to_string(slot.before[0]) + " instead of 1");
    Require(slot.behind[0] == 2, "semaphore wait: the dispatch behind the semaphore loaded " + std::to_string(slot.behind[0]) + " instead of the 2 the title stored before its signal");
}

void CheckShutdownEndsWaiter(Slot& slot, Commands& commands, SemaphoreArrivals& arrivals) {
    arrivals.Expect(false);
    Semaphore(commands.waiter, slot.semaphore, Waiting);
    Submit(0x20, commands.waiter);
    Arrive([&] { return arrivals.Arrived() == 1; }, "semaphore wait: queue 0x20 did not reach the semaphore nobody signals");
    std::mutex mutex;
    std::condition_variable changed;
    bool ended = false;
    bool stuck = false;
    std::thread watch([&] {
        std::unique_lock lock(mutex);
        if (changed.wait_for(lock, HangLimit, [&] { return ended; })) return;
        stuck = true;
        Signal(slot.semaphore);
    });
    AgcDriverShutdown_nid_postfix();
    {
        std::lock_guard lock(mutex);
        ended = true;
    }
    changed.notify_all();
    watch.join();
    Require(!stuck, "semaphore wait: the shutdown waited for a queue whose semaphore nobody signals");
}

void Observe(AgcDriver::IPacketObserver& observer) {
    std::exception_ptr failure;
    AgcDriverSetPacketObserver_nid_no_patch(&observer, &failure);
    if (failure) std::rethrow_exception(failure);
}

}

int main() {
    try {
        setenv("APS5_NO_HOST_IMPORT", "1", 1);
        auto probe = OpenVulkanTestDevice();
        if (!probe) return VulkanTestSkipped;
        probe.reset();
        GuestBlock block;
        if (!block) {
            std::puts("skipped, the host cannot watch guest stores");
            return VulkanTestSkipped;
        }
        SemaphoreArrivals arrivals;
        using Check = void (*)(Slot&, Commands&, SemaphoreArrivals&);
        constexpr std::array<std::pair<const char*, Check>, 7> checks{{
            {"a later queue 0 submission signals a side queue", CheckLaterQueueZeroRuns},
            {"a queue held in order signals a parked queue", CheckHeldQueueSignals},
            {"a queue held in order signals the parked queue 0", CheckSideQueueSignalsQueueZero},
            {"a label written before the semaphore lands", CheckEarlierLabelLands},
            {"one signal releases one of two waiters", CheckOneSignalReleasesOneWaiter},
            {"work behind the semaphore reads the title's stores", CheckLaterWorkReadsTheTitlesStores},
            {"a shutdown ends a parked queue", CheckShutdownEndsWaiter},
        }};
        std::array<Commands, checks.size()> commands;
        Observe(arrivals);
        bool passed = true;
        for (std::size_t index = 0; index < checks.size(); ++index) {
            const auto& [name, check] = checks[index];
            block.Data() = Slot{};
            const auto started = std::chrono::steady_clock::now();
            try {
                check(block.Data(), commands[index], arrivals);
                std::cout << "semaphore wait: " << name << " in " << std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started).count() << " ms\n";
            } catch (const std::exception& error) {
                std::cerr << error.what() << '\n';
                passed = false;
            }
        }
        block.Release();
        return passed ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
