#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

using AgcDriver::DriverDetail::DrawPipeline;

constexpr std::uint32_t GdsOffset = 0x40;
constexpr std::uint32_t FillBytes = 64;
constexpr std::size_t BlockBytes = 256 * 1024;
constexpr std::uint32_t BufferFillBytes = 128 * 1024;
constexpr std::uint32_t CounterOffset = 0x10;
constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Results = 4;

constexpr std::array<std::uint32_t, 25> AppendProgram{
    0x34060082,
    0x7e0c02ff, 0x5eed0001u, 0x7e0e02ff, 0x5eed0002u,
    0xbefc03ff, 0x0000ffff,
    0xd8fa0010, 0x04000000,
    0xd8f60014, 0x05000000,
    0xbf800000, 0xbf800000,
    0xd8fa0018, 0x06000000,
    0xd8f6001c, 0x07000000,
    0xbf8cc07f,
    0xe0702000, 0x80000403, 0xe0702004, 0x80000503, 0xe0702008, 0x80000603,
    0xbf810000,
};

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("GDS DMA fill: " + what);
}

std::uint8_t* GuestBlock() {
#ifdef _WIN32
    auto* block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    auto* block = static_cast<std::uint8_t*>(std::aligned_alloc(65536, BlockBytes));
#endif
    check(block != nullptr, "cannot allocate a guest block");
    std::memset(block, 0, BlockBytes);
    GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    return block;
}

std::uint64_t Address(const void* pointer) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

constexpr std::array<std::uint32_t, 6> StoreProgram{
    0x34060082,
    0x7e0c02ff, 0x5eed0001u,
    0xe0702000, 0x80000603,
    0xbf810000,
};

std::array<std::uint32_t, 7> FillGds(std::uint32_t value, std::uint32_t offset = GdsOffset, std::uint32_t bytes = FillBytes) {
    return {0xc0055000u, (2u << 29u) | (1u << 20u), value, 0u, offset, 0u, bytes};
}

std::array<std::uint32_t, 7> PatternFill(std::uint64_t destination, std::uint32_t bytes) {
    return {0xc0055000u, 2u << 29u, 0x1234abcdu, 0u, static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>(destination >> 32u), bytes};
}

std::array<std::uint32_t, 7> CopyGdsTo(std::uint64_t destination, std::uint32_t offset = GdsOffset, std::uint32_t bytes = FillBytes) {
    return {0xc0055000u, 1u << 29u, offset, 0u, static_cast<std::uint32_t>(destination), static_cast<std::uint32_t>(destination >> 32u), bytes};
}

std::array<std::uint32_t, 7> CopyToGds(std::uint64_t source, std::uint32_t offset, std::uint32_t bytes) {
    return {0xc0055000u, 1u << 20u, static_cast<std::uint32_t>(source), static_cast<std::uint32_t>(source >> 32u), offset, 0u, bytes};
}

template <std::size_t Count>
void Append(std::vector<std::uint32_t>& words, const std::array<std::uint32_t, Count>& packet) {
    words.insert(words.end(), packet.begin(), packet.end());
}

std::array<std::uint32_t, 3> SetShaderRegister(std::uint32_t offset, std::uint32_t value) {
    return {0xc0017600u, offset, value};
}

void Submit(std::vector<std::uint32_t> words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitDcb(&packet) == 0, "submission failed");
}

void AppendDispatch(std::vector<std::uint32_t>& words, const void* code, const void* output) {
    const auto program = Address(code);
    const auto out = Address(output);
    Append(words, SetShaderRegister(0x20c, static_cast<std::uint32_t>(program >> 8u)));
    Append(words, SetShaderRegister(0x20d, static_cast<std::uint32_t>(program >> 40u) & 0xffu));
    Append(words, SetShaderRegister(0x207, Threads));
    Append(words, SetShaderRegister(0x208, 1));
    Append(words, SetShaderRegister(0x209, 1));
    Append(words, SetShaderRegister(0x213, 4u << 1u));
    const std::array<std::uint32_t, 4> descriptor{static_cast<std::uint32_t>(out), static_cast<std::uint32_t>((out >> 32u) & 0xffffu) | (4u << 16u), Threads * Results, 0x11016facu};
    for (std::uint32_t i = 0; i < 4; ++i) Append(words, SetShaderRegister(0x240 + i, descriptor[i]));
    Append(words, std::array<std::uint32_t, 5>{0xc0031500u, 1, 1, 1, 0x8041u});
}

void ExpectGds(std::uint8_t* readBack, std::uint32_t value, const char* what) {
    std::memset(readBack, 0, FillBytes);
    std::vector<std::uint32_t> words;
    Append(words, CopyGdsTo(Address(readBack)));
    Submit(std::move(words));
    AgcDriverWaitIdle_nid_postfix();
    std::array<std::uint32_t, FillBytes / 4> read{};
    AgcDriver::GuestMemory::Read(Address(readBack), std::as_writable_bytes(std::span(read)), 4);
    for (const auto word : read) check(word == value, what);
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_PIPELINED_DRAWS", "1");
#else
    setenv("APS5_PIPELINED_DRAWS", "1", 1);
#endif
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        using namespace AgcDriver::DriverDetail;
        const bool sharedMapping = AgcDriver::Pm4::GdsShared();
        check(sharedMapping == (AgcDriver::Pm4::ImportableGdsRequested() && std::getenv("APS5_NO_SHARED_GDS") == nullptr), sharedMapping ? "the GDS is in shared memory although that was not requested or is switched off" : "the GDS kept its private mapping although shared memory was requested");
        const bool shared = AgcDriver::Pm4::GdsImportable();
        const char* dispatchSwitch = std::getenv("APS5_PIPELINE_DISPATCH");
        const bool dispatchItems = dispatchSwitch == nullptr || (dispatchSwitch[0] != '\0' && dispatchSwitch[0] != '0');
        check(!shared || sharedMapping, "the GDS counts as importable without a shared mapping");
        if (sharedMapping && !shared) std::printf("the device refused the host import of the shared GDS: the copy path is checked\n");
        auto* readBack = GuestBlock();
        auto* filled = GuestBlock();
        auto* held = GuestBlock();
        auto* code = GuestBlock();
        auto* output = GuestBlock();
        auto* source = GuestBlock();
        auto* secondOutput = GuestBlock();
        std::memcpy(code, AppendProgram.data(), sizeof(AppendProgram));

        std::vector<std::uint32_t> words;
        AppendDispatch(words, code, output);
        Submit(std::move(words));
        AgcDriverWaitIdle_nid_postfix();

        const auto drainedBefore = storesDrained.load();
        const auto fillsBefore = dmaFills.load();
        const auto gpuBefore = storesOnGpu.load() + storesBehindCompletions.load();
        words.clear();
        Append(words, PatternFill(Address(filled), BufferFillBytes));
        Append(words, FillGds(0x5eed1234u));
        Submit(std::move(words));
        AgcDriverWaitIdle_nid_postfix();
        check(storesDrained.load() == drainedBefore, "an immediate DMA_DATA fill of GDS drained the device");
        if (dmaFills.load() == fillsBefore) std::printf("buffer fill not recorded: the device does not store fills into imported guest memory\n");
        check(storesOnGpu.load() + storesBehindCompletions.load() == gpuBefore, "the fill of GDS after recorded work was recorded as a GPU store over the GDS");
        ExpectGds(readBack, 0x5eed1234u, "a GDS to memory copy did not see the immediate fill before it");

        for (std::uint32_t round = 0; round < 3; ++round) {
            const auto value = 1000u + round;
            const auto dispatchDrainsBefore = storesDrained.load();
            const auto dispatchGpuBefore = storesOnGpu.load() + storesBehindCompletions.load();
            words.clear();
            Append(words, FillGds(value, CounterOffset, 16));
            AppendDispatch(words, code, output);
            Submit(std::move(words));
            AgcDriverWaitIdle_nid_postfix();
            std::array<std::uint32_t, 2> returned{};
            AgcDriver::GuestMemory::Read(Address(output), std::as_writable_bytes(std::span(returned)), 4);
            check(returned[0] == value && returned[1] == value, "a dispatch using the GDS after a fill read " + std::to_string(returned[0]) + " and " + std::to_string(returned[1]) + ", not the fill's " + std::to_string(value));
            check(storesDrained.load() == dispatchDrainsBefore, "a fill of GDS before a dispatch using it drained the device");
            check(storesOnGpu.load() + storesBehindCompletions.load() == dispatchGpuBefore, "a fill of GDS before a dispatch using it was recorded as a GPU store over the GDS");
        }

        {
            const std::array<std::uint32_t, 4> counters{2000u, 2000u, 2000u, 2000u};
            std::memcpy(filled, counters.data(), sizeof(counters));
            const auto copyDrainsBefore = storesDrained.load();
            const auto copyGpuBefore = storesOnGpu.load() + storesBehindCompletions.load();
            const auto source = Address(filled);
            words.clear();
            Append(words, PatternFill(Address(readBack), BufferFillBytes));
            Append(words, std::array<std::uint32_t, 7>{0xc0055000u, 1u << 20u, static_cast<std::uint32_t>(source), static_cast<std::uint32_t>(source >> 32u), CounterOffset, 0u, 16u});
            AppendDispatch(words, code, output);
            Submit(std::move(words));
            AgcDriverWaitIdle_nid_postfix();
            std::array<std::uint32_t, 2> returned{};
            AgcDriver::GuestMemory::Read(Address(output), std::as_writable_bytes(std::span(returned)), 4);
            check(returned[0] == 2000u && returned[1] == 2000u, "a dispatch using the GDS after a copy into it read " + std::to_string(returned[0]) + " and " + std::to_string(returned[1]) + ", not the copied 2000");
            check(storesDrained.load() == copyDrainsBefore, "a DMA_DATA copy into the GDS drained the device");
            check(storesOnGpu.load() + storesBehindCompletions.load() == copyGpuBefore, "a DMA_DATA copy into the GDS was recorded as a GPU store over the GDS");
        }

        {
            const auto release = std::make_shared<std::atomic<bool>>(false);
            const auto address = Address(held);
            DrawPipeline::Queue0().Enqueue([release] {
                while (!release->load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }, {{address, address + 16}});
            const auto drainsBefore = DrawPipeline::DrainRequestsByOpcode(0x50);
            words.clear();
            Append(words, FillGds(0x0badf00du));
            Submit(std::move(words));
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
            const auto gds = AgcDriver::Pm4::GdsAddress() + GdsOffset;
            while (!DrawPipeline::Queue0().Overlaps(gds, FillBytes) && DrawPipeline::DrainRequestsByOpcode(0x50) == drainsBefore && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            const bool queued = DrawPipeline::Queue0().Overlaps(gds, FillBytes);
            const auto drains = DrawPipeline::DrainRequestsByOpcode(0x50);
            release->store(true, std::memory_order_release);
            check(drains == drainsBefore, "an immediate DMA_DATA fill of GDS drained the draw pipeline");
            check(queued, "an immediate DMA_DATA fill of GDS was not queued behind the held draw pipeline item");
        }
        ExpectGds(readBack, 0x0badf00du, "a GDS to memory copy did not see the fill queued in the draw pipeline");

        {
            std::atomic<bool> release{false};
            const auto address = Address(held);
            DrawPipeline::Queue0().Enqueue([&release] {
                while (!release.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }, {{address, address + 16}});
            const auto drainsBefore = DrawPipeline::DrainRequestsByOpcode(0x50);
            std::memset(readBack, 0, FillBytes);
            words.clear();
            Append(words, FillGds(0x600dcafeu));
            Append(words, CopyGdsTo(Address(readBack)));
            Submit(std::move(words));
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (DrawPipeline::DrainRequestsByOpcode(0x50) == drainsBefore && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            const auto drains = DrawPipeline::DrainRequestsByOpcode(0x50);
            release.store(true, std::memory_order_release);
            AgcDriverWaitIdle_nid_postfix();
            std::array<std::uint32_t, FillBytes / 4> read{};
            AgcDriver::GuestMemory::Read(Address(readBack), std::as_writable_bytes(std::span(read)), 4);
            for (const auto word : read) check(word == 0x600dcafeu, "a GDS to memory copy behind a fill of GDS queued in the draw pipeline read the GDS before the fill");
            check(drains != drainsBefore, "a GDS to memory copy behind a fill of GDS queued in the draw pipeline did not drain it");
        }

        {
            std::array<std::uint32_t, FillBytes / 4> copied{};
            copied.fill(0x0c0ffee0u);
            std::memcpy(source, copied.data(), sizeof(copied));
            std::atomic<bool> release{false};
            const auto address = Address(held);
            DrawPipeline::Queue0().Enqueue([&release] {
                while (!release.load(std::memory_order_acquire)) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }, {{address, address + 16}});
            const auto drainsBefore = DrawPipeline::DrainRequestsByOpcode(0x50);
            const auto from = Address(source);
            words.clear();
            Append(words, FillGds(0xfeedf00du));
            Append(words, std::array<std::uint32_t, 7>{0xc0055000u, 1u << 20u, static_cast<std::uint32_t>(from), static_cast<std::uint32_t>(from >> 32u), GdsOffset, 0u, FillBytes});
            Submit(std::move(words));
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
            while (DrawPipeline::DrainRequestsByOpcode(0x50) == drainsBefore && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            const auto drains = DrawPipeline::DrainRequestsByOpcode(0x50);
            release.store(true, std::memory_order_release);
            AgcDriverWaitIdle_nid_postfix();
            ExpectGds(readBack, 0x0c0ffee0u, "a memory to GDS copy behind a fill of GDS queued in the draw pipeline was overwritten by the fill");
            check(drains != drainsBefore, "a memory to GDS copy behind a fill of GDS queued in the draw pipeline did not drain it");
        }

        {
            words.clear();
            Append(words, FillGds(500u, CounterOffset, 16));
            Submit(std::move(words));
            AgcDriverWaitIdle_nid_postfix();
            const auto drainsBefore = storesDrained.load();
            const auto gpuStoresBefore = storesOnGpu.load() + storesBehindCompletions.load();
            const auto gpuCopiesBefore = copiesBehindPendingSources.load();
            words.clear();
            AppendDispatch(words, code, output);
            Append(words, FillGds(3000u, CounterOffset, 16));
            AppendDispatch(words, code, secondOutput);
            Append(words, CopyGdsTo(Address(readBack), CounterOffset, 16));
            Submit(std::move(words));
            AgcDriverWaitIdle_nid_postfix();
            std::array<std::uint32_t, 1> first{};
            std::array<std::uint32_t, 1> second{};
            std::array<std::uint32_t, 4> counters{};
            AgcDriver::GuestMemory::Read(Address(output), std::as_writable_bytes(std::span(first)), 4);
            AgcDriver::GuestMemory::Read(Address(secondOutput), std::as_writable_bytes(std::span(second)), 4);
            AgcDriver::GuestMemory::Read(Address(readBack), std::as_writable_bytes(std::span(counters)), 4);
            check(first[0] == 500u, "the dispatch before the fill read " + std::to_string(first[0]) + ", not the earlier fill's 500");
            check(second[0] == 3000u, "the dispatch after the fill, in the same submission, read " + std::to_string(second[0]) + ", not the fill's 3000");
            check(counters[0] == 3032u && counters[1] == 2968u && counters[2] == 3032u, "the GDS counters after a dispatch, a fill and a dispatch are " + std::to_string(counters[0]) + ", " + std::to_string(counters[1]) + " and " + std::to_string(counters[2]) + ", not 3032, 2968 and 3032: the first dispatch's atomics landed after the fill");
            if (shared) {
                check(storesDrained.load() == drainsBefore, "a fill of the shared GDS behind a dispatch still using it drained the device");
                check(storesOnGpu.load() + storesBehindCompletions.load() == gpuStoresBefore + 1, "a fill of the shared GDS behind a dispatch still using it was not stored on the GPU");
                check(copiesBehindPendingSources.load() == gpuCopiesBefore + 1, "the copy out of the shared GDS behind the dispatches using it was not recorded on the GPU");
            } else if (dispatchItems) {
                check(storesDrained.load() == drainsBefore, "a fill behind a dispatch item still using the GDS drained the device instead of queuing behind it");
            } else {
                check(storesDrained.load() == drainsBefore + 1, "a fill behind a dispatch still using the GDS did not drain the device");
            }
        }

        {
            constexpr std::uint32_t OrderOffset = 0x400;
            constexpr std::uint32_t OrderValue = 0x5151a1a1u;
            auto* storeCode = GuestBlock();
            auto* orderOutput = GuestBlock();
            auto* orderReadBack = GuestBlock();
            std::memcpy(storeCode, StoreProgram.data(), sizeof(StoreProgram));
            const auto drainsBefore = storesDrained.load();
            const auto gpuStoresBefore = storesOnGpu.load() + storesBehindCompletions.load();
            const auto gpuCopiesBefore = copiesBehindPendingSources.load();
            words.clear();
            AppendDispatch(words, storeCode, orderOutput);
            Append(words, CopyToGds(Address(orderOutput), OrderOffset, 4));
            Append(words, FillGds(OrderValue, OrderOffset, 4));
            Append(words, CopyGdsTo(Address(orderReadBack), OrderOffset, 4));
            Submit(std::move(words));
            AgcDriverWaitIdle_nid_postfix();
            std::array<std::uint32_t, 1> value{};
            AgcDriver::GuestMemory::Read(Address(orderReadBack), std::as_writable_bytes(std::span(value)), 4);
            std::array<std::uint32_t, 1> stored{};
            AgcDriver::GuestMemory::Read(Address(orderOutput), std::as_writable_bytes(std::span(stored)), 4);
            check(stored[0] == 0x5eed0001u, "the dispatch that writes the copy's source stored " + std::to_string(stored[0]) + ", not 0x5eed0001");
            check(value[0] == OrderValue, "a GDS fill after a copy into the GDS from the output of a dispatch that does not use the GDS read back as " + std::to_string(value[0]) + ", not the fill's value: the copy landed after the fill");
            if (shared) {
                check(copiesBehindPendingSources.load() > gpuCopiesBefore, "the copy into the shared GDS behind the dispatch writing its source was not recorded on the GPU");
                check(storesOnGpu.load() + storesBehindCompletions.load() > gpuStoresBefore, "the fill of the shared GDS behind the GPU copy into it was not stored on the GPU");
                check(storesDrained.load() == drainsBefore, "a DMA_DATA into or out of the shared GDS behind a dispatch drained the device");
            }
        }

        LibcRunShutdown_nid_postfix();
        std::puts("GDS DMA fill tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
