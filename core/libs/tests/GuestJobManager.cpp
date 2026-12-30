#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Time/include/Time.hpp"
#include "prx/libSceJobManager/libSceJobManager.hpp"
#include "SceTypes.hpp"
#ifndef ANYPS5_JOB_MANAGER_REFERENCE
#include "prx/libc/include/GuestArena.hpp"
#endif
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <cstring>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

#define Construct _ZN3sce3Job10JobManagerC1Ev
#define Destruct _ZN3sce3Job10JobManagerD1Ev
#define RequiredSize _ZN3sce3Job10JobManager27calculateRequiredMemorySizeEPKNS1_21MemorySizeQueryParamsE
#define InitializeUnified _ZN3sce3Job10JobManager10initializeEPvmjjjmPKNS1_12ConfigParamsE
#define Initialize _ZN3sce3Job10JobManager10initializeEPvmjjPKNS1_12ConfigParamsE
#define Shutdown _ZN3sce3Job10JobManager8shutdownEv
#define Factories _ZN3sce3Job10JobManager27getSequenceFactoryInterfaceENS1_8PriorityE
#define UnifiedFactories _ZN3sce3Job10JobManager34getUnifiedSequenceFactoryInterfaceENS1_8PriorityE
#define SetPersistentThreadCount _ZN3sce3Job10JobManager24setPersistentThreadCountEj

static constexpr int InvalidArgument = static_cast<int>(0x81581000u);
static constexpr int NullMemory = static_cast<int>(0x81581001u);
static constexpr int MemoryTooSmall = static_cast<int>(0x81581002u);
static constexpr int NotInitialized = static_cast<int>(0x81581010u);
static constexpr int AlreadyInitialized = static_cast<int>(0x81581020u);
static constexpr int MisalignedMemory = static_cast<int>(0x81581030u);
static constexpr int OutOfRange = static_cast<int>(0x81580000u);
static constexpr int NullArgument = static_cast<int>(0x81580001u);
static constexpr int NoNodes = static_cast<int>(0x81580002u);
static constexpr int LimitExceeded = static_cast<int>(0x81580003u);
static constexpr int NoneFree = static_cast<int>(0x81580006u);
static constexpr int Invalid = static_cast<int>(0x81580007u);

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "job manager check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

struct Block {
    explicit Block(std::uint64_t size) : bytes(size), memory(::operator new((size + 255) & ~std::uint64_t{255}, std::align_val_t{256})) {}
    ~Block() { ::operator delete(memory, std::align_val_t{256}); }
    std::uint64_t bytes;
    void* memory;
};

struct ManagerObject {
    ManagerObject() { Construct(storage); }
    ~ManagerObject() { Destruct(storage); }
    alignas(64) unsigned char storage[0x100]{};
};

static std::uint64_t SizeFor(std::uint32_t workers, std::uint32_t sequences, std::uint32_t dispatches, std::uint32_t syncPoints, std::uint32_t waits) {
    const MemorySizeQueryParams query{0, workers, sequences, 0, dispatches, syncPoints, waits, 0, 0};
    return RequiredSize(&query);
}

static void MemoryCase() {
#ifndef ANYPS5_JOB_MANAGER_REFERENCE
    auto clobberErrno = [](std::uintptr_t, std::size_t) { errno = 99; };
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(clobberErrno);
#endif
    const MemorySizeQueryParams query{0, 4, 2, 100, 8, 4, 2, 0, 0};
    errno = 71;
    Require(RequiredSize(&query) == 0x17c8);
    Require(errno == 71);
    const MemorySizeQueryParams unified{1, 4, 2, 100, 8, 4, 2, 0, 0};
    errno = 71;
    Require(RequiredSize(&unified) == 0x17c8);
    Require(errno == 71);
    const MemorySizeQueryParams single{0, 1, 1, 0, 0, 0, 0, 0, 0};
    Require(RequiredSize(&single) == 0x1090);
    Require(RequiredSize(nullptr) == 0);
    errno = 71;
    Require(RequiredSize(reinterpret_cast<const MemorySizeQueryParams*>(0x10)) == 0);
    Require(errno == 71);
    for (const MemorySizeQueryParams& bad : {
             MemorySizeQueryParams{2, 4, 2, 0, 0, 0, 0, 0, 0}, MemorySizeQueryParams{0, 0, 2, 0, 0, 0, 0, 0, 0},
             MemorySizeQueryParams{0, 14, 2, 0, 0, 0, 0, 0, 0}, MemorySizeQueryParams{0, 4, 0, 0, 0, 0, 0, 0, 0},
             MemorySizeQueryParams{0, 4, 33, 0, 0, 0, 0, 0, 0}, MemorySizeQueryParams{0, 4, 2, 2 * 0x7fff + 1, 0, 0, 0, 0, 0},
             MemorySizeQueryParams{0, 4, 2, 0, 2 * 0x3ff + 1, 0, 0, 0, 0}, MemorySizeQueryParams{0, 4, 2, 0, 0, 2 * 0xff + 1, 0, 0, 0},
             MemorySizeQueryParams{0, 4, 2, 0, 0, 0, 2 * 0x3f + 1, 0, 0}, MemorySizeQueryParams{1, 4, 0, 0, 0, 0, 0, 0, 0},
             MemorySizeQueryParams{1, 4, 2, 0, 0, 0, 0, 0, std::uint64_t{1} << 56}}) {
        errno = 71;
        Require(RequiredSize(&bad) == 0);
        Require(errno == 71);
    }
#ifndef ANYPS5_JOB_MANAGER_REFERENCE
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
#endif
}

static void APS5_VABI Nothing(void*, std::uint32_t) {
}

static void OwnedStateCase() {
    for (const auto [workers, count] : {std::pair{1u, 1u}, std::pair{3u, 32u}, std::pair{13u, 2u}}) {
        const auto size = SizeFor(workers, count, count * 4, count * 2, count * 2);
        Block block(size + 256);
        std::memset(block.memory, 0xa5, block.bytes);
        ManagerObject manager;
        const auto begin = reinterpret_cast<std::uintptr_t>(block.memory);
        const auto inside = [begin, size](const void* pointer) {
            const auto address = reinterpret_cast<std::uintptr_t>(pointer);
            return address >= begin && address < begin + size;
        };
        for (int round = 0; round < 3; ++round) {
            Require(Initialize(manager.storage, block.memory, size, workers, count, nullptr) == 0);
            void* implementation = nullptr;
            std::memcpy(&implementation, manager.storage, sizeof(implementation));
            Require(inside(implementation));
            for (std::uint32_t priority = 0; priority < 2; ++priority) {
                Require(inside(Factories(manager.storage, priority)));
                Require(inside(UnifiedFactories(manager.storage, priority)));
            }
            auto* factory = Factories(manager.storage, round % 2);
            std::array<ISequence*, 32> sequences{};
            for (std::uint32_t index = 0; index < count; ++index) {
                auto*& sequence = sequences[index];
                Require(factory->Create(&sequence, 4, 4, 2, 2, nullptr) == 0 && inside(sequence));
                Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == 0);
                Require(sequence->SyncPoint() == 0);
                Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == 0);
            }
            for (std::uint32_t index = count; index != 0; --index) {
                Require(sequences[index - 1]->Wait() == 0);
                Require(factory->Destroy(sequences[index - 1]) == 0);
            }
            Require(Shutdown(manager.storage) == 0);
            const auto* bytes = static_cast<const std::uint8_t*>(block.memory);
            for (auto offset = size; offset < block.bytes; ++offset) Require(bytes[offset] == 0xa5);
        }
    }
}

static void ValidationCase() {
    Block block(SizeFor(2, 2, 16, 4, 4));
    ManagerObject manager;
    Require(Shutdown(manager.storage) == NotInitialized);
    Require(SetPersistentThreadCount(manager.storage, 0) == NotInitialized);
    Require(Factories(manager.storage, 0) == nullptr && UnifiedFactories(manager.storage, 1) == nullptr);
    Require(Initialize(manager.storage, nullptr, block.bytes, 2, 2, nullptr) == NullMemory);
    Require(Initialize(manager.storage, static_cast<char*>(block.memory) + 16, block.bytes - 16, 2, 2, nullptr) == MisalignedMemory);
    Require(Initialize(manager.storage, block.memory, 0, 2, 2, nullptr) == InvalidArgument);
    Require(Initialize(manager.storage, block.memory, block.bytes, 0, 2, nullptr) == InvalidArgument);
    Require(Initialize(manager.storage, block.memory, block.bytes, 14, 2, nullptr) == InvalidArgument);
    Require(Initialize(manager.storage, block.memory, block.bytes, 2, 0, nullptr) == InvalidArgument);
    Require(Initialize(manager.storage, block.memory, block.bytes, 2, 33, nullptr) == InvalidArgument);
    Require(InitializeUnified(manager.storage, block.memory, block.bytes, 2, 0, 0, 0, nullptr) == InvalidArgument);
    Require(InitializeUnified(manager.storage, block.memory, block.bytes, 2, 2, 0, std::uint64_t{1} << 56, nullptr) == InvalidArgument);
    Require(Initialize(manager.storage, block.memory, 8, 2, 2, nullptr) == MemoryTooSmall);
    Require(Initialize(manager.storage, block.memory, 0x400, 2, 2, nullptr) == MemoryTooSmall);
#ifndef ANYPS5_JOB_MANAGER_REFERENCE
    auto clobberErrno = [](std::uintptr_t, std::size_t) { errno = 99; };
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(clobberErrno);
#endif
    errno = 71;
    Require(Initialize(manager.storage, block.memory, block.bytes, 2, 2, reinterpret_cast<const ConfigParams*>(0x10)) == InvalidArgument);
    Require(errno == 71);
    errno = 71;
    Require(InitializeUnified(manager.storage, block.memory, block.bytes, 2, 2, 0, 0, reinterpret_cast<const ConfigParams*>(0x10)) == InvalidArgument);
    Require(errno == 71);
    ConfigParams config{0, 0x00021fff, 0x10000, 0x2bc, nullptr, 0, 0x1fff, 0x100, 0};
    for (int field = 0; field < 7; ++field) {
        ConfigParams bad = config;
        if (field == 0) bad.version = 2;
        if (field == 1) bad.threadFlags = 0x00001fff;
        if (field == 2) bad.threadFlags = 0x00020001;
        if (field == 3) bad.stackSize = 0x3fff;
        if (field == 4) bad.priority = 0x300;
        if (field == 5) bad.spinMicroseconds = 0x33;
        if (field == 6) bad.reserved = 1;
        errno = 71;
        Require(Initialize(manager.storage, block.memory, block.bytes, 2, 2, &bad) == InvalidArgument);
        Require(errno == 71);
        Require(Factories(manager.storage, 0) == nullptr);
    }
#ifndef ANYPS5_JOB_MANAGER_REFERENCE
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
#endif
    config.threadFlags = 0x00010003;
    config.threadName = "JobManagerTestWorker";
    Require(Initialize(manager.storage, block.memory, block.bytes, 2, 2, &config) == 0);
    std::uint16_t magic = 0;
    std::memcpy(&magic, block.memory, sizeof(magic));
    Require(magic == 0x4d4a);
    Require(Initialize(manager.storage, block.memory, block.bytes, 2, 2, nullptr) == AlreadyInitialized);
    Require(SetPersistentThreadCount(manager.storage, 3) == InvalidArgument);
    Require(SetPersistentThreadCount(manager.storage, 2) == 0);
    ISequenceFactory* factory = Factories(manager.storage, 0);
    Require(factory != nullptr && Factories(manager.storage, 1) != nullptr && factory != Factories(manager.storage, 1));
    Require(UnifiedFactories(manager.storage, 0) != nullptr);
    ISequence* sequence = nullptr;
    Require(factory->Create(nullptr, 1, 1, 1, 1, nullptr) == NullArgument);
    Require(factory->Create(&sequence, 0, 0, 0, 0, nullptr) == OutOfRange);
    Require(factory->Create(&sequence, 0x8000, 1, 1, 1, nullptr) == OutOfRange);
    Require(factory->Create(&sequence, 1, 0x400, 1, 1, nullptr) == OutOfRange);
    Require(factory->Create(&sequence, 1, 1, 0x100, 1, nullptr) == OutOfRange);
    Require(factory->Create(&sequence, 1, 1, 1, 0x40, nullptr) == OutOfRange);
    Require(factory->CreateCompute(&sequence, 1, 1, 1, 1, nullptr) == NoneFree && sequence == nullptr);
    ISequence* first = nullptr;
    ISequence* second = nullptr;
    Require(factory->Create(&first, 8, 8, 2, 2, "first") == 0 && first != nullptr);
    Require(factory->Create(&second, 8, 8, 2, 2, "second") == 0 && second != nullptr && second != first);
    Require(factory->Create(&sequence, 8, 8, 2, 2, "third") == NoneFree);
    Require(factory->DestroyCompute(first) == Invalid);
    Require(factory->Destroy(reinterpret_cast<ISequence*>(block.memory)) == Invalid);
    Require(factory->Destroy(first) == 0 && factory->Destroy(first) == Invalid);
    Require(factory->Create(&sequence, 8, 8, 2, 2, "again") == 0 && sequence == first);
    Require(sequence->Dispatch(nullptr, nullptr, 1, nullptr) == NullArgument);
    Require(sequence->Dispatch(Nothing, nullptr, 0, nullptr) == OutOfRange);
    Require(sequence->Dispatch(Nothing, nullptr, 0x8000, nullptr) == OutOfRange);
    Require(factory->Destroy(sequence) == 0 && factory->Destroy(second) == 0);
    Require(Shutdown(manager.storage) == 0);
}

struct Tally {
    std::atomic<std::uint32_t> calls{0};
    std::vector<std::atomic<std::uint8_t>> seen;
    explicit Tally(std::size_t count) : seen(count) {}
};

static void APS5_VABI CountJob(void* argument, std::uint32_t index) {
    auto& tally = *static_cast<Tally*>(argument);
    ++tally.seen[index];
    ++tally.calls;
}

static void DispatchCase() {
    Block block(SizeFor(4, 1, 8, 2, 2));
    ManagerObject manager;
    Require(Initialize(manager.storage, block.memory, block.bytes, 4, 1, nullptr) == 0);
    ISequenceFactory* factory = Factories(manager.storage, 0);
    ISequence* sequence = nullptr;
    Require(factory->Create(&sequence, 0x7fff, 8, 2, 2, "dispatch") == 0);
    Tally tally(1000);
    Tally single(1);
    Require(sequence->Dispatch(CountJob, &tally, 1000, "many") == 0);
    Require(sequence->Dispatch(CountJob, &single, 1, "one") == 0);
    Require(sequence->Wait() == 0);
    Require(tally.calls == 1000 && single.calls == 1);
    for (const auto& count : tally.seen) Require(count == 1);
    Require(sequence->Wait() == 0);
    Require(factory->Destroy(sequence) == 0);
    Require(Shutdown(manager.storage) == 0);
}

struct Stage {
    std::atomic<std::uint32_t>* finished;
    std::uint32_t expected;
    std::atomic<std::uint32_t>* early;
};

static void APS5_VABI StageJob(void* argument, std::uint32_t) {
    auto& stage = *static_cast<Stage*>(argument);
    if (stage.finished->load() < stage.expected) ++*stage.early;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    ++*stage.finished;
}

static void OrderingCase() {
    Block block(SizeFor(4, 1, 8, 4, 2));
    ManagerObject manager;
    Require(Initialize(manager.storage, block.memory, block.bytes, 4, 1, nullptr) == 0);
    ISequenceFactory* factory = Factories(manager.storage, 1);
    ISequence* sequence = nullptr;
    Require(factory->Create(&sequence, 256, 8, 4, 2, "ordering") == 0);
    std::atomic<std::uint32_t> finished{0};
    std::atomic<std::uint32_t> early{0};
    Stage first{&finished, 0, &early};
    Stage second{&finished, 16, &early};
    Stage third{&finished, 32, &early};
    Require(sequence->Dispatch(StageJob, &first, 8, "a") == 0);
    Require(sequence->Dispatch(StageJob, &first, 8, "b") == 0);
    Require(sequence->SyncPoint() == 0);
    Require(sequence->Dispatch(StageJob, &second, 16, "c") == 0);
    Require(sequence->SyncPoint() == 0);
    Require(sequence->SyncPoint() == 0);
    Require(sequence->Dispatch(StageJob, &third, 4, "d") == 0);
    Require(sequence->Wait() == 0);
    Require(finished == 36 && early == 0);
    Require(factory->Destroy(sequence) == 0);
    Require(Shutdown(manager.storage) == 0);
}

struct Nested {
    ISequence* sequence;
    std::atomic<bool> barrierAppended{false};
    std::atomic<bool> followerAppended{false};
    std::atomic<bool> leaderFinished{false};
    std::atomic<int> followerResult{-1};
    std::atomic<int> followerSawLeaderFinished{-1};
};

static void APS5_VABI FollowerJob(void* argument, std::uint32_t) {
    auto& nested = *static_cast<Nested*>(argument);
    nested.followerSawLeaderFinished = nested.leaderFinished ? 1 : 0;
}

static void APS5_VABI LeaderJob(void* argument, std::uint32_t) {
    auto& nested = *static_cast<Nested*>(argument);
    while (!nested.barrierAppended) std::this_thread::yield();
    nested.followerResult = nested.sequence->Dispatch(FollowerJob, &nested, 1, "follower");
    nested.followerAppended = true;
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    nested.leaderFinished = true;
}

static void RequireParked(int clock);

enum class WorkerWaitKind { Sequence, Callback, External };

struct WorkerWait {
    WorkerWaitKind kind;
    int spareClock = 0;
    ISequence* child;
    std::atomic<bool> publisherEntered{false};
    std::atomic<bool> spareEntered{false};
    std::atomic<bool> publish{false};
    std::atomic<bool> finished{false};
    std::atomic<unsigned> childCalls{0};
};

static void APS5_VABI WorkerWaitChild(void* argument, std::uint32_t) {
    auto& calls = static_cast<WorkerWait*>(argument)->childCalls;
    ++calls;
    calls.notify_one();
}

static void APS5_VABI WorkerWaitPublisher(void* argument, std::uint32_t index) {
    auto& state = *static_cast<WorkerWait*>(argument);
    if (index != 0) {
        Require(pthread_getcpuclockid_nid_postfix(scePthreadSelf(), &state.spareClock) == 0);
        state.spareEntered = true;
        return;
    }
    state.publisherEntered = true;
    while (!state.publish) std::this_thread::yield();
    if (state.kind != WorkerWaitKind::External) Require(state.child->Dispatch(WorkerWaitChild, &state, 1, "child") == 0);
    if (state.kind == WorkerWaitKind::Sequence) Require(state.child->Wait() == 0);
    else state.childCalls.wait(0);
    state.finished = true;
}

static void WorkerWaitCase(WorkerWaitKind kind) {
    Block block(SizeFor(2, 2, 4, 0, 4));
    ManagerObject manager;
    const ConfigParams config{0, 0x21fff, 0x10000, 0x2bc, "WorkerWait", 0, 0, 0, 0};
    Require(Initialize(manager.storage, block.memory, block.bytes, 2, 2, &config) == 0);
    Require(SetPersistentThreadCount(manager.storage, 0) == 0);
    ISequenceFactory* factory = Factories(manager.storage, 0);
    ISequence* publisher = nullptr;
    WorkerWait state{};
    state.kind = kind;
    Require(factory->Create(&publisher, 2, 1, 0, 1, "publisher") == 0);
    Require(factory->Create(&state.child, 1, 1, 0, 1, "child") == 0);
    Require(publisher->Dispatch(WorkerWaitPublisher, &state, 2, "park spare") == 0);
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while ((!state.publisherEntered || !state.spareEntered) && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    Require(state.publisherEntered && state.spareEntered);
    RequireParked(state.spareClock);
    state.publish = true;
    if (kind == WorkerWaitKind::External) Require(state.child->Dispatch(WorkerWaitChild, &state, 1, "child") == 0);
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!state.finished && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    Require(state.finished && state.childCalls == 1);
    Require(publisher->Wait() == 0);
    Require(factory->Destroy(publisher) == 0 && factory->Destroy(state.child) == 0);
    Require(Shutdown(manager.storage) == 0);
}

static void NestedCase() {
    Block block(SizeFor(2, 1, 4, 2, 2));
    ManagerObject manager;
    Require(Initialize(manager.storage, block.memory, block.bytes, 2, 1, nullptr) == 0);
    ISequenceFactory* factory = Factories(manager.storage, 0);
    Nested nested{};
    Require(factory->Create(&nested.sequence, 16, 4, 2, 2, "nested") == 0);
    Require(nested.sequence->Dispatch(LeaderJob, &nested, 1, "leader") == 0);
    Require(nested.sequence->SyncPoint() == 0);
    nested.barrierAppended = true;
    while (!nested.followerAppended) std::this_thread::yield();
    Require(nested.sequence->Wait() == 0);
    Require(nested.followerResult == 0 && nested.followerSawLeaderFinished == 1);
    nested.sequence->CompleteDestructor();
    Require(nested.sequence->Wait() == 0);
    Require(factory->Destroy(nested.sequence) == 0);
    Require(factory->Create(&nested.sequence, 1, 1, 0, 0, "no waits") == 0);
    Require(nested.sequence->Wait() == LimitExceeded);
    Require(nested.sequence->Dispatch(Nothing, nullptr, 1, nullptr) == Invalid);
    Require(factory->Destroy(nested.sequence) == 0);
    Require(Factories(manager.storage, 0x10000) == factory);
    Require(Shutdown(manager.storage) == 0);
}

static void LimitsCase() {
    Block block(SizeFor(2, 2, 2, 1, 1));
    ManagerObject manager;
    Require(Initialize(manager.storage, block.memory, block.bytes, 2, 2, nullptr) == 0);
    ISequenceFactory* factory = Factories(manager.storage, 0);
    ISequence* sequence = nullptr;
    Require(factory->Create(&sequence, 4, 2, 1, 1, "limits") == 0);
    for (int round = 0; round < 3; ++round) {
        Require(sequence->Dispatch(Nothing, nullptr, 2, nullptr) == 0);
        Require(sequence->Dispatch(Nothing, nullptr, 2, nullptr) == 0);
        Require(sequence->SyncPoint() == 0);
        Require(sequence->Wait() == 0);
    }
    Require(sequence->Dispatch(Nothing, nullptr, 2, nullptr) == 0);
    Require(sequence->Dispatch(Nothing, nullptr, 3, nullptr) == LimitExceeded);
    Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == Invalid);
    Require(sequence->SyncPoint() == Invalid);
    Require(sequence->Wait() == Invalid);
    Require(factory->Destroy(sequence) == 0);
    Require(factory->Create(&sequence, 4, 2, 1, 1, "dispatches") == 0);
    Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == 0 && sequence->Dispatch(Nothing, nullptr, 1, nullptr) == 0);
    Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == LimitExceeded);
    Require(factory->Destroy(sequence) == 0);
    Require(factory->Create(&sequence, 4, 2, 1, 1, "sync points") == 0);
    Require(sequence->SyncPoint() == 0 && sequence->SyncPoint() == LimitExceeded);
    Require(factory->Destroy(sequence) == 0);
    Require(factory->Create(&sequence, 4, 2, 1, 1, "waits") == 0);
    Require(sequence->Wait() == 0 && sequence->Wait() == 0);
    Require(factory->Destroy(sequence) == 0);
    Require(Shutdown(manager.storage) == 0);
}

static void NodePoolCase() {
    Block block(SizeFor(2, 2, 2, 1, 1));
    ManagerObject manager;
    Require(Initialize(manager.storage, block.memory, block.bytes, 2, 2, nullptr) == 0);
    ISequenceFactory* factory = Factories(manager.storage, 0);
    ISequence* sequence = nullptr;
    Require(factory->Create(&sequence, 0x7fff, 0x3ff, 0xff, 1, "nodes") == 0);
    int result = 0;
    int accepted = 0;
    while (accepted < 0x3ff && (result = sequence->Dispatch(Nothing, nullptr, 1, nullptr)) == 0) ++accepted;
    Require(result == NoNodes && accepted == 33);
    Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == Invalid);
    Require(sequence->Wait() == Invalid);
    Require(factory->Destroy(sequence) == 0);
    Require(factory->Create(&sequence, 0x7fff, 0x3ff, 0xff, 10, "recycle") == 0);
    for (int cycle = 0; cycle < 5; ++cycle) {
        for (int index = 0; index < 33; ++index) {
            Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == 0);
        }
        Require(sequence->Wait() == 0);
    }
    int finalAccepted = 0;
    int finalResult = 0;
    while (finalAccepted < 0x3ff && (finalResult = sequence->Dispatch(Nothing, nullptr, 1, nullptr)) == 0) ++finalAccepted;
    Require(finalResult == NoNodes && finalAccepted == 33);
    Require(sequence->Wait() == Invalid);
    Require(factory->Destroy(sequence) == 0);
    for (int round = 0; round < 5; ++round) {
        Require(factory->Create(&sequence, 0x7fff, 0x3ff, 0xff, 2, "recycle_round") == 0);
        for (int index = 0; index < 33; ++index) {
            Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == 0);
        }
        Require(sequence->Wait() == 0);
        int acceptedInRound = 0;
        int resultInRound = 0;
        while (acceptedInRound < 0x3ff && (resultInRound = sequence->Dispatch(Nothing, nullptr, 1, nullptr)) == 0) ++acceptedInRound;
        Require(resultInRound == NoNodes && acceptedInRound == 33);
        Require(sequence->Wait() == Invalid);
        Require(factory->Destroy(sequence) == 0);
    }
    Require(Shutdown(manager.storage) == 0);
}

static void SequenceCreateCase() {
    Block block(SizeFor(2, 2, 2, 1, 1));
    ManagerObject manager;
    Require(Initialize(manager.storage, block.memory, block.bytes, 2, 2, nullptr) == 0);
    ISequenceFactory* factory = Factories(manager.storage, 0);
    ISequence* exhaust = nullptr;
    Require(factory->Create(&exhaust, 0x7fff, 0x3ff, 0xff, 1, "exhaust") == 0);
    int result = 0;
    int accepted = 0;
    while (accepted < 0x3ff && (result = exhaust->Dispatch(Nothing, nullptr, 1, nullptr)) == 0) ++accepted;
    Require(result == NoNodes);
    ISequence* starved = nullptr;
    Require(factory->Create(&starved, 1, 1, 1, 1, "starved") == NoNodes && starved == nullptr);
    Require(exhaust->Wait() == Invalid);
    Require(factory->Destroy(exhaust) == 0);
#ifndef ANYPS5_JOB_MANAGER_REFERENCE
    auto clobberErrno = [](std::uintptr_t, std::size_t) { errno = 99; };
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(clobberErrno);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(clobberErrno);
#endif
    errno = 71;
    Require(factory->Create(reinterpret_cast<ISequence**>(0x10), 1, 1, 1, 1, "unmapped") == NullArgument);
    Require(errno == 71);
    ISequence* second = nullptr;
    ISequence* third = nullptr;
    errno = 71;
    Require(factory->Create(&second, 1, 1, 1, 1, "second") == 0 && second != nullptr);
    Require(errno == 71);
    Require(factory->Create(&third, 1, 1, 1, 1, "third") == 0 && third != nullptr && third != second);
    Require(factory->Destroy(second) == 0 && factory->Destroy(third) == 0);
#ifndef ANYPS5_JOB_MANAGER_REFERENCE
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
#endif
    Require(Shutdown(manager.storage) == 0);
}

struct Order {
    std::atomic<bool> release{false};
    std::atomic<bool> started{false};
    std::atomic<std::uint32_t> next{0};
    std::uint32_t low = 0;
    std::uint32_t high = 0;
};

static void APS5_VABI GateJob(void* argument, std::uint32_t) {
    auto& order = *static_cast<Order*>(argument);
    order.started = true;
    while (!order.release) std::this_thread::yield();
}

static void APS5_VABI LowJob(void* argument, std::uint32_t) {
    auto& order = *static_cast<Order*>(argument);
    order.low = ++order.next;
}

static void APS5_VABI HighJob(void* argument, std::uint32_t) {
    auto& order = *static_cast<Order*>(argument);
    order.high = ++order.next;
}

static void PriorityCase() {
    Block block(SizeFor(1, 3, 8, 2, 4));
    ManagerObject manager;
    Require(Initialize(manager.storage, block.memory, block.bytes, 1, 3, nullptr) == 0);
    ISequence* gate = nullptr;
    ISequence* low = nullptr;
    ISequence* high = nullptr;
    Require(Factories(manager.storage, 0)->Create(&gate, 4, 4, 1, 1, "gate") == 0);
    Require(Factories(manager.storage, 0)->Create(&low, 4, 4, 1, 1, "low") == 0);
    Require(Factories(manager.storage, 1)->Create(&high, 4, 4, 1, 1, "high") == 0);
    Order order;
    Require(gate->Dispatch(GateJob, &order, 1, nullptr) == 0);
    while (!order.started) std::this_thread::yield();
    Require(low->Dispatch(LowJob, &order, 1, nullptr) == 0);
    Require(high->Dispatch(HighJob, &order, 1, nullptr) == 0);
    order.release = true;
    Require(gate->Wait() == 0 && low->Wait() == 0 && high->Wait() == 0);
    Require(order.high == 1 && order.low == 2);
    Require(Factories(manager.storage, 0)->Destroy(gate) == 0 && Factories(manager.storage, 0)->Destroy(low) == 0);
    Require(Factories(manager.storage, 1)->Destroy(high) == 0);
    Require(Shutdown(manager.storage) == 0);
}

static void ShutdownCase() {
    Block block(SizeFor(3, 2, 8, 2, 2));
    ManagerObject manager;
    for (int round = 0; round < 3; ++round) {
        Require(Initialize(manager.storage, block.memory, block.bytes, 3, 2, nullptr) == 0);
        ISequenceFactory* factory = UnifiedFactories(manager.storage, 0);
        ISequence* sequence = nullptr;
        Tally tally(64);
        Require(factory->Create(&sequence, 64, 8, 2, 2, "shutdown") == 0);
        Require(sequence->Dispatch(CountJob, &tally, 64, nullptr) == 0 && sequence->Wait() == 0 && tally.calls == 64);
        Require(Shutdown(manager.storage) == 0);
        Require(Shutdown(manager.storage) == NotInitialized);
        Require(Factories(manager.storage, 0) == nullptr);
    }
    {
        Block scopedBlock(SizeFor(2, 2, 8, 2, 2));
        ManagerObject scoped;
        Require(Initialize(scoped.storage, scopedBlock.memory, scopedBlock.bytes, 2, 2, nullptr) == 0);
    }
}

static void APS5_VABI CaptureWorkerClock(void* argument, std::uint32_t) {
    Require(pthread_getcpuclockid_nid_postfix(scePthreadSelf(), static_cast<int*>(argument)) == 0);
}

static std::int64_t CpuNanos(int clock) {
    KernelTimespec time{};
    Require(sceKernelClockGettime(clock, &time) == 0);
    return time.tv_sec * 1000000000LL + time.tv_nsec;
}

static void RequireParked(int clock) {
    std::this_thread::sleep_for(std::chrono::milliseconds(30));
    const auto start = CpuNanos(clock);
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    Require(CpuNanos(clock) - start < 20000000);
}

static void WorkerPolicyCase() {
    for (const std::uint32_t mode : {0x10000u, 0x20000u}) {
        for (const std::uint32_t spin : {0u, 50u}) {
            Block block(SizeFor(1, 1, 8, 2, 2));
            ManagerObject manager;
            const ConfigParams config{0, mode | 0x1fff, 0x10000, 0x2bc, "WorkerPolicy", spin, 0, 0, 0};
            Require(Initialize(manager.storage, block.memory, block.bytes, 1, 1, &config) == 0);
            auto* factory = Factories(manager.storage, 0);
            ISequence* sequence = nullptr;
            Require(factory->Create(&sequence, 8, 8, 2, 2, "worker policy") == 0);
            int clock = 0;
            Require(sequence->Dispatch(CaptureWorkerClock, &clock, 1, nullptr) == 0 && sequence->Wait() == 0);
            RequireParked(clock);
            for (int round = 0; round < 2; ++round) {
                Require(SetPersistentThreadCount(manager.storage, 1) == 0);
                RequireParked(clock);
                Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == 0 && sequence->Wait() == 0);
                const auto start = CpuNanos(clock);
                const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                while (CpuNanos(clock) - start < 30000000 && std::chrono::steady_clock::now() < deadline) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                }
                Require(CpuNanos(clock) - start >= 30000000);
                Require(SetPersistentThreadCount(manager.storage, 0) == 0);
                RequireParked(clock);
            }
            Require(SetPersistentThreadCount(manager.storage, 1) == 0);
            Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == 0 && sequence->Wait() == 0);
            Require(Shutdown(manager.storage) == 0);
        }
    }
}

static void WorkerWakeCase() {
    Block block(SizeFor(4, 1, 8, 2, 2));
    ManagerObject manager;
    for (const std::uint32_t mode : {0x10000u, 0x20000u}) {
        const ConfigParams config{0, mode | 0x1fff, 0x10000, 0x2bc, "WorkerWake", 50, 0, 0, 0};
        Require(Initialize(manager.storage, block.memory, block.bytes, 4, 1, &config) == 0);
        ISequence* sequence = nullptr;
        auto* factory = Factories(manager.storage, 0);
        Require(factory->Create(&sequence, 1024, 8, 2, 2, "worker wake") == 0);
        for (std::uint32_t round = 0; round < 60; ++round) {
            Require(SetPersistentThreadCount(manager.storage, round % 5) == 0);
            Tally tally(257);
            Require(sequence->Dispatch(CountJob, &tally, 257, nullptr) == 0);
            Require(sequence->SyncPoint() == 0);
            Require(sequence->Dispatch(CountJob, &tally, 257, nullptr) == 0);
            Require(sequence->Wait() == 0 && tally.calls == 514);
            for (const auto& count : tally.seen) Require(count == 2);
        }
        Require(factory->Destroy(sequence) == 0);
        Require(Shutdown(manager.storage) == 0);
    }
}

struct HeldWorker {
    std::atomic<bool> started{false};
    std::atomic<bool> release{false};
};

struct SpinClock {
    int guest = 0;
    std::int64_t reference = 0;
#ifdef _WIN32
    HANDLE thread = nullptr;
    ~SpinClock() { if (thread != nullptr) CloseHandle(thread); }
#endif
};

static std::int64_t SpinCpuUnits(const SpinClock& clock);

static void APS5_VABI CaptureSpinClock(void* argument, std::uint32_t) {
    auto& clock = *static_cast<SpinClock*>(argument);
    CaptureWorkerClock(&clock.guest, 0);
#ifdef _WIN32
    clock.thread = OpenThread(THREAD_QUERY_LIMITED_INFORMATION, FALSE, GetCurrentThreadId());
    Require(clock.thread != nullptr);
#endif
    const auto before = SpinCpuUnits(clock);
    const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(5);
    while (std::chrono::steady_clock::now() < until) {}
    clock.reference = SpinCpuUnits(clock) - before;
    Require(clock.reference > 0);
}

static std::int64_t SpinCpuUnits(const SpinClock& clock) {
#ifdef _WIN32
    ULONG64 cycles = 0;
    Require(QueryThreadCycleTime(clock.thread, &cycles));
    return static_cast<std::int64_t>(cycles);
#else
    return CpuNanos(clock.guest);
#endif
}

static void APS5_VABI HoldWorker(void* argument, std::uint32_t) {
    auto& worker = *static_cast<HeldWorker*>(argument);
    worker.started = true;
    worker.started.notify_one();
    worker.release.wait(false);
}

struct SpinSample {
    std::int64_t consumed;
    std::int64_t reference;
};

struct WorkerProbe {
    Block block;
    ManagerObject manager;
    ISequenceFactory* factory = nullptr;
    ISequence* held = nullptr;
    ISequence* pulse = nullptr;
    HeldWorker worker;
    SpinClock clock;
    std::int64_t before = 0;
    std::int64_t consumed = 0;

    WorkerProbe(std::uint32_t spin, bool pending, const char* name)
        : block(SizeFor(2, 2, 4, 2, 2)) {
        const ConfigParams config{0, 0x10003, 0x10000, 0x2bc, name, spin, 0, 0, 0};
        Require(Initialize(manager.storage, block.memory, block.bytes, 2, 2, &config) == 0);
        factory = Factories(manager.storage, 0);
        Require(factory->Create(&held, 4, 4, 2, 2, "held worker") == 0);
        Require(factory->Create(&pulse, 4, 4, 2, 2, "idle worker") == 0);
        Require(held->Dispatch(HoldWorker, &worker, 1, nullptr) == 0);
        worker.started.wait(false);
        if (pending) {
            Require(held->SyncPoint() == 0);
            Require(held->Dispatch(Nothing, nullptr, 1, nullptr) == 0);
        }
        Require(pulse->Dispatch(CaptureSpinClock, &clock, 1, nullptr) == 0 && pulse->Wait() == 0);
        RequireParked(clock.guest);
    }

    void Start() {
        before = SpinCpuUnits(clock);
    }

    void Pulse() {
        Require(pulse->Dispatch(Nothing, nullptr, 1, nullptr) == 0 && pulse->Wait() == 0);
    }

    void Stop() {
        consumed = SpinCpuUnits(clock) - before;
        RequireParked(clock.guest);
    }

    void Release() {
        Require(!worker.release);
        worker.release = true;
        worker.release.notify_one();
        Require(held->Wait() == 0);
        Require(factory->Destroy(held) == 0 && factory->Destroy(pulse) == 0);
        Require(Shutdown(manager.storage) == 0);
    }
};

static void APS5_VABI WorkerDispatchGate(void* argument, std::uint32_t) {
    auto& arrived = *static_cast<std::atomic<unsigned>*>(argument);
    ++arrived;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (arrived != 2 && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    Require(arrived == 2);
}

static void WorkerDispatchCase() {
    WorkerProbe probe(0, false, "WorkerDispatch");
    std::atomic<unsigned> arrived{0};
    Require(probe.held->SyncPoint() == 0);
    Require(probe.held->Dispatch(WorkerDispatchGate, &arrived, 1, "first") == 0);
    Require(probe.held->Dispatch(WorkerDispatchGate, &arrived, 1, "second") == 0);
    probe.Release();
    Require(arrived == 2);
}

struct InterleavedSpinSamples {
    SpinSample parked;
    SpinSample spinning;
    SpinSample noPending;
};

static InterleavedSpinSamples MeasureInterleavedWorkerSpin(std::uint32_t rounds) {
    WorkerProbe parked(0, true, "WorkerSpinParked");
    WorkerProbe spinning(50, true, "WorkerSpinSpinning");
    WorkerProbe noPending(50, false, "WorkerSpinNoPending");
    std::array<WorkerProbe*, 3> probes{&parked, &spinning, &noPending};

    parked.Start();
    spinning.Start();
    noPending.Start();

    for (std::uint32_t round = 0; round < rounds; ++round) {
        probes[round % 3]->Pulse();
        probes[(round + 1) % 3]->Pulse();
        probes[(round + 2) % 3]->Pulse();
        Require(sceKernelUsleep_nid_postfix(1000) == 0);
    }

    parked.Stop();
    spinning.Stop();
    noPending.Stop();

    InterleavedSpinSamples samples{
        {parked.consumed, parked.clock.reference},
        {spinning.consumed, spinning.clock.reference},
        {noPending.consumed, noPending.clock.reference}
    };

    parked.Release();
    spinning.Release();
    noPending.Release();

    return samples;
}

static InterleavedSpinSamples QuietestInterleavedWorkerSpin(std::uint32_t rounds) {
    auto best = MeasureInterleavedWorkerSpin(rounds);
    for (int attempt = 1; attempt < 3; ++attempt) {
        const auto sample = MeasureInterleavedWorkerSpin(rounds);
        if (sample.noPending.consumed < best.noPending.consumed) {
            best = sample;
        }
    }
    return best;
}

static void WorkerSpinCase() {
    constexpr std::uint32_t rounds = 512;
    const auto samples = QuietestInterleavedWorkerSpin(rounds);
    const auto& parked = samples.parked;
    const auto& spinning = samples.spinning;
    const auto& noPending = samples.noPending;
#ifdef _WIN32
    constexpr const char* units = "cycles";
#else
    constexpr const char* units = "ns";
#endif
    std::fprintf(stderr, "idle worker CPU over %u pulses (%s): spin=0 %lld, spin=50 %lld, no pending work %lld, 5ms active reference %lld\n", rounds, units,
        static_cast<long long>(parked.consumed), static_cast<long long>(spinning.consumed), static_cast<long long>(noPending.consumed), static_cast<long long>(spinning.reference));
    const auto interval = spinning.reference * rounds / 100;
    Require(spinning.consumed > parked.consumed + interval / 3);
    Require(spinning.consumed < parked.consumed + interval * 5);
    Require(spinning.consumed > noPending.consumed + interval / 3);
    Require(noPending.consumed < parked.consumed + interval);
}

struct WorkerClocks {
    std::array<int, 4> clocks{};
    std::atomic<unsigned int> arrived{0};
    std::atomic<bool> release{false};
};

static void APS5_VABI CaptureWorkerClocks(void* argument, std::uint32_t index) {
    auto& workers = *static_cast<WorkerClocks*>(argument);
    CaptureWorkerClock(&workers.clocks[index], 0);
    ++workers.arrived;
    while (!workers.release) std::this_thread::yield();
}

static void WorkerCountCase() {
    Block block(SizeFor(4, 1, 8, 2, 2));
    ManagerObject manager;
    const ConfigParams config{0, 0x1000f, 0x10000, 0x2bc, "WorkerCount", 0, 0, 0, 0};
    Require(Initialize(manager.storage, block.memory, block.bytes, 4, 1, &config) == 0);
    ISequence* sequence = nullptr;
    Require(Factories(manager.storage, 0)->Create(&sequence, 8, 8, 2, 2, "worker count") == 0);
    WorkerClocks workers;
    Require(sequence->Dispatch(CaptureWorkerClocks, &workers, 4, nullptr) == 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (workers.arrived != 4 && std::chrono::steady_clock::now() < deadline) std::this_thread::yield();
    Require(workers.arrived == 4);
    workers.release = true;
    Require(sequence->Wait() == 0);
    for (const std::uint32_t persistent : {2u, 4u}) {
        Require(SetPersistentThreadCount(manager.storage, 0) == 0);
        for (const int clock : workers.clocks) RequireParked(clock);
        Require(SetPersistentThreadCount(manager.storage, persistent) == 0);
        for (std::uint32_t job = 0; job < persistent; ++job) {
            Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == 0 && sequence->Wait() == 0);
        }
        std::array<std::int64_t, 4> starts{};
        for (std::size_t index = 0; index < starts.size(); ++index) starts[index] = CpuNanos(workers.clocks[index]);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        unsigned int active = 0;
        do {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            active = 0;
            for (std::size_t index = 0; index < starts.size(); ++index) {
                if (CpuNanos(workers.clocks[index]) - starts[index] >= 30000000) ++active;
            }
        } while (active < persistent && std::chrono::steady_clock::now() < until);
        Require(active == persistent);
    }
    Require(Shutdown(manager.storage) == 0);
}

static void APS5_VABI ShutdownGateJob(void* argument, std::uint32_t index) {
    GateJob(argument, index);
    ++static_cast<Order*>(argument)->next;
}

static void ShutdownActiveCase(bool wait, bool queue, bool destroy, std::uint32_t count = 1) {
    for (int round = 0; round < 3; ++round) {
        Block block(SizeFor(1, 1, 4, 2, 2));
        ManagerObject manager;
        Require(Initialize(manager.storage, block.memory, block.bytes, 1, 1, nullptr) == 0);
        ISequenceFactory* factory = Factories(manager.storage, 0);
        ISequence* sequence = nullptr;
        Require(factory->Create(&sequence, 4, 4, 2, 2, "shutdown active") == 0);
        Order order;
        Require(sequence->Dispatch(ShutdownGateJob, &order, count, nullptr) == 0);
        while (!order.started) std::this_thread::yield();
        if (queue) {
            Require(sequence->SyncPoint() == 0);
            Require(sequence->Dispatch(LowJob, &order, 1, nullptr) == 0);
        }
        std::atomic<bool> entered{false};
        std::atomic<bool> returned{false};
        std::thread waiter;
        if (wait) {
            waiter = std::thread([&] {
                entered = true;
                Require(destroy ? factory->Destroy(sequence) == 0 : sequence->Wait() == 0);
                returned = true;
            });
            while (!entered) std::this_thread::yield();
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            Require(!returned);
        }
        std::atomic<bool> stopping{false};
        std::atomic<bool> stopped{false};
        std::thread shutdown([&] {
            stopping = true;
            Require(Shutdown(manager.storage) == 0);
            stopped = true;
        });
        while (!stopping) std::this_thread::yield();
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        Require(!stopped);
        order.release = true;
        shutdown.join();
        if (waiter.joinable()) waiter.join();
        Require(stopped && (!wait || returned));
        Require(order.next == 1);
        Require(Factories(manager.storage, 0) == nullptr);
        Require(Initialize(manager.storage, block.memory, block.bytes, 1, 1, nullptr) == 0);
        Require(Shutdown(manager.storage) == 0);
    }
}

struct ShutdownCrossWait {
    ISequence* sequence;
    std::atomic<bool> entered{false};
    std::atomic<bool> returned{false};
};

static void APS5_VABI ShutdownWaitOther(void* argument, std::uint32_t) {
    auto& state = *static_cast<ShutdownCrossWait*>(argument);
    state.entered = true;
    Require(state.sequence->Wait() == 0);
    state.returned = true;
}

static void ConcurrentWaitCase() {
    for (const bool stop : {false, true}) {
        for (int round = 0; round < 3; ++round) {
            Block block(SizeFor(2, 1, 4, 2, 8));
            ManagerObject manager;
            Require(Initialize(manager.storage, block.memory, block.bytes, 2, 1, nullptr) == 0);
            auto* factory = Factories(manager.storage, 0);
            ISequence* sequence = nullptr;
            Require(factory->Create(&sequence, 2, 2, 1, 8, nullptr) == 0);
            Order order;
            Require(sequence->Dispatch(ShutdownGateJob, &order, 1, nullptr) == 0);
            while (!order.started) std::this_thread::yield();
            std::atomic<std::uint32_t> entered{0};
            std::atomic<std::uint32_t> returned{0};
            std::array<std::thread, 4> waiters;
            for (auto& waiter : waiters) waiter = std::thread([&] {
                ++entered;
                Require(sequence->Wait() == 0);
                ++returned;
            });
            while (entered != waiters.size()) std::this_thread::yield();
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            Require(returned == 0);
            std::thread shutdown;
            if (stop) {
                shutdown = std::thread([&] { Require(Shutdown(manager.storage) == 0); });
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
            }
            order.release = true;
            for (auto& waiter : waiters) waiter.join();
            Require(returned == waiters.size() && order.next == 1);
            if (stop) shutdown.join();
            else {
                Require(sequence->Dispatch(Nothing, nullptr, 1, nullptr) == 0);
                Require(factory->Destroy(sequence) == 0);
                Require(Shutdown(manager.storage) == 0);
            }
        }
    }
}

enum class ShutdownWork { Active, BehindSync, Queued, Partial, Compute };

static void ShutdownCrossWaitCase(ShutdownWork work) {
    const bool compute = work == ShutdownWork::Compute;
    const MemorySizeQueryParams unified{1, 2, 2, 0, 5, 2, 3, 1, 2};
    Block block(compute ? RequiredSize(&unified) : SizeFor(2, 3, 5, 2, 3));
    ManagerObject manager;
    if (compute) Require(InitializeUnified(manager.storage, block.memory, block.bytes, 2, 2, 1, 2, nullptr) == 0);
    else Require(Initialize(manager.storage, block.memory, block.bytes, 2, 3, nullptr) == 0);
    auto* factory = Factories(manager.storage, 0);
    ISequence* producer = nullptr;
    ISequence* consumer = nullptr;
    ISequence* shutdownMarker = nullptr;
    if (compute) Require(UnifiedFactories(manager.storage, 0)->CreateCompute(&producer, 4, 2, 1, 1, nullptr) == 0);
    else Require(factory->Create(&producer, 4, 2, 1, 1, nullptr) == 0);
    Require(factory->Create(&shutdownMarker, 1, 1, 0, 1, nullptr) == 0);
    Require(Factories(manager.storage, 1)->Create(&consumer, 2, 2, 1, 1, nullptr) == 0);
    Order reservation;
    if (work == ShutdownWork::Partial || work == ShutdownWork::Queued) {
        Require(consumer->Dispatch(GateJob, &reservation, 1, nullptr) == 0);
        while (!reservation.started) std::this_thread::yield();
    }
    Order order;
    const std::uint32_t count = work == ShutdownWork::Partial ? 4 : 1;
    Require(producer->Dispatch(ShutdownGateJob, &order, count, nullptr) == 0);
    while (!order.started) std::this_thread::yield();
    if (work == ShutdownWork::BehindSync || compute) Require(producer->SyncPoint() == 0);
    if (compute) {
        alignas(256) static const std::uint32_t code = 0xbf810000u;
        const auto address = reinterpret_cast<std::uintptr_t>(&code);
        static ShaderRegister registers[]{{0x20c, static_cast<std::uint32_t>(address >> 8)}, {0x20d, static_cast<std::uint32_t>(address >> 40) & 0xffu},
                                          {0x207, 1}, {0x208, 1}, {0x209, 1}, {0x212, 0}, {0x213, 0}};
        static ShaderSpecialRegs specials{.dispatch_modifier = 1};
        static const Shader shader{.code = &code, .sh_registers = registers, .specials = &specials, .num_sh_registers = 7};
        Require(producer->DispatchCompute(&shader, nullptr, 1, 1, 1, nullptr) == 0);
    }
    if (work == ShutdownWork::BehindSync || work == ShutdownWork::Queued) {
        Require(producer->Dispatch(LowJob, &order, 1, nullptr) == 0);
    }
    ShutdownCrossWait state{producer};
    Require(consumer->Dispatch(ShutdownWaitOther, &state, 1, nullptr) == 0);
    reservation.release = true;
    while (!state.entered) std::this_thread::yield();
    Require(shutdownMarker->Dispatch(LowJob, &order, 1, nullptr) == 0);
    std::atomic<bool> stopped{false};
    std::thread shutdown([&] {
        Require(Shutdown(manager.storage) == 0);
        stopped = true;
    });
    Require(shutdownMarker->Wait() == 0);
    Require(!stopped && !state.returned && order.next == 0);
    order.release = true;
    shutdown.join();
    Require(state.returned && stopped && order.next == 1);
    Require(Initialize(manager.storage, block.memory, block.bytes, 2, 2, nullptr) == 0);
    Require(Shutdown(manager.storage) == 0);
}

static void ShutdownCrossWaitCase() {
    for (auto work : {ShutdownWork::Active, ShutdownWork::BehindSync, ShutdownWork::Queued, ShutdownWork::Partial, ShutdownWork::Compute}) {
        ShutdownCrossWaitCase(work);
    }
}

int RunJobManagerCase(const char* caseName) {
    const std::string name = caseName;
    if (name == "memory") MemoryCase();
    else if (name == "owned_state") OwnedStateCase();
    else if (name == "validation") ValidationCase();
    else if (name == "dispatch") DispatchCase();
    else if (name == "ordering") OrderingCase();
    else if (name == "limits") LimitsCase();
    else if (name == "node_pool") NodePoolCase();
    else if (name == "sequence_create") SequenceCreateCase();
    else if (name == "nested") NestedCase();
    else if (name == "priority") PriorityCase();
    else if (name == "shutdown") ShutdownCase();
    else if (name == "worker_policy") WorkerPolicyCase();
    else if (name == "worker_wait") WorkerWaitCase(WorkerWaitKind::Sequence);
    else if (name == "worker_child") WorkerWaitCase(WorkerWaitKind::Callback);
    else if (name == "worker_external") WorkerWaitCase(WorkerWaitKind::External);
    else if (name == "worker_wake") WorkerWakeCase();
    else if (name == "worker_dispatch") WorkerDispatchCase();
    else if (name == "worker_spin") WorkerSpinCase();
    else if (name == "worker_count") WorkerCountCase();
    else if (name == "shutdown_running") ShutdownActiveCase(false, false, false);
    else if (name == "shutdown_waiter") ShutdownActiveCase(true, false, false);
    else if (name == "shutdown_queued") ShutdownActiveCase(true, true, false);
    else if (name == "shutdown_destroy") ShutdownActiveCase(true, true, true);
    else if (name == "shutdown_partial") ShutdownActiveCase(true, false, false, 4);
    else if (name == "shutdown_cross_wait") ShutdownCrossWaitCase();
    else if (name == "concurrent_wait") ConcurrentWaitCase();
    else return 2;
    return 0;
}

#ifndef ANYPS5_JOB_MANAGER_REFERENCE
int main(int argc, char** argv) {
    return RunJobManagerCase(argc > 1 ? argv[1] : "");
}
#endif
