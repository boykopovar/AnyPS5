#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include "prx/libc/include/MallocManagedSize.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Require(bool value, const char* message) {
    if (!value) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

static std::uintptr_t g_hostWriteAddr = 0;
static std::size_t g_hostWriteBytes = 0;
static std::size_t g_hostWriteHits = 0;

static void HostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_hostWriteAddr && bytes == g_hostWriteBytes) ++g_hostWriteHits;
    errno = EIO;
}

class MappedPage {
public:
    MappedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        bytes = info.dwPageSize;
        data = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(data != nullptr, "allocate mapped page");
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        Require(pageSize > 0, "query page size");
        bytes = static_cast<std::size_t>(pageSize);
        data = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(data != MAP_FAILED, "allocate mapped page");
#endif
    }
    ~MappedPage() {
#ifdef _WIN32
        VirtualFree(data, 0, MEM_RELEASE);
#else
        munmap(data, bytes);
#endif
    }
    void Protect() {
#ifdef _WIN32
        DWORD previous{};
        Require(VirtualProtect(data, bytes, PAGE_READONLY, &previous) != 0, "protect page");
#else
        Require(mprotect(data, bytes, PROT_READ) == 0, "protect page");
#endif
    }
    void* Data() const { return data; }
    std::size_t Size() const { return bytes; }

private:
    void* data = nullptr;
    std::size_t bytes = 0;
};

static void TestSortHostWriteGuards() {
    const auto sort = _ZNSt3__16__sortIRNS_6__lessIjjEEPjEEvT0_S5_T__nid_postfix;
    MappedPage roPage;
    auto* roValues = static_cast<std::uint32_t*>(roPage.Data());
    roValues[0] = 4;
    roValues[1] = 2;
    roValues[2] = 3;
    roValues[3] = 1;
    roPage.Protect();
    g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(roValues);
    g_hostWriteBytes = 4 * sizeof(std::uint32_t);
    g_hostWriteHits = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
    errno = EINVAL;
    bool rejected = false;
    try {
        sort(roValues, roValues + 4, nullptr);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(rejected && errno == EINVAL && g_hostWriteHits == 1, "read-only sort rejected with HostWrite and preserved errno");

    MappedPage rwPage;
    auto* rwValues = static_cast<std::uint32_t*>(rwPage.Data());
    rwValues[0] = 40;
    rwValues[1] = 10;
    rwValues[2] = 30;
    rwValues[3] = 20;
    g_hostWriteAddr = reinterpret_cast<std::uintptr_t>(rwValues);
    g_hostWriteBytes = 4 * sizeof(std::uint32_t);
    g_hostWriteHits = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&HostWriteHook);
    errno = EINVAL;
    sort(rwValues, rwValues + 4, nullptr);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(errno == EINVAL && g_hostWriteHits == 2, "writable sort guarded with HostWrite and preserved errno");
    Require(rwValues[0] == 10 && rwValues[1] == 20 && rwValues[2] == 30 && rwValues[3] == 40, "writable sort order differs");

#ifndef _WIN32
    if (GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) {
        rwValues[0] = 9;
        rwValues[1] = 3;
        rwValues[2] = 7;
        rwValues[3] = 1;
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(rwPage.Data(), rwPage.Size());
        if (GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.Data()), rwPage.Size())) {
            const auto ignore = [](void*, std::uintptr_t, std::uintptr_t) {};
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.Data()), rwPage.Size(), ignore, nullptr);
            GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(rwPage.Data()), rwPage.Size(), ignore, nullptr);
            sort(rwValues, rwValues + 4, nullptr);
            Require(rwValues[0] == 1 && rwValues[1] == 3 && rwValues[2] == 7 && rwValues[3] == 9, "write-watched sort order differs");
        }
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(rwPage.Data(), rwPage.Size());
    }
#endif
}

int main() {
    const auto sort = _ZNSt3__16__sortIRNS_6__lessIjjEEPjEEvT0_S5_T__nid_postfix;
    std::array<std::uint32_t, 8> values{std::numeric_limits<std::uint32_t>::max(), 0, 3, 3, 0x80000000u, 1, 2, std::numeric_limits<std::uint32_t>::max()};
    sort(values.data(), values.data() + values.size(), nullptr);
    Require((values == std::array<std::uint32_t, 8>{0, 1, 2, 3, 3, 0x80000000u, std::numeric_limits<std::uint32_t>::max(), std::numeric_limits<std::uint32_t>::max()}),
        "unsigned sort order or duplicate count differs");
    std::array<std::uint32_t, 4> partial{99, 42, 7, 88};
    sort(partial.data() + 1, partial.data() + 3, nullptr);
    Require((partial == std::array<std::uint32_t, 4>{99, 7, 42, 88}), "sort changed values outside its range");
    sort(nullptr, nullptr, nullptr);
    std::uint32_t single = 123;
    sort(&single, &single + 1, nullptr);
    Require(single == 123, "one-element sort changed its value");
    try {
        sort(reinterpret_cast<std::uint32_t*>(16), reinterpret_cast<std::uint32_t*>(8), nullptr);
        Require(false, "reversed range was accepted");
    } catch (const std::invalid_argument&) {
    }
    try {
        sort(reinterpret_cast<std::uint32_t*>(1), reinterpret_cast<std::uint32_t*>(9), nullptr);
        Require(false, "unreadable range was accepted");
    } catch (const std::invalid_argument&) {
    }

    void* const sentinelPtr = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x12345678u));
    void* memalignResult = sentinelPtr;
    *__error_nid_postfix() = 77;
    Require(sceLibcMspacePosixMemalign_nid_postfix(nullptr, &memalignResult, 64, 64) == 22,
            "sceLibcMspacePosixMemalign with invalid handle did not return 22");
    Require(*__error_nid_postfix() == 77,
            "sceLibcMspacePosixMemalign with invalid handle modified guest errno");
    Require(memalignResult == sentinelPtr,
            "sceLibcMspacePosixMemalign with invalid handle modified output pointer");

    alignas(64) std::array<std::uint8_t, 512> arenaBuffer{};
    void* arenaHandle = sceLibcMspaceCreate_nid_postfix("test_mspace", arenaBuffer.data(), arenaBuffer.size(), 0);
    Require(arenaHandle == arenaBuffer.data(), "sceLibcMspaceCreate failed");

    memalignResult = sentinelPtr;
    *__error_nid_postfix() = 77;
    Require(sceLibcMspacePosixMemalign_nid_postfix(arenaHandle, &memalignResult, 64, 1024) == 12,
            "sceLibcMspacePosixMemalign with oversized allocation did not return 12");
    Require(*__error_nid_postfix() == 77,
            "sceLibcMspacePosixMemalign OOM modified guest errno");
    Require(memalignResult == sentinelPtr,
            "sceLibcMspacePosixMemalign OOM modified output pointer");

    memalignResult = sentinelPtr;
    *__error_nid_postfix() = 77;
    Require(sceLibcMspacePosixMemalign_nid_postfix(arenaHandle, &memalignResult, 64, 64) == 0,
            "sceLibcMspacePosixMemalign valid aligned allocation failed");
    Require(memalignResult != nullptr && memalignResult != sentinelPtr,
            "sceLibcMspacePosixMemalign did not write allocated pointer");
    Require((reinterpret_cast<std::uintptr_t>(memalignResult) & 63u) == 0,
            "sceLibcMspacePosixMemalign returned unaligned pointer");
    Require(*__error_nid_postfix() == 77,
            "sceLibcMspacePosixMemalign valid allocation modified guest errno");
    sceLibcMspaceFree_nid_postfix(arenaHandle, memalignResult);
    Require(sceLibcMspaceDestroy_nid_postfix(arenaHandle) == 0, "sceLibcMspaceDestroy failed");

    MallocManagedSize stats{};
    stats.size = sizeof(MallocManagedSize);
    *__error_nid_postfix() = 77;
    Require(sceLibcMspaceMallocStats_nid_postfix(nullptr, &stats) == 22,
            "sceLibcMspaceMallocStats with invalid handle did not return 22");
    Require(*__error_nid_postfix() == 77,
            "sceLibcMspaceMallocStats with invalid handle modified guest errno");
    *__error_nid_postfix() = 77;
    Require(sceLibcMspaceMallocStatsFast_nid_postfix(nullptr, &stats) == 22,
            "sceLibcMspaceMallocStatsFast with invalid handle did not return 22");
    Require(*__error_nid_postfix() == 77,
            "sceLibcMspaceMallocStatsFast with invalid handle modified guest errno");

    TestSortHostWriteGuards();
    return 0;
}
