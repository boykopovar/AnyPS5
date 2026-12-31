#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Context.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "Recompiler.hpp"
#include "SplitStateAbi.hpp"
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
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static void SetWorkGroupCountLimitX(VulkanDevice& device, std::uint32_t limit) { device.setWorkGroupCountLimitX(limit); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::Graphics::RuntimeSwitch;

alignas(256) constexpr std::array<std::uint32_t, 12> PlaneCode{0xd7460002u, 0x04010901u, 0xd7460003u, 0x04091004u, 0x7e0a0502u, 0xd76f0004u, 0x04092005u, 0xd76f0005u, 0x04113004u, 0xe0702000u, 0x80000503u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 11> LineCode{0x7e040300u, 0xd7460003u, 0x04091004u, 0x7e0a0502u, 0xd76f0004u, 0x04092005u, 0xd76f0005u, 0x04113004u, 0xe0702000u, 0x80000503u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 19> LdsCode{0xd7460002u, 0x04010901u, 0xd7460003u, 0x04091004u, 0x7e0a0502u, 0xd76f0004u, 0x04092005u, 0xd76f0005u, 0x04113004u, 0x340c0482u, 0xd8340000u, 0x00000506u, 0xbf8cc07fu, 0xd8d80000u, 0x05000006u, 0xbf8cc07fu, 0xe0702000u, 0x80000503u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 13> BarrierCode{0xd7460002u, 0x04010901u, 0xd7460003u, 0x04091004u, 0x7e0a0502u, 0xd76f0004u, 0x04092005u, 0xd76f0005u, 0x04113004u, 0xbf8a0000u, 0xe0702000u, 0x80000503u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 18> ScratchCode{0x7e040300u, 0xd7460003u, 0x04091004u, 0x7e0a0502u, 0xd76f0004u, 0x04092005u, 0xd76f0005u, 0x04113004u, 0x7e0e0280u, 0xdc704000u, 0x007d0507u, 0xbf8c3f70u, 0xdc304000u, 0x057d0007u, 0xbf8c3f70u, 0xe0702000u, 0x80000503u, 0xbf810000u};
constexpr std::uint32_t StoredFormat = 0x00014204u;
constexpr std::uint32_t Untouched = 0xcafebabeu;
constexpr std::size_t OutputWords = 1024;
constexpr std::size_t BlockBytes = 65536;

struct Case {
    const char* name;
    std::span<const std::uint32_t> code;
    std::array<std::uint32_t, 3> threads;
    std::uint32_t ldsDwords;
    std::uint32_t threadIds;
    std::uint32_t scratchDwords;
    std::array<std::uint32_t, 3> partialThreads;
    std::uint32_t wave;
    std::uint32_t splitGroups;
};

const std::vector<Case>& Cases() {
    static const std::vector<Case> cases{
        {"line64", LineCode, {64, 1, 1}, 0, 1, 0, {}, 64, 1},
        {"line64-wave32", LineCode, {64, 1, 1}, 0, 1, 0, {}, 32, 1},
        {"plane", PlaneCode, {16, 16, 1}, 0, 2, 0, {}, 64, 4},
        {"plane-wave32", PlaneCode, {16, 16, 1}, 0, 2, 0, {}, 32, 1},
        {"line", LineCode, {256, 1, 1}, 0, 1, 0, {}, 64, 4},
        {"line192", LineCode, {192, 1, 1}, 0, 1, 0, {}, 64, 3},
        {"line128", LineCode, {128, 1, 1}, 0, 1, 0, {}, 64, 2},
        {"line96", LineCode, {96, 1, 1}, 0, 1, 0, {}, 64, 1},
        {"plane-lds", LdsCode, {16, 16, 1}, 256, 2, 0, {}, 64, 1},
        {"plane-barrier", BarrierCode, {16, 16, 1}, 0, 2, 0, {}, 64, 1},
        {"line-scratch", ScratchCode, {256, 1, 1}, 0, 1, 1, {}, 64, 1},
        {"line-partial", LineCode, {256, 1, 1}, 0, 1, 0, {320, 1, 1}, 64, 1},
    };
    return cases;
}

std::uint64_t Fnv(std::span<const std::uint32_t> words) {
    std::uint64_t hash = 0xcbf29ce484222325ull;
    for (const auto word : words) {
        for (std::uint32_t byte = 0; byte < 4u; ++byte) {
            hash ^= (word >> (8u * byte)) & 0xffu;
            hash *= 0x100000001b3ull;
        }
    }
    return hash;
}

std::uint64_t Compile(AgcDriver::VulkanDevice& device, const Case& item, bool split, std::uint32_t* groups, std::span<const std::uint32_t> splitState = {}) {
    constexpr std::array<std::uint32_t, 4> userData{0x200000u, 4u << 16u, 1024u, StoredFormat};
    const ShaderRecompiler::ShaderComputeStageInfo compute{item.threads, item.ldsDwords, {true, false, false}, false, item.threadIds, item.partialThreads, item.scratchDwords};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(item.code.data()), item.code, 0, {}},
        {item.wave, 0, userData, compute, std::nullopt, std::nullopt, {}, std::nullopt},
        device.ComputeTarget(item.wave),
        {0, 0, 0, 128}};
    request.context.splitState = splitState;
    request.target.splitWaveGroups = split;
    const auto result = ShaderRecompiler::Recompile(request);
    *groups = result.groupMultiplier;
    return Fnv(result.spirv.Words());
}

bool SplitApplies(const AgcDriver::VulkanDevice& device) {
    const auto target = device.ComputeTarget(64);
    return target.spannedWaves && target.subgroupSize == 32u;
}

void Forms(AgcDriver::VulkanDevice& device) {
    const bool applies = SplitApplies(device);
    const auto target = device.ComputeTarget(64);
    std::printf("wave64 target subgroup %u spannedWaves %d: the split %s\n", target.subgroupSize, target.spannedWaves ? 1 : 0, applies ? "applies" : "does not apply");
    for (const auto& item : Cases()) {
        const auto expectedGroups = applies ? item.splitGroups : 1u;
        std::uint32_t groups = 0;
        const auto plain = Compile(device, item, false, &groups);
        Require(groups == 1u, std::string(item.name) + ": the plain request multiplied the workgroups");
        const auto split = Compile(device, item, true, &groups);
        Require(groups == expectedGroups, std::string(item.name) + ": the split request multiplies the workgroups by " + std::to_string(groups) + ", expected " + std::to_string(expectedGroups));
        Require(expectedGroups != 1u || split == plain, std::string(item.name) + ": a program the split does not apply to compiled differently with the split requested");
        Require(expectedGroups == 1u || split != plain, std::string(item.name) + ": the split form compiled to the plain module");
        std::printf("form %s split %u %016llx\n", item.name, expectedGroups, static_cast<unsigned long long>(split));
    }
    const Case splitPart{"line128-split-state", LineCode, {128, 1, 1}, 0, 1, 0, {}, 64, 1};
    const auto encodedState = ShaderRecompiler::SplitStateAbi::Encode(ShaderRecompiler::SplitStateAbi::Plan{});
    std::uint32_t splitPartGroups = 0;
    const auto splitPartPlain = Compile(device, splitPart, false, &splitPartGroups, encodedState);
    Require(splitPartGroups == 1u, "line128-split-state: the plain request multiplied the workgroups");
    const auto splitPartRequested = Compile(device, splitPart, true, &splitPartGroups, encodedState);
    Require(splitPartGroups == 1u && splitPartRequested == splitPartPlain, "line128-split-state: a split-state part multiplied the workgroups or changed module");
}

std::uint8_t* AllocateGuestBlock(std::size_t bytes) {
    std::uint8_t* block = nullptr;
#ifdef _WIN32
    block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, 65536));
    if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    constexpr std::uintptr_t alignment = 65536;
    void* mapped = mmap(nullptr, bytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapped != MAP_FAILED) {
        const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
        const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
        if (aligned != begin) munmap(mapped, aligned - begin);
        if (aligned + bytes != begin + bytes + alignment) munmap(reinterpret_cast<void*>(aligned + bytes), begin + alignment - aligned);
        block = reinterpret_cast<std::uint8_t*>(aligned);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
    }
#endif
    Require(block != nullptr, "cannot allocate the guest block for the output");
    std::memset(block, 0, bytes);
    GuestAllocations::Mutation().Add(block, bytes, true, true, true);
    return block;
}

std::span<std::uint32_t> GuestOutput() {
    return {reinterpret_cast<std::uint32_t*>(AllocateGuestBlock(BlockBytes)), OutputWords};
}

struct Launch {
    std::span<const std::uint32_t> code;
    std::array<std::uint32_t, 3> threads;
    std::uint32_t rsrc2;
    std::uint32_t x;
    std::uint32_t initiator;
};

std::vector<std::uint32_t> Words(std::span<std::uint32_t> output, const Launch& launch) {
    const auto address = reinterpret_cast<std::uintptr_t>(output.data());
    const auto program = reinterpret_cast<std::uintptr_t>(launch.code.data());
    return {
        0xc0037600u, 0x207, launch.threads[0], launch.threads[1], launch.threads[2],
        0xc0027600u, 0x20c, static_cast<std::uint32_t>(program >> 8u), static_cast<std::uint32_t>(program >> 40u),
        0xc0017600u, 0x213, launch.rsrc2,
        0xc0047600u, 0x240, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), static_cast<std::uint32_t>(output.size()), StoredFormat,
    };
}

std::vector<std::uint32_t> Submit(std::span<std::uint32_t> output, std::vector<std::uint32_t> words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(output.data()), output.size_bytes());
    return {output.begin(), output.end()};
}

std::vector<std::uint32_t> Run(std::span<std::uint32_t> output, const Launch& launch) {
    std::fill(output.begin(), output.end(), Untouched);
    auto words = Words(output, launch);
    words.insert(words.end(), {0xc0031500u, launch.x, 1, 1, launch.initiator});
    return Submit(output, std::move(words));
}

std::vector<std::uint32_t> RunIndirect(std::span<std::uint32_t> output, const Launch& launch) {
    std::fill(output.begin(), output.end(), Untouched);
    auto* arguments = reinterpret_cast<std::uint32_t*>(reinterpret_cast<std::uint8_t*>(output.data()) + BlockBytes / 2u);
    arguments[0] = launch.x;
    arguments[1] = 1;
    arguments[2] = 1;
    arguments[3] = 0;
    const auto table = reinterpret_cast<std::uintptr_t>(arguments);
    auto words = Words(output, launch);
    words.insert(words.end(), {0xc0021102u, 1u, static_cast<std::uint32_t>(table), static_cast<std::uint32_t>(table >> 32u), 0xc0011600u, 0u, launch.initiator});
    return Submit(output, std::move(words));
}

std::vector<std::uint32_t> ExpectedWaves(std::uint32_t groupThreads, std::uint32_t totalThreads) {
    std::vector<std::uint32_t> expected(OutputWords, Untouched);
    for (std::uint32_t thread = 0; thread < totalThreads; ++thread) {
        const auto group = thread / groupThreads;
        const auto linear = thread % groupThreads;
        const auto first = linear / 64u * 64u;
        expected.at(group * 256u + linear) = (group << 24u) | (first << 16u) | linear;
    }
    return expected;
}

void Same(const std::vector<std::uint32_t>& actual, const std::vector<std::uint32_t>& expected, const std::string& what) {
    for (std::size_t index = 0; index < expected.size(); ++index) {
        if (actual[index] != expected[index]) {
            char text[160];
            std::snprintf(text, sizeof(text), ": word %zu holds 0x%08x, expected 0x%08x", index, actual[index], expected[index]);
            throw std::runtime_error(what + text);
        }
    }
}

std::uint32_t Rsrc2(std::uint32_t threadIds, std::uint32_t ldsDwords) {
    return (4u << 1u) | (1u << 7u) | ((threadIds - 1u) << 11u) | ((ldsDwords / 128u) << 15u);
}

void Staged(std::span<std::uint32_t> output, const Launch& launch, const std::vector<std::uint32_t>& expected, bool split, const std::string& name) {
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::SplitWaveGroups, false);
    Same(Run(output, launch), expected, name + " with the switch unset");
    const auto before = AgcDriver::VulkanDevice::SplitWaveDispatches();
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::SplitWaveGroups, true);
    Same(Run(output, launch), expected, name + " at the first dispatch with the switch set");
    Require(AgcDriver::VulkanDevice::SplitWaveDispatches() == before, name + ": the first dispatch with the switch set ran the split form before its pipeline was built in the background");
    AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    Same(Run(output, launch), expected, name + " after the background build with the switch set");
    Require(AgcDriver::VulkanDevice::SplitWaveDispatches() == before + (split ? 1u : 0u), name + (split ? ": the dispatch after the background build did not run the split form" : ": a program the split does not apply to ran it"));
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::SplitWaveGroups, false);
    Same(Run(output, launch), expected, name + " after the switch was unset again");
    Require(AgcDriver::VulkanDevice::SplitWaveDispatches() == before + (split ? 1u : 0u), name + ": the split form ran after the switch was unset");
}

void ChunkBoundary(AgcDriver::VulkanDevice& device, std::span<std::uint32_t> output, bool applies) {
    struct LimitGuard {
        AgcDriver::VulkanDevice& device;
        std::uint32_t saved;
        explicit LimitGuard(AgcDriver::VulkanDevice& target, std::uint32_t limit) : device(target), saved(target.WorkGroupCountLimit()[0]) {
            AgcDriver::VulkanDeviceTestAccess::SetWorkGroupCountLimitX(device, limit);
        }
        ~LimitGuard() {
            AgcDriver::VulkanDeviceTestAccess::SetWorkGroupCountLimitX(device, saved);
        }
    };

    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(output.data()));
    const std::array<std::uint32_t, 4> userData{
        static_cast<std::uint32_t>(address),
        static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u),
        static_cast<std::uint32_t>(output.size()),
        StoredFormat};
    const auto compileForOutput = [&](std::span<const std::uint32_t> code, std::array<std::uint32_t, 3> threads, std::uint32_t threadIds) {
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
        const ShaderRecompiler::ShaderComputeStageInfo compute{threads, 0, {true, false, false}, false, threadIds};
        ShaderRecompiler::RecompileRequest request{
            {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
            {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
            device.ComputeTarget(64),
            {0, 0, 0, 128},
            std::nullopt,
            false};
        request.target.splitWaveGroups = true;
        return ShaderRecompiler::Recompile(request);
    };

    const auto line192 = compileForOutput(std::span<const std::uint32_t>(LineCode), {192, 1, 1}, 1);
    Require(line192.groupMultiplier == (applies ? 3u : 1u), "chunk boundary: unexpected 192x1 groupMultiplier");
    const auto plane256 = compileForOutput(std::span<const std::uint32_t>(PlaneCode), {16, 16, 1}, 2);
    Require(plane256.groupMultiplier == (applies ? 4u : 1u), "chunk boundary: unexpected 16x16 groupMultiplier");

    {
        LimitGuard guard(device, 10u);
        std::fill(output.begin(), output.end(), Untouched);
        const auto beforeLine = AgcDriver::VulkanDevice::SplitWaveDispatches();
        device.Dispatch(line192, 4, 1, 1, {}, reinterpret_cast<std::uintptr_t>(LineCode.data()));
        device.WaitIdle();
        AgcDriver::GuestMemory::FlushGpuWrites(address, output.size_bytes());
        Require(AgcDriver::VulkanDevice::SplitWaveDispatches() == beforeLine + (applies ? 1u : 0u), "chunk boundary: 192x1 dispatch did not match expected split form count");
        Same({output.begin(), output.end()}, ExpectedWaves(192, 768), "a 192x1 dispatch one guest group past the x-chunk boundary");

        std::fill(output.begin(), output.end(), Untouched);
        const auto beforePlane = AgcDriver::VulkanDevice::SplitWaveDispatches();
        device.Dispatch(plane256, 3, 1, 1, {}, reinterpret_cast<std::uintptr_t>(PlaneCode.data()));
        device.WaitIdle();
        AgcDriver::GuestMemory::FlushGpuWrites(address, output.size_bytes());
        Require(AgcDriver::VulkanDevice::SplitWaveDispatches() == beforePlane + (applies ? 1u : 0u), "chunk boundary: 16x16 dispatch did not match expected split form count");
        Same({output.begin(), output.end()}, ExpectedWaves(256, 768), "a 16x16 dispatch one guest group past the x-chunk boundary");
    }

    if (applies) {
        LimitGuard guard(device, 2u);
        bool refused = false;
        try {
            device.Dispatch(line192, 4, 1, 1, {}, reinterpret_cast<std::uintptr_t>(LineCode.data()));
        } catch (const std::runtime_error& error) {
            Require(std::string(error.what()).find("holds fewer workgroups than one split guest workgroup needs") != std::string::npos, "chunk boundary: unexpected zero-step refusal: " + std::string(error.what()));
            refused = true;
        }
        device.WaitIdle();
        Require(refused, "chunk boundary: a workgroup limit below groupMultiplier was not refused");
    }
}

std::uint32_t ServedCallee(std::uint32_t value, std::uint32_t callee) {
    switch (callee % 3u) {
        case 0: return value + 5u;
        case 1: return value + 64u;
        default: return value << 1u;
    }
}

void CheckSplitTableCall128(bool checkClock = false) {
    constexpr std::uint32_t TableLanes = 128;
    constexpr std::uint32_t TableGroups = 4;
    constexpr std::uint32_t TotalInvocations = TableLanes * TableGroups;
    constexpr std::uint32_t TableUserData = 14;
    constexpr std::uint32_t TableOffset = 0x270;
    constexpr std::uint32_t MaxCalls = 8;
    constexpr std::size_t TableBlockBytes = 131072;
    constexpr std::size_t CallerOffset = 0x0000;
    constexpr std::size_t InputOffset = 0x2000;
    constexpr std::size_t OutputOffset = 0x3000;
    constexpr std::size_t UserBlockOffset = 0x5000;
    constexpr std::size_t TableEntriesOffset = 0x8000;
    constexpr std::size_t CalleeOffset = 0x1f000;

    auto* block = AllocateGuestBlock(TableBlockBytes);
    std::vector<std::uint32_t> caller{0x8f15870eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa047eu, 0xbe960380u, 0x36080087u, 0x4a080881u};
    const auto loop = static_cast<std::int32_t>(caller.size());
    caller.insert(caller.end(), {0x8f148416u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu, 0x80168116u, 0x7da20816u});
    caller.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(caller.size() + 1u)) & 0xffffu));
    caller.insert(caller.end(), {0xbefe042au, 0xe0701000u, 0x80010102u, 0xbf810000u});
    std::memcpy(block + CallerOffset, caller.data(), caller.size() * sizeof(std::uint32_t));

    const std::array<std::vector<std::uint32_t>, 3> callees{{
        {0xbf068000u, 0x4a020285u, 0xbe80200eu},
        {0x4a0202c0u, 0xbe80200eu},
        {0x34020281u, 0xbe80200eu},
    }};
    std::array<std::uint64_t, 3> targets{};
    for (std::size_t index = 0; index < callees.size(); ++index) {
        const auto offset = CalleeOffset + index * 0x100u;
        std::memcpy(block + offset, callees[index].data(), callees[index].size() * sizeof(std::uint32_t));
        targets[index] = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block + offset));
    }

    auto* input = reinterpret_cast<std::uint32_t*>(block + InputOffset);
    auto* output = reinterpret_cast<std::uint32_t*>(block + OutputOffset);
    for (std::uint32_t index = 0; index < TotalInvocations; ++index) {
        input[index] = 0x9e3779b9u * (index + 1u);
        output[index] = Untouched;
    }

    auto* table = reinterpret_cast<std::uint64_t*>(block + TableEntriesOffset);
    constexpr std::size_t EntryCount = 64u;
    for (std::size_t entry = 0; entry < EntryCount; ++entry) table[entry * 2u] = targets[entry % 3u];

    const auto bufferDescriptor = [](const void* data, std::uint32_t bytes) {
        const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
        return std::array<std::uint32_t, 4>{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
    };
    const auto tableDescriptor = bufferDescriptor(table, static_cast<std::uint32_t>(EntryCount * 16u));
    std::memcpy(block + UserBlockOffset + TableOffset, tableDescriptor.data(), sizeof(tableDescriptor));

    std::vector<std::uint32_t> userData(TableUserData, 0u);
    const auto inputDescriptor = bufferDescriptor(input, TotalInvocations * 4u);
    const auto outputDescriptor = bufferDescriptor(output, TotalInvocations * 4u);
    std::copy(inputDescriptor.begin(), inputDescriptor.end(), userData.begin());
    std::copy(outputDescriptor.begin(), outputDescriptor.end(), userData.begin() + 4);
    const auto userBlock = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block + UserBlockOffset));
    userData[12] = static_cast<std::uint32_t>(userBlock);
    userData[13] = static_cast<std::uint32_t>(userBlock >> 32u);

    const auto callerAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block + CallerOffset));
    std::vector<std::uint32_t> words;
    const auto setReg = [&](std::uint32_t offset, std::uint32_t value) {
        words.insert(words.end(), {0xc0017600u, offset, value});
    };
    setReg(0x20c, static_cast<std::uint32_t>(callerAddress >> 8u));
    setReg(0x20d, static_cast<std::uint32_t>(callerAddress >> 40u) & 0xffu);
    setReg(0x212, 13u);
    setReg(0x207, TableLanes);
    setReg(0x208, 1u);
    setReg(0x209, 1u);
    setReg(0x213, (static_cast<std::uint32_t>(userData.size()) << 1u) | (1u << 7u));
    for (std::uint32_t index = 0; index < userData.size(); ++index) setReg(0x240 + index, userData[index]);
    words.insert(words.end(), {0xc0031500u, TableGroups, 1u, 1u, 0x41u});

    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::SplitWaveGroups, true);
    const auto before = AgcDriver::VulkanDevice::SplitWaveDispatches();
    const auto initial = KernelGuestClockPauseGeneration_nid_no_patch();
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    const auto cold = KernelGuestClockPauseGeneration_nid_no_patch();
    const std::vector<std::uint32_t> untouched(TotalInvocations, Untouched);
    AgcDriver::GuestMemory::Write(reinterpret_cast<std::uintptr_t>(output), std::as_bytes(std::span(untouched)));
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
    const auto warm = KernelGuestClockPauseGeneration_nid_no_patch();
    if (checkClock) {
        const bool enabled = KernelGuestClockPauseEnabled_nid_no_patch();
        std::cout << "Split table clock holds on miss " << cold - initial << ", on hit " << warm - cold << '\n';
        Require(enabled ? cold > initial : cold == initial, "unexpected split table clock holds on a cold dispatch");
        Require(warm == cold, "a cached split table dispatch held the guest clock");
        if (enabled) {
            KernelPauseGuestClock_nid_no_patch();
            KernelResumeGuestClock_nid_no_patch();
            Require(KernelGuestClockPauseGeneration_nid_no_patch() == warm + 1, "split table compilation left the clock paused");
        }
    }
    Require(AgcDriver::VulkanDevice::SplitWaveDispatches() == before, "a 128-thread split table call multiplied its workgroups");
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::SplitWaveGroups, false);

    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(output), TotalInvocations * sizeof(std::uint32_t));
    for (std::uint32_t index = 0; index < TotalInvocations; ++index) {
        auto expected = input[index];
        const auto calls = (index & (MaxCalls - 1u)) + 1u;
        for (std::uint32_t call = 0; call < calls; ++call) expected = ServedCallee(expected, call);
        if (output[index] != expected) {
            char text[160];
            std::snprintf(text, sizeof(text), "128-thread split table call: invocation %u holds 0x%08x, expected 0x%08x", index, output[index], expected);
            throw std::runtime_error(text);
        }
    }
}

void Dispatches(std::span<std::uint32_t> output, bool applies) {
    Staged(output, {PlaneCode, {16, 16, 1}, Rsrc2(2, 0), 4, 0x41u}, ExpectedWaves(256, 1024), applies, "a 16x16 workgroup");
    Staged(output, {LineCode, {256, 1, 1}, Rsrc2(1, 0), 4, 0x41u}, ExpectedWaves(256, 1024), applies, "a 256x1 workgroup");
    Staged(output, {LineCode, {192, 1, 1}, Rsrc2(1, 0), 4, 0x41u}, ExpectedWaves(192, 768), applies, "a 192x1 workgroup");
    Staged(output, {LdsCode, {16, 16, 1}, Rsrc2(2, 256), 4, 0x41u}, ExpectedWaves(256, 1024), false, "a 16x16 workgroup using LDS");
    Staged(output, {BarrierCode, {16, 16, 1}, Rsrc2(2, 0), 4, 0x41u}, ExpectedWaves(256, 1024), false, "a 16x16 workgroup with a barrier");
    Staged(output, {LineCode, {96, 1, 1}, Rsrc2(1, 0), 4, 0x41u}, ExpectedWaves(96, 384), false, "a 96x1 workgroup");
    Staged(output, {LineCode, {256, 1, 1}, Rsrc2(1, 0), 320, 0x61u}, ExpectedWaves(256, 320), false, "a partial 256x1 workgroup");
    const Launch indirect{PlaneCode, {16, 16, 1}, Rsrc2(2, 0), 4, 0x41u};
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::SplitWaveGroups, true);
    const auto before = AgcDriver::VulkanDevice::SplitWaveDispatches();
    Same(RunIndirect(output, indirect), ExpectedWaves(256, 1024), "an indirect 16x16 dispatch with the switch set");
    AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    Same(RunIndirect(output, indirect), ExpectedWaves(256, 1024), "an indirect 16x16 dispatch after the background builds");
    Require(AgcDriver::VulkanDevice::SplitWaveDispatches() == before, "an indirect dispatch ran the split form");
    Same(Run(output, indirect), ExpectedWaves(256, 1024), "a direct 16x16 dispatch after the indirect ones");
    Require(AgcDriver::VulkanDevice::SplitWaveDispatches() == before + (applies ? 1u : 0u), "the direct dispatch beside the indirect ones did not run the split form");
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::SplitWaveGroups, false);
    CheckSplitTableCall128();
}

void Oversized(std::span<std::uint32_t> output) {
#ifdef _WIN32
    Require(_putenv_s("APS5_SKIP_REFUSED_DISPATCHES", "1") == 0, "cannot set APS5_SKIP_REFUSED_DISPATCHES");
    Require(_putenv_s("APS5_MAX_COMPUTE_SPIRV_WORDS", "1") == 0, "cannot set APS5_MAX_COMPUTE_SPIRV_WORDS");
#else
    Require(setenv("APS5_SKIP_REFUSED_DISPATCHES", "1", 1) == 0, "cannot set APS5_SKIP_REFUSED_DISPATCHES");
    Require(setenv("APS5_MAX_COMPUTE_SPIRV_WORDS", "1", 1) == 0, "cannot set APS5_MAX_COMPUTE_SPIRV_WORDS");
#endif
    Require(AgcDriver::DriverDetail::SkipRefusedDispatches() && AgcDriver::DriverDetail::MaxComputeSpirvWords() == 1u, "the oversized check runs with an earlier APS5_MAX_COMPUTE_SPIRV_WORDS");
    const std::vector<std::uint32_t> untouched(output.size(), Untouched);
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::SplitWaveGroups, false);
    Same(Run(output, {LineCode, {256, 1, 1}, Rsrc2(1, 0), 4, 0x41u}), untouched, "a refused dispatch above APS5_MAX_COMPUTE_SPIRV_WORDS");
    AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    const auto ahead = AgcDriver::VulkanDevice::ComputePipelineCounts().ahead;
    const auto split = AgcDriver::VulkanDevice::SplitWaveDispatches();
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::SplitWaveGroups, true);
    Same(Run(output, {PlaneCode, {16, 16, 1}, Rsrc2(2, 0), 4, 0x41u}), untouched, "a refused 16x16 dispatch above APS5_MAX_COMPUTE_SPIRV_WORDS");
    AgcDriver::DriverDetail::AwaitLibraryPrebuilds();
    AgcDriver::Graphics::RuntimeSwitches::Assign(RuntimeSwitch::SplitWaveGroups, false);
    Require(AgcDriver::VulkanDevice::ComputePipelineCounts().ahead == ahead, "a split-wave form above APS5_MAX_COMPUTE_SPIRV_WORDS was built in the background");
    Require(AgcDriver::VulkanDevice::SplitWaveDispatches() == split, "a split-wave form above APS5_MAX_COMPUTE_SPIRV_WORDS was dispatched");
}

}

int main(int argc, char** argv) {
    try {
        const std::string mode = argc == 2 ? argv[1] : "";
        Require(argc == 1 || mode == "--forms" || mode == "--dispatch" || mode == "--oversized" || mode == "--clock" || mode == "--clock-capture", "usage: agc_driver_split_wave_groups_tests [--forms|--dispatch|--oversized|--clock|--clock-capture]");
#ifdef _WIN32
        Require(_putenv_s("APS5_SPLIT_TABLE_CALLS", "1") == 0, "cannot set APS5_SPLIT_TABLE_CALLS");
#else
        Require(setenv("APS5_SPLIT_TABLE_CALLS", "1", 1) == 0, "cannot set APS5_SPLIT_TABLE_CALLS");
#endif
        const bool runDispatch = argc == 1 || mode == "--dispatch";
        std::span<std::uint32_t> output;
        bool applies = false;
        {
            auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            applies = SplitApplies(*device);
            if (argc == 1 || mode == "--forms") Forms(*device);
            if (runDispatch || mode == "--oversized") output = GuestOutput();
            if (runDispatch) ChunkBoundary(*device, output, applies);
        }
        if (runDispatch) Dispatches(output, applies);
        if (mode == "--oversized") Oversized(output);
        if (mode == "--clock") CheckSplitTableCall128(true);
        if (mode == "--clock-capture") {
            Require(std::getenv("APS5_PAUSE_CLOCK_FOR_PIPELINES") == nullptr && KernelGuestClockPauseEnabled_nid_no_patch(), "the test needs only frame capture to enable clock holds");
            const auto before = KernelGuestClockPausedNanos_nid_no_patch();
            const auto generation = KernelGuestClockPauseGeneration_nid_no_patch();
            CheckSplitTableCall128();
            Require(KernelGuestClockPauseGeneration_nid_no_patch() == generation && KernelGuestClockPausedNanos_nid_no_patch() == before, "frame capture alone paused a split table dispatch");
        }
        AgcDriverShutdown_nid_postfix();
        std::puts("split wave group tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
