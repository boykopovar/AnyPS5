#include "SceTypes.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libkernel/KernelErrors.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>

namespace {

constexpr int Preset = 77;
constexpr std::size_t Page = 0x4000;
constexpr const char* LongName = "01234567890123456789012345678901";
int mismatches = 0;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "check failed at %s:%u\n", location.file_name(), static_cast<unsigned>(location.line()));
    std::abort();
}

void Check(const char* call, int result, int expectedResult, int expectedErrno) {
    const int actual = *__error_nid_postfix();
    if (result != expectedResult || actual != expectedErrno) {
        ++mismatches;
        std::fprintf(stderr, "%s: result 0x%x errno %d; expected 0x%x errno %d\n", call, static_cast<unsigned>(result), actual, static_cast<unsigned>(expectedResult), expectedErrno);
    }
    *__error_nid_postfix() = Preset;
}

void CheckAllocation() {
    const auto end = static_cast<std::int64_t>(sceKernelGetDirectMemorySize());
    std::int64_t physical = -1;
    *__error_nid_postfix() = Preset;
    Check("allocate, length 100000", sceKernelAllocateDirectMemory(0, end, 100000, 0, 12, &physical), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("allocate, length 0", sceKernelAllocateDirectMemory(0, end, 0, 0, 12, &physical), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("allocate, alignment 3", sceKernelAllocateDirectMemory(0, end, 0x200000, 3, 12, &physical), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("allocate main, length 1", sceKernelAllocateMainDirectMemory(1, 0x200000, 0, &physical), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("allocate main, alignment 0x6000", sceKernelAllocateMainDirectMemory(0x200000, 0x6000, 0, &physical), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("allocate main, more than is free", sceKernelAllocateMainDirectMemory(std::size_t{1} << 38, 0x200000, 0, &physical), SCE_KERNEL_ERROR_EAGAIN, 35);
    Require(physical == -1);
    Check("allocate", sceKernelAllocateDirectMemory(0, end, 0x200000, 0x200000, 12, &physical), 0, Preset);

    std::int64_t start = -1;
    std::size_t size = 0;
    Check("available, used block", sceKernelAvailableDirectMemorySize(physical, physical + 0x200000, 0, &start, &size), SCE_KERNEL_ERROR_ENOMEM, 12);
    Check("available, empty range", sceKernelAvailableDirectMemorySize(0, 0, 0x200000, &start, &size), SCE_KERNEL_ERROR_ENOMEM, 12);
    Check("available", sceKernelAvailableDirectMemorySize(0, end, 0, &start, &size), 0, Preset);

    struct { std::int64_t start; std::int64_t end; int type; } block{};
    Check("query, null output", sceKernelDirectMemoryQuery(physical, 0, nullptr, sizeof(block)), SCE_KERNEL_ERROR_EFAULT, 14);
    Check("query, unmapped output", sceKernelDirectMemoryQuery(physical, 0, reinterpret_cast<void*>(1), sizeof(block)), SCE_KERNEL_ERROR_EFAULT, 14);
    Check("query, offset -1", sceKernelDirectMemoryQuery(-1, 0, &block, sizeof(block)), SCE_KERNEL_ERROR_EACCES, 13);
    Check("query, offset -1, flag bit 30", sceKernelDirectMemoryQuery(-1, 0x40000000, &block, sizeof(block)), SCE_KERNEL_ERROR_EACCES, Preset);
    Check("query", sceKernelDirectMemoryQuery(physical, 0, &block, sizeof(block)), 0, Preset);

    void* address = nullptr;
    Check("map, 32 characters", sceKernelMapNamedDirectMemory(&address, 0x10000, 0x33, 0, physical, 0x10000, LongName), SCE_KERNEL_ERROR_ENAMETOOLONG, 63);
    Require(address != nullptr);
    Check("unmap", sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), 0x10000), 0, Preset);
    address = nullptr;
    Check("map, null name", sceKernelMapNamedDirectMemory(&address, 0x10000, 0x33, 0, physical, 0x10000, nullptr), SCE_KERNEL_ERROR_EFAULT, 14);
    Require(address != nullptr);
    Check("unmap, length 0", sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), 0), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("unmap", sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), 0x10000), 0, Preset);
    address = nullptr;
    Check("map, protection 0x800", sceKernelMapNamedDirectMemory(&address, 0x10000, 0x800, 0, physical, 0x10000, "errno"), SCE_KERNEL_ERROR_EINVAL, Preset);
    Check("map", sceKernelMapNamedDirectMemory(&address, 0x10000, 0x33, 0, physical, 0x10000, "errno"), 0, Preset);
    Check("unmap", sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), 0x10000), 0, Preset);

    Check("release, length 1", sceKernelReleaseDirectMemory(physical, 1), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("release, unaligned start", sceKernelReleaseDirectMemory(physical + 1, Page), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("release, negative start", sceKernelReleaseDirectMemory(-1, Page), SCE_KERNEL_ERROR_EINVAL, Preset);
    Check("release", sceKernelReleaseDirectMemory(physical, 0x200000), 0, Preset);
}

void CheckFlexibleNames() {
    const struct { const char* call; const char* name; int result; int error; } cases[] = {
        {"map flexible, 32 characters", LongName, SCE_KERNEL_ERROR_ENAMETOOLONG, 63},
        {"map flexible, null name", nullptr, SCE_KERNEL_ERROR_EFAULT, 14},
        {"map flexible, empty name", "", 0, Preset},
        {"map flexible, 31 characters", LongName + 1, 0, Preset},
    };
    for (const auto& item : cases) {
        for (const auto map : {sceKernelMapNamedFlexibleMemory, sceKernelMapNamedSystemFlexibleMemory}) {
            void* mapped = nullptr;
            *__error_nid_postfix() = Preset;
            Check(item.call, map(&mapped, Page, 3, 0, item.name), item.result, item.error);
            Require(mapped != nullptr);
            Check("unmap", sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), Page), 0, Preset);
        }
    }
    const auto* const unreadable = reinterpret_cast<const char*>(0x10);
    void* mapped = nullptr;
    Check("map flexible, unreadable name", sceKernelMapNamedFlexibleMemory(&mapped, Page, 3, 0, unreadable), SCE_KERNEL_ERROR_EFAULT, 14);
    Check("unmap", sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), Page), 0, Preset);
}

void CheckQueries() {
    void* mapped = nullptr;
    Require(sceKernelMapNamedFlexibleMemory(&mapped, 4 * Page, 3, 0, "errno") == 0);
    *__error_nid_postfix() = Preset;
    VirtualQueryInfo info{};
    Check("virtual query, flags 2", sceKernelVirtualQuery(mapped, 2, &info, sizeof(info)), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("virtual query, flags -1", sceKernelVirtualQuery(mapped, -1, &info, sizeof(info)), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("virtual query, null output", sceKernelVirtualQuery(mapped, 0, nullptr, sizeof(info)), SCE_KERNEL_ERROR_EFAULT, 14);
    Check("virtual query, null address", sceKernelVirtualQuery(nullptr, 0, &info, sizeof(info)), SCE_KERNEL_ERROR_EACCES, 13);
    Check("virtual query, address past the user range", sceKernelVirtualQuery(reinterpret_cast<const void*>(~std::uintptr_t{0}), 0, &info, sizeof(info)), SCE_KERNEL_ERROR_EINVAL, Preset);
    Check("virtual query", sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)), 0, Preset);

    void* start = nullptr;
    void* end = nullptr;
    int protection = 0;
    Check("query protection, null address", sceKernelQueryMemoryProtection(nullptr, &start, &end, &protection), SCE_KERNEL_ERROR_EACCES, 13);
    Check("query protection, address 0x1000", sceKernelQueryMemoryProtection(reinterpret_cast<void*>(0x1000), &start, &end, &protection), SCE_KERNEL_ERROR_EACCES, 13);
    Check("query protection", sceKernelQueryMemoryProtection(mapped, &start, &end, &protection), 0, Preset);

    Check("is stack, null address", sceKernelIsStack(nullptr, &start, &end), SCE_KERNEL_ERROR_EACCES, 13);
    Check("is stack, address -1", sceKernelIsStack(reinterpret_cast<void*>(~std::uintptr_t{0}), &start, &end), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("is stack, mapped page", sceKernelIsStack(mapped, &start, &end), 0, Preset);

    Check("name, 32 characters", sceKernelSetVirtualRangeName(mapped, Page, LongName), SCE_KERNEL_ERROR_ENAMETOOLONG, 63);
    Check("name, null", sceKernelSetVirtualRangeName(mapped, Page, nullptr), SCE_KERNEL_ERROR_EFAULT, 14);
    Check("name", sceKernelSetVirtualRangeName(mapped, Page, LongName + 1), 0, Preset);

    Check("release flexible, null address", sceKernelReleaseFlexibleMemory(nullptr, Page), SCE_KERNEL_ERROR_EINVAL, 22);
    Check("release flexible, unaligned address", sceKernelReleaseFlexibleMemory(static_cast<char*>(mapped) + 1, Page), SCE_KERNEL_ERROR_EINVAL, Preset);
    Check("release flexible, unaligned length", sceKernelReleaseFlexibleMemory(mapped, Page + 1), SCE_KERNEL_ERROR_EINVAL, Preset);
    Check("release flexible, length 0", sceKernelReleaseFlexibleMemory(mapped, 0), 0, Preset);

    Check("unmap", sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), 4 * Page), 0, Preset);
    Check("virtual query, unmapped address", sceKernelVirtualQuery(mapped, 0, &info, sizeof(info)), SCE_KERNEL_ERROR_EACCES, 13);
    Check("query protection, unmapped address", sceKernelQueryMemoryProtection(mapped, &start, &end, &protection), SCE_KERNEL_ERROR_EACCES, 13);
    Check("is stack, unmapped address", sceKernelIsStack(mapped, &start, &end), SCE_KERNEL_ERROR_EACCES, 13);
    Check("unlock, unmapped address", sceKernelMunlock_nid_postfix(mapped, Page), SCE_KERNEL_ERROR_ENOMEM, Preset);
}

void CheckDmemAliasing() {
    *__error_nid_postfix() = Preset;
    Check("enable aliasing", sceKernelEnableDmemAliasing(), SCE_KERNEL_ERROR_EPERM, Preset);
    const auto end = static_cast<std::int64_t>(sceKernelGetDirectMemorySize());
    std::int64_t physical = -1;
    Check("allocate aliased memory", sceKernelAllocateDirectMemory(0, end, Page, 0, 0, &physical), 0, Preset);
    void* first = nullptr;
    void* second = nullptr;
    Check("map aliased memory", sceKernelMapDirectMemory(&first, Page, 3, 0, physical, 0), 0, Preset);
    Check("map aliased memory again", sceKernelMapDirectMemory(&second, Page, 3, 0, physical, 0), 0, Preset);
    Require(first != nullptr && second != nullptr && first != second);
    static_cast<unsigned char*>(first)[0] = 42;
    Require(static_cast<unsigned char*>(second)[0] == 42);
    Check("unmap aliased memory", sceKernelMunmap(reinterpret_cast<std::uint64_t>(second), Page), 0, Preset);
    Check("unmap original memory", sceKernelMunmap(reinterpret_cast<std::uint64_t>(first), Page), 0, Preset);
    Check("release aliased memory", sceKernelReleaseDirectMemory(physical, Page), 0, Preset);
}

}

int main() {
    CheckAllocation();
    CheckFlexibleNames();
    CheckQueries();
    CheckDmemAliasing();
    return mismatches == 0 ? 0 : 1;
}
