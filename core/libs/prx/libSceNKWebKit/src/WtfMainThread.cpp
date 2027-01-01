#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/include/WtfThreadFlagsExports.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include <atomic>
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

struct MainTask {
    VoidCallableWrapper* callableWrapper = nullptr;
    std::promise<void> completion;

    MainTask() = default;
    MainTask(const MainTask&) = delete;
    MainTask& operator=(const MainTask&) = delete;

    ~MainTask() {
        DestroyCallable();
    }

    void DestroyCallable() {
        if (VoidCallableWrapper* wrapper = std::exchange(callableWrapper, nullptr)) {
            wrapper->vtable->deletingDestructor(wrapper);
        }
    }
};

VoidCallableWrapper* RequireCallable(const VoidFunction* function) {
    if (!function) {
        throw std::invalid_argument("null WTF::Function reference");
    }
    if (!function->callableWrapper) {
        throw std::invalid_argument("null WTF::Function");
    }
    return function->callableWrapper;
}

VoidCallableWrapper* TakeCallable(VoidFunction* function) {
    VoidCallableWrapper* callableWrapper = RequireCallable(function);
    function->callableWrapper = nullptr;
    return callableWrapper;
}

void RunMainTask(MainTask& task) {
    std::exception_ptr failure;
    try {
        task.callableWrapper->vtable->call(task.callableWrapper);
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

void DispatchToMain(VoidFunction* function) {
    RequireCallable(function);
    _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE(_ZN3WTF7RunLoop4mainEv(), function);
}

void CallOnMainAndWait(VoidFunction* function, bool isMain) {
    if (isMain) {
        VoidCallableWrapper* callableWrapper = RequireCallable(function);
        callableWrapper->vtable->call(callableWrapper);
        return;
    }
    RequireCallable(function);
    auto task = std::make_shared<MainTask>();
    std::future<void> finished = task->completion.get_future();
    task->callableWrapper = TakeCallable(function);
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
    DispatchToMain(function);
}

void APS5_VABI _ZN3WTF17callOnMainRunLoopEONS_8FunctionIFvvEEE(VoidFunction* function) {
    DispatchToMain(function);
}

void APS5_VABI _ZN3WTF23callOnMainThreadAndWaitEONS_8FunctionIFvvEEE(VoidFunction* function) {
    CallOnMainAndWait(function, _ZN3WTF12isMainThreadEv());
}

void APS5_VABI _ZN3WTF24callOnMainRunLoopAndWaitEONS_8FunctionIFvvEEE(VoidFunction* function) {
    CallOnMainAndWait(function, _ZN3WTF13isMainRunLoopEv());
}

}
