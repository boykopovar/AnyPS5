#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/exceptions/Runtime.hpp"
#include <cstddef>
#ifndef _UNWIND_H
#define _UNWIND_H
#endif

#include "prx/libc/include/specifics/itanium/CxxAbi.hpp"
#include <cerrno>
#include <chrono>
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
#include <utility>

#include "prx/libc/include/General.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/Shutdown.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace {

struct ThreadAtexitContext {
    void (APS5_VABI *destructor)(void*);
    void* object;
    ThreadAtexitContext* previous;
    bool listed;
};

#ifdef _WIN32
DWORD NewestThreadAtexitSlot() {
    static const DWORD slot = TlsAlloc();
    if (slot == TLS_OUT_OF_INDEXES) throw std::runtime_error("__cxa_thread_atexit: thread slot allocation failed");
    return slot;
}

ThreadAtexitContext* ExchangeNewestThreadAtexit(ThreadAtexitContext* context) {
    const DWORD savedError = GetLastError();
    const DWORD slot = NewestThreadAtexitSlot();
    auto* const newest = static_cast<ThreadAtexitContext*>(TlsGetValue(slot));
    if (!TlsSetValue(slot, context)) throw std::runtime_error("__cxa_thread_atexit: thread slot registration failed");
    SetLastError(savedError);
    return newest;
}
#else
thread_local ThreadAtexitContext* newestThreadAtexit = nullptr;

ThreadAtexitContext* ExchangeNewestThreadAtexit(ThreadAtexitContext* context) {
    return std::exchange(newestThreadAtexit, context);
}
#endif

void RunThreadAtexit(void* opaque) {
    const std::unique_ptr<ThreadAtexitContext> context(static_cast<ThreadAtexitContext*>(opaque));
    if (!context->destructor) return;
    if (context->listed) {
        auto* const newest = ExchangeNewestThreadAtexit(context->previous);
        if (newest != context.get()) ExchangeNewestThreadAtexit(newest);
    }
    context->destructor(context->object);
}

ThreadAtexitContext* RegisterThreadAtexit(void (APS5_VABI *destructor)(void*), void* object, void* dso) {
#ifdef _WIN32
    dso = nullptr;
#endif
    auto* const context = new (std::nothrow) ThreadAtexitContext{destructor, object, nullptr, false};
    if (!context) return nullptr;
#ifdef __APPLE__
    __cxxabiv1::__cxa_thread_atexit(RunThreadAtexit, context, dso);
#else
    if (__cxxabiv1::__cxa_thread_atexit(RunThreadAtexit, context, dso) != 0) {
        delete context;
        return nullptr;
    }
#endif
    return context;
}

void WaitForInitializer(std::condition_variable& changed, std::unique_lock<std::mutex>& lock) {
    constexpr auto Slice = std::chrono::milliseconds(10);
    changed.wait_for(lock, Slice);
    lock.unlock();
    ReapRaisedDeliveries_nid_no_patch();
    lock.lock();
}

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
    auto* const context = RegisterThreadAtexit(func, arg, dso);
    if (!context) return -1;
    context->previous = ExchangeNewestThreadAtexit(context);
    context->listed = true;
    return 0;
}

int HostThreadAtexit_nid_no_patch(void (APS5_VABI *destructor)(void*), void* object) {
    return RegisterThreadAtexit(destructor, object, nullptr) ? 0 : -1;
}

void LibcRunThreadAtexit_nid_no_patch() {
    while (auto* const context = ExchangeNewestThreadAtexit(nullptr)) {
        ExchangeNewestThreadAtexit(context->previous);
        if (const auto destructor = std::exchange(context->destructor, nullptr)) destructor(context->object);
    }
}

int APS5_VABI __cxa_thread_atexit_nid_postfix(void (APS5_VABI *func)(void*), void* arg, void* dso) {
    return __cxa_thread_atexit_impl_nid_postfix(func, arg, dso);
}

int APS5_VABI LibcInternalExtCxaThreadAtexit_nid_postfix(void (APS5_VABI *destructor)(void*), void* object, void* module_id) {
    return __cxa_thread_atexit_impl_nid_postfix(destructor, object, module_id);
}

int APS5_VABI _ZSt13_Execute_onceRSt9once_flagPFiPvS1_PS1_ES1__nid_no_patch(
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
    if (!readFlag(value)) return 1;
    static std::mutex mutex;
    static std::condition_variable changed;
    static std::unordered_set<int*> running;
    std::unique_lock lock(mutex);
    bool readable = false;
    for (;;) {
        readable = readFlag(value);
        if (!readable || value != 0 || !running.contains(flag)) break;
        WaitForInitializer(changed, lock);
    }
    errno = savedErrno;
    if (!readable || value != 0) return 1;
    if (!writeFlag(0)) return 1;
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

int APS5_VABI _ZSt13_Execute_onceRSt9once_flagPFiPvS1_PS1_ES1__nid_postfix(int* flag, int (APS5_VABI *callback)(void*, void*, void**), void* arg) {
    return _ZSt13_Execute_onceRSt9once_flagPFiPvS1_PS1_ES1__nid_no_patch(flag, callback, arg);
}

void APS5_VABI _ZNSt3__111__call_onceERVmPvPFvS2_E_nid_postfix(
    std::uint64_t* flag, void* argument, void (APS5_VABI *callback)(void*)
) {
    if (flag == nullptr) throw std::invalid_argument("call_once flag is null");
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
            WaitForInitializer(changed, lock);
            continue;
        }
        if (state != 0) return;
        if (callback == nullptr) throw std::invalid_argument("call_once callback is null");
        const std::uint64_t pending = 1;
        if (!GuestCopyOut_nid_no_patch(flag, &pending, sizeof(pending)))
            throw std::invalid_argument("call_once flag is unwritable");
        lock.unlock();
        try {
            callback(argument);
        } catch (...) {
            lock.lock();
            const std::uint64_t unset = 0;
            GuestCopyOut_nid_no_patch(flag, &unset, sizeof(unset));
            lock.unlock();
            changed.notify_all();
            throw;
        }
        lock.lock();
        const std::uint64_t complete = UINT64_MAX;
        const bool written = GuestCopyOut_nid_no_patch(flag, &complete, sizeof(complete));
        if (!written) {
            const std::uint64_t unset = 0;
            GuestCopyOut_nid_no_patch(flag, &unset, sizeof(unset));
        }
        lock.unlock();
        changed.notify_all();
        if (!written) throw std::invalid_argument("call_once flag is unwritable");
        return;
    }
}

}
