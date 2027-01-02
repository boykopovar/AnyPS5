#include "prx/libSceNpCommon/include/Api.hpp"
#include "prx/libSceUserService/UserService.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "SceTypes.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <stdexcept>
#include <cstring>
#include <limits>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <csignal>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

extern "C" void APS5_Test_SetFinalThreadReleaseHook(Pthread thread, void (*hook)(Pthread));

namespace {

constexpr int NpIpcAlreadyInitialized = static_cast<int>(0x80559D00);
constexpr int NpIpcNotInitialized = static_cast<int>(0x80559D01);
constexpr int NpOutOfMemory = static_cast<int>(0x80550005);
constexpr int NpNullObject = static_cast<int>(0x80558005);
constexpr int NpNotInitialized = static_cast<int>(0x80558001);
constexpr int NpAlreadyInitialized = static_cast<int>(0x80558002);
constexpr int NpAlreadyQueued = static_cast<int>(0x80558006);
constexpr int NpUtilInvalid = static_cast<int>(0x80550601);
constexpr int NpUtilBufferTooSmall = static_cast<int>(0x80550602);
constexpr int NpUtilOutOfRange = static_cast<int>(0x8055060A);
constexpr int NpUtilInvalidCharacter = static_cast<int>(0x80550608);
constexpr int NpInvalidFormat = static_cast<int>(0x80558003);
constexpr int NpInvalidCharacter = static_cast<int>(0x80558004);
constexpr int NpBufferTooSmall = static_cast<int>(0x80558008);
constexpr int NpObjectAlreadyInitialized = static_cast<int>(0x80559E03);
constexpr int NpTimedOut = static_cast<int>(0x8055800B);
constexpr int NpCanceled = static_cast<int>(0x80558010);
constexpr int NpOutOfRange = static_cast<int>(0x8055800E);
constexpr int NpInvalidArgument = static_cast<int>(0x80558009);
constexpr int NpEventFlagBusy = static_cast<int>(0x8055800C);
constexpr int NpSemaBusy = static_cast<int>(0x8055800D);
constexpr int NpCondTimedOut = static_cast<int>(0x8055800B);
constexpr int NpStreamBufferTooSmall = static_cast<int>(0x80559E0D);
constexpr int NpTitleIdInvalid = static_cast<int>(0x80559E11);
constexpr int NpUtilParseOutOfRange = static_cast<int>(0x8055060A);
constexpr int NpTitleIdBufferTooSmall = static_cast<int>(0x80559E0D);
constexpr int NpTitleSecretInvalid = static_cast<int>(0x80559E11);
constexpr int NpStreamShort = static_cast<int>(0x80559E10);
constexpr int KernelNotPermitted = static_cast<int>(0x80020001);
constexpr int KernelNoSuchObject = static_cast<int>(0x80020003);
constexpr int NpJsonTooDeep = static_cast<int>(0x80550603);
constexpr int NpServerErrorBadCode = static_cast<int>(0x80559C02);
constexpr std::uint32_t EventFlagWaitAnd = 1;
constexpr std::uint32_t EventFlagShared = 0x100;

void Require(bool value, const char* message) {
    if (value) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

void* APS5_VABI ReturnArgument(void* arg) {
    Pthread self {};
    Require(sceNpThreadGetId(&self) == 0 && self != nullptr, "a created thread can read its id");
    return arg;
}

void TestAtomics() {
    std::int32_t value = 5;
    Require(sceNpAtomicInc32(&value) == 5 && value == 6, "increment returns the previous value");
    Require(sceNpAtomicDec32(&value) == 6 && value == 5, "decrement returns the previous value");
    Require(sceNpAtomicCas32(&value, 4, 9) == 5 && value == 5, "a failed compare-and-swap returns the current value");
    Require(sceNpAtomicCas32(&value, 5, 9) == 5 && value == 9, "a successful compare-and-swap returns the previous value");
}

void TestSemaphoresAndFlags() {
    KernelSema sema {};
    Require(sceNpCreateSema(&sema, 0, 0, 2, "NpSema") == 0, "a semaphore is created");
    Require(sceNpPollSema(sema) == NpSemaBusy, "an empty semaphore reports the busy error");
    Require(sceNpSignalSema(sema) == 0 && sceNpPollSema(sema) == 0, "a signalled semaphore can be taken once");
    Require(sceNpDeleteSema(sema) == 0, "the semaphore is deleted");

    KernelEventFlag flag {};
    Require(sceNpCreateEventFlag(&flag, "NpFlag", 0, 0) == 0, "an event flag is created");
    std::uint64_t result = 0;
    Require(sceNpPollEventFlag(flag, 1, EventFlagWaitAnd, &result) == NpEventFlagBusy, "a clear event flag reports the busy error");
    Require(sceNpSetEventFlag(flag, 1) == 0 && sceNpPollEventFlag(flag, 1, EventFlagWaitAnd, &result) == 0 && result == 1, "a set bit is polled");
    Require(sceNpSetEventFlag(flag, 6) == 0 && sceNpClearEventFlag(flag, 5) == 0, "bits are set and then masked");
    Require(sceNpPollEventFlag(flag, 2, EventFlagWaitAnd, &result) == NpEventFlagBusy, "a bit outside the clear mask is cleared");
    Require(sceNpPollEventFlag(flag, 5, EventFlagWaitAnd, &result) == 0 && result == 5, "bits inside the clear mask stay set");
    int waiting = -1;
    Require(sceNpCancelEventFlag(flag, 0x10, &waiting) == 0 && waiting == 0, "a cancel with no waiter reports none");
    Require(sceNpPollEventFlag(flag, 0x10, EventFlagWaitAnd, &result) == 0 && result == 0x10, "a cancel sets the pattern it is given");
    Require(sceNpDeleteEventFlag(flag) == 0, "the event flag is deleted");
}

void TestEventFlagClearAndCancel() {
    KernelEventFlag flag {};
    Require(sceNpCreateEventFlag(&flag, "NpClearFlag", 0, 0) == 0, "an event flag is created");
    std::uint64_t result = 0;
    Require(sceNpSetEventFlag(flag, 0b111) == 0 && sceNpClearEventFlag(flag, 0b101) == 0, "the pattern is set and masked");
    Require(sceNpPollEventFlag(flag, 0b010, EventFlagWaitAnd, &result) == NpEventFlagBusy, "a clear keeps only the bits of its pattern");
    Require(sceNpPollEventFlag(flag, 0b101, EventFlagWaitAnd, &result) == 0 && result == 0b101, "a clear leaves the masked bits set");
    int waiting = -1;
    Require(sceNpCancelEventFlag(flag, 0b1000, &waiting) == 0 && waiting == 0, "a cancel reports no waiting thread");
    Require(sceNpPollEventFlag(flag, 0b101, EventFlagWaitAnd, &result) == NpEventFlagBusy, "a cancel replaces the old pattern");
    Require(sceNpPollEventFlag(flag, 0b1000, EventFlagWaitAnd, &result) == 0 && result == 0b1000, "a cancel sets its pattern");
    Require(sceNpDeleteEventFlag(flag) == 0, "the event flag is deleted");
}

struct CondWaiter {
    PthreadMutex* mutex;
    PthreadCond* cond;
    int (APS5_VABI* wait)(PthreadCond*, PthreadMutex*);
    bool ready = false;
    bool released = false;
};

void* APS5_VABI WaitOnCondition(void* arg) {
    auto* waiter = static_cast<CondWaiter*>(arg);
    Require(sceNpMutexLock(waiter->mutex) == 0, "the waiter locks the mutex");
    waiter->ready = true;
    while (!waiter->released) Require(waiter->wait(waiter->cond, waiter->mutex) == 0, "the wait ends without an error");
    Require(sceNpMutexUnlock(waiter->mutex) == 0, "the waiter holds the mutex after the wait");
    return nullptr;
}

template <typename TWake>
void WakeWaiter(PthreadCond* cond, int (APS5_VABI* wait)(PthreadCond*, PthreadMutex*), TWake wake) {
    PthreadMutex mutex {};
    Require(sceNpMutexInit(&mutex, "NpCondMutex", 0) == 0, "a mutex is created");
    CondWaiter waiter {&mutex, cond, wait};
    Pthread thread {};
    Require(sceNpCreateThread(&thread, WaitOnCondition, &waiter, 0, 0x10000, 0, "NpCondWaiter") == 0, "the waiter is created");
    for (bool ready = false; !ready;) {
        Require(sceNpMutexLock(&mutex) == 0, "the main thread locks the mutex");
        ready = waiter.ready;
        if (!ready) {
            Require(sceNpMutexUnlock(&mutex) == 0, "the main thread unlocks the mutex");
            std::this_thread::yield();
        }
    }
    waiter.released = true;
    Require(wake(thread) == 0, "the waiter is signalled");
    Require(sceNpMutexUnlock(&mutex) == 0, "the main thread unlocks the mutex");
    Require(sceNpJoinThread(thread, nullptr) == 0, "the woken waiter is joined");
    Require(sceNpMutexDestroy(&mutex) == 0, "the mutex is destroyed");
}

void TestConditionWakeups() {
    PthreadCond cond {};
    Require(sceNpCondInit(&cond, "NpCond", 0) == 0, "a condition is created");
    WakeWaiter(&cond, sceNpCondWait, [&](Pthread) { return sceNpCondSignalAll(&cond); });
    WakeWaiter(&cond, sceNpCondWait, [&](Pthread thread) { return sceNpCondSignalTo(&cond, thread); });
    Require(sceNpCondDestroy(&cond) == 0, "the condition is destroyed");
    PthreadCond lightweight {};
    Require(sceNpLwCondInit(&lightweight, "NpLwCond") == 0, "a lightweight condition is created");
    WakeWaiter(&lightweight, sceNpLwCondWait, [&](Pthread) { return sceNpLwCondSignal(&lightweight); });
    WakeWaiter(&lightweight, sceNpLwCondWait, [&](Pthread) { return sceNpLwCondSignalAll(&lightweight); });
    WakeWaiter(&lightweight, sceNpLwCondWait, [&](Pthread thread) { return sceNpLwCondSignalTo(&lightweight, thread); });
    Require(sceNpLwCondDestroy(&lightweight) == 0, "the lightweight condition is destroyed");
}

void TestSharedEventFlags() {
    KernelEventFlag creator {};
    Require(sceNpCreateEventFlag(&creator, "NpSharedFlag", EventFlagShared, 0) == 0, "a shared event flag is created");
    KernelEventFlag opened {};
    Require(sceNpOpenEventFlag(&opened, "NpSharedFlag") == 0 && opened != creator, "the shared event flag is opened by name");
    std::uint64_t result = 0;
    Require(sceNpSetEventFlag(opened, 2) == 0 && sceNpPollEventFlag(creator, 2, EventFlagWaitAnd, &result) == 0 && result == 2,
        "a bit set through the opened handle is polled through the creator");
    Require(sceNpCloseEventFlag(creator) == KernelNotPermitted, "the creator handle is not closed");
    Require(sceNpCloseEventFlag(opened) == 0, "the opened handle is closed");
    Require(sceNpCloseEventFlag(opened) == KernelNoSuchObject, "a closed handle is gone");
    Require(sceNpDeleteEventFlag(creator) == 0, "the creator deletes the shared event flag");
}

void TestThreads() {
    Require(sceNpThreadGetId(nullptr) == NpInvalidArgument, "a null thread id output is refused");
    errno = 71;
    Require(sceNpThreadGetId(reinterpret_cast<Pthread*>(0x10)) == NpInvalidArgument && errno == 71, "an unwritable thread id output is refused and errno is kept");
    Pthread thread {};
    int marker = 0;
    Require(sceNpCreateThread(&thread, ReturnArgument, &marker, 0, 0x10000, 0, "NpThread") == 0, "a thread is created");
    void* value = nullptr;
    Require(sceNpJoinThread(thread, &value) == 0 && value == &marker, "the thread is joined with its return value");
}

void UseAllocator(const NpAllocator& allocator) {
    auto* block = static_cast<std::uint8_t*>(allocator.allocate(64, allocator.context));
    Require(block != nullptr, "the allocator hands out memory");
    block[63] = 0x5A;
    block = static_cast<std::uint8_t*>(allocator.reallocate(block, 256, allocator.context));
    Require(block != nullptr && block[63] == 0x5A, "reallocation keeps the contents");
    allocator.release(block, allocator.context);
    allocator.release(nullptr, allocator.context);
}

std::size_t AvailableFlexibleMemory() {
    std::size_t available = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&available) == 0, "the flexible memory budget is readable");
    return available;
}

void TestRefusedMemoryHeaps() {
    const auto available = AvailableFlexibleMemory();
    void* other = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&other, 0x4000, 3, 0, "np-other") == 0, "another mapping is made");
    *static_cast<int*>(other) = 71;
    const auto remaining = AvailableFlexibleMemory();
    const std::string longName(32, 'n');
    for (void* const address : {static_cast<void*>(nullptr), other}) {
        NpMemoryHeap heap {};
        heap.memory.address = address;
        const auto refused = [&](std::uint64_t size, const char* name, int error, int code) {
            errno = 0;
            Require(sceNpMemoryHeapInit(&heap, size, name) == error && errno == code, "a memory heap reports why it was refused");
            Require(heap.memory.address == address && heap.memory.size == 0 && heap.heap.mspace == nullptr, "a refused memory heap is left alone");
            Require(AvailableFlexibleMemory() == remaining, "a refused memory heap keeps no memory");
            Require(*static_cast<int*>(other) == 71, "a refused memory heap leaves other mappings alone");
        };
        refused(0x10000, longName.c_str(), SCE_KERNEL_ERROR_ENAMETOOLONG, 63);
        refused(0x10000, nullptr, SCE_KERNEL_ERROR_EFAULT, 14);
        refused(0x10000, reinterpret_cast<const char*>(0x10), SCE_KERNEL_ERROR_EFAULT, 14);
        refused(remaining + 0x4000, "np-test", SCE_KERNEL_ERROR_ENOMEM, 0);
    }
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(other), 0x4000) == 0 && AvailableFlexibleMemory() == available, "the other mapping is released");
}

void TestHeaps() {
    NpMemoryHeap memoryHeap {};
    Require(sceNpMemoryHeapInit(nullptr, 0x1000, "np-test") == NpNullObject, "a null memory heap is refused");
    Require(sceNpMemoryHeapInit(&memoryHeap, 0x1001, "np-test") == 0, "a memory heap is created");
    Require(memoryHeap.memory.size == 0x4000 && memoryHeap.memory.address != nullptr && memoryHeap.heap.mspace != nullptr,
        "the memory heap size is rounded up to 16 KiB");
    NpAllocatorEx allocatorEx {};
    sceNpMemoryHeapGetAllocatorEx(&memoryHeap, 0x1234, &allocatorEx);

    Require(allocatorEx.allocator.context == &memoryHeap && allocatorEx.outOfMemoryError == 0x1234,
        "the extended allocator carries the caller's error code");
    UseAllocator(allocatorEx.allocator);
    NpAllocator memoryAllocator {};
    sceNpMemoryHeapGetAllocator(&memoryHeap, &memoryAllocator);
    Require(memoryAllocator.context == &memoryHeap && memoryAllocator.allocate == allocatorEx.allocator.allocate,
        "the memory heap allocator getter writes the allocator");
    sceNpMemoryHeapDestroy(&memoryHeap);

    Require(memoryHeap.memory.address == nullptr && memoryHeap.heap.mspace == nullptr, "destroying clears the memory heap");

    NpKernelMemory memory {};
    void* address = nullptr;
    Require(sceNpAllocateKernelMemoryWithAlignment(0x10, "np-test", &address, nullptr) == NpNullObject,
        "kernel memory needs an object");
    Require(sceNpAllocateKernelMemoryWithAlignment(0x10, "np-test", &address, &memory) == 0
            && address == memory.address && memory.size == 0x4000,
        "kernel memory is mapped in 16 KiB units");
    NpHeap heap {};
    Require(sceNpHeapInit(&heap, memory.address, memory.size, "np-test") == 0 && heap.mspace != nullptr, "a heap is created");
    NpAllocator allocator {};
    sceNpHeapGetAllocator(&heap, &allocator);

    Require(allocator.context == &heap, "the heap allocator uses the heap as its context");
    UseAllocator(allocator);
    errno = 71;
    sceNpHeapGetAllocator(&heap, reinterpret_cast<NpAllocator*>(0x10));
    sceNpMemoryHeapGetAllocator(&memoryHeap, reinterpret_cast<NpAllocator*>(0x10));
    sceNpMemoryHeapGetAllocatorEx(&memoryHeap, 0x1234, reinterpret_cast<NpAllocatorEx*>(0x10));
    sceNpGlobalHeapGetAllocator(reinterpret_cast<NpAllocator*>(0x10));
    sceNpGlobalHeapGetAllocatorEx(reinterpret_cast<NpAllocatorEx*>(0x10));
    Require(errno == 71, "unwritable allocator outputs are skipped and errno is kept");
    NpHeapStat stat {};
    Require(sceNpHeapGetStat(&heap, &stat) == 0 && stat.maxInuseSize >= stat.currentInuseSize, "heap statistics are reported");
    errno = 71;
    Require(sceNpHeapGetStat(reinterpret_cast<const NpHeap*>(0x10), &stat) == NpInvalidArgument && errno == 71, "an unreadable heap is refused and errno is kept");
    Require(sceNpHeapGetStat(&heap, reinterpret_cast<NpHeapStat*>(0x10)) == NpInvalidArgument && errno == 71, "an unwritable heap statistics output is refused and errno is kept");
    sceNpHeapDestroy(&heap);

    Require(heap.mspace == nullptr, "destroying clears the heap");
    Require(sceNpFreeKernelMemory(&memory) == 0 && memory.address == nullptr, "kernel memory is released");
    Require(sceNpFreeKernelMemory(nullptr) == NpNullObject, "freeing needs an object");

    Require(sceNpAllocateKernelMemoryNoAlignment(0x4000, "np-test", &address, nullptr) == NpNullObject,
        "unaligned kernel memory allocation needs an object");
    address = nullptr;
    Require(sceNpAllocateKernelMemoryNoAlignment(0x4000, "np-test", &address, &memory) == 0
            && address != nullptr && address == memory.address && memory.size == 0x4000,
        "kernel memory allocation writes the mapped address");
    Require(sceNpFreeKernelMemory(&memory) == 0 && memory.address == nullptr, "kernel memory is released");
    Require(sceNpAllocateKernelMemoryNoAlignment(0x4000, "np-test", nullptr, &memory) == 0 && memory.address != nullptr,
        "kernel memory allocation accepts a null address output");
    Require(sceNpFreeKernelMemory(&memory) == 0 && memory.address == nullptr, "kernel memory is released");
    errno = 71;
    Require(sceNpAllocateKernelMemoryNoAlignment(0x4000, "np-test", reinterpret_cast<void**>(std::uintptr_t{0x10}), &memory) == NpInvalidArgument && errno == 71,
        "kernel memory allocation fails on unwritable address pointer");
    Require(sceNpFreeKernelMemory(&memory) == 0 && memory.address == nullptr, "kernel memory is released");

    Require(sceNpArchInit() == 0 && sceNpArchInit() == 0, "the library initialises more than once");
    NpAllocatorEx* global = sceNpGlobalHeapGetAllocatorExPtr();
    Require(global->outOfMemoryError == NpOutOfMemory, "the global allocator reports the library's out-of-memory error");
    NpAllocator globalAllocator {};
    sceNpGlobalHeapGetAllocator(&globalAllocator);
    NpAllocatorEx globalAllocatorEx {};
    sceNpGlobalHeapGetAllocatorEx(&globalAllocatorEx);
    Require(globalAllocator.context == global->allocator.context && globalAllocator.allocate == global->allocator.allocate
            && globalAllocatorEx.allocator.context == global->allocator.context && globalAllocatorEx.outOfMemoryError == NpOutOfMemory,
        "the global allocator getters write the global heap allocator");
    NpAllocator* globalPointer = sceNpGlobalHeapGetAllocatorPtr();
    Require(globalPointer != nullptr && globalPointer->context == global->allocator.context && globalPointer->allocate == global->allocator.allocate,
        "sceNpGlobalHeapGetAllocatorPtr returns the global heap allocator");
    UseAllocator(*globalPointer);
    UseAllocator(global->allocator);
    sceNpArchTerm();

    std::array<std::uint32_t, 16> randoms {};
    for (auto& value : randoms) value = sceNpGetRandom();
    Require(std::any_of(randoms.begin() + 1, randoms.end(), [&](std::uint32_t value) { return value != randoms[0]; }),
        "sceNpGetRandom returns varying values");

    UseAllocator(sceNpGlobalHeapGetAllocatorExPtr()->allocator);
    sceNpArchTerm();

    Require(sceNpIpc2ClientTerm() == NpIpcNotInitialized, "the ipc client must be started before it stops");
    Require(sceNpIpc2ClientInit() == 0 && sceNpIpc2ClientInit() == NpIpcAlreadyInitialized, "the ipc client starts once");
    Require(sceNpIpc2ClientTerm() == 0 && sceNpIpc2ClientInit() == 0 && sceNpIpc2ClientTerm() == 0, "the ipc client restarts");
}

struct AllocatorRecord {
    std::array<std::uint8_t, 256> block {};
    std::size_t size = 0;
    void* released = nullptr;
    bool fail = false;
};

void* APS5_VABI RecordAllocate(std::size_t size, void* context) {
    auto* record = static_cast<AllocatorRecord*>(context);
    record->size = size;
    return record->fail ? nullptr : record->block.data();
}

void APS5_VABI RecordRelease(void* pointer, void* context) {
    static_cast<AllocatorRecord*>(context)->released = pointer;
}

void TestObjects() {
    AllocatorRecord record {};
    NpAllocator allocator {RecordAllocate, nullptr, RecordRelease, &record};
    void* object = _ZN3sce2np6ObjectnwEmR14SceNpAllocator(40, &allocator);
    NpAllocator* stored = nullptr;
    std::memcpy(&stored, record.block.data(), sizeof(stored));

    Require(object == record.block.data() + 16 && record.size == 56 && stored == &allocator,
        "an object is allocated behind a 16-byte header that keeps its allocator");
    AllocatorRecord other {};
    NpAllocator otherAllocator {RecordAllocate, nullptr, RecordRelease, &other};
    _ZN3sce2np6ObjectdlEPvR14SceNpAllocator(object, &otherAllocator);

    Require(record.released == record.block.data() && other.released == nullptr, "an object is freed through the allocator it was allocated with");
    record.released = nullptr;
    _ZN3sce2np6ObjectdaEPv(_ZN3sce2np6ObjectnaEmR14SceNpAllocator(0, &allocator));

    Require(record.size == 16 && record.released == record.block.data(), "an array is allocated and freed the same way");
    NpAllocatorEx allocatorEx {allocator, 0x1234};
    record.released = nullptr;
    object = _ZN3sce2np6ObjectnwEmR16SceNpAllocatorEx(8, &allocatorEx);
    std::memcpy(&stored, record.block.data(), sizeof(stored));

    Require(object == record.block.data() + 16 && stored == &allocatorEx.allocator, "an extended allocator keeps its own address in the header");
    _ZN3sce2np6ObjectdaEPvR16SceNpAllocatorEx(object, &allocatorEx);
    Require(record.released == record.block.data(), "an object from an extended allocator is freed through it");
    record.released = nullptr;
    _ZN3sce2np6ObjectdlEPv(_ZN3sce2np6ObjectnaEmR16SceNpAllocatorEx(8, &allocatorEx));
    _ZN3sce2np6ObjectdlEPvR16SceNpAllocatorEx(nullptr, &allocatorEx);
    _ZN3sce2np6ObjectdaEPvR14SceNpAllocator(nullptr, &allocator);

    Require(record.released == record.block.data(), "freeing a null object does nothing");
    record.fail = true;
    Require(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(8, &allocator) == nullptr && _ZN3sce2np6ObjectnwEmR16SceNpAllocatorEx(8, &allocatorEx) == nullptr,
        "a failed allocation returns null");
}

void TestAllocatorEx() {
    NpMemoryHeap memoryHeap {};
    Require(sceNpMemoryHeapInit(&memoryHeap, 0x1000, "np-test") == 0, "a memory heap is created");
    NpAllocatorEx allocator {};
    sceNpMemoryHeapGetAllocatorEx(&memoryHeap, 0x1234, &allocator);

    Require(_sceNpAllocatorExConvertAllocator(&allocator) == &allocator.allocator, "the extended allocator converts to its allocator");
    auto* block = static_cast<std::uint8_t*>(_sceNpAllocatorExMalloc(&allocator, 16));
    Require(block != nullptr, "the extended allocator hands out memory");
    block[15] = 0x5A;
    block = static_cast<std::uint8_t*>(_sceNpAllocatorExRealloc(&allocator, block, 128));
    Require(block != nullptr && block[15] == 0x5A, "reallocation keeps the contents");
    _sceNpAllocatorExFree(&allocator, block);
    char* copy = _sceNpAllocatorExStrdup(&allocator, "np-common");

    Require(copy != nullptr && std::strcmp(copy, "np-common") == 0, "a string is duplicated");
    _sceNpAllocatorExFree(&allocator, copy);
    copy = _sceNpAllocatorExStrndup(&allocator, "np-common", 2);
    Require(copy != nullptr && std::strcmp(copy, "np") == 0, "a duplicated prefix is terminated");
    _sceNpAllocatorExFree(&allocator, copy);
    copy = _sceNpAllocatorExStrndup(&allocator, "np", 16);

    Require(copy != nullptr && std::strcmp(copy, "np") == 0, "a short string is duplicated whole");
    _sceNpAllocatorExFree(&allocator, copy);
    sceNpMemoryHeapDestroy(&memoryHeap);
    AllocatorRecord record {};
    record.fail = true;
    NpAllocatorEx failing {{RecordAllocate, nullptr, RecordRelease, &record}, 0};

    Require(_sceNpAllocatorExStrdup(&failing, "abc") == nullptr && record.size == 4, "a failed duplicate returns null after asking for the string and its terminator");
    Require(_sceNpAllocatorExStrndup(&failing, "abcdef", 3) == nullptr && record.size == 4, "a failed prefix duplicate returns null");
    _sceNpAllocatorExFree(&failing, record.block.data());
    Require(record.released == record.block.data(), "freeing goes through the allocator");
}

void TestObjectsThroughStoredAllocator() {
    AllocatorRecord record {};
    NpAllocator allocator {RecordAllocate, nullptr, RecordRelease, &record};
    NpAllocatorEx allocatorEx {allocator, 0x1234};
    AllocatorRecord other {};
    NpAllocator otherAllocator {RecordAllocate, nullptr, RecordRelease, &other};
    NpAllocatorEx otherEx {otherAllocator, 0};

    record.block.fill(0xAA);
    void* object = _ZN3sce2np6ObjectnaEmR16SceNpAllocatorEx(24, &allocatorEx);
    Require(object == record.block.data() + 16 && record.size == 40, "an extended array is allocated behind the header");
    Require(std::all_of(record.block.begin() + 8, record.block.begin() + 16, [](std::uint8_t b) { return b == 0xAA; }),
        "the second half of the header is left as the allocator returned it");
    _ZN3sce2np6ObjectdlEPvR16SceNpAllocatorEx(object, &otherEx);
    Require(record.released == record.block.data() && other.released == nullptr, "delete with an extended allocator frees through the stored one");

    record.released = nullptr;
    _ZN3sce2np6ObjectdaEPvR14SceNpAllocator(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(8, &allocator), &otherAllocator);
    Require(record.released == record.block.data() && other.released == nullptr, "delete[] with an allocator frees through the stored one");

    record.released = nullptr;
    _ZN3sce2np6ObjectdaEPvR16SceNpAllocatorEx(_ZN3sce2np6ObjectnwEmR16SceNpAllocatorEx(8, &allocatorEx), &otherEx);
    Require(record.released == record.block.data() && other.released == nullptr, "delete[] with an extended allocator frees through the stored one");

    Require(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(SIZE_MAX - 15, &allocator) == record.block.data() + 16 && record.size == 0,
        "the size plus the header wraps unchecked, so a succeeding allocator is asked for 0 bytes");

    record.fail = true;
    Require(_ZN3sce2np6ObjectnaEmR14SceNpAllocator(8, &allocator) == nullptr && _ZN3sce2np6ObjectnaEmR16SceNpAllocatorEx(8, &allocatorEx) == nullptr,
        "a failed array allocation returns null");
}

template <typename Call>
bool RefusedUnmapped(Call call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void TestAllocatorGuestPointers() {
    auto* unmapped = reinterpret_cast<NpAllocatorEx*>(std::uintptr_t{0x10});
    AllocatorRecord record {};
    NpAllocatorEx allocatorEx {{RecordAllocate, nullptr, RecordRelease, &record}, 0};
    errno = 71;
    Require(RefusedUnmapped([&] { _sceNpAllocatorExMalloc(unmapped, 8); }) && RefusedUnmapped([&] { _sceNpAllocatorExRealloc(unmapped, nullptr, 8); }) &&
                RefusedUnmapped([&] { _sceNpAllocatorExFree(unmapped, record.block.data()); }) && record.size == 0 && record.released == nullptr,
        "an unmapped extended allocator is refused before any callback");
    Require(RefusedUnmapped([&] { _ZN3sce2np6ObjectnwEmR14SceNpAllocator(8, &unmapped->allocator); }) &&
                RefusedUnmapped([&] { _ZN3sce2np6ObjectnaEmR16SceNpAllocatorEx(8, unmapped); }),
        "allocating an object through an unmapped allocator is refused");
    Require(RefusedUnmapped([&] { _ZN3sce2np6ObjectdlEPv(reinterpret_cast<void*>(std::uintptr_t{0x20})); }),
        "freeing an object whose header is unmapped is refused");
    void* object = _ZN3sce2np6ObjectnwEmR16SceNpAllocatorEx(8, &allocatorEx);
    auto* stale = reinterpret_cast<NpAllocator*>(std::uintptr_t{0x10});
    std::memcpy(record.block.data(), &stale, sizeof(stale));
    Require(RefusedUnmapped([&] { _ZN3sce2np6ObjectdaEPv(object); }) && record.released == nullptr,
        "freeing an object whose stored allocator is unmapped is refused");
    Require(errno == 71, "refused allocator calls keep errno");
}

struct SemaphoreWaiter {
    NpSemaphoreObject* semaphore;
    std::atomic<bool> started {false};
    std::atomic<bool> done {false};
    int result = -1;
};

void* APS5_VABI WaitOnSemaphore(void* arg) {
    auto* waiter = static_cast<SemaphoreWaiter*>(arg);
    waiter->started = true;
    waiter->result = _ZN3sce2np9Semaphore4WaitEj(waiter->semaphore, 0);
    waiter->done = true;
    return nullptr;
}

void PanicOnUninitializedSemaphore(const char* mode, const std::filesystem::path& marker) {
    NpSemaphoreObject semaphore {};
    _ZN3sce2np9SemaphoreC1Ev(&semaphore);
    try {
        if (std::strcmp(mode, "--semaphore-panic-wait") == 0) _ZN3sce2np9Semaphore4WaitEj(&semaphore, 0);
        else _ZN3sce2np9Semaphore6SignalEv(&semaphore);
    } catch (const std::invalid_argument&) {
    }
    std::FILE* file = std::fopen(marker.string().c_str(), "w");
    if (file != nullptr) {
        std::fputs("returned", file);
        std::fclose(file);
    }
}

struct PanicChildResult {
    bool launched = false;
    bool aborted = false;
};

PanicChildResult RunSemaphorePanicChild(const char* program, const char* mode, const std::filesystem::path& marker) {
#ifdef _WIN32
    std::wstring executable(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, executable.data(), static_cast<DWORD>(executable.size()));
    Require(length != 0 && length < executable.size(), "the test executable path must be readable");
    executable.resize(length);
    const std::wstring wideMode(mode, mode + std::strlen(mode));
    std::wstring command = L"\"" + executable + L"\" " + wideMode + L" \"" + marker.wstring() + L"\"";
    STARTUPINFOW startup {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION child {};
    if (CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr, &startup, &child) == 0) return {};
    WaitForSingleObject(child.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(child.hProcess, &code);
    CloseHandle(child.hThread);
    CloseHandle(child.hProcess);
    constexpr DWORD WindowsAbortExitCode = 3;
    constexpr DWORD WindowsFailFastExitCode = 0xC0000409;
    return {true, code == WindowsAbortExitCode || code == WindowsFailFastExitCode};
#else
    const pid_t child = ::fork();
    Require(child >= 0, "the panic child forks");
    if (child == 0) {
        const rlimit core {1, 1};
        setrlimit(RLIMIT_CORE, &core);
        ::execl(std::filesystem::absolute(program).c_str(), program, mode, marker.c_str(), static_cast<char*>(nullptr));
        ::_exit(127);
    }
    int status = 0;
    Require(::waitpid(child, &status, 0) == child, "the panic child is waited for");
    return {true, WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT};
#endif
}

void TestSemaphoreObjects(const char* program) {
    NpSemaphoreObject semaphore {};
    _ZN3sce2np9SemaphoreC1Ev(&semaphore);
    Require(semaphore.vtable != nullptr && !_ZNK3sce2np9Semaphore6IsInitEv(&semaphore), "a semaphore starts uninitialized");
    const std::filesystem::path marker = std::filesystem::temp_directory_path() /
        ("np-semaphore-panic-" + std::to_string(static_cast<unsigned long long>(std::chrono::steady_clock::now().time_since_epoch().count())));
    for (const char* mode : {"--semaphore-panic-wait", "--semaphore-panic-signal"}) {
        std::error_code ignored;
        std::filesystem::remove(marker, ignored);
        const PanicChildResult result = RunSemaphorePanicChild(program, mode, marker);
        Require(result.launched, "the uninitialized semaphore panic child starts");
        Require(result.aborted && !std::filesystem::exists(marker), "an uninitialized semaphore halts on Wait and Signal instead of returning");
    }
    std::error_code ignored;
    std::filesystem::remove(marker, ignored);
    Require(_ZN3sce2np9Semaphore6CreateEiiPKc(&semaphore, 3, 2, "NpSemaphoreBad") < 0 && !_ZNK3sce2np9Semaphore6IsInitEv(&semaphore),
        "a refused Create leaves the semaphore uninitialized");
    Require(_ZN3sce2np9Semaphore6CreateEiiPKc(&semaphore, 0, 2, "NpSemaphoreObject") == 0 && _ZNK3sce2np9Semaphore6IsInitEv(&semaphore),
        "a semaphore is created");
    Require(_ZN3sce2np9Semaphore6CreateEiiPKc(&semaphore, 0, 2, "NpSemaphoreObject") == NpObjectAlreadyInitialized
        && _ZN3sce2np9Semaphore4OpenEPKc(&semaphore, "NpSemaphoreObject") == NpObjectAlreadyInitialized, "a second Create or Open is refused");
    Require(_ZN3sce2np9Semaphore4WaitEj(&semaphore, 1000) == NpTimedOut, "a timed wait on an empty semaphore times out");
    KernelUseconds timeout = 1000;
    Require(sceNpWaitSema(semaphore.sema, &timeout) == NpTimedOut, "sceNpWaitSema maps the kernel timeout");
    Require(_ZN3sce2np9Semaphore6SignalEv(&semaphore) == 0 && _ZN3sce2np9Semaphore4WaitEj(&semaphore, 0) == 0, "a signal is taken by a wait without a timeout");
    Require(_ZN3sce2np9Semaphore6SignalEv(&semaphore) == 0 && _ZN3sce2np9Semaphore6SignalEv(&semaphore) == 0
        && _ZN3sce2np9Semaphore6SignalEv(&semaphore) < 0, "a signal past the maximum count is refused");
    Require(_ZN3sce2np9Semaphore4WaitEj(&semaphore, 1000) == 0 && _ZN3sce2np9Semaphore4WaitEj(&semaphore, 1000) == 0,
        "each signal is taken once");

    SemaphoreWaiter waiter {&semaphore};
    Pthread thread {};
    Require(sceNpCreateThread(&thread, WaitOnSemaphore, &waiter, 0, 0x10000, 0, "NpSemaphoreWaiter") == 0, "a waiting thread is created");
    while (!waiter.started) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    Require(!waiter.done && _ZN3sce2np9Semaphore6SignalEv(&semaphore) == 0, "the waiter blocks until a signal");
    void* value = nullptr;
    Require(sceNpJoinThread(thread, &value) == 0 && waiter.result == 0, "a signal wakes the waiter");
    _ZN3sce2np9Semaphore7DestroyEv(&semaphore);
    _ZN3sce2np9Semaphore7DestroyEv(&semaphore);
    Require(!_ZNK3sce2np9Semaphore6IsInitEv(&semaphore), "Destroy leaves the semaphore uninitialized and may be repeated");

    AllocatorRecord record {};
    NpAllocator allocator {RecordAllocate, nullptr, RecordRelease, &record};
    auto* owned = static_cast<NpSemaphoreObject*>(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(sizeof(NpSemaphoreObject), &allocator));
    _ZN3sce2np9SemaphoreC1Ev(owned);
    Require(_ZN3sce2np9Semaphore6CreateEiiPKc(owned, 1, 1, "NpSemaphoreOwned") == 0, "an allocated semaphore is created");
    using Destructor = void APS5_VABI (*)(NpSemaphoreObject*);
    reinterpret_cast<Destructor>(const_cast<void*>(owned->vtable[1]))(owned);
    Require(record.released == record.block.data(), "the deleting destructor frees through the stored allocator");
}

struct CondObjectWaiter {
    NpMutexObject* mutex;
    NpCondObject* cond;
    std::atomic<int> stage {0};
    int result = -1;
};

void* APS5_VABI WaitOnCond(void* arg) {
    auto* waiter = static_cast<CondObjectWaiter*>(arg);
    _ZN3sce2np5Mutex4LockEv(waiter->mutex);
    waiter->stage = 1;
    while (waiter->stage == 1) waiter->result = _ZN3sce2np4Cond4WaitEj(waiter->cond, 5000000);
    _ZN3sce2np5Mutex6UnlockEv(waiter->mutex);
    return nullptr;
}

bool WakeWaiter(NpMutexObject* mutex, NpCondObject* cond, bool targeted) {
    CondObjectWaiter waiter {mutex, cond};
    Pthread thread {};
    if (sceNpCreateThread(&thread, WaitOnCond, &waiter, 0, 0x10000, 0, "NpCondWaiter") != 0) return false;
    while (waiter.stage != 1) std::this_thread::yield();
    _ZN3sce2np5Mutex4LockEv(mutex);
    waiter.stage = 2;
    const int signalled = targeted ? _ZN3sce2np4Cond8SignalToEP7pthread(cond, thread) : _ZN3sce2np4Cond6SignalEv(cond);
    _ZN3sce2np5Mutex6UnlockEv(mutex);
    void* value = nullptr;
    return signalled == 0 && sceNpJoinThread(thread, &value) == 0 && waiter.result == 0;
}

template <typename Call>
bool RaisesGuestFault(Call call) {
    try {
        call();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

void TestMutexAndCondObjects() {
    NpMutexObject mutex {};
    _ZN3sce2np5MutexC1Ev(&mutex);
    Require(mutex.vtable != nullptr && !mutex.isInit, "a constructed mutex is not initialized");
    Require(RaisesGuestFault([&] { _ZN3sce2np5Mutex4LockEv(&mutex); }) && RaisesGuestFault([&] { _ZN3sce2np5Mutex7TryLockEv(&mutex); })
        && RaisesGuestFault([&] { _ZN3sce2np5Mutex6UnlockEv(&mutex); }), "locking asserts that the mutex is initialized");
    Require(_ZN3sce2np5Mutex4InitEPKcj(&mutex, "NpMutexObject", 0) == 0 && mutex.isInit, "a mutex is initialized");
    Require(_ZN3sce2np5Mutex4InitEPKcj(&mutex, "NpMutexObject", 0) == NpObjectAlreadyInitialized, "a second Init is refused");
    Require(_ZN3sce2np5Mutex7TryLockEv(&mutex) && !_ZN3sce2np5Mutex7TryLockEv(&mutex), "a held plain mutex cannot be taken again");
    bool foreignUnlock = false;
    std::thread([&] { foreignUnlock = RaisesGuestFault([&] { _ZN3sce2np5Mutex6UnlockEv(&mutex); }); }).join();
    Require(foreignUnlock, "unlocking a mutex another thread holds asserts the kernel result");
    _ZN3sce2np5Mutex6UnlockEv(&mutex);
    Require(RaisesGuestFault([&] { _ZN3sce2np5Mutex6UnlockEv(&mutex); }) && _ZN3sce2np5Mutex7TryLockEv(&mutex),
        "unlocking a mutex nobody holds asserts the kernel result and leaves it usable");
    _ZN3sce2np5Mutex6UnlockEv(&mutex);

    NpMutexObject stale {};
    _ZN3sce2np5MutexC1Ev(&stale);
    Require(_ZN3sce2np5Mutex4InitEPKcj(&stale, "NpMutexStale", 0) == 0 && sceNpMutexDestroy(&stale.mutex) == 0,
        "the kernel mutex is destroyed behind its object");
    Require(RaisesGuestFault([&] { _ZN3sce2np5Mutex4LockEv(&stale); }) && RaisesGuestFault([&] { _ZN3sce2np5Mutex7TryLockEv(&stale); })
        && RaisesGuestFault([&] { _ZN3sce2np5Mutex6UnlockEv(&stale); }), "a failing kernel call asserts in Lock, TryLock and Unlock");

    NpMutexObject recursive {};
    _ZN3sce2np5MutexC1Ev(&recursive);
    Require(_ZN3sce2np5Mutex4InitEPKcj(&recursive, "NpMutexRecursive", 3) == 0, "a recursive mutex is initialized");
    Require(_ZN3sce2np5Mutex7TryLockEv(&recursive) && _ZN3sce2np5Mutex7TryLockEv(&recursive), "bit 0 of the flags makes the mutex recursive");
    _ZN3sce2np5Mutex6UnlockEv(&recursive);
    _ZN3sce2np5Mutex6UnlockEv(&recursive);
    _ZN3sce2np5Mutex7DestroyEv(&recursive);
    _ZN3sce2np5Mutex7DestroyEv(&recursive);
    Require(!recursive.isInit, "Destroy leaves the mutex uninitialized and may be repeated");
    Require(RaisesGuestFault([&] { _ZN3sce2np5Mutex4LockEv(&recursive); }), "locking a destroyed mutex asserts that it is initialized");

    NpCondObject cond {};
    _ZN3sce2np4CondC1Ev(&cond);
    Require(cond.vtable != nullptr && !_ZNK3sce2np4Cond6IsInitEv(&cond), "a constructed condition is not initialized");
    Require(_ZN3sce2np4Cond4InitEPKcPNS0_5MutexE(&cond, "NpCondObject", &mutex) == 0 && _ZNK3sce2np4Cond6IsInitEv(&cond) && cond.mutex == &mutex.mutex,
        "a condition keeps the kernel mutex of its sce::np::Mutex");
    Require(_ZN3sce2np4Cond4InitEPKcPNS0_5MutexE(&cond, "NpCondObject", &mutex) == NpObjectAlreadyInitialized, "a second Init is refused");
    _ZN3sce2np5Mutex4LockEv(&mutex);
    Require(_ZN3sce2np4Cond4WaitEj(&cond, 2000) == NpCondTimedOut, "a timed wait reports the timeout");
    _ZN3sce2np5Mutex6UnlockEv(&mutex);
    Require(_ZN3sce2np4Cond6SignalEv(&cond) == 0 && _ZN3sce2np4Cond9SignalAllEv(&cond) == 0, "signalling without waiters succeeds");
    Require(WakeWaiter(&mutex, &cond, false), "Signal wakes a waiter");
    Require(WakeWaiter(&mutex, &cond, true), "SignalTo wakes the given waiter");
    _ZN3sce2np4Cond7DestroyEv(&cond);
    Require(!_ZNK3sce2np4Cond6IsInitEv(&cond) && cond.cond == nullptr, "Destroy clears the condition");
    Require(_ZN3sce2np4Cond4InitEPKcPNS0_5MutexE(&cond, "NpCondNullMutex", nullptr) == 0 && _ZNK3sce2np4Cond6IsInitEv(&cond),
        "Init with a null mutex stores its member address and counts as initialized");
    _ZN3sce2np4Cond7DestroyEv(&cond);
    _ZN3sce2np5Mutex7DestroyEv(&mutex);

    AllocatorRecord record {};
    NpAllocator allocator {RecordAllocate, nullptr, RecordRelease, &record};
    using MutexDestructor = void APS5_VABI (*)(NpMutexObject*);
    using CondDestructor = void APS5_VABI (*)(NpCondObject*);
    auto* ownedMutex = static_cast<NpMutexObject*>(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(sizeof(NpMutexObject), &allocator));
    _ZN3sce2np5MutexC1Ev(ownedMutex);
    Require(_ZN3sce2np5Mutex4InitEPKcj(ownedMutex, "NpMutexOwned", 0) == 0, "an allocated mutex is initialized");
    reinterpret_cast<MutexDestructor>(const_cast<void*>(ownedMutex->vtable[1]))(ownedMutex);
    Require(record.released == record.block.data(), "the mutex deleting destructor frees through the stored allocator");
    record.released = nullptr;
    auto* ownedCond = static_cast<NpCondObject*>(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(sizeof(NpCondObject), &allocator));
    _ZN3sce2np4CondC1Ev(ownedCond);
    reinterpret_cast<CondDestructor>(const_cast<void*>(ownedCond->vtable[1]))(ownedCond);
    Require(record.released == record.block.data(), "the condition deleting destructor frees through the stored allocator");
}

struct ExRecord {
    std::array<std::uint8_t, 64> block {};
    int allocations = 0;
    int reallocations = 0;
    int releases = 0;
    void* reallocated = nullptr;
    std::size_t size = 0;
    void* released = nullptr;
    bool fail = false;
};

void* APS5_VABI ExAllocate(std::size_t size, void* context) {
    auto* record = static_cast<ExRecord*>(context);
    ++record->allocations;
    record->size = size;
    return record->fail ? nullptr : record->block.data();
}

void* APS5_VABI ExReallocate(void* pointer, std::size_t size, void* context) {
    auto* record = static_cast<ExRecord*>(context);
    ++record->reallocations;
    record->reallocated = pointer;
    record->size = size;
    return record->fail ? nullptr : record->block.data() + 8;
}

void APS5_VABI ExRelease(void* pointer, void* context) {
    auto* record = static_cast<ExRecord*>(context);
    ++record->releases;
    record->released = pointer;
}

void* APS5_VABI VectorAllocate(std::size_t size, void* context) {
    auto* storage = static_cast<std::vector<char>*>(context);
    storage->assign(size, 'x');
    return storage->data();
}

void APS5_VABI VectorRelease(void*, void*) {}

void TestAllocatorExRecorded() {
    ExRecord record {};
    NpAllocatorEx allocator {{ExAllocate, ExReallocate, ExRelease, &record}, 0x1234};
    std::uint8_t old = 0;

    Require(_sceNpAllocatorExRealloc(&allocator, &old, 96) == record.block.data() + 8 && record.reallocated == &old && record.size == 96
            && record.reallocations == 1 && record.allocations == 0 && record.releases == 0,
        "reallocation is one call to the allocator's reallocate with the pointer and size");
    record.fail = true;
    Require(_sceNpAllocatorExRealloc(&allocator, &old, 32) == nullptr && record.reallocations == 2 && record.releases == 0,
        "a failed reallocation returns null and keeps the old block");
    Require(_sceNpAllocatorExMalloc(&allocator, 24) == nullptr && record.allocations == 1 && record.size == 24,
        "a failed allocation is one call to allocate");
    _sceNpAllocatorExFree(&allocator, nullptr);
    Require(record.releases == 1 && record.released == nullptr, "freeing null still calls release");

    record.fail = false;
    record.size = 0;
    Require(_sceNpAllocatorExStrndup(&allocator, "abc", 10) != nullptr && record.size == 4,
        "a short string asks for its length and terminator, not the limit");
    Require(_sceNpAllocatorExStrndup(&allocator, "abc", SIZE_MAX) != nullptr && record.size == 4
            && std::memcmp(record.block.data(), "abc", 4) == 0,
        "an unbounded limit duplicates the whole string");
    const char unterminated[3] = {'x', 'y', 'z'};
    Require(_sceNpAllocatorExStrndup(&allocator, unterminated, sizeof(unterminated)) != nullptr && record.size == 4
            && std::memcmp(record.block.data(), "xyz", 4) == 0,
        "the limit bounds the read of an unterminated buffer");
    const auto* const unreadable = reinterpret_cast<const char*>(0x10);
    const int allocations = record.allocations;
    errno = 71;
    Require(_sceNpAllocatorExStrdup(&allocator, unreadable) == nullptr && record.allocations == allocations && errno == 71,
        "an unreadable string is refused before allocating and errno is kept");
    Require(_sceNpAllocatorExStrndup(&allocator, unreadable, 8) == nullptr && record.allocations == allocations && errno == 71,
        "an unreadable bounded string is refused before allocating and errno is kept");
    Require(_sceNpAllocatorExStrndup(&allocator, unreadable, 0) != nullptr && record.size == 1 && record.block[0] == 0,
        "a zero limit reads nothing and duplicates an empty string");
    std::vector<char> storage;
    NpAllocatorEx vectorAllocator {{VectorAllocate, nullptr, VectorRelease, &storage}, 0};
    const std::string longText(5000, 'n');
    Require(_sceNpAllocatorExStrdup(&vectorAllocator, longText.c_str()) == storage.data() && storage.size() == 5001
            && std::memcmp(storage.data(), longText.c_str(), 5001) == 0,
        "a string longer than one copy chunk is duplicated whole");
}

void TestRingBuf() {
    constexpr int NoSpace = static_cast<int>(0x80559E0A);
    constexpr int NoData = static_cast<int>(0x80559E0B);
    std::uint8_t storage[8];
    NpRingBuf ring {};
    _ZN3sce2np7RingBufC1Ev(&ring);
    const void* const* ringVtable = ring.vtable;

    Require(ring.buf == nullptr && ring.bufSize == 0 && _ZNK3sce2np7RingBuf7IsEmptyEv(&ring) && _ZNK3sce2np7RingBuf11GetFreeSizeEv(&ring) == 0,
        "a new ring buffer has no storage");
    Require(_ZN3sce2np7RingBuf4InitEPvm(&ring, storage, sizeof(storage)) == 0 && _ZNK3sce2np7RingBuf7IsEmptyEv(&ring)
            && _ZNK3sce2np7RingBuf11GetFreeSizeEv(&ring) == 8,
        "a ring buffer takes the caller's storage");
    Require(_ZN3sce2np7RingBuf5WriteEPKvm(&ring, "abcdef", 6) == 0 && _ZN3sce2np7RingBuf5WriteEPKvm(&ring, "xyz", 3) == NoSpace
            && _ZNK3sce2np7RingBuf11GetDataSizeEv(&ring) == 6,
        "a write that does not fit is refused whole");
    char out[16] = {};
    Require(_ZN3sce2np7RingBuf4ReadEPvm(&ring, out, 4) == 0 && std::memcmp(out, "abcd", 4) == 0, "data is read in order");
    Require(_ZN3sce2np7RingBuf5WriteEPKvm(&ring, "ghijk", 5) == 0 && _ZNK3sce2np7RingBuf11GetDataSizeEv(&ring) == 7
            && std::memcmp(storage, "ijkdefgh", 8) == 0,
        "a write wraps around the end of the storage");
    Require(_ZN3sce2np7RingBuf4PeekEmPvm(&ring, 3, out, 4) == 0 && std::memcmp(out, "hijk", 4) == 0 && _ZNK3sce2np7RingBuf11GetDataSizeEv(&ring) == 7,
        "peeking across the wrap leaves the data in place");
    Require(_ZN3sce2np7RingBuf4PeekEmPvm(&ring, 4, out, 4) == NoSpace, "a peek past the data is refused");
    Require(_ZN3sce2np7RingBuf4ReadEPvm(&ring, out, 8) == NoData && _ZN3sce2np7RingBuf4ReadEPvm(&ring, nullptr, 2) == 0
            && _ZN3sce2np7RingBuf4ReadEPvm(&ring, out, 5) == 0 && std::memcmp(out, "ghijk", 5) == 0 && _ZNK3sce2np7RingBuf7IsEmptyEv(&ring),
        "a read past the data is refused and a null buffer skips the data");
    std::size_t blockSize = 0;
    auto* block = static_cast<std::uint8_t*>(_ZN3sce2np7RingBuf16CheckoutForWriteEPm(&ring, &blockSize));
    Require(block == storage && blockSize == 8, "an empty ring buffer hands out its whole storage for writing");
    std::memcpy(block, "AB", 2);
    _ZN3sce2np7RingBuf15CheckinForWriteEm(&ring, 2);
    block = static_cast<std::uint8_t*>(_ZN3sce2np7RingBuf15CheckoutForReadEPm(&ring, &blockSize));
    Require(block == storage && blockSize == 2 && block[1] == 'B', "the written block is handed out for reading");
    _ZN3sce2np7RingBuf14CheckinForReadEm(&ring, 2);
    Require(_ZN3sce2np7RingBuf15CheckoutForReadEPm(&ring, &blockSize) == nullptr && _ZNK3sce2np7RingBuf7IsEmptyEv(&ring), "nothing is left to read");
    _ZN3sce2np7RingBuf7DestroyEv(&ring);
    Require(ring.buf == nullptr && ring.vtable == ringVtable, "destroying detaches the storage");

    NpMemoryHeap memoryHeap {};
    Require(sceNpMemoryHeapInit(&memoryHeap, 0x1000, "np-test") == 0, "a memory heap is created");
    NpAllocatorEx heapAllocator {};
    sceNpMemoryHeapGetAllocatorEx(&memoryHeap, 0x1234, &heapAllocator);
    AllocatorRecord record {};
    NpAllocator objectAllocator {RecordAllocate, nullptr, RecordRelease, &record};
    auto* memory = static_cast<NpRingBufMemory*>(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(sizeof(NpRingBufMemory), &objectAllocator));
    _ZN3sce2np13RingBufMemoryC1EP16SceNpAllocatorEx(memory, &heapAllocator);

    Require(memory->ringBuf.buf == nullptr && memory->allocator == &heapAllocator && memory->ringBuf.vtable != ringVtable,
        "a memory ring buffer keeps its allocator");
    Require(_ZN3sce2np13RingBufMemory4InitEm(memory, 4) == 0 && memory->ringBuf.buf != nullptr && memory->ringBuf.bufSize == 4,
        "a memory ring buffer allocates its storage");
    Require(_ZN3sce2np7RingBuf5WriteEPKvm(&memory->ringBuf, "abc", 3) == 0 && _ZN3sce2np7RingBuf4ReadEPvm(&memory->ringBuf, out, 2) == 0
            && _ZN3sce2np7RingBuf5WriteEPKvm(&memory->ringBuf, "de", 2) == 0,
        "a memory ring buffer wraps like a plain one");
    Require(_ZN3sce2np13RingBufMemory6ExpandEm(memory, 4) == 0 && memory->ringBuf.bufSize == 8 && _ZN3sce2np7RingBuf5WriteEPKvm(&memory->ringBuf, "fgh", 3) == 0
            && _ZN3sce2np7RingBuf4ReadEPvm(&memory->ringBuf, out, 6) == 0 && std::memcmp(out, "cdefgh", 6) == 0,
        "expanding moves the wrapped data and keeps its order");
    NpRingBufMemory full {};
    _ZN3sce2np13RingBufMemoryC1EP16SceNpAllocatorEx(&full, &heapAllocator);
    Require(_ZN3sce2np13RingBufMemory4InitEm(&full, 4) == 0 && _ZN3sce2np7RingBuf5WriteEPKvm(&full.ringBuf, "ABCD", 4) == 0
            && _ZN3sce2np7RingBuf4ReadEPvm(&full.ringBuf, out, 1) == 0 && _ZN3sce2np7RingBuf5WriteEPKvm(&full.ringBuf, "E", 1) == 0
            && full.ringBuf.readPointer == full.ringBuf.buf + 1 && full.ringBuf.writePointer == full.ringBuf.buf + 1,
        "a full ring buffer has its pointers together");
    Require(_ZN3sce2np13RingBufMemory6ExpandEm(&full, 2) == 0 && full.ringBuf.bufSize == 6 && full.ringBuf.size == 4
            && full.ringBuf.readPointer == full.ringBuf.buf + 1 && full.ringBuf.writePointer == full.ringBuf.buf + 1,
        "expanding a full ring buffer moves no data and keeps its pointers together");
    Require(_ZN3sce2np7RingBuf5WriteEPKvm(&full.ringBuf, "FG", 2) == 0 && full.ringBuf.size == 6 && full.ringBuf.readPointer == full.ringBuf.buf
            && full.ringBuf.writePointer == full.ringBuf.buf + 2 && std::memcmp(full.ringBuf.buf, "FGCD", 4) == 0,
        "the next write takes the expanded full buffer for empty and starts over the queued data, as in the module");
    _ZN3sce2np13RingBufMemory7DestroyEv(&full);
    using Destructor = void (APS5_VABI*)(NpRingBufMemory*);
    reinterpret_cast<Destructor>(const_cast<void*>(memory->ringBuf.vtable[1]))(memory);

    Require(record.released == record.block.data(), "the deleting destructor frees the object through its allocator");
    sceNpMemoryHeapDestroy(&memoryHeap);
}

template <typename Call>
bool FaultsOnGuestMemory(Call call) {
    try {
        call();
    } catch (const std::invalid_argument&) {
        return false;
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "sce::np::RingBuf") != nullptr && std::strstr(error.what(), "faults on") != nullptr;
    }
    return false;
}

void TestRingBufGuestPointers() {
    auto* const ring = reinterpret_cast<NpRingBuf*>(0x10);
    auto* const memory = reinterpret_cast<NpRingBufMemory*>(0x10);
    auto* const bytes = reinterpret_cast<std::uint8_t*>(0x10);
    auto* const size = reinterpret_cast<std::size_t*>(0x10);
    std::size_t blockSize = 0;
    char out[8] = {};
    errno = 71;
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBufC1Ev(ring); }) && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBufD1Ev(ring); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4ctorEv(ring); }) && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf7DestroyEv(ring); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf5ClearEv(ring); }) && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4InitEPvm(ring, out, sizeof(out)); }),
        "an unmapped ring buffer faults in its lifecycle members");
    Require(FaultsOnGuestMemory([&] { _ZNK3sce2np7RingBuf7IsEmptyEv(ring); }) && FaultsOnGuestMemory([&] { _ZNK3sce2np7RingBuf11GetDataSizeEv(ring); })
            && FaultsOnGuestMemory([&] { _ZNK3sce2np7RingBuf11GetFreeSizeEv(ring); }),
        "an unmapped ring buffer faults in its queries");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf16CheckoutForWriteEPm(ring, &blockSize); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf15CheckinForWriteEm(ring, 1); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf15CheckoutForReadEPm(ring, &blockSize); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf14CheckinForReadEm(ring, 1); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf5WriteEPKvm(ring, "a", 1); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4ReadEPvm(ring, out, 1); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4PeekEmPvm(ring, 0, out, 1); }),
        "an unmapped ring buffer faults in its data members");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np13RingBufMemoryC1EP16SceNpAllocatorEx(memory, nullptr); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np13RingBufMemoryD1Ev(memory); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np13RingBufMemory4dtorEv(memory); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np13RingBufMemory4InitEm(memory, 4); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np13RingBufMemory7DestroyEv(memory); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np13RingBufMemory6ExpandEm(memory, 4); }),
        "an unmapped memory ring buffer faults");
    Require(errno == 71, "faulting on unmapped ring buffers keeps errno");

    std::uint8_t storage[8] = {};
    NpRingBuf local {};
    _ZN3sce2np7RingBufC1Ev(&local);
    Require(_ZN3sce2np7RingBuf4InitEPvm(&local, storage, sizeof(storage)) == 0, "a ring buffer takes host storage");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf5WriteEPKvm(&local, bytes, 3); }) && _ZNK3sce2np7RingBuf7IsEmptyEv(&local),
        "an unmapped source faults before anything is queued");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf16CheckoutForWriteEPm(&local, size); }),
        "an unmapped write block size faults");
    Require(_ZN3sce2np7RingBuf5WriteEPKvm(&local, "abc", 3) == 0, "a ring buffer queues three bytes");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4ReadEPvm(&local, bytes, 2); }) && _ZNK3sce2np7RingBuf11GetDataSizeEv(&local) == 3,
        "an unmapped destination faults before anything is consumed");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4PeekEmPvm(&local, 0, bytes, 2); }), "an unmapped peek destination faults");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf15CheckoutForReadEPm(&local, size); }),
        "an unmapped read block size faults");
    Require(_ZN3sce2np7RingBuf4ReadEPvm(&local, out, 3) == 0 && std::memcmp(out, "abc", 3) == 0, "the faulting calls left the data in place");

    NpRingBuf unmappedStorage {};
    _ZN3sce2np7RingBufC1Ev(&unmappedStorage);
    Require(_ZN3sce2np7RingBuf4InitEPvm(&unmappedStorage, bytes, 8) == 0, "a ring buffer records storage without touching it");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf5WriteEPKvm(&unmappedStorage, "abc", 3); })
            && _ZNK3sce2np7RingBuf7IsEmptyEv(&unmappedStorage),
        "unmapped storage faults before anything is queued");

    NpRingBufMemory unmappedAllocator {};
    _ZN3sce2np13RingBufMemoryC1EP16SceNpAllocatorEx(&unmappedAllocator, reinterpret_cast<NpAllocatorEx*>(0x10));
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np13RingBufMemory4InitEm(&unmappedAllocator, 4); }) && unmappedAllocator.ringBuf.buf == nullptr,
        "an unmapped allocator faults");
    Require(errno == 71, "faulting on unmapped guest memory keeps errno");
}

struct RingBufferAllocator {
    std::size_t allocations = 0;
    std::size_t releases = 0;
    std::vector<void*> live;
};

void* APS5_VABI RingBufferAllocate(std::size_t size, void* context) {
    auto* state = static_cast<RingBufferAllocator*>(context);
    ++state->allocations;
    void* block = std::malloc(size == 0 ? 1 : size);
    if (block != nullptr) state->live.push_back(block);
    return block;
}

void* APS5_VABI RingBufferReallocate(void* pointer, std::size_t size, void* context) {
    auto* state = static_cast<RingBufferAllocator*>(context);
    const auto found = std::find(state->live.begin(), state->live.end(), pointer);
    if (found != state->live.end()) state->live.erase(found);
    void* block = std::realloc(pointer, size == 0 ? 1 : size);
    if (block != nullptr) state->live.push_back(block);
    return block;
}

void APS5_VABI RingBufferRelease(void* block, void* context) {
    auto* state = static_cast<RingBufferAllocator*>(context);
    ++state->releases;
    const auto found = std::find(state->live.begin(), state->live.end(), block);
    if (found != state->live.end()) state->live.erase(found);
    std::free(block);
}

void TestRingBufInitCleanup() {
    RingBufferAllocator tracker;
    NpAllocatorEx allocator {{RingBufferAllocate, RingBufferReallocate, RingBufferRelease, &tracker}, 0x1234};
    NpRingBufMemory memory {};
    _ZN3sce2np13RingBufMemoryC1EP16SceNpAllocatorEx(&memory, &allocator);
    Require(_ZN3sce2np13RingBufMemory4InitEm(&memory, 4) == 0 && tracker.live.size() == 1
            && tracker.live.front() == memory.ringBuf.buf,
        "a memory ring buffer records its allocated storage");
    bool refused = false;
    try {
        _ZN3sce2np13RingBufMemory4InitEm(&memory, 8);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    Require(refused && tracker.allocations == 2 && tracker.releases == 1 && tracker.live.size() == 1
            && tracker.live.front() == memory.ringBuf.buf,
        "a refused reinitialization releases the block it allocated");
    refused = false;
    try {
        _ZN3sce2np13RingBufMemory4InitEm(&memory, 0);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    Require(refused && tracker.allocations == 3 && tracker.releases == 2 && tracker.live.size() == 1
            && tracker.live.front() == memory.ringBuf.buf,
        "an empty reinitialization releases the block it allocated");
    _ZN3sce2np13RingBufMemory7DestroyEv(&memory);
    Require(tracker.releases == 3 && tracker.live.empty() && memory.ringBuf.buf == nullptr,
        "destroying the memory ring buffer releases its original storage");

    RingBufferAllocator expandTracker;
    NpAllocatorEx expandAllocator {{RingBufferAllocate, RingBufferReallocate, RingBufferRelease, &expandTracker}, 0x1234};
    NpRingBufMemory expanded {};
    _ZN3sce2np13RingBufMemoryC1EP16SceNpAllocatorEx(&expanded, &expandAllocator);
    Require(_ZN3sce2np13RingBufMemory6ExpandEm(&expanded, 4) == 0 && expandTracker.allocations == 0 && expandTracker.releases == 0
            && expandTracker.live.size() == 1 && expandTracker.live.front() == expanded.ringBuf.buf
            && expanded.ringBuf.buf != nullptr && expanded.ringBuf.bufSize == 4 && expanded.ringBuf.readPointer == expanded.ringBuf.buf
            && expanded.ringBuf.writePointer == expanded.ringBuf.buf,
        "expanding an uninitialized memory ring buffer allocates usable storage");
    Require(_ZN3sce2np7RingBuf5WriteEPKvm(&expanded.ringBuf, "abc", 3) == 0, "expanded storage accepts a write");
    char readBack[4] = {};
    Require(_ZN3sce2np7RingBuf4ReadEPvm(&expanded.ringBuf, readBack, 3) == 0 && std::memcmp(readBack, "abc", 3) == 0,
        "expanded storage returns its queued bytes");
    _ZN3sce2np13RingBufMemory7DestroyEv(&expanded);
    Require(expandTracker.releases == 1 && expandTracker.live.empty() && expanded.ringBuf.buf == nullptr,
        "destroying the expanded memory ring buffer releases its storage");
}

void TestRingBufBounds() {
    constexpr int NoSpace = static_cast<int>(0x80559E0A);
    std::uint8_t storage[8];
    NpRingBuf ring {};
    _ZN3sce2np7RingBufC1Ev(&ring);
    Require(_ZN3sce2np7RingBuf4InitEPvm(&ring, storage, sizeof(storage)) == 0 && _ZN3sce2np7RingBuf5WriteEPKvm(&ring, "abc", 3) == 0,
        "a ring buffer holds three bytes");
    char out[16] = {};
    Require(_ZN3sce2np7RingBuf4PeekEmPvm(&ring, 1, out, SIZE_MAX) == NoSpace && _ZNK3sce2np7RingBuf11GetDataSizeEv(&ring) == 3,
        "a peek whose size wraps the offset sum is refused");
    _ZN3sce2np7RingBuf7DestroyEv(&ring);

    NpRingBuf empty {};
    _ZN3sce2np7RingBufC1Ev(&empty);
    Require(_ZN3sce2np7RingBuf4InitEPvm(&empty, storage, sizeof(storage)) == 0, "an empty ring buffer takes the storage");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf15CheckinForWriteEm(&empty, 9); }) && empty.writePointer == empty.buf
            && _ZNK3sce2np7RingBuf11GetDataSizeEv(&empty) == 0,
        "a checkin for write past the end of the storage faults and leaves the ring unchanged");
    bool refused = false;
    try {
        _ZN3sce2np7RingBuf15CheckinForWriteEm(&empty, SIZE_MAX - 7);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    Require(refused && empty.writePointer == empty.buf && _ZNK3sce2np7RingBuf11GetDataSizeEv(&empty) == 0,
        "a checkin for write whose size wraps the write pointer is refused");
    _ZN3sce2np7RingBuf7DestroyEv(&empty);

    NpMemoryHeap memoryHeap {};
    Require(sceNpMemoryHeapInit(&memoryHeap, 0x1000, "np-expand") == 0, "a memory heap is created for expansion");
    NpAllocatorEx heapAllocator {};
    sceNpMemoryHeapGetAllocatorEx(&memoryHeap, 0x1235, &heapAllocator);
    NpRingBufMemory expanding {};
    _ZN3sce2np13RingBufMemoryC1EP16SceNpAllocatorEx(&expanding, &heapAllocator);
    Require(_ZN3sce2np13RingBufMemory4InitEm(&expanding, 4) == 0, "a memory ring buffer is initialized for expansion");
    std::uint8_t* const original = expanding.ringBuf.buf;
    refused = false;
    try {
        _ZN3sce2np13RingBufMemory6ExpandEm(&expanding, SIZE_MAX - 2);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    Require(refused && expanding.ringBuf.bufSize == 4 && expanding.ringBuf.buf == original,
        "an expansion whose new size overflows is refused before the storage is reallocated");
    _ZN3sce2np13RingBufMemory7DestroyEv(&expanding);
    NpRingBuf wrapping {};
    _ZN3sce2np7RingBufC1Ev(&wrapping);
    refused = false;
    try {
        _ZN3sce2np7RingBuf4InitEPvm(&wrapping, reinterpret_cast<std::uint8_t*>(UINTPTR_MAX - 3), 8);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    Require(refused && wrapping.buf == nullptr && wrapping.bufSize == 0,
        "storage whose end wraps the address space is refused and not recorded");
    Require(_ZN3sce2np7RingBuf4InitEPvm(&wrapping, reinterpret_cast<std::uint8_t*>(UINTPTR_MAX - 8), 8) == 0
            && _ZNK3sce2np7RingBuf11GetFreeSizeEv(&wrapping) == 8,
        "storage that ends at the last address is accepted");
    _ZN3sce2np7RingBuf7DestroyEv(&wrapping);

    std::uint8_t ringStorage[8] = {};
    const auto offsetOf = [&](std::uintptr_t offset) {
        return reinterpret_cast<std::uint8_t*>(reinterpret_cast<std::uintptr_t>(ringStorage) + offset);
    };
    NpRingBuf corrupted {};
    _ZN3sce2np7RingBufC1Ev(&corrupted);
    Require(_ZN3sce2np7RingBuf4InitEPvm(&corrupted, ringStorage, sizeof(ringStorage)) == 0,
        "a ring buffer takes storage for the pointer checks");
    corrupted.writePointer = offsetOf(9);
    std::size_t corruptedBlock = 77;
    refused = false;
    try {
        _ZN3sce2np7RingBuf16CheckoutForWriteEPm(&corrupted, &corruptedBlock);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    Require(refused && corruptedBlock == 77 && corrupted.writePointer == offsetOf(9),
        "a write pointer past the storage is refused before a block is handed out");
    corrupted.readPointer = offsetOf(9);
    corrupted.writePointer = ringStorage;
    refused = false;
    try {
        _ZN3sce2np7RingBuf16CheckoutForWriteEPm(&corrupted, &corruptedBlock);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    Require(refused && corruptedBlock == 77 && corrupted.readPointer == offsetOf(9) && corrupted.writePointer == ringStorage,
        "a write block that would pass the storage is refused before a block is handed out");
    sceNpMemoryHeapDestroy(&memoryHeap);
}

void TestRingBufAsserts() {
    std::uint8_t storage[4] = {};
    std::uint8_t other[4] = {};
    char out[4] = {};
    NpRingBuf ring {};
    _ZN3sce2np7RingBufC1Ev(&ring);
    errno = 71;
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4InitEPvm(&ring, nullptr, sizeof(storage)); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4InitEPvm(&ring, storage, 0); }) && ring.buf == nullptr && ring.bufSize == 0,
        "Init asserts that the storage is neither null nor empty");
    Require(_ZN3sce2np7RingBuf4InitEPvm(&ring, storage, sizeof(storage)) == 0, "a ring buffer takes storage for the assertion checks");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4InitEPvm(&ring, other, sizeof(other)); }) && ring.buf == storage,
        "Init asserts that the ring buffer has no storage yet");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf16CheckoutForWriteEPm(&ring, nullptr); }), "CheckoutForWrite asserts a block size pointer");
    Require(_ZN3sce2np7RingBuf5WriteEPKvm(&ring, "", 0) == 0 && _ZN3sce2np7RingBuf5WriteEPKvm(&ring, "abc", 3) == 0,
        "an empty write is accepted while there is room");
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4PeekEmPvm(&ring, 0, nullptr, 1); })
            && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4PeekEmPvm(&ring, 0, out, 0); }),
        "Peek asserts a buffer and a size");
    ring.size = 2;
    std::size_t blockSize = 77;
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf15CheckoutForReadEPm(&ring, &blockSize); }) && blockSize == 77
            && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf4ReadEPvm(&ring, out, 1); }) && ring.size == 2 && ring.readPointer == storage,
        "reading asserts that the data size matches the pointers");
    ring.size = 3;
    Require(_ZN3sce2np7RingBuf5WriteEPKvm(&ring, "d", 1) == 0 && FaultsOnGuestMemory([&] { _ZN3sce2np7RingBuf5WriteEPKvm(&ring, "", 0); })
            && _ZNK3sce2np7RingBuf11GetDataSizeEv(&ring) == 4,
        "an empty write into a full ring buffer asserts");
    Require(_ZN3sce2np7RingBuf4ReadEPvm(&ring, out, 4) == 0 && std::memcmp(out, "abcd", 4) == 0 && errno == 71,
        "the refused calls leave the data and errno in place");
}

void TestTitleIdObjects() {
    NpTitleIdObject parsed {};
    std::memset(&parsed, 0x77, sizeof(parsed));
    Require(_ZN3sce2np9NpTitleId5ParseEPS1_PKc(&parsed, "WXYZ54321_07") == 0 && std::memcmp(parsed.titleId.data, "WXYZ54321_00\0\0\0", 16) == 0,
        "parsing keeps the nine character code and resets the suffix to _00");
    Require(_ZN3sce2np9NpTitleId5ParseEPS1_PKcm(&parsed, "WXYZ54321", 9) == NpTitleIdInvalid, "parsing needs the twelve character form");
    Require(_ZN3sce2np9NpTitleId5ParseEPS1_PKc(&parsed, "WXYZ5432a_07") == NpTitleIdInvalid
        && _ZN3sce2np9NpTitleId5ParseEPS1_PKc(&parsed, "WXY154321_07") == NpTitleIdInvalid
        && _ZN3sce2np9NpTitleId5ParseEPS1_PKc(&parsed, "WXYZ54321-07") == NpTitleIdInvalid,
        "parsing needs four letters, five digits, an underscore and two digits");
    Require(std::memcmp(parsed.titleId.data, "WXYZ54321_00", 13) == 0, "a rejected title id leaves the object as it was");
    const char* const unmappedText = reinterpret_cast<const char*>(0x10);
    Require(_ZN3sce2np9NpTitleId5ParseEPS1_PKc(&parsed, unmappedText) == static_cast<int>(0x80558009)
        && std::memcmp(parsed.titleId.data, "WXYZ54321_00", 13) == 0, "parsing unreadable text fails and leaves the object as it was");
    Require(_ZN3sce2np9NpTitleId5ParseEPS1_PKc(&parsed, "WXYZ54321_07x") == NpTitleIdInvalid, "parsing rejects a thirteen character title id");

    NpTitleIdObject built {};
    _ZN3sce2np9NpTitleIdC1Ev(&built);
    Require(_ZNK3sce2np9NpTitleId7IsEmptyEv(&built) && built.vtable != nullptr, "a default title id is empty");
    Require(_ZN3sce2np9NpTitleId20ConstructFromTitleIdEPS1_PKcm(&built, "wxyz54321", 9) == 0
        && _ZN3sce2np9NpTitleId20ConstructFromTitleIdEPS1_PKc(&built, "WXYZ54321_00") == NpTitleIdInvalid,
        "constructing takes only the nine character code");
    Require(_ZN3sce2np9NpTitleId20ConstructFromTitleIdEPS1_PKc(&built, "WXYZ54321") == 0 && !_ZNK3sce2np9NpTitleId7IsEmptyEv(&built),
        "a constructed title id is not empty");
    Require(_ZN3sce2np9NpTitleId20ConstructFromTitleIdEPS1_PKc(&built, reinterpret_cast<const char*>(0x10)) == static_cast<int>(0x80558009),
        "constructing from unreadable text fails");

    char text[16];
    std::memset(text, 'x', sizeof(text));
    Require(_ZN3sce2np9NpTitleId5BuildERKS1_Pcm(&built, text, 12) == NpTitleIdBufferTooSmall && text[0] == 'x', "building needs 13 bytes");
    Require(_ZN3sce2np9NpTitleId5BuildERKS1_Pcm(&built, text, 14) == 0 && std::strcmp(text, "WXYZ54321_00") == 0 && text[13] == '\0' && text[14] == 'x',
        "building writes the title id and clears the rest of the buffer");
    errno = 71;
    Require(_ZN3sce2np9NpTitleId5BuildERKS1_Pcm(&built, reinterpret_cast<char*>(0x10), 14) == NpUtilInvalid && errno == 71,
        "building into an unwritable buffer is refused and keeps errno");
    std::array<char, 600> longText{};
    longText.fill('x');
    Require(_ZN3sce2np9NpTitleId5BuildERKS1_Pcm(&built, longText.data(), 599) == 0 && std::strcmp(longText.data(), "WXYZ54321_00") == 0
            && std::all_of(longText.begin() + 13, longText.begin() + 599, [](char c) { return c == '\0'; }) && longText[599] == 'x',
        "building clears a long buffer up to its size");

    NpTitleIdObject copy {};
    _ZN3sce2np9NpTitleIdC1ERKS1_(&copy, &parsed);
    NpTitleId plain = parsed.titleId;
    plain.data[11] = '9';
    Require(_ZNK3sce2np9NpTitleId6EqualsERKS1_(&copy, &built) && _ZN3sce2npeqERKNS0_9NpTitleIdES3_(&copy, &built)
        && _ZNK3sce2np9NpTitleId6EqualsEPKc(&copy, "WXYZ54321_00"), "equal title ids compare equal");
    Require(_ZN3sce2npneERKNS0_9NpTitleIdERK12SceNpTitleId(&copy, &plain) && _ZN3sce2npneERK12SceNpTitleIdRKNS0_9NpTitleIdE(&plain, &copy),
        "the suffix takes part in the comparison");
    plain.data[12] = 'q';
    plain.data[11] = '0';
    Require(_ZNK3sce2np9NpTitleId6EqualsERK12SceNpTitleId(&copy, &plain), "only the first twelve characters are compared");

    _ZN3sce2np9NpTitleIdC1ERK12SceNpTitleId(&copy, &plain);
    _ZN3sce2np9NpTitleIdaSERKS1_(&built, &copy);
    Require(built.titleId.data[12] == 'q', "assignment copies all sixteen bytes");
    _ZN3sce2np9NpTitleId5ClearEv(&built);
    Require(_ZNK3sce2np9NpTitleId7IsEmptyEv(&built) && built.titleId.data[12] == '\0', "clearing empties the title id");

    AllocatorRecord record {};
    NpAllocator allocator {RecordAllocate, nullptr, RecordRelease, &record};
    auto* owned = static_cast<NpTitleIdObject*>(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(sizeof(NpTitleIdObject), &allocator));
    _ZN3sce2np9NpTitleIdC1Ev(owned);
    using Destructor = void APS5_VABI (*)(NpTitleIdObject*);
    reinterpret_cast<Destructor>(const_cast<void*>(owned->vtable[1]))(owned);
    Require(record.released == record.block.data(), "the deleting destructor frees through the stored allocator");
}

void TestTitleSecretObjects() {
    std::uint8_t data[200];
    for (std::size_t i = 0; i < sizeof(data); ++i) data[i] = static_cast<std::uint8_t>(i * 7 + 1);
    NpTitleSecretObject secret {};
    _ZN3sce2np13NpTitleSecretC1Ev(&secret);
    Require(secret.vtable != nullptr && _ZNK3sce2np13NpTitleSecret7IsEmptyEv(&secret), "a default title secret is empty");
    Require(_ZN3sce2np13NpTitleSecret13SetSecretDataEPvm(&secret, data, 127) == NpTitleSecretInvalid && _ZNK3sce2np13NpTitleSecret7IsEmptyEv(&secret),
        "secret data must be 128 bytes and a refused size changes nothing");
    Require(_ZN3sce2np13NpTitleSecret13SetSecretDataEPvm(&secret, data, 128) == 0 && std::memcmp(secret.secret.data, data, 128) == 0,
        "128 bytes of secret data are stored");
    Require(_ZNK3sce2np13NpTitleSecret6EqualsEPvm(&secret, data, 128) && !_ZNK3sce2np13NpTitleSecret6EqualsEPvm(&secret, data, 127),
        "comparing with raw data needs 128 bytes");

    NpTitleSecretObject fromData {};
    _ZN3sce2np13NpTitleSecretC1EPKvm(&fromData, data, 128);
    int faults = 0;
    NpTitleSecretObject wrongSize {};
    for (const std::size_t size : {std::size_t{0}, std::size_t{127}, std::size_t{129}}) {
        try {
            _ZN3sce2np13NpTitleSecretC1EPKvm(&wrongSize, data, size);
        } catch (const GuestFaultError&) {
            ++faults;
        }
        try {
            _ZN3sce2np13NpTitleSecretC2EPKvm(&wrongSize, data, size);
        } catch (const GuestFaultError&) {
            ++faults;
        }
    }
    Require(faults == 6 && _ZNK3sce2np13NpTitleSecret7IsEmptyEv(&wrongSize) && _ZN3sce2npeqERKNS0_13NpTitleSecretES3_(&fromData, &secret),
        "constructing from data asserts the 128-byte size");

    NpTitleSecret plain = secret.secret;
    plain.data[127] ^= 1;
    Require(_ZN3sce2npneERK16SceNpTitleSecretRKNS0_13NpTitleSecretE(&plain, &secret) && !_ZN3sce2npeqERKNS0_13NpTitleSecretERK16SceNpTitleSecret(&secret, &plain)
        && !_ZNK3sce2np13NpTitleSecret6EqualsERK16SceNpTitleSecret(&secret, &plain), "all 128 bytes take part in the comparison");
    NpTitleSecretObject copy {};
    _ZN3sce2np13NpTitleSecretC1ERK16SceNpTitleSecret(&copy, &plain);
    Require(_ZN3sce2npeqERK16SceNpTitleSecretRKNS0_13NpTitleSecretE(&plain, &copy) && _ZN3sce2npneERKNS0_13NpTitleSecretES3_(&copy, &secret),
        "a secret built from a SceNpTitleSecret compares equal to it");
    _ZN3sce2np13NpTitleSecretaSERKS1_(&copy, &secret);
    Require(_ZNK3sce2np13NpTitleSecret6EqualsERKS1_(&copy, &secret), "assignment copies the secret");

    char hex[300];
    std::memset(hex, 'x', sizeof(hex));
    Require(_ZN3sce2np13NpTitleSecret8BuildHexERKS1_Pcmb(&secret, hex, 256, false) == NpBufferTooSmall && hex[0] == 'x', "the hex form needs 257 bytes");
    Require(_ZN3sce2np13NpTitleSecret8BuildHexERKS1_Pcmb(&secret, hex, 257, true) == 0 && std::strlen(hex) == 256 && std::strncmp(hex, "01080F", 6) == 0,
        "the secret is written as 256 hex digits");
    NpTitleSecretObject parsed {};
    _ZN3sce2np13NpTitleSecretC1Ev(&parsed);
    Require(_ZN3sce2np13NpTitleSecret8ParseHexEPS1_PKcm(&parsed, hex, 256) == 0 && _ZN3sce2npeqERKNS0_13NpTitleSecretES3_(&parsed, &secret),
        "the hex form parses back to the same secret");
    Require(_ZN3sce2np13NpTitleSecret8ParseHexEPS1_PKcm(&parsed, hex, 255) == NpInvalidArgument
        && _ZN3sce2np13NpTitleSecret8ParseHexEPS1_PKcm(&parsed, hex, 258) == NpBufferTooSmall, "parsing needs an even length of at most 256 digits");
    NpTitleSecretObject partial {};
    _ZN3sce2np13NpTitleSecretC1Ev(&partial);
    std::memset(partial.secret.data, 0x5A, sizeof(partial.secret.data));
    Require(_ZN3sce2np13NpTitleSecret8ParseHexEPS1_PKcm(&partial, "12AB", 4) == 0 && partial.secret.data[0] == 0x12 && partial.secret.data[1] == 0xAB
        && partial.secret.data[2] == 0x5A && partial.secret.data[127] == 0x5A, "short hex keeps the untouched secret bytes");
    auto* unmappedSecret = reinterpret_cast<NpTitleSecretObject*>(static_cast<std::uintptr_t>(0x1000));
    Require(_ZN3sce2np13NpTitleSecret8ParseHexEPS1_PKcm(unmappedSecret, "12AB", 4) == NpInvalidArgument
        && _ZN3sce2np13NpTitleSecret8BuildHexERKS1_Pcmb(unmappedSecret, hex, sizeof(hex), false) == NpInvalidArgument,
        "an unmapped title secret returns NpInvalidArgument");

    AllocatorRecord record {};
    NpAllocator allocator {RecordAllocate, nullptr, RecordRelease, &record};
    auto* owned = static_cast<NpTitleSecretObject*>(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(sizeof(NpTitleSecretObject), &allocator));
    _ZN3sce2np13NpTitleSecretC1Ev(owned);
    using Destructor = void APS5_VABI (*)(NpTitleSecretObject*);
    reinterpret_cast<Destructor>(const_cast<void*>(owned->vtable[1]))(owned);
    Require(record.released == record.block.data(), "the deleting destructor frees through the stored allocator");
}

struct EventFlagWaiter {
    NpEventFlagObject* flag;
    std::atomic<bool> started {false};
    std::atomic<bool> done {false};
    int result = 0;
};

void* APS5_VABI WaitOnEventFlag(void* arg) {
    auto* waiter = static_cast<EventFlagWaiter*>(arg);
    waiter->started = true;
    std::uint64_t pattern = 0;
    waiter->result = _ZN3sce2np9EventFlag4WaitEmjPmj(waiter->flag, 0x80, EventFlagWaitAnd, &pattern, 0);
    waiter->done = true;
    return nullptr;
}

void TestEventFlagObjects() {
    NpEventFlagObject flag {};
    _ZN3sce2np9EventFlagC1Ev(&flag);
    std::uint64_t unset = 77;
    int faults = 0;
    for (int call = 0; call < 5; ++call) {
        try {
            if (call == 0) _ZN3sce2np9EventFlag3SetEm(&flag, 1);
            else if (call == 1) _ZN3sce2np9EventFlag4PollEmjPm(&flag, 1, EventFlagWaitAnd, &unset);
            else if (call == 2) _ZN3sce2np9EventFlag4WaitEmjPmj(&flag, 1, EventFlagWaitAnd, &unset, 1000);
            else if (call == 3) _ZN3sce2np9EventFlag5ClearEm(&flag, 1);
            else _ZN3sce2np9EventFlag6CancelEm(&flag, 1);
        } catch (const GuestFaultError&) {
            ++faults;
        }
    }
    Require(flag.vtable != nullptr && flag.state == 0 && unset == 77 && faults == 5, "an event flag asserts that it is created before use");
    Require(_ZN3sce2np9EventFlag6CreateEPKcj(&flag, "NpEventFlagObject", 0) == 0 && flag.state == 1, "an event flag is created");
    Require(_ZN3sce2np9EventFlag6CreateEPKcj(&flag, "NpEventFlagObject", 0) == NpObjectAlreadyInitialized
        && _ZN3sce2np9EventFlag4OpenEPKc(&flag, "NpEventFlagObject") == NpObjectAlreadyInitialized, "a second Create or Open is refused");

    std::uint64_t pattern = 0;
    Require(_ZN3sce2np9EventFlag4PollEmjPm(&flag, 1, EventFlagWaitAnd, &pattern) == NpEventFlagBusy, "polling a clear bit reports busy");
    Require(_ZN3sce2np9EventFlag3SetEm(&flag, 5) == 0 && _ZN3sce2np9EventFlag4PollEmjPm(&flag, 4, EventFlagWaitAnd, &pattern) == 0 && pattern == 5,
        "a set bit is polled");
    Require(_ZN3sce2np9EventFlag4WaitEmjPmj(&flag, 8, EventFlagWaitAnd, &pattern, 1000) == NpTimedOut, "a timed wait for a clear bit times out");
    pattern = 0;
    Require(_ZN3sce2np9EventFlag4WaitEmjPmj(&flag, 1, EventFlagWaitAnd, &pattern, 0) == 0 && pattern == 5, "a wait without a timeout returns for a set bit");
    Require(_ZN3sce2np9EventFlag5ClearEm(&flag, 4) == 0 && _ZN3sce2np9EventFlag4PollEmjPm(&flag, 1, EventFlagWaitAnd, &pattern) == NpEventFlagBusy
        && _ZN3sce2np9EventFlag4PollEmjPm(&flag, 4, EventFlagWaitAnd, &pattern) == 0, "Clear keeps only the bits of its pattern");

    EventFlagWaiter waiter {&flag};
    Pthread thread {};
    Require(sceNpCreateThread(&thread, WaitOnEventFlag, &waiter, 0, 0x10000, 0, "NpEventFlagWaiter") == 0, "a waiting thread is created");
    while (!waiter.started) std::this_thread::yield();
    bool cancelOk = true;
    for (int attempt = 0; attempt < 2000 && !waiter.done; ++attempt) {
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        cancelOk &= _ZN3sce2np9EventFlag6CancelEm(&flag, 4) == 0;
    }
    void* value = nullptr;
    Require(cancelOk && sceNpJoinThread(thread, &value) == 0 && waiter.result == NpCanceled, "Cancel ends a wait with 0x80558010");
    Require(_ZN3sce2np9EventFlag4PollEmjPm(&flag, 4, EventFlagWaitAnd, &pattern) == 0, "Cancel sets the pattern it is given");
    KernelUseconds timeout = 1000;
    Require(sceNpWaitEventFlag(flag.flag, 8, EventFlagWaitAnd, &pattern, &timeout) == NpTimedOut, "sceNpWaitEventFlag maps the kernel timeout");
    _ZN3sce2np9EventFlag7DestroyEv(&flag);
    Require(flag.state == 0, "Destroy leaves the event flag uninitialized");

    NpEventFlagObject creator {};
    NpEventFlagObject opened {};
    _ZN3sce2np9EventFlagC1Ev(&creator);
    _ZN3sce2np9EventFlagC1Ev(&opened);
    Require(_ZN3sce2np9EventFlag6CreateEPKcj(&creator, "NpEventFlagShared", EventFlagShared) == 0
        && _ZN3sce2np9EventFlag4OpenEPKc(&opened, "NpEventFlagShared") == 0 && opened.state == 2, "a shared event flag is opened by name");
    Require(_ZN3sce2np9EventFlag3SetEm(&opened, 2) == 0 && _ZN3sce2np9EventFlag4PollEmjPm(&creator, 2, EventFlagWaitAnd, &pattern) == 0,
        "a bit set through the opened object is seen by the creator");
    const KernelEventFlag openedHandle = opened.flag;
    _ZN3sce2np9EventFlag7DestroyEv(&opened);
    Require(sceNpCloseEventFlag(openedHandle) == KernelNoSuchObject && sceNpSetEventFlag(creator.flag, 1) == 0,
        "Destroy closes an opened event flag and leaves the creator's");
    _ZN3sce2np9EventFlag7DestroyEv(&creator);

    AllocatorRecord record {};
    NpAllocator allocator {RecordAllocate, nullptr, RecordRelease, &record};
    auto* owned = static_cast<NpEventFlagObject*>(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(sizeof(NpEventFlagObject), &allocator));
    _ZN3sce2np9EventFlagC1Ev(owned);
    Require(_ZN3sce2np9EventFlag6CreateEPKcj(owned, "NpEventFlagOwned", 0) == 0, "an allocated event flag is created");
    using Destructor = void APS5_VABI (*)(NpEventFlagObject*);
    reinterpret_cast<Destructor>(const_cast<void*>(owned->vtable[1]))(owned);
    Require(record.released == record.block.data(), "the deleting destructor frees through the stored allocator");
}

struct CalloutRecord {
    std::atomic<int> order {0};
    std::atomic<int> first {0};
    std::atomic<int> second {0};
};

CalloutRecord g_callouts;

void APS5_VABI RecordFirst(void*) {
    g_callouts.first = ++g_callouts.order;
}

void APS5_VABI RecordSecond(void*) {
    g_callouts.second = ++g_callouts.order;
}

void APS5_VABI RecordUnexpected(void*) {
    Require(false, "a stopped callout does not run");
}

void TestCallouts() {
    auto* badContext = reinterpret_cast<NpCalloutContext*>(static_cast<std::uintptr_t>(0x1000));
    NpCallout badCallout {};
    int badFaults = 0;
    auto expectFault = [&](auto&& fn) {
        try {
            fn();
        } catch (const GuestFaultError&) {
            ++badFaults;
        }
    };
    expectFault([&] { sceNpCalloutInitCtx(badContext, "np-callout", 0x4000, 0, 0); });
    expectFault([&] { sceNpCalloutTermCtx(badContext); });
    expectFault([&] { sceNpCalloutStartOnCtx64(badContext, &badCallout, 0, RecordFirst, nullptr); });
    expectFault([&] { sceNpCalloutStopOnCtx(badContext, &badCallout, nullptr); });
    Require(badFaults == 4, "callout functions fault on an unreadable context");

    NpCalloutContext context {};
    NpCallout callout {};
    Require(sceNpCalloutStartOnCtx(&context, &callout, 0, RecordFirst, nullptr) == NpNotInitialized, "a context must be initialised first");
    Require(sceNpCalloutInitCtx(&context, "np-callout", 0x4000, 0, 0) == 0, "a callout context starts");
    Require(sceNpCalloutInitCtx(&context, "np-callout", 0x4000, 0, 0) == NpAlreadyInitialized, "a context starts once");

    NpCallout stopped {};
    int wasPending = 0;
    Require(sceNpCalloutStartOnCtx(&context, &stopped, 60000000, RecordUnexpected, nullptr) == 0, "a distant callout is queued");
    Require(sceNpCalloutStartOnCtx(&context, &stopped, 60000000, RecordUnexpected, nullptr) == NpAlreadyQueued,
        "a queued callout cannot be queued again");
    Require(sceNpCalloutStopOnCtx(&context, &stopped, &wasPending) == 0 && wasPending == 1, "a queued callout is removed");
    Require(sceNpCalloutStopOnCtx(&context, &stopped, &wasPending) == 0 && wasPending == 0, "removing twice reports nothing pending");
    Require(sceNpCalloutStartOnCtx(&context, &stopped, 60000000, RecordUnexpected, nullptr) == 0, "a stopped callout can be queued again");
    Require(sceNpCalloutStopOnCtx(&context, &stopped, reinterpret_cast<int*>(0x10)) == NpInvalidArgument, "an unwritable pending flag is refused");
    Require(sceNpCalloutStopOnCtx(&context, &stopped, &wasPending) == 0 && wasPending == 1, "a refused stop leaves the callout queued");

    NpCallout queuedFirst {};
    NpCallout queuedSecond {};
    Require(sceNpCalloutStartOnCtx(&context, &queuedFirst, 30000000, RecordUnexpected, nullptr) == 0, "an earlier distant callout is queued");
    Require(sceNpCalloutStartOnCtx(&context, &queuedSecond, 60000000, RecordUnexpected, nullptr) == 0, "a later distant callout is queued");
    const std::uint64_t queuedDeadline = queuedFirst.deadline;
    Require(sceNpCalloutStartOnCtx(&context, &queuedFirst, 0, RecordFirst, &context) == NpAlreadyQueued,
        "the earlier callout cannot be queued again");
    Require(queuedFirst.next == &queuedSecond && queuedFirst.deadline == queuedDeadline && queuedFirst.handler == RecordUnexpected &&
        queuedFirst.arg == nullptr, "a rejected start leaves the queued callout unchanged");
    Require(sceNpCalloutStopOnCtx(&context, &queuedSecond, &wasPending) == 0 && wasPending == 1,
        "the later callout is still pending after the rejected start");
    Require(sceNpCalloutStopOnCtx(&context, &queuedFirst, &wasPending) == 0 && wasPending == 1, "the earlier callout is still pending");

    NpCalloutContext wide {};
    NpCallout sixtyFirst {};
    Require(sceNpCalloutStartOnCtx64(&wide, &sixtyFirst, 0, RecordFirst, nullptr) == NpNotInitialized,
        "the 64-bit start needs an initialised context");
    Require(sceNpCalloutInitCtx(&wide, "np-callout-64", 0x4000, 0, 0) == 0, "a second callout context starts");
    Require(sceNpCalloutStartOnCtx64(&wide, &sixtyFirst, 60ull * 1000000ull, RecordUnexpected, nullptr) == 0,
        "the 64-bit start queues a distant callout");
    Require(sceNpCalloutStartOnCtx64(&wide, &sixtyFirst, 60ull * 1000000ull, RecordUnexpected, nullptr) == NpAlreadyQueued,
        "the 64-bit start rejects a queued callout");
    Require(sixtyFirst.handler == RecordUnexpected && sixtyFirst.arg == nullptr,
        "a rejected 64-bit start leaves the callout unchanged");
    NpCallout sixtyTail {};
    Require(sceNpCalloutStartOnCtx64(&wide, &sixtyTail, 1ull << 32, RecordUnexpected, nullptr) == 0,
        "a 64-bit deadline beyond the 32-bit range is queued");
    Require(sixtyFirst.next == &sixtyTail, "the 64-bit queue keeps its order");
    Require(sceNpCalloutStartOnCtx64(&wide, &sixtyFirst, 1000, RecordFirst, &wide) == NpAlreadyQueued,
        "a rejected 64-bit restart reports the queued answer for the earlier callout");
    Require(sixtyFirst.handler == RecordUnexpected && sixtyFirst.arg == nullptr && sixtyFirst.next == &sixtyTail,
        "the rejected 64-bit restart leaves the entry and the queue unchanged");
    Require(sceNpCalloutStopOnCtx(&wide, &sixtyTail, &wasPending) == 0 && wasPending == 1,
        "the later callout is still pending after the rejected 64-bit restart");
    Require(sceNpCalloutStopOnCtx(&wide, &sixtyFirst, &wasPending) == 0 && wasPending == 1,
        "the earlier callout is still pending after the rejected 64-bit restart");
    sceNpCalloutTermCtx(&wide);

    NpCallout later {};
    Require(sceNpCalloutStartOnCtx(&context, &later, 20000, RecordSecond, nullptr) == 0, "a later callout is queued");
    Require(sceNpCalloutStartOnCtx(&context, &callout, 1000, RecordFirst, nullptr) == 0, "an earlier callout is queued");
    for (int i = 0; i < 2000 && g_callouts.second == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(g_callouts.first == 1 && g_callouts.second == 2, "callouts run in deadline order");
    sceNpCalloutTermCtx(&context);

    Require(context.initialized == 0, "terminating clears the context");
    sceNpCalloutTermCtx(&context);

}

struct SelfTermination {
    NpCalloutContext* context {};
    std::atomic<int> finished {0};
    std::atomic<int> reused {0};
    std::string message;
};

SelfTermination g_selfTermination;

void APS5_VABI TerminateOwnContext(void*) {
    try {
        sceNpCalloutTermCtx(g_selfTermination.context);
    } catch (const std::runtime_error& error) {
        g_selfTermination.message = error.what();
    }
    g_selfTermination.finished.store(1, std::memory_order_release);
}

void APS5_VABI MarkReused(void*) {
    g_selfTermination.reused.store(1, std::memory_order_release);
}

void TestCalloutSelfTermination() {
    NpCalloutContext context {};
    NpCallout callout {};
    g_selfTermination.context = &context;
    Require(sceNpCalloutInitCtx(&context, "np-self-term", 0x4000, 0, 0) == 0, "a callout context starts");
    Require(sceNpCalloutStartOnCtx(&context, &callout, 0, TerminateOwnContext, nullptr) == 0, "the terminating callout is queued");
    for (int i = 0; i < 2000 && g_selfTermination.finished.load(std::memory_order_acquire) == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(g_selfTermination.finished.load(std::memory_order_acquire) == 1, "the terminating callout returns");
    Require(g_selfTermination.message.empty(), "terminating a context from its own callout returns");
    Require(context.initialized == 0, "a callout's termination of its own context clears it");
    sceNpCalloutTermCtx(&context);

    NpCallout again {};
    Require(sceNpCalloutInitCtx(&context, "np-self-term-again", 0x4000, 0, 0) == 0, "the context starts again");
    Require(sceNpCalloutStartOnCtx(&context, &again, 0, MarkReused, nullptr) == 0, "a callout is queued on the restarted context");
    for (int i = 0; i < 2000 && g_selfTermination.reused.load(std::memory_order_acquire) == 0; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(g_selfTermination.reused.load(std::memory_order_acquire) == 1, "a callout runs on the restarted context");
    sceNpCalloutTermCtx(&context);

    Require(context.initialized == 0, "the restarted context terminates from another thread");
}

void TestCalloutFarDeadline() {
    NpCalloutContext context {};
    NpCallout callout {};
    Require(sceNpCalloutInitCtx(&context, "np-far", 0x4000, 0, 0) == 0, "a callout context starts for a far deadline");
    Require(sceNpCalloutStartOnCtx64(&context, &callout, UINT64_MAX, RecordUnexpected, nullptr) == 0,
        "a callout with the largest delay is queued");
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    int wasPending = 0;
    Require(sceNpCalloutStopOnCtx(&context, &callout, &wasPending) == 0 && wasPending == 1,
        "a callout whose deadline would overflow is not run at once");
    sceNpCalloutTermCtx(&context);
}

bool Equals(const char* actual, const char* expected) {
    return std::strcmp(actual, expected) == 0;
}

void TestUserIdList() {
    std::array<int, 20> users;
    users.fill(0x5A5A);
    int count = 0x5A5A;
    for (std::size_t capacity = 0; capacity < users.size(); ++capacity) {
        Require(sceNpUserGetUserIdList(users.data(), capacity, &count) == NpInvalidArgument,
            "a short user id list is refused");
        Require(count == 0x5A5A, "a short user id list leaves the count unchanged");
        for (const int user : users) Require(user == 0x5A5A, "a short user id list leaves the users unchanged");
    }
    Require(sceNpUserGetUserIdList(users.data(), users.size(), &count) == 0, "the registered user ids are read");
    Require(count == 1 && users[0] == USER_SERVICE_INITIAL_USER_ID, "the initial user is the only registered user");
    count = 0x5A5A;
    errno = 71;
    Require(sceNpUserGetUserIdList(reinterpret_cast<int*>(0x10), users.size(), &count) == NpInvalidArgument && errno == 71,
        "an unwritable user id list is refused and errno is kept");
    Require(count == 0x5A5A, "an unwritable user id list leaves the count unchanged");
    Require(sceNpUserGetUserIdList(users.data(), users.size(), reinterpret_cast<int*>(0x10)) == NpInvalidArgument && errno == 71,
        "an unwritable user count is refused and errno is kept");
}

void TestIds() {
    Require(sceNpUtilCmpAccountId(7, 7) == 0 && sceNpUtilCmpAccountId(7, 8) == 1, "account ids compare for equality");

    constexpr int NullArgument = static_cast<int>(0x80550003);
    constexpr int InvalidNpId = static_cast<int>(0x80550605);
    constexpr int NotMatch = static_cast<int>(0x80550609);
    auto makeNpId = [](const char* name, std::uint32_t opt, std::uint32_t platform) {
        std::array<std::uint8_t, 0x24> id{};
        std::memcpy(id.data(), name, std::strlen(name));
        std::memcpy(id.data() + 0x14, &opt, sizeof(opt));
        std::memcpy(id.data() + 0x18, &platform, sizeof(platform));
        id[0x1C] = 1;
        return id;
    };
    const auto alice = makeNpId("Alice_01", 5, 0x11223344);
    auto other = alice;
    Require(sceNpCmpNpId(nullptr, alice.data()) == NullArgument && sceNpCmpNpId(alice.data(), nullptr) == NullArgument, "null NpIds are refused");
    Require(sceNpCmpNpId(alice.data(), other.data()) == 0, "identical NpIds match");
    other[0x1C] = 0;
    Require(sceNpCmpNpId(alice.data(), other.data()) == InvalidNpId && sceNpCmpNpId(other.data(), alice.data()) == InvalidNpId, "the flag byte at 0x1C must be 1");
    Require(sceNpCmpNpId(makeNpId("Bob-2", 5, 0x11223344).data(), alice.data()) == NotMatch, "different online ids do not match");
    Require(sceNpCmpNpId(makeNpId("Alice_01", 6, 0x11223344).data(), alice.data()) == NotMatch, "different words at 0x14 do not match");
    Require(sceNpCmpNpId(makeNpId("Alice_01", 5, 0).data(), alice.data()) == 0, "an empty first byte at 0x18 on the first id matches");
    Require(sceNpCmpNpId(alice.data(), makeNpId("Alice_01", 5, 0).data()) == 0, "an empty first byte at 0x18 on the second id matches");
    Require(sceNpCmpNpId(alice.data(), makeNpId("Alice_01", 5, 0x11223355).data()) == NotMatch, "different words at 0x18 do not match");

    Require(sceNpIntIsOnlineIdString("Alice_01") && sceNpIntIsOnlineIdString("Bob-2"), "letters, digits, '_' and '-' are allowed");
    Require(!sceNpIntIsOnlineIdString("ab") && !sceNpIntIsOnlineIdString("abcdefghijklmnopq"), "online ids are 3 to 16 characters");
    Require(!sceNpIntIsOnlineIdString("1abc") && !sceNpIntIsOnlineIdString("ab.c") && !sceNpIntIsOnlineIdString(nullptr),
        "online ids start with a letter and use no other symbols");
}

void TestJsonText() {
    char escaped[64] = {};
    Require(sceNpUtilJsonEscape(escaped, sizeof(escaped), "a\"b/\n\x01", 7) == 0 && Equals(escaped, "a\\\"b\\/\\n\\u0001"),
        "json escaping covers quotes, solidus, newlines and controls");
    std::strcpy(escaped, "x");
    Require(sceNpUtilJsonEscape(escaped, sizeof(escaped), "yz", 2) == 0 && Equals(escaped, "xyz"), "escaping appends to the buffer");
    Require(sceNpUtilJsonEscape(escaped, 6, "a", 1) == NpUtilBufferTooSmall, "escaping needs room for one escape");
    Require(sceNpUtilJsonEscape(escaped, sizeof(escaped), nullptr, 1) == NpUtilInvalid, "escaping needs a source");
    struct Guarded {
        char buffer[16];
        char canary[16];
    } guarded{};
    std::strcpy(guarded.buffer, "0123456789");
    Require(sceNpUtilJsonEscape(guarded.buffer, sizeof(guarded.buffer), "\n\n\n", 3) == NpUtilBufferTooSmall && guarded.canary[0] == 0,
        "escaping into a partly filled buffer counts the text already in it");
    std::memset(guarded.buffer, 'x', sizeof(guarded.buffer));
    Require(sceNpUtilJsonEscape(guarded.buffer, sizeof(guarded.buffer), "a", 1) == NpUtilBufferTooSmall && guarded.canary[0] == 0,
        "escaping into a buffer without a terminator is refused");
    std::memset(&guarded, 0, sizeof(guarded));
    Require(sceNpUtilJsonEscape(guarded.buffer, sizeof(guarded.buffer), "abcdefghijkl", 12) == NpUtilBufferTooSmall &&
                Equals(guarded.buffer, "abcdefghij") && guarded.canary[0] == 0,
        "escaping that runs out of room keeps the text it appended");
    Require(sceNpUtilJsonEscape(reinterpret_cast<char*>(0x10), 64, "a", 1) == NpUtilInvalid, "escaping into an unmapped buffer is refused");
    std::strcpy(escaped, "x");
    Require(sceNpUtilJsonEscape(escaped, sizeof(escaped), reinterpret_cast<const char*>(0x10), 4) == NpUtilInvalid && Equals(escaped, "x"),
        "escaping an unmapped source is refused and leaves the buffer");
    Require(sceNpUtilJsonEscape(escaped, sizeof(escaped), "yz", 100) == 0 && Equals(escaped, "xyz"),
        "escaping stops at the source terminator before its length");

    char text[32] = {};
    std::size_t length = 0;
    Require(sceNpUtilJsonUnescape(text, sizeof(text), "a\\nb\\u0041", 10, &length) == 0 && Equals(text, "a\nbA") && length == 5,
        "json unescaping decodes escapes and counts the terminator");
    Require(sceNpUtilJsonUnescape(text, sizeof(text), "\\uD83D\\uDE00", 12, &length) == 0 && Equals(text, "\xF0\x9F\x98\x80")
            && length == 5,
        "surrogate pairs become one UTF-8 character");
    Require(sceNpUtilJsonUnescape(text, sizeof(text), "\\u00G1", 6, &length) == NpUtilBufferTooSmall && Equals(text, "\\u00G1"),
        "a bad unicode escape is copied and reported");
    Require(sceNpUtilJsonUnescape(nullptr, sizeof(text), "abc", 3, &length) == 0 && length == 4, "a null buffer reports the size");
    Require(sceNpUtilJsonUnescape(text, 3, "abc", 3, &length) == NpUtilBufferTooSmall, "unescaping needs room for the terminator");
    length = 0;
    Require(sceNpUtilJsonUnescape(nullptr, 0, "abc", 3, &length) == 0 && length == 4, "a size query with no buffer and no size reports the size");
    errno = 71;
    Require(sceNpUtilJsonUnescape(reinterpret_cast<char*>(0x10), sizeof(text), "a\\nb", 4, &length) == NpUtilInvalid && errno == 71,
        "unescaping into an unwritable buffer is refused and keeps errno");
    Require(sceNpUtilJsonUnescape(nullptr, sizeof(text), "abc", 3, reinterpret_cast<std::size_t*>(0x10)) == NpUtilInvalid && errno == 71,
        "an unwritable unescaped length is refused and keeps errno");
    length = 9;
    Require(sceNpUtilJsonUnescape(text, sizeof(text), reinterpret_cast<const char*>(0x10), 4, &length) == NpUtilInvalid && length == 9,
        "unescaping an unmapped source is refused and leaves the length");

    char one[4] = {};
    std::size_t consumed = 0;
    Require(sceNpUtilJsonGetOneChar(one, sizeof(one), "\\u00e9x", 7, &length, &consumed) == 0 && length == 2 && consumed == 6
            && std::memcmp(one, "\xC3\xA9", 2) == 0,
        "one escaped character is decoded");
    Require(sceNpUtilJsonGetOneChar(one, sizeof(one), "\xE6\x97\xA5", 3, &length, &consumed) == 0 && length == 3 && consumed == 3,
        "one UTF-8 character is copied");
    Require(sceNpUtilJsonGetOneChar(one, sizeof(one), "\xE6\x97", 2, &length, &consumed) == NpUtilBufferTooSmall && length == 0
            && consumed == 3,
        "a cut UTF-8 character reports its full length");
    Require(sceNpUtilJsonGetOneChar(one, 1, "\xC3\xA9", 2, &length, &consumed) == NpUtilBufferTooSmall && length == 2,
        "a short buffer still reports the decoded size");
    Require(sceNpUtilJsonGetOneChar(one, sizeof(one), "\\ud83dXXde00", 12, &length, &consumed) == NpUtilBufferTooSmall,
        "a high surrogate without a second unicode escape is not combined");
    Require(sceNpUtilJsonGetOneChar(reinterpret_cast<char*>(0x10), sizeof(one), "a", 1, &length, &consumed) == NpUtilInvalid,
        "unwritable destination buffer is refused");
    Require(sceNpUtilJsonGetOneChar(one, sizeof(one), "a", 1, reinterpret_cast<std::size_t*>(0x10), &consumed) == NpUtilInvalid,
        "unwritable destination length is refused");
    Require(sceNpUtilJsonGetOneChar(one, sizeof(one), "a", 1, &length, reinterpret_cast<std::size_t*>(0x10)) == NpUtilInvalid,
        "unwritable consumed length is refused");
    length = 9;
    consumed = 9;
    Require(sceNpUtilJsonGetOneChar(one, sizeof(one), reinterpret_cast<const char*>(0x10), 1, &length, &consumed) == NpUtilInvalid
            && length == 9 && consumed == 9,
        "an unmapped source character is refused and leaves the lengths");

    const char* character = nullptr;
    const char* japanese = "\xE6\x97\xA5" "a";
    Require(sceNpUtilGetNthChar(1, japanese, &character) == 0 && character == japanese + 3, "characters are counted, not bytes");
    Require(sceNpUtilGetNthChar(10, "abc", &character) == 0 && *character == '\0', "counting stops at the end");
    Require(sceNpUtilGetNthChar(2, "a\x01b", &character) == NpUtilInvalidCharacter, "control characters are refused");
    Require(sceNpUtilGetNthChar(0, "a", nullptr) == NpUtilInvalid, "null character destination is refused");
    Require(sceNpUtilGetNthChar(0, "a", reinterpret_cast<const char**>(0x10)) == NpUtilInvalid, "unwritable character destination is refused");

    char url[32] = {};
    Require(sceNpUtilHttpUrlEncode(url, sizeof(url), "a b=c*", 6, &length) == 0 && Equals(url, "a+b%3Dc*") && length == 9,
        "form encoding keeps the safe set and escapes the rest");
    Require(sceNpUtilHttpUrlEncode(nullptr, 0, "@", 1, &length) == 0 && length == 4, "a null buffer reports the encoded size");
    Require(sceNpUtilHttpUrlEncode(url, 3, "@", 1, &length) == NpUtilBufferTooSmall, "encoding needs room for the terminator");
}

void TestXmlText() {
    char escaped[64] = {};
    std::size_t length = 0;
    const char* special = "a\"&'<>b";
    const char* specialEscaped = "a&quot;&amp;&apos;&lt;&gt;b";
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), special, std::strlen(special), &length) == 0 && Equals(escaped, specialEscaped)
            && length == std::strlen(specialEscaped) + 1,
        "xml escaping replaces the five special characters and counts the terminator");
    length = 0;
    Require(sceNpUtilXmlEscape(nullptr, 0, special, std::strlen(special), &length) == 0 && length == std::strlen(specialEscaped) + 1,
        "xml escaping without a buffer only measures");
    const char* text = "\t\n\r \xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80";
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), text, std::strlen(text), &length) == 0 && Equals(escaped, text) && length == std::strlen(text) + 1,
        "xml escaping copies whitespace and UTF-8 sequences");
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), "a\x01", 2, &length) == NpUtilInvalidCharacter, "xml escaping refuses control characters");
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), "\x7F", 1, &length) == NpUtilInvalidCharacter, "xml escaping refuses DEL");
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), "\0", 1, &length) == NpUtilInvalidCharacter, "xml escaping refuses a NUL byte");
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), "\x80", 1, &length) == NpUtilInvalidCharacter, "xml escaping refuses a lone continuation byte");
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), "\xC1\xBF", 2, &length) == NpUtilInvalidCharacter, "xml escaping refuses an overlong lead byte");
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), "\xC3(", 2, &length) == NpUtilInvalidCharacter, "xml escaping refuses a broken sequence");
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), "\xF8\x80\x80\x80", 4, &length) == NpUtilInvalidCharacter, "xml escaping refuses a five-byte lead");
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), "\xC3\xA9", 1, &length) == 0 && Equals(escaped, "\xC3\xA9") && length == 3,
        "a sequence that starts inside the source is copied whole");
    Require(sceNpUtilXmlEscape(escaped, 5, "&", 1, &length) == NpUtilBufferTooSmall, "an entity must fit whole");
    Require(sceNpUtilXmlEscape(escaped, 5, "abcde", 5, &length) == NpUtilBufferTooSmall, "the terminator must fit");
    Require(sceNpUtilXmlEscape(escaped, 6, "abcde", 5, &length) == 0 && Equals(escaped, "abcde"), "a buffer of the measured size is enough");
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), nullptr, 1, &length) == NpUtilInvalid, "xml escaping needs a source");
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), "a", 0, &length) == NpUtilInvalid, "xml escaping needs a source length");
    Require(sceNpUtilXmlEscape(nullptr, 0, "a", 1, nullptr) == NpUtilInvalid, "xml escaping needs a buffer or a length");
    errno = 71;
    Require(sceNpUtilXmlEscape(reinterpret_cast<char*>(0x10), sizeof(escaped), "a&b", 3, &length) == NpUtilInvalid && errno == 71, "xml escaping refuses an unwritable buffer");
    Require(sceNpUtilXmlEscape(nullptr, 0, "a&b", 3, reinterpret_cast<std::size_t*>(0x10)) == NpUtilInvalid && errno == 71, "xml escaping refuses an unwritable length");

    char unescaped[64] = {};
    const char* entities = "x&lt;&gt;&amp;&quot;&apos;y";
    Require(sceNpUtilXmlUnescape(unescaped, sizeof(unescaped), entities, std::strlen(entities), &length) == 0 && Equals(unescaped, "x<>&\"'y")
            && length == 8,
        "xml unescaping replaces the five entities and counts the terminator");
    length = 0;
    Require(sceNpUtilXmlUnescape(nullptr, 0, entities, std::strlen(entities), &length) == 0 && length == 8, "xml unescaping without a buffer only measures");
    const char* others = "&nbsp;&amp&#65;&";
    Require(sceNpUtilXmlUnescape(unescaped, sizeof(unescaped), others, std::strlen(others), &length) == 0 && Equals(unescaped, others),
        "other ampersands are copied");
    Require(sceNpUtilXmlUnescape(unescaped, sizeof(unescaped), "a\0b", 3, &length) == 0 && unescaped[0] == 'a' && unescaped[1] == '\0'
            && unescaped[2] == 'b' && unescaped[3] == '\0' && length == 4,
        "xml unescaping copies every other byte");
    Require(sceNpUtilXmlUnescape(unescaped, sizeof(unescaped), "&amp;", 1, &length) == 0 && Equals(unescaped, "&") && length == 2,
        "an entity that starts inside the source is read whole");
    Require(sceNpUtilXmlUnescape(unescaped, 3, "&lt;ab", 6, &length) == NpUtilBufferTooSmall, "each character must leave room for the terminator");
    Require(sceNpUtilXmlUnescape(unescaped, 3, "&lt;a", 5, &length) == 0 && Equals(unescaped, "<a"), "a buffer of the measured size is enough");
    Require(sceNpUtilXmlUnescape(unescaped, sizeof(unescaped), nullptr, 1, &length) == NpUtilInvalid, "xml unescaping needs a source");
    Require(sceNpUtilXmlUnescape(unescaped, sizeof(unescaped), "a", 0, &length) == NpUtilInvalid, "xml unescaping needs a source length");
    Require(sceNpUtilXmlUnescape(nullptr, 0, "a", 1, nullptr) == NpUtilInvalid, "xml unescaping needs a buffer or a length");
    errno = 71;
    Require(sceNpUtilXmlUnescape(reinterpret_cast<char*>(0x10), sizeof(unescaped), "a&amp;b", 7, &length) == NpUtilInvalid && errno == 71, "xml unescaping refuses an unwritable buffer");
    Require(sceNpUtilXmlUnescape(nullptr, 0, "a&amp;b", 7, reinterpret_cast<std::size_t*>(0x10)) == NpUtilInvalid && errno == 71, "xml unescaping refuses an unwritable length");
    const auto* const unreadableXml = reinterpret_cast<const char*>(0x10);
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), unreadableXml, 3, &length) == NpUtilInvalid
            && sceNpUtilXmlUnescape(unescaped, sizeof(unescaped), unreadableXml, 3, &length) == NpUtilInvalid && errno == 71,
        "xml escaping and unescaping refuse an unreadable source");
    std::memset(escaped, 'x', sizeof(escaped));
    Require(sceNpUtilXmlEscape(escaped, 3, "a&b", 3, &length) == NpUtilBufferTooSmall && escaped[0] == 'a' && escaped[1] == 'x',
        "xml escaping still leaves the pieces that fit before a buffer that is too small");
    std::string longText(70000, 'a');
    longText[69999] = '<';
    std::string longEscaped(longText.size() + 8, 'x');
    Require(sceNpUtilXmlEscape(longEscaped.data(), longEscaped.size(), longText.data(), longText.size(), &length) == 0
            && length == longText.size() + 4 && longEscaped.compare(0, 69999, longText, 0, 69999) == 0 && std::strcmp(longEscaped.c_str() + 69999, "&lt;") == 0,
        "a source longer than one copy chunk is escaped whole");
    struct {
        char buffer[4];
        char canary[4];
    } bounded {};
    Require(sceNpUtilXmlEscape(bounded.buffer, 3, "ab&", 3, &length) == NpUtilBufferTooSmall && std::memcmp(bounded.buffer, "ab\0", 3) == 0
            && bounded.buffer[3] == 0 && bounded.canary[0] == 0,
        "xml escaping keeps the pieces that fit and writes nothing past the buffer");
    Require(sceNpUtilXmlEscape(bounded.buffer, 4, "<", 1, &length) == NpUtilBufferTooSmall && std::memcmp(bounded.buffer, "&lt;", 4) == 0
            && bounded.canary[0] == 0,
        "an entity that fits stays written when the terminator does not");
    std::memset(&bounded, 0, sizeof(bounded));
    Require(sceNpUtilXmlUnescape(bounded.buffer, 2, "abc", 3, &length) == NpUtilBufferTooSmall && std::memcmp(bounded.buffer, "ab\0", 3) == 0
            && bounded.canary[0] == 0,
        "xml unescaping keeps the characters that fit and writes nothing past the buffer");
    Require(sceNpUtilXmlUnescape(unescaped, sizeof(unescaped), "&amp;", 2, &length) == 0 && Equals(unescaped, "&") && length == 2,
        "an entity is matched past the source length");
    Require(sceNpUtilXmlEscape(escaped, sizeof(escaped), "\xF7\xBF\xBF\xBF\xED\xA0\x80", 7, &length) == 0 && length == 8,
        "xml escaping accepts lead bytes up to 0xF7 and does not check surrogates");
    length = 99;
    Require(sceNpUtilXmlEscape(escaped, 2, "ab", 2, &length) == NpUtilBufferTooSmall && length == 99, "a failed xml escape leaves the length untouched");
}

int g_jsonVariant = 0;
int g_jsonFailAt = 0;
std::vector<std::string> g_jsonEvents;

int RecordJsonEvent(std::int32_t event, std::uint32_t depth, std::int32_t element, const char* key, const void* value,
    std::int32_t arrayIndex, const std::string& offset) {
    std::string text = std::to_string(event) + " " + std::to_string(depth) + " " + std::to_string(element) + " ";
    text += key != nullptr ? key : "-";
    text += " ";
    TestEventFlagObjects();
    if (value == nullptr) {
        text += "-";
    } else {
        std::uint32_t type = 0;
        std::memcpy(&type, value, sizeof(type));
        const char* valueText = static_cast<const char*>(value) + sizeof(type);
        if (g_jsonVariant != 0) std::memcpy(&valueText, static_cast<const char*>(value) + 8, sizeof(valueText));
        text += std::to_string(type) + ":" + valueText;
        if (g_jsonVariant == 2) {
            std::uint32_t last = 0;
            std::memcpy(&last, static_cast<const char*>(value) + 16, sizeof(last));
            text += ":" + std::to_string(last);
        }
    }
    text += " " + std::to_string(arrayIndex) + offset;
    g_jsonEvents.push_back(text);
    return static_cast<int>(g_jsonEvents.size()) == g_jsonFailAt ? static_cast<int>(0x80001234) : 0;
}

int APS5_VABI OnJsonEvent(void*, std::int32_t event, std::uint32_t depth, std::int32_t element, const char* key,
    const void* value, std::int32_t arrayIndex, void*) {
    return RecordJsonEvent(event, depth, element, key, value, arrayIndex, "");
}

int APS5_VABI OnJsonExEvent(void*, std::int32_t event, std::uint32_t depth, std::int32_t element, const char* key,
    const void* value, std::int32_t arrayIndex, std::uint32_t offset, void*) {
    return RecordJsonEvent(event, depth, element, key, value, arrayIndex, " @" + std::to_string(offset));
}

bool SameEvents(const std::vector<std::string>& expected) {
    if (g_jsonEvents == expected) return true;
    for (const std::string& event : g_jsonEvents) std::fprintf(stderr, "  got %s\n", event.c_str());
    return false;
}

int ParseJson(const NpJsonRuleSet* rules, const std::string& text, const std::vector<std::size_t>& chunks = {}) {
    alignas(16) static unsigned char context[0x760];
    g_jsonVariant = 0;
    g_jsonEvents.clear();
    if (sceNpJsonParseInit(context, rules, OnJsonEvent, nullptr) != 0) return -1;
    if (chunks.empty()) return sceNpJsonParse(context, text.data(), static_cast<int>(text.size()));
    std::size_t position = 0;
    for (const std::size_t size : chunks) {
        const int result = sceNpJsonParse(context, text.data() + position, static_cast<int>(size));
        if (result != 0) return result;
        position += size;
    }
    return 0;
}

void TestJsonParser() {
    const NpJsonRule topA[] = {{1, "a", 1}, {0, "", 0}};
    const NpJsonRule nestedB[] = {{1, "b", 0}, {0, "", 0}};
    const NpJsonRule* nestedLevels[] = {topA, nestedB};
    const NpJsonRuleSet nested{nestedLevels, 2};
    const std::string nestedText = R"({"a":{"b":"hello","c":1},"x":2})";
    const std::vector<std::string> nestedEvents = {"5 0 0 a - -1", "1 0 0 - - -1", "5 1 0 b - -1", "6 1 0 b 4:hello -1",
        "2 0 0 - - -1"};
    Require(ParseJson(&nested, nestedText) == 0 && SameEvents(nestedEvents), "matched keys report their object and values");
    Require(ParseJson(&nested, nestedText, std::vector<std::size_t>(nestedText.size(), 1)) == 0 && SameEvents(nestedEvents),
        "one byte at a time gives the same events");

    const NpJsonRule flatA[] = {{1, "a", 0}, {0, "", 0}};
    const NpJsonRule* flatLevels[] = {flatA, nestedB};
    const NpJsonRuleSet flat{flatLevels, 2};
    Require(ParseJson(&flat, R"({"a":{"b":"hello"},"b":1})") == 0 && SameEvents({"5 0 0 a - -1", "1 0 0 - - -1"}),
        "an object matched without descend is skipped, close included");

    const NpJsonRule element[] = {{2, nullptr, 0}, {0, "", 0}};
    const NpJsonRule* arrayLevels[] = {flatA, element};
    const NpJsonRuleSet array{arrayLevels, 2};
    Require(ParseJson(&array, R"({"a":[1,"x",true,false,null,-1.5e+3]})") == 0
            && SameEvents({"5 0 0 a - -1", "3 0 0 - - -1", "6 1 0 - 3:1 0", "6 1 0 - 4:x 1", "6 1 0 - 1: 2", "6 1 0 - 2: 3",
                "6 1 0 - 0: 4", "6 1 0 - 3:-1.5e+3 5", "4 0 0 - - -1"}),
        "array elements report their index and value type");

    const NpJsonRule topS[] = {{1, "s", 0}, {0, "", 0}};
    const NpJsonRule* stringLevels[] = {topS};
    const NpJsonRuleSet strings{stringLevels, 1};
    const std::string escaped = "{\"s\":\"\\u00e9\\ud83d\\ude00\\n\xC3\xA9\"}";
    const std::string decoded = "5 0 0 s - -1|6 0 0 s 4:\xC3\xA9\xF0\x9F\x98\x80\n\xC3\xA9 -1";
    const auto joined = [] {
        std::string out;
        for (const std::string& event : g_jsonEvents) out += (out.empty() ? "" : "|") + event;
        return out;
    };
    Require(ParseJson(&strings, escaped) == 0 && joined() == decoded, "escapes and surrogate pairs decode to UTF-8");
    const std::size_t cut = escaped.find("\\n") + 1;
    Require(ParseJson(&strings, escaped, {cut, 2, escaped.size() - cut - 2}) == 0 && joined() == decoded,
        "an escape and a UTF-8 sequence split between calls still decode");
    const std::string stray = "{\"s\":\"\xE6" "A\"}";
    const std::string strayDecoded = "5 0 0 s - -1|6 0 0 s 4:\xE6" "A -1";
    Require(ParseJson(&strings, stray) == 0 && joined() == strayDecoded, "a lead byte that the next byte does not continue is decoded alone");
    Require(ParseJson(&strings, stray, {7, 2, 1}) == 0 && joined() == strayDecoded,
        "a lead byte split from the bytes that do not continue it keeps the bytes after it");
    const std::string strayThree = "{\"s\":\"\xF0" "AB\"}";
    const std::string strayThreeDecoded = "5 0 0 s - -1|6 0 0 s 4:\xF0" "AB -1";
    Require(ParseJson(&strings, strayThree, {7, 1, 2, 1}) == 0 && joined() == strayThreeDecoded,
        "a lead byte split across three calls keeps every byte after it");
    const std::string partial = "{\"s\":\"\xF0\x90" "AB\"}";
    const std::string partialDecoded = "5 0 0 s - -1|6 0 0 s 4:\xF0\x90" "AB -1";
    Require(ParseJson(&strings, partial, {8, 1, 2, 1}) == 0 && joined() == partialDecoded,
        "a partial multi-byte prefix split across three calls keeps its buffered continuation byte");

    const NpJsonRule anyElement[] = {{2, nullptr, 1}, {0, "", 0}};
    const NpJsonRule* deepLevels[] = {anyElement};
    const NpJsonRuleSet deep{deepLevels, 1};
    Require(ParseJson(&deep, std::string(20, '[')) == NpJsonTooDeep && SameEvents({"3 0 0 - - -1"}),
        "nesting past 16 levels is refused");
    const NpJsonRule anyMember[] = {{1, nullptr, 1}, {0, "", 0}};
    const NpJsonRule* memberLevels[] = {anyMember};
    const NpJsonRuleSet members{memberLevels, 1};
    const auto objects = [](int depth) {
        std::string text;
        for (int i = 1; i < depth; ++i) text += "{\"k\":";
        text += "{\"k\":1,\"j\":2}";
        return text + std::string(depth - 1, '}');
    };
    const std::string sixteen = objects(16);
    Require(ParseJson(&members, sixteen) == 0 && SameEvents({"1 0 0 - - -1", "2 0 0 - - -1"}), "16 nested objects in one call close");
    Require(ParseJson(&members, sixteen, {80, sixteen.size() - 80}) == 0 && SameEvents({"1 0 0 - - -1"}),
        "a call that ends inside the 16th object loses the close, as in firmware 13.42");
    const std::string fifteen = objects(15);
    Require(ParseJson(&members, fifteen, {75, fifteen.size() - 75}) == 0 && SameEvents({"1 0 0 - - -1", "2 0 0 - - -1"}),
        "a call that ends inside the 15th object keeps the close");
    Require(ParseJson(&strings, "{\"s\":\"" + std::string(0x5FF, 'y') + "\"}") == 0 && g_jsonEvents.size() == 2,
        "a 0x5ff byte string fits");
    Require(ParseJson(&strings, "{\"s\":\"" + std::string(0x600, 'y') + "\"}") == NpUtilBufferTooSmall
            && SameEvents({"5 0 0 s - -1"}),
        "a 0x600 byte string is refused");
    Require(ParseJson(&strings, "{\"s\":" + std::string(0x600, '1') + "}") == NpUtilBufferTooSmall, "a 0x600 digit number is refused");
    const std::string longKey(0x7F, 'k');
    const NpJsonRule topLong[] = {{1, longKey.c_str(), 0}, {0, "", 0}};
    const NpJsonRule* longLevels[] = {topLong};
    const NpJsonRuleSet longRules{longLevels, 1};
    Require(ParseJson(&longRules, "{\"" + std::string(0x90, 'k') + "\":1}") == 0
            && SameEvents({"5 0 0 " + longKey + " - -1", "6 0 0 " + longKey + " 3:1 -1"}),
        "keys are cut to 0x7f bytes");
    g_jsonFailAt = 2;
    Require(ParseJson(&nested, R"({"a":{"b":1}})") == static_cast<int>(0x80001234) && SameEvents({"5 0 0 a - -1", "1 0 0 - - -1"}),
        "a negative callback result stops the parse and is returned");
    g_jsonFailAt = 0;
    Require(sceNpJsonParseInit(nullptr, &nested, OnJsonEvent, nullptr) == NpUtilInvalid, "a null context is refused");

    alignas(16) unsigned char bufContext[0x108] = {};
    char key[0x100] = {};
    char value[0x100] = {};
    const NpJsonRule bufTop[] = {{1, "abc", 0}, {1, "t", 0}, {0, "", 0}};
    const NpJsonRule* bufLevels[] = {bufTop};
    const NpJsonRuleSet bufRules{bufLevels, 1};
    Require(sceNpJsonParseBufInit(bufContext, &bufRules, nullptr, 4, value, 0x20, OnJsonEvent, nullptr) == NpUtilInvalid,
        "the buffered parser needs a key buffer");
    Require(sceNpJsonParseBufInit(bufContext, &bufRules, key, 0, value, 0x20, OnJsonEvent, nullptr) == NpUtilBufferTooSmall,
        "the key buffer needs a size");
    Require(sceNpJsonParseBufInit(bufContext, &bufRules, key, 4, value, 0x1F, OnJsonEvent, nullptr) == NpUtilBufferTooSmall,
        "the value buffer needs 0x20 bytes");
    Require(sceNpJsonParseBufInit(bufContext, &bufRules, key, 4, value, 0x20, OnJsonEvent, nullptr) == 0, "buffered init");
    g_jsonVariant = 1;
    g_jsonEvents.clear();
    const std::string bufText = R"({"abcdef":1,"t":true,"abc":"0123456789012345678901234567890"})";
    Require(sceNpJsonParseBuf(bufContext, bufText.data(), static_cast<int>(bufText.size())) == 0
            && SameEvents({"5 0 0 abc - -1", "6 0 0 abc 3:1 -1", "5 0 1 t - -1", "6 0 1 t 1: -1", "5 0 0 abc - -1",
                "6 0 0 abc 4:0123456789012345678901234567890 -1"}),
        "the caller buffers cut keys and hold values, literals have empty text");
    Require(sceNpJsonParseBufInit(bufContext, &strings, key, 4, value, 0x20, OnJsonEvent, nullptr) == 0, "buffered init again");
    g_jsonEvents.clear();
    const std::string tooLong = "{\"s\":\"" + std::string(0x20, 'y') + "\"}";
    Require(sceNpJsonParseBuf(bufContext, tooLong.data(), static_cast<int>(tooLong.size())) == NpUtilBufferTooSmall,
        "a string longer than the value buffer is refused");

    alignas(16) unsigned char exContext[0x110] = {};
    Require(sceNpJsonParseExInit(exContext, nullptr, key, 0x10, value, 0x20, OnJsonExEvent, nullptr) == 0, "ex init");
    g_jsonVariant = 2;
    g_jsonEvents.clear();
    const std::string everything = R"({"a":[1,{"b":"xy"}],"c":true})";
    Require(sceNpJsonParseEx(exContext, everything.data(), static_cast<int>(everything.size())) == 0
            && SameEvents({"1 0 -1 - - -1 @0", "5 1 -1 a - -1 @1", "3 1 -1 - - -1 @5", "6 2 -1 - 3:1:1 0 @6",
                "1 2 -1 - - 1 @8", "5 3 -1 b - -1 @9", "6 3 -1 b 4:xy:1 -1 @13", "2 2 -1 - - 1 @17", "4 1 -1 - - -1 @18",
                "5 1 -1 c - -1 @20", "6 1 -1 c 1::1 -1 @24", "2 0 -1 - - -1 @28"}),
        "without rules the extended parser reports everything with stream offsets");
    Require(sceNpJsonParseExInit(exContext, &strings, key, 0x10, value, 0x20, OnJsonExEvent, nullptr) == 0, "ex init again");
    g_jsonEvents.clear();
    const std::string pieces = "{\"s\":\"" + std::string("0123456789") + "0123456789" + "0123456789" + "0123456789\",\"n\":1}";
    Require(sceNpJsonParseEx(exContext, pieces.data(), static_cast<int>(pieces.size())) == 0
            && SameEvents({"5 0 0 s - -1 @1", "6 0 0 s 4:0123456789012345678901234567890:0 -1 @5",
                "6 0 0 s 4:123456789:1 -1 @5"}),
        "a long string comes in pieces with the last one marked");
    Require(sceNpJsonParseExInit(exContext, &strings, key, 0x10, value, 0x20, OnJsonExEvent, nullptr) == 0, "ex init for numbers");
    g_jsonEvents.clear();
    const std::string digits = "{\"s\":" + std::string(40, '1') + "}";
    Require(sceNpJsonParseEx(exContext, digits.data(), static_cast<int>(digits.size())) == 0
            && SameEvents({"5 0 0 s - -1 @1", "6 0 0 s 3:" + std::string(31, '1') + ":0 -1 @5", "6 0 0 s 3:111111111:1 -1 @5"}),
        "a long number comes in pieces too");

    const auto code = [](bool multi, std::int32_t http, const std::string& body) {
        return multi ? sceNpServerErrorJsonMultiGetErrorCode(http, body.data(), body.size())
                     : sceNpServerErrorJsonGetErrorCode(http, body.data(), body.size());
    };
    Require(code(false, 404, R"({"error":{"code":2097152}})") == static_cast<int>(0x82200000), "a server error code is returned");
    Require(code(false, 404, R"({"error":{"code":12582912}})") == static_cast<int>(0x82FFFFFF), "codes from 0xc00000 are unknown");
    Require(code(false, 404, R"({"error":{"code":"5"}})") == static_cast<int>(0x82F00194), "a string code falls back to the status");
    Require(code(false, 600, R"({"error":{"code":"5"}})") == static_cast<int>(0x82FFFFFF), "a status past 599 is unknown");
    Require(code(false, 404, R"({"code":7})") == static_cast<int>(0x82F00194), "the single form needs error.code");
    Require(code(true, 404, R"({"code":7})") == static_cast<int>(0x82000007), "the multi form also takes a top level code");
    Require(code(true, 404, R"({"error":{"code":8}})") == static_cast<int>(0x82000008), "the multi form takes error.code");
    Require(code(false, 503, R"({"error":{"code":-1}})") == static_cast<int>(0x82F001F7), "a negative code falls back to the status");
    Require(sceNpServerErrorJsonGetErrorCode(404, nullptr, 5) == static_cast<int>(0x82F00194), "no body falls back to the status");
    errno = 71;
    Require(sceNpServerErrorJsonGetErrorCode(404, reinterpret_cast<const char*>(std::uintptr_t{0x10}), 5) == static_cast<int>(0x82F00194)
            && errno == 71,
        "an unreadable body falls back to the status and keeps errno");
    Require(sceNpServerErrorJsonMultiGetErrorCode(404, reinterpret_cast<const char*>(std::uintptr_t{0x10}), 5)
            == static_cast<int>(0x82F00194) && errno == 71,
        "an unreadable multi body falls back to the status and keeps errno");
    alignas(16) unsigned char serverContext[0x760] = {};
    NpServerErrorJsonResult result{};
    Require(sceNpServerErrorJsonParseInit(serverContext, nullptr) == NpUtilInvalid, "the server error parser needs a result");
    std::memset(&result, 0xEE, sizeof(result));
    Require(sceNpServerErrorJsonParseInit(serverContext, &result) == 0 && result.found == 0 && result.code == -1,
        "server error init clears the result");
    const std::string body = R"({"error":{"code":42}})";
    Require(sceNpServerErrorJsonParse(serverContext, body.data(), static_cast<int>(body.size())) == 0 && result.found == 1
            && result.code == 42,
        "the server error parser stores the code");
    const std::string badBody = R"({"error":{"code":"x"}})";
    Require(sceNpServerErrorJsonParseMultiInit(serverContext, &result) == 0, "multi server error init");
    Require(sceNpServerErrorJsonParse(serverContext, badBody.data(), static_cast<int>(badBody.size())) == NpServerErrorBadCode
            && result.found == 0,
        "a code that is not a number stops the parse");
}

void TestTitleIds() {
    NpTitleIdParts parts {{'A', 'B', 'C', 'D', '1', '2', '3', '4', '5'}, 0, 7};
    char titleId[13] = {};
    Require(sceNpUtilBuildTitleId(&parts, titleId, sizeof(titleId)) == 0 && Equals(titleId, "ABCD12345_07"), "the index is two digits");
    Require(sceNpUtilBuildTitleId(&parts, titleId, 12) == NpUtilBufferTooSmall, "a title id needs 13 bytes");
    errno = 71;
    Require(sceNpUtilBuildTitleId(reinterpret_cast<const NpTitleIdParts*>(0x10), titleId, sizeof(titleId)) == NpUtilInvalid && errno == 71, "unreadable title id parts are refused and errno is kept");
    Require(sceNpUtilBuildTitleId(&parts, reinterpret_cast<char*>(0x10), sizeof(titleId)) == NpUtilInvalid && errno == 71, "an unwritable title id is refused and errno is kept");
    parts.index = 100;
    Require(sceNpUtilBuildTitleId(&parts, titleId, sizeof(titleId)) == NpUtilOutOfRange, "the index is at most 99");
}

void TestJid() {
    constexpr int NpUtilInvalidJid = static_cast<int>(0x80550604);
    NpJid jid{};
    char buffer[64];
    std::size_t length = 0;
    Require(sceNpUtilParseJid(&jid, "user@np.playstation.net/res", buffer, sizeof(buffer), &length) == 0 && Equals(jid.user, "user")
            && Equals(jid.domain, "np.playstation.net") && Equals(jid.resource, "res") && length == 28 && jid.user == buffer,
        "a jid splits into user, domain and resource in the buffer");
    Require(sceNpUtilParseJid(&jid, "  a.b_c+d@x-y.z", buffer, sizeof(buffer), &length) == 0 && Equals(jid.user, "a.b_c+d") && Equals(jid.domain, "x-y.z")
            && Equals(jid.resource, "") && length == 15,
        "leading spaces are skipped and a missing resource is empty");
    Require(sceNpUtilParseJid(&jid, "nodomain", buffer, sizeof(buffer), &length) == 0 && Equals(jid.user, "") && Equals(jid.domain, "nodomain"),
        "text without an at sign is a domain");
    Require(sceNpUtilParseJid(&jid, "a@b./res", buffer, sizeof(buffer), &length) == 0 && Equals(jid.domain, "b") && Equals(jid.resource, "/res"),
        "trailing dots leave the domain and one character after it is skipped");
    Require(sceNpUtilParseJid(&jid, "a@b c", buffer, sizeof(buffer), &length) == 0 && Equals(jid.domain, "b") && Equals(jid.resource, "c"),
        "the character after the domain is skipped whatever it is");
    length = 0;
    Require(sceNpUtilParseJid(nullptr, "user@dom/res", nullptr, 0, &length) == 0 && length == 13, "parsing without a buffer only measures");
    Require(sceNpUtilParseJid(&jid, "user@dom/res", buffer, 12, &length) == NpUtilBufferTooSmall && jid.user == nullptr && jid.domain == nullptr,
        "a buffer that is too small clears the jid");
    Require(sceNpUtilParseJid(&jid, "user@dom/res", buffer, 13, &length) == 0 && Equals(jid.resource, "res"), "a buffer of the measured size is enough");
    Require(sceNpUtilParseJid(&jid, "   ", buffer, sizeof(buffer), &length) == NpUtilInvalidJid, "a blank jid is refused");
    Require(sceNpUtilParseJid(&jid, "a-b@c_d", buffer, sizeof(buffer), &length) == 0 && Equals(jid.user, "a-b") && Equals(jid.domain, "c_d"),
        "a user may hold a dash and a domain an underscore");
    Require(sceNpUtilParseJid(&jid, "a@b+c", buffer, sizeof(buffer), &length) == 0 && Equals(jid.domain, "b") && Equals(jid.resource, "c"),
        "a plus sign ends the domain");
    Require(sceNpUtilParseJid(&jid, "a@b../r", buffer, sizeof(buffer), &length) == 0 && Equals(jid.domain, "b") && Equals(jid.resource, "./r"),
        "every trailing dot leaves the domain but only one is skipped");
    Require(sceNpUtilParseJid(&jid, "\ta@b", buffer, sizeof(buffer), &length) == 0 && Equals(jid.user, "") && Equals(jid.domain, "")
            && Equals(jid.resource, "a@b"),
        "only spaces are skipped before a jid");
    jid = {buffer, buffer, buffer, 0};
    Require(sceNpUtilParseJid(&jid, "   ", buffer, sizeof(buffer), &length) == NpUtilInvalidJid && jid.user == nullptr && jid.resource == nullptr,
        "a refused jid is cleared");
    Require(sceNpUtilParseJid(&jid, nullptr, buffer, sizeof(buffer), &length) == NpUtilInvalid, "parsing needs text");
    Require(sceNpUtilParseJid(&jid, "a@b", nullptr, 0, nullptr) == NpUtilInvalid, "parsing needs a buffer or a length");
    errno = 71;
    Require(sceNpUtilParseJid(&jid, reinterpret_cast<const char*>(0x10), buffer, sizeof(buffer), &length) == NpUtilInvalid && errno == 71,
        "unreadable jid text is refused and errno is kept");
    Require(sceNpUtilParseJid(reinterpret_cast<NpJid*>(0x10), "a@b", buffer, sizeof(buffer), &length) == NpUtilInvalid
            && sceNpUtilParseJid(&jid, "a@b", reinterpret_cast<char*>(0x10), sizeof(buffer), &length) == NpUtilInvalid
            && sceNpUtilParseJid(&jid, "a@b", buffer, sizeof(buffer), reinterpret_cast<std::size_t*>(0x10)) == NpUtilInvalid && errno == 71,
        "an unwritable jid, buffer or length is refused");
    alignas(4096) static char pages[8192];
    std::memcpy(pages + 4090, "user@dom/res", 13);
    Require(sceNpUtilParseJid(&jid, pages + 4090, buffer, sizeof(buffer), &length) == 0 && Equals(jid.user, "user") && Equals(jid.domain, "dom")
            && Equals(jid.resource, "res") && length == 13,
        "jid text across a page boundary is read whole");

    NpIdFull npId{};
    std::memset(&npId, 0xCC, sizeof(npId));
    const NpJid psn{"user", "a1.b2.np.playstation.net", "r", 0};
    Require(sceNpUtilJidToNpId(&npId, &psn) == 0 && Equals(npId.handle.data, "user") && npId.opt[0] == 'a' && npId.opt[1] == '1' && npId.opt[2] == 'b'
            && npId.opt[3] == '2' && npId.opt[4] == 'r' && npId.opt[5] == 0 && npId.reserved[0] == 1 && npId.reserved[1] == 0,
        "a PSN jid becomes an npid with its domain code and resource");
    const NpJid sixteen{"abcdefghijklmnop", "a1.b2..playstation.net", nullptr, 0};
    Require(sceNpUtilJidToNpId(&npId, &sixteen) == 0 && std::memcmp(npId.handle.data, "abcdefghijklmnop", 16) == 0 && npId.handle.data[16] == 0,
        "a 16-character user fills the online id and the label may be empty");
    const NpJid invalid[] = {{"", psn.domain, nullptr, 0}, {"abcdefghijklmnopq", psn.domain, nullptr, 0}, {"u", "a1.b2.np.playstation.ne", nullptr, 0},
                             {"u", "a.b2.np.playstation.net", nullptr, 0}, {"u", "a1.b2", nullptr, 0}, {"u", psn.domain, "abcde", 0}, {"u", nullptr, nullptr, 0},
                             {nullptr, psn.domain, nullptr, 0}};
    for (const NpJid& bad : invalid) Require(sceNpUtilJidToNpId(&npId, &bad) == NpUtilInvalidJid, "only a PSN jid with a short user and resource converts");
    const NpJid shapes[] = {{"u", "a1.-2.np.playstation.net", nullptr, 0}, {"u", "a1.b2.np.playstation.network", nullptr, 0}};
    for (const NpJid& bad : shapes) Require(sceNpUtilJidToNpId(&npId, &bad) == NpUtilInvalidJid, "the domain code is alphanumeric and the suffix exact");
    Require(sceNpUtilJidToNpId(nullptr, &psn) == NpUtilInvalid &&sceNpUtilJidToNpId(&npId, nullptr) == NpUtilInvalid, "conversion needs both pointers");
    errno = 71;
    Require(sceNpUtilJidToNpId(reinterpret_cast<NpIdFull*>(0x10), &psn) == NpUtilInvalid && errno == 71, "an unwritable npid is refused and errno is kept");
    Require(sceNpUtilJidToNpId(&npId, reinterpret_cast<const NpJid*>(0x10)) == NpUtilInvalid && errno == 71, "an unreadable jid is refused and errno is kept");
    const auto* const unreadableText = reinterpret_cast<const char*>(0x10);
    const NpJid unreadable[] = {{unreadableText, psn.domain, nullptr, 0}, {"u", unreadableText, nullptr, 0}, {"u", psn.domain, unreadableText, 0}};
    for (const NpJid& bad : unreadable) Require(sceNpUtilJidToNpId(&npId, &bad) == NpUtilInvalidJid && errno == 71, "an unreadable user, domain or resource is refused as a missing one is");
    alignas(4096) static char jidPages[3 * 4096];
    std::memcpy(jidPages + 4094, "user", 5);
    std::memcpy(jidPages + 2 * 4096 - 3, "a1.b2.np.playstation.net", 25);
    const NpJid split{jidPages + 4094, jidPages + 2 * 4096 - 3, nullptr, 0};
    Require(sceNpUtilJidToNpId(&npId, &split) == 0 && Equals(npId.handle.data, "user") && npId.opt[0] == 'a' && npId.opt[3] == '2',
        "jid strings across a page boundary are read whole");
}

void TestLanguagesAndDebugIds() {
    char code[6] = {};
    char tag[36] = {};
    Require(sceNpUtilGetNpLanguageCode(1, code) == 0 && Equals(code, "en"), "language 1 is English");
    Require(sceNpUtilGetNpLanguageCode2(20, tag) == 0 && Equals(tag, "es-419"), "language 20 is Latin American Spanish");
    Require(Equals(sceNpUtilGetNpLanguageCodeStr(11), "zh-CN") && Equals(sceNpUtilGetNpLanguageCode2Str(30), "uk-UA"),
        "language strings are returned directly");
    Require(sceNpUtilGetNpLanguageCode(31, code) == NpUtilInvalid && sceNpUtilGetNpLanguageCodeStr(31) == nullptr,
        "unknown languages are refused");
    Require(sceNpUtilGetNpLanguageCode(0, nullptr) == NpUtilInvalid, "a language code needs a buffer");
    errno = 71;
    Require(sceNpUtilGetNpLanguageCode(1, reinterpret_cast<char*>(0x10)) == NpUtilInvalid && errno == 71,
        "an unwritable code buffer is refused and errno is kept");
    Require(sceNpUtilGetNpLanguageCode2(0, nullptr) == NpUtilInvalid, "a language code needs a buffer");
    errno = 71;
    Require(sceNpUtilGetNpLanguageCode2(20, reinterpret_cast<char*>(0x10)) == NpUtilInvalid && errno == 71,
        "an unwritable tag buffer is refused and errno is kept");
    const std::uint32_t first = sceNpDbgAssignDebugId();
    Require(first != 0 && sceNpDbgAssignDebugId() == first + 1, "debug ids count up");
}

void TestBase64() {
    const std::uint8_t payload[] = {1, 2, 3, 4, 5};
    char text[16] = {};
    Require(sceNpBase64Encoder(payload, text, 5) == 8 && Equals(text, "AQIDBAU="), "base64 pads the last group");
    Require(sceNpBase64Encoder(payload, text, 0) == 0, "an empty payload encodes to nothing");
    Require(sceNpBase64GetDecodeSize("AQIDBAU=", 8) == 5 && sceNpBase64GetDecodeSize("AQ==", 4) == 1,
        "the decoded size follows the padding");
    Require(sceNpBase64GetDecodeSize("", 0) == NpInvalidFormat && sceNpBase64GetDecodeSize("AQI", 3) == NpInvalidFormat,
        "base64 needs whole groups");
    Require(sceNpBase64GetDecodeSize("AQ=A", 4) == NpInvalidCharacter && sceNpBase64GetDecodeSize("A=AAAQID", 8) == NpInvalidCharacter,
        "padding is only allowed at the end");
    std::uint8_t bytes[8] = {};
    Require(sceNpBase64Decoder("AQIDBAU=", 8, bytes, sizeof(bytes)) == 5 && std::memcmp(bytes, payload, 5) == 0,
        "base64 decodes back to the payload");
    Require(sceNpBase64Decoder("AQID", 4, bytes, 2) == NpInvalidFormat, "decoding refuses a short buffer");
    Require(sceNpBase64Decoder("AQ?D", 4, bytes, 3) == NpInvalidCharacter, "decoding refuses characters outside the alphabet");

    const std::uint8_t url[] = {0xFB, 0x00};
    std::memset(text, 0, sizeof(text));
    Require(sceNpBase64UrlEncoder(url, text, 1) == 2 && Equals(text, "-w"), "base64url leaves out the padding");
    Require(sceNpBase64UrlEncoder(url, text, 2) == 3 && Equals(text, "-wA"), "base64url writes three characters for two bytes");
    Require(sceNpBase64UrlGetDecodeSize("-wA", 3) == 2 && sceNpBase64UrlGetDecodeSize("-w==", 4) == 1,
        "base64url accepts padded and unpadded tails");
    Require(sceNpBase64UrlGetDecodeSize("", 0) == NpInvalidCharacter && sceNpBase64UrlGetDecodeSize("AAAAA", 5) == NpInvalidCharacter,
        "a single trailing character cannot be decoded");
    Require(sceNpBase64UrlGetDecodeSize("+w==", 4) == NpInvalidCharacter, "base64url refuses the standard alphabet");
    Require(sceNpBase64UrlDecoder("-wA", 3, bytes, 2) == 2 && bytes[0] == 0xFB && bytes[1] == 0, "base64url decodes a short tail");
    Require(sceNpBase64UrlDecoder("-w", 2, bytes, 0) == NpInvalidFormat, "base64url decoding refuses a short buffer");
    Require(sceNpBase64UrlGetDecodeSize(nullptr, 0) == NpInvalidCharacter && sceNpBase64UrlDecoder(nullptr, 0, bytes, sizeof(bytes)) == NpInvalidCharacter,
        "base64url decoding of a null source with no length behaves like an empty one");
}

void TestNumbers() {
    Require(sceNpHexToInt('a') == 10 && sceNpHexToInt('F') == 15 && sceNpHexToInt('g') == -1, "hex digits are read");
    Require(sceNpIntToHex(10, false) == 'a' && sceNpIntToHex(15, true) == 'F' && sceNpIntToHex(9, true) == '9', "hex digits are written");

    char text[32] = {};
    std::size_t length = 0;
    Require(sceNpUInt32ToStr(text, sizeof(text), 255, 16, 3, &length) == 0 && Equals(text, "0XFF") && length == 4,
        "the hex prefix follows the case flag");
    Require(sceNpUInt32ToStr(text, sizeof(text), 8, 8, 2, &length) == 0 && Equals(text, "010") && length == 3, "octal gets a zero prefix");
    Require(sceNpUInt32ToStr(text, sizeof(text), 0, 10, 4, &length) == 0 && Equals(text, "0") && length == 1, "zero has no sign");
    Require(sceNpUInt32ToStr(text, 4, 1234, 10, 0, &length) == NpBufferTooSmall, "the terminator must fit");
    Require(sceNpUInt32ToStr(text, sizeof(text), 1, 37, 0, &length) == NpInvalidArgument, "the radix is limited to 36");
    Require(sceNpUInt32ToStr(nullptr, 0, 42, 10, 4, &length) == 0 && length == 3, "a null buffer reports the length");
    Require(sceNpInt32ToStr(text, sizeof(text), -2147483647 - 1, 10, 0, &length) == 0 && Equals(text, "-2147483648"),
        "a negative 32-bit value always has a sign");
    Require(sceNpInt32ToStr(text, 3, -42, 10, 0, &length) == NpBufferTooSmall, "the sign takes buffer space");
    Require(sceNpInt64ToStr(text, sizeof(text), -42, 10, 0, &length) == 0 && Equals(text, "42") && length == 2,
        "a 64-bit value only gets a sign with the sign flag");
    Require(sceNpInt64ToStr(text, sizeof(text), -42, 10, 4, &length) == 0 && Equals(text, "-42"), "the sign flag writes the minus");
    Require(sceNpUInt64ToStr(text, sizeof(text), UINT64_MAX, 16, 3, &length) == 0 && Equals(text, "0XFFFFFFFFFFFFFFFF") && length == 18,
        "the full 64-bit range is formatted");

    std::int32_t value32 = 0;
    std::size_t parsed = 0;
    Require(sceNpStrToInt32("-567abc", &value32, 10, &parsed) == 0 && value32 == -567 && parsed == 4, "parsing stops at the first non-digit");
    Require(sceNpStrToInt32("0x1A", &value32, 0, &parsed) == 0 && value32 == 26, "base zero follows the prefix");
    Require(sceNpStrToInt32("invalid", &value32, 10, &parsed) == NpOutOfRange, "no digits is an error");
    parsed = 0;
    Require(sceNpStrToInt32("3000000000", &value32, 10, &parsed) == NpOutOfRange && parsed == 10,
        "the length is reported before the 32-bit range check");
    std::int64_t value64 = 0;
    Require(sceNpStrToInt64("-9223372036854775808", &value64, 10, nullptr) == 0 && value64 == INT64_MIN, "the 64-bit minimum parses");
    errno = ERANGE;
    value64 = 71;
    Require(sceNpStrToInt64("-9223372036854775808", &value64, 10, nullptr) == NpOutOfRange && value64 == 71,
        "a stale range error rejects the saturated 64-bit minimum");
    Require(sceNpStrToInt64("9223372036854775807", &value64, 10, nullptr) == NpOutOfRange && value64 == 71,
        "a stale range error rejects the saturated 64-bit maximum");
    errno = 71;
    Require(sceNpStrToInt64("9223372036854775807", &value64, 10, nullptr) == 0 && value64 == INT64_MAX,
        "a non-range errno does not reject the saturated 64-bit maximum");
    errno = ERANGE;
    Require(sceNpStrToInt64("12", &value64, 10, nullptr) == 0 && value64 == 12, "a stale range error does not reject an unsaturated value");
    Require(sceNpStrToInt64("99999999999999999999", &value64, 10, nullptr) == NpOutOfRange, "64-bit overflow is an error");
    std::uint32_t unsigned32 = 0;
    Require(sceNpStrToUInt32("4294967295", &unsigned32, 10, nullptr) == 0 && unsigned32 == UINT32_MAX, "the 32-bit maximum parses");
    Require(sceNpStrToUInt32("4294967296", &unsigned32, 10, nullptr) == NpOutOfRange, "32-bit unsigned overflow is an error");
    std::uint64_t unsigned64 = 0;
    errno = 71;
    Require(sceNpStrToUInt64("0xFFFFFFFFFFFFFFFF", &unsigned64, 0, nullptr) == 0 && unsigned64 == UINT64_MAX, "the 64-bit maximum parses");
    errno = ERANGE;
    unsigned64 = 71;
    Require(sceNpStrToUInt64("0xFFFFFFFFFFFFFFFF", &unsigned64, 0, nullptr) == NpOutOfRange && unsigned64 == 71,
        "a stale range error rejects the saturated unsigned 64-bit maximum");
    Require(sceNpStrToUInt64("18446744073709551616", &unsigned64, 10, nullptr) == NpOutOfRange, "64-bit unsigned overflow is an error");
    Require(sceNpStrToInt32("12", reinterpret_cast<std::int32_t*>(0x10), 10, &parsed) == NpInvalidArgument, "an unwritable 32-bit value is refused");
    Require(sceNpStrToInt32("12", &value32, 10, reinterpret_cast<std::size_t*>(0x10)) == NpInvalidArgument, "an unwritable parsed length is refused");
    Require(sceNpStrToInt64("12", reinterpret_cast<std::int64_t*>(0x10), 10, nullptr) == NpInvalidArgument, "an unwritable 64-bit value is refused");
    Require(sceNpStrToUInt32("12", reinterpret_cast<std::uint32_t*>(0x10), 10, nullptr) == NpInvalidArgument, "an unwritable unsigned 32-bit value is refused");
    Require(sceNpStrToUInt64("12", reinterpret_cast<std::uint64_t*>(0x10), 10, nullptr) == NpInvalidArgument, "an unwritable unsigned 64-bit value is refused");
    const auto* const unreadableText = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    errno = 71;
    parsed = 99;
    value32 = 0;
    Require(sceNpStrToInt32(unreadableText, &value32, 10, &parsed) == NpInvalidArgument && value32 == 0 && parsed == 99 && errno == 71,
        "an unreadable 32-bit source is refused and leaves its outputs and errno unchanged");
    Require(sceNpStrToInt32(nullptr, &value32, 10, &parsed) == NpInvalidArgument && value32 == 0 && parsed == 99 && errno == 71,
        "a null 32-bit source is refused and leaves its outputs and errno unchanged");
    value64 = 0;
    parsed = 99;
    Require(sceNpStrToInt64(unreadableText, &value64, 10, &parsed) == NpInvalidArgument && value64 == 0 && parsed == 99 && errno == 71,
        "an unreadable 64-bit source is refused and leaves its outputs and errno unchanged");
    unsigned32 = 0;
    Require(sceNpStrToUInt32(unreadableText, &unsigned32, 10, &parsed) == NpInvalidArgument && unsigned32 == 0 && parsed == 99 && errno == 71,
        "an unreadable unsigned 32-bit source is refused and leaves its outputs and errno unchanged");
    unsigned64 = 0;
    Require(sceNpStrToUInt64(unreadableText, &unsigned64, 10, &parsed) == NpInvalidArgument && unsigned64 == 0 && parsed == 99 && errno == 71,
        "an unreadable unsigned 64-bit source is refused and leaves its outputs and errno unchanged");
}

class GuardedPage {
public:
    explicit GuardedPage(std::size_t pages = 1) {
#ifdef _WIN32
        SYSTEM_INFO info {};
        GetSystemInfo(&info);
        guard = info.dwPageSize;
        size = guard * pages;
        base = static_cast<char*>(VirtualAlloc(nullptr, size + guard, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "the guarded page is allocated");
        DWORD previous {};
        Require(VirtualProtect(base + size, guard, PAGE_NOACCESS, &previous) != 0, "the guard page is protected");
#else
        guard = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        size = guard * pages;
        void* mapped = mmap(nullptr, size + guard, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "the guarded page is allocated");
        base = static_cast<char*>(mapped);
        Require(mprotect(base + size, guard, PROT_NONE) == 0, "the guard page is protected");
#endif
    }

    ~GuardedPage() {
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, size + guard);
#endif
    }

    char* End() const { return base + size; }

    void ReadOnly() {
#ifdef _WIN32
        DWORD previous {};
        Require(VirtualProtect(base, size, PAGE_READONLY, &previous) != 0, "the page is made read-only");
#else
        Require(mprotect(base, size, PROT_READ) == 0, "the page is made read-only");
#endif
    }

    void ReadOnlyTail() {
        Require(size > guard, "the guarded mapping has a tail page");
#ifdef _WIN32
        DWORD previous {};
        Require(VirtualProtect(base + guard, size - guard, PAGE_READONLY, &previous) != 0, "the tail page is made read-only");
#else
        Require(mprotect(base + guard, size - guard, PROT_READ) == 0, "the tail page is made read-only");
#endif
    }

    void WritableTail() {
#ifdef _WIN32
        DWORD previous {};
        Require(VirtualProtect(base + guard, size - guard, PAGE_READWRITE, &previous) != 0, "the tail page is made writable");
#else
        Require(mprotect(base + guard, size - guard, PROT_READ | PROT_WRITE) == 0, "the tail page is made writable");
#endif
    }

    void NoAccessHead() {
#ifdef _WIN32
        DWORD previous {};
        Require(VirtualProtect(base, guard, PAGE_NOACCESS, &previous) != 0, "the head page is protected");
#else
        Require(mprotect(base, guard, PROT_NONE) == 0, "the head page is protected");
#endif
    }

    std::size_t PageSize() const { return guard; }

private:
    char* base = nullptr;
    std::size_t size = 0;
    std::size_t guard = 0;
};

void TestNumberParserGuestPointers() {
    const auto check = [](const char* source, const char* message) {
        errno = 71;
        std::int32_t value32 = 0;
        std::size_t parsed = 99;
        Require(sceNpStrToInt32(source, &value32, 10, &parsed) == 0 && value32 == 42 && parsed == 2 && errno == 71, message);
        std::int64_t value64 = 0;
        parsed = 99;
        errno = 71;
        Require(sceNpStrToInt64(source, &value64, 10, &parsed) == 0 && value64 == 42 && parsed == 2 && errno == 71, message);
        std::uint32_t unsigned32 = 0;
        parsed = 99;
        errno = 71;
        Require(sceNpStrToUInt32(source, &unsigned32, 10, &parsed) == 0 && unsigned32 == 42 && parsed == 2 && errno == 71, message);
        std::uint64_t unsigned64 = 0;
        parsed = 99;
        errno = 71;
        Require(sceNpStrToUInt64(source, &unsigned64, 10, &parsed) == 0 && unsigned64 == 42 && parsed == 2 && errno == 71, message);
    };
    GuardedPage control;
    std::memcpy(control.End() - 4, "42,\0", 4);
    check(control.End() - 4, "a terminated number at a readable page end parses with errno unchanged");
    GuardedPage unterminated;
    std::memcpy(unterminated.End() - 3, "42,", 3);
    check(unterminated.End() - 3, "a number ending at a readable page end parses without reading the guard page");
    const auto rejected = [](const char* source) {
        errno = 71;
        std::int32_t value32 = 0;
        std::size_t parsed = 99;
        Require(sceNpStrToInt32(source, &value32, 10, &parsed) == NpInvalidArgument && value32 == 0 && parsed == 99 && errno == 71,
            "a number truncated by a read-only page is refused without touching outputs or errno");
        std::int64_t value64 = 0;
        parsed = 99;
        errno = 71;
        Require(sceNpStrToInt64(source, &value64, 10, &parsed) == NpInvalidArgument && value64 == 0 && parsed == 99 && errno == 71,
            "a truncated 64-bit number is refused without touching outputs or errno");
        std::uint32_t unsigned32 = 0;
        parsed = 99;
        errno = 71;
        Require(sceNpStrToUInt32(source, &unsigned32, 10, &parsed) == NpInvalidArgument && unsigned32 == 0 && parsed == 99 && errno == 71,
            "a truncated unsigned 32-bit number is refused without touching outputs or errno");
        std::uint64_t unsigned64 = 0;
        parsed = 99;
        errno = 71;
        Require(sceNpStrToUInt64(source, &unsigned64, 10, &parsed) == NpInvalidArgument && unsigned64 == 0 && parsed == 99 && errno == 71,
            "a truncated unsigned 64-bit number is refused without touching outputs or errno");
    };
    GuardedPage truncated;
    std::memcpy(truncated.End() - 2, "42", 2);
    rejected(truncated.End() - 2);
}

void TestRingBufMemoryReadOnlyBoundary() {
    RingBufferAllocator tracker;
    NpAllocatorEx allocator {{RingBufferAllocate, RingBufferReallocate, RingBufferRelease, &tracker}, 0x1234};
    GuardedPage pages(2);
    auto* const memory = reinterpret_cast<NpRingBufMemory*>(pages.End() - pages.PageSize() - 32);
    _ZN3sce2np13RingBufMemoryC1EP16SceNpAllocatorEx(memory, &allocator);
    const NpRingBufMemory before = *memory;
    pages.ReadOnlyTail();
    errno = 71;
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np13RingBufMemory4InitEm(memory, 4); }) && tracker.allocations == 0 && tracker.releases == 0
            && errno == 71 && std::memcmp(memory, &before, sizeof(before)) == 0,
        "a memory ring buffer crossing into a read-only page faults on init without allocating");
    errno = 71;
    Require(FaultsOnGuestMemory([&] { _ZN3sce2np13RingBufMemory6ExpandEm(memory, 4); }) && tracker.allocations == 0 && tracker.releases == 0
            && errno == 71 && std::memcmp(memory, &before, sizeof(before)) == 0,
        "a memory ring buffer crossing into a read-only page faults on expand without reallocating");
}

template <class Call>
bool FaultsLikeTheConsole(Call call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

void RequireAtomicFaults(std::int32_t* counter, const char* what) {
    Require(FaultsLikeTheConsole([&] { sceNpAtomicInc32(counter); }), what);
    Require(FaultsLikeTheConsole([&] { sceNpAtomicDec32(counter); }), what);
    Require(FaultsLikeTheConsole([&] { sceNpAtomicCas32(counter, 0, 1); }), what);
    Require(FaultsLikeTheConsole([&] { sceNpAtomicCas32(counter, 7, 1); }), what);
}

void TestAtomicGuestPointers() {
    RequireAtomicFaults(nullptr, "a null counter faults like the console");
    RequireAtomicFaults(reinterpret_cast<std::int32_t*>(std::uintptr_t{0x10}), "an unmapped counter faults like the console");

    GuardedPage noAccess;
    RequireAtomicFaults(reinterpret_cast<std::int32_t*>(noAccess.End()), "a counter on a no-access page faults like the console");

    GuardedPage readOnly;
    readOnly.ReadOnly();
    auto* locked = reinterpret_cast<std::int32_t*>(readOnly.End() - sizeof(std::int32_t));
    RequireAtomicFaults(locked, "a counter on a read-only page faults like the console, also for a compare-and-swap that would not store");
    Require(*locked == 0, "a read-only counter is left unchanged");

    std::int32_t value = 5;
    Require(sceNpAtomicInc32(&value) == 5 && value == 6, "a writable counter is still incremented");
}

template <typename Call>
bool FaultsIn(const char* function, Call call) {
    errno = 71;
    try {
        call();
    } catch (const GuestFaultError& error) {
        const std::size_t length = std::strlen(function);
        return errno == 71 && std::strncmp(error.what(), function, length) == 0 && error.what()[length] == ' ';
    } catch (const std::runtime_error&) {
        return false;
    }
    return false;
}

struct ObjectMember {
    const char* function;
    void (*call)(void* self);
};

constexpr ObjectMember ObjectMembers[] {
    {"_ZN3sce2np9SemaphoreD1Ev", [](void* self) { _ZN3sce2np9SemaphoreD1Ev(static_cast<NpSemaphoreObject*>(self)); }},
    {"_ZN3sce2np9Semaphore6CreateEiiPKc", [](void* self) { _ZN3sce2np9Semaphore6CreateEiiPKc(static_cast<NpSemaphoreObject*>(self), 0, 1, "NpFault"); }},
    {"_ZN3sce2np9Semaphore4OpenEPKc", [](void* self) { _ZN3sce2np9Semaphore4OpenEPKc(static_cast<NpSemaphoreObject*>(self), "NpFault"); }},
    {"_ZN3sce2np5Mutex4dtorEv", [](void* self) { _ZN3sce2np5Mutex4dtorEv(static_cast<NpMutexObject*>(self)); }},
    {"_ZN3sce2np5MutexD0Ev", [](void* self) { _ZN3sce2np5MutexD0Ev(static_cast<NpMutexObject*>(self)); }},
    {"_ZN3sce2np5Mutex4InitEPKcj", [](void* self) { _ZN3sce2np5Mutex4InitEPKcj(static_cast<NpMutexObject*>(self), "NpFault", 0); }},
    {"_ZN3sce2np5Mutex7DestroyEv", [](void* self) { _ZN3sce2np5Mutex7DestroyEv(static_cast<NpMutexObject*>(self)); }},
    {"_ZN3sce2np4Cond4dtorEv", [](void* self) { _ZN3sce2np4Cond4dtorEv(static_cast<NpCondObject*>(self)); }},
    {"_ZN3sce2np4CondD0Ev", [](void* self) { _ZN3sce2np4CondD0Ev(static_cast<NpCondObject*>(self)); }},
    {"_ZN3sce2np4Cond4InitEPKcPNS0_5MutexE", [](void* self) { _ZN3sce2np4Cond4InitEPKcPNS0_5MutexE(static_cast<NpCondObject*>(self), "NpFault", nullptr); }},
    {"_ZN3sce2np4Cond7DestroyEv", [](void* self) { _ZN3sce2np4Cond7DestroyEv(static_cast<NpCondObject*>(self)); }},
    {"_ZN3sce2np4Cond4WaitEj", [](void* self) { _ZN3sce2np4Cond4WaitEj(static_cast<NpCondObject*>(self), 1000); }},
    {"_ZN3sce2np9EventFlag4dtorEv", [](void* self) { _ZN3sce2np9EventFlag4dtorEv(static_cast<NpEventFlagObject*>(self)); }},
    {"_ZN3sce2np9EventFlagD0Ev", [](void* self) { _ZN3sce2np9EventFlagD0Ev(static_cast<NpEventFlagObject*>(self)); }},
    {"_ZN3sce2np9EventFlag6CreateEPKcj", [](void* self) { _ZN3sce2np9EventFlag6CreateEPKcj(static_cast<NpEventFlagObject*>(self), "NpFault", 0); }},
    {"_ZN3sce2np9EventFlag4OpenEPKc", [](void* self) { _ZN3sce2np9EventFlag4OpenEPKc(static_cast<NpEventFlagObject*>(self), "NpFault"); }},
    {"_ZN3sce2np9EventFlag7DestroyEv", [](void* self) { _ZN3sce2np9EventFlag7DestroyEv(static_cast<NpEventFlagObject*>(self)); }},
};

void TestObjectGuestPointers() {
    constexpr std::size_t stateOffset = 2 * sizeof(std::uintptr_t);
    static_assert(offsetof(NpSemaphoreObject, state) == stateOffset && offsetof(NpMutexObject, isInit) == stateOffset
        && offsetof(NpCondObject, mutex) == stateOffset && offsetof(NpEventFlagObject, state) == stateOffset);
    GuardedPage page;
    auto* const object = reinterpret_cast<std::uintptr_t*>(page.End() - stateOffset);
    for (const auto& member : ObjectMembers) {
        object[0] = 0x5A5A;
        object[1] = 0;
        Require(FaultsIn(member.function, [&] { member.call(object); }) && object[0] == 0x5A5A && object[1] == 0,
            (std::string(member.function) + " faults on an unreadable state and leaves the object unchanged").c_str());
    }

    NpRefObject counted {reinterpret_cast<const void* const*>(page.End() - sizeof(void*)), 1};
    Require(FaultsIn("_ZN3sce2np9RefObject7ReleaseEv", [&] { _ZN3sce2np9RefObject7ReleaseEv(&counted); }),
        "releasing the last reference faults on an unreadable deleting destructor entry");
}

NpCalloutContext* PlaceCalloutContext(void* address) {
    auto* context = static_cast<NpCalloutContext*>(address);
    Require(sceNpMutexInit(&context->mutex, "np-fault", 1) == 0 && sceNpCondInit(&context->cond, "np-fault", 0) == 0,
        "a callout context without a thread is prepared");
    context->initialized = 1;
    return context;
}

template <typename Call>
bool FaultsAndUnlocks(NpCalloutContext* context, const char* function, Call call) {
    return sceNpMutexLock(&context->mutex) == 0 && FaultsIn(function, call) && sceNpMutexUnlock(&context->mutex) == 0
        && sceNpMutexUnlock(&context->mutex) == KernelNotPermitted;
}

void TestCalloutQueueGuestPointers() {
    constexpr const char* start = "sceNpCalloutStartOnCtx64";
    constexpr const char* stop = "sceNpCalloutStopOnCtx";
    NpCallout queued {nullptr, RecordUnexpected, UINT64_MAX, nullptr, 0};
    NpCallout added {};

    GuardedPage guarded;
    auto* unreadable = PlaceCalloutContext(guarded.End() - offsetof(NpCalloutContext, pending));
    Require(FaultsAndUnlocks(unreadable, start, [&] { sceNpCalloutStartOnCtx64(unreadable, &added, 0, RecordUnexpected, nullptr); }),
        "starting a callout faults on an unreadable queue head and unlocks the context once");
    Require(FaultsAndUnlocks(unreadable, stop, [&] { sceNpCalloutStopOnCtx(unreadable, &added, nullptr); }),
        "stopping a callout faults on an unreadable queue head and unlocks the context once");

    NpCalloutContext context {};
    PlaceCalloutContext(&context);
    auto* const badCallout = reinterpret_cast<NpCallout*>(guarded.End());
    Require(FaultsAndUnlocks(&context, start, [&] { sceNpCalloutStartOnCtx64(&context, badCallout, 0, RecordUnexpected, nullptr); })
            && context.pending == nullptr, "starting an unwritable callout faults and queues nothing");
    context.pending = badCallout;
    Require(FaultsAndUnlocks(&context, stop, [&] { sceNpCalloutStopOnCtx(&context, badCallout, nullptr); })
            && context.pending == badCallout, "stopping an unreadable queued callout faults and leaves the queue unchanged");
    queued.next = badCallout;
    context.pending = &queued;
    Require(FaultsAndUnlocks(&context, start, [&] { sceNpCalloutStartOnCtx64(&context, &added, 0, RecordUnexpected, nullptr); })
            && context.pending == &queued && added.handler == nullptr,
        "starting a callout faults on an unreadable entry behind its place in the queue");
    queued.next = nullptr;

    GuardedPage pages(2);
    auto* readOnly = PlaceCalloutContext(pages.End() - pages.PageSize() - offsetof(NpCalloutContext, pending));
    readOnly->pending = &queued;
    pages.ReadOnlyTail();
    Require(FaultsAndUnlocks(readOnly, start, [&] { sceNpCalloutStartOnCtx64(readOnly, &added, 0, RecordUnexpected, nullptr); })
            && readOnly->pending == &queued, "starting a callout faults on a read-only queue head");
    Require(FaultsAndUnlocks(readOnly, stop, [&] { sceNpCalloutStopOnCtx(readOnly, &queued, nullptr); })
            && readOnly->pending == &queued, "stopping a callout faults on a read-only queue head");
}

struct CalloutPages {
    GuardedPage pages {2};
    NpCalloutContext* context = reinterpret_cast<NpCalloutContext*>(pages.End() - pages.PageSize() - offsetof(NpCalloutContext, initialized));
    std::atomic<bool> started {false};
    std::atomic<bool> faulted {false};
    std::atomic<bool> finished {false};
};

template <typename Condition>
bool WaitUntil(Condition condition) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) return false;
        std::this_thread::yield();
    }
    return true;
}

GuardedPage* g_initializedPages = nullptr;

void ProtectBeforeInitialized(Pthread) {
    g_initializedPages->ReadOnlyTail();
}

void TestCalloutInitGuestPointers() {
    constexpr const char* init = "sceNpCalloutInitCtx";
    for (const std::size_t offset : {offsetof(NpCalloutContext, initialized), offsetof(NpCalloutContext, pending)}) {
        GuardedPage pages(2);
        auto* context = reinterpret_cast<NpCalloutContext*>(pages.End() - pages.PageSize() - offset);
        pages.ReadOnlyTail();
        Require(FaultsIn(init, [&] { sceNpCalloutInitCtx(context, "np-fault", 0x4000, 0, 0); }) && context->mutex == nullptr
                && context->thread == nullptr, "initialising a context with a read-only queue faults before anything is created");
    }

    GuardedPage split(2);
    constexpr std::size_t stoppingOffset = offsetof(NpCalloutContext, stopping);
    char* const tail = split.End() - split.PageSize();
    std::array<char, sizeof(NpCalloutContext) - stoppingOffset> untouched;
    untouched.fill(0x5A);
    std::memcpy(tail, untouched.data(), untouched.size());
    split.NoAccessHead();
    Require(FaultsIn(init, [&] { sceNpCalloutInitCtx(reinterpret_cast<NpCalloutContext*>(tail - stoppingOffset), "np-fault", 0x4000, 0, 0); })
            && std::memcmp(tail, untouched.data(), untouched.size()) == 0,
        "initialising a context with an unreadable state faults before the queue is cleared");

    CalloutPages late;
    Require(sceNpCreateThread(&late.context->thread, ReturnArgument, nullptr, 0, 0x10000, 0, "np-fault") == 0
            && sceNpJoinThread(late.context->thread, nullptr) == 0, "a joined thread is left in the context");
    g_initializedPages = &late.pages;
    APS5_Test_SetFinalThreadReleaseHook(late.context->thread, ProtectBeforeInitialized);
    Require(FaultsIn(init, [&] { sceNpCalloutInitCtx(late.context, "np-fault", 0x4000, 0, 0); }) && late.context->initialized == 0,
        "initialising a context faults when its state is read-only after the thread is created");
    late.pages.WritableTail();
    late.context->initialized = 1;
    sceNpCalloutTermCtx(late.context);
    Require(late.context->initialized == 0, "the thread of the faulted context ends");
}

void APS5_VABI ProtectWhileTerminating(void* arg) {
    auto* fixture = static_cast<CalloutPages*>(arg);
    fixture->started = true;
    if (WaitUntil([&] { return std::atomic_ref<int>(fixture->context->stopping).load() != 0; })) fixture->pages.ReadOnlyTail();
}

void* APS5_VABI TerminateAsCalloutThread(void* arg) {
    auto* fixture = static_cast<CalloutPages*>(arg);
    Require(sceNpThreadGetId(&fixture->context->thread) == 0, "the context belongs to the calling thread");
    fixture->pages.ReadOnlyTail();
    fixture->faulted = FaultsIn("sceNpCalloutTermCtx", [&] { sceNpCalloutTermCtx(fixture->context); });
    fixture->finished = true;
    return nullptr;
}

void TestCalloutTermGuestPointers() {
    constexpr const char* term = "sceNpCalloutTermCtx";
    CalloutPages running;
    PlaceCalloutContext(running.context);
    running.pages.ReadOnlyTail();
    Require(FaultsAndUnlocks(running.context, term, [&] { sceNpCalloutTermCtx(running.context); }) && running.context->stopping == 0,
        "terminating a context faults on a read-only stop flag and unlocks the context once");

    CalloutPages joined;
    NpCallout callout {};
    Require(sceNpCalloutInitCtx(joined.context, "np-fault", 0x4000, 0, 0) == 0
            && sceNpCalloutStartOnCtx64(joined.context, &callout, 0, ProtectWhileTerminating, &joined) == 0
            && WaitUntil([&] { return joined.started.load(); }), "a running callout waits for the termination");
    Require(FaultsIn(term, [&] { sceNpCalloutTermCtx(joined.context); }) && joined.context->stopping == 1 && joined.context->initialized == 1,
        "terminating a context faults when its state is read-only after the thread has ended");

    CalloutPages own;
    PlaceCalloutContext(own.context);
    Pthread thread {};
    Require(sceNpCreateThread(&thread, TerminateAsCalloutThread, &own, 0, 0x10000, 0, "np-fault") == 0, "a thread terminates its own context");
    Require(WaitUntil([&] { return own.finished.load(); }) && own.faulted && own.context->initialized == 1,
        "terminating a context from its own thread faults on a read-only state");
}

void TestUtilGuestPointers() {
    constexpr int NullArgument = static_cast<int>(0x80550003);
    const auto* unmapped = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    std::array<std::uint8_t, 0x24> npId {};
    std::memcpy(npId.data(), "Alice_01", 8);
    npId[0x1C] = 1;
    errno = 71;
    Require(sceNpCmpNpId(unmapped, npId.data()) == NullArgument && sceNpCmpNpId(npId.data(), unmapped) == NullArgument && errno == 71,
        "an unmapped NpId is refused and keeps errno");

    NpCommunicationId parts {};
    std::memset(&parts, 0x55, sizeof(parts));
    GuardedPage page;
    char* const unterminated = page.End() - 12;
    std::memcpy(unterminated, "WXYZ54321_07", 12);
    Require(sceNpUtilParseTitleId(&parts, unmapped) == NpUtilInvalid && sceNpUtilParseTitleId(&parts, unterminated) == NpUtilInvalid &&
                parts.data[0] == 0x55 && errno == 71,
        "an unmapped or unterminated title id is refused and leaves the parts");
    Require(sceNpUtilParseTitleId(&parts, "WXYZ54321_07777777") == NpUtilParseOutOfRange, "a long title id is out of range");

    char url[16];
    std::memset(url, 'x', sizeof(url));
    std::size_t length = 7;
    Require(sceNpUtilHttpUrlEncode(url, sizeof(url), unmapped, 4, &length) == NpUtilInvalid && url[0] == 'x' && length == 7,
        "encoding an unmapped source is refused and writes nothing");
    Require(sceNpUtilHttpUrlEncode(const_cast<char*>(unmapped), sizeof(url), "ab", 2, &length) == NpUtilInvalid && length == 7,
        "encoding into an unmapped buffer is refused");
    Require(sceNpUtilHttpUrlEncode(url, sizeof(url), "ab", 2, reinterpret_cast<std::size_t*>(0x10)) == NpUtilInvalid && Equals(url, "ab"),
        "an unmapped length is refused after the text is written");
    std::memset(url, 'x', sizeof(url));
    Require(sceNpUtilHttpUrlEncode(url, 4, "a b@", 4, &length) == NpUtilBufferTooSmall && std::memcmp(url, "a+bx", 4) == 0 && length == 7,
        "a buffer that runs out keeps the pieces that fitted");
    std::memcpy(page.End() - 2, "ab", 2);
    Require(sceNpUtilHttpUrlEncode(url, sizeof(url), page.End() - 2, 3, &length) == NpUtilInvalid && length == 7,
        "a source that runs into unmapped memory is refused");
    const std::string longText(70000, 'a');
    std::string encoded(longText.size() + 1, 'x');
    Require(sceNpUtilHttpUrlEncode(encoded.data(), encoded.size(), longText.data(), longText.size(), &length) == 0 && length == longText.size() + 1 &&
                encoded.compare(0, longText.size(), longText) == 0 && encoded.back() == '\0',
        "a source larger than one chunk is encoded whole");
    Require(sceNpUtilHttpUrlEncode(nullptr, 0, page.End() - 2, SIZE_MAX, &length) == NpUtilInvalid,
        "an oversized source length is refused without allocating it");
    std::uint32_t encodeSize = 71;
    errno = 71;
    Require(sceNpJwsHs256GetEncodeSize(4, &encodeSize) == 0 && encodeSize == 0x66 && errno == 71, "a writable encode size is stored and keeps errno");
    Require(sceNpJwsHs256GetEncodeSize(4, reinterpret_cast<std::uint32_t*>(0x10)) == NpUtilInvalid && errno == 71,
        "an unmapped encode size is refused and keeps errno");
    GuardedPage readOnly;
    readOnly.ReadOnly();
    Require(sceNpJwsHs256GetEncodeSize(4, reinterpret_cast<std::uint32_t*>(readOnly.End() - sizeof(std::uint32_t))) == NpUtilInvalid && errno == 71,
        "a read-only encode size is refused and keeps errno");

    alignas(std::size_t) char overlapPrefix[32]{};
    Require(sceNpUtilJsonUnescape(overlapPrefix, sizeof(overlapPrefix), "0123456789", 10,
                reinterpret_cast<std::size_t*>(overlapPrefix)) == 0,
        "overlapping length at output start succeeds");
    std::size_t observedPrefixLen = 0;
    std::memcpy(&observedPrefixLen, overlapPrefix, sizeof(observedPrefixLen));
    Require(observedPrefixLen == 11 && overlapPrefix[8] == '8' && overlapPrefix[9] == '9' && overlapPrefix[10] == '\0',
        "overlapping length at output start preserves byte then length then terminator order");

    const std::string longPlain(264, 'a');
    alignas(std::size_t) char overlapTail[280]{};
    std::memset(overlapTail, 0x5A, sizeof(overlapTail));
    Require(sceNpUtilJsonUnescape(overlapTail, sizeof(overlapTail), longPlain.data(), longPlain.size(),
                reinterpret_cast<std::size_t*>(overlapTail + 264)) == 0,
        "overlapping length at terminator boundary succeeds");
    Require(std::memcmp(overlapTail, longPlain.data(), 264) == 0 && overlapTail[264] == '\0' &&
                static_cast<unsigned char>(overlapTail[265]) == 0x01,
        "terminator overwrites low byte of overlapping reported length after length publication");

    char* const termGuardDst = page.End() - 3;
    std::memset(termGuardDst, 'X', 3);
    length = 0;
    Require(sceNpUtilJsonUnescape(termGuardDst, 8, "abc", 3, &length) == NpUtilInvalid &&
                std::memcmp(termGuardDst, "abc", 3) == 0 && length == 4,
        "protected terminator still publishes decoded bytes and reported length");

    char lenGuardBuf[8]{};
    std::memset(lenGuardBuf, 0x5A, sizeof(lenGuardBuf));
    Require(sceNpUtilJsonUnescape(lenGuardBuf, sizeof(lenGuardBuf), "abc", 3,
                reinterpret_cast<std::size_t*>(page.End())) == NpUtilInvalid &&
                std::memcmp(lenGuardBuf, "abc", 3) == 0 && static_cast<unsigned char>(lenGuardBuf[3]) == 0x5A,
        "protected length publishes decoded bytes without writing terminator");

    char* const bodyGuardDst = page.End() - 2;
    std::memset(bodyGuardDst, 'X', 2);
    length = 99;
    Require(sceNpUtilJsonUnescape(bodyGuardDst, 10, "abcd", 4, &length) == NpUtilInvalid &&
                std::memcmp(bodyGuardDst, "ab", 2) == 0 && length == 99,
        "protected body boundary publishes writable prefix without updating length");

    char* const smallGuardDst = page.End() - 3;
    std::memset(smallGuardDst, 'X', 3);
    length = 99;
    Require(sceNpUtilJsonUnescape(smallGuardDst, 3, "abc", 3, &length) == NpUtilBufferTooSmall &&
                std::memcmp(smallGuardDst, "abc", 3) == 0 && length == 99,
        "exact non-terminated capacity near guard page reports buffer too small and leaves length untouched");
}

void TestGuestHexPointers() {
    auto* unmapped = reinterpret_cast<char*>(std::uintptr_t{0x10});
    std::uint8_t bytes[2] = {0xFF, 0xFF};
    errno = 71;
    Require(sceNpStrParseHex(unmapped, bytes, 2) == NpInvalidArgument && bytes[0] == 0xFF && errno == 71,
        "parsing unreadable hex is refused");
    Require(sceNpStrnParseHex(unmapped, 4, bytes, 2) == NpInvalidArgument && bytes[0] == 0xFF && errno == 71,
        "parsing unreadable counted hex is refused");
    Require(sceNpStrParseHex("0AFE", unmapped, 2) == NpInvalidArgument && errno == 71, "parsing into an unmapped buffer is refused");
    Require(sceNpStrnParseHex("0AFE", 4, unmapped, 2) == NpInvalidArgument && errno == 71,
        "parsing counted hex into an unmapped buffer is refused");
    Require(sceNpStrnParseHex(unmapped, 3, bytes, 2) == NpInvalidArgument && sceNpStrnParseHex(unmapped, 6, bytes, 2) == NpBufferTooSmall,
        "counted hex lengths are checked before the text is read");
    const std::size_t huge = std::numeric_limits<std::size_t>::max() - 1;
    Require(sceNpStrnParseHex(unmapped, huge, bytes, huge) == NpInvalidArgument && errno == 71,
        "a large counted length over unreadable hex is refused before it is allocated");

    GuardedPage text;
    char* hex = text.End() - 5;
    std::memcpy(hex, "0aFE", 5);
    Require(sceNpStrParseHex(hex, bytes, 2) == 0 && bytes[0] == 0x0A && bytes[1] == 0xFE && errno == 71,
        "hex that ends right before an unreadable page is read");
    std::memcpy(text.End() - 4, "0aFE", 4);
    Require(sceNpStrParseHex(text.End() - 4, bytes, 2) == NpInvalidArgument && errno == 71,
        "hex that runs into an unreadable page is refused");

    GuardedPage output;
    auto* readOnly = reinterpret_cast<std::uint8_t*>(output.End() - 2);
    readOnly[0] = 0x11;
    readOnly[1] = 0x22;
    output.ReadOnly();
    Require(sceNpStrnParseHex("0AFE", 4, readOnly, 2) == NpInvalidArgument && readOnly[0] == 0x11 && readOnly[1] == 0x22 && errno == 71,
        "parsing into a read-only buffer is refused");
    Require(sceNpStrnParseHex("", 0, readOnly, 0) == 0 && errno == 71, "empty hex writes nothing");
}

void TestHexAndCopies() {
    const std::uint8_t data[] = {0x0A, 0xFE};
    char text[8] = {};
    Require(sceNpStrBuildHex(text, 5, data, 2, false) == 0 && Equals(text, "0afe"), "bytes are written as lowercase hex");
    Require(sceNpStrBuildHex(text, 5, data, 2, true) == 0 && Equals(text, "0AFE"), "bytes are written as uppercase hex");
    Require(sceNpStrBuildHex(text, 4, data, 2, false) == NpBufferTooSmall, "hex output needs room for the terminator");
    Require(sceNpStrBuildHex(reinterpret_cast<char*>(0x10), 5, data, 2, false) == NpInvalidArgument, "an unwritable hex output is refused");
    Require(sceNpStrBuildHex(text, 5, reinterpret_cast<const void*>(0x10), 2, false) == NpInvalidArgument, "unreadable hex input is refused");
    std::array<std::uint8_t, 300> longData{};
    for (std::size_t i = 0; i < longData.size(); ++i) longData[i] = static_cast<std::uint8_t>(i * 7);
    std::array<char, 602> longText{};
    longText.fill('!');
    Require(sceNpStrBuildHex(longText.data(), 601, longData.data(), longData.size(), true) == 0 && longText[600] == '\0' && longText[601] == '!',
        "a long hex output is terminated after the last byte");
    for (std::size_t i = 0; i < longData.size(); ++i) {
        char pair[3] = {};
        std::snprintf(pair, sizeof(pair), "%02X", longData[i]);
        Require(longText[i * 2] == pair[0] && longText[i * 2 + 1] == pair[1], "every byte of a long input is written as hex");
    }
    std::uint8_t bytes[4] = {};
    Require(sceNpStrParseHex("0aFE", bytes, 2) == 0 && bytes[0] == 0x0A && bytes[1] == 0xFE, "hex is read in either case");
    Require(sceNpStrParseHex("0AF", bytes, 2) == NpInvalidArgument, "odd hex is refused");
    Require(sceNpStrParseHex("0AFE", bytes, 1) == NpBufferTooSmall, "hex parsing checks the output size");
    Require(sceNpStrParseHex("0AG1", bytes, 2) == NpInvalidArgument, "non-hex characters are refused");
    bytes[1] = 0xFF;
    Require(sceNpStrParseHex("0A5G", bytes, 2) == NpInvalidArgument && bytes[0] == 0x0A && bytes[1] == 0x50,
        "a valid high digit is stored before the low digit is refused");
    bytes[1] = 0xFF;
    Require(sceNpStrnParseHex("0AG5", 4, bytes, 2) == NpInvalidArgument && bytes[1] == 0xFF, "a refused high digit stores nothing");
    Require(sceNpStrnParseHex("DEADBEEF1234", 8, bytes, 4) == 0 && bytes[0] == 0xDE && bytes[3] == 0xEF, "a hex prefix is read");
    TestGuestHexPointers();

    char copy[8] = {};
    Require(sceNpStrcpyToBuf(copy, 6, "Hello") == 0 && Equals(copy, "Hello"), "a string that fits is copied");
    Require(sceNpStrcpyToBuf(copy, 5, "Hello") == NpBufferTooSmall, "a string without room for its terminator is refused");
    copy[0] = 'x';
    errno = 71;
    Require(sceNpStrcpyToBuf(copy, 6, nullptr) == NpUtilInvalid && copy[0] == 'x' && errno == 71, "a null source is refused");
    copy[0] = 'x';
    Require(sceNpStrncpyToBuf(copy, 0, nullptr, 0) == NpBufferTooSmall && copy[0] == 'x' && errno == 71,
        "a null source with a zero limit still needs room for the terminator");
    Require(sceNpStrncpyToBuf(copy, 1, nullptr, 0) == 0 && copy[0] == '\0' && errno == 71,
        "a null source with a zero limit copies an empty string into a one-byte buffer");
    copy[0] = 'x';
    Require(sceNpStrncpyToBuf(copy, 8, nullptr, 4) == NpUtilInvalid && copy[0] == 'x' && errno == 71,
        "a null source with a non-zero limit is refused");
    copy[0] = 'x';
    Require(RaisesGuestFault([&] { sceNpStrncpyToBuf(copy, 2, nullptr, 0); })
            && RaisesGuestFault([&] { sceNpStrncpyToBuf(copy, 8, nullptr, 0); }) && copy[0] == 'x' && errno == 71,
        "a null source with a zero limit and room for more than an empty string faults");
    Require(sceNpStrncpyToBuf(copy, 6, "Hello World", 5) == 0 && Equals(copy, "Hello"), "the length limit sizes the copy");
    Require(sceNpStrncpyToBuf(copy, 5, "Hello World", 5) == NpBufferTooSmall, "the limited string still needs a terminator");
    const char unterminated[] = {'A', 'B', 'C', 'D', 'E', 'F', '\0'};
    Require(sceNpStrncpyToBuf(copy, 8, unterminated, 4) == 0 && Equals(copy, "ABCD"),
        "a source without a terminator within the limit is cut at the limit");
    const char* const unmappedSource = reinterpret_cast<const char*>(0x10);
    copy[0] = 'x';
    Require(sceNpStrcpyToBuf(copy, 6, unmappedSource) == NpUtilInvalid && sceNpStrncpyToBuf(copy, 6, unmappedSource, 4) == NpUtilInvalid && copy[0] == 'x',
        "an unreadable source is refused");
    Require(sceNpStrcpyToBuf(reinterpret_cast<char*>(0x10), 6, "Hello") == NpInvalidArgument
            && sceNpStrncpyToBuf(reinterpret_cast<char*>(0x10), 6, "Hello World", 5) == NpInvalidArgument,
        "an unwritable destination is refused");
    Require(sceNpStrncpyToBuf(copy, 4, unterminated, 8) == NpBufferTooSmall && sceNpStrncpyToBuf(copy, 8, "Hi", 8) == 0 && Equals(copy, "Hi"),
        "the length limit and the buffer size bound the source read");
    Require(sceNpStrncpyToBuf(copy, 4, "ABCD", 8) == NpBufferTooSmall && sceNpStrncpyToBuf(copy, 4, "ABC", 8) == 0 && Equals(copy, "ABC"),
        "with a limit above the buffer size, a source of exactly the buffer size is refused and one byte shorter fits");
    std::vector<char> large(70000, 'x');
    Require(sceNpStrcpyToBuf(large.data(), large.size(), "Hi") == 0 && Equals(large.data(), "Hi")
            && std::all_of(large.begin() + 2, large.end(), [](char byte) { return byte == '\0'; }),
        "a buffer larger than one write chunk is padded with zeros to its end");
    const std::size_t hugeSize = std::size_t{1} << 40;
    Require(sceNpStrncpyToBuf(reinterpret_cast<char*>(0x10), hugeSize, "Hi", 8) == NpInvalidArgument,
        "an unwritable destination with a huge size is refused without sizing a buffer from it");
}

}

void TestMemoryStreams() {
    using Read = int(APS5_VABI*)(NpMemoryStreamReader*, void*, void*, std::size_t, std::size_t*);
    using Write = int(APS5_VABI*)(NpMemoryStreamWriter*, void*, const void*, std::size_t, std::size_t*);
    using Destroy = void(APS5_VABI*)(void*);

    const char text[] = "abcdefgh";
    NpMemoryStreamReader reader;
    std::memset(&reader, 0x77, sizeof(reader));
    _ZN3sce2np18MemoryStreamReaderC1EPKvm(&reader, text, 8);
    Require(reader.data == text && reader.size == 8 && reader.position == 0, "a reader starts at the beginning of its buffer");
    std::array<char, 8> out {};
    std::size_t count = 99;
    Require(reinterpret_cast<Read>(const_cast<void*>(reader.vtable[2]))(&reader, nullptr, out.data(), 5, &count) == 0 && count == 5 &&
                std::memcmp(out.data(), "abcde", 5) == 0 && reader.position == 5,
        "a read through the vtable copies the requested bytes");
    out.fill(0);
    Require(_ZN3sce2np18MemoryStreamReader4ReadEPNS0_6HandleEPvmPm(&reader, nullptr, out.data(), 8, &count) == 0 && count == 3 &&
                std::memcmp(out.data(), "fgh", 3) == 0 && out[3] == 0 && reader.position == 8,
        "a read past the end is cut to what remains");
    count = 99;
    Require(_ZN3sce2np18MemoryStreamReader4ReadEPNS0_6HandleEPvmPm(&reader, nullptr, out.data(), 8, &count) == 0 && count == 0,
        "an exhausted reader reports 0 bytes");
    reader.position = 12;
    Require(_ZN3sce2np18MemoryStreamReader4ReadEPNS0_6HandleEPvmPm(&reader, nullptr, out.data(), 8, &count) == 0 && count == 0 &&
                reader.position == 12,
        "a position beyond the size reads nothing");

    std::array<char, 6> buffer {};
    NpMemoryStreamWriter writer;
    _ZN3sce2np18MemoryStreamWriterC2EPvm(&writer, buffer.data(), 6);
    Require(reinterpret_cast<Write>(const_cast<void*>(writer.vtable[2]))(&writer, nullptr, "abcd", 4, &count) == 0 && count == 4 && writer.position == 4,
        "a write through the vtable stores the bytes");
    count = 99;
    Require(_ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, "xyz", 3, &count) == NpStreamBufferTooSmall &&
                count == 99 && writer.position == 4,
        "a write that does not fit is refused whole");
    Require(_ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, "xy", 2, nullptr) == 0 && writer.position == 6 &&
                std::memcmp(buffer.data(), "abcdxy", 6) == 0,
        "a write may fill the buffer exactly without a count pointer");
    _ZN3sce2np18MemoryStreamWriterC1EPvm(&writer, buffer.data(), 0);
    writer.position = 3;
    Require(_ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, "a", 1, &count) == NpStreamBufferTooSmall &&
                _ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, "", 0, &count) == 0 && writer.position == 3,
        "a writer of size 0 has no room whatever its position");
    _ZN3sce2np18MemoryStreamWriterC1EPvm(&writer, nullptr, 2);
    Require(_ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, "abcdef", 6, &count) == 0 && count == 6 &&
                _ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, "ab", 2, &count) == 0 && writer.position == 8,
        "a writer without a buffer only counts");

    reinterpret_cast<Destroy>(const_cast<void*>(reader.vtable[0]))(&reader);
    _ZN3sce2np18MemoryStreamReaderD2Ev(&reader);
    Require(reader.data == text && reader.size == 8 && reader.position == 12, "the reader destructors leave the object untouched");
    reinterpret_cast<Destroy>(const_cast<void*>(writer.vtable[0]))(&writer);
    _ZN3sce2np18MemoryStreamWriterD2Ev(&writer);
    Require(writer.data == nullptr && writer.size == 2 && writer.position == 8, "the writer destructors leave the object untouched");
}

struct ChunkReader {
    NpStreamReader base;
    const std::uint8_t* data;
    std::size_t size;
    std::size_t position;
    std::size_t chunk;
    int failAt;
    int calls;
};

int APS5_VABI ChunkRead(NpStreamReader* self, void*, void* out, std::size_t size, std::size_t* read) {
    auto* reader = reinterpret_cast<ChunkReader*>(self);
    if (++reader->calls == reader->failAt) {
        *read = 0;
        return -1;
    }
    const std::size_t count = std::min({size, reader->chunk, reader->size - reader->position});
    std::memcpy(out, reader->data + reader->position, count);
    reader->position += count;
    *read = count;
    return 0;
}

struct CollectWriter {
    NpStreamWriter base;
    std::array<std::uint8_t, 1024> data;
    std::size_t size;
    std::size_t chunk;
};

int APS5_VABI CollectWrite(NpStreamWriter* self, void*, const void* data, std::size_t size, std::size_t* written) {
    auto* writer = reinterpret_cast<CollectWriter*>(self);
    const std::size_t count = std::min(size, writer->chunk);
    std::memcpy(writer->data.data() + writer->size, data, count);
    writer->size += count;
    *written = count;
    return 0;
}

struct SumContext {
    NpStreamCtx base;
    std::size_t bytes;
    std::uint32_t sum;
    int result;
};

int APS5_VABI SumNotify(NpStreamCtx* self, const void* data, std::size_t size) {
    auto* context = reinterpret_cast<SumContext*>(self);
    for (std::size_t i = 0; i < size; ++i) context->sum += static_cast<const std::uint8_t*>(data)[i];
    context->bytes += size;
    return context->result;
}

struct OverReader {
    NpStreamReader base;
    std::size_t extra;
    int calls;
};

int APS5_VABI OverRead(NpStreamReader* self, void*, void*, std::size_t size, std::size_t* read) {
    auto* reader = reinterpret_cast<OverReader*>(self);
    *read = reader->calls++ == 0 ? size + reader->extra : 0;
    return 0;
}

struct OverWriter {
    NpStreamWriter base;
    std::size_t extra;
};

int APS5_VABI OverWrite(NpStreamWriter* self, void*, const void*, std::size_t size, std::size_t* written) {
    *written = size + reinterpret_cast<OverWriter*>(self)->extra;
    return 0;
}

const void* const OverReaderVtable[] = {nullptr, nullptr, reinterpret_cast<const void*>(&OverRead)};
const void* const OverWriterVtable[] = {nullptr, nullptr, reinterpret_cast<const void*>(&OverWrite)};
const void* const ChunkReaderVtable[] = {nullptr, nullptr, reinterpret_cast<const void*>(&ChunkRead)};
const void* const CollectWriterVtable[] = {nullptr, nullptr, reinterpret_cast<const void*>(&CollectWrite)};
const void* const SumContextVtable[] = {nullptr, nullptr, reinterpret_cast<const void*>(&SumNotify)};

void TestStreamHelpers() {
    std::array<std::uint8_t, 600> source {};
    std::uint32_t total = 0;
    for (std::size_t i = 0; i < source.size(); ++i) total += source[i] = static_cast<std::uint8_t>(i * 7 + 3);
    auto reader = [&](std::size_t size, std::size_t chunk) { return ChunkReader {{ChunkReaderVtable}, source.data(), size, 0, chunk, 0, 0}; };
    std::array<std::uint8_t, 600> out {};
    std::size_t count = 0;

    ChunkReader stream = reader(600, 70);
    SumContext context {{SumContextVtable}, 0, 0, 0};
    Require(_ZN3sce2np12StreamReader8ReadDataEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(&stream.base, nullptr, &context.base, out.data(), 600, &count) == 0 &&
                count == 600 && out == source && context.bytes == 600 && context.sum == total,
        "ReadData gathers short reads and shows every byte to the context");
    stream = reader(100, 70);
    Require(_ZN3sce2np12StreamReader8ReadDataEPNS0_6HandleEPvmPm(&stream.base, nullptr, out.data(), 150, &count) == NpStreamShort && count == 100,
        "ReadData reports a stream that ends early");
    stream = reader(100, 30);
    Require(_ZN3sce2np12StreamReader7ReadAllEPNS0_6HandleEPvmPm(&stream.base, nullptr, out.data(), 150, &count) == 0 && count == 100,
        "ReadAll accepts a stream shorter than the buffer");
    stream = reader(100, 30);
    count = 7;
    Require(_ZN3sce2np12StreamReader7ReadAllEPNS0_6HandleEPvmPm(&stream.base, nullptr, out.data(), 99, &count) == NpStreamBufferTooSmall && count == 7,
        "ReadAll refuses a stream longer than the buffer");
    stream = reader(100, 30);
    Require(_ZN3sce2np12StreamReader7ReadAllEPNS0_6HandleEPvmPm(&stream.base, nullptr, out.data(), 100, &count) == 0 && count == 100,
        "ReadAll accepts a stream that fills the buffer exactly");

    stream = reader(600, 100);
    std::int64_t skipped = 5;
    Require(_ZN3sce2np12StreamReader8SkipDataEPNS0_6HandleElPl(&stream.base, nullptr, 550, &skipped) == 0 && skipped == 555 && stream.position == 550,
        "SkipData adds what it skipped");
    skipped = 0;
    context = {{SumContextVtable}, 0, 0, 0};
    Require(_ZN3sce2np12StreamReader7SkipAllEPNS0_6HandleEPNS0_9StreamCtxEPl(&stream.base, nullptr, &context.base, &skipped) == 0 && skipped == 50 &&
                context.bytes == 50,
        "SkipAll skips to the end");
    stream = reader(600, 100);
    stream.failAt = 3;
    skipped = 0;
    Require(_ZN3sce2np12StreamReader7SkipAllEPNS0_6HandleEPl(&stream.base, nullptr, &skipped) == -1 && skipped == 200,
        "SkipAll stops at a failed read");
    stream = reader(600, 100);
    context = {{SumContextVtable}, 0, 0, -5};
    Require(_ZN3sce2np12StreamReader4ReadEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(&stream.base, nullptr, &context.base, out.data(), 10, &count) == -5 &&
                count == 10,
        "a failing context fails the read");
    context.result = 3;
    Require(_ZN3sce2np12StreamReader4ReadEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(&stream.base, nullptr, &context.base, out.data(), 10, &count) == 0,
        "a positive context result counts as success");

    CollectWriter writer {{CollectWriterVtable}, {}, 0, 90};
    context = {{SumContextVtable}, 0, 0, 0};
    Require(_ZN3sce2np12StreamWriter9WriteDataEPNS0_6HandleEPNS0_9StreamCtxEPKvmPm(&writer.base, nullptr, &context.base, source.data(), 600, &count) == 0 &&
                count == 600 && writer.size == 600 && std::memcmp(writer.data.data(), source.data(), 600) == 0 && context.sum == total,
        "WriteData pushes everything through short writes");
    writer = {{CollectWriterVtable}, {}, 0, 1000};
    Require(_ZN3sce2np12StreamWriter15WriteFilledDataEPNS0_6HandleEcl(&writer.base, nullptr, 'x', 600) == 0 && writer.size == 600 &&
                std::all_of(writer.data.begin(), writer.data.begin() + 600, [](std::uint8_t b) { return b == 'x'; }),
        "WriteFilledData writes the fill byte in chunks");
    writer = {{CollectWriterVtable}, {}, 0, 1000};
    Require(_ZN3sce2np12StreamWriter15WriteFilledDataEPNS0_6HandleEPNS0_9StreamCtxEcl(&writer.base, nullptr, nullptr, 'x', -4) == 0 && writer.size == 0,
        "WriteFilledData of a negative size writes nothing");
    writer = {{CollectWriterVtable}, {}, 0, 4};
    Require(_ZN3sce2np12StreamWriter5WriteEPNS0_6HandleEPNS0_9StreamCtxEPKvmPm(&writer.base, nullptr, nullptr, source.data(), 10, &count) == 0 && count == 4,
        "Write makes a single stream call");

    OverReader over {{OverReaderVtable}, 1, 0};
    SumContext notified {{SumContextVtable}, 0, 0, 0};
    Require(_ZN3sce2np12StreamReader8ReadDataEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(&over.base, nullptr, &notified.base, out.data(), 10, &count) ==
                NpStreamBufferTooSmall && count == 0 && notified.bytes == 0,
        "ReadData refuses a callback that reports more bytes than it was asked for");
    over = {{OverReaderVtable}, 1, 0};
    skipped = 0;
    Require(_ZN3sce2np12StreamReader7SkipAllEPNS0_6HandleEPNS0_9StreamCtxEPl(&over.base, nullptr, nullptr, &skipped) == NpStreamBufferTooSmall &&
                skipped == 0,
        "SkipAll refuses a chunk larger than its buffer");
    over = {{OverReaderVtable}, 1, 0};
    Require(_ZN3sce2np12StreamReader8SkipDataEPNS0_6HandleElPl(&over.base, nullptr, 10, &skipped) == NpStreamBufferTooSmall &&
                skipped == 0,
        "SkipData refuses a callback that reports more bytes than it was asked for");

    OverWriter overWriter {{OverWriterVtable}, 1};
    Require(_ZN3sce2np12StreamWriter9WriteDataEPNS0_6HandleEPNS0_9StreamCtxEPKvmPm(&overWriter.base, nullptr, nullptr, source.data(), 10, &count) ==
                NpStreamBufferTooSmall && count == 0,
        "WriteData refuses a callback that reports more bytes than it was given");
    Require(_ZN3sce2np12StreamWriter15WriteFilledDataEPNS0_6HandleEcl(&overWriter.base, nullptr, 'x', 200) == NpStreamBufferTooSmall,
        "WriteFilledData refuses a callback that reports more bytes than it was given");
}

void TestValueObjectsUnmapped() {
    const auto throws = [](auto call) {
        try {
            call();
        } catch (const std::exception&) {
            return true;
        }
        return false;
    };
    const std::uintptr_t unmapped = 0x10;
    auto* const unmappedTitleId = reinterpret_cast<NpTitleIdObject*>(unmapped);
    NpTitleIdObject titleId {};
    _ZN3sce2np9NpTitleIdC1Ev(&titleId);
    Require(_ZNK3sce2np9NpTitleId7IsEmptyEv(&titleId), "a default title id object is empty");
    Require(throws([&] { _ZN3sce2np9NpTitleIdC1Ev(unmappedTitleId); }), "constructing an unmapped title id object throws");
    Require(throws([&] { _ZN3sce2np9NpTitleIdC1ERKS1_(&titleId, unmappedTitleId); }), "copying an unmapped title id object throws");
    Require(throws([&] { _ZN3sce2np9NpTitleIdaSERKS1_(&titleId, unmappedTitleId); }), "assigning from an unmapped title id object throws");
    Require(throws([&] { _ZNK3sce2np9NpTitleId7IsEmptyEv(unmappedTitleId); }), "IsEmpty on an unmapped title id object throws");
    Require(throws([&] { _ZNK3sce2np9NpTitleId6EqualsEPKc(&titleId, reinterpret_cast<const char*>(unmapped)); }), "comparing with an unmapped title id string throws");
    Require(throws([&] { _ZN3sce2npeqERKNS0_9NpTitleIdES3_(&titleId, unmappedTitleId); }), "== with an unmapped title id object throws");
    Require(_ZNK3sce2np9NpTitleId7IsEmptyEv(&titleId), "a failed copy leaves the title id object as it was");
    auto* const unmappedSecret = reinterpret_cast<NpTitleSecretObject*>(unmapped);
    NpTitleSecretObject secret {};
    _ZN3sce2np13NpTitleSecretC1Ev(&secret);
    Require(throws([&] { _ZN3sce2np13NpTitleSecretC1Ev(unmappedSecret); }), "constructing an unmapped title secret object throws");
    Require(throws([&] { _ZN3sce2np13NpTitleSecret13SetSecretDataEPvm(&secret, reinterpret_cast<void*>(unmapped), 128); }), "setting secret data from an unmapped buffer throws");
    Require(throws([&] { _ZNK3sce2np13NpTitleSecret6EqualsEPvm(&secret, reinterpret_cast<void*>(unmapped), 128); }), "comparing with unmapped secret data throws");
    Require(throws([&] { _ZN3sce2npeqERKNS0_13NpTitleSecretES3_(&secret, unmappedSecret); }), "== with an unmapped title secret object throws");
    Require(_ZNK3sce2np13NpTitleSecret7IsEmptyEv(&secret), "a failed copy leaves the title secret object as it was");
    auto* const unmappedCommId = reinterpret_cast<NpCommIdObject*>(unmapped);
    NpCommIdObject commId {};
    _ZN3sce2np8NpCommIdC1Ev(&commId);
    Require(throws([&] { _ZN3sce2np8NpCommIdC1Ev(unmappedCommId); }), "constructing an unmapped communication id object throws");
    Require(throws([&] { _ZNK3sce2np8NpCommId7IsEmptyEv(unmappedCommId); }), "IsEmpty on an unmapped communication id object throws");
    Require(throws([&] { _ZNK3sce2np8NpCommId6EqualsERKS1_(&commId, unmappedCommId); }), "comparing with an unmapped communication id object throws");
    Require(throws([&] { _ZN3sce2npneERKNS0_8NpCommIdES3_(unmappedCommId, &commId); }), "!= with an unmapped communication id object throws");
    Require(_ZNK3sce2np8NpCommId7IsEmptyEv(&commId), "a failed copy leaves the communication id object as it was");
}

void TestRefObjects() {
    NpRefObject object {};
    std::memset(&object, 0x77, sizeof(object));
    _ZN3sce2np9RefObjectC1Ev(&object);
    Require(object.vtable != nullptr && object.refCount == 0, "a new reference-counted object has no references");
    Require(_ZN3sce2np9RefObject6AddRefEv(&object) == 1 && _ZN3sce2np9RefObject6AddRefEv(&object) == 2 && object.refCount == 2,
        "AddRef returns the new count");
    Require(_ZN3sce2np9RefObject7ReleaseEv(&object) == 1 && object.refCount == 1, "Release returns the new count");
    _ZN3sce2np9RefObjectD2Ev(&object);
    Require(object.refCount == 1, "the destructor leaves the count alone");

    AllocatorRecord record {};
    NpAllocator allocator {RecordAllocate, nullptr, RecordRelease, &record};
    auto* owned = static_cast<NpRefObject*>(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(sizeof(NpRefObject), &allocator));
    _ZN3sce2np9RefObjectC2Ev(owned);
    Require(_ZN3sce2np9RefObject6AddRefEv(owned) == 1 && _ZN3sce2np9RefObject6AddRefEv(owned) == 2, "an allocated object takes references");
    Require(_ZN3sce2np9RefObject7ReleaseEv(owned) == 1 && record.released == nullptr, "releasing a reference that is not the last keeps the object");
    Require(_ZN3sce2np9RefObject7ReleaseEv(owned) == 0 && record.released == record.block.data(),
        "releasing the last reference deletes the object through the stored allocator");
}

void TestStreamGuestPointers() {
    auto* unmapped = reinterpret_cast<void*>(std::uintptr_t{0x10});
    std::vector<std::uint8_t> source(10000);
    for (std::size_t i = 0; i < source.size(); ++i) source[i] = static_cast<std::uint8_t>(i * 13 + 1);
    std::vector<std::uint8_t> out(source.size());
    std::size_t count = 99;
    errno = 71;

    NpMemoryStreamReader reader {};
    _ZN3sce2np18MemoryStreamReaderC1EPKvm(&reader, source.data(), source.size());
    Require(_ZN3sce2np18MemoryStreamReader4ReadEPNS0_6HandleEPvmPm(&reader, nullptr, out.data(), SIZE_MAX, &count) == 0 && count == source.size() &&
                out == source && reader.position == source.size(),
        "a memory read larger than one chunk copies every byte");
    _ZN3sce2np18MemoryStreamReaderC1EPKvm(&reader, source.data(), source.size());
    count = 99;
    Require(_ZN3sce2np18MemoryStreamReader4ReadEPNS0_6HandleEPvmPm(static_cast<NpMemoryStreamReader*>(unmapped), nullptr, out.data(), 4, &count) ==
                    NpInvalidArgument &&
                _ZN3sce2np18MemoryStreamReader4ReadEPNS0_6HandleEPvmPm(&reader, nullptr, unmapped, 4, &count) == NpInvalidArgument &&
                _ZN3sce2np18MemoryStreamReader4ReadEPNS0_6HandleEPvmPm(&reader, nullptr, out.data(), 4, static_cast<std::size_t*>(unmapped)) ==
                    NpInvalidArgument &&
                count == 99 && reader.position == 0,
        "a memory read through an unmapped reader, buffer or count is refused and moves nothing");
    GuardedPage page;
    _ZN3sce2np18MemoryStreamReaderC1EPKvm(&reader, page.End() - 8, 64);
    Require(_ZN3sce2np18MemoryStreamReader4ReadEPNS0_6HandleEPvmPm(&reader, nullptr, out.data(), 64, &count) == NpInvalidArgument && count == 99 &&
                reader.position == 0,
        "a memory read that runs into unmapped data is refused");
    GuardedPage readPages(2);
    std::fill(readPages.End() - 4096 - 100, readPages.End(), static_cast<char>(0x5A));
    std::fill(out.begin(), out.end(), std::uint8_t{0xC3});
    count = 99;
    _ZN3sce2np18MemoryStreamReaderC1EPKvm(&reader, readPages.End() - 4096 - 100, 4096 + 200);
    Require(_ZN3sce2np18MemoryStreamReader4ReadEPNS0_6HandleEPvmPm(&reader, nullptr, out.data(), 4096 + 200, &count) == NpInvalidArgument &&
                count == 99 && reader.position == 0 && std::all_of(out.begin(), out.end(), [](std::uint8_t stored) { return stored == 0xC3; }),
        "a multi-chunk memory read whose later source chunk is unmapped leaves the buffer and the position unchanged");
    GuardedPage readerPage;
    auto* readOnlyReader = reinterpret_cast<NpMemoryStreamReader*>(readerPage.End() - sizeof(NpMemoryStreamReader));
    _ZN3sce2np18MemoryStreamReaderC1EPKvm(readOnlyReader, source.data(), source.size());
    readerPage.ReadOnly();
    Require(_ZN3sce2np18MemoryStreamReader4ReadEPNS0_6HandleEPvmPm(readOnlyReader, nullptr, out.data(), 16, &count) == NpInvalidArgument &&
                count == 99 && readOnlyReader->position == 0 && std::all_of(out.begin(), out.end(), [](std::uint8_t stored) { return stored == 0xC3; }),
        "a memory read through a read-only reader leaves the buffer unchanged");

    std::vector<std::uint8_t> sink(source.size() + 1);
    NpMemoryStreamWriter writer {};
    _ZN3sce2np18MemoryStreamWriterC1EPvm(&writer, sink.data(), sink.size());
    Require(_ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, source.data(), source.size(), &count) == 0 &&
                count == source.size() && std::equal(source.begin(), source.end(), sink.begin()) && writer.position == source.size(),
        "a memory write larger than one chunk stores every byte");
    Require(_ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, source.data(), SIZE_MAX, &count) == NpStreamBufferTooSmall,
        "an oversized memory write is refused before copying");
    count = 99;
    Require(_ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(static_cast<NpMemoryStreamWriter*>(unmapped), nullptr, "a", 1, &count) ==
                    NpInvalidArgument &&
                _ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, unmapped, 1, &count) == NpInvalidArgument &&
                count == 99 && writer.position == source.size(),
        "a memory write from an unmapped writer or source is refused and moves nothing");
    Require(_ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, "a", 1, static_cast<std::size_t*>(unmapped)) == NpInvalidArgument,
        "a memory write to an unmapped count is refused");
    _ZN3sce2np18MemoryStreamWriterC1EPvm(&writer, unmapped, 4);
    Require(_ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, "ab", 2, &count) == NpInvalidArgument && writer.position == 0,
        "a memory write into an unmapped buffer is refused");
    GuardedPage writePages(2);
    char* const writeTarget = writePages.End() - 4096 - 100;
    std::fill(writeTarget, writePages.End(), static_cast<char>(0x3C));
    count = 99;
    _ZN3sce2np18MemoryStreamWriterC1EPvm(&writer, writeTarget, 4096 + 200);
    Require(_ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(&writer, nullptr, source.data(), 4096 + 200, &count) == NpInvalidArgument &&
                count == 99 && writer.position == 0 && std::all_of(writeTarget, writePages.End(), [](char stored) { return stored == 0x3C; }),
        "a multi-chunk memory write whose later destination chunk is unmapped leaves the destination and the position unchanged");
    GuardedPage writerPage;
    auto* readOnlyWriter = reinterpret_cast<NpMemoryStreamWriter*>(writerPage.End() - sizeof(NpMemoryStreamWriter));
    _ZN3sce2np18MemoryStreamWriterC1EPvm(readOnlyWriter, writeTarget, 16);
    writerPage.ReadOnly();
    Require(_ZN3sce2np18MemoryStreamWriter5WriteEPNS0_6HandleEPKvmPm(readOnlyWriter, nullptr, source.data(), 16, &count) == NpInvalidArgument &&
                count == 99 && readOnlyWriter->position == 0 && std::all_of(writeTarget, writePages.End(), [](char stored) { return stored == 0x3C; }),
        "a memory write through a read-only writer leaves the destination unchanged");

    bool refused = false;
    try {
        _ZN3sce2np18MemoryStreamReaderC1EPKvm(static_cast<NpMemoryStreamReader*>(unmapped), source.data(), 1);
    } catch (const std::runtime_error&) {
        refused = true;
    }
    Require(refused, "constructing a memory reader in unmapped memory is refused");
    refused = false;
    try {
        _ZN3sce2np18MemoryStreamWriterC1EPvm(static_cast<NpMemoryStreamWriter*>(unmapped), sink.data(), 1);
    } catch (const std::runtime_error&) {
        refused = true;
    }
    Require(refused, "constructing a memory writer in unmapped memory is refused");

    const NpStreamReader badReader {static_cast<const void* const*>(unmapped)};
    SumContext context {{SumContextVtable}, 0, 0, 0};
    _ZN3sce2np18MemoryStreamReaderC1EPKvm(&reader, source.data(), source.size());
    Require(_ZN3sce2np12StreamReader4ReadEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(static_cast<NpStreamReader*>(unmapped), nullptr, &context.base, out.data(), 4,
                &count) == NpInvalidArgument &&
                _ZN3sce2np12StreamReader4ReadEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(const_cast<NpStreamReader*>(&badReader), nullptr, &context.base,
                    out.data(), 4, &count) == NpInvalidArgument &&
                _ZN3sce2np12StreamReader4ReadEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(reinterpret_cast<NpStreamReader*>(&reader), nullptr,
                    static_cast<NpStreamCtx*>(unmapped), out.data(), 4, &count) == NpInvalidArgument &&
                context.bytes == 0,
        "a stream read through an unmapped reader, vtable or context is refused");
    _ZN3sce2np18MemoryStreamWriterC1EPvm(&writer, sink.data(), sink.size());
    Require(_ZN3sce2np12StreamWriter5WriteEPNS0_6HandleEPNS0_9StreamCtxEPKvmPm(static_cast<NpStreamWriter*>(unmapped), nullptr, &context.base, "ab", 2,
                &count) == NpInvalidArgument &&
                _ZN3sce2np12StreamWriter5WriteEPNS0_6HandleEPNS0_9StreamCtxEPKvmPm(reinterpret_cast<NpStreamWriter*>(&writer), nullptr,
                    static_cast<NpStreamCtx*>(unmapped), "ab", 2, &count) == NpInvalidArgument &&
                context.bytes == 0 && errno == 71,
        "a stream write through an unmapped writer or context is refused");

    GuardedPage vtablePage;
    const auto* const* shortVtable = reinterpret_cast<const void* const*>(vtablePage.End() - 2 * sizeof(void*));
    const auto* const* wrappingVtable = reinterpret_cast<const void* const*>(UINTPTR_MAX - sizeof(void*));
    const NpStreamReader shortReader {shortVtable};
    const NpStreamReader wrappingReader {wrappingVtable};
    const NpStreamWriter shortWriter {shortVtable};
    SumContext shortContext {{shortVtable}, 0, 0, 0};
    Require(_ZN3sce2np12StreamReader4ReadEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(const_cast<NpStreamReader*>(&shortReader), nullptr, &context.base,
                out.data(), 4, &count) == NpInvalidArgument &&
                _ZN3sce2np12StreamReader4ReadEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(const_cast<NpStreamReader*>(&wrappingReader), nullptr, &context.base,
                    out.data(), 4, &count) == NpInvalidArgument &&
                _ZN3sce2np12StreamWriter5WriteEPNS0_6HandleEPNS0_9StreamCtxEPKvmPm(const_cast<NpStreamWriter*>(&shortWriter), nullptr, &context.base,
                    "ab", 2, &count) == NpInvalidArgument &&
                _ZN3sce2np12StreamReader4ReadEPNS0_6HandleEPNS0_9StreamCtxEPvmPm(reinterpret_cast<NpStreamReader*>(&reader), nullptr,
                    &shortContext.base, out.data(), 4, &count) == NpInvalidArgument &&
                context.bytes == 0,
        "a readable stream object whose vtable entry lies in an unmapped page or past the address space is refused");
}

void TestCommIdObjects() {
    NpCommunicationId parts {};
    std::memset(&parts, 0x77, sizeof(parts));
    Require(sceNpUtilParseTitleId(&parts, "WXYZ54321_07") == 0 && std::memcmp(parts.data, "WXYZ54321", 9) == 0 && parts.term == '\0'
            && parts.num == 7 && parts.dummy == '\0',
        "sceNpUtilParseTitleId splits the id and its number");
    Require(sceNpUtilParseTitleId(&parts, "WXYZ54321-07") == NpUtilParseOutOfRange && sceNpUtilParseTitleId(&parts, "WXYZ54321_007") == NpUtilParseOutOfRange
            && sceNpUtilParseTitleId(&parts, "WXYZ") == NpUtilParseOutOfRange && sceNpUtilParseTitleId(&parts, nullptr) == NpUtilInvalid,
        "sceNpUtilParseTitleId needs an underscore at index 9 and at most 12 characters");
    errno = 71;
    Require(sceNpUtilParseTitleId(reinterpret_cast<NpCommunicationId*>(0x10), "WXYZ54321_07") == NpUtilInvalid && errno == 71,
        "sceNpUtilParseTitleId refuses an unwritable output and keeps errno");

    NpCommIdObject commId {};
    std::memset(&commId, 0x77, sizeof(commId));
    _ZN3sce2np8NpCommIdC1Ev(&commId);
    Require(commId.vtable != nullptr && _ZNK3sce2np8NpCommId7IsEmptyEv(&commId), "a default communication id is empty");
    Require(_ZN3sce2np8NpCommId5ParseEPS1_PKc(&commId, "WXYZ54321_42") == 0 && commId.commId.num == 42 && !_ZNK3sce2np8NpCommId7IsEmptyEv(&commId),
        "parsing keeps the number");
    Require(_ZN3sce2np8NpCommId5ParseEPS1_PKc(&commId, "WXY154321_00") == NpTitleIdInvalid
            && _ZN3sce2np8NpCommId5ParseEPS1_PKcm(&commId, "WXYZ54321_0", 11) == NpTitleIdInvalid && commId.commId.num == 42,
        "a rejected communication id leaves the object as it was");
    Require(_ZN3sce2np8NpCommId5ParseEPS1_PKc(&commId, reinterpret_cast<const char*>(0x10)) == static_cast<int>(0x80558009)
            && _ZN3sce2np8NpCommId5ParseEPS1_PKc(&commId, "WXYZ54321_421") == NpTitleIdInvalid && commId.commId.num == 42,
        "unreadable or thirteen character text leaves the communication id as it was");
    Require(_ZN3sce2np8NpCommId5ParseEPS1_PKcm(&commId, "ABCD12345_09xyz", 12) == 0 && commId.commId.num == 9
            && std::memcmp(commId.commId.data, "ABCD12345", 9) == 0,
        "the sized parse reads only the given length");

    char text[16];
    std::memset(text, 'x', sizeof(text));
    Require(_ZN3sce2np8NpCommId5BuildERKS1_Pcm(&commId, text, 14) == 0 && std::strcmp(text, "ABCD12345_09") == 0 && text[13] == '\0'
            && text[14] == 'x',
        "building writes the id and clears the rest of the buffer");
    Require(_ZN3sce2np8NpCommId5BuildERKS1_Pcm(&commId, text, 12) == NpUtilBufferTooSmall && text[0] == '\0', "building needs 13 bytes");
    errno = 71;
    Require(_ZN3sce2np8NpCommId5BuildERKS1_Pcm(&commId, reinterpret_cast<char*>(0x10), 14) == NpUtilInvalid && errno == 71,
        "building a communication id into an unwritable buffer is refused and keeps errno");

    NpCommIdObject copy {};
    _ZN3sce2np8NpCommIdC1ERKS1_(&copy, &commId);
    NpCommunicationId plain = commId.commId;
    plain.dummy = 'q';
    Require(_ZNK3sce2np8NpCommId6EqualsERKS1_(&copy, &commId) && _ZN3sce2npeqERKNS0_8NpCommIdERK20SceNpCommunicationId(&copy, &plain)
            && _ZNK3sce2np8NpCommId6EqualsEPKc(&copy, "ABCD12345_09") && !_ZNK3sce2np8NpCommId6EqualsEPKc(&copy, "ABCD12345_9"),
        "equal communication ids compare equal, ignoring the spare byte");
    Require(!_ZNK3sce2np8NpCommId6EqualsEPKc(&copy, reinterpret_cast<const char*>(0x10)) && !_ZNK3sce2np8NpCommId6EqualsEPKc(&copy, "ABCD12345_099"),
        "unreadable or thirteen character text is not equal");
    plain.num = 10;
    Require(_ZN3sce2npneERK20SceNpCommunicationIdRKNS0_8NpCommIdE(&plain, &copy) && !_ZNK3sce2np8NpCommId6EqualsERK20SceNpCommunicationId(&copy, &plain),
        "the number takes part in the comparison");
    _ZN3sce2np8NpCommIdC2ERK20SceNpCommunicationId(&copy, &plain);
    Require(copy.commId.dummy == 'q', "constructing from a plain id copies all twelve bytes");
    _ZN3sce2np8NpCommId5ClearEv(&copy);
    Require(_ZNK3sce2np8NpCommId7IsEmptyEv(&copy) && copy.commId.dummy == '\0', "clearing empties the communication id");

    AllocatorRecord record {};
    NpAllocator allocator {RecordAllocate, nullptr, RecordRelease, &record};
    auto* owned = static_cast<NpCommIdObject*>(_ZN3sce2np6ObjectnwEmR14SceNpAllocator(sizeof(NpCommIdObject), &allocator));
    _ZN3sce2np8NpCommIdC1Ev(owned);
    using Destructor = void APS5_VABI (*)(NpCommIdObject*);
    reinterpret_cast<Destructor>(const_cast<void*>(owned->vtable[1]))(owned);
    Require(record.released == record.block.data(), "the deleting destructor frees through the stored allocator");
}

void TestCommIdGuestPointers() {
    const auto* unmapped = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    GuardedPage page;
    NpCommIdObject commId {};
    _ZN3sce2np8NpCommIdC1Ev(&commId);
    commId.commId.num = 42;
    errno = 71;
    Require(_ZN3sce2np8NpCommId5ParseEPS1_PKcm(&commId, unmapped, 12) == NpInvalidArgument &&
                _ZN3sce2np8NpCommId5ParseEPS1_PKcm(&commId, page.End() - 6, 12) == NpInvalidArgument && commId.commId.num == 42 && errno == 71,
        "parsing an unmapped counted communication id is refused and leaves the object");
    Require(_ZN3sce2np8NpCommId5ParseEPS1_PKcm(&commId, unmapped, 11) == NpTitleIdInvalid, "a wrong length is refused before the text is read");
    std::memcpy(page.End() - 12, "ABCD12345_07", 12);
    Require(_ZN3sce2np8NpCommId5ParseEPS1_PKcm(&commId, page.End() - 12, 12) == 0 && commId.commId.num == 7 &&
                std::memcmp(commId.commId.data, "ABCD12345", 9) == 0,
        "a counted communication id that ends at the last mapped byte is parsed");
}

void TestTitleIdBuildGuestPointers() {
    GuardedPage page;
    char text[16];
    std::memset(text, 'x', sizeof(text));
    const auto* const unmapped = reinterpret_cast<const NpTitleIdObject*>(std::uintptr_t{0x10});
    Require(_ZN3sce2np9NpTitleId5BuildERKS1_Pcm(unmapped, text, 12) == NpTitleIdBufferTooSmall && text[0] == 'x',
        "a too-small buffer is refused before reading the title id object");

    errno = 71;
    std::memset(text, 'x', sizeof(text));
    Require(_ZN3sce2np9NpTitleId5BuildERKS1_Pcm(nullptr, text, 14) == NpUtilInvalid && errno == 71
            && std::all_of(text, text + 14, [](char c) { return c == '\0'; }) && text[14] == 'x',
        "a null title id object is refused after clearing the buffer and keeps errno");

    errno = 71;
    std::memset(text, 'x', sizeof(text));
    Require(_ZN3sce2np9NpTitleId5BuildERKS1_Pcm(unmapped, text, 14) == NpUtilInvalid && errno == 71
            && std::all_of(text, text + 14, [](char c) { return c == '\0'; }) && text[14] == 'x',
        "an unmapped title id object is refused after clearing the buffer and keeps errno");

    constexpr std::size_t dataOffset = offsetof(NpTitleIdObject, titleId) + offsetof(NpTitleId, data);
    const auto* const wrapped = reinterpret_cast<const NpTitleIdObject*>(std::numeric_limits<std::uintptr_t>::max() - dataOffset + 1);
    errno = 71;
    std::memset(text, 'x', sizeof(text));
    Require(_ZN3sce2np9NpTitleId5BuildERKS1_Pcm(wrapped, text, 14) == NpUtilInvalid && errno == 71
            && std::all_of(text, text + 14, [](char c) { return c == '\0'; }) && text[14] == 'x',
        "a wrapping title id object pointer is refused after clearing the buffer and keeps errno");

    std::memcpy(page.End() - 12, "WXYZ54321_00", 12);
    const auto* const straddling = reinterpret_cast<const NpTitleIdObject*>(page.End() - 12 - dataOffset);
    errno = 71;
    std::memset(text, 'x', sizeof(text));
    Require(_ZN3sce2np9NpTitleId5BuildERKS1_Pcm(straddling, text, 14) == NpUtilInvalid && errno == 71
            && std::all_of(text, text + 14, [](char c) { return c == '\0'; }) && text[14] == 'x',
        "a title id object straddling an unmapped page is refused after clearing the buffer and keeps errno");

    std::memcpy(page.End() - 13, "WXYZ54321_00", 13);
    const auto* const boundary = reinterpret_cast<const NpTitleIdObject*>(page.End() - 13 - dataOffset);
    errno = 71;
    std::memset(text, 'x', sizeof(text));
    Require(_ZN3sce2np9NpTitleId5BuildERKS1_Pcm(boundary, text, 14) == 0 && errno == 71
            && std::strcmp(text, "WXYZ54321_00") == 0 && text[13] == '\0' && text[14] == 'x',
        "a title id object ending at the last mapped byte is built and keeps errno");
}

void TestGetNthCharGuestPointers() {
    const auto* unmapped = reinterpret_cast<const char*>(std::uintptr_t{0x10});
    const char* const sentinel = "sentinel";
    const char* character = sentinel;
    errno = 71;
    Require(sceNpUtilGetNthChar(1, unmapped, &character) == NpUtilInvalid && character == sentinel && errno == 71,
        "an unmapped source text with non-zero index is refused without touching output or errno");
    errno = 71;
    Require(sceNpUtilGetNthChar(0, "a", reinterpret_cast<const char**>(std::uintptr_t{0x10})) == NpUtilInvalid && errno == 71,
        "an unmapped character destination is refused and keeps errno");

    GuardedPage page;
    page.End()[-1] = 'a';
    character = sentinel;
    errno = 71;
    Require(sceNpUtilGetNthChar(1, page.End() - 1, &character) == 0 && character == page.End() && errno == 71,
        "advancing past the last mapped byte stops before touching the guard page");

    character = sentinel;
    errno = 71;
    Require(sceNpUtilGetNthChar(2, page.End() - 1, &character) == NpUtilInvalid && character == sentinel && errno == 71,
        "an unterminated string reaching into the guard page is refused");

    std::memcpy(page.End() - 2, "\xE6\x97", 2);
    character = sentinel;
    errno = 71;
    Require(sceNpUtilGetNthChar(1, page.End() - 2, &character) == NpUtilInvalid && character == sentinel && errno == 71,
        "a multi-byte UTF-8 character split by a guard page reports invalid argument");

    std::memcpy(page.End() - 2, "\xE6\x41", 2);
    character = sentinel;
    errno = 71;
    Require(sceNpUtilGetNthChar(1, page.End() - 2, &character) == NpUtilInvalidCharacter && character == sentinel,
        "an invalid UTF-8 continuation before a guard page reports invalid character");

    page.End()[-1] = '\x01';
    character = sentinel;
    Require(sceNpUtilGetNthChar(1, page.End() - 1, &character) == NpUtilInvalidCharacter && character == sentinel,
        "a control character at the last mapped byte reports invalid character");

    const std::array<std::uint8_t, 4> partial {0x11, 0x22, 0x33, 0x44};
    std::memcpy(page.End() - 4, partial.data(), partial.size());
    errno = 71;
    Require(sceNpUtilGetNthChar(0, "a", reinterpret_cast<const char**>(page.End() - 4)) == NpUtilInvalid && errno == 71
            && std::memcmp(page.End() - 4, partial.data(), partial.size()) == 0,
        "a destination crossing into a guard page is refused without partial write");

    GuardedPage readOnly;
    std::memset(readOnly.End() - sizeof(const char*), 0x5A, sizeof(const char*));
    std::array<std::uint8_t, sizeof(const char*)> expectedReadOnly {};
    expectedReadOnly.fill(0x5A);
    readOnly.ReadOnly();
    errno = 71;
    Require(sceNpUtilGetNthChar(0, "a", reinterpret_cast<const char**>(readOnly.End() - sizeof(const char*))) == NpUtilInvalid
            && errno == 71 && std::memcmp(readOnly.End() - sizeof(const char*), expectedReadOnly.data(), sizeof(const char*)) == 0,
        "a read-only destination is refused and keeps errno");

    alignas(4096) std::array<char, 8192> crossed {};
    std::memcpy(crossed.data() + 4094, "\xE6\x97\xA5" "a", 5);
    Require(sceNpUtilGetNthChar(1, crossed.data() + 4094, &character) == 0 && character == crossed.data() + 4097,
        "a valid UTF-8 sequence crossing a chunk boundary is counted cleanly");

    const std::string longText = std::string(4200, 'a') + "Z";
    Require(sceNpUtilGetNthChar(4200, longText.c_str(), &character) == 0 && character == longText.c_str() + 4200 && *character == 'Z',
        "long text spanning multiple chunks locates the target character");
}

int main(int argc, char** argv) {
    if (argc == 3 && (std::strcmp(argv[1], "--semaphore-panic-wait") == 0 || std::strcmp(argv[1], "--semaphore-panic-signal") == 0)) {
        PanicOnUninitializedSemaphore(argv[1], argv[2]);
        return 0;
    }
    Require(sceUserServiceInitialize(nullptr) == USER_SERVICE_OK, "user service init failed");
    TestAtomics();
    TestAtomicGuestPointers();
    TestSemaphoresAndFlags();
    TestEventFlagClearAndCancel();
    TestSharedEventFlags();
    TestThreads();
    TestConditionWakeups();
    TestRefusedMemoryHeaps();
    TestHeaps();
    TestObjects();
    TestAllocatorEx();
    TestObjectsThroughStoredAllocator();
    TestAllocatorGuestPointers();
    TestSemaphoreObjects(argv[0]);
    TestMutexAndCondObjects();
    TestAllocatorExRecorded();
    TestRingBuf();
    TestRingBufBounds();
    TestRingBufAsserts();
    TestRingBufInitCleanup();
    TestRingBufMemoryReadOnlyBoundary();
    TestRingBufGuestPointers();
    TestMemoryStreams();
    TestTitleIdObjects();
    TestTitleSecretObjects();
    TestValueObjectsUnmapped();
    TestStreamHelpers();
    TestRefObjects();
    TestStreamGuestPointers();
    TestCommIdObjects();
    TestCommIdGuestPointers();
    TestTitleIdBuildGuestPointers();
    TestGetNthCharGuestPointers();
    TestBase64();
    TestNumbers();
    TestNumberParserGuestPointers();
    TestHexAndCopies();
    TestCallouts();
    TestCalloutSelfTermination();
    TestCalloutFarDeadline();
    TestObjectGuestPointers();
    TestCalloutQueueGuestPointers();
    TestCalloutInitGuestPointers();
    TestCalloutTermGuestPointers();
    TestIds();
    TestUtilGuestPointers();
    TestJid();
    TestLanguagesAndDebugIds();
    TestJsonText();
    TestXmlText();
    TestJsonParser();
    TestTitleIds();
    TestUserIdList();
    std::puts("guest np common runtime: PASS");
}
