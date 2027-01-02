#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#if defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/wait.h>
extern "C" bool GuestReadable_nid_no_patch(const void*, std::size_t);
#endif

namespace {

void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "rtc thread check failed at line %d\n", line);
        std::fflush(stderr);
        std::_Exit(1);
    }
}
#define Require(value) Check((value), __LINE__)

template<typename TFunction>
bool ThrowsInvalidArgument(TFunction&& function) {
    try {
        function();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

constexpr auto construct = &_ZN3rtc6ThreadC1EPNS_12SocketServerE_nid_postfix;
constexpr auto constructOwned = &_ZN3rtc6ThreadC2ENSt8__sce_v210unique_ptrINS_12SocketServerENS1_14default_deleteIS3_EEEE_nid_postfix;
constexpr auto constructOwnedWithInit = &_ZN3rtc6ThreadC2ENSt8__sce_v210unique_ptrINS_12SocketServerENS1_14default_deleteIS3_EEEEb_nid_postfix;
constexpr auto destroy = &_ZN3rtc6ThreadD2Ev_nid_postfix;
constexpr auto postTask = &_ZN3rtc6Thread12PostTaskImplEN4absl12AnyInvocableIFvvOEEERKN6webrtc13TaskQueueBase14PostTaskTraitsERKNS5_8LocationE_nid_postfix;
constexpr auto postDelayedTask =
    &_ZN3rtc6Thread19PostDelayedTaskImplEN4absl12AnyInvocableIFvvOEEEN6webrtc9TimeDeltaERKNS5_13TaskQueueBase21PostDelayedTaskTraitsERKNS5_8LocationE_nid_postfix;
constexpr auto processMessages = &_ZN3rtc6Thread15ProcessMessagesEi_nid_postfix;
constexpr auto getDelay = &_ZN3rtc6Thread8GetDelayEv_nid_postfix;
constexpr auto start = &_ZN3rtc6Thread5StartEv_nid_postfix;
constexpr auto stop = &_ZN3rtc6Thread4StopEv_nid_postfix;
constexpr auto quit = &_ZN3rtc6Thread4QuitEv_nid_postfix;
constexpr auto restart = &_ZN3rtc6Thread7RestartEv_nid_postfix;
constexpr auto isQuitting = &_ZN3rtc6Thread10IsQuittingEv_nid_postfix;
constexpr auto blockingCall = &_ZN3rtc6Thread16BlockingCallImplENS_12FunctionViewIFvvEEERKN6webrtc8LocationE_nid_postfix;
constexpr auto isProcessing = &_ZN3rtc6Thread30IsProcessingMessagesForTestingEv_nid_postfix;
constexpr auto currentThread = &_ZN3rtc6Thread7CurrentEv_nid_postfix;
constexpr auto currentQueue = &_ZN6webrtc13TaskQueueBase7CurrentEv_nid_postfix;
constexpr auto setName = &_ZN3rtc6Thread7SetNameENSt8__sce_v217basic_string_viewIcNS1_11char_traitsIcEEEEPKv_nid_postfix;
constexpr auto create = &_ZN3rtc6Thread6CreateB8__sce_v2Ev_nid_postfix;

struct SocketServer {
    void* const* vtable;
    void* networkBinder = nullptr;
    WebRtcNullSocketServer inner{};
    std::vector<void*> queues;
    void** source = nullptr;
    bool delegated = false;
    bool failAttach = false;
    int deletes = 0;
    std::atomic<int> waits{0};
    std::atomic<int> wakeUps{0};
    std::atomic<std::int64_t> lastWait{0};
    std::atomic<bool> lastProcessIo{false};
    std::atomic<bool> failWait{false};

    SocketServer();
    ~SocketServer() {
        reinterpret_cast<void (APS5_VABI*)(WebRtcNullSocketServer*)>(inner.vtable[0])(&inner);
    }
};

void APS5_VABI ServerUnexpected(SocketServer*) {
    Require(false);
}

void APS5_VABI ServerSetMessageQueue(SocketServer* server, void* queue) {
    if (queue && server->source) Require(*server->source == (server->delegated ? nullptr : server));
    server->queues.push_back(queue);
    if (queue && server->failAttach) throw std::invalid_argument("attachment failed");
}

void APS5_VABI ServerDeletingDestructor(SocketServer* server) {
    Require(server->source && *server->source == nullptr);
    Require(server->queues.size() == 2 && server->queues.back() == nullptr);
    ++server->deletes;
}

bool APS5_VABI ServerWait(SocketServer* server, std::int64_t maxWaitMicroseconds, bool processIo) {
    ++server->waits;
    server->lastWait = maxWaitMicroseconds;
    server->lastProcessIo = processIo;
    if (server->failWait) return false;
    return reinterpret_cast<bool (APS5_VABI*)(WebRtcNullSocketServer*, std::int64_t, bool)>(server->inner.vtable[4])(&server->inner, maxWaitMicroseconds, processIo);
}

void APS5_VABI ServerWakeUp(SocketServer* server) {
    ++server->wakeUps;
    reinterpret_cast<void (APS5_VABI*)(WebRtcNullSocketServer*)>(server->inner.vtable[5])(&server->inner);
}

void* const serverVtable[] = {
    nullptr,
    nullptr,
    reinterpret_cast<void*>(&ServerUnexpected),
    reinterpret_cast<void*>(&ServerDeletingDestructor),
    reinterpret_cast<void*>(&ServerUnexpected),
    reinterpret_cast<void*>(&ServerSetMessageQueue),
    reinterpret_cast<void*>(&ServerWait),
    reinterpret_cast<void*>(&ServerWakeUp),
};

SocketServer::SocketServer()
    : vtable(serverVtable + 2) {
    _ZN3rtc16NullSocketServerC1Ev_nid_postfix(&inner);
}

struct Record {
    std::atomic<int> runs{0};
    std::atomic<int> moves{0};
    std::atomic<int> disposals{0};
    std::thread::id thread;
    void* currentThreadDuringRun = nullptr;
    void* currentQueueDuringRun = nullptr;
    void* currentQueueDuringDisposal = nullptr;
    std::function<void()> body;
};

void APS5_VABI TaskManager(std::uint8_t operation, WebRtcAnyInvocableState* from, WebRtcAnyInvocableState* to) {
    Record* record = nullptr;
    std::memcpy(&record, from->storage, sizeof(record));
    if (operation == 0) {
        std::memcpy(to->storage, from->storage, sizeof(from->storage));
        ++record->moves;
    } else {
        Require(operation == 1);
        record->currentQueueDuringDisposal = currentQueue();
        ++record->disposals;
    }
}

void APS5_VABI TaskInvoker(WebRtcAnyInvocableState* state) {
    Record* record = nullptr;
    std::memcpy(&record, state->storage, sizeof(record));
    record->thread = std::this_thread::get_id();
    record->currentThreadDuringRun = currentThread();
    record->currentQueueDuringRun = currentQueue();
    ++record->runs;
    if (record->body) record->body();
}

struct GuestTask {
    WebRtcAnyInvocable invocable{};

    explicit GuestTask(Record& record) {
        std::memset(invocable.state.storage, 0, sizeof(invocable.state.storage));
        Record* pointer = &record;
        std::memcpy(invocable.state.storage, &pointer, sizeof(pointer));
        invocable.manager = &TaskManager;
        invocable.invoker = &TaskInvoker;
    }

    ~GuestTask() {
        invocable.manager(1, &invocable.state, &invocable.state);
    }
};

struct TestThread {
    alignas(16) unsigned char bytes[512];
    SocketServer server;
    bool alive = true;

    TestThread() {
        std::memset(bytes, 0xA5, sizeof(bytes));
        construct(bytes, &server);
    }

    ~TestThread() {
        if (alive) destroy(bytes);
    }

    void* get() {
        return bytes;
    }

    void Post(Record& record) {
        GuestTask task(record);
        postTask(get(), &task.invocable, nullptr, nullptr);
    }

    void PostDelayed(Record& record, std::int64_t microseconds) {
        GuestTask task(record);
        postDelayedTask(get(), &task.invocable, microseconds, nullptr, nullptr);
    }
};

std::atomic<int> heapFrees{0};
std::atomic<void*> lastFreed{nullptr};
std::mutex heapMutex;
std::vector<std::size_t> heapAllocations;
std::atomic<std::size_t> failingSize{0};

void SetWritable(void* base, std::size_t size, bool writable) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(base, size, writable ? PAGE_READWRITE : PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(base, size, writable ? PROT_READ | PROT_WRITE : PROT_READ) == 0);
#endif
}

struct ResultPage {
    void* base = nullptr;
    std::size_t size = 4096;

    ResultPage() {
#ifdef _WIN32
        base = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(base != nullptr);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        base = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base != MAP_FAILED);
#endif
    }
    ResultPage(const ResultPage&) = delete;
    ResultPage& operator=(const ResultPage&) = delete;

    void Writable(bool writable) {
        SetWritable(base, size, writable);
    }

    ~ResultPage() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size);
#endif
    }
};

// A thread whose name field crosses into the second of two pages at `size`: with that page read-only a name write
// can store `reserved` and the pointer and then fail.
struct StraddlingThread {
    SocketServer server;
    unsigned char* base = nullptr;
    std::size_t page = 4096;
    void* self = nullptr;

    StraddlingThread() {
#ifdef _WIN32
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * page, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
        Require(base != nullptr);
#else
        page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapping = mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapping != MAP_FAILED);
        base = static_cast<unsigned char*>(mapping);
#endif
        self = base + page - 0x78 - offsetof(WebRtcGuestString, size);
        std::memset(self, 0xA5, 512);
        construct(self, &server);
    }
    StraddlingThread(const StraddlingThread&) = delete;
    StraddlingThread& operator=(const StraddlingThread&) = delete;

    void SecondPageWritable(bool writable) {
        SetWritable(base + page, page, writable);
    }

    void Writable(bool writable) {
        SetWritable(base, 2 * page, writable);
    }

    ~StraddlingThread() {
        Writable(true);
        destroy(self);
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, 2 * page);
#endif
    }
};

std::atomic<std::size_t> watchNameGrowth{0};
std::atomic<StraddlingThread*> protectOnNameGrowth{nullptr};
std::atomic<void*> grownName{nullptr};
std::atomic<std::uintptr_t> nameField{0};
std::atomic<int> nameFieldWrites{0};
std::atomic<StraddlingThread*> partialNameWrite{nullptr};
std::atomic<bool> partialLocksBoth{false};
std::atomic<StraddlingThread*> lockOnNameWrite{nullptr};
std::atomic<int> lockAtNameWrite{0};

// Counts host writes of the whole name field. Armed with `partialNameWrite`, the write after the grown block was
// allocated first gets what a copy that stops at a read-only page leaves on Linux and Windows (`reserved`, the new
// pointer and the rest of the union, which is unchanged), then the page of `size` and `capacity` turns read-only,
// so the copy itself fails on every host. With `partialLocksBoth` the first page turns read-only as well, so the
// stored pointer cannot be written back either. Armed with `lockOnNameWrite`, write number `lockAtNameWrite` only
// finds the page of `size` and `capacity` read-only.
void NameFieldHostWrite(std::uintptr_t address, std::size_t bytes) {
    if (address != nameField.load() || bytes != sizeof(WebRtcGuestString)) return;
    if (++nameFieldWrites == lockAtNameWrite.load()) {
        if (StraddlingThread* thread = lockOnNameWrite.exchange(nullptr)) thread->SecondPageWritable(false);
    }
    void* grown = grownName.load();
    if (!grown) return;
    if (StraddlingThread* thread = partialNameWrite.exchange(nullptr)) {
        std::memcpy(reinterpret_cast<unsigned char*>(address) + offsetof(WebRtcGuestString, pointer), &grown, sizeof(grown));
        if (partialLocksBoth.exchange(false))
            thread->Writable(false);
        else
            thread->SecondPageWritable(false);
    }
}

std::atomic<ResultPage*> protectOnThreadBlock{nullptr};
std::atomic<void*> protectedThreadBlock{nullptr};
std::vector<void*> heapFreed;

std::vector<std::size_t> TakeAllocations() {
    std::lock_guard lock(heapMutex);
    std::vector<std::size_t> taken;
    taken.swap(heapAllocations);
    return taken;
}

WebRtcGuestString NameOf(const void* thread) {
    WebRtcGuestString name{};
    std::memcpy(&name, static_cast<const unsigned char*>(thread) + 0x78, sizeof(name));
    return name;
}

std::string Text(const WebRtcGuestString& name) {
    return std::string(WebRtcGuestStringData(name), name.size);
}

std::string DefaultName(const void* thread) {
    char text[40];
    std::snprintf(text, sizeof(text), "Thread 0x%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(thread)));
    return text;
}

bool HasDefaultName(const void* thread) {
    const WebRtcGuestString name = NameOf(thread);
    const std::string expected = DefaultName(thread);
    return name.reserved == 0 && name.capacity == (expected.size() | 15) && Text(name) == expected && WebRtcGuestStringData(name)[name.size] == '\0';
}

// The default name only needs heap storage when "Thread 0x<address>" is longer than the 15 inline bytes,
// which depends on where the host put the object (a Windows stack can sit below 0x1000000).
bool NameOnHeap(const WebRtcGuestString& name) {
    return name.capacity > 15;
}

int NameFrees(const void* thread) {
    return NameOnHeap(NameOf(thread)) ? 1 : 0;
}

struct Call {
    std::atomic<int>* calls;
    std::thread::id* thread;
};

void APS5_VABI RecordCall(void* context) {
    auto* call = static_cast<Call*>(context);
    if (call->thread) *call->thread = std::this_thread::get_id();
    if (call->calls) ++*call->calls;
}

void APS5_VABI Increment(void* context) {
    ++*static_cast<int*>(context);
}

void TestConstruction() {
    TakeAllocations();
    TestThread thread;
    const std::string expected = DefaultName(thread.get());
    const std::vector<std::size_t> nameAllocations = expected.size() > 15 ? std::vector<std::size_t>{(expected.size() | 15) + 1} : std::vector<std::size_t>{};
    Require(TakeAllocations() == nameAllocations);
    Require(HasDefaultName(thread.get()));
    for (std::size_t index = 8; index < sizeof(thread.bytes); ++index)
        if ((index < 0x64 || index >= 0x70) && (index < 0x78 || index >= 0xa0)) Require(thread.bytes[index] == 0xA5);
    void* vtable = nullptr;
    std::memcpy(&vtable, thread.bytes, sizeof(vtable));
    Require(vtable != nullptr);
    std::uint32_t stopped = 1;
    std::memcpy(&stopped, thread.bytes + 0x64, sizeof(stopped));
    void* server = nullptr;
    std::memcpy(&server, thread.bytes + 0x68, sizeof(server));
    Require(stopped == 0 && server == &thread.server && _ZN3rtc6Thread12socketserverEv_nid_postfix(thread.get()) == &thread.server);
    Require(thread.server.queues == std::vector<void*>{thread.get()});
    Require(!isQuitting(thread.get()) && getDelay(thread.get()) == -1 && isProcessing(thread.get()));
    Require(thread.server.waits.load() == 0 && thread.server.wakeUps.load() == 0);
    const WebRtcGuestString name = NameOf(thread.get());
    const int frees = heapFrees.load();
    destroy(thread.get());
    thread.alive = false;
    Require(heapFrees.load() == frees + (NameOnHeap(name) ? 1 : 0) && (!NameOnHeap(name) || lastFreed.load() == name.pointer));
    Require((thread.server.queues == std::vector<void*>{thread.get(), nullptr}));
    Require(thread.server.wakeUps.load() == 1 && thread.server.deletes == 0);
}

void TestOwnedConstruction() {
    enum class Init { Default, Immediate, Deferred };
    for (Init init : {Init::Default, Init::Immediate, Init::Deferred}) {
        alignas(16) unsigned char thread[512]{};
        SocketServer server;
        void* source = &server;
        server.source = &source;
        server.delegated = init == Init::Default;
        if (init == Init::Default) constructOwned(thread, &source);
        else constructOwnedWithInit(thread, &source, init == Init::Immediate);
        Require(source == nullptr && _ZN3rtc6Thread12socketserverEv_nid_postfix(thread) == &server);
        Require(server.queues == std::vector<void*>{thread} && HasDefaultName(thread));
        if (init == Init::Deferred) _ZN3rtc6Thread6DoInitEv_nid_postfix(thread);

        Record pending;
        GuestTask task(pending);
        postTask(thread, &task.invocable, nullptr, nullptr);
        Require(server.wakeUps.load() == 1 && getDelay(thread) == 0);
        if (init == Init::Deferred) {
            _ZN3rtc6Thread9DoDestroyEv_nid_postfix(thread);
            _ZN3rtc6Thread9DoDestroyEv_nid_postfix(thread);
            Require((server.queues == std::vector<void*>{thread, nullptr}));
            Require(pending.disposals.load() == 1 && server.deletes == 0);
        }
        destroy(thread);
        Require((server.queues == std::vector<void*>{thread, nullptr}));
        Require(server.deletes == 1 && pending.disposals.load() == 1 && pending.runs.load() == 0);
    }
}

void TestOwnedNullSocketServer() {
    alignas(16) unsigned char thread[512]{};
    auto* server = static_cast<WebRtcNullSocketServer*>(_Znwm_nid_postfix(sizeof(WebRtcNullSocketServer)));
    _ZN3rtc16NullSocketServerC1Ev_nid_postfix(server);
    void* source = server;
    constructOwned(thread, &source);
    Require(source == nullptr && _ZN3rtc6Thread12socketserverEv_nid_postfix(thread) == server);
    Record record;
    GuestTask task(record);
    postTask(thread, &task.invocable, nullptr, nullptr);
    Require(processMessages(thread, 0) && record.runs.load() == 1);
    const WebRtcGuestString name = NameOf(thread);
    const int frees = heapFrees.load();
    destroy(thread);
    Require(heapFrees.load() == frees + 1 + (NameOnHeap(name) ? 1 : 0) && lastFreed.load() == server);
    Require(!NameOnHeap(name) || (heapFreed.size() >= 2 && heapFreed[heapFreed.size() - 2] == name.pointer));
}

void TestFailedOwnedAttachment() {
    alignas(16) unsigned char thread[512]{};
    void* empty = nullptr;
    Require(ThrowsInvalidArgument([&] { constructOwned(thread, nullptr); }));
    Require(ThrowsInvalidArgument([&] { constructOwned(thread, &empty); }));
    for (bool delegated : {false, true}) {
        SocketServer server;
        void* source = &server;
        server.source = &source;
        server.delegated = delegated;
        server.failAttach = true;
        Require(ThrowsInvalidArgument([&] {
            if (delegated) constructOwned(thread, &source);
            else constructOwnedWithInit(thread, &source, true);
        }));
        Require(source == (delegated ? nullptr : &server));
        Require(server.deletes == (delegated ? 1 : 0));
        Require((server.queues == std::vector<void*>{thread, nullptr}));
        Require(ThrowsInvalidArgument([&] { getDelay(thread); }));
    }
}

void TestTasksOnTheCallingThread() {
    TestThread thread;
    Record first;
    Record second;
    Record third;
    std::vector<int> order;
    first.body = [&] { order.push_back(1); };
    second.body = [&] { order.push_back(2); };
    third.body = [&] { order.push_back(3); };
    thread.Post(first);
    Require(first.moves.load() == 1 && first.disposals.load() == 0 && first.runs.load() == 0);
    Require(thread.server.wakeUps.load() == 1 && getDelay(thread.get()) == 0);
    thread.Post(second);
    thread.Post(third);
    Require(thread.server.wakeUps.load() == 3);
    Require(processMessages(thread.get(), 60));
    Require((order == std::vector<int>{1, 2, 3}));
    for (Record* record : {&first, &second, &third}) {
        Require(record->runs.load() == 1 && record->disposals.load() == 1);
        Require(record->thread == std::this_thread::get_id());
    }
    Require(getDelay(thread.get()) == -1 && thread.server.lastProcessIo.load());
    const auto before = std::chrono::steady_clock::now();
    Require(processMessages(thread.get(), 40));
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - before).count();
    Require(elapsed >= 30 && elapsed < 2000);

    Record moved;
    {
        GuestTask task(moved);
        postTask(thread.get(), &task.invocable, nullptr, nullptr);
        Require(task.invocable.invoker == nullptr && task.invocable.manager != &TaskManager);
    }
    Require(moved.disposals.load() == 0 && processMessages(thread.get(), 0) && moved.runs.load() == 1 && moved.disposals.load() == 1);

    Record slow;
    slow.body = [] { std::this_thread::sleep_for(std::chrono::milliseconds(40)); };
    thread.Post(slow);
    const int waits = thread.server.waits.load();
    Require(processMessages(thread.get(), 10) && slow.runs.load() == 1 && thread.server.waits.load() == waits);
}

void TestAWakeUpWithoutATask() {
    TestThread thread;
    std::thread waker([&] {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        ServerWakeUp(&thread.server);
    });
    Require(processMessages(thread.get(), 1000));
    waker.join();
    Require(thread.server.waits.load() == 2 && thread.server.lastWait.load() > 0 && thread.server.lastWait.load() <= 950000);
}

void ProcessUntilRun(void* thread, const Record& record) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (record.runs.load() == 0) {
        Require(std::chrono::steady_clock::now() < deadline);
        Require(processMessages(thread, 5));
    }
    Require(record.runs.load() == 1);
}

template<typename TCondition>
int ProcessUntil(void* thread, int window, TCondition&& done) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    int calls = 0;
    while (!done()) {
        Require(std::chrono::steady_clock::now() < deadline);
        Require(processMessages(thread, window));
        ++calls;
    }
    return calls;
}

std::int64_t MillisecondsSince(std::chrono::steady_clock::time_point start) {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
}

void TestDelayedTasks() {
    TestThread thread;
    Record late;
    Record early;
    Record sameAsEarly;
    Record now;
    std::vector<int> order;
    late.body = [&] { order.push_back(3); };
    early.body = [&] { order.push_back(1); };
    sameAsEarly.body = [&] { order.push_back(2); };
    now.body = [&] { order.push_back(0); };
    const auto posted = std::chrono::steady_clock::now();
    thread.PostDelayed(late, 60000);
    thread.PostDelayed(early, 20000);
    thread.PostDelayed(sameAsEarly, 20000);
    Require(late.moves.load() >= 1 && thread.server.wakeUps.load() == 3);
    const int delay = getDelay(thread.get());
    const auto elapsed = MillisecondsSince(posted);
    Require(delay <= 20 && (delay > 0 || elapsed >= 19));
    thread.Post(now);
    Require(getDelay(thread.get()) == 0);
    const int calls = ProcessUntil(thread.get(), 150, [&] { return order.size() >= 4; });
    Require((order == std::vector<int>{0, 1, 2, 3}));
    Require(late.disposals.load() == 1 && early.disposals.load() == 1 && getDelay(thread.get()) == -1);
    Require(calls > 1 || thread.server.lastWait.load() <= 130000);

    std::array<Record, 24> ties;
    std::vector<int> tieOrder;
    for (std::size_t index = 0; index < ties.size(); ++index) {
        ties[index].body = [&tieOrder, index] { tieOrder.push_back(static_cast<int>(index)); };
        thread.PostDelayed(ties[index], 15000);
    }
    ProcessUntil(thread.get(), 60, [&] { return tieOrder.size() >= ties.size(); });
    Require(tieOrder.size() == ties.size());
    for (std::size_t index = 0; index < ties.size(); ++index) Require(tieOrder[index] == static_cast<int>(index));

    bool waited = false;
    for (int attempt = 0; attempt < 8 && !waited; ++attempt) {
        Record soon;
        thread.PostDelayed(soon, 1);
        Require(processMessages(thread.get(), 0));
        waited = soon.runs.load() == 0;
        ProcessUntilRun(thread.get(), soon);
    }
    Require(waited);

    Record rounded;
    const auto before = std::chrono::steady_clock::now();
    std::chrono::steady_clock::time_point ranAt;
    rounded.body = [&] { ranAt = std::chrono::steady_clock::now(); };
    thread.PostDelayed(rounded, 9001);
    const int roundedDelay = getDelay(thread.get());
    const auto roundedElapsed = MillisecondsSince(before);
    Require(roundedDelay >= std::max<std::int64_t>(0, 8 - roundedElapsed) && roundedDelay <= 10);
    ProcessUntil(thread.get(), 80, [&] { return rounded.runs.load() != 0; });
    Require(rounded.runs.load() == 1);
    Require(std::chrono::duration_cast<std::chrono::milliseconds>(ranAt - before).count() >= 9);

    Record negative;
    thread.PostDelayed(negative, -5000000);
    Require(getDelay(thread.get()) == 0);
    Require(processMessages(thread.get(), 20) && negative.runs.load() == 1);
    for (const std::int64_t delay : {INT64_MAX, INT64_MAX - 998, INT64_MIN, std::int64_t{2147483647001}, std::int64_t{-2147483649999}}) {
        Record refused;
        Require(ThrowsInvalidArgument([&] { thread.PostDelayed(refused, delay); }));
        Require(refused.moves.load() == 0 && refused.disposals.load() == 1);
    }
    Require(getDelay(thread.get()) == -1);
    Record farthest;
    thread.PostDelayed(farthest, std::int64_t{2147483647000});
    Require(farthest.moves.load() >= 1 && getDelay(thread.get()) > 2147483000);
    Record earliest;
    thread.PostDelayed(earliest, std::int64_t{-2147483649998});
    Require(processMessages(thread.get(), 0) && earliest.runs.load() == 1 && farthest.runs.load() == 0);
}

void TestARunningThread() {
    TestThread thread;
    Require(start(thread.get()));
    Require(!start(thread.get()));
    Record record;
    std::atomic<bool> done{false};
    record.body = [&] { done = true; };
    thread.Post(record);
    while (!done) std::this_thread::yield();
    Require(record.thread != std::this_thread::get_id());
    Require(record.currentThreadDuringRun == thread.get() && record.currentQueueDuringRun == thread.get());
    Require(currentThread() == nullptr && isProcessing(thread.get()));

    std::atomic<int> calls{0};
    std::thread::id callThread;
    Call call{&calls, &callThread};
    blockingCall(thread.get(), &call, &RecordCall, nullptr);
    Require(calls.load() == 1 && callThread == record.thread);

    Record nested;
    std::atomic<bool> nestedDone{false};
    std::thread::id innerThread;
    Call inner{nullptr, &innerThread};
    nested.body = [&] {
        blockingCall(thread.get(), &inner, &RecordCall, nullptr);
        nestedDone = true;
    };
    thread.Post(nested);
    while (!nestedDone) std::this_thread::yield();
    Require(innerThread == record.thread);

    while (thread.server.lastWait.load() != INT64_MAX) std::this_thread::yield();
    Record later;
    std::atomic<bool> laterDone{false};
    later.body = [&] { laterDone = true; };
    thread.PostDelayed(later, 10000);
    while (!laterDone) std::this_thread::yield();
    Require(later.thread == record.thread);

    stop(thread.get());
    Require(isQuitting(thread.get()) && !isProcessing(thread.get()));
    Record dropped;
    thread.Post(dropped);
    Require(dropped.moves.load() == 0 && dropped.runs.load() == 0 && dropped.disposals.load() == 1);
    Record droppedLater;
    thread.PostDelayed(droppedLater, 1000);
    Require(droppedLater.moves.load() == 0 && droppedLater.disposals.load() == 1 && getDelay(thread.get()) == -1);
    int skipped = 0;
    blockingCall(thread.get(), &skipped, &Increment, nullptr);
    Require(skipped == 0 && !processMessages(thread.get(), 0));

    restart(thread.get());
    Require(!isQuitting(thread.get()) && start(thread.get()));
    Record again;
    std::atomic<bool> againDone{false};
    again.body = [&] { againDone = true; };
    thread.Post(again);
    while (!againDone) std::this_thread::yield();
    Require(again.currentThreadDuringRun == thread.get() && again.currentQueueDuringRun == thread.get());
    Require(again.thread != std::this_thread::get_id());
    stop(thread.get());
}

void TestDestroyingARunningThread() {
    Record record;
    std::atomic<bool> started{false};
    std::atomic<bool> finished{false};
    record.body = [&] {
        started = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        finished = true;
    };
    TestThread thread;
    Require(start(thread.get()));
    thread.Post(record);
    while (!started) std::this_thread::yield();
    destroy(thread.get());
    thread.alive = false;
    Require(finished.load() && record.disposals.load() == 1);
}

void TestTheVirtualTable() {
    void* const* table = WebRtcThreadVtable_nid_no_patch();
    Require(table[-2] == nullptr && table[-1] == nullptr);
    using Void = void (APS5_VABI*)(void*);
    using Bool = bool (APS5_VABI*)(void*);
    using Int = int (APS5_VABI*)(void*);
    using PostTask = void (APS5_VABI*)(void*, WebRtcAnyInvocable*, const void*, const void*);
    using PostDelayedTask = void (APS5_VABI*)(void*, WebRtcAnyInvocable*, std::int64_t, const void*, const void*);
    using BlockingCall = void (APS5_VABI*)(void*, void*, void (APS5_VABI*)(void*), const void*);
    TestThread thread;
    void* self = thread.get();
    Require(reinterpret_cast<Bool>(table[8])(self) && reinterpret_cast<Int>(table[9])(self) == -1);
    Record delayed;
    {
        GuestTask task(delayed);
        reinterpret_cast<PostDelayedTask>(table[2])(self, &task.invocable, 3600000000, nullptr, nullptr);
    }
    Require(delayed.moves.load() >= 1 && reinterpret_cast<Int>(table[9])(self) > 3000000);
    Record record;
    {
        GuestTask task(record);
        reinterpret_cast<PostTask>(table[1])(self, &task.invocable, nullptr, nullptr);
    }
    Require(record.moves.load() == 1 && reinterpret_cast<Int>(table[9])(self) == 0);
    reinterpret_cast<Void>(table[5])(self);
    Require(isQuitting(self) && reinterpret_cast<Bool>(table[6])(self) && !reinterpret_cast<Bool>(table[8])(self));
    reinterpret_cast<Void>(table[11])(self);
    Require(record.runs.load() == 1 && delayed.runs.load() == 0);
    reinterpret_cast<Void>(table[7])(self);
    Require(!isQuitting(self) && !reinterpret_cast<Bool>(table[6])(self));
    WebRtcThreadManager* manager = _ZN3rtc13ThreadManager8InstanceEv_nid_postfix();
    _ZN3rtc13ThreadManager16SetCurrentThreadEPNS_6ThreadE_nid_postfix(manager, self);
    int calls = 0;
    reinterpret_cast<BlockingCall>(table[12])(self, &calls, &Increment, nullptr);
    _ZN3rtc13ThreadManager16SetCurrentThreadEPNS_6ThreadE_nid_postfix(manager, nullptr);
    Require(calls == 1);
    reinterpret_cast<Void>(table[10])(self);
    Require(isQuitting(self) && delayed.disposals.load() == 0);
    reinterpret_cast<Void>(table[3])(self);
    thread.alive = false;
    Require((thread.server.queues == std::vector<void*>{self, nullptr}) && delayed.disposals.load() == 1);

    SocketServer server;
    void* memory = _Znwm_nid_postfix(512);
    construct(memory, &server);
    int frees = heapFrees.load() + NameFrees(memory);
    reinterpret_cast<Void>(table[4])(memory);
    Require(heapFrees.load() == frees + 1 && lastFreed.load() == memory && (server.queues == std::vector<void*>{memory, nullptr}));
    memory = _Znwm_nid_postfix(512);
    construct(memory, &server);
    frees = heapFrees.load() + NameFrees(memory);
    reinterpret_cast<Void>(table[0])(memory);
    Require(heapFrees.load() == frees + 1 && lastFreed.load() == memory && server.queues.size() == 4);
}

void TestPendingTasksAreReleased() {
    Record pending;
    Record delayed;
    {
        TestThread thread;
        thread.Post(pending);
        thread.PostDelayed(delayed, 5000000);
        Require(pending.disposals.load() == 0 && delayed.disposals.load() == 0);
        void* self = thread.get();
        destroy(self);
        thread.alive = false;
        Require(pending.runs.load() == 0 && pending.disposals.load() == 1 && pending.currentQueueDuringDisposal == self);
        Require(delayed.runs.load() == 0 && delayed.disposals.load() == 1 && delayed.currentQueueDuringDisposal == self);
        Require(currentQueue() == nullptr);
        Require(ThrowsInvalidArgument([&] { getDelay(self); }));
    }
}

void TestDelete() {
    auto* server = new SocketServer;
    void* memory = _Znwm_nid_postfix(512);
    construct(memory, server);
    Require(start(memory));
    Record record;
    std::atomic<bool> done{false};
    record.body = [&] { done = true; };
    {
        GuestTask task(record);
        postTask(memory, &task.invocable, nullptr, nullptr);
    }
    while (!done) std::this_thread::yield();
    const int frees = heapFrees.load() + NameFrees(memory);
    _ZN3rtc6Thread6DeleteEv_nid_postfix(memory);
    Require(heapFrees.load() == frees + 1 && lastFreed.load() == memory);
    Require((server->queues == std::vector<void*>{memory, nullptr}));
    Require(ThrowsInvalidArgument([&] { getDelay(memory); }));
    delete server;
}

void TestTheSocketServerEndsTheLoop() {
    TestThread thread;
    thread.server.failWait = true;
    Require(processMessages(thread.get(), 1000));
    Require(thread.server.waits.load() == 1 && thread.server.lastWait.load() <= 1000000 && thread.server.lastWait.load() > 900000);
    Record record;
    thread.Post(record);
    Require(processMessages(thread.get(), 1000) && record.runs.load() == 1 && thread.server.waits.load() == 2);
}

void TestTheCurrentThread() {
    TestThread thread;
    WebRtcThreadManager* manager = _ZN3rtc13ThreadManager8InstanceEv_nid_postfix();
    Require(currentThread() == nullptr && currentQueue() == nullptr);
    _ZN3rtc13ThreadManager16SetCurrentThreadEPNS_6ThreadE_nid_postfix(manager, thread.get());
    Require(currentThread() == thread.get() && currentQueue() == thread.get());
    Require(_ZNK3rtc6Thread9IsCurrentEv_nid_postfix(thread.get()));
    int inlineCalls = 0;
    blockingCall(thread.get(), &inlineCalls, &Increment, nullptr);
    Require(inlineCalls == 1 && thread.server.wakeUps.load() == 0);
    _ZN3rtc13ThreadManager16SetCurrentThreadEPNS_6ThreadE_nid_postfix(manager, nullptr);
    Require(currentThread() == nullptr && currentQueue() == nullptr);
    _ZN3rtc13ThreadManager16SetCurrentThreadEPNS_6ThreadE_nid_postfix(manager, nullptr);
    Require(currentThread() == nullptr);

    _ZN3rtc13ThreadManager16SetCurrentThreadEPNS_6ThreadE_nid_postfix(manager, thread.get());
    _ZN3rtc13ThreadManager16SetCurrentThreadEPNS_6ThreadE_nid_postfix(manager, thread.get());
    Require(currentThread() == thread.get() && currentQueue() == nullptr);
    _ZN3rtc13ThreadManager16SetCurrentThreadEPNS_6ThreadE_nid_postfix(manager, nullptr);
    Require(currentThread() == nullptr && currentQueue() == thread.get());
    WebRtcCurrentTaskQueueSetter reset{};
    _ZN6webrtc13TaskQueueBase22CurrentTaskQueueSetterC1EPS0__nid_postfix(&reset, nullptr);
    Require(currentQueue() == nullptr);
}

struct Overrides {
    std::atomic<int> isQuitting{0};
    std::atomic<int> restart{0};
    std::atomic<int> postTask{0};
    std::atomic<int> stop{0};
    std::atomic<int> run{0};
    std::atomic<int> deleting{0};
};

Overrides overrides;

bool APS5_VABI OverrideIsQuitting(void* thread) {
    ++overrides.isQuitting;
    return isQuitting(thread);
}

void APS5_VABI OverrideRestart(void* thread) {
    ++overrides.restart;
    restart(thread);
}

void APS5_VABI OverridePostTask(void* thread, WebRtcAnyInvocable* task, const void* traits, const void* location) {
    ++overrides.postTask;
    Require(traits != nullptr && location != nullptr);
    postTask(thread, task, traits, location);
}

void APS5_VABI OverrideStop(void* thread) {
    ++overrides.stop;
    stop(thread);
}

void APS5_VABI OverrideRun(void* thread) {
    ++overrides.run;
    _ZN3rtc6Thread3RunEv_nid_postfix(thread);
}

void APS5_VABI OverrideDeleting(void* thread) {
    ++overrides.deleting;
    destroy(thread);
    void* const* vtable = nullptr;
    std::memcpy(&vtable, thread, sizeof(vtable));
    Require(vtable == WebRtcThreadVtable_nid_no_patch());
    _ZdlPv_nid_postfix(thread);
}

void TestVirtualDispatch() {
    std::array<void*, 15> table{};
    std::memcpy(table.data(), WebRtcThreadVtable_nid_no_patch() - 2, sizeof(table));
    table[2 + 1] = reinterpret_cast<void*>(&OverridePostTask);
    table[2 + 4] = reinterpret_cast<void*>(&OverrideDeleting);
    table[2 + 6] = reinterpret_cast<void*>(&OverrideIsQuitting);
    table[2 + 7] = reinterpret_cast<void*>(&OverrideRestart);
    table[2 + 10] = reinterpret_cast<void*>(&OverrideStop);
    table[2 + 11] = reinterpret_cast<void*>(&OverrideRun);
    auto* server = new SocketServer;
    void* memory = _Znwm_nid_postfix(512);
    construct(memory, server);
    void* const* derived = table.data() + 2;
    std::memcpy(memory, &derived, sizeof(derived));

    Require(getDelay(memory) == -1 && overrides.isQuitting.load() == 0);
    Record record;
    std::atomic<bool> done{false};
    record.body = [&] { done = true; };
    {
        GuestTask task(record);
        postTask(memory, &task.invocable, nullptr, nullptr);
    }
    Require(overrides.isQuitting.load() == 1 && overrides.postTask.load() == 0);
    Record delayed;
    {
        GuestTask task(delayed);
        postDelayedTask(memory, &task.invocable, 3600000000, nullptr, nullptr);
        Require(overrides.isQuitting.load() == 2 && delayed.moves.load() >= 1);
    }
    Require(start(memory));
    Require(overrides.restart.load() == 1);
    while (!done) std::this_thread::yield();
    Require(overrides.run.load() == 1);
    int calls = 0;
    blockingCall(memory, &calls, &Increment, nullptr);
    Require(calls == 1 && overrides.postTask.load() == 1);
    const int before = overrides.isQuitting.load();
    Require(isProcessing(memory) && overrides.isQuitting.load() > before);
    Require(overrides.stop.load() == 0 && overrides.deleting.load() == 0);
    quit(memory);
    blockingCall(memory, &calls, &Increment, nullptr);
    Require(calls == 1 && overrides.postTask.load() == 1);
    _ZN3rtc6Thread6DeleteEv_nid_postfix(memory);
    Require(overrides.stop.load() == 1 && overrides.deleting.load() == 1 && overrides.restart.load() == 1);
    Require((server->queues == std::vector<void*>{memory, nullptr}));
    delete server;
}

void TestSetName() {
    TestThread thread;
    void* self = thread.get();
    const WebRtcGuestString initial = NameOf(self);
    TakeAllocations();
    int frees = heapFrees.load();
    Require(setName(self, "worker", 6, nullptr));
    WebRtcGuestString name = NameOf(self);
    Require(Text(name) == "worker" && name.capacity == 15 && name.buffer[6] == '\0' && name.reserved == 0);
    Require(TakeAllocations().empty() && heapFrees.load() == frees + (NameOnHeap(initial) ? 1 : 0) && (!NameOnHeap(initial) || lastFreed.load() == initial.pointer));

    const char longName[] = "network-thread-long-name";
    frees = heapFrees.load();
    Require(setName(self, longName, 24, reinterpret_cast<const void*>(0x123456789abc)));
    name = NameOf(self);
    Require(Text(name) == "network-thread-long-name 0x123456789abc" && name.size == 39 && name.capacity == 47 && name.pointer[39] == '\0');
    Require((TakeAllocations() == std::vector<std::size_t>{32, 48}) && heapFrees.load() == frees + 1);
    const WebRtcGuestString grown = name;

    frees = heapFrees.load();
    Require(setName(self, "twenty-character-nam", 20, reinterpret_cast<const void*>(0xdeadbeef)));
    name = NameOf(self);
    Require(Text(name) == "twenty-character-nam 0xdeadbeef" && name.capacity == 31);
    Require((TakeAllocations() == std::vector<std::size_t>{32}) && heapFrees.load() == frees + 1 && lastFreed.load() == grown.pointer);
    const WebRtcGuestString fitted = name;

    frees = heapFrees.load();
    Require(setName(self, "0123456789", 10, reinterpret_cast<const void*>(0x1)));
    name = NameOf(self);
    Require(Text(name) == "0123456789 0x1" && name.capacity == 15 && name.buffer[14] == '\0');
    Require(TakeAllocations().empty() && heapFrees.load() == frees + 1 && lastFreed.load() == fitted.pointer);

    const char bytes[] = {'a', '\0', 'b', '\xff'};
    Require(setName(self, bytes, sizeof(bytes), nullptr));
    Require(Text(NameOf(self)) == std::string(bytes, sizeof(bytes)));
    Require(setName(self, nullptr, 0, reinterpret_cast<const void*>(0xabc)));
    Require(Text(NameOf(self)) == " 0xabc");
    Require(setName(self, "", 0, nullptr));
    name = NameOf(self);
    Require(name.size == 0 && name.capacity == 15 && name.buffer[0] == '\0');

    unsigned char other[512] = {};
    frees = heapFrees.load();
    Require(ThrowsInvalidArgument([&] { setName(nullptr, "x", 1, nullptr); }));
    Require(ThrowsInvalidArgument([&] { setName(other, "x", 1, nullptr); }));
    Require(ThrowsInvalidArgument([&] { setName(self, nullptr, 3, nullptr); }));
    Require(ThrowsInvalidArgument([&] { setName(self, reinterpret_cast<const char*>(0x10), SIZE_MAX, nullptr); }));
    Require(ThrowsInvalidArgument([&] { setName(self, reinterpret_cast<const char*>(0x10), 0x300000000000000ULL, nullptr); }));
    Require(TakeAllocations().empty() && heapFrees.load() == frees);
    Require(Text(NameOf(self)).empty());
    for (unsigned char byte : other) Require(byte == 0);
}

void TestSetNameAllocationFailure() {
    TestThread thread;
    void* self = thread.get();
    Require(setName(self, "a-name-that-is-on-the-heap", 26, nullptr));
    const WebRtcGuestString previous = NameOf(self);
    Require(NameOnHeap(previous));
    TakeAllocations();
    const int frees = heapFrees.load();
    failingSize = 48;
    bool threw = false;
    try {
        setName(self, "network-thread-long-name", 24, reinterpret_cast<const void*>(0x123456789abc));
    } catch (const std::bad_alloc&) {
        threw = true;
    }
    failingSize = 0;
    Require(threw);
    const WebRtcGuestString name = NameOf(self);
    Require(Text(name) == "network-thread-long-name" && name.capacity == 31 && name.pointer != previous.pointer && name.pointer[24] == '\0');
    Require((TakeAllocations() == std::vector<std::size_t>{32, 48}) && heapFrees.load() == frees + 1 && lastFreed.load() == previous.pointer);
}

void TestSetNamePartialWrite() {
    auto thread = std::make_unique<StraddlingThread>();
    void* self = thread->self;
    const auto* object = reinterpret_cast<const void*>(0x123456789abc);
    Require(setName(self, "a-name-that-is-on-the-heap", 26, nullptr));
    const WebRtcGuestString previous = NameOf(self);
    Require(NameOnHeap(previous));
    nameField = reinterpret_cast<std::uintptr_t>(self) + 0x78;
    nameFieldWrites = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(NameFieldHostWrite);
    const auto freedCount = [] {
        std::lock_guard lock(heapMutex);
        return heapFreed.size();
    };
    std::size_t freed = 0;
    const auto freedSince = [&freed] {
        std::lock_guard lock(heapMutex);
        return std::vector<void*>(heapFreed.begin() + static_cast<std::ptrdiff_t>(freed), heapFreed.end());
    };
    // Runs SetName with the suffix allocation of `growth` bytes watched, armed as the caller set up, and returns
    // the grown block.
    const auto failSetName = [&](const char* text, std::size_t size, std::size_t growth) {
        TakeAllocations();
        freed = freedCount();
        grownName = nullptr;
        watchNameGrowth = growth;
        Require(ThrowsInvalidArgument([&] { setName(self, text, size, object); }));
        Require(watchNameGrowth.load() == 0 && !partialNameWrite.load() && !protectOnNameGrowth.load());
        return grownName.load();
    };

    // The page of `size` and `capacity` turns read-only while the grown block is allocated: the field is checked again
    // before the second write, so nothing of it is stored and the plain name stays.
    protectOnNameGrowth = thread.get();
    void* grown = failSetName("network-thread-long-name", 24, 48);
    Require(grown && nameFieldWrites.load() == 1);
    WebRtcGuestString name = NameOf(self);
    Require(Text(name) == "network-thread-long-name" && name.capacity == 31 && name.pointer != previous.pointer && name.pointer != grown && name.pointer[24] == '\0');
    Require((TakeAllocations() == std::vector<std::size_t>{32, 48}) && (freedSince() == std::vector<void*>{previous.pointer, grown}));
    thread->SecondPageWritable(true);

    // A write that stores the new pointer and then fails is undone: the plain name is back in the field, matching its
    // own 32-byte block, and the grown block is freed after the name it replaced.
    WebRtcGuestString plain = name;
    partialNameWrite = thread.get();
    grown = failSetName("network-thread-long-name", 24, 48);
    name = NameOf(self);
    Require(grown && Text(name) == "network-thread-long-name" && name.capacity == 31 && name.pointer != grown && name.pointer != plain.pointer && name.pointer[24] == '\0');
    Require((TakeAllocations() == std::vector<std::size_t>{32, 48}) && (freedSince() == std::vector<void*>{plain.pointer, grown}));
    thread->SecondPageWritable(true);

    // The same with an inline previous name, whose first 8 bytes share the union with the stored pointer: the inline
    // text comes back and the grown block, the only allocation, is freed.
    Require(setName(self, "0123456789", 10, nullptr));
    plain = NameOf(self);
    Require(!NameOnHeap(plain));
    partialNameWrite = thread.get();
    grown = failSetName("0123456789", 10, 32);
    name = NameOf(self);
    Require(grown && Text(name) == "0123456789" && name.capacity == 15 && name.buffer[10] == '\0' && std::memcmp(&name, &plain, sizeof(name)) == 0);
    Require((TakeAllocations() == std::vector<std::size_t>{32}) && (freedSince() == std::vector<void*>{grown}));
    thread->SecondPageWritable(true);

    // When the stored pointer cannot be written back either, the field stays as the guest will read it. With an inline
    // capacity it does not refer to the grown block, so that block is freed.
    partialNameWrite = thread.get();
    partialLocksBoth = true;
    grown = failSetName("0123456789", 10, 32);
    name = NameOf(self);
    Require(grown && name.size == 10 && name.capacity == 15 && std::memcmp(name.buffer, &grown, sizeof(grown)) == 0);
    Require((TakeAllocations() == std::vector<std::size_t>{32}) && (freedSince() == std::vector<void*>{grown}));
    thread->Writable(true);

    // A suffix that fits the heap block of the plain name goes into that block before the field is written. When that
    // write fails, the field is the plain name again and its block gets the terminator back.
    Require(setName(self, "network-thread-long-name", 24, nullptr));
    plain = NameOf(self);
    Require(plain.capacity == 31);
    TakeAllocations();
    freed = freedCount();
    grownName = nullptr;
    nameFieldWrites = 0;
    lockAtNameWrite = 2;
    lockOnNameWrite = thread.get();
    Require(ThrowsInvalidArgument([&] { setName(self, "network-thread-long-name", 24, reinterpret_cast<const void*>(0x1)); }));
    Require(!lockOnNameWrite.load() && nameFieldWrites.load() == 2);
    name = NameOf(self);
    Require(Text(name) == "network-thread-long-name" && name.capacity == 31 && name.pointer != plain.pointer && name.pointer[24] == '\0');
    Require((TakeAllocations() == std::vector<std::size_t>{32}) && (freedSince() == std::vector<void*>{plain.pointer}));
    thread->SecondPageWritable(true);
    plain = name;

    // With a heap capacity it refers to the grown block, which stays (with the plain name's size and capacity, the only
    // words the failed write left), while the plain name it replaced is freed after the name before it; destroying
    // the thread frees the grown block once.
    partialNameWrite = thread.get();
    partialLocksBoth = true;
    grown = failSetName("network-thread-long-name", 24, 48);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    name = NameOf(self);
    Require(grown && name.pointer == grown && name.size == 24 && name.capacity == 31 && std::string(name.pointer) == "network-thread-long-name 0x123456789abc");
    const std::vector<void*> released = freedSince();
    Require((TakeAllocations() == std::vector<std::size_t>{32, 48}) && released.size() == 2 && released[0] == plain.pointer && released[1] != grown && released[1] != plain.pointer);
    thread->Writable(true);
    freed = freedCount();
    thread.reset();
    const std::vector<void*> destroyed = freedSince();
    Require(std::count(destroyed.begin(), destroyed.end(), grown) == 1);
}

void TestCreate() {
    using Void = void (APS5_VABI*)(void*);
    TakeAllocations();
    void* created = nullptr;
    Require(create(&created) == &created);
    Require(created != nullptr);
    const std::vector<std::size_t> allocations = TakeAllocations();
    const std::string createdName = DefaultName(created);
    const bool createdNameOnHeap = createdName.size() > 15;
    Require(allocations.size() >= (createdNameOnHeap ? 3u : 2u) && allocations[0] == 0xc0 && allocations[1] == sizeof(WebRtcNullSocketServer));
    Require((!createdNameOnHeap || allocations.back() == (createdName.size() | 15) + 1) && HasDefaultName(created));
    void* const* vtable = nullptr;
    std::memcpy(&vtable, created, sizeof(vtable));
    Require(vtable == WebRtcThreadVtable_nid_no_patch());
    auto* server = static_cast<WebRtcNullSocketServer*>(_ZN3rtc6Thread12socketserverEv_nid_postfix(created));
    Require(server != nullptr && !isQuitting(created) && getDelay(created) == -1);

    Require(start(created));
    Record record;
    std::atomic<bool> done{false};
    record.body = [&] { done = true; };
    {
        GuestTask task(record);
        postTask(created, &task.invocable, nullptr, nullptr);
    }
    while (!done) std::this_thread::yield();
    Require(record.thread != std::this_thread::get_id() && record.currentThreadDuringRun == created);
    const WebRtcGuestString name = NameOf(created);
    {
        std::lock_guard lock(heapMutex);
        heapFreed.clear();
    }
    reinterpret_cast<Void>(vtable[4])(created);
    std::vector<void*> freed;
    {
        std::lock_guard lock(heapMutex);
        freed.swap(heapFreed);
    }
    const auto at = [&](const void* pointer) { return std::find(freed.begin(), freed.end(), pointer) - freed.begin(); };
    Require(!freed.empty() && freed.back() == created);
    Require((!NameOnHeap(name) || at(name.pointer) < at(server)) && at(server) < static_cast<std::ptrdiff_t>(freed.size()) - 1);

    TakeAllocations();
    Require(ThrowsInvalidArgument([] { create(nullptr); }));
    Require(TakeAllocations().empty());
}

void TestCreateWithAnUnwritableResult() {
    ResultPage page;
    auto* result = static_cast<void**>(page.base);
    TakeAllocations();
    {
        std::lock_guard lock(heapMutex);
        heapFreed.clear();
    }
    protectedThreadBlock = nullptr;
    protectOnThreadBlock = &page;
    Require(ThrowsInvalidArgument([&] { create(result); }));
    protectOnThreadBlock = nullptr;
    page.Writable(true);
    const std::vector<std::size_t> allocations = TakeAllocations();
    std::vector<void*> freed;
    {
        std::lock_guard lock(heapMutex);
        freed.swap(heapFreed);
    }
    Require(allocations.size() >= 2 && allocations[0] == 0xc0 && allocations[1] == sizeof(WebRtcNullSocketServer));
    Require(protectedThreadBlock.load() != nullptr && freed.size() == allocations.size() && freed.back() == protectedThreadBlock.load());
    Require(*result == nullptr);
}

void TestInvalidArguments() {
    TestThread thread;
    SocketServer server;
    unsigned char other[512] = {};
    Record record;
    GuestTask task(record);
    Require(ThrowsInvalidArgument([&] { construct(nullptr, &server); }));
    Require(ThrowsInvalidArgument([&] { construct(other, nullptr); }));
    Require(server.queues.empty());
    Require(ThrowsInvalidArgument([&] { destroy(nullptr); }));
    Require(ThrowsInvalidArgument([&] { destroy(other); }));
    Require(ThrowsInvalidArgument([&] { postTask(other, &task.invocable, nullptr, nullptr); }));
    Require(ThrowsInvalidArgument([&] { postTask(thread.get(), nullptr, nullptr, nullptr); }));
    Require(ThrowsInvalidArgument([&] { postDelayedTask(thread.get(), nullptr, 0, nullptr, nullptr); }));
    Require(ThrowsInvalidArgument([&] { processMessages(other, 0); }));
    Require(ThrowsInvalidArgument([&] { start(other); }));
    Require(ThrowsInvalidArgument([&] { stop(nullptr); }));
    Require(ThrowsInvalidArgument([&] { isProcessing(other); }));
    int calls = 0;
    Require(ThrowsInvalidArgument([&] { blockingCall(nullptr, &calls, &Increment, nullptr); }));
    Require(ThrowsInvalidArgument([&] { blockingCall(other, &calls, &Increment, nullptr); }));
    Require(ThrowsInvalidArgument([&] { _ZN3rtc6Thread6DeleteEv_nid_postfix(nullptr); }));
    Require(ThrowsInvalidArgument([&] { _ZN3rtc6Thread6DeleteEv_nid_postfix(other); }));
    Require(ThrowsInvalidArgument([&] { _ZN3rtc6Thread6DoInitEv_nid_postfix(other); }));
    Require(ThrowsInvalidArgument([&] { _ZN3rtc6Thread9DoDestroyEv_nid_postfix(other); }));
    Require(calls == 0);
    _ZN3rtc6Thread6DoInitEv_nid_postfix(thread.get());
    Require(thread.server.queues == std::vector<void*>{thread.get()});
    _ZN3rtc6Thread9DoDestroyEv_nid_postfix(thread.get());
    _ZN3rtc6Thread9DoDestroyEv_nid_postfix(thread.get());
    Require((thread.server.queues == std::vector<void*>{thread.get(), nullptr}));
    Require(ThrowsInvalidArgument([&] { _ZN3rtc13ThreadManager16SetCurrentThreadEPNS_6ThreadE_nid_postfix(nullptr, thread.get()); }));
    Require(record.moves.load() == 0);
}

void* APS5_VABI TestHeapAllocate(std::size_t size) {
    {
        std::lock_guard lock(heapMutex);
        heapAllocations.push_back(size);
    }
    if (size != 0 && size == failingSize.load()) return nullptr;
    void* pointer = std::malloc(size == 0 ? 1 : size);
    if (std::size_t watched = size; size != 0 && watchNameGrowth.compare_exchange_strong(watched, 0)) {
        grownName = pointer;
        if (StraddlingThread* thread = protectOnNameGrowth.exchange(nullptr)) thread->SecondPageWritable(false);
    }
    if (size == 0xc0) {
        if (ResultPage* page = protectOnThreadBlock.exchange(nullptr)) {
            page->Writable(false);
            protectedThreadBlock = pointer;
        }
    }
    return pointer;
}
void APS5_VABI TestHeapFree(void* pointer) {
    {
        std::lock_guard lock(heapMutex);
        heapFreed.push_back(pointer);
    }
    lastFreed = pointer;
    ++heapFrees;
    std::free(pointer);
}
void* APS5_VABI TestHeapCallocate(std::size_t count, std::size_t size) {
    return std::calloc(count == 0 ? 1 : count, size == 0 ? 1 : size);
}
void* APS5_VABI TestHeapReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size == 0 ? 1 : size); }
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

#if defined(__linux__)
void CheckSetNameProbeFailure() {
    TestThread thread;
    void* self = thread.get();
    std::fflush(nullptr);
    const pid_t child = fork();
    Require(child >= 0);
    if (child == 0) {
        struct rlimit limit {};
        if (getrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(20);
        constexpr rlim_t Ceiling = 64;
        if (limit.rlim_cur > Ceiling) {
            limit.rlim_cur = Ceiling;
            if (setrlimit(RLIMIT_NOFILE, &limit) != 0) _exit(21);
        }
        for (;;) {
            const int fd = open("/dev/null", O_RDONLY);
            if (fd < 0) break;
        }
        if (errno != EMFILE) _exit(22);
        bool threw = false;
        try {
            GuestReadable_nid_no_patch(reinterpret_cast<const void*>(1), 1);
        } catch (const std::runtime_error&) {
            threw = true;
        }
        if (!threw) _exit(23);
        try {
            setName(self, reinterpret_cast<const char*>(0x10), 1, nullptr);
        } catch (const std::invalid_argument&) {
            _exit(0);
        } catch (const std::runtime_error& error) {
            std::fprintf(stderr, "rtc::Thread::SetName reported a host mapping error: %s\n", error.what());
            _exit(24);
        }
        _exit(25);
    }
    int status = 0;
    Require(waitpid(child, &status, 0) == child);
    Require(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
#endif

}  // namespace

int main() {
    std::thread([] {
        std::this_thread::sleep_for(std::chrono::seconds(40));
        std::fprintf(stderr, "rtc thread test timed out\n");
        std::fflush(stderr);
        std::_Exit(3);
    }).detach();
    std::array<void*, 10> heapApi{
        reinterpret_cast<void*>(TestHeapAllocate),
        reinterpret_cast<void*>(TestHeapFree),
        reinterpret_cast<void*>(TestHeapCallocate),
        reinterpret_cast<void*>(TestHeapReallocate),
        reinterpret_cast<void*>(UnexpectedAlign),
        reinterpret_cast<void*>(UnexpectedRealign),
        reinterpret_cast<void*>(UnexpectedPosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    TestConstruction();
    TestOwnedConstruction();
    TestOwnedNullSocketServer();
    TestFailedOwnedAttachment();
    TestTheVirtualTable();
    TestTasksOnTheCallingThread();
    TestAWakeUpWithoutATask();
    TestDelayedTasks();
    TestARunningThread();
    TestDestroyingARunningThread();
    TestPendingTasksAreReleased();
    TestDelete();
    TestTheSocketServerEndsTheLoop();
    TestTheCurrentThread();
    TestVirtualDispatch();
    TestSetName();
    TestSetNameAllocationFailure();
    TestSetNamePartialWrite();
    TestCreate();
    TestCreateWithAnUnwritableResult();
    TestInvalidArguments();
#if defined(__linux__)
    CheckSetNameProbeFailure();
#endif
    std::puts("libwebrtc rtc thread tests passed");
    return 0;
}
