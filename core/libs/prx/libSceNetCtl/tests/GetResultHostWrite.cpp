#include "prx/libSceNetCtl/include/NetCtl.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr int NetCtlErrorInvalidAddr = static_cast<int>(0x80412107);
constexpr int NetCtlEventDisconnected = 1;
constexpr int NetCtlEventIpObtained = 3;

std::uintptr_t g_expectedAddress = 0;
std::size_t g_expectedBytes = 0;
std::size_t g_hits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedAddress && bytes == g_expectedBytes) {
        ++g_hits;
    }
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

struct MappedPage {
    void* data = nullptr;
    std::size_t size = 0;

    MappedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        data = VirtualAlloc(nullptr, size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
#else
        size = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        data = mapped == MAP_FAILED ? nullptr : mapped;
#endif
    }

    ~MappedPage() {
        if (!data) return;
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, size);
#endif
    }

    bool SetReadOnly() const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        return VirtualProtect(data, size, PAGE_READONLY, &oldProtect) != 0;
#else
        return mprotect(data, size, PROT_READ) == 0;
#endif
    }

    bool SetReadWrite() const {
#ifdef _WIN32
        DWORD oldProtect = 0;
        return VirtualProtect(data, size, PAGE_READWRITE, &oldProtect) != 0;
#else
        return mprotect(data, size, PROT_READ | PROT_WRITE) == 0;
#endif
    }
};

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::abort();
    }
}

}

int main() {
    Require(sceNetCtlInit() == 0, "sceNetCtlInit failed");

    MappedPage page;
    Require(page.data != nullptr, "page allocation failed");
    auto* slot = static_cast<int*>(page.data);

    {
        ScopedHostWriteHook hook;
        g_expectedAddress = reinterpret_cast<std::uintptr_t>(slot);
        g_expectedBytes = sizeof(*slot);

        *slot = 123;
        g_hits = 0;
        errno = EINVAL;
        Require(sceNetCtlGetResult(NetCtlEventDisconnected, slot) == 0, "sceNetCtlGetResult failed on writable page");
        Require(*slot == 0, "sceNetCtlGetResult did not store 0");
        Require(g_hits >= 1, "sceNetCtlGetResult did not open HostWrite");
        Require(errno == EINVAL, "sceNetCtlGetResult clobbered errno");

        *slot = 456;
        g_hits = 0;
        errno = EINVAL;
        Require(sceNetCtlGetResultV6(NetCtlEventIpObtained, slot) == 0, "sceNetCtlGetResultV6 failed on writable page");
        Require(*slot == 0, "sceNetCtlGetResultV6 did not store 0");
        Require(g_hits >= 1, "sceNetCtlGetResultV6 did not open HostWrite");
        Require(errno == EINVAL, "sceNetCtlGetResultV6 clobbered errno");

        Require(page.SetReadOnly(), "SetReadOnly failed");

        g_hits = 0;
        errno = EINVAL;
        Require(sceNetCtlGetResult(NetCtlEventDisconnected, slot) == NetCtlErrorInvalidAddr, "sceNetCtlGetResult accepted read-only page");
        Require(g_hits >= 1, "sceNetCtlGetResult read-only path did not open HostWrite");
        Require(errno == EINVAL, "sceNetCtlGetResult read-only path clobbered errno");

        g_hits = 0;
        errno = EINVAL;
        Require(sceNetCtlGetResultV6(NetCtlEventIpObtained, slot) == NetCtlErrorInvalidAddr, "sceNetCtlGetResultV6 accepted read-only page");
        Require(g_hits >= 1, "sceNetCtlGetResultV6 read-only path did not open HostWrite");
        Require(errno == EINVAL, "sceNetCtlGetResultV6 read-only path clobbered errno");
    }

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        Require(page.SetReadWrite(), "SetReadWrite failed");
        *slot = 789;
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(page.data, page.size);

        errno = EINVAL;
        Require(sceNetCtlGetResult(NetCtlEventDisconnected, slot) == 0, "sceNetCtlGetResult failed on write-watched page");
        Require(*slot == 0, "sceNetCtlGetResult did not write to write-watched page");
        Require(errno == EINVAL, "sceNetCtlGetResult clobbered errno on write-watched page");
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(page.data, page.size);

        *slot = 987;
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(page.data, page.size);

        errno = EINVAL;
        Require(sceNetCtlGetResultV6(NetCtlEventIpObtained, slot) == 0, "sceNetCtlGetResultV6 failed on write-watched page");
        Require(*slot == 0, "sceNetCtlGetResultV6 did not write to write-watched page");
        Require(errno == EINVAL, "sceNetCtlGetResultV6 clobbered errno on write-watched page");
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(page.data, page.size);
    }
#endif

    sceNetCtlTerm();
    std::puts("NetCtl GetResult HostWrite tests passed");
    return 0;
}
