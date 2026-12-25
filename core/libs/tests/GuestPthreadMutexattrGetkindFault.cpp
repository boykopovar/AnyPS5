#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "SceTypes.hpp"
#include <cstdint>
#include <cstdlib>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static constexpr int GuestEinval = 22;
static constexpr int GuestEfault = 14;
static constexpr int SceFailedCall = static_cast<int>(0x8001ffffu);

static void Require(bool value) {
    if (!value) std::abort();
}

static void* UnreadablePage() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    void* page = VirtualAlloc(nullptr, info.dwPageSize, MEM_COMMIT | MEM_RESERVE, PAGE_NOACCESS);
    Require(page != nullptr);
    return page;
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    void* page = mmap(nullptr, static_cast<std::size_t>(size), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
    return page;
#endif
}

int main() {
    *__error_nid_postfix() = 0;
    Require(pthread_mutexattr_getkind_np_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == GuestEinval);

    PthreadMutexattr attr = nullptr;
    Require(pthread_mutexattr_init_nid_postfix(&attr) == 0);
    Require(pthread_mutexattr_getkind_np_nid_postfix(attr) == 1);
    Require(pthread_mutexattr_setkind_np_nid_postfix(&attr, 2) == 0);
    Require(pthread_mutexattr_getkind_np_nid_postfix(attr) == 2);
    Require(scePthreadMutexattrGetkind(attr) == static_cast<int>(0x80020002u));
    Require(pthread_mutexattr_destroy_nid_postfix(&attr) == 0);
    *__error_nid_postfix() = 71;
    Require(scePthreadMutexattrGetkind(nullptr) == SceFailedCall && *__error_nid_postfix() == GuestEinval);

    void* const unreadable = UnreadablePage();
    PthreadMutexattr const bad[] = {
        reinterpret_cast<PthreadMutexattr>(static_cast<std::uintptr_t>(0x10)),
        static_cast<PthreadMutexattr>(unreadable),
    };
    for (PthreadMutexattr pointer : bad) {
        *__error_nid_postfix() = 71;
        Require(pthread_mutexattr_getkind_np_nid_postfix(pointer) == -1 && *__error_nid_postfix() == GuestEfault);
        *__error_nid_postfix() = 71;
        Require(scePthreadMutexattrGetkind(pointer) == SceFailedCall && *__error_nid_postfix() == GuestEfault);
    }
    return 0;
}
