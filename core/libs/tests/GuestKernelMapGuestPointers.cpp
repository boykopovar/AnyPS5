#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "SceTypes.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "prx/libc/include/GuestArena.hpp"
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr std::size_t GuestPageSize = 0x4000;
constexpr int ReadWrite = 3;
constexpr int MapFixed = 0x10;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "guest kernel map guest pointers check failed at %s:%u\n",
            location.file_name(), static_cast<unsigned>(location.line()));
        std::abort();
    }
}

std::size_t HostPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

void** UnmappedSlot() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, HostPageSize(), MEM_RESERVE, PAGE_NOACCESS);
    Require(page != nullptr);
#else
    void* page = mmap(nullptr, HostPageSize(), PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
#endif
    return static_cast<void**>(page);
}

void** ReadOnlySlot(void* value) {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, HostPageSize(), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(page != nullptr);
    *static_cast<void**>(page) = value;
    DWORD old = 0;
    Require(VirtualProtect(page, HostPageSize(), PAGE_READONLY, &old) != 0);
#else
    void* page = mmap(nullptr, HostPageSize(), PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
    *static_cast<void**>(page) = value;
    Require(mprotect(page, HostPageSize(), PROT_READ) == 0);
#endif
    return static_cast<void**>(page);
}

std::size_t AvailableFlexible() {
    std::size_t size = 0;
    Require(sceKernelAvailableFlexibleMemorySize(&size) == 0);
    return size;
}

void Unmap(void* address) {
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), GuestPageSize) == 0);
}

void CheckFlexible() {
    void** unmapped = UnmappedSlot();
    void** readOnly = ReadOnlySlot(nullptr);
    const std::size_t before = AvailableFlexible();
    Require(sceKernelMapFlexibleMemory(unmapped, GuestPageSize, ReadWrite, 0) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelMapFlexibleMemory(readOnly, GuestPageSize, ReadWrite, 0) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelMapNamedFlexibleMemory(unmapped, GuestPageSize, ReadWrite, 0, "slot") == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelMapNamedFlexibleMemory(readOnly, GuestPageSize, ReadWrite, 0, "slot") == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelMapNamedSystemFlexibleMemory(unmapped, GuestPageSize, ReadWrite, 0, "slot") == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelMapNamedSystemFlexibleMemory(readOnly, GuestPageSize, ReadWrite, 0, "slot") == SCE_KERNEL_ERROR_EFAULT);
    Require(*readOnly == nullptr && AvailableFlexible() == before);

    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, GuestPageSize, ReadWrite, 0) == 0 && mapped != nullptr);
    static_cast<volatile unsigned char*>(mapped)[GuestPageSize - 1] = 1;
    Unmap(mapped);
    void* fixed = mapped;
    Require(sceKernelMapNamedFlexibleMemory(&fixed, GuestPageSize, ReadWrite, MapFixed, "slot") == 0 && fixed == mapped);
    Unmap(fixed);
    void* system = mapped;
    Require(sceKernelMapNamedSystemFlexibleMemory(&system, GuestPageSize, ReadWrite, MapFixed, "slot") == 0 && system == mapped);
    Unmap(system);
}

void CheckDirect() {
    std::int64_t physical = -1;
    Require(sceKernelAllocateDirectMemory(0, static_cast<std::int64_t>(sceKernelGetDirectMemorySize()), GuestPageSize, GuestPageSize, 0, &physical) == 0);
    void** unmapped = UnmappedSlot();
    void** readOnly = ReadOnlySlot(nullptr);
    Require(sceKernelMapDirectMemory(unmapped, GuestPageSize, ReadWrite, 0, physical, 0) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelMapDirectMemory(readOnly, GuestPageSize, ReadWrite, 0, physical, 0) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelMapDirectMemory2(unmapped, GuestPageSize, 0, ReadWrite, 0, physical, 0) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelMapDirectMemory2(readOnly, GuestPageSize, 0, ReadWrite, 0, physical, 0) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelMapNamedDirectMemory(unmapped, GuestPageSize, ReadWrite, 0, physical, 0, "slot") == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelMapNamedDirectMemory(readOnly, GuestPageSize, ReadWrite, 0, physical, 0, "slot") == SCE_KERNEL_ERROR_EFAULT);
    Require(*readOnly == nullptr);

    void* mapped = nullptr;
    Require(sceKernelMapDirectMemory(&mapped, GuestPageSize, ReadWrite, 0, physical, 0) == 0 && mapped != nullptr);
    static_cast<volatile unsigned char*>(mapped)[0] = 2;
    Unmap(mapped);
    void* fixed = mapped;
    Require(sceKernelMapDirectMemory2(&fixed, GuestPageSize, 0, ReadWrite, MapFixed, physical, 0) == 0 && fixed == mapped);
    Require(static_cast<volatile unsigned char*>(fixed)[0] == 2);
    Unmap(fixed);
    void* named = mapped;
    Require(sceKernelMapNamedDirectMemory(&named, GuestPageSize, ReadWrite, MapFixed, physical, 0, "slot") == 0 && named == mapped);
    Require(static_cast<volatile unsigned char*>(named)[0] == 2);
    Unmap(named);
    Require(sceKernelReleaseDirectMemory(physical, GuestPageSize) == 0);
}

#ifdef _WIN32
void CheckWatchedMapSlots() {
    constexpr std::size_t bytes = 0x10000;
    auto** slots = static_cast<void**>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, bytes));
    Require(slots != nullptr);
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(section != nullptr);
    GuestArena::GuestArenaMap_nid_postfix(slots, bytes, section, 0, PAGE_READWRITE);
    const auto collect = [slots] {
        void* page = nullptr;
        std::size_t count = 1;
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(slots), 0x1000, &page, &count, true));
        return count;
    };
    const auto requireArmed = [slots] {
        MEMORY_BASIC_INFORMATION memory{};
        Require(VirtualQuery(slots, &memory, sizeof(memory)) == sizeof(memory) && memory.Protect == PAGE_READONLY);
    };
    collect();
    requireArmed();
    Require(sceKernelMapNamedSystemFlexibleMemory(slots, GuestPageSize, ReadWrite, 0, "system") == 0);
    Require(slots[0] != nullptr && collect() == 1);
    Unmap(slots[0]);

    std::int64_t physical = -1;
    Require(sceKernelAllocateDirectMemory(0, static_cast<std::int64_t>(sceKernelGetDirectMemorySize()), GuestPageSize, GuestPageSize, 0, &physical) == 0);
    requireArmed();
    Require(sceKernelMapNamedDirectMemory(slots + 1, GuestPageSize, ReadWrite, 0, physical, 0, "direct") == 0);
    Require(slots[1] != nullptr && collect() == 1);
    Unmap(slots[1]);
    Require(sceKernelReleaseDirectMemory(physical, GuestPageSize) == 0);
    GuestArena::GuestArenaReset_nid_postfix(slots, bytes);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    Require(CloseHandle(section) != 0);
    GuestArena::GuestArenaRelease_nid_postfix(slots, bytes);
}
#endif

void CheckReserve() {
    void** unmapped = UnmappedSlot();
    void** readOnly = ReadOnlySlot(nullptr);
    Require(sceKernelReserveVirtualRange(unmapped, GuestPageSize, 0, 0) == SCE_KERNEL_ERROR_EFAULT);
    Require(sceKernelReserveVirtualRange(readOnly, GuestPageSize, 0, 0) == SCE_KERNEL_ERROR_EFAULT);
    Require(*readOnly == nullptr);

    void* reserved = nullptr;
    Require(sceKernelReserveVirtualRange(&reserved, GuestPageSize, 0, 0) == 0 && reserved != nullptr);
    void* fixed = reserved;
    Require(sceKernelMapFlexibleMemory(&fixed, GuestPageSize, ReadWrite, MapFixed) == 0 && fixed == reserved);
    Unmap(fixed);
}

} // namespace

int main() {
    CheckFlexible();
    CheckDirect();
#ifdef _WIN32
    CheckWatchedMapSlots();
#endif
    CheckReserve();
    return 0;
}
