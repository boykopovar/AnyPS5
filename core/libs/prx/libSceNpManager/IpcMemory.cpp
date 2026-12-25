#include "prx/libSceNpCommon/include/Api.hpp"
#include "prx/libSceNpManager/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/ExportMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>

namespace {

constexpr int IpcAlreadyInitialized = static_cast<int>(0x80559D00u);
constexpr int IpcNotInitialized = static_cast<int>(0x80559D01u);
constexpr int IpcInvalidState = static_cast<int>(0x80559D03u);
constexpr int IpcInvalidArgument = static_cast<int>(0x80559D04u);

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

void Log(const char* function) {
    std::printf("[NpMgrIpcMem\t] %s() ", function);
}

void LogNotInitialized(const char* function) {
    Log(function);
    std::printf("Not initialized.\n");
}

void PrintStatus(const char* function) {
    NpHeapStat stat{};
    const int result = sceNpHeapGetStat(&heap, &stat);
    Log(function);
    if (result != 0) {
        std::printf("sceNpHeapGetStat failed. ret = 0x%08x\n", result);
        return;
    }
    std::printf("*** poolSize=%lu maxInuseSize=%lu currentInuseSize=%lu ***\n",
        static_cast<unsigned long>(stat.maxSystemSize), static_cast<unsigned long>(stat.maxInuseSize),
        static_cast<unsigned long>(stat.currentInuseSize));
}

}

extern "C" {

int APS5_VABI _sceNpIpcCreateMemoryFromKernel(std::uint64_t size, const char* name) {
    std::lock_guard lock(memoryMutex);
    if (name == nullptr) return IpcInvalidArgument;
    if (initialized) {
        Log("_sceNpIpcCreateMemoryFromKernel");
        std::printf("Already created.\n");
        return IpcAlreadyInitialized;
    }
    ResetState();
    kind = MemoryKind::Kernel;
    void* address = nullptr;
    int result = sceNpAllocateKernelMemoryWithAlignment(size, name, &address, &kernelMemory);
    if (result < 0) {
        Log("_sceNpIpcCreateMemoryFromKernel");
        std::printf("sceNpAllocateKernelMemoryWithAlignment failed. ret = 0x%08x\n", result);
        return result;
    }
    result = sceNpHeapInit(&heap, address, static_cast<std::size_t>(kernelMemory.size), name);
    if (result < 0) {
        Log("_sceNpIpcCreateMemoryFromKernel");
        std::printf("sceNpHeapInit failed. ret = 0x%08x\n", result);
        sceNpFreeKernelMemory(&kernelMemory);
        return result;
    }
    allocator = {_sceNpIpcMallocImpl, _sceNpIpcReallocImpl, _sceNpIpcFreeImpl, nullptr};
    initialized = true;
    return 0;
}

int APS5_VABI _sceNpIpcCreateMemoryFromPool(std::uint64_t size, void* base, const char* name) {
    std::lock_guard lock(memoryMutex);
    if (base == nullptr || name == nullptr) return IpcInvalidArgument;
    if (initialized) {
        Log("_sceNpIpcCreateMemoryFromPool");
        std::printf("Already created.\n");
        return IpcAlreadyInitialized;
    }
    ResetState();
    kind = MemoryKind::Pool;
    const int result = sceNpHeapInit(&heap, base, static_cast<std::size_t>(size), name);
    if (result < 0) {
        Log("_sceNpIpcCreateMemoryFromPool");
        std::printf("sceNpHeapInit failed. ret = 0x%08x\n", result);
        return result;
    }
    allocator = {_sceNpIpcMallocImpl, _sceNpIpcReallocImpl, _sceNpIpcFreeImpl, nullptr};
    initialized = true;
    return 0;
}

int APS5_VABI _sceNpIpcDestroyMemory() {
    std::lock_guard lock(memoryMutex);
    if (!initialized) {
        LogNotInitialized("_sceNpIpcDestroyMemory");
        return IpcNotInitialized;
    }
    if (kind == MemoryKind::Destroyed) return IpcInvalidState;
    if (liveAllocations != 0) PrintStatus("_printMemStatus");
    sceNpHeapDestroy(&heap);
    if (kind == MemoryKind::Kernel) sceNpFreeKernelMemory(&kernelMemory);
    ResetState();
    return 0;
}

void* APS5_VABI _sceNpIpcMallocImpl(std::size_t size, void*) {
    std::lock_guard lock(memoryMutex);
    if (!initialized) {
        LogNotInitialized("_sceNpIpcMallocImpl");
        return nullptr;
    }
    if (kind == MemoryKind::Destroyed) return nullptr;
    void* pointer = _sceNpHeapMalloc_nid_postfix(&heap, size);
    if (pointer != nullptr) {
        ++liveAllocations;
        return pointer;
    }
    Log("_sceNpIpcMallocImpl");
    std::printf("malloc failed. size=%zd\n", size);
    PrintStatus("_printMemStatus");
    return nullptr;
}

void* APS5_VABI _sceNpIpcReallocImpl(void* pointer, std::size_t size, void*) {
    std::lock_guard lock(memoryMutex);
    if (!initialized) {
        LogNotInitialized("_sceNpIpcReallocImpl");
        return nullptr;
    }
    if (kind == MemoryKind::Destroyed) return nullptr;
    void* result = _sceNpHeapRealloc_nid_postfix(&heap, pointer, size);
    if (result != nullptr) {
        if (pointer == nullptr) ++liveAllocations;
        return result;
    }
    if (pointer != nullptr && size == 0u) --liveAllocations;
    Log("_sceNpIpcReallocImpl");
    std::printf("realloc failed. size=%zd\n", size);
    PrintStatus("_printMemStatus");
    return nullptr;
}

void APS5_VABI _sceNpIpcFreeImpl(void* pointer, void*) {
    std::lock_guard lock(memoryMutex);
    if (!initialized) {
        LogNotInitialized("_sceNpIpcFreeImpl");
        return;
    }
    if (kind == MemoryKind::Destroyed) {
        Log("_sceNpIpcFreeImpl");
        std::printf("invalid memory state %d\n", static_cast<int>(kind));
        return;
    }
    if (pointer == nullptr) return;
    _sceNpHeapFree_nid_postfix(&heap, pointer);
    --liveAllocations;
}

NpAllocator* APS5_VABI _sceNpIpcGetNpMemAllocator() {
    std::lock_guard lock(memoryMutex);
    if (!initialized) {
        LogNotInitialized("_sceNpIpcGetNpMemAllocator");
        return nullptr;
    }
    return &allocator;
}

}
