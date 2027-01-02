#include "prx/libSceAgcDriver/Execution/include/ProfileOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/WaitMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelDeadlines.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/LabelWriters.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Queues/SubmissionRing.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Diagnostics.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/DeferredLabels.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Synchronization/SynchronizationStatistics.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/Pm4.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTrace.hpp"
#include "prx/libc/include/HostThreadLocal.hpp"
#include "prx/libc/include/general/LogMacros.hpp"
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#ifdef _WIN32
#include <windows.h>
#endif
#include "prx/libc/include/PreciseWait.hpp"
#include <algorithm>
#include <array>
#include <charconv>
#include <limits>
#include <optional>
#include <string_view>
#include <tuple>
#include <vector>

namespace AgcDriver::DriverDetail {

namespace {

std::uint64_t AwaitedAddress(std::span<const std::uint32_t> packet) {
    const auto bytes = Pm4::WaitAwaitedBytes(packet);
    return (packet[2] & (bytes == 8 ? ~7u : ~3u)) | (static_cast<std::uint64_t>(packet[3]) << 32u);
}

bool Readable(std::span<const std::uint32_t> packet) {
    return GuestMemory::Accessible(reinterpret_cast<const void*>(AwaitedAddress(packet)), Pm4::WaitAwaitedBytes(packet));
}

bool RememberedWaitSatisfied(std::span<const std::uint32_t> packet) {
    return Readable(packet) && Pm4::WaitSatisfiedUnchecked(packet);
}

bool Wide(std::span<const std::uint32_t> packet) {
    return ((packet[0] >> 8u) & 0xffu) == 0x93u;
}

constexpr std::size_t MaxPendingWaits = 64;

struct WaitRange {
    std::uint64_t mask, low, high;
    bool notEqual;
    std::uint64_t excluded;
};

std::optional<WaitRange> SatisfyingValues(std::span<const std::uint32_t> packet) {
    const bool wide = Wide(packet);
    const std::uint64_t reference = wide ? packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u) : packet[4];
    const std::uint64_t mask = wide ? packet[6] | (static_cast<std::uint64_t>(packet[7]) << 32u) : packet[5];
    constexpr auto top = std::numeric_limits<std::uint64_t>::max();
    switch (packet[1] & 7u) {
        case 1: if (reference == 0) return std::nullopt; return WaitRange{mask, 0, reference - 1, false, 0};
        case 2: return WaitRange{mask, 0, reference, false, 0};
        case 3: return WaitRange{mask, reference, reference, false, 0};
        case 4: return WaitRange{mask, 0, top, true, reference};
        case 5: return WaitRange{mask, reference, top, false, 0};
        case 6: if (reference == top) return std::nullopt; return WaitRange{mask, reference + 1, top, false, 0};
        default: return std::nullopt;
    }
}

bool Implies(std::span<const std::uint32_t> later, std::span<const std::uint32_t> earlier) {
    if (AwaitedAddress(later) != AwaitedAddress(earlier) || Pm4::WaitAwaitedBytes(later) != Pm4::WaitAwaitedBytes(earlier)) return false;
    const auto inner = SatisfyingValues(later);
    const auto outer = SatisfyingValues(earlier);
    if (!inner || !outer || inner->mask != outer->mask) return false;
    if (inner->low < outer->low || inner->high > outer->high) return false;
    if (!outer->notEqual) return true;
    if (inner->notEqual) return inner->excluded == outer->excluded;
    return outer->excluded < inner->low || outer->excluded > inner->high;
}

bool& PendingWaitsOverflowed() {
    struct OverflowTag {};
    return HostThreadLocal<bool, OverflowTag>();
}

bool LandsWaits(std::uint32_t queue) {
    static const bool allQueues = std::getenv("APS5_LAND_WAITS_ALL_QUEUES") != nullptr;
    return allQueues || queue != 0;
}

using WaitExitNames = std::array<std::array<char, 24>, SubmissionQueueEnd>;

constexpr WaitExitNames NameWaitExits(std::string_view prefix) {
    constexpr std::string_view digits = "0123456789abcdef";
    WaitExitNames names{};
    for (std::uint32_t queue = 0; queue < SubmissionQueueEnd; ++queue) {
        auto& name = names[queue];
        std::size_t length = 0;
        for (const char character : prefix) name[length++] = character;
        name[length++] = '0';
        name[length++] = 'x';
        if (queue >= 16) name[length++] = digits[queue >> 4u];
        name[length++] = digits[queue & 15u];
    }
    return names;
}

constexpr WaitExitNames RecorderWaitExits = NameWaitExits("recorder.queue_");
constexpr WaitExitNames StoreWaitExits = NameWaitExits("store.queue_");

const char* RecorderWaitExit(std::uint32_t writer) {
    return writer < RecorderWaitExits.size() ? RecorderWaitExits[writer].data() : "recorder.queue_other";
}

const char* StoreWaitExit(std::uint32_t writer) {
    return writer < StoreWaitExits.size() ? StoreWaitExits[writer].data() : "store.queue_other";
}

class WaitAttribution {
public:
    explicit WaitAttribution(bool landing) : trace(PerformanceTrace::Recording() ? PerformanceTrace::Thread() : nullptr), landing(landing) {
        if (trace != nullptr) begin = std::chrono::steady_clock::now();
    }

    WaitAttribution(const WaitAttribution&) = delete;
    WaitAttribution& operator=(const WaitAttribution&) = delete;

    ~WaitAttribution() {
        if (trace == nullptr || exit == nullptr) return;
        const char* scope = landing ? (blocked ? "Driver.LandingWait.blocked" : "Driver.LandingWait.entry") : (blocked ? "Driver.MemoryWait.blocked" : "Driver.MemoryWait.entry");
        trace->Add(scope, exit, begin, std::chrono::steady_clock::now());
    }

    void Blocked() { blocked = true; }
    void Exit(const char* name) { exit = name; }

private:
    TraceThread* trace;
    bool landing;
    bool blocked = false;
    const char* exit = nullptr;
    std::chrono::steady_clock::time_point begin{};
};

}

void PollSleep() {
    Graphics::Recorder::NoteParkSleep();
#ifdef _WIN32
    PreciseSleepWaitableTimerWithHandle(PreciseWaitThreadTimer(), 2000);
#else
    std::this_thread::sleep_for(std::chrono::microseconds(200));
#endif
}

bool OwnStoreRejects(std::span<const std::uint32_t> packet, std::uint64_t awaited, std::size_t bytes, std::uint32_t queue) {
    auto own = Graphics::Recorder::UnlandedOwnLabel(awaited, bytes, queue);
    auto& [low, high] = own.sinceCovered;
    if (own.mask == 0 && low.empty() && high.empty()) return false;
    const std::uint64_t memory = (Pm4::LoadLabel(awaited, bytes) & ~own.mask) | own.value;
    if (low.empty()) low.push_back(static_cast<std::uint32_t>(memory));
    if (high.empty()) high.push_back(static_cast<std::uint32_t>(memory >> 32u));
    return std::ranges::none_of(high, [&](std::uint64_t upper) {
        return std::ranges::any_of(low, [&](std::uint64_t lower) { return Pm4::WaitComparesValue(packet, upper << 32u | lower); });
    });
}

int ParseGpuWaitTimeoutMs(std::string_view text) noexcept {
    constexpr auto isSpace = [](char value) { return value == ' ' || value == '\t' || value == '\n' || value == '\r' || value == '\f' || value == '\v'; };
    while (!text.empty() && isSpace(text.front())) text.remove_prefix(1);
    while (!text.empty() && isSpace(text.back())) text.remove_suffix(1);
    if (!text.empty() && text.front() == '+') text.remove_prefix(1);
    if (text.empty()) return 1000;
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || value < 0) return 1000;
    return value;
}

std::int64_t WaitTimeoutWarningIntervalMs(int timeoutMs) noexcept {
    return static_cast<std::int64_t>(timeoutMs) * 10;
}

int Driver::waitTimeoutMs() {
    static const int value = [] { const char* text = std::getenv("APS5_GPU_WAIT_TIMEOUT_MS"); return text ? ParseGpuWaitTimeoutMs(text) : 1000; }();
    return value;
}

bool Driver::pollReapAll() {
    static const bool all = std::getenv("APS5_POLL_REAP") != nullptr;
    return all;
}

bool Driver::pollTryEach() {
    static const bool each = std::getenv("APS5_POLL_TRY_EACH") != nullptr;
    return each;
}

bool Driver::traceLateLabels() {
    static const bool trace = std::getenv("APS5_TRACE_LATE_LABELS") != nullptr;
    return trace;
}

std::vector<Driver::PendingWait>& Driver::pendingWaits() {
    struct WaitsTag {};
    return HostThreadLocal<std::vector<PendingWait>, WaitsTag>();
}

void Driver::notePendingWait(std::span<const std::uint32_t> packet, std::uint64_t received) {
    if (packet.size() > std::tuple_size_v<decltype(PendingWait::words)>) return;
    if (Pm4::WaitSatisfiedUnchecked(packet)) return;
    auto& waits = pendingWaits();
    for (const auto& wait : waits) {
        if (!wait.landed && wait.count == packet.size() && std::equal(packet.begin(), packet.end(), wait.words.begin())) return;
    }
    std::erase_if(waits, [packet](const PendingWait& wait) {
        const auto earlier = std::span<const std::uint32_t>(wait.words).first(wait.count);
        return AwaitedAddress(earlier) == AwaitedAddress(packet) && (RememberedWaitSatisfied(earlier) || Implies(packet, earlier));
    });
    if (waits.size() >= MaxPendingWaits) {
        PendingWaitsOverflowed() = true;
        return;
    }
    PendingWait wait{};
    std::copy(packet.begin(), packet.end(), wait.words.begin());
    wait.count = packet.size();
    wait.received = received;
    waits.push_back(wait);
}

void Driver::dropSatisfiedWaits(std::uint64_t awaited) {
    auto& waits = pendingWaits();
    if (waits.empty()) return;
    std::erase_if(waits, [awaited](const PendingWait& wait) {
        const auto packet = std::span<const std::uint32_t>(wait.words).first(wait.count);
        return AwaitedAddress(packet) == awaited && RememberedWaitSatisfied(packet);
    });
}

bool Driver::unsatisfiedWaitPending() {
    auto& waits = pendingWaits();
    std::erase_if(waits, [](const PendingWait& wait) { return RememberedWaitSatisfied(std::span<const std::uint32_t>(wait.words).first(wait.count)); });
    return PendingWaitsOverflowed() || !waits.empty();
}

void Driver::NotePendingWaitForTest(std::span<const std::uint32_t> packet) {
    notePendingWait(packet, 0);
}

void Driver::landPendingWaits(std::uint32_t queue) {
    auto& waits = pendingWaits();
    if (waits.empty()) return;
    static const bool profile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    struct LandStats {
        std::uint64_t lands = 0, waited = 0, dropped = 0;
        double waitedMs = 0, maxMs = 0;
        std::chrono::steady_clock::time_point reported = std::chrono::steady_clock::now();
    };
    static thread_local LandStats stats;
    if (LandsWaits(queue)) {
        const PacketHistory none{};
        for (std::size_t index = 0; index < waits.size(); ++index) {
            auto& wait = waits[index];
            if (wait.landed) continue;
            const auto packet = std::span<const std::uint32_t>(wait.words).first(wait.count);
            if (Wide(packet)) continue;
            wait.landed = true;
            ++stats.lands;
            if (!Readable(packet) || Pm4::WaitSatisfiedUnchecked(packet)) continue;
            const auto started = std::chrono::steady_clock::now();
            waitMemory(packet, queue, none, wait.received, false, true);
            const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            ++stats.waited;
            stats.waitedMs += ms;
            stats.maxMs = std::max(stats.maxMs, ms);
        }
    }
    stats.dropped += std::erase_if(waits, [](const PendingWait& wait) {
        const auto packet = std::span<const std::uint32_t>(wait.words).first(wait.count);
        return !Readable(packet) || Pm4::WaitSatisfiedUnchecked(packet);
    });
    if (profile && std::chrono::steady_clock::now() - stats.reported > std::chrono::seconds(10)) {
        AgcDriver::ProfilePrint_nid_no_patch("[landwait] queue 0x%x (10 s): %llu waits landed before a guest read, %llu had to wait for the GPU: %.1f ms in total, max %.2f ms; %llu dropped once memory satisfied them, %zu still pending\n", queue, static_cast<unsigned long long>(stats.lands), static_cast<unsigned long long>(stats.waited), stats.waitedMs, stats.maxMs, static_cast<unsigned long long>(stats.dropped), waits.size());
        stats = LandStats{};
    }
}

namespace {

void PrintLaterWrites(std::span<const std::uint32_t> following) {
    constexpr std::size_t ShownLaterWrites = 8;
    std::size_t laterWrites = 0;
    for (std::size_t at = 0; at < following.size();) {
        const auto words = Pm4::PacketWords(following[at]);
        if (at + words > following.size()) break;
        if (const auto label = Pm4::DecodeLabelWrite(following.subspan(at, words))) {
            if (laterWrites < ShownLaterWrites) {
                const auto bytes = label->Bytes();
                std::uint64_t value = 0;
                std::memcpy(&value, bytes.data(), std::min(bytes.size(), sizeof(value)));
                WriteLogLine(stderr, "[gpu]   later in this submission: %s at 0x%llx+0x%zx value 0x%llx\n", Pm4::Name(following[at]).c_str(), static_cast<unsigned long long>(label->address), bytes.size(), static_cast<unsigned long long>(value));
            }
            ++laterWrites;
        }
        at += words;
    }
    if (laterWrites > ShownLaterWrites) WriteLogLine(stderr, "[gpu]   later in this submission: %zu more label writes\n", laterWrites - ShownLaterWrites);
}

}

void Driver::waitMemory(std::span<const std::uint32_t> packet, std::uint32_t queue, const PacketHistory& context, std::uint64_t received, bool heldAtSubmit, bool requireMemory, std::span<const std::uint32_t> following) {
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::Wait);
    WaitAttribution attribution(requireMemory);

    auto start = std::chrono::steady_clock::now();
    const auto entered = start;
    auto lastDone = packetsDone.load();

    GuestMemory::TagGpuLockThread(queue);
    auto& outcomes = waitOutcomes();
    const bool wide = ((packet[0] >> 8u) & 0xffu) == 0x93u;
    const std::size_t awaitedBytes = Pm4::WaitAwaitedBytes(packet);
    const auto alignMask = awaitedBytes == 8 ? ~7ull : ~3ull;
    const std::uint64_t awaited = (packet[2] & static_cast<std::uint32_t>(alignMask)) | (static_cast<std::uint64_t>(packet[3]) << 32u);
    static const bool traceGpu = std::getenv("APS5_TRACE_GPU") != nullptr;
    struct WaitTrace {
        bool enabled; std::uint32_t queue; std::uint64_t address; std::chrono::steady_clock::time_point begin;
        ~WaitTrace() {
            if (!enabled) return;
            const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count();
            if (ms >= 0.5) std::fprintf(stderr, "[gpu] %.1f queue 0x%x wait on 0x%llx done after %.1f ms\n", TraceMs(), queue, static_cast<unsigned long long>(address), ms);
        }
    } waitTrace{traceGpu, queue, awaited, std::chrono::steady_clock::now()};
    bool warned = false;
    bool stuckReported = false;

    struct EpochPoint {
        Driver* driver;
        std::uint32_t queue;
        std::uint64_t address;
        std::size_t bytes;
        std::span<const std::uint32_t> packet;
        std::uint64_t received;
        bool inherit = true;
        bool bump = true;
        std::uint64_t since = 0;
        ~EpochPoint() {
            if (bump && since == 0 && inherit) since = driver->storeOrderingSince(packet, address, bytes, received, queue);
            if (bump) bumpWaitEpoch(address, bytes, since);
        }
    } epochPoint{this, queue, awaited, awaitedBytes, packet, received, !requireMemory};
    const auto orderedBy = [&](std::uint32_t writer) {
        if (writer == queue) epochPoint.bump = false;
        else epochPoint.since = storeOrderingSince(packet, awaited, awaitedBytes, received, queue);
    };
    bool ownStoreUnlanded = false;
    const auto memorySatisfied = [&] {
        ownStoreUnlanded = false;
        if (!Pm4::WaitSatisfiedUnchecked(packet)) return false;
        if (requireMemory || !OwnStoreRejects(packet, awaited, awaitedBytes, queue)) return true;
        ownStoreUnlanded = true;
        return false;
    };
    const auto passedByMemory = [&] {
        if (queue == 0 && !requireMemory) dropSatisfiedWaits(awaited);
    };
    const auto orderByStore = [&] {
        std::uint32_t writer = queue;
        if (!requireMemory && storedSince(packet, awaited, awaitedBytes, received, queue, &writer)) {
            attribution.Exit(StoreWaitExit(writer));
            orderedBy(writer);
        } else {
            attribution.Exit("memory");
        }
    };
    GuestMemory::CheckRange(reinterpret_cast<const void*>(awaited), awaitedBytes, awaitedBytes);
    if (traceGpu) std::fprintf(stderr, "[gpu] %.1f queue 0x%x waits 0x%llx == 0x%x (now 0x%x)\n", TraceMs(), queue, static_cast<unsigned long long>(awaited), packet[4],
                               static_cast<std::uint32_t>(Pm4::LoadLabel(awaited, 4)));
    if (memorySatisfied()) {
        ++outcomes.atEntry;
        orderByStore();
        passedByMemory();
        return;
    }
    if (heldAtSubmit) {
        epochPoint.inherit = false;
        attribution.Exit("held_at_submit");
        passedByMemory();
        return;
    }
    if (std::uint32_t writer = queue; !requireMemory && storedSince(packet, awaited, awaitedBytes, received, queue, &writer)) {
        attribution.Exit(StoreWaitExit(writer));
        if (writer != queue) notePendingWait(packet, received);
        orderedBy(writer);
        return;
    }

    static const bool labelShortcut = std::getenv("APS5_NO_LABEL_SHORTCUT") == nullptr;
    const bool labelTable = labelShortcut && !requireMemory;
    static const bool overlapSubmit = std::getenv("APS5_NO_WAIT_OVERLAP_SUBMIT") == nullptr;

    static const bool waitLock = std::getenv("APS5_WAIT_LOCK") != nullptr;

    std::uint64_t refusedGeneration = 0;

    bool behindCompletion = false;
    const auto traceLate = [&](const char* outcome, const std::optional<Graphics::Recorder::LabelHit>& hit, Graphics::Recorder::LabelRefusal refusal) {
        static std::atomic<int> shown{0};
        if (shown.fetch_add(1) >= 200) return;
        std::fprintf(stderr, "[late] queue 0x%x wait on 0x%llx (function %u ref 0x%x mask 0x%x) received %llu: %s; entry value 0x%llx stamp %llu generation %llu, refusal %d\n", queue, static_cast<unsigned long long>(awaited), packet[1] & 7u, packet[4], packet[5], static_cast<unsigned long long>(received), outcome,
                     static_cast<unsigned long long>(hit ? hit->value : 0), static_cast<unsigned long long>(hit ? hit->stamp : 0), static_cast<unsigned long long>(hit ? hit->generation : 0), static_cast<int>(refusal));
    };
    const auto takeLabel = [&](const std::optional<Graphics::Recorder::LabelHit>& hit, Graphics::Recorder::LabelRefusal refusal, bool polling, bool unlockedHit) {
        behindCompletion = refusal == Graphics::Recorder::LabelRefusal::BehindCompletion;
        const bool trace = traceLateLabels() && (refusal != Graphics::Recorder::LabelRefusal::None || (hit.has_value() && hit->late));
        if (!hit.has_value() || !Pm4::WaitComparesValue(packet, hit->value)) {
            if (trace) traceLate(hit.has_value() ? "value mismatch" : "refused by the table", hit, refusal);
            return false;
        }
        if (hit->late) {
            epochPoint.inherit = false;
            if (hit->generation == refusedGeneration) return false;
            if (!GuestMemory::UnchangedSinceCollected(awaited, awaitedBytes, hit->generation)) {
                ++outcomes.lateRefusedCpuStore;
                refusedGeneration = hit->generation;
                if (trace) traceLate("refused, CPU store since the group closed", hit, refusal);
                return false;
            }
            ++outcomes.fromRecorderLate;
            if (trace) traceLate("trusted", hit, refusal);
        }
        attribution.Exit(RecorderWaitExit(hit->queue));
        ++(polling ? outcomes.fromRecorderPolling : outcomes.fromRecorder);
        if (unlockedHit) ++outcomes.fromRecorderUnlocked;
        if (hit->queue == queue) {
            ++outcomes.fromRecorderSameQueue;
            if (!hit->late) epochPoint.bump = false;
        } else {
            notePendingWait(packet, received);
            if (!hit->late) epochPoint.since = storeOrderingSince(packet, awaited, awaitedBytes, received, queue);
        }
        return true;
    };

    std::uint64_t seenGeneration = Graphics::Recorder::WriteGeneration();

    const bool unlocked = !waitLock && overlapSubmit;
    if (unlocked) {
        if (labelTable) {
            Graphics::Recorder::LabelRefusal refusal{};
            if (takeLabel(Graphics::Recorder::LookupLabel(awaited, awaitedBytes, received, &refusal), refusal, false, true)) return;
        }
    }
    const bool lockedEntry = !unlocked || Graphics::Recorder::SnapshotWriteOverlaps(awaited, awaitedBytes);
    if (!lockedEntry) ++outcomes.entriesUnlocked;

    static const bool blockingEntry = std::getenv("APS5_WAIT_LOCK_ENTRY") != nullptr;
    bool recheck = !lockedEntry;
    bool entryTryFailed = false;
    if (lockedEntry) {
        GuestMemory::TagGpuLockSite(GuestMemory::GpuLockSite::Wait);
        std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::defer_lock);
        if (blockingEntry || !unlocked) {
            gpuLock.lock();
        } else if (!gpuLock.try_lock()) {
            ++outcomes.entryTriesFailed;
            recheck = true;
            entryTryFailed = true;
        }
        if (const auto localDevice = gpuLock.owns_lock() ? device.Load() : std::shared_ptr<VulkanDevice>{}) {

            if (labelTable) {
                Graphics::Recorder::LabelRefusal refusal{};
                if (takeLabel(localDevice->PendingLabel(awaited, awaitedBytes, received, &refusal), refusal, false, false)) return;
            }

            if (!overlapSubmit || localDevice->OpenWriteOverlaps(awaited, awaitedBytes)) {
                const PerformanceTrace::SubmitCauseScope cause(SubmitCause::GuestWait);
                localDevice->SubmitRecorded(false);
            }
        }
    }

    static const bool pollProfile = std::getenv("APS5_PROFILE_DRAW") != nullptr;
    auto& poll = pollStats();
    const auto pollRefused = [&](Graphics::Recorder::LabelRefusal refusal) {
        if (pollProfile && refusal != Graphics::Recorder::LabelRefusal::None && static_cast<std::size_t>(refusal) < poll.refusals.size()) ++poll.refusals[static_cast<std::size_t>(refusal)];
    };

    const bool reapAll = pollReapAll() || !labelShortcut || queue == 0;
    const auto parkedSince = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point lastTry{};
    const auto pollService = [&](bool sleeping) {
        if (pollProfile) ++poll.ticks;
        const auto generation = Graphics::Recorder::WriteGeneration();
        const bool changed = generation != seenGeneration || recheck;
        const bool labelDue = labelFlushDue();
        const bool parkedPastFlush = std::chrono::steady_clock::now() - parkedSince >= labelFlushDeadline();
        const bool reap = sleeping && (behindCompletion || ownStoreUnlanded || ((reapAll || queue0Dormant.load(std::memory_order_relaxed)) && completionsPending()) || (parkedPastFlush && completionsPending()));
        if (!changed && !labelDue && !reap) return false;

        if (!changed && !pollTryEach()) {
            const auto now = std::chrono::steady_clock::now();
            if (now - lastTry < PollTryInterval) return false;
            lastTry = now;
        }
        if (changed && unlocked && labelTable) {

            Graphics::Recorder::LabelRefusal refusal{};
            if (takeLabel(Graphics::Recorder::LookupLabel(awaited, awaitedBytes, received, &refusal), refusal, true, true)) {
                if (pollProfile) ++poll.tableHits;
                return true;
            }
            pollRefused(refusal);
        }
        if (pollProfile) ++poll.tries;
        std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::try_to_lock);
        if (!gpuLock.owns_lock()) {
            ++triesFailed[TryPoll];
            if (pollProfile) ++poll.triesFailed;
            return false;
        }

        struct TryHold {
            bool enabled;
            PollStats& poll;
            std::chrono::steady_clock::time_point start;
            ~TryHold() {
                if (!enabled) return;
                const auto us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
                poll.tryHoldUs += us;
                poll.longestTryHoldUs = std::max(poll.longestTryHoldUs, us);
            }
        } tryHold{pollProfile, poll, pollProfile ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{}};
        const auto localDevice = device.Load();
        if (localDevice == nullptr) {
            seenGeneration = generation;
            recheck = false;
            return false;
        }
        bool submitted = false;
        if (changed) {
            seenGeneration = generation;
            recheck = false;
            if (labelTable) {
                Graphics::Recorder::LabelRefusal refusal{};
                if (takeLabel(localDevice->PendingLabel(awaited, awaitedBytes, received, &refusal), refusal, true, false)) {
                    if (pollProfile) ++poll.tableHits;
                    return true;
                }
                pollRefused(refusal);
            }
            if (localDevice->OpenWriteOverlaps(awaited, awaitedBytes)) {
                const PerformanceTrace::SubmitCauseScope cause(SubmitCause::GuestWait);
                localDevice->SubmitRecorded(false);
                submitted = true;
            }
        }
        const auto pendingLabel = Graphics::Recorder::PendingLabelSince();
        if (labelDue && !submitted && pendingLabel.has_value()) {
            const bool overlaps = localDevice->OpenWriteOverlaps(awaited, awaitedBytes) || localDevice->PendingLabelIn(awaited, awaitedBytes);
            const bool conservative = localDevice->OpenCompletionPending();
            const bool idleDue = std::chrono::steady_clock::now() - *pendingLabel >= labelIdleFallbackDeadline();
            if (overlaps || conservative || idleDue) {
                const PerformanceTrace::SubmitCauseScope cause(SubmitCause::LabelDeadline);
                localDevice->SubmitRecorded(false);
                submitted = true;
            }
        }
        const bool strandedDue = behindCompletion || ownStoreUnlanded || parkedPastFlush;
        if (reap && strandedDue && !submitted) submitted = submitStrandedWork(*localDevice);
        if (submitted) {
            ++outcomes.pollSubmits;
            if (pollProfile) ++poll.submits;
        }
        if (reap) {
            const auto withWorkBefore = pollProfile ? Graphics::Recorder::ReapsWithWork() : 0;
            localDevice->ReapRecorded();
            ++outcomes.pollReaps;
            if (pollProfile) {
                ++poll.reaps;
                ++(behindCompletion ? poll.reapsBehindCompletion : poll.reapsOther);
                poll.reapsWithWork += Graphics::Recorder::ReapsWithWork() - withWorkBefore;
            }
        }
        return false;
    };

    if (entryTryFailed && pollService(false)) return;

    const ActiveLabelWaiter activeWaiter;
    noteWaitFields(queue, packet);
    noteWaitBlocked(queue, awaited, true);
    attribution.Blocked();
    struct BlockedWait {
        Driver& driver;
        std::uint32_t queue;
        ~BlockedWait() { driver.noteWaitBlocked(queue, 0, false); }
    } blocked{*this, queue};
    static const bool pauseSpin = std::getenv("APS5_NO_PAUSE_SPIN") == nullptr;
    static const bool storeHeldResults = std::getenv("APS5_NO_QUEUED_DRAW_READ_ORDER") == nullptr;
    const auto spinLimit = queue == 0 ? std::chrono::microseconds(1500) : std::chrono::microseconds(100);
    const auto spinStart = std::chrono::steady_clock::now();
    bool spinning = pauseSpin;
    std::uint32_t polls = 0;
    StallWatch stall(queue);
    std::uint64_t producerToken = 0;
    auto lastProducerScan = std::chrono::steady_clock::now() - std::chrono::milliseconds(100);
    while (!memorySatisfied()) {
        if (std::uint32_t writer = queue; !requireMemory && storedSince(packet, awaited, awaitedBytes, received, queue, &writer)) {
            attribution.Exit(StoreWaitExit(writer));
            if (writer != queue) notePendingWait(packet, received);
            orderedBy(writer);
            return;
        }
        ++polls;
        if (spinning) {
            PreciseSpinPause();
            if ((polls & 63u) != 0) continue;
            if (std::chrono::steady_clock::now() - spinStart > spinLimit) spinning = false;
        } else if (pauseSpin || polls >= 4000) {
            PollSleep();
        } else {
            std::this_thread::yield();
        }
        CheckFailure();
        if (pollService(!spinning)) return;
        if (storeHeldResults && !spinning && (polls & 31u) == 0) GuestMemory::FlushGpuWrites(awaited, awaitedBytes);
        noteAwaitingTitle(queue, awaited);
        if (requireMemory && (polls & 15u) == 0) {
            std::unique_lock settleLock(GuestMemory::GpuMutex(), std::try_to_lock);
            if (settleLock.owns_lock()) {
                if (const auto localDevice = device.Load(); localDevice != nullptr && localDevice->RecordedWritesSettled(awaited, awaitedBytes)) {
                    attribution.Exit("settled");
                    return;
                }
            }
        }
        if (const auto done = packetsDone.load(); done != lastDone || (!requireMemory && packetsInFlight.load() != 0)) {
            lastDone = done;
            start = std::chrono::steady_clock::now();
            stall.Progressed();
        } else if (const auto now = std::chrono::steady_clock::now(); now - lastProducerScan >= std::chrono::milliseconds(100)) {
            lastProducerScan = now;
            if (std::uint64_t token = 0; findWaitProducer(awaited, awaitedBytes, token) && token != producerToken) {
                producerToken = token;
                start = now;
                stall.Progressed();
            }
        }
        stall.Check(((packet[0] >> 8u) & 0xffu) == 0x93u ? "WAIT_REG_MEM_64 at" : "WAIT_REG_MEM at", awaited);

        if (!warned && std::chrono::steady_clock::now() - start > std::chrono::milliseconds(waitTimeoutMs())) {
            warned = true;
            ++outcomes.timedOut;
            const std::uint64_t reference = wide ? packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u) : packet[4];
            bool fresh = false;
            {
                static std::mutex reportedMutex;
                static auto& reported = *new std::map<std::pair<std::uint32_t, std::uint64_t>, std::uint64_t>;
                static std::uint64_t timeouts = 0;
                const std::lock_guard lock(reportedMutex);
                if (++timeouts % 20 == 0) WriteLogLine(stderr, "[gpu] %llu GPU waits have timed out\n", static_cast<unsigned long long>(timeouts));
                const auto [entry, inserted] = reported.try_emplace({queue, awaited}, reference);
                fresh = inserted || entry->second != reference;
                entry->second = reference;
            }
            if (fresh) {
                const std::uint64_t mask = wide ? packet[6] | (static_cast<std::uint64_t>(packet[7]) << 32u) : packet[5];
                const std::uint64_t current = Pm4::LoadLabel(awaited, awaitedBytes);
                WriteLogLine(stderr, "[gpu] queue 0x%x WAIT_REG_MEM%s%s at 0x%llx timed out after %dms (function %u ref 0x%llx mask 0x%llx value 0x%llx)\n", queue, wide ? "_64" : "", requireMemory ? " (landing)" : "",
                             static_cast<unsigned long long>(awaited), waitTimeoutMs(), packet[1] & 7u, static_cast<unsigned long long>(reference), static_cast<unsigned long long>(mask), static_cast<unsigned long long>(current));
                if (const auto* writers = TracedLabelWriters()) {
                    for (std::size_t offset = 0; offset < awaitedBytes; offset += sizeof(std::uint32_t)) {
                        const auto address = awaited + offset;
                        if (const auto writer = writers->Find(address)) {
                            const auto age = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - writer->time).count();
                            std::fprintf(stderr, "[frame-waits] label 0x%llx: last recorded writer queue 0x%x value 0x%x %.1f ms ago\n", static_cast<unsigned long long>(address), writer->queue, writer->value, age);
                        } else {
                            std::fprintf(stderr, "[frame-waits] label 0x%llx: no recorded writer\n", static_cast<unsigned long long>(address));
                        }
                    }
                    if (const auto evictions = writers->Evictions(); evictions != 0) {
                        std::fprintf(stderr, "[frame-waits] label writer table evicted %llu older writers\n", static_cast<unsigned long long>(evictions));
                    }
                }
                const auto address = awaited;
                {
                    std::lock_guard historyLock(writeHistoryMutex());
                    std::vector<std::pair<WriteRecord, std::size_t>> writers;
                    for (const auto& record : writeHistory()) {
                        if (record.length == 0 || record.target > address || address >= record.target + std::max<std::uint64_t>(record.length, 4)) continue;
                        const auto same = std::ranges::find_if(writers, [&](const auto& writer) {
                            return writer.first.queue == record.queue && writer.first.opcode == record.opcode && writer.first.target == record.target && writer.first.length == record.length;
                        });
                        if (same == writers.end()) {
                            writers.emplace_back(record, 1u);
                        } else {
                            ++same->second;
                            if (record.order > same->first.order) same->first = record;
                        }
                    }
                    for (const auto& [record, count] : writers) {
                        char last[48] = "";
                        if (record.valued) std::snprintf(last, sizeof(last), ", the last of value 0x%llx", static_cast<unsigned long long>(record.value));
                        WriteLogLine(stderr, "[gpu]   earlier write by queue 0x%x opcode 0x%x at 0x%llx+0x%llx (%zu in the write history%s)\n", record.queue, record.opcode, static_cast<unsigned long long>(record.target), static_cast<unsigned long long>(record.length), count, last);
                    }
                }
                PrintLaterWrites(following);

                if (const auto reportDevice = device.Load(); reportDevice != nullptr) {
                    Graphics::Recorder::LabelRefusal refusal{};
                    const auto hit = reportDevice->PendingLabel(awaited, awaitedBytes, received, &refusal);
                    const auto since = Graphics::Recorder::PendingLabelSince();
                    const auto age = since.has_value() ? std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - *since).count() : -1.0;
                    WriteLogLine(stderr, "[gpu]   recorder: table %s (refusal %u), open batch writes it %d, snapshot write overlaps %d, pending completion labels %llu, write-back completions %llu, pending label age %.1f ms, write generation %llu seen %llu, queue 0 dormant %d, completions pending %d, label due %d\n",
                                 hit.has_value() ? "hit" : "miss", static_cast<unsigned>(refusal), reportDevice->OpenWriteOverlaps(awaited, awaitedBytes) ? 1 : 0, Graphics::Recorder::SnapshotWriteOverlaps(awaited, awaitedBytes) ? 1 : 0,
                                 static_cast<unsigned long long>(Graphics::Recorder::PendingCompletionLabels()), static_cast<unsigned long long>(Graphics::Recorder::PendingWriteBackCompletions()), age,
                                 static_cast<unsigned long long>(Graphics::Recorder::WriteGeneration()), static_cast<unsigned long long>(seenGeneration), queue0Dormant.load(std::memory_order_relaxed) ? 1 : 0, completionsPending() ? 1 : 0, labelFlushDue() ? 1 : 0);
                }
                const auto queuedLabel = DrawPipeline::Queue0().PendingLabel(awaited, awaitedBytes);
                WriteLogLine(stderr, "[gpu]   draw pipeline: %zu outstanding, writes it %d, queued label %s 0x%llx; draw finisher busy %d; this worker holds %zu deferred labels\n", DrawPipeline::Queue0().Outstanding(),
                             DrawPipeline::Queue0().Overlaps(awaited, awaitedBytes) ? 1 : 0, queuedLabel.has_value() ? "value" : "none", static_cast<unsigned long long>(queuedLabel.value_or(0)), DrawFinisher::Busy() ? 1 : 0, deferredLabels().labels.size());
                std::array<UnacceptedSubmit, MaximumUnacceptedSubmits> unaccepted;
                const auto waiting = UnacceptedSubmits(unaccepted);
                for (std::size_t index = 0; index < waiting; ++index) {
                    char text[200];
                    DescribeUnacceptedSubmit(unaccepted[index], text);
                    std::fprintf(stderr, "[gpu]   %s\n", text);
                }
                if (waiting == 0) std::fprintf(stderr, "[gpu]   %s\n", NoUnacceptedSubmitText);
                context.Print(stderr, "[gpu]   preceding packet %s\n");
            }
        }
        const auto warningIntervalMs = WaitTimeoutWarningIntervalMs(waitTimeoutMs());
        if (!stuckReported && std::chrono::steady_clock::now() - entered > std::chrono::milliseconds(warningIntervalMs)) {
            stuckReported = true;
            const std::uint64_t reference = wide ? packet[4] | (static_cast<std::uint64_t>(packet[5]) << 32u) : packet[4];
            const std::uint64_t current = Pm4::LoadLabel(awaited, awaitedBytes);
            WriteLogLine(stderr, "[gpu] queue 0x%x WAIT_REG_MEM%s at 0x%llx still waiting after %lldms (function %u ref 0x%llx value 0x%llx)\n", queue, wide ? "_64" : "", static_cast<unsigned long long>(awaited), static_cast<long long>(warningIntervalMs), packet[1] & 7u,
                         static_cast<unsigned long long>(reference), static_cast<unsigned long long>(current));
            PrintLaterWrites(following);
        }
    }
    ++outcomes.polled;
    orderByStore();
    passedByMemory();
}

void Driver::waitSemaphore(std::span<const std::uint32_t> packet, std::uint32_t queue) {
    WaitAttribution attribution(false);
    GuestMemory::TagGpuLockThread(queue);
    while (!Pm4::TakeSemaphore(packet)) {
        attribution.Blocked();
        parkOnSemaphore(packet, queue);
    }
    attribution.Exit("semaphore");
    bumpEpoch(&EpochBumps::waits);
}

void Driver::parkOnSemaphore(std::span<const std::uint32_t> packet, std::uint32_t queue) {
    const GuestMemory::ReadSiteScope site(GuestMemory::ReadSite::Wait);
    const auto awaited = Pm4::DecodeWait(packet).address;
    const auto signalled = [&] { return Pm4::LoadLabel(awaited, sizeof(std::uint64_t)) != 0; };
    bool submitted = false;
    std::chrono::steady_clock::time_point lastTry{};
    const auto service = [&] {
        const bool labelDue = labelFlushDue();
        const bool reap = completionsPending();
        const auto now = std::chrono::steady_clock::now();
        if (submitted && ((!labelDue && !reap) || now - lastTry < PollTryInterval)) return;
        lastTry = now;
        std::unique_lock gpuLock(GuestMemory::GpuMutex(), std::try_to_lock);
        if (!gpuLock.owns_lock()) {
            ++triesFailed[TryPoll];
            return;
        }
        const auto localDevice = device.Load();
        recordDeferredLabels(localDevice.get(), queue);
        const bool first = !std::exchange(submitted, true);
        if (localDevice == nullptr) return;
        const auto pendingLabel = Graphics::Recorder::PendingLabelSince();
        if (first || (labelDue && pendingLabel.has_value() && (localDevice->OpenCompletionPending() || now - *pendingLabel >= labelIdleFallbackDeadline()))) {
            const PerformanceTrace::SubmitCauseScope cause(first ? SubmitCause::GuestWait : SubmitCause::LabelDeadline);
            localDevice->SubmitRecorded(false);
        }
        if (reap) localDevice->ReapRecorded();
    };
    noteWaitFields(queue, packet);
    noteWaitBlocked(queue, awaited, true);
    struct BlockedWait {
        Driver& driver;
        std::uint32_t queue;
        ~BlockedWait() { driver.noteWaitBlocked(queue, 0, false); }
    } blocked{*this, queue};
    static const bool pauseSpin = std::getenv("APS5_NO_PAUSE_SPIN") == nullptr;
    const auto parkedSince = std::chrono::steady_clock::now();
    const auto spinLimit = queue == 0 ? std::chrono::microseconds(1500) : std::chrono::microseconds(100);
    while (pauseSpin && !signalled() && std::chrono::steady_clock::now() - parkedSince < spinLimit) PreciseSpinPause();
    StallWatch stall(queue);
    bool warned = false;
    auto lastDone = packetsDone.load();
    for (std::uint32_t polls = 1; !signalled(); ++polls) {
        PollSleep();
        CheckFailure();
        service();
        if ((polls & 31u) == 0) GuestMemory::FlushGpuWrites(awaited, sizeof(std::uint64_t));
        noteAwaitingTitle(queue, awaited);
        if (const auto done = packetsDone.load(); done != lastDone || packetsInFlight.load() != 0) {
            lastDone = done;
            stall.Progressed();
        }
        stall.Check("MEM_SEMAPHORE at", awaited);
        if (!warned && std::chrono::steady_clock::now() - parkedSince > std::chrono::seconds(5)) {
            warned = true;
            WriteLogLine(stderr, "[gpu] queue 0x%x MEM_SEMAPHORE wait at 0x%llx still waiting after 5s\n", queue, static_cast<unsigned long long>(awaited));
        }
    }
}

}
