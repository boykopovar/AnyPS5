#include "prx/libSceAgcDriver/Graphics/include/GuestMirror.hpp"
#include "prx/libSceAgcDriver/Graphics/include/GuestBufferMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ResidentMirror.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/PushChannel.hpp"
#include "BdaAbi.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <unordered_set>

namespace AgcDriver::Graphics {

namespace {

constexpr std::uint64_t Block = GuestMirrorTable::BlockBytes;
constexpr std::uint64_t Page = GuestMirrorTable::PageBytes;
constexpr std::uint64_t DefaultSpanGiB = 64;
constexpr std::uint32_t AllPages = (1u << (Block / Page)) - 1u;
constexpr std::size_t EvictionsPerService = 64;
constexpr std::size_t WakesPerService = 256;
constexpr std::size_t EndsKept = 1024;
constexpr VkAccessFlags MirrorReads = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_TRANSFER_READ_BIT;

std::atomic<std::uint64_t> spanForTests{0};
std::atomic<int> enabledForTests{-1};
std::atomic<bool> graphicsQueueBindsForTests{false};
thread_local GuestMirrorUse* currentUse = nullptr;
constexpr std::chrono::milliseconds UnbindRetryPause{250};
std::atomic<bool> beforeRecordSet{false};
std::atomic<std::uint64_t> clockForTests{std::numeric_limits<std::uint64_t>::max()};
std::atomic<std::uint64_t> clearsMade{0};
std::function<void()> beforeRecordForTests;
std::function<void()> afterArmForTests;

std::uint64_t settingOr(const char* value, std::uint64_t fallback) {
    if (value == nullptr || *value == '\0') return fallback;
    char* end = nullptr;
    const auto parsed = std::strtoull(value, &end, 10);
    if (end == value || *end != '\0') throw std::runtime_error(std::string("AGC driver: guest mirror setting is not a whole number: ") + value);
    return parsed;
}

std::uint64_t spanBytes() {
    if (const auto test = spanForTests.load(std::memory_order_relaxed); test != 0) return test;
    static const std::uint64_t configured = settingOr(std::getenv("APS5_GUEST_MIRROR_SPAN_GIB"), DefaultSpanGiB);
    return std::min<std::uint64_t>(configured, std::uint64_t{1} << 14u) << 30u;
}

std::uint64_t milliseconds() {
    if (const auto test = clockForTests.load(std::memory_order_relaxed); test != std::numeric_limits<std::uint64_t>::max()) return test;
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}

std::uint64_t nextClears() {
    return clearsMade.fetch_add(1, std::memory_order_relaxed) + 1u;
}

bool profiled() {
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    return profile;
}

[[noreturn]] void fail(const char* step, VkResult result) {
    if (result == VK_ERROR_DEVICE_LOST) ReportDeviceLost();
    char text[160];
    std::snprintf(text, sizeof(text), "%s failed (%d)", step, static_cast<int>(result));
    throw std::runtime_error(text);
}

struct Registry {
    std::mutex mutex;
    std::unordered_map<VkDevice, std::shared_ptr<GuestMirror>> mirrors;
    std::unordered_set<VkDevice> refused;
};

Registry& registry() {
    static auto* held = new Registry();
    return *held;
}

struct ArmingEndLog {
    std::mutex mutex;
    std::array<std::pair<std::uintptr_t, std::uintptr_t>, EndsKept> ends{};
    std::atomic<std::uint64_t> noted{0};
    std::atomic<std::uint64_t> lost{0};
};

ArmingEndLog& armingEnds() {
    static auto* log = new ArmingEndLog();
    return *log;
}

void noteArmingEnd(std::uintptr_t begin, std::uintptr_t end) noexcept {
    auto& log = armingEnds();
    const std::unique_lock lock(log.mutex, std::try_to_lock);
    if (!lock.owns_lock()) {
        log.lost.fetch_add(1, std::memory_order_release);
        return;
    }
    const auto at = log.noted.load(std::memory_order_relaxed);
    log.ends[at % EndsKept] = {begin, end};
    log.noted.store(at + 1u, std::memory_order_release);
}

std::atomic<std::uint32_t> liveMirrors{0};
std::once_flag observerInstalled;

void observeWrite(std::uint64_t begin, std::uint64_t end) {
    if (liveMirrors.load(std::memory_order_acquire) == 0u || end <= begin) return;
    auto& held = registry();
    std::lock_guard lock(held.mutex);
    for (const auto& [device, mirror] : held.mirrors) mirror->NoteGpuWrite(begin, end);
}

std::uint64_t lowestGpuAllocation(std::uint64_t floor, std::uint64_t ceiling) {
    const auto lease = GuestAllocations::GuestAllocationsAcquire_nid_postfix();
    for (const auto& range : lease) {
        if (range == nullptr || !range->HostReadable()) continue;
        const auto end = range->address + range->bytes;
        if (end <= floor || range->address >= ceiling) continue;
        return std::max<std::uint64_t>(range->address, floor);
    }
    return 0;
}

}

GuestMirrorTable::GuestMirrorTable(std::uint64_t base, std::uint64_t bytes, std::uint32_t slots) : base(base), blocks(bytes / BlockBytes), slots(slots), entries(static_cast<std::size_t>(bytes / BlockBytes), NotResident), refused(static_cast<std::size_t>((bytes / BlockBytes + 63u) / 64u), 0u) {
    Require(base % BlockBytes == 0 && bytes % BlockBytes == 0 && blocks != 0, "a guest mirror window must be whole 64 KiB blocks");
    Require(slots != 0 && slots < std::numeric_limits<std::uint32_t>::max(), "a guest mirror needs between one and 2^32 - 2 slots");
    free.reserve(slots);
    for (auto slot = slots; slot-- > 0;) free.push_back(slot);
}

std::optional<std::uint64_t> GuestMirrorTable::BlockOf(std::uint64_t address) const {
    if (address < base || address - base >= blocks * BlockBytes) return std::nullopt;
    return (address - base) / BlockBytes;
}

bool GuestMirrorTable::Contains(std::uint64_t begin, std::uint64_t end) const {
    return begin < end && begin >= base && end - base <= blocks * BlockBytes;
}

GuestMirrorTable::Info* GuestMirrorTable::find(std::uint64_t block) {
    const auto found = infos.find(block);
    return found == infos.end() ? nullptr : &found->second;
}

const GuestMirrorTable::Info* GuestMirrorTable::find(std::uint64_t block) const {
    const auto found = infos.find(block);
    return found == infos.end() ? nullptr : &found->second;
}

bool GuestMirrorTable::Refused(std::uint64_t block) const {
    return block < blocks && (refused[static_cast<std::size_t>(block / 64u)] & (std::uint64_t{1} << (block % 64u))) != 0u;
}

bool GuestMirrorTable::AllRefused(std::uint64_t firstBlock, std::uint64_t lastBlock) const {
    if (firstBlock >= blocks || lastBlock < firstBlock) return true;
    lastBlock = std::min(lastBlock, blocks - 1u);
    for (auto block = firstBlock; block <= lastBlock;) {
        const auto word = static_cast<std::size_t>(block / 64u);
        const auto low = block % 64u;
        const auto high = std::min<std::uint64_t>(63u, low + (lastBlock - block));
        const auto mask = (high == 63u ? ~std::uint64_t{0} : ((std::uint64_t{1} << (high + 1u)) - 1u)) & ~((std::uint64_t{1} << low) - 1u);
        if ((refused[word] & mask) != mask) return false;
        block += high - low + 1u;
    }
    return true;
}

GuestMirrorTable::State GuestMirrorTable::StateOf(std::uint64_t block) const {
    if (const auto* info = find(block)) return info->state;
    if (Refused(block)) return State::Refused;
    return Waiting(block) ? State::Waiting : State::Absent;
}

std::uint32_t GuestMirrorTable::DeviceEntry(std::uint64_t block) const {
    return Refused(block) || Waiting(block) ? ShaderRecompiler::BdaAbi::MirrorRefused : Entry(block);
}

bool GuestMirrorTable::PutOff(std::uint64_t block) {
    return block < blocks && waiting.insert(block).second;
}

bool GuestMirrorTable::TakeBack(std::uint64_t block) {
    return waiting.erase(block) != 0;
}

std::vector<std::uint64_t> GuestMirrorTable::WaitingWithin(std::uint64_t firstBlock, std::uint64_t lastBlock) const {
    return {waiting.lower_bound(firstBlock), waiting.upper_bound(lastBlock)};
}

bool GuestMirrorTable::Joinable(std::uint64_t firstBlock, std::uint64_t lastBlock) const {
    if (firstBlock > lastBlock || lastBlock >= blocks) return false;
    if (const auto next = waiting.lower_bound(firstBlock); next != waiting.end() && *next <= lastBlock) return false;
    for (auto block = firstBlock; block <= lastBlock; ++block) {
        if (Refused(block)) return false;
    }
    return true;
}

bool GuestMirrorTable::ResidentRange(std::uint64_t begin, std::uint64_t end) const {
    if (!Contains(begin, end)) return false;
    for (auto block = (begin - base) / BlockBytes; block <= (end - 1u - base) / BlockBytes; ++block) {
        if (entries[static_cast<std::size_t>(block)] == NotResident) return false;
    }
    return true;
}

bool GuestMirrorTable::Request(std::uint64_t block) {
    if (block >= blocks || Refused(block) || Waiting(block) || find(block) != nullptr) return false;
    infos[block] = Info{State::Requested};
    requests.push_back(block);
    ++counts.requested;
    return true;
}

std::vector<std::uint64_t> GuestMirrorTable::Requests() const {
    std::vector<std::uint64_t> waiting;
    for (const auto block : requests) {
        if (const auto* info = find(block); info != nullptr && info->state == State::Requested) waiting.push_back(block);
    }
    return waiting;
}

std::optional<std::uint32_t> GuestMirrorTable::Bind(std::uint64_t block) {
    auto* info = find(block);
    Require(info != nullptr && info->state == State::Requested, "a guest mirror block was bound without a request");
    if (free.empty()) return std::nullopt;
    info->slot = free.back();
    free.pop_back();
    info->state = State::Binding;
    std::erase(requests, block);
    return info->slot;
}

void GuestMirrorTable::Bound(std::uint64_t block) {
    auto* info = find(block);
    Require(info != nullptr && info->state == State::Binding, "a guest mirror bind completed for a block that was not binding");
    info->state = State::Bound;
    bound.insert(block);
    ++counts.bound;
}

void GuestMirrorTable::BindFailed(std::uint64_t block) {
    auto* info = find(block);
    Require(info != nullptr && info->state == State::Binding, "a guest mirror bind failed for a block that was not binding");
    free.push_back(info->slot);
    infos.erase(block);
}

std::vector<std::uint64_t> GuestMirrorTable::BoundBlocks() const {
    return {bound.begin(), bound.end()};
}

void GuestMirrorTable::Fill(std::uint64_t block, std::uint64_t stamp) {
    auto* info = find(block);
    Require(info != nullptr && info->state == State::Bound, "a guest mirror block was filled before it was bound");
    bound.erase(block);
    info->state = State::Resident;
    info->stamp = stamp;
    entries[static_cast<std::size_t>(block)] = info->slot + 1u;
    resident.insert(block);
    byAge.emplace(stamp, block);
    ++counts.filled;
}

void GuestMirrorTable::Touch(std::uint64_t block, std::uint64_t stamp) {
    auto* info = find(block);
    if (info == nullptr || info->state != State::Resident || info->stamp >= stamp) return;
    byAge.erase({info->stamp, block});
    info->stamp = stamp;
    byAge.emplace(stamp, block);
}

bool GuestMirrorTable::Retire(std::uint64_t block, std::uint64_t serial) {
    auto* info = find(block);
    if (info == nullptr) return false;
    switch (info->state) {
        case State::Requested:
            std::erase(requests, block);
            infos.erase(block);
            return false;
        case State::Bound:
            bound.erase(block);
            break;
        case State::Resident:
            resident.erase(block);
            byAge.erase({info->stamp, block});
            entries[static_cast<std::size_t>(block)] = NotResident;
            break;
        default:
            return false;
    }
    info->state = State::Retiring;
    info->serial = serial;
    retiring.insert(block);
    ++counts.retired;
    return true;
}

std::vector<GuestMirrorTable::Retired> GuestMirrorTable::TakeRetired(std::uint64_t completedThrough) {
    std::vector<Retired> taken;
    for (auto it = retiring.begin(); it != retiring.end();) {
        auto* info = find(*it);
        if (info->serial > completedThrough || pins.contains(*it)) {
            ++it;
            continue;
        }
        info->state = State::Unbinding;
        ++unbinding;
        taken.push_back({*it, info->slot});
        it = retiring.erase(it);
    }
    return taken;
}

void GuestMirrorTable::Unbound(std::uint64_t block) {
    auto* info = find(block);
    Require(info != nullptr && info->state == State::Unbinding, "a guest mirror unbind completed for a block that was not unbinding");
    --unbinding;
    free.push_back(info->slot);
    infos.erase(block);
    ++counts.unbound;
}

void GuestMirrorTable::UnbindFailed(std::uint64_t block) {
    auto* info = find(block);
    Require(info != nullptr && info->state == State::Unbinding, "a guest mirror unbind failed for a block that was not unbinding");
    --unbinding;
    info->state = State::Retiring;
    info->serial = 0;
    retiring.insert(block);
}

void GuestMirrorTable::BindUnconfirmed(std::uint64_t block) {
    auto* info = find(block);
    Require(info != nullptr && info->state == State::Binding, "a guest mirror bind was left unconfirmed for a block that was not binding");
    info->state = State::Retiring;
    info->serial = 0;
    retiring.insert(block);
    ++counts.retired;
}

void GuestMirrorTable::Pin(std::uint64_t block) {
    const auto* info = find(block);
    Require(info != nullptr && info->state == State::Resident, "a guest mirror block was pinned before it was resident");
    ++pins[block];
}

void GuestMirrorTable::Unpin(std::uint64_t block, std::uint64_t serial) {
    const auto pinned = pins.find(block);
    Require(pinned != pins.end(), "a guest mirror block was unpinned more often than it was pinned");
    if (--pinned->second == 0u) pins.erase(pinned);
    if (auto* info = find(block); info != nullptr && info->state == State::Retiring) info->serial = std::max(info->serial, serial);
}

std::vector<std::uint64_t> GuestMirrorTable::ResidentOutside(std::span<const std::pair<std::uint64_t, std::uint64_t>> covered) const {
    std::vector<std::uint64_t> outside;
    const auto last = base + blocks * BlockBytes;
    const auto gap = [&](std::uint64_t begin, std::uint64_t end) {
        begin = std::max(begin, base);
        end = std::min(end, last);
        if (begin >= end) return;
        for (auto it = resident.lower_bound((begin - base) / BlockBytes); it != resident.end() && base + *it * BlockBytes < end; ++it) {
            if (outside.empty() || outside.back() != *it) outside.push_back(*it);
        }
    };
    auto cursor = base;
    for (const auto& [begin, end] : covered) {
        if (cursor >= last) break;
        if (begin > cursor) gap(cursor, begin);
        cursor = std::max(cursor, end);
    }
    gap(cursor, last);
    return outside;
}

std::vector<std::uint64_t> GuestMirrorTable::ResidentWithin(std::uint64_t firstBlock, std::uint64_t lastBlock) const {
    return {resident.lower_bound(firstBlock), resident.upper_bound(lastBlock)};
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> GuestMirrorTable::RefusedRuns(std::uint64_t firstBlock, std::uint64_t lastBlock) const {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
    if (firstBlock >= blocks || lastBlock < firstBlock) return runs;
    lastBlock = std::min(lastBlock, blocks - 1u);
    for (auto block = firstBlock; block <= lastBlock;) {
        const auto left = refused[static_cast<std::size_t>(block / 64u)] >> (block % 64u);
        if (left == 0u) {
            block = (block / 64u + 1u) * 64u;
            continue;
        }
        const auto first = block + static_cast<std::uint64_t>(std::countr_zero(left));
        if (first > lastBlock) break;
        const auto last = std::min(lastBlock, first + static_cast<std::uint64_t>(std::countr_one(left >> (first - block))) - 1u);
        if (!runs.empty() && runs.back().second + 1u == first) runs.back().second = last;
        else runs.emplace_back(first, last);
        block = last + 1u;
    }
    return runs;
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> GuestMirrorTable::Allow(std::uint64_t firstBlock, std::uint64_t lastBlock) {
    auto runs = RefusedRuns(firstBlock, lastBlock);
    for (const auto& [first, last] : runs) {
        counts.allowed += last - first + 1u;
        for (auto block = first; block <= last; ++block) refused[static_cast<std::size_t>(block / 64u)] &= ~(std::uint64_t{1} << (block % 64u));
    }
    return runs;
}

void GuestMirrorTable::setRefused(std::uint64_t firstBlock, std::uint64_t lastBlock) {
    for (auto block = firstBlock; block <= lastBlock;) {
        const auto word = static_cast<std::size_t>(block / 64u);
        const auto low = block % 64u;
        const auto high = std::min<std::uint64_t>(63u, low + (lastBlock - block));
        const auto mask = (high == 63u ? ~std::uint64_t{0} : ((std::uint64_t{1} << (high + 1u)) - 1u)) & ~((std::uint64_t{1} << low) - 1u);
        counts.refused += static_cast<std::uint64_t>(std::popcount(mask & ~refused[word]));
        refused[word] |= mask;
        block += high - low + 1u;
    }
}

std::vector<std::uint64_t> GuestMirrorTable::Refuse(std::uint64_t firstBlock, std::uint64_t lastBlock) {
    std::vector<std::uint64_t> held;
    if (firstBlock >= blocks || lastBlock < firstBlock) return held;
    lastBlock = std::min(lastBlock, blocks - 1u);
    setRefused(firstBlock, lastBlock);
    if (lastBlock - firstBlock < infos.size()) {
        for (auto block = firstBlock; block <= lastBlock; ++block) {
            if (find(block) != nullptr) held.push_back(block);
        }
    } else {
        for (const auto& [block, info] : infos) {
            if (block >= firstBlock && block <= lastBlock) held.push_back(block);
        }
        std::sort(held.begin(), held.end());
    }
    return held;
}

std::uint64_t GuestMirrorTable::Stamp(std::uint64_t block) const {
    const auto* info = find(block);
    return info != nullptr ? info->stamp : 0u;
}

std::optional<std::uint64_t> GuestMirrorTable::Oldest(std::uint64_t before) const {
    for (const auto& [stamp, block] : byAge) {
        if (stamp >= before) break;
        if (!pins.contains(block)) return block;
    }
    return std::nullopt;
}

void GuestMirrorWaits::setDue(std::uint64_t block, Entry& entry, std::optional<std::uint64_t> at) {
    if (entry.due == at) return;
    if (at.has_value()) queue.emplace(*at, block);
    if (entry.due.has_value()) queue.erase({*entry.due, block});
    entry.due = at;
}

void GuestMirrorWaits::PutOff(std::uint64_t block, std::uint64_t now) {
    auto& entry = entries[block];
    const bool repeated = entry.settled > now;
    entry.wait = repeated ? std::clamp<std::uint64_t>(entry.wait * 2u, FirstWait, LongestWait) : 0u;
    entry.from = now + entry.wait;
    entry.settled = entry.from + entry.wait + SettledAfter;
    entry.waiting = true;
    entry.asleep = false;
    entry.check = CheckedAfter;
    setDue(block, entry, entry.from);
}

std::vector<std::uint64_t> GuestMirrorWaits::Due(std::uint64_t now, std::size_t most) {
    std::vector<std::uint64_t> taken;
    for (auto next = queue.begin(); next != queue.end() && next->first <= now && taken.size() < most;) {
        const auto found = entries.find(next->second);
        if (found->second.waiting) {
            taken.push_back(next->second);
            ++next;
        } else {
            next = queue.erase(next);
            entries.erase(found);
        }
    }
    return taken;
}

std::uint64_t GuestMirrorWaits::CheckDelay(std::uint64_t block, std::uint64_t interval) {
    constexpr std::uint64_t Spread = 0x9e3779b1u;
    return interval + (((block * Spread & 0xffffffffu) * (interval / 2u)) >> 32u);
}

void GuestMirrorWaits::AwaitEnd(std::uint64_t block, std::uint64_t now) {
    const auto found = entries.find(block);
    if (found == entries.end() || !found->second.waiting) return;
    auto& entry = found->second;
    const auto check = entry.asleep ? std::min(entry.check * 2u, LongestCheck) : entry.check;
    setDue(block, entry, now + CheckDelay(block, check));
    entry.check = check;
    entry.asleep = true;
    entry.suspected = false;
}

GuestMirrorWaits::Wake GuestMirrorWaits::Free(std::uint64_t block, std::uint64_t now) {
    const auto found = entries.find(block);
    if (found == entries.end() || !found->second.asleep) return Wake::Now;
    if (found->second.suspected) return Wake::Missed;
    setDue(block, found->second, now + FirstWait);
    found->second.suspected = true;
    return Wake::CheckAgain;
}

void GuestMirrorWaits::Woken(std::uint64_t block, std::uint64_t now) {
    const auto found = entries.find(block);
    if (found == entries.end()) return;
    auto& entry = found->second;
    entry.waiting = false;
    entry.asleep = false;
    entry.settled = now + entry.wait + SettledAfter;
    setDue(block, entry, entry.settled);
}

void GuestMirrorWaits::Ended(std::uint64_t firstBlock, std::uint64_t lastBlock) {
    for (auto it = entries.lower_bound(firstBlock); it != entries.end() && it->first <= lastBlock; ++it) {
        if (!it->second.asleep) continue;
        setDue(it->first, it->second, it->second.from);
        it->second.asleep = false;
    }
}

void GuestMirrorWaits::Forget(std::uint64_t firstBlock, std::uint64_t lastBlock) {
    for (auto it = entries.lower_bound(firstBlock); it != entries.end() && it->first <= lastBlock;) {
        setDue(it->first, it->second, std::nullopt);
        it = entries.erase(it);
    }
}

void GuestMirrorOldWork::Add(std::uint64_t firstBlock, std::uint64_t lastBlock, std::uint64_t serial) {
    auto it = runs.upper_bound(firstBlock);
    if (it != runs.begin() && std::prev(it)->second.lastBlock >= firstBlock) --it;
    while (it != runs.end() && it->first <= lastBlock) {
        const auto first = it->first;
        const auto run = it->second;
        it = runs.erase(it);
        if (first < firstBlock) runs.emplace(first, Run{firstBlock - 1u, run.serial});
        if (run.lastBlock > lastBlock) runs.emplace(lastBlock + 1u, Run{run.lastBlock, run.serial});
    }
    if (const auto next = runs.lower_bound(firstBlock); next != runs.begin()) {
        auto& previous = std::prev(next)->second;
        if (previous.lastBlock + 1u == firstBlock && previous.serial == serial) {
            previous.lastBlock = lastBlock;
            return;
        }
    }
    runs.emplace(firstBlock, Run{lastBlock, serial});
}

void GuestMirrorOldWork::Complete(std::uint64_t through) {
    if (through == completed) return;
    completed = through;
    std::erase_if(runs, [&](const auto& run) { return run.second.serial <= through; });
}

bool GuestMirrorOldWork::Awaits(std::uint64_t block, std::uint64_t completed) const {
    const auto next = runs.upper_bound(block);
    if (next == runs.begin()) return false;
    const auto& run = std::prev(next)->second;
    return block <= run.lastBlock && run.serial > completed;
}

struct GuestMirror::Work {
    std::vector<std::byte> staged;
    std::vector<VkBufferCopy> copies;
    std::map<std::uint64_t, std::uint32_t> pages;
    bool clearTable = false;
};

bool GuestMirror::Enabled() {
    if (const auto test = enabledForTests.load(std::memory_order_relaxed); test >= 0) return test != 0;
    static const bool enabled = std::getenv("APS5_NO_GUEST_MIRROR") == nullptr;
#ifndef _WIN32
    if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) return false;
#endif
    return enabled;
}

void GuestMirror::SetSpanForTests(std::uint64_t bytes) {
    spanForTests.store(bytes, std::memory_order_relaxed);
}

void GuestMirror::SetGraphicsQueueBindsForTests(bool enabled) {
    graphicsQueueBindsForTests.store(enabled, std::memory_order_relaxed);
}

void GuestMirror::SetBeforeRecordForTests(std::function<void()> action) {
    beforeRecordForTests = std::move(action);
    beforeRecordSet.store(beforeRecordForTests != nullptr, std::memory_order_release);
}

void GuestMirror::RunBeforeRecordForTests() {
    if (!beforeRecordSet.exchange(false, std::memory_order_acq_rel)) return;
    const auto action = std::exchange(beforeRecordForTests, nullptr);
    action();
}

void GuestMirror::SetAfterArmForTests(std::function<void()> action) {
    const std::lock_guard lock(GuestMemory::GpuMutex());
    afterArmForTests = std::move(action);
}

void GuestMirror::SetClockForTests(std::optional<std::uint64_t> milliseconds) {
    clockForTests.store(milliseconds.value_or(std::numeric_limits<std::uint64_t>::max()), std::memory_order_relaxed);
}

bool GuestMirror::Possible(const Context& context) {
    if (!Enabled() || !context.sparseBinding || !context.sparseResidencyBuffer || context.device == VK_NULL_HANDLE) return false;
    auto& held = registry();
    std::lock_guard lock(held.mutex);
    return !held.refused.contains(context.device);
}

void GuestMirror::SetEnabledForTests(std::optional<bool> enabled) {
    enabledForTests.store(enabled.has_value() ? (*enabled ? 1 : 0) : -1, std::memory_order_relaxed);
}

bool GuestMirror::Armable(std::uint64_t address) {
    const auto begin = static_cast<std::uintptr_t>(address / Block * Block);
    const auto size = static_cast<std::size_t>(Block);
    return GuestArena::GuestArenaCanArmWriteNotices_nid_no_patch(begin, size) || GuestArena::GuestArenaArmingHeld_nid_no_patch(begin, size) || GuestArena::GuestArenaArmingOutlook_nid_no_patch(begin, size) != GuestArena::ArmingOutlook::Never;
}

std::shared_ptr<GuestMirror> GuestMirror::Existing(VkDevice device) {
    if (liveMirrors.load(std::memory_order_acquire) == 0u) return nullptr;
    auto& held = registry();
    std::lock_guard lock(held.mutex);
    const auto found = held.mirrors.find(device);
    return found == held.mirrors.end() ? nullptr : found->second;
}

std::shared_ptr<GuestMirror> GuestMirror::For(const Context& context) {
    if (!Enabled() || !context.sparseBinding || !context.sparseResidencyBuffer || context.device == VK_NULL_HANDLE) return nullptr;
    auto& held = registry();
    std::lock_guard lock(held.mutex);
    if (const auto found = held.mirrors.find(context.device); found != held.mirrors.end()) return found->second;
    if (held.refused.contains(context.device)) return nullptr;
    std::uintptr_t arenaBase = 0;
    std::size_t arenaBytes = 0;
    GuestArena::GuestArenaRange_nid_postfix(&arenaBase, &arenaBytes);
    const std::uint64_t floor = arenaBytes != 0 ? arenaBase : 0;
    const std::uint64_t ceiling = arenaBytes != 0 ? arenaBase + arenaBytes : std::numeric_limits<std::uint64_t>::max();
    const auto lowest = lowestGpuAllocation(floor, ceiling);
    if (lowest == 0) return nullptr;
    const auto start = lowest / Block * Block;
    if (context.maxBufferSize != 0 && context.maxBufferSize < Block) {
        held.refused.insert(context.device);
        return nullptr;
    }
    const auto largest = context.maxBufferSize != 0 ? context.maxBufferSize / Block * Block : std::numeric_limits<std::uint64_t>::max();
    const auto span = std::min(std::max<std::uint64_t>(spanBytes() / Block * Block, Block), largest);
    const auto end = ceiling - start < span ? ceiling / Block * Block : start + span;
    if (end <= start) {
        held.refused.insert(context.device);
        return nullptr;
    }
    const auto budget = std::max<std::uint64_t>(HeapMirrorBudgetBytes() / Block, 1u);
    const auto slots = static_cast<std::uint32_t>(std::min<std::uint64_t>({budget, (end - start) / Block, std::numeric_limits<std::uint32_t>::max() - 1u}));
    if (!ReserveResidentAddressSpace(context, end - start)) {
        std::fprintf(stderr, "[gpu] guest mirror: the device's sparse address space has no room for a %llu MiB window; read-only guest data keeps its imports and copies\n", static_cast<unsigned long long>((end - start) >> 20u));
        held.refused.insert(context.device);
        return nullptr;
    }
    std::shared_ptr<GuestMirror> made;
    try {
        made = std::shared_ptr<GuestMirror>(new GuestMirror(context, start, end - start, slots));
    } catch (const std::exception& error) {
        ReleaseResidentAddressSpace(context, end - start);
        std::fprintf(stderr, "[gpu] guest mirror: %s; read-only guest data keeps its imports and copies\n", error.what());
        held.refused.insert(context.device);
        return nullptr;
    }
    made->reserved = end - start;
    std::call_once(observerInstalled, [] {
        Recorder::SetWriteObserver(&observeWrite);
        GuestArena::GuestArenaSetArmingEndSink_nid_no_patch(&noteArmingEnd);
    });
    held.mirrors[context.device] = made;
    liveMirrors.fetch_add(1u, std::memory_order_acq_rel);
    return made;
}

std::uint64_t GuestMirrorSerial(const Context& context, std::uint64_t address, std::size_t bytes) {
    const auto mirror = GuestMirror::Existing(context.device);
    return mirror != nullptr && mirror->ResidentNow(address, address + bytes) ? std::uint64_t{1} << 62u : 0u;
}

void ClearGuestMirror(VkDevice device) {
    std::shared_ptr<GuestMirror> dropped;
    {
        auto& held = registry();
        std::lock_guard lock(held.mutex);
        held.refused.erase(device);
        const auto found = held.mirrors.find(device);
        if (found == held.mirrors.end()) return;
        dropped = std::move(found->second);
        held.mirrors.erase(found);
        liveMirrors.fetch_sub(1u, std::memory_order_acq_rel);
    }
    dropped->Close();
}

GuestMirrorUse::GuestMirrorUse() : outer(std::exchange(currentUse, this)) {}

GuestMirrorUse::~GuestMirrorUse() {
    currentUse = outer;
    for (const auto& [mirror, blocks] : held) mirror->Unpin(blocks);
}

GuestMirrorUse* GuestMirrorUse::Current() {
    return currentUse;
}

std::vector<std::uint64_t>& GuestMirrorUse::Blocks(const std::shared_ptr<GuestMirror>& mirror) {
    for (auto& [owner, blocks] : held) {
        if (owner == mirror) return blocks;
    }
    return held.emplace_back(mirror, std::vector<std::uint64_t>{}).second;
}

std::uint64_t GuestMirror::ReclaimForHeap(std::uint64_t bytes) {
    GuestMemory::AssertGpuLockHeld("guest mirror reclaim");
    auto* recorder = Recorder::Active();
    if (recorder == nullptr || liveMirrors.load(std::memory_order_acquire) == 0u) return 0;
    const auto mirror = Existing(recorder->Device());
    return mirror != nullptr ? mirror->reclaim(bytes, *recorder) : 0u;
}

std::uint64_t GuestMirror::reclaim(std::uint64_t wanted, Recorder& recorder) {
    {
        std::lock_guard lock(mutex);
        if (closed) return 0;
        auto blocks = (wanted + Block - 1u) / Block;
        for (; blocks != 0; --blocks) {
            const auto oldest = state.Oldest(std::numeric_limits<std::uint64_t>::max());
            if (!oldest.has_value()) break;
            retire(*oldest, recorder);
        }
        for (const auto block : state.BoundBlocks()) {
            if (blocks == 0) break;
            retire(block, recorder);
            --blocks;
        }
        if (blocks == (wanted + Block - 1u) / Block) return 0;
        Work work;
        record(work, recorder);
        static_cast<void>(recorder.Commands());
    }
    recorder.Sync();
    std::lock_guard lock(mutex);
    std::vector<VkSparseMemoryBind> unbinds;
    const auto retired = state.TakeRetired(recorder.CompletedThrough());
    for (const auto& [block, slot] : retired) unbinds.push_back({block * Block, Block, VK_NULL_HANDLE, 0, 0});
    if (unbinds.empty()) return 0;
    try {
        noteQueue(SubmitResidentBinds(context, buffer, unbinds, {nullptr, VK_NULL_HANDLE, 0, graphicsQueueBindsForTests.load(std::memory_order_relaxed)}));
    } catch (const std::exception& error) {
        std::vector<std::pair<std::uint64_t, std::uint32_t>> kept;
        for (const auto& [block, slot] : retired) kept.emplace_back(block, slot);
        unbindsFailed(kept);
        std::fprintf(stderr, "[gpu] guest mirror: %s; its blocks are released later\n", error.what());
        return 0;
    }
    for (const auto& [block, slot] : retired) {
        PutResidentBlock(*memory, blocks[slot]);
        blocks[slot] = {};
        state.Unbound(block);
        ReturnGuestMirrorBytes(Block);
        reservedBytes -= Block;
    }
    statistics.reclaimed += retired.size();
    return retired.size() * Block;
}

void GuestMirror::ServiceActive(Recorder& recorder) {
    if (liveMirrors.load(std::memory_order_acquire) == 0u) return;
    if (auto mirror = Existing(recorder.Device()); mirror != nullptr) mirror->Service(recorder);
}

GuestMirror::GuestMirror(const Context& context, std::uint64_t base, std::uint64_t bytes, std::uint32_t slots) : context(context), base(base), bytes(bytes), state(base, bytes, slots), allowedGeneration(GuestAllocations::GuestAllocationsGeneration_nid_postfix()), clears(nextClears()) {
    try {
        VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        info.flags = VK_BUFFER_CREATE_SPARSE_BINDING_BIT | VK_BUFFER_CREATE_SPARSE_RESIDENCY_BIT;
        info.size = bytes;
        info.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | (context.bufferDeviceAddress ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0u);
        const std::array<std::uint32_t, 2> families{context.queueFamily, context.sparseFamily};
        if (context.sparseQueue != VK_NULL_HANDLE && context.sparseFamily != context.queueFamily) {
            info.sharingMode = VK_SHARING_MODE_CONCURRENT;
            info.queueFamilyIndexCount = static_cast<std::uint32_t>(families.size());
            info.pQueueFamilyIndices = families.data();
        }
        if (const auto result = context.Function<PFN_vkCreateBuffer>("vkCreateBuffer")(context.device, &info, nullptr, &buffer); result != VK_SUCCESS) fail("vkCreateBuffer of the guest mirror", result);
        VkMemoryRequirements requirements{};
        context.Function<PFN_vkGetBufferMemoryRequirements>("vkGetBufferMemoryRequirements")(context.device, buffer, &requirements);
        if (requirements.alignment == 0 || requirements.alignment > Block || Block % requirements.alignment != 0) {
            char text[160];
            std::snprintf(text, sizeof(text), "the device's sparse buffer block of %llu bytes does not divide the guest mirror's 64 KiB block", static_cast<unsigned long long>(requirements.alignment));
            throw std::runtime_error(text);
        }
        memoryType = context.DeviceMemoryType(requirements.memoryTypeBits, Block, "the guest mirror's blocks");
        memory = SharedResidentMemory(context, memoryType, requirements.memoryTypeBits);
        if (context.bufferDeviceAddress) {
            const VkBufferDeviceAddressInfo addressInfo{VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, nullptr, buffer};
            address = context.Function<PFN_vkGetBufferDeviceAddressKHR>("vkGetBufferDeviceAddressKHR")(context.device, &addressInfo);
            if (address == 0) fail("vkGetBufferDeviceAddressKHR of the guest mirror", VK_ERROR_UNKNOWN);
        }
        blocks.resize(slots);
        const auto tableUsage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | (context.bufferDeviceAddress ? VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT : 0u);
        table = std::make_shared<Buffer>(context, static_cast<std::size_t>(state.Blocks() * sizeof(std::uint32_t)), tableUsage, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        worker = std::thread([this] { binder(); });
    } catch (...) {
        release();
        throw;
    }
}

GuestMirror::~GuestMirror() {
    Close();
}

void GuestMirror::Close() {
    {
        std::lock_guard lock(mutex);
        if (closed) return;
        closed = true;
        stopping.store(true, std::memory_order_release);
    }
    wake.notify_all();
    if (worker.joinable()) worker.join();
    std::lock_guard lock(mutex);
    jobs.clear();
    GuestArena::GuestArenaAwaitArmingEnds_nid_no_patch(-static_cast<std::ptrdiff_t>(state.WaitingBlocks()));
    release();
    idle.notify_all();
}

void GuestMirror::Unpin(std::span<const std::uint64_t> pinned) {
    if (pinned.empty()) return;
    const std::lock_guard gpuLock(GuestMemory::GpuMutex());
    const auto* recorder = Recorder::Active();
    const auto serial = recorder != nullptr && recorder->Device() == context.device ? recorder->OpenSerial() : 0u;
    std::lock_guard lock(mutex);
    if (closed) return;
    for (const auto block : pinned) state.Unpin(block, serial);
}

bool GuestMirror::pin(std::uint64_t firstBlock, std::uint64_t lastBlock) {
    auto* use = GuestMirrorUse::Current();
    if (use == nullptr) return false;
    auto& pinned = use->Blocks(shared_from_this());
    for (auto block = firstBlock; block <= lastBlock; ++block) {
        pinned.push_back(block);
        state.Pin(block);
    }
    return true;
}

void GuestMirror::release() noexcept {
    subscription.reset();
    if (timeline != VK_NULL_HANDLE) context.Function<PFN_vkDestroySemaphore>("vkDestroySemaphore")(context.device, timeline, nullptr);
    timeline = VK_NULL_HANDLE;
    if (buffer != VK_NULL_HANDLE) context.Function<PFN_vkDestroyBuffer>("vkDestroyBuffer")(context.device, buffer, nullptr);
    buffer = VK_NULL_HANDLE;
    for (auto& block : blocks) {
        if (memory != nullptr) PutResidentBlock(*memory, block);
        block = {};
    }
    memory.reset();
    ReturnGuestMirrorBytes(std::exchange(reservedBytes, 0));
    table.reset();
    if (reserved != 0) ReleaseResidentAddressSpace(context, std::exchange(reserved, 0));
    context.bufferPool.reset();
}

VkDeviceAddress GuestMirror::TableAddress() const {
    return context.bufferDeviceAddress && table != nullptr ? table->DeviceAddress() : 0;
}

std::uint64_t GuestMirror::Epoch() const {
    std::lock_guard lock(mutex);
    return epoch;
}

bool GuestMirror::Contains(std::uint64_t begin, std::uint64_t end) const {
    return begin < end && begin >= base && end - base <= bytes;
}

bool GuestMirror::ResidentNow(std::uint64_t begin, std::uint64_t end) const {
    std::lock_guard lock(mutex);
    return state.ResidentRange(begin, end);
}

bool GuestMirror::AnyRefused(std::uint64_t begin, std::uint64_t end) const {
    if (!Contains(begin, end)) return true;
    std::lock_guard lock(mutex);
    for (auto block = (begin - base) / Block; block <= (end - 1u - base) / Block; ++block) {
        if (state.Refused(block)) return true;
    }
    return false;
}

GuestMirror::Deferral GuestMirror::Defers(std::uint64_t begin, std::uint64_t end) {
    if (!Contains(begin, end)) return Deferral::Refused;
    std::lock_guard lock(mutex);
    auto deferral = Deferral::Deferred;
    for (auto block = (begin - base) / Block; block <= (end - 1u - base) / Block; ++block) {
        if (state.Refused(block)) return Deferral::Refused;
        if (state.Waiting(block)) deferral = Deferral::Waiting;
    }
    if (deferral == Deferral::Deferred) ++statistics.deferredViews;
    return deferral;
}

bool GuestMirror::Demand(std::uint64_t begin, std::uint64_t end) {
    std::lock_guard lock(mutex);
    if (state.ResidentRange(begin, end)) return true;
    if (closed || !Contains(begin, end) || end - begin > state.Slots() * Block / 4u) return false;
    const auto first = (begin - base) / Block;
    const auto last = (end - 1u - base) / Block;
    if (!state.Joinable(first, last)) return false;
    for (auto block = first; block <= last; ++block) static_cast<void>(state.Request(block));
    return false;
}

void GuestMirror::Request(std::uint64_t begin, std::uint64_t end) {
    if (!Contains(begin, end) || end - begin > state.Slots() * Block / 4u) return;
    std::lock_guard lock(mutex);
    if (closed) return;
    for (auto block = (begin - base) / Block; block <= (end - 1u - base) / Block; ++block) static_cast<void>(state.Request(block));
}

void GuestMirror::NoteMisses(std::span<const std::uint32_t> blocks, std::uint32_t total) {
    std::lock_guard lock(mutex);
    if (closed) return;
    statistics.shaderMisses += total;
    for (const auto block : blocks) static_cast<void>(state.Request(block));
}

void GuestMirror::NoteGpuWrite(std::uint64_t begin, std::uint64_t end) {
    if (end <= base || begin >= base + bytes) return;
    std::lock_guard lock(observedMutex);
    if (!observed.empty() && observed.back().second >= begin && observed.back().first <= end) {
        observed.back().first = std::min(observed.back().first, begin);
        observed.back().second = std::max(observed.back().second, end);
        return;
    }
    observed.emplace_back(begin, end);
}

GuestMirrorTable::State GuestMirror::StateForTests(std::uint64_t at) const {
    std::lock_guard lock(mutex);
    const auto block = state.BlockOf(at);
    return block.has_value() ? state.StateOf(*block) : GuestMirrorTable::State::Refused;
}

GuestMirror::Statistics GuestMirror::Counters() const {
    std::lock_guard lock(mutex);
    auto counts = statistics;
    counts.table = state.Totals();
    counts.residentBlocks = state.ResidentBlocks();
    counts.waitingBlocks = state.WaitingBlocks();
    counts.epoch = epoch;
    return counts;
}

void GuestMirror::WaitIdleForTests() {
    std::unique_lock lock(mutex);
    idle.wait(lock, [&] { return jobs.empty() && jobsRunning == 0; });
}

void GuestMirror::retire(std::uint64_t block, Recorder& recorder) {
    const bool wasResident = state.StateOf(block) == GuestMirrorTable::State::Resident;
    if (!state.Retire(block, recorder.OpenSerial())) return;
    if (!wasResident) return;
    tableChanges.emplace_back(block, GuestMirrorTable::NotResident);
    ++epoch;
}

void GuestMirror::refuseRuns(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, Recorder& recorder) {
    for (const auto& [begin, end] : runs) {
        const auto from = std::max(begin, base);
        const auto to = std::min(end, base + bytes);
        if (from >= to) continue;
        const auto first = (from - base) / Block;
        const auto last = (to - 1u - base) / Block;
        if (state.AllRefused(first, last)) continue;
        for (const auto block : state.WaitingWithin(first, last)) takeBack(block);
        waits.Forget(first, last);
        for (const auto block : state.Refuse(first, last)) retire(block, recorder);
        tableRuns.emplace_back(first, last);
    }
}

void GuestMirror::refuseNoted(Recorder& recorder) {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> writes;
    {
        std::lock_guard lock(observedMutex);
        writes.swap(observed);
    }
    if (subscription != nullptr) {
        for (const auto& write : subscription->TakeProducerWrites()) writes.emplace_back(write.begin, write.end);
    }
    refuseRuns(writes, recorder);
}

void GuestMirror::AllowRemapped(Recorder& recorder) {
    GuestMemory::AssertGpuLockHeld("guest mirror remapped memory");
    std::lock_guard lock(mutex);
    if (closed || GuestAllocations::GuestAllocationsGeneration_nid_postfix() == allowedGeneration) return;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> spans;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> retiring;
    if (!GuestAllocations::GuestAllocationsChangesSince_nid_no_patch(allowedGeneration, spans, allowedGeneration, &retiring)) spans.assign(1, {base, base + bytes});
    refuseNoted(recorder);
    oldWork.Complete(recorder.CompletedThrough());
    bool any = false;
    for (const auto& [begin, end] : spans) {
        const auto from = std::max(begin, base);
        const auto to = std::min(end, base + bytes);
        if (from >= to) continue;
        const auto first = (from - base) / Block;
        const auto last = (to - 1u - base) / Block;
        for (const auto block : state.WaitingWithin(first, last)) takeBack(block);
        waits.Forget(first, last);
        for (const auto& run : state.Allow(first, last)) {
            tableRuns.push_back(run);
            oldWork.Add(run.first, run.second, recorder.OpenSerial());
            any = true;
        }
    }
    if (!any) return;
    refusedKeys.clear();
    clears.store(nextClears(), std::memory_order_release);
}

void GuestMirror::Refuse(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, Recorder& recorder) {
    GuestMemory::AssertGpuLockHeld("guest mirror refusal");
    std::lock_guard lock(mutex);
    if (closed) return;
    refuseRuns(runs, recorder);
}

bool GuestMirror::FirstRefusal(std::uint64_t key) {
    std::lock_guard lock(mutex);
    if (refusedKeys.size() >= 4096u) refusedKeys.clear();
    return refusedKeys.emplace(key, true).second;
}

GuestMirror::Arming GuestMirror::arm(std::uint64_t begin, std::uint64_t end) {
    GuestPushPages pages;
    const auto held = [&] { return pages.ArmingHeld(begin, static_cast<std::size_t>(end - begin)); };
    auto arming = Arming::Refused;
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (held()) return Arming::Held;
        arming = armNow(pages, begin, end);
        if (arming == Arming::Armed) return arming;
    }
    return held() ? Arming::Held : arming;
}

GuestMirror::Arming GuestMirror::armNow(GuestPushPages& pages, std::uint64_t begin, std::uint64_t end) {
    const auto size = static_cast<std::size_t>(end - begin);
    const auto unarmed = [&] { return GuestArena::GuestArenaArmingOutlook_nid_no_patch(static_cast<std::uintptr_t>(begin), size) != GuestArena::ArmingOutlook::Never ? Arming::Postponed : Arming::Refused; };
    if (subscription == nullptr) {
        if (!pages.Arm(begin, size)) return unarmed();
        subscription = std::make_unique<PushSubscription>();
    }
    if (!subscription->Live()) return Arming::Refused;
    const bool armed = subscription->HoldAndArm(pages, begin, end);
    if (afterArmForTests) afterArmForTests();
    if (!GuestHasOneView(begin, end)) return Arming::Refused;
    if (subscription->Cover(pages, begin, end) == PushCoverage::Trapped) return Arming::Armed;
    return armed ? Arming::Postponed : unarmed();
}

void GuestMirror::putOff(std::uint64_t block, Arming arming, Recorder& recorder) {
    ++(arming == Arming::Held ? statistics.heldArms : statistics.postponedArms);
    retire(block, recorder);
    waits.PutOff(block, milliseconds());
    tableChanges.emplace_back(block, ShaderRecompiler::BdaAbi::MirrorRefused);
    if (state.PutOff(block)) GuestArena::GuestArenaAwaitArmingEnds_nid_no_patch(1);
}

void GuestMirror::takeBack(std::uint64_t block) {
    if (!state.Waiting(block)) return;
    tableChanges.emplace_back(block, GuestMirrorTable::NotResident);
    if (state.TakeBack(block)) GuestArena::GuestArenaAwaitArmingEnds_nid_no_patch(-1);
}

void GuestMirror::takeEnds() {
    auto& log = armingEnds();
    const auto lost = log.lost.load(std::memory_order_acquire);
    if (lost == endsLost && log.noted.load(std::memory_order_acquire) == endsTaken) return;
    endsRead.clear();
    endsRead.reserve(EndsKept);
    std::uint64_t noted = 0;
    {
        const std::lock_guard lock(log.mutex);
        noted = log.noted.load(std::memory_order_relaxed);
        if (lost != endsLost || noted - endsTaken > EndsKept) endsRead.emplace_back(static_cast<std::uintptr_t>(base), static_cast<std::uintptr_t>(base + bytes));
        else for (auto at = endsTaken; at < noted; ++at) endsRead.push_back(log.ends[at % EndsKept]);
    }
    for (const auto& [begin, end] : endsRead) {
        const auto from = std::max<std::uint64_t>(begin, base);
        const auto to = std::min<std::uint64_t>(end, base + bytes);
        if (from < to) waits.Ended((from - base) / Block, (to - 1u - base) / Block);
    }
    endsTaken = noted;
    endsLost = lost;
}

void GuestMirror::wakeWaiting() {
    takeEnds();
    if (waits.Size() == 0) return;
    const auto now = milliseconds();
    for (const auto block : waits.Due(now, WakesPerService)) {
        const auto begin = static_cast<std::uintptr_t>(base + block * Block);
        const auto size = static_cast<std::size_t>(Block);
        if (GuestArena::GuestArenaArmingHeld_nid_no_patch(begin, size) || GuestArena::GuestArenaArmingOutlook_nid_no_patch(begin, size) == GuestArena::ArmingOutlook::AfterUse) {
            waits.AwaitEnd(block, now);
            continue;
        }
        const auto wake = waits.Free(block, now);
        if (wake == GuestMirrorWaits::Wake::CheckAgain) continue;
        if (wake == GuestMirrorWaits::Wake::Missed && statistics.missedEnds++ == 0) std::fprintf(stderr, "[gpu] guest mirror: a waiting block was found free without a notice that its wait ended; it is used again\n");
        takeBack(block);
        waits.Woken(block, now);
        ++statistics.woken;
    }
}

void GuestMirror::noteUnrecorded(const Unrecorded& lost) {
    std::lock_guard lock(unrecordedMutex);
    anyUnrecorded.store(true, std::memory_order_release);
    unrecorded.clearTable = unrecorded.clearTable || lost.clearTable;
    for (const auto& [block, pages] : lost.pages) unrecorded.pages[block] |= pages;
    unrecorded.entries.insert(unrecorded.entries.end(), lost.entries.begin(), lost.entries.end());
    unrecorded.runs.insert(unrecorded.runs.end(), lost.runs.begin(), lost.runs.end());
}

void GuestMirror::redoUnrecorded(Work& work) {
    if (!anyUnrecorded.load(std::memory_order_acquire)) return;
    Unrecorded lost;
    {
        std::lock_guard lock(unrecordedMutex);
        std::swap(lost, unrecorded);
        anyUnrecorded.store(false, std::memory_order_release);
    }
    timelineAwaited = 0;
    for (const auto& [block, pages] : lost.pages) work.pages[block] |= pages;
    for (const auto block : lost.entries) tableChanges.emplace_back(block, state.DeviceEntry(block));
    tableRuns.insert(tableRuns.end(), lost.runs.begin(), lost.runs.end());
    if (!lost.clearTable) return;
    work.clearTable = true;
    const auto refused = state.RefusedRuns(0, state.Blocks() - 1u);
    tableRuns.insert(tableRuns.end(), refused.begin(), refused.end());
    for (const auto block : state.ResidentWithin(0, state.Blocks() - 1u)) tableChanges.emplace_back(block, state.DeviceEntry(block));
    for (const auto block : state.WaitingWithin(0, state.Blocks() - 1u)) tableChanges.emplace_back(block, state.DeviceEntry(block));
}

void GuestMirror::uploadPages(Work& work, Recorder& recorder) {
    if (subscription == nullptr) return;
    for (const auto& dirty : subscription->TakeDirtyPages()) {
        if (const auto block = state.BlockOf(dirty.block * Block); block.has_value()) work.pages[*block] |= dirty.pages;
    }
    for (const auto& [block, pages] : work.pages) {
        const auto blockAddress = base + block * Block;
        if (state.StateOf(block) != GuestMirrorTable::State::Resident) continue;
        for (std::uint32_t page = 0; page < Block / Page;) {
            if ((pages & (1u << page)) == 0u) {
                ++page;
                continue;
            }
            auto last = page;
            while (last + 1u < Block / Page && (pages & (1u << (last + 1u))) != 0u) ++last;
            const auto begin = blockAddress + page * Page;
            const auto end = blockAddress + (last + 1u) * Page;
            page = last + 1u;
            if (const auto arming = arm(begin, end); arming != Arming::Armed) {
                if (arming != Arming::Refused) {
                    putOff(block, arming, recorder);
                } else {
                    const std::array run{std::pair{blockAddress, blockAddress + Block}};
                    refuseRuns(run, recorder);
                }
                break;
            }
            const auto at = work.staged.size();
            work.staged.resize(at + static_cast<std::size_t>(end - begin));
            if (GuestMemory::CopyMapped(begin, std::span<std::byte>(work.staged.data() + at, static_cast<std::size_t>(end - begin))) != GuestMemory::Compare::Equal) {
                work.staged.resize(at);
                retire(block, recorder);
                break;
            }
            work.copies.push_back({at, begin - base, end - begin});
            ++statistics.pageUploads;
            statistics.pageBytes += end - begin;
        }
    }
}

void GuestMirror::noteBindFailure(const std::exception& error) {
    if (dynamic_cast<const HeapMirrorSlabRefused*>(&error) != nullptr) {
        bindPausedUntil = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        return;
    }
    if (std::exchange(bindFailed, true)) return;
    if (!stopping.load(std::memory_order_acquire)) std::fprintf(stderr, "[gpu] guest mirror: %s; no more blocks are made resident\n", error.what());
}

void GuestMirror::unbindsFailed(std::span<const std::pair<std::uint64_t, std::uint32_t>> unbinds) {
    if (unbinds.empty()) return;
    for (const auto& [block, slot] : unbinds) state.UnbindFailed(block);
    unbindPausedUntil = std::chrono::steady_clock::now() + UnbindRetryPause;
}

void GuestMirror::noteQueue(bool sparseQueue) {
    if (sparseQueue) ++statistics.sparseQueueSubmits;
    else ++statistics.graphicsQueueSubmits;
    if (std::exchange(queueReported, true)) return;
    if (sparseQueue) std::fprintf(stderr, "[gpu] guest mirror: sparse binds go to the device's sparse queue (family %u)\n", context.sparseFamily);
    else std::fprintf(stderr, "[gpu] guest mirror: sparse binds go to the graphics queue under the device lock\n");
}

void GuestMirror::bindOrdered(Recorder& recorder, std::vector<std::pair<std::uint64_t, std::uint32_t>>& binds) {
    std::vector<VkSparseMemoryBind> sparse;
    sparse.reserve(binds.size());
    std::size_t taken = 0;
    try {
        for (const auto& [block, slot] : binds) {
            blocks[slot] = TakeResidentBlock(*memory);
            ++taken;
            sparse.push_back({block * Block, Block, blocks[slot].memory, blocks[slot].offset, 0});
        }
        const auto value = timelineValue + 1u;
        const bool own = SubmitResidentBinds(context, buffer, sparse, {nullptr, timeline, value, graphicsQueueBindsForTests.load(std::memory_order_relaxed)});
        timelineValue = value;
        noteQueue(own);
    } catch (const std::exception& error) {
        for (std::size_t index = 0; index < binds.size(); ++index) {
            const auto [block, slot] = binds[index];
            if (index < taken) PutResidentBlock(*memory, blocks[slot]);
            blocks[slot] = {};
            state.BindFailed(block);
            ReturnGuestMirrorBytes(Block);
            reservedBytes -= Block;
        }
        noteBindFailure(error);
        return;
    }
    for (const auto& [block, slot] : binds) state.Bound(block);
    statistics.orderedBinds += binds.size();
    static_cast<void>(recorder);
}

void GuestMirror::schedule(Recorder& recorder) {
    if (!timelineTried && recorder.HasTimeline()) {
        timelineTried = true;
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        const VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO, &type};
        if (context.Function<PFN_vkCreateSemaphore>("vkCreateSemaphore")(context.device, &info, nullptr, &timeline) != VK_SUCCESS) timeline = VK_NULL_HANDLE;
    }
    Job job;
    if (std::chrono::steady_clock::now() >= unbindPausedUntil) {
        for (const auto& retired : state.TakeRetired(recorder.CompletedThrough())) job.unbinds.emplace_back(retired.block, retired.slot);
    }
    std::vector<std::pair<std::uint64_t, std::uint32_t>> binds;
    std::size_t unserved = 0;
    const bool paused = bindFailed || std::chrono::steady_clock::now() < bindPausedUntil;
    for (const auto block : state.Requests()) {
        if (paused) {
            static_cast<void>(state.Retire(block, 0));
            continue;
        }
        const auto begin = base + block * Block;
        if (oldWork.Awaits(block, recorder.CompletedThrough())) continue;
        if (GuestArena::GuestArenaArmingHeld_nid_no_patch(static_cast<std::uintptr_t>(begin), static_cast<std::size_t>(Block))) {
            putOff(block, Arming::Held, recorder);
            continue;
        }
        if (state.FreeSlots() == 0 || !TakeGuestMirrorBytes(Block)) {
            ++unserved;
            continue;
        }
        const auto arming = RegisteredReadableCovers(begin, static_cast<std::size_t>(Block)) ? arm(begin, begin + Block) : Arming::Armed;
        if (arming != Arming::Armed) {
            ReturnGuestMirrorBytes(Block);
            if (arming != Arming::Refused) {
                putOff(block, arming, recorder);
                continue;
            }
            const std::array run{std::pair{begin, begin + Block}};
            refuseRuns(run, recorder);
            continue;
        }
        binds.emplace_back(block, *state.Bind(block));
        reservedBytes += Block;
    }
    if (!binds.empty() && timeline != VK_NULL_HANDLE) {
        bindOrdered(recorder, binds);
    } else {
        statistics.threadBinds += binds.size();
        job.binds = std::move(binds);
    }
    const auto demand = static_cast<std::size_t>((TakeGuestMirrorDemand() + Block - 1u) / Block);
    const auto wanted = std::max(unserved, demand);
    const auto freeing = state.Freeing();
    for (std::size_t evicted = 0; evicted < std::min(wanted > freeing ? wanted - freeing : std::size_t{0}, EvictionsPerService); ++evicted) {
        const auto oldest = state.Oldest(recorder.OpenSerial());
        if (!oldest.has_value()) break;
        retire(*oldest, recorder);
        ++statistics.evicted;
    }
    if (job.binds.empty() && job.unbinds.empty()) return;
    jobs.push_back(std::move(job));
    wake.notify_one();
}

void GuestMirror::fillBound(Work& work, Recorder& recorder) {
    for (const auto block : state.BoundBlocks()) {
        const auto begin = base + block * Block;
        const auto end = begin + Block;
        if (state.Refused(block)) {
            retire(block, recorder);
            continue;
        }
        if (oldWork.Awaits(block, recorder.CompletedThrough())) continue;
        if (Recorder::SnapshotWriteOverlaps(begin, static_cast<std::size_t>(Block))) {
            const std::array run{std::pair{begin, end}};
            refuseRuns(run, recorder);
            continue;
        }
        if (!RegisteredReadableCovers(begin, static_cast<std::size_t>(Block))) {
            retire(block, recorder);
            continue;
        }
        const auto arming = arm(begin, end);
        if (arming == Arming::Held || arming == Arming::Postponed) {
            putOff(block, arming, recorder);
            continue;
        }
        if (arming == Arming::Refused) {
            const std::array run{std::pair{begin, end}};
            refuseRuns(run, recorder);
            continue;
        }
        const auto at = work.staged.size();
        work.staged.resize(at + static_cast<std::size_t>(Block));
        if (GuestMemory::CopyMapped(begin, std::span<std::byte>(work.staged.data() + at, static_cast<std::size_t>(Block))) != GuestMemory::Compare::Equal) {
            work.staged.resize(at);
            retire(block, recorder);
            continue;
        }
        work.copies.push_back({at, begin - base, Block});
        work.pages[block] = AllPages;
        state.Fill(block, recorder.OpenSerial());
        tableChanges.emplace_back(block, state.Entry(block));
        statistics.fillBytes += Block;
    }
}

void GuestMirror::record(Work& work, Recorder& recorder) {
    if (!work.clearTable && work.copies.empty() && tableChanges.empty() && tableRuns.empty() && timelineAwaited == timelineValue) return;
    std::shared_ptr<Buffer> staging;
    if (!work.staged.empty()) {
        staging = ResidentStaging(context, work.staged.size());
        std::memcpy(staging->Bytes().data(), work.staged.data(), work.staged.size());
    }
    std::sort(tableRuns.begin(), tableRuns.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> runs;
    for (const auto& run : tableRuns) {
        if (!runs.empty() && run.first <= runs.back().second + 1u) runs.back().second = std::max(runs.back().second, run.second);
        else runs.push_back(run);
    }
    struct Fill {
        std::uint64_t firstBlock = 0;
        std::uint64_t lastBlock = 0;
        std::uint32_t value = 0;
    };
    std::vector<Fill> fills;
    for (const auto& [first, last] : runs) {
        auto next = first;
        for (const auto& [refusedFirst, refusedLast] : state.RefusedRuns(first, last)) {
            if (next < refusedFirst) fills.push_back({next, refusedFirst - 1u, GuestMirrorTable::NotResident});
            fills.push_back({refusedFirst, refusedLast, ShaderRecompiler::BdaAbi::MirrorRefused});
            next = refusedLast + 1u;
        }
        if (next <= last) fills.push_back({next, last, GuestMirrorTable::NotResident});
        for (const auto block : state.ResidentWithin(first, last)) tableChanges.emplace_back(block, state.DeviceEntry(block));
        for (const auto block : state.WaitingWithin(first, last)) tableChanges.emplace_back(block, state.DeviceEntry(block));
    }
    std::sort(tableChanges.begin(), tableChanges.end(), [](const auto& left, const auto& right) { return left.first < right.first; });
    std::vector<std::pair<std::uint64_t, std::uint32_t>> latest;
    for (const auto& change : tableChanges) {
        if (!latest.empty() && latest.back().first == change.first) latest.back() = change;
        else latest.push_back(change);
    }
    for (auto& change : latest) change.second = state.DeviceEntry(change.first);
    Unrecorded batch{work.pages, {}, runs, work.clearTable};
    for (const auto& change : latest) batch.entries.push_back(change.first);
    recorder.OnDiscard([mirror = weak_from_this(), batch = std::move(batch)] {
        if (const auto held = mirror.lock(); held != nullptr) held->noteUnrecorded(batch);
    });
    const auto commands = recorder.Commands();
    if (timelineAwaited != timelineValue) {
        recorder.WaitBeforeNextSubmit(timeline, timelineValue);
        timelineAwaited = timelineValue;
    }
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    const auto order = [&] { RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_TRANSFER_WRITE_BIT); };
    if (work.clearTable) {
        context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, table->Handle(), 0, VK_WHOLE_SIZE, 0);
        if (!fills.empty() || !latest.empty()) order();
    }
    if (staging != nullptr) CopyBuffer(context, commands, staging->Handle(), buffer, work.copies);
    for (const auto& [first, last, value] : fills) context.Function<PFN_vkCmdFillBuffer>("vkCmdFillBuffer")(commands, table->Handle(), first * sizeof(std::uint32_t), (last - first + 1u) * sizeof(std::uint32_t), value);
    if (!fills.empty() && !latest.empty()) order();
    const auto update = context.Function<PFN_vkCmdUpdateBuffer>("vkCmdUpdateBuffer");
    std::vector<std::uint32_t> run;
    for (std::size_t index = 0; index < latest.size();) {
        auto last = index;
        run.assign(1, latest[index].second);
        while (last + 1 < latest.size() && latest[last + 1].first == latest[last].first + 1u && run.size() < 16384u) {
            ++last;
            run.push_back(latest[last].second);
        }
        update(commands, table->Handle(), latest[index].first * sizeof(std::uint32_t), run.size() * sizeof(std::uint32_t), run.data());
        index = last + 1;
    }
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, MirrorReads);
    recorder.MarkCovered(MirrorReads);
    if (staging != nullptr) recorder.Keep(std::move(staging));
    tableChanges.clear();
    tableRuns.clear();
}

void GuestMirror::recordAll(Work& work, Recorder& recorder, bool service) {
    try {
        if (service) uploadPages(work, recorder);
        schedule(recorder);
        fillBound(work, recorder);
        record(work, recorder);
    } catch (...) {
        noteUnrecorded({work.pages, {}, {}, work.clearTable});
        throw;
    }
}

void GuestMirror::Service(Recorder& recorder) {
    GuestMemory::AssertGpuLockHeld("guest mirror service");
    RecordHeldImportUses(context, recorder);
    {
        std::lock_guard lock(mutex);
        if (closed) return;
        hitStamp = recorder.OpenSerial();
    }
    std::lock_guard lock(mutex);
    oldWork.Complete(recorder.CompletedThrough());
    Work work;
    work.clearTable = !std::exchange(tableCleared, true);
    refuseNoted(recorder);
    redoUnrecorded(work);
    dropUnreadable(recorder);
    dropAliased(recorder);
    wakeWaiting();
    recordAll(work, recorder, true);
    if (profiled()) report();
}

void GuestMirror::dropUnreadable(Recorder& recorder) {
    const auto generation = GuestAllocations::GuestAllocationsGeneration_nid_postfix();
    if (std::exchange(mappingGeneration, generation) == generation || state.ResidentBlocks() == 0) return;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> covered;
    const auto lease = GuestAllocations::GuestAllocationsAcquireRegistered_nid_postfix();
    covered.reserve(lease.size());
    for (const auto& range : lease) {
        if (range != nullptr && range->HostReadable()) covered.emplace_back(range->address, range->address + range->bytes);
    }
    for (const auto block : state.ResidentOutside(covered)) retire(block, recorder);
}

void GuestMirror::dropAliased([[maybe_unused]] Recorder& recorder) {
#ifndef _WIN32
    const auto serial = GuestAliasSerial();
    if (std::exchange(aliasSerial, serial) == serial) return;
    std::vector<std::pair<std::uint64_t, std::uint64_t>> aliased;
    for (const auto block : state.ResidentOutside({})) {
        const auto begin = base + block * Block;
        if (!GuestHasOneView(begin, begin + Block)) aliased.emplace_back(begin, begin + Block);
    }
    refuseRuns(aliased, recorder);
#endif
}

std::vector<std::pair<std::uint64_t, std::uint64_t>> GuestMirror::lostRuns(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs) const {
    std::vector<std::pair<std::uint64_t, std::uint64_t>> pages;
    std::lock_guard lock(mutex);
    if (closed) return pages;
    for (const auto& [begin, end] : runs) {
        if (!Contains(begin, end)) continue;
        for (auto block = (begin - base) / Block; block <= (end - 1u - base) / Block; ++block) {
            if (state.StateOf(block) == GuestMirrorTable::State::Resident) continue;
            const auto blockAddress = base + block * Block;
            const auto from = std::max(begin, blockAddress) / Page * Page;
            const auto to = (std::min(end, blockAddress + Block) + Page - 1u) / Page * Page;
            pages.emplace_back(from, to);
        }
    }
    std::sort(pages.begin(), pages.end());
    std::vector<std::pair<std::uint64_t, std::uint64_t>> lost;
    for (const auto& run : pages) {
        if (!lost.empty() && run.first <= lost.back().second) lost.back().second = std::max(lost.back().second, run.second);
        else lost.push_back(run);
    }
    return lost;
}

void GuestMirror::copyLost(std::span<const std::pair<std::uint64_t, std::uint64_t>> lost, Recorder& recorder) {
    std::vector<std::byte> staged;
    std::vector<VkBufferCopy> copies;
    for (const auto& [begin, end] : lost) {
        for (auto at = begin; at < end; at += Page) {
            const auto offset = staged.size();
            staged.resize(offset + static_cast<std::size_t>(Page));
            if (GuestMemory::CopyMapped(at, std::span<std::byte>(staged.data() + offset, static_cast<std::size_t>(Page))) != GuestMemory::Compare::Equal) {
                staged.resize(offset);
                continue;
            }
            if (!copies.empty() && copies.back().dstOffset + copies.back().size == at - base) copies.back().size += Page;
            else copies.push_back({offset, at - base, Page});
        }
    }
    if (copies.empty()) return;
    auto staging = ResidentStaging(context, staged.size());
    std::memcpy(staging->Bytes().data(), staged.data(), staged.size());
    const auto commands = recorder.Commands();
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_HOST_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT);
    CopyBuffer(context, commands, staging->Handle(), buffer, copies);
    RecordMemoryBarrier(context, commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_TRANSFER_WRITE_BIT, MirrorReads);
    recorder.Keep(std::move(staging));
}

bool GuestMirror::Settle(std::span<const std::pair<std::uint64_t, std::uint64_t>> runs, Recorder& recorder) {
    for (bool waited = false;; waited = true) {
        Service(recorder);
        const auto lost = lostRuns(runs);
        if (std::ranges::any_of(lost, [&](const auto& run) { return recorder.PendingWriteOverlaps(run.first, static_cast<std::size_t>(run.second - run.first)); })) {
            recorder.Sync();
            continue;
        }
        if (!lost.empty()) copyLost(lost, recorder);
        return waited;
    }
}

bool GuestMirror::Serve(std::uint64_t begin, std::uint64_t end, Recorder& recorder) {
    if (!Contains(begin, end) || anyUnrecorded.load(std::memory_order_acquire)) return false;
    std::lock_guard lock(mutex);
    if (closed || GuestMirrorUse::Current() == nullptr || end - begin > state.Slots() * Block / 4u) return false;
    const auto first = (begin - base) / Block;
    const auto last = (end - 1u - base) / Block;
    const auto missing = [&] {
        bool any = false;
        for (auto block = first; block <= last; ++block) {
            if (state.Entry(block) != GuestMirrorTable::NotResident) continue;
            any = true;
            static_cast<void>(state.Request(block));
        }
        return any;
    };
    if (!state.ResidentRange(begin, end) && !state.Joinable(first, last)) return false;
    if (missing()) {
        if (timeline == VK_NULL_HANDLE && timelineTried) {
            ++statistics.missedViews;
            return false;
        }
        Work work;
        recordAll(work, recorder, false);
        if (missing()) {
            ++statistics.missedViews;
            return false;
        }
        ++statistics.firstUses;
    }
    if (!pin(first, last)) return false;
    const auto stamp = recorder.OpenSerial();
    for (auto block = first; block <= last; ++block) state.Touch(block, stamp);
    ++statistics.served;
    return true;
}

bool GuestMirror::ServeReused(std::uint64_t begin, std::uint64_t end, Recorder& recorder) {
    if (!Contains(begin, end) || anyUnrecorded.load(std::memory_order_acquire)) return false;
    std::lock_guard lock(mutex);
    if (closed || !state.ResidentRange(begin, end) || !pin((begin - base) / Block, (end - 1u - base) / Block)) return false;
    const auto stamp = recorder.OpenSerial();
    for (auto block = (begin - base) / Block; block <= (end - 1u - base) / Block; ++block) state.Touch(block, stamp);
    ++statistics.reused;
    return true;
}

bool GuestMirror::EnsureCurrent(Recorder& recorder, std::uint64_t address, std::uint64_t bytes) {
    if (bytes == 0 || bytes > std::numeric_limits<std::uint64_t>::max() - address) return false;
    Service(recorder);
    return Serve(address, address + bytes, recorder);
}

void GuestMirror::NoteHits(std::span<const std::uint32_t> hits) {
    std::lock_guard lock(mutex);
    if (closed) return;
    statistics.shaderHits += hits.size();
    for (const auto block : hits) {
        if (block < state.Blocks()) state.Touch(block, hitStamp);
    }
}

bool GuestMirror::submit(const Job& job) {
    std::vector<VkSparseMemoryBind> binds;
    binds.reserve(job.binds.size() + job.unbinds.size());
    for (const auto& [block, slot] : job.unbinds) binds.push_back({block * Block, Block, VK_NULL_HANDLE, 0, 0});
    std::vector<std::uint32_t> taken;
    try {
        for (const auto& [block, slot] : job.binds) {
            blocks[slot] = TakeResidentBlock(*memory);
            taken.push_back(slot);
            binds.push_back({block * Block, Block, blocks[slot].memory, blocks[slot].offset, 0});
        }
        return SubmitResidentBinds(context, buffer, binds, {&stopping, VK_NULL_HANDLE, 0, graphicsQueueBindsForTests.load(std::memory_order_relaxed)});
    } catch (const SparseBindUnconfirmed&) {
        throw;
    } catch (...) {
        for (const auto slot : taken) {
            PutResidentBlock(*memory, blocks[slot]);
            blocks[slot] = {};
        }
        throw;
    }
}

void GuestMirror::binder() {
    for (;;) {
        Job job;
        {
            std::unique_lock lock(mutex);
            wake.wait(lock, [&] { return stopping || !jobs.empty(); });
            if (stopping) return;
            job = std::move(jobs.front());
            jobs.pop_front();
            ++jobsRunning;
        }
        bool done = true;
        bool own = false;
        bool unconfirmed = false;
        try {
            own = submit(job);
        } catch (const std::exception& error) {
            done = false;
            unconfirmed = dynamic_cast<const SparseBindUnconfirmed*>(&error) != nullptr;
            const std::lock_guard lock(mutex);
            noteBindFailure(error);
        }
        std::lock_guard lock(mutex);
        if (done) noteQueue(own);
        for (const auto& [block, slot] : job.binds) {
            if (done) {
                state.Bound(block);
                continue;
            }
            if (unconfirmed) {
                state.BindUnconfirmed(block);
                continue;
            }
            state.BindFailed(block);
            ReturnGuestMirrorBytes(Block);
            reservedBytes -= Block;
        }
        if (done) {
            for (const auto& [block, slot] : job.unbinds) {
                PutResidentBlock(*memory, blocks[slot]);
                blocks[slot] = {};
                state.Unbound(block);
                ReturnGuestMirrorBytes(Block);
                reservedBytes -= Block;
            }
        }
        if (!done) unbindsFailed(job.unbinds);
        --jobsRunning;
        idle.notify_all();
    }
}

void GuestMirror::report() {
    const auto now = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
    if (reportedAt == 0) reportedAt = now;
    if (now - reportedAt < 10u) return;
    reportedAt = now;
    const auto counts = state.Totals();
    ProfilePrint_nid_no_patch("[guest-mirror] (cumulative) %zu blocks resident of %u slots, %llu requested, %llu filled (%.1f MiB), %llu pages uploaded (%.1f MiB), %llu retired, %llu evicted, %llu blocks refused, %llu allowed again, %llu arms held, %llu arms put off, %llu blocks waiting, %llu woken, %llu woken without notice, %llu views deferred, %llu served, %llu views missed, %llu shader misses\n",
        state.ResidentBlocks(), state.Slots(), static_cast<unsigned long long>(counts.requested), static_cast<unsigned long long>(counts.filled), statistics.fillBytes / 1048576.0,
        static_cast<unsigned long long>(statistics.pageUploads), statistics.pageBytes / 1048576.0, static_cast<unsigned long long>(counts.retired), static_cast<unsigned long long>(statistics.evicted),
        static_cast<unsigned long long>(counts.refused), static_cast<unsigned long long>(counts.allowed), static_cast<unsigned long long>(statistics.heldArms), static_cast<unsigned long long>(statistics.postponedArms), static_cast<unsigned long long>(state.WaitingBlocks()), static_cast<unsigned long long>(statistics.woken), static_cast<unsigned long long>(statistics.missedEnds), static_cast<unsigned long long>(statistics.deferredViews), static_cast<unsigned long long>(statistics.served), static_cast<unsigned long long>(statistics.missedViews), static_cast<unsigned long long>(statistics.shaderMisses));
}

}
