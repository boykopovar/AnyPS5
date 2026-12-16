#include "prx/libSceAgcDriver/Graphics/include/StagedResidency.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <mutex>

namespace AgcDriver::Graphics {

namespace {

struct ResidentRange {
    std::shared_ptr<Buffer> buffer;
    std::vector<std::byte> shadow;
    std::uint64_t syncGeneration = 0;
    std::uint64_t forgetStamp = 0;
    std::uint64_t ownNote = 0;
    std::uint64_t ownRecorder = 0;
    bool boundInWindow = true;
    std::uint64_t aliasStamp = 0;
};

struct ResidentRanges {
    std::mutex mutex;
    VkDevice device = VK_NULL_HANDLE;
    std::map<std::pair<std::uint64_t, std::uint64_t>, ResidentRange> ranges;
    std::map<std::pair<std::uint64_t, std::uint64_t>, std::uint32_t> heat;
    std::uint64_t promoted = 0, bound = 0, skipped = 0, skippedBytes = 0, copied = 0, invalidated = 0, refusedAliased = 0;
    std::chrono::steady_clock::time_point reported = std::chrono::steady_clock::now();
};

ResidentRanges& Residents() {
    static auto* ranges = new ResidentRanges;
    return *ranges;
}

constexpr std::size_t ResidentLimit = 32;
constexpr std::uint32_t ResidentPromoteAfter = 8;
constexpr std::uint32_t ResidentRefused = std::numeric_limits<std::uint32_t>::max();
constexpr std::uint64_t ResidentShadowMaxBytes = std::uint64_t{16} << 20;
constexpr std::uint64_t ResidentBudgetBytes = std::uint64_t{256} << 20;
ResidentCopyHook residentCopyHook = nullptr;

std::uint64_t residentShadowBytes(const ResidentRanges& residents) {
    std::uint64_t bytes = 0;
    for (const auto& [key, range] : residents.ranges) bytes += range.shadow.size();
    return bytes;
}

std::uint64_t residentBytes(const ResidentRanges& residents) {
    std::uint64_t bytes = 0;
    for (const auto& [key, range] : residents.ranges) bytes += key.second - key.first;
    return bytes;
}

void reportResidents(ResidentRanges& residents) {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    const auto now = std::chrono::steady_clock::now();
    if (now - residents.reported < std::chrono::seconds(10)) return;
    residents.reported = now;
    if (profile) std::fprintf(stderr, "[resident-ranges] (10 s) %zu resident (%.1f MiB device, %.1f MiB shadow), %llu promoted, %llu refused as aliased, %llu bound by builds, copy-ins %llu skipped (%.1f MiB) / %llu made, %llu invalidated by other stamps\n", residents.ranges.size(), residentBytes(residents) / 1048576.0, residentShadowBytes(residents) / 1048576.0, static_cast<unsigned long long>(residents.promoted), static_cast<unsigned long long>(residents.refusedAliased), static_cast<unsigned long long>(residents.bound), static_cast<unsigned long long>(residents.skipped), residents.skippedBytes / 1048576.0, static_cast<unsigned long long>(residents.copied), static_cast<unsigned long long>(residents.invalidated));
    residents.promoted = residents.refusedAliased = residents.bound = residents.skipped = residents.skippedBytes = residents.copied = residents.invalidated = 0;
    residents.heat.clear();
    for (auto it = residents.ranges.begin(); it != residents.ranges.end();) {
        if (it->second.boundInWindow) {
            it->second.boundInWindow = false;
            ++it;
        } else {
            it = residents.ranges.erase(it);
        }
    }
}

void residentDevice(ResidentRanges& residents, VkDevice device) {
    if (residents.device == device) return;
    residents.ranges.clear();
    residents.heat.clear();
    residents.device = device;
}

}

namespace StagedResidency {

bool Used(const Context& context, std::uint64_t begin, std::uint64_t end, bool count) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges)) return false;
    auto& residents = Residents();
    std::lock_guard lock(residents.mutex);
    residentDevice(residents, context.device);
    if (count) reportResidents(residents);
    const std::pair key{begin, end};
    if (residents.ranges.contains(key)) return true;
    if (!count) {
        const auto found = residents.heat.find(key);
        return found != residents.heat.end() && found->second >= ResidentPromoteAfter && found->second != ResidentRefused;
    }
    auto& heat = residents.heat[key];
    if (heat < ResidentPromoteAfter) ++heat;
    return heat >= ResidentPromoteAfter && heat != ResidentRefused;
}

bool Holds(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges)) return false;
    auto& residents = Residents();
    std::lock_guard lock(residents.mutex);
    const auto found = residents.ranges.find({begin, end});
    if (found == residents.ranges.end() || found->second.buffer != buffer) return false;
    found->second.boundInWindow = true;
    return true;
}

void Refuse(std::uint64_t begin, std::uint64_t end) {
    auto& residents = Residents();
    std::lock_guard lock(residents.mutex);
    const std::pair key{begin, end};
    residents.ranges.erase(key);
    residents.heat[key] = ResidentRefused;
}

std::shared_ptr<Buffer> PromotedShadow(const Context& context, std::uint64_t begin, std::uint64_t end, bool only) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges) || end - begin < MinBytes || end - begin > (only ? ResidentWrittenMax() : ResidentShadowMaxBytes)) return nullptr;
    auto& residents = Residents();
    std::lock_guard lock(residents.mutex);
    residentDevice(residents, context.device);
    reportResidents(residents);
    const auto forget = GuestMemory::ForgetStamp(begin, static_cast<std::size_t>(end - begin));
    const std::pair key{begin, end};
    if (const auto found = residents.ranges.find(key); found != residents.ranges.end()) {
        if (found->second.forgetStamp == forget) {
            ++residents.bound;
            found->second.boundInWindow = true;
            return found->second.buffer;
        }
        residents.ranges.erase(found);
    }
    auto& heat = residents.heat[key];
    if (heat < ResidentPromoteAfter) ++heat;
    if (heat < ResidentPromoteAfter || (only && heat == ResidentRefused)) return nullptr;
    const auto refuse = [&]() -> std::shared_ptr<Buffer> {
        if (only) heat = ResidentRefused;
        return nullptr;
    };
    if (residents.ranges.size() >= ResidentLimit || residentBytes(residents) + (end - begin) > ResidentBudgetBytes) return refuse();
    const auto topology = StagedRangeTopology(begin, end);
    if (!SingleGuestView(topology, begin, end)) {
        ++residents.refusedAliased;
        return refuse();
    }
    auto buffer = StagingShadow(context, static_cast<std::size_t>(end - begin), StagingCopyUsage(context, true), !only);
    if (buffer == nullptr) return refuse();
    residents.ranges[key] = ResidentRange{buffer, {}, 0, forget, 0, 0, true, topology.stamp};
    ++residents.promoted;
    ++residents.bound;
    return buffer;
}

bool CopyInCurrent(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, const Recorder& recorder, bool pendingWriter) {
    if (RuntimeSwitches::Set(RuntimeSwitch::NoResidentRanges)) return false;
    const auto current = [&] {
        auto& residents = Residents();
        std::lock_guard lock(residents.mutex);
        reportResidents(residents);
        const auto found = residents.ranges.find({begin, end});
        if (found == residents.ranges.end() || found->second.buffer != buffer) return false;
        const auto bytes = static_cast<std::size_t>(end - begin);
        auto& range = found->second;
        if (range.forgetStamp != GuestMemory::ForgetStamp(begin, bytes)) return false;
        if (const auto topology = StagedRangeTopology(begin, end); topology.stamp != range.aliasStamp || !SingleGuestView(topology, begin, end)) {
            ++residents.invalidated;
            residents.ranges.erase(found);
            return false;
        }
        if (pendingWriter && (range.ownRecorder != recorder.Id() || recorder.NewestWriteNote(begin, bytes) != range.ownNote)) {
            ++residents.invalidated;
            range.syncGeneration = 0;
            range.shadow.clear();
            range.ownNote = 0;
            return false;
        }
        if (range.syncGeneration == 0) {
            if (range.shadow.empty()) return false;
            if (range.shadow.size() != bytes || std::memcmp(range.shadow.data(), reinterpret_cast<const void*>(static_cast<std::uintptr_t>(begin)), bytes) != 0) {
                ++residents.invalidated;
                range.shadow.clear();
                range.ownNote = 0;
                return false;
            }
        } else {
            static_cast<void>(GuestMemory::CollectWrites(begin, bytes));
            if (!GuestMemory::UnchangedSince(begin, bytes, range.syncGeneration)) {
                ++residents.invalidated;
                range.syncGeneration = 0;
                range.ownNote = 0;
                return false;
            }
        }
        ++residents.skipped;
        residents.skippedBytes += bytes;
        return true;
    }();
    if (current && residentCopyHook != nullptr) residentCopyHook(begin, end, false);
    return current;
}

void NoteCopiedIn(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer) {
    {
        auto& residents = Residents();
        std::lock_guard lock(residents.mutex);
        const auto found = residents.ranges.find({begin, end});
        if (found != residents.ranges.end() && found->second.buffer == buffer) {
            ++residents.copied;
            auto& range = found->second;
            const auto bytes = static_cast<std::size_t>(end - begin);
            range.syncGeneration = GuestMemory::CollectWrites(begin, bytes);
            if (range.syncGeneration != 0 || bytes > ResidentShadowMaxBytes) {
                range.shadow.clear();
                range.shadow.shrink_to_fit();
            } else {
                const auto* guest = reinterpret_cast<const std::byte*>(static_cast<std::uintptr_t>(begin));
                range.shadow.assign(guest, guest + bytes);
            }
        }
    }
    if (residentCopyHook != nullptr) residentCopyHook(begin, end, true);
}

void NoteStagedWrite(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, std::uint64_t generation) {
    auto& residents = Residents();
    std::lock_guard lock(residents.mutex);
    const auto found = residents.ranges.find({begin, end});
    if (found == residents.ranges.end() || found->second.buffer != buffer || found->second.syncGeneration == 0) return;
    if (!GuestMemory::UnchangedSinceCollected(begin, static_cast<std::size_t>(end - begin), found->second.syncGeneration)) {
        found->second.syncGeneration = 0;
        found->second.shadow.clear();
        found->second.ownNote = 0;
        ++residents.invalidated;
        return;
    }
    found->second.syncGeneration = std::max(found->second.syncGeneration, generation);
}

bool KeepsHostCopy(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer) {
    auto& residents = Residents();
    std::lock_guard lock(residents.mutex);
    const auto found = residents.ranges.find({begin, end});
    return found != residents.ranges.end() && found->second.buffer == buffer && found->second.syncGeneration == 0 && !found->second.shadow.empty();
}

void NoteCopiedBack(std::uint64_t begin, std::uint64_t end, const std::shared_ptr<Buffer>& buffer, std::uint64_t from, Buffer& readback) {
    auto& residents = Residents();
    std::lock_guard lock(residents.mutex);
    const auto found = residents.ranges.find({begin, end});
    if (found == residents.ranges.end() || found->second.buffer != buffer || found->second.shadow.size() != end - begin) return;
    const auto bytes = readback.Bytes();
    std::memcpy(found->second.shadow.data() + (from - begin), bytes.data(), bytes.size());
}

bool ProbeDirectWrite(DirectWriteMark& mark) {
    auto& residents = Residents();
    std::lock_guard lock(residents.mutex);
    const auto found = residents.ranges.find({mark.begin, mark.end});
    if (found == residents.ranges.end() || found->second.buffer.get() != mark.buffer) return false;
    mark.current = found->second.syncGeneration != 0 ? GuestMemory::UnchangedSince(mark.begin, static_cast<std::size_t>(mark.end - mark.begin), found->second.syncGeneration) : !found->second.shadow.empty();
    return true;
}

void SettleDirectWrites(std::span<const DirectWriteMark> marks, const Recorder& recorder) {
    if (marks.empty()) return;
    auto& residents = Residents();
    std::lock_guard lock(residents.mutex);
    for (const auto& mark : marks) {
        const auto found = residents.ranges.find({mark.begin, mark.end});
        if (found == residents.ranges.end() || found->second.buffer.get() != mark.buffer) continue;
        const auto bytes = static_cast<std::size_t>(mark.end - mark.begin);
        if (!mark.current || (mark.marked != 0 && found->second.syncGeneration != 0 && !GuestMemory::UnchangedSinceCollected(mark.begin, bytes, found->second.syncGeneration))) {
            if (found->second.syncGeneration != 0) ++residents.invalidated;
            found->second.syncGeneration = 0;
            found->second.shadow.clear();
            found->second.ownNote = 0;
            continue;
        }
        if (found->second.syncGeneration != 0 && mark.marked != 0) found->second.syncGeneration = std::max(found->second.syncGeneration, mark.marked);
        found->second.ownNote = recorder.NewestWriteNote(mark.begin, bytes);
        found->second.ownRecorder = recorder.Id();
    }
}

}

void SetResidentCopyHookForTests(ResidentCopyHook hook) {
    residentCopyHook = hook;
}

ResidentStatistics ResidentCounts() {
    auto& residents = Residents();
    std::lock_guard lock(residents.mutex);
    return ResidentStatistics{residents.ranges.size(), residents.promoted, residents.bound, residents.skipped, residents.copied, residents.invalidated};
}

void ClearResidentRanges(VkDevice device) {
    auto& residents = Residents();
    std::lock_guard lock(residents.mutex);
    if (residents.device != device) return;
    residents.ranges.clear();
    residents.heat.clear();
    residents.device = VK_NULL_HANDLE;
}

}
