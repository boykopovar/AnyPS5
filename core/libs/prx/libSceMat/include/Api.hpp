#pragma once

#include <cstddef>
#include <cstdint>
#include "SceTypes.hpp"

struct SceMatPoolBatchEntry {
    std::uint32_t op;
    std::uint32_t flags;
    void* pool;
    std::size_t size;
    std::int32_t result;
};

struct SceMatBatchMapEntry {
    void* addr;
    std::size_t size;
    std::uint64_t physAddr;
    std::int32_t prot;
};

extern "C" {

std::int32_t APS5_VABI sceMatMemoryPoolReserve(void* pool, std::size_t size);
std::int32_t APS5_VABI sceMatUninitialize(void);
std::int32_t APS5_VABI sceMatTagVirtualMemory(void* addr, std::size_t size, const char* tag);
void* APS5_VABI sceMatMspaceCreate(std::size_t capacity);
std::int32_t APS5_VABI sceMatUnregisterResource(std::uint32_t resource);
std::int32_t APS5_VABI sceMatMprotect(void* addr, std::size_t size, std::int32_t prot);
std::int32_t APS5_VABI sceMatMapDirectMemory(void** addrOut, std::size_t size, std::uint64_t physAddr);
std::int32_t APS5_VABI sceMatInitialize(void);
std::int32_t APS5_VABI sceMatNewFrame(void);
std::int32_t APS5_VABI sceMatRegisterResourceType(const char* name, std::uint32_t* typeOut);
void APS5_VABI sceMatFree(void* mspace, void* ptr);
std::int32_t APS5_VABI sceMatSetUserCallstackCapture(std::int32_t enable);
std::int32_t APS5_VABI sceMatMemoryPoolMove(void* dstPool, void* srcPool);
std::int32_t APS5_VABI sceMatRegisterGroup(const char* name, std::uint32_t* groupOut);
std::int32_t APS5_VABI sceMatMemoryPoolExpand(void* pool, std::size_t extra);
std::int32_t APS5_VABI sceMatMemoryPoolBatch(const SceMatPoolBatchEntry* entries, std::int32_t count, std::int32_t* done, std::int32_t flags);
void* APS5_VABI sceMatAllocPoolMemory(void* pool, std::size_t size);
std::int32_t APS5_VABI sceMatAgcUnregisterOwnerAndResources(std::uint32_t owner);
std::int32_t APS5_VABI sceMatReleasePhysicalMemory(std::uint64_t physAddr, std::size_t size);
std::int32_t APS5_VABI sceMatMemoryPoolDecommit(void* pool, std::size_t size);
std::int32_t APS5_VABI sceMatSetPrtAperture(std::uint64_t base, std::uint64_t size);
void APS5_VABI sceMatFreePoolMemory(void* pool, void* ptr);
std::int32_t APS5_VABI sceMatUnmapMemory(void* addr, std::size_t size);
std::int32_t APS5_VABI sceMatMspaceDestroy(void* mspace);
void* APS5_VABI sceMatAlloc(void* mspace, std::size_t size);
void* APS5_VABI sceMatReallocBegin(void* mspace, void* ptr, std::size_t size);
std::int32_t APS5_VABI sceMatReallocEnd(void* mspace, void* ptr);
std::int32_t APS5_VABI sceMatAgcRegisterResource(std::uint32_t owner, const char* name, std::uint32_t* resourceOut);
std::int32_t APS5_VABI sceMatWriteBookmark(const char* name);
std::int32_t APS5_VABI sceMatBatchMap(const SceMatBatchMapEntry* entries, std::int32_t count);
std::int32_t APS5_VABI sceMatTagPool(void* pool, const char* tag);
std::int32_t APS5_VABI sceMatAgcRegisterOwner(const char* name, std::uint32_t* ownerOut);
std::int32_t APS5_VABI sceMatUnregisterAllResourcesForOwner(std::uint32_t owner);
std::int32_t APS5_VABI sceMatMtypeprotect(void* addr, std::size_t size, std::int32_t type);
std::int32_t APS5_VABI sceMatSetThreadInfo(const char* name);
std::int32_t APS5_VABI sceMatPushMarker(const char* name);
std::int32_t APS5_VABI sceMatUnregisterOwnerAndResources(std::uint32_t owner);
std::int32_t APS5_VABI sceMatAgcUnregisterResource(std::uint32_t resource);
std::int32_t APS5_VABI sceMatRegisterOwner(const char* name, std::uint32_t* ownerOut);
std::int32_t APS5_VABI sceMatAgcUnregisterAllResourcesForOwner(std::uint32_t owner);
std::int32_t APS5_VABI sceMatPopMarker(void);
std::int32_t APS5_VABI sceMatPushMarkerStatic(const char* name);
std::int32_t APS5_VABI sceMatUpdateModuleList(void);
std::int32_t APS5_VABI sceMatResizeCommsBuffer(std::size_t bytes);
void* APS5_VABI sceMatReallocPoolMemory(void* pool, void* ptr, std::size_t size);
std::int32_t APS5_VABI sceMatMemoryPoolCommit(void* pool, std::size_t size);
std::int32_t APS5_VABI sceMatRegisterResource(std::uint32_t owner, const char* name, std::uint32_t* resourceOut);
std::int32_t APS5_VABI sceMatAllocPhysicalMemory(std::size_t size, std::uint64_t* physAddrOut);
std::int32_t APS5_VABI sceMatReserveVirtualRange(std::size_t size, void** addrOut);
std::int32_t APS5_VABI sceMatTagAllocation(void* ptr, const char* tag);
std::int32_t APS5_VABI sceMatFreeRange(void* addr);
void* APS5_VABI sceMatCalloc(void* mspace, std::size_t count, std::size_t size);

}
