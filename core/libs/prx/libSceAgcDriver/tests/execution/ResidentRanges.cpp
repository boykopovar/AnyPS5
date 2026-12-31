#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t OutputLane = 64;
constexpr std::uint32_t ComputeQueue = 0x20;
constexpr std::size_t SmallBlockBytes = 65536;
constexpr std::size_t LargeBlockBytes = std::size_t{32} << 20u;
constexpr std::size_t BudgetBlockBytes = std::size_t{64} << 20u;

std::size_t BlockBytes = SmallBlockBytes;
constexpr std::uint32_t PromoteAfter = 8;

std::uint32_t* Data = nullptr;
std::atomic<std::uint32_t> RacedStores = 0;

alignas(256) constexpr std::array<std::uint32_t, 7> CopySelfCode{0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0xe0701100u, 0x80000201u, 0xbf810000u};

std::uint32_t* NewBlock() {
    std::uint32_t* block = nullptr;
    if (AgcDriver::GuestMemory::WriteWatched()) {
#ifdef _WIN32
        block = static_cast<std::uint32_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, BlockBytes));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
#else
        void* raw = mmap(nullptr, 2 * BlockBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (raw == MAP_FAILED) throw std::runtime_error("resident ranges: cannot map a guest block");
        const auto begin = reinterpret_cast<std::uintptr_t>(raw);
        const auto aligned = (begin + BlockBytes - 1) & ~(static_cast<std::uintptr_t>(BlockBytes) - 1);
        if (aligned != begin) munmap(raw, aligned - begin);
        if (aligned + BlockBytes != begin + 2 * BlockBytes) munmap(reinterpret_cast<void*>(aligned + BlockBytes), begin + BlockBytes - aligned);
        block = reinterpret_cast<std::uint32_t*>(aligned);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
#endif
    } else {
#ifdef _WIN32
        block = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint32_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
    }
    if (block == nullptr) throw std::runtime_error("resident ranges: cannot allocate a guest block");
    std::memset(block, 0, BlockBytes);
    GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    return block;
}

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("resident ranges: " + what);
}

void Register(const std::uint32_t* code, std::size_t bytes) {
    Shader shader{};
    shader.file_header = 0x34333231;
    shader.version = 0x18;
    shader.header_size = sizeof(Shader);
    shader.shader_size = static_cast<std::uint32_t>(bytes);
    shader.code = code;
    AgcDriverRegisterShader_nid_postfix(&shader);
}

std::uint64_t Delta(std::uint64_t before, std::uint64_t after) {
    return after >= before ? after - before : after;
}

void SetInputs(std::uint32_t value) {
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Data[lane] = value + lane;
    AgcDriver::GuestMemory::MarkWritten(reinterpret_cast<std::uintptr_t>(Data), Lanes * 4u);
}

AgcDriver::Graphics::ResidentStatistics Submit(std::vector<std::uint32_t> words, const std::string& what) {
    const auto before = AgcDriver::Graphics::ResidentCounts();
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, what + ": submission failed");
    AgcDriverWaitIdle_nid_postfix();
    const auto after = AgcDriver::Graphics::ResidentCounts();
    return AgcDriver::Graphics::ResidentStatistics{after.resident, Delta(before.promoted, after.promoted), Delta(before.bound, after.bound), Delta(before.skipped, after.skipped), Delta(before.copied, after.copied), Delta(before.invalidated, after.invalidated)};
}

AgcDriver::Graphics::ResidentStatistics Build(std::uint32_t expected, const std::string& what) {
    const auto codeAddress = reinterpret_cast<std::uintptr_t>(CopySelfCode.data());
    const auto data = reinterpret_cast<std::uintptr_t>(Data);
    std::vector<std::uint32_t> words{
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(codeAddress >> 8u), static_cast<std::uint32_t>(codeAddress >> 40u),
        0xc0037600u, 0x207u, Lanes, 1u, 1u,
        0xc0017600u, 0x213u, 4u << 1u,
        0xc0047600u, 0x240u, static_cast<std::uint32_t>(data), static_cast<std::uint32_t>((data >> 32u) & 0xffffu), static_cast<std::uint32_t>(BlockBytes), 0x31016facu,
        0xc0031500u, 1u, 1u, 1u, 0x8041u,
    };
    const auto counts = Submit(std::move(words), what);
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Data), BlockBytes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto value = std::atomic_ref<std::uint32_t>(Data[OutputLane + lane]).load(std::memory_order_acquire);
        check(value == expected + lane, what + ": output lane " + std::to_string(lane) + " is " + std::to_string(value) + ", expected " + std::to_string(expected + lane));
    }
    return counts;
}

void StoreAfterStamp(std::uint64_t begin, std::uint64_t end, bool copied) {
    if (!copied || begin != reinterpret_cast<std::uintptr_t>(Data) || end != begin + BlockBytes) return;
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) std::atomic_ref<std::uint32_t>(Data[lane]).store(400 + lane, std::memory_order_relaxed);
    RacedStores.fetch_add(1, std::memory_order_relaxed);
}

void Budget(std::uint64_t fitting) {
    for (std::uint64_t block = 1; block <= fitting + 1; ++block) {
        Data = NewBlock();
        SetInputs(100);
        const auto name = "block " + std::to_string(block);
        for (std::uint32_t build = 1; build <= PromoteAfter; ++build) Build(100, name + ", build " + std::to_string(build) + " before promotion");
        const auto counts = Build(100, name + ", the promoting build");
        check(counts.resident == std::min(block, fitting) && counts.promoted == (block <= fitting ? 1u : 0u), name + " of 64 MiB left " + std::to_string(counts.resident) + " resident ranges with " + std::to_string(counts.promoted) + " promoted, but the budget has room for " + std::to_string(fitting));
    }
}

std::atomic<std::uint32_t> SkippedStores = 0;

void StoreAfterSkip(std::uint64_t begin, std::uint64_t end, bool copied) {
    if (copied || begin != reinterpret_cast<std::uintptr_t>(Data) || end != begin + BlockBytes) return;
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) std::atomic_ref<std::uint32_t>(Data[lane]).store(500 + lane, std::memory_order_relaxed);
    static_cast<void>(AgcDriver::GuestMemory::CollectWritesUncached(reinterpret_cast<std::uintptr_t>(Data), BlockBytes));
    SkippedStores.fetch_add(1, std::memory_order_relaxed);
}

std::atomic<std::uint32_t> UncollectedStores = 0;

void StoreUncollected(std::uint64_t begin, std::uint64_t end, bool copied) {
    if (copied || begin != reinterpret_cast<std::uintptr_t>(Data) || end != begin + BlockBytes) return;
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) std::atomic_ref<std::uint32_t>(Data[lane]).store(600 + lane, std::memory_order_relaxed);
    UncollectedStores.fetch_add(1, std::memory_order_relaxed);
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const bool large = argc == 2 && std::string(argv[1]) == "--large";
        const std::uint64_t budgetBlocks = argc == 3 && std::string(argv[1]) == "--budget" ? std::strtoull(argv[2], nullptr, 10) : 0;
        if (large) BlockBytes = LargeBlockBytes;
        if (budgetBlocks != 0) BlockBytes = BudgetBlockBytes;
        bool discrete = false;
        std::uint64_t deviceLocal = 0;
#ifdef _WIN32
        _putenv_s("APS5_NO_ADAPTIVE_STAGING", "1");
        _putenv_s("APS5_NO_RESOURCE_CACHE", "1");
#else
        setenv("APS5_NO_ADAPTIVE_STAGING", "1", 1);
        setenv("APS5_NO_RESOURCE_CACHE", "1", 1);
#endif
        {
            const auto probe = OpenVulkanTestDevice();
            if (!probe) return VulkanTestSkipped;
            if (probe->graphicsContext().hostImportAlignment == 0) {
                std::puts("skipped, host imports are unavailable: resident ranges not tested");
                return VulkanTestSkipped;
            }
            discrete = probe->graphicsContext().memoryPolicy.residentOnlyStaging;
            const auto memory = probe->graphicsContext().BudgetMemory();
            if (const auto heap = AgcDriver::Graphics::LargestDeviceLocalHeap(memory)) deviceLocal = memory.memoryHeaps[*heap].size;
        }
        if (AgcDriver::Graphics::RuntimeSwitches::Set(AgcDriver::Graphics::RuntimeSwitch::NoResidentRanges)) {
            std::puts("skipped, resident ranges are disabled: resident ranges not tested");
            return VulkanTestSkipped;
        }

        if (budgetBlocks != 0 && !discrete) {
            std::puts("skipped, the device has no separate VRAM: the resident budget not tested");
            return VulkanTestSkipped;
        }
        if (budgetBlocks != 0 && deviceLocal / 16u < budgetBlocks * BlockBytes) {
            std::puts("skipped, the GPU has too little VRAM: the resident budget not tested");
            return VulkanTestSkipped;
        }

        Register(CopySelfCode.data(), sizeof(CopySelfCode));
        if (budgetBlocks != 0) {
            Budget(budgetBlocks);
            LibcRunShutdown_nid_postfix();
            std::puts("resident ranges budget tests passed");
            return 0;
        }
        Data = NewBlock();

        SetInputs(100);
        const std::uint32_t promotingBuild = large ? PromoteAfter + 1 : PromoteAfter;
        for (std::uint32_t build = 1; build < promotingBuild; ++build) {
            const auto counts = Build(100, "build " + std::to_string(build) + " before promotion");
            check(counts.resident == 0, "build " + std::to_string(build) + " of " + std::to_string(promotingBuild) + " already made the range resident");
            check(counts.promoted == 0 && counts.skipped == 0, "build " + std::to_string(build) + " promoted or skipped before the promoting build");
        }
        auto counts = Build(100, "the promoting build");
        if (large && !discrete) {
            check(counts.resident == 0 && counts.promoted == 0, "a 32 MiB range became resident on a GPU without separate VRAM");
            std::puts("resident ranges: a 32 MiB range stayed in place on a GPU without separate VRAM: resident-only staging not tested");
            LibcRunShutdown_nid_postfix();
            std::puts("resident ranges tests passed");
            return 0;
        }
        check(counts.resident == 1, std::to_string(promotingBuild) + " builds over one range left " + std::to_string(counts.resident) + " resident ranges, expected 1");
        check(counts.promoted == 1 && counts.copied == 1 && counts.skipped == 0, "the promoting build reported promoted " + std::to_string(counts.promoted) + ", copied " + std::to_string(counts.copied) + ", skipped " + std::to_string(counts.skipped) + ", expected 1 / 1 / 0");
        std::puts(large ? "resident ranges: the build after eight in-place uses of a 32 MiB range made it resident and copied it in" : "resident ranges: the eighth staging of a 64 KiB range made it resident and copied it in");

        bool skips = true;
        for (std::uint32_t round = 1; round <= 3; ++round) {
            counts = Build(100, "unchanged build " + std::to_string(round));
            check(counts.resident == 1 && counts.bound == 1, "unchanged build " + std::to_string(round) + " did not bind the resident range");
            if (large && round == 1) skips = counts.skipped == 1;
            check(counts.skipped == (skips ? 1u : 0u) && counts.copied == (skips ? 0u : 1u) && counts.invalidated == 0, "unchanged build " + std::to_string(round) + " reported skipped " + std::to_string(counts.skipped) + ", copied " + std::to_string(counts.copied) + ", invalidated " + std::to_string(counts.invalidated) + (skips ? ", expected 1 / 0 / 0" : ", expected 0 / 1 / 0"));
        }
        std::puts(skips ? "resident ranges: builds over unchanged guest memory skipped the copy-in" : "resident ranges: the block is not write-watched and a 32 MiB range has no compare shadow: every build copied it in");

        SetInputs(200);
        counts = Build(200, "the build after a CPU store");
        check(counts.resident == 1 && counts.bound == 1, "the build after a CPU store did not bind the resident range");
        check(counts.skipped == 0 && counts.copied == 1 && (!skips || counts.invalidated == 1), "the build after a CPU store reported skipped " + std::to_string(counts.skipped) + ", copied " + std::to_string(counts.copied) + ", invalidated " + std::to_string(counts.invalidated) + ", expected 0 / 1 / 1");
        counts = Build(200, "the build after the re-copy");
        check(counts.skipped == (skips ? 1u : 0u) && counts.copied == (skips ? 0u : 1u), "the build after the re-copy reported skipped " + std::to_string(counts.skipped) + ", copied " + std::to_string(counts.copied) + (skips ? ", expected 1 / 0" : ", expected 0 / 1"));
        std::puts("resident ranges: a CPU store invalidated the resident copy and the next build copied the new bytes in");

        SetInputs(300);
        AgcDriver::Graphics::SetResidentCopyHookForTests(StoreAfterStamp);
        counts = Build(400, "the build whose copy-in raced a store");
        AgcDriver::Graphics::SetResidentCopyHookForTests(nullptr);
        check(RacedStores.load() == 1, "the resident copy hook ran " + std::to_string(RacedStores.load()) + " times, expected 1");
        check(counts.copied == 1 && counts.skipped == 0, "the build whose copy-in raced a store reported copied " + std::to_string(counts.copied) + ", skipped " + std::to_string(counts.skipped) + ", expected 1 / 0");
        counts = Build(400, "the build after the raced store");
        check(counts.resident == 1 && counts.copied + counts.skipped == 1, "the build after the raced store reported resident " + std::to_string(counts.resident) + ", copied " + std::to_string(counts.copied) + ", skipped " + std::to_string(counts.skipped) + ", expected 1 resident and one copy-in or one skip");
        counts = Build(400, "the second build after the raced store");
        check(counts.skipped == (skips ? 1u : 0u) && counts.copied == (skips ? 0u : 1u), "the second build after the raced store reported skipped " + std::to_string(counts.skipped) + ", copied " + std::to_string(counts.copied) + (skips ? ", expected 1 / 0" : ", expected 0 / 1"));
        std::puts("resident ranges: a store landing after the stamp and before the copy executed reached the GPU and never left stale bytes in the resident buffer");

        if (skips && AgcDriver::GuestMemory::WriteWatched() && AgcDriver::GuestMemory::CollectWritesUncached(reinterpret_cast<std::uintptr_t>(Data), BlockBytes) != 0) {
            AgcDriver::Graphics::SetResidentCopyHookForTests(StoreAfterSkip);
            counts = Build(400, "the build whose skipped copy-in raced a store");
            AgcDriver::Graphics::SetResidentCopyHookForTests(nullptr);
            check(SkippedStores.load() == 1, "the resident skip hook ran " + std::to_string(SkippedStores.load()) + " times, expected 1");
            check(counts.skipped == 1 && counts.copied == 0, "the build whose skipped copy-in raced a store reported skipped " + std::to_string(counts.skipped) + ", copied " + std::to_string(counts.copied) + ", expected 1 / 0");
            const auto invalidatedByMark = counts.invalidated;
            counts = Build(500, "the build after the store raced a skipped copy-in");
            check(counts.copied == 1 && counts.skipped == 0 && invalidatedByMark + counts.invalidated == 1, "the build after the store raced a skipped copy-in reported copied " + std::to_string(counts.copied) + ", skipped " + std::to_string(counts.skipped) + ", invalidated " + std::to_string(invalidatedByMark + counts.invalidated) + " across the two builds, expected 1 / 0 / 1");
            std::puts("resident ranges: a store landing after a skipped copy-in's check and before the mark invalidated the resident copy");
            counts = Build(500, "the build before the uncollected store");
            check(counts.skipped == 1 && counts.copied == 0 && counts.invalidated == 0, "the build before the uncollected store reported skipped " + std::to_string(counts.skipped) + ", copied " + std::to_string(counts.copied) + ", invalidated " + std::to_string(counts.invalidated) + ", expected 1 / 0 / 0");
            AgcDriver::Graphics::SetResidentCopyHookForTests(StoreUncollected);
            counts = Build(500, "the build whose skipped copy-in raced a store that no walk collected");
            AgcDriver::Graphics::SetResidentCopyHookForTests(nullptr);
            check(UncollectedStores.load() == 1, "the resident skip hook ran " + std::to_string(UncollectedStores.load()) + " times, expected 1");
            check(counts.skipped == 1 && counts.copied == 0, "the build whose skipped copy-in raced a store that no walk collected reported skipped " + std::to_string(counts.skipped) + ", copied " + std::to_string(counts.copied) + ", expected 1 / 0");
            const auto invalidatedBeforeUse = counts.invalidated;
            counts = Build(600, "the build after the uncollected store");
            check(counts.copied == 1 && counts.skipped == 0 && invalidatedBeforeUse + counts.invalidated == 1, "the build after the uncollected store reported copied " + std::to_string(counts.copied) + ", skipped " + std::to_string(counts.skipped) + ", invalidated " + std::to_string(invalidatedBeforeUse + counts.invalidated) + " across the two builds, expected 1 / 0 / 1");
            std::puts("resident ranges: a store that no walk had collected at the mark invalidated the resident copy at the next build");
        } else {
            std::puts("resident ranges: the block is not write-watched on this device (imports are compared): a store racing a skipped copy-in not tested");
        }

        SetInputs(400);
        GuestAllocations::GuestAllocationsInvalidate_nid_postfix(reinterpret_cast<std::uintptr_t>(Data), BlockBytes);
        counts = Build(400, "the build after the pages were forgotten");
        const bool deferred = large && AgcDriver::Graphics::ResidentDeferEnabled();
        check(counts.skipped == 0 && counts.promoted == (deferred ? 0u : 1u) && counts.copied == 1, "the build after ForgetPages reported skipped " + std::to_string(counts.skipped) + ", promoted " + std::to_string(counts.promoted) + ", copied " + std::to_string(counts.copied) + (deferred ? ", expected 0 / 0 / 1" : ", expected 0 / 1 / 1"));
        std::puts(deferred ? "resident ranges: forgetting the range's pages copied it into its deferred buffer again" : "resident ranges: forgetting the range's pages dropped the resident copy");

        LibcRunShutdown_nid_postfix();
        counts = AgcDriver::Graphics::ResidentCounts();
        check(counts.resident == 0, "device teardown left " + std::to_string(counts.resident) + " resident ranges holding device buffers");
        std::puts("resident ranges: device teardown released the resident buffers");
        std::puts("resident ranges tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
