#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Pthread/include/Cancel.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libSceUlt/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cerrno>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <iterator>
#include <limits>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "SceUltTypes.hpp"
#include "prx/libSceUlt/src/ReaderWriterLock.hpp"

namespace {

template <typename V>
class FlatPtrMap {
public:
    struct Slot {
        void* first = nullptr;
        V second{};
    };

    class Iterator {
    public:
        Iterator(Slot* slots, const std::size_t* pos) : slots_(slots), pos_(pos) {}
        Slot& operator*() const { return slots_[*pos_]; }
        Slot* operator->() const { return &slots_[*pos_]; }
        Iterator& operator++() {
            ++pos_;
            return *this;
        }
        bool operator==(const Iterator& other) const { return pos_ == other.pos_; }
        bool operator!=(const Iterator& other) const { return pos_ != other.pos_; }

    private:
        friend class FlatPtrMap;
        Slot* slots_;
        const std::size_t* pos_;
    };

    class ConstIterator {
    public:
        ConstIterator(const Slot* slots, const std::size_t* pos) : slots_(slots), pos_(pos) {}
        const Slot& operator*() const { return slots_[*pos_]; }
        const Slot* operator->() const { return &slots_[*pos_]; }
        ConstIterator& operator++() {
            ++pos_;
            return *this;
        }
        bool operator==(const ConstIterator& other) const { return pos_ == other.pos_; }
        bool operator!=(const ConstIterator& other) const { return pos_ != other.pos_; }

    private:
        const Slot* slots_;
        const std::size_t* pos_;
    };

    Iterator begin() { return Iterator(slots_.data(), activeSlots_.data()); }
    Iterator end() { return Iterator(slots_.data(), activeSlots_.data() + activeSlots_.size()); }
    ConstIterator begin() const { return ConstIterator(slots_.data(), activeSlots_.data()); }
    ConstIterator end() const { return ConstIterator(slots_.data(), activeSlots_.data() + activeSlots_.size()); }

    bool empty() const { return activeSlots_.empty(); }
    std::size_t size() const { return activeSlots_.size(); }

    Iterator find(void* key) {
        if (key == nullptr || activeSlots_.empty()) return end();
        const std::size_t idx = findSlot(key);
        return idx < slots_.size() ? Iterator(slots_.data(), activeSlots_.data() + slotToActive_[idx]) : end();
    }

    ConstIterator find(void* key) const {
        if (key == nullptr || activeSlots_.empty()) return end();
        const std::size_t idx = findSlot(key);
        return idx < slots_.size() ? ConstIterator(slots_.data(), activeSlots_.data() + slotToActive_[idx]) : end();
    }

    bool contains(void* key) const {
        return key != nullptr && !activeSlots_.empty() && findSlot(key) < slots_.size();
    }

    template <typename... Args>
    void emplace(void* key, Args&&... args) {
        ensureCapacity();
        const std::size_t mask = slots_.size() - 1;
        std::size_t idx = hashPtr(key) & mask;
        while (slots_[idx].first != nullptr) {
            if (slots_[idx].first == key) return;
            idx = (idx + 1) & mask;
        }
        slots_[idx].first = key;
        slots_[idx].second = V(std::forward<Args>(args)...);
        slotToActive_[idx] = activeSlots_.size();
        activeSlots_.push_back(idx);
    }

    V& operator[](void* key) {
        ensureCapacity();
        const std::size_t mask = slots_.size() - 1;
        std::size_t idx = hashPtr(key) & mask;
        while (slots_[idx].first != nullptr) {
            if (slots_[idx].first == key) return slots_[idx].second;
            idx = (idx + 1) & mask;
        }
        slots_[idx].first = key;
        slots_[idx].second = V{};
        slotToActive_[idx] = activeSlots_.size();
        activeSlots_.push_back(idx);
        return slots_[idx].second;
    }

    void erase(void* key) {
        if (key == nullptr || activeSlots_.empty()) return;
        const std::size_t idx = findSlot(key);
        if (idx < slots_.size()) eraseAt(idx);
    }

    void erase(Iterator it) {
        if (it == end()) return;
        eraseAt(*it.pos_);
    }

    void clear() {
        for (const std::size_t idx : activeSlots_) {
            slots_[idx].first = nullptr;
            slots_[idx].second = V{};
        }
        activeSlots_.clear();
    }

private:
    static std::size_t hashPtr(void* key) {
        std::uint64_t x = reinterpret_cast<std::uintptr_t>(key);
        x ^= x >> 33;
        x *= 0xff51afd7ed558ccduLL;
        x ^= x >> 33;
        return static_cast<std::size_t>(x);
    }

    std::size_t findSlot(void* key) const {
        const std::size_t mask = slots_.size() - 1;
        std::size_t idx = hashPtr(key) & mask;
        while (slots_[idx].first != nullptr) {
            if (slots_[idx].first == key) return idx;
            idx = (idx + 1) & mask;
        }
        return slots_.size();
    }

    void ensureCapacity() {
        if ((activeSlots_.size() + 1) * 10 >= slots_.size() * 6) {
            rehash(slots_.empty() ? 16 : slots_.size() * 2);
        }
    }

    void eraseAt(std::size_t hole) {
        const std::size_t deadAct = slotToActive_[hole];
        const std::size_t lastSlot = activeSlots_.back();
        activeSlots_[deadAct] = lastSlot;
        slotToActive_[lastSlot] = deadAct;
        activeSlots_.pop_back();
        const std::size_t mask = slots_.size() - 1;
        std::size_t cur = (hole + 1) & mask;
        while (slots_[cur].first != nullptr) {
            const std::size_t home = hashPtr(slots_[cur].first) & mask;
            if (((cur - home) & mask) >= ((cur - hole) & mask)) {
                slots_[hole] = std::move(slots_[cur]);
                const std::size_t movedAct = slotToActive_[cur];
                activeSlots_[movedAct] = hole;
                slotToActive_[hole] = movedAct;
                hole = cur;
            }
            cur = (cur + 1) & mask;
        }
        slots_[hole].first = nullptr;
        slots_[hole].second = V{};
    }

    void rehash(std::size_t capacity) {
        std::vector<Slot> grown(capacity);
        std::vector<std::size_t> grownToActive(capacity, 0);
        std::vector<std::size_t> grownActive;
        grownActive.reserve(activeSlots_.size());
        const std::size_t mask = capacity - 1;
        for (const std::size_t oldSlot : activeSlots_) {
            auto& slot = slots_[oldSlot];
            std::size_t idx = hashPtr(slot.first) & mask;
            while (grown[idx].first != nullptr) {
                idx = (idx + 1) & mask;
            }
            grown[idx] = std::move(slot);
            grownToActive[idx] = grownActive.size();
            grownActive.push_back(idx);
        }
        slots_ = std::move(grown);
        slotToActive_ = std::move(grownToActive);
        activeSlots_ = std::move(grownActive);
    }

    std::vector<Slot> slots_;
    std::vector<std::size_t> slotToActive_;
    std::vector<std::size_t> activeSlots_;
};

constexpr std::size_t SyncShardCount = 32;

template <typename State>
struct alignas(64) SyncShard {
    std::mutex mutex;
    FlatPtrMap<std::shared_ptr<State>> entries;
};

template <typename State>
using SyncShardTable = std::array<SyncShard<State>, SyncShardCount>;

std::size_t SyncShardIndex(const void* key) {
    return (reinterpret_cast<std::uintptr_t>(key) >> 6) & (SyncShardCount - 1);
}

template <typename State>
int LookupSyncState(SyncShardTable<State>& table, void* key, std::shared_ptr<State>* out) {
    if (key == nullptr) return ULT_ERROR_NULL;
    auto& shard = table[SyncShardIndex(key)];
    std::lock_guard<std::mutex> lock(shard.mutex);
    const auto it = shard.entries.find(key);
    if (it == shard.entries.end()) return ULT_ERROR_STATE;
    *out = it->second;
    return ULT_OK;
}

std::shared_mutex gFinalizeMutex;
std::mutex gMutex;
SyncShardTable<UltMutexState> gMutexShards;
SyncShardTable<UltConditionState> gConditionShards;
SyncShardTable<UltSemaphoreState> gSemaphoreShards;
FlatPtrMap<UltResourcePoolState> gResourcePools;
FlatPtrMap<std::shared_ptr<UltQueueDataPoolState>> gQueueDataPools;
SyncShardTable<UltQueueState> gQueueShards;
FlatPtrMap<UltRuntimeState> gRuntimes;
FlatPtrMap<std::shared_ptr<UltUlthreadState>> gUlthreads;

int validateCommonOptParam(const void* optParam) {
    if (optParam == nullptr) return ULT_OK;
    if ((reinterpret_cast<std::uintptr_t>(optParam) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    UltCommonOptParam value;
    if (!GuestCopyIn_nid_no_patch(&value, optParam, sizeof(value))) return ULT_ERROR_NULL;
    if (!std::equal(UltOptParamHeader.begin(), UltOptParamHeader.end(), value.header)) return ULT_ERROR_INVALID;
    if (std::any_of(std::begin(value.reserved), std::end(value.reserved), [](std::uint8_t byte) { return byte != 0; })) return ULT_ERROR_INVALID;
    return ULT_OK;
}

int semaphoreGetState(void* semaphore, std::shared_ptr<UltSemaphoreState>* out) {
    return LookupSyncState(gSemaphoreShards, semaphore, out);
}

int semaphoreRequest(void* semaphore, std::int32_t numResource, std::shared_ptr<UltSemaphoreState>* out) {
    if (semaphore == nullptr) return ULT_ERROR_NULL;
    if ((reinterpret_cast<std::uintptr_t>(semaphore) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    if (numResource <= 0) return ULT_ERROR_RANGE;
    return semaphoreGetState(semaphore, out);
}

int queueGetState(void* queue, std::shared_ptr<UltQueueState>* out) {
    return LookupSyncState(gQueueShards, queue, out);
}

int QueueTransfer(void* queue, void* data, const void* source, bool push, bool blocking) {
    std::shared_ptr<UltQueueState> state;
    if (int result = queueGetState(queue, &state); result != ULT_OK) return result;
    if ((push ? source : data) == nullptr) return ULT_ERROR_NULL;
    auto& pool = *state->_pool;
    std::unique_lock lock(pool._mutex);
    if (!state->_alive) return ULT_ERROR_STATE;
    const auto ready = [&] { return !state->_alive || (push ? pool._free : state->_head) != UINT32_MAX; };
    if (!ready()) {
        if (!blocking) return ULT_ERROR_AGAIN;
        auto& waiters = push ? state->_waitingPushers : state->_waitingPoppers;
        auto& records = push ? state->_pusherRecords : state->_popperRecords;
        UltWaitRecord record;
        const bool tracked = CurrentWaitRecord(record, push ? 2 : 1);
        if (tracked) records.push_back(record);
        ++waiters;
        if (push) ++pool._waitingPushers;
        try {
            (push ? pool._spaceAvailable : state->_dataAvailable).wait(lock, ready);
        } catch (...) {
            --waiters;
            if (push) --pool._waitingPushers;
            if (tracked) RemoveWaitRecord(records, record);
            throw;
        }
        --waiters;
        if (push) --pool._waitingPushers;
        if (tracked) RemoveWaitRecord(records, record);
        if (!state->_alive) return ULT_ERROR_STATE;
    }
    const auto slot = push ? pool._free : state->_head;
    auto& available = push ? pool._spaceAvailable : state->_dataAvailable;
    const int savedErrno = errno;
    bool copied;
    try {
        copied = push ? GuestCopyIn_nid_no_patch(pool._data.data() + slot * pool._dataSize, source, state->_dataSize)
                      : GuestCopyOut_nid_no_patch(data, pool._data.data() + slot * pool._dataSize, state->_dataSize);
    } catch (...) {
        errno = savedErrno;
        lock.unlock();
        available.notify_one();
        throw;
    }
    errno = savedErrno;
    if (!copied) {
        lock.unlock();
        available.notify_one();
        return ULT_ERROR_NULL;
    }
    if (push) {
        pool._free = pool._next[slot];
        pool._next[slot] = UINT32_MAX;
        if (state->_tail == UINT32_MAX) state->_head = slot;
        else pool._next[state->_tail] = slot;
        state->_tail = slot;
        ++state->_queuedItems;
    } else {
        state->_head = pool._next[slot];
        if (state->_head == UINT32_MAX) state->_tail = UINT32_MAX;
        pool._next[slot] = pool._free;
        pool._free = slot;
        --state->_queuedItems;
    }
    const bool wake = push ? (state->_waitingPoppers != 0) : (pool._waitingPushers != 0);
    lock.unlock();
    if (wake) {
        if (push) state->_dataAvailable.notify_one();
        else pool._spaceAvailable.notify_one();
    }
    return ULT_OK;
}

void ReleaseQueue(UltQueueState& state) {
    auto& pool = *state._pool;
    if (state._tail != UINT32_MAX) {
        pool._next[state._tail] = pool._free;
        pool._free = state._head;
    }
    state._head = state._tail = UINT32_MAX;
    state._queuedItems = 0;
    state._alive = false;
    --pool._queues;
}

thread_local UltUlthreadState* gCurrentUlthread = nullptr;

void* APS5_VABI ulthreadRunner(void* arg) {
    auto* state = static_cast<UltUlthreadState*>(arg);
    gCurrentUlthread = state;
    const auto result = state->_entry(state->_arg);
    state->_exited.store(true, std::memory_order_release);
    return reinterpret_cast<void*>(static_cast<std::intptr_t>(result));
}

void APS5_VABI releaseUlthreadJoin(void* argument) {
    auto& state = *static_cast<std::shared_ptr<UltUlthreadState>*>(argument);
    if (!state) return;
    {
        std::lock_guard lock(gMutex);
        state->_joining = false;
    }
    state.reset();
}

int joinUlthread(void* ulthread, std::int32_t* status, bool blocking) {
    if (ulthread == nullptr) return ULT_ERROR_NULL;
    std::shared_ptr<UltUlthreadState> state;
    {
        std::lock_guard lock(gMutex);
        const auto it = gUlthreads.find(ulthread);
        if (it == gUlthreads.end()) return ULT_ERROR_STATE;
        state = it->second;
        if (!blocking && !state->_exited.load(std::memory_order_acquire)) return ULT_ERROR_AGAIN;
        if (state->_joining || state.get() == gCurrentUlthread) return ULT_ERROR_STATE;
        state->_joining = true;
    }
    CleanupHandler cleanup{};
    bool cleanupRegistered = false;
    void* result = nullptr;
    int joined;
    try {
        __pthread_cleanup_push_imp_nid_postfix(releaseUlthreadJoin, &state, &cleanup);
        cleanupRegistered = true;
        joined = scePthreadJoin(state->_thread, &result);
    } catch (...) {
        if (state) {
            if (cleanupRegistered) __pthread_cleanup_pop_imp_nid_postfix(1);
            else releaseUlthreadJoin(&state);
        }
        throw;
    }
    __pthread_cleanup_pop_imp_nid_postfix(0);
    if (joined != 0) {
        releaseUlthreadJoin(&state);
        return ULT_ERROR_STATE;
    }
    {
        std::lock_guard lock(gMutex);
        const auto it = gUlthreads.find(ulthread);
        if (it != gUlthreads.end() && it->second == state) gUlthreads.erase(it);
    }
    if (status == nullptr) return ULT_OK;
    const auto exitStatus = static_cast<std::int32_t>(reinterpret_cast<std::intptr_t>(result));
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(status, &exitStatus, sizeof(exitStatus));
    errno = savedErrno;
    return copied ? ULT_OK : ULT_ERROR_NULL;
}

}

UltThreadIdentity UltCurrentThreadIdentity_nid_no_patch() {
    if (gCurrentUlthread != nullptr) return {};
    const auto self = scePthreadSelf();
    std::uintptr_t thread;
    std::memcpy(&thread, self, sizeof(thread));
    return {reinterpret_cast<void*>(thread), 1};
}

UltThreadIdentity UltCurrentOwnerIdentity_nid_no_patch() {
    if (gCurrentUlthread == nullptr) return UltCurrentThreadIdentity_nid_no_patch();
    void* name = nullptr;
    std::memcpy(&name, gCurrentUlthread->_name, sizeof(name));
    return {name, 2};
}

bool CurrentWaitRecord(UltWaitRecord& record, std::int32_t waitValue) {
    const UltThreadIdentity identity = UltCurrentThreadIdentity_nid_no_patch();
    if (identity.thread == nullptr) return false;
    record = {identity.thread, identity.type, waitValue};
    return true;
}

void RemoveWaitRecord(std::vector<UltWaitRecord>& records, const UltWaitRecord& record) {
    const auto found = std::find_if(records.begin(), records.end(), [&](const auto& entry) {
        return entry.thread == record.thread && entry.type == record.type;
    });
    if (found != records.end()) records.erase(found);
}

int ValidateWaitRecords(const UltWaitingThreadInfo* records, std::uint32_t capacity) {
    for (std::uint32_t index = 0; index < capacity; ++index) {
        std::uint64_t size = 0;
        if (!GuestCopyIn_nid_no_patch(&size, &records[index].size, sizeof(size))) return ULT_ERROR_NULL;
        if (size != sizeof(UltWaitingThreadInfo)) return ULT_ERROR_INVALID;
    }
    return ULT_OK;
}

int WriteWaitRecords(const std::vector<UltWaitRecord>& records, UltWaitingThreadInfo* destination, std::uint32_t capacity) {
    const std::size_t count = std::min<std::size_t>(capacity, records.size());
    if (count == 0) return ULT_OK;
    std::vector<UltWaitingThreadInfo> infos(count);
    for (std::size_t index = 0; index < count; ++index) {
        infos[index].size = sizeof(UltWaitingThreadInfo);
        infos[index].thread = records[index].thread;
        infos[index].threadType = records[index].type;
        infos[index].waitValue = records[index].waitValue;
    }
    if (!GuestCopyOut_nid_no_patch(destination, infos.data(), count * sizeof(UltWaitingThreadInfo))) return ULT_ERROR_NULL;
    return ULT_OK;
}

int UltWithReaderWriterLockCreateLocks(void* waitingPool, int (*callback)(void* context), void* context) {
    std::shared_lock<std::shared_mutex> finalizeLock(gFinalizeMutex);
    std::unique_lock<std::mutex> poolLock(gMutex, std::defer_lock);
    if (waitingPool != nullptr) {
        poolLock.lock();
        if (gResourcePools.find(waitingPool) == gResourcePools.end()) return ULT_ERROR_INVALID;
    }
    return callback(context);
}

extern "C" {

int APS5_VABI sceUltInitialize() {
    return ULT_OK;
}

int APS5_VABI sceUltFinalize() {
    std::vector<std::shared_ptr<UltSemaphoreState>> semaphores;
    std::vector<std::shared_ptr<UltMutexState>> mutexes;
    {
        std::unique_lock<std::shared_mutex> finalizeLock(gFinalizeMutex);
        std::lock_guard<std::mutex> lock(gMutex);
        if (!gUlthreads.empty()) {
            return ULT_ERROR_BUSY;
        }
        std::array<std::unique_lock<std::mutex>, SyncShardCount> mutexLocks;
        std::array<std::unique_lock<std::mutex>, SyncShardCount> condLocks;
        std::array<std::unique_lock<std::mutex>, SyncShardCount> semLocks;
        std::size_t mutexCount = 0;
        std::size_t semCount = 0;
        for (std::size_t i = 0; i < SyncShardCount; ++i) {
            mutexLocks[i] = std::unique_lock<std::mutex>(gMutexShards[i].mutex);
            mutexCount += gMutexShards[i].entries.size();
        }
        for (std::size_t i = 0; i < SyncShardCount; ++i) {
            condLocks[i] = std::unique_lock<std::mutex>(gConditionShards[i].mutex);
        }
        for (std::size_t i = 0; i < SyncShardCount; ++i) {
            semLocks[i] = std::unique_lock<std::mutex>(gSemaphoreShards[i].mutex);
            semCount += gSemaphoreShards[i].entries.size();
        }
        semaphores.reserve(semCount);
        mutexes.reserve(mutexCount);
        for (std::size_t i = 0; i < SyncShardCount; ++i) {
            for (auto& entry : gSemaphoreShards[i].entries) {
                auto& state = entry.second;
                std::lock_guard<std::mutex> stateLock(state->_mutex);
                state->_alive = false;
                semaphores.push_back(state);
            }
            gSemaphoreShards[i].entries.clear();
            semLocks[i].unlock();
        }
        for (std::size_t i = 0; i < SyncShardCount; ++i) {
            for (const auto& [object, condition] : gConditionShards[i].entries) {
                std::lock_guard stateLock(condition->_mutex->_mutex);
                condition->_alive = false;
                --condition->_mutex->_conditions;
                for (auto* waiter : condition->_queue) waiter->_available.notify_one();
            }
            gConditionShards[i].entries.clear();
            condLocks[i].unlock();
        }
        for (std::size_t i = 0; i < SyncShardCount; ++i) {
            for (auto& entry : gMutexShards[i].entries) {
                auto& state = entry.second;
                std::lock_guard<std::mutex> stateLock(state->_mutex);
                state->_alive = false;
                mutexes.push_back(state);
            }
            gMutexShards[i].entries.clear();
            mutexLocks[i].unlock();
        }
        UltFinalizeReaderWriterLocks();
        gResourcePools.clear();
        for (auto& shard : gQueueShards) {
            std::lock_guard<std::mutex> queueLock(shard.mutex);
            for (auto& entry : shard.entries) {
                auto& state = *entry.second;
                std::lock_guard stateLock(state._pool->_mutex);
                state._alive = false;
                state._dataAvailable.notify_all();
                state._pool->_spaceAvailable.notify_all();
            }
            shard.entries.clear();
        }
        gQueueDataPools.clear();
        gRuntimes.clear();
    }
    for (const auto& state : semaphores) {
        state->_available.notify_all();
    }
    for (const auto& state : mutexes) {
        state->_available.notify_all();
    }
    return ULT_OK;
}

int APS5_VABI sceUltMutexOptParamInitialize(UltMutexOptParam* optParam, std::uint32_t buildVersion) {
    if (optParam == nullptr) {
        return ULT_ERROR_NULL;
    }
    if ((reinterpret_cast<std::uintptr_t>(optParam) & 7u) != 0) {
        return ULT_ERROR_ALIGNMENT;
    }
    UltMutexOptParam local{};
    local.header[0] = 0x6C696275;
    local.header[1] = 0x6C746D61;
    local.header[2] = 0x67696300;
    local.buildVersion = buildVersion;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(optParam, &local, sizeof(local));
    errno = savedErrno;
    if (!copied) return ULT_ERROR_NULL;
    return ULT_OK;
}

int APS5_VABI sceUltSemaphoreOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    return InitializeCommonOptParam(optParam, buildVersion);
}

int APS5_VABI sceUltQueueOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    return InitializeCommonOptParam(optParam, buildVersion);
}

int APS5_VABI sceUltQueueDataResourcePoolOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    return InitializeCommonOptParam(optParam, buildVersion);
}

int APS5_VABI sceUltWaitingQueueResourcePoolOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    return InitializeCommonOptParam(optParam, buildVersion);
}

int APS5_VABI sceUltUlthreadOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    (void)buildVersion;
    return InitializeOptParam(optParam);
}

int APS5_VABI sceUltConditionVariableOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    (void)buildVersion;
    return InitializeOptParam(optParam);
}

int APS5_VABI _sceUltConditionVariableOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    return sceUltConditionVariableOptParamInitialize(optParam, buildVersion);
}

int APS5_VABI sceUltMutexCreate(void* mutex, const char* name, void* waitingQueueResourcePool, const UltMutexOptParam* optParam, std::uint32_t buildVersion) {
    (void)buildVersion;
    if (mutex == nullptr) {
        return ULT_ERROR_NULL;
    }
    std::uint32_t attribute = 0;
    if (optParam != nullptr && !GuestCopyIn_nid_no_patch(&attribute, &optParam->attribute, sizeof(attribute))) return ULT_ERROR_NULL;
    auto state = std::make_shared<UltMutexState>();
    state->_attribute = attribute;
    state->_waitingPool = waitingQueueResourcePool;
    if (!CopyUltName(state->_name, name)) return ULT_ERROR_NULL;
    std::shared_lock<std::shared_mutex> finalizeLock(gFinalizeMutex);
    std::unique_lock<std::mutex> poolLock(gMutex, std::defer_lock);
    if (waitingQueueResourcePool != nullptr) {
        poolLock.lock();
        if (gResourcePools.find(waitingQueueResourcePool) == gResourcePools.end()) {
            return ULT_ERROR_INVALID;
        }
    }
    auto& shard = gMutexShards[SyncShardIndex(mutex)];
    std::lock_guard<std::mutex> shardLock(shard.mutex);
    if (shard.entries.find(mutex) != shard.entries.end()) {
        return ULT_ERROR_STATE;
    }
    if (!ClearUltObject(mutex, 256)) return ULT_ERROR_NULL;
    shard.entries[mutex] = std::move(state);
    return ULT_OK;
}

int APS5_VABI sceUltMutexDestroy(void* mutex) {
    if (mutex == nullptr) {
        return ULT_ERROR_NULL;
    }
    auto& shard = gMutexShards[SyncShardIndex(mutex)];
    std::lock_guard<std::mutex> lock(shard.mutex);
    auto it = shard.entries.find(mutex);
    if (it == shard.entries.end()) {
        return ULT_ERROR_STATE;
    }
    auto state = it->second;
    std::lock_guard<std::mutex> stateLock(state->_mutex);
    if (state->_lockCount != 0 || state->_waiters != 0 || state->_conditions != 0 || state->_conditionWaiters != 0) {
        return ULT_ERROR_STATE;
    }
    state->_alive = false;
    shard.entries.erase(it);
    return ULT_OK;
}

int APS5_VABI sceUltMutexLock(void* mutex) {
    std::shared_ptr<UltMutexState> state;
    if (const int found = LookupSyncState(gMutexShards, mutex, &state); found != ULT_OK) {
        return found;
    }
    const auto self = std::this_thread::get_id();
    std::unique_lock<std::mutex> lock(state->_mutex);
    if (!state->_alive) {
        return ULT_ERROR_STATE;
    }
    if (state->_owner == self) {
        if ((state->_attribute & 1) == 0) {
            return ULT_ERROR_STATE;
        }
        ++state->_lockCount;
        return ULT_OK;
    }
    if (state->_lockCount != 0) {
        UltWaitRecord record;
        const bool tracked = CurrentWaitRecord(record, 0);
        if (tracked) state->_waiterRecords.push_back(record);
        ++state->_waiters;
        try {
            state->_available.wait(lock, [&] {
                return !state->_alive || state->_lockCount == 0;
            });
        } catch (...) {
            --state->_waiters;
            if (tracked) RemoveWaitRecord(state->_waiterRecords, record);
            throw;
        }
        --state->_waiters;
        if (tracked) RemoveWaitRecord(state->_waiterRecords, record);
        if (!state->_alive) {
            return ULT_ERROR_STATE;
        }
    }
    state->_ownerIdentity = UltCurrentOwnerIdentity_nid_no_patch();
    state->_owner = self;
    state->_lockCount = 1;
    return ULT_OK;
}

int APS5_VABI sceUltMutexTryLock(void* mutex) {
    std::shared_ptr<UltMutexState> state;
    if (const int found = LookupSyncState(gMutexShards, mutex, &state); found != ULT_OK) {
        return found;
    }
    const auto self = std::this_thread::get_id();
    std::lock_guard<std::mutex> lock(state->_mutex);
    if (!state->_alive) {
        return ULT_ERROR_STATE;
    }
    if (state->_owner == self) {
        if ((state->_attribute & 1) == 0) {
            return ULT_ERROR_STATE;
        }
        ++state->_lockCount;
        return ULT_OK;
    }
    if (state->_lockCount != 0) {
        return ULT_ERROR_BUSY;
    }
    state->_ownerIdentity = UltCurrentOwnerIdentity_nid_no_patch();
    state->_owner = self;
    state->_lockCount = 1;
    return ULT_OK;
}

int APS5_VABI sceUltMutexUnlock(void* mutex) {
    std::shared_ptr<UltMutexState> state;
    if (const int found = LookupSyncState(gMutexShards, mutex, &state); found != ULT_OK) {
        return found;
    }
    const auto self = std::this_thread::get_id();
    std::lock_guard<std::mutex> lock(state->_mutex);
    if (!state->_alive) {
        return ULT_ERROR_STATE;
    }
    if (state->_owner != self) {
        return ULT_ERROR_PERMISSION;
    }
    --state->_lockCount;
    if (state->_lockCount == 0) {
        state->_owner = {};
        state->_ownerIdentity = {};
        if (state->_waiters != 0) {
            state->_available.notify_one();
        }
    }
    return ULT_OK;
}

int APS5_VABI sceUltConditionVariableCreate(void* condition, const char* name, void* mutex, const void* optParam, std::uint32_t buildVersion) {
    (void)buildVersion;
    if (condition == nullptr || mutex == nullptr) return ULT_ERROR_NULL;
    if (optParam != nullptr) throw std::runtime_error("ULT condition variable options are not implemented");
    auto state = std::make_shared<UltConditionState>();
    state->_mutexObject = mutex;
    if (!CopyUltName(state->_name, name)) return ULT_ERROR_NULL;
    std::shared_lock<std::shared_mutex> finalizeLock(gFinalizeMutex);
    auto& mutexShard = gMutexShards[SyncShardIndex(mutex)];
    std::lock_guard<std::mutex> mutexLock(mutexShard.mutex);
    const auto mutexIt = mutexShard.entries.find(mutex);
    if (mutexIt == mutexShard.entries.end()) return ULT_ERROR_INVALID;
    state->_mutex = mutexIt->second;
    auto& condShard = gConditionShards[SyncShardIndex(condition)];
    std::lock_guard<std::mutex> condLock(condShard.mutex);
    if (condShard.entries.contains(condition)) return ULT_ERROR_STATE;
    std::lock_guard stateLock(state->_mutex->_mutex);
    if (!state->_mutex->_alive) return ULT_ERROR_STATE;
    condShard.entries.emplace(condition, state);
    ++state->_mutex->_conditions;
    return ULT_OK;
}

int APS5_VABI _sceUltConditionVariableCreate(void* condition, const char* name, void* mutex, const void* optParam, std::uint32_t buildVersion) {
    return sceUltConditionVariableCreate(condition, name, mutex, optParam, buildVersion);
}

int APS5_VABI sceUltConditionVariableDestroy(void* condition) {
    if (condition == nullptr) return ULT_ERROR_NULL;
    auto& shard = gConditionShards[SyncShardIndex(condition)];
    std::lock_guard<std::mutex> lock(shard.mutex);
    const auto it = shard.entries.find(condition);
    if (it == shard.entries.end()) return ULT_ERROR_STATE;
    auto state = it->second;
    std::lock_guard stateLock(state->_mutex->_mutex);
    if (state->_waiters != 0) return ULT_ERROR_BUSY;
    state->_alive = false;
    --state->_mutex->_conditions;
    shard.entries.erase(it);
    return ULT_OK;
}

int APS5_VABI sceUltConditionVariableSignal(void* condition) {
    if (condition == nullptr) return ULT_ERROR_NULL;
    if ((reinterpret_cast<std::uintptr_t>(condition) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    std::shared_ptr<UltConditionState> state;
    if (const int found = LookupSyncState(gConditionShards, condition, &state); found != ULT_OK) return found;
    std::lock_guard stateLock(state->_mutex->_mutex);
    if (!state->_alive || !state->_mutex->_alive) return ULT_ERROR_STATE;
    if (!state->_queue.empty()) {
        auto* waiter = state->_queue.front();
        state->_queue.pop_front();
        waiter->_signaled = true;
        waiter->_available.notify_one();
    }
    return ULT_OK;
}

int APS5_VABI sceUltConditionVariableSignalAll(void* condition) {
    std::shared_ptr<UltConditionState> state;
    if (const int found = LookupSyncState(gConditionShards, condition, &state); found != ULT_OK) return found;
    std::lock_guard stateLock(state->_mutex->_mutex);
    if (!state->_alive || !state->_mutex->_alive) return ULT_ERROR_STATE;
    for (auto* waiter : state->_queue) {
        waiter->_signaled = true;
        waiter->_available.notify_one();
    }
    state->_queue.clear();
    return ULT_OK;
}

int APS5_VABI sceUltConditionVariableWait(void* condition) {
    std::shared_ptr<UltConditionState> state;
    if (const int found = LookupSyncState(gConditionShards, condition, &state); found != ULT_OK) return found;
    const auto held = state->_mutex;
    const auto owner = std::this_thread::get_id();
    std::unique_lock lock(held->_mutex);
    if (!state->_alive || !held->_alive || held->_owner != owner || held->_lockCount == 0) return ULT_ERROR_STATE;
    if (held->_lockCount != 1) throw std::runtime_error("ULT condition wait with a recursively held mutex is not implemented");
    const auto ownerIdentity = held->_ownerIdentity;
    UltConditionWaiter waiter;
    waiter._tracked = CurrentWaitRecord(waiter._record, 0);
    state->_queue.push_back(&waiter);
    ++state->_waiters;
    ++held->_conditionWaiters;
    held->_lockCount = 0;
    held->_owner = {};
    held->_ownerIdentity = {};
    if (held->_waiters != 0) {
        held->_available.notify_one();
    }
    try {
        waiter._available.wait(lock, [&] { return waiter._signaled || !state->_alive || !held->_alive; });
        if (held->_alive && state->_alive) {
            UltWaitRecord mutexRecord;
            const bool mutexTracked = CurrentWaitRecord(mutexRecord, 0);
            if (mutexTracked) held->_waiterRecords.push_back(mutexRecord);
            ++held->_waiters;
            try {
                held->_available.wait(lock, [&] { return !held->_alive || held->_lockCount == 0; });
            } catch (...) {
                --held->_waiters;
                if (mutexTracked) RemoveWaitRecord(held->_waiterRecords, mutexRecord);
                throw;
            }
            --held->_waiters;
            if (mutexTracked) RemoveWaitRecord(held->_waiterRecords, mutexRecord);
        }
    } catch (...) {
        state->_queue.remove(&waiter);
        --state->_waiters;
        --held->_conditionWaiters;
        throw;
    }
    state->_queue.remove(&waiter);
    --state->_waiters;
    --held->_conditionWaiters;
    if (!held->_alive || !state->_alive) return ULT_ERROR_STATE;
    held->_owner = owner;
    held->_ownerIdentity = ownerIdentity;
    held->_lockCount = 1;
    return ULT_OK;
}

std::uint64_t APS5_VABI sceUltWaitingQueueResourcePoolGetWorkAreaSize(std::uint32_t numThreads, std::uint32_t numSyncObjects) {
    return 32ull * (numSyncObjects + 2u * numThreads + 2u);
}

int APS5_VABI sceUltWaitingQueueResourcePoolCreate(void* pool, const char* name, std::uint32_t numThreads, std::uint32_t numSyncObjects, void* workArea, const void* optParam, std::uint32_t buildVersion) {
    (void)optParam;
    (void)buildVersion;
    if (pool == nullptr) {
        return ULT_ERROR_NULL;
    }
    UltResourcePoolState state{numThreads, numSyncObjects, workArea};
    if (!CopyUltName(state._name, name)) return ULT_ERROR_NULL;
    std::shared_lock<std::shared_mutex> finalizeLock(gFinalizeMutex);
    std::lock_guard<std::mutex> lock(gMutex);
    if (gResourcePools.contains(pool)) return ULT_ERROR_STATE;
    if (!ClearUltObject(pool, 256)) return ULT_ERROR_NULL;
    gResourcePools[pool] = state;
    return ULT_OK;
}

int APS5_VABI sceUltWaitingQueueResourcePoolDestroy(void* pool) {
    if (pool == nullptr) {
        return ULT_ERROR_NULL;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    auto it = gResourcePools.find(pool);
    if (it == gResourcePools.end()) {
        return ULT_ERROR_STATE;
    }
    for (auto& shard : gMutexShards) {
        std::lock_guard<std::mutex> shardLock(shard.mutex);
        for (const auto& entry : shard.entries) {
            if (entry.second->_waitingPool == pool) {
                std::lock_guard<std::mutex> stateLock(entry.second->_mutex);
                if (entry.second->_waiters != 0 || entry.second->_conditionWaiters != 0) {
                    return ULT_ERROR_STATE;
                }
            }
        }
    }
    for (auto& shard : gSemaphoreShards) {
        std::lock_guard<std::mutex> shardLock(shard.mutex);
        for (const auto& entry : shard.entries) {
            if (entry.second->_waitingPool == pool) {
                std::lock_guard<std::mutex> stateLock(entry.second->_mutex);
                if (entry.second->_waiters != 0) {
                    return ULT_ERROR_STATE;
                }
            }
        }
    }
    for (auto& shard : gQueueShards) {
        std::lock_guard<std::mutex> shardLock(shard.mutex);
        for (const auto& entry : shard.entries) {
            if (entry.second->_pool && entry.second->_pool->_waitingPool == pool) {
                std::lock_guard<std::mutex> poolLock(entry.second->_pool->_mutex);
                if (entry.second->_waitingPushers != 0 || entry.second->_waitingPoppers != 0) {
                    return ULT_ERROR_STATE;
                }
            }
        }
    }
    if (UltReaderWriterLocksWaitOn(pool)) {
        return ULT_ERROR_BUSY;
    }
    gResourcePools.erase(it);
    return ULT_OK;
}

std::uint64_t APS5_VABI sceUltQueueDataResourcePoolGetWorkAreaSize(std::uint32_t numData, std::uint64_t dataSize, std::uint32_t numQueueObject) {
    const auto nodeArea = 32ull * (numQueueObject + 2u * numData + 3u);
    if (dataSize != 0 && numData > (UINT64_MAX - nodeArea) / dataSize) {
        throw std::out_of_range("ULT queue work area size overflow");
    }
    return static_cast<std::uint64_t>(numData) * dataSize + nodeArea;
}

int APS5_VABI sceUltQueueDataResourcePoolCreate(void* pool, const char* name, std::uint32_t numData, std::uint64_t dataSize, std::uint32_t numQueueObject, void* waitingQueueResourcePool, void* workArea, const void* optParam, std::uint32_t buildVersion) {
    (void)optParam;
    (void)buildVersion;
    if (pool == nullptr) {
        return ULT_ERROR_NULL;
    }
    if ((reinterpret_cast<std::uintptr_t>(pool) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    if (numData == 0 || numQueueObject == 0 || dataSize == 0 ||
        dataSize > std::numeric_limits<std::size_t>::max() / numData) return ULT_ERROR_RANGE;
    std::shared_lock<std::shared_mutex> finalizeLock(gFinalizeMutex);
    std::lock_guard<std::mutex> lock(gMutex);
    if (waitingQueueResourcePool != nullptr && gResourcePools.find(waitingQueueResourcePool) == gResourcePools.end()) {
        return ULT_ERROR_INVALID;
    }
    if (gQueueDataPools.contains(pool)) return ULT_ERROR_STATE;
    auto state = std::make_shared<UltQueueDataPoolState>();
    state->_numData = numData;
    state->_dataSize = dataSize;
    state->_numQueueObject = numQueueObject;
    state->_waitingPool = waitingQueueResourcePool;
    state->_workArea = workArea;
    if (!CopyUltName(state->_name, name)) return ULT_ERROR_NULL;
    try {
        state->_data.resize(numData * dataSize);
        state->_next.resize(numData);
    } catch (const std::length_error&) {
        return ULT_ERROR_RANGE;
    } catch (const std::bad_alloc&) {
        return ULT_ERROR_RANGE;
    }
    for (std::uint32_t slot = 0; slot < numData; ++slot) {
        state->_next[slot] = slot + 1u < numData ? slot + 1u : UINT32_MAX;
    }
    state->_free = 0;
    if (!ClearUltObject(pool, 512)) return ULT_ERROR_NULL;
    gQueueDataPools.emplace(pool, std::move(state));
    return ULT_OK;
}

int APS5_VABI sceUltQueueDataResourcePoolDestroy(void* pool) {
    if (pool == nullptr) return ULT_ERROR_NULL;
    std::lock_guard lock(gMutex);
    const auto it = gQueueDataPools.find(pool);
    if (it == gQueueDataPools.end()) return ULT_ERROR_STATE;
    auto state = it->second;
    std::lock_guard stateLock(state->_mutex);
    if (state->_queues != 0) return ULT_ERROR_BUSY;
    gQueueDataPools.erase(it);
    return ULT_OK;
}

int APS5_VABI sceUltQueueCreate(void* queue, const char* name, std::uint64_t dataSize, void* waitingQueueResourcePool, void* queueDataResourcePool, const void* optParam, std::uint32_t buildVersion) {
    (void)optParam;
    (void)buildVersion;
    if (queue == nullptr) {
        return ULT_ERROR_NULL;
    }
    if ((reinterpret_cast<std::uintptr_t>(queue) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    if (dataSize == 0) return ULT_ERROR_RANGE;
    auto state = std::make_shared<UltQueueState>();
    state->_dataSize = dataSize;
    state->_waitingPool = waitingQueueResourcePool;
    state->_dataPool = queueDataResourcePool;
    if (!CopyUltName(state->_name, name)) return ULT_ERROR_NULL;
    std::shared_lock<std::shared_mutex> finalizeLock(gFinalizeMutex);
    std::lock_guard<std::mutex> lock(gMutex);
    auto dataPoolIt = gQueueDataPools.find(queueDataResourcePool);
    if (dataPoolIt == gQueueDataPools.end()) {
        return ULT_ERROR_INVALID;
    }
    if (waitingQueueResourcePool != nullptr && gResourcePools.find(waitingQueueResourcePool) == gResourcePools.end()) {
        return ULT_ERROR_INVALID;
    }
    auto& queueShard = gQueueShards[SyncShardIndex(queue)];
    std::lock_guard<std::mutex> queueLock(queueShard.mutex);
    if (queueShard.entries.contains(queue)) return ULT_ERROR_STATE;
    state->_pool = dataPoolIt->second;
    auto& pool = *state->_pool;
    std::lock_guard stateLock(pool._mutex);
    if (dataSize > pool._dataSize || waitingQueueResourcePool != pool._waitingPool) return ULT_ERROR_INVALID;
    if (pool._queues == pool._numQueueObject) return ULT_ERROR_BUSY;
    if (!ClearUltObject(queue, 512)) return ULT_ERROR_NULL;
    queueShard.entries.emplace(queue, std::move(state));
    ++pool._queues;
    return ULT_OK;
}

int APS5_VABI sceUltQueuePush(void* queue, const void* data) {
    return QueueTransfer(queue, nullptr, data, true, true);
}

int APS5_VABI sceUltQueueTryPush(void* queue, const void* data) {
    return QueueTransfer(queue, nullptr, data, true, false);
}

int APS5_VABI sceUltQueuePop(void* queue, void* data) {
    return QueueTransfer(queue, data, nullptr, false, true);
}

int APS5_VABI sceUltQueueTryPop(void* queue, void* data) {
    return QueueTransfer(queue, data, nullptr, false, false);
}

int APS5_VABI sceUltQueueDestroy(void* queue) {
    if (queue == nullptr) return ULT_ERROR_NULL;
    auto& shard = gQueueShards[SyncShardIndex(queue)];
    std::unique_lock<std::mutex> lock(shard.mutex);
    const auto it = shard.entries.find(queue);
    if (it == shard.entries.end()) return ULT_ERROR_STATE;
    auto state = it->second;
    auto& pool = *state->_pool;
    {
        std::lock_guard stateLock(pool._mutex);
        if (state->_waitingPushers != 0 || state->_waitingPoppers != 0) return ULT_ERROR_STATE;
        ReleaseQueue(*state);
        shard.entries.erase(it);
    }
    lock.unlock();
    pool._spaceAvailable.notify_all();
    return ULT_OK;
}

int APS5_VABI sceUltSemaphoreCreate(void* semaphore, const char* name, std::uint32_t numInitialResource, void* waitingQueueResourcePool, const void* optParam, std::uint32_t buildVersion) {
    (void)optParam;
    (void)buildVersion;
    if (semaphore == nullptr) {
        return ULT_ERROR_NULL;
    }
    if ((reinterpret_cast<std::uintptr_t>(semaphore) & 7u) != 0) {
        return ULT_ERROR_ALIGNMENT;
    }
    auto state = std::make_shared<UltSemaphoreState>();
    state->_resources = std::bit_cast<std::int32_t>(numInitialResource);
    state->_waitingPool = waitingQueueResourcePool;
    if (!CopyUltName(state->_name, name)) return ULT_ERROR_NULL;
    std::shared_lock<std::shared_mutex> finalizeLock(gFinalizeMutex);
    std::unique_lock<std::mutex> poolLock(gMutex, std::defer_lock);
    if (waitingQueueResourcePool != nullptr) {
        poolLock.lock();
        if (gResourcePools.find(waitingQueueResourcePool) == gResourcePools.end()) {
            return ULT_ERROR_INVALID;
        }
    }
    auto& shard = gSemaphoreShards[SyncShardIndex(semaphore)];
    std::lock_guard<std::mutex> shardLock(shard.mutex);
    if (shard.entries.find(semaphore) != shard.entries.end()) {
        return ULT_ERROR_STATE;
    }
    if (!ClearUltObject(semaphore, 256)) return ULT_ERROR_NULL;
    shard.entries[semaphore] = std::move(state);
    return ULT_OK;
}

int APS5_VABI sceUltSemaphoreAcquire(void* semaphore, std::int32_t numResource) {
    std::shared_ptr<UltSemaphoreState> state;
    if (int ret = semaphoreRequest(semaphore, numResource, &state); ret != ULT_OK) {
        return ret;
    }
    std::unique_lock<std::mutex> lock(state->_mutex);
    if (!state->_alive) {
        return ULT_ERROR_STATE;
    }
    if (state->_resources < numResource) {
        UltWaitRecord record;
        const bool tracked = CurrentWaitRecord(record, 0);
        if (tracked) state->_waiterRecords.push_back(record);
        ++state->_waiters;
        try {
            state->_available.wait(lock, [&] { return !state->_alive || state->_resources >= numResource; });
        } catch (...) {
            --state->_waiters;
            if (tracked) RemoveWaitRecord(state->_waiterRecords, record);
            throw;
        }
        --state->_waiters;
        if (tracked) RemoveWaitRecord(state->_waiterRecords, record);
        if (!state->_alive) {
            return ULT_ERROR_STATE;
        }
    }
    state->_resources -= numResource;
    return ULT_OK;
}

int APS5_VABI sceUltSemaphoreTryAcquire(void* semaphore, std::int32_t numResource) {
    std::shared_ptr<UltSemaphoreState> state;
    if (int ret = semaphoreRequest(semaphore, numResource, &state); ret != ULT_OK) {
        return ret;
    }
    std::lock_guard<std::mutex> lock(state->_mutex);
    if (!state->_alive) {
        return ULT_ERROR_STATE;
    }
    if (state->_resources < numResource) {
        return ULT_ERROR_AGAIN;
    }
    state->_resources -= numResource;
    return ULT_OK;
}

int APS5_VABI sceUltSemaphoreRelease(void* semaphore, std::int32_t numResource) {
    std::shared_ptr<UltSemaphoreState> state;
    if (int ret = semaphoreRequest(semaphore, numResource, &state); ret != ULT_OK) {
        return ret;
    }
    bool hasWaiters = false;
    {
        std::lock_guard<std::mutex> lock(state->_mutex);
        if (!state->_alive) {
            return ULT_ERROR_STATE;
        }
        if (state->_resources > INT32_MAX - numResource) {
            return ULT_ERROR_RANGE;
        }
        hasWaiters = state->_waiters != 0;
        state->_resources += numResource;
    }
    if (hasWaiters) {
        state->_available.notify_all();
    }
    return ULT_OK;
}

int APS5_VABI sceUltSemaphoreDestroy(void* semaphore) {
    if (semaphore == nullptr) return ULT_ERROR_NULL;
    if ((reinterpret_cast<std::uintptr_t>(semaphore) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    auto& shard = gSemaphoreShards[SyncShardIndex(semaphore)];
    std::lock_guard<std::mutex> globalLock(shard.mutex);
    auto it = shard.entries.find(semaphore);
    if (it == shard.entries.end()) {
        return ULT_ERROR_STATE;
    }
    auto state = it->second;
    std::lock_guard<std::mutex> stateLock(state->_mutex);
    if (state->_waiters != 0) {
        return ULT_ERROR_STATE;
    }
    state->_alive = false;
    shard.entries.erase(it);
    return ULT_OK;
}

int APS5_VABI sceUltUlthreadRuntimeOptParamInitialize(UltUlthreadRuntimeOptParam* optParam, std::uint32_t buildVersion) {
    if (optParam == nullptr) {
        return ULT_ERROR_NULL;
    }
    const std::uint32_t defaults[] = {0x6C696275, 0x6C746D61, 0x67696300, buildVersion, 0x4000, 0, 0x1FFF, 0, 0x2BC, 4};
    UltUlthreadRuntimeOptParam local{};
    std::memcpy(local.bytes, defaults, sizeof(defaults));
    if (!GuestCopyOut_nid_no_patch(optParam, &local, sizeof(local))) return ULT_ERROR_NULL;
    return ULT_OK;
}

std::uint64_t APS5_VABI sceUltUlthreadRuntimeGetWorkAreaSize(std::uint32_t maxNumUlthread, std::uint32_t numWorkerThread) {
    const std::uint32_t totalThreads = maxNumUlthread + numWorkerThread;
    const auto threadNodes = 32ull * (2u * maxNumUlthread + 4u);
    const auto threadArea = (threadNodes + 4ull * maxNumUlthread + 7u) & 0x3FFFFFFFF8ull;
    const auto schedulerArea = 32ull * (2u * numWorkerThread + 4u) + 32ull * (2u * totalThreads + 4u);
    return threadArea + schedulerArea + 512ull * numWorkerThread + 8ull * (static_cast<std::uint64_t>(maxNumUlthread) + totalThreads);
}

int APS5_VABI sceUltUlthreadRuntimeCreate(void* runtime, const char* name, std::uint32_t maxNumUlthread, std::uint32_t numWorkerThread, void* workArea, const void* optParam, std::uint32_t buildVersion) {
    (void)buildVersion;
    if (runtime == nullptr) {
        return ULT_ERROR_NULL;
    }
    if (optParam != nullptr) {
        std::uint32_t header[3];
        if (!GuestCopyIn_nid_no_patch(header, optParam, sizeof(header))) return ULT_ERROR_NULL;
        if (header[0] != 0x6C696275 || header[1] != 0x6C746D61 || header[2] != 0x67696300) return ULT_ERROR_INVALID;
    }
    UltRuntimeState state{maxNumUlthread, numWorkerThread, workArea};
    if (!CopyUltName(state._name, name)) return ULT_ERROR_NULL;
    std::lock_guard<std::mutex> lock(gMutex);
    if (gRuntimes.contains(runtime)) return ULT_ERROR_STATE;
    if (!ClearUltObject(runtime, 4096)) return ULT_ERROR_NULL;
    gRuntimes[runtime] = state;
    return ULT_OK;
}

int APS5_VABI sceUltUlthreadCreate(void* ulthread, const char* name, UltUlthreadEntry entry, std::uint64_t arg, void* context, std::uint64_t sizeContext, void* runtime, const void* optParam, std::uint32_t buildVersion) {
    (void)context;
    (void)sizeContext;
    (void)optParam;
    (void)buildVersion;
    if (ulthread == nullptr || entry == nullptr || runtime == nullptr) {
        return ULT_ERROR_NULL;
    }
    auto state = std::make_shared<UltUlthreadState>();
    state->_entry = entry;
    state->_arg = arg;
    state->_object = ulthread;
    state->_runtime = runtime;
    if (!CopyUltName(state->_name, name)) return ULT_ERROR_NULL;
    std::lock_guard lock(gMutex);
    if (!gRuntimes.contains(runtime) || gUlthreads.contains(ulthread)) return ULT_ERROR_STATE;
    const std::string threadName = state->_name;
    if (!ClearUltObject(ulthread, 512)) return ULT_ERROR_NULL;
    gUlthreads.emplace(ulthread, state);
    try {
        if (scePthreadCreate(&state->_thread, nullptr, ulthreadRunner, state.get(), threadName.c_str()) != 0) {
            gUlthreads.erase(ulthread);
            return ULT_ERROR_AGAIN;
        }
    } catch (...) {
        if (state->_thread == nullptr) gUlthreads.erase(ulthread);
        throw;
    }
    return ULT_OK;
}

int APS5_VABI sceUltUlthreadJoin(void* ulthread, std::int32_t* status) {
    return joinUlthread(ulthread, status, true);
}

int APS5_VABI sceUltUlthreadTryJoin(void* ulthread, std::int32_t* status) {
    return joinUlthread(ulthread, status, false);
}

int APS5_VABI sceUltUlthreadGetSelf(void** ulthread) {
    if (ulthread == nullptr) {
        return ULT_ERROR_NULL;
    }
    if (gCurrentUlthread == nullptr) {
        return ULT_ERROR_STATE;
    }
    if (!GuestCopyOut_nid_no_patch(ulthread, &gCurrentUlthread->_object, sizeof(*ulthread))) return ULT_ERROR_NULL;
    return ULT_OK;
}

int APS5_VABI sceUltUlthreadYield() {
    if (gCurrentUlthread == nullptr) {
        return ULT_ERROR_STATE;
    }
    scePthreadYield();

    return ULT_OK;
}

int APS5_VABI sceUltUlthreadExit(std::int32_t status) {
    if (gCurrentUlthread == nullptr) {
        return ULT_ERROR_STATE;
    }
    gCurrentUlthread->_exited.store(true, std::memory_order_release);
    scePthreadExit(reinterpret_cast<void*>(static_cast<std::intptr_t>(status)));

    return ULT_OK;
}

int APS5_VABI sceUltUlthreadRuntimeDestroy(void* runtime) {
    if (runtime == nullptr) {
        return ULT_ERROR_NULL;
    }
    std::lock_guard<std::mutex> lock(gMutex);
    auto it = gRuntimes.find(runtime);
    if (it == gRuntimes.end()) {
        return ULT_ERROR_STATE;
    }
    for (const auto& entry : gUlthreads) {
        if (entry.second->_runtime == runtime) {
            return ULT_ERROR_STATE;
        }
    }
    gRuntimes.erase(it);
    return ULT_OK;
}

int APS5_VABI _sceUltWaitingQueueResourcePoolOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    return sceUltWaitingQueueResourcePoolOptParamInitialize(optParam, buildVersion);
}

int APS5_VABI _sceUltWaitingQueueResourcePoolCreate(void* pool, const char* name, std::uint32_t numThreads, std::uint32_t numSyncObjects, void* workArea, const void* optParam) {
    if (pool == nullptr) return ULT_ERROR_NULL;
    if ((reinterpret_cast<std::uintptr_t>(pool) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    if (name == nullptr) return ULT_ERROR_NULL;
    if (const int result = validateCommonOptParam(optParam); result != ULT_OK) return result;
    if (numThreads == 0 || numSyncObjects == 0) return ULT_ERROR_INVALID;
    if ((reinterpret_cast<std::uintptr_t>(workArea) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    if (workArea == nullptr) return ULT_ERROR_NULL;
    return sceUltWaitingQueueResourcePoolCreate(pool, name, numThreads, numSyncObjects, workArea, optParam, 0);
}

int APS5_VABI _sceUltSemaphoreOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    return sceUltSemaphoreOptParamInitialize(optParam, buildVersion);
}

int APS5_VABI _sceUltSemaphoreCreate(void* semaphore, const char* name, std::uint32_t numInitialResource, void* waitingQueueResourcePool, const void* optParam) {
    if (semaphore == nullptr || name == nullptr) return ULT_ERROR_NULL;
    if (((reinterpret_cast<std::uintptr_t>(semaphore) | reinterpret_cast<std::uintptr_t>(waitingQueueResourcePool)) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    if (const int result = validateCommonOptParam(optParam); result != ULT_OK) return result;
    return sceUltSemaphoreCreate(semaphore, name, numInitialResource, waitingQueueResourcePool, optParam, 0);
}

int APS5_VABI _sceUltMutexOptParamInitialize(UltMutexOptParam* optParam, std::uint32_t buildVersion) {
    return sceUltMutexOptParamInitialize(optParam, buildVersion);
}

int APS5_VABI _sceUltMutexCreate(void* mutex, const char* name, void* waitingQueueResourcePool, const UltMutexOptParam* optParam) {
    if (mutex == nullptr || name == nullptr || waitingQueueResourcePool == nullptr) {
        return ULT_ERROR_NULL;
    }
    if (((reinterpret_cast<std::uintptr_t>(mutex) | reinterpret_cast<std::uintptr_t>(optParam) | reinterpret_cast<std::uintptr_t>(waitingQueueResourcePool)) & 7u) != 0) {
        return ULT_ERROR_ALIGNMENT;
    }
    if (optParam != nullptr) {
        UltMutexOptParam options;
        if (!GuestCopyIn_nid_no_patch(&options, optParam, sizeof(options))) return ULT_ERROR_NULL;
        if (options.header[0] != 0x6C696275 || options.header[1] != 0x6C746D61 || options.header[2] != 0x67696300 || options.attribute > 1 || std::any_of(std::begin(options.reserved), std::end(options.reserved), [](std::uint32_t value) { return value != 0; })) {
            return ULT_ERROR_INVALID;
        }
    }
    return sceUltMutexCreate(mutex, name, waitingQueueResourcePool, optParam, 0);
}

int APS5_VABI _sceUltQueueDataResourcePoolOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    return sceUltQueueDataResourcePoolOptParamInitialize(optParam, buildVersion);
}

int APS5_VABI _sceUltQueueDataResourcePoolCreate(void* pool, const char* name, std::uint32_t numData, std::uint64_t dataSize, std::uint32_t numQueueObject, void* waitingQueueResourcePool, void* workArea, const void* optParam) {
    if (pool == nullptr) return ULT_ERROR_NULL;
    if ((reinterpret_cast<std::uintptr_t>(pool) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    if (const int result = validateCommonOptParam(optParam); result != ULT_OK) return result;
    if (numData == 0 || dataSize == 0 || numQueueObject == 0) return ULT_ERROR_INVALID;
    if ((reinterpret_cast<std::uintptr_t>(workArea) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    if (workArea == nullptr || name == nullptr) return ULT_ERROR_NULL;
    if ((reinterpret_cast<std::uintptr_t>(waitingQueueResourcePool) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    return sceUltQueueDataResourcePoolCreate(pool, name, numData, dataSize, numQueueObject, waitingQueueResourcePool, workArea, optParam, 0);
}

int APS5_VABI _sceUltQueueOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    return sceUltQueueOptParamInitialize(optParam, buildVersion);
}

int APS5_VABI _sceUltQueueCreate(void* queue, const char* name, std::uint64_t dataSize, void* waitingQueueResourcePool, void* queueDataResourcePool, const void* optParam) {
    if (queue == nullptr || name == nullptr || queueDataResourcePool == nullptr) return ULT_ERROR_NULL;
    if (((reinterpret_cast<std::uintptr_t>(queue) | reinterpret_cast<std::uintptr_t>(waitingQueueResourcePool) | reinterpret_cast<std::uintptr_t>(queueDataResourcePool)) & 7u) != 0) return ULT_ERROR_ALIGNMENT;
    {
        std::lock_guard lock(gMutex);
        const auto it = gQueueDataPools.find(queueDataResourcePool);
        if (it == gQueueDataPools.end()) return ULT_ERROR_INVALID;
        if (dataSize == 0 || dataSize > it->second->_dataSize) return ULT_ERROR_INVALID;
    }
    if (const int result = validateCommonOptParam(optParam); result != ULT_OK) return result;
    return sceUltQueueCreate(queue, name, dataSize, waitingQueueResourcePool, queueDataResourcePool, optParam, 0);
}

int APS5_VABI _sceUltUlthreadRuntimeOptParamInitialize(UltUlthreadRuntimeOptParam* optParam, std::uint32_t buildVersion) {
    return sceUltUlthreadRuntimeOptParamInitialize(optParam, buildVersion);
}

int APS5_VABI _sceUltUlthreadRuntimeCreate(void* runtime, const char* name, std::uint32_t maxNumUlthread, std::uint32_t numWorkerThread, void* workArea, const void* optParam) {
    return sceUltUlthreadRuntimeCreate(runtime, name, maxNumUlthread, numWorkerThread, workArea, optParam, 0);
}

int APS5_VABI _sceUltUlthreadOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    return sceUltUlthreadOptParamInitialize(optParam, buildVersion);
}

int APS5_VABI _sceUltUlthreadCreate(void* ulthread, const char* name, UltUlthreadEntry entry, std::uint64_t arg, void* context, std::uint64_t sizeContext, void* runtime, const void* optParam) {
    return sceUltUlthreadCreate(ulthread, name, entry, arg, context, sizeContext, runtime, optParam, 0);
}

int APS5_VABI sceUltGetConditionVariableInfo(void* object, UltConditionVariableInfo* info, UltWaitingThreadInfo* waitingThreads, std::uint32_t capacity) {
    const UltRestoreErrno restore;
    if (object == nullptr || info == nullptr) return ULT_ERROR_NULL;
    if (waitingThreads == nullptr && capacity != 0) return ULT_ERROR_NULL;
    std::shared_ptr<UltConditionState> state;
    if (const int found = LookupSyncState(gConditionShards, object, &state); found != ULT_OK) return found;
    std::lock_guard stateLock(state->_mutex->_mutex);
    if (!state->_alive) return ULT_ERROR_STATE;
    if (const int status = ValidateWaitRecords(waitingThreads, capacity); status != ULT_OK) return status;
    UltConditionVariableInfo localInfo{};
    localInfo.size = sizeof(UltConditionVariableInfo);
    localInfo.object = object;
    std::memcpy(localInfo.name, state->_name, sizeof(localInfo.name));
    localInfo.mutex = state->_mutexObject;
    localInfo.waitingThreads = static_cast<std::uint32_t>(state->_queue.size());
    std::vector<UltWaitRecord> records;
    for (const auto* waiter : state->_queue) {
        if (waiter->_tracked) records.push_back(waiter->_record);
    }
    const std::size_t count = std::min<std::size_t>(capacity, records.size());
    return WriteUltInfoWithTrailing(info, localInfo, count > 0, [&] {
        return WriteWaitRecords(records, waitingThreads, capacity);
    });
}

int APS5_VABI sceUltGetMutexInfo(void* object, UltMutexInfo* info, UltWaitingThreadInfo* waitingThreads, std::uint32_t capacity) {
    const UltRestoreErrno restore;
    if (object == nullptr || info == nullptr) return ULT_ERROR_NULL;
    if (waitingThreads == nullptr && capacity != 0) return ULT_ERROR_NULL;
    std::shared_ptr<UltMutexState> state;
    if (const int found = LookupSyncState(gMutexShards, object, &state); found != ULT_OK) return found;
    std::lock_guard stateLock(state->_mutex);
    if (!state->_alive) return ULT_ERROR_STATE;
    if (const int status = ValidateWaitRecords(waitingThreads, capacity); status != ULT_OK) return status;
    UltMutexInfo localInfo{};
    localInfo.size = sizeof(UltMutexInfo);
    localInfo.object = object;
    std::memcpy(localInfo.name, state->_name, sizeof(localInfo.name));
    localInfo.waitingQueuePool = state->_waitingPool;
    localInfo.owner = state->_ownerIdentity.thread;
    localInfo.ownerType = state->_ownerIdentity.type;
    localInfo.attributes = state->_attribute;
    localInfo.lockCount = (state->_attribute & 1) ? state->_lockCount : 0;
    localInfo.waitingThreads = state->_waiters;
    const std::size_t count = std::min<std::size_t>(capacity, state->_waiterRecords.size());
    return WriteUltInfoWithTrailing(info, localInfo, count > 0, [&] {
        return WriteWaitRecords(state->_waiterRecords, waitingThreads, capacity);
    });
}

int APS5_VABI sceUltGetQueueDataResourcePoolInfo(void* object, UltQueueDataResourcePoolInfo* info) {
    const UltRestoreErrno restore;
    if (object == nullptr || info == nullptr) return ULT_ERROR_NULL;
    std::shared_ptr<UltQueueDataPoolState> state;
    {
        std::lock_guard lock(gMutex);
        const auto it = gQueueDataPools.find(object);
        if (it == gQueueDataPools.end()) return ULT_ERROR_STATE;
        state = it->second;
    }
    std::lock_guard poolLock(state->_mutex);
    UltQueueDataResourcePoolInfo localInfo{};
    localInfo.size = sizeof(UltQueueDataResourcePoolInfo);
    localInfo.object = object;
    std::memcpy(localInfo.name, state->_name, sizeof(localInfo.name));
    localInfo.waitingQueuePool = state->_waitingPool;
    localInfo.dataSize = state->_dataSize;
    localInfo.maxItems = state->_numData;
    localInfo.maxQueues = state->_numQueueObject;
    localInfo.availableQueues = state->_numQueueObject > state->_queues ? state->_numQueueObject - state->_queues : 0;
    std::uint32_t freeCount = 0;
    for (auto next = state->_free; next != UINT32_MAX; next = state->_next[next]) {
        ++freeCount;
    }
    localInfo.availableItems = freeCount;
    if (!GuestCopyOut_nid_no_patch(info, &localInfo, sizeof(localInfo))) return ULT_ERROR_NULL;
    return ULT_OK;
}

int APS5_VABI sceUltGetQueueInfo(void* object, UltQueueInfo* info, UltWaitingThreadInfo* waitingThreads, std::uint32_t capacity) {
    const UltRestoreErrno restore;
    if (object == nullptr || info == nullptr) return ULT_ERROR_NULL;
    if (waitingThreads == nullptr && capacity != 0) return ULT_ERROR_NULL;
    std::shared_ptr<UltQueueState> state;
    if (const int found = LookupSyncState(gQueueShards, object, &state); found != ULT_OK) return found;
    auto& pool = *state->_pool;
    std::lock_guard poolLock(pool._mutex);
    if (!state->_alive) return ULT_ERROR_STATE;
    if (const int status = ValidateWaitRecords(waitingThreads, capacity); status != ULT_OK) return status;
    UltQueueInfo localInfo{};
    localInfo.size = sizeof(UltQueueInfo);
    localInfo.object = object;
    std::memcpy(localInfo.name, state->_name, sizeof(localInfo.name));
    localInfo.waitingQueuePool = state->_waitingPool;
    localInfo.dataPool = state->_dataPool;
    localInfo.dataSize = state->_dataSize;
    localInfo.queuedItems = state->_queuedItems;
    localInfo.waitingPushers = state->_waitingPushers;
    localInfo.waitingPoppers = state->_waitingPoppers;
    std::vector<UltWaitRecord> records = state->_pusherRecords;
    records.insert(records.end(), state->_popperRecords.begin(), state->_popperRecords.end());
    const std::size_t count = std::min<std::size_t>(capacity, records.size());
    return WriteUltInfoWithTrailing(info, localInfo, count > 0, [&] {
        return WriteWaitRecords(records, waitingThreads, capacity);
    });
}

int APS5_VABI sceUltGetSemaphoreInfo(void* object, UltSemaphoreInfo* info, UltWaitingThreadInfo* waitingThreads, std::uint32_t capacity) {
    const UltRestoreErrno restore;
    if (object == nullptr || info == nullptr) return ULT_ERROR_NULL;
    if (waitingThreads == nullptr && capacity != 0) return ULT_ERROR_NULL;
    std::shared_ptr<UltSemaphoreState> state;
    if (const int found = LookupSyncState(gSemaphoreShards, object, &state); found != ULT_OK) return found;
    std::lock_guard stateLock(state->_mutex);
    if (!state->_alive) return ULT_ERROR_STATE;
    if (const int status = ValidateWaitRecords(waitingThreads, capacity); status != ULT_OK) return status;
    UltSemaphoreInfo localInfo{};
    localInfo.size = sizeof(UltSemaphoreInfo);
    localInfo.object = object;
    std::memcpy(localInfo.name, state->_name, sizeof(localInfo.name));
    localInfo.waitingQueuePool = state->_waitingPool;
    localInfo.resources = static_cast<std::uint32_t>(state->_resources);
    localInfo.waitingThreads = state->_waiters;
    const std::size_t count = std::min<std::size_t>(capacity, state->_waiterRecords.size());
    return WriteUltInfoWithTrailing(info, localInfo, count > 0, [&] {
        return WriteWaitRecords(state->_waiterRecords, waitingThreads, capacity);
    });
}

int APS5_VABI sceUltGetUlthreadInfo(void* object, UltUlthreadInfo* info) {
    const UltRestoreErrno restore;
    if (object == nullptr || info == nullptr) return ULT_ERROR_NULL;
    std::shared_ptr<UltUlthreadState> state;
    {
        std::lock_guard lock(gMutex);
        const auto it = gUlthreads.find(object);
        if (it == gUlthreads.end()) return ULT_ERROR_STATE;
        state = it->second;
    }
    UltUlthreadInfo localInfo{};
    localInfo.size = sizeof(UltUlthreadInfo);
    localInfo.object = object;
    std::memcpy(localInfo.name, state->_name, sizeof(localInfo.name));
    localInfo.runtime = state->_runtime;
    localInfo.contextAttribute = state->_contextAttribute;
    if (!GuestCopyOut_nid_no_patch(info, &localInfo, sizeof(localInfo))) return ULT_ERROR_NULL;
    return ULT_OK;
}

int APS5_VABI sceUltGetUlthreadRuntimeInfo(void* runtime, UltUlthreadRuntimeInfo* info, void** ulthreads, std::uint32_t ulthreadCapacity, Pthread* workerThreads, std::uint32_t workerCapacity) {
    const UltRestoreErrno restore;
    if (runtime == nullptr || info == nullptr) return ULT_ERROR_NULL;
    if (ulthreads == nullptr && ulthreadCapacity != 0) return ULT_ERROR_NULL;
    if (workerThreads == nullptr && workerCapacity != 0) return ULT_ERROR_NULL;
    UltUlthreadRuntimeInfo localInfo{};
    std::vector<void*> activeHandles;
    {
        std::lock_guard lock(gMutex);
        const auto it = gRuntimes.find(runtime);
        if (it == gRuntimes.end()) return ULT_ERROR_STATE;
        const auto& state = it->second;
        if (state._numWorkerThread != 0 && workerThreads != nullptr && workerCapacity != 0) {
            throw std::runtime_error("ULT ulthread runtime worker thread handles are not implemented");
        }
        localInfo.size = sizeof(UltUlthreadRuntimeInfo);
        localInfo.object = runtime;
        std::memcpy(localInfo.name, state._name, sizeof(localInfo.name));
        localInfo.maxUlthreads = state._maxNumUlthread;
        localInfo.workerThreads = state._numWorkerThread;
        std::uint32_t count = 0;
        for (const auto& [obj, ulthread] : gUlthreads) {
            if (ulthread->_runtime == runtime && !ulthread->_exited.load(std::memory_order_acquire)) {
                if (ulthreads != nullptr && activeHandles.size() < ulthreadCapacity) activeHandles.push_back(obj);
                ++count;
            }
        }
        localInfo.activeUlthreads = count;
    }
    return WriteUltInfoWithTrailing(info, localInfo, !activeHandles.empty(), [&] {
        return GuestCopyOut_nid_no_patch(ulthreads, activeHandles.data(), activeHandles.size() * sizeof(void*))
            ? ULT_OK
            : ULT_ERROR_NULL;
    });
}

int APS5_VABI sceUltGetWaitingQueueResourcePoolInfo(void* object, UltWaitingQueueResourcePoolInfo* info) {
    const UltRestoreErrno restore;
    if (object == nullptr || info == nullptr) return ULT_ERROR_NULL;
    std::lock_guard lock(gMutex);
    const auto it = gResourcePools.find(object);
    if (it == gResourcePools.end()) return ULT_ERROR_STATE;
    const auto& state = it->second;
    UltWaitingQueueResourcePoolInfo localInfo{};
    localInfo.size = sizeof(UltWaitingQueueResourcePoolInfo);
    localInfo.object = object;
    std::memcpy(localInfo.name, state._name, sizeof(localInfo.name));
    localInfo.maxThreads = state._numThreads;
    localInfo.availableThreads = state._numThreads;
    localInfo.maxSyncObjects = state._numSyncObjects;
    localInfo.availableSyncObjects = state._numSyncObjects;
    if (!GuestCopyOut_nid_no_patch(info, &localInfo, sizeof(localInfo))) return ULT_ERROR_NULL;
    return ULT_OK;
}

int APS5_VABI sceUltAbstractThreadFactoryCreateThread() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceUltAbstractThreadFactoryGetNumMaxThreads() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceUltAbstractThreadFactoryJoinThread() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceUltKernelThreadFactoryFinalize() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceUltKernelThreadFactoryGetFactoryPointer() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceUltKernelThreadFactoryInitialize() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceUltModuleFinalize() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceUltModuleInitialize() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceUltUlthreadFactoryFinalize() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceUltUlthreadFactoryGetFactoryPointer() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceUltUlthreadFactoryGetWorkAreaSize() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

int APS5_VABI sceUltUlthreadFactoryInitialize() {
    NotImplemented_nid_no_patch(__func__);
    return 0;
}

}
