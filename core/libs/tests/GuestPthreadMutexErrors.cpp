#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Mutex.hpp"
#include "SceTypes.hpp"
#include <cerrno>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#ifdef _WIN32
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <atomic>
#include <windows.h>
#else
#if defined(__linux__) || defined(__APPLE__)
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <atomic>
#endif
#include <sys/mman.h>
#include <unistd.h>
#endif

static constexpr int SCE_OK = 0;

static constexpr int POSIX_EPERM = 1;
static constexpr int POSIX_EDEADLK = 11;
static constexpr int POSIX_EINVAL = 22;
static constexpr int POSIX_ETIMEDOUT = 60;
static const PthreadMutex AdaptiveInitializer = reinterpret_cast<PthreadMutex>(std::uintptr_t{1});
static const PthreadMutex DestroyedMutex = reinterpret_cast<PthreadMutex>(std::uintptr_t{2});
static PthreadMutex g_globalDataMutex = AdaptiveInitializer;
static PthreadMutex g_globalBssMutex = nullptr;

static void Require(bool value) { if (!value) std::abort(); }

template <typename Call>
static bool Throws(Call call) {
    try {
        call();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

template <typename Call>
static bool Faults(const char* function, Call call) {
    constexpr const char* suffix = " called with an input the console module faults on";
    try {
        call();
    } catch (const std::runtime_error& error) {
        const char* message = error.what();
        const std::size_t functionLength = std::strlen(function);
        return std::strncmp(message, function, functionLength) == 0
            && std::strncmp(message + functionLength, suffix, std::strlen(suffix)) == 0;
    }
    return false;
}

class GuardPage {
public:
    GuardPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        memory = static_cast<char*>(VirtualAlloc(nullptr, 2 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(memory != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        page = static_cast<std::size_t>(size);
        memory = static_cast<char*>(mmap(nullptr, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(memory != MAP_FAILED);
        Require(mprotect(memory + page, page, PROT_NONE) == 0);
#endif
    }

    ~GuardPage() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, 2 * page);
#endif
    }

    GuardPage(const GuardPage&) = delete;
    GuardPage& operator=(const GuardPage&) = delete;

    void* Unreadable() const { return memory + page; }

    PthreadMutex* ReadOnlyNullSlot() {
        auto* slots = reinterpret_cast<PthreadMutex*>(memory);
        slots[0] = nullptr;
        slots[1] = AdaptiveInitializer;
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(memory, page, PROT_READ) == 0);
#endif
        return slots;
    }

private:
    char* memory = nullptr;
    std::size_t page = 0;
};

static void CheckBadPointers(PthreadMutex* valid) {
    GuardPage guard;
    void* const bad[] = {reinterpret_cast<void*>(0x10), guard.Unreadable()};
    for (void* pointer : bad) {
        int count = -1;
        Require(scePthreadMutexGetspinloops(static_cast<PthreadMutex*>(pointer), &count) == SCE_KERNEL_ERROR_EFAULT && count == -1);
        Require(scePthreadMutexGetyieldloops(static_cast<PthreadMutex*>(pointer), &count) == SCE_KERNEL_ERROR_EFAULT && count == -1);
        Require(scePthreadMutexGetspinloops(valid, static_cast<int*>(pointer)) == SCE_KERNEL_ERROR_EFAULT);
        Require(scePthreadMutexGetyieldloops(valid, static_cast<int*>(pointer)) == SCE_KERNEL_ERROR_EFAULT);
        Require(scePthreadMutexSetspinloops(static_cast<PthreadMutex*>(pointer), 5) == SCE_KERNEL_ERROR_EFAULT);
        Require(scePthreadMutexSetyieldloops(static_cast<PthreadMutex*>(pointer), 5) == SCE_KERNEL_ERROR_EFAULT);
        Require(pthread_mutex_setspinloops_np_nid_postfix(static_cast<PthreadMutex*>(pointer), 5) == 14);
        Require(pthread_mutex_setyieldloops_np_nid_postfix(static_cast<PthreadMutex*>(pointer), 5) == 14);
        errno = 71;
        Require(scePthreadMutexUnlock(static_cast<PthreadMutex*>(pointer)) == SCE_KERNEL_ERROR_EFAULT && errno == 71);
        Require(pthread_mutex_unlock_nid_postfix(static_cast<PthreadMutex*>(pointer)) == 14 && errno == 71);
        auto* const unreadableSlot = static_cast<PthreadMutex*>(pointer);
        KernelTimespec deadline{4102444800LL, 0};
        Require(Faults("scePthreadMutexLock", [&] { scePthreadMutexLock(unreadableSlot); }) && errno == 71);
        Require(Faults("scePthreadMutexTrylock", [&] { scePthreadMutexTrylock(unreadableSlot); }) && errno == 71);
        Require(Faults("scePthreadMutexTimedlock", [&] { scePthreadMutexTimedlock(unreadableSlot, 1000); }) && errno == 71);
        Require(Faults("pthread_mutex_lock_nid_postfix", [&] { pthread_mutex_lock_nid_postfix(unreadableSlot); }) && errno == 71);
        Require(Faults("pthread_mutex_trylock_nid_postfix", [&] { pthread_mutex_trylock_nid_postfix(unreadableSlot); }) && errno == 71);
        Require(Faults("pthread_mutex_timedlock_nid_postfix", [&] { pthread_mutex_timedlock_nid_postfix(unreadableSlot, &deadline); }) && errno == 71);
        Require(Faults("pthread_mutex_timedlock_nid_postfix", [&] { pthread_mutex_timedlock_nid_postfix(unreadableSlot, nullptr); }) && errno == 71);
        Require(Faults("pthread_mutex_reltimedlock_np_nid_postfix", [&] { pthread_mutex_reltimedlock_np_nid_postfix(unreadableSlot, 1000); }) && errno == 71);
        PthreadMutex fresh = nullptr;
        Require(scePthreadMutexInit(&fresh, static_cast<const PthreadMutexattr*>(pointer), "unreadable attr") == SCE_KERNEL_ERROR_EFAULT && fresh == nullptr);
        Require(scePthreadMutexInit(static_cast<PthreadMutex*>(pointer), nullptr, "unwritable slot") == SCE_KERNEL_ERROR_EFAULT);
        const PthreadMutexattr unreadableAttributes = static_cast<PthreadMutexattr>(pointer);
        Require(scePthreadMutexInit(&fresh, &unreadableAttributes, "unreadable attribute object") == SCE_KERNEL_ERROR_EFAULT && fresh == nullptr);
        Require(pthread_mutex_init_nid_postfix(&fresh, &unreadableAttributes) == 14 && fresh == nullptr);
    }
    PthreadMutex* const readOnly = guard.ReadOnlyNullSlot();
    Require(scePthreadMutexInit(readOnly, nullptr, "read-only slot") == SCE_KERNEL_ERROR_EFAULT && *readOnly == nullptr);
    errno = 71;
    Require(pthread_mutex_unlock_nid_postfix(readOnly) == POSIX_EPERM && *readOnly == nullptr && errno == 71);
    Require(pthread_mutex_unlock_nid_postfix(readOnly + 1) == POSIX_EPERM && readOnly[1] == AdaptiveInitializer && errno == 71);
    Require(scePthreadMutexUnlock(readOnly) == SCE_KERNEL_ERROR_EPERM && *readOnly == nullptr && errno == 71);
    Require(scePthreadMutexUnlock(readOnly + 1) == SCE_KERNEL_ERROR_EPERM && readOnly[1] == AdaptiveInitializer && errno == 71);
    KernelTimespec deadline{4102444800LL, 0};
    Require(scePthreadMutexLock(readOnly) == SCE_KERNEL_ERROR_EFAULT && *readOnly == nullptr && errno == 71);
    Require(scePthreadMutexLock(readOnly + 1) == SCE_KERNEL_ERROR_EFAULT && readOnly[1] == AdaptiveInitializer && errno == 71);
    Require(scePthreadMutexTrylock(readOnly) == SCE_KERNEL_ERROR_EFAULT && *readOnly == nullptr && errno == 71);
    Require(scePthreadMutexTimedlock(readOnly + 1, 1000) == SCE_KERNEL_ERROR_EFAULT && readOnly[1] == AdaptiveInitializer && errno == 71);
    Require(pthread_mutex_lock_nid_postfix(readOnly) == 14 && *readOnly == nullptr && errno == 71);
    Require(pthread_mutex_lock_nid_postfix(readOnly + 1) == 14 && readOnly[1] == AdaptiveInitializer && errno == 71);
    Require(pthread_mutex_trylock_nid_postfix(readOnly) == 14 && *readOnly == nullptr && errno == 71);
    Require(pthread_mutex_timedlock_nid_postfix(readOnly + 1, &deadline) == 14 && readOnly[1] == AdaptiveInitializer && errno == 71);
    Require(pthread_mutex_timedlock_nid_postfix(readOnly, nullptr) == 14 && *readOnly == nullptr && errno == 71);
    Require(pthread_mutex_timedlock_nid_postfix(readOnly + 1, nullptr) == 14 && readOnly[1] == AdaptiveInitializer && errno == 71);
    Require(pthread_mutex_reltimedlock_np_nid_postfix(readOnly, 1000) == 14 && *readOnly == nullptr && errno == 71);
    auto* const straddling = reinterpret_cast<PthreadMutex*>(static_cast<char*>(guard.Unreadable()) - sizeof(PthreadMutex) / 2);
    Require(scePthreadMutexUnlock(straddling) == SCE_KERNEL_ERROR_EFAULT && errno == 71);
    Require(pthread_mutex_unlock_nid_postfix(straddling) == 14 && errno == 71);
#ifdef _WIN32
    for (std::uintptr_t address : {std::uintptr_t{0x00007FFFFFFFFFFFULL}, std::uintptr_t{0x8000000000000000ULL}, std::uintptr_t{0xFFFFFFFFFFFFFF00ULL}}) {
        auto* const invalid = reinterpret_cast<PthreadMutex*>(address);
        errno = 73;
        Require(scePthreadMutexUnlock(invalid) == SCE_KERNEL_ERROR_EFAULT && errno == 73);
        Require(pthread_mutex_unlock_nid_postfix(invalid) == 14 && errno == 73);
    }
#endif
}

#ifdef _WIN32
static std::atomic<unsigned> g_readTrapResolved{0};

static void CountReadTrapResolve(std::uintptr_t, std::uintptr_t) {
    g_readTrapResolved.fetch_add(1, std::memory_order_acq_rel);
}

static LONG CALLBACK RecoverReadFirstVeh(EXCEPTION_POINTERS* info) {
    return GuestArena::GuestArenaRecoverRead_nid_no_patch(info) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

static void CheckReadTrappedUnlock() {
    if (!GuestArena::GuestArenaAvailable_nid_postfix()) return;
    constexpr std::size_t PageBytes = 4096;
    constexpr std::size_t BlockBytes = 65536;
    auto* const block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, BlockBytes));
    Require(block != nullptr);
    GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
    auto* const slot = reinterpret_cast<PthreadMutex*>(block);
    *slot = nullptr;
    Require(scePthreadMutexInit(slot, nullptr, "trapped") == SCE_OK);
    Require(scePthreadMutexLock(slot) == SCE_OK);
    Require(GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&CountReadTrapResolve));
    void* const veh = AddVectoredExceptionHandler(1, &RecoverReadFirstVeh);
    Require(veh != nullptr);
    const auto address = reinterpret_cast<std::uintptr_t>(block);
    g_readTrapResolved.store(0, std::memory_order_release);
    Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(address, PageBytes));
    errno = 83;
    Require(scePthreadMutexUnlock(slot) == SCE_OK && errno == 83);
    Require(g_readTrapResolved.load(std::memory_order_acquire) == 1);
    Require(scePthreadMutexTrylock(slot) == SCE_OK);
    Require(scePthreadMutexUnlock(slot) == SCE_OK);
    Require(scePthreadMutexDestroy(slot) == SCE_OK);
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(address, PageBytes);
    RemoveVectoredExceptionHandler(veh);
    GuestArena::GuestArenaReset_nid_postfix(block, BlockBytes);
    GuestArena::GuestArenaRelease_nid_postfix(block, BlockBytes);
}
#elif defined(__linux__) || defined(__APPLE__)
static std::atomic<unsigned> g_readTrapResolved{0};

static void CountReadTrapResolve(std::uintptr_t, std::uintptr_t) {
    g_readTrapResolved.fetch_add(1, std::memory_order_acq_rel);
}

static void CheckReadTrappedUnlock() {
    const long pageSize = sysconf(_SC_PAGESIZE);
    Require(pageSize > 0);
    const std::size_t page = static_cast<std::size_t>(pageSize);
    void* const block = mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(block != MAP_FAILED);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, page);
    const auto address = reinterpret_cast<std::uintptr_t>(block);
    if (!GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, page) ||
        !GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&CountReadTrapResolve)) {
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, page);
        Require(munmap(block, page) == 0);
        return;
    }
    auto* const slot = reinterpret_cast<PthreadMutex*>(block);
    *slot = nullptr;
    Require(scePthreadMutexInit(slot, nullptr, "trapped") == SCE_OK);
    Require(scePthreadMutexLock(slot) == SCE_OK);
    g_readTrapResolved.store(0, std::memory_order_release);
    if (!GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(address, page)) {
        Require(scePthreadMutexUnlock(slot) == SCE_OK);
        Require(scePthreadMutexDestroy(slot) == SCE_OK);
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, page);
        Require(munmap(block, page) == 0);
        return;
    }
    errno = 83;
    Require(scePthreadMutexUnlock(slot) == SCE_OK && errno == 83);
    Require(g_readTrapResolved.load(std::memory_order_acquire) == 1);
    Require(scePthreadMutexTrylock(slot) == SCE_OK);
    Require(scePthreadMutexUnlock(slot) == SCE_OK);
    Require(scePthreadMutexDestroy(slot) == SCE_OK);
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(address, page);
    GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(block, page);
    Require(munmap(block, page) == 0);
}
#endif

struct OtherThread {
    PthreadMutex* mutex;
    int isowned = -1;
    int reltimedlock = -1;
};

static void* APS5_VABI CheckFromOtherThread(void* arg) {
    auto& other = *static_cast<OtherThread*>(arg);
    other.isowned = pthread_mutex_isowned_np_nid_postfix(other.mutex);
    other.reltimedlock = pthread_mutex_reltimedlock_np_nid_postfix(other.mutex, 1000);
    return nullptr;
}

static void CheckOwnershipAndRelativeLock() {
    PthreadMutex mutex = nullptr;
    Require(pthread_mutex_isowned_np_nid_postfix(&mutex) == 0 && mutex == nullptr);
    PthreadMutex adaptive = AdaptiveInitializer;
    Require(pthread_mutex_isowned_np_nid_postfix(&adaptive) == 0 && adaptive == AdaptiveInitializer);
    Require(pthread_mutex_reltimedlock_np_nid_postfix(&mutex, 1000) == 0 && mutex != nullptr);
    Require(pthread_mutex_isowned_np_nid_postfix(&mutex) == 1);
    Require(pthread_mutex_reltimedlock_np_nid_postfix(&mutex, 1000) == POSIX_ETIMEDOUT);
    OtherThread other{&mutex};
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, CheckFromOtherThread, &other, nullptr) == SCE_OK);
    Require(scePthreadJoin(thread, nullptr) == SCE_OK);
    Require(other.isowned == 0 && other.reltimedlock == POSIX_ETIMEDOUT);
    Require(pthread_mutex_unlock_nid_postfix(&mutex) == 0);
    Require(pthread_mutex_isowned_np_nid_postfix(&mutex) == 0);
    Require(pthread_mutex_reltimedlock_np_nid_postfix(&mutex, 0) == 0);
    Require(pthread_mutex_unlock_nid_postfix(&mutex) == 0);
    Require(pthread_mutex_destroy_nid_postfix(&mutex) == 0);
    Require(mutex == DestroyedMutex);
    Require(pthread_mutex_isowned_np_nid_postfix(&mutex) == 0);
    Require(pthread_mutex_reltimedlock_np_nid_postfix(&mutex, 1000) == POSIX_EINVAL);
    Require(Throws([] { pthread_mutex_isowned_np_nid_postfix(nullptr); }));
}

static void CheckLoops(PthreadMutexattr* attr) {
    PthreadMutex mutex = nullptr;
    int count = -1;
    Require(pthread_mutex_getspinloops_np_nid_postfix(&mutex, &count) == 0 && count == 0 && mutex != nullptr);
    Require(pthread_mutex_getyieldloops_np_nid_postfix(&mutex, &count) == 0 && count == 0);
    Require(pthread_mutex_destroy_nid_postfix(&mutex) == 0);

    PthreadMutex adaptive = AdaptiveInitializer;
    Require(scePthreadMutexGetspinloops(&adaptive, &count) == SCE_OK && count == 2000 && adaptive != AdaptiveInitializer);
    Require(scePthreadMutexGetyieldloops(&adaptive, &count) == SCE_OK && count == 0);
    Require(scePthreadMutexDestroy(&adaptive) == SCE_OK);

    Require(scePthreadMutexattrSettype(attr, 4) == SCE_OK);
    Require(scePthreadMutexInit(&mutex, attr, "adaptive") == SCE_OK);
    Require(scePthreadMutexGetspinloops(&mutex, &count) == SCE_OK && count == 2000);
    Require(scePthreadMutexSetspinloops(&mutex, 7) == SCE_OK);
    Require(pthread_mutex_getspinloops_np_nid_postfix(&mutex, &count) == 0 && count == 7);
    Require(pthread_mutex_setspinloops_np_nid_postfix(&mutex, -3) == 0);
    Require(scePthreadMutexGetspinloops(&mutex, &count) == SCE_OK && count == -3);
    Require(scePthreadMutexSetyieldloops(&mutex, 9) == SCE_OK);
    Require(pthread_mutex_getyieldloops_np_nid_postfix(&mutex, &count) == 0 && count == 9);
    Require(pthread_mutex_setyieldloops_np_nid_postfix(&mutex, 11) == 0);
    Require(scePthreadMutexGetyieldloops(&mutex, &count) == SCE_OK && count == 11);
    Require(pthread_mutex_lock_nid_postfix(&mutex) == 0);
    Require(pthread_mutex_lock_nid_postfix(&mutex) == POSIX_EDEADLK);
    Require(pthread_mutex_unlock_nid_postfix(&mutex) == 0);
    Require(scePthreadMutexGetspinloops(&mutex, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(scePthreadMutexGetyieldloops(&mutex, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    CheckBadPointers(&mutex);
    Require(scePthreadMutexDestroy(&mutex) == SCE_OK);

    count = -1;
    Require(scePthreadMutexGetspinloops(&mutex, &count) == SCE_KERNEL_ERROR_EINVAL && count == -1);
    Require(scePthreadMutexSetspinloops(&mutex, 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexGetyieldloops(&mutex, &count) == SCE_KERNEL_ERROR_EINVAL && count == -1);
    Require(pthread_mutex_getspinloops_np_nid_postfix(&mutex, &count) == POSIX_EINVAL);
    Require(pthread_mutex_setspinloops_np_nid_postfix(&mutex, 1) == POSIX_EINVAL);
    Require(pthread_mutex_getyieldloops_np_nid_postfix(&mutex, &count) == POSIX_EINVAL && count == -1);
    Require(scePthreadMutexSetyieldloops(&mutex, 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(pthread_mutex_setyieldloops_np_nid_postfix(&mutex, 1) == POSIX_EINVAL);
    Require(mutex == DestroyedMutex);

    for (const int type : {1, 2, 3}) {
        Require(scePthreadMutexattrSettype(attr, type) == SCE_OK);
        Require(scePthreadMutexInit(&mutex, attr, nullptr) == SCE_OK);
        Require(scePthreadMutexGetspinloops(&mutex, &count) == SCE_OK && count == 0);
        Require(scePthreadMutexDestroy(&mutex) == SCE_OK);
    }
}

int main() {
    PthreadMutexattr attr = nullptr;
    Require(scePthreadMutexattrInit(&attr) == SCE_OK);
    for (int type : {-1, 0, 5}) Require(scePthreadMutexattrSettype(&attr, type) == SCE_KERNEL_ERROR_EINVAL);
    for (int type : {1, 2, 3, 4}) Require(scePthreadMutexattrSettype(&attr, type) == SCE_OK);
    for (int protocol : {-1, 3}) Require(scePthreadMutexattrSetprotocol(&attr, protocol) == SCE_KERNEL_ERROR_EINVAL);
    for (int protocol : {0, 1, 2}) Require(scePthreadMutexattrSetprotocol(&attr, protocol) == SCE_OK);
    for (int prioceiling : {-10, -1, 0, 255, 768, 1000}) Require(scePthreadMutexattrSetprioceiling(&attr, prioceiling) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexattrSetprioceiling(&attr, 300) == SCE_OK);

    PthreadMutexattr unset = nullptr;
    Require(scePthreadMutexattrSettype(&unset, 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexattrSetprotocol(&unset, 0) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexattrSetprioceiling(&unset, 300) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexattrDestroy(&unset) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexattrSettype(nullptr, 1) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexattrSetprioceiling(nullptr, 300) == SCE_KERNEL_ERROR_EINVAL);
    Require(scePthreadMutexattrDestroy(nullptr) == SCE_KERNEL_ERROR_EINVAL);

    Require(Faults("pthread_mutex_destroy_nid_postfix", [] { pthread_mutex_destroy_nid_postfix(nullptr); }));
    Require(Faults("scePthreadMutexDestroy", [] { scePthreadMutexDestroy(nullptr); }));
    Require(Faults("pthread_mutex_unlock_nid_postfix", [] { pthread_mutex_unlock_nid_postfix(nullptr); }));
    Require(Throws([] { scePthreadMutexUnlock(nullptr); }));
    Require(Faults("pthread_mutex_lock_nid_postfix", [] { pthread_mutex_lock_nid_postfix(nullptr); }));
    Require(Faults("scePthreadMutexInit", [] { scePthreadMutexInit(nullptr, nullptr, nullptr); }));
    Require(Faults("scePthreadMutexSetspinloops", [] { scePthreadMutexSetspinloops(nullptr, 1); }));

    PthreadMutex unownedStatic = AdaptiveInitializer;
    Require(pthread_mutex_unlock_nid_postfix(&unownedStatic) == POSIX_EPERM && unownedStatic == AdaptiveInitializer);
    Require(pthread_mutex_destroy_nid_postfix(&unownedStatic) == 0);

    Require(pthread_mutex_lock_nid_postfix(&g_globalDataMutex) == 0);
    Require(pthread_mutex_unlock_nid_postfix(&g_globalDataMutex) == 0);
    Require(pthread_mutex_destroy_nid_postfix(&g_globalDataMutex) == 0);
    Require(scePthreadMutexInit(&g_globalBssMutex, nullptr, "bss") == SCE_OK);
    Require(scePthreadMutexLock(&g_globalBssMutex) == SCE_OK);
    Require(scePthreadMutexUnlock(&g_globalBssMutex) == SCE_OK);
    Require(scePthreadMutexDestroy(&g_globalBssMutex) == SCE_OK);

    PthreadMutex mutex = nullptr;
    Require(scePthreadMutexInit(&mutex, &unset, "unset") == SCE_OK);
    Require(scePthreadMutexLock(&mutex) == SCE_OK);
    Require(scePthreadMutexDestroy(&mutex) == SCE_KERNEL_ERROR_EBUSY);
    Require(scePthreadMutexUnlock(&mutex) == SCE_OK);
    Require(scePthreadMutexDestroy(&mutex) == SCE_OK);
    Require(mutex == reinterpret_cast<PthreadMutex>(std::uintptr_t{2}));
    Require(scePthreadMutexDestroy(&mutex) == SCE_KERNEL_ERROR_EINVAL);

    Require(scePthreadMutexInit(&mutex, &attr, "attr") == SCE_OK);
    Require(scePthreadMutexDestroy(&mutex) == SCE_OK);
    CheckLoops(&attr);
    CheckOwnershipAndRelativeLock();
#if defined(_WIN32) || defined(__linux__) || defined(__APPLE__)
    CheckReadTrappedUnlock();
#endif
    Require(scePthreadMutexattrDestroy(&attr) == SCE_OK);
}
