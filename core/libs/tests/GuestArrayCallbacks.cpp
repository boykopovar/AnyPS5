#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using ElementCallback = void (APS5_VABI *)(void*);
using CopyCallback = void (APS5_VABI *)(void*, void*);
using AllocateCallback = void* (APS5_VABI *)(std::size_t);
using FreeCallback = void (APS5_VABI *)(void*);
using SizedFreeCallback = void (APS5_VABI *)(void*, std::size_t);

namespace {

constexpr std::size_t Count = 4;
constexpr std::size_t ElementBytes = 16;
constexpr std::size_t Padding = 16;
constexpr std::size_t TotalBytes = Count * ElementBytes + Padding;
alignas(16) std::array<std::byte, TotalBytes> storage{};
alignas(16) std::array<std::byte, Count * ElementBytes> source{};
std::byte* destination = nullptr;
std::size_t constructed = 0;
std::size_t copied = 0;
std::size_t destroyed = 0;
std::size_t allocated = 0;
std::size_t freed = 0;
bool failAllocation = false;
bool failConstruct = false;
bool failCopy = false;
bool failDestroy = false;

unsigned heapAllocations = 0;
unsigned heapReleases = 0;
unsigned heapHandlerCalls = 0;
bool heapFailNext = false;
std::size_t heapLastBytes = 0;
void* heapLastAllocation = nullptr;
void* heapLastRelease = nullptr;

void* APS5_VABI HeapAllocate(std::size_t bytes) {
    ++heapAllocations;
    heapLastBytes = bytes;
    if (heapFailNext) {
        heapFailNext = false;
        return nullptr;
    }
    heapLastAllocation = std::malloc(bytes);
    return heapLastAllocation;
}

void APS5_VABI HeapRelease(void* pointer) {
    ++heapReleases;
    heapLastRelease = pointer;
    std::free(pointer);
}

void* APS5_VABI HeapCalloc(std::size_t count, std::size_t bytes) { return std::calloc(count, bytes); }
void* APS5_VABI HeapReallocate(void* pointer, std::size_t bytes) { return std::realloc(pointer, bytes); }
void* APS5_VABI HeapAlign(std::size_t, std::size_t bytes) { return std::malloc(bytes); }
void* APS5_VABI HeapRealign(void* pointer, std::size_t bytes, std::size_t) { return std::realloc(pointer, bytes); }
int APS5_VABI HeapPosixAlign(void** pointer, std::size_t, std::size_t bytes) {
    *pointer = std::malloc(bytes);
    return *pointer != nullptr ? 0 : 12;
}

void APS5_VABI HeapNewHandler() { ++heapHandlerCalls; }

void ResetHeap() {
    heapAllocations = heapReleases = heapHandlerCalls = 0;
    heapLastBytes = 0;
    heapLastAllocation = heapLastRelease = nullptr;
    heapFailNext = false;
}

void InitializeHeap() {
    std::array<void*, 10> api{};
    api[0] = reinterpret_cast<void*>(&HeapAllocate);
    api[1] = reinterpret_cast<void*>(&HeapRelease);
    api[2] = reinterpret_cast<void*>(&HeapCalloc);
    api[3] = reinterpret_cast<void*>(&HeapReallocate);
    api[4] = reinterpret_cast<void*>(&HeapAlign);
    api[5] = reinterpret_cast<void*>(&HeapRealign);
    api[6] = reinterpret_cast<void*>(&HeapPosixAlign);
    ApplicationHeapRegister_nid_no_patch(api.data());
}

void require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "%s\n", message);
    std::abort();
}

const std::byte* expectedSource = nullptr;

void reset(std::byte* first, const std::byte* expected = source.data()) {
    destination = first;
    expectedSource = expected;
    constructed = copied = destroyed = allocated = freed = 0;
    failAllocation = false;
    failConstruct = failCopy = failDestroy = false;
}

void APS5_VABI construct(void* pointer) {
    require(constructed < Count && pointer == destination + constructed * ElementBytes, "constructor received the wrong element");
    if (failConstruct && constructed == 2) throw 73;
    std::memset(pointer, static_cast<int>(++constructed), ElementBytes);
}

void APS5_VABI copy(void* target, void* original) {
    require(copied < Count && target == destination + copied * ElementBytes, "copy constructor received the wrong destination");
    require(original == expectedSource + copied * ElementBytes, "copy constructor received the wrong source");
    if (failCopy && copied == 2) throw 73;
    std::memcpy(target, original, ElementBytes);
    ++copied;
}

void APS5_VABI destroy(void* pointer) {
    const auto count = copied != 0 ? copied : constructed;
    require(destroyed < count && pointer == destination + (count - destroyed - 1) * ElementBytes, "destructor received the wrong element or order");
    require(*static_cast<std::byte*>(pointer) == std::byte(count - destroyed), "destructor received the wrong element contents");
    ++destroyed;
    if (failDestroy && destroyed == 1) throw 73;
}

void* APS5_VABI allocate(std::size_t bytes) {
    require(bytes == TotalBytes, "allocator received the wrong size");
    ++allocated;
    return failAllocation ? nullptr : storage.data();
}

void APS5_VABI release(void* pointer) {
    require(pointer == storage.data(), "deallocator received the wrong storage");
    require(destroyed == constructed, "deallocator ran before element destruction finished");
    ++freed;
}

void APS5_VABI releaseSized(void* pointer, std::size_t bytes) {
    require(bytes == TotalBytes, "sized deallocator received the wrong size");
    release(pointer);
}

void* splitReleased = nullptr;

void APS5_VABI releaseSplit(void* pointer) {
    splitReleased = pointer;
    ++freed;
}

void checkCookie(const void* array) {
    std::size_t count = 0;
    std::memcpy(&count, static_cast<const std::byte*>(array) - sizeof(count), sizeof(count));
    require(count == Count, "array cookie has the wrong count");
}

void checkElements() {
    reset(source.data());
    __cxa_vec_ctor_nid_postfix(source.data(), Count, ElementBytes, construct, destroy);

    require(constructed == Count, "constructor count is wrong");
    __cxa_vec_dtor_nid_postfix(source.data(), Count, ElementBytes, destroy);

    require(destroyed == Count, "destructor count is wrong");
    reset(storage.data());
    __cxa_vec_cctor_nid_postfix(storage.data(), source.data(), Count, ElementBytes, copy, destroy);

    require(copied == Count && std::memcmp(storage.data(), source.data(), source.size()) == 0, "copy construction failed");
    __cxa_vec_cleanup_nid_postfix(storage.data(), Count, ElementBytes, destroy);

    require(destroyed == Count, "cleanup count is wrong");
    __cxa_vec_ctor_nid_postfix(nullptr, Count, ElementBytes, nullptr, nullptr);
    __cxa_vec_cctor_nid_postfix(nullptr, nullptr, Count, ElementBytes, nullptr, nullptr);
    __cxa_vec_dtor_nid_postfix(nullptr, Count, ElementBytes, nullptr);
    __cxa_vec_cleanup_nid_postfix(nullptr, Count, ElementBytes, nullptr);

}

void checkAllocation(bool sized) {
    reset(storage.data() + Padding);
    void* array = sized
        ? __cxa_vec_new3_nid_postfix(Count, ElementBytes, Padding, construct, destroy, allocate, releaseSized)
        : __cxa_vec_new2_nid_postfix(Count, ElementBytes, Padding, construct, destroy, allocate, release);

    require(array == destination && constructed == Count && allocated == 1, "array allocation failed");
    checkCookie(array);
    if (sized) __cxa_vec_delete3_nid_postfix(array, ElementBytes, Padding, destroy, releaseSized);
    else __cxa_vec_delete2_nid_postfix(array, ElementBytes, Padding, destroy, release);
    require(destroyed == Count && freed == 1, "array deletion failed");
    reset(storage.data() + Padding);
    failAllocation = true;
    array = sized
        ? __cxa_vec_new3_nid_postfix(Count, ElementBytes, Padding, construct, destroy, allocate, releaseSized)
        : __cxa_vec_new2_nid_postfix(Count, ElementBytes, Padding, construct, destroy, allocate, release);

    require(array == nullptr && allocated == 1 && constructed == 0 && freed == 0, "failed allocation invoked element callbacks");
    if (sized) __cxa_vec_delete3_nid_postfix(nullptr, ElementBytes, Padding, destroy, releaseSized);
    else __cxa_vec_delete2_nid_postfix(nullptr, ElementBytes, Padding, destroy, release);
    require(freed == 0, "null array invoked deallocation");
}

void checkDefaultAllocation() {
    ResetHeap();
    void* control = _Znam_nid_postfix(TotalBytes);
    require(control == heapLastAllocation && heapAllocations == 1 && heapLastBytes == TotalBytes, "guest operator new control reaches replacement allocator");
    _ZdaPv_nid_postfix(control);
    require(heapReleases == 1 && heapLastRelease == control, "guest operator delete control reaches replacement deallocator");
    ResetHeap();
    void* array = __cxa_vec_new_nid_postfix(Count, ElementBytes, Padding, nullptr, nullptr);
    require(array != nullptr, "default array returned a nonnull block");
    checkCookie(array);
    std::fprintf(stderr, "array guest heap stage=default_new qualified=1 heapAllocations=%u expectedBytes=%zu actualBytes=%zu\n", heapAllocations, TotalBytes, heapLastBytes);
    require(heapAllocations == 1 && heapLastBytes == TotalBytes, "default array uses the application allocator");
    require(array == static_cast<std::byte*>(heapLastAllocation) + Padding, "default array returns guest allocation after cookie");
    checkCookie(array);
    reset(static_cast<std::byte*>(array));
    __cxa_vec_ctor_nid_postfix(array, Count, ElementBytes, construct, destroy);
    __cxa_vec_delete_nid_postfix(array, ElementBytes, Padding, destroy);
    require(constructed == Count && destroyed == Count, "default array deletion failed");
    require(heapReleases == 1 && heapLastRelease == heapLastAllocation, "default array uses the application deallocator");
    __cxa_vec_delete_nid_postfix(nullptr, ElementBytes, Padding, destroy);
    require(heapReleases == 1, "null default array does not deallocate");

    ResetHeap();
    array = __cxa_vec_new_nid_postfix(0, ElementBytes, 0, nullptr, nullptr);
    require(array == heapLastAllocation && heapAllocations == 1 && heapLastBytes == 1, "empty default array uses operator new zero normalization");
    __cxa_vec_delete_nid_postfix(array, ElementBytes, 0, nullptr);
    require(heapReleases == 1 && heapLastRelease == heapLastAllocation, "empty default array uses application deallocation");

    ResetHeap();
    heapFailNext = true;
    const auto oldHandler = _ZSt15set_new_handlerPFvvE_nid_postfix(HeapNewHandler);
    array = __cxa_vec_new_nid_postfix(Count, ElementBytes, Padding, nullptr, nullptr);
    _ZSt15set_new_handlerPFvvE_nid_postfix(oldHandler);
    require(heapAllocations == 2 && heapHandlerCalls == 1, "default array retries through the guest new handler");
    __cxa_vec_delete_nid_postfix(array, ElementBytes, Padding, nullptr);
    require(heapReleases == 1, "retried default array is released once");
}

template<typename TAction>
void expectException(TAction action) {
    bool caught = false;
    try { action(); }
    catch (int value) { require(value == 73, "callback exception changed"); caught = true; }
    require(caught, "callback exception was swallowed");
}

void checkRollback(bool sized) {
    reset(storage.data() + Padding);
    failConstruct = true;
    expectException([&] {
        if (sized) __cxa_vec_new3_nid_postfix(Count, ElementBytes, Padding, construct, destroy, allocate, releaseSized);
        else __cxa_vec_new2_nid_postfix(Count, ElementBytes, Padding, construct, destroy, allocate, release);
    });
    require(constructed == 2 && destroyed == 2 && allocated == 1 && freed == 1, "constructor rollback failed");
    reset(storage.data() + Padding);
    void* array = sized
        ? __cxa_vec_new3_nid_postfix(Count, ElementBytes, Padding, construct, destroy, allocate, releaseSized)
        : __cxa_vec_new2_nid_postfix(Count, ElementBytes, Padding, construct, destroy, allocate, release);

    failDestroy = true;
    expectException([&] {
        if (sized) __cxa_vec_delete3_nid_postfix(array, ElementBytes, Padding, destroy, releaseSized);
        else __cxa_vec_delete2_nid_postfix(array, ElementBytes, Padding, destroy, release);
    });
    require(constructed == Count && destroyed == Count && allocated == 1 && freed == 1, "destructor rollback failed");
}

void APS5_VABI ConstructDefault(void* pointer) {
    if (constructed == 0) destination = static_cast<std::byte*>(pointer);
    construct(pointer);
}

void checkDefaultRollback() {
    ResetHeap();
    reset(nullptr);
    failConstruct = true;
    expectException([] {
        __cxa_vec_new_nid_postfix(Count, ElementBytes, Padding,
            ConstructDefault, destroy);
    });
    require(constructed == 2 && destroyed == 2 && heapAllocations == 1 && heapReleases == 1, "default constructor failure frees the guest block");

    ResetHeap();
    void* array = __cxa_vec_new_nid_postfix(Count, ElementBytes, Padding, nullptr, nullptr);
    reset(static_cast<std::byte*>(array));
    __cxa_vec_ctor_nid_postfix(array, Count, ElementBytes, construct, destroy);
    failDestroy = true;
    expectException([&] { __cxa_vec_delete_nid_postfix(array, ElementBytes, Padding, destroy); });
    require(destroyed == Count && heapAllocations == 1 && heapReleases == 1, "default destructor failure frees the guest block");
}

void checkCopyRollback() {
    reset(storage.data());
    failCopy = true;
    expectException([] {
        __cxa_vec_cctor_nid_postfix(storage.data(), source.data(), Count, ElementBytes, copy, destroy);

    });
    require(copied == 2 && destroyed == 2, "copy constructor rollback failed");
}

template<typename TAction>
void requireInvalidArgument(TAction action, const char* message) {
    try { action(); }
    catch (const std::invalid_argument&) { return; }
    require(false, message);
}

void checkGuestPointers() {
    reset(storage.data());
    void* unmapped = reinterpret_cast<void*>(static_cast<std::uintptr_t>(1));
    errno = 43;
    requireInvalidArgument([&] { __cxa_vec_cctor_nid_postfix(unmapped, source.data(), Count, ElementBytes, copy, destroy); }, "unmapped destination");
    require(errno == 43, "unmapped destination preserves errno");
    require(copied == 0 && destroyed == 0, "unmapped destination invoked callbacks");

    reset(storage.data());
    errno = 44;
    requireInvalidArgument([&] { __cxa_vec_cctor_nid_postfix(storage.data(), unmapped, Count, ElementBytes, copy, destroy); }, "unmapped source");
    require(errno == 44, "unmapped source preserves errno");
    require(copied == 0 && destroyed == 0, "unmapped source invoked callbacks");

#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = static_cast<std::size_t>(info.dwPageSize);
    auto* roPage = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    require(roPage != nullptr, "readonly allocation");
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* roPage = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    require(roPage != MAP_FAILED, "readonly allocation");
#endif

    std::memset(roPage, 0x5A, page * 2);
    auto* roDestination = roPage;
#ifdef _WIN32
    DWORD previous = 0;
    require(VirtualProtect(roPage, page * 2, PAGE_READONLY, &previous) != 0, "readonly protection");
#else
    require(mprotect(roPage, page * 2, PROT_READ) == 0, "readonly protection");
#endif

    reset(storage.data());
    errno = 45;
    requireInvalidArgument([&] { __cxa_vec_cctor_nid_postfix(roDestination, source.data(), Count, ElementBytes, copy, destroy); }, "read-only destination");
    require(errno == 45, "read-only destination preserves errno");
    require(copied == 0 && destroyed == 0, "read-only destination invoked callbacks");

    reset(storage.data(), reinterpret_cast<const std::byte*>(roPage));
    __cxa_vec_cctor_nid_postfix(storage.data(), roPage, Count, ElementBytes, copy, destroy);
    require(copied == Count && destroyed == 0, "read-only source copies");
    for (std::size_t i = 0; i < Count * ElementBytes; ++i) {
        require(storage[i] == std::byte{0x5A}, "read-only source bytes");
    }

#ifdef _WIN32
    require(VirtualProtect(roPage + page, page, PAGE_NOACCESS, &previous) != 0, "noaccess protection");
#else
    require(mprotect(roPage + page, page, PROT_NONE) == 0, "noaccess protection");
#endif

    reset(storage.data());
    errno = 49;
    requireInvalidArgument([&] { __cxa_vec_cctor_nid_postfix(storage.data(), roPage + page, Count, ElementBytes, copy, destroy); }, "no-access source");
    require(errno == 49, "no-access source preserves errno");
    require(copied == 0 && destroyed == 0, "no-access source invoked callbacks");

    reset(storage.data());
    errno = 50;
    requireInvalidArgument([&] { __cxa_vec_cctor_nid_postfix(storage.data(), roPage + page - 16, Count, ElementBytes, copy, destroy); }, "cross-page no-access source");
    require(errno == 50, "cross-page no-access source preserves errno");
    require(copied == 0 && destroyed == 0, "cross-page no-access source invoked callbacks");

    reset(storage.data());
    errno = 46;
    requireInvalidArgument([&] { __cxa_vec_cctor_nid_postfix(nullptr, source.data(), Count, ElementBytes, copy, destroy); }, "null destination");
    require(errno == 46, "null destination preserves errno");
    require(copied == 0 && destroyed == 0, "null destination invoked callbacks");

    reset(storage.data());
    errno = 47;
    requireInvalidArgument([&] { __cxa_vec_cctor_nid_postfix(storage.data(), nullptr, Count, ElementBytes, copy, destroy); }, "null source");
    require(errno == 47, "null source preserves errno");
    require(copied == 0 && destroyed == 0, "null source invoked callbacks");

    reset(storage.data());
    errno = 48;
    const std::size_t wrappedCount = std::numeric_limits<std::size_t>::max() / 2 + 1;
    requireInvalidArgument([&] { __cxa_vec_cctor_nid_postfix(storage.data(), source.data(), wrappedCount, 2, copy, destroy); }, "wrapped range");
    require(errno == 48, "wrapped range preserves errno");
    require(copied == 0 && destroyed == 0, "wrapped range invoked callbacks");

    using UnaryCallback = void (APS5_VABI*)(void*);
    using CopyCallback = void (APS5_VABI*)(void*, void*);
    using AllocCallback = void* (APS5_VABI*)(std::size_t);
    using DeallocSizedCallback = void (APS5_VABI*)(void*, std::size_t);
    auto* nonExecUnary = reinterpret_cast<UnaryCallback>(roPage);
    auto* nonExecCopy = reinterpret_cast<CopyCallback>(roPage);
    auto* nonExecAlloc = reinterpret_cast<AllocCallback>(roPage);
    auto* nonExecDeallocSized = reinterpret_cast<DeallocSizedCallback>(roPage);

    reset(storage.data());
    errno = 51;
    requireInvalidArgument([&] { __cxa_vec_delete_nid_postfix(roPage + page + Padding, ElementBytes, Padding, destroy); }, "delete guarded cookie");
    requireInvalidArgument([&] { __cxa_vec_delete_nid_postfix(reinterpret_cast<void*>(std::uintptr_t{4}), ElementBytes, Padding, destroy); }, "delete underflow cookie");
    requireInvalidArgument([&] { __cxa_vec_delete2_nid_postfix(roPage + page + Padding, ElementBytes, Padding, destroy, release); }, "delete2 guarded cookie");
    requireInvalidArgument([&] { __cxa_vec_delete2_nid_postfix(storage.data() + Padding, ElementBytes, Padding, destroy, nonExecUnary); }, "delete2 non-exec dealloc");
    requireInvalidArgument([&] { __cxa_vec_delete3_nid_postfix(storage.data() + Padding, ElementBytes, Padding, destroy, nonExecDeallocSized); }, "delete3 non-exec dealloc");
    requireInvalidArgument([&] { __cxa_vec_ctor_nid_postfix(roPage + page, Count, ElementBytes, construct, destroy); }, "ctor no-access array");
    requireInvalidArgument([&] { __cxa_vec_ctor_nid_postfix(roDestination, Count, ElementBytes, construct, destroy); }, "ctor read-only array");
    requireInvalidArgument([&] { __cxa_vec_ctor_nid_postfix(storage.data(), Count, ElementBytes, nonExecUnary, destroy); }, "ctor non-exec construct");
    requireInvalidArgument([&] { __cxa_vec_ctor_nid_postfix(storage.data(), Count, ElementBytes, construct, nonExecUnary); }, "ctor non-exec destroy");
    requireInvalidArgument([&] { __cxa_vec_cctor_nid_postfix(storage.data(), source.data(), Count, ElementBytes, nonExecCopy, destroy); }, "cctor non-exec copy");
    requireInvalidArgument([&] { __cxa_vec_cctor_nid_postfix(storage.data(), source.data(), Count, ElementBytes, copy, nonExecUnary); }, "cctor non-exec destroy");
    requireInvalidArgument([&] { __cxa_vec_dtor_nid_postfix(roPage + page, Count, ElementBytes, destroy); }, "dtor no-access array");
    requireInvalidArgument([&] { __cxa_vec_dtor_nid_postfix(roDestination, Count, ElementBytes, destroy); }, "dtor read-only array");
    requireInvalidArgument([&] { __cxa_vec_dtor_nid_postfix(storage.data(), Count, ElementBytes, nonExecUnary); }, "dtor non-exec destroy");
    requireInvalidArgument([&] { __cxa_vec_cleanup_nid_postfix(roPage + page, Count, ElementBytes, destroy); }, "cleanup no-access array");
    requireInvalidArgument([&] { __cxa_vec_cleanup_nid_postfix(storage.data(), Count, ElementBytes, nonExecUnary); }, "cleanup non-exec destroy");
    requireInvalidArgument([&] { (void)__cxa_vec_new2_nid_postfix(Count, ElementBytes, Padding, construct, destroy, nonExecAlloc, release); }, "new2 non-exec alloc");
    requireInvalidArgument([&] { (void)__cxa_vec_new2_nid_postfix(Count, ElementBytes, Padding, construct, destroy, allocate, nonExecUnary); }, "new2 non-exec dealloc");
    requireInvalidArgument([&] { (void)__cxa_vec_new3_nid_postfix(Count, ElementBytes, Padding, construct, destroy, allocate, nonExecDeallocSized); }, "new3 non-exec dealloc");
    require(errno == 51 && constructed == 0 && copied == 0 && destroyed == 0 && allocated == 0 && freed == 0, "callback and delete pointer rejections preserve state and errno");

#ifdef _WIN32
    require(VirtualFree(roPage, 0, MEM_RELEASE) != 0, "readonly release");
#else
    require(munmap(roPage, page * 2) == 0, "readonly release");
#endif

#ifdef _WIN32
    auto* splitPadding = static_cast<unsigned char*>(VirtualAlloc(nullptr, page * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    require(splitPadding != nullptr, "split padding allocation");
    require(VirtualProtect(splitPadding, page, PAGE_NOACCESS, &previous) != 0, "split padding guard");
#else
    auto* splitPadding = static_cast<unsigned char*>(mmap(nullptr, page * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    require(splitPadding != MAP_FAILED, "split padding allocation");
    require(mprotect(splitPadding, page, PROT_NONE) == 0, "split padding guard");
#endif
    const std::size_t largePadding = page + Padding;
    unsigned char* splitArray = splitPadding + largePadding;
    std::size_t splitCount = Count;
    std::memcpy(splitArray - sizeof(splitCount), &splitCount, sizeof(splitCount));
    splitReleased = nullptr;
    reset(reinterpret_cast<std::byte*>(splitArray));
    __cxa_vec_ctor_nid_postfix(splitArray, Count, ElementBytes, construct, destroy);
    __cxa_vec_delete2_nid_postfix(splitArray, ElementBytes, largePadding, destroy, releaseSplit);
    require(destroyed == Count && freed == 1 && splitReleased == splitPadding, "delete allows guarded unused padding before readable count cookie");
#ifdef _WIN32
    require(VirtualFree(splitPadding, 0, MEM_RELEASE) != 0, "split padding release");
#else
    require(munmap(splitPadding, page * 2) == 0, "split padding release");
#endif

    reset(storage.data());
    __cxa_vec_cctor_nid_postfix(storage.data(), source.data(), Count, ElementBytes, copy, destroy);
    require(copied == Count && std::memcmp(storage.data(), source.data(), source.size()) == 0, "valid guest buffers still copy");
}

std::uintptr_t hostWriteHookAddress = 0;
std::size_t hostWriteHookBytes = 0;
unsigned hostWriteHookCalls = 0;

void RecordHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    hostWriteHookAddress = address;
    hostWriteHookBytes = bytes;
    ++hostWriteHookCalls;
    errno = 91;
}

void NoopReadTrapResolver(std::uintptr_t, std::uintptr_t) {}

void RecordWrittenRange(void* context, std::uintptr_t begin, std::uintptr_t end) {
    auto* writtenBytes = static_cast<std::size_t*>(context);
    if (end > begin) *writtenBytes += static_cast<std::size_t>(end - begin);
}

unsigned char* watchedArray = nullptr;
std::size_t watchedPageSize = 0;
bool readTrapProbed = false;
bool readTrapBlockedInCallback = false;

void APS5_VABI ConstructWatched(void* pointer) {
    if (readTrapProbed) {
        if (!GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedArray), watchedPageSize)) {
            readTrapBlockedInCallback = true;
        } else {
            GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedArray), watchedPageSize);
        }
    }
    construct(pointer);
}

void APS5_VABI CopyWatched(void* target, void* original) {
    if (readTrapProbed) {
        if (!GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedArray), watchedPageSize)) {
            readTrapBlockedInCallback = true;
        } else {
            GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedArray), watchedPageSize);
        }
    }
    copy(target, original);
}

void APS5_VABI DestroyWatched(void* pointer) {
    if (readTrapProbed) {
        if (!GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedArray), watchedPageSize)) {
            readTrapBlockedInCallback = true;
        } else {
            GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(reinterpret_cast<std::uintptr_t>(watchedArray), watchedPageSize);
        }
    }
    *static_cast<unsigned char*>(pointer) = 0xEE;
    ++destroyed;
}

void checkWriteWatch() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    const std::size_t page = static_cast<std::size_t>(info.dwPageSize);
    auto* region = static_cast<unsigned char*>(VirtualAlloc(nullptr, page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    require(region != nullptr, "write-watch allocation");
#else
    const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* region = static_cast<unsigned char*>(mmap(nullptr, page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    require(region != MAP_FAILED, "write-watch allocation");
#endif
    watchedArray = region;
    watchedPageSize = page;

    hostWriteHookAddress = 0;
    hostWriteHookBytes = 0;
    hostWriteHookCalls = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(RecordHostWriteHook);

    const bool watched = GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix();
    if (watched) {
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(region, page);
        std::size_t initialWritten = 0;
        require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page, RecordWrittenRange, &initialWritten),
            "initial write-watch collect");
        readTrapProbed = GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(NoopReadTrapResolver) &&
            GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page);
        if (readTrapProbed) {
            GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page);
        }
    } else {
        readTrapProbed = false;
    }

    reset(reinterpret_cast<std::byte*>(region));
    readTrapBlockedInCallback = false;
    errno = 52;
    __cxa_vec_ctor_nid_postfix(region, Count, ElementBytes, ConstructWatched, DestroyWatched);
    require(errno == 52, "ctor preserves errno across HostWrite hook");
    require(hostWriteHookCalls == 1 && hostWriteHookAddress == reinterpret_cast<std::uintptr_t>(region) && hostWriteHookBytes == Count * ElementBytes,
        "ctor opens HostWrite over exact array range");
    if (readTrapProbed) {
        require(readTrapBlockedInCallback, "ctor keeps HostWrite active during construct callbacks");
        require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page),
            "ctor releases HostWrite after return");
        GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page);
    }
    if (watched) {
        std::size_t written = 0;
        require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page, RecordWrittenRange, &written),
            "ctor write-watch collect");
        require(written >= page, "ctor callback writes tracked by write-watch");
    }

    reset(reinterpret_cast<std::byte*>(region));
    readTrapBlockedInCallback = false;
    errno = 53;
    __cxa_vec_cctor_nid_postfix(region, source.data(), Count, ElementBytes, CopyWatched, DestroyWatched);
    require(errno == 53, "cctor preserves errno across HostWrite hook");
    if (readTrapProbed) {
        require(readTrapBlockedInCallback, "cctor keeps HostWrite active during copy callbacks");
        require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page),
            "cctor releases HostWrite after return");
        GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page);
    }
    if (watched) {
        std::size_t written = 0;
        require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page, RecordWrittenRange, &written),
            "cctor write-watch collect");
        require(written >= page, "cctor callback writes tracked by write-watch");
    }

    reset(reinterpret_cast<std::byte*>(region));
    readTrapBlockedInCallback = false;
    errno = 54;
    __cxa_vec_dtor_nid_postfix(region, Count, ElementBytes, DestroyWatched);
    require(errno == 54 && destroyed == Count, "dtor preserves errno across HostWrite hook");
    if (readTrapProbed) {
        require(readTrapBlockedInCallback, "dtor keeps HostWrite active during destroy callbacks");
        require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page),
            "dtor releases HostWrite after return");
        GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page);
    }
    if (watched) {
        std::size_t written = 0;
        require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page, RecordWrittenRange, &written),
            "dtor write-watch collect");
        require(written >= page, "dtor callback writes tracked by write-watch");
    }

    reset(reinterpret_cast<std::byte*>(region));
    readTrapBlockedInCallback = false;
    errno = 55;
    __cxa_vec_cleanup_nid_postfix(region, Count, ElementBytes, DestroyWatched);
    require(errno == 55 && destroyed == Count, "cleanup preserves errno across HostWrite hook");
    if (readTrapProbed) {
        require(readTrapBlockedInCallback, "cleanup keeps HostWrite active during cleanup callbacks");
        require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page),
            "cleanup releases HostWrite after return");
        GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page);
    }
    if (watched) {
        std::size_t written = 0;
        require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(reinterpret_cast<std::uintptr_t>(region), page, RecordWrittenRange, &written),
            "cleanup write-watch collect");
        require(written >= page, "cleanup callback writes tracked by write-watch");
    }

    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    if (readTrapProbed) GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(nullptr);
    if (watched) require(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(region, page), "write-watch unregister");
    watchedArray = nullptr;
    watchedPageSize = 0;
#ifdef _WIN32
    require(VirtualFree(region, 0, MEM_RELEASE) != 0, "write-watch release");
#else
    require(munmap(region, page) == 0, "write-watch release");
#endif
}

}

int main() {
    InitializeHeap();
    checkElements();
    checkAllocation(false);
    checkAllocation(true);
    checkDefaultAllocation();
    checkRollback(false);
    checkRollback(true);
    checkCopyRollback();
    checkGuestPointers();
    checkWriteWatch();
    checkDefaultRollback();
    std::puts("guest array callback arguments and lifecycle: PASS");
}
