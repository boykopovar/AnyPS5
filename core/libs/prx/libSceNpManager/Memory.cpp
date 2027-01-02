#include "prx/libSceNpCommon/include/Api.hpp"
#include "prx/libSceNpManager/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/ExportMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>

namespace {

constexpr int MemoryAlreadyInitialized = static_cast<int>(0x80550001u);
constexpr int MemoryNotInitialized = static_cast<int>(0x80550002u);
constexpr int MemoryInvalidArgument = static_cast<int>(0x80550003u);

enum class MemoryKind : int {
    Kernel = 0,
    Pool = 1,
    Destroyed = 2,
};

std::mutex memoryMutex;
NpKernelMemory kernelMemory{};
NpHeap heap{};
NpAllocator allocator{};
MemoryKind kind = MemoryKind::Destroyed;
bool initialized = false;
std::uint32_t liveAllocations = 0;

void ResetState() {
    kernelMemory = {};
    heap = {};
    allocator = {};
    kind = MemoryKind::Destroyed;
    initialized = false;
    liveAllocations = 0;
}

void PrintStatus() {
    NpHeapStat stat{};
    if (sceNpHeapGetStat(&heap, &stat) != 0) return;
    std::printf("[NpMgr] _printMemStatus *** poolSize=%llu maxInuseSize=%llu currentInuseSize=%llu ***\n",
        static_cast<unsigned long long>(stat.maxSystemSize), static_cast<unsigned long long>(stat.maxInuseSize),
        static_cast<unsigned long long>(stat.currentInuseSize));
}

}

extern "C" {

int APS5_VABI _sceNpManagerCreateMemoryFromKernel(std::uint64_t size, const char* name) {
    std::lock_guard lock(memoryMutex);
    if (name == nullptr) return MemoryInvalidArgument;
    if (initialized) return MemoryAlreadyInitialized;
    ResetState();
    void* address = nullptr;
    int result = sceNpAllocateKernelMemoryWithAlignment(size, name, &address, &kernelMemory);
    if (result < 0) return result;
    result = sceNpHeapInit(&heap, address, static_cast<std::size_t>(kernelMemory.size), name);
    if (result < 0) {
        sceNpFreeKernelMemory(&kernelMemory);
        ResetState();
        return result;
    }
    allocator = {_sceNpManagerMallocImpl, _sceNpManagerReallocImpl, _sceNpManagerFreeImpl, nullptr};
    kind = MemoryKind::Kernel;
    initialized = true;
    return 0;
}

int APS5_VABI _sceNpManagerCreateMemoryFromPool(std::uint64_t size, void* base, const char* name) {
    std::lock_guard lock(memoryMutex);
    if (base == nullptr || name == nullptr) return MemoryInvalidArgument;
    if (initialized) return MemoryAlreadyInitialized;
    ResetState();
    kind = MemoryKind::Pool;
    const int result = sceNpHeapInit(&heap, base, static_cast<std::size_t>(size), name);
    if (result < 0) return result;
    allocator = {_sceNpManagerMallocImpl, _sceNpManagerReallocImpl, _sceNpManagerFreeImpl, nullptr};
    initialized = true;
    return 0;
}

int APS5_VABI _sceNpManagerDestroyMemory() {
    std::lock_guard lock(memoryMutex);
    if (!initialized) return MemoryNotInitialized;
    if (kind == MemoryKind::Destroyed) return MemoryInvalidArgument;
    if (liveAllocations != 0) PrintStatus();
    sceNpHeapDestroy(&heap);
    if (kind == MemoryKind::Kernel) sceNpFreeKernelMemory(&kernelMemory);
    ResetState();
    return 0;
}

void* APS5_VABI _sceNpManagerMallocImpl(std::size_t size, void*) {
    std::lock_guard lock(memoryMutex);
    if (!initialized || kind == MemoryKind::Destroyed) return nullptr;
    void* pointer = _sceNpHeapMalloc_nid_postfix(&heap, size);
    if (pointer != nullptr) {
        ++liveAllocations;
        return pointer;
    }
    std::printf("[NpMgr] _sceNpManagerMallocImpl malloc failed\n");
    PrintStatus();
    return nullptr;
}

void* APS5_VABI _sceNpManagerReallocImpl(void* pointer, std::size_t size, void*) {
    std::lock_guard lock(memoryMutex);
    if (!initialized || kind == MemoryKind::Destroyed) return nullptr;
    void* result = _sceNpHeapRealloc_nid_postfix(&heap, pointer, size);
    if (result != nullptr) {
        if (pointer == nullptr) ++liveAllocations;
        return result;
    }
    if (pointer != nullptr && size == 0u) --liveAllocations;
    std::printf("[NpMgr] _sceNpManagerReallocImpl realloc failed\n");
    PrintStatus();
    return nullptr;
}

void APS5_VABI _sceNpManagerFreeImpl(void* pointer, void*) {
    std::lock_guard lock(memoryMutex);
    if (!initialized || kind == MemoryKind::Destroyed) return;
    if (pointer == nullptr) return;
    _sceNpHeapFree_nid_postfix(&heap, pointer);
    --liveAllocations;
}

NpAllocator* APS5_VABI _sceNpManagerGetNpMemAllocator() {
    std::lock_guard lock(memoryMutex);
    return initialized ? &allocator : nullptr;
}

}
