#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/ArmingEnds.hpp"
#if defined(__linux__)
#include "prx/libc/include/specifics/linux/HostMapping.hpp"
#endif
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <limits>
#include <map>
#include <mutex>
#include <new>
#include <shared_mutex>
#include <span>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(__linux__)
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <linux/fs.h>
#include <linux/futex.h>
#include <linux/userfaultfd.h>
#include <pthread.h>
#include <sched.h>
#include <semaphore.h>
#include <string>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

#if defined(__APPLE__)
#include <atomic>
#include <cerrno>
#include <csignal>
#include <cstring>
#include <mach/mach.h>
#include <mach/mach_vm.h>
#include <mach/semaphore.h>
#include <pthread.h>
#include <sched.h>
#include <sys/mman.h>
#include <sys/ucontext.h>
#include <unistd.h>
#endif

#if (defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)) || defined(__APPLE__)
#define APS5_GUEST_WRITE_WATCH 1
#endif

#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
#define APS5_LINUX_READ_TRAPS 1
#endif

#if defined(_WIN32)
#define APS5_WINDOWS_READ_TRAPS 1
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/WindowsMappings.hpp"
#include "prx/libc/include/general/ThreadName.hpp"
#include <windows.h>
#endif

namespace GuestWriteWatch {
namespace {

std::atomic<void (*)(std::uintptr_t, std::size_t)> g_publicationInvalidator{nullptr};

#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
void invalidateRestoredPublicationRange(std::uintptr_t begin, std::uintptr_t end) noexcept {
    if (end <= begin) return;
    if (const auto callback = g_publicationInvalidator.load(std::memory_order_acquire)) callback(begin, end - begin);
}
constexpr std::uintptr_t PageBytes = 4096;

char g_unavailableReason[192];
thread_local char t_registrationFailure[192];

void noteReadTrapProtectionChange(std::uintptr_t begin, std::uintptr_t end) noexcept;
bool beginReadTrapPublication(std::uintptr_t begin, std::uintptr_t end) noexcept;
void endReadTrapPublication() noexcept;
std::atomic<std::uint64_t> g_publicationRestoreGeneration{0};

class PublicationLock {
public:
    bool tryLock() {
        return !_held.test_and_set(std::memory_order_acquire);
    }

    void lock() {
        while (!tryLock()) {
#if defined(__x86_64__)
            __builtin_ia32_pause();
#else
            sched_yield();
#endif
        }
    }

    void unlock() {
        _held.clear(std::memory_order_release);
    }

private:
    std::atomic_flag _held = ATOMIC_FLAG_INIT;
};

class Watch {
    struct PublicationRun {
        std::uintptr_t begin;
        std::uintptr_t end;
        int protection;
    };
    struct PublicationSlot {
        std::atomic<std::uintptr_t> begin{0};
        std::atomic<std::uintptr_t> end{0};
        std::atomic<int> protection{0};
    };
    static constexpr std::size_t PublicationRunCapacity = 1024;
    static constexpr std::size_t RecentPublicationRangeCount = 256;

    struct RecentPublicationRange {
        std::atomic<std::uint64_t> generation{0};
        std::atomic<std::uintptr_t> begin{0};
        std::atomic<std::uintptr_t> end{0};
    };

public:
    static Watch& Get() {
        static auto* watch = new Watch;
        return *watch;
    }

    bool Available() const {
        return _pagemap >= 0;
    }

    bool BeginPublication(std::uintptr_t address, std::size_t bytes) {
        if (!Available() || bytes == 0 || address + bytes < address) return false;
        const auto first = address & ~(PageBytes - 1);
        const auto last = (address + bytes + PageBytes - 1) & ~(PageBytes - 1);
        if (last <= first) return false;
        std::vector<PublicationRun> opened;
        _publicationState.lock();
        startRecoveryWorker();
        if (_publicationRecovery.load(std::memory_order_acquire)) {
            if (!recoverPublicationLocked()) {
                _publicationState.unlock();
                return false;
            }
        }
        if (_publication.load(std::memory_order_acquire)) {
            _publicationState.unlock();
            return false;
        }
        std::vector<PublicationRun> runs;
        try {
            HostMapping::Walk(first, last, "write watch publication", [&](const HostMapping::Mapping& mapping) {
                const auto begin = std::max<std::uintptr_t>(mapping.start, first);
                const auto end = std::min<std::uintptr_t>(mapping.end, last);
                if (begin >= end) return;
                const int protection = (mapping.readable ? PROT_READ : 0) | (mapping.writable ? PROT_WRITE : 0) | (mapping.executable ? PROT_EXEC : 0);
                runs.push_back({begin, end, protection});
            });
        } catch (...) {
            _publicationState.unlock();
            return false;
        }
        if (runs.empty() || runs.size() > PublicationRunCapacity) {
            _publicationState.unlock();
            return false;
        }
        {
            std::shared_lock lock(_lock);
            if (!covers(first, last)) {
                _publicationState.unlock();
                return false;
            }
        }
        try {
            opened.reserve(runs.size());
        } catch (...) {
            _publicationState.unlock();
            return false;
        }
        if (!beginReadTrapPublication(first, last)) {
            _publicationState.unlock();
            return false;
        }
        _publicationBegin.store(first, std::memory_order_relaxed);
        _publicationEnd.store(last, std::memory_order_relaxed);
        publishPublicationRunsLocked(runs);
        _publication.store(true, std::memory_order_release);
        try {
            for (const auto& run : runs) {
                if ((run.protection & PROT_WRITE) == 0) continue;
                opened.push_back(run);
                if (::mprotect(reinterpret_cast<void*>(run.begin), run.end - run.begin, run.protection & ~PROT_WRITE) != 0) {
                    abortPublicationLocked(opened);
                    _publicationState.unlock();
                    return false;
                }
            }
        } catch (...) {
            abortPublicationLocked(opened);
            _publicationState.unlock();
            return false;
        }
        for (const auto& run : opened) noteReadTrapProtectionChange(run.begin, run.end);
        _publicationState.unlock();
        return true;
    }

    void abortPublicationLocked(const std::vector<PublicationRun>& opened) noexcept {
        bool restored = true;
        bool anyRestored = false;
        for (const auto& run : opened) {
            if (::mprotect(reinterpret_cast<void*>(run.begin), run.end - run.begin, run.protection) != 0) restored = false;
            else {
                anyRestored = true;
                invalidateRestoredPublicationRange(run.begin, run.end);
            }
        }
        if (anyRestored) notePublicationRestored();
        if (restored) {
            for (const auto& run : opened) noteReadTrapProtectionChange(run.begin, run.end);
            recordPublicationRangeLocked();
            clearPublicationRunsLocked();
            _publicationRecovery.store(false, std::memory_order_release);
            _publication.store(false, std::memory_order_release);
            endReadTrapPublication();
        } else {
            _publicationRecovery.store(true, std::memory_order_release);
        }
    }

    void EndPublication() noexcept {
        _publicationState.lock();
        if (!_publication.load(std::memory_order_acquire)) {
            _publicationState.unlock();
            return;
        }
        const auto count = snapshotPublicationRunsLocked();
        if (count == 0) {
            recordPublicationRangeLocked();
            _publicationRecovery.store(false, std::memory_order_release);
            _publication.store(false, std::memory_order_release);
            endReadTrapPublication();
            _publicationState.unlock();
            return;
        }
        const std::span<const PublicationRun> runs(_publicationSnapshot.data(), count);
        armPublicationRuns(runs);
        if (!restorePublicationRuns(runs) || !verifyPublicationRuns(runs)) {
            _publicationRecovery.store(true, std::memory_order_release);
            _publicationState.unlock();
            return;
        }
        for (const auto& run : runs) {
            if ((run.protection & PROT_WRITE) != 0) noteReadTrapProtectionChange(run.begin, run.end);
        }
        notePublicationRestored();
        recordPublicationRangeLocked();
        clearPublicationRunsLocked();
        _publicationRecovery.store(false, std::memory_order_release);
        _publication.store(false, std::memory_order_release);
        endReadTrapPublication();
        _publicationState.unlock();
    }

    void recordPublicationRangeLocked() noexcept {
        const auto begin = _publicationBegin.load(std::memory_order_relaxed);
        const auto end = _publicationEnd.load(std::memory_order_relaxed);
        if (begin == 0 || end <= begin) return;
        auto& slot = _recentPublications[_recentPublicationNext.fetch_add(1, std::memory_order_relaxed) % RecentPublicationRangeCount];
        slot.generation.fetch_add(1, std::memory_order_release);
        slot.begin.store(begin, std::memory_order_relaxed);
        slot.end.store(end, std::memory_order_relaxed);
        slot.generation.fetch_add(1, std::memory_order_release);
    }

    bool recentPublicationRange(std::uintptr_t address) const noexcept {
        for (const auto& slot : _recentPublications) {
            const auto before = slot.generation.load(std::memory_order_acquire);
            if ((before & 1u) != 0u) continue;
            const auto begin = slot.begin.load(std::memory_order_relaxed);
            const auto end = slot.end.load(std::memory_order_relaxed);
            const auto after = slot.generation.load(std::memory_order_acquire);
            if (before == after && address >= begin && address < end) return true;
        }
        return false;
    }

    bool HandleFault(std::uintptr_t address, bool write) {
        if (!write) return false;
        const auto outside = _publicationRunsGeneration.load(std::memory_order_acquire);
        if (address < _publicationBegin.load(std::memory_order_relaxed) || address >= _publicationEnd.load(std::memory_order_relaxed)) {
            if (!recentPublicationRange(address)) return false;
            if (publicationPageWritable(address)) return true;
            if (_publicationRunsGeneration.load(std::memory_order_acquire) == outside) return false;
        }
        timespec started{};
        static_cast<void>(clock_gettime(CLOCK_MONOTONIC, &started));
        unsigned spins = 0;
        auto awaited = outside;
        for (;;) {
            const auto observed = _publicationRunsGeneration.load(std::memory_order_acquire);
            if (observed != awaited) {
                awaited = observed;
                static_cast<void>(clock_gettime(CLOCK_MONOTONIC, &started));
            }
            if (_publicationRecovery.load(std::memory_order_acquire)) {
                if (publicationPageWritable(address)) return true;
                if (!requestPublicationRecovery()) return false;
                continue;
            }
            if (_publication.load(std::memory_order_acquire)) {
                bool opened = false;
                bool consistent = true;
                for (;;) {
                    const auto before = _publicationRunsGeneration.load(std::memory_order_acquire);
                    if ((before & 1u) != 0u) {
                        consistent = false;
                        break;
                    }
                    const auto count = _publicationRunCount.load(std::memory_order_acquire);
                    opened = false;
                    for (std::size_t index = 0; index < count; ++index) {
                        const auto begin = _publicationRuns[index].begin.load(std::memory_order_relaxed);
                        const auto end = _publicationRuns[index].end.load(std::memory_order_relaxed);
                        const auto protection = _publicationRuns[index].protection.load(std::memory_order_relaxed);
                        if (address >= begin && address < end && (protection & PROT_WRITE) != 0) {
                            opened = true;
                            break;
                        }
                    }
                    const auto after = _publicationRunsGeneration.load(std::memory_order_acquire);
                    if (before != after) consistent = false;
                    break;
                }
                if (consistent && !opened) {
                    if (publicationPageWritable(address)) return true;
                    if (_publicationRunsGeneration.load(std::memory_order_acquire) == observed) return false;
                }
            } else {
                if (publicationPageWritable(address)) return true;
                if (_publication.load(std::memory_order_acquire) || _publicationRecovery.load(std::memory_order_acquire)) continue;
                if (_publicationRunsGeneration.load(std::memory_order_acquire) == observed) return false;
            }
            if ((++spins & 0x3ffu) == 0) {
                timespec now{};
                if (clock_gettime(CLOCK_MONOTONIC, &now) == 0 && now.tv_sec - started.tv_sec >= 2) return false;
            }
#if defined(__x86_64__)
            __builtin_ia32_pause();
#else
            sched_yield();
#endif
        }
    }

    void Register(std::uintptr_t begin, std::uintptr_t end) {
        if (!Available() || end <= begin) return;
        t_registrationFailure[0] = '\0';
        std::unique_lock lock(_lock);
        remove(_ranges, begin, end);
        remove(_fresh, begin, end);
        cut(begin, end);
        _topology.fetch_add(1, std::memory_order_release);
        uffdio_register registration{};
        registration.range.start = begin;
        registration.range.len = end - begin;
        registration.mode = UFFDIO_REGISTER_MODE_WP;
        if (ioctl(_uffd, UFFDIO_REGISTER, &registration) != 0) {
            const int error = errno;
            std::snprintf(t_registrationFailure, sizeof(t_registrationFailure), "UFFDIO_REGISTER of 0x%llx+0x%llx failed (%s, errno %d)", static_cast<unsigned long long>(begin), static_cast<unsigned long long>(end - begin), std::strerror(error), error);
            static bool reported = false;
            if (!reported) {
                reported = true;
                std::fprintf(stderr, "[memory] write watch: cannot register 0x%llx+0x%llx (%s); the range stays unwatched\n", static_cast<unsigned long long>(begin), static_cast<unsigned long long>(end - begin), std::strerror(error));
            }
            return;
        }
        insert(_ranges, begin, end);
        insert(_fresh, begin, end);
        _topology.fetch_add(1, std::memory_order_release);
    }

    static const char* RegistrationFailure() {
        return t_registrationFailure;
    }

    bool Unregister(std::uintptr_t begin, std::uintptr_t end, bool keepAliases) {
        if (!Available() || end <= begin) return false;
        std::unique_lock lock(_lock);
        const bool watched = remove(_ranges, begin, end);
        remove(_fresh, begin, end);
        if (!keepAliases) cut(begin, end);
        _topology.fetch_add(1, std::memory_order_release);
        return watched;
    }

    bool Alias(std::uintptr_t first, std::uintptr_t second, std::uintptr_t bytes) {
        if (!Available() || bytes == 0 || first == second || (first | second | bytes) % PageBytes != 0) return false;
        std::unique_lock lock(_lock);
        if (!covers(first, first + bytes) || !covers(second, second + bytes)) return false;
        link(first, first + bytes, second);
        link(second, second + bytes, first);
        for (const auto view : {first, second}) {
            remove(_fresh, view, view + bytes);
            insert(_fresh, view, view + bytes);
        }
        return true;
    }

    std::uint64_t Topology() const {
        return _topology.load(std::memory_order_acquire);
    }

    std::uint64_t LinkVersion() const {
        return _linkVersion.load(std::memory_order_acquire);
    }

    bool Linked(std::uintptr_t begin, std::uintptr_t end) {
        std::shared_lock lock(_lock);
        return !translations(begin, end).empty();
    }

    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> Views(std::uintptr_t begin, std::uintptr_t end) {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> found{{begin, end}};
        const std::shared_lock lock(_lock, std::try_to_lock);
        if (!lock.owns_lock()) return {{1, std::numeric_limits<std::uintptr_t>::max()}};
        for (std::size_t next = 0; next < found.size(); ++next) {
            const auto [from, to] = found[next];
            for (const auto& [left, right, partner] : translations(from, to)) {
                const auto last = partner + (right - left);
                if (std::ranges::any_of(found, [&](const auto& view) { return view.first <= partner && last <= view.second; })) continue;
                if (found.size() == ViewCapacity) return {{1, std::numeric_limits<std::uintptr_t>::max()}};
                found.emplace_back(partner, last);
            }
        }
        return found;
    }

    bool AliasRanges(std::uintptr_t begin, std::uintptr_t end, std::uintptr_t* ranges, std::size_t capacity, std::size_t* count, std::uint64_t* stamp) {
        *count = 0;
        if (!Available() || end <= begin || capacity == 0) return false;
        std::shared_lock lock(_lock);
        if (!covers(begin, end) && translations(begin, end).empty()) return false;
        if (stamp != nullptr) *stamp = _linkVersion.load(std::memory_order_relaxed);
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> found{{begin, end}};
        const auto limit = 4 * capacity;
        for (std::size_t next = 0; next < found.size(); ++next) {
            const auto [from, to] = found[next];
            if (!covers(from, to)) {
                ranges[0] = begin;
                ranges[1] = end;
                *count = 1;
                return false;
            }
            for (const auto& [left, right, partner] : translations(from, to)) {
                std::vector<std::pair<std::uintptr_t, std::uintptr_t>> pieces{{partner, partner + (right - left)}};
                for (const auto& [low, high] : found) {
                    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> remaining;
                    for (const auto& [first, last] : pieces) {
                        if (high <= first || last <= low) {
                            remaining.emplace_back(first, last);
                            continue;
                        }
                        if (first < low) remaining.emplace_back(first, low);
                        if (high < last) remaining.emplace_back(high, last);
                    }
                    pieces = std::move(remaining);
                }
                for (const auto& piece : pieces) {
                    if (found.size() == limit) {
                        *count = capacity;
                        return false;
                    }
                    found.push_back(piece);
                }
            }
        }
        std::sort(found.begin(), found.end());
        std::size_t merged = 0;
        for (const auto& [first, last] : found) {
            if (merged != 0 && first <= ranges[2 * merged - 1]) {
                ranges[2 * merged - 1] = std::max<std::uintptr_t>(ranges[2 * merged - 1], last);
                continue;
            }
            if (merged == capacity) {
                *count = capacity;
                return false;
            }
            ranges[2 * merged] = first;
            ranges[2 * merged + 1] = last;
            ++merged;
        }
        *count = merged;
        return true;
    }

    bool Covers(std::uintptr_t begin, std::uintptr_t end) {
        if (!Available()) return false;
        std::shared_lock lock(_lock);
        return covers(begin, end);
    }

    bool Overlaps(std::uintptr_t begin, std::uintptr_t end) {
        if (!Available()) return false;
        std::shared_lock lock(_lock);
        const auto next = _ranges.upper_bound(begin);
        return (next != _ranges.begin() && std::prev(next)->second > begin) || (next != _ranges.end() && next->first < end);
    }

    bool Collect(std::uintptr_t begin, std::uintptr_t end, void (*written)(void*, std::uintptr_t, std::uintptr_t), void (*unreached)(void*, std::uintptr_t, std::uintptr_t), void* context) {
        if (!Available()) return false;
        begin &= ~(PageBytes - 1);
        end = (end + PageBytes - 1) & ~(PageBytes - 1);
        if (end <= begin) return true;
        const auto plan = aliasPlan(begin, end);
        const auto report = unreached != nullptr ? &Fanout::ReportUnreached : nullptr;
        Fanout fanout{this, begin, end, plan.version, &plan.own, written, unreached, context};
        if (!takeFresh(begin, end, true, &Fanout::Report, report, &fanout) || !scanWritten(begin, end, &Fanout::Report, report, &fanout)) return unreachAliases(plan, 0, written, unreached, context);
        for (std::size_t index = 0; index < plan.aliases.size(); ++index) {
            const auto& alias = plan.aliases[index];
            Fanout through{this, alias.begin, alias.end, plan.version, &alias.translations, written, unreached, context};
            if (!takeFresh(alias.begin, alias.end, false, &Fanout::Report, report, &through) || !scanWritten(alias.begin, alias.end, &Fanout::Report, report, &through)) return unreachAliases(plan, index, written, unreached, context);
        }
        return true;
    }

    bool CollectFresh(std::uintptr_t begin, std::uintptr_t end, void (*written)(void*, std::uintptr_t, std::uintptr_t), void* context) {
        if (!Available()) return false;
        begin &= ~(PageBytes - 1);
        end = (end + PageBytes - 1) & ~(PageBytes - 1);
        if (end <= begin) return true;
        const auto plan = aliasPlan(begin, end);
        if (plan.aliases.empty()) {
            std::shared_lock lock(_lock);
            auto it = _fresh.upper_bound(begin);
            if (it != _fresh.begin()) --it;
            while (it != _fresh.end() && it->first < end && it->second <= begin) ++it;
            if (it == _fresh.end() || it->first >= end) return true;
        }
        Fanout fanout{this, begin, end, plan.version, &plan.own, written, nullptr, context};
        if (!takeFresh(begin, end, false, &Fanout::Report, nullptr, &fanout)) return false;
        for (const auto& alias : plan.aliases) {
            Fanout through{this, alias.begin, alias.end, plan.version, &alias.translations, written, nullptr, context};
            if (!takeFresh(alias.begin, alias.end, false, &Fanout::Report, nullptr, &through)) return false;
        }
        return true;
    }

    bool CollectArmed(std::uintptr_t begin, std::uintptr_t end, void (*written)(void*, std::uintptr_t, std::uintptr_t), void (*unreached)(void*, std::uintptr_t, std::uintptr_t), void* context) {
        if (!Available()) return false;
        begin &= ~(PageBytes - 1);
        end = (end + PageBytes - 1) & ~(PageBytes - 1);
        if (end <= begin) return true;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> armed;
        AliasPlan plan;
        std::vector<std::vector<std::pair<std::uintptr_t, std::uintptr_t>>> aliasArmed;
        {
            std::shared_lock lock(_lock);
            plan = aliasPlanLocked(begin, end);
            if (!covers(begin, end)) {
                lock.unlock();
                if (unreached != nullptr) {
                    Fanout fanout{this, begin, end, plan.version, &plan.own, written, unreached, context};
                    Fanout::ReportUnreached(&fanout, begin, end);
                }
                return unreachAliases(plan, 0, written, unreached, context);
            }
            armed = armedParts(begin, end);
            for (const auto& alias : plan.aliases) aliasArmed.push_back(armedParts(alias.begin, alias.end));
        }
        const auto report = unreached != nullptr ? &Fanout::ReportUnreached : nullptr;
        const auto unreachArmed = [&](std::size_t first) {
            if (unreached == nullptr) return false;
            for (std::size_t index = first; index < plan.aliases.size(); ++index) {
                Fanout through{this, plan.aliases[index].begin, plan.aliases[index].end, plan.version, &plan.aliases[index].translations, written, unreached, context};
                for (const auto& [from, to] : aliasArmed[index]) Fanout::ReportUnreached(&through, from, to);
            }
            return false;
        };
        Fanout fanout{this, begin, end, plan.version, &plan.own, written, unreached, context};
        for (auto it = armed.begin(); it != armed.end(); ++it) {
            if (scanWritten(it->first, it->second, &Fanout::Report, report, &fanout)) continue;
            if (unreached != nullptr) {
                for (auto later = std::next(it); later != armed.end(); ++later) Fanout::ReportUnreached(&fanout, later->first, later->second);
            }
            return unreachArmed(0);
        }
        for (std::size_t index = 0; index < plan.aliases.size(); ++index) {
            Fanout through{this, plan.aliases[index].begin, plan.aliases[index].end, plan.version, &plan.aliases[index].translations, written, unreached, context};
            const auto& parts = aliasArmed[index];
            for (auto it = parts.begin(); it != parts.end(); ++it) {
                if (scanWritten(it->first, it->second, &Fanout::Report, report, &through)) continue;
                if (unreached != nullptr) {
                    for (auto later = std::next(it); later != parts.end(); ++later) Fanout::ReportUnreached(&through, later->first, later->second);
                }
                return unreachArmed(index + 1);
            }
        }
        return true;
    }

private:
    struct Translation {
        std::uintptr_t begin;
        std::uintptr_t end;
        std::uintptr_t partner;
    };

    struct AliasRange {
        std::uintptr_t begin;
        std::uintptr_t end;
        std::vector<Translation> translations;
    };

    struct AliasPlan {
        std::uint64_t version = 0;
        std::vector<Translation> own;
        std::vector<AliasRange> aliases;
    };

    struct Fanout {
        Watch* watch;
        std::uintptr_t rangeBegin;
        std::uintptr_t rangeEnd;
        std::uint64_t version;
        const std::vector<Translation>* translations;
        void (*written)(void*, std::uintptr_t, std::uintptr_t);
        void (*unreached)(void*, std::uintptr_t, std::uintptr_t);
        void* context;
        std::vector<Translation> refreshed;

        static void Report(void* self, std::uintptr_t begin, std::uintptr_t end) {
            auto& fanout = *static_cast<Fanout*>(self);
            fanout.refresh();
            fanout.each(fanout.written, begin, end);
        }

        static void ReportUnreached(void* self, std::uintptr_t begin, std::uintptr_t end) {
            auto& fanout = *static_cast<Fanout*>(self);
            if (fanout.unreached == nullptr) return;
            fanout.refresh();
            fanout.each(fanout.unreached, begin, end);
        }

        void each(void (*report)(void*, std::uintptr_t, std::uintptr_t), std::uintptr_t begin, std::uintptr_t end) const {
            report(context, begin, end);
            for (const auto& [from, to, partner] : *translations) {
                const auto left = std::max(from, begin);
                const auto right = std::min(to, end);
                if (left < right) report(context, partner + (left - from), partner + (right - from));
            }
        }

        void refresh() {
            if (watch->_linkVersion.load(std::memory_order_acquire) == version) return;
            std::shared_lock lock(watch->_lock);
            version = watch->_linkVersion.load(std::memory_order_relaxed);
            refreshed = watch->translations(rangeBegin, rangeEnd);
            translations = &refreshed;
        }
    };

    bool unreachAliases(const AliasPlan& plan, std::size_t first, void (*written)(void*, std::uintptr_t, std::uintptr_t), void (*unreached)(void*, std::uintptr_t, std::uintptr_t), void* context) {
        if (unreached == nullptr) return false;
        for (std::size_t index = first; index < plan.aliases.size(); ++index) {
            Fanout through{this, plan.aliases[index].begin, plan.aliases[index].end, plan.version, &plan.aliases[index].translations, written, unreached, context};
            Fanout::ReportUnreached(&through, plan.aliases[index].begin, plan.aliases[index].end);
        }
        return false;
    }

    struct Link {
        std::uintptr_t end;
        std::uintptr_t partner;
    };

    AliasPlan aliasPlan(std::uintptr_t begin, std::uintptr_t end) {
        std::shared_lock lock(_lock);
        return aliasPlanLocked(begin, end);
    }

    AliasPlan aliasPlanLocked(std::uintptr_t begin, std::uintptr_t end) const {
        AliasPlan plan;
        plan.version = _linkVersion.load(std::memory_order_relaxed);
        plan.own = translations(begin, end);
        for (const auto& [from, to, partner] : plan.own) {
            const auto stop = partner + (to - from);
            plan.aliases.push_back({partner, stop, translations(partner, stop)});
        }
        return plan;
    }

    static constexpr std::size_t ViewCapacity = 4096;

    std::vector<Translation> translations(std::uintptr_t begin, std::uintptr_t end) const {
        std::vector<Translation> found;
        if (_links.empty()) return found;
        for (auto it = _links.lower_bound(begin > _linkBytes ? begin - _linkBytes : 0); it != _links.end() && it->first < end; ++it) {
            const auto from = std::max(it->first, begin);
            const auto to = std::min(it->second.end, end);
            if (from < to) found.push_back({from, to, it->second.partner + (from - it->first)});
        }
        return found;
    }

    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> armedParts(std::uintptr_t begin, std::uintptr_t end) const {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> armed;
        auto cursor = begin;
        auto it = _fresh.upper_bound(begin);
        if (it != _fresh.begin()) --it;
        for (; it != _fresh.end() && it->first < end; ++it) {
            if (it->second <= cursor) continue;
            if (it->first > cursor) armed.emplace_back(cursor, it->first);
            cursor = std::max(cursor, it->second);
        }
        if (cursor < end) armed.emplace_back(cursor, end);
        return armed;
    }

    void link(std::uintptr_t begin, std::uintptr_t end, std::uintptr_t partner) {
        _links.emplace(begin, Link{end, partner});
        _linkBytes = std::max(_linkBytes, end - begin);
        _linkVersion.fetch_add(1, std::memory_order_release);
        _topology.fetch_add(1, std::memory_order_release);
    }

    void cut(std::uintptr_t begin, std::uintptr_t end) {
        if (_links.empty()) return;
        std::vector<decltype(_links)::iterator> hit;
        for (auto it = _links.lower_bound(begin > _linkBytes ? begin - _linkBytes : 0); it != _links.end() && it->first < end; ++it) {
            const auto bytes = it->second.end - it->first;
            if (!(begin < it->first + bytes)) continue;
            hit.push_back(it);
            const auto [first, last] = _links.equal_range(it->second.partner);
            for (auto mirror = first; mirror != last; ++mirror) {
                if (mirror->second.end - mirror->first == bytes && mirror->second.partner == it->first) hit.push_back(mirror);
            }
        }
        std::sort(hit.begin(), hit.end(), [](const auto& left, const auto& right) { return &*left < &*right; });
        hit.erase(std::unique(hit.begin(), hit.end()), hit.end());
        std::vector<std::pair<std::uintptr_t, Link>> kept;
        for (const auto it : hit) {
            const auto from = it->first;
            const auto bytes = it->second.end - from;
            const auto partner = it->second.partner;
            _links.erase(it);
            _linkVersion.fetch_add(1, std::memory_order_release);
            _topology.fetch_add(1, std::memory_order_release);
            std::vector<std::pair<std::uintptr_t, std::uintptr_t>> pieces{{0, bytes}};
            for (const auto base : {from, partner}) {
                const auto low = std::min(bytes, begin > base ? begin - base : 0);
                const auto high = std::min(bytes, end > base ? end - base : 0);
                if (low >= high) continue;
                std::vector<std::pair<std::uintptr_t, std::uintptr_t>> remaining;
                for (const auto& [left, right] : pieces) {
                    if (left < low) remaining.emplace_back(left, std::min(right, low));
                    if (right > high) remaining.emplace_back(std::max(left, high), right);
                }
                pieces = std::move(remaining);
            }
            for (const auto& [left, right] : pieces) kept.emplace_back(from + left, Link{from + right, partner + left});
        }
        for (const auto& [from, piece] : kept) _links.emplace(from, piece);
    }

    bool takeFresh(std::uintptr_t begin, std::uintptr_t end, bool whole, void (*written)(void*, std::uintptr_t, std::uintptr_t), void (*unreached)(void*, std::uintptr_t, std::uintptr_t), void* context) {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> fresh;
        {
            std::unique_lock lock(_lock);
            if (whole && !covers(begin, end)) {
                lock.unlock();
                if (unreached != nullptr) unreached(context, begin, end);
                return false;
            }
            auto it = _fresh.upper_bound(begin);
            if (it != _fresh.begin()) --it;
            for (; it != _fresh.end() && it->first < end; ++it) {
                const auto from = std::max(it->first, begin);
                const auto to = std::min(it->second, end);
                if (from < to) fresh.emplace_back(from, to);
            }
            for (const auto& [from, to] : fresh) remove(_fresh, from, to);
        }
        for (const auto& [from, to] : fresh) {
            if (protect(from, to)) continue;
            {
                std::unique_lock lock(_lock);
                for (const auto& [left, right] : fresh) {
                    if (!covers(left, right)) continue;
                    remove(_fresh, left, right);
                    insert(_fresh, left, right);
                }
            }
            if (whole) {
                if (unreached != nullptr) unreached(context, begin, end);
                written(context, begin, end);
            } else {
                for (const auto& [left, right] : fresh) {
                    if (unreached != nullptr) unreached(context, left, right);
                    written(context, left, right);
                }
            }
            return false;
        }
        for (const auto& [from, to] : fresh) written(context, from, to);
        return true;
    }

    bool scanWritten(std::uintptr_t begin, std::uintptr_t end, void (*written)(void*, std::uintptr_t, std::uintptr_t), void (*unreached)(void*, std::uintptr_t, std::uintptr_t), void* context) const {
        std::array<page_region, 256> regions{};
        auto cursor = begin;
        while (cursor < end) {
            pm_scan_arg scan{};
            scan.size = sizeof(scan);
            scan.flags = PM_SCAN_WP_MATCHING | PM_SCAN_CHECK_WPASYNC;
            scan.start = cursor;
            scan.end = end;
            scan.vec = reinterpret_cast<std::uintptr_t>(regions.data());
            scan.vec_len = regions.size();
            scan.category_mask = PAGE_IS_WRITTEN;
            scan.return_mask = PAGE_IS_WRITTEN;
            const auto count = ioctl(_pagemap, PAGEMAP_SCAN, &scan);
            if (count < 0) {
                for (const auto& region : regions) {
                    if (region.end <= region.start) break;
                    written(context, region.start, region.end);
                }
                if (unreached != nullptr) unreached(context, cursor, end);
                written(context, cursor, end);
                return false;
            }
            for (long i = 0; i < count; ++i) written(context, regions[i].start, regions[i].end);
            std::fill_n(regions.begin(), count, page_region{});
            if (scan.walk_end <= cursor || scan.walk_end >= end) break;
            cursor = scan.walk_end;
        }
        return true;
    }

private:
    Watch() {
        const struct ErrnoGuard {
            int saved = errno;
            ~ErrnoGuard() { errno = saved; }
        } restoreErrno{};
        if (std::getenv("APS5_NO_WRITE_WATCH") == nullptr) open();
        else std::snprintf(g_unavailableReason, sizeof(g_unavailableReason), "disabled by APS5_NO_WRITE_WATCH");
    }

    void open() {
        _uffd = static_cast<int>(syscall(SYS_userfaultfd, O_CLOEXEC | O_NONBLOCK));
        if (_uffd < 0 && errno == EPERM) _uffd = static_cast<int>(syscall(SYS_userfaultfd, O_CLOEXEC | O_NONBLOCK | UFFD_USER_MODE_ONLY));
        if (_uffd < 0) return unavailable("userfaultfd", errno);
        uffdio_api api{};
        api.api = UFFD_API;
        api.features = UFFD_FEATURE_WP_ASYNC | UFFD_FEATURE_WP_UNPOPULATED;
        if (ioctl(_uffd, UFFDIO_API, &api) != 0) return unavailable("asynchronous userfaultfd write protection", errno);
        if ((api.features & UFFD_FEATURE_WP_ASYNC) == 0 || (api.features & UFFD_FEATURE_WP_UNPOPULATED) == 0) return unavailable("asynchronous userfaultfd write protection (UFFD_FEATURE_WP_ASYNC and UFFD_FEATURE_WP_UNPOPULATED)", 0);
        const int pagemap = ::open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC);
        if (pagemap < 0) return unavailable("/proc/self/pagemap", errno);
        if (!probe(pagemap)) {
            const int error = errno;
            close(pagemap);
            return unavailable("PAGEMAP_SCAN", error);
        }
        _pagemap = pagemap;
    }

    void unavailable(const char* what, int error) {
        if (_uffd >= 0) close(_uffd);
        _uffd = -1;
        if (error != 0) {
            std::snprintf(g_unavailableReason, sizeof(g_unavailableReason), "%s failed (%s, errno %d); the running kernel needs PAGEMAP_SCAN and asynchronous userfaultfd write protection (Linux 6.7 or newer)", what, std::strerror(error), error);
            std::fprintf(stderr, "[memory] write watch unavailable: %s failed (%s); guest memory is compared instead\n", what, std::strerror(error));
        } else {
            std::snprintf(g_unavailableReason, sizeof(g_unavailableReason), "%s is not offered by the running kernel; it needs PAGEMAP_SCAN and asynchronous userfaultfd write protection (Linux 6.7 or newer)", what);
            std::fprintf(stderr, "[memory] write watch unavailable: %s is not offered by the kernel; guest memory is compared instead\n", what);
        }
    }

    bool restorePublicationRun(const PublicationRun& run) const noexcept {
        if (::mprotect(reinterpret_cast<void*>(run.begin), run.end - run.begin, run.protection) == 0) return true;
        for (auto page = run.begin; page < run.end; page += PageBytes) {
            if (::mprotect(reinterpret_cast<void*>(page), PageBytes, run.protection) == 0) continue;
            bool ours = true;
            try {
                const auto mapping = HostMapping::Find(static_cast<std::uint64_t>(page), "write watch publication restore");
                if (!mapping) {
                    ours = false;
                } else {
                    const int protection = (mapping->readable ? PROT_READ : 0) | (mapping->writable ? PROT_WRITE : 0) | (mapping->executable ? PROT_EXEC : 0);
                    if ((protection & PROT_WRITE) != 0 || protection != (run.protection & ~PROT_WRITE)) ours = false;
                }
            } catch (...) {
                return false;
            }
            if (!ours) continue;
            if (::mprotect(reinterpret_cast<void*>(page), PageBytes, PROT_READ | PROT_WRITE) != 0) return false;
            try {
                const auto restored = HostMapping::Find(static_cast<std::uint64_t>(page), "write watch publication restore verify");
                if (!restored) return false;
                const int protection = (restored->readable ? PROT_READ : 0) | (restored->writable ? PROT_WRITE : 0) | (restored->executable ? PROT_EXEC : 0);
                if (protection != run.protection) return false;
            } catch (...) {
                return false;
            }
        }
        return true;
    }

    bool restorePublicationRuns(std::span<const PublicationRun> runs) const noexcept {
        bool restored = true;
        for (const auto& run : runs) {
            if ((run.protection & PROT_WRITE) == 0) continue;
            if (restorePublicationRun(run)) invalidateRestoredPublicationRange(run.begin, run.end);
            else restored = false;
        }
        return restored;
    }

    bool publicationPageWritable(std::uintptr_t address) const noexcept {
        return HostMapping::WritableNoThrow(static_cast<std::uint64_t>(address));
    }

    bool verifyPublicationRuns(std::span<const PublicationRun> runs) const noexcept {
        for (const auto& run : runs) {
            if ((run.protection & PROT_WRITE) == 0) continue;
            for (auto page = run.begin; page < run.end; page += PageBytes) {
                try {
                    const auto mapping = HostMapping::Find(static_cast<std::uint64_t>(page), "write watch publication verify");
                    if (!mapping) continue;
                    const int protection = (mapping->readable ? PROT_READ : 0) | (mapping->writable ? PROT_WRITE : 0) | (mapping->executable ? PROT_EXEC : 0);
                    if (protection != run.protection) return false;
                } catch (...) {
                    return false;
                }
            }
        }
        return true;
    }

    void armPublicationRuns(std::span<const PublicationRun> runs) noexcept {
        std::unique_lock lock(_lock);
        for (const auto& run : runs) {
            if ((run.protection & PROT_WRITE) == 0) continue;
            std::uintptr_t armedBegin = 0;
            std::uintptr_t armedEnd = 0;
            const auto flush = [&] {
                if (armedBegin == armedEnd) return;
                if (!arm(armedBegin, armedEnd)) {
                    for (auto page = armedBegin; page < armedEnd; page += PageBytes) {
                        try {
                            insert(_fresh, page, page + PageBytes);
                        } catch (...) {
                        }
                    }
                }
                armedBegin = armedEnd = 0;
            };
            for (auto page = run.begin; page < run.end; page += PageBytes) {
                if (fresh(page)) {
                    flush();
                    continue;
                }
                if (armedBegin == 0) {
                    armedBegin = page;
                    armedEnd = page + PageBytes;
                } else if (page == armedEnd) {
                    armedEnd = page + PageBytes;
                } else {
                    flush();
                    armedBegin = page;
                    armedEnd = page + PageBytes;
                }
            }
            flush();
        }
    }

    void notePublicationRestored() noexcept {
        g_publicationRestoreGeneration.fetch_add(1, std::memory_order_release);
    }

    void startRecoveryWorker() noexcept {
        if (_recoveryWorkerStarted.load(std::memory_order_acquire)) return;
        if (sem_init(&_recoveryWake, 0, 0) != 0) return;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
        pthread_t thread{};
        const bool created = pthread_create(&thread, &attributes, [](void* watch) -> void* {
            static_cast<Watch*>(watch)->recoveryLoop();
            return nullptr;
        }, this) == 0;
        pthread_attr_destroy(&attributes);
        if (!created) {
            sem_destroy(&_recoveryWake);
            return;
        }
        _recoveryWorkerStarted.store(true, std::memory_order_release);
    }

    void recoveryLoop() noexcept {
        pthread_setname_np(pthread_self(), "write watch recover");
        for (;;) {
            while (sem_wait(&_recoveryWake) != 0) {}
            for (;;) {
                const auto target = _recoveryRequests.load(std::memory_order_acquire);
                if (_recoveryServed.load(std::memory_order_acquire) >= target) break;
                _recoveryServed.store(target, std::memory_order_release);
                if (_publicationRecovery.load(std::memory_order_acquire)) {
                    _publicationState.lock();
                    if (_publicationRecovery.load(std::memory_order_acquire)) static_cast<void>(recoverPublicationLocked());
                    _publicationState.unlock();
                }
                _recoveryCompleted.store(target, std::memory_order_release);
            }
        }
    }

    bool requestPublicationRecovery() noexcept {
        if (!_recoveryWorkerStarted.load(std::memory_order_acquire)) return false;
        const auto request = _recoveryRequests.fetch_add(1, std::memory_order_acq_rel) + 1;
        if (sem_post(&_recoveryWake) != 0) return false;
        timespec started{};
        static_cast<void>(clock_gettime(CLOCK_MONOTONIC, &started));
        for (;;) {
            if (!_publicationRecovery.load(std::memory_order_acquire)) return true;
            if (_recoveryCompleted.load(std::memory_order_acquire) >= request) return false;
            timespec now{};
            if (clock_gettime(CLOCK_MONOTONIC, &now) == 0 && now.tv_sec - started.tv_sec >= 2) return false;
#if defined(__x86_64__)
            __builtin_ia32_pause();
#else
            sched_yield();
#endif
        }
    }

    bool recoverPublicationLocked() noexcept {
        const auto count = snapshotPublicationRunsLocked();
        if (count == 0) {
            recordPublicationRangeLocked();
            _publicationRecovery.store(false, std::memory_order_release);
            _publication.store(false, std::memory_order_release);
            endReadTrapPublication();
            return true;
        }
        const std::span<const PublicationRun> runs(_publicationSnapshot.data(), count);
        armPublicationRuns(runs);
        if (!restorePublicationRuns(runs) || !verifyPublicationRuns(runs)) return false;
        for (const auto& run : runs) {
            if ((run.protection & PROT_WRITE) != 0) noteReadTrapProtectionChange(run.begin, run.end);
        }
        notePublicationRestored();
        recordPublicationRangeLocked();
        clearPublicationRunsLocked();
        _publicationRecovery.store(false, std::memory_order_release);
        _publication.store(false, std::memory_order_release);
        endReadTrapPublication();
        return true;
    }

    bool protect(std::uintptr_t begin, std::uintptr_t end) const {
        if (_publication.load(std::memory_order_acquire) && begin >= _publicationBegin.load(std::memory_order_relaxed) && end <= _publicationEnd.load(std::memory_order_relaxed)) return true;
        return arm(begin, end);
    }

    bool arm(std::uintptr_t begin, std::uintptr_t end) const {
        uffdio_writeprotect protection{};
        protection.range.start = begin;
        protection.range.len = end - begin;
        protection.mode = UFFDIO_WRITEPROTECT_MODE_WP;
        return ioctl(_uffd, UFFDIO_WRITEPROTECT, &protection) == 0;
    }

    bool probe(int pagemap) {
        constexpr std::uintptr_t probeBytes = 4 * PageBytes;
        void* pages = mmap(nullptr, probeBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (pages == MAP_FAILED) return false;
        const auto address = reinterpret_cast<std::uintptr_t>(pages);
        auto* bytes = static_cast<volatile char*>(pages);
        bytes[0] = 1;
        uffdio_register registration{};
        registration.range.start = address;
        registration.range.len = probeBytes;
        registration.mode = UFFDIO_REGISTER_MODE_WP;
        bool working = ioctl(_uffd, UFFDIO_REGISTER, &registration) == 0 && protect(address, address + probeBytes);
        std::array<page_region, 4> regions{};
        const auto scan = [&]() -> long {
            pm_scan_arg arguments{};
            arguments.size = sizeof(arguments);
            arguments.flags = PM_SCAN_WP_MATCHING | PM_SCAN_CHECK_WPASYNC;
            arguments.start = address;
            arguments.end = address + probeBytes;
            arguments.vec = reinterpret_cast<std::uintptr_t>(regions.data());
            arguments.vec_len = regions.size();
            arguments.category_mask = PAGE_IS_WRITTEN;
            arguments.return_mask = PAGE_IS_WRITTEN;
            const auto count = ioctl(pagemap, PAGEMAP_SCAN, &arguments);
            if (count < 0) return -1;
            long pagesWritten = 0;
            for (long i = 0; i < count; ++i) pagesWritten += static_cast<long>((regions[i].end - regions[i].start) / PageBytes);
            return pagesWritten;
        };
        working = working && scan() == 0;
        if (working) {
            bytes[0] = 2;
            bytes[2 * PageBytes] = 1;
            working = scan() == 2 && scan() == 0;
        }
        munmap(pages, probeBytes);
        return working;
    }

    bool covers(std::uintptr_t begin, std::uintptr_t end) const {
        auto next = _ranges.upper_bound(begin);
        if (next == _ranges.begin()) return false;
        return std::prev(next)->second >= end;
    }

    bool fresh(std::uintptr_t page) const {
        auto next = _fresh.upper_bound(page);
        return next != _fresh.begin() && std::prev(next)->second > page;
    }

    static void insert(std::map<std::uintptr_t, std::uintptr_t>& ranges, std::uintptr_t begin, std::uintptr_t end) {
        auto next = ranges.upper_bound(begin);
        if (next != ranges.begin() && std::prev(next)->second == begin) {
            begin = std::prev(next)->first;
            ranges.erase(std::prev(next));
        }
        if (next != ranges.end() && next->first == end) {
            end = next->second;
            ranges.erase(next);
        }
        ranges.emplace(begin, end);
    }

    static bool remove(std::map<std::uintptr_t, std::uintptr_t>& ranges, std::uintptr_t begin, std::uintptr_t end) {
        bool removed = false;
        auto it = ranges.upper_bound(begin);
        if (it != ranges.begin()) --it;
        while (it != ranges.end() && it->first < end) {
            const auto rangeBegin = it->first;
            const auto rangeEnd = it->second;
            if (rangeEnd <= begin) {
                ++it;
                continue;
            }
            removed = true;
            it = ranges.erase(it);
            if (rangeBegin < begin) ranges.emplace(rangeBegin, begin);
            if (rangeEnd > end) ranges.emplace(end, rangeEnd);
        }
        return removed;
    }

    int _uffd = -1;
    int _pagemap = -1;
    std::shared_mutex _lock;
    std::map<std::uintptr_t, std::uintptr_t> _ranges;
    std::map<std::uintptr_t, std::uintptr_t> _fresh;
    std::multimap<std::uintptr_t, Link> _links;
    std::uintptr_t _linkBytes = 0;
    PublicationLock _publicationState;
    sem_t _recoveryWake{};
    std::atomic<bool> _recoveryWorkerStarted{false};
    std::atomic<std::uint64_t> _recoveryRequests{0};
    std::atomic<std::uint64_t> _recoveryServed{0};
    std::atomic<std::uint64_t> _recoveryCompleted{0};
    std::atomic<bool> _publication{false};
    std::atomic<bool> _publicationRecovery{false};
    std::atomic<std::uintptr_t> _publicationBegin{0};
    std::atomic<std::uintptr_t> _publicationEnd{0};
    void publishPublicationRunsLocked(std::span<const PublicationRun> runs) noexcept {
        _publicationRunsGeneration.fetch_add(1, std::memory_order_acq_rel);
        for (std::size_t index = 0; index < runs.size(); ++index) {
            _publicationRuns[index].begin.store(runs[index].begin, std::memory_order_relaxed);
            _publicationRuns[index].end.store(runs[index].end, std::memory_order_relaxed);
            _publicationRuns[index].protection.store(runs[index].protection, std::memory_order_relaxed);
        }
        _publicationRunCount.store(runs.size(), std::memory_order_release);
        _publicationRunsGeneration.fetch_add(1, std::memory_order_release);
    }

    void clearPublicationRunsLocked() noexcept {
        _publicationRunsGeneration.fetch_add(1, std::memory_order_acq_rel);
        _publicationRunCount.store(0, std::memory_order_release);
        _publicationRunsGeneration.fetch_add(1, std::memory_order_release);
    }

    std::size_t snapshotPublicationRunsLocked() noexcept {
        const auto count = _publicationRunCount.load(std::memory_order_acquire);
        for (std::size_t index = 0; index < count; ++index) {
            _publicationSnapshot[index].begin = _publicationRuns[index].begin.load(std::memory_order_relaxed);
            _publicationSnapshot[index].end = _publicationRuns[index].end.load(std::memory_order_relaxed);
            _publicationSnapshot[index].protection = _publicationRuns[index].protection.load(std::memory_order_relaxed);
        }
        return count;
    }

    std::array<PublicationSlot, PublicationRunCapacity> _publicationRuns{};
    std::array<PublicationRun, PublicationRunCapacity> _publicationSnapshot{};
    std::atomic<std::size_t> _publicationRunCount{0};
    std::atomic<std::uint64_t> _publicationRunsGeneration{0};
    std::array<RecentPublicationRange, RecentPublicationRangeCount> _recentPublications{};
    std::atomic<std::size_t> _recentPublicationNext{0};
    std::atomic<std::uint64_t> _linkVersion{0};
    std::atomic<std::uint64_t> _topology{1};
};

const bool g_opened = (Watch::Get(), true);

class TrapLock {
public:
    void lock() {
        sigset_t blocked;
        sigset_t open;
        sigfillset(&blocked);
        for (;; sched_yield()) {
            ::pthread_sigmask(SIG_SETMASK, &blocked, &open);
            if (!_held.test_and_set(std::memory_order_acquire)) break;
            ::pthread_sigmask(SIG_SETMASK, &open, nullptr);
        }
        _open = open;
    }

    void unlock() {
        const auto open = _open;
        _held.clear(std::memory_order_release);
        ::pthread_sigmask(SIG_SETMASK, &open, nullptr);
    }

private:
    std::atomic_flag _held = ATOMIC_FLAG_INIT;
    sigset_t _open{};
};

class ReadTraps {
public:
    static ReadTraps& Get() {
        static auto* traps = new ReadTraps;
        return *traps;
    }

    bool BeginPublicationGuard(std::uintptr_t begin, std::uintptr_t end) {
        const std::lock_guard protocol(_protocol);
        const std::lock_guard lock(_lock);
        if (_publicationActive && begin < _publicationEnd && _publicationBegin < end) return false;
        for (const auto& trap : _traps)
            if (trap.first < end && begin < trap.last) return false;
        _publicationBegin = begin;
        _publicationEnd = end;
        _publicationActive = true;
        return true;
    }

    void EndPublicationGuard() {
        const std::lock_guard protocol(_protocol);
        const std::lock_guard lock(_lock);
        _publicationActive = false;
        _publicationBegin = _publicationEnd = 0;
    }

    void Registered(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return;
        const ArmingEnd ended(*this, begin, end);
        const std::lock_guard lock(_lock);
        openWrites(pageStart(begin), pageEnd(end), false);
        if (std::erase_if(_traps, [&](const Trap& trap) { return trap.owner == 0 && trap.first < pageEnd(end) && pageStart(begin) < trap.last; }) != 0) _dropped.fetch_add(1, std::memory_order_release);
        eraseProtections(begin, end);
        cut(_unlearned, begin, end);
        _unlearned.emplace(begin, end);
    }

    void Forget(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return;
        const ArmingEnd ended(*this, begin, end);
        const std::lock_guard lock(_lock);
        openWrites(pageStart(begin), pageEnd(end), true);
        std::vector<Trap> dropped;
        for (auto it = _traps.begin(); it != _traps.end();) {
            if (it->owner == 0 && it->first < pageEnd(end) && pageStart(begin) < it->last) {
                dropped.push_back(std::move(*it));
                it = _traps.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& trap : dropped) restore(trap);
        if (!dropped.empty()) _dropped.fetch_add(1, std::memory_order_release);
        eraseProtections(begin, end);
        cut(_unlearned, begin, end);
    }

    void SetWriteSink(void (*sink)(std::uintptr_t, std::uintptr_t) noexcept) {
        _writeSink.store(sink, std::memory_order_release);
    }

    bool ArmWrites(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin || !Watch::Get().Available()) return false;
        std::call_once(_started, [this] { start(); });
        if (!_running.load(std::memory_order_acquire)) return false;
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        {
            const std::lock_guard lock(_lock);
            if (writesClosed(first, last)) return true;
        }
        for (unsigned attempt = 0; attempt < ArmAttempts; ++attempt) {
            const auto topology = Watch::Get().Topology();
            std::vector<std::pair<std::uintptr_t, std::uintptr_t>> ranges;
            std::vector<std::vector<std::uintptr_t>> groups;
            if (!armedRanges(first, last, ranges, groups)) return false;
            for (const auto& [from, to] : ranges) learn(from, to);
            const std::lock_guard lock(_lock);
            if (Watch::Get().Topology() != topology) continue;
            return closeWrites(ranges, groups);
        }
        return false;
    }

    bool WritesPostponed(std::uintptr_t begin, std::uintptr_t end, bool& used) {
        if (end <= begin || !Watch::Get().Available() || !_running.load(std::memory_order_acquire)) return false;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> ranges;
        std::vector<std::vector<std::uintptr_t>> groups;
        if (!armedRanges(pageStart(begin), pageEnd(end), ranges, groups)) return false;
        const std::lock_guard lock(_lock);
        return std::all_of(ranges.begin(), ranges.end(), [&](const auto& range) {
            const auto overlaps = [&](const auto& held) { return held.first < range.second && range.first < held.second; };
            const bool held = std::any_of(_hostWrites.begin(), _hostWrites.end(), overlaps) || std::any_of(_writableHolds.begin(), _writableHolds.end(), overlaps) || std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.first < range.second && range.first < trap.last; });
            used = used || held;
            return held || protectionIs(range.first, range.second, PROT_READ | PROT_WRITE);
        });
    }

    bool WritesArmed(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin || !_noticing.load(std::memory_order_acquire)) return false;
        const std::lock_guard lock(_lock);
        return writesClosed(pageStart(begin), pageEnd(end));
    }

    void OpenWrites(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin || !_noticing.load(std::memory_order_acquire)) return;
        const std::lock_guard lock(_lock);
        openWrites(pageStart(begin), pageEnd(end), true);
    }

    void ForgetWrites(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin || !_noticing.load(std::memory_order_acquire)) return;
        const std::lock_guard lock(_lock);
        openWrites(pageStart(begin), pageEnd(end), true);
        openWrites(pageStart(begin), pageEnd(end), false);
    }

    std::uint64_t WriteOpens() const {
        return _writeOpens.load(std::memory_order_acquire);
    }

    void HoldWritable(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return;
        const std::lock_guard lock(_lock);
        openWrites(pageStart(begin), pageEnd(end), true);
        _writableHolds.emplace_back(pageStart(begin), pageEnd(end));
    }

    void ReleaseWritable(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return;
        const ArmingEnd ended(*this, begin, end);
        const std::lock_guard lock(_lock);
        const auto found = std::find(_writableHolds.begin(), _writableHolds.end(), std::pair{pageStart(begin), pageEnd(end)});
        if (found != _writableHolds.end()) _writableHolds.erase(found);
    }

    bool SetResolver(void (*resolver)(std::uintptr_t, std::uintptr_t)) {
        if (resolver == nullptr || !Watch::Get().Available()) return false;
        std::call_once(_started, [this] { start(); });
        if (!_running.load(std::memory_order_acquire)) return false;
        _resolver.store(resolver, std::memory_order_release);
        return true;
    }

    void SetBypass(bool (*bypass)()) {
        _bypass.store(bypass, std::memory_order_release);
    }

    void Trapped(std::uintptr_t begin, std::uintptr_t end, void (*trapped)(void*, std::uintptr_t, std::uintptr_t), void* context) {
        if (end <= begin || !_trapping.load(std::memory_order_acquire)) return;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> runs;
        {
            const std::lock_guard lock(_lock);
            for (auto page = pageStart(begin); page < pageEnd(end); page += PageBytes) {
                if (!closed(page)) continue;
                if (!runs.empty() && runs.back().second == page) runs.back().second = page + PageBytes;
                else runs.emplace_back(page, page + PageBytes);
            }
        }
        for (const auto& [runBegin, runEnd] : runs) trapped(context, runBegin, runEnd);
    }

    bool TrapReads(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin || _resolver.load(std::memory_order_acquire) == nullptr) return false;
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        const std::lock_guard protocol(_protocol);
        const auto held = [&] { return std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.owner == 0 && trap.begin == begin && trap.end == end; }); };
        {
            const std::lock_guard lock(_lock);
            if (publicationOverlapsLocked(first, last)) return false;
            if (held()) return true;
        }
        if (!Watch::Get().Covers(first, last)) return false;
        learn(first, last);
        Trap trap{begin, end, first, last, 0, 0, std::vector<std::uint8_t>((last - first) / PageBytes, 0)};
        const std::lock_guard lock(_lock);
        if (publicationOverlapsLocked(first, last)) return false;
        if (held()) return true;
        for (const auto& [hostBegin, hostEnd] : _hostWrites)
            if (hostBegin < last && first < hostEnd) return false;
        if (!protectionIs(first, last, PROT_READ | PROT_WRITE)) return false;
        if (std::any_of(_traps.begin(), _traps.end(), [&](const Trap& held) { return held.owner != 0 && held.first < last && first < held.last; })) return false;
        openWrites(first, last, true);
        if (::mprotect(reinterpret_cast<void*>(first), last - first, PROT_NONE) != 0) return false;
        _traps.push_back(std::move(trap));
        _trapping.store(true, std::memory_order_release);
        return true;
    }

    std::uint64_t Generation() const {
        return _dropped.load(std::memory_order_acquire);
    }

    void ReleaseReads(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return;
        const ArmingEnd ended(*this, begin, end);
        const std::lock_guard protocol(_protocol);
        const std::lock_guard lock(_lock);
        if (publicationOverlapsLocked(pageStart(begin), pageEnd(end))) return;
        const auto found = std::find_if(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.owner == 0 && trap.begin == begin && trap.end == end; });
        if (found == _traps.end()) return;
        const auto released = std::move(*found);
        _traps.erase(found);
        _dropped.fetch_add(1, std::memory_order_release);
        restore(released);
    }

    bool HandleFault(std::uintptr_t address, const ucontext_t* interrupted = nullptr) {
        if (!_trapping.load(std::memory_order_acquire) && !_noticing.load(std::memory_order_acquire)) return false;
        const KeepErrno keep;
        const auto page = pageStart(address);
        const auto self = CurrentThread();
        {
            const std::lock_guard lock(_lock);
            if (writeClosed(page)) return openBlock(page);
            if (!closed(page)) return retryOpen(page);
            const auto bypass = _bypass.load(std::memory_order_acquire);
            if (self == _resolverThread.load(std::memory_order_acquire) || ownedBy(page, self) || (bypass != nullptr && bypass())) {
                for (auto& trap : _traps)
                    if (trap.first <= page && page < trap.last) trap.open[(page - trap.first) / PageBytes] = 1;
                _opened.store(true, std::memory_order_release);
                ++_generation;
                return ::mprotect(reinterpret_cast<void*>(page), PageBytes, PROT_READ | PROT_WRITE) == 0;
            }
        }
        if (interrupted == nullptr) {
            awaitResolver(requestResolver(page));
            return true;
        }
        const auto stack = static_cast<std::uintptr_t>(interrupted->uc_mcontext.gregs[REG_RSP]);
        stack_t alternate{};
        ::sigaltstack(nullptr, &alternate);
        const auto alternateBegin = reinterpret_cast<std::uintptr_t>(alternate.ss_sp);
        if ((alternate.ss_flags & SS_ONSTACK) != 0 && (stack <= alternateBegin || stack > alternateBegin + alternate.ss_size)) awaitOnStack(stack - RedZoneBytes, page, *interrupted, keep.saved);
        sigset_t handling;
        ::pthread_sigmask(SIG_SETMASK, &interrupted->uc_sigmask, &handling);
        awaitResolver(requestResolver(page));
        ::pthread_sigmask(SIG_SETMASK, &handling, nullptr);
        return true;
    }

    bool RetryStore(std::uintptr_t address) {
        if (!_noticing.load(std::memory_order_acquire)) return false;
        const KeepErrno keep;
        const auto page = pageStart(address);
        const std::lock_guard lock(_lock);
        if (writeClosed(page)) return openBlock(page);
        return !closed(page) && _openedBlocks[(page / WriteBlockBytes) % OpenedSlots].block == writeBlock(page) && retryOpen(page);
    }

    void Rearm() {
        if (!_opened.load(std::memory_order_acquire)) return;
        ArmingEnd ended(*this, 0, 0);
        const std::lock_guard lock(_lock);
        _opened.store(false, std::memory_order_release);
        for (auto it = _traps.begin(); it != _traps.end();) {
            if (it->owner != 0 || closeOpened(*it)) {
                ++it;
                continue;
            }
            const auto released = std::move(*it);
            it = _traps.erase(it);
            _dropped.fetch_add(1, std::memory_order_release);
            restore(released);
            ended.Add(released.first, released.last);
        }
    }

    bool Awaits(pid_t thread) const {
        if (thread == 0) return false;
        return std::any_of(_slots.begin(), _slots.end(), [&](const Slot& slot) { return slot.thread.load(std::memory_order_acquire) == thread; });
    }

    int Protect(std::uintptr_t begin, std::uintptr_t end, int protection) {
        return withoutTraps(begin, end, [&] {
            openWrites(pageStart(begin), pageEnd(end), true);
            if (unlearnedOverlaps(begin, end)) ++_protects;
            if (::mprotect(reinterpret_cast<void*>(begin), end - begin, protection) != 0) return errno;
            openWrites(pageStart(begin), pageEnd(end), false);
            reprotect(pageStart(begin), pageEnd(end), protection);
            return 0;
        });
    }

    bool BeginHostWrite(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return true;
        return withoutTraps(begin, end, [&] {
            if (!openWrites(pageStart(begin), pageEnd(end), true)) return ENOMEM;
            _hostWrites.emplace_back(pageStart(begin), pageEnd(end));
            return 0;
        }) == 0;
    }

    void EndHostWrite(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return;
        const ArmingEnd ended(*this, begin, end);
        const std::lock_guard lock(_lock);
        const auto found = std::find(_hostWrites.begin(), _hostWrites.end(), std::pair{pageStart(begin), pageEnd(end)});
        if (found != _hostWrites.end()) _hostWrites.erase(found);
    }

    void NoteProtectionChange(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return;
        const std::lock_guard lock(_lock);
        eraseProtections(begin, end);
        cut(_unlearned, begin, end);
        _unlearned.emplace(begin, end);
        ++_protects;
    }

    bool BeginUntrapped(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return true;
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        const std::lock_guard lock(_lock);
        if (std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.first < last && first < trap.last; })) return false;
        if (!openWrites(first, last, true)) return false;
        _hostWrites.emplace_back(first, last);
        return true;
    }

    int TrapProtection(std::uintptr_t address, std::uintptr_t limit, std::uintptr_t* runEnd) {
        *runEnd = limit;
        if (!_trapping.load(std::memory_order_acquire) && !_noticing.load(std::memory_order_acquire)) return -1;
        const auto page = pageStart(address);
        const std::lock_guard lock(_lock);
        if (writeClosed(page)) {
            auto end = page + PageBytes;
            while (end < limit && writeClosed(end)) end += PageBytes;
            *runEnd = std::min(end, limit);
            return PROT_READ | PROT_WRITE;
        }
        if (!closed(page)) {
            *runEnd = std::min(*runEnd, nextWriteClosed(page, limit));
            for (const auto& trap : _traps) {
                for (auto at = std::max(trap.first, page); at < trap.last && at < *runEnd; at += PageBytes) {
                    if (trap.open[(at - trap.first) / PageBytes] == 0) {
                        *runEnd = at;
                        break;
                    }
                }
            }
            return -1;
        }
        const bool known = protectionIs(page, page + PageBytes, PROT_READ | PROT_WRITE);
        auto end = page + PageBytes;
        while (end < limit && closed(end) && protectionIs(end, end + PageBytes, PROT_READ | PROT_WRITE) == known) end += PageBytes;
        *runEnd = std::min(end, limit);
        return known ? PROT_READ | PROT_WRITE : -1;
    }

private:
    static constexpr std::size_t ResolveSlots = 32;
    static constexpr unsigned UntrappedRetries = 16;
    static constexpr unsigned PageRetries = 1024;
    static constexpr unsigned ArmAttempts = 4;
    static constexpr std::uintptr_t WriteBlockBytes = 65536;
    static constexpr std::size_t WriteRunLimit = 16384;
    static constexpr std::size_t AliasCapacity = 16;
    static constexpr std::size_t OpenedSlots = 1024;
    static constexpr std::uintptr_t RedZoneBytes = 128;
    static constexpr int KernelSignals = 64;
    static constexpr std::size_t KernelContextBytes = offsetof(ucontext_t, uc_sigmask) + KernelSignals / 8;
    static constexpr std::uintptr_t FloatStateAlignment = 64;

    enum SlotState : unsigned { Free, Claimed, Queued, Running };

    struct Opened {
        std::uintptr_t block = 0;
        std::uint64_t serial = 0;
    };

    struct Slot {
        std::atomic<unsigned> state{Free};
        std::atomic<pid_t> thread{0};
        std::uintptr_t page = 0;
        std::atomic<std::uint32_t> resolutions{0};
    };

    struct Request {
        Slot* slot;
        std::uint32_t resolutions;
    };

    Request requestResolver(std::uintptr_t page) {
        sigset_t blocked;
        sigset_t open;
        sigfillset(&blocked);
        for (;; sched_yield()) {
            ::pthread_sigmask(SIG_SETMASK, &blocked, &open);
            const auto request = queueRequest(page);
            ::pthread_sigmask(SIG_SETMASK, &open, nullptr);
            if (request.slot != nullptr) return request;
        }
    }

    Request queueRequest(std::uintptr_t page) {
        for (auto& slot : _slots) {
            unsigned expected = Free;
            if (!slot.state.compare_exchange_strong(expected, Claimed, std::memory_order_acq_rel)) continue;
            const Request request{&slot, slot.resolutions.load(std::memory_order_relaxed)};
            slot.page = page;
            slot.thread.store(CurrentThread(), std::memory_order_release);
            slot.state.store(Queued, std::memory_order_release);
            sem_post(&_wake);
            return request;
        }
        return {nullptr, 0};
    }

    static void awaitResolver(const Request& request) {
        auto& resolutions = request.slot->resolutions;
        while (resolutions.load(std::memory_order_acquire) == request.resolutions) ::syscall(SYS_futex, &resolutions, FUTEX_WAIT_PRIVATE, request.resolutions, nullptr, nullptr, 0);
    }

    static void finishRequest(Slot& slot) {
        slot.thread.store(0, std::memory_order_release);
        slot.resolutions.fetch_add(1, std::memory_order_release);
        ::syscall(SYS_futex, &slot.resolutions, FUTEX_WAKE_PRIVATE, std::numeric_limits<int>::max(), nullptr, nullptr, 0);
        slot.state.store(Free, std::memory_order_release);
    }

    struct alignas(16) MovedFrame {
        ucontext_t context;
        std::uintptr_t page;
        int savedErrno;
    };

    static std::size_t floatStateBytes(const _libc_fpstate* state) {
        _fpx_sw_bytes extension;
        std::memcpy(&extension, reinterpret_cast<const std::uint8_t*>(state + 1) - sizeof(extension), sizeof(extension));
        return extension.magic1 == FP_XSTATE_MAGIC1 ? extension.extended_size : sizeof(*state);
    }

    [[noreturn]] static void awaitOnStack(std::uintptr_t stack, std::uintptr_t page, const ucontext_t& interrupted, int savedErrno) {
        const auto floatBytes = floatStateBytes(interrupted.uc_mcontext.fpregs);
        auto* floats = reinterpret_cast<_libc_fpstate*>((stack - floatBytes) & ~(FloatStateAlignment - 1));
        std::memcpy(floats, interrupted.uc_mcontext.fpregs, floatBytes);
        auto* frame = reinterpret_cast<MovedFrame*>(floats) - 1;
        std::memcpy(&frame->context, &interrupted, KernelContextBytes);
        frame->context.uc_mcontext.fpregs = floats;
        frame->page = page;
        frame->savedErrno = savedErrno;
        __asm__ __volatile__("movq %[frame], %%rsp\n\tcallq *%[run]" : : [frame] "D"(frame), [run] "r"(&ReadTraps::awaitInFrame) : "memory");
        __builtin_unreachable();
    }

    [[noreturn]] static void awaitInFrame(MovedFrame* frame) {
        ::pthread_sigmask(SIG_SETMASK, &frame->context.uc_sigmask, nullptr);
        awaitResolver(Get().requestResolver(frame->page));
        errno = frame->savedErrno;
        __asm__ __volatile__("movq %[context], %%rsp\n\tsyscall" : : [context] "r"(&frame->context), "a"(SYS_rt_sigreturn) : "memory");
        __builtin_unreachable();
    }

    struct ArmingEnd {
        ArmingEnd(ReadTraps& traps, std::uintptr_t begin, std::uintptr_t end) : traps(traps), begin(begin), end(end) {}
        ~ArmingEnd() {
            traps.noteArmingEnd(begin, end);
            for (const auto& [first, last] : more) traps.noteArmingEnd(first, last);
        }
        void Add(std::uintptr_t first, std::uintptr_t last) noexcept {
            if (!GuestArena::ArmingEnds::Awaited()) return;
            try {
                more.emplace_back(first, last);
            } catch (const std::bad_alloc&) {
                begin = 1;
                end = std::numeric_limits<std::uintptr_t>::max() - PageBytes;
            }
        }
        ArmingEnd(const ArmingEnd&) = delete;
        ArmingEnd& operator=(const ArmingEnd&) = delete;

        ReadTraps& traps;
        std::uintptr_t begin;
        std::uintptr_t end;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> more;
    };

    struct Trap {
        std::uintptr_t begin;
        std::uintptr_t end;
        std::uintptr_t first;
        std::uintptr_t last;
        pid_t owner;
        std::uint64_t batch;
        std::vector<std::uint8_t> open;
    };

    struct Protection {
        std::uintptr_t end;
        int protection;
    };

    struct Span {
        std::uintptr_t begin;
        std::uintptr_t end;
        int protection;
    };

    struct KeepErrno {
        int saved = errno;
        ~KeepErrno() { errno = saved; }
    };

    static pid_t CurrentThread() {
        return static_cast<pid_t>(::syscall(SYS_gettid));
    }

    static std::uintptr_t pageStart(std::uintptr_t address) {
        return address & ~(PageBytes - 1);
    }

    static std::uintptr_t pageEnd(std::uintptr_t address) {
        return (address + PageBytes - 1) & ~(PageBytes - 1);
    }

    static std::vector<Span> mappedProtections(std::uintptr_t begin, std::uintptr_t end) {
        std::vector<Span> spans;
        const int file = ::open("/proc/self/maps", O_RDONLY | O_CLOEXEC);
        if (file < 0) return spans;
        std::string text;
        std::array<char, 65536> buffer{};
        for (;;) {
            const auto count = ::read(file, buffer.data(), buffer.size());
            if (count < 0 && errno == EINTR) continue;
            if (count <= 0) break;
            text.append(buffer.data(), static_cast<std::size_t>(count));
        }
        ::close(file);
        std::size_t at = 0;
        while (at < text.size()) {
            const auto lineEnd = std::min(text.find('\n', at), text.size());
            const char* cursor = text.c_str() + at;
            char* parsed = nullptr;
            const auto first = static_cast<std::uintptr_t>(std::strtoull(cursor, &parsed, 16));
            if (parsed != nullptr && *parsed == '-') {
                const auto last = static_cast<std::uintptr_t>(std::strtoull(parsed + 1, &parsed, 16));
                if (parsed != nullptr && *parsed == ' ' && first < end && begin < last && static_cast<std::size_t>(parsed - text.c_str()) + 4 < lineEnd) {
                    const int protection = (parsed[1] == 'r' ? PROT_READ : 0) | (parsed[2] == 'w' ? PROT_WRITE : 0) | (parsed[3] == 'x' ? PROT_EXEC : 0);
                    spans.push_back({std::max(first, begin), std::min(last, end), protection});
                }
            }
            at = lineEnd + 1;
        }
        return spans;
    }

    void learn(std::uintptr_t first, std::uintptr_t last) {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> pending;
        std::uint64_t protects = 0;
        {
            const std::lock_guard lock(_lock);
            auto it = _unlearned.upper_bound(first);
            if (it != _unlearned.begin()) --it;
            for (; it != _unlearned.end() && it->first < last; ++it)
                if (it->second > first) pending.emplace_back(*it);
            protects = _protects;
        }
        for (const auto& [begin, end] : pending) {
            const auto spans = mappedProtections(begin, end);
            const std::lock_guard lock(_lock);
            const auto found = _unlearned.find(begin);
            if (found == _unlearned.end() || found->second != end || _protects != protects) continue;
            _unlearned.erase(found);
            for (const auto& span : spans) _protections.emplace(span.begin, Protection{span.end, span.protection});
        }
    }

    bool unlearnedOverlaps(std::uintptr_t begin, std::uintptr_t end) const {
        const auto next = _unlearned.upper_bound(begin);
        return (next != _unlearned.begin() && std::prev(next)->second > begin) || (next != _unlearned.end() && next->first < end);
    }

    static void cut(std::map<std::uintptr_t, std::uintptr_t>& ranges, std::uintptr_t begin, std::uintptr_t end) {
        auto it = ranges.upper_bound(begin);
        if (it != ranges.begin()) --it;
        while (it != ranges.end() && it->first < end) {
            const auto rangeBegin = it->first;
            const auto rangeEnd = it->second;
            if (rangeEnd <= begin) {
                ++it;
                continue;
            }
            it = ranges.erase(it);
            if (rangeBegin < begin) ranges.emplace(rangeBegin, begin);
            if (rangeEnd > end) it = ranges.emplace(end, rangeEnd).first;
        }
    }

    void start() {
        if (sem_init(&_wake, 0, 0) != 0) return;
        pthread_t thread{};
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
        const bool created = pthread_create(&thread, &attributes, [](void* traps) -> void* {
            static_cast<ReadTraps*>(traps)->resolveLoop();
            return nullptr;
        }, this) == 0;
        pthread_attr_destroy(&attributes);
        if (!created) return;
        while (_resolverThread.load(std::memory_order_acquire) == 0) sched_yield();
        if (!replaceHandler(SIGSEGV, _previousSegv) || !replaceHandler(SIGBUS, _previousBus)) return;
        _running.store(true, std::memory_order_release);
    }

    static bool replaceHandler(int signal, struct sigaction& previous) {
        if (sigaction(signal, nullptr, &previous) != 0) return false;
        struct sigaction action{};
        action.sa_sigaction = &ReadTraps::fault;
        action.sa_flags = SA_SIGINFO | SA_RESTART | (previous.sa_flags & SA_ONSTACK);
        sigfillset(&action.sa_mask);
        for (const int fault : {SIGSEGV, SIGBUS, SIGILL, SIGFPE, SIGTRAP, SIGABRT}) sigdelset(&action.sa_mask, fault);
        for (struct sigaction replaced{};; action.sa_flags ^= SA_ONSTACK) {
            if (sigaction(signal, &action, &replaced) != 0) return false;
            if (replaced.sa_sigaction != &ReadTraps::fault) previous = replaced;
            if (((action.sa_flags ^ previous.sa_flags) & SA_ONSTACK) == 0) return true;
        }
    }

    static void fault(int signal, siginfo_t* info, void* context) {
        auto& traps = Get();
        const auto& interrupted = *static_cast<const ucontext_t*>(context);
        if (info->si_code > 0 && traps.HandleFault(reinterpret_cast<std::uintptr_t>(info->si_addr), &interrupted)) return;
        const auto& previous = signal == SIGBUS ? traps._previousBus : traps._previousSegv;
        sigset_t mask;
        sigemptyset(&mask);
        for (int number = 1; number <= KernelSignals; ++number)
            if (sigismember(&interrupted.uc_sigmask, number) == 1 || sigismember(&previous.sa_mask, number) == 1 || (number == signal && (previous.sa_flags & SA_NODEFER) == 0)) sigaddset(&mask, number);
        ::pthread_sigmask(SIG_SETMASK, &mask, nullptr);
        if ((previous.sa_flags & SA_SIGINFO) != 0 && previous.sa_sigaction != nullptr) {
            previous.sa_sigaction(signal, info, context);
            return;
        }
        if (previous.sa_handler != SIG_DFL && previous.sa_handler != SIG_IGN && previous.sa_handler != nullptr) {
            previous.sa_handler(signal);
            return;
        }
        ::signal(signal, SIG_DFL);
        if (info->si_code <= 0) ::raise(signal);
    }

    void resolveLoop() {
        pthread_setname_np(pthread_self(), "read traps");
        _resolverThread.store(CurrentThread(), std::memory_order_release);
        for (;;) {
            while (sem_wait(&_wake) != 0) {}
            for (auto& slot : _slots) {
                unsigned expected = Queued;
                if (!slot.state.compare_exchange_strong(expected, Running, std::memory_order_acq_rel)) continue;
                const auto page = slot.page;
                waitForResolving(page, page + PageBytes);
                ArmingEnd ended(*this, 0, 0);
                resolve(page, page + PageBytes, ended);
                finishRequest(slot);
            }
        }
    }

    void resolve(std::uintptr_t begin, std::uintptr_t end, ArmingEnd& ended) {
        const auto self = CurrentThread();
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> taken;
        std::uint64_t batch = 0;
        {
            const std::lock_guard lock(_lock);
            batch = ++_batches;
            auto first = pageStart(begin);
            auto last = pageEnd(end);
            for (bool grew = true; grew;) {
                grew = false;
                for (auto& trap : _traps) {
                    if (trap.owner != 0 || trap.last <= first || last <= trap.first) continue;
                    trap.owner = self;
                    trap.batch = batch;
                    _dropped.fetch_add(1, std::memory_order_release);
                    taken.emplace_back(trap.begin, trap.end);
                    first = std::min(first, trap.first);
                    last = std::max(last, trap.last);
                    grew = true;
                }
            }
        }
        if (taken.empty()) return;
        const auto resolver = _resolver.load(std::memory_order_acquire);
        for (const auto& [first, last] : taken) resolver(first, last);
        const std::lock_guard lock(_lock);
        std::vector<Trap> resolved;
        for (auto it = _traps.begin(); it != _traps.end();) {
            if (it->batch == batch) {
                resolved.push_back(std::move(*it));
                it = _traps.erase(it);
            } else {
                ++it;
            }
        }
        for (const auto& trap : resolved) restore(trap);
        for (const auto& [first, last] : taken) ended.Add(first, last);
    }

    void waitForResolving(std::uintptr_t begin, std::uintptr_t end) {
        const auto self = CurrentThread();
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        for (;;) {
            {
                const std::lock_guard lock(_lock);
                if (std::none_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.owner != 0 && trap.owner != self && trap.first < last && first < trap.last; })) return;
            }
            sched_yield();
        }
    }

    template <typename TFunction>
    int withoutTraps(std::uintptr_t begin, std::uintptr_t end, TFunction function) {
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        const auto self = CurrentThread();
        for (;;) {
            if (_trapping.load(std::memory_order_acquire)) {
                waitForResolving(first, last);
                ArmingEnd ended(*this, 0, 0);
                resolve(first, last, ended);
            }
            const std::lock_guard lock(_lock);
            if (std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.owner != self && trap.first < last && first < trap.last; })) continue;
            return function();
        }
    }

    bool closed(std::uintptr_t page) const {
        return std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.first <= page && page < trap.last && trap.open[(page - trap.first) / PageBytes] == 0; });
    }

    bool publicationOverlapsLocked(std::uintptr_t begin, std::uintptr_t end) const {
        return _publicationActive && begin < _publicationEnd && _publicationBegin < end;
    }

    bool ownedBy(std::uintptr_t page, pid_t thread) const {
        return std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.owner == thread && trap.first <= page && page < trap.last; });
    }

    static std::uintptr_t writeBlock(std::uintptr_t page) {
        return page & ~(WriteBlockBytes - 1);
    }

    static std::uint16_t writeBits(std::uintptr_t block, std::uintptr_t begin, std::uintptr_t end) {
        const auto from = (std::max(begin, block) - block) / PageBytes;
        const auto to = (std::min(end, block + WriteBlockBytes) - block) / PageBytes;
        return static_cast<std::uint16_t>(((1u << to) - 1u) & ~((1u << from) - 1u));
    }

    static std::size_t writeRuns(std::uint16_t mask) {
        return static_cast<std::size_t>(std::popcount(static_cast<std::uint32_t>(mask & ~(mask << 1))));
    }

    bool writeClosed(std::uintptr_t page) const {
        const auto found = _writeBlocks.find(writeBlock(page));
        return found != _writeBlocks.end() && (found->second & writeBits(found->first, page, page + PageBytes)) != 0;
    }

    bool writesClosed(std::uintptr_t first, std::uintptr_t last) const {
        for (auto block = writeBlock(first); block < last; block += WriteBlockBytes) {
            const auto bits = writeBits(block, first, last);
            const auto found = _writeBlocks.find(block);
            if (found == _writeBlocks.end() || (found->second & bits) != bits) return false;
        }
        return true;
    }

    std::uintptr_t nextWriteClosed(std::uintptr_t page, std::uintptr_t limit) const {
        for (auto it = _writeBlocks.lower_bound(writeBlock(page)); it != _writeBlocks.end() && it->first < limit; ++it) {
            const auto bits = it->first < page ? static_cast<std::uint16_t>(it->second & writeBits(it->first, page, it->first + WriteBlockBytes)) : it->second;
            if (bits != 0) return it->first + static_cast<std::uintptr_t>(std::countr_zero(bits)) * PageBytes;
        }
        return limit;
    }

    bool armedRanges(std::uintptr_t first, std::uintptr_t last, std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& ranges, std::vector<std::vector<std::uintptr_t>>& groups) const {
        if (!Watch::Get().Covers(first, last)) return false;
        ranges.emplace_back(first, last);
        if (!Watch::Get().Linked(first, last)) return true;
        std::array<std::uintptr_t, 2 * AliasCapacity> found{};
        for (auto page = first; page < last; page += PageBytes) {
            std::size_t count = 0;
            if (!Watch::Get().AliasRanges(page, page + PageBytes, found.data(), AliasCapacity, &count, nullptr)) return false;
            std::vector<std::uintptr_t> group;
            for (std::size_t index = 0; index < count; ++index)
                for (auto alias = found[2 * index]; alias < found[2 * index + 1]; alias += PageBytes) group.push_back(alias);
            if (group.size() < 2) continue;
            for (const auto alias : group) {
                if (ranges.back().second == alias) ranges.back().second = alias + PageBytes;
                else ranges.emplace_back(alias, alias + PageBytes);
            }
            groups.push_back(std::move(group));
        }
        std::sort(ranges.begin(), ranges.end());
        std::size_t merged = 0;
        for (const auto& range : ranges) {
            if (merged != 0 && range.first <= ranges[merged - 1].second) ranges[merged - 1].second = std::max(ranges[merged - 1].second, range.second);
            else ranges[merged++] = range;
        }
        ranges.resize(merged);
        return true;
    }

    bool closeWrites(const std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& ranges, const std::vector<std::vector<std::uintptr_t>>& groups) {
        const auto overlaps = [](const auto& held, std::uintptr_t first, std::uintptr_t last) {
            return std::any_of(held.begin(), held.end(), [&](const auto& range) { return range.first < last && first < range.second; });
        };
        for (const auto& [first, last] : ranges) {
            if (overlaps(_hostWrites, first, last) || overlaps(_writableHolds, first, last) || !protectionIs(first, last, PROT_READ | PROT_WRITE)) return false;
            if (std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.first < last && first < trap.last; })) return false;
        }
        if (_writeRuns + ranges.size() > WriteRunLimit) return false;
        for (const auto& [first, last] : ranges)
            for (auto block = writeBlock(first); block < last; block += WriteBlockBytes) _writeBlocks.try_emplace(block);
        for (const auto& group : groups)
            for (const auto page : group) _writeGroups.insert_or_assign(page, group);
        _noticing.store(true, std::memory_order_release);
        for (const auto& [first, last] : ranges) {
            for (auto block = writeBlock(first); block < last; block += WriteBlockBytes) {
                auto& mask = _writeBlocks.find(block)->second;
                _writeRuns -= writeRuns(mask);
                mask = static_cast<std::uint16_t>(mask | writeBits(block, first, last));
                _writeRuns += writeRuns(mask);
            }
        }
        for (const auto& [first, last] : ranges) {
            if (::mprotect(reinterpret_cast<void*>(first), last - first, PROT_READ) == 0) continue;
            for (const auto& [from, to] : ranges) openWrites(from, to, true);
            return false;
        }
        return true;
    }

    bool openPages(std::uintptr_t block, std::uint16_t& mask, std::uint16_t bits, bool unprotect) {
        _writeRuns -= writeRuns(mask);
        mask = static_cast<std::uint16_t>(mask & ~bits);
        _writeRuns += writeRuns(mask);
        ++_generation;
        const auto sink = _writeSink.load(std::memory_order_acquire);
        bool opened = true;
        for (auto remaining = static_cast<std::uint32_t>(bits); remaining != 0;) {
            const auto from = std::countr_zero(remaining);
            const auto count = std::countr_one(remaining >> from);
            const auto begin = block + static_cast<std::uintptr_t>(from) * PageBytes;
            const auto bytes = static_cast<std::uintptr_t>(count) * PageBytes;
            if (sink != nullptr) sink(begin, begin + bytes);
            const auto run = ((1u << count) - 1u) << from;
            if (unprotect && ::mprotect(reinterpret_cast<void*>(begin), bytes, PROT_READ | PROT_WRITE) != 0) {
                _writeRuns -= writeRuns(mask);
                mask = static_cast<std::uint16_t>(mask | run);
                _writeRuns += writeRuns(mask);
                opened = false;
            }
            remaining &= ~run;
        }
        const auto serial = _writeOpens.fetch_add(1, std::memory_order_acq_rel) + 1;
        _openedBlocks[(block / WriteBlockBytes) % OpenedSlots] = {block, serial};
        return opened;
    }

    bool openGroups(std::uintptr_t block, std::uint16_t bits) {
        bool opened = true;
        if (_writeGroups.empty()) return opened;
        for (auto it = _writeGroups.lower_bound(block); it != _writeGroups.end() && it->first < block + WriteBlockBytes; ++it) {
            if ((bits & writeBits(block, it->first, it->first + PageBytes)) == 0) continue;
            for (const auto page : it->second) {
                const auto found = _writeBlocks.find(writeBlock(page));
                if (found == _writeBlocks.end()) continue;
                const auto alias = static_cast<std::uint16_t>(found->second & writeBits(found->first, page, page + PageBytes));
                if (alias != 0) opened = openPages(found->first, found->second, alias, true) && opened;
            }
        }
        return opened;
    }

    bool openBlock(std::uintptr_t page) {
        const auto found = _writeBlocks.find(writeBlock(page));
        const auto bits = found->second;
        const bool aliases = openGroups(found->first, bits);
        const auto left = static_cast<std::uint16_t>(found->second & bits);
        return (left == 0 || openPages(found->first, found->second, left, true)) && aliases;
    }

    bool openWrites(std::uintptr_t first, std::uintptr_t last, bool unprotect) {
        bool all = true;
        std::vector<std::pair<std::uintptr_t, std::uint16_t>> opened;
        for (auto it = _writeBlocks.lower_bound(writeBlock(first)); it != _writeBlocks.end() && it->first < last; ++it) {
            const auto bits = static_cast<std::uint16_t>(it->second & writeBits(it->first, first, last));
            if (bits == 0) continue;
            all = openPages(it->first, it->second, bits, unprotect) && all;
            opened.emplace_back(it->first, bits);
        }
        for (const auto& [block, bits] : opened) {
            all = openGroups(block, bits) && all;
            const auto found = _writeBlocks.find(block);
            if (found->second != 0) continue;
            _writeGroups.erase(_writeGroups.lower_bound(block), _writeGroups.lower_bound(block + WriteBlockBytes));
            _writeBlocks.erase(found);
        }
        return all;
    }

    bool retryOpen(std::uintptr_t page) {
        if (!protectionIs(page, page + PageBytes, PROT_READ | PROT_WRITE)) return false;
        thread_local std::uintptr_t retryPage = 0;
        thread_local std::uint64_t retryGeneration = 0;
        thread_local unsigned retries = 0;
        thread_local unsigned pageRetries = 0;
        thread_local std::uint64_t retryOpened = 0;
        const auto& opened = _openedBlocks[(page / WriteBlockBytes) % OpenedSlots];
        if (opened.block == writeBlock(page) && opened.serial != retryOpened) {
            retryOpened = opened.serial;
            pageRetries = 0;
        }
        if (retryPage != page) {
            retryPage = page;
            pageRetries = 0;
            retryGeneration = _generation;
            retries = 0;
        } else if (retryGeneration != _generation) {
            retryGeneration = _generation;
            retries = 0;
        }
        return ++pageRetries <= PageRetries && ++retries <= UntrappedRetries;
    }

    bool closeOpened(Trap& trap) {
        bool all = true;
        for (auto run = std::find(trap.open.begin(), trap.open.end(), 1); run != trap.open.end();) {
            const auto stop = std::find(run, trap.open.end(), 0);
            const auto first = trap.first + static_cast<std::uintptr_t>(run - trap.open.begin()) * PageBytes;
            const auto last = trap.first + static_cast<std::uintptr_t>(stop - trap.open.begin()) * PageBytes;
            if (::mprotect(reinterpret_cast<void*>(first), last - first, PROT_NONE) == 0) {
                std::fill(run, stop, std::uint8_t{0});
            } else {
                for (auto page = first; page < last; page += PageBytes)
                    if (!closed(page)) ::mprotect(reinterpret_cast<void*>(page), PageBytes, PROT_READ | PROT_WRITE);
                all = false;
            }
            ++_generation;
            run = std::find(stop, trap.open.end(), 1);
        }
        return all;
    }

    void noteArmingEnd(std::uintptr_t begin, std::uintptr_t end) noexcept {
        if (end <= begin || !GuestArena::ArmingEnds::Awaited()) return;
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        try {
            for (const auto& [from, to] : Watch::Get().Views(first, last)) GuestArena::ArmingEnds::Note(from, to);
        } catch (const std::bad_alloc&) {
            GuestArena::ArmingEnds::Note(1, std::numeric_limits<std::uintptr_t>::max());
        }
    }

    void restore(const Trap& removed) {
        std::uintptr_t runStart = 0;
        std::uintptr_t runEnd = 0;
        const auto flush = [&] {
            if (runEnd > runStart && ::mprotect(reinterpret_cast<void*>(runStart), runEnd - runStart, PROT_READ | PROT_WRITE) != 0)
                for (auto page = runStart; page < runEnd; page += PageBytes) ::mprotect(reinterpret_cast<void*>(page), PageBytes, PROT_READ | PROT_WRITE);
            runStart = runEnd = 0;
        };
        for (auto page = removed.first; page < removed.last; page += PageBytes) {
            const bool reopen = removed.open[(page - removed.first) / PageBytes] == 0 && !closed(page);
            if (!reopen) {
                flush();
                continue;
            }
            if (runEnd != page) {
                flush();
                runStart = page;
            }
            runEnd = page + PageBytes;
        }
        flush();
        ++_generation;
    }

    bool protectionIs(std::uintptr_t begin, std::uintptr_t end, int protection) const {
        auto it = _protections.upper_bound(begin);
        if (it == _protections.begin()) return false;
        --it;
        for (auto cursor = begin; cursor < end; ++it) {
            if (it == _protections.end() || it->first > cursor || it->second.end <= cursor || it->second.protection != protection) return false;
            cursor = it->second.end;
        }
        return true;
    }

    void eraseProtections(std::uintptr_t begin, std::uintptr_t end) {
        auto it = _protections.upper_bound(begin);
        if (it != _protections.begin()) --it;
        while (it != _protections.end() && it->first < end) {
            const auto spanBegin = it->first;
            const auto span = it->second;
            if (span.end <= begin) {
                ++it;
                continue;
            }
            it = _protections.erase(it);
            if (spanBegin < begin) _protections.emplace(spanBegin, Protection{begin, span.protection});
            if (span.end > end) it = _protections.emplace(end, Protection{span.end, span.protection}).first;
        }
    }

    void reprotect(std::uintptr_t begin, std::uintptr_t end, int protection) {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> known;
        auto it = _protections.upper_bound(begin);
        if (it != _protections.begin()) --it;
        for (; it != _protections.end() && it->first < end; ++it)
            if (it->second.end > begin) known.emplace_back(std::max(it->first, begin), std::min(it->second.end, end));
        eraseProtections(begin, end);
        for (const auto& [first, last] : known) _protections.emplace(first, Protection{last, protection});
    }

    TrapLock _protocol;
    TrapLock _lock;
    bool _publicationActive = false;
    std::uintptr_t _publicationBegin = 0;
    std::uintptr_t _publicationEnd = 0;
    std::vector<Trap> _traps;
    std::atomic<std::uint64_t> _dropped{1};
    std::map<std::uintptr_t, Protection> _protections;
    std::map<std::uintptr_t, std::uintptr_t> _unlearned;
    std::uint64_t _protects = 0;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _hostWrites;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _writableHolds;
    std::map<std::uintptr_t, std::uint16_t> _writeBlocks;
    std::map<std::uintptr_t, std::vector<std::uintptr_t>> _writeGroups;
    std::size_t _writeRuns = 0;
    std::array<Opened, OpenedSlots> _openedBlocks{};
    std::atomic<std::uint64_t> _writeOpens{0};
    std::atomic<bool> _noticing{false};
    std::atomic<void (*)(std::uintptr_t, std::uintptr_t) noexcept> _writeSink{nullptr};
    std::uint64_t _generation = 0;
    std::uint64_t _batches = 0;
    std::atomic<bool> _trapping{false};
    std::atomic<bool> _opened{false};
    std::atomic<void (*)(std::uintptr_t, std::uintptr_t)> _resolver{nullptr};
    std::atomic<bool (*)()> _bypass{nullptr};
    std::once_flag _started;
    std::atomic<bool> _running{false};
    std::atomic<pid_t> _resolverThread{0};
    sem_t _wake{};
    std::array<Slot, ResolveSlots> _slots;
    struct sigaction _previousBus {};
    struct sigaction _previousSegv {};
};

void noteReadTrapProtectionChange(std::uintptr_t begin, std::uintptr_t end) noexcept {
    ReadTraps::Get().NoteProtectionChange(begin, end);
}

bool beginReadTrapPublication(std::uintptr_t begin, std::uintptr_t end) noexcept {
    return ReadTraps::Get().BeginPublicationGuard(begin, end);
}

void endReadTrapPublication() noexcept {
    ReadTraps::Get().EndPublicationGuard();
}

const bool g_trapsOpened = (ReadTraps::Get(), true);

class LinksEnd {
public:
    LinksEnd(std::uintptr_t begin, std::uintptr_t end) noexcept : awaited(end > begin && GuestArena::ArmingEnds::Awaited()) {
        if (!awaited) return;
        try {
            views = Watch::Get().Views(begin & ~(PageBytes - 1), (end + PageBytes - 1) & ~(PageBytes - 1));
        } catch (const std::bad_alloc&) {
            awaited = false;
        }
    }
    ~LinksEnd() {
        if (!awaited) GuestArena::ArmingEnds::Note(1, std::numeric_limits<std::uintptr_t>::max());
        for (const auto& [first, last] : views) GuestArena::ArmingEnds::Note(first, last);
    }
    LinksEnd(const LinksEnd&) = delete;
    LinksEnd& operator=(const LinksEnd&) = delete;

private:
    bool awaited;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> views;
};
#elif defined(__APPLE__)
class Watch {
public:
    static Watch& Get() {
        static auto* watch = new Watch;
        return *watch;
    }

    bool Available() const {
        return _available;
    }

    void Register(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available || end <= begin) return;
        begin = pageStart(begin);
        end = pageEnd(end);
        if (end <= begin) return;
        std::vector<std::uint8_t> pages((end - begin) / _page, Written | Fresh);
        std::vector<bool> queried(pages.size(), false);
        const Lock lock(_lock);
        for (auto cursor = begin; cursor < end;) {
            mach_vm_address_t address = cursor;
            mach_vm_size_t size = 0;
            vm_region_basic_info_data_64_t info{};
            mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
            mach_port_t object = MACH_PORT_NULL;
            if (mach_vm_region(mach_task_self(), &address, &size, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS || address >= end) break;
            const auto first = std::max<std::uintptr_t>(cursor, address);
            const auto last = std::min<std::uintptr_t>(end, address + size);
            const std::uint8_t protection = ((info.protection & VM_PROT_READ) ? PROT_READ : 0) | ((info.protection & VM_PROT_WRITE) ? PROT_WRITE : 0) | ((info.protection & VM_PROT_EXECUTE) ? PROT_EXEC : 0);
            for (auto page = first; page < last; page += _page) {
                pages[(page - begin) / _page] = Written | Fresh | protection;
                queried[(page - begin) / _page] = true;
            }
            cursor = last;
        }
        forEachPage(begin, end, [&](std::uintptr_t page, std::uint8_t& state) {
            auto& entry = pages[(page - begin) / _page];
            const std::uint8_t recorded = state & ProtectionMask;
            const bool armed = (state & Protected) != 0 && (entry & ProtectionMask) == (recorded & ~PROT_WRITE);
            if (armed || (state & ReadTrapped) != 0 || !queried[(page - begin) / _page]) entry = static_cast<std::uint8_t>(Written | Fresh | recorded);
            else state = static_cast<std::uint8_t>(state & ~Protected);
        });
        dropTraps(begin, end);
        erase(begin, end);
        _ranges.emplace(begin, Range{end, std::move(pages)});
    }

    bool Unregister(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available || end <= begin) return false;
        begin = pageStart(begin);
        end = pageEnd(end);
        if (end <= begin) return false;
        const Lock lock(_lock);
        dropTraps(begin, end);
        return erase(begin, end);
    }

    bool Covers(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available) return false;
        const Lock lock(_lock);
        return covers(begin, end);
    }

    bool Overlaps(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available) return false;
        const Lock lock(_lock);
        const auto next = _ranges.upper_bound(begin);
        return (next != _ranges.begin() && std::prev(next)->second.end > begin) || (next != _ranges.end() && next->first < end);
    }

    bool HandleFault(std::uintptr_t address, bool write) {
        if (!_available) return false;
        if (readTrapped(address)) return resolveTrap(address, write);
        return write && record(address);
    }

    enum class Take { All, Armed, Fresh };

    bool Collect(std::uintptr_t begin, std::uintptr_t end, void (*written)(void*, std::uintptr_t, std::uintptr_t), void* context, Take take = Take::All) {
        if (!_available) return false;
        begin = pageStart(begin);
        end = pageEnd(end);
        if (end <= begin) return true;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> runs;
        {
            const Lock lock(_lock);
            if (take != Take::Fresh && !covers(begin, end)) return false;
            forEachPage(begin, end, [&](std::uintptr_t page, std::uint8_t& state) {
                if ((state & Written) == 0) return;
                const bool fresh = (state & Fresh) != 0;
                if ((take == Take::Armed && fresh) || (take == Take::Fresh && !fresh)) return;
                state &= static_cast<std::uint8_t>(~Fresh);
                if (!runs.empty() && runs.back().second == page) runs.back().second = page + _page;
                else runs.emplace_back(page, page + _page);
                for (const auto& [first, last] : _hostWrites)
                    if (page >= first && page < last) return;
                state &= static_cast<std::uint8_t>(~Written);
                if ((state & PROT_WRITE) != 0) state |= Protected;
            });
            for (const auto& [first, last] : runs) protect(first, last);
        }
        for (const auto& [first, last] : runs) written(context, first, last);
        return true;
    }

    void ProtectionChanged(std::uintptr_t begin, std::uintptr_t end, int protection) {
        if (!_available || end <= begin) return;
        begin = pageStart(begin);
        end = pageEnd(end);
        if (end <= begin) return;
        withoutTraps(begin, end, false, [&] {
            forEachPage(begin, end, [&](std::uintptr_t, std::uint8_t& state) {
                state = static_cast<std::uint8_t>(Written | (state & Fresh) | (protection & ProtectionMask));
            });
        });
    }

    int Protect(std::uintptr_t begin, std::uintptr_t end, int protection) {
        if (!_available) return ::mprotect(reinterpret_cast<void*>(begin), end - begin, protection) == 0 ? 0 : errno;
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        return withoutTraps(first, last, true, [&] {
            if (::mprotect(reinterpret_cast<void*>(begin), end - begin, protection) != 0) return errno;
            if (first < last) {
                forEachPage(first, last, [&](std::uintptr_t, std::uint8_t& state) {
                    state = static_cast<std::uint8_t>(Written | (state & Fresh) | (protection & ProtectionMask));
                });
            }
            return 0;
        });
    }

    void BeginHostWrite(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available || end <= begin) return;
        begin = pageStart(begin);
        end = pageEnd(end);
        if (end <= begin) return;
        withoutTraps(begin, end, true, [&] { openHostWrite(begin, end); });
    }

    bool TryBeginHostWrite(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available || end <= begin) return true;
        begin = pageStart(begin);
        end = pageEnd(end);
        if (end <= begin) return true;
        std::vector<std::uintptr_t> trapped;
        {
            const Lock lock(_lock);
            if (!trapCovers(begin, end) && !resolvingCovers(begin, end, Owner::Others)) {
                untrap(begin, end);
                openHostWrite(begin, end);
                return true;
            }
            for (const auto& [first, last] : _traps)
                if (first < end && begin < last) trapped.push_back(pageStart(std::max(first, begin)));
        }
        for (const auto page : trapped) resolveDetached(page);
        return false;
    }

    void openHostWrite(std::uintptr_t begin, std::uintptr_t end) {
        _hostWrites.emplace_back(begin, end);
        forEachPage(begin, end, [&](std::uintptr_t page, std::uint8_t& state) {
            if ((state & Protected) != 0) ::mprotect(reinterpret_cast<void*>(page), _page, state & ProtectionMask);
            state = static_cast<std::uint8_t>((state & (ProtectionMask | Fresh)) | Written);
        });
    }

    void EndHostWrite(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available || end <= begin) return;
        begin = pageStart(begin);
        end = pageEnd(end);
        if (end <= begin) return;
        const Lock lock(_lock);
        const auto found = std::find(_hostWrites.begin(), _hostWrites.end(), std::pair{begin, end});
        if (found != _hostWrites.end()) _hostWrites.erase(found);
    }

    void BeginOwnStore(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available || end <= begin) return;
        begin = pageStart(begin);
        end = pageEnd(end);
        if (end <= begin) return;
        const Lock lock(_lock);
        _ownStores.emplace_back(begin, end);
    }

    void EndOwnStore(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available || end <= begin) return;
        begin = pageStart(begin);
        end = pageEnd(end);
        if (end <= begin) return;
        const Lock lock(_lock);
        const auto found = std::find(_ownStores.begin(), _ownStores.end(), std::pair{begin, end});
        if (found != _ownStores.end()) _ownStores.erase(found);
    }

    int Protection(std::uintptr_t address, std::uintptr_t limit, std::uintptr_t* runEnd) {
        const auto page = pageStart(address);
        const Lock lock(_lock);
        auto it = _ranges.upper_bound(page);
        if (_available && it != _ranges.begin() && page < std::prev(it)->second.end) {
            --it;
            const auto& pages = it->second.pages;
            const std::uint8_t protection = pages[(page - it->first) / _page] & ProtectionMask;
            auto end = page + _page;
            while (end < it->second.end && end < limit && (pages[(end - it->first) / _page] & ProtectionMask) == protection) end += _page;
            *runEnd = std::min(end, limit);
            return protection;
        }
        *runEnd = it != _ranges.end() ? std::min(it->first, limit) : limit;
        return -1;
    }

    bool SetReadTrapResolver(void (*resolver)(std::uintptr_t, std::uintptr_t)) {
        if (!_available || resolver == nullptr) return false;
        std::call_once(_resolverStarted, [this] { startResolver(); });
        if (!_resolverRunning.load(std::memory_order_acquire)) return false;
        _resolver.store(resolver, std::memory_order_release);
        return true;
    }

    void SetReadTrapBypass(bool (*bypass)()) {
        _bypass.store(bypass, std::memory_order_release);
    }

    void SetReadTrapLock(void (*acquire)(), void (*release)()) {
        _lockAcquire.store(acquire, std::memory_order_release);
        _lockRelease.store(release, std::memory_order_release);
    }

    bool TrapReads(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available || end <= begin || _resolver.load(std::memory_order_acquire) == nullptr) return false;
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        const Lock lock(_lock);
        if (!covers(first, last)) return false;
        const auto [same, other] = _traps.equal_range(begin);
        if (std::any_of(same, other, [&](const auto& trap) { return trap.second == end; })) return true;
        for (const auto& [hostBegin, hostEnd] : _hostWrites)
            if (hostBegin < last && first < hostEnd) return false;
        if (::mprotect(reinterpret_cast<void*>(first), last - first, PROT_NONE) != 0) return false;
        _traps.emplace(begin, end);
        forEachPage(first, last, [](std::uintptr_t, std::uint8_t& state) { state |= ReadTrapped; });
        _trapping.store(true, std::memory_order_release);
        return true;
    }

    void ReadTraps(std::uintptr_t begin, std::uintptr_t end, void (*trapped)(void*, std::uintptr_t, std::uintptr_t), void* context) {
        if (!_available || end <= begin || !_trapping.load(std::memory_order_acquire)) return;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> runs;
        {
            const Lock lock(_lock);
            forEachPage(pageStart(begin), pageEnd(end), [&](std::uintptr_t page, std::uint8_t& state) {
                if ((state & ReadTrapped) == 0) return;
                if (!runs.empty() && runs.back().second == page) runs.back().second = page + _page;
                else runs.emplace_back(page, page + _page);
            });
        }
        for (const auto& [runBegin, runEnd] : runs) trapped(context, runBegin, runEnd);
    }

    bool ResolveReadTrapsLater(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available || end <= begin || !_trapping.load(std::memory_order_acquire)) return false;
        std::vector<std::uintptr_t> firsts;
        {
            const Lock lock(_lock);
            std::uintptr_t previous = 0;
            forEachPage(pageStart(begin), pageEnd(end), [&](std::uintptr_t page, std::uint8_t& state) {
                if ((state & ReadTrapped) == 0) return;
                if (firsts.empty() || previous + _page != page) firsts.push_back(page);
                previous = page;
            });
        }
        for (const auto page : firsts) {
            Slot* slot = nullptr;
            for (auto& candidate : _slots) {
                unsigned expected = Free;
                if (candidate.state.compare_exchange_strong(expected, Claimed, std::memory_order_acq_rel)) {
                    slot = &candidate;
                    break;
                }
            }
            if (slot == nullptr) break;
            slot->page = page;
            slot->detached = true;
            slot->state.store(Queued, std::memory_order_release);
            semaphore_signal(_wake);
        }
        return !firsts.empty();
    }

    void ReleaseReads(std::uintptr_t begin, std::uintptr_t end) {
        if (!_available || end <= begin) return;
        const Lock lock(_lock);
        const auto [first, last] = _traps.equal_range(begin);
        const auto found = std::find_if(first, last, [&](const auto& trap) { return trap.second == end; });
        if (found == last) return;
        _traps.erase(found);
        untrap(begin, end);
    }

private:
    static constexpr std::uint8_t ProtectionMask = PROT_READ | PROT_WRITE | PROT_EXEC;
    static constexpr std::uint8_t Written = 0x10;
    static constexpr std::uint8_t Protected = 0x20;
    static constexpr std::uint8_t Fresh = 0x40;
    static constexpr std::uintptr_t FaultAheadBlock = 65536;
    static constexpr std::uint8_t ReadTrapped = 0x80;
    static constexpr std::size_t ResolveSlots = 32;
    static constexpr std::size_t ResolvingCapacity = 4096;
    static constexpr std::size_t RetrySlots = 64;
    static constexpr unsigned UntrappedRetries = 16;
    static constexpr unsigned GenerationRetries = RetrySlots * UntrappedRetries;

    enum SlotState : unsigned { Free, Claimed, Queued, Running, Done };
    enum class Owner { Any, Self, Others };

    struct Slot {
        std::atomic<unsigned> state{Free};
        std::uintptr_t page = 0;
        bool detached = false;
        semaphore_t done = MACH_PORT_NULL;
    };

    struct Resolving {
        std::uintptr_t begin;
        std::uintptr_t end;
        pthread_t owner;
    };

    struct Retry {
        std::uintptr_t page = 0;
        pthread_t thread = nullptr;
        std::uint64_t generation = 0;
        std::uint64_t used = 0;
        unsigned count = 0;
    };

    struct Range {
        std::uintptr_t end;
        std::vector<std::uint8_t> pages;
    };

    struct Mutex {
        Mutex() {
            pthread_mutexattr_t attributes;
            pthread_mutexattr_init(&attributes);
            pthread_mutexattr_setpolicy_np(&attributes, PTHREAD_MUTEX_POLICY_FIRSTFIT_NP);
            pthread_mutex_init(&mutex, &attributes);
            pthread_mutexattr_destroy(&attributes);
            pthread_cond_init(&idle, nullptr);
        }
        pthread_mutex_t mutex;
        pthread_cond_t idle;
        std::atomic<unsigned> faulting{0};
    };

    struct Lock {
        explicit Lock(Mutex& mutex) : _mutex(mutex) {
            pthread_mutex_lock(&_mutex.mutex);
            while (_mutex.faulting.load(std::memory_order_acquire) != 0) pthread_cond_wait(&_mutex.idle, &_mutex.mutex);
        }
        ~Lock() {
            pthread_mutex_unlock(&_mutex.mutex);
        }
        Mutex& _mutex;
    };

    struct FaultLock {
        explicit FaultLock(Mutex& mutex) : _mutex(mutex) {
            _mutex.faulting.fetch_add(1, std::memory_order_acq_rel);
            pthread_mutex_lock(&_mutex.mutex);
        }
        ~FaultLock() {
            if (_mutex.faulting.fetch_sub(1, std::memory_order_acq_rel) == 1) pthread_cond_broadcast(&_mutex.idle);
            pthread_mutex_unlock(&_mutex.mutex);
        }
        Mutex& _mutex;
    };

    Watch() {
        if (const char* ahead = std::getenv("APS5_WRITE_WATCH_FAULT_AHEAD")) _faultAhead = static_cast<std::size_t>(std::strtoul(ahead, nullptr, 0));
        if (std::getenv("APS5_NO_WRITE_WATCH") != nullptr) return;
        struct sigaction action {};
        action.sa_sigaction = &Watch::fault;
        action.sa_flags = SA_SIGINFO | SA_RESTART;
        sigemptyset(&action.sa_mask);
        if (sigaction(SIGBUS, &action, &_previousBus) != 0 || sigaction(SIGSEGV, &action, &_previousSegv) != 0) {
            std::fprintf(stderr, "[memory] write watch: cannot install the fault handler (%s); guest buffers are fully re-read every use\n", std::strerror(errno));
            return;
        }
        _available = true;
    }

    static bool isWriteFault(const siginfo_t* info, void* context) {
        if (info->si_code <= 0 || info->si_code >= SI_USER || context == nullptr) return false;
        const auto state = static_cast<ucontext_t*>(context)->uc_mcontext;
        if (state == nullptr) return false;
#if defined(__x86_64__)
        constexpr unsigned PageFault = 14;
        constexpr unsigned WriteAccess = 1u << 1;
        return state->__es.__trapno == PageFault && (state->__es.__err & WriteAccess) != 0;
#elif defined(__aarch64__)
        constexpr unsigned DataAbort = 0x24;
        constexpr unsigned ExceptionClassShift = 26;
        constexpr unsigned WriteAccess = 1u << 6;
        return (state->__es.__esr >> ExceptionClassShift) == DataAbort && (state->__es.__esr & WriteAccess) != 0;
#else
        return false;
#endif
    }

    static void fault(int signal, siginfo_t* info, void* context) {
        auto& watch = Get();
        const bool write = isWriteFault(info, context);
        if (info->si_code > 0 && info->si_code < SI_USER && watch.resolveTrap(reinterpret_cast<std::uintptr_t>(info->si_addr), write)) return;
        if (write && watch.record(reinterpret_cast<std::uintptr_t>(info->si_addr))) return;
        const auto& previous = signal == SIGBUS ? watch._previousBus : watch._previousSegv;
        if ((previous.sa_flags & SA_SIGINFO) != 0 && previous.sa_sigaction != nullptr) {
            previous.sa_sigaction(signal, info, context);
            return;
        }
        if (previous.sa_handler != SIG_DFL && previous.sa_handler != SIG_IGN && previous.sa_handler != nullptr) {
            previous.sa_handler(signal);
            return;
        }
        ::signal(signal, SIG_DFL);
        if (previous.sa_handler == SIG_DFL) ::raise(signal);
    }

    bool record(std::uintptr_t address) {
        const auto page = pageStart(address);
        const FaultLock lock(_lock);
        auto it = _ranges.upper_bound(page);
        if (it == _ranges.begin()) return false;
        --it;
        if (page >= it->second.end) return false;
        auto& pages = it->second.pages;
        const auto index = static_cast<std::size_t>((page - it->first) / _page);
        auto& state = pages[index];
        if ((state & Protected) != 0) {
            const auto protection = state & ProtectionMask;
            const auto writtenOpen = [&](std::size_t at) { return (pages[at] & (Written | Protected)) == Written && (pages[at] & ProtectionMask) == protection; };
            std::size_t count = 1;
            if (_faultAhead > 1 && index >= 2 && writtenOpen(index - 1) && writtenOpen(index - 2)) {
                const auto blockPages = static_cast<std::size_t>(((page | (FaultAheadBlock - 1)) + 1 - page) / _page);
                auto limit = std::min({_faultAhead, blockPages, pages.size() - index});
                for (const auto& [ownBegin, ownEnd] : _ownStores)
                    if (page >= ownBegin && page < ownEnd) limit = std::min(limit, static_cast<std::size_t>((ownEnd - page) / _page));
                while (count < limit && (pages[index + count] & (Protected | ReadTrapped)) == Protected && (pages[index + count] & ProtectionMask) == protection) ++count;
            }
            if (::mprotect(reinterpret_cast<void*>(page), count * _page, protection) != 0) return false;
            for (std::size_t at = index; at < index + count; ++at) pages[at] = static_cast<std::uint8_t>((pages[at] & (ProtectionMask | Fresh)) | Written);
            return true;
        }
        if ((state & PROT_WRITE) == 0) return false;
        std::uint8_t value = 0;
        mach_vm_size_t copied = 0;
        return mach_vm_read_overwrite(mach_task_self(), address, sizeof(value), reinterpret_cast<mach_vm_address_t>(&value), &copied) == KERN_SUCCESS && copied == sizeof(value);
    }

    bool readTrapped(std::uintptr_t address) {
        if (!_trapping.load(std::memory_order_acquire)) return false;
        const FaultLock lock(_lock);
        const auto* state = pageState(pageStart(address));
        return state != nullptr && (*state & ReadTrapped) != 0;
    }

    bool resolveTrap(std::uintptr_t address, bool write) {
        if (!_trapping.load(std::memory_order_acquire)) return false;
        const auto page = pageStart(address);
        {
            const FaultLock lock(_lock);
            auto* state = pageState(page);
            if (state == nullptr) return false;
            if ((*state & ReadTrapped) == 0) return retryUntrapped(page, *state, write);
            const bool own = resolvingCovers(page, page + _page, Owner::Self) || pthread_equal(pthread_self(), _resolverThread);
            const auto bypass = _bypass.load(std::memory_order_acquire);
            if (own || (bypass != nullptr && bypass()) || (!trapCovers(page, page + _page) && !resolvingCovers(page, page + _page, Owner::Any))) {
                if (own) deferCovering(page);
                *state = static_cast<std::uint8_t>(*state & ~ReadTrapped);
                ++_untrapGeneration;
                return ::mprotect(reinterpret_cast<void*>(page), _page, untrappedProtection(*state)) == 0;
            }
        }
        Slot* slot = nullptr;
        while (slot == nullptr) {
            for (auto& candidate : _slots) {
                unsigned expected = Free;
                if (candidate.state.compare_exchange_strong(expected, Claimed, std::memory_order_acq_rel)) {
                    slot = &candidate;
                    break;
                }
            }
            if (slot == nullptr) sched_yield();
        }
        slot->page = page;
        slot->state.store(Queued, std::memory_order_release);
        semaphore_signal(_wake);
        while (semaphore_wait(slot->done) == KERN_ABORTED) {}
        slot->state.store(Free, std::memory_order_release);
        return true;
    }

    void resolveDetached(std::uintptr_t page) {
        if (std::any_of(_slots.begin(), _slots.end(), [&](const Slot& slot) { return slot.state.load(std::memory_order_acquire) == Queued && slot.page == page; })) return;
        for (auto& slot : _slots) {
            unsigned expected = Free;
            if (!slot.state.compare_exchange_strong(expected, Claimed, std::memory_order_acq_rel)) continue;
            slot.page = page;
            slot.detached = true;
            slot.state.store(Queued, std::memory_order_release);
            semaphore_signal(_wake);
            return;
        }
    }

    void startResolver() {
        _resolving.reserve(ResolvingCapacity);
        _deferred.reserve(ResolvingCapacity);
        if (semaphore_create(mach_task_self(), &_wake, SYNC_POLICY_FIFO, 0) != KERN_SUCCESS) return;
        for (auto& slot : _slots)
            if (semaphore_create(mach_task_self(), &slot.done, SYNC_POLICY_FIFO, 0) != KERN_SUCCESS) return;
        pthread_attr_t attributes;
        pthread_attr_init(&attributes);
        pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
        const bool created = pthread_create(&_resolverThread, &attributes, [](void* watch) -> void* {
            static_cast<Watch*>(watch)->resolveLoop();
            return nullptr;
        }, this) == 0;
        pthread_attr_destroy(&attributes);
        _resolverRunning.store(created, std::memory_order_release);
    }

    void resolveLoop() {
        pthread_setname_np("write watch read traps");
        for (;;) {
            if (semaphore_wait(_wake) != KERN_SUCCESS) continue;
            for (auto& slot : _slots) {
                unsigned expected = Queued;
                if (!slot.state.compare_exchange_strong(expected, Running, std::memory_order_acq_rel)) continue;
                const auto page = slot.page;
                const bool detached = slot.detached;
                waitForResolving(page, page + _page);
                resolve(page, page + _page, _lockAcquire.load(std::memory_order_acquire), _lockRelease.load(std::memory_order_acquire));
                {
                    const Lock lock(_lock);
                    untrap(page, page + _page);
                }
                if (detached) {
                    slot.detached = false;
                    slot.state.store(Free, std::memory_order_release);
                    continue;
                }
                if (slot.detached) {
                    slot.detached = false;
                    slot.state.store(Free, std::memory_order_release);
                    continue;
                }
                slot.state.store(Done, std::memory_order_release);
                semaphore_signal(slot.done);
            }
        }
    }

    void resolve(std::uintptr_t begin, std::uintptr_t end, void (*acquire)() = nullptr, void (*release)() = nullptr) {
        if (acquire != nullptr) acquire();
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> taken;
        const auto self = pthread_self();
        {
            const Lock lock(_lock);
            taken = takeTraps(begin, end);
            for (const auto& [first, last] : taken) _resolving.push_back({first, last, self});
        }
        if (release != nullptr) release();
        if (taken.empty()) return;
        const auto resolver = _resolver.load(std::memory_order_acquire);
        for (const auto& [first, last] : taken) resolver(first, last);
        for (;;) {
            std::pair<std::uintptr_t, std::uintptr_t> deferred;
            {
                const Lock lock(_lock);
                const auto found = std::find_if(_deferred.begin(), _deferred.end(), [&](const Resolving& entry) { return pthread_equal(entry.owner, self); });
                if (found == _deferred.end()) break;
                deferred = {found->begin, found->end};
                _deferred.erase(found);
                auto [first, last] = _traps.equal_range(deferred.first);
                while (first != last && first->second != deferred.second) ++first;
                if (first == last) {
                    const auto entry = std::find_if(_resolving.begin(), _resolving.end(), [&](const Resolving& resolving) { return resolving.begin == deferred.first && resolving.end == deferred.second && pthread_equal(resolving.owner, self); });
                    if (entry != _resolving.end()) _resolving.erase(entry);
                    continue;
                }
                _traps.erase(first);
            }
            taken.push_back(deferred);
            resolver(deferred.first, deferred.second);
        }
        const Lock lock(_lock);
        for (const auto& [first, last] : taken) {
            const auto found = std::find_if(_resolving.begin(), _resolving.end(), [&](const Resolving& entry) { return entry.begin == first && entry.end == last && pthread_equal(entry.owner, self); });
            if (found != _resolving.end()) _resolving.erase(found);
        }
        for (const auto& [first, last] : taken) untrap(first, last);
    }

    void deferCovering(std::uintptr_t page) {
        const auto self = pthread_self();
        for (auto it = _traps.begin(); it != _traps.end() && it->first < page + _page; ++it) {
            if (it->second <= page || _deferred.size() == _deferred.capacity() || _resolving.size() == _resolving.capacity()) continue;
            if (std::any_of(_deferred.begin(), _deferred.end(), [&](const Resolving& entry) { return entry.begin == it->first && entry.end == it->second; })) continue;
            _resolving.push_back({it->first, it->second, self});
            _deferred.push_back({it->first, it->second, self});
        }
    }

    void waitForResolving(std::uintptr_t begin, std::uintptr_t end) {
        for (;;) {
            {
                const Lock lock(_lock);
                if (!resolvingCovers(begin, end, Owner::Others)) return;
            }
            sched_yield();
        }
    }

    bool resolvingCovers(std::uintptr_t begin, std::uintptr_t end, Owner owner) const {
        const auto self = pthread_self();
        return std::any_of(_resolving.begin(), _resolving.end(), [&](const Resolving& entry) {
            if (pageStart(entry.begin) >= end || begin >= pageEnd(entry.end)) return false;
            return owner == Owner::Any || (pthread_equal(entry.owner, self) != 0) == (owner == Owner::Self);
        });
    }

    bool retryUntrapped(std::uintptr_t page, std::uint8_t state, bool write) {
        if ((untrappedProtection(state) & (write ? PROT_WRITE : PROT_READ)) == 0) return false;
        if (_retryGeneration != _untrapGeneration) {
            _retryGeneration = _untrapGeneration;
            _generationRetries = 0;
        }
        if (++_generationRetries > GenerationRetries) return false;
        const auto thread = pthread_self();
        auto found = std::find_if(_retries.begin(), _retries.end(), [&](const Retry& retry) { return retry.used != 0 && retry.page == page && pthread_equal(retry.thread, thread); });
        if (found == _retries.end()) found = std::min_element(_retries.begin(), _retries.end(), [](const Retry& left, const Retry& right) { return left.used < right.used; });
        if (found->used == 0 || found->page != page || !pthread_equal(found->thread, thread) || found->generation != _untrapGeneration) *found = {page, thread, _untrapGeneration, 0, 0};
        found->used = ++_retryUses;
        return ++found->count <= UntrappedRetries;
    }

    template <typename TFunction>
    std::invoke_result_t<TFunction> withoutTraps(std::uintptr_t begin, std::uintptr_t end, bool restore, TFunction function) {
        for (;;) {
            if (_trapping.load(std::memory_order_acquire)) {
                waitForResolving(begin, end);
                resolve(begin, end);
            }
            const Lock lock(_lock);
            if (trapCovers(pageStart(begin), pageEnd(end)) || resolvingCovers(pageStart(begin), pageEnd(end), Owner::Others)) continue;
            if (restore) untrap(begin, end);
            else forEachPage(pageStart(begin), pageEnd(end), [](std::uintptr_t, std::uint8_t& state) { state = static_cast<std::uint8_t>(state & ~ReadTrapped); });
            return function();
        }
    }

    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> takeTraps(std::uintptr_t begin, std::uintptr_t end) {
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> taken;
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        for (auto it = _traps.begin(); it != _traps.end();) {
            if (it->first >= last || it->second <= first) {
                ++it;
                continue;
            }
            taken.emplace_back(*it);
            it = _traps.erase(it);
        }
        return taken;
    }

    void dropTraps(std::uintptr_t begin, std::uintptr_t end) {
        for (const auto& [first, last] : takeTraps(begin, end)) untrap(first, last);
        untrap(begin, end);
    }

    bool trapCovers(std::uintptr_t begin, std::uintptr_t end) const {
        return std::any_of(_traps.begin(), _traps.end(), [&](const auto& trap) { return trap.first < end && begin < trap.second; });
    }

    void untrap(std::uintptr_t begin, std::uintptr_t end) {
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> remaining;
        for (const auto& trap : _traps)
            if (trap.first < last && first < trap.second) remaining.push_back(trap);
        forEachPage(first, last, [&](std::uintptr_t page, std::uint8_t& state) {
            if ((state & ReadTrapped) == 0) return;
            if (std::any_of(remaining.begin(), remaining.end(), [&](const auto& trap) { return trap.first < page + _page && page < trap.second; })) return;
            if (resolvingCovers(page, page + _page, Owner::Others)) return;
            state = static_cast<std::uint8_t>(state & ~ReadTrapped);
            ::mprotect(reinterpret_cast<void*>(page), _page, untrappedProtection(state));
            ++_untrapGeneration;
        });
    }

    static int untrappedProtection(std::uint8_t state) {
        return (state & Protected) != 0 ? (state & ProtectionMask & ~PROT_WRITE) : (state & ProtectionMask);
    }

    std::uint8_t* pageState(std::uintptr_t page) {
        auto it = _ranges.upper_bound(page);
        if (it == _ranges.begin()) return nullptr;
        --it;
        if (page >= it->second.end) return nullptr;
        return &it->second.pages[(page - it->first) / _page];
    }

    std::uintptr_t pageStart(std::uintptr_t address) const {
        return address & ~(_page - 1);
    }

    std::uintptr_t pageEnd(std::uintptr_t address) const {
        return (address + _page - 1) & ~(_page - 1);
    }

    template <typename TFunction>
    void forEachPage(std::uintptr_t begin, std::uintptr_t end, TFunction function) {
        auto it = _ranges.upper_bound(begin);
        if (it != _ranges.begin()) --it;
        for (; it != _ranges.end() && it->first < end; ++it) {
            const auto first = std::max(begin, it->first);
            const auto last = std::min(end, it->second.end);
            for (auto page = first; page < last; page += _page) function(page, it->second.pages[(page - it->first) / _page]);
        }
    }

    void protect(std::uintptr_t begin, std::uintptr_t end) {
        std::uintptr_t runStart = 0;
        std::uintptr_t previous = begin;
        int runProtection = -1;
        const auto flush = [&](std::uintptr_t runEnd) {
            if (runProtection >= 0) ::mprotect(reinterpret_cast<void*>(runStart), runEnd - runStart, runProtection);
            runProtection = -1;
        };
        forEachPage(begin, end, [&](std::uintptr_t page, std::uint8_t& state) {
            const int wanted = (state & ReadTrapped) != 0 ? PROT_NONE : (state & Protected) != 0 ? (state & ProtectionMask & ~PROT_WRITE) : -1;
            if (wanted != runProtection || page != previous) {
                flush(previous);
                runStart = page;
                runProtection = wanted;
            }
            previous = page + _page;
        });
        flush(previous);
    }

    bool covers(std::uintptr_t begin, std::uintptr_t end) const {
        auto it = _ranges.upper_bound(begin);
        if (it == _ranges.begin()) return false;
        --it;
        auto cursor = begin;
        for (; it != _ranges.end() && it->first <= cursor; ++it) {
            if (it->second.end > cursor) cursor = it->second.end;
            if (cursor >= end) return true;
        }
        return false;
    }

    bool erase(std::uintptr_t begin, std::uintptr_t end) {
        bool removed = false;
        auto it = _ranges.upper_bound(begin);
        if (it != _ranges.begin()) --it;
        while (it != _ranges.end() && it->first < end) {
            const auto rangeBegin = it->first;
            const auto rangeEnd = it->second.end;
            if (rangeEnd <= begin) {
                ++it;
                continue;
            }
            removed = true;
            auto pages = std::move(it->second.pages);
            it = _ranges.erase(it);
            const auto cutBegin = std::max(begin, rangeBegin);
            const auto cutEnd = std::min(end, rangeEnd);
            for (auto page = cutBegin; page < cutEnd; page += _page) {
                const auto state = pages[(page - rangeBegin) / _page];
                if ((state & (Protected | ReadTrapped)) != 0) ::mprotect(reinterpret_cast<void*>(page), _page, state & ProtectionMask);
            }
            if (rangeBegin < cutBegin) _ranges.emplace(rangeBegin, Range{cutBegin, std::vector<std::uint8_t>(pages.begin(), pages.begin() + (cutBegin - rangeBegin) / _page)});
            if (cutEnd < rangeEnd) it = _ranges.emplace(cutEnd, Range{rangeEnd, std::vector<std::uint8_t>(pages.begin() + (cutEnd - rangeBegin) / _page, pages.end())}).first;
        }
        return removed;
    }

    const std::uintptr_t _page = static_cast<std::uintptr_t>(::getpagesize());
    std::size_t _faultAhead = 32;
    bool _available = false;
    Mutex _lock;
    std::map<std::uintptr_t, Range> _ranges;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _hostWrites;
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _ownStores;
    std::multimap<std::uintptr_t, std::uintptr_t> _traps;
    std::vector<Resolving> _resolving;
    std::vector<Resolving> _deferred;
    std::array<Retry, RetrySlots> _retries{};
    std::uint64_t _retryUses = 0;
    std::uint64_t _retryGeneration = 0;
    unsigned _generationRetries = 0;
    std::uint64_t _untrapGeneration = 0;
    std::atomic<bool> _trapping{false};
    std::atomic<void (*)(std::uintptr_t, std::uintptr_t)> _resolver{nullptr};
    std::atomic<bool (*)()> _bypass{nullptr};
    std::atomic<void (*)()> _lockAcquire{nullptr};
    std::atomic<void (*)()> _lockRelease{nullptr};
    std::once_flag _resolverStarted;
    std::atomic<bool> _resolverRunning{false};
    pthread_t _resolverThread{};
    semaphore_t _wake = MACH_PORT_NULL;
    std::array<Slot, ResolveSlots> _slots;
    struct sigaction _previousBus {};
    struct sigaction _previousSegv {};
};

const bool g_opened = (Watch::Get(), true);
#elif defined(APS5_WINDOWS_READ_TRAPS)
constexpr std::uintptr_t PageBytes = 4096;

class TrapLock {
public:
    void lock() {
        while (_held.test_and_set(std::memory_order_acquire)) SwitchToThread();
    }

    void unlock() {
        _held.clear(std::memory_order_release);
    }

private:
    std::atomic_flag _held = ATOMIC_FLAG_INIT;
};

class ReadTraps {
public:
    static ReadTraps& Get() {
        static auto* traps = new ReadTraps;
        return *traps;
    }

    void Forget(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return;
        const std::lock_guard lock(_lock);
        std::vector<Trap> dropped;
        for (auto it = _traps.begin(); it != _traps.end();) {
            if (it->owner == 0 && it->first < pageEnd(end) && pageStart(begin) < it->last) {
                dropped.push_back(std::move(*it));
                it = _traps.erase(it);
            } else {
                ++it;
            }
        }
        for (auto& trap : dropped) {
            clearOpened(trap);
            restore(trap);
        }
        if (!dropped.empty()) _dropped.fetch_add(1, std::memory_order_release);
    }

    bool SetResolver(void (*resolver)(std::uintptr_t, std::uintptr_t)) {
        if (resolver == nullptr) return false;
        std::call_once(_started, [this] { start(); });
        if (!_running.load(std::memory_order_acquire)) return false;
        _resolver.store(resolver, std::memory_order_release);
        return true;
    }

    void SetBypass(bool (*bypass)()) {
        _bypass.store(bypass, std::memory_order_release);
    }

    void Trapped(std::uintptr_t begin, std::uintptr_t end, void (*trapped)(void*, std::uintptr_t, std::uintptr_t), void* context) {
        if (end <= begin || !_trapping.load(std::memory_order_acquire)) return;
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> runs;
        {
            const std::lock_guard lock(_lock);
            for (auto page = pageStart(begin); page < pageEnd(end); page += PageBytes) {
                if (!closed(page)) continue;
                if (!runs.empty() && runs.back().second == page) runs.back().second = page + PageBytes;
                else runs.emplace_back(page, page + PageBytes);
            }
        }
        for (const auto& [runBegin, runEnd] : runs) trapped(context, runBegin, runEnd);
    }

    bool TrapReads(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin || _resolver.load(std::memory_order_acquire) == nullptr) return false;
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        const auto held = [&] { return std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.owner == 0 && trap.begin == begin && trap.end == end; }); };
        {
            const std::lock_guard lock(_lock);
            if (held()) return true;
        }
        if (!GuestArena::GuestArenaContains_nid_postfix(reinterpret_cast<const void*>(first), last - first) || GuestArena::GuestArenaHostRegionOverlaps_nid_postfix(first, last - first) || GuestArena::WindowsMappings::Get().ProtectsItself(first, last - first)) return false;
        Trap trap{begin, end, first, last, 0, 0, std::vector<std::uint8_t>((last - first) / PageBytes, 0)};
        const std::lock_guard lock(_lock);
        if (held()) return true;
        for (const auto& [hostBegin, hostEnd] : _hostWrites)
            if (hostBegin < last && first < hostEnd) return false;
        if (std::any_of(_traps.begin(), _traps.end(), [&](const Trap& other) { return other.first < last && first < other.last; })) return false;
        const bool closed = GuestArena::WindowsMappings::Get().OpenNotices(first, last, [&] {
            if (!readWrite(first, last)) return false;
            if (protect(first, last, PAGE_NOACCESS)) return true;
            protect(first, last, PAGE_READWRITE);
            return false;
        });
        if (!closed) return false;
        _traps.push_back(std::move(trap));
        _trapping.store(true, std::memory_order_release);
        return true;
    }

    std::uint64_t Generation() const {
        return _dropped.load(std::memory_order_acquire);
    }

    void ReleaseReads(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return;
        const std::lock_guard lock(_lock);
        const auto found = std::find_if(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.owner == 0 && trap.begin == begin && trap.end == end; });
        if (found == _traps.end()) return;
        auto released = std::move(*found);
        _traps.erase(found);
        clearOpened(released);
        _dropped.fetch_add(1, std::memory_order_release);
        restore(released);
    }

    bool HandleFault(std::uintptr_t address) {
        if (!_trapping.load(std::memory_order_acquire)) return false;
        const KeepErrors keep;
        const auto page = pageStart(address);
        const auto self = GetCurrentThreadId();
        {
            const std::lock_guard lock(_lock);
            if (!closed(page)) return retryOpen(page);
            const auto bypass = _bypass.load(std::memory_order_acquire);
            if (self == _resolverThread.load(std::memory_order_acquire) || ownedBy(page, self) || (bypass != nullptr && bypass())) {
                for (auto& trap : _traps) {
                    if (page < trap.first || page >= trap.last) continue;
                    trap.open[(page - trap.first) / PageBytes] = 1;
                    if (!trap.opened) {
                        trap.opened = true;
                        _openedTraps.fetch_add(1, std::memory_order_release);
                    }
                }
                ++_generation;
                return protect(page, page + PageBytes, PAGE_READWRITE);
            }
        }
        Slot* slot = nullptr;
        while (slot == nullptr) {
            for (auto& candidate : _slots) {
                unsigned expected = Free;
                if (candidate.state.compare_exchange_strong(expected, Claimed, std::memory_order_acq_rel)) {
                    slot = &candidate;
                    break;
                }
            }
            if (slot == nullptr) SwitchToThread();
        }
        slot->page = page;
        slot->thread.store(self, std::memory_order_release);
        slot->state.store(Queued, std::memory_order_release);
        ReleaseSemaphore(_wake, 1, nullptr);
        WaitForSingleObject(slot->done, INFINITE);
        slot->thread.store(0, std::memory_order_release);
        slot->state.store(Free, std::memory_order_release);
        return true;
    }

    void Rearm() {
        if (_openedTraps.load(std::memory_order_acquire) == 0) return;
        const std::lock_guard lock(_lock);
        for (auto it = _traps.begin(); it != _traps.end();) {
            if (!it->opened || it->owner != 0) {
                ++it;
            } else if (closeOpened(*it)) {
                clearOpened(*it);
                ++it;
            } else {
                auto released = std::move(*it);
                it = _traps.erase(it);
                clearOpened(released);
                _dropped.fetch_add(1, std::memory_order_release);
                restore(released);
            }
        }
    }

    bool Awaits(DWORD thread) const {
        if (thread == 0) return false;
        return std::any_of(_slots.begin(), _slots.end(), [&](const Slot& slot) { return slot.thread.load(std::memory_order_acquire) == thread; });
    }

    bool BeginHostWrite(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return true;
        withoutTraps(begin, end, [&] { _hostWrites.emplace_back(pageStart(begin), pageEnd(end)); });
        return true;
    }

    void EndHostWrite(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return;
        const std::lock_guard lock(_lock);
        const auto found = std::find(_hostWrites.begin(), _hostWrites.end(), std::pair{pageStart(begin), pageEnd(end)});
        if (found != _hostWrites.end()) _hostWrites.erase(found);
    }

    bool BeginUntrapped(std::uintptr_t begin, std::uintptr_t end) {
        if (end <= begin) return true;
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        const std::lock_guard lock(_lock);
        if (std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.first < last && first < trap.last; })) return false;
        _hostWrites.emplace_back(first, last);
        return true;
    }

private:
    static constexpr std::size_t ResolveSlots = 32;
    static constexpr unsigned UntrappedRetries = 16;
    static constexpr unsigned PageRetries = 1024;

    enum SlotState : unsigned { Free, Claimed, Queued, Running, Done };

    struct Slot {
        std::atomic<unsigned> state{Free};
        std::atomic<DWORD> thread{0};
        std::uintptr_t page = 0;
        HANDLE done = nullptr;
    };

    struct Trap {
        std::uintptr_t begin;
        std::uintptr_t end;
        std::uintptr_t first;
        std::uintptr_t last;
        DWORD owner;
        std::uint64_t batch;
        std::vector<std::uint8_t> open;
        bool opened = false;
    };

    struct KeepErrors {
        int savedErrno = errno;
        DWORD savedError = GetLastError();
        ~KeepErrors() {
            errno = savedErrno;
            SetLastError(savedError);
        }
    };

    static std::uintptr_t pageStart(std::uintptr_t address) {
        return address & ~(PageBytes - 1);
    }

    static std::uintptr_t pageEnd(std::uintptr_t address) {
        return (address + PageBytes - 1) & ~(PageBytes - 1);
    }

    static bool readWrite(std::uintptr_t first, std::uintptr_t last) {
        for (auto cursor = first; cursor < last;) {
            MEMORY_BASIC_INFORMATION memory{};
            if (VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) != sizeof(memory)) return false;
            if (memory.State != MEM_COMMIT || memory.Protect != PAGE_READWRITE) return false;
            cursor = reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize;
        }
        return true;
    }

    static bool protect(std::uintptr_t first, std::uintptr_t last, DWORD protection) {
        bool all = true;
        for (auto cursor = first; cursor < last;) {
            MEMORY_BASIC_INFORMATION memory{};
            if (VirtualQuery(reinterpret_cast<const void*>(cursor), &memory, sizeof(memory)) != sizeof(memory)) return false;
            const auto stop = std::min<std::uintptr_t>(last, reinterpret_cast<std::uintptr_t>(memory.BaseAddress) + memory.RegionSize);
            DWORD previous = 0;
            if (memory.State != MEM_COMMIT || !VirtualProtect(reinterpret_cast<void*>(cursor), stop - cursor, protection, &previous)) all = false;
            cursor = stop;
        }
        return all;
    }

    void start() {
        _wake = CreateSemaphoreW(nullptr, 0, ResolveSlots, nullptr);
        if (_wake == nullptr) return;
        for (auto& slot : _slots) {
            slot.done = CreateSemaphoreW(nullptr, 0, 1, nullptr);
            if (slot.done == nullptr) return;
        }
        const auto thread = CreateThread(nullptr, 0, [](void* traps) -> DWORD {
            static_cast<ReadTraps*>(traps)->resolveLoop();
            return 0;
        }, this, 0, nullptr);
        if (thread == nullptr) return;
        CloseHandle(thread);
        while (_resolverThread.load(std::memory_order_acquire) == 0) SwitchToThread();
        if (AddVectoredExceptionHandler(1, &ReadTraps::fault) == nullptr) return;
        _running.store(true, std::memory_order_release);
    }

    static LONG CALLBACK fault(EXCEPTION_POINTERS* info) {
        const auto* record = info->ExceptionRecord;
        if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || record->NumberParameters < 2) return EXCEPTION_CONTINUE_SEARCH;
        return Get().HandleFault(static_cast<std::uintptr_t>(record->ExceptionInformation[1])) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
    }

    void resolveLoop() {
        static_cast<void>(ThreadName::SetCurrent("read traps"));
        _resolverThread.store(GetCurrentThreadId(), std::memory_order_release);
        for (;;) {
            WaitForSingleObject(_wake, INFINITE);
            for (auto& slot : _slots) {
                unsigned expected = Queued;
                if (!slot.state.compare_exchange_strong(expected, Running, std::memory_order_acq_rel)) continue;
                const auto page = slot.page;
                waitForResolving(page, page + PageBytes);
                resolve(page, page + PageBytes);
                slot.state.store(Done, std::memory_order_release);
                ReleaseSemaphore(slot.done, 1, nullptr);
            }
        }
    }

    void resolve(std::uintptr_t begin, std::uintptr_t end) {
        const auto self = GetCurrentThreadId();
        std::vector<std::pair<std::uintptr_t, std::uintptr_t>> taken;
        std::uint64_t batch = 0;
        {
            const std::lock_guard lock(_lock);
            batch = ++_batches;
            auto first = pageStart(begin);
            auto last = pageEnd(end);
            for (bool grew = true; grew;) {
                grew = false;
                for (auto& trap : _traps) {
                    if (trap.owner != 0 || trap.last <= first || last <= trap.first) continue;
                    trap.owner = self;
                    trap.batch = batch;
                    _dropped.fetch_add(1, std::memory_order_release);
                    taken.emplace_back(trap.begin, trap.end);
                    first = std::min(first, trap.first);
                    last = std::max(last, trap.last);
                    grew = true;
                }
            }
        }
        if (taken.empty()) return;
        const auto resolver = _resolver.load(std::memory_order_acquire);
        std::size_t stored = 0;
        try {
            for (; stored < taken.size(); ++stored) resolver(taken[stored].first, taken[stored].second);
        } catch (...) {
            abandon(batch, taken, stored);
            throw;
        }
        const std::lock_guard lock(_lock);
        std::vector<Trap> resolved;
        for (auto it = _traps.begin(); it != _traps.end();) {
            if (it->batch == batch) {
                resolved.push_back(std::move(*it));
                it = _traps.erase(it);
            } else {
                ++it;
            }
        }
        for (auto& trap : resolved) {
            clearOpened(trap);
            restore(trap);
        }
    }

    void abandon(std::uint64_t batch, const std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& taken, std::size_t stored) noexcept {
        const std::lock_guard lock(_lock);
        const auto storedEnd = taken.begin() + static_cast<std::ptrdiff_t>(stored);
        for (auto it = _traps.begin(); it != _traps.end();) {
            if (it->batch != batch) {
                ++it;
                continue;
            }
            if (std::find(taken.begin(), storedEnd, std::pair{it->begin, it->end}) != storedEnd) {
                auto removed = std::move(*it);
                it = _traps.erase(it);
                clearOpened(removed);
                restore(removed);
                continue;
            }
            for (std::size_t page = 0; page < it->open.size(); ++page) {
                if (it->open[page] == 0) continue;
                closeAgain(it->first + page * PageBytes);
                it->open[page] = 0;
            }
            clearOpened(*it);
            it->owner = 0;
            it->batch = 0;
            ++it;
        }
        ++_generation;
    }

    bool closeOpened(Trap& trap) {
        bool all = true;
        bool changed = false;
        for (auto run = trap.open.begin(); run != trap.open.end();) {
            run = std::find(run, trap.open.end(), 1);
            if (run == trap.open.end()) break;
            const auto stop = std::find(run, trap.open.end(), 0);
            const auto first = trap.first + static_cast<std::uintptr_t>(run - trap.open.begin()) * PageBytes;
            const auto last = trap.first + static_cast<std::uintptr_t>(stop - trap.open.begin()) * PageBytes;
            const bool closed = GuestArena::WindowsMappings::Get().OpenArmed(first, last, [&] {
                if (protect(first, last, PAGE_NOACCESS)) return true;
                protect(first, last, PAGE_READWRITE);
                return false;
            });
            if (closed) {
                std::fill(run, stop, std::uint8_t{0});
                changed = true;
            } else {
                all = false;
            }
            run = stop;
        }
        if (changed) ++_generation;
        return all;
    }

    void clearOpened(Trap& trap) {
        if (!trap.opened) return;
        trap.opened = false;
        _openedTraps.fetch_sub(1, std::memory_order_release);
    }

    static void closeAgain(std::uintptr_t page) noexcept {
        if (GuestArena::WindowsMappings::Get().OpenArmed(page, page + PageBytes, [&] { return protect(page, page + PageBytes, PAGE_NOACCESS); })) return;
        MEMORY_BASIC_INFORMATION memory{};
        if (VirtualQuery(reinterpret_cast<const void*>(page), &memory, sizeof(memory)) == sizeof(memory) && (memory.State != MEM_COMMIT || memory.Protect == PAGE_NOACCESS)) return;
        std::fprintf(stderr, "read traps: cannot close page %p again after a failed resolution\n", reinterpret_cast<void*>(page));
        std::abort();
    }

    void waitForResolving(std::uintptr_t begin, std::uintptr_t end) {
        const auto self = GetCurrentThreadId();
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        for (;;) {
            {
                const std::lock_guard lock(_lock);
                if (std::none_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.owner != 0 && trap.owner != self && trap.first < last && first < trap.last; })) return;
            }
            SwitchToThread();
        }
    }

    template <typename TFunction>
    void withoutTraps(std::uintptr_t begin, std::uintptr_t end, TFunction function) {
        const auto first = pageStart(begin);
        const auto last = pageEnd(end);
        const auto self = GetCurrentThreadId();
        for (;;) {
            if (_trapping.load(std::memory_order_acquire)) {
                waitForResolving(first, last);
                resolve(first, last);
            }
            const std::lock_guard lock(_lock);
            if (std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.owner != self && trap.first < last && first < trap.last; })) continue;
            function();
            return;
        }
    }

    bool closed(std::uintptr_t page) const {
        return std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.first <= page && page < trap.last && trap.open[(page - trap.first) / PageBytes] == 0; });
    }

    bool ownedBy(std::uintptr_t page, DWORD thread) const {
        return std::any_of(_traps.begin(), _traps.end(), [&](const Trap& trap) { return trap.owner == thread && trap.first <= page && page < trap.last; });
    }

    bool retryOpen(std::uintptr_t page) {
        if (!readWrite(page, page + PageBytes)) return false;
        thread_local std::uintptr_t retryPage = 0;
        thread_local std::uint64_t retryGeneration = 0;
        thread_local unsigned retries = 0;
        thread_local unsigned pageRetries = 0;
        if (retryPage != page) {
            retryPage = page;
            pageRetries = 0;
            retryGeneration = _generation;
            retries = 0;
        } else if (retryGeneration != _generation) {
            retryGeneration = _generation;
            retries = 0;
        }
        return ++pageRetries <= PageRetries && ++retries <= UntrappedRetries;
    }

    void restore(const Trap& removed) {
        std::uintptr_t runStart = 0;
        std::uintptr_t runEnd = 0;
        const auto flush = [&] {
            if (runEnd > runStart) protect(runStart, runEnd, PAGE_READWRITE);
            runStart = runEnd = 0;
        };
        for (auto page = removed.first; page < removed.last; page += PageBytes) {
            const bool reopen = removed.open[(page - removed.first) / PageBytes] == 0 && !closed(page);
            if (!reopen) {
                flush();
                continue;
            }
            if (runEnd != page) {
                flush();
                runStart = page;
            }
            runEnd = page + PageBytes;
        }
        flush();
        ++_generation;
    }

    TrapLock _lock;
    std::vector<Trap> _traps;
    std::atomic<std::uint64_t> _dropped{1};
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> _hostWrites;
    std::uint64_t _generation = 0;
    std::uint64_t _batches = 0;
    std::atomic<std::size_t> _openedTraps{0};
    std::atomic<bool> _trapping{false};
    std::atomic<void (*)(std::uintptr_t, std::uintptr_t)> _resolver{nullptr};
    std::atomic<bool (*)()> _bypass{nullptr};
    std::once_flag _started;
    std::atomic<bool> _running{false};
    std::atomic<DWORD> _resolverThread{0};
    HANDLE _wake = nullptr;
    std::array<Slot, ResolveSlots> _slots;
};
#endif

}

bool GuestWriteWatchAvailable_nid_postfix() {
#ifdef APS5_GUEST_WRITE_WATCH
    return Watch::Get().Available();
#else
    return false;
#endif
}

const char* GuestWriteWatchUnavailableReason_nid_postfix() {
#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
    return Watch::Get().Available() ? Watch::Get().RegistrationFailure() : g_unavailableReason;
#elif defined(__linux__)
    return "this build has no PAGEMAP_SCAN or UFFD_FEATURE_WP_ASYNC: its kernel headers are older than Linux 6.7";
#else
    return "";
#endif
}

void GuestWriteWatchRegister_nid_postfix(const void* pointer, std::size_t bytes) {
#ifdef APS5_GUEST_WRITE_WATCH
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
#if defined(APS5_LINUX_READ_TRAPS)
    const LinksEnd ended(begin, begin + bytes);
#endif
    Watch::Get().Register(begin, begin + bytes);
#if defined(APS5_LINUX_READ_TRAPS)
    if (Watch::Get().Covers(begin, begin + bytes)) ReadTraps::Get().Registered(begin, begin + bytes);
#endif
#else
    static_cast<void>(pointer);
    static_cast<void>(bytes);
#endif
}

bool GuestWriteWatchUnregister_nid_postfix(const void* pointer, std::size_t bytes, [[maybe_unused]] bool keepAliases) {
#ifdef APS5_GUEST_WRITE_WATCH
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
#if defined(APS5_LINUX_READ_TRAPS)
    const LinksEnd ended(begin, begin + bytes);
    ReadTraps::Get().Forget(begin, begin + bytes);
    const bool watched = Watch::Get().Unregister(begin, begin + bytes, keepAliases);
    ReadTraps::Get().ForgetWrites(begin, begin + bytes);
    return watched;
#else
    return Watch::Get().Unregister(begin, begin + bytes);
#endif
#elif defined(APS5_WINDOWS_READ_TRAPS)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    ReadTraps::Get().Forget(begin, begin + bytes);
    return false;
#else
    static_cast<void>(pointer);
    static_cast<void>(bytes);
    return false;
#endif
}

bool GuestWriteWatchAlias_nid_postfix(const void* first, const void* second, std::size_t bytes) {
#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
    const auto firstBegin = reinterpret_cast<std::uintptr_t>(first);
    const auto secondBegin = reinterpret_cast<std::uintptr_t>(second);
    const bool linked = Watch::Get().Alias(firstBegin, secondBegin, bytes);
    ReadTraps::Get().OpenWrites(firstBegin, firstBegin + bytes);
    ReadTraps::Get().OpenWrites(secondBegin, secondBegin + bytes);
    return linked;
#else
    static_cast<void>(first);
    static_cast<void>(second);
    static_cast<void>(bytes);
    return false;
#endif
}

bool GuestWriteWatchAliasRanges_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uintptr_t* ranges, std::size_t capacity, std::size_t* count, std::uint64_t* stamp) {
    *count = 0;
    if (stamp != nullptr) *stamp = 0;
    if (bytes == 0 || address + bytes < address || capacity == 0) return false;
#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
    return Watch::Get().AliasRanges(address, address + bytes, ranges, capacity, count, stamp);
#elif defined(APS5_GUEST_WRITE_WATCH)
    if (!Watch::Get().Covers(address, address + bytes)) return false;
    ranges[0] = address;
    ranges[1] = address + bytes;
    *count = 1;
    return true;
#else
    static_cast<void>(ranges);
    return false;
#endif
}

std::uint64_t GuestWriteWatchAliasSerial_nid_postfix() {
#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
    return Watch::Get().Topology();
#else
    return 0;
#endif
}

std::uint64_t GuestWriteWatchLinkSerial_nid_postfix() {
#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
    return Watch::Get().LinkVersion();
#else
    return 0;
#endif
}

bool GuestWriteWatchCovers_nid_postfix(std::uintptr_t address, std::size_t bytes) {
#ifdef APS5_GUEST_WRITE_WATCH
    return bytes != 0 && address + bytes > address && Watch::Get().Covers(address, address + bytes);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    return false;
#endif
}

bool GuestWriteWatchOverlaps_nid_postfix(std::uintptr_t address, std::size_t bytes) {
#ifdef APS5_GUEST_WRITE_WATCH
    return bytes != 0 && address + bytes > address && Watch::Get().Overlaps(address, address + bytes);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    return false;
#endif
}

bool GuestWriteWatchBeginPublication_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
    return Watch::Get().BeginPublication(address, bytes);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    return false;
#endif
}

void GuestWriteWatchEndPublication_nid_no_patch() {
#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
    Watch::Get().EndPublication();
#endif
}

std::uint64_t GuestWriteWatchPublicationGeneration_nid_postfix() {
#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
    return g_publicationRestoreGeneration.load(std::memory_order_acquire);
#else
    return 0;
#endif
}

void GuestWriteWatchSetPublicationInvalidator_nid_postfix(void (*callback)(std::uintptr_t address, std::size_t bytes)) {
    g_publicationInvalidator.store(callback, std::memory_order_release);
}

bool GuestWriteWatchHandleFault_nid_postfix(std::uintptr_t address, bool write) {
#if defined(__APPLE__)
    return Watch::Get().HandleFault(address, write);
#elif defined(APS5_GUEST_WRITE_WATCH)
    if (Watch::Get().HandleFault(address, write)) return true;
#if defined(APS5_LINUX_READ_TRAPS)
    return ReadTraps::Get().HandleFault(address);
#else
    return false;
#endif
#elif defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    return ReadTraps::Get().HandleFault(address);
#else
    static_cast<void>(address);
    static_cast<void>(write);
    return false;
#endif
}

bool GuestWriteWatchCollect_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context) {
    return GuestWriteWatchCollectReporting_nid_postfix(address, bytes, written, nullptr, context);
}

bool GuestWriteWatchCollectReporting_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void (*unreached)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context) {
#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
    if (bytes == 0 || address + bytes < address) return false;
    return Watch::Get().Collect(address, address + bytes, written, unreached, context);
#elif defined(__APPLE__)
    if (bytes == 0 || address + bytes < address) return false;
    if (Watch::Get().Collect(address, address + bytes, written, context)) return true;
    if (unreached != nullptr) unreached(context, address, address + bytes);
    return false;
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    static_cast<void>(written);
    static_cast<void>(unreached);
    static_cast<void>(context);
    return false;
#endif
}

bool GuestWriteWatchBeginHostWrite_nid_postfix(const void* pointer, std::size_t bytes) {
#if defined(__APPLE__)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    Watch::Get().BeginHostWrite(begin, begin + bytes);
    return true;
#elif defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    return ReadTraps::Get().BeginHostWrite(begin, begin + bytes);
#else
    static_cast<void>(pointer);
    static_cast<void>(bytes);
    return true;
#endif
}

bool GuestWriteWatchTryBeginHostWrite_nid_postfix(const void* pointer, std::size_t bytes) {
#if defined(__APPLE__)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    return Watch::Get().TryBeginHostWrite(begin, begin + bytes);
#else
    static_cast<void>(pointer);
    static_cast<void>(bytes);
    return true;
#endif
}

void GuestWriteWatchEndHostWrite_nid_postfix(const void* pointer, std::size_t bytes) {
#if defined(__APPLE__)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    Watch::Get().EndHostWrite(begin, begin + bytes);
#elif defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    ReadTraps::Get().EndHostWrite(begin, begin + bytes);
#else
    static_cast<void>(pointer);
    static_cast<void>(bytes);
#endif
}

void GuestWriteWatchBeginOwnStore_nid_postfix(std::uintptr_t address, std::size_t bytes) {
#if defined(__APPLE__)
    Watch::Get().BeginOwnStore(address, address + bytes);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
#endif
}

void GuestWriteWatchEndOwnStore_nid_postfix(std::uintptr_t address, std::size_t bytes) {
#if defined(__APPLE__)
    Watch::Get().EndOwnStore(address, address + bytes);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
#endif
}

void GuestWriteWatchProtectionChanged_nid_postfix(const void* pointer, std::size_t bytes, int protection) {
#if defined(__APPLE__)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    Watch::Get().ProtectionChanged(begin, begin + bytes, protection);
#else
    static_cast<void>(pointer);
    static_cast<void>(bytes);
    static_cast<void>(protection);
#endif
}

int GuestWriteWatchProtect_nid_postfix(void* pointer, std::size_t bytes, int protection) {
#if defined(__APPLE__)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    return Watch::Get().Protect(begin, begin + bytes, protection);
#elif defined(__linux__)
#if defined(APS5_LINUX_READ_TRAPS)
    if (Watch::Get().Available()) {
        const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
        return ReadTraps::Get().Protect(begin, begin + bytes, protection);
    }
#endif
    return ::mprotect(pointer, bytes, protection) == 0 ? 0 : errno;
#else
    static_cast<void>(pointer);
    static_cast<void>(bytes);
    static_cast<void>(protection);
    return ENOSYS;
#endif
}

int GuestWriteWatchProtection_nid_postfix(std::uintptr_t address, std::uintptr_t limit, std::uintptr_t* runEnd) {
#if defined(__APPLE__)
    return Watch::Get().Protection(address, limit, runEnd);
#elif defined(APS5_LINUX_READ_TRAPS)
    return ReadTraps::Get().TrapProtection(address, limit, runEnd);
#else
    static_cast<void>(address);
    *runEnd = limit;
    return -1;
#endif
}

bool GuestWriteWatchCollectFresh_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context) {
#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
    if (bytes == 0 || address + bytes < address) return false;
    return Watch::Get().CollectFresh(address, address + bytes, written, context);
#elif defined(__APPLE__)
    if (bytes == 0 || address + bytes < address) return false;
    return Watch::Get().Collect(address, address + bytes, written, context, Watch::Take::Fresh);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    static_cast<void>(written);
    static_cast<void>(context);
    return false;
#endif
}

bool GuestWriteWatchCollectArmed_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context) {
    return GuestWriteWatchCollectArmedReporting_nid_postfix(address, bytes, written, nullptr, context);
}

bool GuestWriteWatchCollectArmedReporting_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void (*unreached)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context) {
#if defined(__linux__) && defined(PAGEMAP_SCAN) && defined(UFFD_FEATURE_WP_ASYNC)
    if (bytes == 0 || address + bytes < address) return false;
    return Watch::Get().CollectArmed(address, address + bytes, written, unreached, context);
#elif defined(__APPLE__)
    if (bytes == 0 || address + bytes < address) return false;
    if (Watch::Get().Collect(address, address + bytes, written, context, Watch::Take::Armed)) return true;
    if (unreached != nullptr) unreached(context, address, address + bytes);
    return false;
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    static_cast<void>(written);
    static_cast<void>(unreached);
    static_cast<void>(context);
    return false;
#endif
}

bool GuestWriteWatchSetReadTrapResolver_nid_postfix(void (*resolve)(std::uintptr_t begin, std::uintptr_t end)) {
#if defined(__APPLE__)
    return Watch::Get().SetReadTrapResolver(resolve);
#elif defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    return ReadTraps::Get().SetResolver(resolve);
#else
    static_cast<void>(resolve);
    return false;
#endif
}

void GuestWriteWatchSetReadTrapBypass_nid_postfix(bool (*bypass)()) {
#if defined(__APPLE__)
    Watch::Get().SetReadTrapBypass(bypass);
#elif defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    ReadTraps::Get().SetBypass(bypass);
#else
    static_cast<void>(bypass);
#endif
}

void GuestWriteWatchSetReadTrapLock_nid_postfix(void (*acquire)(), void (*release)()) {
#if defined(__APPLE__)
    Watch::Get().SetReadTrapLock(acquire, release);
#else
    static_cast<void>(acquire);
    static_cast<void>(release);
#endif
}

bool GuestWriteWatchTrapReads_nid_postfix(std::uintptr_t address, std::size_t bytes) {
#if defined(__APPLE__)
    return bytes != 0 && address + bytes > address && Watch::Get().TrapReads(address, address + bytes);
#elif defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    return bytes != 0 && address + bytes > address && ReadTraps::Get().TrapReads(address, address + bytes);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    return false;
#endif
}

void GuestWriteWatchReadTraps_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*trapped)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context) {
#if defined(__APPLE__)
    if (bytes != 0 && address + bytes > address) Watch::Get().ReadTraps(address, address + bytes, trapped, context);
#elif defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    if (bytes != 0 && address + bytes > address) ReadTraps::Get().Trapped(address, address + bytes, trapped, context);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    static_cast<void>(trapped);
    static_cast<void>(context);
#endif
}

bool GuestWriteWatchResolveReadTrapsLater_nid_postfix(std::uintptr_t address, std::size_t bytes) {
#if defined(__APPLE__)
    return bytes != 0 && address + bytes > address && Watch::Get().ResolveReadTrapsLater(address, address + bytes);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    return false;
#endif
}

void GuestWriteWatchReleaseReads_nid_postfix(std::uintptr_t address, std::size_t bytes) {
#if defined(__APPLE__)
    if (bytes != 0 && address + bytes > address) Watch::Get().ReleaseReads(address, address + bytes);
#elif defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    if (bytes != 0 && address + bytes > address) ReadTraps::Get().ReleaseReads(address, address + bytes);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
#endif
}

void GuestWriteWatchRearmReadTraps_nid_postfix() {
#if defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    ReadTraps::Get().Rearm();
#endif
}

std::uint64_t GuestWriteWatchReadTrapGeneration_nid_postfix() {
#if defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    return ReadTraps::Get().Generation();
#else
    static std::atomic<std::uint64_t> asked{1};
    return asked.fetch_add(1, std::memory_order_relaxed);
#endif
}

bool GuestWriteWatchBeginUntrappedAccess_nid_postfix(const void* pointer, std::size_t bytes) {
#if defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes == 0 || begin + bytes < begin || ReadTraps::Get().BeginUntrapped(begin, begin + bytes);
#else
    static_cast<void>(pointer);
    static_cast<void>(bytes);
    return true;
#endif
}

void GuestWriteWatchEndUntrappedAccess_nid_postfix(const void* pointer, std::size_t bytes) {
#if defined(APS5_LINUX_READ_TRAPS) || defined(APS5_WINDOWS_READ_TRAPS)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    if (bytes != 0 && begin + bytes > begin) ReadTraps::Get().EndHostWrite(begin, begin + bytes);
#else
    static_cast<void>(pointer);
    static_cast<void>(bytes);
#endif
}

void GuestWriteWatchSetWriteSink_nid_no_patch(void (*sink)(std::uintptr_t begin, std::uintptr_t end) noexcept) {
#if defined(APS5_LINUX_READ_TRAPS)
    ReadTraps::Get().SetWriteSink(sink);
#else
    static_cast<void>(sink);
#endif
}

bool GuestWriteWatchArmWrites_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
#if defined(APS5_LINUX_READ_TRAPS)
    return bytes != 0 && address + bytes > address && ReadTraps::Get().ArmWrites(address, address + bytes);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    return false;
#endif
}

bool GuestWriteWatchWritesArmed_nid_no_patch(std::uintptr_t address, std::size_t bytes) {
#if defined(APS5_LINUX_READ_TRAPS)
    return bytes != 0 && address + bytes > address && ReadTraps::Get().WritesArmed(address, address + bytes);
#else
    static_cast<void>(address);
    static_cast<void>(bytes);
    return false;
#endif
}

bool GuestWriteWatchWritesPostponed_nid_no_patch(std::uintptr_t address, std::size_t bytes, bool& used) {
#if defined(APS5_LINUX_READ_TRAPS)
    return bytes != 0 && address + bytes > address && ReadTraps::Get().WritesPostponed(address, address + bytes, used);
#else
    static_cast<void>(used);
    static_cast<void>(address);
    static_cast<void>(bytes);
    return false;
#endif
}

std::uint64_t GuestWriteWatchWriteOpens_nid_no_patch() {
#if defined(APS5_LINUX_READ_TRAPS)
    return ReadTraps::Get().WriteOpens();
#else
    return 0;
#endif
}

bool GuestWriteWatchRetryStore_nid_no_patch(std::uintptr_t address) {
#if defined(APS5_LINUX_READ_TRAPS)
    return ReadTraps::Get().RetryStore(address);
#else
    static_cast<void>(address);
    return false;
#endif
}

void GuestWriteWatchHoldWritable_nid_no_patch(const void* pointer, std::size_t bytes) {
#if defined(APS5_LINUX_READ_TRAPS)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    ReadTraps::Get().HoldWritable(begin, begin + bytes);
#else
    static_cast<void>(pointer);
    static_cast<void>(bytes);
#endif
}

void GuestWriteWatchReleaseWritable_nid_no_patch(const void* pointer, std::size_t bytes) {
#if defined(APS5_LINUX_READ_TRAPS)
    const auto begin = reinterpret_cast<std::uintptr_t>(pointer);
    ReadTraps::Get().ReleaseWritable(begin, begin + bytes);
#else
    static_cast<void>(pointer);
    static_cast<void>(bytes);
#endif
}

bool GuestWriteWatchAwaitsReadTrap_nid_postfix(std::uint64_t thread) {
#if defined(APS5_LINUX_READ_TRAPS)
    return ReadTraps::Get().Awaits(static_cast<pid_t>(thread));
#elif defined(APS5_WINDOWS_READ_TRAPS)
    return ReadTraps::Get().Awaits(static_cast<DWORD>(thread));
#else
    static_cast<void>(thread);
    return false;
#endif
}

}
