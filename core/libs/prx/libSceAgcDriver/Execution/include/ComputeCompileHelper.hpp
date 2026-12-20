#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_COMPUTECOMPILEHELPER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_COMPUTECOMPILEHELPER_HPP

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <utility>

namespace AgcDriver {

inline std::uint32_t ComputeHelperSlotLimitFor(std::uint32_t configuredJobs, unsigned hardwareThreads, std::uint64_t reserveBytes, std::optional<std::uint64_t> availableBytes, std::size_t spirvWords) {
    if (configuredJobs != 0u) return std::min(configuredJobs, 32u);
    const auto maxJobs = std::clamp(hardwareThreads / 2u, 2u, 16u);
    if (!availableBytes.has_value()) return 2u;
    const auto helperEstimateBytes = std::max<std::uint64_t>(std::uint64_t{1024} << 20u, static_cast<std::uint64_t>(spirvWords) * 1800u);
    if (*availableBytes <= reserveBytes) return 1u;
    const auto byMemory = static_cast<std::uint32_t>((*availableBytes - reserveBytes) / helperEstimateBytes);
    return std::clamp(byMemory, 1u, maxJobs);
}

inline std::uint64_t ComputeHelperDefaultReserve(std::uint64_t installedBytes) {
    return std::max(std::uint64_t{512} << 20u, installedBytes / 32u);
}

enum class ComputeHelperReaper { Thread, NextRun, None };

class ComputeHelperCancelled : public std::runtime_error {
public:
    ComputeHelperCancelled() : std::runtime_error("the compute helper build was cancelled") {}
};

class ComputeHelperMemory {
public:
    static constexpr std::uint64_t DefaultBuildBytes = std::uint64_t{128} << 20u;
    static constexpr std::uint64_t DefaultBytesPerSpirvByte = 576u;
    static constexpr std::chrono::milliseconds DefaultPoll{250};

    using Headroom = std::function<std::optional<std::uint64_t>()>;

    struct Admission {
        bool room = true;
        bool waited = false;
    };

    class Scope {
    public:
        Scope(ComputeHelperMemory& memory, std::uint64_t estimate) : memory(memory), estimate(estimate) {}

        ~Scope() { Release(); }

        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

        void NoteUsed(std::uint64_t used) {
            {
                std::lock_guard lock(memory.mutex);
                if (!admitted) return;
                const auto remaining = estimate - std::min(estimate, used);
                memory.chargedBytes = memory.chargedBytes - charged + remaining;
                charged = remaining;
            }
            memory.changed.notify_all();
        }

        void Release() {
            {
                std::lock_guard lock(memory.mutex);
                if (!admitted) return;
                memory.chargedBytes -= charged;
                charged = 0;
                admitted = false;
            }
            memory.changed.notify_all();
        }

        bool Fits() const {
            std::lock_guard lock(memory.mutex);
            return memory.fits(*this);
        }

        std::optional<bool> Charge(bool force) {
            std::lock_guard lock(memory.mutex);
            const bool room = memory.fits(*this);
            if (!room && !force) return std::nullopt;
            memory.chargedBytes = memory.chargedBytes - charged + estimate;
            charged = estimate;
            admitted = true;
            return room;
        }

        std::chrono::milliseconds Poll() const { return memory.poll; }

    private:
        friend class ComputeHelperMemory;
        ComputeHelperMemory& memory;
        std::uint64_t estimate;
        std::uint64_t charged = 0;
        bool admitted = false;
    };

    ComputeHelperMemory(Headroom headroom, std::uint64_t reserve, std::chrono::milliseconds poll = DefaultPoll, std::uint64_t buildBytes = DefaultBuildBytes, std::uint64_t bytesPerSpirvByte = DefaultBytesPerSpirvByte)
        : headroom(std::move(headroom)), reserve(reserve), poll(poll), buildBytes(buildBytes), bytesPerSpirvByte(bytesPerSpirvByte) {}

    std::uint64_t Estimate(std::size_t spirvBytes) const {
        return buildBytes + bytesPerSpirvByte * static_cast<std::uint64_t>(spirvBytes);
    }

    std::uint64_t ChargedBytes() const {
        std::lock_guard lock(mutex);
        return chargedBytes;
    }

private:
    bool fits(const Scope& scope) const {
        const auto available = headroom ? headroom() : std::nullopt;
        if (!available.has_value()) return true;
        const auto host = *available - std::min(*available, reserve);
        const auto others = chargedBytes - scope.charged;
        return others <= host && scope.estimate <= host - others;
    }

    mutable std::mutex mutex;
    std::condition_variable changed;
    Headroom headroom;
    std::uint64_t reserve = 0;
    std::chrono::milliseconds poll = DefaultPoll;
    std::uint64_t buildBytes = DefaultBuildBytes;
    std::uint64_t bytesPerSpirvByte = DefaultBytesPerSpirvByte;
    std::uint64_t chargedBytes = 0;
};

class ComputeHelperSlots {
public:
    enum class Need : std::size_t { AtUse, Ahead, Replay, Count };

    static constexpr std::chrono::milliseconds RecheckInterval{250};

    class Slot {
    public:
        explicit Slot(ComputeHelperSlots& slots) : slots(&slots) {}
        Slot(const Slot&) = delete;
        Slot& operator=(const Slot&) = delete;
        Slot(Slot&& other) noexcept : slots(std::exchange(other.slots, nullptr)) {}
        Slot& operator=(Slot&&) = delete;
        ~Slot() {
            if (slots == nullptr) return;
            {
                std::lock_guard lock(slots->mutex);
                --slots->active;
            }
            slots->ready.notify_all();
        }

    private:
        ComputeHelperSlots* slots;
    };

    struct Taken {
        Slot slot;
        ComputeHelperMemory::Admission memory;
    };

    Taken Take(Need need, const std::function<std::uint32_t()>& limit, const std::function<bool()>& cancelled = {}, ComputeHelperMemory::Scope* memory = nullptr, std::chrono::milliseconds memoryWait = {}) {
        std::unique_lock lock(mutex);
        const auto level = static_cast<std::size_t>(need);
        ++waiting[level];
        bool held = false;
        const auto holdBack = [&](bool value) {
            if (value == held) return;
            held = value;
            if (value) ++heldBack[level];
            else --heldBack[level];
        };
        const auto leave = [&] {
            holdBack(false);
            --waiting[level];
        };
        const auto startable = [&] {
            if (active >= limit()) return false;
            for (std::size_t before = 0; before < level; ++before) {
                if (waiting[before] != heldBack[before]) return false;
            }
            return true;
        };
        const auto deadline = std::chrono::steady_clock::now() + memoryWait;
        ComputeHelperMemory::Admission admission;
        try {
            for (;;) {
                const auto now = std::chrono::steady_clock::now();
                const bool overdue = memory == nullptr || now >= deadline;
                const bool fits = overdue || memory->Fits();
                holdBack(!fits);
                if (!fits) admission.waited = true;
                if (fits && startable()) {
                    if (memory == nullptr) break;
                    if (const auto charged = memory->Charge(overdue)) {
                        admission.room = *charged;
                        break;
                    }
                    holdBack(true);
                    admission.waited = true;
                }
                if (cancelled && cancelled()) throw ComputeHelperCancelled();
                auto pause = RecheckInterval;
                if (memory != nullptr) {
                    pause = std::min(pause, memory->Poll());
                    if (!overdue) pause = std::min(pause, std::chrono::ceil<std::chrono::milliseconds>(deadline - now));
                }
                ready.wait_for(lock, pause);
            }
        } catch (...) {
            leave();
            lock.unlock();
            ready.notify_all();
            throw;
        }
        leave();
        ++active;
        lock.unlock();
        ready.notify_all();
        return {Slot(*this), admission};
    }

    std::uint32_t Active() const {
        std::lock_guard lock(mutex);
        return active;
    }

    std::uint32_t Waiting(Need need) const {
        std::lock_guard lock(mutex);
        return waiting[static_cast<std::size_t>(need)];
    }

private:
    mutable std::mutex mutex;
    std::condition_variable ready;
    std::uint32_t active = 0;
    std::uint32_t waiting[static_cast<std::size_t>(Need::Count)]{};
    std::uint32_t heldBack[static_cast<std::size_t>(Need::Count)]{};
};

}

#endif
