#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/include/WtfParallelHelperExports.hpp"
#include "prx/libSceNKWebKit/include/WtfParkingLotExports.hpp"
#include "prx/libSceNKWebKit/include/WtfWorkerPoolExports.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace NKWebKit::WtfAbi;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "check failed at line %d\n", line);
    std::fflush(stderr);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

struct Guard {
    explicit Guard(Lock& held) : lock(held) {
        std::uint8_t expected = 0;
        if (!std::atomic_ref(lock.byte).compare_exchange_strong(expected, 1)) _ZN3WTF4Lock8lockSlowEv(&lock);
    }
    ~Guard() {
        std::uint8_t expected = 1;
        if (!std::atomic_ref(lock.byte).compare_exchange_strong(expected, 0)) _ZN3WTF4Lock10unlockSlowEv(&lock);
    }
    Lock& lock;
};

std::atomic<int> liveCallables{0};
std::atomic<int> liveTasks{0};

std::string CurrentThreadName() {
    char name[32] = {};
    Require(pthread_getname_np_nid_postfix(pthread_self_nid_postfix(), name) == 0);
    return name;
}

struct Callable : VoidCallableWrapper {
    std::function<void()> body;
};

void APS5_VABI DeleteCallable(VoidCallableWrapper* self) {
    delete static_cast<Callable*>(self);
    --liveCallables;
}

void APS5_VABI CallCallable(VoidCallableWrapper* self) {
    static_cast<Callable*>(self)->body();
}

const VoidCallableWrapperVtable callableVtable{nullptr, DeleteCallable, CallCallable};

struct Task : SharedTask {
    std::function<void()> body;
};

void APS5_VABI DeleteTask(SharedTask* self) {
    Require(self->refCount == 1);
    delete static_cast<Task*>(self);
    --liveTasks;
}

void APS5_VABI RunTask(SharedTask* self) {
    static_cast<Task*>(self)->body();
}

const SharedTaskVtable taskVtable{nullptr, DeleteTask, RunTask};

Task* CreateTask(std::function<void()> body) {
    auto* task = new Task{};
    task->vtable = &taskVtable;
    task->refCount = 1;
    task->body = std::move(body);
    ++liveTasks;
    return task;
}

struct Workers {
    alignas(WorkerPool) std::byte storage[sizeof(WorkerPool)];

    Workers(const char* name, unsigned count, double timeout) { _ZN3WTF10WorkerPoolC1ENS_12ASCIILiteralEjNS_7SecondsE(&Get(), name, count, timeout); }
    ~Workers() { _ZN3WTF10WorkerPoolD1Ev(&Get()); }
    WorkerPool& Get() { return *reinterpret_cast<WorkerPool*>(storage); }
    void Post(std::function<void()> body) {
        auto* callable = new Callable{};
        callable->vtable = &callableVtable;
        callable->body = std::move(body);
        ++liveCallables;
        VoidFunction function{callable};
        _ZN3WTF10WorkerPool8postTaskEONS_8FunctionIFvvEEE(&Get(), &function);
        Require(!function.callableWrapper);
    }
};

constexpr double Forever = std::numeric_limits<double>::infinity();

void TestWorkerPoolState() {
    Workers workers("Worker Name", 3, Forever);
    WorkerPool& pool = workers.Get();
    Require(pool.refCount == 1 && pool.lock->refCount == 4 && pool.condition->refCount == 4);
    Require(pool.workers.size == 3 && pool.condition->threads.size == 3 && pool.activeWorkers == 0);
    Require(std::isinf(pool.timeout) && std::isnan(pool.lastTimeoutTime) && pool.tasks.IsEmpty());
    for (const AutomaticThread* worker : pool.workers) Require(!worker->hasUnderlyingThread && worker->isRunning && worker->threadType == 0);
    std::atomic<bool> done{false};
    std::string name;
    workers.Post([&] {
        name = CurrentThreadName();
        done = true;
    });
    while (!done) std::this_thread::yield();
    Require(name == "Worker Name");
    const Guard guard(pool.lock->lock);
    Require(pool.activeWorkers == 1);
}

void TestOneWorkerKeepsOrder() {
    std::vector<int> order;
    {
        Workers workers("order", 1, Forever);
        std::atomic<bool> started{false};
        std::atomic<bool> release{false};
        workers.Post([&] {
            started = true;
            while (!release) std::this_thread::yield();
        });
        while (!started) std::this_thread::yield();
        for (int index = 0; index < 45; ++index) workers.Post([&order, index] { order.push_back(index); });
        const auto& tasks = workers.Get().tasks;
        Require(tasks.start == 39 && tasks.end == 30 && tasks.capacity == 54);
        release = true;
    }
    Require(order.size() == 45);
    for (int index = 0; index < 45; ++index) Require(order[index] == index);
}

void TestQueueWrapsAround() {
    std::vector<int> order;
    Workers workers("wrap", 1, Forever);
    std::vector<int> expected;
    for (int round = 0; round < 12; ++round) {
        std::atomic<int> stage{0};
        workers.Post([&] {
            stage = 1;
            while (stage != 2) std::this_thread::yield();
        });
        while (stage != 1) std::this_thread::yield();
        for (int index = 0; index < 7 + round; ++index) {
            expected.push_back(round * 100 + index);
            workers.Post([&order, value = round * 100 + index] { order.push_back(value); });
        }
        std::atomic<bool> drained{false};
        workers.Post([&] { drained = true; });
        stage = 2;
        while (!drained) std::this_thread::yield();
    }
    Require(order == expected);
}

void TestIdleWorkersStop() {
    Workers workers("idle", 3, 0.002);
    WorkerPool& pool = workers.Get();
    std::atomic<int> runs{0};
    for (int round = 1; round <= 2; ++round) {
        for (int index = 0; index < 5; ++index) workers.Post([&] { ++runs; });
        while (runs != 5 * round) std::this_thread::yield();
        for (bool idle = false; !idle; std::this_thread::yield()) {
            const Guard guard(pool.lock->lock);
            idle = true;
            for (const AutomaticThread* worker : pool.workers) idle = idle && !worker->hasUnderlyingThread;
        }
        Require(pool.activeWorkers == 0 && !std::isnan(pool.lastTimeoutTime));
        for (const AutomaticThread* worker : pool.workers) Require(worker->isRunning);
    }
}

void TestNullTaskStopsTheWorker() {
    alignas(WorkerPool) std::byte storage[sizeof(WorkerPool)];
    auto& pool = *reinterpret_cast<WorkerPool*>(storage);
    _ZN3WTF10WorkerPoolC2ENS_12ASCIILiteralEjNS_7SecondsE(&pool, "null", 1, Forever);
    VoidFunction none{nullptr};
    _ZN3WTF10WorkerPool8postTaskEONS_8FunctionIFvvEEE(&pool, &none);
    for (bool stopped = false; !stopped; std::this_thread::yield()) {
        const Guard guard(pool.lock->lock);
        stopped = !pool.workers[0]->isRunning && !pool.workers[0]->hasUnderlyingThread;
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool faulted = false;
        try {
            if (attempt == 0) _ZN3WTF10WorkerPool8postTaskEONS_8FunctionIFvvEEE(&pool, &none);
            else _ZN3WTF10WorkerPoolD2Ev(&pool);
        } catch (const GuestFaultError&) {
            faulted = true;
        }
        Require(faulted);
    }
}

void TestWorkerPoolsUnderLoad() {
    std::atomic<unsigned> runs{0};
    for (unsigned round = 0; round < 100; ++round) {
        Workers workers("load", 1 + round % 4, round % 2 ? Forever : 0.0001);
        for (int index = 0; index < 25; ++index) workers.Post([&] { ++runs; });
    }
    Require(runs == 100 * 25);
}

struct Helpers {
    ParallelHelperPool* pool;

    explicit Helpers(const char* name) : pool(static_cast<ParallelHelperPool*>(_ZN3WTF10fastMallocEm(sizeof(ParallelHelperPool)))) {
        const std::size_t length = std::strlen(name);
        auto* buffer = new (_ZN3WTF10fastMallocEm(sizeof(CStringBuffer) + length + 1)) CStringBuffer{1, length};
        std::memcpy(buffer + 1, name, length + 1);
        CString text(buffer);
        _ZN3WTF18ParallelHelperPoolC1EONS_7CStringE(pool, &text);
        Require(!text.buffer && pool->threadName.buffer == buffer);
    }
    ~Helpers() {
        Require(pool->refCount == 1);
        _ZN3WTF18ParallelHelperPoolD1Ev(pool);
        _ZN3WTF8fastFreeEPv(pool);
    }
};

struct Client : ParallelHelperClient {
    explicit Client(ParallelHelperPool& pool) : ParallelHelperClient{&pool, nullptr, 0} {
        std::atomic_ref(pool.refCount).fetch_add(1);
        const Guard guard(pool.lock->lock);
        pool.clients.append(this);
    }
    ~Client() { _ZN3WTF20ParallelHelperClientD1Ev(this); }
    void SetTask(std::function<void()> body) {
        {
            const Guard guard(pool->lock->lock);
            Require(!task);
            task = CreateTask(std::move(body));
        }
        _ZN3WTF18ParallelHelperPool13ensureThreadsEj(pool, pool->numThreads);
    }
    void Run(std::function<void()> body) {
        SetTask(std::move(body));
        _ZN3WTF20ParallelHelperClient13doSomeHelpingEv(this);
        _ZN3WTF20ParallelHelperClient6finishEv(this);
        Require(!task && !activeCount);
    }
};

void TestHelperPoolState() {
    Helpers helpers("Helper Name");
    ParallelHelperPool& pool = *helpers.pool;
    Require(pool.refCount == 1 && pool.numThreads == 0 && !pool.isDying && pool.threads.size == 0);
    Require(pool.random.low != 0 && pool.random.high != 0);
    _ZN3WTF18ParallelHelperPool13ensureThreadsEj(&pool, 2);
    _ZN3WTF18ParallelHelperPool13ensureThreadsEj(&pool, 1);
    Require(pool.numThreads == 2 && pool.threads.size == 0);
    _ZN3WTF18ParallelHelperPool13doSomeHelpingEv(&pool);
    Client client(pool);
    _ZN3WTF20ParallelHelperClient13doSomeHelpingEv(&client);
    std::atomic<int> inside{0};
    std::atomic<bool> release{false};
    std::mutex mutex;
    std::vector<std::string> names;
    client.SetTask([&] {
        {
            const std::lock_guard lock(mutex);
            names.push_back(CurrentThreadName());
        }
        ++inside;
        while (!release) std::this_thread::yield();
    });
    while (inside != 2) std::this_thread::yield();
    {
        const Guard guard(pool.lock->lock);
        Require(pool.threads.size == 2 && client.activeCount == 2 && client.task && client.task->refCount == 3);
    }
    _ZN3WTF18ParallelHelperPool13ensureThreadsEj(&pool, 4);
    while (inside != 4) std::this_thread::yield();
    release = true;
    _ZN3WTF20ParallelHelperClient6finishEv(&client);
    Require(!client.task && !client.activeCount);
    Require((names == std::vector<std::string>(4, "Helper Name")));
}

void TestAFinishedTaskIsNotClaimedAgain() {
    Helpers helpers("claim");
    Client client(*helpers.pool);
    int runs = 0;
    client.SetTask([&] { ++runs; });
    for (int turn = 0; turn < 3; ++turn) {
        _ZN3WTF18ParallelHelperPool13doSomeHelpingEv(helpers.pool);
        _ZN3WTF20ParallelHelperClient13doSomeHelpingEv(&client);
        Require(runs == 1 && !client.task && !client.activeCount && liveTasks == 0);
    }
}

void TestClientsLeave() {
    Helpers helpers("clients");
    std::vector<std::unique_ptr<Client>> clients;
    for (int index = 0; index < 5; ++index) clients.push_back(std::make_unique<Client>(*helpers.pool));
    Require(helpers.pool->refCount == 6);
    const ParallelHelperClient* last = clients[4].get();
    clients[1].reset();
    Require(helpers.pool->clients.size == 4 && helpers.pool->clients[1] == last);
    clients[4].reset();
    Require(helpers.pool->clients.size == 3 && helpers.pool->clients[1] == clients[3].get());
    bool faulted = false;
    try {
        _ZN3WTF18ParallelHelperPoolD2Ev(helpers.pool);
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted);
}

void TestHelpersShareWork() {
    for (unsigned threads : {0u, 1u, 3u, 6u}) {
        Helpers helpers("share");
        _ZN3WTF18ParallelHelperPool13ensureThreadsEj(helpers.pool, threads);
        Client first(*helpers.pool);
        Client second(*helpers.pool);
        for (int round = 0; round < 3; ++round) {
            std::atomic<unsigned> next{0};
            std::atomic<unsigned> sum{0};
            const auto body = [&] {
                for (unsigned index = next++; index < 2000; index = next++) sum += index;
            };
            first.SetTask(body);
            second.Run(body);
            _ZN3WTF18ParallelHelperPool13doSomeHelpingEv(helpers.pool);
            _ZN3WTF20ParallelHelperClient6finishEv(&first);
            Require(sum == 1999 * 1000);
        }
    }
}

void TestTheLastClientDestroysThePool() {
    auto helpers = std::make_unique<Helpers>("last");
    ParallelHelperPool* pool = helpers->pool;
    _ZN3WTF18ParallelHelperPool13ensureThreadsEj(pool, 2);
    {
        Client client(*pool);
        client.Run([] {});
        std::atomic_ref(pool->refCount).fetch_sub(1);
    }
    helpers.release();
}

void TestHelperPoolsUnderLoad() {
    for (unsigned round = 0; round < 60; ++round) {
        Helpers helpers("load");
        _ZN3WTF18ParallelHelperPool13ensureThreadsEj(helpers.pool, 1 + round % 5);
        Client first(*helpers.pool);
        Client second(*helpers.pool);
        for (int step = 0; step < 4; ++step) {
            std::atomic<unsigned> next{0};
            std::atomic<unsigned> done{0};
            const auto body = [&] {
                while (next++ < 40) ++done;
            };
            first.SetTask(body);
            if (step % 2) second.Run(body);
            _ZN3WTF20ParallelHelperClient13doSomeHelpingEv(&first);
            _ZN3WTF20ParallelHelperClient6finishEv(&first);
            Require(done == 40);
        }
    }
}

}

int main() {
    TestWorkerPoolState();
    TestOneWorkerKeepsOrder();
    TestQueueWrapsAround();
    TestIdleWorkersStop();
    TestWorkerPoolsUnderLoad();
    TestHelperPoolState();
    TestAFinishedTaskIsNotClaimedAgain();
    TestClientsLeave();
    TestHelpersShareWork();
    TestTheLastClientDestroysThePool();
    TestHelperPoolsUnderLoad();
    Require(liveCallables == 0 && liveTasks == 0);
    TestNullTaskStopsTheWorker();
    std::printf("WTF worker pool tests passed\n");
    return 0;
}
