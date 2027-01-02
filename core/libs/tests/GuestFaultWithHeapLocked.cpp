#include "prx/libkernel/include/Api.hpp"
#include "prx/libkernel/Pthread/include/Pthread.hpp"
#include "prx/libc/include/general/AsmMacros.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <windows.h>
#include <immintrin.h>

static constexpr int SigSegv = 11;
static constexpr int SigUsr1 = 30;
static constexpr std::size_t PageBytes = 0x1000;
static constexpr ULONGLONG BudgetMillis = 5000;

extern "C" void APS5_VABI FaultTestLoad(const std::atomic<bool>* go, const void* closed);
asm(".text\n"
    APS5_ASM_FUNCTION("FaultTestLoad")
    "1:\n"
    "    pause\n"
    "    cmpb $0, (%rdi)\n"
    "    je 1b\n"
    "    movl (%rsi), %eax\n"
    "    ret\n");

struct Round {
    std::atomic<bool> ready{false};
    std::atomic<bool> go{false};
    void* closed = nullptr;
};

static std::atomic<bool> handled{false};
static std::atomic<int> raises{0};
static std::atomic<bool> stopRaised{false};
static void* handlerPage = nullptr;

static void Require(bool value) { if (!value) std::abort(); }

static void APS5_VABI OpenPage(int, void*) {
    handled.store(true);
    if (VirtualAlloc(handlerPage, PageBytes, MEM_COMMIT, PAGE_READONLY) == nullptr) std::abort();
}

static void APS5_VABI CountRaise(int, void*) { raises.fetch_add(1); }

static void FaultOnce(Round& round) {
    round.ready.store(true);
    FaultTestLoad(&round.go, round.closed);
}

static void* APS5_VABI GuestThread(void* round) {
    FaultOnce(*static_cast<Round*>(round));
    return nullptr;
}

static DWORD WINAPI HostThread(void* round) {
    FaultOnce(*static_cast<Round*>(round));
    return 0;
}

static void* APS5_VABI SpinUntilStopped(void*) {
    while (!stopRaised.load()) _mm_pause();
    return nullptr;
}

static void Prepare(Round& round) {
    round.closed = VirtualAlloc(nullptr, PageBytes, MEM_RESERVE, PAGE_NOACCESS);
    Require(round.closed != nullptr);
    handlerPage = round.closed;
    handled.store(false);
}

static bool FaultsWithHeapLocked(Round& round) {
    while (!round.ready.load()) std::this_thread::yield();
    Require(HeapLock(GetProcessHeap()) != 0);
    round.go.store(true);
    const ULONGLONG deadline = GetTickCount64() + BudgetMillis;
    while (!handled.load() && GetTickCount64() < deadline) Sleep(1);
    const bool ran = handled.load();
    Require(HeapUnlock(GetProcessHeap()) != 0);
    return ran;
}

static bool Report(const char* thread, bool ran) {
    if (!ran) std::fprintf(stderr, "the first fault of %s did not reach its handler while another thread held the heap lock\n", thread);
    return ran;
}

static bool GuestThreadFaults() {
    Round round;
    Prepare(round);
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, GuestThread, &round, "faulting") == 0);
    const bool ran = FaultsWithHeapLocked(round);
    Require(scePthreadJoin(thread, nullptr) == 0);
    return Report("a guest thread", ran);
}

static bool HostThreadFaults(HANDLE thread, Round& round) {
    Prepare(round);
    Require(ResumeThread(thread) != static_cast<DWORD>(-1));
    const bool ran = FaultsWithHeapLocked(round);
    Require(WaitForSingleObject(thread, INFINITE) == WAIT_OBJECT_0);
    Require(CloseHandle(thread) != 0);
    return Report("a host thread", ran);
}

struct HostWait {
    HANDLE event = nullptr;
    std::atomic<bool> entered{false};
};

static void* APS5_VABI WaitInHostCode(void* opaque) {
    auto& wait = *static_cast<HostWait*>(opaque);
    wait.entered.store(true);
    Require(WaitForSingleObject(wait.event, INFINITE) == WAIT_OBJECT_0);
    return nullptr;
}

static bool ReturnBreakArmed(HANDLE native) {
    alignas(16) CONTEXT context{};
    context.ContextFlags = CONTEXT_DEBUG_REGISTERS;
    Require(SuspendThread(native) != static_cast<DWORD>(-1));
    const bool read = GetThreadContext(native, &context) != 0;
    Require(ResumeThread(native) != static_cast<DWORD>(-1));
    Require(read);
    return (context.Dr7 & 1u) != 0;
}

static bool RaiseAtHostCallReturn() {
    HostWait wait;
    wait.event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    Require(wait.event != nullptr);
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, WaitInHostCode, &wait, "in a host call") == 0);
    while (!wait.entered.load()) std::this_thread::yield();
    Sleep(50);
    const int before = raises.load();
    Require(sceKernelRaiseException(thread, SigUsr1) == 0);
    const ULONGLONG armedBy = GetTickCount64() + BudgetMillis;
    while (!ReturnBreakArmed(static_cast<HANDLE>(thread->nativeHandle))) {
        Require(GetTickCount64() < armedBy);
        Sleep(1);
    }
    Require(raises.load() == before);
    Require(HeapLock(GetProcessHeap()) != 0);
    Require(SetEvent(wait.event) != 0);
    const ULONGLONG deadline = GetTickCount64() + BudgetMillis;
    while (raises.load() == before && GetTickCount64() < deadline) Sleep(1);
    const bool ran = raises.load() != before;
    Require(HeapUnlock(GetProcessHeap()) != 0);
    Require(scePthreadJoin(thread, nullptr) == 0);
    Require(raises.load() == before + 1);
    Require(CloseHandle(wait.event) != 0);
    if (!ran) std::fprintf(stderr, "a raise at the return from a host call did not reach its handler while another thread held the heap lock\n");
    return ran;
}

static bool MainThreadFaults() {
    Round round;
    Prepare(round);
    bool ran = false;
    std::thread holder([&] { ran = FaultsWithHeapLocked(round); });
    FaultOnce(round);
    holder.join();
    return Report("the main thread", ran);
}

static void RaiseAtAnotherThread() {
    Pthread thread = nullptr;
    Require(scePthreadCreate(&thread, nullptr, SpinUntilStopped, nullptr, "raised") == 0);
    Require(sceKernelRaiseException(thread, SigUsr1) == 0);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (raises.load() == 0) {
        Require(std::chrono::steady_clock::now() < deadline);
        std::this_thread::yield();
    }
    stopRaised.store(true);
    Require(scePthreadJoin(thread, nullptr) == 0);
}

int main() {
    Round hostRound;
    const HANDLE host = CreateThread(nullptr, 0, HostThread, &hostRound, CREATE_SUSPENDED, nullptr);
    Require(host != nullptr);
    Require(sceKernelInstallExceptionHandler(SigSegv, reinterpret_cast<void*>(&OpenPage)) == 0);
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&CountRaise)) == 0);
    RaiseAtAnotherThread();
    const bool guest = GuestThreadFaults();
    const bool foreign = HostThreadFaults(host, hostRound);
    const bool returned = RaiseAtHostCallReturn();
    const bool initial = MainThreadFaults();
    return guest && foreign && returned && initial ? 0 : 1;
}
