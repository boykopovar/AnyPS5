#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include <algorithm>
#include <bit>
#include <cerrno>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/AppArchive.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libkernel/Apr/include/AprCommandBuffer.hpp"
#include "prx/libkernel/DirectMemory/DirectMemory.hpp"
#include "prx/libkernel/AppMetadata/include/ParamJsonParser.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <fstream>
#include <sstream>
#include <sys/mman.h>
#include <sys/resource.h>
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif
#endif
#include <algorithm>
#include <cassert>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <system_error>
#include <iterator>
#include <map>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <utility>
#include <vector>

extern "C" std::uint64_t GuestImageSegmentBytes_nid_no_patch();

namespace {

void TraceTruncatedQuery(const char* function, std::atomic<std::uint64_t>& truncations, std::uint64_t requested, std::size_t full) {
    static const bool trace = std::getenv("APS5_TRACE_MEMORY") != nullptr;
    if (!trace || requested >= full) return;
    const auto truncation = ++truncations;
    if (!std::has_single_bit(truncation)) return;
    std::fprintf(stderr, "[memory] %s: info_size 0x%llx is below the 0x%zx-byte result; copied the first 0x%llx bytes (truncation %llu)\n", function, static_cast<unsigned long long>(requested), full, static_cast<unsigned long long>(requested), static_cast<unsigned long long>(truncation));
}

std::optional<std::uint64_t> FlexibleMemorySetting() {
    const auto path = ResolveArchivedPath_nid_no_patch("/app0/sce_sys/param.json");
    if (std::filesystem::exists(path)) return parseParamJson(path).flexibleMemorySizeBytes;
    if (!AppArchiveOnly_nid_no_patch(path)) return std::nullopt;
    AppArchiveNode node{};
    if (!AppArchiveLookup_nid_no_patch(path, &node) || node.Directory) throw std::runtime_error("failed to open param.json");
    std::string text(node.Size, '\0');
    if (AppArchiveRead_nid_no_patch(node.Handle, 0, text.data(), node.Size) != node.Size)
        throw std::runtime_error("failed to read param.json from app0.zar");
    return parseParamJsonText(text).flexibleMemorySizeBytes;
}

size_t _configuredFlexibleSize() {
    static const size_t size = [] {
        constexpr std::uint64_t defaultSize = 448ULL * 1024 * 1024;
        const auto bytes = FlexibleMemorySetting().value_or(defaultSize);
        if (bytes > std::numeric_limits<size_t>::max())
            throw std::runtime_error("param.json kernel.flexibleMemorySize exceeds host size range");
        std::fprintf(stderr, "[memory] configured flexible memory: 0x%llx bytes (%llu MiB)\n", static_cast<unsigned long long>(bytes), static_cast<unsigned long long>(bytes >> 20));
        return static_cast<size_t>(bytes);
    }();
    return size;
}

bool UndefinedProtection(int prot) {
    return (prot & ~0x3F7) != 0;
}

bool RefusedFlexibleFlag(int flags) {
    switch (flags) {
        case 0x1:
        case 0x2:
        case 0x4:
        case 0x8:
        case 0x20:
        case 0x40:
        case 0x100:
        case 0x200:
        case 0x400:
        case 0x800:
        case 0x1000:
        case 0x2000:
        case 0x4000:
        case 0x10000:
        case 0x20000:
        case 0x40000:
        case 0x80000:
        case 0x100000:
            return true;
        default:
            return false;
    }
}

constexpr int PRT_APERTURE_COUNT = 3;

struct PrtAperture {
    void* address;
    size_t length;
};

struct NamedRange {
 uintptr_t end;
 std::string name;
};

struct RangeNameState {
 std::mutex lock;
 std::map<uintptr_t, NamedRange> names;
};

using RangeNameEntry = std::map<uintptr_t, NamedRange>::node_type;

RangeNameState& RangeNames() {
 static auto* state = new RangeNameState;
 return *state;
}

void EraseRangeNames(uintptr_t start, uintptr_t end) {
 auto& names = RangeNames().names;
 auto it = names.lower_bound(start);
 if (it != names.begin() && std::prev(it)->second.end > start) --it;
 while (it != names.end() && it->first < end) {
  if (it->second.end > end) names.emplace(end, NamedRange{it->second.end, it->second.name});
  if (it->first < start) {
   it->second.end = start;
   ++it;
  } else {
   it = names.erase(it);
  }
 }
}

constexpr char ClearedRangeName[] = "anon";
constexpr uintptr_t RangeNameLowest = 0x4000;
constexpr uint64_t RangeNameEnd = 1ULL << 47;

bool RangeNameBoundsValid(uintptr_t start, uint64_t len) {
 return start >= RangeNameLowest && start < RangeNameEnd && len <= RangeNameEnd - start;
}

int CopyRangeName(const char* name, std::size_t maximum, std::string& copy) {
 const int savedErrno = errno;
 const int error = CopyGuestString_nid_no_patch(name, maximum, copy);
 errno = savedErrno;
 return error;
}

int NameVirtualRange(const void* addr, uint64_t len, std::string name) {
 const auto start = reinterpret_cast<uintptr_t>(addr);
 if (!addr || len == 0 || len > UINTPTR_MAX - start) return SCE_KERNEL_ERROR_EINVAL;
 GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(addr, len);
 std::lock_guard lock(RangeNames().lock);
 EraseRangeNames(start, start + len);
 RangeNames().names.emplace(start, NamedRange{start + len, std::move(name)});
 return 0;
}

RangeNameEntry CallerRangeName(const void* returnAddress) {
 char name[32];
 std::snprintf(name, sizeof(name), "anon:%012llx", static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(returnAddress)));
 std::map<uintptr_t, NamedRange> entry;
 entry.emplace(0, NamedRange{0, name});
 return entry.extract(entry.begin());
}

void NameUnnamedRange(const void* addr, uint64_t len, RangeNameEntry entry) {
 const auto start = reinterpret_cast<uintptr_t>(addr);
 entry.key() = start;
 entry.mapped().end = start + len;
 std::lock_guard lock(RangeNames().lock);
 EraseRangeNames(start, start + len);
 RangeNames().names.insert(std::move(entry));
}

static int ReadMapSlot(void** addr, void*& hint) {
 if (!addr) return 0;
 const int savedErrno = errno;
 const bool usable = GuestCopyIn_nid_no_patch(&hint, addr, sizeof(hint)) && GuestWritable_nid_no_patch(addr, sizeof(hint));
 errno = savedErrno;
 return usable ? 0 : SCE_KERNEL_ERROR_EFAULT;
}

static int WriteMapSlot(void** addr, void* mapped) {
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(addr, &mapped, sizeof(mapped));
 errno = savedErrno;
 return copied ? 0 : SCE_KERNEL_ERROR_EFAULT;
}

void ApplyRangeName(uintptr_t address, VirtualQueryInfo* info) {
 std::lock_guard lock(RangeNames().lock);
 auto next = RangeNames().names.upper_bound(address);
 if (next != RangeNames().names.begin()) {
  const auto containing = std::prev(next);
  if (address < containing->second.end) {
   info->start = std::max<uintptr_t>(info->start, containing->first);
   info->end = std::min<uintptr_t>(info->end, containing->second.end);
   std::strncpy(info->name, containing->second.name.c_str(), sizeof(info->name) - 1);
   return;
  }
  info->start = std::max<uintptr_t>(info->start, containing->second.end);
 }
 if (next != RangeNames().names.end()) info->end = std::min<uintptr_t>(info->end, next->first);
}

void ReleaseClaimedDirectMemory(int64_t start, size_t len) {
 try {
  UnmapDirectMemoryRange(start, len);
 } catch (...) {
  DirectMemoryAbandonRelease(start, len);
  throw;
 }
 DirectMemoryFinishRelease(start, len);
}

std::mutex g_prtLock;
PrtAperture g_prtApertures[PRT_APERTURE_COUNT] = {};

std::mutex g_flexibleLock;
std::map<uintptr_t, size_t> g_flexibleRanges;

size_t _flexibleUsedLocked() {
    size_t used = 0;
    for (const auto& [start, len] : g_flexibleRanges) used += len;
    return used;
}

void _releaseFlexibleLocked(uintptr_t start, size_t len) {
    const uintptr_t end = start + len;
    auto it = g_flexibleRanges.upper_bound(start);
    if (it != g_flexibleRanges.begin()) --it;
    while (it != g_flexibleRanges.end() && it->first < end) {
        const uintptr_t rangeStart = it->first;
        const uintptr_t rangeEnd = rangeStart + it->second;
        if (rangeEnd <= start) { ++it; continue; }
        it = g_flexibleRanges.erase(it);
        if (rangeStart < start) g_flexibleRanges[rangeStart] = start - rangeStart;
        if (rangeEnd > end) g_flexibleRanges[end] = rangeEnd - end;
    }
}

int _mapFlexible(void** addr, size_t len, int prot, int flags) {
    const size_t configured = _configuredFlexibleSize();
    const size_t images = GuestImageSegmentBytes_nid_no_patch();
    std::lock_guard lock(g_flexibleLock);
    size_t replaced = 0;
    constexpr int MapFixed = 0x10;
    constexpr int MapNoOverwrite = 0x80;
    if (addr != nullptr && len != 0 && (len & (PS5_PAGE_SIZE - 1)) == 0) RequireFixedTarget(*addr, len, flags, PS5_PAGE_SIZE, prot);
    if (addr != nullptr && *addr != nullptr && (flags & (MapFixed | MapNoOverwrite)) == MapFixed) {
        const auto start = reinterpret_cast<uintptr_t>(*addr);
        if (len <= std::numeric_limits<uintptr_t>::max() - start) {
            const auto end = start + len;
            for (const auto& [rangeStart, rangeLength] : g_flexibleRanges) {
                const auto rangeEnd = rangeStart + rangeLength;
                if (rangeStart < end && rangeEnd > start) replaced += std::min(end, rangeEnd) - std::max(start, rangeStart);
            }
        }
    }
    const size_t used = images + _flexibleUsedLocked() - replaced;
    if (len > configured - std::min(configured, used)) {
        std::fprintf(stderr, "[memory] flexible memory exhausted: request 0x%zx with 0x%zx of 0x%zx in use\n", len, used, configured);
        return SCE_KERNEL_ERROR_ENOMEM;
    }
    const int result = DoMapFlexibleAnon(addr, len, prot, flags);
    if (result == 0) {
        const auto start = reinterpret_cast<uintptr_t>(*addr);
        _releaseFlexibleLocked(start, len);
        g_flexibleRanges[start] = len;
    }
    return result;
}

void _releaseFlexible(uintptr_t start, size_t len) {
    std::lock_guard lock(g_flexibleLock);
    _releaseFlexibleLocked(start, len);
}

std::mutex g_lockedRangesLock;
std::map<uintptr_t, size_t> g_lockedRanges;

void RecordLockedRangeLocked(uintptr_t start, uintptr_t end) {
    auto it = g_lockedRanges.begin();
    while (it != g_lockedRanges.end()) {
        if (it->first <= end && it->first + it->second >= start) {
            start = std::min(start, it->first);
            end = std::max(end, it->first + it->second);
            it = g_lockedRanges.erase(it);
        } else {
            ++it;
        }
    }
    g_lockedRanges[start] = end - start;
}

void RecordLockedRange(uintptr_t start, uintptr_t end) {
    std::lock_guard lock(g_lockedRangesLock);
    RecordLockedRangeLocked(start, end);
}

void ForgetLockedRangeLocked(uintptr_t start, uintptr_t end) {
    auto it = g_lockedRanges.upper_bound(start);
    if (it != g_lockedRanges.begin()) --it;
    while (it != g_lockedRanges.end() && it->first < end) {
        const uintptr_t rangeStart = it->first;
        const uintptr_t rangeEnd = rangeStart + it->second;
        if (rangeEnd <= start) { ++it; continue; }
        it = g_lockedRanges.erase(it);
        if (rangeStart < start) g_lockedRanges[rangeStart] = start - rangeStart;
        if (rangeEnd > end) g_lockedRanges[end] = rangeEnd - end;
    }
}

void ForgetLockedRange(uintptr_t start, uintptr_t end) {
    std::lock_guard lock(g_lockedRangesLock);
    ForgetLockedRangeLocked(start, end);
}

}

void ReleaseFlexibleMappingRange(std::uintptr_t address, size_t len) {
    _releaseFlexible(address, len);
}

void DropRangeNames(std::uintptr_t address, size_t len) {
 std::lock_guard lock(RangeNames().lock);
 EraseRangeNames(address, address + len);
}

void NameRangeAfterCaller(std::uintptr_t address, size_t len, const void* returnAddress) {
 NameUnnamedRange(reinterpret_cast<const void*>(address), len, CallerRangeName(returnAddress));
}

static size_t DirectMemoryLimit() {
    static const size_t size = [] {
        if (std::getenv("APS5_DIRECT_MEMORY_FROM_FLEXIBLE") == nullptr) return DIRECT_MEMORY_SIZE;
        const size_t flexible = _configuredFlexibleSize();
        if (flexible >= GAME_MEMORY_SIZE) throw std::runtime_error("param.json kernel.flexibleMemorySize leaves no direct memory");
        return GAME_MEMORY_SIZE - flexible;
    }();
    return size;
}

static bool DirectMemoryOverflowEnabled() {
    static const bool enabled = std::getenv("APS5_DIRECT_MEMORY_OVERFLOW") != nullptr;
    return enabled;
}

static std::atomic<bool> directMemoryOverflowArmed{false};

size_t DirectMemorySize() {
    static const size_t size = [] {
        if (!DirectMemoryOverflowEnabled()) return DirectMemoryLimit();
        if (DirectMemoryLimit() <= DIRECT_MEMORY_OVERFLOW_SIZE) throw std::runtime_error("APS5_DIRECT_MEMORY_OVERFLOW leaves no direct memory");
        return DirectMemoryLimit() - DIRECT_MEMORY_OVERFLOW_SIZE;
    }();
    return size;
}

int64_t DirectMemorySearchEnd(int64_t searchStart, int64_t searchEnd) {
    if (searchEnd == 0 && searchStart > 0 && searchStart < static_cast<int64_t>(DirectMemorySize())) return static_cast<int64_t>(DirectMemorySize());
    return searchEnd;
}

bool DirectMemoryAllocationValid(int64_t searchStart, int64_t searchEnd, size_t len, size_t alignment, const int64_t* out) {
    return searchStart >= 0 && DirectMemorySearchEnd(searchStart, searchEnd) > searchStart && len != 0 && (len & (PS5_PAGE_SIZE - 1)) == 0 && out != nullptr && (alignment & (PS5_PAGE_SIZE - 1)) == 0;
}

static int FailWithErrno(int result) {
    *__error_nid_postfix() = result & 0xffff;
    return result;
}

static int NameMappedRange(const void* addr, uint64_t len, const char* name) {
 constexpr std::size_t NameLimit = 32;
 if (!name) return FailWithErrno(SCE_KERNEL_ERROR_EFAULT);
 std::string copy;
 if (const int error = CopyRangeName(name, NameLimit, copy)) return FailWithErrno(SceKernelError(error));
 return NameVirtualRange(addr, len, copy.empty() ? ClearedRangeName : std::move(copy));
}

extern "C" {

int APS5_VABI sceKernelAllocateDirectMemory(int64_t search_start, int64_t search_end, size_t len, size_t alignment, int memory_type, int64_t* phys_addr_out) {
 if (!DirectMemoryAllocationValid(search_start, search_end, len, alignment, phys_addr_out)) return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
 search_end = DirectMemorySearchEnd(search_start, search_end);
 int64_t physical = 0;
 int result = DirectMemoryAlloc(search_start, std::min<int64_t>(search_end, static_cast<int64_t>(DirectMemorySize())), len, alignment, memory_type, &physical);
 if (result != 0 && directMemoryOverflowArmed.load() && len <= (256ULL << 20) && search_end >= static_cast<int64_t>(DirectMemorySize())) {
  const auto limit = static_cast<int64_t>(DirectMemoryLimit());
  result = DirectMemoryAlloc(search_start, search_end == static_cast<int64_t>(DirectMemorySize()) ? limit : std::min(search_end, limit), len, alignment, memory_type, &physical);
 }
 if (result != 0) return result == SCE_KERNEL_ERROR_EAGAIN ? FailWithErrno(result) : result;
 if (GuestCopyOut_nid_no_patch(phys_addr_out, &physical, sizeof(physical))) return 0;
 DirectMemoryFree(physical, len);
 return SCE_KERNEL_ERROR_EFAULT;
}

int APS5_VABI sceKernelAllocateMainDirectMemory(size_t len, size_t alignment, int memory_type, int64_t* phys_addr_out) {
 return sceKernelAllocateDirectMemory(0, static_cast<int64_t>(DirectMemorySize()), len, alignment, memory_type, phys_addr_out);
}

int APS5_VABI sceKernelAllocateDirectMemoryForApp(int64_t search_start, int64_t search_end, size_t len, size_t alignment, int memory_type, int64_t* phys_addr_out) {
 return sceKernelAllocateDirectMemory(search_start, search_end, len, alignment, memory_type, phys_addr_out);
}

int APS5_VABI sceKernelAvailableDirectMemorySize(int64_t search_start, int64_t search_end, size_t alignment, int64_t* phys_addr_out, size_t* size_out) {
 int64_t start = 0;
 size_t size = 0;
 const int result = DirectMemoryLargestFree(search_start, std::min<int64_t>(search_end, static_cast<int64_t>(DirectMemorySize())), alignment, &start, &size);
 if (result != 0) return result == SCE_KERNEL_ERROR_ENOMEM ? FailWithErrno(result) : result;
 if (phys_addr_out && !GuestCopyOut_nid_no_patch(phys_addr_out, &start, sizeof(start))) return SCE_KERNEL_ERROR_EFAULT;
 if (size_out && !GuestCopyOut_nid_no_patch(size_out, &size, sizeof(size))) return SCE_KERNEL_ERROR_EFAULT;
 return 0;
}

int APS5_VABI sceKernelDirectMemoryQuery(int64_t offset, int flags, void* info, size_t info_size) {
 constexpr unsigned FindNextFlag = 0x1u;
 constexpr unsigned IgnoredFlags = 0x0ffffffeu;
 constexpr unsigned InvalidFlag = 0x10000000u;
 constexpr unsigned ShortRecordFlag = 0x20000000u;
 constexpr unsigned RefusedFlag = 0x40000000u;
 constexpr unsigned OtherRecordFlag = 0x80000000u;
 const auto bits = static_cast<unsigned>(flags);
 const auto mode = bits & ~IgnoredFlags;
 if (offset < 0) {
  if (mode == 0) return FailWithErrno(SCE_KERNEL_ERROR_EACCES);
  if (mode == RefusedFlag || mode == OtherRecordFlag) return SCE_KERNEL_ERROR_EACCES;
  throw std::runtime_error("sceKernelDirectMemoryQuery: a negative offset with flag bit 0, 28 or 29, or with bits 30 and 31 together, is not measured");
 }
 if (!info) return FailWithErrno(SCE_KERNEL_ERROR_EFAULT);
 if (bits == InvalidFlag) return SCE_KERNEL_ERROR_EINVAL;
 const bool measuredMode = mode == 0 || mode == FindNextFlag || mode == ShortRecordFlag || mode == RefusedFlag || mode == OtherRecordFlag || mode == (RefusedFlag | OtherRecordFlag);
 if (!measuredMode) throw std::runtime_error("sceKernelDirectMemoryQuery: flag bit 28 with other bits, bit 0 with bits 29 to 31, and bit 29 with bits 30 or 31 are not measured");
 struct DirectMemoryQueryInfo { int64_t start; int64_t end; int memory_type; };
 DirectMemoryQueryInfo q{};
 if (!DirectMemoryFind(offset, mode == FindNextFlag, &q.start, &q.end, &q.memory_type)) {
  if (info_size == 0) throw std::runtime_error("sceKernelDirectMemoryQuery: a size of 0 where no block is found is not measured");
  return SCE_KERNEL_ERROR_EACCES;
 }
 if (mode == RefusedFlag) return SCE_KERNEL_ERROR_EINVAL;
 if (mode != 0 && mode != FindNextFlag) throw std::runtime_error("sceKernelDirectMemoryQuery: on a block, flag bits 29 and 31 write records of another layout, which is not measured");
 if (info_size == 0) return 0;
 if (!GuestCopyOut_nid_no_patch(info, &q, std::min(info_size, sizeof(q)))) return FailWithErrno(SCE_KERNEL_ERROR_EFAULT);
 static std::atomic<std::uint64_t> truncations{0};
 TraceTruncatedQuery(__func__, truncations, info_size, sizeof(q));
 return 0;
}

static bool DirectMemoryAllocated(std::uint64_t first, std::uint64_t last) {
 while (first < last) {
  int64_t blockStart = 0;
  int64_t blockEnd = 0;
  int blockType = 0;
  if (!DirectMemoryFind(static_cast<int64_t>(first), false, &blockStart, &blockEnd, &blockType)) return false;
  first = static_cast<std::uint64_t>(blockEnd);
 }
 return true;
}

int APS5_VABI sceKernelProtectDirectMemoryForPID(int64_t offset, size_t len, int prot, int pid) {
 if (pid == 0) return SCE_KERNEL_ERROR_EINVAL;
 if (pid != getpid_nid_postfix()) {
  *__error_nid_postfix() = ESRCH;
  return SCE_KERNEL_ERROR_ESRCH;
 }
 if (len == 0) return 0;
 const auto first = static_cast<std::uint64_t>(offset);
 if (offset < 0 || ((first | len) & (PS5_PAGE_SIZE - 1)) != 0 || first >= DIRECT_MEMORY_SIZE || len > DIRECT_MEMORY_SIZE - first ||
     !DirectMemoryAllocated(first, first + len) || !LimitDirectMemoryProtection(offset, len, prot)) {
  *__error_nid_postfix() = EINVAL;
  return SCE_KERNEL_ERROR_EINVAL;
 }
 return 0;
}

int APS5_VABI sceKernelGetDirectMemoryType(int64_t offset, int* memory_type, int64_t* start, int64_t* end) {
 int64_t blockStart = 0;
 int64_t blockEnd = 0;
 int blockType = 0;
 if (!DirectMemoryFind(offset, false, &blockStart, &blockEnd, &blockType)) return SCE_KERNEL_ERROR_ENOENT;
 if (!GuestCopyOut_nid_no_patch(memory_type, &blockType, sizeof(blockType)) ||
  !GuestCopyOut_nid_no_patch(start, &blockStart, sizeof(blockStart)) ||
  !GuestCopyOut_nid_no_patch(end, &blockEnd, sizeof(blockEnd))) GuestFault_nid_no_patch(__func__);
 return 0;
}

size_t APS5_VABI sceKernelGetDirectMemorySize(void) {
 return DirectMemorySize();
}

int APS5_VABI sceKernelEnableDmemAliasing(void) {
 return 0;
}

int APS5_VABI sceKernelMapDirectMemory(void** addr, size_t len, int prot, int flags, int64_t direct_memory_start, size_t alignment) {
 if (UndefinedProtection(prot)) return SCE_KERNEL_ERROR_EINVAL;
 (void)alignment;
 auto unnamed = CallerRangeName(__builtin_return_address(0));
 void* hint = nullptr;
 if (const int error = ReadMapSlot(addr, hint)) return error;
 const int result = DoMapDirect(addr ? &hint : nullptr, len, prot, flags, direct_memory_start, alignment);
 if (result != 0) return result;
 _releaseFlexible(reinterpret_cast<uintptr_t>(hint), len);
 NameUnnamedRange(hint, len, std::move(unnamed));
 return WriteMapSlot(addr, hint);
}

int APS5_VABI sceKernelMapDirectMemory2(void** addr, size_t len, int type, int prot, int flags, int64_t direct_memory_start, size_t alignment) {
 if (UndefinedProtection(prot)) return SCE_KERNEL_ERROR_EINVAL;
 if (static_cast<unsigned>(flags) >= 0x1000000u || (alignment & ((alignment - 1) | 0x3fff)) != 0 || std::bit_width(std::max<size_t>(alignment, 0x4000)) - 1 > 30) return SCE_KERNEL_ERROR_EINVAL;
 if (type < KeepMemoryType) return SCE_KERNEL_ERROR_EINVAL;
 void* hint = nullptr;
 if (const int error = ReadMapSlot(addr, hint)) return error;
 const int result = DoMapDirect(addr ? &hint : nullptr, len, prot, flags, direct_memory_start, alignment, type);
 if (result != 0) return result;
 _releaseFlexible(reinterpret_cast<uintptr_t>(hint), len);
 return WriteMapSlot(addr, hint);
}

int APS5_VABI sceKernelMapFlexibleMemory(void** addr_in_out, size_t len, int prot, int flags) {
 if (UndefinedProtection(prot) || RefusedFlexibleFlag(flags)) return SCE_KERNEL_ERROR_EINVAL;
 constexpr int IgnoredHeapFlag = 0x8000;
 auto unnamed = CallerRangeName(__builtin_return_address(0));
 void* hint = nullptr;
 if (const int error = ReadMapSlot(addr_in_out, hint)) return error;
 const int result = _mapFlexible(addr_in_out ? &hint : nullptr, len, prot, flags & ~IgnoredHeapFlag);
 if (result != 0) return result;
 NameUnnamedRange(hint, len, std::move(unnamed));
 return WriteMapSlot(addr_in_out, hint);
}

int APS5_VABI sceKernelMapNamedDirectMemory(void** addr, size_t len, int prot, int flags, int64_t direct_memory_start, size_t alignment, const char* name) {
 if (UndefinedProtection(prot)) return SCE_KERNEL_ERROR_EINVAL;
 auto unnamed = CallerRangeName(__builtin_return_address(0));
 void* hint = nullptr;
 if (const int error = ReadMapSlot(addr, hint)) return error;
 const int result = DoMapDirect(addr ? &hint : nullptr, len, prot, flags, direct_memory_start, alignment);
 if (result != 0) return result;
 _releaseFlexible(reinterpret_cast<uintptr_t>(hint), len);
 NameUnnamedRange(hint, len, std::move(unnamed));
 if (const int error = WriteMapSlot(addr, hint)) return error;
 return NameMappedRange(hint, len, name);
}

static int32_t MapNamedFlexible(void** addr_in_out, size_t len, int prot, int flags, const char* name, const void* returnAddress) {
 if (UndefinedProtection(prot) || flags == 0x8000) return SCE_KERNEL_ERROR_EINVAL;
 auto unnamed = CallerRangeName(returnAddress);
 void* hint = nullptr;
 if (const int error = ReadMapSlot(addr_in_out, hint)) return error;
 const int result = _mapFlexible(addr_in_out ? &hint : nullptr, len, prot, flags);
 if (result != 0) return result;
 NameUnnamedRange(hint, len, std::move(unnamed));
 if (const int error = WriteMapSlot(addr_in_out, hint)) return error;
 return NameMappedRange(hint, len, name);
}

int32_t APS5_VABI sceKernelMapNamedFlexibleMemory(void** addr_in_out, size_t len, int prot, int flags, const char* name) {
 return MapNamedFlexible(addr_in_out, len, prot, flags, name, __builtin_return_address(0));
}

int32_t APS5_VABI sceKernelMapNamedFlexibleMemoryInternal(void** addr_in_out, size_t len, int prot, int flags, const char* name) {
 constexpr int IgnoredInternalFlag = 0x8000;
 return MapNamedFlexible(addr_in_out, len, prot, flags & ~IgnoredInternalFlag, name, __builtin_return_address(0));
}

int APS5_VABI sceKernelMprotect(const void* addr, size_t len, int prot) {
 constexpr int DefinedProtection = 0x3F7;
 constexpr uintptr_t lastPage = UINTPTR_MAX - (PS5_PAGE_SIZE - 1);
 if (len == 0) return 0;
 const auto first = reinterpret_cast<uintptr_t>(addr);
 if (first > lastPage || len > lastPage - first) return SCE_KERNEL_ERROR_EINVAL;
 const auto start = std::max<uintptr_t>(first, PS5_PAGE_SIZE);
 if (start >= first + len) return 0;
 return DoMprotect(reinterpret_cast<const void*>(start), first + len - start, prot & DefinedProtection, false);
}

int APS5_VABI sceKernelMunmap(uint64_t vaddr, size_t len) {
 constexpr uint64_t mask = PS5_PAGE_SIZE - 1;
 if (len == 0) return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
 const auto offset = vaddr & mask;
 vaddr -= offset;
 len = (len + offset + mask) & ~mask;
 const auto end = vaddr + len;
 if (end < vaddr || vaddr < PS5_PAGE_SIZE || end > 0x800000000000) return SCE_KERNEL_ERROR_EINVAL;
 if (len == 0) return 0;
 const int result = DoMunmap(reinterpret_cast<void*>(vaddr), len);
 if (result == 0) {
  _releaseFlexible(static_cast<uintptr_t>(vaddr), len);
  ForgetLockedRange(static_cast<uintptr_t>(vaddr), end);
  std::lock_guard lock(RangeNames().lock);
  EraseRangeNames(static_cast<uintptr_t>(vaddr), end);
 }
 return result;
}

int APS5_VABI sceKernelMmap(void* addr, size_t len, int prot, int flags, int fd, int64_t offset, void** res) {
 void* mapped = mmap_nid_postfix(addr, len, prot, flags, fd, offset);
 if (mapped == reinterpret_cast<void*>(static_cast<uintptr_t>(-1))) return SceKernelError(*__error_nid_postfix());
 const int savedErrno = errno;
 const bool copied = GuestCopyOut_nid_no_patch(res, &mapped, sizeof(mapped));
 errno = savedErrno;
 if (!copied) GuestFault_nid_no_patch(__func__);
 return 0;
}

int APS5_VABI sceKernelReleaseFlexibleMemory(void* addr, size_t len) {
 const auto start = reinterpret_cast<uintptr_t>(addr);
 if (start == 0) return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
 if ((start & (PS5_PAGE_SIZE - 1)) != 0 || (len & (PS5_PAGE_SIZE - 1)) != 0 || len > std::numeric_limits<uintptr_t>::max() - start)
  return SCE_KERNEL_ERROR_EINVAL;
 if (len == 0) return 0;
 GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(addr, len);
 _releaseFlexible(start, len);
 return 0;
}

int APS5_VABI sceKernelReleaseDirectMemory(int64_t start, size_t len) {
 if (start < 0) return SCE_KERNEL_ERROR_EINVAL;
 if ((static_cast<std::uint64_t>(start) & (PS5_PAGE_SIZE - 1)) != 0 || (len & (PS5_PAGE_SIZE - 1)) != 0 ||
     len > DIRECT_MEMORY_SIZE || static_cast<std::uint64_t>(start) > DIRECT_MEMORY_SIZE - len)
     return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
 if (len == 0) return 0;
 if (!AmmClaimRelease_nid_no_patch(start, len, false)) return 0;
 ReleaseClaimedDirectMemory(start, len);
 if (DirectMemoryOverflowEnabled()) directMemoryOverflowArmed = true;
 return 0;
}

int APS5_VABI sceKernelReserveVirtualRange(void** addr, size_t len, int flags, size_t alignment) {
 auto unnamed = CallerRangeName(__builtin_return_address(0));
 void* hint = nullptr;
 if (const int error = ReadMapSlot(addr, hint)) return error;
 bool refinedReservation = false;
 const int result = DoReserveVirtual(addr ? &hint : nullptr, len, flags, alignment, &refinedReservation);
 if (result != 0) return result;
 NameUnnamedRange(hint, len, std::move(unnamed));
 if (refinedReservation) return 0;
 _releaseFlexible(reinterpret_cast<uintptr_t>(hint), len);
 return WriteMapSlot(addr, hint);
}

static bool OnThreadStack(std::uintptr_t address) {
 std::uintptr_t start = 0;
 std::uintptr_t end = 0;
 return GuestThreadStack(address, &start, &end);
}

namespace {
struct RestoreErrno {
 int saved = errno;
 ~RestoreErrno() { errno = saved; }
};
}

static int QueryVirtualRange(const void* addr, int flags, VirtualQueryInfo* info) {
 const RestoreErrno restore;
 memset(info, 0, sizeof(VirtualQueryInfo));
 const auto address = reinterpret_cast<uintptr_t>(addr);
 constexpr int findNext = 1;
 std::uintptr_t reservedStart = 0;
 std::uintptr_t reservedEnd = 0;
 if (GuestReservation(address, &reservedStart, &reservedEnd)) {
  info->start = reservedStart;
  info->end = reservedEnd;
  ApplyRangeName(std::max<uintptr_t>(address, info->start), info);
  return 0;
 }
 const auto best = GuestAllocations::GuestAllocationsLookup_nid_postfix(address, (flags & findNext) != 0);
 if (best != nullptr && best->address > address && GuestReservation(best->address, &reservedStart, &reservedEnd)) {
  info->start = reservedStart;
  info->end = reservedEnd;
  ApplyRangeName(std::max<uintptr_t>(address, info->start), info);
  return 0;
 }
 if (best != nullptr) {
  info->start = best->address;
  info->end = best->address + best->bytes;
  info->protection = (best->readable ? 1 : 0) | (best->writable ? 2 : 0) | (!best->releasable ? 4 : 0);
  int recorded = 0;
  if (GuestProtection(std::max<uintptr_t>(address, info->start), &recorded)) info->protection = recorded;
  const bool mapKnown = GuestMapRange(std::max<uintptr_t>(address, info->start), &info->start, &info->end, &info->protection);
  std::uintptr_t backingStart = 0;
  std::uintptr_t backingEnd = 0;
  std::uint64_t physicalOffset = 0;
  int memoryType = 0;
  const bool direct = QueryDirectMapping(std::max<uintptr_t>(address, info->start), &backingStart, &backingEnd, &physicalOffset, &memoryType, mapKnown ? info->start : 0, mapKnown ? info->end : 0);
  info->is_direct = direct ? 1u : 0u;
  const bool pooled = GuestPoolCommit(std::max<uintptr_t>(address, info->start));
  info->is_pooled = pooled ? 1u : 0u;
  info->is_flexible = direct || pooled ? 0u : 1u;
  if (direct || mapKnown) {
   info->start = std::max(info->start, backingStart);
   info->end = std::min(info->end, backingEnd);
  }
  if (direct) info->memory_type = memoryType;
  info->is_committed = 1;
  info->is_stack = !direct && OnThreadStack(std::max<uintptr_t>(address, info->start)) ? 1u : 0u;
  ApplyRangeName(std::max<uintptr_t>(address, info->start), info);
  if (direct) info->offset = physicalOffset + info->start - backingStart;
  return 0;
 }
 // Memory the registry does not know (the title's own heap blocks, stacks): the host's committed
 // region around the address is the honest extent; unmapped memory is an error, as on the PS5.
 #ifdef _WIN32
 MEMORY_BASIC_INFORMATION host{};
 if (VirtualQuery(addr, &host, sizeof(host)) == 0 || host.State != MEM_COMMIT) return SCE_KERNEL_ERROR_EACCES;
 info->start = reinterpret_cast<uintptr_t>(host.BaseAddress);
 info->end = info->start + host.RegionSize;
 const bool writable = (host.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_WRITECOPY)) != 0;
 const bool executable = (host.Protect & (PAGE_EXECUTE | PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY)) != 0;
 #elif defined(__APPLE__)
 mach_vm_address_t region = address;
 mach_vm_size_t regionSize = 0;
 vm_region_basic_info_data_64_t host{};
 mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
 mach_port_t object = MACH_PORT_NULL;
 if (mach_vm_region(mach_task_self(), &region, &regionSize, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&host), &count, &object) != KERN_SUCCESS || region > address || (host.protection & VM_PROT_READ) == 0) return SCE_KERNEL_ERROR_EACCES;
 info->start = region;
 info->end = region + regionSize;
 int watched = -1;
 for (std::uintptr_t cursor = info->start; cursor < info->end;) {
  std::uintptr_t runEnd = info->end;
  const int protection = GuestWriteWatch::GuestWriteWatchProtection_nid_postfix(cursor, info->end, &runEnd);
  if (address < runEnd) {
   info->start = cursor;
   info->end = runEnd;
   watched = protection;
   break;
  }
  cursor = runEnd;
 }
 const bool writable = watched >= 0 ? (watched & PROT_WRITE) != 0 : (host.protection & VM_PROT_WRITE) != 0;
 const bool executable = (host.protection & VM_PROT_EXECUTE) != 0;
 #else
 std::ifstream maps("/proc/self/maps");
 std::string line;
 bool found = false, writable = false, executable = false;
 while (std::getline(maps, line)) {
  std::istringstream fields(line);
  uintptr_t begin = 0, end = 0;
  char dash = 0;
  std::string perms;
  if (!(fields >> std::hex >> begin >> dash >> end >> perms) || address < begin || address >= end) continue;
  if (perms.size() < 3 || perms[0] != 'r') return SCE_KERNEL_ERROR_EACCES;
  info->start = begin;
  info->end = end;
  writable = perms[1] == 'w';
  executable = perms[2] == 'x';
  found = true;
  break;
 }
 if (!found) return SCE_KERNEL_ERROR_EACCES;
 #endif
 info->protection = 1 | (writable ? 2 : 0) | (executable ? 4 : 0);
 info->is_flexible = 1;
 info->is_committed = 1;
 info->is_stack = OnThreadStack(address) ? 1u : 0u;
 ApplyRangeName(std::max<uintptr_t>(address, info->start), info);
 return 0;
}

int APS5_VABI sceKernelVirtualQuery(const void* addr, int flags, VirtualQueryInfo* info, uint64_t info_size) {
 constexpr int findNext = 1;
 constexpr std::uintptr_t firstRejectedAddress = 0x800000004000;
 if ((flags & ~findNext) != 0) return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
 const auto address = reinterpret_cast<std::uintptr_t>(addr);
 if (address >= firstRejectedAddress) return SCE_KERNEL_ERROR_EINVAL;
 if (address >= 0x800000000000) return SCE_KERNEL_ERROR_EACCES;
 VirtualQueryInfo found{};
 const int result = QueryVirtualRange(addr, flags, &found);
 if (result != 0) return FailWithErrno(result);
 const auto bytes = std::min<std::uint64_t>(info_size, sizeof(found));
 if (bytes != 0 && !GuestCopyOut_nid_no_patch(info, &found, bytes)) return FailWithErrno(SCE_KERNEL_ERROR_EFAULT);
 static std::atomic<std::uint64_t> truncations{0};
 TraceTruncatedQuery(__func__, truncations, info_size, sizeof(found));
 return 0;
}

// ---------------------------------------------------------------------------
// Moved as-is (not yet implemented) from the monolithic libkernel/Export.cpp.
// ---------------------------------------------------------------------------

int APS5_VABI sceKernelCheckedReleaseDirectMemory(int64_t start, size_t len) {
 if (start < 0 || (static_cast<uint64_t>(start) & (PS5_PAGE_SIZE - 1)) != 0 || (len & (PS5_PAGE_SIZE - 1)) != 0) return SCE_KERNEL_ERROR_EINVAL;
 if (len == 0) return 0;
 if (static_cast<uint64_t>(start) >= DIRECT_MEMORY_SIZE || len > DIRECT_MEMORY_SIZE - static_cast<uint64_t>(start)) return SCE_KERNEL_ERROR_ENOENT;
 if (!AmmClaimRelease_nid_no_patch(start, len, true)) return SCE_KERNEL_ERROR_ENOENT;
 ReleaseClaimedDirectMemory(start, len);
 return 0;
}

int APS5_VABI sceKernelMtypeprotect(const void* addr, size_t len, int type, int prot) {
 if (len == 0) return 0;
 if (type == 10) return SCE_KERNEL_ERROR_EACCES;
 if (type < 0 || type == 127) return SCE_KERNEL_ERROR_EINVAL;
 if (UndefinedProtection(prot) && prot != std::numeric_limits<int>::min()) return SCE_KERNEL_ERROR_EINVAL;
 constexpr bool requireMappedStart = false;
 constexpr bool refuseFlexible = true;
 return DoMtypeprotect(addr, len, type, prot, requireMappedStart, PoolCommitment::None, refuseFlexible);
}

int APS5_VABI sceKernelQueryMemoryProtection(void* addr, void** start, void** end, int* prot) {
 VirtualQueryInfo info{};
 const int result = sceKernelVirtualQuery(addr, 0, &info, sizeof(info));
 if (result != 0) return result;
 const auto startAddress = reinterpret_cast<void*>(info.start);
 const auto endAddress = reinterpret_cast<void*>(info.end);
 if (start != nullptr && !GuestCopyOut_nid_no_patch(start, &startAddress, sizeof(startAddress))) return SCE_KERNEL_ERROR_EFAULT;
 if (end != nullptr && !GuestCopyOut_nid_no_patch(end, &endAddress, sizeof(endAddress))) return SCE_KERNEL_ERROR_EFAULT;
 if (prot != nullptr && !GuestCopyOut_nid_no_patch(prot, &info.protection, sizeof(info.protection))) return SCE_KERNEL_ERROR_EFAULT;
 return 0;
}

int APS5_VABI sceKernelIsStack(void* addr, void** start, void** end) {
 std::uintptr_t stackStart = 0;
 std::uintptr_t stackEnd = 0;
 if (!GuestThreadStack(reinterpret_cast<std::uintptr_t>(addr), &stackStart, &stackEnd)) {
  VirtualQueryInfo info{};
  if (reinterpret_cast<std::uintptr_t>(addr) == ~std::uintptr_t{0}) return FailWithErrno(SCE_KERNEL_ERROR_EINVAL);
  if (sceKernelVirtualQuery(addr, 0, &info, sizeof(info)) != 0) return SCE_KERNEL_ERROR_EACCES;
 }
 const auto startAddress = reinterpret_cast<void*>(stackStart);
 const auto endAddress = reinterpret_cast<void*>(stackEnd);
 if (start != nullptr && !GuestCopyOut_nid_no_patch(start, &startAddress, sizeof(startAddress))) GuestFault_nid_no_patch(__func__);
 if (end != nullptr && !GuestCopyOut_nid_no_patch(end, &endAddress, sizeof(endAddress))) GuestFault_nid_no_patch(__func__);
 return 0;
}

int APS5_VABI sceKernelAvailableFlexibleMemorySize(size_t* size) {
 if (!size) GuestFault_nid_no_patch(__func__);
 const size_t configured = _configuredFlexibleSize();
 const size_t images = GuestImageSegmentBytes_nid_no_patch();
 std::lock_guard lock(g_flexibleLock);
 const size_t available = configured - std::min(configured, images + _flexibleUsedLocked());
 if (!GuestCopyOut_nid_no_patch(size, &available, sizeof(available))) return SCE_KERNEL_ERROR_EFAULT;
 return 0;
}

int APS5_VABI sceKernelConfiguredFlexibleMemorySize(size_t* size) {
 if (!size) GuestFault_nid_no_patch(__func__);
 const size_t configured = _configuredFlexibleSize();
 if (!GuestCopyOut_nid_no_patch(size, &configured, sizeof(configured))) GuestFault_nid_no_patch(__func__);
 return 0;
}

int APS5_VABI sceKernelGetResidentFmemCount(int pid, uint64_t* resident, uint64_t* mapped) {
 if (!resident || !mapped) return SCE_KERNEL_ERROR_EFAULT;
 if (pid != 0 && pid != getpid_nid_postfix()) return SCE_KERNEL_ERROR_ESRCH;
 const size_t images = GuestImageSegmentBytes_nid_no_patch();
 std::lock_guard lock(g_flexibleLock);
 const uint64_t mappedPages = static_cast<uint64_t>((images + _flexibleUsedLocked()) / 16384ULL);
 const uint64_t residentPages = mappedPages;
 if (!GuestCopyOut_nid_no_patch(resident, &residentPages, sizeof(residentPages)) ||
     !GuestCopyOut_nid_no_patch(mapped, &mappedPages, sizeof(mappedPages))) {
  return SCE_KERNEL_ERROR_EFAULT;
 }
 return 0;
}

int APS5_VABI sceKernelInternalMemoryGetAvailableSize(std::size_t* size) {
    if (!size) return -1;
    return -2;
}

int APS5_VABI sceKernelSetVirtualRangeName(const void* addr, uint64_t len, const char* name) {
 if (!name) return FailWithErrno(SCE_KERNEL_ERROR_EFAULT);
 std::string copy;
 if (const int error = CopyRangeName(name, 32, copy)) return error == 63 ? FailWithErrno(SCE_KERNEL_ERROR_ENAMETOOLONG) : SCE_KERNEL_ERROR_EFAULT;
 if (!RangeNameBoundsValid(reinterpret_cast<uintptr_t>(addr), len)) return SCE_KERNEL_ERROR_EINVAL;
 if (len == 0) return 0;
 return NameVirtualRange(addr, len, std::move(copy));
}

int APS5_VABI sceKernelClearVirtualRangeName(const void* addr, uint64_t len) {
 if (!RangeNameBoundsValid(reinterpret_cast<uintptr_t>(addr), len)) return SCE_KERNEL_ERROR_EINVAL;
 if (len == 0) return 0;
 return NameVirtualRange(addr, len, ClearedRangeName);
}

int APS5_VABI sceKernelGetPageTableStats(int* cpu_total, int* cpu_available, int* gpu_total, int* gpu_available) {
 if (!cpu_total || !cpu_available || !gpu_total || !gpu_available) GuestFault_nid_no_patch(__func__);
 constexpr std::uint64_t PageTableGranularity = 2ULL * 1024 * 1024;
 constexpr std::uint64_t PageTablePoolEntries = 8192;
 std::uint64_t cpuUsed = 0;
 std::uint64_t gpuUsed = 0;
 GuestPageTableUsage(PageTableGranularity, &cpuUsed, &gpuUsed);
 const int total = static_cast<int>(PageTablePoolEntries);
 const int cpuAvail = static_cast<int>(cpuUsed >= PageTablePoolEntries ? 0 : PageTablePoolEntries - cpuUsed);
 const int gpuAvail = static_cast<int>(gpuUsed >= PageTablePoolEntries ? 0 : PageTablePoolEntries - gpuUsed);
 if (!GuestCopyOut_nid_no_patch(cpu_total, &total, sizeof(total)) ||
     !GuestCopyOut_nid_no_patch(gpu_total, &total, sizeof(total)) ||
     !GuestCopyOut_nid_no_patch(cpu_available, &cpuAvail, sizeof(cpuAvail)) ||
     !GuestCopyOut_nid_no_patch(gpu_available, &gpuAvail, sizeof(gpuAvail)))
  GuestFault_nid_no_patch(__func__);
 return 0;
}

int APS5_VABI sceKernelGetTraceMemoryStats(std::uint64_t* first, std::uint64_t* second) {
 constexpr std::uint64_t zero = 0;
 const int savedErrno = errno;
 const bool copied = (first == nullptr || GuestCopyOut_nid_no_patch(first, &zero, sizeof(zero))) && (second == nullptr || GuestCopyOut_nid_no_patch(second, &zero, sizeof(zero)));
 errno = savedErrno;
 if (!copied) GuestFault_nid_no_patch(__func__);
 return 0;
}

int APS5_VABI sceKernelGetPrtAperture(int index, void** addr, size_t* len) {
 if (index < 0 || index >= PRT_APERTURE_COUNT) {
  *__error_nid_postfix() = EINVAL;
  return SCE_KERNEL_ERROR_EINVAL;
 }
 std::lock_guard lock(g_prtLock);
 if (!GuestCopyOut_nid_no_patch(addr, &g_prtApertures[index].address, sizeof(void*)) ||
     !GuestCopyOut_nid_no_patch(len, &g_prtApertures[index].length, sizeof(size_t)))
  GuestFault_nid_no_patch(__func__);
 return 0;
}

int APS5_VABI sceKernelSetPrtAperture(int index, void* addr, size_t len) {
 if (index < 0 || index >= PRT_APERTURE_COUNT) return SCE_KERNEL_ERROR_EINVAL;
 std::lock_guard lock(g_prtLock);
 g_prtApertures[index] = {addr, len};
 return 0;
}

int APS5_VABI sceKernelBatchMap(KernelBatchMapEntry* entries, int num_entries, int* num_entries_out) {
 constexpr int MapFixed = 0x10;
 return sceKernelBatchMap2(entries, num_entries, num_entries_out, MapFixed);
}

int APS5_VABI sceKernelBatchMap2(KernelBatchMapEntry* entries, int num_entries, int* num_entries_out, int flags) {
 if (!entries || num_entries < 0) return SCE_KERNEL_ERROR_EINVAL;
 if (num_entries_out != nullptr) {
  const int savedErrno = errno;
  const GuestArena::HostWrite write(num_entries_out, sizeof(*num_entries_out));
  const bool writable = write.Open() && GuestWritable_nid_no_patch(num_entries_out, sizeof(*num_entries_out));
  errno = savedErrno;
  if (!writable) return SCE_KERNEL_ERROR_EFAULT;
 }
 constexpr int OpMapDirect = 0;
 constexpr int OpUnmap = 1;
 constexpr int OpProtect = 2;
 constexpr int OpMapFlexible = 3;
 constexpr int OpTypeProtect = 4;
 int processed = 0;
 int result = 0;
 for (; processed < num_entries; ++processed) {
  KernelBatchMapEntry entry;
  {
   const int savedErrno = errno;
   const bool read = GuestCopyIn_nid_no_patch(&entry, entries + processed, sizeof(entry));
   errno = savedErrno;
   if (!read) {
    result = SCE_KERNEL_ERROR_EFAULT;
    break;
   }
  }
  if (entry.length == 0 || entry.operation < OpMapDirect || entry.operation > OpTypeProtect) {
   result = SCE_KERNEL_ERROR_EINVAL;
   break;
  }
  if ((entry.operation == OpMapDirect || entry.operation == OpMapFlexible) && UndefinedProtection(static_cast<uint8_t>(entry.protection))) {
   result = SCE_KERNEL_ERROR_EINVAL;
   break;
  }
  switch (entry.operation) {
  case OpMapDirect:
   result = DoMapDirect(&entry.start, entry.length, static_cast<uint8_t>(entry.protection), flags, static_cast<int64_t>(entry.offset), 0);
   if (result == 0) _releaseFlexible(reinterpret_cast<uintptr_t>(entry.start), entry.length);
   break;
  case OpUnmap:
   result = sceKernelMunmap(reinterpret_cast<uint64_t>(entry.start), entry.length);
   break;
  case OpProtect:
   result = DoMprotect(entry.start, entry.length, static_cast<uint8_t>(entry.protection) & 0x3F7);
   break;
  case OpTypeProtect:
   if (UndefinedProtection(static_cast<uint8_t>(entry.protection))) {
    result = SCE_KERNEL_ERROR_EINVAL;
    break;
   }
   result = DoMtypeprotect(entry.start, entry.length, static_cast<uint8_t>(entry.type), static_cast<uint8_t>(entry.protection));
   break;
  case OpMapFlexible:
   result = _mapFlexible(&entry.start, entry.length, static_cast<uint8_t>(entry.protection), flags);
   break;
  }
  if (result != 0) break;
  const int savedErrno = errno;
  const bool copied = GuestCopyOut_nid_no_patch(&entries[processed].start, &entry.start, sizeof(entry.start));
  errno = savedErrno;
  if (!copied) {
   result = SCE_KERNEL_ERROR_EFAULT;
   break;
  }
 }
 if (num_entries_out != nullptr) {
  const int savedErrno = errno;
  const bool copied = GuestCopyOut_nid_no_patch(num_entries_out, &processed, sizeof(processed));
  errno = savedErrno;
  if (!copied) return SCE_KERNEL_ERROR_EFAULT;
 }
 return result;
}

int32_t APS5_VABI sceKernelMapNamedSystemFlexibleMemory(void** addr_in_out, size_t len, int prot, int flags, const char* name) {
    constexpr size_t MaximumNameLength = 32;
    constexpr int IgnoredSystemFlag = 0x8000;
    if (UndefinedProtection(prot) || len == 0 || (len & (PS5_PAGE_SIZE - 1)) != 0) return SCE_KERNEL_ERROR_EINVAL;
    std::string copy;
    const int error = name == nullptr ? 0 : CopyRangeName(name, MaximumNameLength, copy);
    if (name != nullptr && error != 0 && error != 63) throw std::runtime_error("sceKernelMapNamedSystemFlexibleMemory: unreadable name");
    auto unnamed = CallerRangeName(__builtin_return_address(0));
    void* hint = nullptr;
    if (const int slotError = ReadMapSlot(addr_in_out, hint)) return slotError;
    const int result = DoMapAnon(addr_in_out ? &hint : nullptr, len, prot, flags == IgnoredSystemFlag ? 0 : flags);
    if (result != 0) return result;
    _releaseFlexible(reinterpret_cast<uintptr_t>(hint), len);
    NameUnnamedRange(hint, len, std::move(unnamed));
    if (const int slotError = WriteMapSlot(addr_in_out, hint)) return slotError;
    if (name == nullptr) return FailWithErrno(SCE_KERNEL_ERROR_EFAULT);
    if (error == 63) return FailWithErrno(SCE_KERNEL_ERROR_ENAMETOOLONG);
    NameVirtualRange(hint, len, std::move(copy));
    return 0;
}

}

bool QueryGuestRange(std::uintptr_t address, VirtualQueryInfo& info) {
    return address < 0x800000000000 && QueryVirtualRange(reinterpret_cast<const void*>(address), 0, &info) == 0;
}

bool GuestRangeMapped(std::uintptr_t start, std::uintptr_t end) {
    for (auto cursor = start; cursor < end;) {
        VirtualQueryInfo info{};
        if (!QueryGuestRange(cursor, info)) return false;
        if (info.end <= cursor) return false;
        cursor = info.end;
    }
    return true;
}

namespace {

bool PageRange(void* address, std::uint64_t length, std::uintptr_t& start, std::uintptr_t& end) {
    constexpr std::uintptr_t pageMask = PS5_PAGE_SIZE - 1;
    const auto first = reinterpret_cast<std::uintptr_t>(address);
    if (length > UINTPTR_MAX - first || first + length > UINTPTR_MAX - pageMask) return false;
    start = first & ~pageMask;
    end = (first + length + pageMask) & ~pageMask;
    return true;
}

#ifdef _WIN32
std::mutex g_workingSetLock;

bool HostRangeAccessible(std::uintptr_t start, std::uintptr_t end) {
    for (auto cursor = start; cursor < end;) {
        MEMORY_BASIC_INFORMATION region{};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &region, sizeof(region)) != sizeof(region)) return false;
        if (region.State != MEM_COMMIT || (region.Protect & (PAGE_NOACCESS | PAGE_GUARD)) != 0) return false;
        cursor = reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize;
    }
    return true;
}

int LockHostPages(std::uintptr_t start, std::uintptr_t end) {
    if (!HostRangeAccessible(start, end)) return SCE_KERNEL_ERROR_ENOMEM;
    auto* const address = reinterpret_cast<void*>(start);
    const SIZE_T bytes = end - start;
    std::lock_guard lock(g_workingSetLock);
    if (VirtualLock(address, bytes)) {
        RecordLockedRange(start, end);
        return 0;
    }
    if (GetLastError() != ERROR_WORKING_SET_QUOTA) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualLock failed");
    SIZE_T minimum = 0;
    SIZE_T maximum = 0;
    DWORD flags = 0;
    if (!GetProcessWorkingSetSizeEx(GetCurrentProcess(), &minimum, &maximum, &flags)) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "GetProcessWorkingSetSizeEx failed");
    if (bytes > std::numeric_limits<SIZE_T>::max() - maximum) return SCE_KERNEL_ERROR_EAGAIN;
    if (!SetProcessWorkingSetSizeEx(GetCurrentProcess(), minimum + bytes, maximum + bytes, flags)) return SCE_KERNEL_ERROR_EAGAIN;
    if (VirtualLock(address, bytes)) {
        RecordLockedRange(start, end);
        return 0;
    }
    if (GetLastError() != ERROR_WORKING_SET_QUOTA) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualLock failed");
    return SCE_KERNEL_ERROR_EAGAIN;
}

std::uintptr_t HostPageSize() {
    static const std::uintptr_t size = [] {
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        return static_cast<std::uintptr_t>(info.dwPageSize);
    }();
    return size;
}

int UnlockHostPages(std::uintptr_t start, std::uintptr_t end) {
    for (auto cursor = start; cursor < end;) {
        MEMORY_BASIC_INFORMATION region{};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &region, sizeof(region)) != sizeof(region) || region.State == MEM_FREE) return SCE_KERNEL_ERROR_ENOMEM;
        const auto next = std::min(end, reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize);
        if (region.State == MEM_RESERVE) {
            for (auto reserved = cursor; reserved < next;) {
                std::uintptr_t reservationStart = 0;
                std::uintptr_t reservationEnd = 0;
                int recorded = 0;
                if (GuestReservation(reserved, &reservationStart, &reservationEnd)) {
                    reserved = reservationEnd;
                } else if (GuestProtection(reserved, &recorded)) {
                    reserved = (reserved & ~static_cast<std::uintptr_t>(PS5_PAGE_SIZE - 1)) + PS5_PAGE_SIZE;
                } else {
                    return SCE_KERNEL_ERROR_ENOMEM;
                }
            }
        }
        cursor = next;
    }
    for (auto cursor = start; cursor < end;) {
        MEMORY_BASIC_INFORMATION region{};
        if (VirtualQuery(reinterpret_cast<const void*>(cursor), &region, sizeof(region)) != sizeof(region)) return SCE_KERNEL_ERROR_ENOMEM;
        const auto next = std::min(end, reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize);
        if (region.State == MEM_COMMIT && (region.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0 && !VirtualUnlock(reinterpret_cast<void*>(cursor), next - cursor)) {
            if (GetLastError() != ERROR_NOT_LOCKED) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualUnlock failed");
            for (auto page = cursor; page < next; page += HostPageSize()) {
                if (!VirtualUnlock(reinterpret_cast<void*>(page), std::min(HostPageSize(), next - page)) && GetLastError() != ERROR_NOT_LOCKED) {
                    throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualUnlock failed");
                }
            }
        }
        cursor = next;
    }
    ForgetLockedRange(start, end);
    return 0;
}
#else
#ifdef __APPLE__
void AddUnwiredHostPages(std::uintptr_t start, std::uintptr_t end, std::vector<std::pair<std::uintptr_t, std::uintptr_t>>& unwired) {
    for (auto cursor = start; cursor < end;) {
        mach_vm_address_t region = cursor;
        mach_vm_size_t size = 0;
        vm_region_basic_info_data_64_t info{};
        mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t object = MACH_PORT_NULL;
        if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS || region >= end) {
            unwired.emplace_back(cursor, end);
            return;
        }
        if (region > cursor) unwired.emplace_back(cursor, region);
        const auto last = std::min<std::uintptr_t>(end, region + size);
        if (info.user_wired_count == 0) unwired.emplace_back(std::max<std::uintptr_t>(cursor, region), last);
        cursor = last;
    }
}

int WireHostPages(std::uintptr_t start, std::uintptr_t end) {
    std::lock_guard lock(g_lockedRangesLock);
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> unwired;
    auto cursor = start;
    auto it = g_lockedRanges.upper_bound(start);
    if (it != g_lockedRanges.begin()) --it;
    for (; it != g_lockedRanges.end() && it->first < end; ++it) {
        const auto lockedEnd = it->first + it->second;
        if (lockedEnd <= cursor) continue;
        if (it->first > cursor) unwired.emplace_back(cursor, it->first);
        AddUnwiredHostPages(std::max(cursor, it->first), std::min(end, lockedEnd), unwired);
        cursor = std::max(cursor, lockedEnd);
    }
    if (cursor < end) unwired.emplace_back(cursor, end);
    for (std::size_t index = 0; index < unwired.size(); ++index) {
        if (::mlock(reinterpret_cast<void*>(unwired[index].first), unwired[index].second - unwired[index].first) != 0) {
            const int error = errno;
            for (std::size_t wired = 0; wired < index; ++wired) ::munlock(reinterpret_cast<void*>(unwired[wired].first), unwired[wired].second - unwired[wired].first);
            return error;
        }
    }
    RecordLockedRangeLocked(start, end);
    return 0;
}
#else
int WireHostPages(std::uintptr_t start, std::uintptr_t end) {
    if (::mlock(reinterpret_cast<void*>(start), end - start) != 0) return errno;
    RecordLockedRange(start, end);
    return 0;
}
#endif

int LockHostPages(std::uintptr_t start, std::uintptr_t end) {
#ifdef __APPLE__
    for (mach_vm_address_t cursor = start; cursor < end;) {
        mach_vm_address_t region = cursor;
        mach_vm_size_t size = 0;
        vm_region_basic_info_data_64_t info{};
        mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
        mach_port_t object = MACH_PORT_NULL;
        const kern_return_t status = mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64, reinterpret_cast<vm_region_info_t>(&info), &count, &object);
        if (status == KERN_INVALID_ADDRESS) return SCE_KERNEL_ERROR_ENOMEM;
        if (status != KERN_SUCCESS) throw std::runtime_error("mach_vm_region failed");
        if (region > cursor || (info.protection & (VM_PROT_READ | VM_PROT_EXECUTE)) == 0) return SCE_KERNEL_ERROR_ENOMEM;
        cursor = region + size;
    }
#endif
    int error = WireHostPages(start, end);
    if (error == 0) return 0;
    rlimit limit{};
    if ((error == ENOMEM || error == EPERM || error == EAGAIN) && getrlimit(RLIMIT_MEMLOCK, &limit) == 0 && limit.rlim_cur < limit.rlim_max) {
        limit.rlim_cur = limit.rlim_max;
        if (setrlimit(RLIMIT_MEMLOCK, &limit) == 0) {
            error = WireHostPages(start, end);
            if (error == 0) return 0;
        }
    }
    switch (error) {
    case ENOMEM: return SCE_KERNEL_ERROR_ENOMEM;
    case EPERM: return SCE_KERNEL_ERROR_EPERM;
    case EAGAIN: return SCE_KERNEL_ERROR_EAGAIN;
    default: throw std::system_error(error, std::generic_category(), "mlock failed");
    }
}

int UnlockHostPages(std::uintptr_t start, std::uintptr_t end) {
    if (!GuestRangeMapped(start, end)) return SCE_KERNEL_ERROR_ENOMEM;
#ifdef __APPLE__
    std::lock_guard lock(g_lockedRangesLock);
    if (::munlock(reinterpret_cast<void*>(start), end - start) == 0) {
        ForgetLockedRangeLocked(start, end);
        return 0;
    }
#else
    if (::munlock(reinterpret_cast<void*>(start), end - start) == 0) {
        ForgetLockedRange(start, end);
        return 0;
    }
#endif
    const int error = errno;
    if (error == ENOMEM) return SCE_KERNEL_ERROR_ENOMEM;
    throw std::system_error(error, std::generic_category(), "munlock failed");
}
#endif

}

extern "C" {

bool APS5_VABI DirectMemoryAliased_nid_postfix(std::uintptr_t address, std::size_t bytes) {
    return DirectMemoryAliased(address, bytes);
}

std::size_t APS5_VABI DirectMemoryAliases_nid_postfix(std::uintptr_t address, std::size_t bytes, DirectMemoryAlias* aliases, std::size_t capacity) {
    return DirectMemoryAliases(address, bytes, aliases, capacity);
}

bool APS5_VABI DirectMemoryUse_nid_no_patch(const std::uintptr_t* bounds, std::size_t count, std::uint64_t* direct, std::uint64_t* mapped) {
    return DirectMemoryUse(bounds, count, direct, mapped);
}

bool APS5_VABI DirectMemoryTypeOf_nid_no_patch(std::uintptr_t address, std::uintptr_t limit, std::uintptr_t* start, std::uintptr_t* end, std::uint64_t* offset, int* memoryType) {
    std::uintptr_t mappingStart = 0;
    std::uintptr_t mappingEnd = 0;
    std::uint64_t mappingOffset = 0;
    if (!QueryNextDirectMapping(address, limit, &mappingStart, &mappingEnd, &mappingOffset)) return false;
    return QueryDirectMapping(std::max(address, mappingStart), start, end, offset, memoryType);
}

bool APS5_VABI DirectMemoryTypeTotals_nid_no_patch(int* types, std::uint64_t* bytes, std::size_t capacity, std::size_t* count) {
    return DirectMemoryTypeTotals(types, bytes, capacity, count);
}

int APS5_VABI sceKernelMlock_nid_postfix(void* address, std::uint64_t length) {
    std::uintptr_t start = 0;
    std::uintptr_t end = 0;
    if (!PageRange(address, length, start, end)) return SCE_KERNEL_ERROR_EINVAL;
    if (start == end) return 0;
    GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(reinterpret_cast<void*>(start), end - start);
    return LockHostPages(start, end);
}

int APS5_VABI sceKernelMunlock_nid_postfix(void* address, std::uint64_t length) {
    std::uintptr_t start = 0;
    std::uintptr_t end = 0;
    if (!PageRange(address, length, start, end)) return SCE_KERNEL_ERROR_EINVAL;
    if (start == end) return 0;
    GuestArena::GuestArenaRequireMapperAccess_nid_no_patch(reinterpret_cast<void*>(start), end - start);
    return UnlockHostPages(start, end);
}

int APS5_VABI sceKernelMunlockall_nid_postfix() {
#if !defined(_WIN32) && !defined(__APPLE__)
    ::munlockall();
#endif
    std::map<uintptr_t, size_t> ranges;
    {
        std::lock_guard lock(g_lockedRangesLock);
        ranges.swap(g_lockedRanges);
#ifdef __APPLE__
        const int saved = errno;
        for (const auto& [start, len] : ranges) ::munlock(reinterpret_cast<void*>(start), len);
        errno = saved;
#endif
    }
#ifdef _WIN32
    for (const auto& [start, len] : ranges) {
        const auto end = start + len;
        for (auto cursor = start; cursor < end;) {
            MEMORY_BASIC_INFORMATION region{};
            if (VirtualQuery(reinterpret_cast<const void*>(cursor), &region, sizeof(region)) != sizeof(region)) break;
            const auto next = std::min(end, reinterpret_cast<std::uintptr_t>(region.BaseAddress) + region.RegionSize);
            if (region.State == MEM_COMMIT && (region.Protect & (PAGE_NOACCESS | PAGE_GUARD)) == 0 && !VirtualUnlock(reinterpret_cast<void*>(cursor), next - cursor)) {
                if (GetLastError() != ERROR_NOT_LOCKED) throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualUnlock failed");
                for (auto page = cursor; page < next; page += HostPageSize()) {
                    if (!VirtualUnlock(reinterpret_cast<void*>(page), std::min(HostPageSize(), next - page)) && GetLastError() != ERROR_NOT_LOCKED) {
                        throw std::system_error(static_cast<int>(GetLastError()), std::system_category(), "VirtualUnlock failed");
                    }
                }
            }
            cursor = next;
        }
    }
#endif
    return 0;
}

}
