#include "SceTypes.hpp"
#include "prx/libc/include/general/AsmMacros.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libkernel/include/Api.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <windows.h>
#include <immintrin.h>

static constexpr int SigUsr1 = 30;
static constexpr int ExitRounds = 21;
static constexpr int FaultRounds = 300;
static constexpr int FaultsPerThread = 400;
static constexpr int RaisesPerThread = 8;
static constexpr std::size_t PageBytes = 0x1000;
static constexpr std::uint64_t LingerCycles = 100000000;

extern "C" void APS5_Test_SetFinalThreadReleaseHook(Pthread thread, void (*hook)(Pthread));
extern "C" void APS5_VABI RaiseTestFault(int count, const void* closed);
extern "C" const unsigned char RaiseTestFaultingLoad[];
extern "C" const unsigned char RaiseTestAfterLoad[];
asm(".text\n"
    ".globl RaiseTestFaultingLoad\n"
    ".globl RaiseTestAfterLoad\n"
    APS5_ASM_FUNCTION("RaiseTestFault")
    "RaiseTestFaultingLoad:\n"
    "    movl (%rsi), %eax\n"
    "RaiseTestAfterLoad:\n"
    "    decl %edi\n"
    "    jnz RaiseTestFaultingLoad\n"
    "    ret\n");

enum class Linger { GuestCode, HostCall, WaitNotEnded };
static std::atomic<Linger> lingerMode{Linger::GuestCode};
static std::atomic<DWORD> targetId{0};
static std::atomic<DWORD> releaserId{0};
static std::atomic<int> deliveries{0};
static std::atomic<DWORD> lingerId{0};
static std::atomic<Pthread> lingerThread{nullptr};
static std::atomic<bool> lingering{false};
static std::atomic<int> lingered{0};
static std::atomic<int> freedWhileRunning{0};
static HANDLE wake = nullptr;

static void Require(bool value) { if (!value) std::abort(); }

static void APS5_VABI Handler(int, void*) { deliveries.fetch_add(1); }

static void NTAPI LingerInThreadDetach(void*, DWORD reason, void*) {
    if (reason != DLL_THREAD_DETACH || lingerId.load() != GetCurrentThreadId()) return;
    const Linger mode = lingerMode.load();
    lingering.store(true);
    if (mode == Linger::WaitNotEnded) lingerThread.load()->waitCount.store(1);
    const std::uint64_t start = __rdtsc();
    while (deliveries.load() == 0 && __rdtsc() - start < LingerCycles) {
        if (mode == Linger::HostCall) Sleep(1);
        else _mm_pause();
    }
    lingering.store(false);
    lingered.fetch_add(1);
}

[[gnu::section(".CRT$XLE"), gnu::used]] static PIMAGE_TLS_CALLBACK threadDetachCallback = LingerInThreadDetach;
extern "C" const IMAGE_TLS_DIRECTORY _tls_used;
[[gnu::used]] static const IMAGE_TLS_DIRECTORY* const tlsDirectory = &_tls_used;

static LONG CALLBACK SkipLoad(EXCEPTION_POINTERS* info) {
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    if (info->ContextRecord->Rip != reinterpret_cast<DWORD64>(RaiseTestFaultingLoad)) return EXCEPTION_CONTINUE_SEARCH;
    info->ContextRecord->Rip = reinterpret_cast<DWORD64>(RaiseTestAfterLoad);
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void NoteReleaser(Pthread) {
    if (lingering.load()) freedWhileRunning.fetch_add(1);
    releaserId.store(GetCurrentThreadId());
}

static void* APS5_VABI InHostWait(void*) {
    targetId.store(GetCurrentThreadId());
    WaitForSingleObject(wake, INFINITE);
    std::abort();
}

static void* APS5_VABI Faulting(void* closed) {
    targetId.store(GetCurrentThreadId());
    RaiseTestFault(FaultsPerThread, closed);
    return nullptr;
}

static Pthread StartDetached(void* (APS5_VABI* entry)(void*), void* argument) {
    Pthread thread = nullptr;
    targetId.store(0);
    Require(scePthreadCreate(&thread, nullptr, entry, argument, "detached") == 0);
    Require(scePthreadDetach(thread) == 0);
    return thread;
}

static bool InHostWaitCall(HANDLE native) {
    constexpr DWORD64 SystemCallStubBytes = 0x20;
    static const auto stub = reinterpret_cast<DWORD64>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "NtWaitForSingleObject"));
    Require(stub != 0);
    alignas(16) CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL;
    Require(SuspendThread(native) != static_cast<DWORD>(-1));
    const bool read = GetThreadContext(native, &context) != 0;
    Require(ResumeThread(native) != static_cast<DWORD>(-1));
    Require(read);
    return context.Rip - stub < SystemCallStubBytes;
}

static void AwaitHostWaitCall(HANDLE native) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!InHostWaitCall(native)) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

static void ExitFromHostWait(HANDLE native) {
    alignas(16) CONTEXT context{};
    context.ContextFlags = CONTEXT_CONTROL | CONTEXT_INTEGER;
    Require(SuspendThread(native) != static_cast<DWORD>(-1));
    Require(GetThreadContext(native, &context) != 0);
    context.Rip = reinterpret_cast<DWORD64>(GetProcAddress(GetModuleHandleW(L"libkernel.prx"), "scePthreadExit"));
    Require(context.Rip != 0);
    context.Rsp = ((context.Rsp - 256) & ~static_cast<DWORD64>(15)) - 8;
    context.Rdi = 0;
    Require(SetThreadContext(native, &context) != 0);
    Require(ResumeThread(native) != static_cast<DWORD>(-1));
}

static bool PendingRaiseKeepsTheThread() {
    int releasedEarly = 0;
    int ranInGuestCode = 0;
    int ranAfterHostCall = 0;
    for (int round = 0; round < ExitRounds; ++round) {
        Require(ResetEvent(wake) != 0);
        releaserId.store(0);
        const Pthread thread = StartDetached(InHostWait, nullptr);
        while (targetId.load() == 0) std::this_thread::yield();
        const DWORD target = targetId.load();
        const HANDLE native = OpenThread(THREAD_ALL_ACCESS, FALSE, target);
        Require(native != nullptr);
        AwaitHostWaitCall(native);
        APS5_Test_SetFinalThreadReleaseHook(thread, NoteReleaser);
        Require(sceKernelRaiseException(thread, SigUsr1) == 0);
        const Linger mode = static_cast<Linger>(round % 3);
        lingerMode.store(mode);
        lingerThread.store(thread);
        lingerId.store(target);
        ExitFromHostWait(native);
        Require(SetEvent(wake) != 0);
        Require(WaitForSingleObject(native, 10000) == WAIT_OBJECT_0);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (releaserId.load() == 0) {
            Require(std::chrono::steady_clock::now() < deadline);
            std::this_thread::yield();
        }
        lingerId.store(0);
        Require(lingered.load() == round + 1);
        if (deliveries.exchange(0) != 0) ++(mode == Linger::HostCall ? ranAfterHostCall : ranInGuestCode);
        if (releaserId.load() == target) ++releasedEarly;
        Require(CloseHandle(native) != 0);
    }
    if (releasedEarly != 0) std::fprintf(stderr, "%d of %d threads were freed while a raise at them was pending\n", releasedEarly, ExitRounds);
    if (ranInGuestCode + ranAfterHostCall != 0) std::fprintf(stderr, "the handler ran on %d of %d finished threads, %d in guest code and %d after a host call\n", ranInGuestCode + ranAfterHostCall, ExitRounds, ranInGuestCode, ranAfterHostCall);
    if (freedWhileRunning.load() != 0) std::fprintf(stderr, "%d of %d thread objects were freed while the thread was still running\n", freedWhileRunning.load(), ExitRounds);
    return releasedEarly == 0 && ranInGuestCode + ranAfterHostCall == 0 && freedWhileRunning.load() == 0;
}

static void RaiseAtFaultingThreads(void* closed) {
    int raised = 0;
    for (int round = 0; round < FaultRounds; ++round) {
        const Pthread thread = StartDetached(Faulting, closed);
        for (int raise = 0; raise < RaisesPerThread && sceKernelRaiseException(thread, SigUsr1) == 0; ++raise) ++raised;
    }
    std::printf("%d raises at %d detached threads that fault and exit\n", raised, FaultRounds);
}

int main() {
    wake = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Require(wake != nullptr);
    void* const closed = VirtualAlloc(nullptr, PageBytes, MEM_RESERVE, PAGE_NOACCESS);
    Require(closed != nullptr);
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0);
    void* const vectored = AddVectoredExceptionHandler(1, SkipLoad);
    Require(vectored != nullptr);
    const bool kept = PendingRaiseKeepsTheThread();
    RaiseAtFaultingThreads(closed);
    return kept ? 0 : 1;
}
