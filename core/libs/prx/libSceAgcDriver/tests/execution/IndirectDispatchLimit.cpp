#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <new>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Recorder;
using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 64;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t FoldedColumns = 2;
constexpr std::uint32_t FoldedCapacity = FoldedColumns * 65536u;
std::uint32_t* Output = nullptr;
alignas(256) std::array<std::uint32_t, FoldedCapacity> GroupOutput{};

alignas(256) constexpr std::array<std::uint32_t, 5> StoreCode{0x34020082u, 0x7e040287u, 0xe0701000u, 0x80010201u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 10> GroupCode{0x8f0a8109u, 0x800a080au, 0x8f0b9009u, 0x880b080bu, 0x7e02020bu, 0x7e04020au, 0x34040482u, 0xe0701000u, 0x80010102u, 0xbf810000u};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t count) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), count * 4u, 0x31016facu};
}

std::optional<std::array<std::uint32_t, 3>> OverLimit(const std::uint32_t* limit, std::size_t first = 0) {
    for (std::size_t axis = first; axis < 3; ++axis) {
        if (limit[axis] == 0xffffffffu) continue;
        std::array<std::uint32_t, 3> groups{1u, 1u, 1u};
        groups[axis] = limit[axis] + 1u;
        if (axis != 0) groups[0] = limit[0];
        return groups;
    }
    return std::nullopt;
}

bool Folds(const std::array<std::uint32_t, 3>& groups, const std::uint32_t* limit) {
    const auto total = static_cast<std::uint64_t>(groups[0]) * groups[1] * groups[2];
    return total <= limit[0] && total <= 0x7fffffffu && total * Threads <= 0xffffffffu;
}

std::string Text(const std::array<std::uint32_t, 3>& groups) {
    return std::to_string(groups[0]) + "x" + std::to_string(groups[1]) + "x" + std::to_string(groups[2]);
}

int Run(AgcDriver::VulkanDevice& device, std::uint32_t* block, std::array<std::uint32_t, 3> groups, bool wait = true, std::size_t slot = 0, std::array<std::uint32_t, 3> threadGroup = {}) {
    if (slot == 0) std::fill_n(Output, Threads, 0xdeadbeefu);
    std::memcpy(block + slot * 64, groups.data(), sizeof(groups));
    std::vector<std::uint32_t> userData(8, 0u);
    const auto output = BufferDescriptor(Output, Threads);
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(StoreCode);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    static const auto result = ShaderRecompiler::Recompile(request);
    const auto outcome = device.DispatchIndirect(result, reinterpret_cast<std::uintptr_t>(block + slot * 64), {}, reinterpret_cast<std::uintptr_t>(code.data()), nullptr, nullptr, threadGroup);
    if (wait) device.WaitIdle();
    return outcome.cpuReason;
}

int RunFolded(AgcDriver::VulkanDevice& device, std::uint32_t* block, std::array<std::uint32_t, 3> groups, std::span<std::uint32_t> output, bool threadDimensions) {
    std::fill(output.begin(), output.end(), 0xdeadbeefu);
    std::memcpy(block, groups.data(), sizeof(groups));
    std::vector<std::uint32_t> userData(8, 0u);
    const auto descriptor = BufferDescriptor(output.data(), static_cast<std::uint32_t>(output.size()));
    std::copy(descriptor.begin(), descriptor.end(), userData.begin() + 4);
    const std::span<const std::uint32_t> code(GroupCode);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {true, true, false}, false, 1};
    compute.groupFold = true;
    if (threadDimensions) compute.partialThreads = {~0u, ~0u, ~0u};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, threadDimensions ? 0u : 128u}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    const std::array<std::uint32_t, 3> threadGroup = threadDimensions ? std::array<std::uint32_t, 3>{Threads, 1u, 1u} : std::array<std::uint32_t, 3>{};
    const auto outcome = device.DispatchIndirect(result, reinterpret_cast<std::uintptr_t>(block), {}, reinterpret_cast<std::uintptr_t>(code.data()), nullptr, nullptr, threadGroup);
    device.WaitIdle();
    return outcome.cpuReason;
}

void RequireFold(AgcDriver::VulkanDevice& device, std::uint32_t* block) {
    const auto* limit = device.WorkGroupCountLimit();
    const std::array<std::uint32_t, 3> folded{FoldedColumns, limit[1] + 1u, 1u};
    const auto total = static_cast<std::uint64_t>(folded[0]) * folded[1];
    if (limit[1] == 0xffffffffu || total > FoldedCapacity || !Folds(folded, limit)) {
        std::printf("indirect dispatch fold: skipped, %s groups do not fit the test buffer or the device's X limit %u\n", Text(folded).c_str(), limit[0]);
        return;
    }
    const auto output = std::span(GroupOutput).first(static_cast<std::size_t>(total));
    const auto check = [&](const std::string& what) {
        for (std::uint32_t group = 0; group < output.size(); ++group) {
            const auto expected = ((group / FoldedColumns) << 16u) | (group % FoldedColumns);
            Require(output[group] == expected, what + ": group " + std::to_string(group) + " of " + Text(folded) + " stored " + std::to_string(output[group]) + ", expected " + std::to_string(expected));
        }
        Require(Recorder::TakeIndirectFault().empty(), what + ": groups that ran were reported");
    };
    Require(RunFolded(device, block, folded, output, false) == 0, "indirect dispatch fold: the counts left the GPU path");
    check("indirect dispatch fold");
    const std::array<std::uint32_t, 3> threads{FoldedColumns * Threads - 1u, folded[1], 1u};
    Require(RunFolded(device, block, threads, output, true) == 0, "indirect dispatch fold: the thread counts left the GPU path");
    check("indirect dispatch fold of " + Text(threads) + " threads");
    std::printf("folded: %s groups\n", Text(folded).c_str());
}

ShaderRecompiler::RecompileResult CompileFor(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::span<std::uint32_t> output, bool readsGroups) {
    std::vector<std::uint32_t> userData(8, 0u);
    const auto descriptor = BufferDescriptor(output.data(), static_cast<std::uint32_t>(output.size()));
    std::copy(descriptor.begin(), descriptor.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0, {readsGroups, readsGroups, false}, false, 1};
    compute.groupFold = readsGroups;
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void RequireOrderedCounts(AgcDriver::VulkanDevice& device, std::uint32_t* block) {
    if (!Recorder::DispatchOverlapEnabled()) return;
    constexpr std::array<std::uint32_t, 3> groups{2u, 3u, 1u};
    alignas(256) static std::array<std::uint32_t, 64> arguments{};
    std::copy(groups.begin(), groups.end(), arguments.begin());
    const std::array<std::span<std::uint32_t>, 3> outputs{std::span(block + 1024, Threads), std::span(block + 2048, Threads), std::span(block + 3072, groups[0] * groups[1])};
    for (const auto output : outputs) std::fill(output.begin(), output.end(), 0xdeadbeefu);
    const auto first = CompileFor(device, StoreCode, outputs[0], false);
    const auto plain = CompileFor(device, StoreCode, outputs[1], false);
    const auto counted = CompileFor(device, GroupCode, outputs[2], true);
    Require(counted.dispatchGroupCount && !plain.dispatchGroupCount, "indirect dispatch order: the shaders do not differ in reading the group counts");
    const auto dispatch = [&](const ShaderRecompiler::RecompileResult& shader, const char* what) {
        Recorder::SetDispatchOrder(1u, true);
        const auto outcome = device.DispatchIndirect(shader, reinterpret_cast<std::uintptr_t>(arguments.data()));
        Recorder::SetDispatchOrder(0u, false);
        Require(outcome.cpuReason != 0, std::string("indirect dispatch order: the counts of ") + what + " outside guest memory were not read on the CPU");
    };
    Recorder::SetDispatchOrder(1u, false);
    device.Dispatch(first, 1u, 1u, 1u);
    const auto opened = Recorder::OverlapCounts();
    dispatch(plain, "a shader that does not read them");
    const auto afterPlain = Recorder::OverlapCounts();
    dispatch(counted, "a shader that reads them");
    const auto afterCounted = Recorder::OverlapCounts();
    Recorder::SetDispatchOrder(0u, false);
    device.WaitIdle();
    Require(afterPlain.overlapped > opened.overlapped, "indirect dispatch order: a dispatch that does not read its group counts did not overlap the open run");
    Require(afterCounted.overlapped == afterPlain.overlapped, "indirect dispatch order: a dispatch joined the open run without a barrier between the update of its group counts and its shader");
    for (std::uint32_t group = 0; group < outputs[2].size(); ++group) {
        const auto expected = ((group / groups[0]) << 16u) | (group % groups[0]);
        Require(outputs[2][group] == expected, "indirect dispatch order: group " + std::to_string(group) + " stored " + std::to_string(outputs[2][group]) + ", expected " + std::to_string(expected));
    }
    for (const auto output : {outputs[0], outputs[1]}) Require(std::ranges::all_of(output, [](std::uint32_t value) { return value == 7u; }), "indirect dispatch order: a dispatch beside the counted one stored a wrong value");
    std::puts("ordered: the group counts read on the CPU");
}

void RequireOutput(std::uint32_t value, const std::string& what) {
    for (std::uint32_t tid = 0; tid < Threads; ++tid) Require(Output[tid] == value, "indirect dispatch limit: thread " + std::to_string(tid) + " stored " + std::to_string(Output[tid]) + " " + what + ", expected " + std::to_string(value));
}

void RequireReport(const std::string& report, const std::string& expected, const std::string& what) {
    Require(!report.empty(), "indirect dispatch limit: " + what + " was not reported");
    Require(report.find(expected) != std::string::npos, "indirect dispatch limit: the report of " + what + " names the wrong dispatch: " + report);
    std::printf("reported: %s\n", report.c_str());
}

std::string Expected(const std::array<std::uint32_t, 3>& groups, const std::uint32_t* arguments) {
    char text[192];
    std::snprintf(text, sizeof(text), "workgroup count %s read on the GPU from the indirect arguments at 0x%llx (program 0x%llx", Text(groups).c_str(), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(arguments)), static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(StoreCode.data())));
    return text;
}

bool Report(AgcDriver::VulkanDevice& device, std::uint32_t* block, const std::array<std::uint32_t, 3>& over) {
    if (const int path = Run(device, block, {1u, 1u, 1u}); path != 0) {
        std::printf("skipped, the group counts were read on the CPU (reason %d): the device cannot import the block\n", path);
        return false;
    }
    RequireOutput(7u, "with one group and the report on");
    Require(Recorder::TakeIndirectFault().empty(), "indirect dispatch limit: one group was reported");
    Run(device, block, over);
    RequireReport(Recorder::TakeIndirectFault(), Expected(over, block), Text(over) + " groups");
    RequireOutput(0xdeadbeefu, "with reported " + Text(over) + " groups");
    const auto overYz = OverLimit(device.WorkGroupCountLimit(), 1);
    if (overYz) {
        Run(device, block, *overYz);
        RequireReport(Recorder::TakeIndirectFault(), Expected(*overYz, block), Text(*overYz) + " groups");
        RequireOutput(0xdeadbeefu, "with reported " + Text(*overYz) + " groups");
    }
    auto mixed = over;
    mixed[2] = 0;
    Run(device, block, mixed);
    Require(Recorder::TakeIndirectFault().empty(), "indirect dispatch limit: " + Text(mixed) + " groups, which run nothing, were reported");
    RequireOutput(0xdeadbeefu, "with " + Text(mixed) + " groups");
    const auto second = overYz ? *overYz : over;
    Run(device, block, over, false);
    Run(device, block, second, false, 1);
    device.WaitIdle();
    const auto pair = Recorder::TakeIndirectFault();
    RequireReport(pair, Expected(over, block), "the first of two over-limit dispatches in one batch");
    Require(pair.find("indirect dispatch 1 of 2 checked in the batch") != std::string::npos, "indirect dispatch limit: the report of two over-limit dispatches in one batch does not name the first of the two: " + pair);
    Require(Recorder::TakeIndirectFault().empty(), "indirect dispatch limit: the second over-limit dispatch of the batch was reported after the first");
    RequireOutput(0xdeadbeefu, "with two reported dispatches in one batch");
    Run(device, block, over, false);
    device.SubmitRecorded(false);
    bool completed = false;
    Recorder::Active()->OnComplete([&completed] { completed = true; });
    Run(device, block, {1u, 1u, 1u}, true, 1);
    Require(completed, "indirect dispatch limit: a batch after a reported batch did not run its completion");
    RequireOutput(7u, "with one group in the batch after a reported batch");
    RequireReport(Recorder::TakeIndirectFault(), Expected(over, block), "an over-limit dispatch before a batch with a completion");
    Run(device, block, {1u, 1u, 1u});
    Require(Recorder::TakeIndirectFault().empty(), "indirect dispatch limit: one group after a report was reported");
    RequireOutput(7u, "with one group after a report");
    const std::array<std::uint32_t, 3> foldedYz{1u, device.WorkGroupCountLimit()[1] + 1u, 1u};
    if (foldedYz[1] != 0u && Folds(foldedYz, device.WorkGroupCountLimit())) {
        Run(device, block, foldedYz);
        Require(Recorder::TakeIndirectFault().empty(), "indirect dispatch limit: " + Text(foldedYz) + " groups, which run folded, were reported");
        RequireOutput(7u, "with folded " + Text(foldedYz) + " groups");
    }
    RequireFold(device, block);
    return true;
}

}

int main(int argc, char** argv) {
    try {
        const bool report = argc > 1 && std::strcmp(argv[1], "--report") == 0;
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        auto* block = static_cast<std::uint32_t*>(::operator new(BlockBytes, std::align_val_t{BlockBytes}));
        std::memset(block, 0, BlockBytes);
        Output = block + BlockBytes / sizeof(std::uint32_t) / 2;
        auto* mutation = GuestAllocations::GuestAllocationsBegin_nid_postfix();
        GuestAllocations::GuestAllocationsAdd_nid_postfix(mutation, block, BlockBytes, true, true, true);
        GuestAllocations::GuestAllocationsEnd_nid_postfix(mutation);
        int failures = 0;
        bool skipped = false;
        try {
            const auto over = OverLimit(device->WorkGroupCountLimit());
            if (!over) {
                std::puts("skipped, every group count is within the device limits");
                skipped = report;
            } else if (report) {
                skipped = !Report(*device, block, *over);
            } else if (const int invalidPath = Run(*device, block, *over); invalidPath != 0) {
                std::printf("skipped, the group counts were read on the CPU (reason %d): the device cannot import the block\n", invalidPath);
            } else {
                RequireOutput(0xdeadbeefu, "with " + Text(*over) + " groups");
                Require(Recorder::TakeIndirectFault().empty(), "indirect dispatch limit: " + Text(*over) + " groups were reported without APS5_CHECK_GPU_INDIRECT");
                const auto beforeSlice = Recorder::DispatchArgumentCounts();
                Require(Run(*device, block, {1u, 1u, 1u}) == 0, "indirect dispatch limit: valid counts left the GPU path");
                const auto afterSlice = Recorder::DispatchArgumentCounts();
                Require(afterSlice.chunks - beforeSlice.chunks == 1 && afterSlice.slices - beforeSlice.slices == 1, "indirect dispatch limit: a GPU indirect dispatch did not take one slice of one dispatch argument ring chunk");
                RequireOutput(7u, "with one group");
                const auto beforeThreadSlice = Recorder::DispatchArgumentCounts();
                Require(Run(*device, block, {1u, 1u, 1u}, true, 0, {1u, 1u, 1u}) == 0, "indirect dispatch limit: valid thread-dimension counts left the GPU path");
                const auto afterThreadSlice = Recorder::DispatchArgumentCounts();
                Require(afterThreadSlice.chunks - beforeThreadSlice.chunks == 1 && afterThreadSlice.slices - beforeThreadSlice.slices == 1, "indirect dispatch limit: a GPU thread-dimension indirect dispatch did not take one slice of one dispatch argument ring chunk");
                RequireOutput(7u, "with one group and thread dimensions");
                RequireFold(*device, block);
                RequireOrderedCounts(*device, block);
            }
        } catch (const std::exception& error) {
            std::cerr << error.what() << '\n';
            failures = 1;
        }
        mutation = GuestAllocations::GuestAllocationsBegin_nid_postfix();
        GuestAllocations::GuestAllocationsRemove_nid_postfix(mutation, block);
        GuestAllocations::GuestAllocationsEnd_nid_postfix(mutation);
        ::operator delete(block, std::align_val_t{BlockBytes});
        if (failures != 0) return 1;
        if (skipped) return VulkanTestSkipped;
        std::puts("indirect dispatch limit tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
