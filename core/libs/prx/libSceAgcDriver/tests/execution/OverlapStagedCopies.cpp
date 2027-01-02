#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Submit/include/Acb.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/Shutdown.hpp"
#include "VulkanTestDevice.hpp"
#include "../WatchedBlock.hpp"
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
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {

constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t BufferBytes = Lanes * 4u;
constexpr std::uint32_t ComputeQueue = 0x20;
constexpr std::size_t BlockBytes = 65536;

std::uint32_t* Data = nullptr;
std::uint32_t* Counters = nullptr;

alignas(256) constexpr std::array<std::uint32_t, 8> IncrementCode{0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0x4a040481u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> AtomicAddCode{0x34020082u, 0x7e040281u, 0xe0c81000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 6> AtomicAddCopy{0x34020082u, 0x7e040281u, 0xbf800000u, 0xe0c81000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> StoreCode{0x34020082u, 0x4a040087u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 7> CopyCode{0x34020082u, 0xe0301000u, 0x80000201u, 0xbf8c3f70u, 0xe0701000u, 0x80010201u, 0xbf810000u};

alignas(256) constexpr std::array<std::uint32_t, 5> StoreOne{0x34020082u, 0x4a040081u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> StoreTwo{0x34020082u, 0x4a040082u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> StoreThree{0x34020082u, 0x4a040083u, 0xe0701000u, 0x80000201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 5> StoreFour{0x34020082u, 0x4a040084u, 0xe0701000u, 0x80000201u, 0xbf810000u};
const std::array<const std::uint32_t*, 4> StoreCodes{StoreOne.data(), StoreTwo.data(), StoreThree.data(), StoreFour.data()};

std::uint32_t* Source = nullptr;
std::uint32_t* Target = nullptr;
std::array<std::uint32_t*, 4> Staged{};

std::uint32_t* NewBlock(bool watched = false) {
    auto* block = watched ? static_cast<std::uint32_t*>(AllocateWatched(BlockBytes, BlockBytes)) : nullptr;
#ifdef _WIN32
    if (block == nullptr) block = static_cast<std::uint32_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    if (block == nullptr) block = static_cast<std::uint32_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
    if (block == nullptr) throw std::runtime_error("overlap staged copies: cannot allocate a guest block");
    std::memset(block, 0, BlockBytes);
    GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    return block;
}

void check(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("overlap staged copies: " + what);
}

std::vector<std::uint32_t> Dispatches(std::uint32_t count) {
    const auto codeAddress = reinterpret_cast<std::uintptr_t>(IncrementCode.data());
    const auto data = reinterpret_cast<std::uintptr_t>(Data);
    std::vector<std::uint32_t> words{
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(codeAddress >> 8u), static_cast<std::uint32_t>(codeAddress >> 40u),
        0xc0037600u, 0x207u, Lanes, 1u, 1u,
        0xc0017600u, 0x213u, 4u << 1u,
        0xc0047600u, 0x240u, static_cast<std::uint32_t>(data), static_cast<std::uint32_t>((data >> 32u) & 0xffffu), BufferBytes, 0x31016facu,
    };
    for (std::uint32_t index = 0; index < count; ++index) words.insert(words.end(), {0xc0031500u, 1u, 1u, 1u, 0x8041u});
    return words;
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

std::vector<std::uint32_t> AtomicPair() {
    const auto data = reinterpret_cast<std::uintptr_t>(Counters);
    std::vector<std::uint32_t> words{
        0xc0037600u, 0x207u, Lanes, 1u, 1u,
        0xc0017600u, 0x213u, 4u << 1u,
        0xc0047600u, 0x240u, static_cast<std::uint32_t>(data), static_cast<std::uint32_t>((data >> 32u) & 0xffffu), BufferBytes, 0x31016facu,
    };
    for (const auto* code : {AtomicAddCode.data(), AtomicAddCopy.data()}) {
        const auto codeAddress = reinterpret_cast<std::uintptr_t>(code);
        words.insert(words.end(), {0xc0027600u, 0x20cu, static_cast<std::uint32_t>(codeAddress >> 8u), static_cast<std::uint32_t>(codeAddress >> 40u), 0xc0031500u, 1u, 1u, 1u, 0x8041u});
    }
    return words;
}

void AtomicRound(std::uint32_t& expected, const std::string& what) {
    auto words = AtomicPair();
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, "submission failed");
    AgcDriverWaitIdle_nid_postfix();
    expected += 2;
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Counters), BufferBytes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto value = std::atomic_ref<std::uint32_t>(Counters[lane]).load(std::memory_order_acquire);
        check(value == expected, what + ": counter " + std::to_string(lane) + " is " + std::to_string(value) + ", expected " + std::to_string(expected));
    }
}

void ReadRound(std::uint32_t round) {
    std::memset(Source, 0, BufferBytes);
    std::memset(Target, 0xff, BufferBytes);
    const auto source = reinterpret_cast<std::uintptr_t>(Source);
    const auto target = reinterpret_cast<std::uintptr_t>(Target);
    std::vector<std::uint32_t> words{
        0xc0037600u, 0x207u, Lanes, 1u, 1u,
        0xc0017600u, 0x213u, 8u << 1u,
        0xc0087600u, 0x240u, static_cast<std::uint32_t>(source), static_cast<std::uint32_t>((source >> 32u) & 0xffffu), BufferBytes, 0x31016facu,
        static_cast<std::uint32_t>(target), static_cast<std::uint32_t>((target >> 32u) & 0xffffu), BufferBytes, 0x31016facu,
    };
    for (const auto* code : {StoreCode.data(), CopyCode.data()}) {
        const auto codeAddress = reinterpret_cast<std::uintptr_t>(code);
        words.insert(words.end(), {0xc0027600u, 0x20cu, static_cast<std::uint32_t>(codeAddress >> 8u), static_cast<std::uint32_t>(codeAddress >> 40u), 0xc0031500u, 1u, 1u, 1u, 0x8041u});
    }
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, "submission failed");
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(target, BufferBytes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto value = std::atomic_ref<std::uint32_t>(Target[lane]).load(std::memory_order_acquire);
        check(value == lane + 7u, "a read of an earlier unordered dispatch's staged output, round " + std::to_string(round) + ": lane " + std::to_string(lane) + " read " + std::to_string(value) + ", expected " + std::to_string(lane + 7u));
    }
}

void SharedReadOnlyInputRun() {
    using AgcDriver::Graphics::GuestBufferMemory;
    using AgcDriver::Graphics::Recorder;
    using AgcDriver::Graphics::RuntimeSwitch;
    namespace RuntimeSwitches = AgcDriver::Graphics::RuntimeSwitches;
    struct RestorePassStaging {
        bool enabled;
        ~RestorePassStaging() { RuntimeSwitches::Assign(RuntimeSwitch::PassStaging, enabled); }
    } restore{RuntimeSwitches::Set(RuntimeSwitch::PassStaging)};
    RuntimeSwitches::Assign(RuntimeSwitch::PassStaging, true);

    auto* input = NewBlock();
    const std::array outputs{NewBlock(), NewBlock()};
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) input[lane] = lane + 19u;
    const auto source = reinterpret_cast<std::uintptr_t>(input);
    const auto shader = reinterpret_cast<std::uintptr_t>(CopyCode.data());
    std::vector<std::uint32_t> words{
        0xc0027600u, 0x20cu, static_cast<std::uint32_t>(shader >> 8u), static_cast<std::uint32_t>(shader >> 40u),
        0xc0037600u, 0x207u, Lanes, 1u, 1u,
        0xc0017600u, 0x213u, 8u << 1u,
    };
    for (auto* output : outputs) {
        const auto target = reinterpret_cast<std::uintptr_t>(output);
        words.insert(words.end(), {0xc0087600u, 0x240u,
            static_cast<std::uint32_t>(source), static_cast<std::uint32_t>((source >> 32u) & 0xffffu), BufferBytes, 0x31016facu,
            static_cast<std::uint32_t>(target), static_cast<std::uint32_t>((target >> 32u) & 0xffffu), BufferBytes, 0x31016facu,
            0xc0031500u, 1u, 1u, 1u, 0x8041u});
    }
    const auto before = Recorder::OverlapCounts().overlapped;
    const auto shared = GuestBufferMemory::PassStagingTotals().shared;
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, "shared read-only input dispatch submission failed");
    AgcDriverWaitIdle_nid_postfix();
    check(Recorder::OverlapCounts().overlapped == before + 1, "dispatches reading the same input did not join one run");
    check(GuestBufferMemory::PassStagingTotals().shared == shared, "unordered compute dispatches acquired a shared pass shadow");
    for (auto* output : outputs) {
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(output), BufferBytes);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            check(output[lane] == lane + 19u, "overlapped dispatch lost the shared read-only input");
        }
    }
    std::puts("overlap staged copies: distinct compute builds shared an input and retained both results without sharing pass staging");
}

void StagedRun(std::uint32_t round) {
    std::vector<std::uint32_t> words{0xc0037600u, 0x207u, Lanes, 1u, 1u, 0xc0017600u, 0x213u, 4u << 1u};
    for (std::size_t build = 0; build < StoreCodes.size(); ++build) {
        std::memset(Staged[build], 0xff, BufferBytes);
        const auto data = reinterpret_cast<std::uintptr_t>(Staged[build]);
        const auto codeAddress = reinterpret_cast<std::uintptr_t>(StoreCodes[build]);
        words.insert(words.end(), {0xc0047600u, 0x240u, static_cast<std::uint32_t>(data), static_cast<std::uint32_t>((data >> 32u) & 0xffffu), BufferBytes, 0x31016facu});
        words.insert(words.end(), {0xc0027600u, 0x20cu, static_cast<std::uint32_t>(codeAddress >> 8u), static_cast<std::uint32_t>(codeAddress >> 40u), 0xc0031500u, 1u, 1u, 1u, 0x8041u});
    }
    const auto before = AgcDriver::Graphics::Recorder::OverlapCounts().overlapped;
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    check(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, "submission failed");
    AgcDriverWaitIdle_nid_postfix();
    const auto joined = AgcDriver::Graphics::Recorder::OverlapCounts().overlapped - before;
    for (std::size_t build = 0; build < StoreCodes.size(); ++build) {
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Staged[build]), BufferBytes);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto value = std::atomic_ref<std::uint32_t>(Staged[build][lane]).load(std::memory_order_acquire);
            check(value == lane + static_cast<std::uint32_t>(build) + 1u, "staged unordered dispatches, round " + std::to_string(round) + ", build " + std::to_string(build + 1) + ": lane " + std::to_string(lane) + " is " + std::to_string(value));
        }
    }
    check(joined == StoreCodes.size() - 1, "staged unordered dispatches of four builds, round " + std::to_string(round) + ": " + std::to_string(joined) + " joined a run, expected 3");
}

void RefusedRun() {
    std::vector<std::uint32_t> words{0xc0037600u, 0x207u, Lanes, 1u, 1u, 0xc0017600u, 0x213u, 4u << 1u};
    for (std::size_t build = 0; build < StoreCodes.size(); ++build) {
        std::memset(Staged[build], 0xff, BufferBytes);
        const auto data = reinterpret_cast<std::uintptr_t>(Staged[build]);
        const auto codeAddress = reinterpret_cast<std::uintptr_t>(StoreCodes[build]);
        words.insert(words.end(), {0xc0047600u, 0x240u, static_cast<std::uint32_t>(data), static_cast<std::uint32_t>((data >> 32u) & 0xffffu), BufferBytes, 0x31016facu});
        words.insert(words.end(), {0xc0027600u, 0x20cu, static_cast<std::uint32_t>(codeAddress >> 8u), static_cast<std::uint32_t>(codeAddress >> 40u), 0xc0031500u, 1u, 1u, 1u, 0x8041u});
    }
    AgcDriver::Graphics::SetDeviceLocalFullForTests(true);
    const auto refused = AgcDriver::Graphics::StagingShadowsRefused();
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    const auto submitted = sceAgcDriverSubmitAcb(ComputeQueue, &packet);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::Graphics::SetDeviceLocalFullForTests(false);
    check(submitted == 0, "submission failed");
    check(AgcDriver::Graphics::StagingShadowsRefused() > refused, "a device-local heap reported full still gave the written buffers device-local shadows");
    for (std::size_t build = 0; build < StoreCodes.size(); ++build) {
        AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Staged[build]), BufferBytes);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
            const auto value = std::atomic_ref<std::uint32_t>(Staged[build][lane]).load(std::memory_order_acquire);
            check(value == lane + static_cast<std::uint32_t>(build) + 1u, "dispatches whose write shadows were refused, build " + std::to_string(build + 1) + ": lane " + std::to_string(lane) + " is " + std::to_string(value) + ", expected " + std::to_string(lane + build + 1u));
        }
    }
}

void Round(std::uint32_t dispatches, std::uint32_t& expected, const std::string& what) {
    auto words = Dispatches(dispatches);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    const auto carried = AgcDriver::Graphics::GuestBufferMemory::CarriedShadowCopies();
    check(sceAgcDriverSubmitAcb(ComputeQueue, &packet) == 0, "submission failed");
    AgcDriverWaitIdle_nid_postfix();
    expected += dispatches;
    const auto reused = AgcDriver::Graphics::GuestBufferMemory::CarriedShadowCopies() - carried;
    const bool carries = AgcDriver::Graphics::Recorder::DispatchOverlapEnabled() && AgcDriver::GuestMemory::Watched(reinterpret_cast<std::uintptr_t>(Data), BufferBytes);
    std::printf("overlap staged reuse: %s took %llu of %u copy-ins from the device shadow%s\n", what.c_str(), static_cast<unsigned long long>(reused), dispatches, carries ? "" : " (not checked: the block is not watched)");
    check(!carries || reused == dispatches - 1, what + ": " + std::to_string(reused) + " copy-ins taken from the device shadow, expected " + std::to_string(dispatches - 1));
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Data), BufferBytes);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto value = std::atomic_ref<std::uint32_t>(Data[lane]).load(std::memory_order_acquire);
        check(value == expected, what + ": lane " + std::to_string(lane) + " is " + std::to_string(value) + ", expected " + std::to_string(expected));
    }
}

}

int main() {
    try {
#ifdef _WIN32
        _putenv_s("APS5_WRITTEN_SHADOW_MIN_KIB", "0");
#else
        setenv("APS5_WRITTEN_SHADOW_MIN_KIB", "0", 1);
#endif
        {
            const auto probe = OpenVulkanTestDevice();
            if (!probe) return VulkanTestSkipped;
        }

        for (const auto* code : StoreCodes) Register(code, sizeof(StoreOne));
        for (auto& block : Staged) block = NewBlock();
        bool changedCopyBacks = false;
        for (std::uint32_t round = 1; round <= 3; ++round) {
            const auto snapshotsBefore = AgcDriver::Graphics::ChangedCopySnapshotsMade();
            StagedRun(round);
            const auto snapshots = AgcDriver::Graphics::ChangedCopySnapshotsMade() - snapshotsBefore;
            if (round == 1) changedCopyBacks = snapshots != 0;
            check(!changedCopyBacks || snapshots != 0, "round " + std::to_string(round) + " of the staged builds took no changed-copy snapshot, so an idle build still held the one of its earlier use");
            for (int wait = 0; wait < 5000 && AgcDriver::Graphics::ChangedCopySnapshotBytes() != 0; ++wait) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            check(AgcDriver::Graphics::ChangedCopySnapshotBytes() == 0, std::to_string(AgcDriver::Graphics::ChangedCopySnapshotBytes()) + " bytes of changed-copy snapshots are still held after the queue went idle");
            std::printf("overlap staged copies: round %u took %llu changed-copy snapshots and none outlived its batch\n", round, static_cast<unsigned long long>(snapshots));
        }
        std::puts("overlap staged copies: unordered staged dispatches of four builds ran in one run");
        for (auto& block : Staged) block = NewBlock();
        RefusedRun();
        std::puts("overlap staged copies: written buffers whose shadows a full device-local heap refused kept their results");
        Register(IncrementCode.data(), sizeof(IncrementCode));
        Register(AtomicAddCode.data(), sizeof(AtomicAddCode));
        Register(AtomicAddCopy.data(), sizeof(AtomicAddCopy));

        Data = NewBlock(true);
        Counters = NewBlock();
        std::uint32_t expected = 0;
        Round(1, expected, "one dispatch");
        const std::array<std::pair<std::uint64_t, std::uint64_t>, 1> watched{{{reinterpret_cast<std::uintptr_t>(Data), reinterpret_cast<std::uintptr_t>(Data) + BlockBytes}}};
        AgcDriver::GuestMemory::Rewatch(watched);
        Round(2, expected, "two unordered dispatches of one build");
        Round(4, expected, "four unordered dispatches of one build");
        std::printf("overlap staged reuse: %u increments kept\n", expected);
        for (std::uint32_t lane = 0; lane < Lanes; ++lane) std::atomic_ref<std::uint32_t>(Data[lane]).store(100u, std::memory_order_release);
        expected = 100;
        Round(4, expected, "four unordered dispatches of one build after a CPU store");
        std::uint32_t counted = 0;
        for (int round = 0; round < 3; ++round) AtomicRound(counted, "two unordered atomic dispatches, round " + std::to_string(round + 1));
        std::printf("overlap staged atomics: %u atomic adds kept\n", counted);
        Register(StoreCode.data(), sizeof(StoreCode));
        Register(CopyCode.data(), sizeof(CopyCode));
        Source = NewBlock();
        Target = NewBlock();
        for (std::uint32_t round = 1; round <= 3; ++round) ReadRound(round);
        std::puts("overlap staged reads: a later unordered dispatch read the earlier one's staged output");
        SharedReadOnlyInputRun();

        LibcRunShutdown_nid_postfix();
        std::puts("overlap staged copies tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { LibcRunShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
