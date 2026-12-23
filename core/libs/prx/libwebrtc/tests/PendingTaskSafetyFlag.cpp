#include "prx/libwebrtc/libwebrtc.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <stdexcept>
#include <unordered_map>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

std::unordered_map<void*, std::size_t> allocations;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "libwebrtc PendingTaskSafetyFlag check failed at line %u\n", location.line());
    std::abort();
}

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    auto* pointer = std::malloc(size);
    allocations.emplace(pointer, size);
    return pointer;
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    Require(allocations.erase(pointer) == 1);
    std::free(pointer);
}

void* APS5_VABI Calloc_nid_no_patch(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI Align_nid_no_patch(std::size_t, std::size_t size) { return Allocate_nid_no_patch(size); }
void* APS5_VABI Realign_nid_no_patch(void* pointer, std::size_t size, std::size_t) { return Reallocate_nid_no_patch(pointer, size); }
int APS5_VABI PosixAlign_nid_no_patch(void** pointer, std::size_t alignment, std::size_t size) {
    *pointer = Align_nid_no_patch(alignment, size);
    return *pointer ? 0 : 12;
}

template<typename TAction> void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    Require(false, location);
}

class GuardedPage {
public:
    GuardedPage() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size_ = info.dwPageSize;
        address_ = VirtualAlloc(nullptr, size_, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(address_ != nullptr);
#else
        size_ = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* mapped = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED);
        address_ = mapped;
#endif
    }
    ~GuardedPage() {
        if (!address_)
            return;
#ifdef _WIN32
        VirtualFree(address_, 0, MEM_RELEASE);
#else
        munmap(address_, size_);
#endif
    }
    template<typename T>
    T* As() const {
        return static_cast<T*>(address_);
    }
    void SetReadOnly() const {
#ifdef _WIN32
        DWORD prev = 0;
        Require(VirtualProtect(address_, size_, PAGE_READONLY, &prev) != 0);
#else
        Require(mprotect(address_, size_, PROT_READ) == 0);
#endif
    }
    void SetInaccessible() const {
#ifdef _WIN32
        DWORD prev = 0;
        Require(VirtualProtect(address_, size_, PAGE_NOACCESS, &prev) != 0);
#else
        Require(mprotect(address_, size_, PROT_NONE) == 0);
#endif
    }

private:
    void* address_ = nullptr;
    std::size_t size_ = 0;
};

void TestAlive() {
    GuardedPage page;
    auto* flag = page.As<WebRtcPendingTaskSafetyFlag>();
    *flag = WebRtcPendingTaskSafetyFlag{1, true};
    Require(_ZNK6webrtc21PendingTaskSafetyFlag5aliveEv_nid_postfix(flag));
    _ZN6webrtc21PendingTaskSafetyFlag11SetNotAliveEv_nid_postfix(flag);
    Require(!flag->alive);
    Require(flag->refCount == 1);
    Require(!_ZNK6webrtc21PendingTaskSafetyFlag5aliveEv_nid_postfix(flag));
    _ZN6webrtc21PendingTaskSafetyFlag11SetNotAliveEv_nid_postfix(flag);
    Require(!_ZNK6webrtc21PendingTaskSafetyFlag5aliveEv_nid_postfix(flag));
}

void TestCreate() {
    auto* sentinel = reinterpret_cast<WebRtcPendingTaskSafetyFlag*>(0x1);
    GuardedPage firstPage;
    auto* first = firstPage.As<WebRtcPendingTaskSafetyFlag*>();
    *first = sentinel;
    Require(_ZN6webrtc21PendingTaskSafetyFlag6CreateEv_nid_postfix(first) == first);
    Require(*first && *first != sentinel);
    Require(allocations.size() == 1);
    Require(allocations.at(*first) == sizeof(WebRtcPendingTaskSafetyFlag));
    Require((*first)->refCount == 1);
    Require((*first)->alive);
    Require(_ZNK6webrtc21PendingTaskSafetyFlag5aliveEv_nid_postfix(*first));

    GuardedPage secondPage;
    auto* second = secondPage.As<WebRtcPendingTaskSafetyFlag*>();
    *second = nullptr;
    _ZN6webrtc21PendingTaskSafetyFlag6CreateEv_nid_postfix(second);
    Require(*second && *second != *first);
    _ZN6webrtc21PendingTaskSafetyFlag11SetNotAliveEv_nid_postfix(*first);
    Require(!_ZNK6webrtc21PendingTaskSafetyFlag5aliveEv_nid_postfix(*first));
    Require(_ZNK6webrtc21PendingTaskSafetyFlag5aliveEv_nid_postfix(*second));
    Require((*second)->refCount == 1);

    _ZdlPv_nid_postfix(*first);
    _ZdlPv_nid_postfix(*second);
    Require(allocations.empty());
}

void TestNullFlag() {
    RequireInvalidArgument([] { _ZN6webrtc21PendingTaskSafetyFlag6CreateEv_nid_postfix(nullptr); });
    RequireInvalidArgument([] { _ZN6webrtc21PendingTaskSafetyFlag11SetNotAliveEv_nid_postfix(nullptr); });
    RequireInvalidArgument([] { _ZNK6webrtc21PendingTaskSafetyFlag5aliveEv_nid_postfix(nullptr); });
}

std::uintptr_t g_expectedHostWriteAddress = 0;
std::size_t g_expectedHostWriteSize = 0;
std::size_t g_expectedHostWriteHits = 0;

void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

void TestGuardedFlag() {
    GuardedPage guard;
    guard.SetInaccessible();
    RequireInvalidArgument([&] { _ZN6webrtc21PendingTaskSafetyFlag6CreateEv_nid_postfix(guard.As<WebRtcPendingTaskSafetyFlag*>()); });
    RequireInvalidArgument([&] { _ZN6webrtc21PendingTaskSafetyFlag11SetNotAliveEv_nid_postfix(guard.As<WebRtcPendingTaskSafetyFlag>()); });
    RequireInvalidArgument([&] { _ZNK6webrtc21PendingTaskSafetyFlag5aliveEv_nid_postfix(guard.As<const WebRtcPendingTaskSafetyFlag>()); });

    GuardedPage readOnly;
    readOnly.SetReadOnly();
    const ScopedHostWriteHook hook;
    g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnly.As<WebRtcPendingTaskSafetyFlag*>());
    g_expectedHostWriteSize = sizeof(WebRtcPendingTaskSafetyFlag*);
    g_expectedHostWriteHits = 0;
    errno = 71;
    RequireInvalidArgument([&] { _ZN6webrtc21PendingTaskSafetyFlag6CreateEv_nid_postfix(readOnly.As<WebRtcPendingTaskSafetyFlag*>()); });
    Require(g_expectedHostWriteHits == 1 && errno == 71);
}

}

int main() {
    void* api[10] = {reinterpret_cast<void*>(&Allocate_nid_no_patch), reinterpret_cast<void*>(&Free_nid_no_patch),
        reinterpret_cast<void*>(&Calloc_nid_no_patch), reinterpret_cast<void*>(&Reallocate_nid_no_patch),
        reinterpret_cast<void*>(&Align_nid_no_patch), reinterpret_cast<void*>(&Realign_nid_no_patch), reinterpret_cast<void*>(&PosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api);
    TestAlive();
    TestCreate();
    TestNullFlag();
    TestGuardedFlag();
    Require(allocations.empty());
    std::puts("libwebrtc PendingTaskSafetyFlag tests passed");
}
