#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/JumpBuffer.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libc/include/general/AsmMacros.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/System/include/UserContext.hpp"
#include "tests/GuardedBuffer.hpp"
#include <cstddef>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <thread>
#include <vector>
#include <xmmintrin.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using ContextEntry = void (APS5_VABI*)();

extern "C" {

int APS5_VABI CaptureKnownRegisters(UserUcontext* context);
void CaptureReturnAddress();
void RecordRegisters();
void APS5_VABI EntryThunk();

std::uint64_t CapturedStackPointer = 0;
std::uint64_t EntryStackPointer = 0;
std::uint64_t RecordedRegisters[18] = {};
std::uint32_t RecordedMxcsr = 0;
std::uint16_t RecordedControlWord = 0;
alignas(16) std::uint8_t RecordedXmm[16 * 16] = {};
UserUcontext ReturnContext = {};
}

asm(".text\n"
    APS5_ASM_FUNCTION("CaptureKnownRegisters")
    "    push %rbx\n"
    "    push %rbp\n"
    "    push %r12\n"
    "    push %r13\n"
    "    push %r14\n"
    "    push %r15\n"
    "    sub $8, %rsp\n"
    "    movabsq $0x1111111111111111, %rbx\n"
    "    movabsq $0x2222222222222222, %rbp\n"
    "    movabsq $0x3333333333333333, %r12\n"
    "    movabsq $0x4444444444444444, %r13\n"
    "    movabsq $0x5555555555555555, %r14\n"
    "    movabsq $0x6666666666666666, %r15\n"
    "    movabsq $0x7777777777777777, %rcx\n"
    "    movabsq $0x8888888888888888, %rsi\n"
    "    movabsq $0x9999999999999999, %r8\n"
    "    movabsq $0xaaaaaaaaaaaaaaaa, %r9\n"
    "    movabsq $0xbbbbbbbbbbbbbbbb, %r10\n"
    "    movabsq $0xcccccccccccccccc, %r11\n"
    "    movabsq $0xdddddddddddddddd, %rdx\n"
    "    movabsq $0xeeeeeeeeeeeeeeee, %rax\n"
    "    mov %rsp, " APS5_ASM_SYMBOL("CapturedStackPointer") "(%rip)\n"
    "    stc\n"
    "    call " APS5_ASM_SYMBOL("getcontext_nid_postfix") "\n"
    APS5_ASM_FUNCTION("CaptureReturnAddress")
    "    add $8, %rsp\n"
    "    pop %r15\n"
    "    pop %r14\n"
    "    pop %r13\n"
    "    pop %r12\n"
    "    pop %rbp\n"
    "    pop %rbx\n"
    "    ret\n"
    APS5_ASM_FUNCTION("RecordRegisters")
    "    pushfq\n"
    "    mov %rax, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x00(%rip)\n"
    "    pop %rax\n"
    "    mov %rax, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x88(%rip)\n"
    "    mov %rbx, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x08(%rip)\n"
    "    mov %rcx, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x10(%rip)\n"
    "    mov %rdx, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x18(%rip)\n"
    "    mov %rsi, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x20(%rip)\n"
    "    mov %rdi, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x28(%rip)\n"
    "    mov %rbp, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x30(%rip)\n"
    "    mov %rsp, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x38(%rip)\n"
    "    mov %r8, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x40(%rip)\n"
    "    mov %r9, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x48(%rip)\n"
    "    mov %r10, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x50(%rip)\n"
    "    mov %r11, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x58(%rip)\n"
    "    mov %r12, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x60(%rip)\n"
    "    mov %r13, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x68(%rip)\n"
    "    mov %r14, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x70(%rip)\n"
    "    mov %r15, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x78(%rip)\n"
    "    stmxcsr " APS5_ASM_SYMBOL("RecordedMxcsr") "(%rip)\n"
    "    fnstcw " APS5_ASM_SYMBOL("RecordedControlWord") "(%rip)\n"
    "    movdqu %xmm0, " APS5_ASM_SYMBOL("RecordedXmm") "+0x00(%rip)\n"
    "    movdqu %xmm1, " APS5_ASM_SYMBOL("RecordedXmm") "+0x10(%rip)\n"
    "    movdqu %xmm2, " APS5_ASM_SYMBOL("RecordedXmm") "+0x20(%rip)\n"
    "    movdqu %xmm3, " APS5_ASM_SYMBOL("RecordedXmm") "+0x30(%rip)\n"
    "    movdqu %xmm4, " APS5_ASM_SYMBOL("RecordedXmm") "+0x40(%rip)\n"
    "    movdqu %xmm5, " APS5_ASM_SYMBOL("RecordedXmm") "+0x50(%rip)\n"
    "    movdqu %xmm6, " APS5_ASM_SYMBOL("RecordedXmm") "+0x60(%rip)\n"
    "    movdqu %xmm7, " APS5_ASM_SYMBOL("RecordedXmm") "+0x70(%rip)\n"
    "    movdqu %xmm8, " APS5_ASM_SYMBOL("RecordedXmm") "+0x80(%rip)\n"
    "    movdqu %xmm9, " APS5_ASM_SYMBOL("RecordedXmm") "+0x90(%rip)\n"
    "    movdqu %xmm10, " APS5_ASM_SYMBOL("RecordedXmm") "+0xa0(%rip)\n"
    "    movdqu %xmm11, " APS5_ASM_SYMBOL("RecordedXmm") "+0xb0(%rip)\n"
    "    movdqu %xmm12, " APS5_ASM_SYMBOL("RecordedXmm") "+0xc0(%rip)\n"
    "    movdqu %xmm13, " APS5_ASM_SYMBOL("RecordedXmm") "+0xd0(%rip)\n"
    "    movdqu %xmm14, " APS5_ASM_SYMBOL("RecordedXmm") "+0xe0(%rip)\n"
    "    movdqu %xmm15, " APS5_ASM_SYMBOL("RecordedXmm") "+0xf0(%rip)\n"
    "    cld\n"
    "    lea " APS5_ASM_SYMBOL("ReturnContext") "(%rip), %rdi\n"
    "    and $-16, %rsp\n"
    "    call " APS5_ASM_SYMBOL("setcontext_nid_postfix") "\n"
    "    ud2\n"
    APS5_ASM_FUNCTION("EntryThunk")
    "    mov %rsp, " APS5_ASM_SYMBOL("EntryStackPointer") "(%rip)\n"
    "    jmp " APS5_ASM_SYMBOL("ContextBody") "\n");

namespace {

constexpr int GuestEfault = 14;
constexpr int GuestEinval = 22;
constexpr int GuestSigBlock = 1;
constexpr int GuestSigSetmask = 3;
constexpr std::uint64_t UserChangeableFlags = 0x254dd5;
constexpr std::uint64_t InterruptFlag = 0x200;
constexpr std::size_t FxsaveMxcsr = 24;
constexpr std::size_t FxsaveXmm = 160;
constexpr std::size_t StackBytes = 256 * 1024;

struct alignas(16) Stack {
    unsigned char bytes[StackBytes];
};

struct Fibre {
    UserUcontext context;
    std::uint64_t jump[12];
    int started;
};

Stack g_restoreStack;
Stack g_contextStack;
Stack g_signalFailureStack;
Stack g_jobStack;
Stack g_exitStack;
std::uint64_t g_arguments[6] = {};
int g_entries = 0;
bool g_contextChainEnded = false;
Fibre g_dispatcher = {};
Fibre g_job = {};
int g_jobRuns = 0;
bool g_signalJumps = false;

void Require(bool value, const char* what) {
    if (!value) {
        std::fprintf(stderr, "User context check failed: %s\n", what);
        std::abort();
    }
}

std::size_t SystemPageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 0;
#endif
}

void CheckSignalcontextPartialWrite() {
    const auto pageSize = SystemPageSize();
    Require(pageSize > sizeof(UserUcontext) + 144, "system pages can hold the signal frame");
    const auto base = reinterpret_cast<std::uintptr_t>(g_signalFailureStack.bytes);
    const auto end = base + StackBytes;
    const auto firstPage = (base + pageSize - 1) & ~(static_cast<std::uintptr_t>(pageSize) - 1);
    const auto readOnlyPage = firstPage + pageSize;
    const auto writablePage = readOnlyPage + pageSize;
    Require(writablePage + 128 + sizeof(UserUcontext) + 16 < end, "signal failure stack has two interior pages");
    std::memset(g_signalFailureStack.bytes, 0x5a, StackBytes);
    UserUcontext context{};
    context.mcontext.rsp = writablePage + 128 + sizeof(UserUcontext) + 16;
    context.sigmask[0] = 0xffffffffu;
    context.link = reinterpret_cast<UserUcontext*>(std::uintptr_t{0x12345678});
    const UserUcontext originalContext = context;
    std::vector<std::uint8_t> originalStack(StackBytes);
    std::memcpy(originalStack.data(), g_signalFailureStack.bytes, StackBytes);
#ifdef _WIN32
    DWORD oldProtection = 0;
    Require(VirtualProtect(reinterpret_cast<void*>(readOnlyPage), pageSize, PAGE_READONLY, &oldProtection) != 0, "protect the signal frame page read-only");
#else
    Require(mprotect(reinterpret_cast<void*>(readOnlyPage), pageSize, PROT_READ) == 0, "protect the signal frame page read-only");
#endif
    const auto savedAddress = static_cast<std::uintptr_t>((context.mcontext.rsp - 128 - sizeof(UserUcontext)) & ~static_cast<std::uint64_t>(15));
    const auto infoAddress = (savedAddress - 80) & ~static_cast<std::uintptr_t>(15);
    const auto stackBegin = infoAddress - 3 * sizeof(std::uint64_t) - 16;
    const auto stackEnd = savedAddress + sizeof(UserUcontext);
    Require(GuestWritable_nid_no_patch(reinterpret_cast<void*>(savedAddress), sizeof(UserUcontext)), "saved context destination is writable");
    Require(!GuestWritable_nid_no_patch(reinterpret_cast<void*>(stackBegin), stackEnd - stackBegin), "complete signal frame includes a read-only page");
    *__error_nid_postfix() = 0;
    const int result = signalcontext_nid_postfix(&context, 15, nullptr);
    const int guestError = *__error_nid_postfix();
#ifdef _WIN32
    DWORD ignoredProtection = 0;
    const bool restored = VirtualProtect(reinterpret_cast<void*>(readOnlyPage), pageSize, oldProtection, &ignoredProtection) != 0;
#else
    const bool restored = mprotect(reinterpret_cast<void*>(readOnlyPage), pageSize, PROT_READ | PROT_WRITE) == 0;
#endif
    Require(restored, "restore the signal frame page protection");
    Require(result == -1 && guestError == GuestEfault, "signalcontext rejects a partially writable stack frame");
    Require(std::memcmp(&context, &originalContext, sizeof(context)) == 0, "signalcontext leaves context unchanged after stack preflight failure");
    Require(std::memcmp(g_signalFailureStack.bytes, originalStack.data(), StackBytes) == 0, "signalcontext leaves all stack bytes unchanged after stack preflight failure");
}

void CheckSignalcontextMinimumHeadroom() {
    constexpr std::uint64_t MinimumHeadroom = 128 + sizeof(UserUcontext) + 80 + 15 + 3 * sizeof(std::uint64_t) + 16;
    const auto base = reinterpret_cast<std::uintptr_t>(g_signalFailureStack.bytes) + 8;
    std::memset(g_signalFailureStack.bytes, 0x6b, StackBytes);
    UserUcontext context{};
    context.mcontext.rsp = base + MinimumHeadroom;
    context.sigmask[0] = 0xffffffffu;
    const UserUcontext originalContext = context;
    *__error_nid_postfix() = 0;
    Require(signalcontext_nid_postfix(&context, 15, nullptr) == 0, "signalcontext accepts the exact checked headroom boundary");
    const auto savedAddress = (originalContext.mcontext.rsp - 128 - sizeof(UserUcontext)) & ~static_cast<std::uint64_t>(15);
    Require(context.mcontext.rsp == base, "minimum-headroom frame starts at the supplied stack boundary");
    Require(context.link == reinterpret_cast<UserUcontext*>(savedAddress), "minimum-headroom context links to its saved copy");
    Require(std::memcmp(reinterpret_cast<const void*>(savedAddress), &originalContext, sizeof(originalContext)) == 0, "minimum-headroom frame preserves the original context");
}

void CheckSignalcontextHighStackPointer() {
    std::memset(g_signalFailureStack.bytes, 0x7c, StackBytes);
    const std::vector<std::uint8_t> originalStack(g_signalFailureStack.bytes, g_signalFailureStack.bytes + StackBytes);
    UserUcontext context{};
    context.mcontext.rsp = std::numeric_limits<std::uint64_t>::max();
    context.sigmask[0] = 0xffffffffu;
    context.link = reinterpret_cast<UserUcontext*>(std::uintptr_t{0x12345678});
    const UserUcontext originalContext = context;
    *__error_nid_postfix() = 0;
    const int result = signalcontext_nid_postfix(&context, 15, nullptr);
    const int guestError = *__error_nid_postfix();
    Require(result == -1 && guestError == GuestEfault, "signalcontext rejects an unmapped high guest stack range without wrapping");
    Require(std::memcmp(&context, &originalContext, sizeof(context)) == 0, "high-stack rejection leaves the guest context unchanged");
    Require(std::memcmp(g_signalFailureStack.bytes, originalStack.data(), StackBytes) == 0, "high-stack rejection leaves the guest stack unchanged");
}

std::uint16_t ControlWord() {
    std::uint16_t control = 0;
    asm volatile("fnstcw %0" : "=m"(control));
    return control;
}

std::uint64_t Pattern(unsigned index) {
    return 0x0101010101010101ull * (index + 1) + 0x0f00000000000000ull;
}

void CheckStackBounds(const Stack* stack, const char* what) {
#ifdef _WIN32
    ULONG_PTR low = 0;
    ULONG_PTR high = 0;
    GetCurrentThreadStackLimits(&low, &high);
    Require(low == reinterpret_cast<ULONG_PTR>(stack->bytes) && high == reinterpret_cast<ULONG_PTR>(stack->bytes + StackBytes), what);
#else
    (void)stack;
    (void)what;
#endif
}

void ThrowAndCatch() {
    bool caught = false;
    try {
        throw std::runtime_error("host exception on a context stack");
    } catch (const std::runtime_error&) {
        caught = true;
    }
    Require(caught, "a host exception is caught on a context stack");
}

[[gnu::noinline]] void WalkContextChain() {
    auto* frame = static_cast<std::uintptr_t*>(__builtin_frame_address(0));
    const auto low = reinterpret_cast<std::uintptr_t>(g_contextStack.bytes);
    const auto high = low + StackBytes;
    for (int depth = 0; depth < 100; ++depth) {
        const auto address = reinterpret_cast<std::uintptr_t>(frame);
        if (address < low || address + 2 * sizeof(std::uintptr_t) > high) return;
        if (frame[1] == 0) {
            g_contextChainEnded = frame[0] == 0;
            return;
        }
        auto* next = reinterpret_cast<std::uintptr_t*>(frame[0]);
        if (reinterpret_cast<std::uintptr_t>(next) <= address) return;
        frame = next;
    }
}

[[gnu::noinline]] void GrowStack(int depth) {
    volatile unsigned char page[16 * 1024];
    page[0] = static_cast<unsigned char>(depth);
    page[sizeof(page) - 1] = static_cast<unsigned char>(depth);
    if (depth > 0) GrowStack(depth - 1);
    Require(page[0] == static_cast<unsigned char>(depth), "a deep host frame keeps its contents");
}

void CheckErrors() {
    *__error_nid_postfix() = 0;
    Require(getcontext_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == GuestEinval, "getcontext rejects a null context");
    *__error_nid_postfix() = 0;
    Require(setcontext_nid_postfix(nullptr) == -1 && *__error_nid_postfix() == GuestEinval, "setcontext rejects a null context");
    *__error_nid_postfix() = 0;
    Require(getcontext_nid_postfix(reinterpret_cast<UserUcontext*>(0x10)) == -1 && *__error_nid_postfix() == GuestEfault, "getcontext rejects an invalid destination pointer");
    *__error_nid_postfix() = 0;
    Require(setcontext_nid_postfix(reinterpret_cast<const UserUcontext*>(0x10)) == -1 && *__error_nid_postfix() == GuestEfault, "setcontext rejects an invalid source pointer");
    *__error_nid_postfix() = 0;
    Require(SigreturnContext_nid_no_patch(nullptr) == -1 && *__error_nid_postfix() == GuestEfault, "sigreturn rejects a null context");
    *__error_nid_postfix() = 0;
    Require(SigreturnContext_nid_no_patch(reinterpret_cast<const UserUcontext*>(0x10)) == -1 && *__error_nid_postfix() == GuestEfault, "sigreturn rejects an invalid context pointer");
    *__error_nid_postfix() = 0;
    Require(swapcontext_nid_postfix(reinterpret_cast<UserUcontext*>(0x10), nullptr) == -1 && *__error_nid_postfix() == GuestEinval, "swapcontext rejects a null next pointer");
    UserUcontext context{};
    Require(getcontext_nid_postfix(&context) == 0, "capture a valid context");
    *__error_nid_postfix() = 0;
    Require(swapcontext_nid_postfix(reinterpret_cast<UserUcontext*>(0x10), &context) == -1 && *__error_nid_postfix() == GuestEfault, "swapcontext rejects an invalid saved pointer");
    UserUcontext savedContext{};
    *__error_nid_postfix() = 0;
    Require(swapcontext_nid_postfix(&savedContext, reinterpret_cast<const UserUcontext*>(0x10)) == -1 && *__error_nid_postfix() == GuestEfault, "swapcontext rejects an invalid next pointer");
    Require(savedContext.mcontext.len == sizeof(UserMcontext) && savedContext.mcontext.rip != 0, "swapcontext writes saved context before failing next");
    Require(getcontext_nid_postfix(&context) == 0, "capture a context to corrupt");
    context.mcontext.len = 0;
    *__error_nid_postfix() = 0;
    Require(setcontext_nid_postfix(&context) == -1 && *__error_nid_postfix() == GuestEinval, "setcontext rejects a wrong mc_len");
    context.mcontext.len = sizeof(UserMcontext);
    context.mcontext.flags = 0x8;
    *__error_nid_postfix() = 0;
    Require(setcontext_nid_postfix(&context) == -1 && *__error_nid_postfix() == GuestEinval, "setcontext rejects unknown mc_flags");
    context.mcontext.flags = 0;
    UserUcontext invalid = context;
    invalid.stackPointer = g_contextStack.bytes;
    invalid.stackSize = StackBytes;
    makecontext_nid_postfix(&invalid, &EntryThunk, 7);

    Require(invalid.mcontext.len == 0, "makecontext invalidates a context with more than six arguments");
    GuardedBuffer page;
    auto* const readOnly = page.Front<UserUcontext>();
    *readOnly = context;
    page.ReadOnly();
    bool faulted = false;
    try {
        makecontext_nid_postfix(readOnly, &EntryThunk, 7);
    } catch (const GuestFaultError&) {
        faulted = true;
    }
    Require(faulted, "makecontext faults when it cannot invalidate a read-only context");
    invalid = context;
    invalid.stackPointer = g_contextStack.bytes;
    invalid.stackSize = 2047;
    makecontext_nid_postfix(&invalid, &EntryThunk, 0);

    Require(invalid.mcontext.len == 0, "makecontext invalidates a context with a stack below MINSIGSTKSZ");
    invalid = context;
    invalid.stackPointer = nullptr;
    invalid.stackSize = StackBytes;
    makecontext_nid_postfix(&invalid, &EntryThunk, 0);

    Require(invalid.mcontext.len == 0, "makecontext invalidates a context without a stack");
    invalid = context;
    invalid.stackPointer = g_contextStack.bytes;
    invalid.stackSize = StackBytes;
    invalid.mcontext.len = 0;
    makecontext_nid_postfix(&invalid, &EntryThunk, 0);

    Require(invalid.mcontext.len == 0 && invalid.mcontext.rip == context.mcontext.rip, "makecontext leaves a context without a valid mc_len untouched");
    makecontext_nid_postfix(nullptr, &EntryThunk, 0);

    *__error_nid_postfix() = 0;
    Require(signalcontext_nid_postfix(nullptr, 15, nullptr) == -1 && *__error_nid_postfix() == GuestEinval, "signalcontext rejects a null context");
    *__error_nid_postfix() = 0;
    Require(signalcontext_nid_postfix(reinterpret_cast<UserUcontext*>(0x10), 15, nullptr) == -1 && *__error_nid_postfix() == GuestEfault, "signalcontext rejects an invalid context pointer");
    UserUcontext badStack = context;
    badStack.mcontext.rsp = 0x10;
    *__error_nid_postfix() = 0;
    Require(signalcontext_nid_postfix(&badStack, 15, nullptr) == -1 && *__error_nid_postfix() == GuestEfault, "signalcontext rejects an unmapped stack pointer");
    UserUcontext unmappedStack = context;
    unmappedStack.mcontext.rsp = 0x10000;
    *__error_nid_postfix() = 0;
    Require(signalcontext_nid_postfix(&unmappedStack, 15, nullptr) == -1 && *__error_nid_postfix() == GuestEfault, "signalcontext rejects a mapped context with an inaccessible stack range");
    Require(unmappedStack.link == context.link && unmappedStack.mcontext.rip == context.mcontext.rip, "signalcontext leaves context untouched when stack validation fails");

    UserUcontext signalContext = context;
    signalContext.mcontext.rsp = reinterpret_cast<std::uint64_t>(g_contextStack.bytes + StackBytes);
    signalContext.sigmask[0] = 0xffffffffu;
    *__error_nid_postfix() = 42;
    Require(signalcontext_nid_postfix(&signalContext, 15, nullptr) == 0 && *__error_nid_postfix() == 42, "signalcontext preserves errno on a valid context and stack");
    Require(signalContext.link != nullptr && signalContext.mcontext.len == sizeof(UserMcontext), "signalcontext links the saved context and initializes mcontext");
    Require((signalContext.sigmask[0] & (1u << 14)) == 0, "signalcontext unmasks the delivered signal");
    Require(signalContext.mcontext.rdi == reinterpret_cast<std::uint64_t>(&signalContext), "signalcontext passes the context pointer as rdi");
    CheckSignalcontextPartialWrite();
    CheckSignalcontextMinimumHeadroom();
    CheckSignalcontextHighStackPointer();
}

void CheckCapture() {
    UserUcontext context;
    std::memset(&context, 0xa5, sizeof(context));
    UserUcontext untouched;
    std::memset(&untouched, 0xa5, sizeof(untouched));
    std::uint32_t previous[4] = {};
    const std::uint32_t blocked[4] = {0x24, 0, 0, 0};
    Require(sigprocmask_nid_postfix(GuestSigSetmask, blocked, previous) == 0, "block signals before the capture");
    Require(CaptureKnownRegisters(&context) == 0, "getcontext returns 0");
    Require(sigprocmask_nid_postfix(GuestSigSetmask, previous, nullptr) == 0, "restore the signal mask");
    const auto& machine = context.mcontext;
    Require(machine.rbx == 0x1111111111111111ull && machine.rbp == 0x2222222222222222ull, "getcontext saves rbx and rbp");
    Require(machine.r12 == 0x3333333333333333ull && machine.r13 == 0x4444444444444444ull, "getcontext saves r12 and r13");
    Require(machine.r14 == 0x5555555555555555ull && machine.r15 == 0x6666666666666666ull, "getcontext saves r14 and r15");
    Require(machine.rcx == 0x7777777777777777ull && machine.rsi == 0x8888888888888888ull, "getcontext saves rcx and rsi");
    Require(machine.r8 == 0x9999999999999999ull && machine.r9 == 0xaaaaaaaaaaaaaaaaull, "getcontext saves r8 and r9");
    Require(machine.r10 == 0xbbbbbbbbbbbbbbbbull && machine.r11 == 0xccccccccccccccccull, "getcontext saves r10 and r11");
    Require(machine.rdi == reinterpret_cast<std::uint64_t>(&context), "getcontext saves rdi");
    Require(machine.rax == 0 && machine.rdx == 0, "getcontext stores rax and rdx as 0");
    Require((machine.rflags & 1) == 0, "getcontext clears the carry flag");
    Require(machine.rip == reinterpret_cast<std::uint64_t>(&CaptureReturnAddress), "getcontext saves its return address");
    Require(machine.rsp == CapturedStackPointer, "getcontext saves the caller's stack pointer");
    Require(machine.len == sizeof(UserMcontext) && machine.fpformat == 0x10002 && machine.ownedfp == 0x20001, "getcontext sets mc_len, mc_fpformat and mc_ownedfp");
    Require(machine.onstack == 0 && machine.trapno == 0 && machine.addr == 0 && machine.flags == 0 && machine.err == 0, "getcontext zeroes the trap fields");
    Require(machine.fsbase == 0 && machine.gsbase == 0 && machine.lbrfrom == 0 && machine.lbrto == 0 && machine.aux1 == 0 && machine.aux2 == 0, "getcontext zeroes the bases and the branch record and auxiliary fields");
    for (std::size_t index = sizeof(JumpBuffer::Context) / sizeof(machine.spare[0]); index < sizeof(machine.spare) / sizeof(machine.spare[0]); ++index)
        Require(machine.spare[index] == 0, "getcontext zeroes unused mc_spare");
    Require(context.sigmask[0] == 0x24 && context.sigmask[1] == 0 && context.sigmask[2] == 0 && context.sigmask[3] == 0, "getcontext saves the signal mask");
    std::uint32_t mxcsr = 0;
    std::memcpy(&mxcsr, reinterpret_cast<const std::uint8_t*>(machine.fpstate) + FxsaveMxcsr, sizeof(mxcsr));
    std::uint16_t control = 0;
    std::memcpy(&control, machine.fpstate, sizeof(control));
    Require(mxcsr == _mm_getcsr() && control == ControlWord(), "getcontext saves MXCSR and the x87 control word");
    Require(std::memcmp(&context.link, &untouched.link, sizeof(UserUcontext) - offsetof(UserUcontext, link)) == 0, "getcontext keeps uc_link, uc_stack and uc_flags");
}

void CheckRestore() {
    const auto mxcsrBefore = _mm_getcsr();
    const auto controlBefore = ControlWord();
    UserUcontext target{};
    volatile int phase = 0;
    Require(getcontext_nid_postfix(&ReturnContext) == 0, "capture the return context");
    if (phase == 0) {
        phase = 1;
        Require(getcontext_nid_postfix(&target) == 0, "capture the target template");
        auto& machine = target.mcontext;
        machine.rax = Pattern(0);
        machine.rbx = Pattern(1);
        machine.rcx = Pattern(2);
        machine.rdx = Pattern(3);
        machine.rsi = Pattern(4);
        machine.rdi = Pattern(5);
        machine.rbp = Pattern(6);
        machine.r8 = Pattern(8);
        machine.r9 = Pattern(9);
        machine.r10 = Pattern(10);
        machine.r11 = Pattern(11);
        machine.r12 = Pattern(12);
        machine.r13 = Pattern(13);
        machine.r14 = Pattern(14);
        machine.r15 = Pattern(15);
        machine.rsp = reinterpret_cast<std::uint64_t>(g_restoreStack.bytes + StackBytes - 256);
        machine.rip = reinterpret_cast<std::uint64_t>(&RecordRegisters);
        machine.rflags = (machine.rflags & ~UserChangeableFlags) | 0x8c1;
        auto* image = reinterpret_cast<std::uint8_t*>(machine.fpstate);
        const std::uint16_t control = 0x027f;
        std::memcpy(image, &control, sizeof(control));
        const std::uint32_t mxcsr = 0x80007f80u;
        std::memcpy(image + FxsaveMxcsr, &mxcsr, sizeof(mxcsr));
        for (unsigned index = 0; index < 32; ++index) {
            const auto value = Pattern(index + 16);
            std::memcpy(image + FxsaveXmm + index * 8, &value, sizeof(value));
        }
        setcontext_nid_postfix(&target);

        Require(false, "setcontext returned from a valid context");
    }
    const auto& machine = target.mcontext;
    Require(RecordedRegisters[0] == Pattern(0) && RecordedRegisters[1] == Pattern(1) && RecordedRegisters[2] == Pattern(2) && RecordedRegisters[3] == Pattern(3), "setcontext restores rax, rbx, rcx and rdx");
    Require(RecordedRegisters[4] == Pattern(4) && RecordedRegisters[5] == Pattern(5) && RecordedRegisters[6] == Pattern(6), "setcontext restores rsi, rdi and rbp");
    for (unsigned index = 8; index < 16; ++index) Require(RecordedRegisters[index] == Pattern(index), "setcontext restores r8 to r15");
    Require(RecordedRegisters[7] == machine.rsp, "setcontext restores rsp without touching the target stack");
    Require((RecordedRegisters[17] & UserChangeableFlags) == 0x8c1 && (RecordedRegisters[17] & InterruptFlag) != 0, "setcontext restores the user-changeable flags only");
    Require(RecordedMxcsr == 0x7f80u, "setcontext restores MXCSR without its reserved bits");
    Require(RecordedControlWord == 0x027f, "setcontext restores the x87 control word");
    for (unsigned index = 0; index < 32; ++index) {
        std::uint64_t value = 0;
        std::memcpy(&value, RecordedXmm + index * 8, sizeof(value));
        Require(value == Pattern(index + 16), "setcontext restores XMM0 to XMM15");
    }
    Require(_mm_getcsr() == mxcsrBefore && ControlWord() == controlBefore, "the return context restores MXCSR and the x87 control word");
}

}

extern "C" void APS5_VABI ContextBody(std::uint64_t first, std::uint64_t second, std::uint64_t third, std::uint64_t fourth, std::uint64_t fifth, std::uint64_t sixth) {
    g_arguments[0] = first;
    g_arguments[1] = second;
    g_arguments[2] = third;
    g_arguments[3] = fourth;
    g_arguments[4] = fifth;
    g_arguments[5] = sixth;
    CheckStackBounds(&g_contextStack, "the stack bounds follow setcontext onto the context stack");
    WalkContextChain();
    ThrowAndCatch();
    ++g_entries;
}

extern "C" void APS5_VABI ReturnWithoutLink() {}

namespace {

[[gnu::noinline]] void Switch(Fibre* from, Fibre* to) {
    from->started = 1;
    if (g_signalJumps) {
        if (sigsetjmp_nid_postfix(from->jump, 1) == 0) {
            if (to->started) siglongjmp_nid_postfix(to->jump, 1);
            setcontext_nid_postfix(&to->context);

            Require(false, "setcontext into the job returned");
        }
        return;
    }
    if (setjmp_nid_postfix(from->jump) == 0) {
        if (to->started) longjmp_nid_postfix(to->jump, 1);
        setcontext_nid_postfix(&to->context);

        Require(false, "setcontext into the job returned");
    }
}

}

extern "C" void APS5_VABI JobEntry() {
    for (;;) {
        ++g_jobRuns;
        CheckStackBounds(&g_jobStack, g_signalJumps ? "the stack bounds follow siglongjmp onto the job stack" : "the stack bounds follow longjmp onto the job stack");
        ThrowAndCatch();
        Switch(&g_job, &g_dispatcher);
    }
}

namespace {

Stack g_fiberStack;
UserUcontext g_fiberCaller = {};
alignas(64) unsigned char g_fiberContext[2048] = {};
int g_fiberRuns = 0;

void StoreWord(std::size_t offset, std::uint64_t value) {
    std::memcpy(g_fiberContext + offset, &value, sizeof(value));
}

}

extern "C" void APS5_VABI ConsoleFiberEntry() {
    for (;;) {
        ++g_fiberRuns;
        swapcontext_nid_postfix(reinterpret_cast<UserUcontext*>(g_fiberContext), &g_fiberCaller);
    }
}

namespace {

void CheckConsoleOffsets() {
    auto* fiber = reinterpret_cast<UserUcontext*>(g_fiberContext);
    Require(getcontext_nid_postfix(fiber) == 0, "capture the fiber template");
    std::uint64_t length = 0;
    std::memcpy(&length, g_fiberContext + 0x108, sizeof(length));
    Require(length == 1152, "getcontext reports mc_len 1152 at offset 0x108");
    for (std::size_t offset = 0x4c0; offset < sizeof(g_fiberContext); ++offset) Require(g_fiberContext[offset] == 0, "getcontext writes only the 1216 bytes before uc_link");
    const auto top = ((reinterpret_cast<std::uintptr_t>(g_fiberStack.bytes) + StackBytes) & ~std::uintptr_t{15}) - sizeof(std::uint64_t);
    std::memset(reinterpret_cast<void*>(top), 0, sizeof(std::uint64_t));
    StoreWord(0xf8, top);
    StoreWord(0x88, 0);
    StoreWord(0xe0, reinterpret_cast<std::uint64_t>(&ConsoleFiberEntry));
    for (int round = 1; round <= 3; ++round) {
        Require(swapcontext_nid_postfix(&g_fiberCaller, fiber) == 0, "swapcontext into a fiber set up at mc_rsp 0xf8, mc_rbp 0x88 and mc_rip 0xe0");
        Require(g_fiberRuns == round, "the fiber runs from mc_rip on mc_rsp and switches back once per round");
    }
}

void CheckMakecontext() {
#ifdef _WIN32
    ULONG_PTR threadLow = 0;
    ULONG_PTR threadHigh = 0;
    GetCurrentThreadStackLimits(&threadLow, &threadHigh);
#endif
    UserUcontext caller{};
    UserUcontext context{};
    volatile int phase = 0;
    Require(getcontext_nid_postfix(&caller) == 0, "capture the caller");
    if (phase == 0) {
        phase = 1;
        Require(getcontext_nid_postfix(&context) == 0, "capture the context template");
        context.stackPointer = g_contextStack.bytes;
        context.stackSize = StackBytes;
        context.link = &caller;
        makecontext_nid_postfix(&context, &EntryThunk, 6, 0x8000000000000001ull, 0x8000000000000002ull, 0x8000000000000003ull, 0x8000000000000004ull, 0x8000000000000005ull, 0x8000000000000006ull);

        Require(context.mcontext.len == sizeof(UserMcontext), "makecontext keeps the context valid");
        setcontext_nid_postfix(&context);

        Require(false, "setcontext into the made context returned");
    }
    Require(g_entries == 1, "the made context runs once and resumes uc_link");
    Require(g_contextChainEnded, "the frame chain of a made context ends on its stack at a frame whose saved frame pointer and return address are 0");
    for (unsigned index = 0; index < 6; ++index) Require(g_arguments[index] == 0x8000000000000001ull + index, "makecontext passes six 64-bit arguments");
    const auto stackLow = reinterpret_cast<std::uint64_t>(g_contextStack.bytes);
    Require(EntryStackPointer > stackLow && EntryStackPointer < stackLow + StackBytes, "the made context runs on its own stack");
    Require((EntryStackPointer + 8) % 16 == 0, "the made context's function starts with an aligned stack");
#ifdef _WIN32
    ULONG_PTR low = 0;
    ULONG_PTR high = 0;
    GetCurrentThreadStackLimits(&low, &high);
    Require(low == threadLow && high == threadHigh, "the stack bounds follow setcontext back to the thread stack");
#endif
}

void CheckJumpBuffers(bool signalJumps) {
    g_signalJumps = signalJumps;
    g_jobRuns = 0;
    g_dispatcher = {};
    g_job = {};
#ifdef _WIN32
    ULONG_PTR threadLow = 0;
    ULONG_PTR threadHigh = 0;
    GetCurrentThreadStackLimits(&threadLow, &threadHigh);
#endif
    Require(getcontext_nid_postfix(&g_job.context) == 0, "capture the job template");
    g_job.context.stackPointer = g_jobStack.bytes;
    g_job.context.stackSize = StackBytes;
    g_job.context.link = nullptr;
    makecontext_nid_postfix(&g_job.context, &JobEntry, 0);

    for (int round = 1; round <= 4; ++round) {
        Switch(&g_dispatcher, &g_job);
        Require(g_jobRuns == round, "the job runs once per switch");
#ifdef _WIN32
        ULONG_PTR low = 0;
        ULONG_PTR high = 0;
        GetCurrentThreadStackLimits(&low, &high);
        Require(low == threadLow && high == threadHigh, signalJumps ? "the stack bounds follow siglongjmp back to the thread stack" : "the stack bounds follow longjmp back to the thread stack");
#endif
    }
}

void CheckSignalMask() {
    std::uint32_t original[4] = {};
    Require(sigprocmask_nid_postfix(GuestSigBlock, nullptr, original) == 0, "read the signal mask");
    const std::uint32_t first[4] = {0x10, 0, 0, 0};
    const std::uint32_t second[4] = {0x20, 0, 0, 0};
    UserUcontext context{};
    volatile int phase = 0;
    Require(sigprocmask_nid_postfix(GuestSigSetmask, first, nullptr) == 0, "set the first mask");
    Require(getcontext_nid_postfix(&context) == 0, "capture the masked context");
    if (phase == 0) {
        phase = 1;
        Require(sigprocmask_nid_postfix(GuestSigSetmask, second, nullptr) == 0, "set the second mask");
        setcontext_nid_postfix(&context);

        Require(false, "setcontext returned from a valid context");
    }
    std::uint32_t current[4] = {};
    Require(sigprocmask_nid_postfix(GuestSigBlock, nullptr, current) == 0 && current[0] == 0x10, "setcontext restores the context's signal mask");
    Require(sigprocmask_nid_postfix(GuestSigSetmask, original, nullptr) == 0, "restore the signal mask");
}

int ExitFromContext() {
    UserUcontext context{};
    Require(getcontext_nid_postfix(&context) == 0, "capture the exiting template");
    context.stackPointer = g_exitStack.bytes;
    context.stackSize = StackBytes;
    context.link = nullptr;
    makecontext_nid_postfix(&context, &ReturnWithoutLink, 0);
    setcontext_nid_postfix(&context);

    return 1;
}

}


std::size_t PageBytes() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

std::uint8_t* AllocatePages(std::size_t bytes) {
#ifdef _WIN32
    void* pages = VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr, "allocate pages");
#else
    void* pages = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(pages != MAP_FAILED, "allocate pages");
#endif
    return static_cast<std::uint8_t*>(pages);
}

void ProtectPages(std::uint8_t* pages, std::size_t bytes, bool readable) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(pages, bytes, readable ? PAGE_READONLY : PAGE_NOACCESS, &previous) != 0, "protect pages");
#else
    Require(mprotect(pages, bytes, readable ? PROT_READ : PROT_NONE) == 0, "protect pages");
#endif
}

template <typename Action>
bool Faults(Action action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

UserMcontext ReadMcontext(const UserUcontext* context) {
    UserMcontext result{};
    std::memcpy(&result, reinterpret_cast<const std::uint8_t*>(context) + offsetof(UserUcontext, mcontext), sizeof(result));
    return result;
}

std::uint64_t ReadMcontextLength(const UserUcontext* context) {
    std::uint64_t result = 1;
    std::memcpy(&result, reinterpret_cast<const std::uint8_t*>(context) + offsetof(UserUcontext, mcontext) + offsetof(UserMcontext, len), sizeof(result));
    return result;
}

void CheckMakecontextPointers() {
    const std::size_t page = PageBytes();
    UserUcontext captured{};
    Require(getcontext_nid_postfix(&captured) == 0, "capture a context for the pointer checks");
    captured.stackPointer = g_contextStack.bytes;
    captured.stackSize = StackBytes;

    std::uint8_t* const unreadable = AllocatePages(page * 2);
    ProtectPages(unreadable + page, page, false);
    auto* const missing = reinterpret_cast<UserUcontext*>(unreadable + page);
    Require(Faults([&] { makecontext_nid_postfix(missing, &EntryThunk, 0); }), "makecontext faults on an unreadable context");
    auto* const straddling = reinterpret_cast<UserUcontext*>(unreadable + page - sizeof(UserUcontext) / 2);
    std::memcpy(straddling, &captured, sizeof(UserUcontext) / 2);
    Require(Faults([&] { makecontext_nid_postfix(straddling, &EntryThunk, 0); }), "makecontext faults on a context that runs into an unreadable page");

    std::uint8_t* const readOnly = AllocatePages(page);
    std::memcpy(readOnly, &captured, sizeof(captured));
    ProtectPages(readOnly, page, true);
    auto* const frozen = reinterpret_cast<UserUcontext*>(readOnly);
    Require(Faults([&] { makecontext_nid_postfix(frozen, &EntryThunk, 0); }), "makecontext faults on a context it cannot write");
    Require(std::memcmp(readOnly, &captured, sizeof(captured)) == 0, "a context that cannot be written stays as it was");

    std::uint8_t* const partial = AllocatePages(page * 2);
    UserUcontext* const partlyWritable = reinterpret_cast<UserUcontext*>(partial + page - offsetof(UserUcontext, mcontext));
    std::memcpy(partlyWritable, &captured, sizeof(captured));
    ProtectPages(partial, page, true);
    Require(!Faults([&] { makecontext_nid_postfix(partlyWritable, &EntryThunk, 0); }),
        "makecontext writes only the machine context, so a context whose earlier part is read-only still works");
    Require(partlyWritable->mcontext.rdi == reinterpret_cast<std::uint64_t>(partlyWritable) && partlyWritable->mcontext.rip != captured.mcontext.rip &&
            partlyWritable->mcontext.rsp == partlyWritable->mcontext.rbx && partlyWritable->mcontext.len == sizeof(UserMcontext),
        "makecontext sets the machine context of a context whose earlier part is read-only");

    std::uint8_t* const invalidated = AllocatePages(page * 2);
    UserUcontext* const lenOnly = reinterpret_cast<UserUcontext*>(invalidated + page - offsetof(UserUcontext, mcontext) - offsetof(UserMcontext, len));
    std::memcpy(lenOnly, &captured, sizeof(captured));
    ProtectPages(invalidated, page, true);
    Require(!Faults([&] { makecontext_nid_postfix(lenOnly, &EntryThunk, 7); }),
        "makecontext stores only mc_len when it invalidates a context, so a read-only machine context before it still works");
    const UserMcontext lenOnlyContext = ReadMcontext(lenOnly);
    Require(lenOnlyContext.len == 0 && lenOnlyContext.rip == captured.mcontext.rip && lenOnlyContext.rsp == captured.mcontext.rsp,
        "makecontext invalidates a context by clearing mc_len and nothing else");

    std::uint8_t* const registersOnly = AllocatePages(page * 2);
    UserUcontext* const beforeFpstate = reinterpret_cast<UserUcontext*>(registersOnly + page - offsetof(UserUcontext, mcontext) - offsetof(UserMcontext, fpstate));
    std::memcpy(beforeFpstate, &captured, sizeof(captured));
    ProtectPages(registersOnly + page, page, true);
    Require(!Faults([&] { makecontext_nid_postfix(beforeFpstate, &EntryThunk, 0); }),
        "makecontext stores only the seven registers it changes, so a context whose fpstate is read-only still works");
    const UserMcontext beforeFpstateContext = ReadMcontext(beforeFpstate);
    Require(beforeFpstateContext.rdi == reinterpret_cast<std::uint64_t>(beforeFpstate) && beforeFpstateContext.rip != captured.mcontext.rip &&
            beforeFpstateContext.rsp == beforeFpstateContext.rbx && beforeFpstateContext.rbp == 0,
        "makecontext sets the registers of a context whose fpstate is read-only");
    Require(std::memcmp(beforeFpstateContext.fpstate, captured.mcontext.fpstate, sizeof(captured.mcontext.fpstate)) == 0,
        "makecontext leaves the fpstate of the context as it was");

    std::uint8_t* const readThrough = AllocatePages(page * 2);
    constexpr std::size_t consumed = offsetof(UserUcontext, stackSize) + sizeof(captured.stackSize);
    UserUcontext* const endsAtStackSize = reinterpret_cast<UserUcontext*>(readThrough + page - consumed);
    std::memcpy(endsAtStackSize, &captured, consumed);
    ProtectPages(readThrough + page, page, false);
    Require(!Faults([&] { makecontext_nid_postfix(endsAtStackSize, &EntryThunk, 0); }),
        "makecontext reads only mc_len, the stack pointer and the stack size, so a context that is unreadable after them still works");
    const UserMcontext endsAtStackSizeContext = ReadMcontext(endsAtStackSize);
    Require(endsAtStackSizeContext.rdi == reinterpret_cast<std::uint64_t>(endsAtStackSize) && endsAtStackSizeContext.rip != captured.mcontext.rip &&
            endsAtStackSizeContext.rsp == endsAtStackSizeContext.rbx && endsAtStackSizeContext.rbp == 0,
        "makecontext sets the registers of a context that is unreadable after the stack size");

    std::uint8_t* const afterLength = AllocatePages(page * 2);
    constexpr std::size_t throughLength = offsetof(UserUcontext, mcontext) + offsetof(UserMcontext, len) + sizeof(captured.mcontext.len);
    UserUcontext* const endsAtLength = reinterpret_cast<UserUcontext*>(afterLength + page - throughLength);
    std::memcpy(endsAtLength, &captured, throughLength);
    ProtectPages(afterLength + page, page, false);
    Require(!Faults([&] { makecontext_nid_postfix(endsAtLength, &EntryThunk, 7); }) && ReadMcontextLength(endsAtLength) == 0,
        "makecontext invalidates a context for too many arguments without reading its stack fields");

    std::uint8_t* const afterPointer = AllocatePages(page * 2);
    constexpr std::size_t throughPointer = offsetof(UserUcontext, stackPointer) + sizeof(captured.stackPointer);
    UserUcontext withoutStack = captured;
    withoutStack.stackPointer = nullptr;
    UserUcontext* const endsAtPointer = reinterpret_cast<UserUcontext*>(afterPointer + page - throughPointer);
    std::memcpy(endsAtPointer, &withoutStack, throughPointer);
    ProtectPages(afterPointer + page, page, false);
    Require(!Faults([&] { makecontext_nid_postfix(endsAtPointer, &EntryThunk, 0); }) && ReadMcontextLength(endsAtPointer) == 0,
        "makecontext invalidates a context without a stack pointer without reading the stack size");

    std::uint8_t* const frozenStack = AllocatePages(page);
    ProtectPages(frozenStack, page, true);
    UserUcontext context = captured;
    context.stackPointer = frozenStack;
    context.stackSize = page;
    Require(Faults([&] { makecontext_nid_postfix(&context, &EntryThunk, 0); }), "makecontext faults on a stack it cannot write");
    Require(context.mcontext.rip == captured.mcontext.rip && context.mcontext.len == captured.mcontext.len,
        "a context whose stack cannot be written stays as it was");
}

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "exit-on-return") == 0) return ExitFromContext();
    CheckErrors();
    CheckCapture();
    CheckMakecontextPointers();
    CheckRestore();
    CheckSignalMask();
    std::thread([] {
        CheckConsoleOffsets();
        CheckMakecontext();
        CheckJumpBuffers(false);
        CheckJumpBuffers(true);
        GrowStack(32);
    }).join();
    return 0;
}
