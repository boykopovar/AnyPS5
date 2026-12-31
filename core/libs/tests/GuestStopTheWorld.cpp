#include "SceTypes.hpp"
#include "prx/libkernel/Pthread/include/Cond.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/Semaphore/include/Semaphore.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string_view>
#include <thread>

static constexpr int SigUsr1 = 30;
static constexpr int Rounds = 200;
static constexpr int UserEvent = 7;
static constexpr auto Limit = std::chrono::seconds(5);

static void Check(bool value, const char* what) {
    if (value) return;
    std::fprintf(stderr, "failed: %s\n", what);
    std::fflush(stderr);
    std::_Exit(1);
}

enum class Kind {
    Sema,
    Cond,
    Equeue,
};

static Kind kind = Kind::Sema;

struct Gate {
    KernelSema sema = nullptr;
    KernelEqueue queue = 0;
    PthreadMutex mutex = nullptr;
    PthreadCond cond = nullptr;
    bool open = false;

    void Create() {
        if (kind == Kind::Sema) {
            Check(sceKernelCreateSema(&sema, "gate", 1, 0, 1, nullptr) == 0, "create semaphore");
        } else if (kind == Kind::Equeue) {
            Check(sceKernelCreateEqueue(&queue, "gate") == 0 && sceKernelAddUserEventEdge(queue, UserEvent) == 0, "create event queue");
        } else {
            Check(scePthreadMutexInit(&mutex, nullptr, nullptr) == 0 && scePthreadCondInit(&cond, nullptr, nullptr) == 0, "create condition");
        }
    }

    void Open() {
        if (kind == Kind::Sema) {
            Check(sceKernelSignalSema(sema, 1) == 0, "signal semaphore");
        } else if (kind == Kind::Equeue) {
            Check(sceKernelTriggerUserEvent(queue, UserEvent, nullptr) == 0, "trigger event");
        } else {
            Check(scePthreadMutexLock(&mutex) == 0, "lock to signal");
            open = true;
            Check(scePthreadCondSignal(&cond) == 0 && scePthreadMutexUnlock(&mutex) == 0, "signal condition");
        }
    }

    void Pass() {
        if (kind == Kind::Sema) {
            Check(sceKernelWaitSema(sema, 1, nullptr) == 0, "wait for semaphore");
        } else if (kind == Kind::Equeue) {
            KernelEvent event{};
            int count = 0;
            Check(sceKernelWaitEqueue(queue, &event, 1, &count, nullptr) == 0 && count == 1, "wait for event");
        } else {
            Check(scePthreadMutexLock(&mutex) == 0, "lock to wait");
            while (!open) Check(scePthreadCondWait(&cond, &mutex) == 0, "wait for condition");
            open = false;
            Check(scePthreadMutexUnlock(&mutex) == 0, "unlock after wait");
        }
    }
};

static Gate stopped;
static Gate restarted;
static Gate own;
static std::atomic<bool> quit{false};
static std::atomic<bool> finished{false};
static std::atomic<int> round{0};
static std::atomic<std::uint64_t> work{0};

static void APS5_VABI Park(int, void*) {
    stopped.Open();
    restarted.Pass();
}

static void* APS5_VABI Mutator(void*) {
    while (!quit.load()) {
        if (kind == Kind::Sema) {
            Check(sceKernelSignalSema(own.sema, 1) == 0 && sceKernelPollSema(own.sema, 1) == 0, "use own semaphore");
        } else if (kind == Kind::Equeue) {
            Check(sceKernelTriggerUserEvent(own.queue, UserEvent, nullptr) == 0, "use own event queue");
        } else {
            Check(scePthreadCondSignal(&own.cond) == 0, "use own condition");
        }
        work.fetch_add(1);
    }
    return nullptr;
}

static void Watch() {
    int seen = -1;
    auto since = std::chrono::steady_clock::now();
    while (!finished.load()) {
        const int now = round.load();
        if (now != seen) {
            seen = now;
            since = std::chrono::steady_clock::now();
        } else if (std::chrono::steady_clock::now() - since > Limit) {
            std::fprintf(stderr, "failed: a thread stopped inside a call hangs its handler or the collector in round %d\n", now);
            std::fflush(stderr);
            std::_Exit(1);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

int main(int argc, char** argv) {
    Check(argc == 2, "usage: sema, cond or equeue");
    const std::string_view name = argv[1];
    Check(name == "sema" || name == "cond" || name == "equeue", "unknown kind");
    kind = name == "sema" ? Kind::Sema : name == "cond" ? Kind::Cond : Kind::Equeue;
    stopped.Create();
    restarted.Create();
    own.Create();
    Check(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(Park)) == 0, "install handler");
    Pthread mutator = nullptr;
    Check(scePthreadCreate(&mutator, nullptr, Mutator, nullptr, "mutator") == 0, "create mutator");
    std::thread watch(Watch);
    while (round.load() < Rounds) {
        const std::uint64_t before = work.load();
        while (work.load() == before) std::this_thread::yield();
        Check(sceKernelRaiseException(mutator, SigUsr1) == 0, "raise");
        stopped.Pass();
        restarted.Open();
        round.fetch_add(1);
    }
    quit.store(true);
    Check(scePthreadJoin(mutator, nullptr) == 0, "join mutator");
    finished.store(true);
    watch.join();
    std::printf("%s: the world stopped %d times\n", argv[1], Rounds);
    return 0;
}
