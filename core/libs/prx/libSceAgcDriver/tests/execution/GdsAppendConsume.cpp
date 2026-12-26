#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "tests/TemporaryFile.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
#else
#include <unistd.h>
#endif
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static void SetWorkGroupCountLimitX(VulkanDevice& device, std::uint32_t limit) { device.setWorkGroupCountLimitX(limit); }
    static void SetWorkGroupCountLimitY(VulkanDevice& device, std::uint32_t limit) { device.setWorkGroupCountLimitY(limit); }
};

}

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t MaxThreads = 64;
constexpr std::uint32_t Results = 4;
constexpr std::uint32_t Counters = 4;
constexpr std::uint32_t CounterOffset = 0x10;
constexpr std::array<std::uint32_t, Counters> Starts{1000, 2000, 3000, 4000};
constexpr std::uint32_t UntouchedAppend = 0x5eed0001u;
constexpr std::uint32_t UntouchedConsume = 0x5eed0002u;
constexpr std::uint32_t UntouchedOrdered = 0x5eed0003u;
constexpr std::size_t ActiveLanesLiteral = 12;
constexpr std::size_t OrderedWaveMaskLiteral = 5;
constexpr std::size_t OrderedM0Literal = 7;
constexpr std::size_t OrderedFirstLaneLiteral = 9;
constexpr std::size_t OrderedOperationLiteral = 10;
constexpr std::uint32_t OrderedAdd = 0xd8fe0310u;
constexpr std::uint32_t OrderedSwap = 0xd8fe1310u;
alignas(256) std::array<std::uint32_t, MaxThreads * Results> Output{};
alignas(16) std::array<std::uint32_t, Counters> CounterReadback{};

alignas(256) auto Code = std::to_array<std::uint32_t>({
    0x34060082,
    0x7e0c02ff, UntouchedAppend, 0x7e0e02ff, UntouchedConsume,
    0xbefc03ff, 0x0000ffff,
    0xd8fa0010, 0x04000000,
    0xd8f60014, 0x05000000,
    0x7da800ff, 0,
    0xd8fa0018, 0x06000000,
    0xd8f6001c, 0x07000000,
    0xbefe04c1,
    0xbf8cc07f,
    0xe0702000, 0x80000403, 0xe0702004, 0x80000503, 0xe0702008, 0x80000603, 0xe070200c, 0x80000703,
    0xbf810000,
});

alignas(256) auto OrderedCode = std::to_array<std::uint32_t>({
    0x34060082,
    0x4a020083,
    0x7e0a02ff, UntouchedOrdered,
    0x360400ff, 0x0000003f,
    0xbefc03ff, 0x0000ffff,
    0x7da604ff, 0x00000000,
    OrderedAdd, 0x05000001,
    0xbefe04c1,
    0xbf8cc07f,
    0xe0702000, 0x80000503,
    0xbf810000,
});

constexpr std::uint32_t OrderedGroups = 64;
constexpr std::uint32_t OrderedGroupLanes = 32;
constexpr std::uint32_t OrderedGroupPasses = 8;
constexpr std::uint32_t MultiWaveGroups = 16;
constexpr std::uint32_t MultiWaveGroupLanes = 128;
constexpr std::uint32_t TimeoutGroups = 4;
constexpr std::uint32_t SkippedGroup = 1;
constexpr std::size_t GroupShiftLiteral = 2;
constexpr std::uint32_t SingleWaveShift = 0x8f058704u;
constexpr std::uint32_t MultiWaveShift = 0x8f058904u;
alignas(256) std::array<std::uint32_t, OrderedGroups * OrderedGroupLanes> GroupOutput{};

alignas(256) auto OrderedGroupCode = std::to_array<std::uint32_t>({
    0x7e0a02ff, UntouchedOrdered,
    0x8f058704,
    0xbefc03ff, 0x0000ffff,
    0x7e0202ff, 0x00000001,
    OrderedAdd, 0x05000001,
    0xbf8cc07f,
    0xe0702000, 0x05000500,
    0xbf810000,
});

alignas(256) auto DelayedFirstGroupCode = std::to_array<std::uint32_t>({
    0x7e0a02ff, UntouchedOrdered,
    SingleWaveShift,
    0xbefc03ff, 0x0000ffff,
    0xbe860380,
    0xbf078004,
    0xbf850005,
    0xbe8603ff, 0x00040000,
    0x80868106,
    0xbf078006,
    0xbf85fffd,
    0x7e0202ff, 0x00000001,
    0x4a020206,
    OrderedAdd, 0x05000001,
    0xbf8cc07f,
    0xe0702000, 0x05000500,
    0xbf810000,
});

alignas(256) auto SkippedGroupCode = std::to_array<std::uint32_t>({
    0x7e0a02ff, UntouchedOrdered,
    SingleWaveShift,
    0xbefc03ff, 0x0000ffff,
    0x7e0202ff, 0x00000001,
    0xbf060004u | (SkippedGroup + 0x80u) << 8u,
    0xbf850002,
    OrderedAdd, 0x05000001,
    0xbf8cc07f,
    0xe0702000, 0x05000500,
    0xbf810000,
});

constexpr std::uint32_t LastGuestDword = AgcDriver::Pm4::GdsBytes - 4u;
constexpr std::uint32_t LastGuestValue = 0x1234u;
constexpr std::uint32_t TurnSentinel = 0x7777u;

alignas(256) auto BoundaryCode = std::to_array<std::uint32_t>({
    0x34120082,
    0xbefc03ff, 0x0000ffff,
    0x7e1002ff, LastGuestDword,
    0x7e0602ff, AgcDriver::Pm4::GdsBytes,
    0x7e0802ff, 0x00000bad,
    0x7e0e0281,
    0xd8da0000, 0x01000008,
    0xd8da0000, 0x02000003,
    0xd8360000, 0x00000403,
    0xd8820000, 0x05000403,
    0xd8820000, 0x06000708,
    0xbf8cc07f,
    0xe0702000, 0x80000109, 0xe0702004, 0x80000209, 0xe0702008, 0x80000509, 0xe070200c, 0x80000609,
    0xbf810000,
});

constexpr std::uint32_t ChunkSkippedRow = 1;
alignas(256) std::array<std::uint32_t, (65536u + 2u) * OrderedGroupLanes> ChunkOutput{};

alignas(256) auto ChunkSkipCode = std::to_array<std::uint32_t>({
    0x7e0a02ff, UntouchedOrdered,
    0x8f068705,
    0xbefc03ff, 0x0000ffff,
    0x7e0202ff, 0x00000001,
    0xbf060005u | (ChunkSkippedRow + 0x80u) << 8u,
    0xbf850002,
    OrderedAdd, 0x05000001,
    0xbf8cc07f,
    0xe0702000, 0x06000500,
    0xbf810000,
});

constexpr std::uint32_t RowColumns = 4;
constexpr std::uint32_t RowCount = 4;
constexpr std::uint32_t RowPlanes = 2;
alignas(256) std::array<std::uint32_t, RowColumns * RowCount * RowPlanes * OrderedGroupLanes> RowOutput{};

alignas(256) auto RowOrderCode = std::to_array<std::uint32_t>({
    0x7e0a02ff, UntouchedOrdered,
    0x8f068b06,
    0x8f078905,
    0x80060706,
    0x8f078704,
    0x80060706,
    0xbefc03ff, 0x0000ffff,
    0x7e0202ff, 0x00000001,
    OrderedAdd, 0x05000001,
    0xbf8cc07f,
    0xe0702000, 0x06000500,
    0xbf810000,
});

alignas(256) constexpr std::array<std::uint32_t, 22> FaultAppendCode{
    0x34040084, 0x4a0404ff, 0x00010800, 0x34080081, 0x36080882, 0x4a040504, 0x34060083, 0x4a0606ff, 0x00008000,
    0xdc388ff8, 0x04000002, 0xbf8c3f70, 0xbf8a0000,
    0xbefc03ff, 0x0000ffff, 0xd8fa0010, 0x04000000,
    0xdc708000, 0x00000503, 0xdc708004, 0x00000703, 0xbf810000,
};

struct OrderedRun {
    std::uint32_t m0;
    std::uint32_t firstLaneEighths;
};

constexpr std::array<OrderedRun, 4> OrderedRuns{{{0, 0}, {7, 0}, {7, 2}, {7, 5}}};

struct Workgroup {
    std::uint32_t threads;
    std::uint32_t waveSize;
    std::uint32_t activeLanes;

    std::string Name() const {
        return "wave" + std::to_string(waveSize) + " " + std::to_string(threads) + " threads, " + std::to_string(activeLanes) + " active";
    }
};

constexpr std::array<Workgroup, 4> Workgroups{{{32, 32, 32}, {32, 32, 20}, {64, 32, 40}, {64, 64, 40}}};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), count, 0x11016facu};
}

std::vector<std::uint32_t> Packet(std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    std::vector<std::uint32_t> result{0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u)};
    result.insert(result.end(), payload);
    return result;
}

void Execute(AgcDriver::QueueState& queue, const std::vector<std::uint32_t>& packet) {
    AgcDriver::Pm4::Validate(packet, 0);
    AgcDriver::Pm4::Execute(packet, queue);
}

void SetCounters(AgcDriver::QueueState& queue) {
    for (std::uint32_t counter = 0; counter < Counters; ++counter) Execute(queue, Packet(0x50, {0x40100000u, Starts[counter], 0, CounterOffset + counter * 4u, 0, 4}));
}

std::array<std::uint32_t, Counters> ReadCounters(AgcDriver::QueueState& queue) {
    CounterReadback.fill(0xdeadbeefu);
    const auto address = reinterpret_cast<std::uintptr_t>(CounterReadback.data());
    Execute(queue, Packet(0x50, {0x20000000u, CounterOffset, 0, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), Counters * 4u}));
    return CounterReadback;
}

void Run(AgcDriver::VulkanDevice& device, const Workgroup& workgroup, std::span<const std::uint32_t> code) {
    Output.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(4, 0u);
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size()));
    std::copy(output.begin(), output.end(), userData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{workgroup.threads, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {workgroup.waveSize, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

std::uint32_t OrderedTimeouts() {
    return *reinterpret_cast<const volatile std::uint32_t*>(AgcDriver::Pm4::GdsAddress() + AgcDriver::Pm4::GdsOrderedTimeoutsOffset);
}

void RunGroups(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::uint32_t groups = OrderedGroups, std::uint32_t lanes = OrderedGroupLanes) {
    GroupOutput.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(4, 0u);
    const auto output = BufferDescriptor(GroupOutput.data(), static_cast<std::uint32_t>(GroupOutput.size()));
    std::copy(output.begin(), output.end(), userData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{lanes, 1, 1}, 0, {true, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, groups, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void CheckOrderedGroups(const std::string& what, std::uint32_t start, const std::array<std::uint32_t, Counters>& counters, std::uint32_t timeoutsBefore, std::uint32_t groups = OrderedGroups, std::uint32_t lanes = OrderedGroupLanes) {
    const auto waves = lanes / OrderedGroupLanes;
    for (std::uint32_t group = 0; group < groups; ++group) {
        for (std::uint32_t lane = 0; lane < lanes; ++lane) {
            const auto actual = GroupOutput[group * lanes + lane];
            const auto expected = start + group * waves + lane / OrderedGroupLanes;
            Require(actual == expected, what + ": group " + std::to_string(group) + " lane " + std::to_string(lane) + " returned " + std::to_string(actual) + ", expected " + std::to_string(expected) + " (the counter in launch order)");
        }
    }
    Require(counters[0] == start + groups * waves, what + ": GDS counter 0 is " + std::to_string(counters[0]) + ", expected " + std::to_string(start + groups * waves));
    Require(OrderedTimeouts() == timeoutsBefore, what + ": " + std::to_string(OrderedTimeouts() - timeoutsBefore) + " waves gave up waiting for their turn");
}

void CheckSkippedGroup(std::uint32_t start, const std::array<std::uint32_t, Counters>& counters, std::uint32_t timeoutsBefore) {
    const auto what = std::to_string(TimeoutGroups) + " single-wave groups, group " + std::to_string(SkippedGroup) + " skips ds_ordered_count";
    std::vector<std::uint32_t> seen;
    std::vector<std::uint32_t> expected;
    for (std::uint32_t group = 0; group < TimeoutGroups; ++group) {
        const auto value = GroupOutput[group * OrderedGroupLanes];
        for (std::uint32_t lane = 0; lane < OrderedGroupLanes; ++lane) {
            const auto actual = GroupOutput[group * OrderedGroupLanes + lane];
            Require(actual == value, what + ": group " + std::to_string(group) + " lane " + std::to_string(lane) + " returned " + std::to_string(actual) + ", its lane 0 " + std::to_string(value));
        }
        if (group < SkippedGroup) {
            Require(value == start + group, what + ": group " + std::to_string(group) + " before the skipped one returned " + std::to_string(value) + ", expected " + std::to_string(start + group));
        } else if (group == SkippedGroup) {
            Require(value == UntouchedOrdered, what + ": the skipped group was written " + std::to_string(value));
        } else {
            seen.push_back(value);
            expected.push_back(start + group - 1u);
        }
    }
    std::sort(seen.begin(), seen.end());
    Require(seen == expected, what + ": the groups after the skipped one did not each get one of the remaining counter values");
    Require(counters[0] == start + TimeoutGroups - 1u, what + ": GDS counter 0 is " + std::to_string(counters[0]) + ", expected " + std::to_string(start + TimeoutGroups - 1u));
    const auto timeouts = OrderedTimeouts() - timeoutsBefore;
    Require(timeouts == TimeoutGroups - SkippedGroup - 1u, what + ": " + std::to_string(timeouts) + " waves gave up waiting for their turn, expected " + std::to_string(TimeoutGroups - SkippedGroup - 1u) + " (every wave after the skipped one, none of them passing the turn on)");
}

volatile std::uint32_t& GdsMetadata(std::size_t offset) {
    return *reinterpret_cast<volatile std::uint32_t*>(AgcDriver::Pm4::GdsAddress() + offset);
}

std::uint32_t ReadGdsDword(AgcDriver::QueueState& queue, std::uint32_t offset) {
    CounterReadback.fill(0xdeadbeefu);
    const auto address = reinterpret_cast<std::uintptr_t>(CounterReadback.data());
    Execute(queue, Packet(0x50, {0x20000000u, offset, 0, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 4u}));
    return CounterReadback[0];
}

void CheckBoundary(AgcDriver::VulkanDevice& device, AgcDriver::QueueState& queue) {
    const std::string what = "ordinary GDS accesses at the last guest dword and one past it";
    Execute(queue, Packet(0x50, {0x40100000u, LastGuestValue, 0, LastGuestDword, 0, 4}));
    GdsMetadata(AgcDriver::Pm4::GdsOrderedTurnOffset) = TurnSentinel;
    const std::uint32_t timeouts = OrderedTimeouts();
    Run(device, Workgroups[0], BoundaryCode);
    std::vector<std::uint32_t> added;
    for (std::uint32_t lane = 0; lane < Workgroups[0].threads; ++lane) {
        const auto* result = &Output[lane * Results];
        Require(result[0] == LastGuestValue, what + ": lane " + std::to_string(lane) + " read " + std::to_string(result[0]) + " at the last guest dword, expected " + std::to_string(LastGuestValue));
        Require(result[1] == 0u, what + ": lane " + std::to_string(lane) + " read " + std::to_string(result[1]) + " past the guest GDS, expected 0");
        Require(result[2] == 0u, what + ": lane " + std::to_string(lane) + "'s atomic add past the guest GDS returned " + std::to_string(result[2]) + ", expected 0");
        added.push_back(result[3]);
    }
    std::sort(added.begin(), added.end());
    for (std::uint32_t lane = 0; lane < added.size(); ++lane) Require(added[lane] == LastGuestValue + lane, what + ": the atomic adds at the last guest dword did not each return one of the values in turn");
    const auto last = ReadGdsDword(queue, LastGuestDword);
    Require(last == LastGuestValue + Workgroups[0].threads, what + ": the last guest dword is " + std::to_string(last) + " after the adds, expected " + std::to_string(LastGuestValue + Workgroups[0].threads));
    Require(GdsMetadata(AgcDriver::Pm4::GdsOrderedTurnOffset) == TurnSentinel, what + ": a write or atomic past the guest GDS changed the ordered-append turn");
    Require(OrderedTimeouts() == timeouts, what + ": a write or atomic past the guest GDS changed the ordered-append timeout count");
}

std::string CheckChunkedRecovery(AgcDriver::VulkanDevice& device, AgcDriver::QueueState& queue) {
    const auto limit = device.graphicsContext().limits.maxComputeWorkGroupCount[1];
    if (limit > ChunkOutput.size() / OrderedGroupLanes - 2u) {
        const auto note = "split-dispatch case skipped: the device dispatches " + std::to_string(limit) + " workgroups along y in one chunk";
        std::puts(note.c_str());
        return note;
    }
    const std::uint32_t rows = limit + 2u;
    const std::string what = std::to_string(rows) + " single-wave groups along y in chunks of " + std::to_string(limit) + ", row " + std::to_string(ChunkSkippedRow) + " skips ds_ordered_count";
    SetCounters(queue);
    const auto timeouts = OrderedTimeouts();
    ChunkOutput.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(4, 0u);
    const auto output = BufferDescriptor(ChunkOutput.data(), static_cast<std::uint32_t>(ChunkOutput.size()));
    std::copy(output.begin(), output.end(), userData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(ChunkSkipCode.data()), std::as_bytes(std::span(ChunkSkipCode))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{OrderedGroupLanes, 1, 1}, 0, {true, true, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(ChunkSkipCode.data()), ChunkSkipCode, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, rows, 1, {}, reinterpret_cast<std::uintptr_t>(ChunkSkipCode.data()));
    device.WaitIdle();
    const auto start = Starts[0];
    const auto rowZero = ChunkOutput[0];
    const bool lateStart = rowZero != start && rowZero > start + limit / 2u && rowZero < start + rows;
    if (!lateStart) Require(rowZero == start, what + ": row 0 returned " + std::to_string(rowZero) + ", expected " + std::to_string(start));
    Require(ChunkOutput[ChunkSkippedRow * OrderedGroupLanes] == UntouchedOrdered, what + ": the skipped row was written");
    for (std::uint32_t row = limit; row < rows; ++row) {
        const auto expected = start + row - 1u;
        Require(ChunkOutput[row * OrderedGroupLanes] == expected, what + ": row " + std::to_string(row) + " in the second chunk returned " + std::to_string(ChunkOutput[row * OrderedGroupLanes]) + ", expected " + std::to_string(expected) + " (the second chunk is ordered after the reset)");
    }
    const auto counters = ReadCounters(queue);
    Require(counters[0] == start + rows - 1u, what + ": GDS counter 0 is " + std::to_string(counters[0]) + ", expected " + std::to_string(start + rows - 1u));
    const auto unordered = OrderedTimeouts() - timeouts;
    if (!lateStart) {
        Require(unordered == limit - ChunkSkippedRow - 1u, what + ": " + std::to_string(unordered) + " waves ran unordered, expected " + std::to_string(limit - ChunkSkippedRow - 1u) + " (the first chunk's rows after the skipped one, none of the second chunk's)");
        return {};
    }
    std::uint32_t firstRow = rows;
    for (std::uint32_t row = 0; row < rows && firstRow == rows; ++row) {
        if (ChunkOutput[row * OrderedGroupLanes] == start) firstRow = row;
    }
    char note[320];
    std::snprintf(note, sizeof(note), "split-dispatch row 0 and unordered-count checks skipped: row 0 was served late (it returned %u, %u values were handed out before it, the first went to row %u, %u waves ran unordered); the ordering assumes waves start in WorkgroupId order, which Vulkan does not guarantee", rowZero, rowZero - start, firstRow, unordered);
    std::puts(note);
    return note;
}

void CheckRowOrder(AgcDriver::VulkanDevice& device, AgcDriver::QueueState& queue, bool alongX) {
    struct LimitGuard {
        AgcDriver::VulkanDevice& device;
        std::uint32_t savedX;
        std::uint32_t savedY;
        LimitGuard(AgcDriver::VulkanDevice& target, bool alongX) : device(target), savedX(target.WorkGroupCountLimit()[0]), savedY(target.WorkGroupCountLimit()[1]) {
            if (alongX) AgcDriver::VulkanDeviceTestAccess::SetWorkGroupCountLimitX(device, RowColumns / 2u);
            else AgcDriver::VulkanDeviceTestAccess::SetWorkGroupCountLimitY(device, RowCount / 2u);
        }
        ~LimitGuard() {
            AgcDriver::VulkanDeviceTestAccess::SetWorkGroupCountLimitX(device, savedX);
            AgcDriver::VulkanDeviceTestAccess::SetWorkGroupCountLimitY(device, savedY);
        }
    };
    const std::string what = std::to_string(RowColumns) + "x" + std::to_string(RowCount) + "x" + std::to_string(RowPlanes) + " single-wave groups split along " + (alongX ? "x" : "y");
    SetCounters(queue);
    const auto timeouts = OrderedTimeouts();
    RowOutput.fill(0xdeadbeefu);
    std::vector<std::uint32_t> userData(4, 0u);
    const auto output = BufferDescriptor(RowOutput.data(), static_cast<std::uint32_t>(RowOutput.size()));
    std::copy(output.begin(), output.end(), userData.begin());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(RowOrderCode.data()), std::as_bytes(std::span(RowOrderCode))}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{OrderedGroupLanes, 1, 1}, 0, {true, true, true}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(RowOrderCode.data()), RowOrderCode, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    {
        const LimitGuard guard(device, alongX);
        device.Dispatch(result, RowColumns, RowCount, RowPlanes, {}, reinterpret_cast<std::uintptr_t>(RowOrderCode.data()));
        device.WaitIdle();
    }
    for (std::uint32_t group = 0; group < RowColumns * RowCount * RowPlanes; ++group) {
        Require(RowOutput[group * OrderedGroupLanes] == Starts[0] + group, what + ": group " + std::to_string(group) + " in launch order returned " + std::to_string(RowOutput[group * OrderedGroupLanes]) + ", expected " + std::to_string(Starts[0] + group));
    }
    Require(OrderedTimeouts() == timeouts, what + ": " + std::to_string(OrderedTimeouts() - timeouts) + " waves ran unordered");
}

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "gds append consume: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t Address() const { return reinterpret_cast<std::uintptr_t>(block); }

private:
    static constexpr std::size_t BlockBytes = 65536;
    std::uint8_t* block = nullptr;
};

class StderrCapture {
public:
    StderrCapture() {
        std::fflush(stderr);
        file = TemporaryFile::Open();
        Require(file != nullptr, "gds append consume: cannot capture the fault report");
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        _dup2(_fileno(file), _fileno(stderr));
#else
        saved = dup(fileno(stderr));
        dup2(fileno(file), fileno(stderr));
#endif
    }

    std::string Finish() {
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        std::rewind(file);
        std::string text;
        std::array<char, 4096> buffer{};
        for (std::size_t read = 0; (read = std::fread(buffer.data(), 1, buffer.size(), file)) != 0;) text.append(buffer.data(), read);
        std::fclose(file);
        std::fwrite(text.data(), 1, text.size(), stderr);
        return text;
    }

private:
    std::FILE* file = nullptr;
    int saved = -1;
};

bool GdsImported(const AgcDriver::VulkanDevice& device) {
    AgcDriver::Graphics::Context probe{};
    probe.device = device.Device();
    probe.hostImportAlignment = 1;
    return AgcDriver::Graphics::HostImportCovers(probe, AgcDriver::Pm4::GdsAddress(), AgcDriver::Pm4::GdsBytes);
}

void FaultBallotTests(AgcDriver::VulkanDevice& device) {
    auto target = device.Target();
    target.subgroupSize = 32;
    target.spannedWaves = false;
    target.spannedAnySubgroup = false;
    GuestBlock guest;
    const std::span<const std::uint32_t> code(FaultAppendCode);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{64, 1, 1}, 0, {false, false, false}, false, 1};
    const std::array<std::uint32_t, 2> userData{static_cast<std::uint32_t>(guest.Address()), static_cast<std::uint32_t>(guest.Address() >> 32u)};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto words = ShaderRecompiler::Recompile(request).spirv.Copy();
    std::unordered_set<std::uint32_t> negated;
    std::unordered_set<std::uint32_t> masked;
    std::unordered_map<std::uint32_t, std::uint32_t> copies;
    const auto resolve = [&](std::uint32_t id) {
        while (copies.contains(id)) id = copies[id];
        return id;
    };
    std::uint32_t ballots = 0;
    std::uint32_t maskedBallots = 0;
    std::uint32_t atomics = 0;
    for (std::size_t at = 5; at < words.size();) {
        const std::uint32_t header = words[at];
        const std::uint32_t count = header >> 16u;
        const std::uint32_t opcode = header & 0xffffu;
        Require(count != 0u && at + count <= words.size(), "gds append consume: malformed SPIR-V in the fault ballot control");
        const auto operand = [&](std::size_t index) { return words[at + 1u + index]; };
        if (opcode == static_cast<std::uint32_t>(spv::OpCopyObject)) {
            copies[operand(1)] = operand(2);
        } else if (opcode == static_cast<std::uint32_t>(spv::OpLogicalNot)) {
            negated.insert(operand(1));
        } else if (opcode == static_cast<std::uint32_t>(spv::OpLogicalAnd)) {
            if (negated.contains(resolve(operand(2))) || negated.contains(resolve(operand(3)))) masked.insert(operand(1));
        } else if (opcode == static_cast<std::uint32_t>(spv::OpSubgroupBallotKHR)) {
            ++ballots;
            const auto predicate = resolve(operand(2));
            maskedBallots += (masked.contains(predicate) || negated.contains(predicate)) ? 1u : 0u;
        } else if (opcode == static_cast<std::uint32_t>(spv::OpGroupNonUniformBallot)) {
            ++ballots;
            const auto predicate = resolve(operand(3));
            maskedBallots += (masked.contains(predicate) || negated.contains(predicate)) ? 1u : 0u;
        } else if (opcode == static_cast<std::uint32_t>(spv::OpAtomicIAdd)) {
            ++atomics;
        }
        at += count;
    }
    Require(ballots >= 2u, "gds append consume: the fault ballot control has " + std::to_string(ballots) + " ballots, expected the low and high words");
    Require(maskedBallots >= 2u, "gds append consume: only " + std::to_string(maskedBallots) + " of " + std::to_string(ballots) + " ballots mask the faulted lanes out of the exec predicate, expected the append low and high ballots to be masked");
    Require(atomics >= 1u, "gds append consume: the fault ballot control has no counter atomic");
    if (device.Target().subgroupSize < 32u) {
        std::printf("skipped, the fault append dispatch controls need subgroup size 32 or more, device reports %u\n", device.Target().subgroupSize);
        return;
    }
    if (device.graphicsContext().hostImportAlignment == 0) {
        std::puts("skipped, the fault append dispatch controls need host imports: a faulting run does not write its copied buffers back");
        return;
    }
    struct FaultRun {
        const char* name;
        std::uint32_t loadLiteral;
        std::uint32_t healthyLanes;
    };
    for (const auto run : {FaultRun{"all lanes fault", 0x00010800u, 0u}, FaultRun{"lanes 32-63 fault", 65024u, 32u}, FaultRun{"lane 63 faults", 64528u, 63u}}) {
        auto faultCode = FaultAppendCode;
        faultCode[2] = run.loadLiteral;
        const std::span<const std::uint32_t> faultSpan(faultCode);
        const std::array<ShaderRecompiler::MemoryRegion, 1> faultMemory{{{reinterpret_cast<std::uintptr_t>(faultSpan.data()), std::as_bytes(faultSpan)}}};
        ShaderRecompiler::RecompileRequest faultRequest{
            {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(faultSpan.data()), faultSpan, 0, {}},
            {64, 0, userData, compute, std::nullopt, std::nullopt, faultMemory},
            device.Target(),
            {0, 0, 0, 128}
        };
        faultRequest.useCache = false;
        AgcDriver::QueueState queue;
        SetCounters(queue);
        Require(ReadCounters(queue) == Starts, "gds append consume: the GDS counters did not read back as set for the fault dispatch control");
        const auto faultResult = ShaderRecompiler::Recompile(faultRequest);
        std::string failure;
        StderrCapture log;
        try {
            device.Dispatch(faultResult, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(faultSpan.data()));
            device.WaitIdle();
        } catch (const std::exception& error) {
            failure = error.what();
        }
        const auto deferred = log.Finish();
        if (failure.empty()) failure = deferred;
        Require(failure.find("BDA access failed:") != std::string::npos && failure.find("reason=1") != std::string::npos, std::string("gds append consume: no unmapped fault report for the ") + run.name + " control: " + failure);
        if (!GdsImported(device)) {
            std::printf("fault append %s count not tested: the GDS is copied, not imported, and a dispatch that faults does not write its copies back\n", run.name);
            continue;
        }
        auto expected = Starts;
        expected[0] += run.healthyLanes;
        const auto counters = ReadCounters(queue);
        std::printf("fault append %s counter0=%u healthy=%u\n", run.name, counters[0], run.healthyLanes);
        Require(counters == expected, std::string("gds append consume: ") + run.name + " counter 0 is " + std::to_string(counters[0]) + ", expected " + std::to_string(expected[0]) + " after counting only the healthy lanes");
    }
}

void CheckWaves(const Workgroup& workgroup, std::uint32_t result, std::uint32_t start, bool append, bool masked) {
    const auto waves = workgroup.threads / workgroup.waveSize;
    std::vector<std::uint32_t> values(waves);
    std::vector<std::uint32_t> counts(waves);
    const auto what = workgroup.Name() + (masked ? " masked" : "") + (append ? " ds_append" : " ds_consume");
    for (std::uint32_t wave = 0; wave < waves; ++wave) {
        const auto first = wave * workgroup.waveSize;
        for (std::uint32_t lane = first; lane < first + workgroup.waveSize; ++lane) {
            const bool active = !masked || lane < workgroup.activeLanes;
            const auto actual = Output[lane * Results + result];
            if (!active) {
                const auto untouched = append ? UntouchedAppend : UntouchedConsume;
                Require(actual == untouched, what + ": inactive lane " + std::to_string(lane) + " was written " + std::to_string(actual));
                continue;
            }
            if (counts[wave]++ == 0) values[wave] = actual;
            Require(actual == values[wave], what + ": lane " + std::to_string(lane) + " returned " + std::to_string(actual) + ", its wave's first active lane " + std::to_string(values[wave]));
        }
    }
    std::vector<std::uint32_t> order(waves);
    for (std::uint32_t wave = 0; wave < waves; ++wave) order[wave] = wave;
    std::sort(order.begin(), order.end(), [&](std::uint32_t left, std::uint32_t right) { return append ? values[left] < values[right] : values[left] > values[right]; });
    auto expected = start;
    for (const auto wave : order) {
        if (counts[wave] == 0) continue;
        Require(values[wave] == expected, what + ": wave " + std::to_string(wave) + " returned " + std::to_string(values[wave]) + ", expected " + std::to_string(expected));
        expected = append ? expected + counts[wave] : expected - counts[wave];
    }
}

void CheckOrdered(const Workgroup& workgroup, std::uint32_t m0, std::uint32_t firstLane, const std::array<std::uint32_t, Counters>& counters) {
    const auto waves = workgroup.threads / workgroup.waveSize;
    const auto what = workgroup.Name() + " ds_ordered_count with M0 " + std::to_string(m0) + " from lane " + std::to_string(firstLane) + " of each wave";
    std::vector<std::uint32_t> values(waves);
    std::vector<std::uint32_t> order(waves);
    for (std::uint32_t wave = 0; wave < waves; ++wave) {
        order[wave] = wave;
        const auto first = wave * workgroup.waveSize + firstLane;
        values[wave] = Output[first * Results];
        for (std::uint32_t lane = wave * workgroup.waveSize; lane < (wave + 1u) * workgroup.waveSize; ++lane) {
            const auto actual = Output[lane * Results];
            if (lane < first) {
                Require(actual == UntouchedOrdered, what + ": inactive lane " + std::to_string(lane) + " was written " + std::to_string(actual));
                continue;
            }
            Require(actual == values[wave], what + ": lane " + std::to_string(lane) + " returned " + std::to_string(actual) + ", its wave's first active lane " + std::to_string(values[wave]));
        }
    }
    std::sort(order.begin(), order.end(), [&](std::uint32_t left, std::uint32_t right) { return values[left] < values[right]; });
    auto expected = Starts[0];
    for (const auto wave : order) {
        Require(values[wave] == expected, what + ": wave " + std::to_string(wave) + " returned " + std::to_string(values[wave]) + ", expected " + std::to_string(expected));
        expected += wave * workgroup.waveSize + firstLane + 3u;
    }
    Require(counters[0] == expected, what + ": GDS counter 0 is " + std::to_string(counters[0]) + ", expected " + std::to_string(expected));
}

void CheckOrderedSwap(const Workgroup& workgroup, std::uint32_t m0, std::uint32_t firstLane, const std::array<std::uint32_t, Counters>& counters) {
    const auto waves = workgroup.threads / workgroup.waveSize;
    const auto what = workgroup.Name() + " ds_ordered_count swap with M0 " + std::to_string(m0) + " from lane " + std::to_string(firstLane) + " of each wave";
    std::vector<std::uint32_t> seen{counters[0]};
    std::vector<std::uint32_t> expected{Starts[0]};
    for (std::uint32_t wave = 0; wave < waves; ++wave) {
        const auto first = wave * workgroup.waveSize + firstLane;
        for (std::uint32_t lane = wave * workgroup.waveSize; lane < (wave + 1u) * workgroup.waveSize; ++lane) {
            const auto actual = Output[lane * Results];
            if (lane < first) {
                Require(actual == UntouchedOrdered, what + ": inactive lane " + std::to_string(lane) + " was written " + std::to_string(actual));
                continue;
            }
            Require(actual == Output[first * Results], what + ": lane " + std::to_string(lane) + " returned " + std::to_string(actual) + ", its wave's first active lane " + std::to_string(Output[first * Results]));
        }
        seen.push_back(Output[first * Results]);
        expected.push_back(first + 3u);
    }
    std::sort(seen.begin(), seen.end());
    std::sort(expected.begin(), expected.end());
    Require(seen == expected, what + ": the returned values and GDS counter 0 (" + std::to_string(counters[0]) + ") are not the start value and each wave's first active lane value");
}

void Check(const Workgroup& workgroup, std::uint32_t pass, const std::array<std::uint32_t, Counters>& counters) {
    const auto active = std::min(workgroup.activeLanes, workgroup.threads);
    const std::array<std::uint32_t, Counters> steps{workgroup.threads, workgroup.threads, active, active};
    std::array<std::uint32_t, Counters> before{};
    for (std::uint32_t counter = 0; counter < Counters; ++counter) {
        const bool append = counter % 2u == 0u;
        before[counter] = append ? Starts[counter] + pass * steps[counter] : Starts[counter] - pass * steps[counter];
        const auto after = append ? before[counter] + steps[counter] : before[counter] - steps[counter];
        Require(counters[counter] == after, workgroup.Name() + ": GDS counter " + std::to_string(counter) + " after dispatch " + std::to_string(pass + 1u) + " is " + std::to_string(counters[counter]) + ", expected " + std::to_string(after));
    }
    CheckWaves(workgroup, 0, before[0], true, false);
    CheckWaves(workgroup, 1, before[1], false, false);
    CheckWaves(workgroup, 2, before[2], true, true);
    CheckWaves(workgroup, 3, before[3], false, true);
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        FaultBallotTests(*device);
        if (device->Target().subgroupSize < 32) {
            std::printf("skipped, the device's subgroups are narrower than a wave32 (%u lanes)\n", device->Target().subgroupSize);
            return VulkanTestSkipped;
        }
        AgcDriver::QueueState queue;
        for (const auto& workgroup : Workgroups) {
            SetCounters(queue);
            Require(ReadCounters(queue) == Starts, workgroup.Name() + ": the GDS counters did not read back as set");
            Code[ActiveLanesLiteral] = workgroup.activeLanes;
            for (std::uint32_t pass = 0; pass < 2; ++pass) {
                Run(*device, workgroup, Code);
                Check(workgroup, pass, ReadCounters(queue));
            }
            for (const auto& run : OrderedRuns) {
                const auto firstLane = workgroup.waveSize * run.firstLaneEighths / 8u;
                SetCounters(queue);
                OrderedCode[OrderedWaveMaskLiteral] = workgroup.waveSize - 1u;
                OrderedCode[OrderedM0Literal] = run.m0;
                OrderedCode[OrderedFirstLaneLiteral] = firstLane;
                OrderedCode[OrderedOperationLiteral] = OrderedAdd;
                Run(*device, workgroup, OrderedCode);
                CheckOrdered(workgroup, run.m0, firstLane, ReadCounters(queue));
                SetCounters(queue);
                OrderedCode[OrderedOperationLiteral] = OrderedSwap;
                Run(*device, workgroup, OrderedCode);
                CheckOrderedSwap(workgroup, run.m0, firstLane, ReadCounters(queue));
            }
        }
        SetCounters(queue);
        for (std::uint32_t pass = 0; pass < OrderedGroupPasses; ++pass) {
            const auto timeouts = OrderedTimeouts();
            RunGroups(*device, OrderedGroupCode);
            CheckOrderedGroups(std::to_string(OrderedGroups) + " single-wave groups, dispatch " + std::to_string(pass + 1u) + ", ds_ordered_count", Starts[0] + pass * OrderedGroups, ReadCounters(queue), timeouts);
        }
        SetCounters(queue);
        auto timeouts = OrderedTimeouts();
        DelayedFirstGroupCode[GroupShiftLiteral] = SingleWaveShift;
        RunGroups(*device, DelayedFirstGroupCode);
        CheckOrderedGroups(std::to_string(OrderedGroups) + " single-wave groups, group 0 delayed, ds_ordered_count", Starts[0], ReadCounters(queue), timeouts);
        SetCounters(queue);
        timeouts = OrderedTimeouts();
        DelayedFirstGroupCode[GroupShiftLiteral] = MultiWaveShift;
        RunGroups(*device, DelayedFirstGroupCode, MultiWaveGroups, MultiWaveGroupLanes);
        CheckOrderedGroups(std::to_string(MultiWaveGroups) + " groups of " + std::to_string(MultiWaveGroupLanes / OrderedGroupLanes) + " waves, group 0 delayed, ds_ordered_count", Starts[0], ReadCounters(queue), timeouts, MultiWaveGroups, MultiWaveGroupLanes);
        SetCounters(queue);
        timeouts = OrderedTimeouts();
        RunGroups(*device, SkippedGroupCode, TimeoutGroups);
        CheckSkippedGroup(Starts[0], ReadCounters(queue), timeouts);
        SetCounters(queue);
        timeouts = OrderedTimeouts();
        RunGroups(*device, OrderedGroupCode);
        CheckOrderedGroups(std::to_string(OrderedGroups) + " single-wave groups after a dispatch whose waves timed out, ds_ordered_count", Starts[0], ReadCounters(queue), timeouts);
        const auto chunkNote = CheckChunkedRecovery(*device, queue);
        SetCounters(queue);
        timeouts = OrderedTimeouts();
        RunGroups(*device, OrderedGroupCode);
        CheckOrderedGroups(std::to_string(OrderedGroups) + " single-wave groups after a split dispatch whose first chunk abandoned the turn, ds_ordered_count", Starts[0], ReadCounters(queue), timeouts);
        CheckRowOrder(*device, queue, true);
        CheckRowOrder(*device, queue, false);
        CheckBoundary(*device, queue);
        if (chunkNote.empty()) std::puts("gds append consume tests passed");
        else std::printf("gds append consume tests passed (%s)\n", chunkNote.c_str());
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
