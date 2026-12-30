#include "prx/libSceUlt/include/Api.hpp"
#include <cerrno>
#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <thread>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int Ok = 0;
constexpr int Null = -2139029503;
constexpr int Alignment = -2139029502;
constexpr int Range = -2139029501;
constexpr int Invalid = -2139029500;
constexpr int Permission = -2139029499;
constexpr int Again = -2139029496;
constexpr int State = -2139029498;
constexpr int Busy = -2139029497;

void Require(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "ULT sync check failed at line %d\n", line);
    std::abort();
}

#define CHECK(value) Require((value), __LINE__)

struct alignas(8) Object {
    std::uint8_t bytes[256];
};

void MutexTryLock() {
    Object mutex{};
    CHECK(sceUltMutexTryLock(nullptr) == Null);
    CHECK(sceUltMutexTryLock(&mutex) == State);
    UltMutexOptParam options{};
    options.attribute = 1;
    CHECK(sceUltMutexCreate(&mutex, "trylock", nullptr, &options, 0) == Ok);
    CHECK(sceUltMutexTryLock(&mutex) == Ok);
    CHECK(sceUltMutexTryLock(&mutex) == Ok);
    std::atomic<int> other{0};
    std::thread([&] { other = sceUltMutexTryLock(&mutex); }).join();
    CHECK(other == Busy);
    CHECK(sceUltMutexUnlock(&mutex) == Ok);
    std::thread([&] { other = sceUltMutexTryLock(&mutex); }).join();
    CHECK(other == Busy);
    CHECK(sceUltMutexUnlock(&mutex) == Ok);
    CHECK(sceUltMutexUnlock(&mutex) == Permission);
    std::thread([&] {
        other = sceUltMutexTryLock(&mutex);
        if (other == Ok) other = sceUltMutexUnlock(&mutex);
    }).join();
    CHECK(other == Ok);
    CHECK(sceUltMutexLock(&mutex) == Ok);
    CHECK(sceUltMutexDestroy(&mutex) == State);
    CHECK(sceUltMutexUnlock(&mutex) == Ok);
    CHECK(sceUltMutexDestroy(&mutex) == Ok);
    CHECK(sceUltMutexTryLock(&mutex) == State);
    CHECK(sceUltMutexCreate(&mutex, "plain", nullptr, nullptr, 0) == Ok);
    CHECK(sceUltMutexTryLock(&mutex) == Ok);
    CHECK(sceUltMutexTryLock(&mutex) == State);
    CHECK(sceUltMutexUnlock(&mutex) == Ok);
    std::thread([&] {
        other = sceUltMutexTryLock(&mutex);
        if (other == Ok) other = sceUltMutexUnlock(&mutex);
    }).join();
    CHECK(other == Ok);
    CHECK(sceUltMutexDestroy(&mutex) == Ok);
}

void MutexAndRuntimeOptParams() {
    alignas(8) std::uint8_t misaligned[sizeof(UltMutexOptParam) + 8];
    CHECK(sceUltMutexOptParamInitialize(nullptr, 0) == Null);
    errno = 71;
    CHECK(sceUltMutexOptParamInitialize(reinterpret_cast<UltMutexOptParam*>(0x10), 0) == Null);
    CHECK(errno == 71);
    CHECK(sceUltMutexOptParamInitialize(reinterpret_cast<UltMutexOptParam*>(misaligned + 4), 0) == -2139029502);
    UltMutexOptParam mutexOptions;
    std::memset(&mutexOptions, 0xa5, sizeof(mutexOptions));
    CHECK(sceUltMutexOptParamInitialize(&mutexOptions, 0x1234) == Ok);
    CHECK(mutexOptions.header[0] == 0x6C696275 && mutexOptions.header[1] == 0x6C746D61 && mutexOptions.header[2] == 0x67696300);
    CHECK(mutexOptions.buildVersion == 0x1234 && mutexOptions.attribute == 0);
    for (const std::uint32_t word : mutexOptions.reserved) CHECK(word == 0);
    UltUlthreadRuntimeOptParam runtimeOptions;
    std::memset(&runtimeOptions, 0xa5, sizeof(runtimeOptions));
    CHECK(sceUltUlthreadRuntimeOptParamInitialize(nullptr, 0) == Null);
    CHECK(sceUltUlthreadRuntimeOptParamInitialize(&runtimeOptions, 0x12400000) == Ok);
    const std::uint8_t console[40] = {0x75, 0x62, 0x69, 0x6c, 0x61, 0x6d, 0x74, 0x6c, 0x00, 0x63, 0x69, 0x67, 0x00, 0x00, 0x40, 0x12, 0x00, 0x40, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x00, 0xff, 0x1f, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xbc, 0x02, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00};
    CHECK(std::memcmp(runtimeOptions.bytes, console, sizeof(console)) == 0);
    for (std::size_t i = sizeof(console); i < sizeof(runtimeOptions.bytes); i++) CHECK(runtimeOptions.bytes[i] == 0);
}

void UnreadableOptParams() {
    const auto* unreadable = reinterpret_cast<const UltMutexOptParam*>(0x10);
    Object mutex{};
    Object pool{};
    Object object{};
    alignas(8) std::uint8_t runtime[4096]{};
    std::uint8_t workArea[2048];
    errno = 71;
    CHECK(sceUltUlthreadRuntimeOptParamInitialize(reinterpret_cast<UltUlthreadRuntimeOptParam*>(0x10), 0) == Null);
    CHECK(sceUltMutexCreate(&mutex, "unreadable", nullptr, unreadable, 0) == Null);
    CHECK(_sceUltMutexCreate(&mutex, "unreadable", &pool, unreadable) == Null);
    CHECK(sceUltUlthreadRuntimeCreate(runtime, "unreadable", 2, 1, nullptr, unreadable, 0) == Null);
    CHECK(_sceUltWaitingQueueResourcePoolCreate(&pool, "unreadable", 2, 2, workArea, unreadable) == Null);
    CHECK(_sceUltSemaphoreCreate(&object, "unreadable", 1, nullptr, unreadable) == Null);
    CHECK(_sceUltQueueDataResourcePoolCreate(&object, "unreadable", 8, 64, 2, nullptr, workArea, unreadable) == Null);
    CHECK(errno == 71);
    CHECK(sceUltMutexCreate(&mutex, "plain", nullptr, nullptr, 0) == Ok);
    CHECK(sceUltMutexDestroy(&mutex) == Ok);
}

void OptParams() {
    using Initializer = decltype(&sceUltSemaphoreOptParamInitialize);
    for (const Initializer initialize : {sceUltUlthreadOptParamInitialize, sceUltReaderWriterLockOptParamInitialize,
                                         _sceUltUlthreadOptParamInitialize, _sceUltReaderWriterLockOptParamInitialize,
                                         sceUltConditionVariableOptParamInitialize, _sceUltConditionVariableOptParamInitialize}) {
        alignas(UltOptParam) std::uint8_t bytes[136];
        std::memset(bytes, 0xa5, sizeof(bytes));
        CHECK(initialize(nullptr, 0) == Null);
        errno = 71;
        CHECK(initialize(reinterpret_cast<UltOptParam*>(0x10), 0) == Null);
        CHECK(errno == 71);
        CHECK(initialize(reinterpret_cast<UltOptParam*>(bytes), 0) == Ok);
        for (std::size_t index = 0; index < 128; ++index) CHECK(bytes[index] == 0);
        for (std::size_t index = 128; index < sizeof(bytes); ++index) CHECK(bytes[index] == 0xa5);
    }
}

void CommonOptParams() {
    using Initializer = decltype(&sceUltSemaphoreOptParamInitialize);
    const std::uint32_t expected[4] = {0x6C696275, 0x6C746D61, 0x67696300, 0x12400000};
    for (const Initializer initialize : {sceUltSemaphoreOptParamInitialize, sceUltQueueOptParamInitialize, sceUltQueueDataResourcePoolOptParamInitialize,
                                         sceUltWaitingQueueResourcePoolOptParamInitialize, _sceUltSemaphoreOptParamInitialize, _sceUltQueueOptParamInitialize,
                                         _sceUltQueueDataResourcePoolOptParamInitialize, _sceUltWaitingQueueResourcePoolOptParamInitialize}) {
        alignas(8) std::uint8_t bytes[136];
        std::memset(bytes, 0xa5, sizeof(bytes));
        CHECK(initialize(nullptr, 0) == Null);
        errno = 71;
        CHECK(initialize(reinterpret_cast<UltOptParam*>(0x10), 0) == Null);
        CHECK(errno == 71);
        CHECK(initialize(reinterpret_cast<UltOptParam*>(bytes), 0x12400000) == Ok);
        CHECK(std::memcmp(bytes, expected, sizeof(expected)) == 0);
        for (std::size_t index = sizeof(expected); index < 128; ++index) CHECK(bytes[index] == 0);
        for (std::size_t index = 128; index < sizeof(bytes); ++index) CHECK(bytes[index] == 0xa5);
    }
    alignas(8) UltOptParam options;
    alignas(8) std::uint8_t poolArea[4096];
    alignas(8) std::uint8_t dataArea[4096];
    Object pool{};
    alignas(8) std::uint8_t dataPool[512]{};
    alignas(8) std::uint8_t queue[512]{};
    Object semaphore{};
    CHECK(_sceUltWaitingQueueResourcePoolOptParamInitialize(&options, 0x12400000) == Ok);
    CHECK(_sceUltWaitingQueueResourcePoolCreate(&pool, "pool", 4, 4, poolArea, &options) == Ok);
    CHECK(_sceUltSemaphoreOptParamInitialize(&options, 0x12400000) == Ok);
    CHECK(_sceUltSemaphoreCreate(&semaphore, "semaphore", 1, &pool, &options) == Ok);
    CHECK(_sceUltQueueDataResourcePoolOptParamInitialize(&options, 0x12400000) == Ok);
    CHECK(_sceUltQueueDataResourcePoolCreate(dataPool, "data", 4, 8, 2, &pool, dataArea, &options) == Ok);
    CHECK(_sceUltQueueOptParamInitialize(&options, 0x12400000) == Ok);
    CHECK(_sceUltQueueCreate(queue, "queue", 8, &pool, dataPool, &options) == Ok);
    CHECK(sceUltQueueDestroy(queue) == Ok);
    CHECK(sceUltQueueDataResourcePoolDestroy(dataPool) == Ok);
    CHECK(sceUltSemaphoreDestroy(&semaphore) == Ok);
    CHECK(sceUltWaitingQueueResourcePoolDestroy(&pool) == Ok);
}

void WaitUntil(const std::atomic<bool>& flag) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!flag.load() && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(flag.load());
}

void Settle() {
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
}

void ReaderWriterValidation() {
    Object rwlock{};
    Object pool{};
    std::memset(&rwlock, 0x5a, sizeof(rwlock));
    CHECK(sceUltReaderWriterLockCreate(nullptr, "rwlock", nullptr, nullptr, 0) == Null);
    CHECK(sceUltReaderWriterLockCreate(&rwlock, "rwlock", &pool, nullptr, 0) == Invalid);
    for (const auto call : {sceUltReaderWriterLockDestroy, sceUltReaderWriterLockLockRead, sceUltReaderWriterLockTryLockRead, sceUltReaderWriterLockUnlockRead,
                            sceUltReaderWriterLockLockWrite, sceUltReaderWriterLockTryLockWrite, sceUltReaderWriterLockUnlockWrite}) {
        CHECK(call(nullptr) == Null);
        CHECK(call(&rwlock) == State);
    }
    CHECK(sceUltReaderWriterLockCreate(&rwlock, "rwlock", nullptr, nullptr, 0) == Ok);
    for (const auto byte : rwlock.bytes) CHECK(byte == 0);
    CHECK(sceUltReaderWriterLockCreate(&rwlock, "rwlock", nullptr, nullptr, 0) == State);
    CHECK(sceUltReaderWriterLockUnlockRead(&rwlock) == State);
    CHECK(sceUltReaderWriterLockUnlockWrite(&rwlock) == State);
    CHECK(sceUltReaderWriterLockLockRead(&rwlock) == Ok);
    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Busy);
    CHECK(sceUltReaderWriterLockUnlockWrite(&rwlock) == State);
    CHECK(sceUltReaderWriterLockUnlockRead(&rwlock) == Ok);
    CHECK(sceUltReaderWriterLockLockWrite(&rwlock) == Ok);
    CHECK(sceUltReaderWriterLockLockWrite(&rwlock) == State && sceUltReaderWriterLockTryLockWrite(&rwlock) == State);
    CHECK(sceUltReaderWriterLockLockRead(&rwlock) == State && sceUltReaderWriterLockTryLockRead(&rwlock) == State);
    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Busy);
    std::atomic<int> other{0};
    std::thread([&] { other = sceUltReaderWriterLockUnlockWrite(&rwlock); }).join();
    CHECK(other == State);
    CHECK(sceUltReaderWriterLockUnlockWrite(&rwlock) == Ok);
    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Ok);
    CHECK(sceUltReaderWriterLockLockRead(&rwlock) == State && sceUltReaderWriterLockDestroy(&rwlock) == State);
}

void ReaderWriterReaders() {
    Object rwlock{};
    CHECK(sceUltReaderWriterLockCreate(&rwlock, "readers", nullptr, nullptr, 0) == Ok);
    CHECK(sceUltReaderWriterLockLockRead(&rwlock) == Ok);
    std::atomic<int> other{0};
    std::thread([&] {
        other = sceUltReaderWriterLockTryLockRead(&rwlock);
        if (other == Ok) other = sceUltReaderWriterLockLockRead(&rwlock);
    }).join();
    CHECK(other == Ok);
    CHECK(sceUltReaderWriterLockTryLockWrite(&rwlock) == Busy);
    std::atomic<bool> started{false};
    std::atomic<bool> written{false};
    std::thread writer([&] {
        started = true;
        other = sceUltReaderWriterLockLockWrite(&rwlock);
        written = true;
        if (other == Ok) other = sceUltReaderWriterLockUnlockWrite(&rwlock);
    });
    WaitUntil(started);
    for (int held = 3; held > 0; --held) {
        Settle();
        CHECK(!written.load());
        CHECK(sceUltReaderWriterLockUnlockRead(&rwlock) == Ok);
    }
    writer.join();
    CHECK(written.load() && other == Ok);
    CHECK(sceUltReaderWriterLockUnlockRead(&rwlock) == State);
    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Ok);
}

void ReaderWriterWriter() {
    Object rwlock{};
    CHECK(sceUltReaderWriterLockCreate(&rwlock, "writer", nullptr, nullptr, 0) == Ok);
    CHECK(sceUltReaderWriterLockTryLockWrite(&rwlock) == Ok);
    std::atomic<int> other{0};
    std::thread([&] { other = sceUltReaderWriterLockTryLockRead(&rwlock); }).join();
    CHECK(other == Busy);
    std::thread([&] { other = sceUltReaderWriterLockTryLockWrite(&rwlock); }).join();
    CHECK(other == Busy);
    std::atomic<bool> started{false};
    std::atomic<bool> read{false};
    std::thread reader([&] {
        started = true;
        other = sceUltReaderWriterLockLockRead(&rwlock);
        read = true;
        if (other == Ok) other = sceUltReaderWriterLockUnlockRead(&rwlock);
    });
    WaitUntil(started);
    Settle();
    CHECK(!read.load());
    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Busy);
    CHECK(sceUltReaderWriterLockUnlockWrite(&rwlock) == Ok);
    reader.join();
    CHECK(read.load() && other == Ok);
    CHECK(sceUltReaderWriterLockTryLockWrite(&rwlock) == Ok && sceUltReaderWriterLockUnlockWrite(&rwlock) == Ok);
    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Ok);
}

void ReaderWriterPool() {
    Object pool{};
    Object rwlock{};
    std::uint8_t workArea[2048];
    CHECK(_sceUltWaitingQueueResourcePoolCreate(&pool, "pool", 2, 2, workArea, nullptr) == Ok);
    CHECK(sceUltReaderWriterLockCreate(&rwlock, "pooled", &pool, nullptr, 0) == Ok);
    CHECK(sceUltReaderWriterLockLockWrite(&rwlock) == Ok);
    std::atomic<bool> started{false};
    std::atomic<int> other{0};
    std::thread reader([&] {
        started = true;
        other = sceUltReaderWriterLockLockRead(&rwlock);
        if (other == Ok) other = sceUltReaderWriterLockUnlockRead(&rwlock);
    });
    WaitUntil(started);
    Settle();
    CHECK(sceUltWaitingQueueResourcePoolDestroy(&pool) == Busy);
    CHECK(sceUltReaderWriterLockUnlockWrite(&rwlock) == Ok);
    reader.join();
    CHECK(other == Ok);
    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Ok);
    CHECK(sceUltWaitingQueueResourcePoolDestroy(&pool) == Ok);
}

void ReaderWriterFinalize() {
    Object rwlock{};
    CHECK(sceUltReaderWriterLockCreate(&rwlock, "finalize", nullptr, nullptr, 0) == Ok);
    CHECK(sceUltReaderWriterLockLockWrite(&rwlock) == Ok);
    std::atomic<bool> started{false};
    std::atomic<int> other{0};
    std::thread waiter([&] {
        started = true;
        other = sceUltReaderWriterLockLockWrite(&rwlock);
    });
    WaitUntil(started);
    Settle();
    CHECK(sceUltFinalize() == Ok);
    waiter.join();
    CHECK(other == State);
    CHECK(sceUltReaderWriterLockUnlockWrite(&rwlock) == State);
    CHECK(sceUltInitialize() == Ok);
}

void ReaderWriterUnderscored() {
    Object pool{};
    Object rwlock{};
    std::memset(&rwlock, 0x5a, sizeof(rwlock));
    alignas(UltOptParam) std::uint8_t optBytes[128];
    auto* optParam = reinterpret_cast<UltOptParam*>(optBytes);
    std::uint8_t workArea[2048];
    CHECK(_sceUltReaderWriterLockOptParamInitialize(optParam, 0) == Ok);
    CHECK(_sceUltReaderWriterLockCreate(nullptr, "underscored", nullptr, optParam, 0) == Null);
    CHECK(_sceUltReaderWriterLockCreate(&rwlock, "underscored", &pool, optParam, 0) == Invalid);
    for (const auto byte : rwlock.bytes) CHECK(byte == 0x5a);
    CHECK(_sceUltWaitingQueueResourcePoolCreate(&pool, "pool", 2, 2, workArea, nullptr) == Ok);
    CHECK(_sceUltReaderWriterLockCreate(&rwlock, "underscored", &pool, optParam, 0) == Ok);
    for (const auto byte : rwlock.bytes) CHECK(byte == 0);
    CHECK(_sceUltReaderWriterLockCreate(&rwlock, "underscored", &pool, optParam, 0) == State);
    CHECK(sceUltReaderWriterLockLockRead(&rwlock) == Ok);
    CHECK(sceUltReaderWriterLockTryLockWrite(&rwlock) == Busy);
    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Busy);
    CHECK(sceUltReaderWriterLockUnlockRead(&rwlock) == Ok);
    CHECK(sceUltReaderWriterLockLockWrite(&rwlock) == Ok);
    CHECK(sceUltReaderWriterLockUnlockWrite(&rwlock) == Ok);
    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Ok);
    CHECK(sceUltWaitingQueueResourcePoolDestroy(&pool) == Ok);
}

struct alignas(8) UlthreadObject {
    std::uint8_t bytes[512];
};

struct alignas(8) UlthreadRuntimeObject {
    std::uint8_t bytes[4096];
};

std::atomic<int> gUnwritableSelf{0};
std::atomic<int> gUnwritableSelfErrno{0};
std::atomic<void*> gSelf{nullptr};
std::atomic<int> gYield{-1};
std::atomic<bool> gPastExit{false};
std::atomic<bool> gRelease{false};

std::int32_t APS5_VABI ExitingEntry(std::uint64_t status) {
    void* self = nullptr;
    errno = 71;
    gUnwritableSelf = sceUltUlthreadGetSelf(reinterpret_cast<void**>(0x10));
    gUnwritableSelfErrno = errno;
    if (sceUltUlthreadGetSelf(&self) == Ok) gSelf = self;
    gYield = sceUltUlthreadYield();
    sceUltUlthreadExit(static_cast<std::int32_t>(status));

    gPastExit = true;
    return -1;
}

std::int32_t APS5_VABI WaitingEntry(std::uint64_t) {
    WaitUntil(gRelease);
    return 0;
}

void Ulthreads() {
    void* self = &gSelf;
    CHECK(sceUltUlthreadGetSelf(nullptr) == Null);
    CHECK(sceUltUlthreadGetSelf(&self) == State && self == &gSelf);
    CHECK(sceUltUlthreadYield() == State);
    CHECK(sceUltUlthreadExit(1) == State);
    std::vector<std::uint8_t> workArea(sceUltUlthreadRuntimeGetWorkAreaSize(2, 1));
    UlthreadRuntimeObject runtime{};
    CHECK(sceUltUlthreadRuntimeCreate(&runtime, "runtime", 2, 1, workArea.data(), nullptr, 0) == Ok);
    UlthreadObject first{};
    std::uint8_t context[4096];
    CHECK(sceUltUlthreadCreate(&first, "exits", ExitingEntry, 42, context, sizeof(context), &runtime, nullptr, 0) == Ok);
    UltUlthreadInfo threadQueryInfo{};
    CHECK(sceUltGetUlthreadInfo(&first, &threadQueryInfo) == Ok);
    CHECK(std::strcmp(threadQueryInfo.name, "exits") == 0);
    errno = 71;
    CHECK(sceUltGetUlthreadInfo(&first, reinterpret_cast<UltUlthreadInfo*>(0x10)) == Null);
    CHECK(errno == 71);
    std::int32_t status = 0;
    CHECK(sceUltUlthreadJoin(&first, &status) == Ok);
    CHECK(status == 42 && gSelf.load() == &first && gYield.load() == Ok && !gPastExit.load());
    CHECK(gUnwritableSelf.load() == Null && gUnwritableSelfErrno.load() == 71);
    UlthreadObject second{};
    gSelf = nullptr;
    CHECK(sceUltUlthreadCreate(&second, "tryjoin", ExitingEntry, 7, context, sizeof(context), &runtime, nullptr, 0) == Ok);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    int joined = Again;
    while (joined == Again && std::chrono::steady_clock::now() < deadline) {
        joined = sceUltUlthreadTryJoin(&second, &status);
        if (joined == Again) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(joined == Ok && status == 7 && gSelf.load() == &second);
    UlthreadObject waiting{};
    CHECK(sceUltUlthreadCreate(&waiting, "waits", WaitingEntry, 0, context, sizeof(context), &runtime, nullptr, 0) == Ok);
    UltUlthreadRuntimeInfo runtimeInfo{};
    errno = 71;
    CHECK(sceUltGetUlthreadRuntimeInfo(&runtime, &runtimeInfo, reinterpret_cast<void**>(0x10), 1, nullptr, 0) == Null);
    CHECK(errno == 71);
    void* active[1]{};
    CHECK(sceUltGetUlthreadRuntimeInfo(&runtime, &runtimeInfo, active, 1, nullptr, 0) == Ok);
    CHECK(runtimeInfo.activeUlthreads == 1 && active[0] == &waiting);
    gRelease = true;
    CHECK(sceUltUlthreadJoin(&waiting, &status) == Ok && status == 0);
    CHECK(sceUltUlthreadRuntimeDestroy(&runtime) == Ok);

    struct GuardedBuffer {
        void* base = nullptr;
        std::size_t pageSize = 4096u;
        std::size_t totalBytes = 0;

        explicit GuardedBuffer(const void* firstPageBytes, std::size_t size, bool twoPages, bool readOnlyFirstPage) {
#ifdef _WIN32
            SYSTEM_INFO sysInfo{};
            GetSystemInfo(&sysInfo);
            if (sysInfo.dwPageSize != 0) pageSize = sysInfo.dwPageSize;
            totalBytes = twoPages ? pageSize * 2 : pageSize;
            base = VirtualAlloc(nullptr, totalBytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
            CHECK(base != nullptr);
#else
            const long sysPage = sysconf(_SC_PAGESIZE);
            if (sysPage > 0) pageSize = static_cast<std::size_t>(sysPage);
            totalBytes = twoPages ? pageSize * 2 : pageSize;
            base = mmap(nullptr, totalBytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            CHECK(base != MAP_FAILED);
#endif
            if (firstPageBytes != nullptr && size != 0) std::memcpy(base, firstPageBytes, size);
            if (readOnlyFirstPage) ProtectReadOnly(0);
        }

        void ProtectReadOnly(std::size_t pageIndex) {
            void* target = static_cast<std::uint8_t*>(base) + pageIndex * pageSize;
#ifdef _WIN32
            DWORD oldProtect = 0;
            CHECK(VirtualProtect(target, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
            CHECK(mprotect(target, pageSize, PROT_READ) == 0);
#endif
        }

        ~GuardedBuffer() {
            if (base == nullptr) return;
#ifdef _WIN32
            VirtualFree(base, 0, MEM_RELEASE);
#else
            munmap(base, totalBytes);
#endif
        }
    };

    gRelease = false;
    UlthreadRuntimeObject zeroWorkerRt{};
    CHECK(sceUltUlthreadRuntimeCreate(&zeroWorkerRt, "zero-workers", 2, 0, nullptr, nullptr, 0) == Ok);
    UlthreadObject activeOne{};
    UlthreadObject activeTwo{};
    CHECK(sceUltUlthreadCreate(&activeOne, "active-one", WaitingEntry, 0, context, sizeof(context), &zeroWorkerRt, nullptr, 0) == Ok);
    CHECK(sceUltUlthreadCreate(&activeTwo, "active-two", WaitingEntry, 0, context, sizeof(context), &zeroWorkerRt, nullptr, 0) == Ok);

    Pthread workerHandles[2]{};
    std::memset(workerHandles, 0xCC, sizeof(workerHandles));
    Pthread savedWorkers[2]{};
    std::memcpy(savedWorkers, workerHandles, sizeof(savedWorkers));
    void* activePair[2]{};
    std::memset(activePair, 0xAA, sizeof(activePair));
    void* savedPair[2]{};
    std::memcpy(savedPair, activePair, sizeof(savedPair));
    UltUlthreadRuntimeInfo probeInfo{};
    std::memset(&probeInfo, 0x55, sizeof(probeInfo));
    const UltUlthreadRuntimeInfo expectedProbe = probeInfo;

    errno = 71;
    CHECK(sceUltGetUlthreadRuntimeInfo(&zeroWorkerRt, &probeInfo, activePair, 2, workerHandles, 2) == Ok && errno == 71);
    CHECK(probeInfo.workerThreads == 0 && probeInfo.activeUlthreads == 2);
    CHECK(std::memcmp(workerHandles, savedWorkers, sizeof(savedWorkers)) == 0);
    CHECK((activePair[0] == &activeOne && activePair[1] == &activeTwo) || (activePair[0] == &activeTwo && activePair[1] == &activeOne));

    std::memcpy(activePair, savedPair, sizeof(savedPair));
    errno = 71;
    CHECK(sceUltGetUlthreadRuntimeInfo(&zeroWorkerRt, reinterpret_cast<UltUlthreadRuntimeInfo*>(0x10), activePair, 2, nullptr, 0) == Null && errno == 71);
    CHECK(std::memcmp(activePair, savedPair, sizeof(savedPair)) == 0);

    UltUlthreadRuntimeInfo sentinelInfo{};
    std::memset(&sentinelInfo, 0x77, sizeof(sentinelInfo));
    GuardedBuffer roInfo(&sentinelInfo, sizeof(sentinelInfo), false, true);
    errno = 71;
    CHECK(sceUltGetUlthreadRuntimeInfo(&zeroWorkerRt, static_cast<UltUlthreadRuntimeInfo*>(roInfo.base), activePair, 2, nullptr, 0) == Null && errno == 71);
    CHECK(std::memcmp(roInfo.base, &sentinelInfo, sizeof(sentinelInfo)) == 0);
    CHECK(std::memcmp(activePair, savedPair, sizeof(savedPair)) == 0);

    std::memcpy(&probeInfo, &expectedProbe, sizeof(probeInfo));
    errno = 71;
    CHECK(sceUltGetUlthreadRuntimeInfo(&zeroWorkerRt, &probeInfo, reinterpret_cast<void**>(0x10), 2, nullptr, 0) == Null && errno == 71);
    CHECK(std::memcmp(&probeInfo, &expectedProbe, sizeof(probeInfo)) == 0);

    void* sentinelSlot[2]{reinterpret_cast<void*>(std::uintptr_t{0x12345678u}), reinterpret_cast<void*>(std::uintptr_t{0x9abcdef0u})};
    GuardedBuffer roArray(sentinelSlot, sizeof(sentinelSlot), false, true);
    errno = 71;
    CHECK(sceUltGetUlthreadRuntimeInfo(&zeroWorkerRt, &probeInfo, static_cast<void**>(roArray.base), 2, nullptr, 0) == Null && errno == 71);
    CHECK(std::memcmp(&probeInfo, &expectedProbe, sizeof(probeInfo)) == 0);
    CHECK(std::memcmp(roArray.base, sentinelSlot, sizeof(sentinelSlot)) == 0);

    GuardedBuffer straddlingArray(nullptr, 0, true, false);
    auto** straddling = reinterpret_cast<void**>(static_cast<std::uint8_t*>(straddlingArray.base) + straddlingArray.pageSize - sizeof(void*));
    straddling[0] = sentinelSlot[0];
    std::memcpy(static_cast<std::uint8_t*>(straddlingArray.base) + straddlingArray.pageSize, &sentinelSlot[1], sizeof(void*));
    straddlingArray.ProtectReadOnly(1);
    std::memcpy(&probeInfo, &expectedProbe, sizeof(probeInfo));
    errno = 71;
    CHECK(sceUltGetUlthreadRuntimeInfo(&zeroWorkerRt, &probeInfo, straddling, 2, nullptr, 0) == Null && errno == 71);
    CHECK(std::memcmp(&probeInfo, &expectedProbe, sizeof(probeInfo)) == 0);

    std::memcpy(activePair, savedPair, sizeof(savedPair));
    CHECK(sceUltGetUlthreadRuntimeInfo(&zeroWorkerRt, &probeInfo, activePair, 1, nullptr, 0) == Ok);
    CHECK(probeInfo.activeUlthreads == 2);
    CHECK(activePair[0] == &activeOne || activePair[0] == &activeTwo);
    CHECK(activePair[1] == savedPair[1]);

    gRelease = true;
    CHECK(sceUltUlthreadJoin(&activeOne, &status) == Ok && status == 0);
    CHECK(sceUltUlthreadJoin(&activeTwo, &status) == Ok && status == 0);
    CHECK(sceUltUlthreadRuntimeDestroy(&zeroWorkerRt) == Ok);
}

std::atomic<bool> gOwnerStage{false};
std::atomic<bool> gOwnerRelease{false};
void* gOwnerMutex = nullptr;
void* gOwnerLock = nullptr;

std::int32_t APS5_VABI OwningEntry(std::uint64_t) {
    if (sceUltMutexLock(gOwnerMutex) != Ok) return 1;
    if (sceUltReaderWriterLockLockWrite(gOwnerLock) != Ok) return 2;
    gOwnerStage = true;
    WaitUntil(gOwnerRelease);
    if (sceUltReaderWriterLockUnlockWrite(gOwnerLock) != Ok) return 3;
    if (sceUltMutexUnlock(gOwnerMutex) != Ok) return 4;
    return 0;
}

void LockOwners() {
    Object mutex{};
    Object rwlock{};
    CHECK(sceUltMutexCreate(&mutex, "owned-mutex", nullptr, nullptr, 0) == Ok);
    CHECK(sceUltReaderWriterLockCreate(&rwlock, "owned-rwlock", nullptr, nullptr, 0) == Ok);
    gOwnerMutex = &mutex;
    gOwnerLock = &rwlock;
    std::vector<std::uint8_t> workArea(sceUltUlthreadRuntimeGetWorkAreaSize(2, 1));
    UlthreadRuntimeObject runtime{};
    CHECK(sceUltUlthreadRuntimeCreate(&runtime, "owner-runtime", 2, 1, workArea.data(), nullptr, 0) == Ok);
    UlthreadObject thread{};
    std::uint8_t context[4096];
    CHECK(sceUltUlthreadCreate(&thread, "owner-ulthread", OwningEntry, 0, context, sizeof(context), &runtime, nullptr, 0) == Ok);
    WaitUntil(gOwnerStage);
    void* nameWord = nullptr;
    std::memcpy(&nameWord, "owner-ul", sizeof(nameWord));
    UltMutexInfo mutexInfo{};
    CHECK(sceUltGetMutexInfo(&mutex, &mutexInfo, nullptr, 0) == Ok);
    CHECK(mutexInfo.ownerType == 2 && mutexInfo.owner == nameWord && mutexInfo.lockCount == 0);
    UltReaderWriterLockInfo lockInfo{};
    CHECK(sceUltGetReaderWriterLockInfo(&rwlock, &lockInfo, nullptr, 0) == Ok);
    CHECK(lockInfo.lockType == 2 && lockInfo.ownerType == 2 && lockInfo.owner == nameWord);
    gOwnerRelease = true;
    std::int32_t status = -1;
    CHECK(sceUltUlthreadJoin(&thread, &status) == Ok && status == 0);
    CHECK(sceUltGetMutexInfo(&mutex, &mutexInfo, nullptr, 0) == Ok && mutexInfo.ownerType == 0 && mutexInfo.owner == nullptr);

    UlthreadObject shortName{};
    gOwnerStage = false;
    gOwnerRelease = false;
    CHECK(sceUltUlthreadCreate(&shortName, "ab", OwningEntry, 0, context, sizeof(context), &runtime, nullptr, 0) == Ok);
    WaitUntil(gOwnerStage);
    const char padded[8] = {'a', 'b'};
    std::memcpy(&nameWord, padded, sizeof(nameWord));
    CHECK(sceUltGetMutexInfo(&mutex, &mutexInfo, nullptr, 0) == Ok && mutexInfo.ownerType == 2 && mutexInfo.owner == nameWord);
    gOwnerRelease = true;
    CHECK(sceUltUlthreadJoin(&shortName, &status) == Ok && status == 0);
    CHECK(sceUltUlthreadRuntimeDestroy(&runtime) == Ok);
    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Ok);
    CHECK(sceUltMutexDestroy(&mutex) == Ok);
}

void* CurrentThreadId() {
    std::uintptr_t id;
    const auto self = scePthreadSelf();
    std::memcpy(&id, self, sizeof(id));
    return reinterpret_cast<void*>(id);
}

template<typename TInfo, typename TQuery>
void CheckUnsupportedInfo(TQuery query, void* object, std::uint32_t capacity = 4) {
    TInfo info;
    std::memset(&info, 0xEE, sizeof(info));
    UltWaitingThreadInfo waiters[4];
    std::memset(waiters, 0xAA, sizeof(waiters));
    for (auto& waiter : waiters) waiter.size = sizeof(UltWaitingThreadInfo);
    std::uint8_t savedWaiters[sizeof(waiters)];
    std::memcpy(savedWaiters, waiters, sizeof(waiters));
    bool threw = false;
    try {
        query(object, &info, waiters, capacity);
    } catch (const std::runtime_error&) {
        threw = true;
    }
    CHECK(threw);
    const auto* bytes = reinterpret_cast<const std::uint8_t*>(&info);
    for (std::size_t index = 0; index < sizeof(info); ++index) CHECK(bytes[index] == 0xEE);
    CHECK(std::memcmp(waiters, savedWaiters, sizeof(waiters)) == 0);
}

template<typename TInfo, typename TQuery>
void CheckWaiterRecord(TQuery query, void* object, std::int32_t waitValue) {
    TInfo info;
    std::memset(&info, 0xEE, sizeof(info));
    UltWaitingThreadInfo waiter;
    std::memset(&waiter, 0xAA, sizeof(waiter));
    waiter.size = sizeof(UltWaitingThreadInfo);
    CHECK(query(object, &info, &waiter, 1) == Ok);
    CHECK(info.size == sizeof(TInfo));
    CHECK(waiter.size == sizeof(UltWaitingThreadInfo));
    CHECK(waiter.thread != nullptr && waiter.threadType == 1 && waiter.waitValue == waitValue);
}

template<typename TInfo, typename TQuery>
void CheckWaitingRecordSizes(TQuery query, void* object) {
    TInfo info;
    UltWaitingThreadInfo waiters[4];
    for (std::size_t invalid = 0; invalid < 4; ++invalid) {
        for (const std::uint64_t size : {std::uint64_t{0}, std::uint64_t{63}, std::uint64_t{65}, UINT64_MAX}) {
            std::memset(&info, 0xEE, sizeof(info));
            std::memset(waiters, 0xAA, sizeof(waiters));
            for (auto& waiter : waiters) waiter.size = sizeof(UltWaitingThreadInfo);
            waiters[invalid].size = size;
            std::uint8_t savedWaiters[sizeof(waiters)];
            std::memcpy(savedWaiters, waiters, sizeof(waiters));
            CHECK(query(object, &info, waiters, 4) == Invalid);
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(&info);
            for (std::size_t index = 0; index < sizeof(info); ++index) CHECK(bytes[index] == 0xEE);
            CHECK(std::memcmp(waiters, savedWaiters, sizeof(waiters)) == 0);
        }
    }
    CHECK(query(object, &info, waiters, 0) == Ok);
    for (auto& waiter : waiters) waiter.size = sizeof(UltWaitingThreadInfo);
    std::uint8_t savedWaiters[sizeof(waiters)];
    std::memcpy(savedWaiters, waiters, sizeof(waiters));
    CHECK(query(object, &info, waiters, 4) == Ok);
    CHECK(std::memcmp(waiters, savedWaiters, sizeof(waiters)) == 0);
}

void GetInfoTests() {
    alignas(8) std::uint8_t dummy[512]{};
    alignas(8) std::uint8_t poolObj[256]{};
    alignas(8) std::uint8_t mutexObj[256]{};
    alignas(8) std::uint8_t condObj[256]{};
    alignas(8) std::uint8_t semObj[256]{};
    alignas(8) std::uint8_t rwObj[256]{};
    alignas(8) std::uint8_t dataPoolObj[512]{};
    alignas(8) std::uint8_t queueObj[512]{};
    alignas(8) std::uint8_t rtObj[4096]{};

    UltMutexInfo mutexInfo{};
    UltConditionVariableInfo condInfo{};
    UltSemaphoreInfo semInfo{};
    UltReaderWriterLockInfo rwInfo{};
    UltWaitingQueueResourcePoolInfo poolInfo{};
    UltQueueDataResourcePoolInfo dataPoolInfo{};
    UltQueueInfo queueInfo{};
    UltUlthreadRuntimeInfo rtInfo{};
    UltUlthreadInfo threadInfo{};
    UltWaitingThreadInfo waitThreads[4]{};
    for (auto& waiter : waitThreads) waiter.size = sizeof(UltWaitingThreadInfo);

    CHECK(sceUltGetMutexInfo(nullptr, nullptr, nullptr, 0) == Null);
    CHECK(sceUltGetMutexInfo(mutexObj, nullptr, nullptr, 0) == Null);
    CHECK(sceUltGetMutexInfo(nullptr, &mutexInfo, nullptr, 0) == Null);
    CHECK(sceUltGetMutexInfo(mutexObj, &mutexInfo, nullptr, 1) == Null);
    CHECK(sceUltGetConditionVariableInfo(nullptr, nullptr, nullptr, 0) == Null);
    CHECK(sceUltGetSemaphoreInfo(nullptr, nullptr, nullptr, 0) == Null);
    CHECK(sceUltGetReaderWriterLockInfo(nullptr, nullptr, nullptr, 0) == Null);
    CHECK(sceUltGetQueueInfo(nullptr, nullptr, nullptr, 0) == Null);
    CHECK(sceUltGetWaitingQueueResourcePoolInfo(nullptr, nullptr) == Null);
    CHECK(sceUltGetQueueDataResourcePoolInfo(nullptr, nullptr) == Null);
    CHECK(sceUltGetUlthreadInfo(nullptr, nullptr) == Null);
    CHECK(sceUltGetUlthreadRuntimeInfo(nullptr, nullptr, nullptr, 0, nullptr, 0) == Null);
    CHECK(sceUltGetUlthreadRuntimeInfo(nullptr, &rtInfo, nullptr, 1, nullptr, 0) == Null);
    CHECK(sceUltGetUlthreadRuntimeInfo(nullptr, &rtInfo, nullptr, 0, nullptr, 1) == Null);

    CHECK(sceUltGetMutexInfo(dummy, &mutexInfo, nullptr, 0) == State);
    CHECK(sceUltGetConditionVariableInfo(dummy, &condInfo, nullptr, 0) == State);
    CHECK(sceUltGetSemaphoreInfo(dummy, &semInfo, nullptr, 0) == State);
    CHECK(sceUltGetReaderWriterLockInfo(dummy, &rwInfo, nullptr, 0) == State);
    CHECK(sceUltGetWaitingQueueResourcePoolInfo(dummy, &poolInfo) == State);
    CHECK(sceUltGetQueueDataResourcePoolInfo(dummy, &dataPoolInfo) == State);
    CHECK(sceUltGetQueueInfo(dummy, &queueInfo, nullptr, 0) == State);
    CHECK(sceUltGetUlthreadInfo(dummy, &threadInfo) == State);
    CHECK(sceUltGetUlthreadRuntimeInfo(dummy, &rtInfo, nullptr, 0, nullptr, 0) == State);
    Pthread dummyWorkers[2]{};
    CHECK(sceUltGetUlthreadRuntimeInfo(dummy, &rtInfo, nullptr, 0, dummyWorkers, 2) == State);

    CHECK(sceUltWaitingQueueResourcePoolCreate(poolObj, "test-pool", 4, 4, nullptr, nullptr, 0) == Ok);
    CHECK(sceUltGetWaitingQueueResourcePoolInfo(poolObj, &poolInfo) == Ok);
    errno = 71;
    CHECK(sceUltGetWaitingQueueResourcePoolInfo(poolObj, reinterpret_cast<UltWaitingQueueResourcePoolInfo*>(0x10)) == Null);
    CHECK(errno == 71);
    CHECK(poolInfo.size == sizeof(UltWaitingQueueResourcePoolInfo));
    CHECK(poolInfo.object == poolObj);
    CHECK(std::strcmp(poolInfo.name, "test-pool") == 0);
    CHECK(poolInfo.maxThreads == 4);
    CHECK(poolInfo.maxSyncObjects == 4);

    CHECK(sceUltMutexCreate(mutexObj, "test-mutex", poolObj, nullptr, 0) == Ok);
    CHECK(sceUltGetMutexInfo(mutexObj, &mutexInfo, waitThreads, 4) == Ok);
    errno = 71;
    CHECK(sceUltGetMutexInfo(mutexObj, reinterpret_cast<UltMutexInfo*>(0x10), waitThreads, 4) == Null);
    CHECK(errno == 71);
    CHECK(sceUltGetMutexInfo(mutexObj, &mutexInfo, reinterpret_cast<UltWaitingThreadInfo*>(0x10), 4) == Null);
    CHECK(errno == 71);
    CHECK(mutexInfo.size == sizeof(UltMutexInfo));
    CHECK(mutexInfo.object == mutexObj);
    CHECK(std::strcmp(mutexInfo.name, "test-mutex") == 0);
    CHECK(mutexInfo.waitingQueuePool == poolObj);
    CHECK(mutexInfo.lockCount == 0);
    CHECK(mutexInfo.waitingThreads == 0);
    CHECK(mutexInfo.owner == nullptr && mutexInfo.ownerType == 0);
    CheckWaitingRecordSizes<UltMutexInfo>(sceUltGetMutexInfo, mutexObj);

    CHECK(sceUltMutexLock(mutexObj) == Ok);
    CHECK(sceUltGetMutexInfo(mutexObj, &mutexInfo, nullptr, 0) == Ok);
    CHECK(mutexInfo.lockCount == 0);
    const auto owner = CurrentThreadId();
    CHECK(owner != nullptr && mutexInfo.owner == owner && mutexInfo.ownerType == 1);
    std::thread([&] {
        CHECK(CurrentThreadId() != owner);
        UltMutexInfo held{};
        CHECK(sceUltGetMutexInfo(mutexObj, &held, nullptr, 0) == Ok);
        CHECK(held.owner == owner && held.ownerType == 1 && held.lockCount == 0);
    }).join();
    CHECK(sceUltMutexUnlock(mutexObj) == Ok);
    CHECK(sceUltGetMutexInfo(mutexObj, &mutexInfo, nullptr, 0) == Ok);
    CHECK(mutexInfo.owner == nullptr && mutexInfo.ownerType == 0 && mutexInfo.lockCount == 0);

    Object recursiveMutex{};
    UltMutexOptParam recursiveOptions{};
    recursiveOptions.attribute = 1;
    CHECK(sceUltMutexCreate(&recursiveMutex, "recursive-info", poolObj, &recursiveOptions, 0) == Ok);
    CHECK(sceUltMutexLock(&recursiveMutex) == Ok);
    UltMutexInfo recursiveInfo{};
    CHECK(sceUltGetMutexInfo(&recursiveMutex, &recursiveInfo, nullptr, 0) == Ok);
    CHECK(recursiveInfo.lockCount == 1 && recursiveInfo.attributes == 1 && recursiveInfo.owner == owner && recursiveInfo.ownerType == 1);
    CHECK(sceUltMutexLock(&recursiveMutex) == Ok && sceUltMutexTryLock(&recursiveMutex) == Ok);
    CHECK(sceUltGetMutexInfo(&recursiveMutex, &recursiveInfo, nullptr, 0) == Ok && recursiveInfo.lockCount == 3);
    CHECK(sceUltMutexUnlock(&recursiveMutex) == Ok && sceUltMutexUnlock(&recursiveMutex) == Ok);
    CHECK(sceUltGetMutexInfo(&recursiveMutex, &recursiveInfo, nullptr, 0) == Ok && recursiveInfo.lockCount == 1);
    CHECK(sceUltMutexUnlock(&recursiveMutex) == Ok);
    CHECK(sceUltGetMutexInfo(&recursiveMutex, &recursiveInfo, nullptr, 0) == Ok);
    CHECK(recursiveInfo.lockCount == 0 && recursiveInfo.owner == nullptr && recursiveInfo.ownerType == 0);
    CHECK(sceUltMutexDestroy(&recursiveMutex) == Ok);

    Object highBitMutex{};
    UltMutexOptParam highBitOptions{};
    highBitOptions.attribute = 2;
    CHECK(sceUltMutexCreate(&highBitMutex, "high-bit", poolObj, &highBitOptions, 0) == Ok);
    CHECK(sceUltMutexLock(&highBitMutex) == Ok);
    CHECK(sceUltMutexLock(&highBitMutex) == State && sceUltMutexTryLock(&highBitMutex) == State);
    CHECK(sceUltGetMutexInfo(&highBitMutex, &recursiveInfo, nullptr, 0) == Ok);
    CHECK(recursiveInfo.lockCount == 0 && recursiveInfo.attributes == 2 && recursiveInfo.ownerType == 1);
    CHECK(sceUltMutexUnlock(&highBitMutex) == Ok && sceUltMutexUnlock(&highBitMutex) == Permission);
    CHECK(sceUltMutexDestroy(&highBitMutex) == Ok);

    CHECK(sceUltConditionVariableCreate(condObj, "test-cnd", mutexObj, nullptr, 0) == Ok);
    CHECK(sceUltGetConditionVariableInfo(condObj, &condInfo, waitThreads, 4) == Ok);
    errno = 71;
    CHECK(sceUltGetConditionVariableInfo(condObj, reinterpret_cast<UltConditionVariableInfo*>(0x10), waitThreads, 4) == Null);
    CHECK(errno == 71);
    CHECK(condInfo.size == sizeof(UltConditionVariableInfo));
    CHECK(condInfo.object == condObj);
    CHECK(condInfo.mutex == mutexObj);
    CHECK(std::strcmp(condInfo.name, "test-cnd") == 0);
    CHECK(condInfo.waitingThreads == 0);

    CHECK(sceUltSemaphoreCreate(semObj, "test-sem", 3, poolObj, nullptr, 0) == Ok);
    CHECK(sceUltGetSemaphoreInfo(semObj, &semInfo, waitThreads, 4) == Ok);
    CHECK(semInfo.size == sizeof(UltSemaphoreInfo));
    CHECK(semInfo.object == semObj);
    CHECK(std::strcmp(semInfo.name, "test-sem") == 0);
    CHECK(semInfo.waitingQueuePool == poolObj);
    CHECK(semInfo.resources == 3);
    errno = 71;
    CHECK(sceUltGetSemaphoreInfo(semObj, reinterpret_cast<UltSemaphoreInfo*>(0x10), waitThreads, 4) == Null);
    CHECK(errno == 71);

    CHECK(sceUltReaderWriterLockCreate(rwObj, "test-rw", poolObj, nullptr, 0) == Ok);
    CHECK(sceUltGetReaderWriterLockInfo(rwObj, &rwInfo, waitThreads, 4) == Ok);
    errno = 71;
    CHECK(sceUltGetReaderWriterLockInfo(rwObj, reinterpret_cast<UltReaderWriterLockInfo*>(0x10), waitThreads, 4) == Null);
    CHECK(errno == 71);
    CHECK(sceUltGetReaderWriterLockInfo(rwObj, &rwInfo, reinterpret_cast<UltWaitingThreadInfo*>(0x10), 4) == Null);
    CHECK(errno == 71);
    CHECK(rwInfo.size == sizeof(UltReaderWriterLockInfo));
    CHECK(rwInfo.object == rwObj);
    CHECK(std::strcmp(rwInfo.name, "test-rw") == 0);
    CHECK(rwInfo.waitingQueuePool == poolObj);
    CHECK(rwInfo.readers == 0);
    CHECK(rwInfo.lockType == 0);
    CHECK(rwInfo.owner == nullptr && rwInfo.ownerType == 0);
    CheckWaitingRecordSizes<UltReaderWriterLockInfo>(sceUltGetReaderWriterLockInfo, rwObj);

    CHECK(sceUltReaderWriterLockLockRead(rwObj) == Ok);
    CHECK(sceUltGetReaderWriterLockInfo(rwObj, &rwInfo, nullptr, 0) == Ok);
    CHECK(rwInfo.readers == 1);
    CHECK(rwInfo.lockType == 1);
    CHECK(rwInfo.owner == nullptr && rwInfo.ownerType == 0);
    CHECK(sceUltReaderWriterLockLockRead(rwObj) == Ok);
    CHECK(sceUltGetReaderWriterLockInfo(rwObj, &rwInfo, nullptr, 0) == Ok);
    CHECK(rwInfo.lockType == 1 && rwInfo.readers == 2 && rwInfo.owner == nullptr && rwInfo.ownerType == 0);
    CHECK(sceUltReaderWriterLockUnlockRead(rwObj) == Ok);
    CHECK(sceUltReaderWriterLockUnlockRead(rwObj) == Ok);
    CHECK(sceUltGetReaderWriterLockInfo(rwObj, &rwInfo, nullptr, 0) == Ok);
    CHECK(rwInfo.lockType == 0 && rwInfo.readers == 0 && rwInfo.owner == nullptr && rwInfo.ownerType == 0);
    for (const auto writeLock : {sceUltReaderWriterLockLockWrite, sceUltReaderWriterLockTryLockWrite}) {
        CHECK(writeLock(rwObj) == Ok);
        std::thread([&] {
            UltReaderWriterLockInfo held{};
            CHECK(sceUltGetReaderWriterLockInfo(rwObj, &held, nullptr, 0) == Ok);
            CHECK(held.lockType == 2 && held.readers == 0 && held.owner == owner && held.ownerType == 1);
        }).join();
        CHECK(sceUltReaderWriterLockUnlockWrite(rwObj) == Ok);
        CHECK(sceUltGetReaderWriterLockInfo(rwObj, &rwInfo, nullptr, 0) == Ok);
        CHECK(rwInfo.lockType == 0 && rwInfo.owner == nullptr && rwInfo.ownerType == 0);
    }

    CHECK(sceUltQueueDataResourcePoolCreate(dataPoolObj, "test-datapool", 8, 64, 2, poolObj, nullptr, nullptr, 0) == Ok);
    CHECK(sceUltGetQueueDataResourcePoolInfo(dataPoolObj, &dataPoolInfo) == Ok);
    errno = 71;
    CHECK(sceUltGetQueueDataResourcePoolInfo(dataPoolObj, reinterpret_cast<UltQueueDataResourcePoolInfo*>(0x10)) == Null);
    CHECK(errno == 71);
    CHECK(dataPoolInfo.size == sizeof(UltQueueDataResourcePoolInfo));
    CHECK(dataPoolInfo.object == dataPoolObj);
    CHECK(std::strcmp(dataPoolInfo.name, "test-datapool") == 0);
    CHECK(dataPoolInfo.waitingQueuePool == poolObj);
    CHECK(dataPoolInfo.dataSize == 64);
    CHECK(dataPoolInfo.maxItems == 8);
    CHECK(dataPoolInfo.availableItems == 8);
    CHECK(dataPoolInfo.maxQueues == 2);

    CHECK(sceUltQueueCreate(queueObj, "test-queue", 64, poolObj, dataPoolObj, nullptr, 0) == Ok);
    CHECK(sceUltGetQueueInfo(queueObj, &queueInfo, waitThreads, 4) == Ok);
    errno = 71;
    CHECK(sceUltGetQueueInfo(queueObj, reinterpret_cast<UltQueueInfo*>(0x10), waitThreads, 4) == Null);
    CHECK(errno == 71);
    CHECK(queueInfo.size == sizeof(UltQueueInfo));
    CHECK(queueInfo.object == queueObj);
    CHECK(std::strcmp(queueInfo.name, "test-queue") == 0);
    CHECK(queueInfo.waitingQueuePool == poolObj);
    CHECK(queueInfo.dataPool == dataPoolObj);
    CHECK(queueInfo.dataSize == 64);
    CHECK(queueInfo.queuedItems == 0);

    std::uint8_t itemData[64]{0x42};
    CHECK(sceUltQueuePush(queueObj, itemData) == Ok);
    CHECK(sceUltGetQueueInfo(queueObj, &queueInfo, nullptr, 0) == Ok);
    CHECK(queueInfo.queuedItems == 1);
    CHECK(sceUltQueuePop(queueObj, itemData) == Ok);
    CHECK(sceUltGetQueueInfo(queueObj, &queueInfo, nullptr, 0) == Ok);
    CHECK(queueInfo.queuedItems == 0);

    CHECK(sceUltUlthreadRuntimeCreate(rtObj, "test-rt", 2, 1, nullptr, nullptr, 0) == Ok);
    void* activeThreads[4]{};
    CHECK(sceUltGetUlthreadRuntimeInfo(rtObj, &rtInfo, activeThreads, 4, nullptr, 0) == Ok);
    errno = 71;
    CHECK(sceUltGetUlthreadRuntimeInfo(rtObj, reinterpret_cast<UltUlthreadRuntimeInfo*>(0x10), nullptr, 0, nullptr, 0) == Null);
    CHECK(errno == 71);
    CHECK(rtInfo.size == sizeof(UltUlthreadRuntimeInfo));
    CHECK(rtInfo.object == rtObj);
    CHECK(std::strcmp(rtInfo.name, "test-rt") == 0);
    CHECK(rtInfo.maxUlthreads == 2);
    CHECK(rtInfo.workerThreads == 1);
    CHECK(rtInfo.activeUlthreads == 0);

    Pthread workerHandles[2]{};
    std::memset(workerHandles, 0xCC, sizeof(workerHandles));
    Pthread savedWorkerHandles[2]{};
    std::memcpy(savedWorkerHandles, workerHandles, sizeof(savedWorkerHandles));
    UltUlthreadRuntimeInfo unsupportedInfo{};
    std::memset(&unsupportedInfo, 0xEE, sizeof(unsupportedInfo));
    const UltUlthreadRuntimeInfo savedUnsupportedInfo = unsupportedInfo;
    void* unsupportedActive[2]{};
    std::memset(unsupportedActive, 0xAA, sizeof(unsupportedActive));
    void* savedUnsupportedActive[2]{};
    std::memcpy(savedUnsupportedActive, unsupportedActive, sizeof(savedUnsupportedActive));
    bool workerQueryThrew = false;
    try {
        sceUltGetUlthreadRuntimeInfo(rtObj, &unsupportedInfo, unsupportedActive, 2, workerHandles, 2);
    } catch (const std::runtime_error&) {
        workerQueryThrew = true;
    }
    CHECK(workerQueryThrew);
    CHECK(std::memcmp(&unsupportedInfo, &savedUnsupportedInfo, sizeof(unsupportedInfo)) == 0);
    CHECK(std::memcmp(unsupportedActive, savedUnsupportedActive, sizeof(unsupportedActive)) == 0);
    CHECK(std::memcmp(workerHandles, savedWorkerHandles, sizeof(savedWorkerHandles)) == 0);

    UltUlthreadRuntimeInfo untouchedInfo{};
    std::memset(&untouchedInfo, 0xEE, sizeof(untouchedInfo));
    CHECK(sceUltGetUlthreadRuntimeInfo(rtObj, &untouchedInfo, nullptr, 0, nullptr, 1) == Null);
    const auto* infoBytes = reinterpret_cast<const std::uint8_t*>(&untouchedInfo);
    for (std::size_t i = 0; i < sizeof(untouchedInfo); ++i) {
        CHECK(infoBytes[i] == 0xEE);
    }

    CHECK(sceUltConditionVariableDestroy(condObj) == Ok);
    CHECK(sceUltMutexDestroy(mutexObj) == Ok);
    CHECK(sceUltSemaphoreDestroy(semObj) == Ok);
    CHECK(sceUltReaderWriterLockDestroy(rwObj) == Ok);
    CHECK(sceUltQueueDestroy(queueObj) == Ok);
    CHECK(sceUltQueueDataResourcePoolDestroy(dataPoolObj) == Ok);
    CHECK(sceUltWaitingQueueResourcePoolDestroy(poolObj) == Ok);
    CHECK(sceUltUlthreadRuntimeDestroy(rtObj) == Ok);
}

void WaitForQueueWaiters(std::uint8_t* queue, UltQueueInfo* info, std::uint32_t pushers, std::uint32_t poppers) {
    for (int attempt = 0; attempt < 4000; ++attempt) {
        CHECK(sceUltGetQueueInfo(queue, info, nullptr, 0) == Ok);
        if (info->waitingPushers == pushers && info->waitingPoppers == poppers) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(false);
}

void QueueWaiters() {
    alignas(8) std::uint8_t poolObj[256]{};
    alignas(8) std::uint8_t dataPoolObj[512]{};
    alignas(8) std::uint8_t queueObj[512]{};
    UltQueueInfo info{};
    UltWaitingThreadInfo waiters[4]{};

    CHECK(sceUltWaitingQueueResourcePoolCreate(poolObj, "waiter-pool", 4, 4, nullptr, nullptr, 0) == Ok);
    CHECK(sceUltQueueDataResourcePoolCreate(dataPoolObj, "waiter-data", 2, 64, 1, poolObj, nullptr, nullptr, 0) == Ok);
    CHECK(sceUltQueueCreate(queueObj, "waiter-queue", 64, poolObj, dataPoolObj, nullptr, 0) == Ok);

    std::uint8_t item[64]{0x11};
    std::uint8_t popped[64]{};

    std::atomic<int> popResult{1};
    std::thread popper([&] { popResult.store(sceUltQueuePop(queueObj, popped)); });
    WaitForQueueWaiters(queueObj, &info, 0, 1);
    CHECK(info.queuedItems == 0);
    std::memset(waiters, 0xAA, sizeof(waiters));
    CheckWaiterRecord<UltQueueInfo>(sceUltGetQueueInfo, queueObj, 1);
    CHECK(sceUltGetQueueInfo(queueObj, &info, waiters, 0) == Ok);
    const auto* waiterBytes = reinterpret_cast<const std::uint8_t*>(waiters);
    for (std::size_t index = 0; index < sizeof(waiters); ++index) CHECK(waiterBytes[index] == 0xAA);
    CHECK(sceUltQueueDestroy(queueObj) == State);
    CHECK(sceUltQueuePush(queueObj, item) == Ok);
    popper.join();
    CHECK(popResult.load() == Ok);
    CHECK(popped[0] == 0x11);
    WaitForQueueWaiters(queueObj, &info, 0, 0);

    CHECK(sceUltQueuePush(queueObj, item) == Ok);
    CHECK(sceUltQueuePush(queueObj, item) == Ok);

    std::atomic<int> pushResult{1};
    std::thread pusher([&] { pushResult.store(sceUltQueuePush(queueObj, item)); });
    WaitForQueueWaiters(queueObj, &info, 1, 0);
    CHECK(info.queuedItems == 2);
    CheckWaiterRecord<UltQueueInfo>(sceUltGetQueueInfo, queueObj, 2);
    CHECK(sceUltGetQueueInfo(queueObj, &info, waiters, 0) == Ok);
    CHECK(info.waitingPushers == 1);
    CHECK(info.waitingPoppers == 0);
    CHECK(sceUltQueuePop(queueObj, popped) == Ok);
    pusher.join();
    CHECK(pushResult.load() == Ok);
    WaitForQueueWaiters(queueObj, &info, 0, 0);
    CHECK(info.queuedItems == 2);

    CHECK(sceUltQueuePop(queueObj, popped) == Ok);
    CHECK(sceUltQueuePop(queueObj, popped) == Ok);
    CHECK(sceUltQueueDestroy(queueObj) == Ok);
    CHECK(sceUltQueueDataResourcePoolDestroy(dataPoolObj) == Ok);
    CHECK(sceUltWaitingQueueResourcePoolDestroy(poolObj) == Ok);
}

template<typename TInfo, typename TQuery>
void WaitForInfoWaiters(TQuery query, void* object) {
    for (int attempt = 0; attempt < 4000; ++attempt) {
        TInfo info{};
        CHECK(query(object, &info, nullptr, 0) == Ok);
        if (info.waitingThreads == 1) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(false);
}

void SemaphoreValidation() {
    Object pool{};
    Object semaphore{};
    Object unknown{};
    CHECK(sceUltWaitingQueueResourcePoolCreate(&pool, "validation-pool", 4, 4, nullptr, nullptr, 0) == Ok);
    CHECK(sceUltSemaphoreCreate(&semaphore, "validation-semaphore", 1, &pool, nullptr, 0) == Ok);
    using Call = decltype(&sceUltSemaphoreAcquire);
    for (const Call call : {sceUltSemaphoreAcquire, sceUltSemaphoreTryAcquire, sceUltSemaphoreRelease}) {
        CHECK(call(nullptr, 0) == Null);
        CHECK(call(semaphore.bytes + 1, 0) == Alignment);
        CHECK(call(&semaphore, 0) == Range);
        CHECK(call(&semaphore, -1) == Range);
        CHECK(call(&unknown, 1) == State);
    }
    CHECK(sceUltSemaphoreTryAcquire(&semaphore, 1) == Ok);
    CHECK(sceUltSemaphoreRelease(&semaphore, 1) == Ok);
    CHECK(sceUltSemaphoreDestroy(&semaphore) == Ok);
    CHECK(sceUltWaitingQueueResourcePoolDestroy(&pool) == Ok);
}

void InfoWaiters() {
    Object pool{};
    Object mutex{};
    Object condition{};
    Object semaphore{};
    Object rwlock{};
    CHECK(sceUltWaitingQueueResourcePoolCreate(&pool, "info-pool", 4, 4, nullptr, nullptr, 0) == Ok);
    CHECK(sceUltMutexCreate(&mutex, "info-mutex", &pool, nullptr, 0) == Ok);
    CHECK(sceUltConditionVariableCreate(&condition, "info-condition", &mutex, nullptr, 0) == Ok);
    CHECK(sceUltSemaphoreCreate(&semaphore, "info-semaphore", 0, &pool, nullptr, 0) == Ok);
    CHECK(sceUltReaderWriterLockCreate(&rwlock, "info-rwlock", &pool, nullptr, 0) == Ok);

    CHECK(sceUltMutexLock(&mutex) == Ok);
    std::thread mutexWaiter([&] {
        CHECK(sceUltMutexLock(&mutex) == Ok);
        CHECK(sceUltMutexUnlock(&mutex) == Ok);
    });
    WaitForInfoWaiters<UltMutexInfo>(sceUltGetMutexInfo, &mutex);
    CheckWaiterRecord<UltMutexInfo>(sceUltGetMutexInfo, &mutex, 0);
    CHECK(sceUltMutexUnlock(&mutex) == Ok);
    mutexWaiter.join();
    UltMutexInfo mutexAfter{};
    CHECK(sceUltGetMutexInfo(&mutex, &mutexAfter, nullptr, 0) == Ok && mutexAfter.waitingThreads == 0);

    std::thread conditionWaiter([&] {
        CHECK(sceUltMutexLock(&mutex) == Ok);
        CHECK(sceUltConditionVariableWait(&condition) == Ok);
        UltMutexInfo info{};
        CHECK(sceUltGetMutexInfo(&mutex, &info, nullptr, 0) == Ok);
        CHECK(info.owner == CurrentThreadId() && info.ownerType == 1);
        CHECK(sceUltMutexUnlock(&mutex) == Ok);
    });
    WaitForInfoWaiters<UltConditionVariableInfo>(sceUltGetConditionVariableInfo, &condition);
    CheckWaiterRecord<UltConditionVariableInfo>(sceUltGetConditionVariableInfo, &condition, 0);
    CHECK(sceUltMutexLock(&mutex) == Ok);
    CHECK(sceUltConditionVariableSignal(&condition) == Ok);
    UltConditionVariableInfo signaled{};
    UltWaitingThreadInfo signaledRecord{};
    std::memset(&signaledRecord, 0xAA, sizeof(signaledRecord));
    signaledRecord.size = sizeof(UltWaitingThreadInfo);
    const UltWaitingThreadInfo poisoned = signaledRecord;
    CHECK(sceUltGetConditionVariableInfo(&condition, &signaled, &signaledRecord, 1) == Ok);
    CHECK(signaled.waitingThreads == 0);
    CHECK(std::memcmp(&poisoned, &signaledRecord, sizeof(poisoned)) == 0);
    CHECK(sceUltMutexUnlock(&mutex) == Ok);
    conditionWaiter.join();

    std::thread semaphoreWaiter([&] { CHECK(sceUltSemaphoreAcquire(&semaphore, 1) == Ok); });
    WaitForInfoWaiters<UltSemaphoreInfo>(sceUltGetSemaphoreInfo, &semaphore);
    CheckWaiterRecord<UltSemaphoreInfo>(sceUltGetSemaphoreInfo, &semaphore, 0);
    CHECK(sceUltSemaphoreRelease(&semaphore, 1) == Ok);
    semaphoreWaiter.join();

    CHECK(sceUltReaderWriterLockLockWrite(&rwlock) == Ok);
    std::thread reader([&] {
        CHECK(sceUltReaderWriterLockLockRead(&rwlock) == Ok);
        CHECK(sceUltReaderWriterLockUnlockRead(&rwlock) == Ok);
    });
    WaitForInfoWaiters<UltReaderWriterLockInfo>(sceUltGetReaderWriterLockInfo, &rwlock);
    CheckWaiterRecord<UltReaderWriterLockInfo>(sceUltGetReaderWriterLockInfo, &rwlock, 1);
    CHECK(sceUltReaderWriterLockUnlockWrite(&rwlock) == Ok);
    reader.join();

    CHECK(sceUltReaderWriterLockLockRead(&rwlock) == Ok);
    std::thread writer([&] {
        CHECK(sceUltReaderWriterLockLockWrite(&rwlock) == Ok);
        CHECK(sceUltReaderWriterLockUnlockWrite(&rwlock) == Ok);
    });
    WaitForInfoWaiters<UltReaderWriterLockInfo>(sceUltGetReaderWriterLockInfo, &rwlock);
    CheckWaiterRecord<UltReaderWriterLockInfo>(sceUltGetReaderWriterLockInfo, &rwlock, 2);
    CHECK(sceUltReaderWriterLockUnlockRead(&rwlock) == Ok);
    writer.join();

    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Ok);
    CHECK(sceUltSemaphoreDestroy(&semaphore) == Ok);
    CHECK(sceUltConditionVariableDestroy(&condition) == Ok);
    CHECK(sceUltMutexDestroy(&mutex) == Ok);
    CHECK(sceUltWaitingQueueResourcePoolDestroy(&pool) == Ok);
}

void UnreadableNamesAndObjects() {
    const auto* unreadable = reinterpret_cast<const char*>(0x10);
    void* const unwritable = reinterpret_cast<void*>(0x10);
    Object pool{};
    Object mutex{};
    Object named{};
    Object condition{};
    Object semaphore{};
    Object rwlock{};
    alignas(8) std::uint8_t dataPool[512]{};
    alignas(8) std::uint8_t queue[512]{};
    alignas(8) std::uint8_t runtime[4096]{};
    alignas(8) std::uint8_t ulthread[512]{};
    UltMutexInfo mutexInfo{};
    UltWaitingQueueResourcePoolInfo poolInfo{};
    UltQueueDataResourcePoolInfo dataPoolInfo{};
    UltUlthreadRuntimeInfo runtimeInfo{};
    UltUlthreadInfo threadInfo{};

    errno = 71;
    CHECK(sceUltWaitingQueueResourcePoolCreate(&pool, unreadable, 4, 4, nullptr, nullptr, 0) == Null);
    CHECK(sceUltGetWaitingQueueResourcePoolInfo(&pool, &poolInfo) == State);
    CHECK(sceUltWaitingQueueResourcePoolCreate(unwritable, "pool", 4, 4, nullptr, nullptr, 0) == Null);
    CHECK(sceUltGetWaitingQueueResourcePoolInfo(unwritable, &poolInfo) == State);
    CHECK(sceUltWaitingQueueResourcePoolCreate(&pool, "pool", 4, 4, nullptr, nullptr, 0) == Ok);

    CHECK(sceUltMutexCreate(&mutex, unreadable, &pool, nullptr, 0) == Null);
    CHECK(sceUltMutexCreate(unwritable, "mutex", &pool, nullptr, 0) == Null);
    CHECK(sceUltGetMutexInfo(unwritable, &mutexInfo, nullptr, 0) == State);
    CHECK(sceUltMutexCreate(&mutex, "mutex", &pool, nullptr, 0) == Ok);
    CHECK(sceUltMutexCreate(&named, "a-mutex-name-longer-than-thirty-one-bytes", &pool, nullptr, 0) == Ok);
    CHECK(sceUltGetMutexInfo(&named, &mutexInfo, nullptr, 0) == Ok);
    CHECK(std::strcmp(mutexInfo.name, "a-mutex-name-longer-than-thirty") == 0);

    CHECK(sceUltConditionVariableCreate(&condition, unreadable, &mutex, nullptr, 0) == Null);
    CHECK(sceUltConditionVariableCreate(&condition, "condition", &mutex, nullptr, 0) == Ok);

    CHECK(sceUltSemaphoreCreate(&semaphore, unreadable, 1, &pool, nullptr, 0) == Null);
    CHECK(sceUltSemaphoreCreate(unwritable, "semaphore", 1, &pool, nullptr, 0) == Null);
    CHECK(sceUltSemaphoreCreate(&semaphore, "semaphore", 1, &pool, nullptr, 0) == Ok);

    CHECK(sceUltReaderWriterLockCreate(&rwlock, unreadable, &pool, nullptr, 0) == Null);
    CHECK(sceUltReaderWriterLockCreate(unwritable, "rwlock", &pool, nullptr, 0) == Null);
    CHECK(sceUltReaderWriterLockCreate(&rwlock, "rwlock", &pool, nullptr, 0) == Ok);

    CHECK(sceUltQueueDataResourcePoolCreate(dataPool, unreadable, 8, 64, 1, &pool, nullptr, nullptr, 0) == Null);
    CHECK(sceUltQueueDataResourcePoolCreate(unwritable, "data", 8, 64, 1, &pool, nullptr, nullptr, 0) == Null);
    CHECK(sceUltGetQueueDataResourcePoolInfo(unwritable, &dataPoolInfo) == State);
    CHECK(sceUltQueueDataResourcePoolCreate(dataPool, "data", 8, 64, 1, &pool, nullptr, nullptr, 0) == Ok);

    CHECK(sceUltQueueCreate(queue, unreadable, 64, &pool, dataPool, nullptr, 0) == Null);
    CHECK(sceUltQueueCreate(unwritable, "queue", 64, &pool, dataPool, nullptr, 0) == Null);
    CHECK(sceUltQueueCreate(queue, "queue", 64, &pool, dataPool, nullptr, 0) == Ok);

    CHECK(sceUltUlthreadRuntimeCreate(runtime, unreadable, 2, 1, nullptr, nullptr, 0) == Null);
    CHECK(sceUltUlthreadRuntimeCreate(unwritable, "runtime", 2, 1, nullptr, nullptr, 0) == Null);
    CHECK(sceUltGetUlthreadRuntimeInfo(unwritable, &runtimeInfo, nullptr, 0, nullptr, 0) == State);
    CHECK(sceUltUlthreadRuntimeCreate(runtime, "runtime", 2, 1, nullptr, nullptr, 0) == Ok);

    CHECK(sceUltUlthreadCreate(ulthread, unreadable, ExitingEntry, 0, nullptr, 0, runtime, nullptr, 0) == Null);
    CHECK(sceUltGetUlthreadInfo(ulthread, &threadInfo) == State);
    CHECK(sceUltUlthreadCreate(unwritable, "ulthread", ExitingEntry, 0, nullptr, 0, runtime, nullptr, 0) == Null);
    CHECK(sceUltGetUlthreadInfo(unwritable, &threadInfo) == State);
    CHECK(errno == 71);

    CHECK(sceUltUlthreadRuntimeDestroy(runtime) == Ok);
    CHECK(sceUltQueueDestroy(queue) == Ok);
    CHECK(sceUltQueueDataResourcePoolDestroy(dataPool) == Ok);
    CHECK(sceUltReaderWriterLockDestroy(&rwlock) == Ok);
    CHECK(sceUltSemaphoreDestroy(&semaphore) == Ok);
    CHECK(sceUltConditionVariableDestroy(&condition) == Ok);
    CHECK(sceUltMutexDestroy(&named) == Ok);
    CHECK(sceUltMutexDestroy(&mutex) == Ok);
    CHECK(sceUltWaitingQueueResourcePoolDestroy(&pool) == Ok);
}

}

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    CHECK(sceUltInitialize() == Ok);
    if (std::strcmp(argv[1], "mutex-trylock") == 0) MutexTryLock();
    else if (std::strcmp(argv[1], "opt-params") == 0) {
        OptParams();
        CommonOptParams();
        MutexAndRuntimeOptParams();
        UnreadableOptParams();
    }
    else if (std::strcmp(argv[1], "rwlock-validation") == 0) ReaderWriterValidation();
    else if (std::strcmp(argv[1], "rwlock-readers") == 0) ReaderWriterReaders();
    else if (std::strcmp(argv[1], "rwlock-writer") == 0) ReaderWriterWriter();
    else if (std::strcmp(argv[1], "rwlock-pool") == 0) ReaderWriterPool();
    else if (std::strcmp(argv[1], "rwlock-finalize") == 0) ReaderWriterFinalize();
    else if (std::strcmp(argv[1], "rwlock-underscored") == 0) ReaderWriterUnderscored();
    else if (std::strcmp(argv[1], "ulthreads") == 0) Ulthreads();
    else if (std::strcmp(argv[1], "get-info") == 0) GetInfoTests();
    else if (std::strcmp(argv[1], "lock-owners") == 0) LockOwners();
    else if (std::strcmp(argv[1], "queue-waiters") == 0) QueueWaiters();
    else if (std::strcmp(argv[1], "info-waiters") == 0) InfoWaiters();
    else if (std::strcmp(argv[1], "semaphore-validation") == 0) SemaphoreValidation();
    else if (std::strcmp(argv[1], "guest-pointers") == 0) UnreadableNamesAndObjects();
    else return 2;
    CHECK(sceUltFinalize() == Ok);
    std::puts("ULT sync tests passed");
    return 0;
}
