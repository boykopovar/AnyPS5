#include "TestEnvironment.hpp"
#include "VulkanTestDevice.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/PacketObserver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t Submissions = 24;
constexpr std::chrono::milliseconds HeldLimit{500};
constexpr std::chrono::seconds WaitLimit{10};

alignas(256) std::array<std::uint32_t, 15> SpinCode{0xf4080200u, 0xfa000000u, 0xbe840381u, 0x9304ff04u, 0x0019660du, 0x8004ff04u, 0x3c6ef35fu, 0x80828102u, 0xbf078002u, 0xbf85fff9u, 0xbf8cc07fu, 0x7e000204u, 0xe0700000u, 0x80020000u, 0xbf810000u};

struct Slot {
    alignas(256) std::array<std::uint32_t, 4> output{};
    alignas(256) std::array<std::uint32_t, 4> descriptor{};
    alignas(256) volatile std::uint32_t graphics = 0;
    alignas(256) volatile std::uint32_t label = 0;
    alignas(256) volatile std::uint32_t relay = 0;
    alignas(256) volatile std::uint32_t after = 0;
    alignas(256) std::array<volatile std::uint32_t, Submissions> written{};
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "submission room: cannot allocate the guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    void Release() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
        block = nullptr;
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    Slot& Data() { return *reinterpret_cast<Slot*>(block); }

private:
    std::uint8_t* block = nullptr;
};

std::uint32_t Low(const volatile void* pointer) {
    return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t High(const volatile void* pointer) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer)) >> 32u);
}

void SetShaderRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.insert(words.end(), {0xc0017600u, offset, value});
}

void Dispatch(std::vector<std::uint32_t>& words, const void* code, std::span<const std::uint32_t> userData) {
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

void WriteData(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0033700u, 0x00100200u, Low(target), High(target), value});
}

void WaitEqual(std::vector<std::uint32_t>& words, volatile std::uint32_t* target, std::uint32_t value) {
    words.insert(words.end(), {0xc0053c00u, 0x13u, Low(target), High(target), value, 0xffffffffu, 0x19u});
}

void Submit(std::uint32_t queue, std::vector<std::uint32_t>& words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    const auto result = queue == 0 ? sceAgcDriverSubmitDcb(&packet) : sceAgcDriverSubmitAcb(queue, &packet);
    Require(result == 0, "submission room: submission failed");
}

bool Awaited(const volatile void* target) {
    std::array<AgcDriver::AwaitedWait, 64> waits{};
    const auto count = std::min(AgcDriverAwaitedWaits_nid_postfix(waits.data(), waits.size()), waits.size());
    return std::any_of(waits.begin(), waits.begin() + count, [&](const auto& wait) { return wait.address == reinterpret_cast<std::uintptr_t>(target); });
}

template <typename Done>
void WaitFor(Done done, const char* message) {
    const auto deadline = std::chrono::steady_clock::now() + WaitLimit;
    while (!done()) {
        Require(std::chrono::steady_clock::now() < deadline, message);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

struct Commands {
    std::vector<std::uint32_t> graphics;
    std::vector<std::uint32_t> parked;
    std::vector<std::vector<std::uint32_t>> writes;
};

void CheckRecordedWorkReleasesTitle(Slot& slot, Commands& commands, bool rewind) {
    const std::string park = rewind ? "a REWIND" : "a WAIT_REG_MEM";
    slot = Slot{};
    slot.descriptor = {Low(slot.output.data()), High(slot.output.data()) & 0xffffu, sizeof(slot.output), 0x31016facu};
    auto& [graphics, parked, writes] = commands;
    WriteData(graphics, &slot.graphics, 1);
    Submit(0, graphics);
    WaitFor([&] { return slot.graphics == 1; }, "submission room: queue 0 did not run its submission");
    const std::array<std::uint32_t, 3> userData{Low(slot.descriptor.data()), High(slot.descriptor.data()), 1u};
    Dispatch(parked, SpinCode.data(), userData);
    const auto control = parked.size() + 1;
    if (rewind) parked.insert(parked.end(), {0xc0005900u, 0u});
    else WaitEqual(parked, &slot.label, 1);
    WriteData(parked, &slot.after, 1);
    Submit(0x20, parked);
    const volatile void* awaited = rewind ? &parked[control] : &slot.label;
    WaitFor([&] { return Awaited(awaited); }, "submission room: queue 0x20 did not reach its wait on the title");
    writes.resize(Submissions);
    const auto started = std::chrono::steady_clock::now();
    for (std::size_t index = 0; index < Submissions; ++index) {
        WriteData(writes[index], &slot.written[index], 1);
        Submit(0x20, writes[index]);
    }
    const auto held = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    Require(slot.after == 0 && slot.written[0] == 0, "submission room: queue 0x20 passed " + park + " before the title released it");
    if (rewind) std::atomic_ref<std::uint32_t>(parked[control]).store(AgcDriver::Pm4::RewindValid, std::memory_order_release);
    else slot.label = 1;
    WaitFor([&] {
        for (const auto& word : slot.written) {
            if (word != 1) return false;
        }
        return slot.after == 1;
    }, "submission room: queue 0x20 did not go on after the title released it");
    AgcDriverWaitIdle_nid_postfix();
    Require(slot.output[0] != 0, "submission room: the dispatch recorded before " + park + " did not run");
    Require(held < HeldLimit, "submission room: the title was held " + std::to_string(held.count()) + " ms behind a compute queue parked on " + park + " whose recorded dispatch nobody submitted");
    std::cout << "submission room: " << Submissions << " submissions passed a compute queue parked on " << park << " behind its own recorded dispatch in " << held.count() << " ms\n";
}

class RelayGate final : public AgcDriver::IPacketObserver {
public:
    void BeforePacket(const AgcDriver::ObservedPacket& packet) override {
        if (packet.queue != 0x21 || ((packet.words[0] >> 8u) & 0xffu) != 0x3cu) return;
        reached.store(true, std::memory_order_release);
        const auto deadline = std::chrono::steady_clock::now() + WaitLimit;
        while (!open.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }

    void AfterWork(std::uint32_t, AgcDriver::WorkOutcome) override {}
    void EndSubmission(std::uint32_t, std::uint64_t) override {}

    bool Reached() const { return reached.load(std::memory_order_acquire); }
    void Open() { open.store(true, std::memory_order_release); }

private:
    std::atomic<bool> reached{false};
    std::atomic<bool> open{false};
};

struct HeldCommands {
    std::vector<std::uint32_t> graphics;
    std::vector<std::uint32_t> relay;
    std::vector<std::uint32_t> held;
};

void Observe(AgcDriver::IPacketObserver* observer) {
    std::exception_ptr failure;
    AgcDriverSetPacketObserver_nid_no_patch(observer, &failure);
    if (failure) std::rethrow_exception(failure);
}

AgcDriver::UnsettledState State() {
    AgcDriver::UnsettledState state;
    AgcDriverUnsettledState_nid_postfix(&state);
    return state;
}

void CheckRecordedWorkReleasesHeldQueue(Slot& slot, HeldCommands& commands, RelayGate& gate) {
    slot = Slot{};
    slot.descriptor = {Low(slot.output.data()), High(slot.output.data()) & 0xffffu, sizeof(slot.output), 0x31016facu};
    auto& [graphics, relay, held] = commands;
    Observe(&gate);
    WaitEqual(graphics, &slot.label, 1);
    WriteData(graphics, &slot.graphics, 1);
    Submit(0, graphics);
    WaitFor([&] { return Awaited(&slot.label); }, "submission room: queue 0 did not reach its wait on queue 0x21");
    const std::array<std::uint32_t, 3> userData{Low(slot.descriptor.data()), High(slot.descriptor.data()), 1u};
    Dispatch(relay, SpinCode.data(), userData);
    WaitEqual(relay, &slot.relay, 1);
    WriteData(relay, &slot.label, 1);
    Submit(0x21, relay);
    WaitFor([&] { return gate.Reached(); }, "submission room: queue 0x21 did not reach its wait on queue 0x20");
    WriteData(held, &slot.relay, 1);
    Submit(0x20, held);
    WaitFor([] { return State().orderHolders == 1; }, "submission room: queue 0x20 was not held in order behind queue 0");
    Require(State().completionsPending && slot.relay == 0, "submission room: the dispatch before the wait of queue 0x21 left no completion pending");
    gate.Open();
    const auto started = std::chrono::steady_clock::now();
    while (slot.graphics != 1 && std::chrono::steady_clock::now() - started < WaitLimit) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    const auto parked = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started);
    const bool released = slot.graphics == 1;
    if (!released) slot.relay = 1;
    AgcDriverWaitIdle_nid_postfix();
    Observe(nullptr);
    Require(released, "submission room: queues 0 and 0x21 stayed parked for " + std::to_string(parked.count()) + " ms behind queue 0x20, which was held in order for a recorded dispatch nobody submitted");
    Require(slot.label == 1 && slot.output[0] != 0, "submission room: the dispatch recorded before the wait of queue 0x21 did not run");
    std::cout << "submission room: a compute queue held in order behind parked queues ran " << parked.count() << " ms after the last of them parked behind its recorded dispatch\n";
}

}

int main() {
    try {
        setenv("APS5_NO_HOST_IMPORT", "1", 1);
        setenv("APS5_SUBMIT_AHEAD_ALL", "12", 1);
        auto probe = OpenVulkanTestDevice();
        if (!probe) return VulkanTestSkipped;
        probe.reset();
        GuestBlock block;
        std::array<Commands, 2> commands;
        HeldCommands heldCommands;
        RelayGate gate;
        bool passed = true;
        try {
            for (const bool rewind : {false, true}) CheckRecordedWorkReleasesTitle(block.Data(), commands[rewind ? 1u : 0u], rewind);
            CheckRecordedWorkReleasesHeldQueue(block.Data(), heldCommands, gate);
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            passed = false;
        }
        AgcDriverShutdown_nid_postfix();
        block.Release();
        return passed ? 0 : 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
