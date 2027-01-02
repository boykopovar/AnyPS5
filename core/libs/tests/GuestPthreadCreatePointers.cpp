#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static constexpr int GUEST_EFAULT = 14;

static void RequireAt(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "GuestPthreadCreatePointers.cpp:%d failed\n", line);
    std::abort();
}

#define Require(value) RequireAt((value), __LINE__)

class Pages {
public:
    Pages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        page = info.dwPageSize;
        memory = static_cast<char*>(VirtualAlloc(nullptr, 3 * page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(memory != nullptr);
        DWORD previous = 0;
        Require(VirtualProtect(memory + page, page, PAGE_NOACCESS, &previous) != 0);
        Require(VirtualProtect(memory + 2 * page, page, PAGE_READONLY, &previous) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        Require(size > 0);
        page = static_cast<std::size_t>(size);
        memory = static_cast<char*>(mmap(nullptr, 3 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        Require(memory != MAP_FAILED);
        Require(mprotect(memory + page, page, PROT_NONE) == 0);
        Require(mprotect(memory + 2 * page, page, PROT_READ) == 0);
#endif
    }

    ~Pages() {
#ifdef _WIN32
        VirtualFree(memory, 0, MEM_RELEASE);
#else
        munmap(memory, 3 * page);
#endif
    }

    Pages(const Pages&) = delete;
    Pages& operator=(const Pages&) = delete;

    template <class T> T* LastWritable() const { return reinterpret_cast<T*>(memory + page - sizeof(T)); }
    template <class T> T* Straddling() const { return reinterpret_cast<T*>(memory + page - sizeof(T) / 2); }
    template <class T> T* Unreadable() const { return reinterpret_cast<T*>(memory + page); }
    template <class T> T* ReadOnly() const { return reinterpret_cast<T*>(memory + 2 * page); }

private:
    char* memory = nullptr;
    std::size_t page = 0;
};

static std::atomic<int> started{0};

static void* APS5_VABI Count(void*) {
    started.fetch_add(1);
    return nullptr;
}

static Pthread Sentinel() { return reinterpret_cast<Pthread>(static_cast<std::uintptr_t>(1)); }

static void CheckLongNames() {
    const int saved = *__error_nid_postfix();
    for (const std::size_t length : {32u, 33u}) {
        const std::string name(length, 'n');
        Pthread thread = Sentinel();
        *__error_nid_postfix() = 77;
        Require(scePthreadCreate(&thread, nullptr, Count, nullptr, name.c_str()) == SCE_KERNEL_ERROR_ENAMETOOLONG);
        Require(thread == nullptr);
        Require(*__error_nid_postfix() == 63);
        thread = Sentinel();
        *__error_nid_postfix() = 77;
        Require(pthread_create_name_np_nid_postfix(&thread, nullptr, Count, nullptr, name.c_str()) == 63);
        Require(thread == nullptr);
        Require(*__error_nid_postfix() == 77);
    }
    Pthread thread = nullptr;
    *__error_nid_postfix() = 77;
    Require(scePthreadCreate(&thread, nullptr, Count, nullptr, reinterpret_cast<const char*>(0x10)) == SCE_KERNEL_ERROR_EFAULT);
    Require(*__error_nid_postfix() == 77);
    Require(started.load() == 0);
    for (const std::size_t length : {0u, 31u}) {
        const std::string name(length, 'n');
        Require(scePthreadCreate(&thread, nullptr, Count, nullptr, name.c_str()) == 0);
        Require(*__error_nid_postfix() == 77);
        Require(scePthreadJoin(thread, nullptr) == 0);
    }
    started = 0;
    *__error_nid_postfix() = saved;
}

int main() {
    CheckLongNames();
    Pages pages;
    PthreadAttr attr = nullptr;
    Require(scePthreadAttrInit(&attr) == 0);

    for (Pthread* output : {reinterpret_cast<Pthread*>(static_cast<std::uintptr_t>(0x10)), pages.Unreadable<Pthread>(), pages.Straddling<Pthread>(), pages.ReadOnly<Pthread>()}) {
        Require(scePthreadCreate(output, nullptr, Count, nullptr, nullptr) == SCE_KERNEL_ERROR_EFAULT);
        Require(scePthreadCreate(output, &attr, Count, nullptr, "unwritable") == SCE_KERNEL_ERROR_EFAULT);
        Require(pthread_create_nid_postfix(output, nullptr, Count, nullptr) == GUEST_EFAULT);
        Require(pthread_create_name_np_nid_postfix(output, nullptr, Count, nullptr, "unwritable") == GUEST_EFAULT);
    }
    Require(*pages.ReadOnly<Pthread>() == nullptr);

    for (const PthreadAttr* input : {reinterpret_cast<const PthreadAttr*>(static_cast<std::uintptr_t>(0x10)), static_cast<const PthreadAttr*>(pages.Unreadable<PthreadAttr>()), static_cast<const PthreadAttr*>(pages.Straddling<PthreadAttr>())}) {
        Pthread thread = Sentinel();
        Require(scePthreadCreate(&thread, input, Count, nullptr, nullptr) == SCE_KERNEL_ERROR_EFAULT);
        Require(thread == Sentinel());
        Require(pthread_create_nid_postfix(&thread, input, Count, nullptr) == GUEST_EFAULT);
        Require(thread == Sentinel());
    }
    Require(started.load() == 0);

    Pthread* const edge = pages.LastWritable<Pthread>();
    *edge = Sentinel();
    Require(scePthreadCreate(edge, nullptr, Count, nullptr, "edge") == 0);
    Require(*edge != nullptr && *edge != Sentinel());
    Require(scePthreadJoin(*edge, nullptr) == 0);
    Require(started.load() == 1);

    PthreadAttr* const edgeAttr = pages.LastWritable<PthreadAttr>();
    *edgeAttr = attr;
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, edgeAttr, Count, nullptr, nullptr) == 0);
    Require(scePthreadJoin(thread, nullptr) == 0);
    Require(started.load() == 2);

    *edgeAttr = nullptr;
    thread = nullptr;
    Require(scePthreadCreate(&thread, edgeAttr, Count, nullptr, nullptr) == 0);
    Require(scePthreadJoin(thread, nullptr) == 0);
    Require(started.load() == 3);

    const PthreadAttr* const readOnlyAttr = pages.ReadOnly<PthreadAttr>();
    thread = nullptr;
    Require(scePthreadCreate(&thread, readOnlyAttr, Count, nullptr, nullptr) == 0);
    Require(scePthreadJoin(thread, nullptr) == 0);
    Require(started.load() == 4);

    Require(scePthreadAttrDestroy(&attr) == 0);
    return 0;
}
