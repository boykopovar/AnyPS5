#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"

#include <utility>

namespace {

using NKWebKit::WtfAbi::VoidCallableWrapper;
using NKWebKit::WtfAbi::VoidCallableWrapperVtable;
using NKWebKit::WtfAbi::VoidFunction;

struct HostCallable : VoidCallableWrapper {
    HostCallable(const VoidCallableWrapperVtable& table, std::function<void()> body) : VoidCallableWrapper{&table}, task(std::move(body)) {}

    std::function<void()> task;
};

void APS5_VABI CompleteDestructor_nid_no_patch(VoidCallableWrapper* self) {
    static_cast<HostCallable*>(self)->~HostCallable();
}

void APS5_VABI DeletingDestructor_nid_no_patch(VoidCallableWrapper* self) {
    delete static_cast<HostCallable*>(self);
}

void APS5_VABI Call_nid_no_patch(VoidCallableWrapper* self) {
    static_cast<HostCallable*>(self)->task();
}

const VoidCallableWrapperVtable callableVtable{&CompleteDestructor_nid_no_patch, &DeletingDestructor_nid_no_patch, &Call_nid_no_patch};

struct OwnedFunction {
    explicit OwnedFunction(std::function<void()> task) : function{new HostCallable(callableVtable, std::move(task))} {}
    OwnedFunction(const OwnedFunction&) = delete;
    OwnedFunction& operator=(const OwnedFunction&) = delete;
    ~OwnedFunction() { delete static_cast<HostCallable*>(function.callableWrapper); }

    VoidFunction function;
};

}

namespace NKWebKit {

void DispatchOnMainRunLoop(std::function<void()> task) {
    OwnedFunction owned(std::move(task));
    _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE(_ZN3WTF7RunLoop4mainEv(), &owned.function);
}

}  // namespace NKWebKit

extern "C" {

void APS5_VABI WKRunLoopInitializeMain() {
    _ZN3WTF20initializeMainThreadEv();
}

void APS5_VABI WKRunLoopRunMain() {
    auto* loop = _ZN3WTF7RunLoop7currentEv();
    if (!loop->currentIteration.IsEmpty()) NKWebKit::WtfAbi::WakeUpRunLoop(*loop);
    _ZN3WTF7RunLoop3runEv();
}

void APS5_VABI WKRunLoopStopMain() {
    _ZN3WTF7RunLoop4stopEv(_ZN3WTF7RunLoop4mainEv());
}

void APS5_VABI WKRunLoopCallOnMainThread(WKRunLoopFunction function, void* context) {
    if (function) NKWebKit::DispatchOnMainRunLoop([function, context] { function(context); });
}

}
