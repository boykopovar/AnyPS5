#include "prx/libkernel/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestStacks.hpp"
#include "prx/libc/include/JumpBuffer.hpp"
#include "prx/libc/include/general/AsmMacros.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libkernel/System/include/UserContext.hpp"
#include <cstddef>
#include <cstdint>
#include <cstring>
#ifdef __EMSCRIPTEN__
#include "prx/libc/include/General.hpp"
#else
#include <immintrin.h>
#endif

#ifdef __EMSCRIPTEN__
extern "C" {

int APS5_VABI getcontext_nid_postfix(UserUcontext* context) {
    static_cast<void>(context);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI setcontext_nid_postfix(const UserUcontext* context) {
    static_cast<void>(context);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI swapcontext_nid_postfix(UserUcontext* saved, const UserUcontext* next) {
    static_cast<void>(saved);
    static_cast<void>(next);
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI __Ux86_64_setcontext(const UserUcontext* context) {
    static_cast<void>(context);
    NotImplemented_nid_no_patch(__func__);
}

}
#else
namespace {

struct RegisterFrame {
    std::uint64_t rax;
    std::uint64_t rbx;
    std::uint64_t rcx;
    std::uint64_t rdx;
    std::uint64_t rsi;
    std::uint64_t rdi;
    std::uint64_t rbp;
    std::uint64_t rsp;
    std::uint64_t r8;
    std::uint64_t r9;
    std::uint64_t r10;
    std::uint64_t r11;
    std::uint64_t r12;
    std::uint64_t r13;
    std::uint64_t r14;
    std::uint64_t r15;
    std::uint64_t rip;
    std::uint64_t rflags;
    std::uint64_t cs;
    std::uint64_t ss;
    alignas(16) std::uint8_t fxsave[512];
};

static_assert(offsetof(RegisterFrame, rsp) == 0x38 && offsetof(RegisterFrame, r8) == 0x40 && offsetof(RegisterFrame, r12) == 0x60 && offsetof(RegisterFrame, r15) == 0x78);
static_assert(offsetof(RegisterFrame, rip) == 0x80 && offsetof(RegisterFrame, rflags) == 0x88 && offsetof(RegisterFrame, cs) == 0x90 && offsetof(RegisterFrame, ss) == 0x98);
static_assert(offsetof(RegisterFrame, fxsave) == 0xa0 && sizeof(RegisterFrame) == 0x2a0);

constexpr int GuestEfault = 14;
constexpr int GuestEinval = 22;
constexpr int GuestSigBlock = 1;
constexpr int GuestSigSetmask = 3;
constexpr std::uint64_t CarryFlag = 0x1;
constexpr std::uint64_t ParityFlag = 0x4;
constexpr std::uint64_t AdjustFlag = 0x10;
constexpr std::uint64_t ZeroFlag = 0x40;
constexpr std::uint64_t SignFlag = 0x80;
constexpr std::uint64_t OverflowFlag = 0x800;
constexpr std::uint64_t StatusFlags = CarryFlag | ParityFlag | AdjustFlag | ZeroFlag | SignFlag | OverflowFlag;
constexpr std::uint32_t McontextFlagMask = 0x7;
constexpr std::uint32_t McontextHasFpxstate = 0x4;
constexpr std::uint64_t UserChangeableFlags = 0x254dd5;
constexpr std::uint64_t UserPrivilegeLevel = 3;
constexpr std::uint16_t InitialFpuControlWord = 0x37f;
constexpr std::uint32_t InitialMxcsr = 0x1f80;
constexpr std::size_t FxsaveMxcsr = 24;
constexpr std::size_t FxsaveMxcsrMask = 28;
constexpr std::uint32_t DefaultMxcsrMask = 0xffbf;
constexpr std::size_t UnwindRegisters = offsetof(UserUcontext, mcontext) + offsetof(UserMcontext, rdi);
constexpr std::size_t UnwindFpstate = offsetof(UserUcontext, mcontext) + offsetof(UserMcontext, ownedfp) + sizeof(std::uint64_t);
constexpr std::uintptr_t FxsaveAlignment = 16;

int Fail(int error) {
    *__error_nid_postfix() = error;
    return -1;
}

std::uint32_t HostMxcsrMask() {
    static const std::uint32_t mask = [] {
        alignas(16) std::uint8_t image[512]{};
        _fxsave64(image);
        std::uint32_t value = 0;
        std::memcpy(&value, image + FxsaveMxcsrMask, sizeof(value));
        return value != 0 ? value : DefaultMxcsrMask;
    }();
    return mask;
}

std::uint64_t CompareFlags(std::uint64_t value, std::uint64_t operand) {
    const std::uint64_t result = value - operand;
    std::uint64_t flags = 0;
    if (value < operand) flags |= CarryFlag;
    if (__builtin_parity(static_cast<unsigned>(result & 0xff)) == 0) flags |= ParityFlag;
    if (((value ^ operand ^ result) & AdjustFlag) != 0) flags |= AdjustFlag;
    if (result == 0) flags |= ZeroFlag;
    if ((result >> 63) != 0) flags |= SignFlag;
    if ((((value ^ operand) & (value ^ result)) >> 63) != 0) flags |= OverflowFlag;
    return flags;
}

}

extern "C" [[noreturn]] void APS5_VABI Aps5ContextRestore_nid_no_patch(const RegisterFrame* frame);

#define APS5_CONTEXT_CAPTURE \
    "    pushfq\n" \
    "    push %rbp\n" \
    "    mov %rsp, %rbp\n" \
    "    sub $0x2a0, %rsp\n" \
    "    and $-16, %rsp\n" \
    "    mov %rax, 0x00(%rsp)\n" \
    "    mov %rbx, 0x08(%rsp)\n" \
    "    mov %rcx, 0x10(%rsp)\n" \
    "    mov %rdx, 0x18(%rsp)\n" \
    "    mov %rsi, 0x20(%rsp)\n" \
    "    mov %rdi, 0x28(%rsp)\n" \
    "    mov 0(%rbp), %rax\n" \
    "    mov %rax, 0x30(%rsp)\n" \
    "    lea 24(%rbp), %rax\n" \
    "    mov %rax, 0x38(%rsp)\n" \
    "    mov %r8, 0x40(%rsp)\n" \
    "    mov %r9, 0x48(%rsp)\n" \
    "    mov %r10, 0x50(%rsp)\n" \
    "    mov %r11, 0x58(%rsp)\n" \
    "    mov %r12, 0x60(%rsp)\n" \
    "    mov %r13, 0x68(%rsp)\n" \
    "    mov %r14, 0x70(%rsp)\n" \
    "    mov %r15, 0x78(%rsp)\n" \
    "    mov 16(%rbp), %rax\n" \
    "    mov %rax, 0x80(%rsp)\n" \
    "    mov 8(%rbp), %rax\n" \
    "    mov %rax, 0x88(%rsp)\n" \
    "    xor %eax, %eax\n" \
    "    mov %cs, %ax\n" \
    "    mov %rax, 0x90(%rsp)\n" \
    "    mov %ss, %ax\n" \
    "    mov %rax, 0x98(%rsp)\n" \
    "    fxsave64 0xa0(%rsp)\n"

#define APS5_CONTEXT_RETURN \
    "    mov %rbp, %rsp\n" \
    "    pop %rbp\n" \
    "    lea 8(%rsp), %rsp\n" \
    "    ret\n"

asm(".text\n"
    APS5_ASM_FUNCTION("getcontext_nid_postfix")
    APS5_CONTEXT_CAPTURE
    "    mov %rsp, %rsi\n"
    "    call " APS5_ASM_SYMBOL("Aps5GetcontextFinish_nid_no_patch") "\n"
    APS5_CONTEXT_RETURN
    APS5_ASM_FUNCTION("swapcontext_nid_postfix")
    APS5_CONTEXT_CAPTURE
    "    mov %rsp, %rdx\n"
    "    call " APS5_ASM_SYMBOL("Aps5SwapcontextFinish_nid_no_patch") "\n"
    APS5_CONTEXT_RETURN
    APS5_ASM_FUNCTION("__Ux86_64_setcontext")
    APS5_CONTEXT_CAPTURE
    "    mov %rsp, %rsi\n"
    "    call " APS5_ASM_SYMBOL("Aps5UnwindSetcontextFinish_nid_no_patch") "\n"
    "    mov %rbp, %rsp\n"
    "    pop %rbp\n"
    "    lea 8(%rsp), %rsp\n"
    "    jmp " APS5_ASM_SYMBOL("Aps5UnwindSetcontextFault_nid_no_patch") "\n"
    APS5_ASM_FUNCTION("Aps5ContextRestore_nid_no_patch")
    "    mov %rdi, %r12\n"
    "    xor %eax, %eax\n"
    "    mov %ss, %ax\n"
    "    push %rax\n"
    "    pushq 0x38(%r12)\n"
    "    pushfq\n"
    "    pop %rax\n"
    "    and $-0x254dd6, %rax\n"
    "    mov 0x88(%r12), %rcx\n"
    "    and $0x254dd5, %rcx\n"
    "    or %rcx, %rax\n"
    "    push %rax\n"
    "    xor %eax, %eax\n"
    "    mov %cs, %ax\n"
    "    push %rax\n"
    "    pushq 0x80(%r12)\n"
#ifdef _WIN32
    "    mov 0x38(%r12), %rdi\n"
    "    call GuestStackSwitch_nid_no_patch\n"
#endif
    "    fxrstor64 0xa0(%r12)\n"
    "    mov 0x00(%r12), %rax\n"
    "    mov 0x08(%r12), %rbx\n"
    "    mov 0x10(%r12), %rcx\n"
    "    mov 0x18(%r12), %rdx\n"
    "    mov 0x20(%r12), %rsi\n"
    "    mov 0x28(%r12), %rdi\n"
    "    mov 0x30(%r12), %rbp\n"
    "    mov 0x40(%r12), %r8\n"
    "    mov 0x48(%r12), %r9\n"
    "    mov 0x50(%r12), %r10\n"
    "    mov 0x58(%r12), %r11\n"
    "    mov 0x68(%r12), %r13\n"
    "    mov 0x70(%r12), %r14\n"
    "    mov 0x78(%r12), %r15\n"
    "    mov 0x60(%r12), %r12\n"
    "    iretq\n");

extern "C" {

int APS5_VABI Aps5GetcontextFinish_nid_no_patch(UserUcontext* context, const RegisterFrame* frame) {
    if (context == nullptr) return Fail(GuestEinval);
    UserUcontext captured{};
    sigprocmask_nid_postfix(GuestSigBlock, nullptr, captured.sigmask);

    auto& machine = captured.mcontext;
    machine.rdi = frame->rdi;
    machine.rsi = frame->rsi;
    machine.rcx = frame->rcx;
    machine.r8 = frame->r8;
    machine.r9 = frame->r9;
    machine.rbx = frame->rbx;
    machine.rbp = frame->rbp;
    machine.r10 = frame->r10;
    machine.r11 = frame->r11;
    machine.r12 = frame->r12;
    machine.r13 = frame->r13;
    machine.r14 = frame->r14;
    machine.r15 = frame->r15;
    machine.rip = frame->rip;
    machine.cs = frame->cs;
    machine.rflags = frame->rflags & ~CarryFlag;
    machine.rsp = frame->rsp;
    machine.ss = frame->ss;
    machine.len = sizeof(UserMcontext);
    machine.fpformat = FpFormatXmm;
    machine.ownedfp = FpOwnedFpu;
    const auto identity = JumpBuffer::GuestContextCapture_nid_no_patch(frame->rsp);
    std::memcpy(machine.spare, &identity, sizeof(identity));
    std::memcpy(machine.fpstate, frame->fxsave, sizeof(frame->fxsave));
    if (!GuestCopyOut_nid_no_patch(context, &captured, offsetof(UserUcontext, link))) return Fail(GuestEfault);
    return 0;
}

}

namespace {

enum class FpuSource { Context, Current, Initial };

[[noreturn]] void RestoreContext(const UserUcontext* context, FpuSource fpu) {
    const auto& machine = context->mcontext;
    RegisterFrame frame{};
    frame.rax = machine.rax;
    frame.rbx = machine.rbx;
    frame.rcx = machine.rcx;
    frame.rdx = machine.rdx;
    frame.rsi = machine.rsi;
    frame.rdi = machine.rdi;
    frame.rbp = machine.rbp;
    frame.rsp = machine.rsp;
    frame.r8 = machine.r8;
    frame.r9 = machine.r9;
    frame.r10 = machine.r10;
    frame.r11 = machine.r11;
    frame.r12 = machine.r12;
    frame.r13 = machine.r13;
    frame.r14 = machine.r14;
    frame.r15 = machine.r15;
    frame.rip = machine.rip;
    frame.rflags = machine.rflags;
    std::uint32_t mxcsr = InitialMxcsr;
    if (fpu == FpuSource::Context) {
        std::memcpy(frame.fxsave, machine.fpstate, sizeof(frame.fxsave));
        std::memcpy(&mxcsr, frame.fxsave + FxsaveMxcsr, sizeof(mxcsr));
    } else if (fpu == FpuSource::Current) {
        _fxsave64(frame.fxsave);
        std::memcpy(&mxcsr, frame.fxsave + FxsaveMxcsr, sizeof(mxcsr));
    } else {
        std::memcpy(frame.fxsave, &InitialFpuControlWord, sizeof(InitialFpuControlWord));
    }
    mxcsr &= HostMxcsrMask();
    std::memcpy(frame.fxsave + FxsaveMxcsr, &mxcsr, sizeof(mxcsr));
    sigprocmask_nid_postfix(GuestSigSetmask, context->sigmask, nullptr);
    JumpBuffer::Context identity{};
    std::memcpy(&identity, machine.spare, sizeof(identity));
    JumpBuffer::GuestIoStackRestore_nid_no_patch(machine.rsp, JumpBuffer::GuestContextIdentify_nid_no_patch(identity, machine.rsp));

    Aps5ContextRestore_nid_no_patch(&frame);
}

}

extern "C" {

int APS5_VABI setcontext_nid_postfix(const UserUcontext* context) {
    if (context == nullptr) return Fail(GuestEinval);
    UserUcontext local{};
    if (!GuestCopyIn_nid_no_patch(&local, context, offsetof(UserUcontext, link))) return Fail(GuestEfault);
    const auto& machine = local.mcontext;
    if (machine.len != sizeof(UserMcontext) || (machine.flags & ~McontextFlagMask) != 0) return Fail(GuestEinval);
    RestoreContext(&local, FpuSource::Context);
}

int SigreturnContext_nid_no_patch(const UserUcontext* context) {
    if (context == nullptr) return Fail(GuestEfault);
    UserUcontext local{};
    if (!GuestCopyIn_nid_no_patch(&local, context, sizeof(local))) return Fail(GuestEfault);
    const auto& machine = local.mcontext;
    if ((machine.flags & ~McontextFlagMask) != 0) return Fail(GuestEinval);
    if (((machine.rflags ^ __builtin_ia32_readeflags_u64()) & ~UserChangeableFlags) != 0) return Fail(GuestEinval);
    if ((machine.cs & 3) != UserPrivilegeLevel) NotImplemented_nid_no_patch("sigreturn: a %cs that is not a user selector, for which FreeBSD raises SIGBUS");
    if ((machine.flags & McontextHasFpxstate) != 0) NotImplemented_nid_no_patch("sigreturn: an extended FPU state (_MC_HASFPXSTATE)");
    if (machine.fpformat == FpFormatNodev) RestoreContext(&local, FpuSource::Current);
    if (machine.fpformat != FpFormatXmm) return Fail(GuestEinval);
    if (machine.ownedfp == FpOwnedNone) RestoreContext(&local, FpuSource::Initial);
    if (machine.ownedfp != FpOwnedFpu && machine.ownedfp != FpOwnedPcb) return Fail(GuestEinval);
    RestoreContext(&local, FpuSource::Context);
}

int APS5_VABI Aps5SwapcontextFinish_nid_no_patch(UserUcontext* saved, const UserUcontext* next, const RegisterFrame* frame) {
    if (saved == nullptr || next == nullptr) return Fail(GuestEinval);
    if (const int error = Aps5GetcontextFinish_nid_no_patch(saved, frame)) return error;
    return setcontext_nid_postfix(next);
}

void APS5_VABI Aps5UnwindSetcontextFinish_nid_no_patch(const UserUcontext* context, const RegisterFrame* entry) {
    const auto address = reinterpret_cast<std::uintptr_t>(context);
    const int savedErrno = *__error_nid_postfix();
    sigprocmask_nid_postfix(GuestSigSetmask, context, nullptr);
    *__error_nid_postfix() = savedErrno;
    UserUcontext local{};
    auto* image = reinterpret_cast<std::uint8_t*>(&local);
    if (!GuestCopyIn_nid_no_patch(image + UnwindRegisters, reinterpret_cast<const void*>(address + UnwindRegisters), UnwindFpstate - UnwindRegisters)) return;
    const auto& machine = local.mcontext;
    RegisterFrame frame{};
    std::uint64_t flags = CompareFlags(machine.ownedfp, FpOwnedFpu);
    if (machine.ownedfp == FpOwnedFpu) flags = CompareFlags(machine.fpformat, FpFormatXmm);
    if (machine.ownedfp == FpOwnedFpu && machine.fpformat == FpFormatXmm) {
        if ((address + UnwindFpstate) % FxsaveAlignment != 0) return;
        if (!GuestCopyIn_nid_no_patch(frame.fxsave, reinterpret_cast<const void*>(address + UnwindFpstate), sizeof(frame.fxsave))) return;
        std::uint32_t mxcsr = 0;
        std::memcpy(&mxcsr, frame.fxsave + FxsaveMxcsr, sizeof(mxcsr));
        if ((mxcsr & ~HostMxcsrMask()) != 0) return;
    } else {
        std::memcpy(frame.fxsave, entry->fxsave, sizeof(frame.fxsave));
    }
    frame.rax = machine.rax;
    frame.rbx = machine.rbx;
    frame.rcx = machine.rcx;
    frame.rdx = machine.rdx;
    frame.rsi = machine.rsi;
    frame.rdi = machine.rdi;
    frame.rbp = machine.rbp;
    frame.rsp = machine.rsp;
    frame.r8 = machine.r8;
    frame.r9 = machine.r9;
    frame.r10 = entry->rcx;
    frame.r11 = (entry->rflags & ~StatusFlags) | ZeroFlag | ParityFlag;
    frame.r12 = machine.r12;
    frame.r13 = machine.r13;
    frame.r14 = machine.r14;
    frame.r15 = machine.r15;
    frame.rip = machine.rip;
    frame.rflags = (entry->rflags & ~StatusFlags) | flags;
    const std::uint64_t returnSlot = machine.rsp - sizeof(machine.rip);
    if (!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(returnSlot), &machine.rip, sizeof(machine.rip))) return;
    Aps5ContextRestore_nid_no_patch(&frame);
}

[[noreturn]] void APS5_VABI Aps5UnwindSetcontextFault_nid_no_patch() {
    GuestFault_nid_no_patch("__Ux86_64_setcontext");
}

}
#endif
