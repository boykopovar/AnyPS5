#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_COMPILEBUDGET_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_COMPILEBUDGET_HPP

#include <algorithm>
#include <cctype>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <list>
#include <mutex>
#include <optional>
#include <set>
#include <stop_token>
#include <string>
#include <system_error>
#include <utility>
#include <vector>
#include <vulkan/vulkan_core.h>

namespace AgcDriver {

inline constexpr std::uint64_t CompileBuildBytes = std::uint64_t{128} << 20u;
inline constexpr std::uint64_t CompileHostBytesPerSpirvByte = 576;

class CompileBudget {
public:
    struct Memory {
        unsigned builds = 1;
        std::uint64_t reserve = 0;
        std::uint64_t buildBytes = 0;
        std::uint64_t bytesPerSpirvByte = 0;
        std::uint64_t unreadableLimit = 0;
        std::function<std::optional<std::uint64_t>()> headroom;
    };

    class Idle;

    class Hold {
    public:
        Hold(CompileBudget& budget, std::uint64_t bytes, std::stop_token stop = {}) : budget(budget), bytes(bytes), cost(budget.costOf(bytes)), outer(current) {
            {
                std::unique_lock lock(budget.mutex);
                const auto self = budget.waiting.insert(budget.waiting.end(), Waiter{bytes, cost});
                const bool alone = budget.limit.has_value() && bytes > *budget.limit;
                if (alone) ++budget.waitingAlone;
                const Turn turn{budget, self, alone};
                const auto admits = [&] { return budget.admits(self); };
                if (budget.limit.has_value()) budget.released.wait(lock, stop, admits);
                else while (!budget.released.wait_for(lock, stop, RecheckInterval, admits) && !stop.stop_requested()) {}
                if (stop.stop_requested()) return;
                admitted = true;
                budget.held += bytes;
                budget.charged += cost;
                ++budget.running;
                budget.peak = std::max(budget.peak, budget.held);
                budget.peakBuilds = std::max(budget.peakBuilds, budget.running);
            }
            current = this;
        }

        ~Hold() {
            if (!admitted) return;
            current = outer;
            budget.leave(bytes, cost);
        }

        bool Admitted() const { return admitted; }

        Hold(const Hold&) = delete;
        Hold& operator=(const Hold&) = delete;

    private:
        friend class Idle;
        static inline thread_local const Hold* current = nullptr;
        CompileBudget& budget;
        std::uint64_t bytes;
        std::uint64_t cost;
        const Hold* outer;
        bool admitted = false;
    };

    class Idle {
    public:
        Idle() : hold(Hold::current) {
            if (hold != nullptr) hold->budget.leave(hold->bytes, hold->cost);
        }

        ~Idle() {
            if (hold == nullptr) return;
            std::lock_guard lock(hold->budget.mutex);
            hold->budget.held += hold->bytes;
            hold->budget.charged += hold->cost;
            ++hold->budget.running;
        }

        Idle(const Idle&) = delete;
        Idle& operator=(const Idle&) = delete;

    private:
        const Hold* hold;
    };

    static constexpr std::chrono::milliseconds RecheckInterval{250};

    explicit CompileBudget(std::uint64_t limit, unsigned builds = std::numeric_limits<unsigned>::max()) : limit(limit), limitBuilds(std::max(1u, builds)) {}
    explicit CompileBudget(Memory memory) : memory(std::move(memory)) {}
    CompileBudget(std::optional<std::uint64_t> limit, Memory memory) : limit(limit), memory(std::move(memory)) {}

    std::uint64_t Peak() const {
        std::lock_guard lock(mutex);
        return peak;
    }

    unsigned PeakBuilds() const {
        std::lock_guard lock(mutex);
        return peakBuilds;
    }

    std::uint64_t WaitingAlone() const {
        std::lock_guard lock(mutex);
        return waitingAlone;
    }

    std::size_t Waiting() const {
        std::lock_guard lock(mutex);
        return waiting.size();
    }

    unsigned Running() const {
        std::lock_guard lock(mutex);
        return running;
    }

private:
    struct Waiter {
        std::uint64_t bytes = 0;
        std::uint64_t cost = 0;
    };

    struct Turn {
        CompileBudget& budget;
        std::list<Waiter>::iterator self;
        bool alone;
        ~Turn() {
            budget.waiting.erase(self);
            if (alone) --budget.waitingAlone;
            budget.released.notify_all();
        }
    };

    std::uint64_t costOf(std::uint64_t bytes) const {
        return limit.has_value() ? 0 : memory.buildBytes + memory.bytesPerSpirvByte * bytes;
    }

    bool admits(std::list<Waiter>::iterator self) {
        if (limit.has_value()) {
            if (self->bytes > *limit) return held == 0;
            return waitingAlone == 0 && running < limitBuilds && held + self->bytes <= *limit;
        }
        if (self != waiting.begin()) return false;
        if (running == 0) return true;
        if (running >= memory.builds) return false;
        const auto headroom = memory.headroom ? memory.headroom() : std::nullopt;
        if (!headroom.has_value()) return held + self->bytes <= memory.unreadableLimit;
        return *headroom >= memory.reserve + charged + self->cost;
    }

    void leave(std::uint64_t bytes, std::uint64_t cost) {
        {
            std::lock_guard lock(mutex);
            held -= bytes;
            charged -= cost;
            --running;
        }
        released.notify_all();
    }

    mutable std::mutex mutex;
    std::condition_variable_any released;
    std::optional<std::uint64_t> limit;
    unsigned limitBuilds = std::numeric_limits<unsigned>::max();
    Memory memory;
    std::list<Waiter> waiting;
    std::uint64_t held = 0;
    std::uint64_t charged = 0;
    unsigned running = 0;
    std::uint64_t peak = 0;
    unsigned peakBuilds = 0;
    std::uint64_t waitingAlone = 0;
};

inline std::optional<std::uint64_t> CompileSettingFor(const char* name, const char* configured, std::uint64_t most) {
    if (configured == nullptr || *configured == '\0') return std::nullopt;
    std::uint64_t value = 0;
    const char* end = configured + std::strlen(configured);
    const auto parsed = std::from_chars(configured, end, value);
    if (parsed.ec == std::errc{} && parsed.ptr == end && value <= most) return value;
    std::fprintf(stderr, "[pipeline-compile] %s=%s is not a whole number from 0 to %llu; it is ignored\n", name, configured, static_cast<unsigned long long>(most));
    return std::nullopt;
}
inline constexpr std::uint64_t DefaultBackgroundCompileKiB = 8192;

inline std::optional<std::uint64_t> BackgroundCompileLimitFor(const char* configured, VkDriverId driver) {
    if (configured != nullptr) return std::strtoull(configured, nullptr, 10) * 1024u;
    if (driver != VK_DRIVER_ID_NVIDIA_PROPRIETARY) return DefaultBackgroundCompileKiB * 1024u;
    return std::nullopt;
}

inline std::optional<unsigned> BackgroundCompileBuildsFor(const char* configured) {
    const auto builds = CompileSettingFor("APS5_BACKGROUND_COMPILE_BUILDS", configured, std::numeric_limits<unsigned>::max());
    if (!builds.has_value()) return std::nullopt;
    return std::max(1u, static_cast<unsigned>(*builds));
}

inline CompileBudget::Memory BackgroundCompileMemoryFor(unsigned hardwareThreads, std::uint64_t installed) {
    CompileBudget::Memory memory;
    memory.builds = std::max(1u, hardwareThreads / 4u);
    memory.reserve = installed / 8u;
    memory.buildBytes = CompileBuildBytes;
    memory.bytesPerSpirvByte = CompileHostBytesPerSpirvByte;
    memory.unreadableLimit = DefaultBackgroundCompileKiB * 1024u;
    return memory;
}

class BackgroundCompileBudgets {
public:
    BackgroundCompileBudgets(const char* configured, CompileBudget::Memory memory, unsigned byteBuilds = std::numeric_limits<unsigned>::max())
        : configured(configured == nullptr ? std::nullopt : std::optional<std::string>{configured}),
          byteBudget(*BackgroundCompileLimitFor(configured, VK_DRIVER_ID_MAX_ENUM), byteBuilds),
          memoryBudget(std::move(memory)) {}

    CompileBudget& For(VkDriverId driver) {
        return BackgroundCompileLimitFor(configured.has_value() ? configured->c_str() : nullptr, driver).has_value() ? byteBudget : memoryBudget;
    }

private:
    std::optional<std::string> configured;
    CompileBudget byteBudget;
    CompileBudget memoryBudget;
};

inline bool HasParentComponent(const std::string& path) {
    for (std::size_t start = 0; start < path.size();) {
        const auto end = std::min(path.find('/', start), path.size());
        if (path.compare(start, end - start, "..") == 0) return true;
        start = end + 1;
    }
    return false;
}

inline std::optional<std::uint64_t> CgroupHeadroomUnder(const std::string& mount, std::string leaf, const std::function<std::optional<std::string>(const std::string&)>& readFirstWord) {
    if (leaf.empty() || leaf.front() != '/' || HasParentComponent(leaf)) return std::nullopt;
    while (leaf.size() > 1 && leaf.back() == '/') leaf.pop_back();
    std::optional<std::uint64_t> lowest;
    for (;;) {
        const auto directory = mount + (leaf == "/" ? std::string{} : leaf);
        if (const auto current = readFirstWord(directory + "/memory.current"); current.has_value() && !current->empty() && std::isdigit(static_cast<unsigned char>(current->front()))) {
            const std::uint64_t used = std::strtoull(current->c_str(), nullptr, 10);
            for (const char* file : {"/memory.max", "/memory.high"}) {
                const auto text = readFirstWord(directory + file);
                if (!text.has_value() || text->empty() || !std::isdigit(static_cast<unsigned char>(text->front()))) continue;
                const std::uint64_t limit = std::strtoull(text->c_str(), nullptr, 10);
                const auto room = limit > used ? limit - used : std::uint64_t{0};
                lowest = lowest.has_value() ? std::min(*lowest, room) : room;
            }
        }
        if (leaf == "/") break;
        const auto slash = leaf.rfind('/');
        leaf = slash == 0 ? std::string("/") : leaf.substr(0, slash);
    }
    return lowest;
}

struct CgroupMount {
    std::string mountPoint;
    std::string root;
};

inline std::string UnescapeMountField(const std::string& field) {
    std::string text;
    for (std::size_t at = 0; at < field.size(); ++at) {
        if (field[at] == '\\' && at + 3 < field.size() && std::isdigit(static_cast<unsigned char>(field[at + 1])) && std::isdigit(static_cast<unsigned char>(field[at + 2])) && std::isdigit(static_cast<unsigned char>(field[at + 3]))) {
            text.push_back(static_cast<char>((field[at + 1] - '0') * 64 + (field[at + 2] - '0') * 8 + (field[at + 3] - '0')));
            at += 3;
        } else {
            text.push_back(field[at]);
        }
    }
    return text;
}

inline std::vector<CgroupMount> Cgroup2MountsIn(const std::string& mountinfo) {
    std::vector<CgroupMount> mounts;
    for (std::size_t start = 0; start < mountinfo.size();) {
        const auto end = std::min(mountinfo.find('\n', start), mountinfo.size());
        std::vector<std::string> fields;
        for (std::size_t at = start; at < end;) {
            const auto next = std::min(mountinfo.find(' ', at), end);
            if (next > at) fields.push_back(mountinfo.substr(at, next - at));
            at = next + 1;
        }
        start = end + 1;
        const auto separator = std::find(fields.begin(), fields.end(), "-");
        if (fields.size() < 5 || separator == fields.end() || separator + 1 == fields.end() || separator - fields.begin() < 5) continue;
        if (*(separator + 1) == "cgroup2") mounts.push_back(CgroupMount{UnescapeMountField(fields[4]), UnescapeMountField(fields[3])});
    }
    return mounts;
}

inline std::optional<std::string> CgroupPathUnderMount(const std::string& membership, const std::string& root) {
    if (membership.empty() || membership.front() != '/' || HasParentComponent(membership)) return std::nullopt;
    if (root.empty() || root == "/") return membership;
    if (membership == root) return std::string("/");
    if (membership.size() > root.size() && membership.compare(0, root.size(), root) == 0 && membership[root.size()] == '/') return membership.substr(root.size());
    return std::nullopt;
}

inline std::optional<CgroupMount> Cgroup2MountFor(const std::vector<CgroupMount>& mounts, const std::string& membership) {
    std::optional<CgroupMount> chosen;
    for (const auto& mount : mounts) {
        if (!CgroupPathUnderMount(membership, mount.root).has_value()) continue;
        if (!chosen.has_value() || mount.root.size() < chosen->root.size()) chosen = mount;
    }
    return chosen;
}

CompileBudget& BackgroundCompileBudget(VkDriverId driver);

inline std::uint64_t CompileReserveFor(std::uint64_t installed, const char* configured) {
    if (const auto mib = CompileSettingFor("APS5_COMPILE_RESERVE_MB", configured, std::numeric_limits<std::uint64_t>::max() >> 20u)) return *mib << 20u;
    return installed / 8u;
}

class CompileMemory {
public:
    using Headroom = std::function<std::optional<std::uint64_t>()>;

    static constexpr std::uint64_t BuildBytes = CompileBuildBytes;
    static constexpr std::uint64_t HostBytesPerSpirvByte = CompileHostBytesPerSpirvByte;
    static constexpr std::uint64_t ReportedSkips = 16;
    static constexpr std::chrono::milliseconds RetryDrainTimeout{1000};

    static std::uint64_t EstimateHostBytes(std::uint64_t spirvBytes) { return BuildBytes + spirvBytes * HostBytesPerSpirvByte; }

    class Idle;

    class Background {
    public:
        Background(CompileMemory& memory, std::uint64_t spirvBytes, std::function<void()> blocked) : Background(memory, spirvBytes, std::stop_token{}, std::move(blocked)) {}

        Background(CompileMemory& memory, std::uint64_t spirvBytes, std::stop_token stop = {}, std::function<void()> blocked = {}, bool awaited = false) : memory(memory), bytes(EstimateHostBytes(spirvBytes)), outer(current) {
            std::unique_lock lock(memory.mutex);
            bool fits = false;
            const auto decided = [&] {
                if (stop.stop_requested()) return true;
                if (memory.retrying != 0) return false;
                const auto available = memory.headroom();
                const auto job = memory.jobHeadroom ? memory.jobHeadroom() : std::nullopt;
                const auto unlimited = std::numeric_limits<std::uint64_t>::max();
                const auto host = available ? *available - std::min(*available, memory.reserve) : unlimited;
                const auto usable = std::min(host, job.value_or(unlimited));
                const auto firstUse = std::max(memory.largest, bytes);
                const auto needed = bytes + firstUse + memory.backgroundBytes + memory.foregroundBytes;
                fits = (!available || *available >= memory.reserve) && needed <= usable;
                if (fits) return true;
                if (memory.background != 0 || memory.foreground != 0) return false;
                fits = awaited;
                if (fits) return true;
                if (++memory.skipped <= ReportedSkips) std::fprintf(stderr, "[pipeline-compile] background compile skipped: it needs about %llu MiB of host memory and room for a %llu MiB compile at use, and %llu MiB are usable after reserve and job limits\n", static_cast<unsigned long long>(bytes >> 20u), static_cast<unsigned long long>(firstUse >> 20u), static_cast<unsigned long long>(usable >> 20u));
                return true;
            };
            if (!decided()) {
                if (blocked) {
                    lock.unlock();
                    std::exchange(blocked, {})();
                    lock.lock();
                }
                struct Wait {
                    std::uint64_t& count;
                    explicit Wait(std::uint64_t& count) : count(count) { ++count; }
                    ~Wait() { --count; }
                } waiting(memory.backgroundWaiting);
                while (!memory.changed.wait_for(lock, stop, memory.poll, decided)) {}
            }
            if (!fits || stop.stop_requested()) return;
            admitted = true;
            memory.largest = std::max(memory.largest, bytes);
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

    class Batch {
    public:
        Batch() : outer(batched) { batched = true; }
        ~Batch() { batched = outer; }

        Batch(const Batch&) = delete;
        Batch& operator=(const Batch&) = delete;

    private:
        bool outer;
    };

    explicit CompileMemory(Headroom headroom, std::chrono::milliseconds poll = std::chrono::milliseconds(500), std::uint64_t reserve = 0, Headroom jobHeadroom = {}, std::chrono::milliseconds retryDrainTimeout = RetryDrainTimeout) : headroom(std::move(headroom)), jobHeadroom(std::move(jobHeadroom)), poll(poll), retryDrainTimeout(retryDrainTimeout), reserve(reserve) {}

    VkResult Compile(std::uint64_t spirvBytes, const char* what, const std::function<VkResult()>& create) {
        if (current != nullptr && &current->memory == this) return create();
        const auto bytes = EstimateHostBytes(spirvBytes);
        const auto inBatch = batched;
        {
            std::lock_guard lock(mutex);
            if (inBatch) batchActive.insert(bytes);
            ++foreground;
            foregroundBytes += bytes;
            if (inBatch) batchBytes += bytes;
            largest = std::max(largest, foregroundBytes - batchBytes + (batchActive.empty() ? 0 : *batchActive.rbegin()));
        }
        struct Leave {
            CompileMemory& memory;
            std::uint64_t bytes;
            bool inBatch;
            bool retrying = false;
            ~Leave() {
                {
                    std::lock_guard lock(memory.mutex);
                    if (retrying) --memory.retrying;
                    if (inBatch) {
                        memory.batchBytes -= bytes;
                        memory.batchActive.erase(memory.batchActive.find(bytes));
                    }
                    --memory.foreground;
                    memory.foregroundBytes -= bytes;
                }
                memory.changed.notify_all();
            }
        } leave{*this, bytes, inBatch};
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

    std::uint64_t BackgroundWaiting() const {
        std::lock_guard lock(mutex);
        return backgroundWaiting;
    }

    std::uint64_t ForegroundInFlight() const {
        std::lock_guard lock(mutex);
        return foreground;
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
    static inline thread_local bool batched = false;
    mutable std::mutex mutex;
    std::condition_variable_any changed;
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
    std::uint64_t batchBytes = 0;
    std::multiset<std::uint64_t> batchActive;
    std::uint64_t retrying = 0;
    std::uint64_t retries = 0;
    std::uint64_t drainedRetries = 0;
    std::uint64_t expiredRetries = 0;
    std::uint64_t skipped = 0;
    std::uint64_t largest = 0;
};

std::optional<std::uint64_t> HostCompileHeadroom();
std::uint64_t InstalledHostMemory();
std::uint64_t ConfiguredCompileReserve();
CompileMemory& PipelineCompileMemory(CompileMemory* override = nullptr);

}

#endif
