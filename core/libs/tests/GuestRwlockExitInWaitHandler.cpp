#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Pthread/include/Rwlock.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string_view>
#include <thread>

static constexpr int SigUsr1 = 30;
static constexpr int SceKernelErrorEbusy = static_cast<int>(0x80020010u);
static constexpr auto Limit = std::chrono::seconds(5);
static constexpr KernelUseconds LongWait = 60000000;
static constexpr int WaitingReader = 1 << 16;

static void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

struct Worker {
    Pthread thread = nullptr;
    std::atomic<bool> acquired{false};
};

static PthreadRwlock rwlock = nullptr;
static bool timed = false;
static std::atomic<bool> handlerEntered{false};
static std::atomic<bool> handlerMayExit{false};

template <class TPredicate>
static void Await(TPredicate predicate, const char* what) {
    const auto deadline = std::chrono::steady_clock::now() + Limit;
    while (!predicate()) {
        Check(std::chrono::steady_clock::now() < deadline, what);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void APS5_VABI ExitingHandler(int, void*) {
    handlerEntered.store(true);
    while (!handlerMayExit.load()) std::this_thread::yield();
    scePthreadExit(nullptr);
}

static void* APS5_VABI Writer(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    Check((timed ? scePthreadRwlockTimedwrlock(&rwlock, LongWait) : scePthreadRwlockWrlock(&rwlock)) == 0, "write lock");
    worker.acquired.store(true);
    Check(scePthreadRwlockUnlock(&rwlock) == 0, "write unlock");
    return nullptr;
}

static void* APS5_VABI Reader(void* opaque) {
    auto& worker = *static_cast<Worker*>(opaque);
    Check((timed ? scePthreadRwlockTimedrdlock(&rwlock, LongWait) : scePthreadRwlockRdlock(&rwlock)) == 0, "read lock");
    worker.acquired.store(true);
    Check(scePthreadRwlockUnlock(&rwlock) == 0, "read unlock");
    return nullptr;
}

static int Waiters() {
    std::lock_guard lock(rwlock->_state);
    return rwlock->_waitingWriters;
}

static void Start(Worker& worker, void* (APS5_VABI* entry)(void*)) {
    Check(scePthreadCreate(&worker.thread, nullptr, entry, &worker, "locker") == 0, "create");
}

static void StartWaiting(Worker& worker, void* (APS5_VABI* entry)(void*), int waiters) {
    Start(worker, entry);
    Await([&] { return Waiters() == waiters; }, "the thread did not wait for the lock");
}

static void ExitInWait(Worker& worker) {
    Check(sceKernelRaiseException(worker.thread, SigUsr1) == 0, "raise");
    Await([] { return handlerEntered.load(); }, "the handler did not run in the wait");
    Check(!worker.acquired.load(), "the wait ended before the handler ran");
    handlerMayExit.store(true);
    Await([&] { return worker.thread->_finished.load(); }, "the thread did not exit from the handler");
}

static void Join(Worker& worker) { Check(scePthreadJoin(worker.thread, nullptr) == 0, "join"); }

static void WriterThenReader() {
    Worker exiting, reader;
    Check(scePthreadRwlockWrlock(&rwlock) == 0, "write lock");
    StartWaiting(exiting, Writer, 1);
    ExitInWait(exiting);
    Check(scePthreadRwlockUnlock(&rwlock) == 0, "write unlock");
    Start(reader, Reader);
    Await([&] { return reader.acquired.load(); }, "a free lock refused a reader for a writer that had exited");
    Join(reader);
    Join(exiting);
}

static void WriterBeforeReader() {
    Worker exiting, reader;
    Check(scePthreadRwlockRdlock(&rwlock) == 0, "read lock");
    StartWaiting(exiting, Writer, 1);
    StartWaiting(reader, Reader, 1 + WaitingReader);
    ExitInWait(exiting);
    Await([&] { return reader.acquired.load(); }, "a reader kept waiting behind a writer that had exited");
    Check(scePthreadRwlockUnlock(&rwlock) == 0, "read unlock");
    Join(reader);
    Join(exiting);
}

static void WriterBeforeWriter() {
    Worker exiting, writer;
    Check(scePthreadRwlockRdlock(&rwlock) == 0, "read lock");
    StartWaiting(exiting, Writer, 1);
    StartWaiting(writer, Writer, 2);
    ExitInWait(exiting);
    Check(Waiters() == 1, "the exit dropped another writer's wait");
    Check(scePthreadRwlockUnlock(&rwlock) == 0, "read unlock");
    Await([&] { return writer.acquired.load(); }, "the remaining writer did not get the lock");
    Join(writer);
    Join(exiting);
}

static void ReaderExits() {
    Worker exiting;
    Check(scePthreadRwlockWrlock(&rwlock) == 0, "write lock");
    StartWaiting(exiting, Reader, WaitingReader);
    ExitInWait(exiting);
    Join(exiting);
    Check(Waiters() == 0, "a reader that had exited still counts as waiting");
    Check(scePthreadRwlockTryrdlock(&rwlock) == SceKernelErrorEbusy, "the exit released the writer's lock");
    Check(scePthreadRwlockUnlock(&rwlock) == 0, "write unlock");
}

int main(int argc, char** argv) {
    Check(argc == 3, "a case name and a wait kind");
    const std::string_view name = argv[1], kind = argv[2];
    Check(kind == "untimed" || kind == "timed", "a known wait kind");
    timed = kind == "timed";
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&ExitingHandler)) == 0, "install the handler");
    Check(scePthreadRwlockInit(&rwlock, nullptr, nullptr) == 0, "rwlock init");
    if (name == "writer_then_reader") WriterThenReader();
    else if (name == "writer_before_reader") WriterBeforeReader();
    else if (name == "writer_before_writer") WriterBeforeWriter();
    else if (name == "reader") ReaderExits();
    else Check(false, "a known case name");
    Check(rwlock->_readers.load() == 0 && Waiters() == 0, "the lock is not idle");
    Check(scePthreadRwlockWrlock(&rwlock) == 0 && scePthreadRwlockUnlock(&rwlock) == 0, "lock after the exit");
    Check(scePthreadRwlockDestroy(&rwlock) == 0, "destroy");
    return 0;
}
