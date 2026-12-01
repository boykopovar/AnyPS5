#include "prx/libSceAddressSanitizer/include/Api.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

struct AllocationInfo {
    std::size_t requestedSize = 0;
    std::size_t usableSize = 0;
};

struct PoisonRange {
    std::uintptr_t start = 0;
    std::uintptr_t end = 0;
    std::uint8_t value = 0;
};

struct FakeFrame {
    std::uintptr_t start = 0;
    std::uintptr_t end = 0;
    std::size_t classId = 0;
    void* owner = nullptr;
};

struct GlobalRegion {
    std::uintptr_t address = 0;
    std::size_t count = 0;
};

struct SanitizerRuntime {
    std::mutex mutex;
    bool initialized = false;
    bool dynamicInitActive = false;
    std::unordered_map<std::uintptr_t, AllocationInfo> allocations;
    std::size_t currentAllocatedBytes = 0;
    std::size_t totalAllocatedBytes = 0;
    std::size_t totalFreedBytes = 0;
    std::size_t allocCount = 0;
    std::size_t freeCount = 0;

    std::vector<PoisonRange> poisonRanges;
    std::unordered_map<std::uintptr_t, std::size_t> cxxCookies;

    std::unordered_map<std::uintptr_t, FakeFrame> fakeFrames;
    std::vector<GlobalRegion> globals;

    int reportPresent = 0;
    std::uintptr_t reportPc = 0;
    std::uintptr_t reportBp = 0;
    std::uintptr_t reportSp = 0;
    std::uintptr_t reportAddr = 0;
    int reportAccessType = 0;
    std::size_t reportAccessSize = 0;
    const char* reportDescription = "asan-error";
    std::string reportText;
    void (APS5_VABI* errorReportCallback)(const char*) = nullptr;
    void (APS5_VABI* deathCallback)() = nullptr;

    const char* ubsanType = "undefined-behavior";
    const char* ubsanMessage = "undefined-behavior";
    const char* ubsanFilename = "unknown";
    unsigned int ubsanLine = 0;
    unsigned int ubsanCol = 0;
    std::uintptr_t ubsanMemoryAddr = 0;
    std::string ubsanText;

    std::string reportPath = "stderr";
    void* reportFd = nullptr;
    std::uint32_t* pcGuardStart = nullptr;
    std::uint32_t* pcGuardStop = nullptr;
    std::array<std::uintptr_t, 64> vptrCache{};
};

SanitizerRuntime& Runtime() {
    static SanitizerRuntime instance;
    return instance;
}

thread_local int tlFakeStackToken = 0;
thread_local std::string tlReportText;
thread_local std::string tlReportPath;
thread_local std::string tlUbsanText;

bool IsPowerOfTwo(std::size_t value) {
    return value != 0 && (value & (value - 1)) == 0;
}

std::size_t SafeUsableSize(const void* ptr, std::size_t fallback) {
    if (!ptr) return 0;
    try {
        const std::size_t usable = GuestHeap::GuestHeapUsableSize_nid_postfix(ptr);
        return usable < fallback ? fallback : usable;
    } catch (const std::invalid_argument&) {
        return fallback;
    } catch (const std::runtime_error&) {
        return fallback;
    }
}

void RecordAllocation(SanitizerRuntime& rt, void* ptr, std::size_t requestedSize, std::size_t usable) {
    if (!ptr) return;
    const auto addr = reinterpret_cast<std::uintptr_t>(ptr);
    rt.allocations[addr] = AllocationInfo{requestedSize, usable};
    rt.currentAllocatedBytes += usable;
    rt.totalAllocatedBytes += usable;
    ++rt.allocCount;
}

void SetPoisonRangeLocked(SanitizerRuntime& rt, std::uintptr_t start, std::size_t size, std::uint8_t value, bool poison) {
    if (size == 0) return;
    const std::uintptr_t end = (start > UINTPTR_MAX - size) ? UINTPTR_MAX : (start + size);
    if (end <= start) return;
    std::vector<PoisonRange> updated;
    updated.reserve(rt.poisonRanges.size() + 2);
    for (const auto& r : rt.poisonRanges) {
        if (r.end <= start || r.start >= end) {
            updated.push_back(r);
            continue;
        }
        if (r.start < start) {
            updated.push_back(PoisonRange{r.start, start, r.value});
        }
        if (r.end > end) {
            updated.push_back(PoisonRange{end, r.end, r.value});
        }
    }
    if (poison) {
        updated.push_back(PoisonRange{start, end, value});
    }
    std::sort(updated.begin(), updated.end(), [](const PoisonRange& a, const PoisonRange& b) {
        return a.start < b.start;
    });
    std::vector<PoisonRange> merged;
    merged.reserve(updated.size());
    for (const auto& r : updated) {
        if (!merged.empty() && merged.back().end == r.start && merged.back().value == r.value) {
            merged.back().end = r.end;
        } else {
            merged.push_back(r);
        }
    }
    rt.poisonRanges.swap(merged);
    if (!poison) {
        for (auto it = rt.cxxCookies.begin(); it != rt.cxxCookies.end();) {
            if (it->first >= start && it->first < end) {
                it = rt.cxxCookies.erase(it);
            } else {
                ++it;
            }
        }
    }
}

void ReleaseAllocationLocked(SanitizerRuntime& rt, void* ptr) {
    if (!ptr) return;
    const auto addr = reinterpret_cast<std::uintptr_t>(ptr);
    auto it = rt.allocations.find(addr);
    if (it != rt.allocations.end()) {
        const std::size_t usable = it->second.usableSize;
        if (rt.currentAllocatedBytes >= usable) {
            rt.currentAllocatedBytes -= usable;
        } else {
            rt.currentAllocatedBytes = 0;
        }
        rt.totalFreedBytes += usable;
        ++rt.freeCount;
        SetPoisonRangeLocked(rt, addr, usable, 0, false);
        rt.allocations.erase(it);
    }
}

std::uintptr_t FindFirstPoisonedLocked(const SanitizerRuntime& rt, std::uintptr_t start, std::size_t size) {
    if (size == 0) return 0;
    const std::uintptr_t end = (start > UINTPTR_MAX - size) ? UINTPTR_MAX : (start + size);
    for (const auto& r : rt.poisonRanges) {
        if (r.end <= start) continue;
        if (r.start >= end) break;
        return std::max(start, r.start);
    }
    return 0;
}

std::uintptr_t FindFirstUnpoisonedLocked(const SanitizerRuntime& rt, std::uintptr_t start, std::uintptr_t end) {
    if (start >= end) return 0;
    std::uintptr_t cursor = start;
    for (const auto& r : rt.poisonRanges) {
        if (r.end <= cursor) continue;
        if (r.start > cursor) return cursor;
        cursor = r.end;
        if (cursor >= end) return 0;
    }
    return cursor;
}

void RecordAsanReport(std::uintptr_t pc, std::uintptr_t bp, std::uintptr_t sp, std::uintptr_t addr,
                      int isWrite, std::size_t accessSize, const char* description, bool invokeDeath) {
    void (APS5_VABI* reportCb)(const char*) = nullptr;
    void (APS5_VABI* deathCb)() = nullptr;
    std::string textCopy;
    {
        auto& rt = Runtime();
        std::lock_guard<std::mutex> lock(rt.mutex);
        rt.reportPresent = 1;
        rt.reportPc = pc;
        rt.reportBp = bp;
        rt.reportSp = sp;
        rt.reportAddr = addr;
        rt.reportAccessType = isWrite ? 1 : 0;
        rt.reportAccessSize = accessSize;
        rt.reportDescription = description ? description : "asan-error";
        char buf[256];
        std::snprintf(buf, sizeof(buf), "AddressSanitizer: %s on address 0x%llx (%s of size %llu)",
                      rt.reportDescription,
                      static_cast<unsigned long long>(addr),
                      isWrite ? "WRITE" : "READ",
                      static_cast<unsigned long long>(accessSize));
        rt.reportText = buf;
        textCopy = rt.reportText;
        reportCb = rt.errorReportCallback;
        deathCb = invokeDeath ? rt.deathCallback : nullptr;
    }
    if (reportCb) reportCb(textCopy.c_str());
    if (deathCb) deathCb();
}

void CheckMemoryAccess(std::uintptr_t addr, std::size_t size, int isWrite, bool abortOnError) {
    std::uintptr_t poisonedAt = 0;
    {
        auto& rt = Runtime();
        std::lock_guard<std::mutex> lock(rt.mutex);
        poisonedAt = FindFirstPoisonedLocked(rt, addr, size);
    }
    if (poisonedAt != 0) {
        RecordAsanReport(0, 0, 0, poisonedAt, isWrite, size, "use-after-poison", abortOnError);
    }
}

void RecordUbsanReport(const char* type, const char* op, std::uintptr_t addr, bool invokeDeath) {
    void (APS5_VABI* deathCb)() = nullptr;
    {
        auto& rt = Runtime();
        std::lock_guard<std::mutex> lock(rt.mutex);
        rt.ubsanType = type ? type : "undefined-behavior";
        rt.ubsanMessage = op ? op : "undefined-behavior";
        rt.ubsanMemoryAddr = addr;
        char buf[256];
        std::snprintf(buf, sizeof(buf), "UndefinedBehaviorSanitizer: %s (%s) at 0x%llx",
                      rt.ubsanType, rt.ubsanMessage,
                      static_cast<unsigned long long>(addr));
        rt.ubsanText = buf;
        deathCb = invokeDeath ? rt.deathCallback : nullptr;
    }
    if (deathCb) deathCb();
}

void SetShadowPartial(std::uintptr_t addr, std::size_t size, std::uint8_t k) {
    if (size == 0 || size > SIZE_MAX / 8) return;
    const std::uintptr_t offset = (size - 1) * 8 + k;
    const std::uintptr_t poisonStart = (addr > UINTPTR_MAX - offset) ? UINTPTR_MAX : (addr + offset);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    if (poisonStart > addr) {
        SetPoisonRangeLocked(rt, addr, static_cast<std::size_t>(poisonStart - addr), 0, false);
    }
    SetPoisonRangeLocked(rt, poisonStart, 8 - k, k, true);
}

void SetShadowFull(std::uintptr_t addr, std::size_t size, std::uint8_t value, bool poison) {
    if (size == 0 || size > SIZE_MAX / 8) return;
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    SetPoisonRangeLocked(rt, addr, size * 8, value, poison);
}

std::uintptr_t StackMallocImpl(std::size_t classId, std::size_t size) {
    std::size_t allocSize = std::size_t{64} << classId;
    if (size > allocSize) allocSize = size;
    void* ptr = nullptr;
    try {
        ptr = GuestHeap::GuestHeapAlign_nid_postfix(64, allocSize);
    } catch (const std::bad_alloc&) {
        return 0;
    } catch (const std::length_error&) {
        return 0;
    } catch (const std::invalid_argument&) {
        return 0;
    }
    if (!ptr) return 0;
    const auto addr = reinterpret_cast<std::uintptr_t>(ptr);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.fakeFrames[addr] = FakeFrame{addr, addr + allocSize, classId, &tlFakeStackToken};
    return addr;
}

void StackFreeImpl(std::uintptr_t ptr, std::size_t) {
    if (!ptr) return;
    {
        auto& rt = Runtime();
        std::lock_guard<std::mutex> lock(rt.mutex);
        auto it = rt.fakeFrames.find(ptr);
        if (it != rt.fakeFrames.end()) {
            SetPoisonRangeLocked(rt, it->second.start, it->second.end - it->second.start, 0, false);
            rt.fakeFrames.erase(it);
        }
    }
    try {
        GuestHeap::GuestHeapFree_nid_postfix(reinterpret_cast<void*>(ptr));
    } catch (const std::invalid_argument&) {
    } catch (const std::runtime_error&) {
    }
}

}

extern "C" {

void* APS5_VABI __asan_addr_is_in_fake_stack(void* fake_stack, void* addr, void** beg, void** end) {
    if (!fake_stack) return nullptr;
    const auto target = reinterpret_cast<std::uintptr_t>(addr);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    for (const auto& [base, frame] : rt.fakeFrames) {
        if (frame.owner == fake_stack && target >= frame.start && target < frame.end) {
            if (beg) *beg = reinterpret_cast<void*>(frame.start);
            if (end) *end = reinterpret_cast<void*>(frame.end);
            return reinterpret_cast<void*>(frame.start);
        }
    }
    return nullptr;
}

int APS5_VABI __asan_address_is_poisoned(const void* addr) {
    const auto target = reinterpret_cast<std::uintptr_t>(addr);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return FindFirstPoisonedLocked(rt, target, 1) != 0 ? 1 : 0;
}

void APS5_VABI __asan_after_dynamic_init() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.dynamicInitActive = false;
}

void* APS5_VABI __asan_aligned_alloc(std::size_t alignment, std::size_t size) {
    if (!IsPowerOfTwo(alignment)) return nullptr;
    void* ptr = nullptr;
    try {
        ptr = GuestHeap::GuestHeapAlign_nid_postfix(alignment, size);
    } catch (const std::bad_alloc&) {
        return nullptr;
    } catch (const std::length_error&) {
        return nullptr;
    } catch (const std::invalid_argument&) {
        return nullptr;
    }
    if (ptr) {
        const std::size_t usable = SafeUsableSize(ptr, size);
        auto& rt = Runtime();
        std::lock_guard<std::mutex> lock(rt.mutex);
        RecordAllocation(rt, ptr, size, usable);
    }
    return ptr;
}

void APS5_VABI __asan_alloca_poison(std::uintptr_t addr, std::uintptr_t size) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    SetPoisonRangeLocked(rt, addr, static_cast<std::size_t>(size), 0, false);
}

void APS5_VABI __asan_allocas_unpoison(std::uintptr_t top, std::uintptr_t bottom) {
    if (bottom <= top) return;
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    SetPoisonRangeLocked(rt, top, static_cast<std::size_t>(bottom - top), 0, false);
}

void APS5_VABI __asan_before_dynamic_init(const char*) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.dynamicInitActive = true;
}

void* APS5_VABI __asan_calloc(std::size_t nmemb, std::size_t size) {
    if (nmemb != 0 && size > SIZE_MAX / nmemb) return nullptr;
    const std::size_t total = nmemb * size;
    void* ptr = nullptr;
    try {
        ptr = GuestHeap::GuestHeapAllocate_nid_postfix(total);
    } catch (const std::bad_alloc&) {
        return nullptr;
    } catch (const std::length_error&) {
        return nullptr;
    }
    if (ptr) {
        std::memset(ptr, 0, total);
        const std::size_t usable = SafeUsableSize(ptr, total);
        auto& rt = Runtime();
        std::lock_guard<std::mutex> lock(rt.mutex);
        RecordAllocation(rt, ptr, total, usable);
    }
    return ptr;
}

const char* APS5_VABI __asan_current_error_report() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    tlReportText = rt.reportText;
    return tlReportText.c_str();
}

std::size_t APS5_VABI __asan_current_error_report_size() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return rt.reportText.size();
}

void APS5_VABI __asan_describe_address(void* addr) {
    char name[64];
    void* region = nullptr;
    std::size_t regionSize = 0;
    __asan_locate_address(addr, name, sizeof(name), &region, &regionSize);
}

void APS5_VABI __asan_destroy_fake_stack(void* fake_stack) {
    if (!fake_stack) return;
    std::vector<std::uintptr_t> toFree;
    {
        auto& rt = Runtime();
        std::lock_guard<std::mutex> lock(rt.mutex);
        for (auto it = rt.fakeFrames.begin(); it != rt.fakeFrames.end();) {
            if (it->second.owner == fake_stack) {
                toFree.push_back(it->first);
                SetPoisonRangeLocked(rt, it->second.start, it->second.end - it->second.start, 0, false);
                it = rt.fakeFrames.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (std::uintptr_t base : toFree) {
        try {
            GuestHeap::GuestHeapFree_nid_postfix(reinterpret_cast<void*>(base));
        } catch (const std::invalid_argument&) {
        } catch (const std::runtime_error&) {
        }
    }
}

void APS5_VABI __asan_exp_load1(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 1, 0, true); }
void APS5_VABI __asan_exp_load16(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 16, 0, true); }
void APS5_VABI __asan_exp_load16_noabort(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 16, 0, false); }
void APS5_VABI __asan_exp_load1_noabort(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 1, 0, false); }
void APS5_VABI __asan_exp_load2(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 2, 0, true); }
void APS5_VABI __asan_exp_load2_noabort(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 2, 0, false); }
void APS5_VABI __asan_exp_load4(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 4, 0, true); }
void APS5_VABI __asan_exp_load4_noabort(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 4, 0, false); }
void APS5_VABI __asan_exp_load8(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 8, 0, true); }
void APS5_VABI __asan_exp_load8_noabort(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 8, 0, false); }
void APS5_VABI __asan_exp_loadN(std::uintptr_t addr, std::size_t size, std::uint32_t) { CheckMemoryAccess(addr, size, 0, true); }
void APS5_VABI __asan_exp_loadN_noabort(std::uintptr_t addr, std::size_t size, std::uint32_t) { CheckMemoryAccess(addr, size, 0, false); }
void APS5_VABI __asan_exp_store1(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 1, 1, true); }
void APS5_VABI __asan_exp_store16(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 16, 1, true); }
void APS5_VABI __asan_exp_store16_noabort(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 16, 1, false); }
void APS5_VABI __asan_exp_store1_noabort(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 1, 1, false); }
void APS5_VABI __asan_exp_store2(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 2, 1, true); }
void APS5_VABI __asan_exp_store2_noabort(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 2, 1, false); }
void APS5_VABI __asan_exp_store4(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 4, 1, true); }
void APS5_VABI __asan_exp_store4_noabort(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 4, 1, false); }
void APS5_VABI __asan_exp_store8(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 8, 1, true); }
void APS5_VABI __asan_exp_store8_noabort(std::uintptr_t addr, std::uint32_t) { CheckMemoryAccess(addr, 8, 1, false); }
void APS5_VABI __asan_exp_storeN(std::uintptr_t addr, std::size_t size, std::uint32_t) { CheckMemoryAccess(addr, size, 1, true); }
void APS5_VABI __asan_exp_storeN_noabort(std::uintptr_t addr, std::size_t size, std::uint32_t) { CheckMemoryAccess(addr, size, 1, false); }

void APS5_VABI __asan_free(void* ptr) {
    if (!ptr) return;
    {
        auto& rt = Runtime();
        std::lock_guard<std::mutex> lock(rt.mutex);
        ReleaseAllocationLocked(rt, ptr);
    }
    try {
        GuestHeap::GuestHeapFree_nid_postfix(ptr);
    } catch (const std::invalid_argument&) {
    } catch (const std::runtime_error&) {
    }
}

std::size_t APS5_VABI __asan_get_alloc_stack(void*, std::uintptr_t*, std::size_t, std::uint32_t* thread_id) {
    if (thread_id) *thread_id = 0;
    return 0;
}

void* APS5_VABI __asan_get_current_fake_stack() {
    return &tlFakeStackToken;
}

std::size_t APS5_VABI __asan_get_free_stack(void*, std::uintptr_t*, std::size_t, std::uint32_t* thread_id) {
    if (thread_id) *thread_id = 0;
    return 0;
}

std::size_t APS5_VABI __asan_get_report_access_size() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return rt.reportAccessSize;
}

int APS5_VABI __asan_get_report_access_type() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return rt.reportAccessType;
}

void* APS5_VABI __asan_get_report_address() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return reinterpret_cast<void*>(rt.reportAddr);
}

void* APS5_VABI __asan_get_report_bp() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return reinterpret_cast<void*>(rt.reportBp);
}

const char* APS5_VABI __asan_get_report_description() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return rt.reportDescription;
}

void* APS5_VABI __asan_get_report_pc() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return reinterpret_cast<void*>(rt.reportPc);
}

void* APS5_VABI __asan_get_report_sp() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return reinterpret_cast<void*>(rt.reportSp);
}

void APS5_VABI __asan_get_shadow_mapping(std::uintptr_t* shadow_scale, std::uintptr_t* shadow_offset) {
    if (shadow_scale) *shadow_scale = 3;
    if (shadow_offset) *shadow_offset = 0;
}

void APS5_VABI __asan_handle_no_return() {
}

void APS5_VABI __asan_init() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.initialized = true;
}

void APS5_VABI __asan_init_v5() {
    __asan_init();
}

void APS5_VABI __asan_load1(std::uintptr_t addr) { CheckMemoryAccess(addr, 1, 0, true); }
void APS5_VABI __asan_load16(std::uintptr_t addr) { CheckMemoryAccess(addr, 16, 0, true); }
void APS5_VABI __asan_load16_noabort(std::uintptr_t addr) { CheckMemoryAccess(addr, 16, 0, false); }
void APS5_VABI __asan_load1_noabort(std::uintptr_t addr) { CheckMemoryAccess(addr, 1, 0, false); }
void APS5_VABI __asan_load2(std::uintptr_t addr) { CheckMemoryAccess(addr, 2, 0, true); }
void APS5_VABI __asan_load2_noabort(std::uintptr_t addr) { CheckMemoryAccess(addr, 2, 0, false); }
void APS5_VABI __asan_load4(std::uintptr_t addr) { CheckMemoryAccess(addr, 4, 0, true); }
void APS5_VABI __asan_load4_noabort(std::uintptr_t addr) { CheckMemoryAccess(addr, 4, 0, false); }
void APS5_VABI __asan_load8(std::uintptr_t addr) { CheckMemoryAccess(addr, 8, 0, true); }
void APS5_VABI __asan_load8_noabort(std::uintptr_t addr) { CheckMemoryAccess(addr, 8, 0, false); }
void APS5_VABI __asan_loadN(std::uintptr_t addr, std::size_t size) { CheckMemoryAccess(addr, size, 0, true); }
void APS5_VABI __asan_loadN_noabort(std::uintptr_t addr, std::size_t size) { CheckMemoryAccess(addr, size, 0, false); }

std::size_t APS5_VABI __asan_load_cxx_array_cookie(std::size_t* p) {
    if (!p) return 0;
    const auto addr = reinterpret_cast<std::uintptr_t>(p);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    auto it = rt.cxxCookies.find(addr);
    if (it != rt.cxxCookies.end()) return it->second;
    return *p;
}

const char* APS5_VABI __asan_locate_address(void* addr, char* name, std::size_t name_size, void** region_address, std::size_t* region_size) {
    const auto target = reinterpret_cast<std::uintptr_t>(addr);
    const char* kind = "unknown";
    std::uintptr_t regAddr = 0;
    std::size_t regSize = 0;
    {
        auto& rt = Runtime();
        std::lock_guard<std::mutex> lock(rt.mutex);
        for (const auto& [base, info] : rt.allocations) {
            if (target >= base && target < base + info.usableSize) {
                kind = "heap";
                regAddr = base;
                regSize = info.usableSize;
                break;
            }
        }
        if (regAddr == 0) {
            for (const auto& [base, frame] : rt.fakeFrames) {
                if (target >= frame.start && target < frame.end) {
                    kind = "stack";
                    regAddr = frame.start;
                    regSize = frame.end - frame.start;
                    break;
                }
            }
        }
    }
    if (name && name_size > 0) {
        std::snprintf(name, name_size, "%s", kind);
    }
    if (region_address) *region_address = reinterpret_cast<void*>(regAddr);
    if (region_size) *region_size = regSize;
    return kind;
}

void* APS5_VABI __asan_malloc(std::size_t size) {
    void* ptr = nullptr;
    try {
        ptr = GuestHeap::GuestHeapAllocate_nid_postfix(size);
    } catch (const std::bad_alloc&) {
        return nullptr;
    } catch (const std::length_error&) {
        return nullptr;
    }
    if (ptr) {
        const std::size_t usable = SafeUsableSize(ptr, size);
        auto& rt = Runtime();
        std::lock_guard<std::mutex> lock(rt.mutex);
        RecordAllocation(rt, ptr, size, usable);
    }
    return ptr;
}

void APS5_VABI __asan_malloc_stats() {
}

std::size_t APS5_VABI __asan_malloc_usable_size(const void* ptr) {
    return SafeUsableSize(ptr, 0);
}

void* APS5_VABI __asan_memalign(std::size_t boundary, std::size_t size) {
    return __asan_aligned_alloc(boundary, size);
}

void* APS5_VABI __asan_memcpy(void* dst, const void* src, std::size_t size) {
    if (size > 0 && dst && src) {
        std::memcpy(dst, src, size);
    }
    return dst;
}

void* APS5_VABI __asan_memmove(void* dst, const void* src, std::size_t size) {
    if (size > 0 && dst && src) {
        std::memmove(dst, src, size);
    }
    return dst;
}

void* APS5_VABI __asan_memset(void* dst, int c, std::size_t size) {
    if (size > 0 && dst) {
        std::memset(dst, c, size);
    }
    return dst;
}

int APS5_VABI __asan_option_detect_stack_use_after_return() {
    return 1;
}

void APS5_VABI __asan_poison_cxx_array_cookie(std::size_t* p) {
    if (!p) return;
    const auto addr = reinterpret_cast<std::uintptr_t>(p);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.cxxCookies[addr] = *p;
    SetPoisonRangeLocked(rt, addr, sizeof(std::size_t), 0xac, true);
}

void APS5_VABI __asan_poison_intra_object_redzone(std::uintptr_t addr, std::size_t size) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    SetPoisonRangeLocked(rt, addr, size, 0xbb, true);
}

void APS5_VABI __asan_poison_memory_region(const volatile void* addr, std::size_t size) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    SetPoisonRangeLocked(rt, reinterpret_cast<std::uintptr_t>(addr), size, 0xf7, true);
}

void APS5_VABI __asan_poison_stack_memory(std::uintptr_t addr, std::size_t size) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    SetPoisonRangeLocked(rt, addr, size, 0xf5, true);
}

int APS5_VABI __asan_posix_memalign(void** memptr, std::size_t alignment, std::size_t size) {
    if (!memptr || !IsPowerOfTwo(alignment) || alignment < sizeof(void*)) return 22;
    void* ptr = __asan_aligned_alloc(alignment, size);
    if (!ptr) return 12;
    *memptr = ptr;
    return 0;
}

void APS5_VABI __asan_print_accumulated_stats() {
}

void* APS5_VABI __asan_realloc(void* ptr, std::size_t size) {
    void* next = nullptr;
    try {
        next = GuestHeap::GuestHeapReallocate_nid_postfix(ptr, size);
    } catch (const std::bad_alloc&) {
        return nullptr;
    } catch (const std::length_error&) {
        return nullptr;
    } catch (const std::invalid_argument&) {
        return nullptr;
    }
    const std::size_t usable = next ? SafeUsableSize(next, size) : 0;
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    if (next == ptr) {
        if (ptr) {
            auto it = rt.allocations.find(reinterpret_cast<std::uintptr_t>(ptr));
            if (it != rt.allocations.end()) {
                if (rt.currentAllocatedBytes >= it->second.usableSize) {
                    rt.currentAllocatedBytes -= it->second.usableSize;
                } else {
                    rt.currentAllocatedBytes = 0;
                }
                rt.currentAllocatedBytes += usable;
                it->second.requestedSize = size;
                it->second.usableSize = usable;
            } else {
                RecordAllocation(rt, next, size, usable);
            }
        }
        return next;
    }
    if (next || size == 0) {
        ReleaseAllocationLocked(rt, ptr);
        if (next) RecordAllocation(rt, next, size, usable);
    }
    return next;
}

void* APS5_VABI __asan_reallocalign(void* ptr, std::size_t size, std::size_t alignment) {
    if (!IsPowerOfTwo(alignment)) return nullptr;
    void* next = nullptr;
    try {
        next = GuestHeap::GuestHeapRealign_nid_postfix(ptr, size, alignment);
    } catch (const std::bad_alloc&) {
        return nullptr;
    } catch (const std::length_error&) {
        return nullptr;
    } catch (const std::invalid_argument&) {
        return nullptr;
    }
    const std::size_t usable = next ? SafeUsableSize(next, size) : 0;
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    if (next == ptr) {
        if (ptr) {
            auto it = rt.allocations.find(reinterpret_cast<std::uintptr_t>(ptr));
            if (it != rt.allocations.end()) {
                if (rt.currentAllocatedBytes >= it->second.usableSize) {
                    rt.currentAllocatedBytes -= it->second.usableSize;
                } else {
                    rt.currentAllocatedBytes = 0;
                }
                rt.currentAllocatedBytes += usable;
                it->second.requestedSize = size;
                it->second.usableSize = usable;
            } else {
                RecordAllocation(rt, next, size, usable);
            }
        }
        return next;
    }
    if (next || size == 0) {
        ReleaseAllocationLocked(rt, ptr);
        if (next) RecordAllocation(rt, next, size, usable);
    }
    return next;
}

void* APS5_VABI __asan_region_is_poisoned(void* beg, std::size_t size) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return reinterpret_cast<void*>(FindFirstPoisonedLocked(rt, reinterpret_cast<std::uintptr_t>(beg), size));
}

void APS5_VABI __asan_register_elf_globals(std::uintptr_t* flag, void* start, void* stop) {
    if (flag) *flag = 1;
    const auto s = reinterpret_cast<std::uintptr_t>(start);
    const auto e = reinterpret_cast<std::uintptr_t>(stop);
    if (e > s) {
        auto& rt = Runtime();
        std::lock_guard<std::mutex> lock(rt.mutex);
        rt.globals.push_back(GlobalRegion{s, e - s});
    }
}

void APS5_VABI __asan_register_globals(void* globals, std::size_t n) {
    if (!globals || n == 0) return;
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.globals.push_back(GlobalRegion{reinterpret_cast<std::uintptr_t>(globals), n});
}

void APS5_VABI __asan_register_image_globals(std::uintptr_t* flag) {
    if (flag) *flag = 1;
}

void APS5_VABI __asan_report_error(std::uintptr_t pc, std::uintptr_t bp, std::uintptr_t sp, std::uintptr_t addr, int is_write, std::size_t access_size, std::uint32_t) {
    RecordAsanReport(pc, bp, sp, addr, is_write, access_size, "generic-error", true);
}

void APS5_VABI __asan_report_exp_load1(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, 1, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_load16(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, 16, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_load16_noabort(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, 16, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_exp_load1_noabort(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, 1, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_exp_load2(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, 2, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_load2_noabort(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, 2, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_exp_load4(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, 4, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_load4_noabort(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, 4, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_exp_load8(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, 8, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_load8_noabort(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, 8, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_exp_load_n(std::uintptr_t addr, std::size_t size, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, size, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_load_n_noabort(std::uintptr_t addr, std::size_t size, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 0, size, "heap-buffer-overflow", false); }

void APS5_VABI __asan_report_exp_store1(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, 1, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_store16(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, 16, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_store16_noabort(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, 16, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_exp_store1_noabort(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, 1, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_exp_store2(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, 2, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_store2_noabort(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, 2, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_exp_store4(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, 4, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_store4_noabort(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, 4, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_exp_store8(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, 8, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_store8_noabort(std::uintptr_t addr, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, 8, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_exp_store_n(std::uintptr_t addr, std::size_t size, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, size, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_exp_store_n_noabort(std::uintptr_t addr, std::size_t size, std::uint32_t) { RecordAsanReport(0, 0, 0, addr, 1, size, "heap-buffer-overflow", false); }

void APS5_VABI __asan_report_load1(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 0, 1, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_load16(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 0, 16, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_load16_noabort(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 0, 16, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_load1_noabort(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 0, 1, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_load2(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 0, 2, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_load2_noabort(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 0, 2, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_load4(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 0, 4, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_load4_noabort(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 0, 4, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_load8(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 0, 8, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_load8_noabort(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 0, 8, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_load_n(std::uintptr_t addr, std::size_t size) { RecordAsanReport(0, 0, 0, addr, 0, size, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_load_n_noabort(std::uintptr_t addr, std::size_t size) { RecordAsanReport(0, 0, 0, addr, 0, size, "heap-buffer-overflow", false); }

int APS5_VABI __asan_report_present() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return rt.reportPresent;
}

void APS5_VABI __asan_report_store1(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 1, 1, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_store16(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 1, 16, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_store16_noabort(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 1, 16, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_store1_noabort(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 1, 1, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_store2(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 1, 2, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_store2_noabort(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 1, 2, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_store4(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 1, 4, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_store4_noabort(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 1, 4, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_store8(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 1, 8, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_store8_noabort(std::uintptr_t addr) { RecordAsanReport(0, 0, 0, addr, 1, 8, "heap-buffer-overflow", false); }
void APS5_VABI __asan_report_store_n(std::uintptr_t addr, std::size_t size) { RecordAsanReport(0, 0, 0, addr, 1, size, "heap-buffer-overflow", true); }
void APS5_VABI __asan_report_store_n_noabort(std::uintptr_t addr, std::size_t size) { RecordAsanReport(0, 0, 0, addr, 1, size, "heap-buffer-overflow", false); }

void APS5_VABI __asan_set_error_report_callback(void (APS5_VABI* callback)(const char*)) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.errorReportCallback = callback;
}

void APS5_VABI __asan_set_shadow_00(std::uintptr_t addr, std::size_t size) { SetShadowFull(addr, size, 0, false); }
void APS5_VABI __asan_set_shadow_01(std::uintptr_t addr, std::size_t size) { SetShadowPartial(addr, size, 1); }
void APS5_VABI __asan_set_shadow_02(std::uintptr_t addr, std::size_t size) { SetShadowPartial(addr, size, 2); }
void APS5_VABI __asan_set_shadow_03(std::uintptr_t addr, std::size_t size) { SetShadowPartial(addr, size, 3); }
void APS5_VABI __asan_set_shadow_04(std::uintptr_t addr, std::size_t size) { SetShadowPartial(addr, size, 4); }
void APS5_VABI __asan_set_shadow_05(std::uintptr_t addr, std::size_t size) { SetShadowPartial(addr, size, 5); }
void APS5_VABI __asan_set_shadow_06(std::uintptr_t addr, std::size_t size) { SetShadowPartial(addr, size, 6); }
void APS5_VABI __asan_set_shadow_07(std::uintptr_t addr, std::size_t size) { SetShadowPartial(addr, size, 7); }
void APS5_VABI __asan_set_shadow_f1(std::uintptr_t addr, std::size_t size) { SetShadowFull(addr, size, 0xf1, true); }
void APS5_VABI __asan_set_shadow_f2(std::uintptr_t addr, std::size_t size) { SetShadowFull(addr, size, 0xf2, true); }
void APS5_VABI __asan_set_shadow_f3(std::uintptr_t addr, std::size_t size) { SetShadowFull(addr, size, 0xf3, true); }
void APS5_VABI __asan_set_shadow_f5(std::uintptr_t addr, std::size_t size) { SetShadowFull(addr, size, 0xf5, true); }
void APS5_VABI __asan_set_shadow_f8(std::uintptr_t addr, std::size_t size) { SetShadowFull(addr, size, 0xf8, true); }

void APS5_VABI __asan_stack_free_0(std::uintptr_t ptr, std::size_t size) { StackFreeImpl(ptr, size); }
void APS5_VABI __asan_stack_free_1(std::uintptr_t ptr, std::size_t size) { StackFreeImpl(ptr, size); }
void APS5_VABI __asan_stack_free_10(std::uintptr_t ptr, std::size_t size) { StackFreeImpl(ptr, size); }
void APS5_VABI __asan_stack_free_2(std::uintptr_t ptr, std::size_t size) { StackFreeImpl(ptr, size); }
void APS5_VABI __asan_stack_free_3(std::uintptr_t ptr, std::size_t size) { StackFreeImpl(ptr, size); }
void APS5_VABI __asan_stack_free_4(std::uintptr_t ptr, std::size_t size) { StackFreeImpl(ptr, size); }
void APS5_VABI __asan_stack_free_5(std::uintptr_t ptr, std::size_t size) { StackFreeImpl(ptr, size); }
void APS5_VABI __asan_stack_free_6(std::uintptr_t ptr, std::size_t size) { StackFreeImpl(ptr, size); }
void APS5_VABI __asan_stack_free_7(std::uintptr_t ptr, std::size_t size) { StackFreeImpl(ptr, size); }
void APS5_VABI __asan_stack_free_8(std::uintptr_t ptr, std::size_t size) { StackFreeImpl(ptr, size); }
void APS5_VABI __asan_stack_free_9(std::uintptr_t ptr, std::size_t size) { StackFreeImpl(ptr, size); }

std::uintptr_t APS5_VABI __asan_stack_malloc_0(std::size_t size) { return StackMallocImpl(0, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_1(std::size_t size) { return StackMallocImpl(1, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_10(std::size_t size) { return StackMallocImpl(10, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_2(std::size_t size) { return StackMallocImpl(2, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_3(std::size_t size) { return StackMallocImpl(3, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_4(std::size_t size) { return StackMallocImpl(4, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_5(std::size_t size) { return StackMallocImpl(5, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_6(std::size_t size) { return StackMallocImpl(6, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_7(std::size_t size) { return StackMallocImpl(7, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_8(std::size_t size) { return StackMallocImpl(8, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_9(std::size_t size) { return StackMallocImpl(9, size); }

std::uintptr_t APS5_VABI __asan_stack_malloc_always_0(std::size_t size) { return StackMallocImpl(0, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_always_1(std::size_t size) { return StackMallocImpl(1, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_always_10(std::size_t size) { return StackMallocImpl(10, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_always_2(std::size_t size) { return StackMallocImpl(2, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_always_3(std::size_t size) { return StackMallocImpl(3, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_always_4(std::size_t size) { return StackMallocImpl(4, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_always_5(std::size_t size) { return StackMallocImpl(5, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_always_6(std::size_t size) { return StackMallocImpl(6, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_always_7(std::size_t size) { return StackMallocImpl(7, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_always_8(std::size_t size) { return StackMallocImpl(8, size); }
std::uintptr_t APS5_VABI __asan_stack_malloc_always_9(std::size_t size) { return StackMallocImpl(9, size); }

void APS5_VABI __asan_store1(std::uintptr_t addr) { CheckMemoryAccess(addr, 1, 1, true); }
void APS5_VABI __asan_store16(std::uintptr_t addr) { CheckMemoryAccess(addr, 16, 1, true); }
void APS5_VABI __asan_store16_noabort(std::uintptr_t addr) { CheckMemoryAccess(addr, 16, 1, false); }
void APS5_VABI __asan_store1_noabort(std::uintptr_t addr) { CheckMemoryAccess(addr, 1, 1, false); }
void APS5_VABI __asan_store2(std::uintptr_t addr) { CheckMemoryAccess(addr, 2, 1, true); }
void APS5_VABI __asan_store2_noabort(std::uintptr_t addr) { CheckMemoryAccess(addr, 2, 1, false); }
void APS5_VABI __asan_store4(std::uintptr_t addr) { CheckMemoryAccess(addr, 4, 1, true); }
void APS5_VABI __asan_store4_noabort(std::uintptr_t addr) { CheckMemoryAccess(addr, 4, 1, false); }
void APS5_VABI __asan_store8(std::uintptr_t addr) { CheckMemoryAccess(addr, 8, 1, true); }
void APS5_VABI __asan_store8_noabort(std::uintptr_t addr) { CheckMemoryAccess(addr, 8, 1, false); }
void APS5_VABI __asan_storeN(std::uintptr_t addr, std::size_t size) { CheckMemoryAccess(addr, size, 1, true); }
void APS5_VABI __asan_storeN_noabort(std::uintptr_t addr, std::size_t size) { CheckMemoryAccess(addr, size, 1, false); }

void APS5_VABI __asan_unpoison_intra_object_redzone(std::uintptr_t addr, std::size_t size) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    SetPoisonRangeLocked(rt, addr, size, 0, false);
}

void APS5_VABI __asan_unpoison_memory_region(const volatile void* addr, std::size_t size) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    SetPoisonRangeLocked(rt, reinterpret_cast<std::uintptr_t>(addr), size, 0, false);
}

void APS5_VABI __asan_unpoison_stack_memory(std::uintptr_t addr, std::size_t size) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    SetPoisonRangeLocked(rt, addr, size, 0, false);
}

void APS5_VABI __asan_unregister_elf_globals(std::uintptr_t* flag, void* start, void*) {
    if (flag) *flag = 0;
    const auto s = reinterpret_cast<std::uintptr_t>(start);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.globals.erase(
        std::remove_if(rt.globals.begin(), rt.globals.end(),
                       [s](const GlobalRegion& g) { return g.address == s; }),
        rt.globals.end());
}

void APS5_VABI __asan_unregister_globals(void* globals, std::size_t) {
    const auto s = reinterpret_cast<std::uintptr_t>(globals);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.globals.erase(
        std::remove_if(rt.globals.begin(), rt.globals.end(),
                       [s](const GlobalRegion& g) { return g.address == s; }),
        rt.globals.end());
}

void APS5_VABI __asan_unregister_image_globals(std::uintptr_t* flag) {
    if (flag) *flag = 0;
}

int APS5_VABI __asan_update_allocation_context(void* addr) {
    if (!addr) return 0;
    const auto target = reinterpret_cast<std::uintptr_t>(addr);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return rt.allocations.find(target) != rt.allocations.end() ? 1 : 0;
}

void APS5_VABI __asan_version_mismatch_check_v6() {}
void APS5_VABI __asan_version_mismatch_check_v7() {}
void APS5_VABI __asan_version_mismatch_check_v8() {}

const char* APS5_VABI __sancov_default_options() {
    return "";
}

void APS5_VABI __sanitizer_annotate_contiguous_container(const void* beg, const void* end, const void* old_mid, const void* new_mid) {
    (void)old_mid;
    const auto b = reinterpret_cast<std::uintptr_t>(beg);
    const auto m = reinterpret_cast<std::uintptr_t>(new_mid);
    const auto e = reinterpret_cast<std::uintptr_t>(end);
    if (b > m || m > e) return;
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    SetPoisonRangeLocked(rt, b, m - b, 0, false);
    if (e > m) {
        SetPoisonRangeLocked(rt, m, e - m, 0xfc, true);
    }
}

void APS5_VABI __sanitizer_annotate_double_ended_contiguous_container(const void* storage_beg, const void* storage_end, const void*, const void*, const void* new_container_beg, const void* new_container_end) {
    const auto sb = reinterpret_cast<std::uintptr_t>(storage_beg);
    const auto se = reinterpret_cast<std::uintptr_t>(storage_end);
    const auto cb = reinterpret_cast<std::uintptr_t>(new_container_beg);
    const auto ce = reinterpret_cast<std::uintptr_t>(new_container_end);
    if (sb > cb || cb > ce || ce > se) return;
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    if (cb > sb) SetPoisonRangeLocked(rt, sb, cb - sb, 0xfc, true);
    if (ce > cb) SetPoisonRangeLocked(rt, cb, ce - cb, 0, false);
    if (se > ce) SetPoisonRangeLocked(rt, ce, se - ce, 0xfc, true);
}

const void* APS5_VABI __sanitizer_contiguous_container_find_bad_address(const void* beg, const void* mid, const void* end) {
    const auto b = reinterpret_cast<std::uintptr_t>(beg);
    const auto m = reinterpret_cast<std::uintptr_t>(mid);
    const auto e = reinterpret_cast<std::uintptr_t>(end);
    if (b > m || m > e) return beg;
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    if (const auto bad = FindFirstPoisonedLocked(rt, b, m - b)) {
        return reinterpret_cast<const void*>(bad);
    }
    if (const auto bad = FindFirstUnpoisonedLocked(rt, m, e)) {
        return reinterpret_cast<const void*>(bad);
    }
    return nullptr;
}

void APS5_VABI __sanitizer_cov_dump() {}
void APS5_VABI __sanitizer_cov_trace_pc_guard(std::uint32_t*) {}

void APS5_VABI __sanitizer_cov_trace_pc_guard_init(std::uint32_t* start, std::uint32_t* stop) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.pcGuardStart = start;
    rt.pcGuardStop = stop;
    std::uint32_t index = 1;
    for (std::uint32_t* p = start; p && p < stop; ++p) {
        *p = index++;
    }
}

const void* APS5_VABI __sanitizer_double_ended_contiguous_container_find_bad_address(const void* storage_beg, const void* container_beg, const void* container_end, const void* storage_end) {
    const auto sb = reinterpret_cast<std::uintptr_t>(storage_beg);
    const auto cb = reinterpret_cast<std::uintptr_t>(container_beg);
    const auto ce = reinterpret_cast<std::uintptr_t>(container_end);
    const auto se = reinterpret_cast<std::uintptr_t>(storage_end);
    if (sb > cb || cb > ce || ce > se) return storage_beg;
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    if (const auto bad = FindFirstUnpoisonedLocked(rt, sb, cb)) {
        return reinterpret_cast<const void*>(bad);
    }
    if (const auto bad = FindFirstPoisonedLocked(rt, cb, ce - cb)) {
        return reinterpret_cast<const void*>(bad);
    }
    if (const auto bad = FindFirstUnpoisonedLocked(rt, ce, se)) {
        return reinterpret_cast<const void*>(bad);
    }
    return nullptr;
}

void APS5_VABI __sanitizer_dump_coverage(const std::uintptr_t*, std::size_t) {}
void APS5_VABI __sanitizer_dump_trace_pc_guard_coverage() {}

void APS5_VABI __sanitizer_finish_switch_fiber(void*, const void** bottom_old, std::size_t* size_old) {
    if (bottom_old) *bottom_old = nullptr;
    if (size_old) *size_old = 0;
}

void APS5_VABI __sanitizer_free_hook(const volatile void*) {}

const void* APS5_VABI __sanitizer_get_allocated_begin(const void* p) {
    if (!p) return nullptr;
    const auto target = reinterpret_cast<std::uintptr_t>(p);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    for (const auto& [base, info] : rt.allocations) {
        if (target >= base && target < base + info.usableSize) {
            return reinterpret_cast<const void*>(base);
        }
    }
    return nullptr;
}

std::size_t APS5_VABI __sanitizer_get_allocated_size(const void* p) {
    if (!p) return 0;
    const auto target = reinterpret_cast<std::uintptr_t>(p);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    auto it = rt.allocations.find(target);
    if (it != rt.allocations.end()) {
        return it->second.requestedSize;
    }
    return 0;
}

std::size_t APS5_VABI __sanitizer_get_allocated_size_fast(const void* p) {
    return __sanitizer_get_allocated_size(p);
}

std::size_t APS5_VABI __sanitizer_get_current_allocated_bytes() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return rt.currentAllocatedBytes;
}

std::size_t APS5_VABI __sanitizer_get_estimated_allocated_size(std::size_t size) {
    return size;
}

std::size_t APS5_VABI __sanitizer_get_free_bytes() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return rt.totalFreedBytes;
}

std::size_t APS5_VABI __sanitizer_get_heap_size() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return rt.totalAllocatedBytes;
}

int APS5_VABI __sanitizer_get_ownership(const void* p) {
    if (!p) return 0;
    const auto target = reinterpret_cast<std::uintptr_t>(p);
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return rt.allocations.find(target) != rt.allocations.end() ? 1 : 0;
}

const char* APS5_VABI __sanitizer_get_report_path() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    tlReportPath = rt.reportPath;
    return tlReportPath.c_str();
}

std::size_t APS5_VABI __sanitizer_get_unmapped_bytes() {
    return 0;
}

void APS5_VABI __sanitizer_malloc_hook(const volatile void*, std::size_t) {}
void APS5_VABI __sanitizer_print_stack_trace() {}

int APS5_VABI __sanitizer_ptr_cmp(const volatile void* a, const volatile void* b) {
    const auto lhs = reinterpret_cast<std::uintptr_t>(a);
    const auto rhs = reinterpret_cast<std::uintptr_t>(b);
    if (lhs < rhs) return -1;
    if (lhs > rhs) return 1;
    return 0;
}

std::intptr_t APS5_VABI __sanitizer_ptr_sub(const volatile void* a, const volatile void* b) {
    return static_cast<std::intptr_t>(reinterpret_cast<std::uintptr_t>(a) - reinterpret_cast<std::uintptr_t>(b));
}

void APS5_VABI __sanitizer_purge_allocator() {}
void APS5_VABI __sanitizer_sandbox_on_notify(void*) {}

void APS5_VABI __sanitizer_set_death_callback(void (APS5_VABI* callback)()) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.deathCallback = callback;
}

void APS5_VABI __sanitizer_set_report_fd(void* fd) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.reportFd = fd;
}

void APS5_VABI __sanitizer_set_report_path(const char* path) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    rt.reportPath = path ? path : "stderr";
}

void APS5_VABI __sanitizer_start_switch_fiber(void** fake_stack_save, const void*, std::size_t) {
    if (fake_stack_save) *fake_stack_save = __asan_get_current_fake_stack();
}

void APS5_VABI __sanitizer_symbolize_global(void* data_addr, const char*, char* out_buf, std::size_t out_buf_size) {
    if (out_buf && out_buf_size > 0) {
        std::snprintf(out_buf, out_buf_size, "0x%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(data_addr)));
    }
}

void APS5_VABI __sanitizer_symbolize_pc(void* pc, const char*, char* out_buf, std::size_t out_buf_size) {
    if (out_buf && out_buf_size > 0) {
        std::snprintf(out_buf, out_buf_size, "0x%llx", static_cast<unsigned long long>(reinterpret_cast<std::uintptr_t>(pc)));
    }
}

std::uint16_t APS5_VABI __sanitizer_unaligned_load16(const void* p) {
    std::uint16_t v = 0;
    if (p) std::memcpy(&v, p, sizeof(v));
    return v;
}

std::uint32_t APS5_VABI __sanitizer_unaligned_load32(const void* p) {
    std::uint32_t v = 0;
    if (p) std::memcpy(&v, p, sizeof(v));
    return v;
}

std::uint64_t APS5_VABI __sanitizer_unaligned_load64(const void* p) {
    std::uint64_t v = 0;
    if (p) std::memcpy(&v, p, sizeof(v));
    return v;
}

void APS5_VABI __sanitizer_unaligned_store16(void* p, std::uint16_t x) {
    if (p) std::memcpy(p, &x, sizeof(x));
}

void APS5_VABI __sanitizer_unaligned_store32(void* p, std::uint32_t x) {
    if (p) std::memcpy(p, &x, sizeof(x));
}

void APS5_VABI __sanitizer_unaligned_store64(void* p, std::uint64_t x) {
    if (p) std::memcpy(p, &x, sizeof(x));
}

int APS5_VABI __sanitizer_verify_contiguous_container(const void* beg, const void* mid, const void* end) {
    return __sanitizer_contiguous_container_find_bad_address(beg, mid, end) == nullptr ? 1 : 0;
}

int APS5_VABI __sanitizer_verify_double_ended_contiguous_container(const void* storage_beg, const void* container_beg, const void* container_end, const void* storage_end) {
    return __sanitizer_double_ended_contiguous_container_find_bad_address(storage_beg, container_beg, container_end, storage_end) == nullptr ? 1 : 0;
}

const char* APS5_VABI __ubsan_current_error_report() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    tlUbsanText = rt.ubsanText;
    return tlUbsanText.c_str();
}

std::size_t APS5_VABI __ubsan_current_error_report_size() {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    return rt.ubsanText.size();
}

const char* APS5_VABI __ubsan_default_options() {
    return "";
}

void APS5_VABI __ubsan_get_current_report_data(const char** out_issue_kind, const char** out_message, const char** out_filename, unsigned int* out_line, unsigned int* out_col, char** out_memory_addr) {
    auto& rt = Runtime();
    std::lock_guard<std::mutex> lock(rt.mutex);
    if (out_issue_kind) *out_issue_kind = rt.ubsanType;
    if (out_message) *out_message = rt.ubsanMessage;
    if (out_filename) *out_filename = rt.ubsanFilename;
    if (out_line) *out_line = rt.ubsanLine;
    if (out_col) *out_col = rt.ubsanCol;
    if (out_memory_addr) *out_memory_addr = reinterpret_cast<char*>(rt.ubsanMemoryAddr);
}

void APS5_VABI __ubsan_handle_add_overflow(void*, std::uintptr_t lhs, std::uintptr_t) { RecordUbsanReport("signed-integer-overflow", "+", lhs, false); }
void APS5_VABI __ubsan_handle_add_overflow_abort(void*, std::uintptr_t lhs, std::uintptr_t) { RecordUbsanReport("signed-integer-overflow", "+", lhs, true); }
void APS5_VABI __ubsan_handle_alignment_assumption(void*, std::uintptr_t ptr, std::uintptr_t, std::uintptr_t) { RecordUbsanReport("alignment-assumption", "align", ptr, false); }
void APS5_VABI __ubsan_handle_alignment_assumption_abort(void*, std::uintptr_t ptr, std::uintptr_t, std::uintptr_t) { RecordUbsanReport("alignment-assumption", "align", ptr, true); }
void APS5_VABI __ubsan_handle_builtin_unreachable(void* data) { RecordUbsanReport("builtin-unreachable", "unreachable", reinterpret_cast<std::uintptr_t>(data), true); }
void APS5_VABI __ubsan_handle_divrem_overflow(void*, std::uintptr_t lhs, std::uintptr_t) { RecordUbsanReport("division-by-zero", "/", lhs, false); }
void APS5_VABI __ubsan_handle_divrem_overflow_abort(void*, std::uintptr_t lhs, std::uintptr_t) { RecordUbsanReport("division-by-zero", "/", lhs, true); }
void APS5_VABI __ubsan_handle_dynamic_type_cache_miss(void*, std::uintptr_t ptr, std::uintptr_t) { RecordUbsanReport("dynamic-type-cache-miss", "vptr", ptr, false); }
void APS5_VABI __ubsan_handle_dynamic_type_cache_miss_abort(void*, std::uintptr_t ptr, std::uintptr_t) { RecordUbsanReport("dynamic-type-cache-miss", "vptr", ptr, true); }
void APS5_VABI __ubsan_handle_float_cast_overflow(void*, std::uintptr_t from) { RecordUbsanReport("float-cast-overflow", "cast", from, false); }
void APS5_VABI __ubsan_handle_float_cast_overflow_abort(void*, std::uintptr_t from) { RecordUbsanReport("float-cast-overflow", "cast", from, true); }
void APS5_VABI __ubsan_handle_function_type_mismatch(void*, std::uintptr_t fn) { RecordUbsanReport("function-type-mismatch", "call", fn, false); }
void APS5_VABI __ubsan_handle_function_type_mismatch_abort(void*, std::uintptr_t fn) { RecordUbsanReport("function-type-mismatch", "call", fn, true); }
void APS5_VABI __ubsan_handle_function_type_mismatch_v1(void*, std::uintptr_t fn, std::uintptr_t, std::uintptr_t) { RecordUbsanReport("function-type-mismatch", "call", fn, false); }
void APS5_VABI __ubsan_handle_function_type_mismatch_v1_abort(void*, std::uintptr_t fn, std::uintptr_t, std::uintptr_t) { RecordUbsanReport("function-type-mismatch", "call", fn, true); }
void APS5_VABI __ubsan_handle_implicit_conversion(void*, std::uintptr_t src, std::uintptr_t) { RecordUbsanReport("implicit-conversion", "convert", src, false); }
void APS5_VABI __ubsan_handle_implicit_conversion_abort(void*, std::uintptr_t src, std::uintptr_t) { RecordUbsanReport("implicit-conversion", "convert", src, true); }
void APS5_VABI __ubsan_handle_invalid_builtin(void* data) { RecordUbsanReport("invalid-builtin", "builtin", reinterpret_cast<std::uintptr_t>(data), false); }
void APS5_VABI __ubsan_handle_invalid_builtin_abort(void* data) { RecordUbsanReport("invalid-builtin", "builtin", reinterpret_cast<std::uintptr_t>(data), true); }
void APS5_VABI __ubsan_handle_load_invalid_value(void*, std::uintptr_t val) { RecordUbsanReport("invalid-bool-load", "load", val, false); }
void APS5_VABI __ubsan_handle_load_invalid_value_abort(void*, std::uintptr_t val) { RecordUbsanReport("invalid-bool-load", "load", val, true); }
void APS5_VABI __ubsan_handle_missing_return(void* data) { RecordUbsanReport("missing-return", "return", reinterpret_cast<std::uintptr_t>(data), true); }
void APS5_VABI __ubsan_handle_mul_overflow(void*, std::uintptr_t lhs, std::uintptr_t) { RecordUbsanReport("signed-integer-overflow", "*", lhs, false); }
void APS5_VABI __ubsan_handle_mul_overflow_abort(void*, std::uintptr_t lhs, std::uintptr_t) { RecordUbsanReport("signed-integer-overflow", "*", lhs, true); }
void APS5_VABI __ubsan_handle_negate_overflow(void*, std::uintptr_t old_val) { RecordUbsanReport("negate-overflow", "-", old_val, false); }
void APS5_VABI __ubsan_handle_negate_overflow_abort(void*, std::uintptr_t old_val) { RecordUbsanReport("negate-overflow", "-", old_val, true); }
void APS5_VABI __ubsan_handle_nonnull_arg(void* data) { RecordUbsanReport("nonnull-arg", "arg", reinterpret_cast<std::uintptr_t>(data), false); }
void APS5_VABI __ubsan_handle_nonnull_arg_abort(void* data) { RecordUbsanReport("nonnull-arg", "arg", reinterpret_cast<std::uintptr_t>(data), true); }
void APS5_VABI __ubsan_handle_nonnull_return(void* data, void*) { RecordUbsanReport("nonnull-return", "return", reinterpret_cast<std::uintptr_t>(data), false); }
void APS5_VABI __ubsan_handle_nonnull_return_abort(void* data, void*) { RecordUbsanReport("nonnull-return", "return", reinterpret_cast<std::uintptr_t>(data), true); }
void APS5_VABI __ubsan_handle_nonnull_return_v1(void* data, void*) { RecordUbsanReport("nonnull-return", "return", reinterpret_cast<std::uintptr_t>(data), false); }
void APS5_VABI __ubsan_handle_nonnull_return_v1_abort(void* data, void*) { RecordUbsanReport("nonnull-return", "return", reinterpret_cast<std::uintptr_t>(data), true); }
void APS5_VABI __ubsan_handle_nullability_arg(void* data) { RecordUbsanReport("nullability-arg", "arg", reinterpret_cast<std::uintptr_t>(data), false); }
void APS5_VABI __ubsan_handle_nullability_arg_abort(void* data) { RecordUbsanReport("nullability-arg", "arg", reinterpret_cast<std::uintptr_t>(data), true); }
void APS5_VABI __ubsan_handle_nullability_return_v1(void* data, void*) { RecordUbsanReport("nullability-return", "return", reinterpret_cast<std::uintptr_t>(data), false); }
void APS5_VABI __ubsan_handle_nullability_return_v1_abort(void* data, void*) { RecordUbsanReport("nullability-return", "return", reinterpret_cast<std::uintptr_t>(data), true); }
void APS5_VABI __ubsan_handle_out_of_bounds(void*, std::uintptr_t index) { RecordUbsanReport("out-of-bounds", "[]", index, false); }
void APS5_VABI __ubsan_handle_out_of_bounds_abort(void*, std::uintptr_t index) { RecordUbsanReport("out-of-bounds", "[]", index, true); }
void APS5_VABI __ubsan_handle_pointer_overflow(void*, std::uintptr_t base, std::uintptr_t) { RecordUbsanReport("pointer-overflow", "ptr", base, false); }
void APS5_VABI __ubsan_handle_pointer_overflow_abort(void*, std::uintptr_t base, std::uintptr_t) { RecordUbsanReport("pointer-overflow", "ptr", base, true); }
void APS5_VABI __ubsan_handle_shift_out_of_bounds(void*, std::uintptr_t lhs, std::uintptr_t) { RecordUbsanReport("shift-out-of-bounds", "<<", lhs, false); }
void APS5_VABI __ubsan_handle_shift_out_of_bounds_abort(void*, std::uintptr_t lhs, std::uintptr_t) { RecordUbsanReport("shift-out-of-bounds", "<<", lhs, true); }
void APS5_VABI __ubsan_handle_sub_overflow(void*, std::uintptr_t lhs, std::uintptr_t) { RecordUbsanReport("signed-integer-overflow", "-", lhs, false); }
void APS5_VABI __ubsan_handle_sub_overflow_abort(void*, std::uintptr_t lhs, std::uintptr_t) { RecordUbsanReport("signed-integer-overflow", "-", lhs, true); }
void APS5_VABI __ubsan_handle_type_mismatch(void*, std::uintptr_t ptr) { RecordUbsanReport("type-mismatch", "load", ptr, false); }
void APS5_VABI __ubsan_handle_type_mismatch_abort(void*, std::uintptr_t ptr) { RecordUbsanReport("type-mismatch", "load", ptr, true); }
void APS5_VABI __ubsan_handle_type_mismatch_v1(void*, std::uintptr_t ptr) { RecordUbsanReport("type-mismatch", "load", ptr, false); }
void APS5_VABI __ubsan_handle_type_mismatch_v1_abort(void*, std::uintptr_t ptr) { RecordUbsanReport("type-mismatch", "load", ptr, true); }
void APS5_VABI __ubsan_handle_vla_bound_not_positive(void*, std::uintptr_t bound) { RecordUbsanReport("vla-bound-not-positive", "vla", bound, false); }
void APS5_VABI __ubsan_handle_vla_bound_not_positive_abort(void*, std::uintptr_t bound) { RecordUbsanReport("vla-bound-not-positive", "vla", bound, true); }

void* APS5_VABI __ubsan_vptr_type_cache() {
    return Runtime().vptrCache.data();
}

}
