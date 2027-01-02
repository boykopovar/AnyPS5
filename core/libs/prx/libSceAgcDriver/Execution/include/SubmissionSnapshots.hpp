#ifndef CORE_LIBS_PRX_LIBSCeAgcDriver_EXECUTION_INCLUDE_SUBMISSIONSNAPSHOTS_HPP
#define CORE_LIBS_PRX_LIBSCeAgcDriver_EXECUTION_INCLUDE_SUBMISSIONSNAPSHOTS_HPP

#include "../../../../../shader/recompiler/BdaAbi.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace AgcDriver {

using FaultToken = std::uint32_t;

enum class FaultStage : std::uint32_t { unknown = 0, graphics = 1, compute = 2, mesh = 3, task = 4, copy = 5 };

enum class CheckpointKind : std::uint8_t { none = 0, draw, dispatch, copy, blit, clear, fill, update, barrier, renderPassBegin, renderPassEnd, query, execute, commandBufferBegin, commandBufferEnd, event, wait, count };

static_assert(sizeof(std::uintptr_t) == 8, "command checkpoint markers need 64-bit pointers");

inline constexpr unsigned CheckpointKindShift = 40;
inline constexpr unsigned CheckpointTagShift = 48;
inline constexpr std::uintptr_t CheckpointTag = 0xA65C;

inline std::uintptr_t CheckpointMarker(FaultToken token, CheckpointKind kind) noexcept {
    return static_cast<std::uintptr_t>(token) | (static_cast<std::uintptr_t>(kind) << CheckpointKindShift) | (CheckpointTag << CheckpointTagShift);
}

inline CheckpointKind CheckpointKindOf(const void* marker) noexcept {
    if ((reinterpret_cast<std::uintptr_t>(marker) >> CheckpointTagShift) != CheckpointTag) return CheckpointKind::none;
    const auto kind = (reinterpret_cast<std::uintptr_t>(marker) >> CheckpointKindShift) & 0xffu;
    return kind < static_cast<std::uintptr_t>(CheckpointKind::count) ? static_cast<CheckpointKind>(kind) : CheckpointKind::none;
}

inline const char* CheckpointKindName(CheckpointKind kind) noexcept {
    switch (kind) {
    case CheckpointKind::draw: return "draw";
    case CheckpointKind::dispatch: return "dispatch";
    case CheckpointKind::copy: return "copy";
    case CheckpointKind::blit: return "blit";
    case CheckpointKind::clear: return "clear";
    case CheckpointKind::fill: return "fill";
    case CheckpointKind::update: return "update";
    case CheckpointKind::barrier: return "barrier";
    case CheckpointKind::renderPassBegin: return "render pass begin";
    case CheckpointKind::renderPassEnd: return "render pass end";
    case CheckpointKind::query: return "query";
    case CheckpointKind::execute: return "execute commands";
    case CheckpointKind::commandBufferBegin: return "command buffer begin";
    case CheckpointKind::commandBufferEnd: return "command buffer end";
    case CheckpointKind::event: return "event";
    case CheckpointKind::wait: return "wait events";
    default: return "none";
    }
}

struct FaultTokenEntry {
    FaultToken token = 0;
    std::uint64_t submitSerial = 0;
    std::uint64_t programAddress = 0;
    std::uint64_t variantId = 0;
    char desc[48]{};
    std::uint32_t stage = 0;
    std::uint64_t argBuffer = 0;
    std::uint32_t argOffset = 0;
    std::uint32_t argStride = 0;
    std::uint32_t argWords[4] = {};
    std::uint32_t argCount = 0;
    std::uint32_t queue = 0;
    std::uint64_t recorderId = 0;
};

struct SubmitBracket {
    std::uint64_t submitSerial = 0;
    std::uint64_t lastCompleted = 0;
    FaultToken firstToken = 0;
    FaultToken lastToken = 0;
};

class FaultTokenRing {
public:
    static constexpr std::size_t Capacity = 4096;
    static FaultTokenRing& Instance() noexcept {
        static FaultTokenRing store;
        return store;
    }
    FaultTokenRing() = default;
    explicit FaultTokenRing(FaultToken first) noexcept : next(first) {}
    FaultTokenRing(const FaultTokenRing&) = delete;
    FaultTokenRing& operator=(const FaultTokenRing&) = delete;
    FaultToken Claim() noexcept {
        std::lock_guard lock(mutex);
        if (next == 0) ++next;
        const FaultToken candidate = next++;
        const auto index = static_cast<std::size_t>(candidate) % Capacity;
        claims[index] = candidate;
        entries[index].token = 0;
        return candidate;
    }
    bool Publish(FaultToken token, FaultTokenEntry entry) noexcept {
        std::lock_guard lock(mutex);
        const auto index = static_cast<std::size_t>(token) % Capacity;
        if (token == 0 || claims[index] != token) return false;
        entry.token = token;
        entries[index] = entry;
        return true;
    }
    std::optional<FaultTokenEntry> Find(FaultToken token) const noexcept {
        if (token == 0) return std::nullopt;
        std::lock_guard lock(mutex);
        const auto& slot = entries[static_cast<std::size_t>(token) % Capacity];
        if (slot.token != token) return std::nullopt;
        return slot;
    }
    void Discard(FaultToken first, FaultToken last, std::uint64_t recorderId) noexcept {
        if (first == 0) return;
        std::lock_guard lock(mutex);
        for (auto& entry : entries) {
            if (entry.token != 0 && entry.recorderId == recorderId && entry.token - first <= last - first) {
                claims[static_cast<std::size_t>(entry.token) % Capacity] = 0;
                entry.token = 0;
            }
        }
    }
    std::vector<FaultTokenEntry> Recorded() const noexcept {
        std::vector<FaultTokenEntry> found;
        try {
            found.reserve(Capacity);
            std::lock_guard lock(mutex);
            for (const FaultTokenEntry& slot : entries) {
                if (slot.token != 0) found.push_back(slot);
            }
            const FaultToken newest = next;
            std::sort(found.begin(), found.end(), [newest](const FaultTokenEntry& left, const FaultTokenEntry& right) { return static_cast<FaultToken>(newest - left.token) > static_cast<FaultToken>(newest - right.token); });
        } catch (...) {
            found.clear();
        }
        return found;
    }
private:
    mutable std::mutex mutex;
    FaultToken next = 1;
    std::array<FaultToken, Capacity> claims{};
    std::array<FaultTokenEntry, Capacity> entries{};
};

inline FaultToken ClaimBatchBeginToken(FaultTokenRing& ring, std::uint64_t submitSerial, std::uint64_t recorderId = 0) noexcept {
    const FaultToken token = ring.Claim();
    FaultTokenEntry entry;
    entry.submitSerial = submitSerial;
    entry.recorderId = recorderId;
    constexpr char description[] = "batch begin";
    for (std::size_t i = 0; i < sizeof(description); ++i) entry.desc[i] = description[i];
    return ring.Publish(token, entry) ? token : 0;
}

struct StalledProgress {
    std::uint64_t waited = 0;
    std::uint64_t firstUnfinished = 0;
    std::uint64_t submitted = 0;
    std::uint64_t attempted = 0;
    bool sampled = false;
    std::uint64_t stalled = 0;
    std::uint64_t stalledMs = 0;
};

class StalledBatches {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::milliseconds StallTime{1000};

    StalledBatches() = default;
    StalledBatches(const StalledBatches&) = delete;
    StalledBatches& operator=(const StalledBatches&) = delete;
    void NoteTimeout(std::uint64_t waited, std::uint64_t firstUnfinished, std::optional<Clock::time_point> at = std::nullopt) noexcept {
        if (waited == 0) return;
        std::lock_guard lock(mutex);
        Advance(firstUnfinished, at, false);
        if (firstUnfinished != 0 && firstUnfinished == firstUnfinishedSerial.load(std::memory_order_relaxed)) sampledSerial = firstUnfinished;
        if (waited >= firstUnfinishedSerial.load(std::memory_order_relaxed) && (waitedSerial == 0 || waited < waitedSerial)) waitedSerial = waited;
    }
    void NoteReached(std::uint64_t completed, std::optional<Clock::time_point> at = std::nullopt) noexcept {
        if (completed + 1 <= firstUnfinishedSerial.load(std::memory_order_relaxed)) return;
        std::lock_guard lock(mutex);
        Advance(completed + 1, at, true);
    }
    void NoteAttempted(std::uint64_t serial) noexcept {
        attemptedSerial.store(serial, std::memory_order_release);
    }
    void NoteSubmitted(std::uint64_t serial, std::optional<Clock::time_point> at = std::nullopt) noexcept {
        std::lock_guard lock(mutex);
        submittedSerial.store(serial, std::memory_order_release);
        if (!outstandingSince && serial >= firstUnfinishedSerial.load(std::memory_order_relaxed)) outstandingSince = at ? *at : Clock::now();
    }
    StalledProgress Progress() const noexcept {
        std::lock_guard lock(mutex);
        const std::uint64_t firstUnfinished = firstUnfinishedSerial.load(std::memory_order_relaxed);
        return {waitedSerial, firstUnfinished, submittedSerial.load(std::memory_order_acquire), attemptedSerial.load(std::memory_order_acquire), sampledSerial != 0 && sampledSerial == firstUnfinished, stalledSerial, stalledMs};
    }
private:
    void Advance(std::uint64_t serial, std::optional<Clock::time_point> at, bool keepStalled) noexcept {
        const std::uint64_t unfinished = firstUnfinishedSerial.load(std::memory_order_relaxed);
        if (serial <= unfinished) return;
        const auto now = at ? *at : Clock::now();
        const std::uint64_t submitted = submittedSerial.load(std::memory_order_relaxed);
        if (keepStalled && unfinished != 0 && outstandingSince && now - *outstandingSince >= StallTime) {
            stalledSerial = unfinished;
            stalledMs = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now - *outstandingSince).count());
            submittedAtStall = std::max(submitted, attemptedSerial.load(std::memory_order_acquire));
        } else if (!keepStalled || serial > submittedAtStall + 1) {
            stalledSerial = 0;
            stalledMs = 0;
        }
        if (submitted >= serial) outstandingSince = now;
        else outstandingSince.reset();
        firstUnfinishedSerial.store(serial, std::memory_order_relaxed);
        if (waitedSerial < serial) waitedSerial = 0;
        if (sampledSerial < serial) sampledSerial = 0;
    }
    mutable std::mutex mutex;
    std::uint64_t waitedSerial = 0;
    std::uint64_t sampledSerial = 0;
    std::uint64_t stalledSerial = 0;
    std::uint64_t stalledMs = 0;
    std::uint64_t submittedAtStall = 0;
    std::optional<Clock::time_point> outstandingSince;
    std::atomic<std::uint64_t> firstUnfinishedSerial{0};
    std::atomic<std::uint64_t> submittedSerial{0};
    std::atomic<std::uint64_t> attemptedSerial{0};
};

struct SubmissionSnapshot {
    std::uint64_t submitSerial = 0;
    std::uint64_t spaceSerial = 0;
    std::shared_ptr<const std::vector<ShaderRecompiler::BdaAbi::Range>> ranges;
    SubmitBracket bracket{};
};

class SubmissionSnapshots {
public:
    static constexpr std::size_t Capacity = 64;

    static SubmissionSnapshots& DeviceSnapshots() {
        static SubmissionSnapshots store;
        return store;
    }

    SubmissionSnapshots() = default;
    SubmissionSnapshots(const SubmissionSnapshots&) = delete;
    SubmissionSnapshots& operator=(const SubmissionSnapshots&) = delete;

    void NoteSubmit(std::uint64_t submitSerial, std::uint64_t spaceSerial, std::shared_ptr<const std::vector<ShaderRecompiler::BdaAbi::Range>> ranges, SubmitBracket bracket = {}) noexcept {
        try {
            if (submitSerial == 0 || ranges == nullptr) return;
            std::lock_guard<std::mutex> lock(mutex);
            Slot& slot = slots[submitSerial % Capacity];
            slot.serial = submitSerial;
            slot.spaceSerial = spaceSerial;
            slot.ranges = std::move(ranges);
            slot.bracket = bracket;
        } catch (...) {
        }
    }

    void Reset() noexcept {
        try {
            std::lock_guard<std::mutex> lock(mutex);
            for (auto& slot : slots) {
                slot.serial = 0;
                slot.spaceSerial = 0;
                slot.ranges.reset();
                slot.bracket = {};
            }
        } catch (...) {
        }
    }

    std::optional<SubmissionSnapshot> Find(std::uint64_t submitSerial) const noexcept {
        try {
            if (submitSerial == 0) return std::nullopt;
            std::lock_guard<std::mutex> lock(mutex);
            const Slot& slot = slots[submitSerial % Capacity];
            if (slot.serial != submitSerial || slot.ranges == nullptr) return std::nullopt;
            SubmissionSnapshot found;
            found.submitSerial = slot.serial;
            found.spaceSerial = slot.spaceSerial;
            found.ranges = slot.ranges;
            found.bracket = slot.bracket;
            return found;
        } catch (...) {
            return std::nullopt;
        }
    }

    std::optional<SubmitBracket> FindBracket(std::uint64_t submitSerial) const noexcept {
        try {
            if (submitSerial == 0) return std::nullopt;
            std::lock_guard<std::mutex> lock(mutex);
            const Slot& slot = slots[submitSerial % Capacity];
            if (slot.serial != submitSerial) return std::nullopt;
            return slot.bracket;
        } catch (...) {
            return std::nullopt;
        }
    }

private:
    struct Slot {
        std::uint64_t serial = 0;
        std::uint64_t spaceSerial = 0;
        std::shared_ptr<const std::vector<ShaderRecompiler::BdaAbi::Range>> ranges;
        SubmitBracket bracket{};
    };

    mutable std::mutex mutex;
    std::array<Slot, Capacity> slots{};
};

}

#endif
