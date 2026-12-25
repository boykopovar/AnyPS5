#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "SceTypes.hpp"
#ifdef _WIN32
#include "ProcessParametersFixture.hpp"
#include <array>
#endif
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>

namespace {

constexpr std::size_t Page = 0x4000;

void Require(bool condition, const char* what) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", what);
    std::abort();
}

void RequireReported(void* address, int expected, const char* what) {
    VirtualQueryInfo info{};
    Require(sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0, "virtual query of a mapped page failed");
    void* start = nullptr;
    void* end = nullptr;
    int protection = -1;
    Require(sceKernelQueryMemoryProtection(address, &start, &end, &protection) == 0, "protection query of a mapped page failed");
    if (info.protection == expected && protection == expected) return;
    std::fprintf(stderr, "%s: reported 0x%x (virtual query) and 0x%x (protection query), expected 0x%x\n", what, info.protection, protection, expected);
    std::abort();
}

void ProtectedReports() {
    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, Page, 0x2, 0) == 0 && mapped != nullptr, "write-only flexible map failed");
    RequireReported(mapped, 0x3, "a write-only flexible mapping");
    struct Case {
        int requested;
        int reported;
    };
    constexpr Case Cases[] = {
        {0x1, 0x1}, {0x2, 0x3}, {0x3, 0x3}, {0x10, 0x10}, {0x12, 0x13}, {0x20, 0x20}, {0x22, 0x23}, {0x30, 0x30}, {0x40, 0x40}, {0x80, 0xc0}, {0x82, 0xc3}, {0x100, 0x100}, {0x200, 0x300},
        {0x202, 0x303}, {0x220, 0x320}, {0x2a2, 0x3e3}, {0xf2, 0xf3}, {0x3f2, 0x3f3}, {static_cast<int>(0xfffffff2u), 0x3f3},
    };
    for (const auto& item : Cases) {
        Require(sceKernelMprotect(mapped, Page, item.requested) == 0, "sceKernelMprotect failed");
        char what[64];
        std::snprintf(what, sizeof(what), "sceKernelMprotect 0x%x", static_cast<unsigned>(item.requested));
        RequireReported(mapped, item.reported, what);
    }
    Require(mprotect_nid_postfix(mapped, Page, 0x2) == 0, "write-only mprotect failed");
    RequireReported(mapped, 0x3, "mprotect with PROT_WRITE");
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), Page) == 0, "unmap of the flexible mapping failed");

    std::int64_t physical = 0;
    Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, Page, 0, 0, &physical) == 0, "direct memory allocation failed");
    void* direct = nullptr;
    Require(sceKernelMapDirectMemory(&direct, Page, 0xf2, 0, physical, 0) == 0 && direct != nullptr, "direct map with 0xf2 failed");
    RequireReported(direct, 0xf3, "a direct mapping with 0xf2");
    Require(sceKernelMprotect(direct, Page, static_cast<int>(0xfffffff2u)) == 0, "sceKernelMprotect of the direct mapping failed");
    RequireReported(direct, 0x3f3, "a direct mapping protected with 0xfffffff2");
    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(direct), Page) == 0, "unmap of the direct mapping failed");
}

void NullOutputs() {
    void* mapped = nullptr;
    Require(sceKernelMapFlexibleMemory(&mapped, Page, 0x3, 0) == 0 && mapped != nullptr, "read-write flexible map failed");
    void* const startMark = reinterpret_cast<void*>(0x1111);
    void* const endMark = reinterpret_cast<void*>(0x2222);
    constexpr int ProtectionMark = 0xffff;

    void* start = startMark;
    void* end = endMark;
    int protection = ProtectionMark;
    Require(sceKernelQueryMemoryProtection(mapped, &start, &end, &protection) == 0, "query with every output failed");
    Require(start != startMark && end != endMark && protection == 0x3, "query with every output did not set them");
    Require(reinterpret_cast<std::uintptr_t>(start) <= reinterpret_cast<std::uintptr_t>(mapped) && reinterpret_cast<std::uintptr_t>(mapped) < reinterpret_cast<std::uintptr_t>(end), "reported range does not contain the address");

    start = startMark;
    end = endMark;
    protection = ProtectionMark;
    Require(sceKernelQueryMemoryProtection(mapped, nullptr, &end, &protection) == 0, "query with a NULL start failed");
    Require(start == startMark && end != endMark && protection == 0x3, "query with a NULL start did not set the other outputs");

    start = startMark;
    end = endMark;
    protection = ProtectionMark;
    Require(sceKernelQueryMemoryProtection(mapped, &start, nullptr, &protection) == 0, "query with a NULL end failed");
    Require(start != startMark && end == endMark && protection == 0x3, "query with a NULL end did not set the other outputs");

    start = startMark;
    end = endMark;
    protection = ProtectionMark;
    Require(sceKernelQueryMemoryProtection(mapped, &start, &end, nullptr) == 0, "query with a NULL protection failed");
    Require(start != startMark && end != endMark && protection == ProtectionMark, "query with a NULL protection did not set the other outputs");

    start = startMark;
    end = endMark;
    protection = ProtectionMark;
    Require(sceKernelQueryMemoryProtection(mapped, nullptr, nullptr, nullptr) == 0, "query with every output NULL failed");
    Require(start == startMark && end == endMark && protection == ProtectionMark, "query with every output NULL changed a local value");

    Require(sceKernelMunmap(reinterpret_cast<std::uint64_t>(mapped), Page) == 0, "unmap of the flexible mapping failed");
}

#ifdef _WIN32
void ArmedHeapReports() {
    static std::array<std::byte, 0x40> process{};
    Require(ProcessParametersFixture::Install(process.data(), process.size()), "the process parameters could not be installed");
    constexpr std::size_t Block = 0x10000;
    auto* const heap = static_cast<unsigned char*>(malloc_nid_postfix(4 * Block));
    Require(heap != nullptr, "heap allocation failed");
    auto* const block = reinterpret_cast<unsigned char*>((reinterpret_cast<std::uintptr_t>(heap) + Block - 1) & ~(Block - 1));
    GuestArena::GuestArenaSetArmGate_nid_no_patch(+[] { return true; });
    Require(GuestArena::GuestArenaArmWriteNotices_nid_no_patch(reinterpret_cast<std::uintptr_t>(block), Block), "a heap block was not armed for write notices");
    RequireReported(block, 0x3, "a heap block armed for write notices");
    *static_cast<volatile unsigned char*>(block) = 1;
    Require(!GuestArena::GuestArenaWriteNoticesArmed_nid_no_patch(reinterpret_cast<std::uintptr_t>(block), 1), "a store left the heap block armed");
    RequireReported(block, 0x3, "a heap block after its write notice");
    GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr);
    free_nid_postfix(heap);
}
#endif

}

int main() {
    try {
        ProtectedReports();
        NullOutputs();
#ifdef _WIN32
        ArmedHeapReports();
#endif
    } catch (const std::exception& error) {
        std::fprintf(stderr, "unexpected exception: %s\n", error.what());
        return 1;
    }
    std::puts("reported protections include the read bit of every write bit");
    return 0;
}
