#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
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

int answers = 0;

void APS5_VABI Stop(void*) {
    WKRunLoopStopMain();
}

void APS5_VABI Finished(const void*, const void*, const void*, const void*) {
    WKRunLoopStopMain();
}

void APS5_VABI Presented(const void*, void*) {
    ++answers;
}

void AskAndLeave() {
    WKRunLoopInitializeMain();
    const void* configuration = WKPageConfigurationCreate();
    WKPageConfigurationSetContext(configuration, WKContextCreate());
    const void* page = WKViewGetPage(WKViewCreate(configuration));
    WKPageNavigationClientV3 client{};
    client.didFinishNavigation = &Finished;
    WKPageSetPageNavigationClient(page, &client.base);
    WKPageLoadHTMLString(page, WKStringCreateWithUTF8CString("<p>text"), nullptr);
    WKRunLoopRunMain();
    WKPageCallAfterNextPresentationUpdate(page, nullptr, &Presented);
    WKRunLoopCallOnMainThread(&Stop, nullptr);
    WKRunLoopRunMain();
    const RunLoop* loop = _ZN3WTF7RunLoop4mainEv();
    Require(answers == 1 && loop->schedules.size == 0 && loop->refCount == 2);
    WKPageCallAfterNextPresentationUpdate(page, nullptr, &Presented);
}

}

int main() {
    ProgramSdk::Install();
    std::thread(AskAndLeave).join();
    const RunLoop* loop = _ZN3WTF7RunLoop4mainEv();
    Require(loop && answers == 1 && loop->schedules.size == 1);
    const ScheduledTask* task = loop->schedules[0];
    Require(task->refCount == 2 && task->isActive && reinterpret_cast<const DispatchTimer*>(task->timer)->function);
    std::printf("presentation exit test passed\n");
    return 0;
}
