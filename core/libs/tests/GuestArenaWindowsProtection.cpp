#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <windows.h>
#include <array>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string>
#include <system_error>

namespace {

constexpr std::size_t Page = 0x4000;
constexpr std::size_t Small = 0x1000;
constexpr std::uint32_t ReadOnly = 0x02;
constexpr std::uint32_t ReadWrite = 0x04;
constexpr std::uint32_t NoAccess = 0x01;

void Require(bool value, std::source_location location = std::source_location::current()) {
    if (!value) throw std::runtime_error("guest arena Windows protection regression at " + std::to_string(location.line()));
}

DWORD HostProtection(const void* address) {
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(address, &memory, sizeof(memory)) == sizeof(memory));
    return memory.Protect;
}

void ProtectsCommittedPrivateMemory() {
    constexpr std::size_t bytes = 4 * Page;
    auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Page));
    Require(base != nullptr);
    GuestArena::GuestArenaCommit_nid_postfix(base, bytes, ReadWrite, Page);
    base[0] = 1;
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    GuestArena::GuestArenaSetProtection_nid_postfix(address + Small, Page, ReadOnly);
    Require(HostProtection(base) == PAGE_READWRITE);
    Require(HostProtection(base + Small) == PAGE_READONLY);
    Require(HostProtection(base + Page + Small - 1) == PAGE_READONLY);
    Require(HostProtection(base + Page + Small) == PAGE_READWRITE);
    Require(!GuestWritable_nid_no_patch(base + Small, 4));
    Require(GuestWritable_nid_no_patch(base, 4));
    GuestArena::GuestArenaSetProtection_nid_postfix(address + Small, Page, NoAccess);
    Require(HostProtection(base + Small) == PAGE_NOACCESS);
    GuestArena::GuestArenaSetProtection_nid_postfix(address + Small, Page, ReadWrite);
    Require(HostProtection(base + Small) == PAGE_READWRITE);
    Require(GuestWritable_nid_no_patch(base + Small, 4));
    base[Small] = 2;
    Require(base[0] == 1 && base[Small] == 2);
    GuestArena::GuestArenaReset_nid_postfix(base, bytes);
    GuestArena::GuestArenaRelease_nid_postfix(base, bytes);
}

void LeavesReservedMemoryAlone() {
    constexpr std::size_t bytes = 2 * Page;
    auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Page));
    Require(base != nullptr);
    GuestArena::GuestArenaCommit_nid_postfix(base, Page, ReadWrite, Page);
    GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(base), bytes, ReadOnly);
    Require(HostProtection(base) == PAGE_READONLY);
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(base + Page, &memory, sizeof(memory)) == sizeof(memory) && memory.State == MEM_RESERVE);
    GuestArena::GuestArenaSetProtection_nid_postfix(reinterpret_cast<std::uintptr_t>(base), bytes, ReadWrite);
    GuestArena::GuestArenaReset_nid_postfix(base, Page);
    GuestArena::GuestArenaRelease_nid_postfix(base, bytes);
}

std::uint8_t* AllocateAbove(std::uintptr_t start) {
    using AllocateFunction = PVOID(WINAPI*)(HANDLE, PVOID, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
    const auto allocate = reinterpret_cast<AllocateFunction>(GetProcAddress(GetModuleHandleW(L"KernelBase.dll"), "VirtualAlloc2"));
    Require(allocate != nullptr);
    SYSTEM_INFO system{};
    GetSystemInfo(&system);
    const std::uintptr_t granularity = system.dwAllocationGranularity;
    Require(start <= std::numeric_limits<std::uintptr_t>::max() - granularity);
    MEM_ADDRESS_REQUIREMENTS requirements{};
    requirements.LowestStartingAddress = reinterpret_cast<PVOID>((start + granularity - 1) & ~(granularity - 1));
    MEM_EXTENDED_PARAMETER parameter{};
    parameter.Type = MemExtendedParameterAddressRequirements;
    parameter.Pointer = &requirements;
    return static_cast<std::uint8_t*>(allocate(GetCurrentProcess(), nullptr, Page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE, &parameter, 1));
}

void LeavesMemoryOutsideTheArenaAlone() {
    std::uintptr_t arenaBase = 0;
    std::size_t arenaBytes = 0;
    GuestArena::GuestArenaRange_nid_postfix(&arenaBase, &arenaBytes);
    auto* host = AllocateAbove(arenaBase + arenaBytes);
    Require(host != nullptr);
    const auto address = reinterpret_cast<std::uintptr_t>(host);
    Require(address + Page <= arenaBase || address >= arenaBase + arenaBytes);
    GuestArena::GuestArenaSetProtection_nid_postfix(address, Page, ReadOnly);
    Require(HostProtection(host) == PAGE_READWRITE);
    host[0] = 3;
    Require(VirtualFree(host, 0, MEM_RELEASE));
}

void FailedHostWriteLeavesNoActiveWriter() {
    using UnmapFunction = BOOL(WINAPI*)(HANDLE, PVOID, ULONG);
    using MapFunction = PVOID(WINAPI*)(HANDLE, HANDLE, PVOID, ULONG64, SIZE_T, ULONG, ULONG, MEM_EXTENDED_PARAMETER*, ULONG);
    const auto module = GetModuleHandleW(L"KernelBase.dll");
    const auto unmap = reinterpret_cast<UnmapFunction>(GetProcAddress(module, "UnmapViewOfFile2"));
    const auto map = reinterpret_cast<MapFunction>(GetProcAddress(module, "MapViewOfFile3"));
    Require(unmap != nullptr && map != nullptr);

    constexpr std::size_t bytes = 0x10000;
    auto* base = GuestArena::GuestArenaAllocate_nid_postfix(bytes, bytes);
    Require(base != nullptr);
    const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(section != nullptr);
    GuestArena::GuestArenaMap_nid_postfix(base, bytes, section, 0, PAGE_READWRITE);
    const auto collect = [base](bool clear) {
        std::array<void*, bytes / Small> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(base), bytes, pages.data(), &count, clear));
        return count;
    };
    collect(true);
    Require(collect(false) == 0);
    Require(HostProtection(base) == PAGE_READONLY);

    const auto process = GetCurrentProcess();
    Require(unmap(process, base, MEM_PRESERVE_PLACEHOLDER) != 0);
    bool protectionFailed = false;
    try {
        const GuestArena::HostWrite write(base, 16);
    } catch (const std::system_error& error) {
        protectionFailed = error.code().value() == ERROR_INVALID_ADDRESS;
    }
    Require(map(section, process, base, 0, bytes, MEM_REPLACE_PLACEHOLDER, PAGE_EXECUTE_READWRITE, nullptr, 0) == base);
    DWORD previous = 0;
    Require(VirtualProtect(base, bytes, PAGE_READONLY, &previous) != 0);
    Require(protectionFailed);
    collect(true);
    Require(collect(false) == 0);

    {
        const GuestArena::HostWrite write(base, 16);
        Require(write.Open() && HostProtection(base) == PAGE_READWRITE);
    }
    Require(collect(true) == 1);
    Require(HostProtection(base) == PAGE_READONLY && collect(false) == 0);
    GuestArena::GuestArenaReset_nid_postfix(base, bytes);
    GuestArena::GuestArenaForgetSection_nid_postfix(section);
    Require(CloseHandle(section) != 0);

    GuestArena::GuestArenaCommit_nid_postfix(base, bytes, ReadWrite, bytes);
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    Require(GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix([](std::uintptr_t, std::uintptr_t) {}));
    Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(address, Small));
    GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(address, Small);
    GuestArena::GuestArenaReset_nid_postfix(base, bytes);
    GuestArena::GuestArenaRelease_nid_postfix(base, bytes);
}

}

int main() {
    try {
        if (!GuestArena::GuestArenaAvailable_nid_postfix()) {
            std::puts("skipped, the guest arena is not available");
            return 77;
        }
        ProtectsCommittedPrivateMemory();
        LeavesReservedMemoryAlone();
        LeavesMemoryOutsideTheArenaAlone();
        FailedHostWriteLeavesNoActiveWriter();
        std::puts("guest arena Windows protection tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
