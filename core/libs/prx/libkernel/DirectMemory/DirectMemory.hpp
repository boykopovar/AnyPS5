#ifndef CORE_LIBS_PRX_LIBKERNEL_DIRECTMEMORY_DIRECTMEMORY_HPP
#define CORE_LIBS_PRX_LIBKERNEL_DIRECTMEMORY_DIRECTMEMORY_HPP

#include "prx/libkernel/include/DirectMemoryAlias.hpp"
#include <cstdint>
#include <cstddef>
#include <map>
#include <mutex>
#include <vector>

#include "prx/libkernel/KernelErrors.hpp"

static constexpr size_t DIRECT_MEMORY_SIZE = 13824ULL * 1024 * 1024;
static constexpr size_t DIRECT_MEMORY_OVERFLOW_SIZE = 2048ULL * 1024 * 1024;
static constexpr size_t GAME_MEMORY_SIZE = 12736ULL * 1024 * 1024;
static constexpr size_t PS5_PAGE_SIZE = 0x4000;

#ifdef _WIN32
using HostSharedMemory = void*;
#else
using HostSharedMemory = int;
#endif

struct VirtualQueryInfo;

size_t DirectMemorySize();
int DirectMemoryAlloc(int64_t searchStart, int64_t searchEnd, size_t len, size_t alignment, int memoryType, int64_t* physOut);
void DirectMemoryFree(int64_t start, size_t len);
int64_t DirectMemorySearchEnd(int64_t searchStart, int64_t searchEnd);
bool DirectMemoryAllocationValid(int64_t searchStart, int64_t searchEnd, size_t len, size_t alignment, const int64_t* out);
bool DirectMemoryCheckedFree(int64_t start, size_t len);
enum class DirectMemoryReleaseClaim { Claimed, Refused, Busy };
DirectMemoryReleaseClaim DirectMemoryTryClaimRelease(int64_t start, size_t len, bool requireAllocated);
DirectMemoryReleaseClaim DirectMemoryAwaitReleaseClaim(int64_t start, size_t len, bool requireAllocated);
size_t DirectMemoryReleaseWaitersForTest();
bool DirectMemoryClaimRelease(int64_t start, size_t len, bool requireAllocated);
void DirectMemoryFinishRelease(int64_t start, size_t len);
void DirectMemoryAbandonRelease(int64_t start, size_t len) noexcept;
void DirectMemoryWakeReleaseClaims();
void CreateDirectMemoryBacking(int64_t start, size_t len);
bool QueryDirectMapping(std::uintptr_t address, std::uintptr_t* start, std::uintptr_t* end, std::uint64_t* offset, int* memoryType, std::uintptr_t mapStart = 0, std::uintptr_t mapEnd = 0);
bool QueryNextDirectMapping(std::uintptr_t address, std::uintptr_t limit, std::uintptr_t* start, std::uintptr_t* end, std::uint64_t* offset);
extern "C" bool KernelDirectReadWriteView_nid_no_patch(std::uintptr_t address, std::uintptr_t* end, std::uint64_t* offset);
bool QuerySharedMapping(std::uintptr_t start, std::uintptr_t end);
bool DirectMemoryAliased(std::uintptr_t address, std::size_t bytes);
std::size_t DirectMemoryAliases(std::uintptr_t address, std::size_t bytes, DirectMemoryAlias* aliases, std::size_t capacity);
bool DirectMemoryUse(const std::uintptr_t* bounds, std::size_t count, std::uint64_t* direct, std::uint64_t* mapped);
bool DirectMemoryTypeTotals(int* types, std::uint64_t* bytes, std::size_t capacity, std::size_t* count);
void ForgetDirectMemory(int64_t start, size_t len);
bool LimitDirectMemoryProtection(int64_t start, size_t len, int prot);
bool DirectMemoryProtectionAllowed(int64_t start, size_t len, int prot);

void UnmapDirectMemoryRange(int64_t start, size_t len);
bool DirectMemoryReleaseClaimed(std::uint64_t first, std::uint64_t last, std::uint64_t* claimEnd);
bool DirectMemoryTryAddReleaseClaim(std::uint64_t first, std::uint64_t last);
bool DirectMemoryMapHeld(std::uint64_t first, std::uint64_t last);
void DirectMemoryRemoveReleaseClaim(std::uint64_t first);
bool DirectMemoryFind(int64_t offset, bool findNext, int64_t* start, int64_t* end, int* memoryType);
bool DirectMemoryFindTypeRun(uint64_t offset, uint64_t low, uint64_t high, int64_t* start, int64_t* end, int* memoryType);
void DirectMemoryRetype(int64_t start, size_t len, int memoryType);
struct DirectMemoryBlock {
    uint64_t end;
    int type;
};
using DirectMemoryBlocks = std::map<uint64_t, DirectMemoryBlock>;
DirectMemoryBlocks DirectMemoryRetypeSpares();
void DirectMemoryRetypeWithSpares(int64_t start, size_t len, int memoryType, DirectMemoryBlocks& spares);
std::unique_lock<std::mutex> DirectMemoryPoolLock();
void DirectMemoryRetypeLocked(const std::unique_lock<std::mutex>& pool, int64_t start, size_t len, int memoryType);
void DirectMemoryPauseBeforeRetypeForTest(void (*pause)());
int DirectMemoryLargestFree(int64_t searchStart, int64_t searchEnd, size_t alignment, int64_t* startOut, size_t* sizeOut);
size_t DirectMemoryFreeRun(uint64_t offset, uint64_t limit);
void RequireFixedTarget(void* addr, size_t len, int flags, size_t alignment, int prot);
bool FixedReserveValid(const void* addr, size_t len, size_t alignment);
void RequireProtectTarget(const void* addr, size_t len, int prot);
constexpr int KeepMemoryType = -1;
int DoMapDirect(void** addr, size_t len, int prot, int flags, int64_t physStart, size_t alignment, int memoryType = KeepMemoryType, bool limited = true);
int DoMapAnon(void** addr, size_t len, int prot, int flags, size_t alignment = PS5_PAGE_SIZE, bool exclusive = false, bool allowStackReplacement = false);
int DoMapFlexibleAnon(void** addr, size_t len, int prot, int flags);
int DoMapZero(void** addr, size_t len, int prot, int flags);
int DoMapFileBacked_nid_no_patch(void** addr, size_t len, int prot, int flags, int descriptor, std::uint64_t offset, size_t alignment);
void ReleaseFlexibleMappingRange(std::uintptr_t address, size_t len);
void DropRangeNames(std::uintptr_t address, size_t len);
void NameRangeAfterCaller(std::uintptr_t address, size_t len, const void* returnAddress);
int DoMapShared(void** addr, size_t len, int prot, HostSharedMemory object);
enum class PoolCommitment { None, Commit, Decommit };
int DoMprotect(const void* addr, size_t len, int prot, bool requireMappedStart = true, PoolCommitment commitment = PoolCommitment::None);
int DoMtypeprotect(const void* addr, size_t len, int type, int prot, bool requireMappedStart = true, PoolCommitment commitment = PoolCommitment::None, bool refuseFlexible = false);
int DoMunmap(void* addr, size_t len);
int DoReserveVirtual(void** addr, size_t len, int flags, size_t alignment, bool* refinedReservation = nullptr);
bool GuestPoolCommit(std::uintptr_t addr);
std::size_t PoolCommittedBytes();
bool GuestProtection(uintptr_t addr, int* prot);
bool GuestReservation(std::uintptr_t addr, std::uintptr_t* start, std::uintptr_t* end);
bool QueryGuestRange(std::uintptr_t address, VirtualQueryInfo& info);
bool GuestRangeMapped(std::uintptr_t start, std::uintptr_t end);
bool GuestMapRange(std::uintptr_t addr, std::uintptr_t* start, std::uintptr_t* end, int* prot);
void ForgetJitSharedMemory(int descriptor);
void DuplicateJitSharedMemory(int from, int to);
bool IsJitSharedMemory(int descriptor);
void GuestPageTableUsage(std::uint64_t granularity, std::uint64_t* cpu_entries, std::uint64_t* gpu_entries);
#ifdef _WIN32
void MarkFileMappingPastEnd(void* addr, size_t len);
bool FileMappingPastEnd(std::uintptr_t address);
#endif

#endif
