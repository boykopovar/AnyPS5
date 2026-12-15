#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/GuestStringStorage.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

std::set<void*> live;

void* APS5_VABI TestAllocate(std::size_t size) {
    void* pointer = std::malloc(size ? size : 1);
    live.insert(pointer);
    return pointer;
}

void APS5_VABI TestFree(void* pointer) {
    if (!pointer) return;
    if (live.erase(pointer) != 1) std::abort();
    std::free(pointer);
}

void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) {
    void* pointer = TestAllocate(count * size);
    std::memset(pointer, 0, count * size);
    return pointer;
}

void* APS5_VABI TestReallocate(void*, std::size_t) { std::abort(); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return TestAllocate(size); }
void* APS5_VABI TestRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = TestAllocate(size);
    return 0;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc VideoBitrateAllocation::ToString check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction> void RequireFault(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::runtime_error& error) {
        Require(std::string_view(error.what()).find("faults on") != std::string_view::npos, location);
        return;
    }
    Require(false, location);
}

template<typename TAction> void RequireInvalid(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0);
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        base = static_cast<unsigned char*>(mapped);
        Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0);
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0);
#endif
    }

    ~GuardedPages() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 3);
#endif
    }

    unsigned char* ReadOnly() const { return base + pageSize; }
    unsigned char* Guard() const { return base + pageSize * 2; }
};

struct Allocation {
    std::uint32_t sum = 0;
    struct {
        std::uint32_t value;
        std::uint8_t engaged;
    } bitrates[5][4]{};
    std::uint8_t bandwidthLimited = 0;

    Allocation& Set(std::size_t spatial, std::size_t temporal, std::uint32_t value) {
        bitrates[spatial][temporal].value = value;
        bitrates[spatial][temporal].engaged = 1;
        sum += value;
        return *this;
    }
};

static_assert(sizeof(Allocation) == 168);

std::string ToString(const void* allocation) {
    WebRtcGuestString result{};
    std::memset(&result, 0xa5, sizeof(result));
    Require(_ZNK6webrtc22VideoBitrateAllocation8ToStringB8__sce_v2Ev_nid_postfix(&result, allocation) == &result);
    Require(result.capacity == (result.size <= 15 ? 15 : (result.size | 15)));
    const char* data = WebRtcGuestStringData(result);
    Require(data[result.size] == '\0');
    std::string text(data, result.size);
    if (result.capacity > 15)
        GuestStringStorage::Deallocate(result.pointer, result.capacity + 1);
    return text;
}

std::string Format(const Allocation& allocation) {
    return ToString(&allocation);
}

void TestFormatsLikeTheSource() {
    const Allocation empty;
    Require(ToString(&empty) == "VideoBitrateAllocation [ [] ]");
    Require(Format(Allocation().Set(0, 0, 100).Set(0, 1, 200)) == "VideoBitrateAllocation [ [100, 200] ]");
    Require(Format(Allocation().Set(0, 0, 100).Set(1, 0, 200).Set(1, 1, 50)) ==
        "VideoBitrateAllocation [\n  [100],\n  [200, 50] ]");
    Require(Format(Allocation().Set(0, 0, 0).Set(0, 1, 100)) == "VideoBitrateAllocation [ [0, 100] ]");
    Require(Format(Allocation().Set(1, 0, 100)) == "VideoBitrateAllocation [\n  [],\n  [100] ]");
    Allocation layers;
    for (std::size_t spatial = 0; spatial < 5; ++spatial)
        for (std::size_t temporal = 0; temporal < 4; ++temporal)
            layers.Set(spatial, temporal, 4294967295u);
    layers.sum = 4294967276u;
    Require(ToString(&layers) == "VideoBitrateAllocation [\n  [4294967295, 4294967295, 4294967295, 4294967295],\n"
        "  [4294967295, 4294967295, 4294967295, 4294967295],\n  [4294967295, 4294967295, 4294967295, 4294967295],\n"
        "  [4294967295, 4294967295, 4294967295, 4294967295],\n  [4294967295, 4294967295, 4294967295, 4294967295] ]");
    Require(live.empty());
}

void TestReadsOnlyEngagedBitrates() {
    Allocation allocation;
    allocation.Set(0, 0, 50).Set(0, 2, 25);
    allocation.bitrates[0][1].value = 999;
    allocation.bitrates[0][3].value = 7;
    allocation.bandwidthLimited = 1;
    Require(ToString(&allocation) == "VideoBitrateAllocation [ [50, 0, 25] ]");
    Require(live.empty());
}

void TestFaultsAndUnwritableResults() {
    GuardedPages pages;
    RequireFault([] { ToString(nullptr); });
    RequireFault([&] { ToString(pages.Guard()); });
    RequireFault([&] { ToString(pages.Guard() - 100); });
    const Allocation allocation = Allocation().Set(0, 0, 1);
    std::memcpy(pages.ReadOnly() - sizeof(allocation), &allocation, sizeof(allocation));
    Require(ToString(pages.ReadOnly() - sizeof(allocation)) == "VideoBitrateAllocation [ [1] ]");
    RequireInvalid([&] { _ZNK6webrtc22VideoBitrateAllocation8ToStringB8__sce_v2Ev_nid_postfix(nullptr, &allocation); });
    RequireInvalid([&] {
        _ZNK6webrtc22VideoBitrateAllocation8ToStringB8__sce_v2Ev_nid_postfix(reinterpret_cast<WebRtcGuestString*>(pages.ReadOnly()), &allocation);
    });
    RequireInvalid([&] {
        _ZNK6webrtc22VideoBitrateAllocation8ToStringB8__sce_v2Ev_nid_postfix(reinterpret_cast<WebRtcGuestString*>(pages.Guard()), &allocation);
    });
    Require(live.empty());
}

}

int main() {
    const std::array<void*, 10> api {
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());
    TestFormatsLikeTheSource();
    TestReadsOnlyEngagedBitrates();
    TestFaultsAndUnwritableResults();
    return 0;
}
