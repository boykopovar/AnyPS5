#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "SplitStateAbi.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DrawWriteRanges.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/BufferCopy.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DwordPatternFill.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/OffsetLift.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/OffsetTwins.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Shaders/ShaderRegistry.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Graphics/include/DepthSurface.hpp"
#include "prx/libSceAgcDriver/Graphics/include/MultisampleTarget.hpp"
#include "prx/libSceAgcDriver/Graphics/include/PipelineInputs.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderResources.hpp"
#include "prx/libSceAgcDriver/Graphics/include/State.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "Optimization/ResourceProgram.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace AgcDriver::DriverDetail {

namespace {

struct PipelineSkips {
    std::mutex mutex;
    std::map<std::uint64_t, std::uint64_t> skipped;
    std::atomic<bool> any{false};
};

PipelineSkips& pipelineSkips() {
    static PipelineSkips skips;
    return skips;
}

void NotePipelineSkip(std::uint64_t address, std::size_t words) {
    NoteResultWarning(ResultWarning::DispatchNotCompiled);
    auto& skips = pipelineSkips();
    std::lock_guard lock(skips.mutex);
    skips.any.store(true, std::memory_order_relaxed);
    if (skips.skipped[address]++ == 0) std::fprintf(stderr, "[dispatch] skipping the dispatches of compute shader 0x%llx while its pipeline builds (%zu SPIR-V words)\n", static_cast<unsigned long long>(address), words);
}

SkippedWrites& skippedWrites() {
    static SkippedWrites writes;
    return writes;
}

void NoteHeldReader(std::uint64_t reader, std::uint64_t writer) {
    NoteResultWarning(ResultWarning::DispatchNotCompiled);
    static std::mutex mutex;
    static std::set<std::pair<std::uint64_t, std::uint64_t>> reported;
    std::lock_guard lock(mutex);
    if (reported.emplace(reader, writer).second) std::fprintf(stderr, "[dispatch] skipping the dispatches of compute shader 0x%llx while the output of 0x%llx it reads is missing\n", static_cast<unsigned long long>(reader), static_cast<unsigned long long>(writer));
}

void ForgetSkippedWrites(std::uint64_t address, const ShaderRecompiler::RecompileResult& compiled) {
    if (skippedWrites().Empty()) return;
    skippedWrites().Forget(address, LocatedDispatchWriteRanges(compiled));
}

void NotePipelineReady(std::uint64_t address) {
    auto& skips = pipelineSkips();
    if (!skips.any.load(std::memory_order_relaxed)) return;
    std::lock_guard lock(skips.mutex);
    const auto found = skips.skipped.find(address);
    if (found == skips.skipped.end()) return;
    std::fprintf(stderr, "[dispatch] compute shader 0x%llx: its pipeline is ready after %llu skipped dispatches\n", static_cast<unsigned long long>(address), static_cast<unsigned long long>(found->second));
    skips.skipped.erase(found);
    skips.any.store(!skips.skipped.empty(), std::memory_order_relaxed);
}

bool AwaitPipelineAhead(VulkanDevice& device, const ShaderRecompiler::RecompileResult& shader) {
    const auto total = 2 * AsyncComputeWait();
    if (device.ComputePipelineWaitSpent(shader, total)) return false;
    auto& budget = ComputePipelineWaitBudget();
    const auto start = std::chrono::steady_clock::now();
    const auto grant = budget.Take(start);
    if (grant.allowed <= std::chrono::steady_clock::duration{}) return false;
    const bool settled = device.AwaitComputePipelineAhead(shader, start + grant.allowed, total);
    budget.Finish(grant, std::chrono::steady_clock::now());
    return settled;
}

constexpr std::uint32_t computeStartX = 0x204;
constexpr std::uint32_t computeStartY = 0x205;
constexpr std::uint32_t computeStartZ = 0x206;

bool DispatchItemsEnabled() {
    static const bool enabled = [] {
        const char* text = std::getenv("APS5_PIPELINE_DISPATCH");
        return text != nullptr && text[0] != '\0' && text[0] != '0';
    }();
    return enabled;
}

std::size_t ColdIndirectCheckWords() {
    const char* text = std::getenv("APS5_COLD_INDIRECT_CHECK_WORDS");
    return text != nullptr ? static_cast<std::size_t>(std::strtoull(text, nullptr, 10)) : std::size_t{32768};
}

enum class ItemFallback : std::size_t { Miss, Reads, NoRecipe, Writes, Verify, Count };
std::atomic<void (*)(std::span<const Graphics::GuestMemorySnapshot>)> dispatchItemHook{nullptr};

constexpr std::array<const char*, static_cast<std::size_t>(ItemFallback::Count)> ItemFallbackNames{"miss", "reads", "no recipe", "writes", "verify"};
std::array<std::atomic<std::uint64_t>, static_cast<std::size_t>(ItemFallback::Count)> itemFallbacks{};
std::atomic<std::uint64_t> itemCommits{0};
std::atomic<std::uint64_t> itemRebuilds{0};
std::atomic<std::uint64_t> itemMisses{0};
std::atomic<std::uint64_t> itemRecipeLess{0};
std::atomic<std::uint64_t> itemNotPlain{0};

bool DispatchMissItemsEnabled() {
    return Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::PipelineDispatchMisses);
}

bool SplitWaveCandidate(const ShaderRecompiler::RecompileRequest& request, std::uint64_t indirectArguments) {
    if (indirectArguments != 0 || !request.target.spannedWaves || request.target.subgroupSize != 32u || request.context.waveSize != 64u || !request.context.compute.has_value()) return false;
    const auto& compute = *request.context.compute;
    if (compute.PartialGroups() || compute.ldsSizeDwords != 0u || compute.scratchDwords != 0u) return false;
    const auto threads = static_cast<std::uint64_t>(std::max(compute.numThreads[0], 1u)) * std::max(compute.numThreads[1], 1u) * std::max(compute.numThreads[2], 1u);
    return threads > 64u && threads % 64u == 0u;
}

bool StartStagedBuild(const std::shared_ptr<VulkanDevice>& device, const std::shared_ptr<const ShaderRecompiler::RecompileResult>& staged, std::uint64_t address, bool speculative) {
    if (device == nullptr) return false;
    if (const auto limit = MaxComputeSpirvWords(); limit != 0 && staged->spirv.size() > limit) return false;
    const auto ahead = device->ComputePipelineAhead(*staged, VulkanDevice::AheadDemand::Speculative);
    if (ahead != VulkanDevice::PipelineAhead::Start) return ahead == VulkanDevice::PipelineAhead::Building || ahead == VulkanDevice::PipelineAhead::Built;
    const char* form = staged->groupMultiplier > 1u && staged->windowSelects ? "split-wave and window-select" : staged->groupMultiplier > 1u ? "split-wave" : "window-select";
    const auto build = [device, staged, address, form] {
        const auto started = std::chrono::steady_clock::now();
        try {
            device->PrebuildComputePipeline(*staged, address);
            const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            if (device->ComputePipelineReady(*staged)) std::fprintf(stderr, "[staged-form] 0x%llx: the %s form was built in %.0f ms; its dispatches switch to it\n", static_cast<unsigned long long>(address), form, ms);
            else std::fprintf(stderr, "[staged-form] 0x%llx: the %s form was not built after %.0f ms; its dispatches keep the plain form\n", static_cast<unsigned long long>(address), form, ms);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "[staged-form] 0x%llx: the %s form could not be built (%s); its dispatches keep the plain form\n", static_cast<unsigned long long>(address), form, error.what());
        }
    };
    const auto announce = [&] { std::fprintf(stderr, "[staged-form] 0x%llx: building the %s form in the background; its dispatches run the plain form until it is built\n", static_cast<unsigned long long>(address), form); };
    try {
        if (!speculative) {
            announce();
            SubmitComputePrebuild(build);
        } else if (TrySubmitComputePrebuild(build)) {
            announce();
        } else {
            device->ReleaseComputePipelineAhead(*staged);
        }
    } catch (...) {
        device->AbandonComputePipelineAhead(*staged);
        throw;
    }
    return true;
}

void NoteItemFallback(ItemFallback reason) {
    itemFallbacks[static_cast<std::size_t>(reason)].fetch_add(1, std::memory_order_relaxed);
}

void ReportDispatchItems(bool profile) {
    static auto lastReport = std::chrono::steady_clock::now();
    if (!profile) return;
    const auto now = std::chrono::steady_clock::now();
    if (now - lastReport < std::chrono::seconds(10)) return;
    lastReport = now;
    std::string drained;
    for (std::size_t i = 0; i < ItemFallbackNames.size(); ++i) {
        char item[48];
        std::snprintf(item, sizeof(item), " %s %llu", ItemFallbackNames[i], static_cast<unsigned long long>(itemFallbacks[i].load(std::memory_order_relaxed)));
        drained += item;
    }
    AgcDriver::ProfilePrint_nid_no_patch("[dispatch-item] %llu commit items (%llu recipes rebuilt on the committer, %llu queued after a cache miss, %llu queued without a recipe, %llu cached ones kept off the queue as not plain); drained instead, cumulative:%s\n", static_cast<unsigned long long>(itemCommits.load(std::memory_order_relaxed)), static_cast<unsigned long long>(itemRebuilds.load(std::memory_order_relaxed)), static_cast<unsigned long long>(itemMisses.load(std::memory_order_relaxed)), static_cast<unsigned long long>(itemRecipeLess.load(std::memory_order_relaxed)), static_cast<unsigned long long>(itemNotPlain.load(std::memory_order_relaxed)), drained.c_str());
}

}

bool Driver::capturedCurrent(std::span<const ShaderRecompiler::MemoryRegion> captured, const ShaderSnapshot& code, const PreparedShaderState::UserDataLink* linking) {
    const auto registered = [&](const ShaderRecompiler::MemoryRegion& region) {
        const auto address = region.guestAddress;
        return ((address >= code.codeAddress && address < code.codeAddress + code.code.size() * sizeof(std::uint32_t)) || (!code.header.empty() && address >= code.headerAddress && address < code.headerAddress + code.header.size())) && (linking == nullptr || !linking->Overlaps(address, region.bytes.size()));
    };
    for (const auto& region : captured) {
        const auto address = region.guestAddress;
        const auto bytes = region.bytes.size();
        if (bytes == 0) continue;
        if (registered(region)) continue;
        if (Driver::QueryPendingSpan(address, bytes, {}) != ShaderMemory::PendingWrite::None || !GuestMemory::Accessible(reinterpret_cast<const void*>(address), bytes)) return false;
        GuestMemory::GuardRead(address, bytes);
        GuestMemory::FlushGpuWrites(address, bytes);
    }
    std::vector<VouchedRegions> vouched;
    if (linking != nullptr && vouchedValidation() && !validateLegacy()) linking->VouchRegions(captured, vouched);
    for (std::size_t index = 0, range = 0; index < captured.size(); ++index) {
        while (range < vouched.size() && index >= vouched[range].end) ++range;
        if ((range < vouched.size() && index >= vouched[range].begin) || registered(captured[index])) continue;
        if (GuestMemory::CompareMapped(captured[index].guestAddress, captured[index].bytes) != GuestMemory::Compare::Equal) return false;
    }
    return true;
}

void Driver::SetDispatchItemHook(void (*hook)(std::span<const Graphics::GuestMemorySnapshot>)) {
    dispatchItemHook.store(hook, std::memory_order_release);
}

std::uint64_t Driver::mixDispatchKey(std::uint64_t key, std::uint64_t value) {
    return (key ^ value) * 0x100000001b3ull;
}

std::uint64_t Driver::dispatchKey(std::uint64_t address, std::uint32_t initiator, const std::array<std::uint32_t, 3>& partialThreads, std::span<const std::uint32_t> userData, const Registers& shader, bool windowSelects, bool splitWaveGroups, std::span<const std::uint32_t> liftedOffsets) {
    std::uint64_t key = 0xcbf29ce484222325ull;
    key = mixDispatchKey(key, address);
    key = mixDispatchKey(key, initiator & 0x8000u);
    for (const auto threads : partialThreads) key = mixDispatchKey(key, threads);
    for (const auto word : userData) key = mixDispatchKey(key, word);
    if (windowSelects) key = mixDispatchKey(key, 0x57534c43u);
    if (splitWaveGroups) key = mixDispatchKey(key, 0x53504c49u);
    if (!liftedOffsets.empty()) {
        key = mixDispatchKey(key, 0x4c494654u);
        for (const auto programCounter : liftedOffsets) key = mixDispatchKey(key, programCounter);
    }
    static const bool keyHygiene = std::getenv("APS5_NO_DISPATCH_KEY_HYGIENE") == nullptr;
    if (keyHygiene) {
        for (const auto offset : {0x207u, 0x208u, 0x209u, 0x212u, 0x213u, 0x228u}) {
            const auto found = shader.find(offset);
            key = mixDispatchKey(key, found == shader.end() ? (1ull << 32u) : found->second);
        }
    } else {
        for (const auto& [offset, value] : shader) {
            key = mixDispatchKey(key, offset);
            key = mixDispatchKey(key, value);
        }
    }
    return key;
}

bool Driver::pipelineDispatch() {
    return DispatchItemsEnabled();
}

void Driver::dispatchSplitTableCall(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission, std::uint64_t indirectArguments, SplitTableCallParts& split, const ShaderRecompiler::RecompileRequest& request, std::span<const ShaderRecompiler::MemoryRegion> memory, std::uint64_t address, const ShaderRecompiler::ShaderComputeStageInfo& compute, const std::array<std::uint32_t, 3>& threadGroup, const std::shared_ptr<VulkanDevice>& localDevice) {
    const auto partCount = SplitTableCallPartCount(split);
    const bool continues = SplitTableCallContinues(split);
    std::vector<SplitTableCallPart> parts(partCount);
    std::vector<std::vector<Graphics::GuestMemorySnapshot>> partSnapshots(partCount);
    std::vector<std::shared_ptr<ShaderMemory>> partMemories(partCount);
    const auto fail = [&](const std::string& reason) {
        char where[96];
        std::snprintf(where, sizeof(where), "compute shader 0x%llx split into %zu table call parts: ", static_cast<unsigned long long>(address), partCount);
        return std::runtime_error(where + reason + describeIndirectSource());
    };
    const bool ahead = AsyncDrawCompile() && localDevice != nullptr;
    std::size_t buildingWords = 0;
    const auto partWrites = [&] {
        SkippedWrites::Ranges writes;
        for (const auto& part : parts) {
            if (part.result == nullptr) continue;
            const auto ranges = LocatedDispatchWriteRanges(*part.result);
            writes.insert(writes.end(), ranges.begin(), ranges.end());
        }
        return writes;
    };
    const auto noteSkip = [&] {
        skippedWrites().Note(address, partWrites(), frameSerial.load(std::memory_order_relaxed));
        NotePipelineSkip(address, buildingWords);
    };
    const auto held = [&](std::span<const std::size_t> which) {
        if (skippedWrites().Empty()) return false;
        SkippedWrites::Ranges reads;
        for (const auto part : which) {
            const auto ranges = DispatchReadRanges(*parts[part].result);
            reads.insert(reads.end(), ranges.begin(), ranges.end());
        }
        const auto writes = partWrites();
        const auto missing = skippedWrites().Writer(address, reads, writes, frameSerial.load(std::memory_order_relaxed));
        if (!missing) return false;
        skippedWrites().Note(address, writes, missing->frame, missing);
        NoteHeldReader(address, missing->output.first);
        return true;
    };
    const auto compile = [&](std::span<const std::size_t> which, bool skippable) {
        try {
            std::vector<ShaderMemory*> memoryViews;
            for (const auto part : which) {
                partMemories[part] = std::make_shared<ShaderMemory>(memory, &queryPendingWrite, &observePendingWrite, hookWaitCounter(), &QueryPendingSpan);
                memoryViews.push_back(partMemories[part].get());
            }
            auto compiled = CompileSplitTableCallParts(memoryViews, split, which, request, true);
            static std::mutex reportedMutex;
            static std::set<std::uint64_t> reported;
            std::lock_guard reportedLock(reportedMutex);
            for (std::size_t index = 0; index < which.size(); ++index) {
                const auto part = which[index];
                const auto& result = *compiled[index].result;
                if (reported.insert(result.variantId).second) std::fprintf(stderr, "[gpu] compute shader 0x%llx: split part %zu of %zu (%s) is variant 0x%llx, %zu SPIR-V words\n", static_cast<unsigned long long>(address), part, partCount, part == 0 ? "entry" : part + 1 == partCount ? "resume" : "callee", static_cast<unsigned long long>(result.variantId), result.spirv.size());
                parts[part] = std::move(compiled[index]);
                for (const auto& region : partMemories[part]->Regions()) partSnapshots[part].push_back({region.guestAddress, region.bytes});
            }
        } catch (const std::exception& error) {
            throw fail(error.what());
        }
        std::vector<std::size_t> now;
        for (const auto part : which) {
            const auto result = parts[part].result;
            if (!skippable || result->spirv.size() < AsyncComputePipelineWords()) {
                now.push_back(part);
                continue;
            }
            const auto state = localDevice->ComputePipelineAhead(*result);
            if (state == VulkanDevice::PipelineAhead::Start) {
                try {
                    SubmitComputePrebuild([localDevice, result, address] {
                        try { localDevice->PrebuildComputePipeline(*result, address); } catch (...) {}
                    });
                } catch (...) {
                    localDevice->AbandonComputePipelineAhead(*result);
                    throw;
                }
            }
            if ((state == VulkanDevice::PipelineAhead::Start || state == VulkanDevice::PipelineAhead::Building) && !AwaitPipelineAhead(*localDevice, *result)) {
                buildingWords = std::max(buildingWords, result->spirv.size());
                NoteSplitTableCallPartBuilding(split, part);
            }
        }
        ForEachSplitTableCallPart(now.size(), [&](std::size_t index) {
            try {
                localDevice->PrebuildComputePipeline(*parts[now[index]].result, address, {.background = false});
            } catch (const std::exception&) {
            }
        });
    };
    const auto prepare = [&](std::span<const std::size_t> which, bool skippable) {
        if (skippable) {
            const auto first = SplitTableCallPartsToTryFirst(split, which);
            if (!first.empty()) {
                compile(first, true);
                if (buildingWords != 0) return;
                NoteSplitTableCallPartBuilding(split, std::nullopt);
            }
        }
        std::vector<std::size_t> rest;
        std::ranges::copy_if(which, std::back_inserter(rest), [&](std::size_t part) { return parts[part].result == nullptr; });
        if (!rest.empty()) compile(rest, skippable);
    };
    const auto repeat = SplitTableCallRepeatPart(split);
    std::vector<std::size_t> first;
    for (std::size_t part = 0; part < partCount; ++part) {
        if (part == 0 || part + 1u == partCount || part == repeat) first.push_back(part);
    }
    prepare(first, ahead);
    if (buildingWords != 0) {
        noteSkip();
        return;
    }
    if (ahead && held(first)) return;
    bool skippable = false;
    if (ahead) {
        bool bounded = true;
        skippable = DispatchWriteRanges(*parts.front().result, bounded).empty() && bounded;
    }
    std::array<std::uint32_t, 3> groups{packet[1], packet[2], packet[3]};
    if (indirectArguments == 0 && (packet[4] & 0x20u) != 0) {
        for (std::uint32_t axis = 0; axis < 3; ++axis) groups[axis] = ThreadDimensionGroups(groups[axis], std::max(readRegister(queue.shader, 0x207 + axis) & 0xffffu, 1u));
    }
    const auto lanesPerGroup = parts.front().result->splitStateLanes;
    for (const auto& part : parts) {
        if (part.result != nullptr && part.result->splitStateLanes != lanesPerGroup) throw fail("its parts disagree on the lanes of a workgroup");
    }
    static const std::uint32_t stateLanes = [] {
        const char* text = std::getenv("APS5_SPLIT_STATE_LANES");
        return text != nullptr ? static_cast<std::uint32_t>(std::strtoul(text, nullptr, 0)) : 1u << 21u;
    }();
    static const std::uint64_t stateBytes = [&] {
        const char* text = std::getenv("APS5_SPLIT_STATE_BYTES");
        return text != nullptr ? std::max<std::uint64_t>(std::strtoull(text, nullptr, 0), 1u) : std::max<std::uint64_t>(localDevice->DeviceLocalBytes() / 6u, 1ull << 28u);
    }();
    static const std::uint64_t indirectSlices = [] {
        const char* text = std::getenv("APS5_SPLIT_SLICES");
        return text != nullptr ? std::max<std::uint64_t>(std::strtoull(text, nullptr, 0), 1u) : 1u;
    }();
    const auto stateSlots = SplitTableCallStateSlots(split);
    const auto groupsInRange = (localDevice->StorageBufferRangeLimit() / sizeof(std::uint32_t) - ShaderRecompiler::SplitStateAbi::HeaderDwords) / (static_cast<std::uint64_t>(stateSlots) * lanesPerGroup);
    const auto groupsInBudget = stateBytes / (static_cast<std::uint64_t>(stateSlots) * lanesPerGroup * sizeof(std::uint32_t));
    const auto groupsPerSlice = std::max<std::uint64_t>(std::min({groupsInRange, groupsInBudget, static_cast<std::uint64_t>(localDevice->WorkGroupCountLimit()[0])}), 1u);
    const std::uint64_t indirectGroups = indirectSlices * std::max(stateLanes / lanesPerGroup, 1u);
    const auto totalGroups = static_cast<std::uint64_t>(groups[0]) * groups[1] * groups[2];
    const auto sliceGroups = static_cast<std::uint32_t>(std::min<std::uint64_t>(std::max<std::uint64_t>(indirectArguments != 0 ? indirectGroups : totalGroups, 1u), groupsPerSlice));
    const auto slices = ((indirectArguments != 0 ? indirectGroups : totalGroups) + sliceGroups - 1u) / sliceGroups;
    if (slices * sliceGroups > std::numeric_limits<std::uint32_t>::max()) throw fail("its slices start past 2^32 workgroups");
    VulkanDevice::SplitSlice base{sliceGroups * lanesPerGroup, 0u, sliceGroups, stateSlots};
    static const bool cpuRounds = std::getenv("APS5_SPLIT_CPU_ROUNDS") != nullptr;
    const std::uint64_t listWords = static_cast<std::uint64_t>(stateSlots) * base.capacity + ShaderRecompiler::SplitStateAbi::HeaderDwords;
    const std::uint64_t rangeWords = localDevice->StorageBufferRangeLimit() / sizeof(std::uint32_t);
    if (!cpuRounds && rangeWords > listWords && (rangeWords - listWords) / sliceGroups > VulkanDevice::SplitSelectMaxTargets) base.listTargets = VulkanDevice::SplitSelectMaxTargets;
    base.lanesPerGroup = lanesPerGroup;
    static std::atomic<std::uint64_t> guestDispatches{0};
    base.guestDispatch = guestDispatches.fetch_add(1, std::memory_order_relaxed) + 1u;
    const std::uint64_t dispatchThreads = indirectArguments != 0 ? 0 : totalGroups * compute.numThreads[0] * compute.numThreads[1] * compute.numThreads[2];
    const auto borderColorTable = Graphics::BorderColorTableBase(queue.userConfig, Graphics::ComputeBorderColorBase);
    using GroupRuns = std::vector<std::pair<std::uint32_t, std::uint32_t>>;
    std::map<std::uint64_t, GroupRuns> targetRuns;
    GroupRuns callingRuns;
    const auto addGroup = [](GroupRuns& runs, std::uint32_t group) {
        if (!runs.empty() && runs.back().first + runs.back().second == group) runs.back().second++;
        else if (runs.empty() || runs.back().first + runs.back().second < group) runs.emplace_back(group, 1u);
    };
    static const std::chrono::microseconds idleSubmitAfter{[] {
        const char* text = std::getenv("APS5_SPLIT_IDLE_SUBMIT_US");
        return text != nullptr ? std::strtoul(text, nullptr, 0) : 500ul;
    }()};
    std::optional<std::chrono::steady_clock::time_point> recordingSince;
    const auto run = [&](std::size_t part, std::uint64_t slice, bool readTargets, const GroupRuns* runs = nullptr, std::int32_t listed = -1, const std::vector<std::uint64_t>* select = nullptr, bool selectBegin = false) {
        const auto& compiled = *parts[part].result;
        const auto* views = &parts[part].capture->snapshot.registeredImages;
        if (!recordingSince) recordingSince = std::chrono::steady_clock::now();
        try {
            auto prepared = localDevice->PrepareDispatch(compiled, partSnapshots[part], dispatchThreads, address, std::nullopt, views, borderColorTable);
            GuestMemory::TagGpuLockSite(indirectArguments != 0 ? GuestMemory::GpuLockSite::Indirect : GuestMemory::GpuLockSite::Dispatch);
            std::lock_guard gpuLock(GuestMemory::GpuMutex());
            recordLabelsForPacket(localDevice.get(), submission.queue);
            auto current = base;
            current.groupBase = static_cast<std::uint32_t>(slice * sliceGroups);
            current.readTargets = readTargets;
            current.targetSlot = SplitTableCallTargetSlot(split);
            if (runs != nullptr) current.runs = *runs;
            current.listed = listed;
            if (select != nullptr) current.selectTargets = *select;
            current.selectBegin = selectBegin;
            localDevice->SetSplitSlice(current);
            try {
                if (indirectArguments != 0) {
                    const auto outcome = localDevice->DispatchIndirect(compiled, indirectArguments, partSnapshots[part], address, std::move(prepared), nullptr, threadGroup, views, borderColorTable);
                    countIndirect(outcome.cpuReason, outcome.argumentReadMs);
                } else {
                    localDevice->Dispatch(compiled, groups[0], groups[1], groups[2], partSnapshots[part], address, std::move(prepared), nullptr, std::nullopt, views, borderColorTable);
                }
            } catch (...) {
                localDevice->SetSplitSlice(std::nullopt);
                throw;
            }
            localDevice->SetSplitSlice(std::nullopt);
            if (!readTargets) {
                if (std::chrono::steady_clock::now() - *recordingSince >= idleSubmitAfter && !localDevice->SubmittedWorkRunning()) {
                    const PerformanceTrace::SubmitCauseScope cause(SubmitCause::GpuIdle);
                    localDevice->SubmitRecorded(false);
                    recordingSince.reset();
                }
                return std::vector<std::uint64_t>{};
            }
            localDevice->WaitIdle();
            recordingSince.reset();
            const auto words = localDevice->SplitTargets();
            constexpr auto header = ShaderRecompiler::SplitStateAbi::HeaderDwords;
            constexpr auto counts = ShaderRecompiler::SplitStateAbi::GroupCountDword;
            const auto capacity = base.capacity;
            const std::uint64_t dispatched = static_cast<std::uint64_t>(words[counts]) * words[counts + 1u] * words[counts + 2u];
            const auto groupBase = slice * sliceGroups;
            const auto lanes = dispatched <= groupBase ? 0u : static_cast<std::uint32_t>(std::min<std::uint64_t>((dispatched - groupBase) * lanesPerGroup, capacity));
            targetRuns.clear();
            callingRuns.clear();
            std::uint64_t last = 0;
            GroupRuns* lastRuns = nullptr;
            for (std::uint32_t lane = 0; lane < lanes; ++lane) {
                const auto low = words[header + lane];
                const auto high = words[header + capacity + lane];
                if ((low | high) == 0u) continue;
                const auto target = static_cast<std::uint64_t>(low) | static_cast<std::uint64_t>(high) << 32u;
                if (target != last || lastRuns == nullptr) {
                    last = target;
                    lastRuns = &targetRuns[target];
                }
                const auto group = lane / lanesPerGroup;
                addGroup(*lastRuns, group);
                addGroup(callingRuns, group);
            }
            std::vector<std::uint64_t> targets;
            targets.reserve(targetRuns.size());
            for (const auto& entry : targetRuns) targets.push_back(entry.first);
            return targets;
        } catch (const std::exception& error) {
            throw fail(error.what());
        }
    };
    static const std::uint32_t continuationRounds = [] {
        const char* text = std::getenv("APS5_SPLIT_MAX_ROUNDS");
        const auto rounds = text != nullptr ? std::strtoul(text, nullptr, 0) : 0ul;
        return rounds != 0ul ? static_cast<std::uint32_t>(rounds) : 1u << 12u;
    }();
    std::lock_guard splitLock(splitTableCallMutex);
    for (std::uint64_t slice = 0; slice < slices; ++slice) {
        auto targets = run(0, slice, true);
        std::uint32_t gpuBatch = 4u;
        for (std::uint32_t round = 0; !targets.empty(); ++round) {
            if (round >= continuationRounds) throw fail("its lanes still call after " + std::to_string(continuationRounds) + " rounds");
            std::vector<std::size_t> served;
            for (const auto target : targets) {
                const auto part = SplitTableCallPartOf(split, target);
                if (!part) {
                    char text[96];
                    std::snprintf(text, sizeof(text), "a lane calls 0x%llx, which its call table does not hold", static_cast<unsigned long long>(target));
                    throw fail(text);
                }
                served.push_back(*part);
            }
            std::vector<std::size_t> missing;
            for (const auto part : served) {
                if (parts[part].result == nullptr) missing.push_back(part);
            }
            if (!missing.empty()) prepare(missing, skippable);
            if (buildingWords != 0) {
                noteSkip();
                return;
            }
            if (skippable && held(served)) return;
            skippable = false;
            const auto servedRuns = targetRuns;
            const auto resumeRuns = callingRuns;
            for (std::size_t index = 0; index < targets.size(); ++index) static_cast<void>(run(served[index], slice, false, &servedRuns.at(targets[index])));
            if (!continues && !repeat) break;
            const auto closingPart = continues ? partCount - 1u : *repeat;
            targets = run(closingPart, slice, true, &resumeRuns);
            const bool selectable = base.listTargets != 0u && !targets.empty() && targets.size() <= base.listTargets && std::ranges::all_of(targets, [&](const auto target) {
                const auto part = SplitTableCallPartOf(split, target);
                return part && parts[*part].result != nullptr;
            });
            if (!selectable || round + 1u >= continuationRounds) continue;
            const auto rounds = std::min(gpuBatch, continuationRounds - round - 1u);
            const auto selected = targets;
            for (std::uint32_t gpuRound = 0; gpuRound < rounds; ++gpuRound) {
                for (std::size_t index = 0; index < selected.size(); ++index) static_cast<void>(run(*SplitTableCallPartOf(split, selected[index]), slice, false, nullptr, static_cast<std::int32_t>(index), index == 0u ? &selected : nullptr, index == 0u && gpuRound == 0u));
                const bool last = gpuRound + 1u == rounds;
                auto read = run(closingPart, slice, last, nullptr, static_cast<std::int32_t>(selected.size()));
                if (last) targets = std::move(read);
            }
            const auto ran = std::min(localDevice->SplitTargets()[ShaderRecompiler::SplitStateAbi::RoundDword], rounds);
            static std::mutex gpuBatchMutex;
            static std::set<std::pair<std::uint32_t, std::uint32_t>> gpuBatchesReported;
            {
                std::lock_guard gpuBatchLock(gpuBatchMutex);
                if (gpuBatchesReported.emplace(rounds, ran).second) std::fprintf(stderr, "[gpu] split table call rounds selected on the GPU: a batch of %u rounds ran %u\n", rounds, ran);
            }
            round += ran;
            gpuBatch = ran == rounds ? std::min(gpuBatch * 2u, 256u) : 4u;
        }
        if (!continues) static_cast<void>(run(partCount - 1u, slice, false));
        skippable = false;
    }
    if (ahead) {
        for (const auto& part : parts) {
            if (part.result != nullptr && (indirectArguments != 0 || totalGroups != 0)) ForgetSkippedWrites(address, *part.result);
        }
        NotePipelineReady(address);
    }
    if (writeEvidenceEnabled() || traceCapSync()) {
        for (const auto& part : parts) {
            if (part.result != nullptr) noteWrittenBuffers(address, submission.queue, *part.result);
        }
    }
}

namespace {

bool LiftOffsetTwins() {
    static const bool enabled = [] {
        const char* value = std::getenv("APS5_LIFT_OFFSET_TWINS");
        return value != nullptr && *value != '\0' && std::strcmp(value, "0") != 0;
    }();
    return enabled;
}

struct OffsetLiftState {
    std::filesystem::path path = OffsetLiftRecordPath();
    OffsetLiftPlanner planner{path.empty() ? OffsetLiftRecord{} : LoadOffsetLiftRecord(path)};
    std::mutex mutex;
};

OffsetLiftState& offsetLift() {
    static OffsetLiftState state;
    return state;
}

thread_local bool offsetLiftLiteralRetry = false;

struct OffsetLiftLiteralRetry {
    bool previous = std::exchange(offsetLiftLiteralRetry, true);
    OffsetLiftLiteralRetry() = default;
    OffsetLiftLiteralRetry(const OffsetLiftLiteralRetry&) = delete;
    OffsetLiftLiteralRetry& operator=(const OffsetLiftLiteralRetry&) = delete;
    ~OffsetLiftLiteralRetry() { offsetLiftLiteralRetry = previous; }
};

void saveOffsetLiftRecord(OffsetLiftState& state) noexcept {
    try {
        if (state.path.empty() || !state.planner.Registry().TakeChanged()) return;
        std::lock_guard lock(state.mutex);
        if (!SaveOffsetLiftRecord(state.path, state.planner.Registry().Record())) std::fprintf(stderr, "[offset-lift] could not write the family record %s\n", state.path.string().c_str());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[offset-lift] could not write the family record (%s)\n", error.what());
    }
}

std::vector<std::uint32_t> offsetLiftPlan(const std::shared_ptr<const ShaderSnapshot>& snapshot, std::size_t codeOffset, std::uint64_t address) {
    if (!LiftOffsetTwins() || snapshot->type != 0 || offsetLiftLiteralRetry) return {};
    try {
        auto& state = offsetLift();
        auto result = state.planner.Plan(address, snapshot, codeOffset, std::span(snapshot->code).subspan(codeOffset));
        saveOffsetLiftRecord(state);
        if (result.failure) std::fprintf(stderr, "[offset-lift] 0x%llx: planning failed (%s); building it literal\n", static_cast<unsigned long long>(address), result.failure->c_str());
        if (result.announce) {
            const auto totals = state.planner.Registry().Totals();
            std::fprintf(stderr, "[offset-lift] 0x%llx: lifting %zu load offsets (families seen: %zu, from the record: %zu, widened: %zu)\n", static_cast<unsigned long long>(address), result.plan.size(), totals.families, totals.fromRecord, totals.widenings);
        }
        return std::move(result.plan);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[offset-lift] 0x%llx: planning failed (%s); building it literal\n", static_cast<unsigned long long>(address), error.what());
        return {};
    }
}

void refuseOffsetLift(const std::shared_ptr<const ShaderSnapshot>& snapshot, std::size_t codeOffset, std::uint64_t address, const std::exception& failure) noexcept {
    try {
        auto& state = offsetLift();
        state.planner.Refuse(address, std::span(snapshot->code).subspan(codeOffset), IsLiftedOffsetFailure(failure));
        saveOffsetLiftRecord(state);
        std::fprintf(stderr, "[offset-lift] 0x%llx: the lifted build failed (%s); building its family literal\n", static_cast<unsigned long long>(address), failure.what());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "[offset-lift] 0x%llx: could not refuse its family (%s)\n", static_cast<unsigned long long>(address), error.what());
    }
}

}

std::vector<std::uint32_t> Driver::dispatchLiftPlan(const std::shared_ptr<const ShaderSnapshot>& snapshot, std::size_t codeOffset, std::uint64_t address) {
    return offsetLiftPlan(snapshot, codeOffset, address);
}

void Driver::dispatch(QueueState& queue, std::span<const std::uint32_t> packet, const Submission& submission, std::uint64_t indirectArguments) {
    const bool behindWait = unsatisfiedWaitPending();
    PerformanceTimer timing("Driver.Dispatch");
    const auto address = (static_cast<std::uint64_t>(readRegister(queue.shader, 0x20c)) << 8u) | (static_cast<std::uint64_t>(readRegister(queue.shader, 0x20d) & 0xffu) << 40u);
    if (SkippedShader(address) || RefusedDispatch(address)) {
        if (!resolvingAhead()) NoteResultWarning(ResultWarning::DispatchSkipped);
        return;
    }
    const std::array<std::uint32_t, 3> start{readUserData(queue.shader, computeStartX), readUserData(queue.shader, computeStartY), readUserData(queue.shader, computeStartZ)};
    if ((packet[4] & 0x4u) == 0 && start != std::array<std::uint32_t, 3>{}) {
        throw std::runtime_error("AGC driver: a dispatch from COMPUTE_START " + std::to_string(start[0]) + "," + std::to_string(start[1]) + "," + std::to_string(start[2]) + " with FORCE_START_AT_000 clear is not implemented");
    }
    auto registeredShader = RegisteredProgram(*submission.shaders, address, {0});
    if (!registeredShader) registeredShader = ReadRawShader(address);
    const auto& snapshot = *registeredShader;
    require(snapshot.type == 0, "compute program refers to a non-compute shader");
    const auto userCount = (readRegister(queue.shader, 0x213) >> 1u) & 0x1fu;
    std::vector<std::uint32_t> userData;
    userData.reserve(userCount);
    for (std::uint32_t i = 0; i < userCount; ++i) {
        userData.push_back(readUserData(queue.shader, 0x240 + i));
    }
    auto compute = Graphics::DecodeComputeStageInfo(queue.shader, snapshot.header);
    const bool resolving = resolvingAhead();
    if (!resolving) snapshot.prepared->dispatched.store(true, std::memory_order_relaxed);
    const std::array<ShaderRecompiler::MemoryRegion, 2> memoryRegions{{{snapshot.codeAddress, std::as_bytes(std::span(snapshot.code))}, {snapshot.headerAddress, snapshot.header}}};
    const auto memory = std::span(memoryRegions).first(snapshot.header.empty() ? 1u : 2u);

    static const bool unlockedDevice = std::getenv("APS5_NO_UNLOCKED_DEVICE") == nullptr;
    std::shared_ptr<VulkanDevice> localDevice = unlockedDevice ? device.Load() : nullptr;
    if (localDevice == nullptr) {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Dispatch);
        std::lock_guard gpuLock(GuestMemory::GpuMutex());
        if (device == nullptr) device = std::make_shared<VulkanDevice>();
        localDevice = device;
    }
    const auto codeOffset = static_cast<std::size_t>((address - snapshot.codeAddress) / sizeof(std::uint32_t));
    std::array<std::uint32_t, 5> resolved{};
    ResolvedDispatch ahead;
    bool fromAhead = false;
    auto& groupStats = groupCaptureStats();
    if (!resolving) {
        auto& parked = resolvedAhead();
        if (const auto found = parked.find(currentPacketOffset()); found != parked.end()) {
            ahead = std::move(found->second);
            parked.erase(found);
            fromAhead = ahead.address == address;
            if (!fromAhead) ++groupStats.addressMismatches;
        }
    }
    if (fromAhead) {
        resolved = ahead.packet;
        packet = resolved;
        indirectArguments = ahead.indirectArguments;
    } else if (indirectArguments != 0 && !resolving && matchesFillKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute)) {
        indirectSource().path = IndirectFillKernel;
        const auto readStart = std::chrono::steady_clock::now();
        resolved = readDispatchArguments(submission.queue, indirectArguments, packet[4]);
        countIndirect(IndirectFillKernel, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - readStart).count());
        stopOverLimit(queue, resolved, indirectArguments, submission);
        packet = resolved;
        indirectArguments = 0;
    }
    std::array<std::uint32_t, 3> partialGroups{};
    if (indirectArguments == 0 && (packet[4] & 0x2u) != 0) {
        partialGroups = Pm4::PartialGroupThreads({packet[1], packet[2], packet[3]}, {readRegister(queue.shader, 0x207), readRegister(queue.shader, 0x208), readRegister(queue.shader, 0x209)});
    }
    const bool pipelineCandidate = !resolving && !fromAhead && DispatchItemsEnabled() && DrawPipeline::Active() && indirectArguments == 0 && deferredLabels().labels.empty() && !matchesCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute) && !MatchesGcnDwordCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute) && !MatchesStreamCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute) && !MatchesTableCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute) && !MatchesWideTableCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute) &&!MatchesIndexedCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute);
    const bool partialLastGroup = partialGroups != std::array<std::uint32_t, 3>{};
    std::optional<std::pair<std::uint64_t, std::size_t>> htileClearCompletion;
    Graphics::HtileMaskClear htileMask;
    Graphics::PendingHtileFill htileFill;
    if (resolving) {
        if (indirectArguments == 0 && Graphics::MatchMultisampledSingleClear(std::span(snapshot.code).subspan(codeOffset), userData, compute.numThreads)) return;
        if (!partialLastGroup && matchesFillKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute)) return;
        if (!partialLastGroup && indirectArguments == 0 && (MatchDwordPatternFill(packet, std::span(snapshot.code).subspan(codeOffset), userData, compute) || MatchConstantDwordFill(packet, std::span(snapshot.code).subspan(codeOffset), userData, compute) || MatchGcnDwordPairFill(packet, std::span(snapshot.code).subspan(codeOffset), userData, compute) || MatchClampedGlobalFill(packet, std::span(snapshot.code).subspan(codeOffset), userData, compute) || MatchMemoryValueBufferFill(packet, std::span(snapshot.code).subspan(codeOffset), userData, compute))) return;
        if (!partialLastGroup && indirectArguments == 0 && (matchesCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute) || MatchesGcnDwordCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute) || MatchesStreamCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute) || MatchesIndexedCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute) || MatchesTableCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute) || MatchesWideTableCopyKernel(std::span(snapshot.code).subspan(codeOffset), userData, compute))) return;
    } else {
        if (indirectArguments == 0 && Graphics::MatchMultisampledSingleClear(std::span(snapshot.code).subspan(codeOffset), userData, compute.numThreads)) {
            if (DrawPipeline::Active()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, "msaa_clear");
            if (Graphics::TakeMultisampledSingleClear(std::span(snapshot.code).subspan(codeOffset), userData, compute.numThreads)) {
                pendingDispatchPhases().outcome = DispatchOutcome::FillHle;
                if (resolvedAhead().empty()) gateOpened() = true;
                return;
            }
        }
        if (!partialLastGroup && fillBuffer(queue, submission.queue, packet, std::span(snapshot.code).subspan(codeOffset), userData, compute, localDevice)) {
            pendingDispatchPhases().outcome = DispatchOutcome::FillHle;
            if (resolvedAhead().empty()) gateOpened() = true;
            return;
        }
        if (!partialLastGroup) {
            if (const auto patch = Graphics::MatchHtileClearedHiZPatch(std::span(snapshot.code).subspan(codeOffset), userData, compute, packet, indirectArguments)) {
                if (DrawPipeline::Active()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, "htile_patch");
                if (Graphics::SkipNoOpHtileHiZPatch(*patch)) {
                    pendingDispatchPhases().outcome = DispatchOutcome::FillHle;
                    if (resolvedAhead().empty()) gateOpened() = true;
                    return;
                }
                if (const auto after = Graphics::HtileHiZPatchAfter(localDevice->graphicsContext(), *patch)) htileMask = *after;
            }
        }
        if (DrawPipeline::Active() && !pipelineCandidate) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, "not_candidate");
        if (indirectArguments == 0 && (packet[4] & 0x20u) == 0) {
            if (const auto fill = Graphics::MatchMemoryValueFill(std::span(snapshot.code).subspan(codeOffset), userData, compute.numThreads, {packet[1], packet[2], packet[3]})) {
                if (DrawPipeline::Active()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, "memory_value_fill");
                Graphics::NoteMemoryValueFill(*fill);
            }
        }
        if (const auto htile = Graphics::HtileDepthClearAddress(std::span(snapshot.code).subspan(codeOffset), userData, compute.numThreads); htile != 0) {
            const auto threads = (packet[4] & 0x20u) != 0 ? static_cast<std::uint64_t>(packet[1]) : static_cast<std::uint64_t>(packet[1]) * compute.numThreads[0];
            const auto nativeBytes = Graphics::HtileDepthClearBytes_nid_no_patch(std::span(snapshot.code).subspan(codeOffset), userData, compute, packet, indirectArguments);
            const auto bytes = static_cast<std::size_t>(threads * 16u);
            if (DrawPipeline::Active() && DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, "htile_fill");
            if (Graphics::NoteHtileDepthClear(htile, bytes, nativeBytes, htileFill.note)) htileClearCompletion = std::pair{htile, bytes};
            if (nativeBytes != 0u) htileMask = {htile, nativeBytes, userData[5], userData[4]};
        } else if (const auto buffered = Graphics::MatchHtileBufferMaskClear(std::span(snapshot.code).subspan(codeOffset), userData, compute, packet, indirectArguments)) {
            if (DrawPipeline::Active() && DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, "htile_fill");
            if (Graphics::NoteHtileDepthClear(buffered->address, buffered->bytes, buffered->bytes, htileFill.note)) htileClearCompletion = std::pair{buffered->address, buffered->bytes};
            htileMask = *buffered;
        }
        if (!partialLastGroup && indirectArguments == 0 && copyBuffer(queue, submission.queue, packet, std::span(snapshot.code).subspan(codeOffset), userData, compute, localDevice, address)) {
            htileFill.Commit();
            pendingDispatchPhases().outcome = DispatchOutcome::CopyHle;
            if (resolvedAhead().empty()) gateOpened() = true;
            return;
        }
    }
    if (indirectArguments == 0 && (packet[4] & 0x20u) != 0) {
        const std::array<std::uint32_t, 3> threads{packet[1], packet[2], packet[3]};
        for (std::uint32_t axis = 0; axis < 3; ++axis) {
            if (threads[axis] % compute.numThreads[axis] != 0) compute.partialThreads = threads;
        }
    }
    if (partialLastGroup) compute.partialThreads = partialGroups;
    std::array<std::uint32_t, 3> threadGroup{};
    if (indirectArguments != 0 && (packet[4] & 0x20u) != 0) {
        for (std::uint32_t axis = 0; axis < 3; ++axis) threadGroup[axis] = std::max(readRegister(queue.shader, 0x207 + axis) & 0xffffu, 1u);
        compute.partialThreads = {~0u, ~0u, ~0u};
    }
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, address, std::span(snapshot.code).subspan(codeOffset), snapshot.headerAddress, snapshot.header},
        {(packet[4] & 0x8000u) != 0 ? 32u : 64u, 0, userData, compute, std::nullopt, std::nullopt, memory, DispatchFloatMode(snapshot, queue.shader)},
        localDevice->ComputeTarget((packet[4] & 0x8000u) != 0 ? 32u : 64u),
        {0, 0, 0, threadGroup != std::array<std::uint32_t, 3>{} ? 0u : 128u}
    };
    if (Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::WindowSelects)) request.target.windowSelects = true;
    if (Graphics::RuntimeSwitches::Set(Graphics::RuntimeSwitch::SplitWaveGroups) && SplitWaveCandidate(request, indirectArguments)) request.target.splitWaveGroups = true;
    if (const auto rsrc1 = queue.shader.find(0x212); !fromAhead && rsrc1 != queue.shader.end()) {
        const auto vectorGranule = request.context.waveSize == 32u ? 8u : 4u;
        std::shared_ptr<SplitTableCallParts> split;
        try {
            split = SplitTableCallPartsFor(request, ((rsrc1->second & 0x3fu) + 1u) * vectorGranule, [&] {
                if (pipelineCandidate && DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, "split_table_call");
            });
        } catch (const std::exception& error) {
            if (resolving) throw;
            std::string reason = error.what();
            if (SkipRefusedDispatches()) {
                ReportRefusedDispatch(address, reason);
                return;
            }
            char where[64];
            std::snprintf(where, sizeof(where), "compute shader 0x%llx: ", static_cast<unsigned long long>(address));
            throw std::runtime_error(where + reason);
        }
        if (split != nullptr) {
            if (resolving) return;
            dispatchSplitTableCall(queue, packet, submission, indirectArguments, *split, request, memory, address, compute, threadGroup, localDevice);
            htileFill.Commit();
            return;
        }
    }
    const auto liftPlan = dispatchLiftPlan(registeredShader, codeOffset, address);
    request.context.liftedOffsets = liftPlan;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    static std::atomic<double> captureMs{0}, keyMs{0}, recompileMs{0}, deviceMs{0};
    static std::atomic<std::uint64_t> cacheHits{0};
    static std::atomic<std::uint64_t> dispatches{0};
    auto lap = profile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};

    std::array<double, DriverPhaseCount> phaseMs{};
    auto phaseLap = lap;
    DispatchPhaseTiming phaseTiming{profile, lap, phaseMs, phaseLap};
    if (profile && packetStartedAt() != std::chrono::steady_clock::time_point{}) phaseMs[PhasePrologue] = std::chrono::duration<double, std::milli>(lap - packetStartedAt()).count();

    static const bool noDispatchCacheEnv = std::getenv("APS5_NO_DISPATCH_CACHE") != nullptr;

    static const std::pair<std::uint64_t, std::uint64_t> probeDispatch = [] {
        const char* text = std::getenv("APS5_PROBE_DISPATCH");
        if (text == nullptr) return std::pair<std::uint64_t, std::uint64_t>{0, 0};
        char* end = nullptr;
        const auto probeAddress = std::strtoull(text, &end, 16);
        const auto index = end != nullptr && *end == ':' ? std::strtoull(end + 1, nullptr, 10) : 0ull;
        return std::pair<std::uint64_t, std::uint64_t>{probeAddress, index};
    }();
    bool probeThis = false;

    if (probeDispatch.first != 0 && (address & 0xfffffffffull) == (probeDispatch.first & 0xfffffffffull)) {
        static std::atomic<std::uint64_t> dispatchesSeen{0};
        probeThis = dispatchesSeen.fetch_add(1) == probeDispatch.second;
        if (probeThis) std::fprintf(stderr, "[gpu] probing dispatch %llu of 0x%llx\n", static_cast<unsigned long long>(probeDispatch.second), static_cast<unsigned long long>(address));
    }

    struct ProbeScope {
        bool active;
        explicit ProbeScope(bool active) : active(active) { if (active) ShaderRecompiler::SetDebugProbeActive(true); }
        ~ProbeScope() { if (active) ShaderRecompiler::SetDebugProbeActive(false); }
    } probeScope{probeThis};
    bool noDispatchCache = noDispatchCacheEnv || probeThis;
    std::uint64_t key = dispatchKey(address, packet[4], compute.partialThreads, userData, queue.shader, request.target.windowSelects, request.target.splitWaveGroups, request.context.liftedOffsets);
    std::shared_ptr<const ShaderRecompiler::RecompileResult> compiledResult;

    std::shared_ptr<DispatchVariant> keepVariant;

    std::shared_ptr<DispatchVariant> attachVariant;

    std::shared_ptr<ShaderMemory> shaderMemory;
    std::shared_ptr<const PreparedShaderState::UserDataLink> linking;
    const auto compareRequired = [&] { return behindWait || snapshot.header.empty() || (shaderMemory != nullptr && shaderMemory->ServedKnownValues()); };
    std::vector<ShaderRecompiler::MemoryRegion> captured;

    std::vector<std::uint32_t> liveWords;
    bool dataHit = false;
    bool cached = false;
    bool validated = false;

    std::shared_ptr<DispatchEntry> missedEntry;
    bool missedDiffering = false;
    std::shared_ptr<const ShaderRecompiler::ResourceCapture> capture;

    static const bool traceCache = std::getenv("APS5_TRACE_DISPATCH_CACHE") != nullptr;
    if (traceCache) {
        std::lock_guard traceLock(dispatchCacheMutex);
        struct Last { std::vector<std::uint32_t> userData; std::map<std::uint32_t, std::uint32_t> shader; std::uint64_t key; };
        static auto& last = *new std::map<std::uint64_t, Last>;
        static int reports = 0;
        auto& previous = last[address];
        if (previous.key != 0 && previous.key != key && reports < 200) {
            std::string what;
            for (std::size_t i = 0; i < userData.size(); ++i) {
                if (i >= previous.userData.size() || previous.userData[i] != userData[i]) {
                    char text[48];
                    std::snprintf(text, sizeof(text), " user[%zu] %08x->%08x", i, i < previous.userData.size() ? previous.userData[i] : 0u, userData[i]);
                    what += text;
                }
            }
            for (const auto& [offset, value] : queue.shader) {
                const auto old = previous.shader.find(offset);
                if (old == previous.shader.end() || old->second != value) {
                    char text[48];
                    std::snprintf(text, sizeof(text), " sh[%x] %08x->%08x", offset, old == previous.shader.end() ? 0u : old->second, value);
                    what += text;
                }
            }
            ++reports;
            std::fprintf(stderr, "[dispatch-cache] 0x%llx key changed:%s\n", static_cast<unsigned long long>(address), what.c_str());
        }
        previous.userData = userData;
        previous.shader = std::map<std::uint32_t, std::uint32_t>(queue.shader.begin(), queue.shader.end());
        previous.key = key;
    }

    key = mixDispatchKey(key, reinterpret_cast<std::uintptr_t>(registeredShader.get()));
    const bool relocating = !noDispatchCache && !stampValidate() && dispatchRelocationEnabled();
    const std::uint64_t identity = relocating ? mixDispatchKey(dispatchKey(address, packet[4], compute.partialThreads, {}, queue.shader, request.target.windowSelects, request.target.splitWaveGroups, request.context.liftedOffsets), reinterpret_cast<std::uintptr_t>(registeredShader.get())) : 0;
    if (relocating && !fromAhead) relocateDispatchEntry(identity, key, userData);
    if (fromAhead && key != ahead.key) {
        fromAhead = false;
        ++groupStats.keyMismatches;
    }
    if (fromAhead) {
        if (const auto hook = aheadAdoptHook.load(std::memory_order_acquire)) hook();
        const auto* aheadViews = ahead.capture != nullptr ? &ahead.capture->snapshot.registeredImages : ahead.keepVariant != nullptr && ahead.keepVariant->registeredViews != nullptr ? ahead.keepVariant->registeredViews.get() : nullptr;
        const auto* aheadLinking = ahead.linking != nullptr ? ahead.linking.get() : ahead.keepVariant != nullptr ? ahead.keepVariant->linking.get() : nullptr;
        if (!capturedCurrent(ahead.captured, snapshot, aheadLinking) || (aheadViews != nullptr && !CaptureRegisteredViewsCurrent(*aheadViews))) {
            fromAhead = false;
            ++dispatchesRejectedAhead;
            ++groupStats.memoryMismatches;
        }
    }
    phaseTiming.Phase(PhaseKey);
    timing.Mark("decode_key_device_setup");
    bool readsClear = false;
    const bool queueMisses = pipelineCandidate && DispatchMissItemsEnabled() && !noDispatchCache && !stampValidate() && !verifyDataHits();
    const bool pendingAtStart = queueMisses && DrawPipeline::Queue0().Busy();
    bool lateItem = false;
    bool recipeLess = false;
    const char* drainSite = "cache_miss";
    if (pipelineCandidate) {
        std::vector<ShaderRecompiler::MemoryRegion> reads;
        bool entryFound = false;
        {
            std::lock_guard cacheLock(dispatchCacheMutex);
            if (const auto found = dispatchCache.find(key); found != dispatchCache.end()) {
                entryFound = true;
                for (const auto& variant : found->second->variants) appendEntryRegions(*variant, reads);
            }
        }
        if (!entryFound && queueMisses) {
            lateItem = true;
        } else if (!entryFound || noDispatchCache || stampValidate()) {
            NoteItemFallback(ItemFallback::Miss);
            if (entryFound) drainSite = "cache_unchecked";
        } else if (verifyDataHits()) {
            NoteItemFallback(ItemFallback::Verify);
            drainSite = "verify_data";
        } else {
            readsClear = std::none_of(reads.begin(), reads.end(), [](const auto& region) { return DrawPipeline::Queue0().Overlaps(region.guestAddress, region.bytes.size()); });
            if (!readsClear) NoteItemFallback(ItemFallback::Reads);
            drainSite = "reads_queued";
        }
        if (!readsClear && !lateItem && DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, drainSite);
    }
    if (fromAhead) {
        compiledResult = std::move(ahead.compiledResult);
        keepVariant = std::move(ahead.keepVariant);
        attachVariant = std::move(ahead.attachVariant);
        shaderMemory = std::move(ahead.shaderMemory);
        linking = std::move(ahead.linking);
        captured = std::move(ahead.captured);
        liveWords = std::move(ahead.liveWords);
        capture = std::move(ahead.capture);
        dataHit = ahead.dataHit;
        cached = ahead.cached;
        validated = ahead.validated;
        ++groupStats.adopted;
        ++dispatchesAdoptedAhead;
        const auto age = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - ahead.resolvedAt).count();
        groupStats.ageMs += age;
        groupStats.ageMaxMs = std::max(groupStats.ageMaxMs, age);
        phaseTiming.Phase(PhaseLookup);
    } else {
        lookupDispatch(address, submission, key, noDispatchCache, traceCache, profile, memory, phaseTiming, phaseMs, compiledResult, keepVariant, captured, liveWords, dataHit, cached, validated, missedEntry, missedDiffering);
    }
    timing.Mark("lookup_cache");
    std::vector<DrawPipeline::Range> itemWrites;
    bool pipelined = false;
    if (readsClear) {
        if (cached && keepVariant != nullptr && keepVariant->recipe.load(std::memory_order_acquire) != nullptr) {
            bool bounded = false;
            itemWrites = DispatchWriteRanges(*compiledResult, bounded);
            pipelined = bounded;
            if (!bounded) NoteItemFallback(ItemFallback::Writes);
            drainSite = "writes_unbounded";
        } else if (queueMisses && cached && keepVariant != nullptr) {
            recipeLess = true;
        } else if (queueMisses && !cached) {
            lateItem = true;
        } else {
            NoteItemFallback(ItemFallback::NoRecipe);
            drainSite = "no_recipe";
        }
        if (!pipelined && !recipeLess && !lateItem && DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, drainSite);
    }
    std::uint64_t forgetAtCapture = 0;
    bool stagedPlain = false;
    if (cached) {
        require(keepVariant != nullptr && keepVariant->shader == registeredShader, "dispatch cache belongs to another registered shader");
        if (profile) captureMs.fetch_add(phaseTiming.Elapsed(), std::memory_order_relaxed);
    } else if (!fromAhead) {
        shaderMemory = std::make_shared<ShaderMemory>(memory, &queryPendingWrite, &observePendingWrite, hookWaitCounter(), &QueryPendingSpan);

        static const bool dumpShaders = std::getenv("APS5_DUMP_SHADERS") != nullptr;
        try {
            const BackgroundWaitScope backgroundWait;
            const bool deferPreparation = AsyncDrawCompile();
            const bool pauseBuild = !resolving && !deferPreparation && PipelineBuildClockPause::Enabled();
            auto invocation = InvocationFor(snapshot, codeOffset, request, deferPreparation, &linking, pauseBuild);
            timing.Mark("prepared_invocation");

            const auto waitedBefore = traceCapSync() ? Graphics::Recorder::ThreadWaitedMs() : 0.0;
            forgetAtCapture = GuestMemory::ForgetSerial();
            capture = [&] {
                const SampledReadScope sampling(evidenceReads);
                return CaptureInvocation(*shaderMemory, snapshot, codeOffset, request, invocation, &linking, pauseBuild);
            }();
            captured = shaderMemory->Regions();
            request.context.memory = captured;
            if (traceCapSync()) traceCapture("dispatch-capture", address, submission.queue, captured, Graphics::Recorder::ThreadWaitedMs() - waitedBefore);
            if (profile) captureMs.fetch_add(phaseTiming.Elapsed(), std::memory_order_relaxed);
            phaseTiming.Phase(PhaseCapture);
            if (dumpShaders) static_cast<void>(dumpRequest(address, request));
            const auto started = std::chrono::steady_clock::now();


            timing.Mark("capture_resources");
            const auto materialize = [&] {
                if (pauseBuild) {
                    if (auto memoized = invocation.MaterializeIfMemoized(*capture)) return memoized;
                }
                const PipelineBuildClockPause pause(pauseBuild);
                return MaterializeInBackground(invocation, capture, request.context.memory, address);
            };
            compiledResult = materialize();
            if ((compiledResult->groupMultiplier > 1u || compiledResult->windowSelects) && !localDevice->ComputePipelineReady(*compiledResult)) {
                stagedPlain = StartStagedBuild(localDevice, compiledResult, address, resolving);
                if (!Graphics::RecordComputePipelineInput(invocation.Request(), request.context.memory, *compiledResult, capture.get())) noDispatchCache = true;
                request.target.windowSelects = false;
                request.target.splitWaveGroups = false;
                request.context.memory = memory;
                invocation = InvocationFor(snapshot, codeOffset, request, deferPreparation, &linking, pauseBuild);
                shaderMemory = std::make_shared<ShaderMemory>(memory, &queryPendingWrite, &observePendingWrite, hookWaitCounter(), &QueryPendingSpan);
                capture = [&] {
                    const SampledReadScope sampling(evidenceReads);
                    return CaptureInvocation(*shaderMemory, snapshot, codeOffset, request, invocation, &linking, pauseBuild);
                }();
                captured = shaderMemory->Regions();
                request.context.memory = captured;
                compiledResult = materialize();
            }
            timing.Mark("materialize");
            static const bool traceTwins = std::getenv("APS5_TRACE_OFFSET_TWINS") != nullptr;
            if (traceTwins) {
                static OffsetTwinTable twins;
                if (const auto line = twins.Note(address, request.shader.code)) std::fprintf(stderr, "%s\n", line->c_str());
            }
            if (AsyncDrawCompile()) NoteDispatchRecorded(address);
            if (profile && compiledResult->cacheHit) cacheHits.fetch_add(1, std::memory_order_relaxed);
            const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            static std::atomic<double> totalMs{0};
            if (profile) {
                const auto total = totalMs.fetch_add(elapsed, std::memory_order_relaxed) + elapsed;
                if (elapsed > 200) AgcDriver::ProfilePrint_nid_no_patch("[gpu] compute shader 0x%llx recompile took %.0f ms (%zu SPIR-V words, %zu captured regions, total %.1f s)\n", static_cast<unsigned long long>(address), elapsed, compiledResult->spirv.size(), captured.size(), total / 1000);
            }
            if (const auto limit = MaxComputeSpirvWords(); limit != 0 && compiledResult->spirv.size() > limit)
                throw std::runtime_error(std::to_string(compiledResult->spirv.size()) + " SPIR-V words, above APS5_MAX_COMPUTE_SPIRV_WORDS (" + std::to_string(limit) + ")");
            if (!Graphics::RecordComputePipelineInput(invocation.Request(), request.context.memory, *compiledResult, capture.get())) noDispatchCache = true;
        } catch (const DrawCompilePending&) {
            if (!resolving) NoteDispatchDropped(address);
            return;
        } catch (const std::exception& error) {
            if (!request.context.liftedOffsets.empty()) {
                refuseOffsetLift(registeredShader, codeOffset, address, error);
                if (resolving) throw;
                const OffsetLiftLiteralRetry literalRetry;
                dispatch(queue, packet, submission, indirectArguments);
                return;
            }
            if (resolving) throw;
            if (lateItem && pendingAtStart) {
                DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, "item_refused");
                const RecaptureScope recapture;
                dispatch(queue, packet, submission, indirectArguments);
                return;
            }
            std::string dump;
            if (dumpShaders) {
                const auto regions = shaderMemory->Regions();
                auto failed = request;
                failed.context.memory = regions;
                dump = dumpRequest(address, failed, "_failed");
            }

            std::string reason = error.what();
            if (SkipRefusedDispatches()) {
                ReportRefusedDispatch(address, reason);
                return;
            }
            char where[96];
            if (dump.empty()) std::snprintf(where, sizeof(where), "compute shader 0x%llx: ", static_cast<unsigned long long>(address));
            else std::snprintf(where, sizeof(where), "compute shader 0x%llx (%s): ", static_cast<unsigned long long>(address), dump.c_str());
            throw std::runtime_error(where + reason);
        }
        if (profile) recompileMs.fetch_add(phaseTiming.Elapsed(), std::memory_order_relaxed);
        phaseTiming.Phase(PhaseRecompile);
        if (!resolving) insertDispatch(address, key, noDispatchCache || stagedPlain || !CacheableResult(*compiledResult), profile, registeredShader, forgetAtCapture, memory, shaderMemory, captured, capture, compiledResult, missedEntry, missedDiffering, attachVariant, phaseTiming, linking, relocating ? identity : 0, userData);
        if (linking != nullptr) linking->AppendRegions(captured);
    }
    const auto* registeredViews = capture != nullptr ? &capture->snapshot.registeredImages : keepVariant != nullptr && keepVariant->registeredViews != nullptr ? keepVariant->registeredViews.get() : nullptr;
    const auto* captureLinking = linking != nullptr ? linking.get() : keepVariant != nullptr ? keepVariant->linking.get() : nullptr;
    if (resolving) {
        snapshot.prepared->dispatched.store(true, std::memory_order_relaxed);
        auto& parked = resolvedAhead()[currentPacketOffset()];
        parked = ResolvedDispatch{};
        parked.address = address;
        parked.key = key;
        parked.identity = relocating ? identity : 0;
        parked.userData = userData;
        parked.indirectArguments = indirectArguments;
        parked.forgetAtCapture = forgetAtCapture;
        std::copy_n(packet.begin(), std::min(packet.size(), parked.packet.size()), parked.packet.begin());
        parked.registeredShader = registeredShader;
        parked.compiledResult = compiledResult;
        parked.keepVariant = keepVariant;
        parked.attachVariant = attachVariant;
        parked.missedEntry = missedEntry;
        parked.shaderMemory = shaderMemory;
        parked.linking = linking;
        parked.captured = std::move(captured);
        parked.liveWords = std::move(liveWords);
        parked.capture = capture;
        parked.dataHit = dataHit;
        parked.cached = cached;
        parked.validated = validated;
        parked.missedDiffering = missedDiffering;
        parked.noDispatchCache = noDispatchCache || stagedPlain || (compiledResult != nullptr && !CacheableResult(*compiledResult));
        parked.resolvedAt = std::chrono::steady_clock::now();
        bool reserved = false;
        try {
            reserved = compiledResult != nullptr && (indirectArguments == 0 || compiledResult->spirv.size() < ColdIndirectCheckWords()) && localDevice->ComputePipelineAhead(*compiledResult) == VulkanDevice::PipelineAhead::Start;
            if (reserved && !TrySubmitComputePrebuild([localDevice, compiledResult, address] {
                    try { localDevice->PrebuildComputePipeline(*compiledResult, address); } catch (...) {}
                })) {
                localDevice->ReleaseComputePipelineAhead(*compiledResult);
                reserved = false;
            }
        } catch (...) {
            resolvedAhead().erase(currentPacketOffset());
            if (reserved) localDevice->AbandonComputePipelineAhead(*compiledResult);
            throw;
        }
        ++groupStats.resolved;
        if (cached) ++groupStats.resolvedHits;
        return;
    }
    if (verifyDataHits() && dataHit) verifyDataHit(snapshot, codeOffset, request, memory, address, *keepVariant, liveWords, *compiledResult);
    if (indirectArguments != 0 && compiledResult != nullptr && localDevice != nullptr && !localDevice->HasReadyComputePipeline(*compiledResult) && compiledResult->spirv.size() >= ColdIndirectCheckWords()) {
        if (recordQueuedLabelsAfterCapture(submission.queue, captured)) {
            dispatch(queue, packet, submission, indirectArguments);
            return;
        }
        recordQueuedLabelsBeforeRead(submission.queue);
        std::array<std::uint32_t, 3> counts{};
        if (localDevice->CheckColdIndirectArguments(indirectArguments, counts) == VulkanDevice::ColdIndirectResult::Empty) {
            noteColdIndirectSkip(address, compiledResult->spirv.size(), indirectArguments, counts);
            prebuildSkippedPipeline(localDevice, compiledResult, address);
            auto& resolved = resolvedAhead();
            resolved.erase(currentPacketOffset());
            if (resolved.empty()) gateOpened() = true;
            return;
        }
    }
    if (AsyncDrawCompile() && compiledResult != nullptr && localDevice != nullptr && compiledResult->spirv.size() >= AsyncComputePipelineWords()) {
        const auto ahead = localDevice->ComputePipelineAhead(*compiledResult);
        if (ahead == VulkanDevice::PipelineAhead::Start) {
            try {
                SubmitComputePrebuild([localDevice, compiledResult, address] {
                    try { localDevice->PrebuildComputePipeline(*compiledResult, address); } catch (...) {}
                });
            } catch (...) {
                localDevice->AbandonComputePipelineAhead(*compiledResult);
                throw;
            }
        }
        if ((ahead == VulkanDevice::PipelineAhead::Start || ahead == VulkanDevice::PipelineAhead::Building) && !AwaitPipelineAhead(*localDevice, *compiledResult)) {
            skippedWrites().Note(address, LocatedDispatchWriteRanges(*compiledResult), frameSerial.load(std::memory_order_relaxed));
            NotePipelineSkip(address, compiledResult->spirv.size());
            return;
        }
        NotePipelineReady(address);
    }

    if (recordQueuedLabelsAfterCapture(submission.queue, captured)) {
        dispatch(queue, packet, submission, indirectArguments);
        return;
    }
    phaseTiming.Phase(PhaseQueuedLabels);
    const auto& compiled = *compiledResult;
    std::vector<Graphics::GuestMemorySnapshot> snapshots;
    snapshots.reserve(captured.size());
    for (const auto& region : captured) snapshots.push_back({region.guestAddress, region.bytes});
    std::array<std::uint32_t, 3> groups{packet[1], packet[2], packet[3]};
    if (indirectArguments == 0 && (packet[4] & 0x20u) != 0) {

        for (std::uint32_t axis = 0; axis < 3; ++axis) {
            const auto threads = std::max(readRegister(queue.shader, 0x207 + axis) & 0xffffu, 1u);
            groups[axis] = ThreadDimensionGroups(groups[axis], threads);
        }
    }
    const auto borderColorTable = Graphics::BorderColorTableBase(queue.userConfig, Graphics::ComputeBorderColorBase);
    const std::uint64_t dispatchThreads = indirectArguments != 0 ? 0 : std::uint64_t{groups[0]} * groups[1] * groups[2] * compute.numThreads[0] * compute.numThreads[1] * compute.numThreads[2];
    std::optional<ShaderRecompiler::ImageOverwriteDispatch> overwriteDispatch;
    if (indirectArguments == 0 && readUserData(queue.shader, computeStartX) == 0 && readUserData(queue.shader, computeStartY) == 0 && readUserData(queue.shader, computeStartZ) == 0) {
        overwriteDispatch.emplace();
        overwriteDispatch->groups = groups;
        overwriteDispatch->partialThreads = compute.partialThreads;
        for (std::size_t index = 0; index < userData.size() && index < overwriteDispatch->userData.size(); ++index) overwriteDispatch->userData[index] = userData[index];
        overwriteDispatch->userCount = static_cast<std::uint32_t>(std::min<std::size_t>(userData.size(), overwriteDispatch->userData.size()));
    }
    const Graphics::OverwriteDispatchScope overwriteScope(overwriteDispatch ? &*overwriteDispatch : nullptr);
    static const bool traceIo = std::getenv("APS5_TRACE_DISPATCH_IO") != nullptr;
    if (traceIo) {

        std::string words;
        if (std::getenv("APS5_TRACE_DISPATCH_IO")[0] == '2') {
            for (const auto word : userData) {
                char text[12];
                std::snprintf(text, sizeof(text), " %08x", word);
                words += text;
            }
        }
        std::fprintf(stderr, "[dispatch-io] queue=0x%x submission=%llu shader 0x%llx%s\n", submission.queue, static_cast<unsigned long long>(submission.serial), static_cast<unsigned long long>(address), words.c_str());
    }

    const auto rethrow = [&](const std::exception& error) {
        if (fromAhead) {
            ++groupStats.deviceRejects;
            dispatch(queue, packet, submission, indirectArguments);
            return true;
        }
        char where[64];
        std::snprintf(where, sizeof(where), "compute shader 0x%llx: ", static_cast<unsigned long long>(address));
        throw std::runtime_error(where + std::string(error.what()) + describeIndirectSource());
    };
    phaseTiming.Phase(PhaseSnapshots);

    bool plain = false;
    if (pipelined || lateItem || recipeLess) {
        plain = compiledResult != nullptr && !htileClearCompletion.has_value() && htileMask.bytes == 0u;
        if (plain && !partialLastGroup && MatchSgprPatternFill(packet, std::span(snapshot.code).subspan(codeOffset), userData, compute)) plain = false;
        if (plain && !partialLastGroup) {
            if (const auto clear = Graphics::MatchStorageImageClear(std::span(snapshot.code).subspan(codeOffset), userData, compute, groups)) {
                const auto clearAddress = Graphics::StorageImageClearAddress(*clear);
                if (clearAddress != 0 && Graphics::DepthSurfaceAt(clearAddress)) plain = false;
            }
        }
    }
    if (pipelined && !plain) {
        pipelined = false;
        itemWrites.clear();
        itemNotPlain.fetch_add(1, std::memory_order_relaxed);
        if (DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, "not_plain");
    }
    if (lateItem || recipeLess) {
        bool queued = plain;
        drainSite = "item_not_plain";
        if (queued && lateItem) {
            queued = std::all_of(captured.begin(), captured.end(), [](const auto& region) { return DrawPipeline::Queue0().LeavesBytes(region.guestAddress, region.bytes); });
            if (!queued) NoteItemFallback(ItemFallback::Reads);
            if (!queued) drainSite = "item_reads_queued";
        } else if (!plain) {
            NoteItemFallback(lateItem ? ItemFallback::Miss : ItemFallback::NoRecipe);
        }
        if (queued) {
            bool bounded = false;
            itemWrites = DispatchWriteRanges(*compiledResult, bounded);
            pipelined = bounded;
            if (!bounded) NoteItemFallback(ItemFallback::Writes);
            drainSite = "item_writes_unbounded";
        }
        if (pipelined) {
            if (!htileFill.Noted()) (lateItem ? itemMisses : itemRecipeLess).fetch_add(1, std::memory_order_relaxed);
        } else if (DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, drainSite);
    }
    if (pipelined && htileFill.Noted()) {
        pipelined = false;
        itemWrites.clear();
        if (DrawPipeline::Queue0().Busy()) DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Packet, 0x15, "htile_fill");
    }
    if (pipelined) {
        runCaptureCheckHook();
        if (capturedMemoryChanged(captured, {}, captureLinking, compareRequired())) {
            const RecaptureScope recapture;
            dispatch(queue, packet, submission, indirectArguments);
            return;
        }
        const auto recipe = keepVariant != nullptr ? keepVariant->recipe.load(std::memory_order_acquire) : nullptr;
        const auto attach = stampValidate() ? nullptr : keepVariant != nullptr ? keepVariant : attachVariant;
        const std::uint64_t prepareThreads = lateItem || recipeLess ? dispatchThreads : 0;
        const auto epoch = DrawPipeline::EpochToken().load(std::memory_order_relaxed);
        const auto queueId = submission.queue;
        bool unorderedDispatch = false;
        const auto dispatchOrderQueue = Graphics::Recorder::TakeDispatchOrder(unorderedDispatch);
        try {
            if (localDevice->ComputePipelineAhead(*compiledResult) == VulkanDevice::PipelineAhead::Start) {
                bool submitted = false;
                try {
                    submitted = TrySubmitComputePrebuild([localDevice, compiledResult, address] {
                        try { localDevice->PrebuildComputePipeline(*compiledResult, address); } catch (const std::exception&) {}
                    });
                } catch (const std::bad_alloc&) {
                }
                if (!submitted) localDevice->ReleaseComputePipelineAhead(*compiledResult);
            }
        } catch (const std::bad_alloc&) {
        }
        const auto packetOpcode = GuestMemory::CurrentPacket().opcode;
        itemCommits.fetch_add(1, std::memory_order_relaxed);
        DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::Dispatch, [this, localDevice = std::move(localDevice), result = compiledResult, capture, registeredViews, borderColorTable, snapshots = std::move(snapshots), liveWords = std::move(liveWords), groups, address, queueId, packetOpcode, dispatchOrderQueue, unorderedDispatch, recipe, keepVariant, attach, prepareThreads, dataHit, epoch, htileClearCompletion, htileMask, shaderMemory, registeredShader] {
            DrawPipeline::FollowEpoch(epoch);
            GuestMemory::SetCurrentPacket(packetOpcode, queueId);
            if (const auto hook = dispatchItemHook.load(std::memory_order_acquire)) hook(snapshots);
            const auto& compiledCommit = *result;
            const bool noteWrites = writeEvidenceEnabled() || traceCapSync();
            try {
                std::shared_ptr<RecipeHit> recipeHit = htileClearCompletion.has_value() ? nullptr : localDevice->PrepareRecipe(recipe, false);
                std::shared_ptr<const Recipe> builtRecipe;
                bool writersNoted = false;
                for (;;) {
                    std::shared_ptr<PreparedDispatch> prepared;
                    if (recipeHit == nullptr || VulkanDevice::VerifyRecipes() || htileClearCompletion.has_value()) prepared = localDevice->PrepareDispatch(compiledCommit, snapshots, prepareThreads, address, htileClearCompletion, registeredViews, borderColorTable);
                    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Dispatch);
                    std::lock_guard gpuLock(GuestMemory::GpuMutex());
                    recordLabelsForPacket(localDevice.get(), queueId);
                    if (noteWrites && writerKeyedEvidence() && !writersNoted) {
                        noteWrittenBuffers(address, queueId, compiledCommit);
                        writersNoted = true;
                    }
                    struct OrderScope {
                        bool active;
                        ~OrderScope() {
                            if (active) Graphics::Recorder::SetDispatchOrder(0, false);
                        }
                    } orderScope{dispatchOrderQueue != 0};
                    if (dispatchOrderQueue != 0) Graphics::Recorder::SetDispatchOrder(dispatchOrderQueue, unorderedDispatch);
                    if (recipeHit != nullptr) {
                        VulkanDevice::IndirectOutcome outcome{0, 0};
                        const auto recipeResult = localDevice->DispatchRecipe(compiledCommit, groups[0], groups[1], groups[2], 0, address, recipeHit, outcome, VulkanDevice::VerifyRecipes() ? prepared : nullptr, dataHit);
                        if (recipeResult == RecipeOutcome::Rebuild) {
                            recipeHit = nullptr;
                            VulkanDevice::NoteRecipe(VulkanDevice::RecipeEvent::Restart, false);
                            itemRebuilds.fetch_add(1, std::memory_order_relaxed);
                            continue;
                        }
                    } else {
                        localDevice->Dispatch(compiledCommit, groups[0], groups[1], groups[2], snapshots, address, std::move(prepared), htileClearCompletion.has_value() || attach == nullptr ? nullptr : &builtRecipe, htileClearCompletion, registeredViews, borderColorTable);
                    }
                    if (htileMask.bytes != 0u) localDevice->NoteHtileMask(htileMask);
                    submitIfGpuIdle(*localDevice, true);
                    break;
                }
                if (noteWrites && !writerKeyedEvidence()) noteWrittenBuffers(address, queueId, compiledCommit);
                if (builtRecipe != nullptr) {
                    if (dataHit) {
                        auto own = std::make_shared<Recipe>(*builtRecipe);
                        own->dataWordsHash = Graphics::ShaderResources::DataWordsHash({ShaderRecompiler::ShaderStage::Compute, keepVariant->compiled.get(), 0});
                        builtRecipe = std::move(own);
                    }
                    attach->recipe.store(std::move(builtRecipe), std::memory_order_release);
                    VulkanDevice::NoteRecipe(VulkanDevice::RecipeEvent::Attach, false);
                }
            } catch (const std::exception& error) {
                char where[64];
                std::snprintf(where, sizeof(where), "compute shader 0x%llx: ", static_cast<unsigned long long>(address));
                throw std::runtime_error(where + std::string(error.what()));
            }
        }, std::move(itemWrites));
        if (dispatchThreads != 0) ForgetSkippedWrites(address, *compiledResult);
        htileFill.Commit();
        ReportDispatchItems(profile);
        return;
    }

    std::shared_ptr<RecipeHit> recipeHit;
    if (cached && keepVariant != nullptr && !stampValidate()) {
        recipeHit = htileClearCompletion.has_value() ? nullptr : localDevice->PrepareRecipe(keepVariant->recipe.load(std::memory_order_acquire), indirectArguments != 0);
        phaseTiming.Phase(PhaseRecipePrecheck);
    }

    std::shared_ptr<const Recipe> builtRecipe;
    auto* const attachTo = stampValidate() ? nullptr : keepVariant != nullptr ? keepVariant.get() : attachVariant.get();
    bool writersNoted = false;
    const bool noteWrites = writeEvidenceEnabled() || traceCapSync();
    const auto keysFill = indirectArguments == 0 && !partialLastGroup ? MatchSgprPatternFill(packet, std::span(snapshot.code).subspan(codeOffset), userData, compute) : std::nullopt;
    const auto filledKeys = keysFill ? KeysFillMemo(keysFill->pattern, false, true) : std::nullopt;
    if (keysFill) {
        Graphics::RetireMultisampleColorTargetsOnFmaskWrite(keysFill->base, keysFill->bytes);
        Graphics::ClaimMultisampleColorTargetsUnderFill(keysFill->base, keysFill->bytes);
    }

    std::optional<Graphics::DepthPlaneClear> depthPlaneClear;
    if (indirectArguments == 0 && !partialLastGroup) {
        if (const auto clear = Graphics::MatchStorageImageClear(std::span(snapshot.code).subspan(codeOffset), userData, compute, groups)) {
            const auto clearAddress = Graphics::StorageImageClearAddress(*clear);
            if (clearAddress != 0 && Graphics::DepthSurfaceAt(clearAddress)) {
                GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Dispatch);
                std::lock_guard clearLock(GuestMemory::GpuMutex());
                recordLabelsForPacket(localDevice.get(), submission.queue);
                depthPlaneClear.emplace(*clear);
            }
        }
    }
    bool captureChecked = fromAhead;

    for (;;) {

        std::shared_ptr<PreparedDispatch> prepared;
        if (recipeHit == nullptr || VulkanDevice::VerifyRecipes()) {
            try {
                prepared = localDevice->PrepareDispatch(compiled, snapshots, dispatchThreads, address, htileClearCompletion, registeredViews, borderColorTable);
            } catch (const std::exception& error) {
                if (rethrow(error)) return;
            }
            if (profile) {
                const auto now = std::chrono::steady_clock::now();
                const auto prepareMs = std::chrono::duration<double, std::milli>(now - phaseLap).count();
                phaseLap = now;
                double parts = 0;
                if (prepared != nullptr) {
                    const auto phases = VulkanDevice::PreparePhaseMs(*prepared);
                    phaseMs[PhasePrepareKey] += phases[0];
                    phaseMs[PhasePrepareFind] += phases[1];
                    phaseMs[PhasePreparePrecollect] += phases[2];
                    phaseMs[PhasePreparePresync] += phases[3];
                    phaseMs[PhasePrepareStageA] += phases[4];
                    for (const auto part : phases) parts += part;
                }
                phaseMs[PhasePrepareOther] += std::max(0.0, prepareMs - parts);
            }
        }
        GuestMemory::TagGpuLockSite(indirectArguments != 0 ? GuestMemory::GpuLockSite::Indirect : GuestMemory::GpuLockSite::Dispatch);
        std::unique_lock gpuLock(GuestMemory::GpuMutex());
        phaseTiming.Phase(PhaseLockWait);
        if (!captureChecked) {
            captureChecked = true;
            runCaptureCheckHook();
            if (capturedMemoryChanged(captured, snapshots, captureLinking, compareRequired())) {
                gpuLock.unlock();
                const RecaptureScope recapture;
                dispatch(queue, packet, submission, indirectArguments);
                return;
            }
        }

        recordLabelsForPacket(localDevice.get(), submission.queue);
        phaseTiming.Phase(PhaseLabels);
        if (noteWrites && writerKeyedEvidence() && !writersNoted) {
            noteWrittenBuffers(address, submission.queue, compiled);
            writersNoted = true;
        }
        phaseTiming.Phase(PhaseNoteWriters);
        auto* const keysRecorder = filledKeys ? Graphics::Recorder::Active() : nullptr;
        const auto keysNoteBefore = keysRecorder != nullptr ? keysRecorder->LastWriteNote(keysFill->base, keysFill->bytes) : 0;
        try {
            if (recipeHit != nullptr) {
                VulkanDevice::IndirectOutcome outcome{0, 0};
                const auto result = localDevice->DispatchRecipe(compiled, groups[0], groups[1], groups[2], indirectArguments, address, recipeHit, outcome, VulkanDevice::VerifyRecipes() ? prepared : nullptr, dataHit, threadGroup);
                if (result == RecipeOutcome::Rebuild) {

                    recipeHit = nullptr;
                    VulkanDevice::NoteRecipe(VulkanDevice::RecipeEvent::Restart, indirectArguments != 0);
                    continue;
                }
                if (indirectArguments != 0) countIndirect(outcome.cpuReason, outcome.argumentReadMs);
            } else if (indirectArguments != 0) {
                const auto outcome = localDevice->DispatchIndirect(compiled, indirectArguments, snapshots, address, std::move(prepared), attachTo != nullptr ? &builtRecipe : nullptr, threadGroup, registeredViews, borderColorTable);
                countIndirect(outcome.cpuReason, outcome.argumentReadMs);
            } else {
                localDevice->Dispatch(compiled, groups[0], groups[1], groups[2], snapshots, address, std::move(prepared), htileClearCompletion.has_value() ? nullptr : (attachTo != nullptr ? &builtRecipe : nullptr), htileClearCompletion, registeredViews, borderColorTable);
            }
        } catch (const std::exception& error) {
            if (rethrow(error)) return;
        }
        if (keysRecorder != nullptr && keysRecorder == Graphics::Recorder::Active()) {
            const auto note = keysRecorder->LastWriteNote(keysFill->base, keysFill->bytes);
            if (note != 0 && note != keysNoteBefore) Graphics::NoteKeysFillOnGpu(keysFill->base, keysFill->bytes, *filledKeys);
        }
        if (htileMask.bytes != 0u) localDevice->NoteHtileMask(htileMask);
        if (builtRecipe != nullptr) {
            if (dataHit) {

                auto own = std::make_shared<Recipe>(*builtRecipe);
                own->dataWordsHash = Graphics::ShaderResources::DataWordsHash({ShaderRecompiler::ShaderStage::Compute, keepVariant->compiled.get(), 0});
                builtRecipe = std::move(own);
            }
            attachTo->recipe.store(std::move(builtRecipe), std::memory_order_release);
            VulkanDevice::NoteRecipe(VulkanDevice::RecipeEvent::Attach, indirectArguments != 0);
        }
        break;
    }
    if (indirectArguments != 0 || dispatchThreads != 0) ForgetSkippedWrites(address, compiled);
    htileFill.Commit();
    phaseTiming.Phase(PhaseDevice);
    if (noteWrites && !writerKeyedEvidence()) noteWrittenBuffers(address, submission.queue, compiled);
    if (profile) deviceMs.fetch_add(phaseTiming.Elapsed(), std::memory_order_relaxed);
    phaseTiming.Phase(PhaseTail);
    if (profile) {
        auto& pending = pendingDispatchPhases();
        pending.outcome = DispatchOutcome::Real;
        pending.phases = true;
        pending.hit = cached;
        pending.validated = validated;
        pending.ms = phaseMs;
        pending.tailAt = phaseLap;
    }
    if (profile && dispatches.fetch_add(1, std::memory_order_relaxed) % 100 == 99) {
        std::uint64_t hits = 0;
        std::uint64_t evictions = 0;
        {
            std::lock_guard cacheLock(dispatchCacheMutex);
            hits = dispatchCacheHits;
            evictions = dispatchCacheEvictions;
        }
        AgcDriver::ProfilePrint_nid_no_patch( "[gpu] %llu dispatches (%llu dispatch cache hits, %llu evictions, %llu recompile cache hits): capture %.1f s, cache key %.1f s, recompile %.1f s, device %.1f s\n", static_cast<unsigned long long>(dispatches.load(std::memory_order_relaxed)), static_cast<unsigned long long>(hits), static_cast<unsigned long long>(evictions), static_cast<unsigned long long>(cacheHits.load(std::memory_order_relaxed)), captureMs.load(std::memory_order_relaxed) / 1000, keyMs.load(std::memory_order_relaxed) / 1000, recompileMs.load(std::memory_order_relaxed) / 1000, deviceMs.load(std::memory_order_relaxed) / 1000);
    }
}

}
