#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfRunLoopExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"

#include <cstdio>
#include <cstdlib>
#include <thread>

namespace {

using namespace NKWebKit::WtfAbi;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "check failed at line %d\n", line);
    std::fflush(stderr);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

int destroyedLoops = 0;
int deletedCallables = 0;

void APS5_VABI RecordDestruction(RunLoop*) {
    ++destroyedLoops;
}

const RunLoopVtable recordingVtable{RecordDestruction, RecordDestruction, _ZN3WTF7RunLoop8dispatchEONS_8FunctionIFvvEEE};

void APS5_VABI DeleteCallable(VoidCallableWrapper* self) {
    delete self;
    ++deletedCallables;
}

void APS5_VABI CallCallable(VoidCallableWrapper*) {
    Require(false);
}

const VoidCallableWrapperVtable callableVtable{nullptr, DeleteCallable, CallCallable};

void CallOnMainThread() {
    VoidFunction function{new VoidCallableWrapper{&callableVtable}};
    _ZN3WTF16callOnMainThreadEONS_8FunctionIFvvEEE(&function);
    Require(!function.callableWrapper);
}

void InitializeAndExit() {
    WKRunLoopInitializeMain();
    WKRunLoopInitializeMain();
    RunLoop* loop = _ZN3WTF7RunLoop4mainEv();
    Require(loop && loop == _ZN3WTF7RunLoop7currentEv() && loop->refCount == 2);
    Require(_ZN3WTF13isMainRunLoopEv() && _ZN3WTF12isMainThreadEv());
    loop->vtable = &recordingVtable;
    CallOnMainThread();
    Require(!loop->nextIteration.IsEmpty() && deletedCallables == 0);
}

}

int main() {
    ProgramSdk::Install();
    std::thread(InitializeAndExit).join();
    Require(destroyedLoops == 0 && deletedCallables == 1);
    RunLoop* loop = _ZN3WTF7RunLoop4mainEv();
    Require(loop && loop->refCount == 1 && !_ZN3WTF13isMainRunLoopEv());
    WKRunLoopStopMain();
    CallOnMainThread();
    Require(!loop->nextIteration.IsEmpty() && loop->pendingTasks && destroyedLoops == 0 && deletedCallables == 1);
    std::printf("WTF main run loop exit test passed\n");
    return 0;
}
