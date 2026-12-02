#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_COMPILEBUDGET_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_COMPILEBUDGET_HPP

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <list>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace AgcDriver {

class CompileBudget {
public:
    struct Memory {
        unsigned builds = 1;
        std::uint64_t reserve = 0;
        std::uint64_t buildBytes = 0;
        std::uint64_t bytesPerSpirvByte = 0;
        std::function<std::optional<std::uint64_t>()> headroom;
    };

    class Hold {
    public:
        Hold(CompileBudget& budget, std::uint64_t bytes) : budget(budget), bytes(bytes), cost(budget.costOf(bytes)) {
            std::unique_lock lock(budget.mutex);
            const bool alone = budget.limit.has_value() && bytes > *budget.limit;
            if (alone) ++budget.waitingAlone;
            const auto self = budget.waiting.insert(budget.waiting.end(), Waiter{bytes, cost});
            while (!budget.admits(self)) {
                if (budget.limit.has_value()) budget.released.wait(lock);
                else budget.released.wait_for(lock, RecheckInterval);
            }
            budget.waiting.erase(self);
            if (alone) --budget.waitingAlone;
            budget.held += bytes;
            budget.charged += cost;
            ++budget.running;
            budget.peak = std::max(budget.peak, budget.held);
            budget.peakBuilds = std::max(budget.peakBuilds, budget.running);
            lock.unlock();
            budget.released.notify_all();
        }

        ~Hold() {
            {
                std::lock_guard lock(budget.mutex);
                budget.held -= bytes;
                budget.charged -= cost;
                --budget.running;
            }
            budget.released.notify_all();
        }

        Hold(const Hold&) = delete;
        Hold& operator=(const Hold&) = delete;

    private:
        CompileBudget& budget;
        std::uint64_t bytes;
        std::uint64_t cost;
    };

    static constexpr std::chrono::milliseconds RecheckInterval{250};

    explicit CompileBudget(std::uint64_t limit) : limit(limit) {}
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

private:
    struct Waiter {
        std::uint64_t bytes = 0;
        std::uint64_t cost = 0;
    };

    std::uint64_t costOf(std::uint64_t bytes) const {
        return limit.has_value() ? 0 : memory.buildBytes + memory.bytesPerSpirvByte * bytes;
    }

    bool admits(std::list<Waiter>::iterator self) {
        if (limit.has_value()) {
            if (self->bytes > *limit) return held == 0;
            return waitingAlone == 0 && held + self->bytes <= *limit;
        }
        if (self != waiting.begin()) return false;
        if (running == 0) return true;
        if (running >= memory.builds) return false;
        const auto headroom = memory.headroom ? memory.headroom() : std::nullopt;
        return !headroom.has_value() || *headroom >= memory.reserve + charged + self->cost;
    }

    mutable std::mutex mutex;
    std::condition_variable released;
    std::optional<std::uint64_t> limit;
    Memory memory;
    std::list<Waiter> waiting;
    std::uint64_t held = 0;
    std::uint64_t charged = 0;
    unsigned running = 0;
    std::uint64_t peak = 0;
    unsigned peakBuilds = 0;
    std::uint64_t waitingAlone = 0;
};

inline std::optional<std::uint64_t> BackgroundCompileLimitFor(const char* configured) {
    if (configured == nullptr || *configured == '\0') return std::nullopt;
    return std::strtoull(configured, nullptr, 10) * 1024u;
}

inline CompileBudget::Memory BackgroundCompileMemoryFor(unsigned hardwareThreads, std::uint64_t installed) {
    CompileBudget::Memory memory;
    memory.builds = std::max(1u, hardwareThreads / 4u);
    memory.reserve = installed / 8u;
    memory.buildBytes = std::uint64_t{128} << 20u;
    memory.bytesPerSpirvByte = 576;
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
