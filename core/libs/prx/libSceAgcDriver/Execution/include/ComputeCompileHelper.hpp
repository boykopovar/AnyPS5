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

    Slot Take(Need need, const std::function<std::uint32_t()>& limit) {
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

    class Scope {
    public:
        Scope(ComputeHelperMemory& memory, std::uint64_t estimate) : memory(memory), estimate(estimate), charged(estimate) {
            std::lock_guard lock(memory.mutex);
            memory.chargedBytes += charged;
        }

        ~Scope() {
            {
                std::lock_guard lock(memory.mutex);
                memory.chargedBytes -= charged;
            }
            memory.changed.notify_all();
        }

        Scope(const Scope&) = delete;
        Scope& operator=(const Scope&) = delete;

        void NoteUsed(std::uint64_t used) {
            const auto remaining = estimate - std::min(estimate, used);
            {
                std::lock_guard lock(memory.mutex);
                memory.chargedBytes = memory.chargedBytes - charged + remaining;
                charged = remaining;
            }
            memory.changed.notify_all();
        }

        bool AwaitRoom(std::chrono::milliseconds limit) {
            NoteUsed(0);
            return memory.AwaitRoom(limit);
        }

    private:
        ComputeHelperMemory& memory;
        std::uint64_t estimate;
        std::uint64_t charged;
    };

    ComputeHelperMemory(Headroom headroom, std::uint64_t reserve, std::chrono::milliseconds poll = DefaultPoll, std::uint64_t buildBytes = DefaultBuildBytes, std::uint64_t bytesPerSpirvByte = DefaultBytesPerSpirvByte)
        : headroom(std::move(headroom)), reserve(reserve), poll(poll), buildBytes(buildBytes), bytesPerSpirvByte(bytesPerSpirvByte) {}

    std::uint64_t Estimate(std::size_t spirvBytes) const {
        return buildBytes + bytesPerSpirvByte * static_cast<std::uint64_t>(spirvBytes);
    }

    bool AwaitRoom(std::chrono::milliseconds limit) {
        std::unique_lock lock(mutex);
        const auto fits = [&] {
            const auto available = headroom ? headroom() : std::nullopt;
            if (!available.has_value()) return true;
            const auto host = *available - std::min(*available, reserve);
            return chargedBytes <= host;
        };
        const auto deadline = std::chrono::steady_clock::now() + limit;
        while (!fits()) {
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline) return false;
            changed.wait_for(lock, std::min<std::chrono::steady_clock::duration>(poll, deadline - now));
        }
        return true;
    }

    std::uint64_t ChargedBytes() const {
        std::lock_guard lock(mutex);
        return chargedBytes;
    }

private:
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
