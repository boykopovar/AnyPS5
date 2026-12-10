#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_COMPILEBUDGET_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_COMPILEBUDGET_HPP

#include <algorithm>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <optional>
#include <istream>
#include <limits>
#include <string>
#include <string_view>
#include <utility>
#include <vulkan/vulkan_core.h>

namespace AgcDriver {

class CompileBudget {
public:
    class Hold {
    public:
        Hold(CompileBudget& budget, std::uint64_t bytes) : budget(budget), bytes(bytes) {
            std::unique_lock lock(budget.mutex);
            if (bytes > budget.limit) {
                ++budget.waitingAlone;
                budget.released.wait(lock, [&] { return budget.held == 0; });
                --budget.waitingAlone;
            } else {
                budget.released.wait(lock, [&] { return budget.waitingAlone == 0 && budget.held + bytes <= budget.limit; });
            }
            budget.held += bytes;
            if (budget.held > budget.peak) budget.peak = budget.held;
        }

        ~Hold() {
            {
                std::lock_guard lock(budget.mutex);
                budget.held -= bytes;
            }
            budget.released.notify_all();
        }

        Hold(const Hold&) = delete;
        Hold& operator=(const Hold&) = delete;

    private:
        CompileBudget& budget;
        std::uint64_t bytes;
    };

    explicit CompileBudget(std::uint64_t limit) : limit(limit) {}

    std::uint64_t Peak() const {
        std::lock_guard lock(mutex);
        return peak;
    }

    std::uint64_t WaitingAlone() const {
        std::lock_guard lock(mutex);
        return waitingAlone;
    }

private:
    mutable std::mutex mutex;
    std::condition_variable released;
    std::uint64_t limit;
    std::uint64_t held = 0;
    std::uint64_t peak = 0;
    std::uint64_t waitingAlone = 0;
};

inline std::uint64_t BackgroundCompileLimitFor(const char* configured) {
    constexpr std::uint64_t automaticKiB = 8192;
    return (configured != nullptr ? std::strtoull(configured, nullptr, 10) : automaticKiB) * 1024u;
}

inline CompileBudget& BackgroundCompileBudget() {
    static CompileBudget budget(BackgroundCompileLimitFor(std::getenv("APS5_BACKGROUND_COMPILE_KIB")));
    return budget;
}

inline std::uint64_t CompileReserveFor(const char* configured) {
    if (configured == nullptr) return 0;
    const std::string_view text(configured);
    std::uint64_t mib = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), mib);
    if (error != std::errc{} || end != text.data() + text.size() || mib > (std::numeric_limits<std::uint64_t>::max() >> 20u)) return 0;
    return mib << 20u;
}

class CompileMemory {
public:
    using Headroom = std::function<std::optional<std::uint64_t>()>;

    static constexpr std::uint64_t HostBytesPerSpirvByte = 448;
    static constexpr std::uint64_t ReportedSkips = 16;
    static constexpr std::chrono::milliseconds RetryDrainTimeout{1000};

    static std::uint64_t EstimateHostBytes(std::uint64_t spirvBytes) { return spirvBytes * HostBytesPerSpirvByte; }

    class Idle;

    class Background {
    public:
        Background(CompileMemory& memory, std::uint64_t spirvBytes) : memory(memory), bytes(EstimateHostBytes(spirvBytes)), outer(current) {
            std::unique_lock lock(memory.mutex);
            for (;;) {
                if (memory.retrying == 0) {
                    const auto available = memory.headroom();
                    const auto job = memory.jobHeadroom ? memory.jobHeadroom() : std::nullopt;
                    const auto unlimited = std::numeric_limits<std::uint64_t>::max();
                    const auto host = available ? *available - std::min(*available, memory.reserve) : unlimited;
                    const auto usable = std::min(host, job.value_or(unlimited));
                    if ((!available || *available >= memory.reserve) && bytes + memory.backgroundBytes + memory.foregroundBytes <= usable) break;
                    if (memory.background == 0 && memory.foreground == 0) {
                        if (++memory.skipped <= ReportedSkips) std::fprintf(stderr, "[pipeline-compile] background compile skipped: it needs about %llu MiB of host memory and %llu MiB are usable after reserve and job limits\n", static_cast<unsigned long long>(bytes >> 20u), static_cast<unsigned long long>(usable >> 20u));
                        return;
                    }
                }
                ++memory.backgroundWaiting;
                memory.changed.wait_for(lock, memory.poll);
                --memory.backgroundWaiting;
            }
            admitted = true;
            ++memory.background;
            memory.backgroundBytes += bytes;
            current = this;
        }

        ~Background() {
            if (!admitted) return;
            current = outer;
            memory.leave(memory.background, memory.backgroundBytes, bytes);
        }

        Background(const Background&) = delete;
        Background& operator=(const Background&) = delete;

        bool Admitted() const { return admitted; }

    private:
        friend class CompileMemory;
        friend class Idle;
        CompileMemory& memory;
        std::uint64_t bytes;
        Background* outer;
        bool admitted = false;
    };

    class Idle {
    public:
        Idle() : held(current) {
            if (held != nullptr) held->memory.leave(held->memory.background, held->memory.backgroundBytes, held->bytes);
        }

        ~Idle() {
            if (held == nullptr) return;
            std::lock_guard lock(held->memory.mutex);
            ++held->memory.background;
            held->memory.backgroundBytes += held->bytes;
        }

        Idle(const Idle&) = delete;
        Idle& operator=(const Idle&) = delete;

    private:
        Background* held;
    };

    explicit CompileMemory(Headroom headroom, std::chrono::milliseconds poll = std::chrono::milliseconds(500), std::uint64_t reserve = 0, Headroom jobHeadroom = {}, std::chrono::milliseconds retryDrainTimeout = RetryDrainTimeout) : headroom(std::move(headroom)), jobHeadroom(std::move(jobHeadroom)), poll(poll), retryDrainTimeout(retryDrainTimeout), reserve(reserve) {}

    VkResult Compile(std::uint64_t spirvBytes, const char* what, const std::function<VkResult()>& create) {
        if (current != nullptr && &current->memory == this) return create();
        const auto bytes = EstimateHostBytes(spirvBytes);
        {
            std::lock_guard lock(mutex);
            ++foreground;
            foregroundBytes += bytes;
        }
        struct Leave {
            CompileMemory& memory;
            std::uint64_t bytes;
            bool retrying = false;
            ~Leave() {
                if (retrying) {
                    std::lock_guard lock(memory.mutex);
                    --memory.retrying;
                }
                memory.leave(memory.foreground, memory.foregroundBytes, bytes);
            }
        } leave{*this, bytes};
        const auto result = create();
        if (result != VK_ERROR_UNKNOWN && result != VK_ERROR_OUT_OF_HOST_MEMORY) return result;
        {
            std::unique_lock lock(mutex);
            ++retrying;
            leave.retrying = true;
            ++retries;
            std::fprintf(stderr, "[pipeline-compile] %s returned %d for %llu SPIR-V bytes; waiting up to %lld ms for %llu background compiles before retrying once\n", what, static_cast<int>(result), static_cast<unsigned long long>(spirvBytes), static_cast<long long>(retryDrainTimeout.count()), static_cast<unsigned long long>(background));
            ++(changed.wait_for(lock, retryDrainTimeout, [&] { return background == 0; }) ? drainedRetries : expiredRetries);
        }
        return create();
    }

    std::uint64_t BackgroundInFlight() const {
        std::lock_guard lock(mutex);
        return background;
    }

    std::uint64_t ForegroundBytes() const {
        std::lock_guard lock(mutex);
        return foregroundBytes;
    }

    std::uint64_t BackgroundWaiting() const {
        std::lock_guard lock(mutex);
        return backgroundWaiting;
    }

    std::uint64_t Retries() const {
        std::lock_guard lock(mutex);
        return retries;
    }

    std::uint64_t DrainedRetries() const {
        std::lock_guard lock(mutex);
        return drainedRetries;
    }

    std::uint64_t ExpiredRetries() const {
        std::lock_guard lock(mutex);
        return expiredRetries;
    }

    std::uint64_t Skipped() const {
        std::lock_guard lock(mutex);
        return skipped;
    }

private:
    void leave(std::uint64_t& count, std::uint64_t& total, std::uint64_t bytes) {
        {
            std::lock_guard lock(mutex);
            --count;
            total -= bytes;
        }
        changed.notify_all();
    }

    static inline thread_local Background* current = nullptr;
    mutable std::mutex mutex;
    std::condition_variable changed;
    Headroom headroom;
    Headroom jobHeadroom;
    std::chrono::milliseconds poll;
    std::chrono::milliseconds retryDrainTimeout;
    std::uint64_t reserve;
    std::uint64_t background = 0;
    std::uint64_t backgroundWaiting = 0;
    std::uint64_t backgroundBytes = 0;
    std::uint64_t foreground = 0;
    std::uint64_t foregroundBytes = 0;
    std::uint64_t retrying = 0;
    std::uint64_t retries = 0;
    std::uint64_t drainedRetries = 0;
    std::uint64_t expiredRetries = 0;
    std::uint64_t skipped = 0;
};

std::optional<std::uint64_t> CgroupHeadroom(const std::string& root, std::string leaf, const std::function<std::optional<std::uint64_t>(const std::string&)>& readNumber);
std::optional<std::uint64_t> MountedCgroupHeadroom(std::istream& mounts, const std::string& leaf, const std::function<std::optional<std::uint64_t>(const std::string&)>& readNumber);
std::optional<std::uint64_t> HostCompileHeadroom();
CompileMemory& PipelineCompileMemory(CompileMemory* override = nullptr);

}

#endif
