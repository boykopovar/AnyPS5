#include "prx/libSceMat/include/Api.hpp"
#include "SceTypes.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

constexpr std::int32_t Einval = static_cast<std::int32_t>(0x80020016u);
constexpr std::int32_t Efault = static_cast<std::int32_t>(0x8002000Eu);
constexpr std::int32_t Enomem = static_cast<std::int32_t>(0x8002000Cu);
constexpr std::int32_t Enosys = static_cast<std::int32_t>(0x8002004Eu);

constexpr std::uint32_t PoolOpReserve = 0;
constexpr std::uint32_t PoolOpCommit = 1;
constexpr std::uint32_t PoolOpDecommit = 2;
constexpr std::uint32_t PoolOpExpand = 3;

int failures = 0;

void Require(bool value, const char* name, const char* what) {
    if (value) return;
    std::fprintf(stderr, "%s: %s\n", name, what);
    ++failures;
}

void CheckPreInit() {
    Require(sceMatAlloc(nullptr, 64) == nullptr, "sceMatAlloc", "an allocation before initialization did not return null");
    Require(sceMatCalloc(nullptr, 4, 16) == nullptr, "sceMatCalloc", "a calloc before initialization did not return null");
    Require(sceMatMspaceCreate(1024) == nullptr, "sceMatMspaceCreate", "a create before initialization did not return null");
    Require(sceMatMspaceDestroy(nullptr) == Einval, "sceMatMspaceDestroy", "a destroy before initialization did not return EINVAL");
    Require(sceMatReallocBegin(nullptr, nullptr, 32) == nullptr, "sceMatReallocBegin", "a realloc before initialization did not return null");
    Require(sceMatReallocEnd(nullptr, nullptr) == Einval, "sceMatReallocEnd", "a realloc end before initialization did not return EINVAL");
    Require(sceMatMemoryPoolReserve(nullptr, 64) == Einval, "sceMatMemoryPoolReserve", "a reserve before initialization did not return EINVAL");
    std::int32_t done = 77;
    Require(sceMatMemoryPoolBatch(nullptr, 0, &done, 0) == Einval, "sceMatMemoryPoolBatch", "a batch before initialization did not return EINVAL");
    std::uint32_t owner = 77;
    Require(sceMatRegisterOwner("owner", &owner) == Einval, "sceMatRegisterOwner", "a register before initialization did not return EINVAL");
    Require(sceMatNewFrame() == Einval, "sceMatNewFrame", "a new frame before initialization did not return EINVAL");
    Require(sceMatPopMarker() == Einval, "sceMatPopMarker", "a pop before initialization did not return EINVAL");
    Require(sceMatUninitialize() == Einval, "sceMatUninitialize", "an uninitialize before initialization did not return EINVAL");
}

void CheckHeap() {
    void* block = sceMatAlloc(nullptr, 64);
    Require(block != nullptr, "sceMatAlloc", "an allocation failed");
    std::memset(block, 0x5A, 64);
    Require(sceMatTagAllocation(block, "heap-block") == 0, "sceMatTagAllocation", "tagging a live block failed");
    Require(sceMatTagAllocation(block, nullptr) == Einval, "sceMatTagAllocation", "a null tag was taken");
    Require(sceMatTagAllocation(nullptr, "tag") == Einval, "sceMatTagAllocation", "a null pointer was taken");
    Require(sceMatTagAllocation(reinterpret_cast<void*>(0x10), "tag") == Einval, "sceMatTagAllocation", "an untracked pointer was taken");
    errno = 71;
    Require(sceMatTagAllocation(block, reinterpret_cast<const char*>(0x10)) == Efault, "sceMatTagAllocation", "an unreadable tag was taken");
    Require(errno == 71, "sceMatTagAllocation", "errno was not preserved");
    sceMatFree(nullptr, block);
    Require(sceMatTagAllocation(block, "tag") == Einval, "sceMatTagAllocation", "a freed block is still tracked");
    sceMatFree(nullptr, block);
    sceMatFree(nullptr, nullptr);
    void* zero = sceMatCalloc(nullptr, 8, 8);
    Require(zero != nullptr, "sceMatCalloc", "a calloc failed");
    bool cleared = true;
    for (std::size_t i = 0; i < 64u; ++i) cleared = cleared && static_cast<unsigned char*>(zero)[i] == 0;
    Require(cleared, "sceMatCalloc", "a calloc was not zeroed");
    Require(sceMatCalloc(nullptr, static_cast<std::size_t>(-1), 2) == nullptr, "sceMatCalloc", "a multiplying overflow was taken");
    void* grown = sceMatReallocBegin(nullptr, zero, 128);
    Require(grown != nullptr, "sceMatReallocBegin", "a realloc failed");
    cleared = true;
    for (std::size_t i = 0; i < 64u; ++i) cleared = cleared && static_cast<unsigned char*>(grown)[i] == 0;
    Require(cleared, "sceMatReallocBegin", "a realloc did not preserve the content");
    Require(sceMatReallocEnd(nullptr, grown) == 0, "sceMatReallocEnd", "a realloc end failed");
    Require(sceMatReallocEnd(nullptr, reinterpret_cast<void*>(0x10)) == Einval, "sceMatReallocEnd", "an untracked pointer was taken");
    Require(sceMatReallocBegin(nullptr, reinterpret_cast<void*>(0x10), 16) == nullptr, "sceMatReallocBegin", "an untracked pointer was taken");
    sceMatFree(nullptr, grown);
    void* fromNull = sceMatReallocBegin(nullptr, nullptr, 24);
    Require(fromNull != nullptr, "sceMatReallocBegin", "a realloc from null failed");
    sceMatFree(nullptr, fromNull);
}

void CheckMspace() {
    void* arena = sceMatMspaceCreate(1024);
    Require(arena != nullptr, "sceMatMspaceCreate", "an arena create failed");
    Require(sceMatMspaceDestroy(nullptr) == Einval, "sceMatMspaceDestroy", "a null arena was taken");
    Require(sceMatMspaceDestroy(reinterpret_cast<void*>(0x10)) == Einval, "sceMatMspaceDestroy", "an unknown arena was taken");
    void* block = sceMatAlloc(arena, 512);
    Require(block != nullptr, "sceMatAlloc", "an arena allocation failed");
    Require(sceMatAlloc(arena, 600) == nullptr, "sceMatAlloc", "an over-capacity allocation was taken");
    Require(sceMatMspaceDestroy(arena) == Einval, "sceMatMspaceDestroy", "destroying an arena with live blocks was taken");
    Require(sceMatTagPool(arena, "arena") == 0, "sceMatTagPool", "tagging an arena failed");
    Require(sceMatTagPool(arena, nullptr) == Einval, "sceMatTagPool", "a null tag was taken");
    Require(sceMatTagPool(nullptr, "tag") == Einval, "sceMatTagPool", "a null arena was taken");
    Require(sceMatTagPool(reinterpret_cast<void*>(0x10), "tag") == Einval, "sceMatTagPool", "an unknown arena was taken");
    sceMatFree(arena, block);
    Require(sceMatMspaceDestroy(arena) == 0, "sceMatMspaceDestroy", "destroying a drained arena failed");
    void* empty = sceMatMspaceCreate(0);
    Require(empty != nullptr, "sceMatMspaceCreate", "a zero-capacity arena failed");
    Require(sceMatAlloc(empty, 1) == nullptr, "sceMatAlloc", "an allocation from a zero-capacity arena was taken");
    Require(sceMatMspaceDestroy(empty) == 0, "sceMatMspaceDestroy", "destroying the empty arena failed");
}

void CheckPoolMemory() {
    void* pool = sceMatMspaceCreate(2048);
    Require(pool != nullptr, "sceMatMspaceCreate", "a pool create failed");
    void* block = sceMatAllocPoolMemory(pool, 128);
    Require(block != nullptr, "sceMatAllocPoolMemory", "a pool allocation failed");
    Require(sceMatAllocPoolMemory(reinterpret_cast<void*>(0x10), 128) == nullptr, "sceMatAllocPoolMemory", "an unknown pool was taken");
    void* grown = sceMatReallocPoolMemory(pool, block, 256);
    Require(grown != nullptr, "sceMatReallocPoolMemory", "a pool realloc failed");
    sceMatFreePoolMemory(pool, grown);
    sceMatFreePoolMemory(pool, nullptr);
    Require(sceMatMemoryPoolReserve(pool, 4096) == 0, "sceMatMemoryPoolReserve", "a reserve failed");
    Require(sceMatMemoryPoolReserve(nullptr, 4096) == Einval, "sceMatMemoryPoolReserve", "a null pool was taken");
    Require(sceMatMemoryPoolCommit(pool, 1024) == 0, "sceMatMemoryPoolCommit", "a commit failed");
    Require(sceMatMemoryPoolCommit(pool, 1u << 30) == Einval, "sceMatMemoryPoolCommit", "a commit past the reservation was taken");
    Require(sceMatMemoryPoolDecommit(pool, 1024) == 0, "sceMatMemoryPoolDecommit", "a decommit failed");
    Require(sceMatMemoryPoolDecommit(pool, 1) == Einval, "sceMatMemoryPoolDecommit", "a decommit past the commitment was taken");
    Require(sceMatMemoryPoolExpand(pool, 1024) == 0, "sceMatMemoryPoolExpand", "an expand failed");
    void* src = sceMatMspaceCreate(512);
    Require(src != nullptr, "sceMatMspaceCreate", "a second arena create failed");
    Require(sceMatMemoryPoolReserve(src, 512) == 0, "sceMatMemoryPoolReserve", "a source reserve failed");
    Require(sceMatMemoryPoolMove(pool, pool) == Einval, "sceMatMemoryPoolMove", "a self move was taken");
    Require(sceMatMemoryPoolMove(pool, nullptr) == Einval, "sceMatMemoryPoolMove", "a null source was taken");
    Require(sceMatMemoryPoolMove(pool, src) == 0, "sceMatMemoryPoolMove", "a move failed");
    Require(sceMatMemoryPoolCommit(pool, 512) == 0, "sceMatMemoryPoolCommit", "a commit of moved capacity failed");
    Require(sceMatMemoryPoolCommit(src, 1) == Einval, "sceMatMemoryPoolCommit", "a commit on the drained source was taken");
    void* busy = sceMatAlloc(pool, 16);
    Require(busy != nullptr, "sceMatAlloc", "an allocation for the move check failed");
    Require(sceMatMemoryPoolMove(src, pool) == Einval, "sceMatMemoryPoolMove", "a move of a live pool was taken");
    sceMatFree(pool, busy);
    Require(sceMatMspaceDestroy(pool) == 0, "sceMatMspaceDestroy", "destroying the pool failed");
    Require(sceMatMspaceDestroy(src) == 0, "sceMatMspaceDestroy", "destroying the source failed");
}

void CheckBatch() {
    void* pool = sceMatMspaceCreate(8192);
    Require(pool != nullptr, "sceMatMspaceCreate", "a batch pool create failed");
    SceMatPoolBatchEntry entries[2] = {};
    entries[0].op = PoolOpReserve;
    entries[0].pool = pool;
    entries[0].size = 4096;
    entries[1].op = PoolOpCommit;
    entries[1].pool = pool;
    entries[1].size = 1024;
    std::int32_t done = 77;
    Require(sceMatMemoryPoolBatch(entries, 2, &done, 0) == 0 && done == 2, "sceMatMemoryPoolBatch", "a reserve plus commit batch failed");
    Require(entries[0].result == 0 && entries[1].result == 0, "sceMatMemoryPoolBatch", "a batch did not report per-entry results");
    SceMatPoolBatchEntry bad = {};
    bad.op = 77;
    bad.pool = pool;
    done = 77;
    Require(sceMatMemoryPoolBatch(&bad, 1, &done, 0) == Einval && done == 0, "sceMatMemoryPoolBatch", "an unknown op was taken");
    Require(bad.result == Einval, "sceMatMemoryPoolBatch", "an unknown op did not report its result");
    SceMatPoolBatchEntry unknown = {};
    unknown.op = PoolOpReserve;
    unknown.pool = reinterpret_cast<void*>(0x10);
    unknown.size = 64;
    done = 77;
    Require(sceMatMemoryPoolBatch(&unknown, 1, &done, 0) == Einval && done == 0, "sceMatMemoryPoolBatch", "an unknown pool was taken");
    done = 77;
    Require(sceMatMemoryPoolBatch(entries, 0, &done, 0) == 0 && done == 0, "sceMatMemoryPoolBatch", "an empty batch failed");
    Require(sceMatMemoryPoolBatch(nullptr, 1, &done, 0) == Einval, "sceMatMemoryPoolBatch", "null entries were taken");
    Require(sceMatMemoryPoolBatch(entries, 1, nullptr, 0) == Einval, "sceMatMemoryPoolBatch", "a null done output was taken");
    Require(sceMatMemoryPoolBatch(entries, -1, &done, 0) == Einval, "sceMatMemoryPoolBatch", "a negative count was taken");
    Require(sceMatMemoryPoolBatch(entries, 1, &done, 1) == Einval, "sceMatMemoryPoolBatch", "unknown flags were taken");
    Require(sceMatMemoryPoolBatch(entries, 1025, &done, 0) == Einval, "sceMatMemoryPoolBatch", "an oversized batch was taken");
    errno = 71;
    Require(sceMatMemoryPoolBatch(reinterpret_cast<const SceMatPoolBatchEntry*>(0x10), 1, &done, 0) == Efault, "sceMatMemoryPoolBatch", "unreadable entries were taken");
    Require(errno == 71, "sceMatMemoryPoolBatch", "errno was not preserved");
    Require(sceMatMemoryPoolDecommit(pool, 1024) == 0, "sceMatMemoryPoolDecommit", "a batch-pool decommit failed");
    Require(sceMatMspaceDestroy(pool) == 0, "sceMatMspaceDestroy", "destroying the batch pool failed");
}

void CheckUnsupported() {
    std::uint64_t phys = 0xA5A5A5A5A5A5A5A5ull;
    Require(sceMatAllocPhysicalMemory(4096, &phys) == Enosys && phys == 0xA5A5A5A5A5A5A5A5ull, "sceMatAllocPhysicalMemory", "a physical allocation wrote its output");
    Require(sceMatAllocPhysicalMemory(0, &phys) == Einval, "sceMatAllocPhysicalMemory", "a zero size was taken");
    Require(sceMatAllocPhysicalMemory(4096, nullptr) == Einval, "sceMatAllocPhysicalMemory", "a null output was taken");
    Require(sceMatReleasePhysicalMemory(0x1000, 4096) == Enosys, "sceMatReleasePhysicalMemory", "a physical release did not report unsupported");
    void* addr = nullptr;
    Require(sceMatMapDirectMemory(&addr, 4096, 0x1000) == Enosys && addr == nullptr, "sceMatMapDirectMemory", "a direct map wrote its output");
    Require(sceMatMapDirectMemory(nullptr, 4096, 0x1000) == Einval, "sceMatMapDirectMemory", "a null output was taken");
    Require(sceMatUnmapMemory(reinterpret_cast<void*>(0x1000), 4096) == Enosys, "sceMatUnmapMemory", "an unmap did not report unsupported");
    Require(sceMatUnmapMemory(nullptr, 4096) == Einval, "sceMatUnmapMemory", "a null address was taken");
    Require(sceMatMprotect(reinterpret_cast<void*>(0x1000), 4096, 3) == Enosys, "sceMatMprotect", "a protect did not report unsupported");
    Require(sceMatMprotect(nullptr, 4096, 3) == Einval, "sceMatMprotect", "a null address was taken");
    Require(sceMatMtypeprotect(reinterpret_cast<void*>(0x1000), 4096, 1) == Enosys, "sceMatMtypeprotect", "a type protect did not report unsupported");
    Require(sceMatMtypeprotect(nullptr, 4096, 1) == Einval, "sceMatMtypeprotect", "a null address was taken");
    SceMatBatchMapEntry maps[1] = {};
    maps[0].addr = reinterpret_cast<void*>(0x1000);
    maps[0].size = 4096;
    Require(sceMatBatchMap(maps, 1) == Enosys, "sceMatBatchMap", "a batch map did not report unsupported");
    Require(sceMatBatchMap(nullptr, 1) == Einval, "sceMatBatchMap", "null map entries were taken");
    Require(sceMatBatchMap(maps, -1) == Einval, "sceMatBatchMap", "a negative map count was taken");
    Require(sceMatBatchMap(maps, 0) == 0, "sceMatBatchMap", "an empty batch map failed");
    errno = 71;
    Require(sceMatBatchMap(reinterpret_cast<const SceMatBatchMapEntry*>(0x10), 1) == Efault, "sceMatBatchMap", "unreadable map entries were taken");
    Require(errno == 71, "sceMatBatchMap", "errno was not preserved");
}

void CheckRanges() {
    void* base = nullptr;
    Require(sceMatReserveVirtualRange(4096, &base) == 0 && base != nullptr, "sceMatReserveVirtualRange", "a range reserve failed");
    Require(sceMatReserveVirtualRange(4096, nullptr) == Einval, "sceMatReserveVirtualRange", "a null output was taken");
    Require(sceMatFreeRange(base) == 0, "sceMatFreeRange", "freeing a range failed");
    Require(sceMatFreeRange(base) == Einval, "sceMatFreeRange", "a freed range is still known");
    Require(sceMatFreeRange(nullptr) == Einval, "sceMatFreeRange", "a null range was taken");
    Require(sceMatFreeRange(reinterpret_cast<void*>(0x10)) == Einval, "sceMatFreeRange", "an unknown range was taken");
}

void CheckRegistry() {
    std::uint32_t owner = 0;
    Require(sceMatRegisterOwner("owner", &owner) == 0 && owner == 1, "sceMatRegisterOwner", "the first owner is not id 1");
    Require(sceMatRegisterOwner(nullptr, &owner) == Einval, "sceMatRegisterOwner", "a null name was taken");
    Require(sceMatRegisterOwner("owner", nullptr) == Einval, "sceMatRegisterOwner", "a null output was taken");
    errno = 71;
    Require(sceMatRegisterOwner(reinterpret_cast<const char*>(0x10), &owner) == Efault, "sceMatRegisterOwner", "an unreadable name was taken");
    Require(errno == 71, "sceMatRegisterOwner", "errno was not preserved");
    std::uint32_t resource = 0;
    Require(sceMatRegisterResource(owner, "resource", &resource) == 0 && resource != 0, "sceMatRegisterResource", "registering a resource failed");
    Require(sceMatRegisterResource(77, "resource", &resource) == Einval, "sceMatRegisterResource", "an unknown owner was taken");
    Require(sceMatRegisterResource(0, "resource", &resource) == Einval, "sceMatRegisterResource", "owner 0 was taken");
    std::uint32_t type = 0;
    Require(sceMatRegisterResourceType("type", &type) == 0 && type != 0, "sceMatRegisterResourceType", "registering a type failed");
    std::uint32_t group = 0;
    Require(sceMatRegisterGroup("group", &group) == 0 && group != 0, "sceMatRegisterGroup", "registering a group failed");
    Require(sceMatUnregisterResource(77) == Einval, "sceMatUnregisterResource", "an unknown resource was taken");
    Require(sceMatUnregisterResource(0) == Einval, "sceMatUnregisterResource", "resource 0 was taken");
    Require(sceMatUnregisterAllResourcesForOwner(77) == Einval, "sceMatUnregisterAllResourcesForOwner", "an unknown owner was taken");
    Require(sceMatUnregisterAllResourcesForOwner(owner) == 0, "sceMatUnregisterAllResourcesForOwner", "dropping the resources failed");
    Require(sceMatUnregisterResource(resource) == Einval, "sceMatUnregisterResource", "a dropped resource is still known");
    Require(sceMatRegisterResource(owner, "again", &resource) == 0, "sceMatRegisterResource", "registering again failed");
    Require(sceMatUnregisterOwnerAndResources(77) == Einval, "sceMatUnregisterOwnerAndResources", "an unknown owner was taken");
    Require(sceMatUnregisterOwnerAndResources(owner) == 0, "sceMatUnregisterOwnerAndResources", "dropping the owner failed");
    Require(sceMatUnregisterResource(resource) == Einval, "sceMatUnregisterResource", "a resource of a dropped owner is still known");
    std::uint32_t agcOwner = 0;
    Require(sceMatAgcRegisterOwner("agc-owner", &agcOwner) == 0 && agcOwner != 0, "sceMatAgcRegisterOwner", "registering an AGC owner failed");
    std::uint32_t agcResource = 0;
    Require(sceMatAgcRegisterResource(agcOwner, "agc-resource", &agcResource) == 0 && agcResource != 0, "sceMatAgcRegisterResource", "registering an AGC resource failed");
    Require(sceMatAgcRegisterResource(77, "agc-resource", &agcResource) == Einval, "sceMatAgcRegisterResource", "an unknown AGC owner was taken");
    Require(sceMatAgcUnregisterResource(77) == Einval, "sceMatAgcUnregisterResource", "an unknown AGC resource was taken");
    Require(sceMatAgcUnregisterAllResourcesForOwner(77) == Einval, "sceMatAgcUnregisterAllResourcesForOwner", "an unknown AGC owner was taken");
    Require(sceMatAgcUnregisterAllResourcesForOwner(agcOwner) == 0, "sceMatAgcUnregisterAllResourcesForOwner", "dropping the AGC resources failed");
    Require(sceMatAgcUnregisterResource(agcResource) == Einval, "sceMatAgcUnregisterResource", "a dropped AGC resource is still known");
    Require(sceMatAgcRegisterResource(agcOwner, "back", &agcResource) == 0, "sceMatAgcRegisterResource", "registering an AGC resource again failed");
    Require(sceMatAgcUnregisterOwnerAndResources(77) == Einval, "sceMatAgcUnregisterOwnerAndResources", "an unknown AGC owner was taken");
    Require(sceMatAgcUnregisterOwnerAndResources(agcOwner) == 0, "sceMatAgcUnregisterOwnerAndResources", "dropping the AGC owner failed");
    Require(sceMatAgcUnregisterResource(agcResource) == Einval, "sceMatAgcUnregisterResource", "a resource of a dropped AGC owner is still known");
}

void CheckTracking() {
    Require(sceMatPopMarker() == Einval, "sceMatPopMarker", "a pop on an empty stack was taken");
    Require(sceMatPushMarker("frame") == 0, "sceMatPushMarker", "a push failed");
    Require(sceMatPushMarker(nullptr) == Einval, "sceMatPushMarker", "a null marker was taken");
    Require(sceMatPushMarkerStatic("static") == 0, "sceMatPushMarkerStatic", "a static push failed");
    Require(sceMatPopMarker() == 0, "sceMatPopMarker", "a pop failed");
    Require(sceMatPopMarker() == 0, "sceMatPopMarker", "a second pop failed");
    for (int i = 0; i < 256; ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "mark-%d", i);
        Require(sceMatPushMarker(name) == 0, "sceMatPushMarker", "filling the marker stack failed");
    }
    Require(sceMatPushMarker("overflow") == Enomem, "sceMatPushMarker", "a push past the marker stack was taken");
    Require(sceMatNewFrame() == 0, "sceMatNewFrame", "a new frame failed");
    Require(sceMatPopMarker() == Einval, "sceMatPopMarker", "a new frame did not clear the markers");
    Require(sceMatWriteBookmark("bookmark") == 0, "sceMatWriteBookmark", "a bookmark failed");
    Require(sceMatWriteBookmark(nullptr) == Einval, "sceMatWriteBookmark", "a null bookmark was taken");
    void* block = sceMatAlloc(nullptr, 32);
    Require(block != nullptr, "sceMatAlloc", "an allocation for tagging failed");
    Require(sceMatTagVirtualMemory(block, 32, "range") == 0, "sceMatTagVirtualMemory", "tagging a range failed");
    Require(sceMatTagVirtualMemory(nullptr, 32, "range") == Einval, "sceMatTagVirtualMemory", "a null range was taken");
    Require(sceMatTagVirtualMemory(block, 0, "range") == Einval, "sceMatTagVirtualMemory", "a zero range was taken");
    Require(sceMatTagVirtualMemory(block, 32, nullptr) == Einval, "sceMatTagVirtualMemory", "a null range tag was taken");
    sceMatFree(nullptr, block);
    Require(sceMatSetThreadInfo("worker") == 0, "sceMatSetThreadInfo", "setting the thread info failed");
    Require(sceMatSetThreadInfo(nullptr) == Einval, "sceMatSetThreadInfo", "a null thread name was taken");
    Require(sceMatSetUserCallstackCapture(1) == 0, "sceMatSetUserCallstackCapture", "enabling the capture failed");
    Require(sceMatSetUserCallstackCapture(0) == 0, "sceMatSetUserCallstackCapture", "disabling the capture failed");
    Require(sceMatSetPrtAperture(0x1000, 0x2000) == 0, "sceMatSetPrtAperture", "setting the aperture failed");
    Require(sceMatSetPrtAperture(0, 0) == 0, "sceMatSetPrtAperture", "clearing the aperture failed");
    Require(sceMatUpdateModuleList() == 0, "sceMatUpdateModuleList", "updating the module list failed");
    Require(sceMatResizeCommsBuffer(1u << 20) == 0, "sceMatResizeCommsBuffer", "resizing the comms buffer failed");
}

}

int main() {
    CheckPreInit();
    Require(sceMatInitialize() == 0, "sceMatInitialize", "initialization failed");
    Require(sceMatInitialize() == 0, "sceMatInitialize", "initializing again failed");
    CheckHeap();
    CheckMspace();
    CheckPoolMemory();
    CheckBatch();
    CheckUnsupported();
    CheckRanges();
    CheckRegistry();
    CheckTracking();
    Require(sceMatUninitialize() == 0, "sceMatUninitialize", "uninitialization failed");
    Require(sceMatUninitialize() == Einval, "sceMatUninitialize", "uninitializing again did not return EINVAL");
    Require(sceMatAlloc(nullptr, 16) == nullptr, "sceMatAlloc", "an allocation after uninitialization did not return null");
    Require(sceMatInitialize() == 0, "sceMatInitialize", "initializing after uninitialization failed");
    Require(sceMatUninitialize() == 0, "sceMatUninitialize", "the final uninitialization failed");
    if (failures != 0) return 1;
    std::puts("Mat tests passed");
    return 0;
}
