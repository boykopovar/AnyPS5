#include "prx/libSceAgcDriver/Graphics/include/StagedResidency.hpp"
#include "prx/libSceAgcDriver/Graphics/include/BarrierBatch.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/UnitShadow.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Mutex.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <mutex>
#include <optional>

namespace AgcDriver::Graphics {

enum class ShadowKind : std::uint8_t { Promoted, Shared };

struct ResidentShadow {
    struct CopyIn {
        std::uint64_t note = 0;
        std::uint64_t generation = 0;
        std::uint64_t aliasGeneration = 0;
        std::uint64_t forgetStamp = 0;
        std::uint64_t importSerial = 0;
        GuestTopology topology;
        bool published = false;
        bool current = false;
        std::mutex hostMutex;
        std::vector<std::byte> host;
    };
    struct CopyBack {
        std::shared_ptr<Buffer> snapshot;
        VkBuffer source = VK_NULL_HANDLE;
        std::uint64_t sourceBase = 0;
        VkDeviceAddress sourceAddress = 0;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> owed;
        std::weak_ptr<void> passEnd;
        std::optional<Context> context;
        std::vector<std::pair<std::uint64_t, std::uint64_t>> reach;
        std::uint64_t reachSerial = 0;
        bool counted = false;
        bool trapped = false;
        bool landing = false;
        std::uint64_t trapRelease = 0;
        std::uint64_t trapGeneration = 0;
    };
    ShadowKind kind = ShadowKind::Shared;
    VkDevice device = VK_NULL_HANDLE;
    std::uint64_t recorderId = 0;
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    std::shared_ptr<Buffer> buffer;
    bool boundInWindow = true;
    CopyIn in;
    CopyBack back;
};

namespace {

using Range = std::pair<std::uint64_t, std::uint64_t>;

struct SharedBuffer {
    std::weak_ptr<Buffer> buffer;
    VkDevice device = VK_NULL_HANDLE;
    VkBufferUsageFlags usage = 0;
};

struct Registry {
    static constexpr std::size_t MaxEntries = 256;
    static constexpr std::uint64_t MaxBytes = std::uint64_t{256} << 20u;
    AgcDriver::Mutex mutex;
    std::map<Range, std::shared_ptr<ResidentShadow>> entries;
    std::vector<std::shared_ptr<ResidentShadow>> detached;
    std::map<Range, SharedBuffer> shared;
    std::vector<Range> aliasing;
    VkDevice promotedDevice = VK_NULL_HANDLE;
    std::map<Range, std::uint32_t> heat;
    std::uint64_t promoted = 0, bound = 0, skipped = 0, skippedBytes = 0, copied = 0, invalidated = 0, refusedAliased = 0;
    std::chrono::steady_clock::time_point reported = std::chrono::steady_clock::now();
};

Registry& Shadows() {
    static auto* registry = new Registry;
    return *registry;
}

constexpr std::size_t PromotedLimit = 32;
constexpr std::uint32_t PromoteAfter = 8;
constexpr std::uint32_t PromotedRefused = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint64_t PromotedMinBytes = StagedResidency::MinBytes;
constexpr std::uint64_t PromotedMaxBytes = std::uint64_t{16} << 20;
constexpr std::uint64_t PromotedBudgetBytes = std::uint64_t{256} << 20;
ResidentCopyHook residentCopyHook = nullptr;

std::atomic<std::uint64_t> passShadowsJoined{0};
std::atomic<std::uint64_t> passShadowsDeferred{0};
std::atomic<std::uint64_t> passShadowsLanded{0};
std::atomic<std::uint64_t> passShadowsShared{0};
std::atomic<std::uint64_t> owedShadows{0};
std::atomic<std::size_t> entryCap{Registry::MaxEntries};
std::array<std::atomic<std::uint64_t>, 6> landedBy{};
std::atomic<std::uint64_t> trappedShadows{0};
std::atomic<std::uint64_t> trapsLive{0};
std::atomic<std::uint64_t> lostShadows{0};
thread_local const std::vector<Range>* joinExemptKeys = nullptr;

bool promoted(const ResidentShadow& shadow) {
    return shadow.kind == ShadowKind::Promoted;
}

template <typename Visit>
void forEachPromoted(const Registry& registry, Visit&& visit) {
    for (const auto& [range, shadow] : registry.entries) {
        if (promoted(*shadow)) visit(*shadow);
    }
}

std::size_t promotedCount(const Registry& registry) {
    std::size_t count = 0;
    forEachPromoted(registry, [&](const ResidentShadow&) { ++count; });
    return count;
}

std::uint64_t promotedBytes(const Registry& registry) {
    std::uint64_t bytes = 0;
    forEachPromoted(registry, [&](const ResidentShadow& shadow) { bytes += shadow.end - shadow.begin; });
    return bytes;
}

std::uint64_t promotedHostBytes(Registry& registry) {
    std::uint64_t bytes = 0;
    for (const auto& [range, shadow] : registry.entries) {
        if (!promoted(*shadow)) continue;
        std::lock_guard host(shadow->in.hostMutex);
        bytes += shadow->in.host.size();
    }
    return bytes;
}

void erasePromoted(Registry& registry, const std::function<bool(const ResidentShadow&)>& test) {
    std::erase_if(registry.entries, [&](const auto& entry) { return promoted(*entry.second) && test(*entry.second); });
}

void reportPromoted(Registry& registry) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto now = std::chrono::steady_clock::now();
    if (now - registry.reported < std::chrono::seconds(10)) return;
    registry.reported = now;
    if (profile) std::fprintf(stderr, "[resident-ranges] (10 s) %zu resident (%.1f MiB device, %.1f MiB shadow), %llu promoted, %llu refused as aliased, %llu bound by builds, copy-ins %llu skipped (%.1f MiB) / %llu made, %llu invalidated by other stamps\n", promotedCount(registry), promotedBytes(registry) / 1048576.0, promotedHostBytes(registry) / 1048576.0, static_cast<unsigned long long>(registry.promoted), static_cast<unsigned long long>(registry.refusedAliased), static_cast<unsigned long long>(registry.bound), static_cast<unsigned long long>(registry.skipped), registry.skippedBytes / 1048576.0, static_cast<unsigned long long>(registry.copied), static_cast<unsigned long long>(registry.invalidated));
    registry.promoted = registry.refusedAliased = registry.bound = registry.skipped = registry.skippedBytes = registry.copied = registry.invalidated = 0;
    registry.heat.clear();
    erasePromoted(registry, [](const ResidentShadow& shadow) { return !shadow.boundInWindow; });
    for (const auto& [range, shadow] : registry.entries) {
        if (promoted(*shadow)) shadow->boundInWindow = false;
    }
}

std::shared_ptr<ResidentShadow> findPromoted(Registry& registry, std::uint64_t begin, std::uint64_t end, const Buffer* buffer) {
    const auto found = registry.entries.find({begin, end});
    if (found == registry.entries.end() || !promoted(*found->second) || found->second->buffer.get() != buffer) return nullptr;
    return found->second;
}

void dropCopyIn(ResidentShadow& shadow) {
    shadow.in.generation = 0;
    shadow.in.note = 0;
    std::lock_guard host(shadow.in.hostMutex);
    shadow.in.host.clear();
}

void detach(Registry& registry, const std::shared_ptr<ResidentShadow>& shadow) {
    std::erase_if(registry.detached, [](const auto& entry) { return !entry->back.counted && !entry->back.trapped; });
    if ((shadow->back.counted || shadow->back.trapped) && std::find(registry.detached.begin(), registry.detached.end(), shadow) == registry.detached.end()) registry.detached.push_back(shadow);
}

template <typename Visit>
void forEachTracked(const Registry& registry, Visit&& visit) {
    for (const auto& [range, shadow] : registry.entries) {
        if (!promoted(*shadow)) visit(shadow);
    }
    for (const auto& shadow : registry.detached) {
        const auto listed = registry.entries.find({shadow->begin, shadow->end});
        if (listed == registry.entries.end() || listed->second != shadow) visit(shadow);
    }
}

template <typename Test>
bool anyTracked(const Registry& registry, Test&& test) {
    bool found = false;
    forEachTracked(registry, [&](const std::shared_ptr<ResidentShadow>& shadow) { found = found || test(*shadow); });
    return found;
}

void uncount(ResidentShadow& shadow) {
    if (!shadow.back.counted) return;
    shadow.back.counted = false;
    owedShadows.fetch_sub(1, std::memory_order_acq_rel);
}

void releaseTrap(ResidentShadow& shadow) {
    if (!std::exchange(shadow.back.trapped, false)) return;
    trapsLive.fetch_sub(1, std::memory_order_acq_rel);
#ifdef _WIN32
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(static_cast<std::uintptr_t>(shadow.begin), static_cast<std::size_t>(shadow.end - shadow.begin));
#endif
}

void drop(ResidentShadow& shadow) {
    uncount(shadow);
    releaseTrap(shadow);
    shadow.back.owed.clear();
    lostShadows.fetch_add(1, std::memory_order_relaxed);
}

bool reachOverlaps(const ResidentShadow& shadow, std::uint64_t address, std::uint64_t end) {
    return std::any_of(shadow.back.reach.begin(), shadow.back.reach.end(), [&](const auto& range) { return range.first < end && address < range.second; });
}

bool joinExempt(const ResidentShadow& shadow) {
    const auto* keys = joinExemptKeys;
    return keys != nullptr && std::find(keys->begin(), keys->end(), Range{shadow.begin, shadow.end}) != keys->end();
}

void assignReach(ResidentShadow& shadow, const GuestTopology& topology) {
    shadow.back.reach.assign(1, {shadow.begin, shadow.end});
    for (const auto& view : topology.views) {
        if (view != Range{shadow.begin, shadow.end}) shadow.back.reach.push_back(view);
    }
    shadow.back.reachSerial = topology.serial;
}

void refreshReach() {
    const auto serial = GuestAliasSerial();
    if (serial == 0) return;
    std::vector<std::shared_ptr<ResidentShadow>> stale;
    auto& registry = Shadows();
    {
        std::lock_guard lock(registry.mutex);
        forEachTracked(registry, [&](const std::shared_ptr<ResidentShadow>& shadow) {
            if (shadow->back.counted && shadow->back.reachSerial != serial) stale.push_back(shadow);
        });
    }
    for (const auto& shadow : stale) {
        const auto topology = StagedRangeTopology(shadow->begin, shadow->end);
        std::lock_guard lock(registry.mutex);
        if (shadow->back.counted && shadow->back.reachSerial != serial) assignReach(*shadow, topology);
    }
}

std::vector<std::shared_ptr<ResidentShadow>> owedOver(std::uint64_t address, std::uint64_t end, bool honourExempt) {
    std::vector<std::shared_ptr<ResidentShadow>> found;
    if (owedShadows.load(std::memory_order_acquire) == 0) return found;
    refreshReach();
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    forEachTracked(registry, [&](const std::shared_ptr<ResidentShadow>& shadow) {
        if (shadow->back.counted && reachOverlaps(*shadow, address, end) && !(honourExempt && joinExempt(*shadow))) found.push_back(shadow);
    });
    return found;
}

void reportPassStaging() {
    static std::atomic<std::int64_t> reported{0};
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = reported.load();
    if (nowMs - last < 10000 || !reported.compare_exchange_strong(last, nowMs)) return;
    AgcDriver::ProfilePrint_nid_no_patch("[buffers] pass staging: %llu uses joined a resident shadow, %llu armed one, %llu copy-backs landed at a pass end, %llu builds bound a shared shadow\n", static_cast<unsigned long long>(passShadowsJoined.load()), static_cast<unsigned long long>(passShadowsDeferred.load()), static_cast<unsigned long long>(passShadowsLanded.load()), static_cast<unsigned long long>(passShadowsShared.load()));
    if (!RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging)) return;
    const auto landed = [](ResidentLand cause) { return static_cast<unsigned long long>(landedBy[static_cast<std::size_t>(cause)].load(std::memory_order_relaxed)); };
    AgcDriver::ProfilePrint_nid_no_patch("[buffers] resident staging: %llu shadows owed; copied back at a CPU access %llu, at a label %llu, for a use that could not join %llu, past the cap %llu, at an import retire %llu, for an unstaged use %llu; %llu kept owed behind a read trap, %llu dropped without copy-back\n", static_cast<unsigned long long>(owedShadows.load()), landed(ResidentLand::Access), landed(ResidentLand::Label), landed(ResidentLand::Refused), landed(ResidentLand::Evicted), landed(ResidentLand::Retired), landed(ResidentLand::Unstaged), static_cast<unsigned long long>(trappedShadows.load()), static_cast<unsigned long long>(lostShadows.load()));
}

void recordCopyBack(const Context& context, ResidentShadow& shadow, Recorder& recorder) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto owed = std::move(shadow.back.owed);
    shadow.back.owed.clear();
    shadow.back.passEnd.reset();
    if (owed.empty()) return;
    VkAccessFlags covered = 0;
    VkPipelineStageFlags coveredStages = 0;
    const auto commands = recorder.Commands(PassBreak::WriteBack, &covered, &coveredStages);
    const auto timing = recorder.BeginGpuTiming(Recorder::CommandClass::StagingOut);
    constexpr BarrierMask leading{VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_SHADER_READ_BIT};
    if (!Recorder::ElideCovered(Recorder::CommandClass::StagingOut, leading, covered, coveredStages)) {
        RecordMemoryBarrier(context, commands, leading.srcStage, leading.dstStage, leading.srcAccess, leading.dstAccess);
        Recorder::CountBarriers(Recorder::CommandClass::StagingOut);
    }
    std::uint64_t copiedBytes = 0;
    for (const auto& [from, to] : owed) {
        RecordChangedCopyBack(context, recorder, commands, {shadow.buffer, shadow.back.snapshot, shadow.back.source, shadow.back.sourceBase, shadow.back.sourceAddress, shadow.begin, shadow.end}, from, to);
        copiedBytes += to - from;
        AgcDriver::PerformanceTrace::Transferred(AgcDriver::TransferReason::StagingCopyBack, to - from);
        if (profile) CountStagedCopyBack(to - from);
    }
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    Recorder::CountBarriers(Recorder::CommandClass::StagingOut);
    for (const auto& [from, to] : owed) CopyBuffer(context, commands, shadow.buffer->Handle(), from - shadow.begin, shadow.back.snapshot->Handle(), from - shadow.begin, to - from);
    recorder.Keep(shadow.back.snapshot);
    if (Recorder::BarrierValidate()) recorder.NoteAccess(Recorder::CommandClass::StagingOut, Recorder::Access{{}, owed, {}, VK_PIPELINE_STAGE_TRANSFER_BIT});
    constexpr VkAccessFlags copiedAccess = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_HOST_READ_BIT;
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT, copiedAccess);
    Recorder::CountBarriers(Recorder::CommandClass::StagingOut);
    recorder.MarkCovered(copiedAccess);
    recorder.EndGpuTiming(timing, copiedBytes);
    passShadowsLanded.fetch_add(1, std::memory_order_relaxed);
    if (profile) reportPassStaging();
}

void addOwedRange(std::vector<Range>& ranges, std::uint64_t begin, std::uint64_t end) {
    ranges.emplace_back(begin, end);
    std::sort(ranges.begin(), ranges.end());
    std::size_t out = 0;
    for (std::size_t index = 0; index < ranges.size(); ++index) {
        const auto range = ranges[index];
        if (out != 0 && range.first <= ranges[out - 1].second) ranges[out - 1].second = std::max(ranges[out - 1].second, range.second);
        else ranges[out++] = range;
    }
    ranges.resize(out);
}

void releaseLandedTrap(ResidentShadow& shadow, std::uint64_t release) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    if (shadow.back.trapRelease != release || shadow.back.counted || shadow.back.landing) return;
    releaseTrap(shadow);
    std::erase_if(registry.detached, [](const auto& entry) { return !entry->back.counted && !entry->back.trapped; });
}

void releaseTrapAfterCopyBack(const std::shared_ptr<ResidentShadow>& shadow, Recorder& recorder) {
    std::uint64_t release = 0;
    {
        std::lock_guard lock(Shadows().mutex);
        if (!shadow->back.trapped || shadow->back.counted || shadow->back.landing) return;
        release = ++shadow->back.trapRelease;
    }
    const auto action = [shadow, release] { releaseLandedTrap(*shadow, release); };
    recorder.OnDiscard(action);
    recorder.OnComplete(action);
}

bool ownedElsewhere(const ResidentShadow& shadow, VkDevice device, const Recorder* recorder) {
    return (device != VK_NULL_HANDLE && shadow.device != device) || (recorder != nullptr && shadow.device != recorder->Device());
}

bool land(const std::shared_ptr<ResidentShadow>& shadow, Recorder& recorder, ResidentLand cause) {
    std::vector<Range> views;
    {
        std::lock_guard lock(Shadows().mutex);
        if (!shadow->back.counted || shadow->back.landing) return false;
        if (!shadow->back.context.has_value() || shadow->device != recorder.Device() || shadow->recorderId != recorder.Id()) {
            drop(*shadow);
            return false;
        }
        shadow->back.landing = true;
        for (const auto& view : shadow->back.reach) {
            if (view != Range{shadow->begin, shadow->end}) views.push_back(view);
        }
    }
    const auto owed = shadow->back.owed;
    const auto bytes = static_cast<std::size_t>(shadow->end - shadow->begin);
    static_cast<void>(GuestMemory::CollectWrites(shadow->begin, bytes));
    const bool unchanged = GuestMemory::UnchangedSince(shadow->begin, bytes, shadow->in.generation);
    try {
        recordCopyBack(*shadow->back.context, *shadow, recorder);
        if (!owed.empty()) {
            recorder.NotePendingWrites(owed);
            for (const auto& [from, to] : owed) GuestMemory::MarkWritten(from, static_cast<std::size_t>(to - from));
            if (!views.empty()) {
                recorder.NotePendingWrites(views);
                for (const auto& [from, to] : views) GuestMemory::MarkWritten(from, static_cast<std::size_t>(to - from));
            }
        }
    } catch (...) {
        std::lock_guard lock(Shadows().mutex);
        for (const auto& [from, to] : owed) addOwedRange(shadow->back.owed, from, to);
        shadow->back.landing = false;
        throw;
    }
    if (!owed.empty() && unchanged) {
        shadow->in.generation = GuestMemory::TrackerGeneration();
        shadow->in.forgetStamp = GuestMemory::ForgetStamp(shadow->begin, bytes);
        if (shadow->in.note != 0) shadow->in.note = NewestViewNote(recorder, shadow->in.topology.views);
        shadow->in.current = shadow->in.published;
    } else if (!owed.empty()) {
        shadow->in.published = false;
        shadow->in.current = false;
    }
    {
        std::lock_guard lock(Shadows().mutex);
        shadow->back.landing = false;
        uncount(*shadow);
    }
    releaseTrapAfterCopyBack(shadow, recorder);
    if (owed.empty()) return false;
    landedBy[static_cast<std::size_t>(cause)].fetch_add(1, std::memory_order_relaxed);
    return true;
}

bool landOver(std::uint64_t address, std::uint64_t end, ResidentLand cause, bool wait, VkDevice device) {
    if (owedShadows.load(std::memory_order_acquire) == 0 || Recorder::InCompletion()) return false;
    auto owed = owedOver(address, end, cause == ResidentLand::Access);
    if (owed.empty()) return false;
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Flush);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    auto* recorder = Recorder::Active();
    bool landed = false;
    std::vector<Range> landedRanges;
    for (const auto& shadow : owed) {
        if (ownedElsewhere(*shadow, device, recorder)) continue;
        if (wait) landedRanges.emplace_back(shadow->begin, shadow->end);
        if (recorder == nullptr) {
            std::lock_guard lock(Shadows().mutex);
            if (shadow->back.counted) drop(*shadow);
            continue;
        }
        if (land(shadow, *recorder, cause)) landed = true;
    }
    if (wait && recorder != nullptr && !landedRanges.empty()) {
        auto first = landedRanges.front().first;
        auto last = landedRanges.front().second;
        for (const auto& [begin, rangeEnd] : landedRanges) {
            first = std::min(first, begin);
            last = std::max(last, rangeEnd);
        }
        Recorder::CountSync(2);
        recorder->SyncThrough(first, static_cast<std::size_t>(last - first), true);
    }
    return landed;
}

std::pair<std::uint64_t, std::uint64_t> trapPages(std::uint64_t begin, std::uint64_t end) {
    constexpr std::uint64_t TrapPage = 4096;
    return {begin & ~(TrapPage - 1), (end + TrapPage - 1) & ~(TrapPage - 1)};
}

bool pagesOverlap(Range left, Range right) {
    const auto [leftFirst, leftLast] = trapPages(left.first, left.second);
    const auto [rightFirst, rightLast] = trapPages(right.first, right.second);
    return leftFirst < rightLast && rightFirst < leftLast;
}

std::optional<Range> aliasSpan(std::uint64_t base, std::uint64_t bytes) {
#ifdef _WIN32
    std::uintptr_t start = 0;
    std::uintptr_t stop = 0;
    if (!GuestArena::GuestArenaResidentSpan_nid_postfix(static_cast<std::uintptr_t>(base), static_cast<std::size_t>(bytes), &start, &stop)) return std::nullopt;
    return Range{std::min<std::uint64_t>(base, start), std::max<std::uint64_t>(base + bytes, stop)};
#else
    static_cast<void>(base);
    static_cast<void>(bytes);
    return std::nullopt;
#endif
}

void promotedOn(Registry& registry, VkDevice device) {
    if (registry.promotedDevice == device) return;
    erasePromoted(registry, [](const ResidentShadow&) { return true; });
    registry.heat.clear();
    registry.promotedDevice = device;
}

}

namespace StagedResidency {

bool Used(const Context& context, std::uint64_t begin, std::uint64_t end, bool count) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges)) return false;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    promotedOn(registry, context.device);
    if (count) reportPromoted(registry);
    const Range key{begin, end};
    if (const auto found = registry.entries.find(key); found != registry.entries.end() && promoted(*found->second)) return true;
    if (!count) {
        const auto found = registry.heat.find(key);
        return found != registry.heat.end() && found->second >= PromoteAfter && found->second != PromotedRefused;
    }
    auto& heat = registry.heat[key];
    if (heat < PromoteAfter) ++heat;
    return heat >= PromoteAfter && heat != PromotedRefused;
}

bool Holds(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges)) return false;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto shadow = findPromoted(registry, begin, end, buffer.get());
    if (shadow == nullptr) return false;
    shadow->boundInWindow = true;
    return true;
}

void Refuse(std::uint64_t begin, std::uint64_t end) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const Range key{begin, end};
    if (const auto found = registry.entries.find(key); found != registry.entries.end() && promoted(*found->second)) registry.entries.erase(found);
    registry.heat[key] = PromotedRefused;
}

std::shared_ptr<Buffer> PromotedShadow(const Context& context, std::uint64_t begin, std::uint64_t end, bool only) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges) || end - begin < PromotedMinBytes || end - begin > (only ? ResidentWrittenMax() : PromotedMaxBytes)) return nullptr;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    promotedOn(registry, context.device);
    reportPromoted(registry);
    const auto forget = GuestMemory::ForgetStamp(begin, static_cast<std::size_t>(end - begin));
    const Range key{begin, end};
    if (const auto found = registry.entries.find(key); found != registry.entries.end()) {
        if (!promoted(*found->second)) return nullptr;
        if (found->second->in.forgetStamp == forget) {
            ++registry.bound;
            found->second->boundInWindow = true;
            return found->second->buffer;
        }
        registry.entries.erase(found);
    }
    auto& heat = registry.heat[key];
    if (heat < PromoteAfter) ++heat;
    if (heat < PromoteAfter || (only && heat == PromotedRefused)) return nullptr;
    const auto refuse = [&]() -> std::shared_ptr<Buffer> {
        if (only) heat = PromotedRefused;
        return nullptr;
    };
    if (promotedCount(registry) >= PromotedLimit || promotedBytes(registry) + (end - begin) > PromotedBudgetBytes) return refuse();
    auto topology = StagedRangeTopology(begin, end);
    if (!SingleGuestView(topology, begin, end)) {
        ++registry.refusedAliased;
        return refuse();
    }
    auto buffer = StagingShadow(context, static_cast<std::size_t>(end - begin), StagingCopyUsage(context, true), !only);
    if (buffer == nullptr) return refuse();
    auto shadow = std::make_shared<ResidentShadow>();
    shadow->kind = ShadowKind::Promoted;
    shadow->device = context.device;
    shadow->begin = begin;
    shadow->end = end;
    shadow->buffer = buffer;
    shadow->in.forgetStamp = forget;
    shadow->in.topology = std::move(topology);
    registry.entries[key] = std::move(shadow);
    ++registry.promoted;
    ++registry.bound;
    return buffer;
}

bool CopyInCurrent(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, const Recorder& recorder, bool pendingWriter) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges)) return false;
    const auto bytes = static_cast<std::size_t>(end - begin);
    auto& registry = Shadows();
    std::shared_ptr<ResidentShadow> shadow;
    bool compareHost = false;
    {
        std::lock_guard lock(registry.mutex);
        reportPromoted(registry);
        shadow = findPromoted(registry, begin, end, buffer.get());
        if (shadow == nullptr) return false;
        if (shadow->in.forgetStamp != GuestMemory::ForgetStamp(begin, bytes)) return false;
        if (const auto topology = StagedRangeTopology(begin, end); topology.stamp != shadow->in.topology.stamp || !SingleGuestView(topology, begin, end)) {
            ++registry.invalidated;
            registry.entries.erase({begin, end});
            return false;
        }
        if (pendingWriter && (shadow->recorderId != recorder.Id() || recorder.NewestWriteNote(begin, bytes) != shadow->in.note)) {
            ++registry.invalidated;
            dropCopyIn(*shadow);
            return false;
        }
        if (shadow->in.generation != 0) {
            static_cast<void>(GuestMemory::CollectWrites(begin, bytes));
            if (!GuestMemory::UnchangedSince(begin, bytes, shadow->in.generation)) {
                ++registry.invalidated;
                shadow->in.generation = 0;
                shadow->in.note = 0;
                return false;
            }
            ++registry.skipped;
            registry.skippedBytes += bytes;
        }
        compareHost = shadow->in.generation == 0;
    }
    if (compareHost) {
        bool same = false;
        {
            std::lock_guard host(shadow->in.hostMutex);
            if (shadow->in.host.empty()) return false;
            same = shadow->in.host.size() == bytes && std::memcmp(shadow->in.host.data(), reinterpret_cast<const void*>(static_cast<std::uintptr_t>(begin)), bytes) == 0;
            if (!same) shadow->in.host.clear();
        }
        std::lock_guard lock(registry.mutex);
        if (!same) {
            ++registry.invalidated;
            shadow->in.note = 0;
            return false;
        }
        ++registry.skipped;
        registry.skippedBytes += bytes;
    }
    if (residentCopyHook != nullptr) residentCopyHook(begin, end, false);
    return true;
}

void NoteCopiedIn(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer) {
    std::shared_ptr<ResidentShadow> shadow;
    const auto bytes = static_cast<std::size_t>(end - begin);
    std::uint64_t generation = 0;
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        shadow = findPromoted(registry, begin, end, buffer.get());
        if (shadow != nullptr) {
            ++registry.copied;
            generation = GuestMemory::CollectWrites(begin, bytes);
            shadow->in.generation = generation;
        }
    }
    if (shadow != nullptr) {
        std::lock_guard host(shadow->in.hostMutex);
        if (generation != 0 || bytes > PromotedMaxBytes) {
            shadow->in.host.clear();
            shadow->in.host.shrink_to_fit();
        } else {
            const auto* guest = reinterpret_cast<const std::byte*>(static_cast<std::uintptr_t>(begin));
            shadow->in.host.assign(guest, guest + bytes);
        }
    }
    if (residentCopyHook != nullptr) residentCopyHook(begin, end, true);
}

void NoteStagedWrite(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, std::uint64_t generation) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto shadow = findPromoted(registry, begin, end, buffer.get());
    if (shadow == nullptr || shadow->in.generation == 0) return;
    if (!GuestMemory::UnchangedSinceCollected(begin, static_cast<std::size_t>(end - begin), shadow->in.generation)) {
        dropCopyIn(*shadow);
        ++registry.invalidated;
        return;
    }
    shadow->in.generation = std::max(shadow->in.generation, generation);
}

bool KeepsHostCopy(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer) {
    std::shared_ptr<ResidentShadow> shadow;
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        shadow = findPromoted(registry, begin, end, buffer.get());
        if (shadow == nullptr || shadow->in.generation != 0) return false;
    }
    std::lock_guard host(shadow->in.hostMutex);
    return !shadow->in.host.empty();
}

void NoteCopiedBack(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, std::uint64_t from, Buffer& readback) {
    std::shared_ptr<ResidentShadow> shadow;
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        shadow = findPromoted(registry, begin, end, buffer.get());
        if (shadow == nullptr) return;
    }
    std::lock_guard host(shadow->in.hostMutex);
    if (shadow->in.host.size() != end - begin) return;
    const auto bytes = readback.Bytes();
    std::memcpy(shadow->in.host.data() + (from - begin), bytes.data(), bytes.size());
}

bool ProbeDirectWrite(DirectWriteMark& mark) {
    std::shared_ptr<ResidentShadow> shadow;
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        shadow = findPromoted(registry, mark.begin, mark.end, mark.buffer);
        if (shadow == nullptr) return false;
        if (shadow->in.generation != 0) {
            mark.current = GuestMemory::UnchangedSince(mark.begin, static_cast<std::size_t>(mark.end - mark.begin), shadow->in.generation);
            return true;
        }
    }
    std::lock_guard host(shadow->in.hostMutex);
    mark.current = !shadow->in.host.empty();
    return true;
}

void SettleDirectWrites(std::span<const DirectWriteMark> marks, const Recorder& recorder) {
    if (marks.empty()) return;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    for (const auto& mark : marks) {
        const auto shadow = findPromoted(registry, mark.begin, mark.end, mark.buffer);
        if (shadow == nullptr) continue;
        const auto bytes = static_cast<std::size_t>(mark.end - mark.begin);
        if (!mark.current || (mark.marked != 0 && shadow->in.generation != 0 && !GuestMemory::UnchangedSinceCollected(mark.begin, bytes, shadow->in.generation))) {
            if (shadow->in.generation != 0) ++registry.invalidated;
            dropCopyIn(*shadow);
            continue;
        }
        if (shadow->in.generation != 0 && mark.marked != 0) shadow->in.generation = std::max(shadow->in.generation, mark.marked);
        shadow->in.note = recorder.NewestWriteNote(mark.begin, bytes);
        shadow->recorderId = recorder.Id();
    }
}

bool AnyOwed() {
    return owedShadows.load(std::memory_order_acquire) != 0;
}

void ClearShared(VkDevice device) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    forEachTracked(registry, [&](const std::shared_ptr<ResidentShadow>& shadow) {
        if (shadow->device != device) return;
        releaseTrap(*shadow);
        if (!shadow->back.counted) return;
        uncount(*shadow);
        lostShadows.fetch_add(1, std::memory_order_relaxed);
    });
    std::erase_if(registry.entries, [&](const auto& entry) { return !promoted(*entry.second) && entry.second->device == device; });
    std::erase_if(registry.detached, [&](const auto& entry) { return entry->device == device; });
    std::erase_if(registry.shared, [&](const auto& entry) { return entry.second.device == device; });
}

bool OwedOn(VkDevice device, VkBuffer buffer) {
    if (owedShadows.load(std::memory_order_acquire) == 0) return false;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    return anyTracked(registry, [&](const ResidentShadow& shadow) { return shadow.back.counted && shadow.device == device && shadow.back.source == buffer; });
}

void LandForRetire(VkDevice device, VkBuffer buffer, const std::function<bool(std::uint64_t, std::uint64_t)>& registered) {
    if (owedShadows.load(std::memory_order_acquire) == 0) return;
    std::vector<std::shared_ptr<ResidentShadow>> owed;
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        forEachTracked(registry, [&](const std::shared_ptr<ResidentShadow>& shadow) {
            if (shadow->back.counted && shadow->device == device && shadow->back.source == buffer) owed.push_back(shadow);
        });
    }
    auto* recorder = GuestMemory::GpuMutex().HeldByThisThread() && !Recorder::InCompletion() ? Recorder::Active() : nullptr;
    for (const auto& shadow : owed) {
        if (recorder != nullptr && registered(shadow->begin, shadow->end) && land(shadow, *recorder, ResidentLand::Retired)) continue;
        std::lock_guard lock(Shadows().mutex);
        if (shadow->back.counted) drop(*shadow);
    }
}

std::vector<ShadowBdaOverlay> BdaOverlays(const Context& context, std::uint64_t begin, std::uint64_t end, std::span<const Range> written, std::vector<Range>& keys) {
    std::vector<ShadowBdaOverlay> overlays;
    auto* recorder = Recorder::Active();
    if (recorder == nullptr || !context.bufferDeviceAddress || !RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging)) return overlays;
    auto owed = owedOver(begin, end, false);
    std::sort(owed.begin(), owed.end(), [](const auto& left, const auto& right) { return left->begin < right->begin; });
    std::uint64_t covered = 0;
    for (const auto& shadow : owed) {
        if (shadow->begin < begin || shadow->end > end || shadow->begin < covered) continue;
        if (shadow->device != context.device || shadow->recorderId != recorder->Id() || shadow->buffer == nullptr || !shadow->buffer->HasDeviceAddress() || shadow->back.sourceAddress == 0) continue;
        if (std::any_of(written.begin(), written.end(), [&](const auto& range) { return range.first < shadow->end && shadow->begin < range.second; })) continue;
        const auto bytes = static_cast<std::size_t>(shadow->end - shadow->begin);
        if (AnyShadowedOverlaps(shadow->begin, bytes) || StorageTexture::AnyPendingOverlaps(std::array<Range, 1>{{{shadow->begin, shadow->end}}})) continue;
        if (shadow->in.importSerial == 0 || HostImportSerial(context, shadow->begin, bytes, false) != shadow->in.importSerial) continue;
        static_cast<void>(GuestMemory::CollectWrites(shadow->begin, bytes));
        if (!GuestMemory::UnchangedSince(shadow->begin, bytes, shadow->in.generation)) continue;
        {
            std::lock_guard lock(Shadows().mutex);
            if (!shadow->back.counted || !shadow->in.published || shadow->back.reach.size() != 1 || shadow->back.reach.front() != Range{shadow->begin, shadow->end}) continue;
        }
        recorder->Keep(shadow->buffer);
        NoteReadOverViews(*recorder, StagedRangeTopology(shadow->begin, shadow->end), shadow->begin, shadow->end);
        overlays.push_back({shadow->begin, shadow->end, shadow->buffer->DeviceAddress(), shadow->back.sourceBase, shadow->back.sourceAddress, 0, nullptr, nullptr});
        keys.emplace_back(shadow->begin, shadow->end);
        covered = shadow->end;
    }
    return overlays;
}

std::shared_ptr<Buffer> SharedShadow(const Context& context, std::uint64_t begin, std::uint64_t end, VkBufferUsageFlags usage) {
    auto& registry = Shadows();
    const Range key{begin, end};
    const auto live = [&]() -> std::shared_ptr<Buffer> {
        const auto found = registry.shared.find(key);
        if (found == registry.shared.end() || found->second.device != context.device || found->second.usage != usage) return nullptr;
        return found->second.buffer.lock();
    };
    {
        std::lock_guard lock(registry.mutex);
        if (auto buffer = live()) {
            passShadowsShared.fetch_add(1, std::memory_order_relaxed);
            return buffer;
        }
    }
    auto made = StagingShadow(context, static_cast<std::size_t>(end - begin), usage);
    if (made == nullptr) return nullptr;
    std::lock_guard lock(registry.mutex);
    if (auto buffer = live()) {
        passShadowsShared.fetch_add(1, std::memory_order_relaxed);
        return buffer;
    }
    std::erase_if(registry.shared, [](const auto& entry) { return entry.second.buffer.expired(); });
    registry.shared[key] = SharedBuffer{made, context.device, usage};
    return made;
}

std::shared_ptr<ResidentShadow> Joinable(const Context& context, const Recorder& recorder, std::uint64_t begin, std::uint64_t end, const Buffer& buffer, VkBuffer copySource, std::uint64_t copySourceBase) {
    std::shared_ptr<ResidentShadow> shadow;
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        const auto found = registry.entries.find({begin, end});
        if (found == registry.entries.end() || promoted(*found->second)) return nullptr;
        shadow = found->second;
    }
    const auto bytes = static_cast<std::size_t>(end - begin);
    if (shadow->device != context.device || shadow->recorderId != recorder.Id() || shadow->buffer == nullptr || shadow->back.snapshot == nullptr || shadow->buffer->Handle() != buffer.Handle()) return nullptr;
    if (shadow->back.source != copySource || shadow->back.sourceBase != copySourceBase) return nullptr;
    if (!shadow->back.owed.empty() && shadow->back.passEnd.expired() && !shadow->back.counted) return nullptr;
    const auto topology = StagedRangeTopology(begin, end);
    if (!shadow->in.published || topology.listing != ViewListing::Listed || topology != shadow->in.topology) return nullptr;
    const auto newest = NewestViewNote(recorder, topology.views);
    const bool landed = newest == 0 && shadow->in.current && !shadow->back.counted && shadow->back.owed.empty() && SingleGuestView(topology, begin, end) && shadow->in.forgetStamp == GuestMemory::ForgetStamp(begin, bytes);
    if (!landed && (shadow->in.note == 0 && !shadow->back.counted)) return nullptr;
    if (!landed && newest != shadow->in.note && !(shadow->back.counted && newest == 0)) return nullptr;
    if (shadow->in.importSerial == 0 || HostImportSerial(context, begin, bytes, false) != shadow->in.importSerial) return nullptr;
    const auto acceptedGeneration = GuestMemory::TrackerGeneration();
    static_cast<void>(GuestMemory::CollectWrites(begin, bytes));
    if (!GuestMemory::UnchangedSince(begin, bytes, shadow->in.generation) || !OtherViewsUnchanged(topology, begin, end, shadow->in.aliasGeneration)) return nullptr;
    shadow->in.aliasGeneration = acceptedGeneration;
    return shadow;
}

std::uint64_t AliasGeneration(const ResidentShadow& shadow) {
    return shadow.in.aliasGeneration;
}

void CountJoined(std::size_t uses) {
    passShadowsJoined.fetch_add(uses, std::memory_order_relaxed);
}

void Forget(std::uint64_t begin, std::uint64_t end) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto found = registry.entries.find(Range{begin, end});
    if (found == registry.entries.end() || promoted(*found->second)) return;
    detach(registry, found->second);
    registry.entries.erase(found);
}

std::shared_ptr<ResidentShadow> Keep(const Context& context, Recorder& recorder, const StagedCopyBack& kept) {
    auto shadow = std::make_shared<ResidentShadow>();
    shadow->device = context.device;
    shadow->recorderId = recorder.Id();
    shadow->begin = kept.begin;
    shadow->end = kept.end;
    shadow->buffer = kept.buffer;
    shadow->back.snapshot = kept.snapshot;
    shadow->back.source = kept.copySource;
    shadow->back.sourceBase = kept.copySourceBase;
    shadow->back.sourceAddress = kept.copySourceAddress;
    std::vector<std::shared_ptr<ResidentShadow>> evicted;
    {
        auto& registry = Shadows();
        std::lock_guard lock(registry.mutex);
        auto& slot = registry.entries[{shadow->begin, shadow->end}];
        if (slot != nullptr && slot != shadow) {
            if (slot->back.counted) evicted.push_back(slot);
            detach(registry, slot);
        }
        slot = shadow;
        std::size_t shared = 0;
        std::uint64_t bytes = 0;
        for (const auto& [range, entry] : registry.entries) {
            if (promoted(*entry)) continue;
            ++shared;
            bytes += 2u * (range.second - range.first);
        }
        if (shared > std::min(Registry::MaxEntries, entryCap.load(std::memory_order_relaxed)) || bytes > Registry::MaxBytes) {
            for (auto entry = registry.entries.begin(); entry != registry.entries.end();) {
                if (entry->second == shadow || promoted(*entry->second)) {
                    ++entry;
                    continue;
                }
                if (entry->second->back.counted) evicted.push_back(entry->second);
                detach(registry, entry->second);
                entry = registry.entries.erase(entry);
            }
        }
    }
    for (const auto& entry : evicted) static_cast<void>(land(entry, recorder, ResidentLand::Evicted));
    passShadowsDeferred.fetch_add(1, std::memory_order_relaxed);
    return shadow;
}

void Owe(ResidentShadow& shadow, std::uint64_t from, std::uint64_t to) {
    addOwedRange(shadow.back.owed, from, to);
}

void SettleUse(Recorder& recorder, const Context& context, const std::shared_ptr<ResidentShadow>& shadow, bool resident) {
    if (resident && !shadow->back.owed.empty() && (shadow->in.topology.listing == ViewListing::Listed || StagedRangeTopology(shadow->begin, shadow->end).listing == ViewListing::Listed)) {
        const auto topology = StagedRangeTopology(shadow->begin, shadow->end);
        std::lock_guard lock(Shadows().mutex);
        shadow->back.context = context;
        assignReach(*shadow, topology);
        if (shadow->back.counted) return;
        shadow->back.counted = true;
        owedShadows.fetch_add(1, std::memory_order_acq_rel);
        return;
    }
    {
        std::lock_guard lock(Shadows().mutex);
        uncount(*shadow);
    }
    if (!shadow->back.passEnd.expired()) return;
    if (!recorder.RenderPassOpen()) {
        recordCopyBack(context, *shadow, recorder);
        releaseTrapAfterCopyBack(shadow, recorder);
        return;
    }
    const auto token = std::make_shared<int>(0);
    shadow->back.passEnd = token;
    recorder.AfterRenderPass([context, shadow, token](Recorder& after) {
        static_cast<void>(token);
        recordCopyBack(context, *shadow, after);
        releaseTrapAfterCopyBack(shadow, after);
    });
}

void NoteUse(ResidentShadow& shadow, const Context& context, const Recorder& recorder, std::span<const Range> writes, std::span<const Range> reach, std::optional<std::uint64_t> carriedAliasGeneration) {
    const auto bytes = static_cast<std::size_t>(shadow.end - shadow.begin);
    shadow.in.importSerial = HostImportSerial(context, shadow.begin, bytes, false);
    shadow.in.topology = StagedRangeTopology(shadow.begin, shadow.end);
    const bool published = shadow.in.topology.listing == ViewListing::Listed && !WritesOtherView(shadow.in.topology.views, shadow.begin, shadow.end, writes) && !WritesOtherView(shadow.in.topology.views, shadow.begin, shadow.end, reach);
    shadow.in.note = published ? NewestViewNote(recorder, shadow.in.topology.views) : 0;
    shadow.in.published = published;
    shadow.in.current = false;
    if (shadow.in.generation == 0) {
        shadow.in.generation = GuestMemory::CollectWrites(shadow.begin, bytes);
        shadow.in.aliasGeneration = carriedAliasGeneration.value_or(shadow.in.generation);
    } else {
        shadow.in.generation = GuestMemory::TrackerGeneration();
    }
}

bool LandOver(std::uint64_t begin, std::uint64_t end, ResidentLand cause, bool wait) {
    return landOver(begin, end, cause, wait, VK_NULL_HANDLE);
}

AliasFence::AliasFence(std::uint64_t base, std::uint64_t bytes) {
    if (!RuntimeSwitches::Set(RuntimeSwitch::ResidentStaging) && owedShadows.load(std::memory_order_acquire) == 0 && trapsLive.load(std::memory_order_acquire) == 0) return;
    const auto widened = aliasSpan(base, bytes);
    if (!widened.has_value()) return;
    span = *widened;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    if (anyTracked(registry, [&](const ResidentShadow& shadow) { return shadow.back.trapped && pagesOverlap({shadow.begin, shadow.end}, span); })) {
        held = false;
        return;
    }
    registry.aliasing.push_back(span);
    registered = true;
}

AliasFence::~AliasFence() {
    if (!registered) return;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    const auto found = std::find(registry.aliasing.begin(), registry.aliasing.end(), span);
    if (found != registry.aliasing.end()) registry.aliasing.erase(found);
}

}

GuestBufferMemory::PassStagingCounts GuestBufferMemory::PassStagingTotals() {
    const auto landed = [](ResidentLand cause) { return landedBy[static_cast<std::size_t>(cause)].load(std::memory_order_relaxed); };
    return {passShadowsJoined.load(std::memory_order_relaxed), passShadowsDeferred.load(std::memory_order_relaxed), passShadowsLanded.load(std::memory_order_relaxed), passShadowsShared.load(std::memory_order_relaxed), owedShadows.load(std::memory_order_relaxed), landed(ResidentLand::Access), landed(ResidentLand::Label), landed(ResidentLand::Refused), landed(ResidentLand::Evicted), landed(ResidentLand::Retired), landed(ResidentLand::Unstaged), trappedShadows.load(std::memory_order_relaxed), lostShadows.load(std::memory_order_relaxed)};
}

bool ResidentShadowsOverlap(std::uint64_t address, std::size_t bytes) {
    if (owedShadows.load(std::memory_order_acquire) == 0 || bytes == 0) return false;
    const auto end = address + bytes;
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    return anyTracked(registry, [&](const ResidentShadow& shadow) { return shadow.back.counted && reachOverlaps(shadow, address, end); });
}

bool ResidentTrapsShareBlocks(std::uint64_t address, std::size_t bytes) {
    if (trapsLive.load(std::memory_order_acquire) == 0 || bytes == 0) return false;
    constexpr std::uint64_t TrapBlock = 65536;
    const auto first = address & ~(TrapBlock - 1);
    const auto last = (address + bytes + TrapBlock - 1) & ~(TrapBlock - 1);
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    return anyTracked(registry, [&](const ResidentShadow& shadow) { return shadow.back.trapped && (shadow.begin & ~(TrapBlock - 1)) < last && first < ((shadow.end + TrapBlock - 1) & ~(TrapBlock - 1)); });
}

bool LandResidentShadows(std::uint64_t address, std::size_t bytes, ResidentLand cause, bool wait, VkDevice device) {
    if (bytes == 0) return false;
    return landOver(address, address + bytes, cause, wait, device);
}

void SettleResidentShadowsAtLabel(bool (*trap)(std::uint64_t address, std::size_t bytes), VkDevice device) {
    if (owedShadows.load(std::memory_order_acquire) == 0 || Recorder::InCompletion()) return;
    auto owed = owedOver(0, std::numeric_limits<std::uint64_t>::max(), false);
    if (owed.empty()) return;
    constexpr std::uint64_t TrapBlock = 65536;
    const auto blocks = [](const ResidentShadow& shadow) { return Range{shadow.begin & ~(TrapBlock - 1), (shadow.end + TrapBlock - 1) & ~(TrapBlock - 1)}; };
    std::vector<Range> refused;
    if (trap != nullptr) {
        for (const auto& [base, bytes] : HostImportsRefusedOverReadTraps()) refused.push_back(aliasSpan(base, bytes).value_or(Range{base, base + bytes}));
    }
    const auto blocksImport = [&](const ResidentShadow& shadow) { return std::any_of(refused.begin(), refused.end(), [&](const auto& span) { return pagesOverlap({shadow.begin, shadow.end}, span); }); };
    GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Label);
    std::lock_guard gpu(GuestMemory::GpuMutex());
    auto* recorder = Recorder::Active();
    auto& registry = Shadows();
    for (const auto& shadow : owed) {
        if (ownedElsewhere(*shadow, device, recorder)) continue;
        bool keep = false;
        const auto bytes = static_cast<std::size_t>(shadow->end - shadow->begin);
        if (trap != nullptr && recorder != nullptr && shadow->back.context.has_value() && !blocksImport(*shadow) && (shadow->back.trapped || ReadTrappableHostImportCovers(*shadow->back.context, shadow->begin, bytes, 4096))) {
            bool claimed = false;
            bool recheck = false;
            {
                std::lock_guard lock(registry.mutex);
                const bool aliased = std::any_of(registry.aliasing.begin(), registry.aliasing.end(), [&](const auto& span) { return pagesOverlap({shadow->begin, shadow->end}, span); });
                if (!shadow->back.counted || shadow->back.landing || aliased) {
                } else if (shadow->back.trapped) {
                    keep = shadow->back.trapGeneration == GuestWriteWatch::GuestWriteWatchReadTrapGeneration_nid_postfix();
                    recheck = !keep;
                } else {
                    const auto [first, last] = blocks(*shadow);
                    claimed = !anyTracked(registry, [&](const ResidentShadow& other) {
                        if (&other == shadow.get() || (!other.back.counted && !other.back.trapped)) return false;
                        const auto [otherFirst, otherLast] = blocks(other);
                        return otherFirst < last && first < otherLast;
                    });
                    if (claimed) {
                        shadow->back.trapped = true;
                        trapsLive.fetch_add(1, std::memory_order_acq_rel);
                    }
                }
            }
            if (claimed || recheck) {
                const auto generation = GuestWriteWatch::GuestWriteWatchReadTrapGeneration_nid_postfix();
                keep = trap(shadow->begin, bytes);
                std::lock_guard lock(registry.mutex);
                if (keep) {
                    shadow->back.trapGeneration = generation;
                    if (claimed) trappedShadows.fetch_add(1, std::memory_order_relaxed);
                } else if (claimed && std::exchange(shadow->back.trapped, false)) {
                    trapsLive.fetch_sub(1, std::memory_order_acq_rel);
                }
            }
        }
        if (keep) continue;
        if (recorder != nullptr) {
            static_cast<void>(land(shadow, *recorder, ResidentLand::Label));
            continue;
        }
        std::lock_guard lock(registry.mutex);
        if (shadow->back.counted) drop(*shadow);
    }
}

void SetResidentShadowCapForTests(std::size_t entries) {
    entryCap.store(entries != 0 ? entries : Registry::MaxEntries, std::memory_order_relaxed);
}

ResidentJoinScope::ResidentJoinScope(std::vector<std::pair<std::uint64_t, std::uint64_t>> keys) : keys(std::move(keys)), previous(joinExemptKeys) {
    joinExemptKeys = &this->keys;
}

ResidentJoinScope::~ResidentJoinScope() {
    joinExemptKeys = previous;
}

void SetResidentCopyHookForTests(ResidentCopyHook hook) {
    residentCopyHook = hook;
}

ResidentStatistics ResidentCounts() {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    return ResidentStatistics{promotedCount(registry), registry.promoted, registry.bound, registry.skipped, registry.copied, registry.invalidated};
}

void ClearResidentRanges(VkDevice device) {
    auto& registry = Shadows();
    std::lock_guard lock(registry.mutex);
    if (registry.promotedDevice != device) return;
    erasePromoted(registry, [](const ResidentShadow&) { return true; });
    registry.heat.clear();
    registry.promotedDevice = VK_NULL_HANDLE;
}

}
