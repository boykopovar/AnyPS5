#ifndef CORE_LIBS_PRX_LIBSCeAgcDriver_EXECUTION_INCLUDE_SUBMISSIONSNAPSHOTS_HPP
#define CORE_LIBS_PRX_LIBSCeAgcDriver_EXECUTION_INCLUDE_SUBMISSIONSNAPSHOTS_HPP

#include "../../../../../shader/recompiler/BdaAbi.hpp"
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <vector>

namespace AgcDriver {

using FaultToken = std::uint32_t;

enum class FaultStage : std::uint32_t { unknown = 0, graphics = 1, compute = 2, mesh = 3, task = 4, copy = 5 };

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
    std::vector<FaultTokenEntry> Recorded() const noexcept {
        std::vector<FaultTokenEntry> found;
        try {
            found.reserve(Capacity);
            std::lock_guard lock(mutex);
            const std::size_t oldest = static_cast<std::size_t>(next) % Capacity;
            for (std::size_t i = 0; i < Capacity; ++i) {
                const FaultTokenEntry& slot = entries[(oldest + i) % Capacity];
                if (slot.token != 0) found.push_back(slot);
            }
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

inline FaultToken ClaimBatchBeginToken(FaultTokenRing& ring, std::uint64_t submitSerial) noexcept {
    const FaultToken token = ring.Claim();
    FaultTokenEntry entry;
    entry.submitSerial = submitSerial;
    constexpr char description[] = "batch begin";
    for (std::size_t i = 0; i < sizeof(description); ++i) entry.desc[i] = description[i];
    return ring.Publish(token, entry) ? token : 0;
}

class StalledBatches {
public:
    StalledBatches() = default;
    StalledBatches(const StalledBatches&) = delete;
    StalledBatches& operator=(const StalledBatches&) = delete;
    void NoteTimeout(std::uint64_t waited, std::uint64_t firstUnfinished) noexcept {
        if (waited == 0) return;
        std::uint64_t current = waitedSerial.load(std::memory_order_acquire);
        while ((current == 0 || waited < current) && !waitedSerial.compare_exchange_weak(current, waited, std::memory_order_acq_rel)) {
        }
        NoteFirstUnfinished(firstUnfinished);
    }
    void NoteReached(std::uint64_t completed) noexcept {
        NoteFirstUnfinished(completed + 1);
    }
    void NoteFinished(std::uint64_t finished) noexcept {
        std::uint64_t current = waitedSerial.load(std::memory_order_relaxed);
        while (current != 0 && current <= finished && !waitedSerial.compare_exchange_weak(current, 0, std::memory_order_acq_rel)) {
        }
    }
    void NoteSubmitted(std::uint64_t serial) noexcept {
        submittedSerial.store(serial, std::memory_order_release);
    }
    std::uint64_t Waited() const noexcept {
        return waitedSerial.load(std::memory_order_acquire);
    }
    std::uint64_t FirstUnfinished() const noexcept {
        return firstUnfinishedSerial.load(std::memory_order_acquire);
    }
    std::uint64_t Submitted() const noexcept {
        return submittedSerial.load(std::memory_order_acquire);
    }
private:
    void NoteFirstUnfinished(std::uint64_t serial) noexcept {
        std::uint64_t current = firstUnfinishedSerial.load(std::memory_order_relaxed);
        while (serial > current && !firstUnfinishedSerial.compare_exchange_weak(current, serial, std::memory_order_acq_rel)) {
        }
    }
    std::atomic<std::uint64_t> waitedSerial{0};
    std::atomic<std::uint64_t> firstUnfinishedSerial{0};
    std::atomic<std::uint64_t> submittedSerial{0};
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
