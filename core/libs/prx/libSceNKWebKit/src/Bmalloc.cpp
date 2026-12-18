#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <random>
#include <unordered_map>

namespace NKWebKit {

namespace {

struct AllocationRecord {
    void* raw;
    std::size_t size;
};

std::mutex& AllocationMutex() {
    static auto* mutex = new std::mutex();
    return *mutex;
}

std::unordered_map<const void*, AllocationRecord>& LiveAllocations() {
    static auto* allocations = new std::unordered_map<const void*, AllocationRecord>();
    return *allocations;
}

}  // namespace

struct AllocationHeader {
    void* raw;
    std::size_t size;
};

void* PlaceAllocation(std::size_t size, std::size_t alignment) {
    if (alignment < alignof(std::max_align_t)) {
        alignment = alignof(std::max_align_t);
    }
    if ((alignment & (alignment - 1)) != 0) {
        return nullptr;
    }
    constexpr std::size_t overhead = sizeof(AllocationHeader);
    if (alignment > std::numeric_limits<std::size_t>::max() - overhead) {
        return nullptr;
    }
    const std::size_t slack = alignment + overhead;
    if (size > std::numeric_limits<std::size_t>::max() - slack) {
        return nullptr;
    }
    void* raw = std::malloc(size + slack);
    if (!raw) {
        return nullptr;
    }
    const std::uintptr_t rawAddr = reinterpret_cast<std::uintptr_t>(raw);
    const std::uintptr_t payloadAddr = (rawAddr + overhead + alignment - 1) & ~(static_cast<std::uintptr_t>(alignment) - 1);
    auto* header = reinterpret_cast<AllocationHeader*>(payloadAddr - overhead);
    header->raw = raw;
    header->size = size;
    void* const payload = reinterpret_cast<void*>(payloadAddr);
    try {
        std::lock_guard<std::mutex> lock(AllocationMutex());
        LiveAllocations().emplace(payload, AllocationRecord{raw, size});
    } catch (...) {
        std::free(raw);
        return nullptr;
    }
    return payload;
}

void* Allocate(std::size_t size, std::size_t alignment = 16) {
    void* ptr = PlaceAllocation(size, alignment);
    if (!ptr) {
        std::abort();
    }
    return ptr;
}

void* TryAllocate(std::size_t size, std::size_t alignment = 16) {
    return PlaceAllocation(size, alignment);
}

void Deallocate(void* ptr) {
    if (!ptr) {
        return;
    }
    void* raw = nullptr;
    {
        std::lock_guard<std::mutex> lock(AllocationMutex());
        auto& allocations = LiveAllocations();
        const auto it = allocations.find(ptr);
        if (it == allocations.end()) {
            return;
        }
        raw = it->second.raw;
        allocations.erase(it);
    }
    std::free(raw);
}

bool OwnsAllocation(const void* ptr, std::size_t minSize) {
    if (!ptr) {
        return false;
    }
    std::lock_guard<std::mutex> lock(AllocationMutex());
    const auto& allocations = LiveAllocations();
    const auto it = allocations.find(ptr);
    return it != allocations.end() && it->second.size >= minSize;
}

std::size_t AllocationSize(const void* ptr) {
    if (!ptr) {
        return 0;
    }
    std::lock_guard<std::mutex> lock(AllocationMutex());
    const auto& allocations = LiveAllocations();
    const auto it = allocations.find(ptr);
    return it != allocations.end() ? it->second.size : 0;
}

void* Reallocate(void* ptr, std::size_t newSize, std::size_t alignment = 16) {
    if (!ptr) {
        return Allocate(newSize, alignment);
    }
    if (newSize == 0) {
        Deallocate(ptr);
        return nullptr;
    }
    void* newPtr = Allocate(newSize, alignment);
    const std::size_t oldSize = AllocationSize(ptr);
    std::memcpy(newPtr, ptr, std::min(oldSize, newSize));
    Deallocate(ptr);
    return newPtr;
}

void* TryReallocate(void* ptr, std::size_t newSize, std::size_t alignment = 16) {
    if (!ptr) {
        return TryAllocate(newSize, alignment);
    }
    if (newSize == 0) {
        Deallocate(ptr);
        return nullptr;
    }
    void* newPtr = TryAllocate(newSize, alignment);
    if (!newPtr) {
        return nullptr;
    }
    const std::size_t oldSize = AllocationSize(ptr);
    std::memcpy(newPtr, ptr, std::min(oldSize, newSize));
    Deallocate(ptr);
    return newPtr;
}

void FillRandomBytes(void* buffer, std::size_t size) {
    if (!buffer || size == 0) {
        return;
    }
    std::random_device rd;
    auto* dst = static_cast<std::uint8_t*>(buffer);
    while (size >= sizeof(unsigned int)) {
        const unsigned int val = rd();
        std::memcpy(dst, &val, sizeof(val));
        dst += sizeof(val);
        size -= sizeof(val);
    }
    if (size > 0) {
        const unsigned int val = rd();
        std::memcpy(dst, &val, size);
    }
}

}  // namespace NKWebKit

extern "C" {
void* APS5_VABI _ZN7bmalloc3api15mallocOutOfLineEmNS_8HeapKindE(std::size_t size, std::uint32_t) {
    return NKWebKit::Allocate(size);
}

void APS5_VABI _ZN7bmalloc3api13freeOutOfLineEPvNS_8HeapKindE(void* ptr, std::uint32_t) {
    NKWebKit::Deallocate(ptr);
}

void* APS5_VABI _ZN7bmalloc11IsoTLSEntrynwEm(std::size_t size) {
    return _ZN7bmalloc3api15mallocOutOfLineEmNS_8HeapKindE(size, 0);
}

void APS5_VABI _ZN7bmalloc11IsoTLSEntrydlEPv(void* ptr) {
    _ZN7bmalloc3api13freeOutOfLineEPvNS_8HeapKindE(ptr, 0);
}

void* APS5_VABI _ZN7bmalloc11IsoTLSEntrynaEm(std::size_t size) {
    return _ZN7bmalloc3api15mallocOutOfLineEmNS_8HeapKindE(size, 0);
}

void* APS5_VABI _ZN7bmalloc15IsoHeapImplBasenwEm(std::size_t size) {
    return _ZN7bmalloc3api15mallocOutOfLineEmNS_8HeapKindE(size, 0);
}

void APS5_VABI _ZN7bmalloc15IsoHeapImplBasedlEPv(void* ptr) {
    _ZN7bmalloc3api13freeOutOfLineEPvNS_8HeapKindE(ptr, 0);
}

void* APS5_VABI _ZN7bmalloc15IsoHeapImplBasenaEm(std::size_t size) {
    return _ZN7bmalloc3api15mallocOutOfLineEmNS_8HeapKindE(size, 0);
}

void* APS5_VABI _ZN7bmalloc3api29tryLargeZeroedMemalignVirtualEmmNS_8HeapKindE(std::size_t alignment, std::size_t size, std::uint32_t) {
    void* ptr = NKWebKit::TryAllocate(size, alignment);
    if (ptr) {
        std::memset(ptr, 0, size);
    }
    return ptr;
}

void APS5_VABI _ZN7bmalloc3api8scavengeEv() {
}

bool APS5_VABI _ZN7bmalloc3api9isEnabledENS_8HeapKindE(std::uint32_t) {
    return true;
}

void APS5_VABI _ZN7bmalloc3api21commitAlignedPhysicalEPvmNS_8HeapKindE(void*, std::size_t, std::uint32_t) {
}

void APS5_VABI _ZN7bmalloc3api23decommitAlignedPhysicalEPvmNS_8HeapKindE(void*, std::size_t, std::uint32_t) {
}

void APS5_VABI _ZN7bmalloc3api14enableMiniModeEv() {
}

void APS5_VABI _ZN7bmalloc3api16disableScavengerEv() {
}

std::size_t APS5_VABI _ZN7bmalloc15availableMemoryEv() {
    return static_cast<std::size_t>(16ULL * 1024ULL * 1024ULL * 1024ULL);
}

void APS5_VABI _ZN7bmalloc12cryptoRandomEPvm(void* buffer, std::size_t size) {
    NKWebKit::FillRandomBytes(buffer, size);
}

bool APS5_VABI _ZN7bmalloc16isActiveHeapKindENS_8HeapKindE(std::uint32_t kind) {
    return kind == 0;
}

std::uint32_t APS5_VABI _ZN7bmalloc19mapToActiveHeapKindENS_8HeapKindE(std::uint32_t) {
    return 0;
}


void* APS5_VABI _ZN7bmalloc5Cache25allocateSlowCaseNullCacheENS_8HeapKindEm(std::uint32_t, std::size_t size) {
    return NKWebKit::Allocate(size);
}

void* APS5_VABI _ZN7bmalloc5Cache25allocateSlowCaseNullCacheENS_8HeapKindEmm(std::uint32_t, std::size_t alignment, std::size_t size) {
    return NKWebKit::Allocate(size, alignment);
}

void* APS5_VABI _ZN7bmalloc5Cache28tryAllocateSlowCaseNullCacheENS_8HeapKindEm(std::uint32_t, std::size_t size) {
    return NKWebKit::TryAllocate(size);
}

void* APS5_VABI _ZN7bmalloc5Cache28tryAllocateSlowCaseNullCacheENS_8HeapKindEmm(std::uint32_t, std::size_t alignment, std::size_t size) {
    return NKWebKit::TryAllocate(size, alignment);
}

void APS5_VABI _ZN7bmalloc5Cache27deallocateSlowCaseNullCacheENS_8HeapKindEPv(std::uint32_t, void* object) {
    NKWebKit::Deallocate(object);
}

void* APS5_VABI _ZN7bmalloc5Cache27reallocateSlowCaseNullCacheENS_8HeapKindEPvm(std::uint32_t, void* object, std::size_t newSize) {
    return NKWebKit::Reallocate(object, newSize);
}

void* APS5_VABI _ZN7bmalloc5Cache30tryReallocateSlowCaseNullCacheENS_8HeapKindEPvm(std::uint32_t, void* object, std::size_t newSize) {
    return NKWebKit::TryReallocate(object, newSize);
}

}
