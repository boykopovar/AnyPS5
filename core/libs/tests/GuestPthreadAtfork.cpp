#include "prx/libkernel/Pthread/include/Atfork.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <thread>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value) { if (!value) std::abort(); }

static std::atomic<int> calls{0};

static void APS5_VABI Prepare() { ++calls; }
static void APS5_VABI Parent() { ++calls; }
static void APS5_VABI Child() { ++calls; }

static bool Same(const PthreadAtforkHandlers& entry, PthreadAtforkHandler prepare, PthreadAtforkHandler parent, PthreadAtforkHandler child) {
    return entry.prepare == prepare && entry.parent == parent && entry.child == child;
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
    void* Writable() const { return memory; }

    void MakeReadOnly() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(memory, page, PAGE_READONLY, &previous) != 0);
#else
        Require(mprotect(memory, page, PROT_READ) == 0);
#endif
    }

    void MakeReadWrite() {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(memory, page, PAGE_READWRITE, &previous) != 0);
#else
        Require(mprotect(memory, page, PROT_READ | PROT_WRITE) == 0);
#endif
    }

private:
    char* memory = nullptr;
    std::size_t page = 0;
};

static void CheckPthreadSemUnreadableEfault() {
    GuardPage guard;
    void* const badPointers[] = {reinterpret_cast<void*>(std::uintptr_t{0x10}), guard.Unreadable()};
    for (void* bad : badPointers) {
        auto* const badSem = static_cast<PthreadSem*>(bad);
        errno = 42;
        Require(scePthreadSemPost(badSem) == SCE_KERNEL_ERROR_EFAULT);
        Require(errno == 42);
        errno = 42;
        Require(scePthreadSemTrywait(badSem) == SCE_KERNEL_ERROR_EFAULT);
        Require(errno == 42);
        errno = 42;
        Require(scePthreadSemWait(badSem) == SCE_KERNEL_ERROR_EFAULT);
        Require(errno == 42);
        errno = 42;
        Require(scePthreadSemTimedwait(badSem, 1000) == SCE_KERNEL_ERROR_EFAULT);
        Require(errno == 42);
        errno = 42;
        Require(scePthreadSemInit(badSem, 0, 1, nullptr) == SCE_KERNEL_ERROR_EFAULT);
        Require(errno == 42);
        int value = -1;
        errno = 42;
        Require(scePthreadSemGetvalue(badSem, &value) == SCE_KERNEL_ERROR_EFAULT);
        Require(value == -1);
        Require(errno == 42);
    }

    guard.MakeReadOnly();
    errno = 42;
    Require(scePthreadSemInit(static_cast<PthreadSem*>(guard.Writable()), 0, 1, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 42);
    guard.MakeReadWrite();

    PthreadSem sem = nullptr;
    errno = 42;
    Require(scePthreadSemInit(&sem, 0, 1, nullptr) == 0);
    Require(errno == 42);

    int value = -1;
    errno = 42;
    Require(scePthreadSemGetvalue(&sem, &value) == 0 && value == 1);
    Require(errno == 42);

    errno = 42;
    Require(scePthreadSemGetvalue(&sem, nullptr) == SCE_KERNEL_ERROR_EFAULT);
    Require(errno == 42);

    for (void* bad : badPointers) {
        errno = 42;
        Require(scePthreadSemGetvalue(&sem, static_cast<int*>(bad)) == SCE_KERNEL_ERROR_EFAULT);
        Require(errno == 42);
    }

    Require(scePthreadSemPost(&sem) == 0);
    Require(scePthreadSemGetvalue(&sem, &value) == 0 && value == 2);
    Require(scePthreadSemTrywait(&sem) == 0);
    Require(scePthreadSemWait(&sem) == 0);
    Require(scePthreadSemTimedwait(&sem, 1000) == SCE_KERNEL_ERROR_ETIMEDOUT);
    Require(scePthreadSemDestroy(&sem) == 0);
}

static void* APS5_VABI WaitOnAffinityGate(void* arg) {
    auto* release = static_cast<PthreadSem*>(arg);
    Require(scePthreadSemWait(release) == 0);
    return nullptr;
}

static void CheckPthreadAttrGetExplicitAffinity() {
    constexpr int LevelCpuset = 2;
    constexpr int WhichProcess = 2;
    constexpr int GuestEdeadlk = 11;

    KernelCpumask initialCpuset = 0;
    Require(cpuset_getaffinity_nid_postfix(LevelCpuset, WhichProcess, -1, sizeof(initialCpuset), &initialCpuset) == 0);

    const KernelCpumask cpu0 = 0x1;
    Require(cpuset_setaffinity_nid_postfix(LevelCpuset, WhichProcess, -1, sizeof(cpu0), &cpu0) == 0);

    PthreadAttr attr = nullptr;
    Require(scePthreadAttrInit(&attr) == 0);
    Require(scePthreadAttrGet(scePthreadSelf(), &attr) == 0);
    KernelCpumask attrMask = 0;
    Require(scePthreadAttrGetaffinity(&attr, &attrMask) == 0 && attrMask == cpu0);

    const KernelCpumask cpu1 = 0x2;
    Require(cpuset_setaffinity_nid_postfix(LevelCpuset, WhichProcess, -1, sizeof(cpu1), &cpu1) == 0);

    PthreadSem nonExplicitRelease = nullptr;
    Require(scePthreadSemInit(&nonExplicitRelease, 0, 0, nullptr) == 0);
    Pthread nonExplicitChild = nullptr;
    Require(scePthreadCreate(&nonExplicitChild, &attr, WaitOnAffinityGate, &nonExplicitRelease, nullptr) == 0);
    Require(scePthreadAttrDestroy(&attr) == 0);

    KernelCpumask childMask = 0;
    Require(scePthreadGetaffinity(nonExplicitChild, &childMask) == 0 && childMask == cpu1);

    const KernelCpumask cpu2 = 0x4;
    Require(cpuset_setaffinity_nid_postfix(LevelCpuset, WhichProcess, -1, sizeof(cpu2), &cpu2) == 0);
    Require(scePthreadGetaffinity(nonExplicitChild, &childMask) == 0 && childMask == cpu2);

    Require(scePthreadSemPost(&nonExplicitRelease) == 0);
    Require(scePthreadJoin(nonExplicitChild, nullptr) == 0);
    Require(scePthreadSemDestroy(&nonExplicitRelease) == 0);

    PthreadSem explicitSourceRelease = nullptr;
    Require(scePthreadSemInit(&explicitSourceRelease, 0, 0, nullptr) == 0);
    Pthread explicitSource = nullptr;
    Require(scePthreadCreate(&explicitSource, nullptr, WaitOnAffinityGate, &explicitSourceRelease, nullptr) == 0);
    Require(scePthreadSetaffinity(explicitSource, cpu2) == 0);

    PthreadAttr explicitAttr = nullptr;
    Require(scePthreadAttrInit(&explicitAttr) == 0);
    Require(scePthreadAttrGet(explicitSource, &explicitAttr) == 0);
    KernelCpumask explicitAttrMask = 0;
    Require(scePthreadAttrGetaffinity(&explicitAttr, &explicitAttrMask) == 0 && explicitAttrMask == cpu2);

    Require(scePthreadSemPost(&explicitSourceRelease) == 0);
    Require(scePthreadJoin(explicitSource, nullptr) == 0);
    Require(scePthreadSemDestroy(&explicitSourceRelease) == 0);

    PthreadSem explicitChildRelease = nullptr;
    Require(scePthreadSemInit(&explicitChildRelease, 0, 0, nullptr) == 0);
    Pthread explicitChild = nullptr;
    Require(scePthreadCreate(&explicitChild, &explicitAttr, WaitOnAffinityGate, &explicitChildRelease, nullptr) == 0);
    Require(scePthreadAttrDestroy(&explicitAttr) == 0);
    Require(scePthreadGetaffinity(explicitChild, &childMask) == 0 && childMask == cpu2);

    const KernelCpumask expandedCpuset = 0xC;
    Require(cpuset_setaffinity_nid_postfix(LevelCpuset, WhichProcess, -1, sizeof(expandedCpuset), &expandedCpuset) == 0);
    Require(scePthreadGetaffinity(explicitChild, &childMask) == 0 && childMask == cpu2);

    KernelCpumask mainMask = 0;
    Require(scePthreadGetaffinity(scePthreadSelf(), &mainMask) == 0 && mainMask == expandedCpuset);

    const KernelCpumask cpu3 = 0x8;
    Require(cpuset_setaffinity_nid_postfix(LevelCpuset, WhichProcess, -1, sizeof(cpu3), &cpu3) == -1 && *__error_nid_postfix() == GuestEdeadlk);

    Require(scePthreadSemPost(&explicitChildRelease) == 0);
    Require(scePthreadJoin(explicitChild, nullptr) == 0);
    Require(scePthreadSemDestroy(&explicitChildRelease) == 0);

    Require(cpuset_setaffinity_nid_postfix(LevelCpuset, WhichProcess, -1, sizeof(initialCpuset), &initialCpuset) == 0);
}

int main() {
    Require(PthreadAtforkHandlers_nid_no_patch().empty());
    Require(pthread_atfork_nid_postfix(Prepare, Parent, Child) == 0);
    Require(pthread_atfork_nid_postfix(nullptr, Parent, nullptr) == 0);
    Require(pthread_atfork_nid_postfix(nullptr, nullptr, nullptr) == 0);
    Require(pthread_atfork_nid_postfix(Prepare, Parent, Child) == 0);
    auto handlers = PthreadAtforkHandlers_nid_no_patch();
    Require(handlers.size() == 4);
    Require(Same(handlers[0], Prepare, Parent, Child));
    Require(Same(handlers[1], nullptr, Parent, nullptr));
    Require(Same(handlers[2], nullptr, nullptr, nullptr));
    Require(Same(handlers[3], Prepare, Parent, Child));

    constexpr std::size_t threadCount = 4;
    constexpr std::size_t perThread = 64;
    std::vector<std::thread> threads;
    for (std::size_t index = 0; index < threadCount; ++index) {
        threads.emplace_back([] {
            for (std::size_t count = 0; count < perThread; ++count) Require(pthread_atfork_nid_postfix(nullptr, nullptr, Child) == 0);
        });
    }
    for (auto& thread : threads) thread.join();
    handlers = PthreadAtforkHandlers_nid_no_patch();
    Require(handlers.size() == 4 + threadCount * perThread);
    Require(Same(handlers[3], Prepare, Parent, Child));
    for (std::size_t index = 4; index < handlers.size(); ++index) Require(Same(handlers[index], nullptr, nullptr, Child));
    Require(calls == 0);

    CheckPthreadSemUnreadableEfault();
    CheckPthreadAttrGetExplicitAffinity();
    return 0;
}
