#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include <cstddef>
#ifndef _UNWIND_H
#define _UNWIND_H
#endif

#include "prx/libc/include/specifics/itanium/CxxAbi.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <typeinfo>
#include <new>
#include <ios>
#include <locale>
#include <regex>
#include <functional>
#include <mutex>
#include <condition_variable>
#include <unordered_set>
#include <memory>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

namespace {

constexpr std::size_t ReaderShardCount = 64;

struct alignas(64) ReaderShard {
    std::mutex mutex;
};

class DistributedReadWriteSync {
public:
    std::unique_lock<std::mutex> LockRead() {
        return std::unique_lock(shards[ThreadSlot()].mutex);
    }

    std::array<std::unique_lock<std::mutex>, ReaderShardCount> LockWrite() {
        std::array<std::unique_lock<std::mutex>, ReaderShardCount> locks;
        for (std::size_t i = 0; i < ReaderShardCount; ++i)
            locks[i] = std::unique_lock(shards[i].mutex);
        return locks;
    }

private:
    static std::size_t ThreadSlot() {
#ifdef _WIN32
        std::size_t id = static_cast<std::size_t>(GetCurrentThreadId());
        id ^= id >> 16;
        id *= 0x45d9f3bu;
        id ^= id >> 16;
        return id % ReaderShardCount;
#else
        static std::atomic<std::size_t> nextSlot{0};
        thread_local const std::size_t slot = nextSlot.fetch_add(1, std::memory_order_relaxed) % ReaderShardCount;
        return slot;
#endif
    }

    std::array<ReaderShard, ReaderShardCount> shards;
};

}

extern "C" {

void* APS5_VABI __cxa_demangle_nid_postfix(const char* mangled, char* buf, std::size_t* len, int* status) {
    const auto report = [status](int value) -> void* {
        if (status != nullptr) GuestCopyOut_nid_no_patch(status, &value, sizeof(value));
        return nullptr;
    };
    if (mangled == nullptr || (buf != nullptr && len == nullptr)) return report(-3);
    std::size_t capacity = 0;
    if (buf != nullptr && !GuestCopyIn_nid_no_patch(&capacity, len, sizeof(capacity))) return report(-3);

    int nativeStatus = 0;
    std::unique_ptr<char, decltype(&std::free)> nativeResult(
        abi::__cxa_demangle(mangled, nullptr, nullptr, &nativeStatus), &std::free);
    if (!nativeResult) return report(nativeStatus);

    const std::size_t required = std::strlen(nativeResult.get()) + 1;
    char* result = buf;
    bool updateLength = false;
    bool allocated = false;
    try {
        if (result == nullptr) {
            result = static_cast<char*>(ApplicationHeapAllocate_nid_no_patch(required));
            allocated = true;
            updateLength = len != nullptr;
        } else if (capacity < required) {
            result = static_cast<char*>(ApplicationHeapReallocate_nid_no_patch(result, required));
            updateLength = true;
        }
    } catch (const std::bad_alloc&) {
        return report(-1);
    }

    if (!GuestCopyOut_nid_no_patch(result, nativeResult.get(), required)) return report(-3);
    if (updateLength && !GuestCopyOut_nid_no_patch(len, &required, sizeof(required))) {
        if (allocated) ApplicationHeapFree_nid_no_patch(result);
        return report(-3);
    }
    report(0);
    return result;
}

int APS5_VABI __cxa_thread_atexit_impl_nid_postfix(void (APS5_VABI *func)(void*), void* arg, void* dso) {
#ifdef _WIN32
    dso = nullptr;
#endif
    struct ThreadAtexitContext {
        void (APS5_VABI *destructor)(void*);
        void* object;
    };
    auto* context = new (std::nothrow) ThreadAtexitContext{func, arg};
    if (context == nullptr)
        return -1;
    const auto run = [](void* opaque) {
        auto* context = static_cast<ThreadAtexitContext*>(opaque);
        const auto destructor = context->destructor;
        void* object = context->object;
        delete context;
        destructor(object);
    };
#ifdef __APPLE__
    __cxxabiv1::__cxa_thread_atexit(run, context, dso);
    return 0;
#else
    const int result = __cxxabiv1::__cxa_thread_atexit(run, context, dso);
    if (result != 0)
        delete context;
    return result;
#endif
}

int APS5_VABI __cxa_thread_atexit_nid_postfix(void (APS5_VABI *func)(void*), void* arg, void* dso) {
    return __cxa_thread_atexit_impl_nid_postfix(func, arg, dso);
}

int APS5_VABI LibcInternalExtCxaThreadAtexit_nid_postfix(void (APS5_VABI *destructor)(void*), void* object, void* module_id) {
    return __cxa_thread_atexit_impl_nid_postfix(destructor, object, module_id);
}

const std::error_category* APS5_VABI IostreamCategory_nid_no_patch() { return &std::iostream_category(); }

const std::error_category* APS5_VABI _ZSt17iostream_categoryv_nid_postfix() { return IostreamCategory_nid_no_patch(); }

int APS5_VABI _ZSt13_Execute_onceRSt9once_flagPFiPvS1_PS1_ES1__nid_postfix(
    int* flag, int (APS5_VABI *callback)(void*, void*, void**), void* arg
) {
    if (flag == nullptr) return 1;
    const int savedErrno = errno;
    const auto readFlag = [flag](int& value) {
        const int current = errno;
        const bool readable = GuestCopyIn_nid_no_patch(&value, flag, sizeof(value));
        errno = current;
        return readable;
    };
    const auto writeFlag = [flag](int value) {
        const int current = errno;
        const bool writable = GuestCopyOut_nid_no_patch(flag, &value, sizeof(value));
        errno = current;
        return writable;
    };
    int value = 0;
    static DistributedReadWriteSync readWriteSync;
    {
        const auto readLock = readWriteSync.LockRead();
        if (!readFlag(value) || value != 0) return 1;
    }
    static std::mutex mutex;
    static std::condition_variable changed;
    static std::unordered_set<int*> running;
    std::unique_lock lock(mutex);
    bool readable = false;
    changed.wait(lock, [&] {
        readable = readFlag(value);
        return !readable || value != 0 || !running.contains(flag);
    });
    errno = savedErrno;
    if (!readable || value != 0) return 1;
    bool writable = false;
    {
        const auto writeLocks = readWriteSync.LockWrite();
        writable = writeFlag(0);
    }
    if (!writable) return 1;
    running.insert(flag);
    lock.unlock();
    bool initialized;
    try {
        initialized = callback(nullptr, arg, nullptr) != 0;
    } catch (...) {
        lock.lock();
        running.erase(flag);
        changed.notify_all();
        throw;
    }
    lock.lock();
    if (initialized) {
        try {
            const auto writeLocks = readWriteSync.LockWrite();
            writeFlag(1);
        } catch (...) {
            running.erase(flag);
            changed.notify_all();
            throw;
        }
    }
    running.erase(flag);
    changed.notify_all();
    return initialized ? 1 : 0;
}

void APS5_VABI _ZNSt3__111__call_onceERVmPvPFvS2_E_nid_postfix(
    std::uint64_t* flag, void* argument, void (APS5_VABI *callback)(void*)
) {
    if (flag == nullptr) throw std::invalid_argument("call_once flag is null");
    static DistributedReadWriteSync readWriteSync;
    {
        const auto readLock = readWriteSync.LockRead();
        std::uint64_t fastState = 0;
        const int fastSavedErrno = errno;
        const bool fastReadable = GuestCopyIn_nid_no_patch(&fastState, flag, sizeof(fastState));
        errno = fastSavedErrno;
        if (!fastReadable) throw std::invalid_argument("call_once flag is unreadable");
        if (fastState != 0 && fastState != 1) return;
    }
    static std::mutex mutex;
    static std::condition_variable changed;
    std::unique_lock lock(mutex);
    for (;;) {
        std::uint64_t state = 0;
        const int savedErrno = errno;
        const bool readable = GuestCopyIn_nid_no_patch(&state, flag, sizeof(state));
        errno = savedErrno;
        if (!readable) throw std::invalid_argument("call_once flag is unreadable");
        if (state == 1) {
            changed.wait(lock);
            continue;
        }
        if (state != 0) return;
        if (callback == nullptr) throw std::invalid_argument("call_once callback is null");
        const std::uint64_t pending = 1;
        bool pendingWritten = false;
        {
            const auto writeLocks = readWriteSync.LockWrite();
            pendingWritten = GuestCopyOut_nid_no_patch(flag, &pending, sizeof(pending));
        }
        if (!pendingWritten)
            throw std::invalid_argument("call_once flag is unwritable");
        lock.unlock();
        try {
            callback(argument);
        } catch (...) {
            lock.lock();
            {
                const auto writeLocks = readWriteSync.LockWrite();
                const std::uint64_t unset = 0;
                GuestCopyOut_nid_no_patch(flag, &unset, sizeof(unset));
            }
            lock.unlock();
            changed.notify_all();
            throw;
        }
        lock.lock();
        bool written = false;
        {
            const auto writeLocks = readWriteSync.LockWrite();
            const std::uint64_t complete = UINT64_MAX;
            written = GuestCopyOut_nid_no_patch(flag, &complete, sizeof(complete));
            if (!written) {
                const std::uint64_t unset = 0;
                GuestCopyOut_nid_no_patch(flag, &unset, sizeof(unset));
            }
        }
        lock.unlock();
        changed.notify_all();
        if (!written) throw std::invalid_argument("call_once flag is unwritable");
        return;
    }
}

}
