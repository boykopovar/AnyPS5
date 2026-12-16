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
static constexpr auto Budget = std::chrono::seconds(10);
static constexpr std::uint64_t FaultsUntilDelivery = 100;
static constexpr std::size_t PageBytes = 0x1000;
static void Require(bool value) { if (!value) std::abort(); }

extern "C" int APS5_VABI RaiseTestFaultUntil(const volatile std::uint32_t* stop, const void* closed, volatile std::uint64_t* passes);
extern "C" const unsigned char RaiseTestFaultingLoad[];
extern "C" const unsigned char RaiseTestAfterLoad[];
asm(".text\n"
    ".globl RaiseTestFaultingLoad\n"
    ".globl RaiseTestAfterLoad\n"
    APS5_ASM_FUNCTION("RaiseTestFaultUntil")
    "    vpcmpeqd %ymm6, %ymm6, %ymm6\n"
    "    xorl %eax, %eax\n"
    "1:\n"
    "RaiseTestFaultingLoad:\n"
    "    movl (%rsi), %r8d\n"
    "RaiseTestAfterLoad:\n"
    "    incq (%rdx)\n"
    "    movl $1000, %ecx\n"
    "2:\n"
    "    decl %ecx\n"
    "    jnz 2b\n"
    "    vpcmpeqd %ymm5, %ymm5, %ymm5\n"
    "    vptest %ymm5, %ymm6\n"
    "    jnc 3f\n"
    "    cmpl $0, (%rdi)\n"
    "    je 1b\n"
    "    movl $1, %eax\n"
    "3:\n"
    "    vzeroupper\n"
    "    ret\n");

static std::atomic<int> deliveries{0};
static volatile std::uint32_t stop = 0;
static volatile std::uint64_t passes = 0;
static std::atomic<std::uint64_t> deliveredAt{0};

static void APS5_VABI Handler(int, void*) {
    asm volatile("vzeroall" ::: "xmm0", "xmm1", "xmm2", "xmm3", "xmm4", "xmm5", "xmm6", "xmm7", "xmm8", "xmm9", "xmm10", "xmm11", "xmm12", "xmm13", "xmm14", "xmm15");
    deliveredAt.store(passes);
    deliveries.fetch_add(1);
}

static LONG CALLBACK SkipLoad(EXCEPTION_POINTERS* info) {
    if (info->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION) return EXCEPTION_CONTINUE_SEARCH;
    if (info->ContextRecord->Rip != reinterpret_cast<DWORD64>(RaiseTestFaultingLoad)) return EXCEPTION_CONTINUE_SEARCH;
    info->ContextRecord->Rip = reinterpret_cast<DWORD64>(RaiseTestAfterLoad);
    return EXCEPTION_CONTINUE_EXECUTION;
}

static void* APS5_VABI Faulting(void* closed) {
    Require(RaiseTestFaultUntil(&stop, closed, &passes) == 1);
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
    const auto start = std::chrono::steady_clock::now();
    int raise = 0;
    for (; raise < Raises && std::chrono::steady_clock::now() - start < Budget; ++raise) {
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
        const std::uint64_t delivered = deliveredAt.load();
        if (delivered > before + FaultsUntilDelivery) {
            std::fprintf(stderr, "raise %d was delivered only after %llu more faults\n", raise, static_cast<unsigned long long>(delivered - before));
            std::abort();
        }
    }
    stop = 1;
    Require(scePthreadJoin(faulting, nullptr) == 0);
    Require(deliveries.load() == raise);
    Require(RemoveVectoredExceptionHandler(vectored) != 0);
    Require(sceKernelRemoveExceptionHandler(SigUsr1) == 0);
    Require(VirtualFree(closed, 0, MEM_RELEASE) != 0);
    std::printf("%d raises delivered over %llu faults\n", deliveries.load(), static_cast<unsigned long long>(passes));
}
