#include "SceTypes.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include "prx/libkernel/File/include/File.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <thread>

extern "C" void EqueueMeasureFileEnteredForTests_nid_no_patch(void (*hook)(int descriptor));
extern "C" void EqueueMeasureWaitEnteredForTests_nid_no_patch(void (*hook)(int descriptor));

namespace {

constexpr int SigUsr1 = 30;
constexpr auto Limit = std::chrono::seconds(5);

void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

struct Worker {
    Pthread thread = nullptr;
    KernelEqueue eq = 0;
    int fd = -1;
    std::atomic<bool> started{false};
    std::atomic<bool> done{false};
    std::atomic<int> result{99};
};

std::atomic<bool> handlerEntered{false};
std::atomic<bool> handlerMayExit{false};
std::atomic<bool> measureEntered{false};
std::atomic<bool> measureMayExit{false};
std::atomic<int> measureWaitEntered{0};
std::atomic<int> targetFd{-1};

void Await(const std::atomic<bool>& flag, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!flag.load()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void AwaitCount(const std::atomic<int>& count, int expected, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (count.load() < expected) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

void APS5_VABI ExitingHandler(int, void*) {
    handlerEntered.store(true);
    while (!handlerMayExit.load()) scePthreadYield();
    scePthreadExit(nullptr);
}

void MeasureHook(int descriptor) {
    if (descriptor != targetFd.load()) return;
    if (measureEntered.exchange(true)) return;
    while (!measureMayExit.load()) sceKernelUsleep_nid_postfix(1000);
}

void MeasureWaitHook(int descriptor) {
    if (descriptor != targetFd.load()) return;
    measureWaitEntered.fetch_add(1);
}

void* APS5_VABI Measurer(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    KernelEvent event{};
    int count = 0;
    KernelUseconds timeout = 0;
    worker.started.store(true);
    worker.result.store(sceKernelWaitEqueue(worker.eq, &event, 1, &count, &timeout));
    worker.done.store(true);
    return nullptr;
}

void* APS5_VABI Closer(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    worker.started.store(true);
    worker.result.store(sceKernelClose(worker.fd));
    worker.done.store(true);
    return nullptr;
}

void RaiseAndExit(Pthread thread, const std::atomic<bool>& doneFlag, const char* what) {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    Check(sceKernelRaiseException(thread, SigUsr1) == 0, "raise");
    Await(handlerEntered, what);
    Check(!doneFlag.load(), "wait ended before handler ran");
    handlerMayExit.store(true);
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!thread->_finished.load()) {
        Check(std::chrono::steady_clock::now() < deadline, "thread did not exit from handler");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    Check(scePthreadJoin(thread, nullptr) == 0, "join exiting thread");
}

struct TempFile {
    std::filesystem::path path;
    int fd = -1;

    explicit TempFile(const char* name) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::string(name) + "-" + std::to_string(stamp);
        {
            std::ofstream stream(path, std::ios::binary);
            stream << "abc";
            Check(static_cast<bool>(stream), "write temp file");
        }
        const std::string pathString = path.string();
        fd = sceKernelOpen(pathString.c_str(), 0, 0);
        Check(fd >= 0, "open temp file");
    }

    ~TempFile() {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
};

void ResetFlags(int fd) {
    handlerEntered.store(false);
    handlerMayExit.store(false);
    measureEntered.store(false);
    measureMayExit.store(false);
    measureWaitEntered.store(0);
    targetFd.store(fd);
}

void TestCloseExit() {
    TempFile file("anyps5-equeue-close-exit");
    ResetFlags(file.fd);
    KernelEqueue eq = 0;
    Check(sceKernelCreateEqueue(&eq, "close exit") == 0, "create equeue");
    const std::weak_ptr<KernelEqueuePrivate> weak = EqueuePin_nid_postfix(eq);
    Check(!weak.expired(), "pin equeue");
    Check(sceKernelAddReadEvent(eq, file.fd, 1, nullptr) == 0, "add read event");
    EqueueMeasureFileEnteredForTests_nid_no_patch(&MeasureHook);
    EqueueMeasureWaitEnteredForTests_nid_no_patch(&MeasureWaitHook);

    Worker measurer, exitingCloser, liveCloser;
    measurer.eq = exitingCloser.eq = liveCloser.eq = eq;
    measurer.fd = exitingCloser.fd = liveCloser.fd = file.fd;

    Check(scePthreadCreate(&measurer.thread, nullptr, Measurer, &measurer, "measurer") == 0, "create measurer");
    Await(measurer.started, "measurer did not start");
    Await(measureEntered, "measurer did not enter MeasureFiles");
    EqueueMeasureFileEnteredForTests_nid_no_patch(nullptr);

    Check(scePthreadCreate(&exitingCloser.thread, nullptr, Closer, &exitingCloser, "exiting closer") == 0, "create exiting closer");
    Await(exitingCloser.started, "exiting closer did not start");
    AwaitCount(measureWaitEntered, 1, "exiting closer did not enter m_measured wait");
    Check(!exitingCloser.done.load(), "exiting closer returned during measure");

    Check(scePthreadCreate(&liveCloser.thread, nullptr, Closer, &liveCloser, "live closer") == 0, "create live closer");
    Await(liveCloser.started, "live closer did not start");
    AwaitCount(measureWaitEntered, 2, "live closer did not enter m_measured wait");
    EqueueMeasureWaitEnteredForTests_nid_no_patch(nullptr);
    Check(!liveCloser.done.load(), "live closer returned during measure");

    RaiseAndExit(exitingCloser.thread, exitingCloser.done, "handler did not run in close wait");
    Check(!liveCloser.done.load(), "live closer returned before measure ended");

    measureMayExit.store(true);
    Await(measurer.done, "measurer did not finish");
    Check(scePthreadJoin(measurer.thread, nullptr) == 0, "join measurer");
    Await(liveCloser.done, "live closer did not finish");
    Check(scePthreadJoin(liveCloser.thread, nullptr) == 0, "join live closer");
    Check(liveCloser.result.load() == 0, "live closer failed");
    Check(sceKernelDeleteEqueue(eq) == 0, "delete equeue");
    Check(weak.expired(), "equeue was not destroyed after exiting closer");
}

void TestMeasureExit() {
    TempFile file("anyps5-equeue-measure-exit");
    ResetFlags(file.fd);
    KernelEqueue eq = 0;
    Check(sceKernelCreateEqueue(&eq, "measure exit") == 0, "create equeue");
    Check(sceKernelAddReadEvent(eq, file.fd, 1, nullptr) == 0, "add read event");
    EqueueMeasureFileEnteredForTests_nid_no_patch(&MeasureHook);
    EqueueMeasureWaitEnteredForTests_nid_no_patch(&MeasureWaitHook);

    Worker measurer, liveCloser;
    measurer.eq = liveCloser.eq = eq;
    measurer.fd = liveCloser.fd = file.fd;

    Check(scePthreadCreate(&measurer.thread, nullptr, Measurer, &measurer, "measurer") == 0, "create measurer");
    Await(measurer.started, "measurer did not start");
    Await(measureEntered, "measurer did not enter MeasureFiles");
    EqueueMeasureFileEnteredForTests_nid_no_patch(nullptr);

    Check(scePthreadCreate(&liveCloser.thread, nullptr, Closer, &liveCloser, "live closer") == 0, "create live closer");
    Await(liveCloser.started, "live closer did not start");
    AwaitCount(measureWaitEntered, 1, "live closer did not enter m_measured wait");
    EqueueMeasureWaitEnteredForTests_nid_no_patch(nullptr);
    Check(!liveCloser.done.load(), "live closer returned during measure");

    RaiseAndExit(measurer.thread, measurer.done, "handler did not run in measure wait");
    Await(liveCloser.done, "live closer did not wake after measurer exited");
    Check(scePthreadJoin(liveCloser.thread, nullptr) == 0, "join live closer");
    Check(liveCloser.result.load() == 0, "live closer failed after measurer exited");
    Check(sceKernelDeleteEqueue(eq) == 0, "delete equeue");
}

void TestCloseDeletedExit() {
    TempFile file("anyps5-equeue-close-deleted-exit");
    ResetFlags(file.fd);
    KernelEqueue eq = 0;
    Check(sceKernelCreateEqueue(&eq, "close deleted exit") == 0, "create equeue");
    const std::weak_ptr<KernelEqueuePrivate> weak = EqueuePin_nid_postfix(eq);
    Check(!weak.expired(), "pin equeue");
    Check(sceKernelAddReadEvent(eq, file.fd, 1, nullptr) == 0, "add read event");
    EqueueMeasureFileEnteredForTests_nid_no_patch(&MeasureHook);
    EqueueMeasureWaitEnteredForTests_nid_no_patch(&MeasureWaitHook);

    Worker measurer, exitingCloser;
    measurer.eq = exitingCloser.eq = eq;
    measurer.fd = exitingCloser.fd = file.fd;

    Check(scePthreadCreate(&measurer.thread, nullptr, Measurer, &measurer, "measurer") == 0, "create measurer");
    Await(measurer.started, "measurer did not start");
    Await(measureEntered, "measurer did not enter MeasureFiles");
    EqueueMeasureFileEnteredForTests_nid_no_patch(nullptr);

    Check(scePthreadCreate(&exitingCloser.thread, nullptr, Closer, &exitingCloser, "exiting closer") == 0, "create exiting closer");
    Await(exitingCloser.started, "exiting closer did not start");
    AwaitCount(measureWaitEntered, 1, "exiting closer did not enter m_measured wait");
    EqueueMeasureWaitEnteredForTests_nid_no_patch(nullptr);
    Check(!exitingCloser.done.load(), "exiting closer returned during measure");

    Check(sceKernelDeleteEqueue(eq) == 0, "delete equeue while closer waits");
    RaiseAndExit(exitingCloser.thread, exitingCloser.done, "handler did not run in deleted-queue close wait");
    measureMayExit.store(true);
    Await(measurer.done, "measurer did not finish after deleted-queue close exit");
    Check(scePthreadJoin(measurer.thread, nullptr) == 0, "join measurer");
    Check(weak.expired(), "deleted equeue was not destroyed after exiting closer");
}

}

int main(int argc, char** argv) {
    std::error_code error;
    std::filesystem::current_path(std::filesystem::temp_directory_path(), error);
    Check(!error, "set temp working directory");
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&ExitingHandler)) == 0, "install handler");
    const std::string_view mode = argc > 1 ? std::string_view(argv[1]) : std::string_view("all");
    if (mode == "all" || mode == "close_exit") TestCloseExit();
    if (mode == "all" || mode == "measure_exit") TestMeasureExit();
    if (mode == "all" || mode == "close_deleted_exit") TestCloseDeletedExit();
    Check(sceKernelRemoveExceptionHandler(SigUsr1) == 0, "remove handler");
    return 0;
}
