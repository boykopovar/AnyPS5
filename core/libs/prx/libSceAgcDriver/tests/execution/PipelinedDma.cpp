#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DrawWriteRanges.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace AgcDriver::DriverDetail {

struct DriverTestAccess {
    static bool CaptureChanged(std::uint64_t address, std::span<const std::uint32_t> words) {
        const std::array<ShaderRecompiler::MemoryRegion, 1> regions{{{address, std::as_bytes(words)}}};
        return Driver::capturedMemoryChanged(regions, {}, nullptr, true);
    }
};

}

namespace {

using AgcDriver::DriverDetail::DrawPipeline;

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("pipelined DMA: " + what);
}

std::array<std::uint32_t, 7> DmaData(bool immediate, std::uint64_t source, std::uint32_t data, std::uint64_t destination, std::uint32_t bytes) {
    return {0xc0055000u, immediate ? (2u << 29u) : 0u, immediate ? data : static_cast<std::uint32_t>(source), immediate ? 0u : static_cast<std::uint32_t>(source >> 32u), static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>(destination >> 32u), bytes};
}

std::array<std::uint32_t, 7> DmaSelect(std::uint32_t destinationSelect, std::uint64_t source, std::uint64_t destination, std::uint32_t bytes) {
    return {0xc0055000u, destinationSelect << 20u, static_cast<std::uint32_t>(source), static_cast<std::uint32_t>(source >> 32u), static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>(destination >> 32u), bytes};
}

template <std::size_t Count>
void Append(std::vector<std::uint32_t>& words, const std::array<std::uint32_t, Count>& packet) {
    words.insert(words.end(), packet.begin(), packet.end());
}

void Submit(std::vector<std::uint32_t>& words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
}

void WaitForEmptyQueue() {
    AgcDriverWaitIdle_nid_postfix();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (DrawPipeline::Queue0().Outstanding() != 0 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    check(DrawPipeline::Queue0().Outstanding() == 0, "the committed items did not leave the queue");
}

struct Gate {
    std::shared_ptr<std::atomic<bool>> release = std::make_shared<std::atomic<bool>>(false);
    ~Gate() { release->store(true, std::memory_order_release); }
};

void Hold(Gate& gate, std::uint64_t address, std::size_t bytes) {
    DrawPipeline::Queue0().Enqueue([release = gate.release] {
        while (!release->load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }, {{address, address + bytes}});
}

void ExpectDrains(std::vector<std::uint32_t>& words, std::uint32_t opcode, Gate& gate, const char* what) {
    const auto before = DrawPipeline::DrainRequestsByOpcode(opcode);
    std::thread releaser([&] {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (DrawPipeline::DrainRequestsByOpcode(opcode) == before && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        gate.release->store(true, std::memory_order_release);
    });
    Submit(words);
    releaser.join();
    check(DrawPipeline::DrainRequestsByOpcode(opcode) == before + 1, what);
}

void ExpectNoDrain(std::uint32_t opcode, std::uint64_t before, const char* what) {
    check(DrawPipeline::DrainRequestsByOpcode(opcode) == before, what);
}

void CheckRefusedDrain() {
    using namespace AgcDriver;
    using Range = DrawPipeline::Range;
    constexpr auto Reason = DrawPipeline::DrainReason::Capture;
    constexpr std::uint32_t Opcode = 0x100;
    alignas(256) static std::array<std::uint32_t, 4> written{};
    const auto address = reinterpret_cast<std::uint64_t>(written.data());
    const std::array<Range, 1> ranges{{{address, address + sizeof(written)}}};
    auto& pipeline = DrawPipeline::Queue0();
    std::future<GuestMemory::WaitRefusal> refused;
    {
        Gate gate;
        Hold(gate, address, sizeof(written));
        const auto requests = DrawPipeline::DrainRequestsByOpcode(Opcode);
        refused = std::async(std::launch::async, [&] {
            const GuestMemory::RefuseWaits refuse;
            try {
                pipeline.DrainWrites(ranges, Reason, Opcode, "test");
            } catch (const GuestMemory::WouldWait&) {
            }
            return refuse.Refused();
        });
        check(refused.wait_for(std::chrono::seconds(10)) == std::future_status::ready, "a drain on a thread that refuses waits waited for a queued write");
        check(refused.get() == GuestMemory::WaitRefusal::Drain, "a drain on a thread that refuses waits was not refused as a drain");
        check(pipeline.Outstanding() == 1, "the queued write did not stay queued behind the refused drain");
        check(DrawPipeline::DrainRequestsByOpcode(Opcode) == requests, "a refused drain was counted as a drain request");
    }
    AgcDriverWaitIdle_nid_postfix();
    const auto requests = DrawPipeline::DrainRequestsByOpcode(Opcode);
    const auto waits = GuestMemory::ThreadWaitPoints();
    pipeline.DrainWrites(ranges, Reason, Opcode, "test");
    check(GuestMemory::ThreadWaitPoints() == waits + 1, "a drain of written ranges did not note exactly one wait point");
    check(DrawPipeline::DrainRequestsByOpcode(Opcode) == requests + 1, "a drain of written ranges was not counted exactly once");
}

}

int main(int argc, char** argv) {
#ifdef _WIN32
    _putenv_s("APS5_PIPELINED_DRAWS", "1");
#else
    setenv("APS5_PIPELINED_DRAWS", "1", 1);
#endif
    try {
        CheckRefusedDrain();
        if (argc == 2 && std::string_view(argv[1]) == "--refused-drain") {
            LibcRunShutdown_nid_postfix();
            std::puts("pipelined DMA refused drain test passed");
            return 0;
        }
        alignas(256) static std::array<std::uint32_t, 1024> first{};
        alignas(256) static std::array<std::uint32_t, 1024> second{};
        alignas(256) static std::array<std::uint32_t, 4> pending{};
        alignas(256) static std::array<std::uint32_t, 4> elsewhere{};
        first.fill(0);
        second.fill(0);
        pending.fill(0);
        elsewhere.fill(0);
        using namespace AgcDriver::DriverDetail;
        const auto drainedBefore = storesDrained.load();
        const auto cpuBefore = storesOnCpu.load() + storesSyncedUnimported.load() + storesOnGpu.load() + storesBehindCompletions.load();
        std::vector<std::uint32_t> words;
        const auto fill = DmaData(true, 0, 0x5eed1234u, reinterpret_cast<std::uintptr_t>(first.data()), static_cast<std::uint32_t>(sizeof(first)));
        const auto copy = DmaData(false, reinterpret_cast<std::uintptr_t>(first.data()), 0, reinterpret_cast<std::uintptr_t>(second.data()), 512);
        words.insert(words.end(), fill.begin(), fill.end());
        words.insert(words.end(), copy.begin(), copy.end());
        Submit(words);
        WaitForEmptyQueue();
        for (const auto word : first) check(word == 0x5eed1234u, "the immediate fill did not land");
        for (std::size_t i = 0; i < second.size(); ++i) check(second[i] == (i < 128 ? 0x5eed1234u : 0u), "the copy did not see the fill before it, or wrote past its bytes");
        const auto stores = storesOnCpu.load() + storesSyncedUnimported.load() + storesOnGpu.load() + storesBehindCompletions.load() - cpuBefore;
        check(stores == 2, "the DMA_DATA packets were not committed (" + std::to_string(stores) + " committed stores)");
        check(storesDrained.load() == drainedBefore, "a DMA_DATA packet still drained");

        const auto source = reinterpret_cast<std::uint64_t>(first.data());
        const auto held = reinterpret_cast<std::uint64_t>(pending.data());
        const auto other = reinterpret_cast<std::uint64_t>(elsewhere.data());
        {
            Gate gate;
            Hold(gate, held, sizeof(pending));
            const auto dmaBefore = DrawPipeline::DrainRequestsByOpcode(0x50);
            const auto predicationBefore = DrawPipeline::DrainRequestsByOpcode(0x20);
            const auto nopBefore = DrawPipeline::DrainRequestsByOpcode(0x10);
            words.clear();
            Append(words, DmaSelect(2, source, 0, 64));
            Append(words, DmaData(false, source, 0, other, 0));
            Append(words, DmaSelect(1, source, 0, 4));
            Append(words, std::array<std::uint32_t, 4>{0xc0022000u, 0x41100u, static_cast<std::uint32_t>(held), static_cast<std::uint32_t>(held >> 32u)});
            Append(words, std::array<std::uint32_t, 2>{0xc000102cu, 0x00636261u});
            Append(words, std::array<std::uint32_t, 2>{0xc0001030u, 0u});
            Append(words, std::array<std::uint32_t, 2>{0xc0001301u, 32u});
            ExpectDrains(words, 0x13, gate, "the predicated packet behind the packets that keep the pipeline did not drain");
            ExpectNoDrain(0x50, dmaBefore, "a prefetch, a zero-byte copy or a GDS copy drained");
            ExpectNoDrain(0x20, predicationBefore, "a BOOL32 SET_PREDICATION drained the pipeline");
            ExpectNoDrain(0x10, nopBefore, "a marker push or pop drained the pipeline");
        }
        WaitForEmptyQueue();

        {
            Gate gate;
            Hold(gate, held, sizeof(pending));
            words.clear();
            Append(words, DmaData(false, source, 0, other, 2));
            ExpectDrains(words, 0x50, gate, "an unaligned copy, which runs outside the pipeline, did not wait for it");
        }
        WaitForEmptyQueue();

        {
            Gate gate;
            Hold(gate, held, sizeof(pending));
            words.clear();
            Append(words, DmaData(false, source, 0, other, 2));
            ExpectDrains(words, 0x50, gate, "an unaligned copy, which runs outside the pipeline, did not wait for it");
        }
        AgcDriverWaitIdle_nid_postfix();

        {
            Gate gate;
            Hold(gate, held, sizeof(pending));
            words.clear();
            Append(words, DmaData(false, source, 0, held, 2));
            ExpectDrains(words, 0x50, gate, "a copy onto an uncommitted pipeline write did not drain");
        }
        WaitForEmptyQueue();

        {
            Gate gate;
            Hold(gate, held, sizeof(pending));
            words.clear();
            Append(words, DmaData(false, held, 0, other, 2));
            ExpectDrains(words, 0x50, gate, "an unaligned copy of an uncommitted pipeline write did not drain");
        }
        WaitForEmptyQueue();

        {
            Gate gate;
            Hold(gate, held, sizeof(pending));
            words.clear();
            Append(words, std::array<std::uint32_t, 4>{0xc0022000u, 0x41100u, static_cast<std::uint32_t>(held), static_cast<std::uint32_t>(held >> 32u)});
            Append(words, std::array<std::uint32_t, 2>{0xc0001301u, 32u});
            ExpectDrains(words, 0x13, gate, "a predicated packet whose predicate overlaps an uncommitted write did not drain");
        }
        WaitForEmptyQueue();

        {
            Gate gate;
            Hold(gate, held, sizeof(pending));
            words.clear();
            Append(words, std::array<std::uint32_t, 4>{0xc0022000u, 0x31100u, static_cast<std::uint32_t>(held), static_cast<std::uint32_t>(held >> 32u)});
            ExpectDrains(words, 0x20, gate, "a BOOL64 SET_PREDICATION whose predicate overlaps an uncommitted write did not drain");
        }
        WaitForEmptyQueue();

        {
            Gate gate;
            Hold(gate, held, sizeof(pending));
            const auto predicationBefore = DrawPipeline::DrainRequestsByOpcode(0x20);
            words.clear();
            Append(words, std::array<std::uint32_t, 4>{0xc0022000u, 0x31100u, static_cast<std::uint32_t>(other), static_cast<std::uint32_t>(other >> 32u)});
            Append(words, DmaData(false, source, 0, held, 2));
            ExpectDrains(words, 0x50, gate, "the copy after a BOOL64 SET_PREDICATION did not drain");
            ExpectNoDrain(0x20, predicationBefore, "a BOOL64 SET_PREDICATION off the pending range drained");
        }
        WaitForEmptyQueue();

        {
            Gate gate;
            Hold(gate, held, sizeof(pending));
            const auto resetBefore = DrawPipeline::DrainRequestsByOpcode(0x10);
            words.clear();
            Append(words, std::array<std::uint32_t, 2>{0xc0001024u, 0u});
            Append(words, DmaData(false, source, 0, held, 2));
            ExpectDrains(words, 0x50, gate, "the copy after a DISPATCH_RESET did not drain");
            ExpectNoDrain(0x10, resetBefore, "DISPATCH_RESET drained the pipeline");
        }

        WaitForEmptyQueue();

        {
            const auto bytesAt = [](std::uint64_t address, std::array<std::uint32_t, 4>& words) {
                return DrawPipeline::Queue0().StoredBytes(address, sizeof(words), std::as_writable_bytes(std::span(words)));
            };
            using QueuedWrite = DrawPipeline::QueuedWrite;
            const auto chained = reinterpret_cast<std::uint64_t>(second.data());
            const auto behind = chained + 2048;
            const std::array<std::uint32_t, 4> before{0x11u, 0x22u, 0x33u, 0x44u};
            std::copy(before.begin(), before.end(), first.begin());
            const auto knownBefore = dmaCopiesOfKnownBytes.load();
            Gate gate;
            Hold(gate, held, sizeof(pending));
            words.clear();
            Append(words, DmaData(false, source, 0, other, sizeof(before)));
            Append(words, DmaData(false, other, 0, chained, sizeof(before)));
            Append(words, DmaData(false, held, 0, behind, sizeof(before)));
            Submit(words);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (DrawPipeline::Queue0().Outstanding() < 4 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            check(DrawPipeline::Queue0().Outstanding() >= 4, "the copies were not queued behind the held write");
            std::array<std::uint32_t, 4> read{};
            check(bytesAt(other, read) == QueuedWrite::Stored && read == before, "a queued copy of memory nothing writes does not answer a read of its destination");
            read.fill(0);
            check(bytesAt(chained, read) == QueuedWrite::Stored && read == before, "a queued copy of a queued copy does not answer a read of its destination");
            check(bytesAt(behind, read) == QueuedWrite::Unknown, "a queued copy of an uncommitted write claims to know its bytes");
            check(dmaCopiesOfKnownBytes.load() == knownBefore + 2, "the wrong copies were queued as stores of known bytes");
            first.fill(0x99u);
            gate.release->store(true, std::memory_order_release);
            WaitForEmptyQueue();
            check(std::equal(before.begin(), before.end(), elsewhere.begin()) && std::equal(before.begin(), before.end(), second.begin()), "a copy landed other bytes than the ones a read was answered with");
            check(std::equal(pending.begin(), pending.end(), second.begin() + 512), "the copy of the uncommitted write landed other bytes");
            check(second[516] == 0u && second[4] == 0x5eed1234u, "a copy wrote past its bytes");
        }

        {
            alignas(256) static std::array<std::uint32_t, 8> partial{};
            const auto address = reinterpret_cast<std::uint64_t>(partial.data());
            const std::array<std::uint32_t, 4> written{0x61u, 0x62u, 0x63u, 0x64u};
            std::copy(written.begin(), written.end(), first.begin());
            partial = {0u, 0u, 0u, 0u, 0x71u, 0x72u, 0x73u, 0x74u};
            const std::array<std::uint32_t, 8> captured{0x61u, 0x62u, 0x63u, 0x64u, 0x71u, 0x72u, 0x73u, 0x74u};
            Gate gate;
            Hold(gate, held, sizeof(pending));
            words.clear();
            Append(words, DmaData(false, source, 0, address, sizeof(written)));
            Submit(words);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (DrawPipeline::Queue0().Outstanding() < 2 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            check(!AgcDriver::DriverDetail::DriverTestAccess::CaptureChanged(address, captured), "a capture of queued bytes and the memory beside them was taken for changed");
            partial[5] = 0x99u;
            check(AgcDriver::DriverDetail::DriverTestAccess::CaptureChanged(address, captured), "a CPU write beside the queued bytes of a capture was not noticed");
            gate.release->store(true, std::memory_order_release);
            WaitForEmptyQueue();
        }

        {
            static constexpr std::uint32_t clearedWord = 0u;
            static constexpr std::uint32_t expandedWord = 0xfffc000fu;
            alignas(256) static std::array<std::uint32_t, 8192> htile{};
            htile.fill(clearedWord);
            elsewhere.fill(0x55u);
            const auto htileAddress = reinterpret_cast<std::uint64_t>(htile.data());
            AgcDriver::Graphics::State draw{};
            draw.depth = AgcDriver::Graphics::DepthTarget{0x300000000ull, 0, {64, 64}, VK_FORMAT_D32_SFLOAT, 1.0f, 0, htileAddress};
            Gate gate;
            DrawPipeline::Queue0().Enqueue([release = gate.release] {
                while (!release->load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
                htile.fill(expandedWord);
            }, DrawWriteRanges(draw, {}, true));
            words.clear();
            Append(words, DmaData(false, htileAddress, 0, other, sizeof(elsewhere)));
            Submit(words);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (DrawPipeline::Queue0().Outstanding() < 2 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            check(DrawPipeline::Queue0().Outstanding() >= 2, "the HTILE copy was not queued behind the depth draw");
            gate.release->store(true, std::memory_order_release);
            WaitForEmptyQueue();
            check(std::ranges::all_of(elsewhere, [](std::uint32_t word) { return word == expandedWord; }), "a copy of the HTILE behind a queued depth draw landed the words from before the draw");
        }

        {
            static std::array<std::uint32_t, 16384> largeSource{};
            static std::array<std::uint32_t, 16384> largeCopy{};
            for (std::size_t word = 0; word < largeSource.size(); ++word) largeSource[word] = static_cast<std::uint32_t>(word) * 0x01000193u;
            const auto expected = largeSource;
            const auto largeAddress = reinterpret_cast<std::uint64_t>(largeCopy.data());
            const auto knownBefore = dmaCopiesOfKnownBytes.load();
            Gate gate;
            Hold(gate, held, sizeof(pending));
            words.clear();
            Append(words, DmaData(false, reinterpret_cast<std::uint64_t>(largeSource.data()), 0, largeAddress, sizeof(largeSource)));
            Submit(words);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            while (DrawPipeline::Queue0().Outstanding() < 2 && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            std::array<std::uint32_t, 4> read{};
            const auto answer = DrawPipeline::Queue0().StoredBytes(largeAddress + 40000, sizeof(read), std::as_writable_bytes(std::span(read)));
            check(answer == DrawPipeline::QueuedWrite::Stored && std::equal(read.begin(), read.end(), expected.begin() + 10000), "a queued 64 KiB copy of memory nothing writes does not answer a read inside its destination");
            check(dmaCopiesOfKnownBytes.load() == knownBefore + 1, "a 64 KiB copy of memory nothing writes was not queued as a store of known bytes");
            gate.release->store(true, std::memory_order_release);
            WaitForEmptyQueue();
            check(largeCopy == expected, "a 64 KiB copy landed other bytes than its source held");
        }

        {
            using Range = DrawPipeline::Range;
            using Reason = DrawPipeline::DrainReason;
            auto& pipeline = DrawPipeline::Queue0();
            const std::array<Range, 1> early{{{held, held + 4}}};
            const std::array<Range, 1> late{{{other, other + 4}}};
            const std::array<Range, 1> untouched{{{source, source + 4}}};
            const std::array<Range, 2> both{{{source, source + 4}, {other, other + 4}}};
            const auto drained = [&](std::span<const Range> ranges) { return std::async(std::launch::async, [&pipeline, ranges] { pipeline.DrainWrites(ranges, Reason::Capture, 0x100, "test"); }); };
            const auto returns = [](std::future<void>& wait, std::chrono::milliseconds limit) { return wait.wait_for(limit) == std::future_status::ready; };
            constexpr std::chrono::milliseconds Soon{200};
            constexpr std::chrono::milliseconds Limit{10000};
            std::future<void> none;
            std::future<void> one;
            std::future<void> two;
            std::future<void> three;
            Gate earlyGate;
            Gate lateGate;
            Hold(earlyGate, held, 16);
            Hold(lateGate, other, 16);
            none = drained(untouched);
            check(returns(none, Limit), "a drain of bytes no queued item writes waited");
            one = drained(early);
            two = drained(late);
            three = drained(both);
            check(!returns(one, Soon) && !returns(two, Soon) && !returns(three, Soon), "a drain returned before the item that writes its bytes was committed");
            earlyGate.release->store(true, std::memory_order_release);
            check(returns(one, Limit), "a drain waited for an item behind the last one that writes its bytes");
            check(pipeline.Outstanding() == 1, "the item behind the drained one did not stay queued");
            check(!returns(two, Soon) && !returns(three, Soon), "a drain returned when an earlier item was committed");
            lateGate.release->store(true, std::memory_order_release);
            check(returns(two, Limit) && returns(three, Limit), "a drain did not return once the item that writes its bytes was committed");
            WaitForEmptyQueue();
        }

        LibcRunShutdown_nid_postfix();
        std::puts("pipelined DMA tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
