#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/RunLoop.hpp"
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

namespace {

void Require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "libSceNKWebKit main run loop: %s\n", what);
    std::abort();
}

void APS5_VABI Stop(void* context) {
    *static_cast<std::thread::id*>(context) = std::this_thread::get_id();
    WKRunLoopStopMain();
}

struct FailsWhenDestroyed {
    ~FailsWhenDestroyed() {
        std::fputs("libSceNKWebKit main run loop: a waiting task was destroyed at exit\n", stderr);
        std::_Exit(1);
    }
};

}  // namespace

int main() {
    Require(!_ZN3WTF12isMainThreadEv(), "a main thread exists before WebKit is used");
    const auto* text = WKStringCreateWithUTF8CString("x");
    Require(_ZN3WTF12isMainThreadEv(), "the thread that creates the first object is not the main thread");

    std::thread::id ranOn;
    WKRunLoopCallOnMainThread(&Stop, &ranOn);
    std::string refusal;
    bool otherIsMain = true;
    std::thread([&] {
        WKRelease(WKStringCreateWithUTF8CString("y"));
        WKRunLoopInitializeMain();
        otherIsMain = _ZN3WTF12isMainThreadEv();
        try {
            WKRunLoopRunMain();
        } catch (const std::runtime_error& error) {
            refusal = error.what();
        }
    }).join();
    Require(!otherIsMain, "a second thread became the main thread");
    Require(refusal == "WKRunLoopRunMain: the run loop of another thread than the main thread not implemented", "a second thread ran the main run loop");
    Require(ranOn == std::thread::id(), "a second thread took a task of the main run loop");
    WKRunLoopRunMain();
    Require(ranOn == std::this_thread::get_id(), "the main thread did not run the waiting task");
    WKRelease(text);
    NKWebKit::DispatchOnMainRunLoop([] { throw std::runtime_error("a task fails"); });
    NKWebKit::DispatchOnMainRunLoop([held = std::make_shared<FailsWhenDestroyed>()] {});
    std::string failure;
    try {
        WKRunLoopRunMain();
    } catch (const std::runtime_error& error) {
        failure = error.what();
    }
    Require(failure == "a task fails", "the error of a task did not leave the run loop");
    NKWebKit::DispatchOnMainRunLoop([held = std::make_shared<FailsWhenDestroyed>()] {});
}
