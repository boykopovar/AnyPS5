#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/include/WtfThreadFlagsExports.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include <atomic>
#include <cerrno>
#include <exception>
#include <future>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using NKWebKit::WtfAbi::VoidCallableWrapper;
using NKWebKit::WtfAbi::VoidFunction;

std::atomic<bool> s_mainThreadInitialized{false};

#ifdef _WIN32
DWORD MainThreadSlot() {
    static const DWORD slot = TlsAlloc();
    return slot;
}

void MarkMainThread() {
    if (MainThreadSlot() == TLS_OUT_OF_INDEXES || !TlsSetValue(MainThreadSlot(), &s_mainThreadInitialized)) {
        throw std::runtime_error("WTF::initializeMainThread: the main thread could not be recorded");
    }
}

bool IsMarkedMainThread() {
    return TlsGetValue(MainThreadSlot()) != nullptr;
}
#else
std::thread::id s_mainThreadId;

void MarkMainThread() {
    s_mainThreadId = std::this_thread::get_id();
}

bool IsMarkedMainThread() {
    return std::this_thread::get_id() == s_mainThreadId;
}
#endif

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

template<typename T>
T ReadGuest(const T* source, const char* caller) {
    T value{};
    const ErrnoGuard saved;
    if (!GuestCopyIn_nid_no_patch(&value, source, sizeof(value)))
        GuestFault_nid_no_patch(caller);
    return value;
}

template<typename T>
void WriteGuest(T* destination, const T& value, const char* caller) {
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(destination, &value, sizeof(value)))
        GuestFault_nid_no_patch(caller);
}

struct MainTask {
    VoidCallableWrapper* callableWrapper = nullptr;
    const char* caller = nullptr;
    std::promise<void> completion;

    MainTask() = default;
    MainTask(const MainTask&) = delete;
    MainTask& operator=(const MainTask&) = delete;

    ~MainTask() {
        DestroyCallable();
    }

    void DestroyCallable() {
        if (VoidCallableWrapper* wrapper = std::exchange(callableWrapper, nullptr)) {
            const char* const name = caller ? caller : __func__;
            const auto* const vtable = ReadGuest(&wrapper->vtable, name);
            if (!vtable) GuestFault_nid_no_patch(name);
            const auto deletingDestructor = ReadGuest(&vtable->deletingDestructor, name);
            if (!deletingDestructor) GuestFault_nid_no_patch(name);
            deletingDestructor(wrapper);
        }
    }
};

VoidCallableWrapper* RequireCallable(const VoidFunction* function, const char* caller) {
    if (!function) {
        throw std::invalid_argument("null WTF::Function reference");
    }
    VoidCallableWrapper* const wrapper = ReadGuest(&function->callableWrapper, caller);
    if (!wrapper) {
        throw std::invalid_argument("null WTF::Function");
    }
    return wrapper;
}

VoidCallableWrapper* TakeCallable(VoidFunction* function, const char* caller) {
    VoidCallableWrapper* callableWrapper = RequireCallable(function, caller);
    VoidCallableWrapper* const nullWrapper = nullptr;
    WriteGuest(&function->callableWrapper, nullWrapper, caller);
    return callableWrapper;
}

void RunMainTask(MainTask& task) {
    std::exception_ptr failure;
    try {
        const char* const name = task.caller ? task.caller : __func__;
        const auto* const vtable = ReadGuest(&task.callableWrapper->vtable, name);
        if (!vtable) GuestFault_nid_no_patch(name);
        const auto call = ReadGuest(&vtable->call, name);
        if (!call) GuestFault_nid_no_patch(name);
        call(task.callableWrapper);
    } catch (...) {
        failure = std::current_exception();
    }
    task.DestroyCallable();
    if (failure) {
        task.completion.set_exception(failure);
    } else {
        task.completion.set_value();
    }
}

void DispatchToMain(VoidFunction* function, const char* caller) {
    RequireCallable(function, caller);
    _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE(_ZN3WTF7RunLoop4mainEv(), function);
}

void CallOnMainAndWait(VoidFunction* function, bool isMain, const char* caller) {
    if (isMain) {
        VoidCallableWrapper* callableWrapper = RequireCallable(function, caller);
        const auto* const vtable = ReadGuest(&callableWrapper->vtable, caller);
        if (!vtable) GuestFault_nid_no_patch(caller);
        const auto call = ReadGuest(&vtable->call, caller);
        if (!call) GuestFault_nid_no_patch(caller);
        call(callableWrapper);
        return;
    }
    RequireCallable(function, caller);
    auto task = std::make_shared<MainTask>();
    task->caller = caller;
    std::future<void> finished = task->completion.get_future();
    task->callableWrapper = TakeCallable(function, caller);
    NKWebKit::DispatchOnMainRunLoop([task = std::move(task)] { RunMainTask(*task); });
    finished.get();
}

}

extern "C" {

void APS5_VABI _ZN3WTF20initializeMainThreadEv() {
    [[maybe_unused]] static const bool initialized = [] {
        NKWebKit::WtfAbi::InitializeMainRunLoop();
        MarkMainThread();
        s_mainThreadInitialized.store(true, std::memory_order_release);
        return true;
    }();
}

bool APS5_VABI _ZN3WTF12isMainThreadEv() {
    if (!s_mainThreadInitialized.load(std::memory_order_acquire)) {
        return false;
    }
    return IsMarkedMainThread();
}

bool APS5_VABI _ZN3WTF13isMainRunLoopEv() {
    return NKWebKit::WtfAbi::IsMainRunLoop();
}

bool APS5_VABI _ZN3WTF22isMainThreadOrGCThreadEv() {
    return _ZN3WTF6Thread13mayBeGCThreadEv() || _ZN3WTF12isMainThreadEv();
}

void APS5_VABI _ZN3WTF16callOnMainThreadEONS_8FunctionIFvvEEE(VoidFunction* function) {
    DispatchToMain(function, __func__);
}

void APS5_VABI _ZN3WTF17callOnMainRunLoopEONS_8FunctionIFvvEEE(VoidFunction* function) {
    DispatchToMain(function, __func__);
}

void APS5_VABI _ZN3WTF23callOnMainThreadAndWaitEONS_8FunctionIFvvEEE(VoidFunction* function) {
    CallOnMainAndWait(function, _ZN3WTF12isMainThreadEv(), __func__);
}

void APS5_VABI _ZN3WTF24callOnMainRunLoopAndWaitEONS_8FunctionIFvvEEE(VoidFunction* function) {
    CallOnMainAndWait(function, _ZN3WTF13isMainRunLoopEv(), __func__);
}

}
