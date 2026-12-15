#include "prx/libc/include/Api.hpp"
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool condition) {
    if (!condition) {
        std::fprintf(stderr, "mutex pointer check failed\n");
        std::abort();
    }
}

constexpr int plain = 0x01;
constexpr int timedOut = 2;
constexpr int busy = 3;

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

static std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    Require(size > 0);
    return static_cast<std::size_t>(size);
#endif
}

static unsigned char* PageWithPointer(void* value, bool readable) {
    const std::size_t bytes = PageBytes();
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    Require(page != nullptr);
    std::memcpy(page, &value, sizeof(value));
    DWORD previous = 0;
    Require(VirtualProtect(page, bytes, readable ? PAGE_READONLY : PAGE_NOACCESS, &previous) != 0);
#else
    void* mapped = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(mapped != MAP_FAILED);
    auto* page = static_cast<unsigned char*>(mapped);
    std::memcpy(page, &value, sizeof(value));
    Require(mprotect(page, bytes, readable ? PROT_READ : PROT_NONE) == 0);
#endif
    return page;
}

static void ReleasePage(unsigned char* page) {
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, PageBytes());
#endif
}

int main(int argc, char** argv) {
    const int only = argc > 1 ? std::atoi(argv[1]) : 0;
    const auto selected = [&](int number) { return only == 0 || only == number; };
    void* mutex = nullptr;
    Require(_Mtx_init_nid_postfix(&mutex, plain) == 0 && mutex != nullptr);
    void* const original = mutex;

    unsigned char* unreadable = PageWithPointer(nullptr, false);
    unsigned char* readOnlySlot = PageWithPointer(mutex, true);

    errno = 4321;
    if (selected(1)) Require(Faults("_Mtx_timedlock_nid_postfix", [&] { _Mtx_timedlock_nid_postfix(&mutex, reinterpret_cast<const Xtime*>(unreadable)); }));
    if (selected(2)) Require(Faults("_Mtx_destroy_nid_postfix", [&] { _Mtx_destroy_nid_postfix(reinterpret_cast<void**>(unreadable)); }));
    if (selected(3)) Require(Faults("_Mtx_destroy_nid_postfix", [&] { _Mtx_destroy_nid_postfix(reinterpret_cast<void**>(readOnlySlot)); }));
    Require(errno == 4321);

    Require(_Mtx_trylock_nid_postfix(&mutex) == 0);
    Require(_Mtx_unlock_nid_postfix(&mutex) == 0);

    const auto soon = std::chrono::system_clock::now() + std::chrono::milliseconds(200);
    const auto since = soon.time_since_epoch();
    Xtime target{};
    target.sec = std::chrono::duration_cast<std::chrono::seconds>(since).count();
    target.nsec = std::chrono::duration_cast<std::chrono::nanoseconds>(since).count() % 1000000000LL;
    Require(_Mtx_timedlock_nid_postfix(&mutex, &target) == 0);
    Require(_Mtx_unlock_nid_postfix(&mutex) == 0);

    if (selected(4)) Require(Faults("_Mtx_timedlock_nid_postfix", [&] { _Mtx_timedlock_nid_postfix(&mutex, nullptr); }));
    if (selected(5)) Require(Faults("_Mtx_destroy_nid_postfix", [&] { _Mtx_destroy_nid_postfix(nullptr); }));
    if (selected(6)) Require(Faults("_Mtx_timedlock_nid_postfix", [&] { _Mtx_timedlock_nid_postfix(nullptr, &target); }));
    if (selected(8)) Require(Faults("_Mtx_trylock_nid_postfix", [&] { _Mtx_trylock_nid_postfix(nullptr); }));

    if (selected(7)) {
        void* lazy = nullptr;
        Require(_Mtx_timedlock_nid_postfix(&lazy, &target) == 0 && lazy != nullptr);
        Require(_Mtx_timedlock_nid_postfix(&lazy, &target) == timedOut);
        Require(_Mtx_trylock_nid_postfix(&lazy) == busy);
        Require(_Mtx_unlock_nid_postfix(&lazy) == 0);
        Require(_Mtx_trylock_nid_postfix(&lazy) == 0);
        Require(_Mtx_unlock_nid_postfix(&lazy) == 0);
        _Mtx_destroy_nid_postfix(&lazy);
    }

    _Mtx_destroy_nid_postfix(&mutex);
    Require(mutex != original);

    ReleasePage(unreadable);
    ReleasePage(readOnlySlot);
    return 0;
}
