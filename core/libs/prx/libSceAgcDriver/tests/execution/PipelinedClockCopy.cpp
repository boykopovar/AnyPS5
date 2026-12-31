#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::DriverDetail::DrawPipeline;

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("pipelined clock copy: " + what);
}

std::array<std::uint32_t, 6> ClockCopy(std::uint64_t destination) {
    return {0xc0044000u, 0x00010509u, 0u, 0u, static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>(destination >> 32u)};
}

void Submit(std::vector<std::uint32_t>& words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
}

struct Gate {
    std::shared_ptr<std::atomic<bool>> release = std::make_shared<std::atomic<bool>>(false);
    ~Gate() { release->store(true, std::memory_order_release); }
};

void Hold(Gate& gate, std::uint64_t address, std::size_t bytes, std::uint64_t written = 0) {
    DrawPipeline::Queue0().Enqueue([release = gate.release, address, written] {
        while (!release->load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        if (written != 0) *reinterpret_cast<volatile std::uint64_t*>(address) = written;
    }, {{address, address + bytes}});
}

void CheckCopyWaits(std::uint64_t held, std::size_t heldBytes, std::uint64_t written, std::vector<std::uint32_t> words, const std::uint64_t* destination, const std::string& what) {
    const auto before = DrawPipeline::DrainRequestsByOpcode(0x40);
    {
        Gate gate;
        Hold(gate, held, heldBytes, written);
        Submit(words);
        const auto stored = [&] { return *const_cast<const volatile std::uint64_t*>(destination) != 0; };
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (!stored() && DrawPipeline::DrainRequestsByOpcode(0x40) == before && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        check(!stored(), what + " stored while an item before it was still queued");
    }
    AgcDriverWaitIdle_nid_postfix();
    check(DrawPipeline::DrainRequestsByOpcode(0x40) == before + 1, what + " did not wait once for the queued item before it");
}

std::vector<std::uint32_t> PredicatedClockCopy(const std::uint64_t* clock) {
    alignas(16) static std::uint64_t enabled = 1;
    const auto predicate = reinterpret_cast<std::uint64_t>(&enabled);
    auto copy = ClockCopy(reinterpret_cast<std::uint64_t>(clock));
    copy[0] |= 1u;
    std::vector<std::uint32_t> words{0xc0022000u, 0x00031100u, static_cast<std::uint32_t>(predicate), static_cast<std::uint32_t>(predicate >> 32u)};
    words.insert(words.end(), copy.begin(), copy.end());
    words.insert(words.end(), {0xc0022000u, 0u, 0u, 0u});
    return words;
}

std::vector<std::uint32_t> MemoryCopy(std::uint64_t source, const std::uint64_t* destination) {
    auto copy = ClockCopy(reinterpret_cast<std::uint64_t>(destination));
    copy[1] = 0x00010501u;
    copy[2] = static_cast<std::uint32_t>(source);
    copy[3] = static_cast<std::uint32_t>(source >> 32u);
    return {copy.begin(), copy.end()};
}

int CopyIntoHostMemoryBehindGpuWork() {
    {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
    }
    alignas(256) static constexpr std::array<std::uint32_t, 5> loadCode{0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0xbf810000u};
    constexpr std::uint32_t lanes = 32;
    constexpr std::uint32_t blockBytes = 65536;
    auto* input = static_cast<std::uint32_t*>(GuestHeap::GuestHeapAlignForGpu_nid_postfix(blockBytes, blockBytes));
    alignas(256) static std::uint64_t clock = 0;
    std::fill_n(input, lanes, 1u);
    const auto code = reinterpret_cast<std::uint64_t>(loadCode.data());
    const auto data = reinterpret_cast<std::uint64_t>(input);
    std::vector<std::uint32_t> words{
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(code >> 8u), static_cast<std::uint32_t>(code >> 40u),
        0xc0037600u, 0x207u, lanes, 1u, 1u,
        0xc0017600u, 0x213u, 4u << 1u,
        0xc0047600u, 0x240u, static_cast<std::uint32_t>(data), static_cast<std::uint32_t>((data >> 32u) & 0xffffu), lanes * 4u, 0x31016facu,
        0xc0031500u, 1u, 1u, 1u, 0x8041u,
    };
    const auto copy = ClockCopy(reinterpret_cast<std::uint64_t>(&clock));
    words.insert(words.end(), copy.begin(), copy.end());
    using namespace AgcDriver::DriverDetail;
    const auto drained = storesDrained.load();
    const auto stored = storesOnCpu.load();
    Submit(words);
    AgcDriverWaitIdle_nid_postfix();
    check(clock != 0, "a GPU-clock COPY_DATA into host memory did not store the clock");
    check(storesDrained.load() == drained, "a queued GPU-clock COPY_DATA into host memory waited for the GPU");
    check(storesOnCpu.load() == stored + 1, "a queued GPU-clock COPY_DATA into host memory was not stored by the CPU");
    GuestHeap::GuestHeapFree_nid_postfix(input);
    return 0;
}

struct Outcome {
    bool drained;
    std::uint64_t whileHeld;
    bool queued;
};

Outcome CopyBehindHeldItem(std::uint64_t held, std::size_t heldBytes, std::uint64_t* first, std::uint64_t* last) {
    const auto lastAddress = reinterpret_cast<std::uint64_t>(last);
    const auto load = [](const std::uint64_t* value) { return *const_cast<const volatile std::uint64_t*>(value); };
    const auto before = DrawPipeline::DrainRequestsByOpcode(0x40);
    const auto drained = [&] { return DrawPipeline::DrainRequestsByOpcode(0x40) != before; };
    Outcome outcome{};
    {
        Gate gate;
        Hold(gate, held, heldBytes);
        std::vector<std::uint32_t> words;
        for (const auto destination : {reinterpret_cast<std::uint64_t>(first), lastAddress}) {
            const auto packet = ClockCopy(destination);
            words.insert(words.end(), packet.begin(), packet.end());
        }
        Submit(words);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        const auto queued = [&] { return DrawPipeline::Queue0().Overlaps(lastAddress, sizeof(std::uint64_t)); };
        while (!queued() && load(last) == 0 && !drained() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        outcome.whileHeld = load(first) | load(last);
        outcome.queued = queued();
    }
    AgcDriverWaitIdle_nid_postfix();
    outcome.drained = drained();
    return outcome;
}

}

int main(int count, char** arguments) {
#ifdef _WIN32
    _putenv_s("APS5_PIPELINED_DRAWS", "1");
#else
    setenv("APS5_PIPELINED_DRAWS", "1", 1);
#endif
    try {
        if (count > 1 && std::string(arguments[1]) == "--unimported") {
            const auto result = CopyIntoHostMemoryBehindGpuWork();
            AgcDriverShutdown_nid_postfix();
            return result;
        }
        alignas(256) static std::array<std::uint64_t, 2> pending{};
        alignas(256) static std::array<std::uint64_t, 2> elsewhere{};
        alignas(256) static std::array<std::uint64_t, 2> behind{};
        const auto held = reinterpret_cast<std::uint64_t>(pending.data());

        const auto beside = CopyBehindHeldItem(held, sizeof(pending), &elsewhere[0], &elsewhere[1]);
        check(!beside.drained, "a GPU-clock COPY_DATA off the pending range drained the pipeline");
        check(beside.whileHeld == 0, "a GPU-clock COPY_DATA stored the clock while an item before it was still queued");
        check(beside.queued, "a GPU-clock COPY_DATA behind a queued item was not queued");
        check(elsewhere[0] != 0 && elsewhere[1] >= elsewhere[0], "a GPU-clock COPY_DATA did not store an increasing clock");

        const auto onto = CopyBehindHeldItem(held, sizeof(pending), &pending[0], &behind[0]);
        check(!onto.drained, "a GPU-clock COPY_DATA onto a pending range drained the pipeline");
        check(onto.whileHeld == 0, "a GPU-clock COPY_DATA onto a pending range stored the clock while an item before it was still queued");
        check(onto.queued, "a GPU-clock COPY_DATA behind one onto a pending range was not queued");
        check(pending[0] != 0 && behind[0] >= pending[0], "a GPU-clock COPY_DATA onto a pending range did not store the clock");

        alignas(256) static std::array<std::uint64_t, 2> waited{};
        CheckCopyWaits(held, sizeof(pending), 0, PredicatedClockCopy(&waited[0]), &waited[0], "a predicated GPU-clock COPY_DATA");
        check(waited[0] != 0, "a predicated GPU-clock COPY_DATA did not store the clock");
        constexpr std::uint64_t written = 0x5eed1234abcd9876ull;
        CheckCopyWaits(held, sizeof(pending), written, MemoryCopy(held, &waited[1]), &waited[1], "a COPY_DATA from memory that a queued item writes");
        check(waited[1] == written, "a COPY_DATA read its source before the queued item in front of it wrote it");

        LibcRunShutdown_nid_postfix();
        std::puts("pipelined clock copy tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
