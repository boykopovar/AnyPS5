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

inline std::uint32_t ComputeHelperSlotLimitFor(std::uint32_t configuredJobs, unsigned hardwareThreads, std::uint64_t installedBytes, std::uint64_t availableBytes, std::size_t spirvWords) {
    if (configuredJobs != 0u) return std::min(configuredJobs, 32u);
    const auto maxJobs = std::clamp(hardwareThreads / 2u, 2u, 16u);
    if (availableBytes == 0u) return 2u;
    const auto reserveBytes = std::max(std::uint64_t{4096} << 20u, installedBytes / 8u);
    const auto helperEstimateBytes = std::max<std::uint64_t>(std::uint64_t{1024} << 20u, static_cast<std::uint64_t>(spirvWords) * 1800u);
    if (availableBytes <= reserveBytes) return 1u;
    const auto byMemory = static_cast<std::uint32_t>((availableBytes - reserveBytes) / helperEstimateBytes);
    return std::clamp(byMemory, 1u, maxJobs);
}

class ComputeHelperCancelled : public std::runtime_error {
public:
    ComputeHelperCancelled() : std::runtime_error("the compute helper build was cancelled") {}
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

    Slot Take(Need need, const std::function<std::uint32_t()>& limit, const std::function<bool()>& cancelled = {}) {
        std::unique_lock lock(mutex);
        const auto level = static_cast<std::size_t>(need);
        ++waiting[level];
        const auto readyNow = [&] {
            if (active >= limit()) return false;
            for (std::size_t before = 0; before < level; ++before) {
                if (waiting[before] != 0) return false;
            }
            return true;
        };
        try {
            while (!readyNow()) {
                if (cancelled && cancelled()) throw ComputeHelperCancelled();
                ready.wait_for(lock, RecheckInterval);
            }
        } catch (...) {
            --waiting[level];
            lock.unlock();
            ready.notify_all();
            throw;
        }
        --waiting[level];
        ++active;
        lock.unlock();
        ready.notify_all();
        return Slot(*this);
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

        ~Scope() {
            {
                std::lock_guard lock(memory.mutex);
                memory.chargedBytes -= charged;
                charged = 0;
                admitted = false;
            }
            memory.changed.notify_all();
        }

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

        Admission Admit(std::chrono::milliseconds limit, const std::function<bool()>& cancelled = {}) {
            return memory.admit(*this, limit, cancelled);
        }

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
    Admission admit(Scope& scope, std::chrono::milliseconds limit, const std::function<bool()>& cancelled) {
        std::unique_lock lock(mutex);
        if (scope.admitted) {
            chargedBytes -= scope.charged;
            scope.charged = 0;
            scope.admitted = false;
            changed.notify_all();
        }
        const auto fits = [&] {
            const auto available = headroom ? headroom() : std::nullopt;
            if (!available.has_value()) return true;
            const auto host = *available - std::min(*available, reserve);
            return chargedBytes <= host && scope.estimate <= host - chargedBytes;
        };
        const auto deadline = std::chrono::steady_clock::now() + limit;
        Admission result;
        while (!fits()) {
            if (cancelled && cancelled()) throw ComputeHelperCancelled();
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) {
                result.room = false;
                break;
            }
            result.waited = true;
            changed.wait_for(lock, std::min<std::chrono::steady_clock::duration>(poll, deadline - now));
        }
        scope.charged = scope.estimate;
        scope.admitted = true;
        chargedBytes += scope.charged;
        return result;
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

}

#endif
