#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/ThreadLifecycle.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string_view>
#include <process.h>
#include <windows.h>

static constexpr int SCE_OK = 0;
static constexpr std::size_t STACK_BYTES = 1u << 20;
static constexpr std::size_t LARGE_STACK_BYTES = 48u << 20;
static constexpr int KEPT_THREADS = 64;
static constexpr int THREADS = KEPT_THREADS + 16;
static constexpr ULONGLONG LIMIT_MS = 10000;

struct EndedStack {
    std::uintptr_t* marker = nullptr;
};

static std::atomic<DWORD> endingThread{0};
static std::atomic<DWORD> threadWithoutHeap{0};
static std::atomic<int> endingsWithoutHeap{0};
static std::atomic<int> refusedExitStacks{0};
static std::atomic<int> refusedThreads{0};
static std::atomic<bool> holdEviction{false};
static std::atomic<bool> evicting{false};
static std::atomic<bool> creationRefused{false};
static std::atomic<bool> createdDuringEviction{false};
static std::atomic<DWORD> refusedCreator{0};
static std::atomic<bool> creatorArrived{false};
static std::atomic<LPVOID> refusedRelease{nullptr};
static std::atomic<bool> releaseRefused{false};
static std::atomic<bool> errorOutputHeld{false};
static std::atomic<bool> threadsEnded{false};
static std::atomic<bool> endedBeforeReport{false};

#define Require(value) do { if (!(value)) { std::fprintf(stderr, "WindowsEndedStackFailures failed at line %d\n", __LINE__); std::_Exit(1); } } while (false)

static bool Await(const std::atomic<bool>& flag, ULONGLONG milliseconds) {
    for (const auto end = GetTickCount64() + milliseconds; !flag.load() && GetTickCount64() < end;) Sleep(1);
    return flag.load();
}

static void AllowHeap() {
    DWORD current = GetCurrentThreadId();
    threadWithoutHeap.compare_exchange_strong(current, 0);
}

static void* AllocateHeap(std::size_t bytes) {
    if (threadWithoutHeap.load() == GetCurrentThreadId()) throw std::bad_alloc();
    return ::operator new(bytes);
}

static LPVOID WINAPI AllocatePages(LPVOID address, SIZE_T bytes, DWORD type, DWORD protection) {
    if (endingThread.load() == GetCurrentThreadId()) {
        if (refusedExitStacks.load() != 0) {
            refusedExitStacks.fetch_sub(1);
            SetLastError(ERROR_COMMITMENT_LIMIT);
            return nullptr;
        }
        endingsWithoutHeap.fetch_add(1);
        threadWithoutHeap.store(GetCurrentThreadId());
    }
    return VirtualAlloc(address, bytes, type, protection);
}

static BOOL WINAPI FreePages(LPVOID address, SIZE_T bytes, DWORD type) {
    if (LPVOID refused = address; type == MEM_RELEASE && address != nullptr && refusedRelease.compare_exchange_strong(refused, nullptr)) {
        releaseRefused.store(true);
        SetLastError(ERROR_INVALID_ADDRESS);
        return FALSE;
    }
    if (type != MEM_RELEASE || !holdEviction.exchange(false)) return VirtualFree(address, bytes, type);
    creationRefused.store(false);
    creatorArrived.store(false);
    evicting.store(true);
    Require(Await(creationRefused, LIMIT_MS) && Await(creatorArrived, LIMIT_MS));
    const BOOL freed = VirtualFree(address, bytes, type);
    evicting.store(false);
    return freed;
}

static void WINAPI AcquireLock(PSRWLOCK lock) {
    if (refusedCreator.load() == GetCurrentThreadId()) {
        if (TryAcquireSRWLockExclusive(lock)) return;
        creatorArrived.store(true);
    }
    AcquireSRWLockExclusive(lock);
}

static std::uintptr_t CreateHostThread(void* security, unsigned stackBytes, _beginthreadex_proc_type entry, void* argument, unsigned flags, unsigned* id) {
    if (refusedThreads.load() != 0) {
        refusedThreads.fetch_sub(1);
        threadWithoutHeap.store(GetCurrentThreadId());
        refusedCreator.store(GetCurrentThreadId());
        creationRefused.store(true);
        errno = EAGAIN;
        return 0;
    }
    AllowHeap();
    refusedCreator.store(0);
    if (evicting.load()) createdDuringEviction.store(true);
    creatorArrived.store(true);
    return _beginthreadex(security, stackBytes, entry, argument, flags, id);
}

static void EndHostThread(unsigned result) {
    AllowHeap();
    _endthreadex(result);
}

static void ReplaceKernelImport(std::string_view name, const void* replacement) {
    auto* base = reinterpret_cast<unsigned char*>(GetModuleHandleW(L"libkernel.prx"));
    Require(base != nullptr);
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto* import = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; import->Name != 0; ++import) {
        const auto* lookup = reinterpret_cast<const IMAGE_THUNK_DATA*>(base + import->OriginalFirstThunk);
        auto* slot = reinterpret_cast<IMAGE_THUNK_DATA*>(base + import->FirstThunk);
        for (; lookup->u1.AddressOfData != 0; ++lookup, ++slot) {
            if (IMAGE_SNAP_BY_ORDINAL(lookup->u1.Ordinal)) continue;
            if (name != reinterpret_cast<const IMAGE_IMPORT_BY_NAME*>(base + lookup->u1.AddressOfData)->Name) continue;
            DWORD protection = 0;
            Require(VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &protection));
            slot->u1.Function = reinterpret_cast<ULONG_PTR>(replacement);
            Require(VirtualProtect(slot, sizeof(*slot), protection, &protection));
            return;
        }
    }
    Require(false);
}

static void* APS5_VABI MarkStack(void* opaque) {
    auto& ended = *static_cast<EndedStack*>(opaque);
    ended.marker = reinterpret_cast<std::uintptr_t*>(reinterpret_cast<std::uintptr_t>(__builtin_frame_address(0)) - STACK_BYTES / 2);
    *ended.marker = reinterpret_cast<std::uintptr_t>(&ended);
    endingThread.store(GetCurrentThreadId());
    return nullptr;
}

static Pthread Start(EndedStack& ended, std::size_t stackBytes) {
    PthreadAttr attr = nullptr;
    Pthread thread = nullptr;
    Require(scePthreadAttrInit(&attr) == SCE_OK && scePthreadAttrSetstacksize(&attr, stackBytes) == SCE_OK);
    Require(scePthreadCreate(&thread, &attr, MarkStack, &ended, nullptr) == SCE_OK && scePthreadAttrDestroy(&attr) == SCE_OK);
    return thread;
}

static void Finish(EndedStack& ended, std::size_t stackBytes) {
    Require(scePthreadJoin(Start(ended, stackBytes), nullptr) == SCE_OK);
}

static bool StillReadable(const EndedStack& ended) {
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(ended.marker, &memory, sizeof(memory)) == sizeof(memory));
    return memory.State == MEM_COMMIT && memory.Protect == PAGE_READWRITE && *ended.marker == reinterpret_cast<std::uintptr_t>(&ended);
}

static void ThreadsEndWithoutHeap(EndedStack (&ended)[THREADS]) {
    for (auto& stack : ended) Finish(stack, STACK_BYTES);
    Require(endingsWithoutHeap.load() == THREADS);
    for (int i = 0; i < THREADS; ++i) Require(StillReadable(ended[i]) == (i >= THREADS - KEPT_THREADS));
}

static void RefusedThreadFreesStacksWithoutHeap(const EndedStack (&ended)[THREADS]) {
    static EndedStack last;
    refusedThreads.store(1);
    Finish(last, STACK_BYTES);
    Require(refusedThreads.load() == 0);
    for (const auto& stack : ended) Require(!StillReadable(stack));
    Require(StillReadable(last));
}

static void RefusedExitStackFreesOlderStacks() {
    static EndedStack older, kept, lost;
    Finish(older, STACK_BYTES);
    Require(StillReadable(older));
    refusedExitStacks.store(1);
    Finish(kept, STACK_BYTES);
    Require(refusedExitStacks.load() == 0 && !StillReadable(older) && StillReadable(kept));
    refusedExitStacks.store(2);
    Finish(lost, STACK_BYTES);
    Require(refusedExitStacks.load() == 0 && !StillReadable(kept) && !StillReadable(lost));
}

static void RefusedThreadWaitsForEviction() {
    static EndedStack evicted, evictor, last;
    Finish(evicted, LARGE_STACK_BYTES);
    Require(StillReadable(evicted));
    holdEviction.store(true);
    Require(scePthreadDetach(Start(evictor, LARGE_STACK_BYTES)) == SCE_OK);
    Require(Await(evicting, LIMIT_MS));
    refusedThreads.store(1);
    Finish(last, STACK_BYTES);
    Require(refusedThreads.load() == 0 && !createdDuringEviction.load());
    Require(!StillReadable(evicted) && !StillReadable(evictor) && StillReadable(last));
}

static void RefusedReleaseKeepsEvicting() {
    static EndedStack lost, evicted, last;
    Finish(lost, LARGE_STACK_BYTES);
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(lost.marker, &memory, sizeof(memory)) == sizeof(memory));
    refusedRelease.store(memory.AllocationBase);
    Finish(evicted, LARGE_STACK_BYTES);
    Require(refusedRelease.load() == nullptr && StillReadable(lost) && StillReadable(evicted));
    Finish(last, LARGE_STACK_BYTES);
    Require(!StillReadable(evicted) && StillReadable(last));
}

static unsigned __stdcall HoldErrorOutput(void*) {
    _lock_file(stderr);
    errorOutputHeld.store(true);
    endedBeforeReport.store(Await(threadsEnded, LIMIT_MS));
    _unlock_file(stderr);
    return 0;
}

static void RefusedReleaseIsReportedWithoutTheLock() {
    static EndedStack lost, evictor, last;
    Finish(lost, LARGE_STACK_BYTES);
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(lost.marker, &memory, sizeof(memory)) == sizeof(memory));
    const auto holder = reinterpret_cast<HANDLE>(_beginthreadex(nullptr, 0, HoldErrorOutput, nullptr, 0, nullptr));
    Require(holder != nullptr && Await(errorOutputHeld, LIMIT_MS));
    releaseRefused.store(false);
    refusedRelease.store(memory.AllocationBase);
    Require(scePthreadDetach(Start(evictor, LARGE_STACK_BYTES)) == SCE_OK);
    Require(Await(releaseRefused, LIMIT_MS));
    Finish(last, STACK_BYTES);
    threadsEnded.store(true);
    Require(WaitForSingleObject(holder, INFINITE) == WAIT_OBJECT_0 && CloseHandle(holder));
    Require(endedBeforeReport.load() && StillReadable(evictor) && StillReadable(last));
}

int main() {
    static EndedStack ended[THREADS];
    ReplaceKernelImport("_Znwy", reinterpret_cast<const void*>(&AllocateHeap));
    ReplaceKernelImport("VirtualAlloc", reinterpret_cast<const void*>(&AllocatePages));
    ReplaceKernelImport("VirtualFree", reinterpret_cast<const void*>(&FreePages));
    ReplaceKernelImport("AcquireSRWLockExclusive", reinterpret_cast<const void*>(&AcquireLock));
    ReplaceKernelImport("_beginthreadex", reinterpret_cast<const void*>(&CreateHostThread));
    ReplaceKernelImport("_endthreadex", reinterpret_cast<const void*>(&EndHostThread));
    ThreadsEndWithoutHeap(ended);
    RefusedThreadFreesStacksWithoutHeap(ended);
    RefusedExitStackFreesOlderStacks();
    RefusedThreadWaitsForEviction();
    RefusedReleaseKeepsEvicting();
    RefusedReleaseIsReportedWithoutTheLock();
}
