#include "prx/libSceMat/include/Api.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/KernelErrors.hpp"

namespace {

constexpr std::int32_t SCE_OK = 0;
constexpr std::uint32_t MatPoolOpReserve = 0;
constexpr std::uint32_t MatPoolOpCommit = 1;
constexpr std::uint32_t MatPoolOpDecommit = 2;
constexpr std::uint32_t MatPoolOpExpand = 3;
constexpr std::size_t MatMaxName = 256;
constexpr std::size_t MatMaxThreadName = 128;
constexpr std::size_t MatMaxMarkers = 256;
constexpr std::size_t MatMaxBookmarks = 4096;
constexpr std::int32_t MatMaxBatch = 1024;

struct MatArena {
    std::size_t capacity = 0;
    std::size_t used = 0;
    std::size_t reserved = 0;
    std::size_t committed = 0;
    std::string tag;
};

struct MatAlloc {
    std::size_t size = 0;
    void* arena = nullptr;
    std::string tag;
};

struct MatResource {
    std::string name;
    std::uint32_t owner = 0;
};

struct MatTaggedRange {
    void* addr = nullptr;
    std::size_t size = 0;
    std::string tag;
};

std::mutex g_mutex;
bool g_initialized = false;
std::uint64_t g_frame = 0;
std::uint64_t g_moduleListVersion = 0;
std::size_t g_commsBytes = 0;
std::int32_t g_callstackCapture = 0;
std::uint64_t g_prtBase = 0;
std::uint64_t g_prtSize = 0;
std::uint64_t g_nextArena = 1;
std::uint32_t g_nextId = 1;
std::unordered_map<void*, MatArena> g_arenas;
std::unordered_map<void*, MatAlloc> g_allocs;
std::unordered_map<void*, std::size_t> g_ranges;
std::unordered_map<std::uint32_t, std::string> g_owners;
std::unordered_map<std::uint32_t, MatResource> g_resources;
std::unordered_map<std::uint32_t, std::string> g_groups;
std::unordered_map<std::uint32_t, std::string> g_types;
std::unordered_map<std::uint32_t, std::string> g_agcOwners;
std::unordered_map<std::uint32_t, MatResource> g_agcResources;
std::vector<std::string> g_markers;
std::vector<std::string> g_bookmarks;
std::vector<MatTaggedRange> g_taggedRanges;
thread_local std::string g_threadName;

bool CopyIn(void* dst, const void* src, std::size_t size) {
    const int saved = errno;
    const bool ok = GuestCopyIn_nid_no_patch(dst, src, size);
    errno = saved;
    return ok;
}

bool CopyOut(void* dst, const void* src, std::size_t size) {
    const int saved = errno;
    const bool ok = GuestCopyOut_nid_no_patch(dst, src, size);
    errno = saved;
    return ok;
}

bool CopyName(std::string& out, const char* name, std::size_t maximum) {
    out.clear();
    for (std::size_t i = 0; i < maximum; ++i) {
        char ch = 0;
        if (!CopyIn(&ch, name + i, 1)) return false;
        if (ch == '\0') return true;
        out.push_back(ch);
    }
    return true;
}

void* ArenaKey(std::uint64_t id) {
    return reinterpret_cast<void*>(static_cast<std::uintptr_t>(id));
}

MatArena* FindArena(void* handle) {
    auto it = g_arenas.find(handle);
    return it == g_arenas.end() ? nullptr : &it->second;
}

void* AllocIn(void* arenaHandle, std::size_t size) {
    MatArena* arena = nullptr;
    if (arenaHandle != nullptr) {
        arena = FindArena(arenaHandle);
        if (arena == nullptr) return nullptr;
        if (size > arena->capacity - arena->used) return nullptr;
    }
    void* ptr = std::malloc(size == 0 ? 1 : size);
    if (ptr == nullptr) return nullptr;
    if (arena != nullptr) arena->used += size;
    g_allocs.emplace(ptr, MatAlloc{size, arenaHandle, {}});
    return ptr;
}

void FreeIn(void* arenaHandle, void* ptr) {
    if (ptr == nullptr) return;
    auto it = g_allocs.find(ptr);
    if (it == g_allocs.end() || it->second.arena != arenaHandle) return;
    const std::size_t size = it->second.size;
    g_allocs.erase(it);
    if (arenaHandle != nullptr) {
        if (MatArena* arena = FindArena(arenaHandle)) arena->used -= size < arena->used ? size : arena->used;
    }
    std::free(ptr);
}

void* ReallocIn(void* arenaHandle, void* ptr, std::size_t size) {
    if (ptr == nullptr) return AllocIn(arenaHandle, size);
    auto it = g_allocs.find(ptr);
    if (it == g_allocs.end() || it->second.arena != arenaHandle) return nullptr;
    const std::size_t oldSize = it->second.size;
    MatArena* arena = nullptr;
    if (arenaHandle != nullptr) {
        arena = FindArena(arenaHandle);
        if (arena == nullptr) return nullptr;
        if (size > oldSize && size - oldSize > arena->capacity - arena->used) return nullptr;
    }
    void* fresh = std::malloc(size == 0 ? 1 : size);
    if (fresh == nullptr) return nullptr;
    std::memcpy(fresh, ptr, oldSize < size ? oldSize : size);
    std::string tag = std::move(it->second.tag);
    g_allocs.erase(it);
    std::free(ptr);
    if (arena != nullptr) {
        if (size >= oldSize) {
            arena->used += size - oldSize;
        } else {
            arena->used -= oldSize - size < arena->used ? oldSize - size : arena->used;
        }
    }
    g_allocs.emplace(fresh, MatAlloc{size, arenaHandle, std::move(tag)});
    return fresh;
}

std::int32_t PoolOp(void* pool, std::uint32_t op, std::size_t size) {
    MatArena* arena = FindArena(pool);
    if (arena == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    switch (op) {
    case MatPoolOpReserve:
        if (size > static_cast<std::size_t>(-1) - arena->reserved) return SCE_KERNEL_ERROR_EINVAL;
        arena->reserved += size;
        if (arena->reserved > arena->capacity) arena->capacity = arena->reserved;
        return SCE_OK;
    case MatPoolOpCommit:
        if (size > arena->reserved - arena->committed) return SCE_KERNEL_ERROR_EINVAL;
        arena->committed += size;
        return SCE_OK;
    case MatPoolOpDecommit:
        if (size > arena->committed) return SCE_KERNEL_ERROR_EINVAL;
        arena->committed -= size;
        return SCE_OK;
    case MatPoolOpExpand:
        if (size > static_cast<std::size_t>(-1) - arena->capacity) return SCE_KERNEL_ERROR_EINVAL;
        if (size > static_cast<std::size_t>(-1) - arena->reserved) return SCE_KERNEL_ERROR_EINVAL;
        arena->capacity += size;
        arena->reserved += size;
        return SCE_OK;
    default:
        return SCE_KERNEL_ERROR_EINVAL;
    }
}

std::int32_t RegisterName(std::unordered_map<std::uint32_t, std::string>& table, const char* name, std::uint32_t* out) {
    if (name == nullptr || out == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    std::string local;
    if (!CopyName(local, name, MatMaxName)) return SCE_KERNEL_ERROR_EFAULT;
    const std::uint32_t id = g_nextId++;
    if (g_nextId == 0) g_nextId = 1;
    table.emplace(id, std::move(local));
    if (!CopyOut(out, &id, sizeof(id))) {
        table.erase(id);
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return SCE_OK;
}

std::int32_t UnregisterId(std::unordered_map<std::uint32_t, std::string>& table, std::uint32_t id) {
    if (id == 0 || table.erase(id) == 0) return SCE_KERNEL_ERROR_EINVAL;
    return SCE_OK;
}

std::int32_t UnregisterId(std::unordered_map<std::uint32_t, MatResource>& table, std::uint32_t id) {
    if (id == 0 || table.erase(id) == 0) return SCE_KERNEL_ERROR_EINVAL;
    return SCE_OK;
}

void DropOwnerResources(std::unordered_map<std::uint32_t, MatResource>& table, std::uint32_t owner) {
    for (auto it = table.begin(); it != table.end();) {
        if (it->second.owner == owner) {
            it = table.erase(it);
        } else {
            ++it;
        }
    }
}

template <typename T>
void PushBounded(std::vector<T>& stack, T value, std::size_t limit) {
    if (stack.size() >= limit) stack.erase(stack.begin());
    stack.push_back(std::move(value));
}

}

extern "C" {

std::int32_t APS5_VABI sceMatInitialize(void) {
    std::lock_guard lock(g_mutex);
    g_initialized = true;
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatUninitialize(void) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    for (const auto& [ptr, record] : g_allocs) std::free(ptr);
    for (const auto& [base, size] : g_ranges) std::free(base);
    g_allocs.clear();
    g_arenas.clear();
    g_ranges.clear();
    g_owners.clear();
    g_resources.clear();
    g_groups.clear();
    g_types.clear();
    g_agcOwners.clear();
    g_agcResources.clear();
    g_markers.clear();
    g_bookmarks.clear();
    g_taggedRanges.clear();
    g_frame = 0;
    g_moduleListVersion = 0;
    g_commsBytes = 0;
    g_callstackCapture = 0;
    g_prtBase = 0;
    g_prtSize = 0;
    g_initialized = false;
    return SCE_OK;
}

void* APS5_VABI sceMatMspaceCreate(std::size_t capacity) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return nullptr;
    const std::uint64_t id = g_nextArena++;
    if (g_nextArena == 0) g_nextArena = 1;
    void* handle = ArenaKey(id);
    MatArena arena;
    arena.capacity = capacity;
    arena.reserved = capacity;
    g_arenas.emplace(handle, std::move(arena));
    return handle;
}

std::int32_t APS5_VABI sceMatMspaceDestroy(void* mspace) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    MatArena* arena = FindArena(mspace);
    if (arena == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    if (arena->used != 0) return SCE_KERNEL_ERROR_EINVAL;
    g_arenas.erase(mspace);
    return SCE_OK;
}

void* APS5_VABI sceMatAlloc(void* mspace, std::size_t size) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return nullptr;
    return AllocIn(mspace, size);
}

void APS5_VABI sceMatFree(void* mspace, void* ptr) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return;
    FreeIn(mspace, ptr);
}

void* APS5_VABI sceMatCalloc(void* mspace, std::size_t count, std::size_t size) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return nullptr;
    if (count != 0 && size > static_cast<std::size_t>(-1) / count) return nullptr;
    void* ptr = AllocIn(mspace, count * size);
    if (ptr != nullptr) std::memset(ptr, 0, count * size);
    return ptr;
}

void* APS5_VABI sceMatReallocBegin(void* mspace, void* ptr, std::size_t size) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return nullptr;
    return ReallocIn(mspace, ptr, size);
}

std::int32_t APS5_VABI sceMatReallocEnd(void* mspace, void* ptr) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (ptr == nullptr) return SCE_OK;
    auto it = g_allocs.find(ptr);
    if (it == g_allocs.end() || it->second.arena != mspace) return SCE_KERNEL_ERROR_EINVAL;
    return SCE_OK;
}

void* APS5_VABI sceMatAllocPoolMemory(void* pool, std::size_t size) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return nullptr;
    if (pool != nullptr && FindArena(pool) == nullptr) return nullptr;
    return AllocIn(pool, size);
}

void APS5_VABI sceMatFreePoolMemory(void* pool, void* ptr) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return;
    FreeIn(pool, ptr);
}

void* APS5_VABI sceMatReallocPoolMemory(void* pool, void* ptr, std::size_t size) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return nullptr;
    if (pool != nullptr && FindArena(pool) == nullptr) return nullptr;
    return ReallocIn(pool, ptr, size);
}

std::int32_t APS5_VABI sceMatMemoryPoolReserve(void* pool, std::size_t size) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    return PoolOp(pool, MatPoolOpReserve, size);
}

std::int32_t APS5_VABI sceMatMemoryPoolCommit(void* pool, std::size_t size) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    return PoolOp(pool, MatPoolOpCommit, size);
}

std::int32_t APS5_VABI sceMatMemoryPoolDecommit(void* pool, std::size_t size) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    return PoolOp(pool, MatPoolOpDecommit, size);
}

std::int32_t APS5_VABI sceMatMemoryPoolExpand(void* pool, std::size_t extra) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    return PoolOp(pool, MatPoolOpExpand, extra);
}

std::int32_t APS5_VABI sceMatMemoryPoolMove(void* dstPool, void* srcPool) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (dstPool == srcPool) return SCE_KERNEL_ERROR_EINVAL;
    MatArena* dst = FindArena(dstPool);
    MatArena* src = FindArena(srcPool);
    if (dst == nullptr || src == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    if (src->used != 0) return SCE_KERNEL_ERROR_EINVAL;
    if (src->capacity > static_cast<std::size_t>(-1) - dst->capacity) return SCE_KERNEL_ERROR_EINVAL;
    if (src->reserved > static_cast<std::size_t>(-1) - dst->reserved) return SCE_KERNEL_ERROR_EINVAL;
    if (src->committed > static_cast<std::size_t>(-1) - dst->committed) return SCE_KERNEL_ERROR_EINVAL;
    dst->capacity += src->capacity;
    dst->reserved += src->reserved;
    dst->committed += src->committed;
    if (!src->tag.empty() && dst->tag.empty()) dst->tag = src->tag;
    src->capacity = 0;
    src->reserved = 0;
    src->committed = 0;
    src->tag.clear();
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatMemoryPoolBatch(const SceMatPoolBatchEntry* entries, std::int32_t count, std::int32_t* done, std::int32_t flags) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (count < 0) return SCE_KERNEL_ERROR_EINVAL;
    if (flags != 0) return SCE_KERNEL_ERROR_EINVAL;
    if (count == 0) {
        if (done == nullptr) return SCE_OK;
        const std::int32_t zero = 0;
        return CopyOut(done, &zero, sizeof(zero)) ? SCE_OK : SCE_KERNEL_ERROR_EFAULT;
    }
    if (entries == nullptr || done == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    if (count > MatMaxBatch) return SCE_KERNEL_ERROR_EINVAL;
    std::vector<SceMatPoolBatchEntry> local(static_cast<std::size_t>(count));
    if (!CopyIn(local.data(), entries, static_cast<std::size_t>(count) * sizeof(SceMatPoolBatchEntry))) return SCE_KERNEL_ERROR_EFAULT;
    const std::int32_t zero = 0;
    if (!CopyOut(done, &zero, sizeof(zero))) return SCE_KERNEL_ERROR_EFAULT;
    std::int32_t processed = 0;
    std::int32_t status = SCE_OK;
    for (std::int32_t i = 0; i < count; ++i) {
        if (local[static_cast<std::size_t>(i)].flags != 0) {
            local[static_cast<std::size_t>(i)].result = SCE_KERNEL_ERROR_EINVAL;
            status = SCE_KERNEL_ERROR_EINVAL;
            break;
        }
        const std::int32_t opStatus = PoolOp(local[static_cast<std::size_t>(i)].pool, local[static_cast<std::size_t>(i)].op, local[static_cast<std::size_t>(i)].size);
        local[static_cast<std::size_t>(i)].result = opStatus;
        if (opStatus != SCE_OK) {
            status = opStatus;
            break;
        }
        processed = i + 1;
    }
    if (!CopyOut(done, &processed, sizeof(processed))) return SCE_KERNEL_ERROR_EFAULT;
    if (!CopyOut(const_cast<SceMatPoolBatchEntry*>(entries), local.data(), static_cast<std::size_t>(count) * sizeof(SceMatPoolBatchEntry))) return SCE_KERNEL_ERROR_EFAULT;
    return status;
}

std::int32_t APS5_VABI sceMatAllocPhysicalMemory(std::size_t size, std::uint64_t* physAddrOut) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (size == 0 || physAddrOut == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    return SCE_KERNEL_ERROR_ENOSYS;
}

std::int32_t APS5_VABI sceMatReleasePhysicalMemory(std::uint64_t physAddr, std::size_t size) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    (void)physAddr;
    (void)size;
    return SCE_KERNEL_ERROR_ENOSYS;
}

std::int32_t APS5_VABI sceMatMapDirectMemory(void** addrOut, std::size_t size, std::uint64_t physAddr) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (addrOut == nullptr || size == 0) return SCE_KERNEL_ERROR_EINVAL;
    (void)physAddr;
    return SCE_KERNEL_ERROR_ENOSYS;
}

std::int32_t APS5_VABI sceMatUnmapMemory(void* addr, std::size_t size) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (addr == nullptr || size == 0) return SCE_KERNEL_ERROR_EINVAL;
    return SCE_KERNEL_ERROR_ENOSYS;
}

std::int32_t APS5_VABI sceMatBatchMap(const SceMatBatchMapEntry* entries, std::int32_t count) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (count < 0) return SCE_KERNEL_ERROR_EINVAL;
    if (count == 0) return SCE_OK;
    if (entries == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    if (count > MatMaxBatch) return SCE_KERNEL_ERROR_EINVAL;
    std::vector<SceMatBatchMapEntry> local(static_cast<std::size_t>(count));
    if (!CopyIn(local.data(), entries, static_cast<std::size_t>(count) * sizeof(SceMatBatchMapEntry))) return SCE_KERNEL_ERROR_EFAULT;
    return SCE_KERNEL_ERROR_ENOSYS;
}

std::int32_t APS5_VABI sceMatMprotect(void* addr, std::size_t size, std::int32_t) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (addr == nullptr || size == 0) return SCE_KERNEL_ERROR_EINVAL;
    return SCE_KERNEL_ERROR_ENOSYS;
}

std::int32_t APS5_VABI sceMatMtypeprotect(void* addr, std::size_t size, std::int32_t) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (addr == nullptr || size == 0) return SCE_KERNEL_ERROR_EINVAL;
    return SCE_KERNEL_ERROR_ENOSYS;
}

std::int32_t APS5_VABI sceMatReserveVirtualRange(std::size_t size, void** addrOut) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (addrOut == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    void* base = std::malloc(size == 0 ? 1 : size);
    if (base == nullptr) return SCE_KERNEL_ERROR_ENOMEM;
    g_ranges.emplace(base, size);
    if (!CopyOut(addrOut, &base, sizeof(base))) {
        g_ranges.erase(base);
        std::free(base);
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatFreeRange(void* addr) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (addr == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    auto it = g_ranges.find(addr);
    if (it == g_ranges.end()) return SCE_KERNEL_ERROR_EINVAL;
    g_ranges.erase(it);
    std::free(addr);
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatRegisterOwner(const char* name, std::uint32_t* ownerOut) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    return RegisterName(g_owners, name, ownerOut);
}

std::int32_t APS5_VABI sceMatRegisterResource(std::uint32_t owner, const char* name, std::uint32_t* resourceOut) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (name == nullptr || resourceOut == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    if (owner == 0 || g_owners.find(owner) == g_owners.end()) return SCE_KERNEL_ERROR_EINVAL;
    std::string local;
    if (!CopyName(local, name, MatMaxName)) return SCE_KERNEL_ERROR_EFAULT;
    const std::uint32_t id = g_nextId++;
    if (g_nextId == 0) g_nextId = 1;
    g_resources.emplace(id, MatResource{std::move(local), owner});
    if (!CopyOut(resourceOut, &id, sizeof(id))) {
        g_resources.erase(id);
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatRegisterResourceType(const char* name, std::uint32_t* typeOut) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    return RegisterName(g_types, name, typeOut);
}

std::int32_t APS5_VABI sceMatRegisterGroup(const char* name, std::uint32_t* groupOut) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    return RegisterName(g_groups, name, groupOut);
}

std::int32_t APS5_VABI sceMatUnregisterResource(std::uint32_t resource) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    return UnregisterId(g_resources, resource);
}

std::int32_t APS5_VABI sceMatUnregisterOwnerAndResources(std::uint32_t owner) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (owner == 0 || g_owners.find(owner) == g_owners.end()) return SCE_KERNEL_ERROR_EINVAL;
    DropOwnerResources(g_resources, owner);
    g_owners.erase(owner);
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatUnregisterAllResourcesForOwner(std::uint32_t owner) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (owner == 0 || g_owners.find(owner) == g_owners.end()) return SCE_KERNEL_ERROR_EINVAL;
    DropOwnerResources(g_resources, owner);
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatAgcRegisterOwner(const char* name, std::uint32_t* ownerOut) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    return RegisterName(g_agcOwners, name, ownerOut);
}

std::int32_t APS5_VABI sceMatAgcRegisterResource(std::uint32_t owner, const char* name, std::uint32_t* resourceOut) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (name == nullptr || resourceOut == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    if (owner == 0 || g_agcOwners.find(owner) == g_agcOwners.end()) return SCE_KERNEL_ERROR_EINVAL;
    std::string local;
    if (!CopyName(local, name, MatMaxName)) return SCE_KERNEL_ERROR_EFAULT;
    const std::uint32_t id = g_nextId++;
    if (g_nextId == 0) g_nextId = 1;
    g_agcResources.emplace(id, MatResource{std::move(local), owner});
    if (!CopyOut(resourceOut, &id, sizeof(id))) {
        g_agcResources.erase(id);
        return SCE_KERNEL_ERROR_EFAULT;
    }
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatAgcUnregisterResource(std::uint32_t resource) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    return UnregisterId(g_agcResources, resource);
}

std::int32_t APS5_VABI sceMatAgcUnregisterOwnerAndResources(std::uint32_t owner) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (owner == 0 || g_agcOwners.find(owner) == g_agcOwners.end()) return SCE_KERNEL_ERROR_EINVAL;
    DropOwnerResources(g_agcResources, owner);
    g_agcOwners.erase(owner);
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatAgcUnregisterAllResourcesForOwner(std::uint32_t owner) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (owner == 0 || g_agcOwners.find(owner) == g_agcOwners.end()) return SCE_KERNEL_ERROR_EINVAL;
    DropOwnerResources(g_agcResources, owner);
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatTagAllocation(void* ptr, const char* tag) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (ptr == nullptr || tag == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    auto it = g_allocs.find(ptr);
    if (it == g_allocs.end()) return SCE_KERNEL_ERROR_EINVAL;
    if (!CopyName(it->second.tag, tag, MatMaxName)) return SCE_KERNEL_ERROR_EFAULT;
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatTagPool(void* pool, const char* tag) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (tag == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    MatArena* arena = FindArena(pool);
    if (arena == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    if (!CopyName(arena->tag, tag, MatMaxName)) return SCE_KERNEL_ERROR_EFAULT;
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatTagVirtualMemory(void* addr, std::size_t size, const char* tag) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (addr == nullptr || size == 0 || tag == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    MatTaggedRange range;
    range.addr = addr;
    range.size = size;
    if (!CopyName(range.tag, tag, MatMaxName)) return SCE_KERNEL_ERROR_EFAULT;
    PushBounded(g_taggedRanges, range, MatMaxBookmarks);
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatWriteBookmark(const char* name) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (name == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    std::string local;
    if (!CopyName(local, name, MatMaxName)) return SCE_KERNEL_ERROR_EFAULT;
    PushBounded(g_bookmarks, std::move(local), MatMaxBookmarks);
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatPushMarker(const char* name) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (name == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    if (g_markers.size() >= MatMaxMarkers) return SCE_KERNEL_ERROR_ENOMEM;
    std::string local;
    if (!CopyName(local, name, MatMaxName)) return SCE_KERNEL_ERROR_EFAULT;
    g_markers.push_back(std::move(local));
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatPushMarkerStatic(const char* name) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (name == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    if (g_markers.size() >= MatMaxMarkers) return SCE_KERNEL_ERROR_ENOMEM;
    std::string local;
    if (!CopyName(local, name, MatMaxName)) return SCE_KERNEL_ERROR_EFAULT;
    g_markers.push_back(std::move(local));
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatPopMarker(void) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (g_markers.empty()) return SCE_KERNEL_ERROR_EINVAL;
    g_markers.pop_back();
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatNewFrame(void) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    ++g_frame;
    g_markers.clear();
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatSetThreadInfo(const char* name) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    if (name == nullptr) return SCE_KERNEL_ERROR_EINVAL;
    std::string local;
    if (!CopyName(local, name, MatMaxThreadName)) return SCE_KERNEL_ERROR_EFAULT;
    g_threadName = std::move(local);
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatSetUserCallstackCapture(std::int32_t enable) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    g_callstackCapture = enable;
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatSetPrtAperture(std::uint64_t base, std::uint64_t size) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    g_prtBase = base;
    g_prtSize = size;
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatUpdateModuleList(void) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    ++g_moduleListVersion;
    return SCE_OK;
}

std::int32_t APS5_VABI sceMatResizeCommsBuffer(std::size_t bytes) {
    std::lock_guard lock(g_mutex);
    if (!g_initialized) return SCE_KERNEL_ERROR_EINVAL;
    g_commsBytes = bytes;
    return SCE_OK;
}

}
