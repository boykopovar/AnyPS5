#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/general/AsmMacros.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/System/include/UserContext.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <xmmintrin.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

extern "C" {

void APS5_VABI CallUnwindSetcontext(const UserUcontext* context, std::uint64_t rcx);
void RecordRegisters();
std::uint64_t APS5_VABI CompareFlags(std::uint64_t value, std::uint64_t operand);
void APS5_VABI RecordMask();

std::uint64_t RecordedRegisters[18] = {};
std::uint64_t RecordedSlot = 0;
std::uint32_t RecordedMxcsr = 0;
std::uint16_t RecordedControlWord = 0;
alignas(16) std::uint8_t RecordedXmm[16 * 16] = {};
alignas(16) std::uint8_t CallerXmm[16 * 16] = {};
std::uint32_t CallerMxcsr = 0;
UserUcontext ReturnContext = {};
}

asm(".text\n"
    APS5_ASM_FUNCTION("CallUnwindSetcontext")
    "    sub $8, %rsp\n"
    "    mov %rsi, %rcx\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0x00(%rip), %xmm0\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0x10(%rip), %xmm1\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0x20(%rip), %xmm2\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0x30(%rip), %xmm3\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0x40(%rip), %xmm4\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0x50(%rip), %xmm5\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0x60(%rip), %xmm6\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0x70(%rip), %xmm7\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0x80(%rip), %xmm8\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0x90(%rip), %xmm9\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0xa0(%rip), %xmm10\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0xb0(%rip), %xmm11\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0xc0(%rip), %xmm12\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0xd0(%rip), %xmm13\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0xe0(%rip), %xmm14\n"
    "    movdqu " APS5_ASM_SYMBOL("CallerXmm") "+0xf0(%rip), %xmm15\n"
    "    ldmxcsr " APS5_ASM_SYMBOL("CallerMxcsr") "(%rip)\n"
    "    stc\n"
    "    call " APS5_ASM_SYMBOL("__Ux86_64_setcontext") "\n"
    "    ud2\n"
    APS5_ASM_FUNCTION("RecordRegisters")
    "    mov %rax, " APS5_ASM_SYMBOL("RecordedRegisters") "+0x00(%rip)\n"
    "    mov -8(%rsp), %rax\n"
    "    mov %rax, " APS5_ASM_SYMBOL("RecordedSlot") "(%rip)\n"
    "    pushfq\n"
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
    "    and $-16, %rsp\n"
    "    call " APS5_ASM_SYMBOL("RecordMask") "\n"
    "    lea " APS5_ASM_SYMBOL("ReturnContext") "(%rip), %rdi\n"
    "    call " APS5_ASM_SYMBOL("setcontext_nid_postfix") "\n"
    "    ud2\n"
    APS5_ASM_FUNCTION("CompareFlags")
    "    cmp %rsi, %rdi\n"
    "    pushfq\n"
    "    pop %rax\n"
    "    ret\n");

namespace {

constexpr int GuestSigBlock = 1;
constexpr int GuestSigSetmask = 3;
constexpr std::uint64_t StatusFlags = 0x8d5;
constexpr std::uint64_t ParityAndZero = 0x44;
constexpr std::uint64_t DirectionFlag = 0x400;
constexpr std::uint64_t OwnedFpu = 0x20001;
constexpr std::uint64_t OwnedNone = 0x20000;
constexpr std::uint64_t FormatXmm = 0x10002;
constexpr std::uint64_t FormatX87 = 0x10001;
constexpr std::uint64_t CallerRcx = 0x0123456789abcdefull;
constexpr std::size_t FxsaveImage = 0x120;
constexpr std::size_t FxsaveMxcsr = 24;
constexpr std::size_t FxsaveXmm = 160;
constexpr std::size_t StackBytes = 64 * 1024;
constexpr std::uint32_t BlockedMask[4] = {(1u << 29) | 0x4, 0, 0, 0};

struct alignas(16) Stack {
    unsigned char bytes[StackBytes];
};

Stack g_restoreStack;
std::uint32_t g_recordedMask[4] = {};
int g_recordedErrno = 0;

void Require(bool value, const char* what) {
    if (!value) {
        std::fprintf(stderr, "Unwind setcontext check failed: %s\n", what);
        std::abort();
    }
}

std::uint64_t Pattern(unsigned index) {
    return 0x0101010101010101ull * (index + 1) + 0x0f00000000000000ull;
}

std::uint16_t ControlWord() {
    std::uint16_t control = 0;
    asm volatile("fnstcw %0" : "=m"(control));
    return control;
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    return static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
#endif
}

unsigned char* MapTwoPages(bool firstAccessible) {
    const auto size = PageSize();
#ifdef _WIN32
    auto* pages = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(pages != nullptr, "map two pages");
    DWORD old = 0;
    Require(VirtualProtect(firstAccessible ? pages + size : pages, size, PAGE_NOACCESS, &old) != 0, "make one page inaccessible");
#else
    void* mapped = mmap(nullptr, 2 * size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0);
    Require(mapped != MAP_FAILED, "map two pages");
    auto* pages = static_cast<unsigned char*>(mapped);
    Require(mprotect(firstAccessible ? pages + size : pages, size, PROT_NONE) == 0, "make one page inaccessible");
#endif
    return pages;
}

void UnmapTwoPages(unsigned char* pages) {
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0, "unmap the pages");
#else
    Require(munmap(pages, 2 * PageSize()) == 0, "unmap the pages");
#endif
}

void CurrentMask(std::uint32_t* mask) {
    Require(sigprocmask_nid_postfix(GuestSigBlock, nullptr, mask) == 0, "read the signal mask");
}

void SetMask(const std::uint32_t* mask) {
    Require(sigprocmask_nid_postfix(GuestSigSetmask, mask, nullptr) == 0, "set the signal mask");
}

UserUcontext MakeTarget(std::uint64_t ownedfp, std::uint64_t fpformat, std::uint32_t mxcsr) {
    UserUcontext target{};
    std::memcpy(target.sigmask, BlockedMask, sizeof(BlockedMask));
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
    machine.rflags = 0x8c1 | DirectionFlag;
    machine.len = 0;
    machine.flags = 0xffffffffu;
    machine.ownedfp = ownedfp;
    machine.fpformat = fpformat;
    auto* image = reinterpret_cast<std::uint8_t*>(&target) + FxsaveImage;
    const std::uint16_t control = 0x027f;
    std::memcpy(image, &control, sizeof(control));
    std::memcpy(image + FxsaveMxcsr, &mxcsr, sizeof(mxcsr));
    for (unsigned index = 0; index < 32; ++index) {
        const auto value = Pattern(index + 16);
        std::memcpy(image + FxsaveXmm + index * 8, &value, sizeof(value));
    }
    return target;
}

void PrepareCaller() {
    for (unsigned index = 0; index < 32; ++index) {
        const auto value = Pattern(index + 48);
        std::memcpy(CallerXmm + index * 8, &value, sizeof(value));
    }
    CallerMxcsr = 0x3f80;
}

[[gnu::noinline]] void Restore(const UserUcontext* context) {
    PrepareCaller();
    std::memset(g_restoreStack.bytes, 0x5a, StackBytes);
    volatile int phase = 0;
    Require(getcontext_nid_postfix(&ReturnContext) == 0, "capture the return context");
    if (phase == 0) {
        phase = 1;
        *__error_nid_postfix() = 77;
        CallUnwindSetcontext(context, CallerRcx);

        Require(false, "__Ux86_64_setcontext returned");
    }
}

void CheckRegisters(const UserUcontext& target) {
    const auto& machine = target.mcontext;
    Require(RecordedRegisters[0] == Pattern(0) && RecordedRegisters[1] == Pattern(1) && RecordedRegisters[2] == Pattern(2) && RecordedRegisters[3] == Pattern(3), "rax, rbx, rcx and rdx come from the context");
    Require(RecordedRegisters[4] == Pattern(4) && RecordedRegisters[5] == Pattern(5) && RecordedRegisters[6] == Pattern(6), "rsi, rdi and rbp come from the context");
    Require(RecordedRegisters[8] == Pattern(8) && RecordedRegisters[9] == Pattern(9), "r8 and r9 come from the context");
    for (unsigned index = 12; index < 16; ++index) Require(RecordedRegisters[index] == Pattern(index), "r12 to r15 come from the context");
    Require(RecordedRegisters[7] == machine.rsp, "rsp comes from the context");
    Require(RecordedSlot == machine.rip, "the return address is pushed below the context's rsp");
    Require(RecordedRegisters[10] == CallerRcx, "r10 holds the caller's rcx");
    const auto flags = RecordedRegisters[17];
    const auto r11 = RecordedRegisters[11];
    Require((r11 & StatusFlags) == ParityAndZero && (r11 & ~StatusFlags) == (flags & ~StatusFlags), "r11 holds the flags of the sigprocmask syscall");
    const auto expected = machine.ownedfp == OwnedFpu ? CompareFlags(machine.fpformat, FormatXmm) : CompareFlags(machine.ownedfp, OwnedFpu);
    Require((flags & StatusFlags) == (expected & StatusFlags), "the status flags are those of the last FPU state comparison");
    Require((flags & DirectionFlag) == 0, "mc_rflags is not applied");
}

void CheckMask(const std::uint32_t* expected) {
    Require(std::memcmp(g_recordedMask, expected, sizeof(g_recordedMask)) == 0, "the signal mask at the resumed rip");
}

void CheckContextFpu() {
    UserUcontext before{};
    CurrentMask(before.sigmask);
    const auto mxcsrBefore = _mm_getcsr();
    const auto controlBefore = ControlWord();
    const auto target = MakeTarget(OwnedFpu, FormatXmm, 0x7f80);
    Restore(&target);
    CheckRegisters(target);
    CheckMask(BlockedMask);
    Require(g_recordedErrno == 77, "errno is left alone");
    Require(RecordedMxcsr == 0x7f80 && RecordedControlWord == 0x027f, "MXCSR and the x87 control word come from the image at +0x120");
    for (unsigned index = 0; index < 32; ++index) {
        std::uint64_t value = 0;
        std::memcpy(&value, RecordedXmm + index * 8, sizeof(value));
        Require(value == Pattern(index + 16), "XMM0 to XMM15 come from the image at +0x120");
    }
    std::uint32_t after[4] = {};
    CurrentMask(after);
    Require(std::memcmp(after, before.sigmask, sizeof(after)) == 0, "the return context restores the signal mask");
    Require(_mm_getcsr() == mxcsrBefore && ControlWord() == controlBefore, "the return context restores MXCSR and the x87 control word");
}

void CheckCallerFpu(std::uint64_t ownedfp, std::uint64_t fpformat) {
    const auto controlBefore = ControlWord();
    const auto target = MakeTarget(ownedfp, fpformat, 0x7f80);
    Restore(&target);
    CheckRegisters(target);
    CheckMask(BlockedMask);
    Require(RecordedMxcsr == 0x3f80 && RecordedControlWord == controlBefore, "without an owned XMM image MXCSR and the x87 control word stay as they were");
    for (unsigned index = 0; index < 32; ++index) {
        std::uint64_t value = 0;
        std::memcpy(&value, RecordedXmm + index * 8, sizeof(value));
        Require(value == Pattern(index + 48), "without an owned XMM image XMM0 to XMM15 stay as they were");
    }
}

void CheckUnreadableMask() {
    const auto size = PageSize();
    auto* pages = MapTwoPages(false);
    auto* context = pages + size - 0x20;
    const auto target = MakeTarget(OwnedFpu, FormatXmm, 0x7f80);
    std::memcpy(context + 0x20, reinterpret_cast<const unsigned char*>(&target) + 0x20, sizeof(target) - 0x20);
    std::uint32_t before[4] = {};
    CurrentMask(before);
    Restore(reinterpret_cast<const UserUcontext*>(context));
    CheckRegisters(target);
    CheckMask(before);
    Require(g_recordedErrno == 77, "the failing sigprocmask leaves errno alone");
    Require(RecordedMxcsr == 0x7f80, "the FPU image is restored after the failing sigprocmask");
    UnmapTwoPages(pages);
}

bool Faults(const UserUcontext* context) {
    try {
        __Ux86_64_setcontext(context);
    } catch (const std::runtime_error& error) {
        return std::strstr(error.what(), "__Ux86_64_setcontext") != nullptr && std::strstr(error.what(), "faults on") != nullptr;
    }
    return false;
}

void CheckFaults() {
    std::uint32_t before[4] = {};
    std::uint32_t after[4] = {};
    CurrentMask(before);

    Require(Faults(nullptr), "a null context faults");
    CurrentMask(after);
    Require(std::memcmp(after, before, sizeof(after)) == 0, "a null context leaves the signal mask");

    const auto size = PageSize();
    auto* pages = MapTwoPages(true);
    auto* context = pages + size - 0x40;
    const auto target = MakeTarget(OwnedFpu, FormatXmm, 0x7f80);
    std::memcpy(context, &target, 0x40);
    Require(Faults(reinterpret_cast<const UserUcontext*>(context)), "unreadable registers fault");
    CurrentMask(after);
    Require(std::memcmp(after, BlockedMask, sizeof(after)) == 0, "the signal mask is set before the registers are read");
    SetMask(before);
    UnmapTwoPages(pages);

    auto noStack = MakeTarget(OwnedFpu, FormatXmm, 0x7f80);
    noStack.mcontext.rsp = 0x10;
    Require(Faults(&noStack), "an unwritable return address slot faults");
    SetMask(before);

    auto reserved = MakeTarget(OwnedFpu, FormatXmm, 0x80001f80u);
    Require(Faults(&reserved), "a reserved MXCSR bit in the image faults");
    SetMask(before);

    alignas(16) static unsigned char shifted[sizeof(UserUcontext) + 16];
    const auto aligned = MakeTarget(OwnedFpu, FormatXmm, 0x7f80);
    std::memcpy(shifted + 8, &aligned, sizeof(aligned));
    Require(Faults(reinterpret_cast<const UserUcontext*>(shifted + 8)), "a misaligned image faults when it is restored");
    SetMask(before);
    const auto unowned = MakeTarget(OwnedNone, FormatXmm, 0x7f80);
    std::memcpy(shifted + 8, &unowned, sizeof(unowned));
    Restore(reinterpret_cast<const UserUcontext*>(shifted + 8));
    CheckRegisters(unowned);
    CheckMask(BlockedMask);
}

}

extern "C" void APS5_VABI RecordMask() {
    g_recordedErrno = *__error_nid_postfix();
    CurrentMask(g_recordedMask);
}

int main() {
    CheckContextFpu();
    CheckCallerFpu(OwnedNone, FormatXmm);
    CheckCallerFpu(OwnedFpu, FormatX87);
    CheckCallerFpu(0x20002, FormatXmm);
    CheckUnreadableMask();
    CheckFaults();
    return 0;
}
