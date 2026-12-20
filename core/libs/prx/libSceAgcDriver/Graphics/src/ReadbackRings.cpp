#include "prx/libSceAgcDriver/Graphics/include/ReadbackRings.hpp"
#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/RuntimeSwitches.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <utility>
#include <vector>

namespace AgcDriver::Graphics::ReadbackRings {

namespace {

constexpr std::uint32_t PromoteAfter = 3;
constexpr std::uint32_t ProbeEvery = 32;
constexpr std::size_t MaxEntries = 256;
constexpr std::uint64_t FlipWindow = 3;
#ifdef _WIN32
constexpr bool IsWindows = true;
#else
constexpr bool IsWindows = false;
#endif

struct Entry {
    std::uint64_t begin = 0;
    std::uint64_t end = 0;
    std::uint64_t lastUse = 0;
    std::uint64_t armedFlip = 0;
    std::uint32_t streak = 0;
    std::uint32_t storesSinceProbe = 0;
    bool armed = false;
    bool promoted = false;
    bool probing = false;
    bool storeDecided = false;
};

struct Table {
    std::mutex mutex;
    std::vector<Entry> entries;
    std::uint64_t clock = 0;
};

Table& Rings() {
    static auto* table = new Table;
    return *table;
}

std::atomic<std::uint32_t> probeEvery{ProbeEvery};
std::atomic<std::uint64_t> resolves{0};
std::atomic<std::uint64_t> promotions{0};
std::atomic<std::uint64_t> demotions{0};
std::atomic<std::uint64_t> eagerStores{0};
std::atomic<std::uint64_t> probes{0};
std::atomic<std::uint64_t> tracked{0};

Entry* find(Table& table, std::uint64_t begin, std::uint64_t end) {
    const auto found = std::find_if(table.entries.begin(), table.entries.end(), [&](const Entry& entry) { return entry.begin == begin && entry.end == end; });
    return found != table.entries.end() ? &*found : nullptr;
}

Entry& findOrAdd(Table& table, std::uint64_t begin, std::uint64_t end) {
    if (auto* entry = find(table, begin, end)) return *entry;
    if (table.entries.size() >= MaxEntries) {
        const auto older = [](const Entry& left, const Entry& right) { return left.lastUse < right.lastUse; };
        auto victim = table.entries.end();
        for (auto it = table.entries.begin(); it != table.entries.end(); ++it) {
            if (!it->promoted && (victim == table.entries.end() || older(*it, *victim))) victim = it;
        }
        if (victim == table.entries.end()) victim = std::min_element(table.entries.begin(), table.entries.end(), older);
        *victim = Entry{};
        victim->begin = begin;
        victim->end = end;
        return *victim;
    }
    table.entries.push_back(Entry{begin, end});
    tracked.store(table.entries.size(), std::memory_order_relaxed);
    return table.entries.back();
}

void demote(Entry& entry) {
    entry.promoted = false;
    entry.probing = false;
    entry.streak = 0;
    demotions.fetch_add(1, std::memory_order_relaxed);
}

bool consecutive(const Entry& entry, std::uint64_t flip) {
    return flip - entry.armedFlip <= FlipWindow;
}

}

bool Enabled() {
#ifdef _WIN32
    return RuntimeSwitches::Set(RuntimeSwitch::ReadbackRings);
#else
    return false;
#endif
}

Decision AtLabel(std::uint64_t begin, std::uint64_t end, bool alreadyTrapped, std::uint64_t flip) {
    if (end <= begin || !Enabled()) return Decision::Trap;
    auto& table = Rings();
    std::lock_guard lock(table.mutex);
    auto& entry = findOrAdd(table, begin, end);
    entry.lastUse = ++table.clock;
    entry.storeDecided = false;
    if (entry.armed && alreadyTrapped) {
        if (entry.probing && !consecutive(entry, flip)) demote(entry);
        return Decision::Trap;
    }
    if (entry.armed) {
        if (entry.probing) demote(entry);
        entry.streak = 0;
    }
    if (entry.promoted && entry.storesSinceProbe < probeEvery.load(std::memory_order_relaxed)) {
        entry.armed = false;
        entry.storeDecided = true;
        return Decision::Store;
    }
    if (entry.promoted) {
        entry.probing = true;
        entry.storesSinceProbe = 0;
        probes.fetch_add(1, std::memory_order_relaxed);
    }
    entry.armed = true;
    entry.armedFlip = flip;
    return Decision::Trap;
}

void Hit(std::uint64_t begin, std::uint64_t end, std::uint64_t flip, bool read) {
    resolves.fetch_add(1, std::memory_order_relaxed);
    if (end <= begin || !Enabled()) return;
    auto& table = Rings();
    std::lock_guard lock(table.mutex);
    for (auto& entry : table.entries) {
        if (!entry.armed || entry.begin != begin || entry.end != end) continue;
        entry.armed = false;
        const bool inRow = read && consecutive(entry, flip);
        if (entry.probing) {
            entry.probing = false;
            if (!inRow) demote(entry);
            continue;
        }
        entry.streak = inRow ? entry.streak + 1 : 0;
        if (entry.promoted || entry.streak < PromoteAfter) continue;
        entry.promoted = true;
        entry.storesSinceProbe = 0;
        promotions.fetch_add(1, std::memory_order_relaxed);
    }
}

void Stored(std::uint64_t begin, std::uint64_t end) {
    if (end <= begin || !Enabled()) return;
    auto& table = Rings();
    std::lock_guard lock(table.mutex);
    auto* entry = find(table, begin, end);
    if (entry == nullptr || !entry->promoted || !std::exchange(entry->storeDecided, false)) return;
    ++entry->storesSinceProbe;
    eagerStores.fetch_add(1, std::memory_order_relaxed);
}

void Rearm(std::uint64_t begin, std::uint64_t end, std::uint64_t flip) {
    if (end <= begin || !Enabled()) return;
    auto& table = Rings();
    std::lock_guard lock(table.mutex);
    if (auto* entry = find(table, begin, end)) {
        entry->armed = true;
        entry->probing = false;
        entry->armedFlip = flip;
    }
}

void StillTrapped(std::uint64_t begin, std::uint64_t end, std::uint64_t flip) {
    if (end <= begin || !Enabled()) return;
    auto& table = Rings();
    std::lock_guard lock(table.mutex);
    auto* entry = find(table, begin, end);
    if (entry != nullptr && entry->armed && entry->probing && !consecutive(*entry, flip)) demote(*entry);
}

void Disarm(std::uint64_t begin, std::uint64_t end) {
    if (end <= begin || !Enabled()) return;
    auto& table = Rings();
    std::lock_guard lock(table.mutex);
    if (auto* entry = find(table, begin, end)) {
        if (entry->probing) {
            entry->storesSinceProbe = probeEvery.load(std::memory_order_relaxed);
            probes.fetch_sub(1, std::memory_order_relaxed);
        }
        entry->armed = false;
        entry->probing = false;
        entry->streak = 0;
    }
}

bool Promoted(std::uint64_t begin, std::uint64_t end) {
    auto& table = Rings();
    std::lock_guard lock(table.mutex);
    const auto* entry = find(table, begin, end);
    return entry != nullptr && entry->promoted;
}

Totals Counts() {
    return {resolves.load(std::memory_order_relaxed), promotions.load(std::memory_order_relaxed), demotions.load(std::memory_order_relaxed), eagerStores.load(std::memory_order_relaxed), probes.load(std::memory_order_relaxed), tracked.load(std::memory_order_relaxed)};
}

void ReportProfile() {
    static const bool profile = IsWindows && std::getenv("APS5_PROFILE_DRAW") != nullptr;
    if (!profile) return;
    static std::atomic<std::int64_t> reported{0};
    const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    auto last = reported.load();
    if (nowMs - last < 10000 || !reported.compare_exchange_strong(last, nowMs)) return;
    const auto totals = Counts();
    AgcDriver::ProfilePrint_nid_no_patch("[buffers] readback rings: %llu label read traps resolved, %llu promoted, %llu demoted, %llu copied back eagerly, %llu probes, %llu ranges tracked\n", static_cast<unsigned long long>(totals.resolves), static_cast<unsigned long long>(totals.promoted), static_cast<unsigned long long>(totals.demoted), static_cast<unsigned long long>(totals.eagerStores), static_cast<unsigned long long>(totals.probes), static_cast<unsigned long long>(totals.tracked));
}

void SetProbeIntervalForTests(std::uint32_t stores) {
    probeEvery.store(stores != 0 ? stores : ProbeEvery, std::memory_order_relaxed);
}

void ResetForTests() {
    auto& table = Rings();
    std::lock_guard lock(table.mutex);
    table.entries.clear();
    table.clock = 0;
    for (auto* counter : {&resolves, &promotions, &demotions, &eagerStores, &probes, &tracked}) counter->store(0, std::memory_order_relaxed);
}

}
