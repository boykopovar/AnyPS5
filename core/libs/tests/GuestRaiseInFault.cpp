#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/general/AsmMacros.hpp"
#include "SceTypes.hpp"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <windows.h>

static constexpr int SigUsr1 = 30;
static constexpr int Raises = 200;
static constexpr std::size_t PageBytes = 0x1000;
static void Require(bool value) { if (!value) std::abort(); }

extern "C" void APS5_VABI RaiseTestFaultUntil(const volatile std::uint32_t* stop, const void* closed, volatile std::uint64_t* passes);
extern "C" const unsigned char RaiseTestFaultingLoad[];
extern "C" const unsigned char RaiseTestAfterLoad[];
asm(".text\n"
    ".globl RaiseTestFaultingLoad\n"
    ".globl RaiseTestAfterLoad\n"
    APS5_ASM_FUNCTION("RaiseTestFaultUntil")
    "1:\n"
    "RaiseTestFaultingLoad:\n"
    "    movl (%rsi), %eax\n"
    "RaiseTestAfterLoad:\n"
    "    incq (%rdx)\n"
    "    movl $1000, %ecx\n"
    "2:\n"
    "    decl %ecx\n"
    "    jnz 2b\n"
    "    cmpl $0, (%rdi)\n"
    "    je 1b\n"
    "    ret\n");

static std::atomic<int> deliveries{0};
static volatile std::uint32_t stop = 0;
static volatile std::uint64_t passes = 0;

static void APS5_VABI Handler(int, void*) { deliveries.fetch_add(1); }

static LONG CALLBACK SkipLoad(EXCEPTION_POINTERS* info) {
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    if (info->ContextRecord->Rip != reinterpret_cast<DWORD64>(RaiseTestFaultingLoad)) return EXCEPTION_CONTINUE_SEARCH;
    info->ContextRecord->Rip = reinterpret_cast<DWORD64>(RaiseTestAfterLoad);
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void* APS5_VABI Faulting(void* closed) {
    RaiseTestFaultUntil(&stop, closed, &passes);
    return nullptr;
}

int main() {
    void* const closed = VirtualAlloc(nullptr, PageBytes, MEM_RESERVE, PAGE_NOACCESS);
    Require(closed != nullptr);
    Require(sceKernelInstallExceptionHandler(SigUsr1, reinterpret_cast<void*>(&Handler)) == 0);
    void* const vectored = AddVectoredExceptionHandler(1, SkipLoad);
    Require(vectored != nullptr);
    Pthread faulting = nullptr;
    Require(scePthreadCreate(&faulting, nullptr, Faulting, closed, "faulting") == 0);
    while (passes == 0) std::this_thread::yield();
    for (int raise = 0; raise < Raises; ++raise) {
        Require(sceKernelRaiseException(faulting, SigUsr1) == 0);
        const std::uint64_t before = passes;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (deliveries.load() == raise) {
            if (std::chrono::steady_clock::now() >= deadline) {
                std::fprintf(stderr, "raise %d at a thread whose loads fault was not delivered within 10 s (%llu faults since)\n", raise, static_cast<unsigned long long>(passes - before));
                std::abort();
            }
            std::this_thread::yield();
        }
        Require(deliveries.load() == raise + 1);
    }
    stop = 1;
    Require(scePthreadJoin(faulting, nullptr) == 0);
    Require(deliveries.load() == Raises);
    Require(RemoveVectoredExceptionHandler(vectored) != 0);
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0);
    Require(VirtualFree(closed, 0, MEM_RELEASE) != 0);
    std::printf("%d raises delivered over %llu faults\n", deliveries.load(), static_cast<unsigned long long>(passes));
}
