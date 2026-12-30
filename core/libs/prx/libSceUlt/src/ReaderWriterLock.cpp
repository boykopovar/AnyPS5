#include "prx/libSceUlt/include/Api.hpp"
#include "prx/libSceUlt/src/ReaderWriterLock.hpp"
#include "prx/libSceUlt/SceUltTypes.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

constexpr std::size_t RwLockShardCount = 32;

struct UltReaderWriterLockState {
    std::mutex _mutex;
    std::condition_variable _released;
    std::uint32_t _readers = 0;
    bool _writing = false;
    std::thread::id _writer{};
    UltThreadIdentity _ownerIdentity;
    std::uint32_t _waiters = 0;
    bool _alive = true;
    void* _waitingPool = nullptr;
    char _name[32]{};
    std::vector<UltWaitRecord> _waiterRecords;
};

struct alignas(64) RwLockShard {
    std::mutex mutex;
    std::unordered_map<void*, std::shared_ptr<UltReaderWriterLockState>> entries;
};

std::array<RwLockShard, RwLockShardCount> gLockShards;

std::size_t RwShardIndex(const void* key) {
    return (reinterpret_cast<std::uintptr_t>(key) >> 6) & (RwLockShardCount - 1);
}

int FindLock(void* rwlock, std::shared_ptr<UltReaderWriterLockState>& state) {
    if (rwlock == nullptr) {
        return ULT_ERROR_NULL;
    }
    auto& shard = gLockShards[RwShardIndex(rwlock)];
    std::lock_guard<std::mutex> lock(shard.mutex);
    const auto it = shard.entries.find(rwlock);
    if (it == shard.entries.end()) {
        return ULT_ERROR_STATE;
    }
    state = it->second;
    return ULT_OK;
}

bool HeldByCaller(const UltReaderWriterLockState& state) {
    return state._writing && state._writer == std::this_thread::get_id();
}

int Wait(UltReaderWriterLockState& state, std::unique_lock<std::mutex>& lock, bool writer, std::int32_t waitValue) {
    UltWaitRecord record;
    const bool tracked = CurrentWaitRecord(record, waitValue);
    if (tracked) state._waiterRecords.push_back(record);
    ++state._waiters;
    try {
        state._released.wait(lock, [&] { return !state._alive || (!state._writing && (!writer || state._readers == 0)); });
    } catch (...) {
        --state._waiters;
        if (tracked) RemoveWaitRecord(state._waiterRecords, record);
        throw;
    }
    --state._waiters;
    if (tracked) RemoveWaitRecord(state._waiterRecords, record);
    return state._alive ? ULT_OK : ULT_ERROR_STATE;
}

}

bool UltReaderWriterLocksWaitOn(void* pool) {
    for (auto& shard : gLockShards) {
        std::lock_guard<std::mutex> lock(shard.mutex);
        for (const auto& entry : shard.entries) {
            if (entry.second->_waitingPool != pool) continue;
            std::lock_guard<std::mutex> stateLock(entry.second->_mutex);
            if (entry.second->_waiters != 0) return true;
        }
    }
    return false;
}

void UltFinalizeReaderWriterLocks() {
    for (auto& shard : gLockShards) {
        std::lock_guard<std::mutex> lock(shard.mutex);
        for (const auto& entry : shard.entries) {
            std::lock_guard<std::mutex> stateLock(entry.second->_mutex);
            entry.second->_alive = false;
            entry.second->_released.notify_all();
        }
        shard.entries.clear();
    }
}

extern "C" {

int APS5_VABI sceUltReaderWriterLockOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    (void)buildVersion;
    return InitializeOptParam(optParam);
}

int APS5_VABI sceUltReaderWriterLockCreate(void* rwlock, const char* name, void* waitingQueueResourcePool, const UltOptParam* optParam, std::uint32_t buildVersion) {
    (void)optParam;
    (void)buildVersion;
    if (rwlock == nullptr) {
        return ULT_ERROR_NULL;
    }
    auto state = std::make_shared<UltReaderWriterLockState>();
    state->_waitingPool = waitingQueueResourcePool;
    if (!CopyUltName(state->_name, name)) return ULT_ERROR_NULL;
    struct Registration {
        void* rwlock;
        std::shared_ptr<UltReaderWriterLockState> state;
    } registration{rwlock, std::move(state)};
    return UltWithReaderWriterLockCreateLocks(
        waitingQueueResourcePool,
        [](void* context) -> int {
            auto& pending = *static_cast<Registration*>(context);
            auto& shard = gLockShards[RwShardIndex(pending.rwlock)];
            std::lock_guard<std::mutex> lock(shard.mutex);
            if (shard.entries.contains(pending.rwlock)) {
                return ULT_ERROR_STATE;
            }
            if (!ClearUltObject(pending.rwlock, 256)) return ULT_ERROR_NULL;
            shard.entries[pending.rwlock] = std::move(pending.state);
            return ULT_OK;
        },
        &registration);
}

int APS5_VABI sceUltReaderWriterLockDestroy(void* rwlock) {
    if (rwlock == nullptr) {
        return ULT_ERROR_NULL;
    }
    auto& shard = gLockShards[RwShardIndex(rwlock)];
    std::lock_guard<std::mutex> lock(shard.mutex);
    const auto it = shard.entries.find(rwlock);
    if (it == shard.entries.end()) {
        return ULT_ERROR_STATE;
    }
    const auto owner = it->second;
    auto& state = *owner;
    std::lock_guard<std::mutex> stateLock(state._mutex);
    if (state._readers != 0 || state._writing || state._waiters != 0) {
        return ULT_ERROR_BUSY;
    }
    state._alive = false;
    shard.entries.erase(it);
    return ULT_OK;
}

int APS5_VABI sceUltReaderWriterLockLockRead(void* rwlock) {
    std::shared_ptr<UltReaderWriterLockState> state;
    if (const int found = FindLock(rwlock, state); found != ULT_OK) return found;
    std::unique_lock<std::mutex> lock(state->_mutex);
    if (!state->_alive || HeldByCaller(*state)) {
        return ULT_ERROR_STATE;
    }
    if (state->_writing) {
        if (const int waited = Wait(*state, lock, false, 1); waited != ULT_OK) return waited;
    }
    ++state->_readers;
    return ULT_OK;
}

int APS5_VABI sceUltReaderWriterLockTryLockRead(void* rwlock) {
    std::shared_ptr<UltReaderWriterLockState> state;
    if (const int found = FindLock(rwlock, state); found != ULT_OK) return found;
    std::lock_guard<std::mutex> lock(state->_mutex);
    if (!state->_alive || HeldByCaller(*state)) {
        return ULT_ERROR_STATE;
    }
    if (state->_writing) {
        return ULT_ERROR_BUSY;
    }
    ++state->_readers;
    return ULT_OK;
}

int APS5_VABI sceUltReaderWriterLockUnlockRead(void* rwlock) {
    std::shared_ptr<UltReaderWriterLockState> state;
    if (const int found = FindLock(rwlock, state); found != ULT_OK) return found;
    std::lock_guard<std::mutex> lock(state->_mutex);
    if (!state->_alive || state->_readers == 0) {
        return ULT_ERROR_STATE;
    }
    if (--state->_readers == 0 && state->_waiters != 0) {
        state->_released.notify_all();
    }
    return ULT_OK;
}

int APS5_VABI sceUltReaderWriterLockLockWrite(void* rwlock) {
    std::shared_ptr<UltReaderWriterLockState> state;
    if (const int found = FindLock(rwlock, state); found != ULT_OK) return found;
    std::unique_lock<std::mutex> lock(state->_mutex);
    if (!state->_alive || HeldByCaller(*state)) {
        return ULT_ERROR_STATE;
    }
    if (state->_writing || state->_readers != 0) {
        if (const int waited = Wait(*state, lock, true, 2); waited != ULT_OK) return waited;
    }
    state->_ownerIdentity = UltCurrentOwnerIdentity_nid_no_patch();
    state->_writing = true;
    state->_writer = std::this_thread::get_id();
    return ULT_OK;
}

int APS5_VABI sceUltReaderWriterLockTryLockWrite(void* rwlock) {
    std::shared_ptr<UltReaderWriterLockState> state;
    if (const int found = FindLock(rwlock, state); found != ULT_OK) return found;
    std::lock_guard<std::mutex> lock(state->_mutex);
    if (!state->_alive || HeldByCaller(*state)) {
        return ULT_ERROR_STATE;
    }
    if (state->_writing || state->_readers != 0) {
        return ULT_ERROR_BUSY;
    }
    state->_ownerIdentity = UltCurrentOwnerIdentity_nid_no_patch();
    state->_writing = true;
    state->_writer = std::this_thread::get_id();
    return ULT_OK;
}

int APS5_VABI sceUltReaderWriterLockUnlockWrite(void* rwlock) {
    std::shared_ptr<UltReaderWriterLockState> state;
    if (const int found = FindLock(rwlock, state); found != ULT_OK) return found;
    std::lock_guard<std::mutex> lock(state->_mutex);
    if (!state->_alive || !HeldByCaller(*state)) {
        return ULT_ERROR_STATE;
    }
    const bool hasWaiters = state->_waiters != 0;
    state->_writing = false;
    state->_writer = {};
    state->_ownerIdentity = {};
    if (hasWaiters) {
        state->_released.notify_all();
    }
    return ULT_OK;
}

int APS5_VABI _sceUltReaderWriterLockOptParamInitialize(UltOptParam* optParam, std::uint32_t buildVersion) {
    return sceUltReaderWriterLockOptParamInitialize(optParam, buildVersion);
}

int APS5_VABI _sceUltReaderWriterLockCreate(void* rwlock, const char* name, void* waitingQueueResourcePool, const UltOptParam* optParam, std::uint32_t buildVersion) {
    return sceUltReaderWriterLockCreate(rwlock, name, waitingQueueResourcePool, optParam, buildVersion);
}

int APS5_VABI sceUltGetReaderWriterLockInfo(void* object, UltReaderWriterLockInfo* info, UltWaitingThreadInfo* waitingThreads, std::uint32_t capacity) {
    const UltRestoreErrno restore;
    if (object == nullptr || info == nullptr) return ULT_ERROR_NULL;
    if (waitingThreads == nullptr && capacity != 0) return ULT_ERROR_NULL;
    std::shared_ptr<UltReaderWriterLockState> state;
    if (const int found = FindLock(object, state); found != ULT_OK) return found;
    std::lock_guard<std::mutex> lock(state->_mutex);
    if (!state->_alive) return ULT_ERROR_STATE;
    if (const int status = ValidateWaitRecords(waitingThreads, capacity); status != ULT_OK) return status;
    UltReaderWriterLockInfo localInfo{};
    localInfo.size = sizeof(UltReaderWriterLockInfo);
    localInfo.object = object;
    std::memcpy(localInfo.name, state->_name, sizeof(localInfo.name));
    localInfo.waitingQueuePool = state->_waitingPool;
    localInfo.readers = state->_readers;
    localInfo.waitingThreads = state->_waiters;
    localInfo.lockType = state->_writing ? 2 : (state->_readers > 0 ? 1 : 0);
    localInfo.owner = state->_ownerIdentity.thread;
    localInfo.ownerType = state->_ownerIdentity.type;
    const std::size_t count = std::min<std::size_t>(capacity, state->_waiterRecords.size());
    return WriteUltInfoWithTrailing(info, localInfo, count > 0, [&] {
        return WriteWaitRecords(state->_waiterRecords, waitingThreads, capacity);
    });
}

}
