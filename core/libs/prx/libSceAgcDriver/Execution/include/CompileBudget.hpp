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
#include <string>
#include <system_error>
#include <utility>
#include <vulkan/vulkan_core.h>

namespace AgcDriver {

class CompileBudget {
public:
    class Idle;

    class Hold {
    public:
        Hold(CompileBudget& budget, std::uint64_t bytes) : budget(budget), bytes(bytes), outer(current) {
            {
                std::unique_lock lock(budget.mutex);
                const auto self = budget.waiting.insert(budget.waiting.end(), bytes);
                const bool alone = budget.limit.has_value() && bytes > *budget.limit;
                if (alone) ++budget.waitingAlone;
                const Turn turn{budget, self, alone};
                budget.released.wait(lock, [&] { return budget.admits(self); });
                budget.held += bytes;
                ++budget.running;
                budget.peak = std::max(budget.peak, budget.held);
                budget.peakBuilds = std::max(budget.peakBuilds, budget.running);
            }
            current = this;
        }

        ~Hold() {
            current = outer;
            budget.leave(bytes);
        }

        Hold(const Hold&) = delete;
        Hold& operator=(const Hold&) = delete;

    private:
        friend class Idle;
        static inline thread_local const Hold* current = nullptr;
        CompileBudget& budget;
        std::uint64_t bytes;
        const Hold* outer;
    };

    class Idle {
    public:
        Idle() : hold(Hold::current) {
            if (hold != nullptr) hold->budget.leave(hold->bytes);
        }

        ~Idle() {
            if (hold == nullptr) return;
            std::lock_guard lock(hold->budget.mutex);
            hold->budget.held += hold->bytes;
            ++hold->budget.running;
        }

        Idle(const Idle&) = delete;
        Idle& operator=(const Idle&) = delete;

    private:
        const Hold* hold;
    };

    explicit CompileBudget(std::uint64_t limit) : limit(limit) {}
    CompileBudget(std::optional<std::uint64_t> limit, unsigned builds) : limit(limit), builds(std::max(1u, builds)) {}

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
    struct Turn {
        CompileBudget& budget;
        std::list<std::uint64_t>::iterator self;
        bool alone;
        ~Turn() {
            budget.waiting.erase(self);
            if (alone) --budget.waitingAlone;
            budget.released.notify_all();
        }
    };

    bool admits(std::list<std::uint64_t>::iterator self) const {
        if (limit.has_value()) {
            if (*self > *limit) return held == 0;
            return waitingAlone == 0 && held + *self <= *limit;
        }
        return self == waiting.begin() && running < builds;
    }

    void leave(std::uint64_t bytes) {
        {
            std::lock_guard lock(mutex);
            held -= bytes;
            --running;
        }
        released.notify_all();
    }

    mutable std::mutex mutex;
    std::condition_variable released;
    std::optional<std::uint64_t> limit;
    unsigned builds = 1;
    std::list<std::uint64_t> waiting;
    std::uint64_t held = 0;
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

inline std::optional<std::uint64_t> BackgroundCompileLimitFor(const char* configured) {
    const auto kib = CompileSettingFor("APS5_BACKGROUND_COMPILE_KIB", configured, std::numeric_limits<std::uint64_t>::max() / 1024u);
    if (!kib.has_value()) return std::nullopt;
    return *kib * 1024u;
}

inline unsigned BackgroundCompileBuildsFor(const char* configured, unsigned hardwareThreads) {
    if (const auto builds = CompileSettingFor("APS5_BACKGROUND_COMPILE_BUILDS", configured, std::numeric_limits<unsigned>::max())) return std::max(1u, static_cast<unsigned>(*builds));
    return std::clamp(hardwareThreads / 4u, 1u, 3u);
}

inline std::uint64_t CompileReserveFor(std::uint64_t installed, const char* configured) {
    return std::max(installed / 8u, CompileSettingFor("APS5_COMPILE_RESERVE_MB", configured, std::numeric_limits<std::uint64_t>::max() >> 20u).value_or(0) << 20u);
}

class CompileMemory {
public:
    using Headroom = std::function<std::optional<std::uint64_t>()>;

    static constexpr std::uint64_t BuildBytes = std::uint64_t{128} << 20u;
    static constexpr std::uint64_t HostBytesPerSpirvByte = 576;
    static constexpr std::uint64_t ReportedSkips = 16;

    static std::uint64_t EstimateHostBytes(std::uint64_t spirvBytes) { return BuildBytes + spirvBytes * HostBytesPerSpirvByte; }

    class Idle;

    class Background {
    public:
        Background(CompileMemory& memory, std::uint64_t spirvBytes) : memory(memory), bytes(EstimateHostBytes(spirvBytes)), outer(current) {
            std::unique_lock lock(memory.mutex);
            memory.largest = std::max(memory.largest, bytes);
            for (;;) {
                if (memory.retrying == 0) {
                    const auto available = memory.headroom();
                    const auto needed = bytes + memory.largest + memory.backgroundBytes + memory.foregroundBytes;
                    if (available.has_value() && *available >= memory.reserve && needed <= *available - memory.reserve) break;
                    if (memory.background == 0 && memory.foreground == 0) {
                        if (++memory.skipped > ReportedSkips) return;
                        if (available.has_value()) std::fprintf(stderr, "[pipeline-compile] background compile skipped: it needs about %llu MiB of host memory and room for a %llu MiB compile at use, and %llu MiB are available, %llu MiB of them reserved\n", static_cast<unsigned long long>(bytes >> 20u), static_cast<unsigned long long>(memory.largest >> 20u), static_cast<unsigned long long>(*available >> 20u), static_cast<unsigned long long>(memory.reserve >> 20u));
                        else std::fprintf(stderr, "[pipeline-compile] background compile skipped: the free host memory could not be read\n");
                        return;
                    }
                }
                memory.changed.wait_for(lock, memory.poll);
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

    explicit CompileMemory(Headroom headroom, std::chrono::milliseconds poll = std::chrono::milliseconds(500), std::uint64_t reserve = 0) : headroom(std::move(headroom)), poll(poll), reserve(reserve) {}

    VkResult Compile(std::uint64_t spirvBytes, const char* what, const std::function<VkResult()>& create) {
        if (current != nullptr && &current->memory == this) return create();
        const auto bytes = EstimateHostBytes(spirvBytes);
        {
            std::lock_guard lock(mutex);
            ++foreground;
            foregroundBytes += bytes;
            largest = std::max(largest, foregroundBytes);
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
            std::fprintf(stderr, "[pipeline-compile] %s returned %d for %llu SPIR-V bytes; retrying once after %llu background compiles finish\n", what, static_cast<int>(result), static_cast<unsigned long long>(spirvBytes), static_cast<unsigned long long>(background));
            changed.wait(lock, [&] { return background == 0; });
        }
        return create();
    }

    std::uint64_t BackgroundInFlight() const {
        std::lock_guard lock(mutex);
        return background;
    }

    std::uint64_t ForegroundInFlight() const {
        std::lock_guard lock(mutex);
        return foreground;
    }

    std::uint64_t Retries() const {
        std::lock_guard lock(mutex);
        return retries;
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
    std::chrono::milliseconds poll;
    std::uint64_t reserve;
    std::uint64_t background = 0;
    std::uint64_t backgroundBytes = 0;
    std::uint64_t foreground = 0;
    std::uint64_t foregroundBytes = 0;
    std::uint64_t retrying = 0;
    std::uint64_t retries = 0;
    std::uint64_t skipped = 0;
    std::uint64_t largest = 0;
};

std::optional<std::uint64_t> HostCompileHeadroom();
std::uint64_t InstalledHostMemory();

inline CompileMemory& PipelineCompileMemory() {
    static CompileMemory memory(HostCompileHeadroom, std::chrono::milliseconds(500), CompileReserveFor(InstalledHostMemory(), std::getenv("APS5_COMPILE_RESERVE_MB")));
    return memory;
}

inline std::optional<std::uint64_t> CgroupHeadroomUnder(const std::string& mount, std::string leaf, const std::function<std::optional<std::string>(const std::string&)>& readFirstWord) {
    if (leaf.empty() || leaf.front() != '/' || leaf.find("/..") != std::string::npos) leaf = "/";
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

CompileBudget& BackgroundCompileBudget();

}

#endif
