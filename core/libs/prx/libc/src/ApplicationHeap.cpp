#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestErrno.hpp"
#include "prx/libc/include/GuestHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <limits>
#include <mutex>
#include <new>
#include <stdexcept>
#include <string>
#include <algorithm>

namespace {

using Allocate = void* (APS5_VABI *)(std::size_t);
using Free = void (APS5_VABI *)(void*);
using Reallocate = void* (APS5_VABI *)(void*, std::size_t);
using Calloc = void* (APS5_VABI *)(std::size_t, std::size_t);
using Align = void* (APS5_VABI *)(std::size_t, std::size_t);
using Realign = void* (APS5_VABI *)(void*, std::size_t, std::size_t);
using PosixAlign = int (APS5_VABI *)(void**, std::size_t, std::size_t);
using Initialize = void (APS5_VABI *)();
using Stats = int (APS5_VABI *)(void*);
using UsableSize = std::size_t (APS5_VABI *)(void*);

std::mutex heapMutex;
std::array<void*, 10> heapApi{};
std::atomic<const std::array<void*, 10>*> publishedApi{nullptr};
std::atomic<int> heapKind{0};
std::once_flag heapInitialization;
std::exception_ptr heapFailure;
Initialize heapFinalize = nullptr;
bool heapFinalized = false;
bool heapFinalizing = false;
thread_local bool heapCallbackActive = false;

void* APS5_VABI defaultAllocate(std::size_t bytes) { return GuestHeap::GuestHeapAllocate_nid_postfix(bytes); }
void APS5_VABI defaultFree(void* pointer) { GuestHeap::GuestHeapFree_nid_postfix(pointer); }
void* APS5_VABI defaultReallocate(void* pointer, std::size_t bytes) { return GuestHeap::GuestHeapReallocate_nid_postfix(pointer, bytes); }
void* APS5_VABI defaultCalloc(std::size_t count, std::size_t bytes) {
    if (bytes != 0 && count > std::numeric_limits<std::size_t>::max() / bytes) throw std::bad_alloc();
    auto* pointer = defaultAllocate(count * bytes);
    std::memset(pointer, 0, count * bytes);
    return pointer;
}
void* APS5_VABI defaultAlign(std::size_t alignment, std::size_t bytes) { return GuestHeap::GuestHeapAlign_nid_postfix(alignment, bytes); }
void* APS5_VABI defaultRealign(void* pointer, std::size_t bytes, std::size_t alignment) { return GuestHeap::GuestHeapRealign_nid_postfix(pointer, bytes, alignment); }
int APS5_VABI defaultPosixAlign(void** pointer, std::size_t alignment, std::size_t bytes) {
    if (pointer == nullptr || alignment < sizeof(void*) || (alignment & (alignment - 1)) != 0) return 22;
    try { *pointer = defaultAlign(alignment, bytes); return 0; }
    catch (const std::bad_alloc&) { return 12; }
    catch (const std::length_error&) { return 12; }
}

int APS5_VABI defaultStatsFast(void* stats) { return GuestHeap::GuestHeapStatsFast_nid_postfix(stats); }

std::array<void*, 10> defaultApi() {
    return {reinterpret_cast<void*>(defaultAllocate), reinterpret_cast<void*>(defaultFree),
        reinterpret_cast<void*>(defaultCalloc), reinterpret_cast<void*>(defaultReallocate),
        reinterpret_cast<void*>(defaultAlign), nullptr, reinterpret_cast<void*>(defaultPosixAlign),
        reinterpret_cast<void*>(defaultStatsFast), reinterpret_cast<void*>(defaultStatsFast)};
}

class CallbackScope {
public:
    CallbackScope() {
        if (heapCallbackActive) throw std::runtime_error("application heap: recursive libc allocator callback");
        heapCallbackActive = true;
    }
    ~CallbackScope() { heapCallbackActive = false; }
    CallbackScope(const CallbackScope&) = delete;
    CallbackScope& operator=(const CallbackScope&) = delete;
};

template<typename TValue>
TValue read(const void* pointer, std::size_t offset) {
    if (pointer == nullptr) throw std::invalid_argument("application heap: null metadata");
    TValue value;
    std::memcpy(&value, static_cast<const std::byte*>(pointer) + offset, sizeof(value));
    return value;
}

void ensureInitialized(std::unique_lock<std::mutex>& lock) {
    if (heapApi[0] != nullptr || heapFailure || heapFinalized || heapFinalizing) return;
    lock.unlock();
    ApplicationHeapInitialize_nid_no_patch(ApplicationProcessParameters_nid_no_patch());
    lock.lock();
}

template<typename TCallback>
TCallback callback(std::size_t index) {
    static_assert(sizeof(TCallback) == sizeof(void*));
    TCallback result;
    if (const auto* api = publishedApi.load(std::memory_order_acquire); api != nullptr && (*api)[index] != nullptr) {
        std::memcpy(&result, &(*api)[index], sizeof(result));
        return result;
    }
    std::unique_lock lock(heapMutex);
    ensureInitialized(lock);
    if (heapFailure) std::rethrow_exception(heapFailure);
    if (heapFinalized) throw std::runtime_error("application heap: allocator has been finalized");
    if (heapApi[index] == nullptr) throw std::runtime_error("application heap: allocator API is not registered");
    std::memcpy(&result, &heapApi[index], sizeof(result));
    return result;
}

void* requireAllocation(void* pointer) {
    if (pointer == nullptr) throw std::bad_alloc();
    return pointer;
}

void requireAlignment(std::size_t alignment) {
    if (alignment == 0 || (alignment & (alignment - 1)) != 0) throw std::invalid_argument("application heap: invalid alignment");
}

void finalize() {
    Initialize finalizeCallback = nullptr;
    {
        std::lock_guard lock(heapMutex);
        if (heapFinalized || heapFinalizing || heapFailure) return;
        heapFinalizing = true;
        finalizeCallback = heapFinalize;
        heapFinalize = nullptr;
    }
    struct FinalizeGuard {
        ~FinalizeGuard() {
            std::lock_guard lock(heapMutex);
            heapFinalized = true;
            heapFinalizing = false;
            publishedApi.store(nullptr, std::memory_order_release);
        }
    } guard;
    if (finalizeCallback != nullptr) finalizeCallback();
}

struct HeapFinalizerRegistration {
    HeapFinalizerRegistration() {
        if (std::atexit(finalize) != 0) std::terminate();
    }
};
const HeapFinalizerRegistration heapFinalizerRegistration;

}

void ApplicationHeapRegister_nid_no_patch(void* const* api) {
    if (api == nullptr) throw std::invalid_argument("application heap: null allocator API");
    std::array<void*, 10> replacement;
    std::memcpy(replacement.data(), api, sizeof(replacement));
    if (std::all_of(replacement.begin(), replacement.end(), [](const void* entry) { return entry == nullptr; })) {
        replacement = defaultApi();
    } else {
        for (std::size_t index = 0; index < 7; ++index) {
            if (replacement[index] == nullptr) throw std::invalid_argument("application heap: incomplete allocator API");
        }
    }
    std::lock_guard lock(heapMutex);
    if (heapFailure) std::rethrow_exception(heapFailure);
    if (heapFinalized) throw std::runtime_error("application heap: allocator has been finalized");
    if (heapApi[0] != nullptr && heapApi != replacement) throw std::runtime_error("application heap: cannot replace an active allocator");
    if (heapApi[0] == nullptr) heapApi = replacement;
    heapKind.store(replacement == defaultApi() ? 1 : 2, std::memory_order_release);
    publishedApi.store(&heapApi, std::memory_order_release);
}

bool ApplicationHeapDefault_nid_no_patch() {
    int kind = heapKind.load(std::memory_order_acquire);
    if (kind == 0) {
        std::unique_lock lock(heapMutex);
        ensureInitialized(lock);
        if (heapFailure) std::rethrow_exception(heapFailure);
        kind = heapKind.load(std::memory_order_acquire);
    }
    return kind == 1;
}

void ApplicationHeapInitialize_nid_no_patch(const void* processParameters) {
    std::call_once(heapInitialization, [processParameters] {
        try {
            if (processParameters == ApplicationEmptyProcessParameters_nid_no_patch()) {
                const std::array<void*, 10> none{};
                ApplicationHeapRegister_nid_no_patch(none.data());
                return;
            }
            if (read<std::uint64_t>(processParameters, 0) < 0x40 || read<std::uint32_t>(processParameters, 8) != 0x4942524f) throw std::runtime_error("application heap: invalid process parameters");
            const auto* libcParameters = read<const void*>(processParameters, 0x38);
            if (read<std::uint64_t>(libcParameters, 0) < 0x38) throw std::runtime_error("application heap: invalid libc parameters");
            const auto* replacement = read<const void*>(libcParameters, 0x30);
            if (read<std::uint64_t>(replacement, 0) != 0x78 || read<std::uint64_t>(replacement, 8) != 2) throw std::runtime_error("application heap: unsupported allocator replacement table");
            std::array<void*, 10> api;
            std::memcpy(api.data(), static_cast<const std::byte*>(replacement) + 0x20, sizeof(api));
            const bool replaced = std::any_of(api.begin(), api.end(), [](const void* entry) { return entry != nullptr; });
            if (replaced && ApplicationGuestHeapApi_nid_no_patch(api.data())) {
                ApplicationHeapRegister_nid_no_patch(api.data());
                return;
            }
            ApplicationHeapRegister_nid_no_patch(api.data());
            const auto initialize = read<Initialize>(replacement, 0x10);
            if (initialize != nullptr) initialize();
            {
                std::lock_guard lock(heapMutex);
                heapFinalize = read<Initialize>(replacement, 0x18);
            }
        } catch (...) {
            std::lock_guard lock(heapMutex);
            heapFailure = std::current_exception();
            heapFinalize = nullptr;
            heapKind.store(0, std::memory_order_release);
            publishedApi.store(nullptr, std::memory_order_release);
        }
    });
    std::lock_guard lock(heapMutex);
    if (heapFailure) std::rethrow_exception(heapFailure);
}

void ApplicationHeapEnsureInitialized_nid_no_patch() {
    std::unique_lock lock(heapMutex);
    ensureInitialized(lock);
    if (heapFailure) std::rethrow_exception(heapFailure);
}

void ApplicationHeapFinalize_nid_no_patch() {
    finalize();
}

void* ApplicationHeapAllocate_nid_no_patch(std::size_t bytes) {
    const auto allocate = callback<Allocate>(0);
    CallbackScope scope;
    return requireAllocation(allocate(bytes));
}

void ApplicationHeapFree_nid_no_patch(void* pointer) {
    if (pointer == nullptr) return;
    const auto free = callback<Free>(1);
    CallbackScope scope;
    free(pointer);
}

void* ApplicationHeapReallocate_nid_no_patch(void* pointer, std::size_t bytes) {
    if (bytes == 0 && pointer != nullptr && !ApplicationHeapDefault_nid_no_patch()) {
        ApplicationHeapFree_nid_no_patch(pointer);
        return nullptr;
    }
    const auto reallocate = callback<Reallocate>(3);
    CallbackScope scope;
    return requireAllocation(reallocate(pointer, bytes));
}

void* ApplicationHeapAlign_nid_no_patch(std::size_t alignment, std::size_t bytes) {
    requireAlignment(alignment);
    const auto align = callback<Align>(4);
    CallbackScope scope;
    void* pointer = requireAllocation(align(alignment, bytes));
    if (reinterpret_cast<std::uintptr_t>(pointer) % alignment != 0) throw std::runtime_error("application heap: allocator returned a misaligned pointer");
    return pointer;
}

extern "C" void* APS5_VABI scriptingGetMem_nid_postfix(std::size_t alignment, std::size_t bytes) {
    alignment = std::max<std::size_t>(alignment, 16);
    if ((alignment & (alignment - 1)) != 0) return nullptr;
    try {
        return GuestHeap::GuestHeapAlign_nid_postfix(alignment, bytes);
    } catch (const std::bad_alloc&) {
        return nullptr;
    } catch (const std::length_error&) {
        return nullptr;
    }
}

extern "C" void APS5_VABI scriptingFreeMem_nid_postfix(void* pointer) {
    GuestHeap::GuestHeapFree_nid_postfix(pointer);
}

void* ApplicationHeapRealign_nid_no_patch(void* pointer, std::size_t bytes, std::size_t alignment) {
    if (bytes == 0 && !ApplicationHeapDefault_nid_no_patch()) {
        if (pointer != nullptr) {
            ApplicationHeapFree_nid_no_patch(pointer);
            return nullptr;
        }
        if (alignment == 0 || (alignment & (alignment - 1)) != 0) {
            *__error_nid_postfix() = 22;
            return nullptr;
        }
    }
    requireAlignment(alignment);
    Realign realign;
    if (const auto* api = publishedApi.load(std::memory_order_acquire); api != nullptr) {
        if ((*api)[5] != nullptr) std::memcpy(&realign, &(*api)[5], sizeof(realign));
        else realign = defaultRealign;
    } else {
        std::unique_lock lock(heapMutex);
        ensureInitialized(lock);
        if (heapFailure) std::rethrow_exception(heapFailure);
        if (heapFinalized) throw std::runtime_error("application heap: allocator has been finalized");
        if (heapApi[0] == nullptr) throw std::runtime_error("application heap: allocator API is not registered");
        if (heapApi[5] != nullptr) std::memcpy(&realign, &heapApi[5], sizeof(realign));
        else realign = defaultRealign;
    }
    CallbackScope scope;
    void* result = requireAllocation(realign(pointer, bytes, alignment));
    if (reinterpret_cast<std::uintptr_t>(result) % alignment != 0) throw std::runtime_error("application heap: allocator returned a misaligned pointer");
    return result;
}

void* ApplicationHeapCalloc_nid_no_patch(std::size_t count, std::size_t bytes) {
    if (bytes != 0 && count > std::numeric_limits<std::size_t>::max() / bytes) throw std::length_error("application heap: calloc size overflow");
    const auto calloc = callback<Calloc>(2);
    CallbackScope scope;
    return requireAllocation(calloc(count, bytes));
}

int ApplicationHeapPosixAlign_nid_no_patch(void** pointer, std::size_t alignment, std::size_t bytes) {
    if (pointer == nullptr) throw std::invalid_argument("application heap: null allocation output");
    requireAlignment(alignment);
    if (alignment < sizeof(void*)) throw std::invalid_argument("application heap: invalid POSIX alignment");
    const auto align = callback<PosixAlign>(6);
    CallbackScope scope;
    void* result = nullptr;
    const int error = align(&result, alignment, bytes);
    if (error != 0) return error;
    if (result == nullptr && bytes == 0) {
        *pointer = nullptr;
        return 0;
    }
    requireAllocation(result);
    if (reinterpret_cast<std::uintptr_t>(result) % alignment != 0) throw std::runtime_error("application heap: allocator returned a misaligned pointer");
    *pointer = result;
    return 0;
}

namespace {

int callStats(std::size_t index, const char* name, void* stats) {
    Stats callback;
    if (const auto* api = publishedApi.load(std::memory_order_acquire); api != nullptr) {
        if ((*api)[index] == nullptr) throw std::runtime_error(std::string(name) + ": implemented only for an application allocator that provides it");
        std::memcpy(&callback, &(*api)[index], sizeof(callback));
    } else {
        std::unique_lock lock(heapMutex);
        ensureInitialized(lock);
        if (heapFailure) std::rethrow_exception(heapFailure);
        if (heapFinalized) throw std::runtime_error("application heap: allocator has been finalized");
        if (heapApi[0] == nullptr) throw std::runtime_error("application heap: allocator API is not registered");
        if (heapApi[index] == nullptr) throw std::runtime_error(std::string(name) + ": implemented only for an application allocator that provides it");
        std::memcpy(&callback, &heapApi[index], sizeof(callback));
    }
    CallbackScope scope;
    return callback(stats);
}

}

int ApplicationHeapStats_nid_no_patch(void* stats) {
    return callStats(7, "malloc_stats", stats);
}

int ApplicationHeapStatsFast_nid_no_patch(void* stats) {
    return callStats(8, "malloc_stats_fast", stats);
}

std::size_t ApplicationHeapUsableSize_nid_no_patch(void* pointer) {
    UsableSize usableSize = nullptr;
    const auto* api = publishedApi.load(std::memory_order_acquire);
    const int kind = api != nullptr ? heapKind.load(std::memory_order_acquire) : 0;
    if (api != nullptr && kind != 0) {
        if (kind != 1) {
            if ((*api)[9] == nullptr) throw std::runtime_error("malloc_usable_size: implemented only for an application allocator that provides it");
            std::memcpy(&usableSize, &(*api)[9], sizeof(usableSize));
        }
    } else {
        std::unique_lock lock(heapMutex);
        ensureInitialized(lock);
        if (heapFailure) std::rethrow_exception(heapFailure);
        if (heapFinalized) throw std::runtime_error("application heap: allocator has been finalized");
        if (heapApi[0] == nullptr) throw std::runtime_error("application heap: allocator API is not registered");
        if (heapApi != defaultApi()) {
            if (heapApi[9] == nullptr) throw std::runtime_error("malloc_usable_size: implemented only for an application allocator that provides it");
            std::memcpy(&usableSize, &heapApi[9], sizeof(usableSize));
        }
    }
    if (usableSize == nullptr) return GuestHeap::GuestHeapUsableSize_nid_postfix(pointer);
    CallbackScope scope;
    return usableSize(pointer);
}
