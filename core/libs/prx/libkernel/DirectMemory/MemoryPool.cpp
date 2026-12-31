#include "prx/libkernel/DirectMemory/MemoryPool.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/Time/include/TimedWait.hpp"
#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <new>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>

#include "prx/libkernel/KernelErrors.hpp"

namespace {

constexpr uint64_t kPage = static_cast<uint64_t>(PS5_PAGE_SIZE);
constexpr uint64_t kPoolBytes = static_cast<uint64_t>(DIRECT_MEMORY_SIZE);
constexpr size_t kNumPages = static_cast<size_t>(kPoolBytes / kPage);

static_assert(kPage != 0 && (kPage & (kPage - 1)) == 0, "PS5_PAGE_SIZE must be a power of two");
static_assert(sizeof(bool) == 1, "the free-page search scans the page flags as bytes");
static_assert(kPoolBytes % kPage == 0, "DIRECT_MEMORY_SIZE must be a multiple of PS5_PAGE_SIZE");

bool RoundUp(uint64_t v, uint64_t a, uint64_t& out) {
    const uint64_t r = v % a;
    if (r == 0) {
        out = v;
        return true;
    }
    if (v > UINT64_MAX - (a - r)) return false;
    out = v + (a - r);
    return true;
}

bool NormalizeAlignment(size_t alignment, uint64_t& out) {
    return RoundUp(std::max<uint64_t>(static_cast<uint64_t>(alignment), kPage), kPage, out);
}

bool NormalizeLength(size_t len, uint64_t& out) {
    uint64_t rounded;
    if (!RoundUp(static_cast<uint64_t>(len), kPage, rounded) || rounded > kPoolBytes) return false;
    out = rounded;
    return true;
}

bool PageSpan(uint64_t start, size_t len, uint64_t& lo, uint64_t& hi) {
    if (len == 0 || start >= kPoolBytes || len > kPoolBytes - start) return false;
    lo = start & ~(kPage - 1);
    hi = (start + len + kPage - 1) & ~(kPage - 1);
    return true;
}

struct WaitStateLock {
    std::mutex& mutex;
#ifndef _WIN32
    std::optional<TimedWait::DeliveryDeferral> deferral{};
#endif

    void adopt() {
#ifndef _WIN32
        deferral.emplace();
#endif
    }

    void lock() {
#ifdef _WIN32
        mutex.lock();
#else
        for (;;) {
            deferral.emplace();
            if (mutex.try_lock()) return;
            deferral.reset();
            TimedWait::DeliverDeferred();
            std::this_thread::sleep_for(std::chrono::microseconds(50));
        }
#endif
    }

    void unlock() {
        mutex.unlock();
#ifndef _WIN32
        deferral.reset();
        TimedWait::DeliverDeferred();
#endif
    }
};

struct PhysicalMemoryPool {
    static PhysicalMemoryPool& Instance() {
        static auto* inst = new PhysicalMemoryPool;
        return *inst;
    }

    int Alloc(int64_t searchStart, int64_t searchEnd, size_t len, size_t alignment, int memoryType, int64_t* physOut) {
        if (!physOut) return SCE_KERNEL_ERROR_EFAULT;
        if (len == 0) return SCE_KERNEL_ERROR_EINVAL;

        uint64_t align, alignedLen;
        if (!NormalizeAlignment(alignment, align) || !NormalizeLength(len, alignedLen)) return SCE_KERNEL_ERROR_EAGAIN;

        const uint64_t start = static_cast<uint64_t>(searchStart);
        const uint64_t end = std::min<uint64_t>(static_cast<uint64_t>(searchEnd), kPoolBytes);
        uint64_t cur;
        if (start >= end || !RoundUp(start, align, cur)) return SCE_KERNEL_ERROR_EAGAIN;

        std::lock_guard<std::mutex> lock(_mutex);
        const size_t pageCount = static_cast<size_t>(alignedLen / kPage);

        while (cur <= end && alignedLen <= end - cur) {
            size_t lastUsed;
            if (_lastUsedPage(static_cast<size_t>(cur / kPage), pageCount, lastUsed)) {
                if (!RoundUp(static_cast<uint64_t>(_nextFreePage(lastUsed + 1, static_cast<size_t>(end / kPage))) * kPage, align, cur)) break;
                continue;
            }
            uint64_t claimEnd;
            if (DirectMemoryReleaseClaimed(cur, cur + alignedLen, &claimEnd)) {
                if (!RoundUp(claimEnd, align, cur)) break;
                continue;
            }
            _commit(cur, alignedLen, memoryType);
            *physOut = static_cast<int64_t>(cur);
            return 0;
        }
        return SCE_KERNEL_ERROR_EAGAIN;
    }

    bool Free(uint64_t start, size_t len) { return _release(start, len, false); }

    bool CheckedFree(uint64_t start, size_t len) { return _release(start, len, true); }

    DirectMemoryReleaseClaim TryClaimRelease(uint64_t start, size_t len, bool requireAllocated) {
        uint64_t lo, hi;
        if (!PageSpan(start, len, lo, hi)) return DirectMemoryReleaseClaim::Refused;
        std::lock_guard<std::mutex> lock(_mutex);
        if (requireAllocated && (!_allUsed(static_cast<size_t>(lo / kPage), static_cast<size_t>((hi - lo) / kPage)) || _claimed(lo, hi))) return DirectMemoryReleaseClaim::Refused;
        if (!_claimed(lo, hi) && DirectMemoryTryAddReleaseClaim(lo, hi)) return DirectMemoryReleaseClaim::Claimed;
        return DirectMemoryReleaseClaim::Busy;
    }

    DirectMemoryReleaseClaim AwaitReleaseClaim(uint64_t start, size_t len, bool requireAllocated) {
        uint64_t lo, hi;
        if (!PageSpan(start, len, lo, hi)) return DirectMemoryReleaseClaim::Refused;
        {
            std::unique_lock<std::mutex> normalLock(_mutex);
            if (requireAllocated && (!_allUsed(static_cast<size_t>(lo / kPage), static_cast<size_t>((hi - lo) / kPage)) || _claimed(lo, hi))) return DirectMemoryReleaseClaim::Refused;
            if (!_claimed(lo, hi) && !DirectMemoryMapHeld(lo, hi)) return DirectMemoryReleaseClaim::Busy;
            WaitStateLock stateLock{_mutex};
            stateLock.adopt();
            std::unique_lock<WaitStateLock> lock(stateLock, std::adopt_lock);
            normalLock.release();
            ++_releaseWaiters;
            bool active = true;
            ReleaseWaiterExit exitContext{this, &active};
            TimedWait::ThreadExitCleanup exitCleanup;
            exitCleanup.Register(ReleaseClaimWaiterOnThreadExit, &exitContext);
            _claimFinished.Wait(lock);
            exitCleanup.Unregister();
            if (active) {
                active = false;
                --_releaseWaiters;
            }
        }
        if (requireAllocated) {
            std::lock_guard<std::mutex> normalLock(_mutex);
            if (!_allUsed(static_cast<size_t>(lo / kPage), static_cast<size_t>((hi - lo) / kPage)) || _claimed(lo, hi)) return DirectMemoryReleaseClaim::Refused;
        }
        return DirectMemoryReleaseClaim::Busy;
    }

    size_t ReleaseWaiters() {
        std::lock_guard<std::mutex> lock(_mutex);
        return _releaseWaiters;
    }

    void _notifyClaimFinishedLocked() noexcept {
#ifndef _WIN32
        TimedWait::DeliveryDeferral deferral;
#endif
        _claimFinished.NotifyAll();
    }

    void WakeReleaseClaims() {
#ifndef _WIN32
        struct DeliverAfterUnlock {
            ~DeliverAfterUnlock() { TimedWait::DeliverDeferred(); }
        } deliverAfterUnlock;
#endif
        std::lock_guard<std::mutex> lock(_mutex);
        _notifyClaimFinishedLocked();
    }

    void FinishRelease(uint64_t start, size_t len) {
        uint64_t lo, hi;
        if (!PageSpan(start, len, lo, hi)) return;
#ifndef _WIN32
        struct DeliverAfterUnlock {
            ~DeliverAfterUnlock() { TimedWait::DeliverDeferred(); }
        } deliverAfterUnlock;
#endif
        std::lock_guard<std::mutex> lock(_mutex);
        try {
            (void)_releaseLocked(lo, hi, false);
        } catch (...) {
            DirectMemoryRemoveReleaseClaim(lo);
            _notifyClaimFinishedLocked();
            throw;
        }
        DirectMemoryRemoveReleaseClaim(lo);
        _notifyClaimFinishedLocked();
    }

    void AbandonRelease(uint64_t start, size_t len) noexcept {
        uint64_t lo, hi;
        if (!PageSpan(start, len, lo, hi)) return;
#ifndef _WIN32
        struct DeliverAfterUnlock {
            ~DeliverAfterUnlock() { TimedWait::DeliverDeferred(); }
        } deliverAfterUnlock;
#endif
        std::lock_guard<std::mutex> lock(_mutex);
        DirectMemoryRemoveReleaseClaim(lo);
        _notifyClaimFinishedLocked();
    }

    std::unique_lock<std::mutex> Lock() { return std::unique_lock<std::mutex>(_mutex); }

    void RequireLocked(const std::unique_lock<std::mutex>& lock) const {
        if (lock.mutex() != &_mutex || !lock.owns_lock()) throw std::logic_error("DirectMemory pool: the caller does not hold the pool lock");
    }

    bool FindTypeRun(uint64_t offset, uint64_t low, uint64_t high, int64_t* start, int64_t* end, int* memoryType) {
        std::lock_guard<std::mutex> lock(_mutex);
        BlockMap::const_iterator next = _blocks.upper_bound(offset);
        if (next == _blocks.begin() || std::prev(next)->second.end <= offset) return false;
        BlockMap::const_iterator first = std::prev(next);
        uint64_t runEnd = first->second.end;
        for (; next != _blocks.end() && runEnd < high && next->first == runEnd && next->second.type == first->second.type; ++next) runEnd = next->second.end;
        while (first != _blocks.begin() && first->first > low && std::prev(first)->second.end == first->first && std::prev(first)->second.type == first->second.type) --first;
        *start = static_cast<int64_t>(first->first);
        *end = static_cast<int64_t>(runEnd);
        *memoryType = first->second.type;
        return true;
    }

    bool Find(uint64_t offset, bool findNext, int64_t* start, int64_t* end, int* memoryType) {
        if (!start || !end || !memoryType || offset >= kPoolBytes) return false;
        std::lock_guard<std::mutex> lock(_mutex);
        BlockMap::const_iterator it = _blocks.upper_bound(offset);
        if (it != _blocks.begin() && std::prev(it)->second.end > offset) --it;
        else if (!findNext || it == _blocks.end()) return false;

        *start = static_cast<int64_t>(it->first);
        *end = static_cast<int64_t>(it->second.end);
        *memoryType = it->second.type;
        return true;
    }

    bool Retype(uint64_t start, size_t len, int memoryType, DirectMemoryBlocks* spares = nullptr) {
        std::lock_guard<std::mutex> lock(_mutex);
        return _retypeLocked(start, len, memoryType, spares);
    }

    bool RetypeLocked(const std::unique_lock<std::mutex>& lock, uint64_t start, size_t len, int memoryType, DirectMemoryBlocks* spares = nullptr) {
        RequireLocked(lock);
        return _retypeLocked(start, len, memoryType, spares);
    }

    int LargestFree(int64_t searchStart, int64_t searchEnd, size_t alignment, int64_t* startOut, size_t* sizeOut) {
        if ((alignment & (alignment - 1)) != 0) return SCE_KERNEL_ERROR_EINVAL;
        const uint64_t alignMask = std::max<uint64_t>(alignment, kPage) - 1;
        uint64_t cur = searchStart > 0 ? std::min<uint64_t>(static_cast<uint64_t>(searchStart) & ~(kPage - 1), kPoolBytes) : 0;
        const uint64_t limit = searchEnd > 0 ? std::min<uint64_t>((static_cast<uint64_t>(searchEnd) + kPage - 1) & ~(kPage - 1), kPoolBytes) : 0;

        std::lock_guard<std::mutex> lock(_mutex);
        uint64_t bestStart = 0;
        uint64_t bestSize = 0;

        while (cur < limit) {
            if (_used[cur / kPage]) {
                cur += kPage;
                continue;
            }
            uint64_t runEnd = cur;
            while (runEnd < limit && !_used[runEnd / kPage]) runEnd += kPage;

            const int64_t low = std::max(static_cast<int64_t>(cur), searchStart);
            const int64_t high = std::min(static_cast<int64_t>(runEnd), searchEnd);
            const int64_t alignedStart = static_cast<int64_t>((static_cast<uint64_t>(low) + alignMask) & ~alignMask);
            const uint64_t size = static_cast<uint64_t>(high) - static_cast<uint64_t>(alignedStart);
            if (low < high && alignedStart < high && size > bestSize) {
                bestStart = static_cast<uint64_t>(alignedStart);
                bestSize = size;
            }
            cur = runEnd;
        }

        if (bestSize == 0) return SCE_KERNEL_ERROR_ENOMEM;
        *startOut = static_cast<int64_t>(bestStart);
        *sizeOut = static_cast<size_t>(bestSize);
        return 0;
    }

    size_t FreeRun(uint64_t offset, uint64_t limit) {
        const uint64_t lim = std::min<uint64_t>(limit, kPoolBytes);
        if (offset >= lim) return 0;

        std::lock_guard<std::mutex> lock(_mutex);
        uint64_t cur = offset & ~(kPage - 1);
        size_t run = 0;
        while (cur <= lim && kPage <= lim - cur && !_used[cur / kPage]) {
            cur += kPage;
            run += static_cast<size_t>(kPage);
        }
        return run;
    }

private:
    using Block = DirectMemoryBlock;
    using BlockMap = DirectMemoryBlocks;

    bool _lastUsedPage(size_t first, size_t count, size_t& out) const {
        for (size_t i = count; i-- > 0;) {
            if (_used[first + i]) {
                out = first + i;
                return true;
            }
        }
        return false;
    }

    size_t _nextFreePage(size_t first, size_t limit) const {
        const void* hit = std::memchr(_used + first, 0, limit - first);
        return hit != nullptr ? static_cast<size_t>(static_cast<const bool*>(hit) - _used) : limit;
    }

    bool _allUsed(size_t first, size_t count) const {
        for (size_t i = 0; i < count; ++i) {
            if (!_used[first + i]) return false;
        }
        return true;
    }

    void _mark(size_t first, size_t count, bool used) {
        for (size_t i = 0; i < count; ++i) _used[first + i] = used;
    }

    void _commit(uint64_t start, uint64_t len, int type) {
        std::pair<BlockMap::iterator, bool> ins = _blocks.emplace(start, Block{start + len, type});
        if (!ins.second) throw std::logic_error("DirectMemory pool: block map and page flags disagree");

        try {
            CreateDirectMemoryBacking(static_cast<int64_t>(start), static_cast<size_t>(len));
        } catch (...) {
            _blocks.erase(ins.first);
            throw;
        }

        _mark(static_cast<size_t>(start / kPage), static_cast<size_t>(len / kPage), true);
    }

    static bool _claimed(uint64_t lo, uint64_t hi) { return DirectMemoryReleaseClaimed(lo, hi, nullptr); }

    struct ReleaseWaiterExit {
        PhysicalMemoryPool* pool;
        bool* active;
    };

    static void ReleaseClaimWaiterOnThreadExit(void* raw) {
        auto* context = static_cast<ReleaseWaiterExit*>(raw);
        if (!*context->active) return;
        *context->active = false;
        TimedWait::ReleaseAbandonedWaits();
        std::lock_guard<std::mutex> lock(context->pool->_mutex);
        --context->pool->_releaseWaiters;
    }

    bool _retypeLocked(uint64_t start, size_t len, int memoryType, DirectMemoryBlocks* spares) {
        uint64_t lo, hi;
        if (!PageSpan(start, len, lo, hi)) return false;

        BlockMap::iterator first = _blocks.upper_bound(lo);
        if (first != _blocks.begin() && std::prev(first)->second.end > lo) --first;
        if (std::all_of(first, _blocks.lower_bound(hi), [&](const auto& block) { return block.second.type == memoryType; })) return true;

        const bool splitLo = _splitAt(lo, spares);
        try {
            _splitAt(hi, spares);
        } catch (...) {
            if (splitLo) _unsplitAt(lo);
            throw;
        }
        for (BlockMap::iterator it = _blocks.lower_bound(lo); it != _blocks.end() && it->first < hi; ++it) {
            it->second.type = memoryType;
        }
        return true;
    }

    bool _release(uint64_t start, size_t len, bool requireAllocated) {
        uint64_t lo, hi;
        if (!PageSpan(start, len, lo, hi)) return false;
        std::lock_guard<std::mutex> lock(_mutex);
        return _releaseLocked(lo, hi, requireAllocated);
    }

    bool _releaseLocked(uint64_t lo, uint64_t hi, bool requireAllocated) {
        const size_t first = static_cast<size_t>(lo / kPage);
        const size_t count = static_cast<size_t>((hi - lo) / kPage);
        if (requireAllocated && !_allUsed(first, count)) return false;

        const bool splitLo = _splitAt(lo);
        bool splitHi = false;
        try {
            splitHi = _splitAt(hi);
            for (size_t page = first; page < first + count;) {
                if (!_used[page]) {
                    ++page;
                    continue;
                }
                const size_t runStart = page;
                while (page < first + count && _used[page]) ++page;
                ForgetDirectMemory(static_cast<int64_t>(runStart * kPage), static_cast<size_t>((page - runStart) * kPage));
            }
        } catch (...) {
            if (splitHi) _unsplitAt(hi);
            if (splitLo) _unsplitAt(lo);
            throw;
        }

        _blocks.erase(_blocks.lower_bound(lo), _blocks.lower_bound(hi));
        _mark(first, count, false);
        return true;
    }

    bool _splitAt(uint64_t at, BlockMap* spares = nullptr) {
        BlockMap::iterator it = _blocks.upper_bound(at);
        if (it == _blocks.begin()) return false;
        --it;
        if (it->first == at || it->second.end <= at) return false;

        const Block tail = {it->second.end, it->second.type};
        if (spares == nullptr) {
            _blocks.emplace(at, tail);
        } else {
            auto spare = spares->extract(spares->begin());
            spare.key() = at;
            spare.mapped() = tail;
            _blocks.insert(std::move(spare));
        }
        it->second.end = at;
        return true;
    }

    void _unsplitAt(uint64_t at) noexcept {
        BlockMap::iterator right = _blocks.find(at);
        BlockMap::iterator left = std::prev(right);
        left->second.end = right->second.end;
        _blocks.erase(right);
    }

    std::mutex _mutex;
    TimedWait::Condition _claimFinished;
    size_t _releaseWaiters = 0;
    bool _used[kNumPages] = {};
    BlockMap _blocks;
};

}

int DirectMemoryAlloc(int64_t searchStart, int64_t searchEnd, size_t len, size_t alignment, int memoryType, int64_t* physOut) {
    try {
        return PhysicalMemoryPool::Instance().Alloc(searchStart, searchEnd, len, alignment, memoryType, physOut);
    } catch (const std::bad_alloc&) {
        return SCE_KERNEL_ERROR_ENOMEM;
    }
}

void DirectMemoryFree(int64_t start, size_t len) {
    (void)PhysicalMemoryPool::Instance().Free(static_cast<uint64_t>(start), len);
}

bool DirectMemoryCheckedFree(int64_t start, size_t len) {
    return PhysicalMemoryPool::Instance().CheckedFree(static_cast<uint64_t>(start), len);
}

DirectMemoryReleaseClaim DirectMemoryTryClaimRelease(int64_t start, size_t len, bool requireAllocated) {
    return PhysicalMemoryPool::Instance().TryClaimRelease(static_cast<uint64_t>(start), len, requireAllocated);
}

DirectMemoryReleaseClaim DirectMemoryAwaitReleaseClaim(int64_t start, size_t len, bool requireAllocated) {
    return PhysicalMemoryPool::Instance().AwaitReleaseClaim(static_cast<uint64_t>(start), len, requireAllocated);
}

size_t DirectMemoryReleaseWaitersForTest() {
    return PhysicalMemoryPool::Instance().ReleaseWaiters();
}

bool DirectMemoryClaimRelease(int64_t start, size_t len, bool requireAllocated) {
    for (;;) {
        const auto claim = DirectMemoryTryClaimRelease(start, len, requireAllocated);
        if (claim != DirectMemoryReleaseClaim::Busy) return claim == DirectMemoryReleaseClaim::Claimed;
        if (DirectMemoryAwaitReleaseClaim(start, len, requireAllocated) == DirectMemoryReleaseClaim::Refused) return false;
    }
}

void DirectMemoryFinishRelease(int64_t start, size_t len) {
    PhysicalMemoryPool::Instance().FinishRelease(static_cast<uint64_t>(start), len);
}

void DirectMemoryAbandonRelease(int64_t start, size_t len) noexcept {
    PhysicalMemoryPool::Instance().AbandonRelease(static_cast<uint64_t>(start), len);
}

void DirectMemoryWakeReleaseClaims() {
    PhysicalMemoryPool::Instance().WakeReleaseClaims();
}

bool DirectMemoryFind(int64_t offset, bool findNext, int64_t* start, int64_t* end, int* memoryType) {
    return PhysicalMemoryPool::Instance().Find(static_cast<uint64_t>(offset), findNext, start, end, memoryType);
}

bool DirectMemoryFindTypeRun(uint64_t offset, uint64_t low, uint64_t high, int64_t* start, int64_t* end, int* memoryType) {
    return PhysicalMemoryPool::Instance().FindTypeRun(offset, low, high, start, end, memoryType);
}

void DirectMemoryRetype(int64_t start, size_t len, int memoryType) {
    (void)PhysicalMemoryPool::Instance().Retype(static_cast<uint64_t>(start), len, memoryType);
}

DirectMemoryBlocks DirectMemoryRetypeSpares() {
    return {{0, {}}, {1, {}}};
}

void DirectMemoryRetypeWithSpares(int64_t start, size_t len, int memoryType, DirectMemoryBlocks& spares) {
    (void)PhysicalMemoryPool::Instance().Retype(static_cast<uint64_t>(start), len, memoryType, &spares);
}

std::unique_lock<std::mutex> DirectMemoryPoolLock() {
    return PhysicalMemoryPool::Instance().Lock();
}

void DirectMemoryRetypeLocked(const std::unique_lock<std::mutex>& pool, int64_t start, size_t len, int memoryType) {
    (void)PhysicalMemoryPool::Instance().RetypeLocked(pool, static_cast<uint64_t>(start), len, memoryType);
}

int DirectMemoryLargestFree(int64_t searchStart, int64_t searchEnd, size_t alignment, int64_t* startOut, size_t* sizeOut) {
    return PhysicalMemoryPool::Instance().LargestFree(searchStart, searchEnd, alignment, startOut, sizeOut);
}

size_t DirectMemoryFreeRun(uint64_t offset, uint64_t limit) {
    return PhysicalMemoryPool::Instance().FreeRun(offset, limit);
}
