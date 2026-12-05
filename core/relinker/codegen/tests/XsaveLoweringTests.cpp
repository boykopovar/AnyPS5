#include <codegen/x86/XsaveLowering.hpp>
#include <codegen/x86/IAmd64OnlyInstructionMatcher.hpp>
#include <codegen/CodegenException.hpp>
#include "LoweringExecution.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>
#if (defined(__linux__) || defined(__APPLE__)) && defined(__x86_64__)
#include <sys/mman.h>
#endif

namespace {

using Bytes = std::vector<std::uint8_t>;

constexpr std::uint8_t kGroup9 = 0xC7;
constexpr std::uint8_t kGroup15 = 0xAE;
constexpr std::uint8_t kXsaveExtension = 4;
constexpr std::uint8_t kXrstorExtension = 5;

void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void requireThrows(const Bytes& bytes, bool restore, const char* message) {
    try {
        if (restore)
            (void)Codegen::DecodeXrstor(bytes.data(), bytes.size());
        else
            (void)Codegen::DecodeXsavec(bytes.data(), bytes.size());
    } catch (const Codegen::CodegenException&) {
        return;
    }
    throw std::runtime_error(message);
}

struct Addressing {
    const char* Name;
    Bytes Memory;
    std::uint8_t RexIndexBase;
};

Bytes site(std::uint8_t opcode, std::uint8_t extension, bool wide, const Addressing& addressing, const Bytes& prefixes = {}) {
    Bytes bytes = prefixes;
    if (wide || addressing.RexIndexBase != 0)
        bytes.push_back(static_cast<std::uint8_t>(0x40 | (wide ? 8 : 0) | addressing.RexIndexBase));
    bytes.insert(bytes.end(), {0x0F, opcode, static_cast<std::uint8_t>(addressing.Memory[0] | (extension << 3))});
    bytes.insert(bytes.end(), addressing.Memory.begin() + 1, addressing.Memory.end());
    return bytes;
}

Bytes body(const Bytes& instruction, bool restore) {
    Codegen::StubBodyBuilder builder;
    if (restore)
        Codegen::EmitXrstor(builder, *Codegen::DecodeXrstor(instruction.data(), instruction.size()));
    else
        Codegen::EmitXsavec(builder, *Codegen::DecodeXsavec(instruction.data(), instruction.size()));
    const auto lowered = builder.Finish();
    return Bytes(lowered.Bytes.begin(), lowered.Bytes.begin() + static_cast<std::ptrdiff_t>(lowered.ReturnBranchOffset));
}

void decoding() {
    const auto plain = Bytes{0x0F, 0xC7, 0x27};
    const auto xsavec = Codegen::DecodeXsavec(plain.data(), plain.size());
    require(xsavec && !xsavec->Wide && xsavec->Memory.Mod == 0 && xsavec->Memory.Rm == 7 && xsavec->Instruction == plain, "XSAVEC [rdi] was not decoded");
    const auto stack = Bytes{0x48, 0x0F, 0xC7, 0x64, 0x24, 0x40};
    const auto stackOperands = Codegen::DecodeXsavec(stack.data(), stack.size());
    require(stackOperands && stackOperands->Wide && stackOperands->Memory.StackBase && stackOperands->Memory.Displacement == 0x40, "XSAVEC64 [rsp+0x40] was not decoded as a stack operand");
    const auto r12 = Bytes{0x41, 0x0F, 0xC7, 0x24, 0x24};
    const auto r12Operands = Codegen::DecodeXsavec(r12.data(), r12.size());
    require(r12Operands && !r12Operands->Wide && !r12Operands->Memory.StackBase && r12Operands->Memory.RexIndexBase == 1, "XSAVEC [r12] was taken for a stack operand");
    const auto rip = Bytes{0x0F, 0xC7, 0x25, 0x00, 0x01, 0x00, 0x00};
    const auto ripOperands = Codegen::DecodeXsavec(rip.data(), rip.size());
    require(ripOperands && ripOperands->Memory.RipRelative && ripOperands->DisplacementOffset == 3 && ripOperands->Memory.Displacement == 0x100, "RIP-relative XSAVEC was not decoded");
    const auto prefixed = Bytes{0x64, 0x67, 0x4B, 0x0F, 0xC7, 0xA4, 0xD1, 0x78, 0x56, 0x34, 0x12};
    const auto prefixedOperands = Codegen::DecodeXsavec(prefixed.data(), prefixed.size());
    require(prefixedOperands && prefixedOperands->Wide && prefixedOperands->Memory.Prefixes == Bytes{0x64, 0x67} && prefixedOperands->Memory.RexIndexBase == 3 && prefixedOperands->Memory.Sib == 0xD1 && prefixedOperands->Memory.Displacement == 0x12345678, "XSAVEC prefixes, extensions or SIB were lost");
    const auto restore = Bytes{0x48, 0x0F, 0xAE, 0x6C, 0x24, 0x40};
    const auto xrstor = Codegen::DecodeXrstor(restore.data(), restore.size());
    require(xrstor && xrstor->Wide && xrstor->Memory.StackBase, "XRSTOR64 [rsp+0x40] was not decoded");
    for (const auto& bytes : {Bytes{0x0F, 0xC7, 0xE7}, Bytes{0x0F, 0xC7, 0x1F}, Bytes{0x0F, 0xC7, 0x2F}, Bytes{0x48, 0x0F, 0xC7, 0x0F}, Bytes{0x0F, 0xC7, 0xF8},
             Bytes{0x66, 0x0F, 0xC7, 0x27}, Bytes{0xF3, 0x0F, 0xC7, 0x27}, Bytes{0xF2, 0x0F, 0xC7, 0x27}, Bytes{0xF0, 0x0F, 0xC7, 0x27}, Bytes{0x0F, 0xAE, 0x27}, Bytes{0x0F, 0xC7}})
        require(!Codegen::DecodeXsavec(bytes.data(), bytes.size()), "A register form, XRSTORS, XSAVES, CMPXCHG16B, RDSEED, a prefixed 0F C7 /4 or XSAVE was taken for XSAVEC");
    for (const auto& bytes : {Bytes{0x0F, 0xAE, 0xE8}, Bytes{0x0F, 0xAE, 0x27}, Bytes{0x0F, 0xAE, 0x37}, Bytes{0x0F, 0xAE, 0x0F}, Bytes{0x66, 0x0F, 0xAE, 0x2F},
             Bytes{0xF3, 0x0F, 0xAE, 0x2F}, Bytes{0xF3, 0x0F, 0xAE, 0xE8}, Bytes{0x0F, 0xC7, 0x2F}})
        require(!Codegen::DecodeXrstor(bytes.data(), bytes.size()), "LFENCE, XSAVE, XSAVEOPT, FXRSTOR, a prefixed 0F AE /5, INCSSP or XSAVES was taken for XRSTOR");
    requireThrows(Bytes{0x0F, 0xC7, 0x27, 0x00}, false, "XSAVEC with trailing bytes was accepted");
    requireThrows(Bytes{0x0F, 0xC7, 0x67}, false, "A truncated XSAVEC was accepted");
    requireThrows(Bytes{0x0F, 0xAE, 0x2F, 0x00}, true, "XRSTOR with trailing bytes was accepted");
}

void stubBytes() {
    const Bytes enter{0x48, 0x8D, 0xA4, 0x24, 0x78, 0xFF, 0xFF, 0xFF, 0x9C, 0x50, 0x51, 0x52, 0x53};
    const Bytes leave{0x5B, 0x5A, 0x59, 0x58, 0x9D, 0x48, 0x8D, 0xA4, 0x24, 0x88, 0x00, 0x00, 0x00};
    Bytes save = enter;
    save.insert(save.end(), {0x48, 0x8D, 0x1F,
        0x31, 0xC9, 0x0F, 0x01, 0xD0, 0x23, 0x44, 0x24, 0x18, 0x23, 0x54, 0x24, 0x08, 0x48, 0xC1, 0xE2, 0x20, 0x48, 0x09, 0xD0, 0x48, 0xA9, 0xF8, 0xFF, 0xFF, 0xFF,
        0x75, 0x4C,
        0x48, 0x89, 0xC1, 0x48, 0x8B, 0x43, 0x18, 0x48, 0x89, 0x44, 0x24, 0x28, 0x48, 0x8B, 0x44, 0x24, 0x18, 0x48, 0x8B, 0x54, 0x24, 0x08,
        0x0F, 0xAE, 0x23, 0x48, 0x89, 0x8B, 0x00, 0x02, 0x00, 0x00, 0x48, 0x0F, 0xBA, 0xE9, 0x3F, 0x48, 0x89, 0x8B, 0x08, 0x02, 0x00, 0x00,
        0x83, 0xE1, 0x06, 0x83, 0xF9, 0x04, 0x75, 0x09, 0x48, 0x8B, 0x44, 0x24, 0x28, 0x48, 0x89, 0x43, 0x18});
    save.insert(save.end(), leave.begin(), leave.end());
    save.insert(save.end(), {0xEB, 0x10});
    save.insert(save.end(), leave.begin(), leave.end());
    save.insert(save.end(), {0x0F, 0xC7, 0x27});
    require(body({0x0F, 0xC7, 0x27}, false) == save, "XSAVEC [rdi] stub does not save with XSAVE and write the compacted header");
    Bytes load = enter;
    load.insert(load.end(), {0x48, 0x8D, 0x1F, 0x31, 0xC9, 0xF6, 0x83, 0x0F, 0x02, 0x00, 0x00, 0x80, 0x74, 0x2A,
        0x0F, 0x01, 0xD0, 0x23, 0x44, 0x24, 0x18, 0x0F, 0xAE, 0x5C, 0x24, 0x28, 0xB9, 0x01, 0x00, 0x00, 0x00, 0xA8, 0x02, 0x74, 0x15,
        0xF6, 0x83, 0x00, 0x02, 0x00, 0x00, 0x02, 0x75, 0x0A, 0xC7, 0x44, 0x24, 0x28, 0x80, 0x1F, 0x00, 0x00, 0xEB, 0x02, 0x31, 0xC9,
        0x48, 0x8B, 0x44, 0x24, 0x18, 0x48, 0x8B, 0x54, 0x24, 0x08, 0x0F, 0xAE, 0x2B, 0x85, 0xC9, 0x74, 0x05, 0x0F, 0xAE, 0x54, 0x24, 0x28});
    load.insert(load.end(), leave.begin(), leave.end());
    require(body({0x0F, 0xAE, 0x2F}, true) == load, "XRSTOR [rdi] stub does not fix MXCSR for a compacted area");
    const auto wideStack = body({0x48, 0x0F, 0xC7, 0x64, 0x24, 0x40}, false);
    const Bytes stackLea{0x48, 0x8D, 0x9C, 0x24, 0xF0, 0x00, 0x00, 0x00};
    require(std::search(wideStack.begin(), wideStack.end(), stackLea.begin(), stackLea.end()) == wideStack.begin() + 13, "XSAVEC64 [rsp+0x40] address does not skip the spill frame");
    const Bytes wideSave{0x48, 0x0F, 0xAE, 0x23};
    require(std::search(wideStack.begin(), wideStack.end(), wideSave.begin(), wideSave.end()) != wideStack.end(), "XSAVEC64 does not save with XSAVE64");
    const auto segment = body({0x64, 0x67, 0x0F, 0xAE, 0x2F}, true);
    for (const auto& expected : {Bytes{0x64, 0x67, 0x48, 0x8D, 0x1F}, Bytes{0x64, 0x67, 0xF6, 0x83, 0x0F, 0x02, 0x00, 0x00, 0x80}, Bytes{0x64, 0x67, 0xF6, 0x83, 0x00, 0x02, 0x00, 0x00, 0x02}, Bytes{0x64, 0x67, 0x0F, 0xAE, 0x2B}})
        require(std::search(segment.begin(), segment.end(), expected.begin(), expected.end()) != segment.end(), "XRSTOR stub lost the segment or address-size prefix of an area access");
    bool thrown = false;
    try {
        (void)body({0x0F, 0xC7, 0xA4, 0x24, 0xFF, 0xFF, 0xFF, 0x7F}, false);
    } catch (const Codegen::CodegenException&) {
        thrown = true;
    }
    require(thrown, "An overflowing XSAVEC stack displacement was silently wrapped");
}

void matching() {
    const Bytes save{0x48, 0x0F, 0xC7, 0x64, 0x24, 0x40};
    const Bytes load{0x48, 0x0F, 0xAE, 0x6C, 0x24, 0x40};
    for (const auto target : {Codegen::Amd64OnlyTarget::Intel, Codegen::Amd64OnlyTarget::Avx, Codegen::Amd64OnlyTarget::FlushOnly}) {
        const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(target);
        require(!matcher->Match(save.data(), save.size()) && !matcher->Match(load.data(), load.size()), "A target other than Rosetta lowered XSAVEC or XRSTOR");
    }
    const auto rosetta = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    const auto xsavec = rosetta->Match(save.data(), save.size());
    require(xsavec && xsavec->InstructionName == "XSAVEC" && xsavec->Lowering == Codegen::Amd64OnlyLowering::Trampoline && !xsavec->Optional && xsavec->RelocatableWindow, "Rosetta mode did not require an XSAVEC stub");
    const auto xrstor = rosetta->Match(load.data(), load.size());
    require(xrstor && xrstor->InstructionName == "XRSTOR" && xrstor->Lowering == Codegen::Amd64OnlyLowering::Trampoline && xrstor->Optional, "Rosetta mode did not offer an optional XRSTOR stub");
    const Bytes shortSave{0x0F, 0xC7, 0x27};
    const Bytes shortLoad{0x0F, 0xAE, 0x2F};
    const std::array<std::span<const std::uint8_t>, 2> sequence{shortSave, shortLoad};
    const auto both = rosetta->MatchSequence(sequence, {});
    require(both && both->InstructionName == "XSAVEC" && !both->Optional, "XSAVEC followed by XRSTOR could not move out of line");
    const std::array<std::span<const std::uint8_t>, 1> alone{shortLoad};
    const auto kept = rosetta->MatchSequence(alone, {});
    require(kept && kept->Optional, "An XRSTOR sequence was not optional");
}

#if (defined(__linux__) || defined(__APPLE__)) && defined(__x86_64__)

struct alignas(64) Machine {
    std::uint8_t In[1024];
    std::uint8_t Out[1024];
    std::uint64_t Gpr[16];
    std::uint64_t Flags;
    std::uint64_t Stack;
    std::uint64_t Code;
};

static_assert(offsetof(Machine, Out) == 1024 && offsetof(Machine, Gpr) == 2048 && offsetof(Machine, Flags) == 2176 && offsetof(Machine, Stack) == 2184 && offsetof(Machine, Code) == 2192);

}

extern "C" void xsave_lowering_run(void* machine);

#if defined(__APPLE__)
#define XSAVE_LOWERING_SYMBOL "_xsave_lowering_run"
#else
#define XSAVE_LOWERING_SYMBOL "xsave_lowering_run"
#endif

asm(
    ".text\n"
    ".p2align 4\n"
    ".globl " XSAVE_LOWERING_SYMBOL "\n"
    XSAVE_LOWERING_SYMBOL ":\n"
    "push %rbp\n"
    "push %rbx\n"
    "push %r12\n"
    "push %r13\n"
    "push %r14\n"
    "push %r15\n"
    "mov %rsp, xsave_lowering_host(%rip)\n"
    "mov %rdi, xsave_lowering_machine(%rip)\n"
    "mov 2192(%rdi), %rax\n"
    "mov %rax, xsave_lowering_code(%rip)\n"
    "mov $7, %eax\n"
    "xor %edx, %edx\n"
    "xrstor64 (%rdi)\n"
    "mov 2048(%rdi), %rax\n"
    "mov 2056(%rdi), %rcx\n"
    "mov 2064(%rdi), %rdx\n"
    "mov 2072(%rdi), %rbx\n"
    "mov 2088(%rdi), %rbp\n"
    "mov 2096(%rdi), %rsi\n"
    "mov 2112(%rdi), %r8\n"
    "mov 2120(%rdi), %r9\n"
    "mov 2128(%rdi), %r10\n"
    "mov 2136(%rdi), %r11\n"
    "mov 2144(%rdi), %r12\n"
    "mov 2152(%rdi), %r13\n"
    "mov 2160(%rdi), %r14\n"
    "mov 2168(%rdi), %r15\n"
    "mov 2184(%rdi), %rsp\n"
    "pushq 2176(%rdi)\n"
    "popfq\n"
    "mov 2104(%rdi), %rdi\n"
    "call *xsave_lowering_code(%rip)\n"
    "pushfq\n"
    "mov %rax, xsave_lowering_scratch(%rip)\n"
    "mov xsave_lowering_machine(%rip), %rax\n"
    "popq 2176(%rax)\n"
    "mov %rsp, 2184(%rax)\n"
    "mov %rcx, 2056(%rax)\n"
    "mov %rdx, 2064(%rax)\n"
    "mov %rbx, 2072(%rax)\n"
    "mov %rbp, 2088(%rax)\n"
    "mov %rsi, 2096(%rax)\n"
    "mov %rdi, 2104(%rax)\n"
    "mov %r8, 2112(%rax)\n"
    "mov %r9, 2120(%rax)\n"
    "mov %r10, 2128(%rax)\n"
    "mov %r11, 2136(%rax)\n"
    "mov %r12, 2144(%rax)\n"
    "mov %r13, 2152(%rax)\n"
    "mov %r14, 2160(%rax)\n"
    "mov %r15, 2168(%rax)\n"
    "mov xsave_lowering_scratch(%rip), %rcx\n"
    "mov %rcx, 2048(%rax)\n"
    "mov %rax, %rdi\n"
    "mov $7, %eax\n"
    "xor %edx, %edx\n"
    "xsave64 1024(%rdi)\n"
    "mov xsave_lowering_host(%rip), %rsp\n"
    "cld\n"
    "fninit\n"
    "ldmxcsr xsave_lowering_mxcsr(%rip)\n"
    "vzeroupper\n"
    "pop %r15\n"
    "pop %r14\n"
    "pop %r13\n"
    "pop %r12\n"
    "pop %rbx\n"
    "pop %rbp\n"
    "ret\n"
    ".data\n"
    ".p2align 3\n"
    "xsave_lowering_host: .quad 0\n"
    "xsave_lowering_machine: .quad 0\n"
    "xsave_lowering_code: .quad 0\n"
    "xsave_lowering_scratch: .quad 0\n"
    "xsave_lowering_mxcsr: .long 0x1f80\n"
    ".text\n");

namespace {

enum Register { Rax, Rcx, Rdx, Rbx, Rsp, Rbp, Rsi, Rdi, R8, R9, R10 };

constexpr std::size_t kPage = 4096;
constexpr std::uint8_t kRedZoneSentinel = 0x5A;
constexpr std::uint64_t kHeaderCompacted = 1ull << 63;
constexpr std::uint32_t kMxcsrDefault = 0x1F80;

enum class Mode { Rdi, Rbx, RcxRbx, R9R10, Rsp, Rip, Rax };

struct ModeCase {
    Mode Kind;
    Addressing Operand;
};

const std::array kModes{
    ModeCase{Mode::Rdi, {"[rdi]", {0x07}, 0}},
    ModeCase{Mode::Rbx, {"[rbx]", {0x03}, 0}},
    ModeCase{Mode::RcxRbx, {"[rcx+rbx*4-0x40]", {0x44, 0x99, 0xC0}, 0}},
    ModeCase{Mode::R9R10, {"[r9+r10*8+0x100]", {0x84, 0xD1, 0x00, 0x01, 0x00, 0x00}, 3}},
    ModeCase{Mode::Rsp, {"[rsp+0x40]", {0x44, 0x24, 0x40}, 0}},
    ModeCase{Mode::Rip, {"[rip]", {0x05, 0x00, 0x00, 0x00, 0x00}, 0}},
    ModeCase{Mode::Rax, {"[rax]", {0x00}, 0}},
};

std::uint64_t rng = 0x9E3779B97F4A7C15ull;
std::uint64_t next() {
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

template<typename TValue>
TValue get(const std::uint8_t* bytes, std::size_t offset) {
    TValue value;
    std::memcpy(&value, bytes + offset, sizeof(value));
    return value;
}

template<typename TValue>
void put(std::uint8_t* bytes, std::size_t offset, TValue value) {
    std::memcpy(bytes + offset, &value, sizeof(value));
}

void makeState(std::uint8_t* area, std::uint16_t fcw, std::uint32_t mxcsr) {
    std::memset(area, 0, 1024);
    put<std::uint16_t>(area, 0, fcw);
    area[4] = 0xFF;
    put<std::uint32_t>(area, 24, mxcsr);
    put<std::uint32_t>(area, 28, 0xFFFF);
    for (unsigned reg = 0; reg < 8; ++reg) {
        put<std::uint64_t>(area, 32 + 16 * reg, next() | (1ull << 63));
        put<std::uint16_t>(area, 40 + 16 * reg, static_cast<std::uint16_t>((0x3FFF + next() % 64 - 32) | ((next() & 1) << 15)));
    }
    for (std::size_t offset = 160; offset < 416; offset += 8) put<std::uint64_t>(area, offset, next());
    for (std::size_t offset = 576; offset < 832; offset += 8) put<std::uint64_t>(area, offset, next());
    put<std::uint64_t>(area, 512, 7);
}

struct Fields {
    std::uint16_t Fcw;
    std::uint16_t Fsw;
    std::uint8_t Ftw;
    std::uint32_t Mxcsr;
    std::uint8_t St[8][10];
    std::uint8_t Xmm[16][16];
    std::uint8_t YmmHigh[16][16];
};

Fields fields(const std::uint8_t* area) {
    Fields out{};
    out.Fcw = get<std::uint16_t>(area, 0);
    out.Fsw = get<std::uint16_t>(area, 2);
    out.Ftw = area[4];
    out.Mxcsr = get<std::uint32_t>(area, 24);
    for (unsigned reg = 0; reg < 8; ++reg) std::memcpy(out.St[reg], area + 32 + 16 * reg, 10);
    for (unsigned reg = 0; reg < 16; ++reg) {
        std::memcpy(out.Xmm[reg], area + 160 + 16 * reg, 16);
        std::memcpy(out.YmmHigh[reg], area + 576 + 16 * reg, 16);
    }
    return out;
}

bool same(const Fields& left, const Fields& right) {
    return left.Fcw == right.Fcw && left.Fsw == right.Fsw && left.Ftw == right.Ftw && left.Mxcsr == right.Mxcsr && std::memcmp(left.St, right.St, sizeof(left.St)) == 0 &&
           std::memcmp(left.Xmm, right.Xmm, sizeof(left.Xmm)) == 0 && std::memcmp(left.YmmHigh, right.YmmHigh, sizeof(left.YmmHigh)) == 0;
}

Fields compactedRestore(const std::uint8_t* area, std::uint64_t rfbm, const Fields& before) {
    const auto present = get<std::uint64_t>(area, 512);
    const auto saved = fields(area);
    auto expected = before;
    if ((rfbm & 1) != 0) {
        if ((present & 1) != 0) {
            expected.Fcw = saved.Fcw;
            expected.Fsw = saved.Fsw;
            expected.Ftw = saved.Ftw;
            std::memcpy(expected.St, saved.St, sizeof(saved.St));
        } else {
            expected.Fcw = 0x037F;
            expected.Fsw = 0;
            expected.Ftw = 0;
            std::memset(expected.St, 0, sizeof(expected.St));
        }
    }
    if ((rfbm & 2) != 0) {
        if ((present & 2) != 0) {
            std::memcpy(expected.Xmm, saved.Xmm, sizeof(saved.Xmm));
            expected.Mxcsr = saved.Mxcsr;
        } else {
            std::memset(expected.Xmm, 0, sizeof(expected.Xmm));
            expected.Mxcsr = kMxcsrDefault;
        }
    }
    if ((rfbm & 4) != 0) {
        if ((present & 4) != 0)
            std::memcpy(expected.YmmHigh, saved.YmmHigh, sizeof(saved.YmmHigh));
        else
            std::memset(expected.YmmHigh, 0, sizeof(expected.YmmHigh));
    }
    return expected;
}

std::uint64_t xcr0() {
    std::uint32_t low = 0;
    std::uint32_t high = 0;
    asm volatile("xgetbv" : "=a"(low), "=d"(high) : "c"(0));
    return (static_cast<std::uint64_t>(high) << 32) | low;
}

struct Layout {
    std::uint8_t* Code;
    std::uint8_t* Area;
    std::uint8_t* Reference;
    std::uint8_t* StackTop;
};

class Harness {
public:
    Harness() {
        region = static_cast<std::uint8_t*>(mmap(nullptr, 6 * kPage, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        require(region != MAP_FAILED, "Cannot map XSAVE lowering test pages");
        layout = {region, region + 2 * kPage, region + 3 * kPage + 1024, region + 5 * kPage + 3072};
    }
    ~Harness() { munmap(region, 6 * kPage); }
    Harness(const Harness&) = delete;
    Harness& operator=(const Harness&) = delete;

    const Layout& Places() const { return layout; }

    void Load(const Bytes& code) {
        require(code.size() < kPage, "XSAVE lowering stub exceeds its code page");
        std::memcpy(layout.Code, code.data(), code.size());
    }

private:
    std::uint8_t* region = nullptr;
    Layout layout{};
};

Bytes native(std::uint8_t opcode, std::uint8_t extension, bool wide) {
    auto bytes = site(opcode, extension, wide, kModes[0].Operand);
    bytes.push_back(0xC3);
    return bytes;
}

Bytes stub(const Codegen::IAmd64OnlyInstructionMatcher& matcher, const Bytes& instruction, std::uint64_t siteAddress, std::uint64_t codeAddress) {
    const auto match = matcher.Match(instruction.data(), instruction.size());
    require(match && match->Lowering == Codegen::Amd64OnlyLowering::Trampoline, "XSAVEC or XRSTOR stub was not produced");
    auto bytes = match->StubBody;
    Codegen::ApplyStubRelocations(bytes, match->Relocations, siteAddress, codeAddress, 0);
    bytes.at(match->ReturnBranchOffset) = 0xC3;
    return bytes;
}

void prepare(Machine& machine, const Layout& layout, Mode mode, std::uint8_t* area, std::uint64_t mask, std::uint64_t flags) {
    for (unsigned reg = 0; reg < 16; ++reg) machine.Gpr[reg] = 0xABCD123456789000ull + reg * 0x1111111111ull;
    machine.Gpr[Rax] = (0xC0DEC0DEull << 32) | (mask & 0xFFFFFFFFull);
    machine.Gpr[Rdx] = (0x5EED5EEDull << 32) | (mask >> 32);
    const auto address = reinterpret_cast<std::uint64_t>(area);
    machine.Stack = reinterpret_cast<std::uint64_t>(layout.StackTop);
    switch (mode) {
    case Mode::Rdi: machine.Gpr[Rdi] = address; break;
    case Mode::Rbx: machine.Gpr[Rbx] = address; break;
    case Mode::RcxRbx: machine.Gpr[Rbx] = 16; machine.Gpr[Rcx] = address + 0x40 - 64; break;
    case Mode::R9R10: machine.Gpr[R10] = 5; machine.Gpr[R9] = address - 0x100 - 40; break;
    case Mode::Rsp: machine.Stack = address - 0x38; break;
    case Mode::Rip: break;
    case Mode::Rax: machine.Gpr[Rax] = address; break;
    }
    machine.Flags = flags;
    machine.Code = reinterpret_cast<std::uint64_t>(layout.Code);
}

std::uint64_t effectiveMask(const Machine& machine) {
    return (machine.Gpr[Rdx] << 32) | (machine.Gpr[Rax] & 0xFFFFFFFFull);
}

void run(Machine& machine) {
    auto* const redZone = reinterpret_cast<std::uint8_t*>(machine.Stack) - 8 - 128;
    std::memset(redZone, kRedZoneSentinel, 128);
    const auto gpr = std::to_array(machine.Gpr);
    const auto flags = machine.Flags;
    const auto stack = machine.Stack;
    xsave_lowering_run(&machine);
    for (unsigned at = 0; at < 128; ++at)
        require(redZone[at] == kRedZoneSentinel, "XSAVE lowering stub wrote into the red zone");
    require(std::equal(gpr.begin(), gpr.end(), machine.Gpr), "XSAVE lowering stub changed a general register");
    require((machine.Flags & 0xCD5) == (flags & 0xCD5), "XSAVE lowering stub changed the flags");
    require(machine.Stack == stack, "XSAVE lowering stub did not restore RSP");
}

void fail(const char* what, const char* mode, bool wide, std::uint64_t save, std::uint64_t restore) {
    char detail[256];
    std::snprintf(detail, sizeof(detail), "%s: %s %s, save mask 0x%llx, restore mask 0x%llx", what, wide ? "REX.W" : "no REX.W", mode,
        static_cast<unsigned long long>(save), static_cast<unsigned long long>(restore));
    throw std::runtime_error(detail);
}

void execution() {
    if (!LoweringExecution::HostExecutes({0x31, 0xC9, 0x0F, 0x01, 0xD0})) {
        std::cout << "skipped: XSAVEC and XRSTOR stub execution, the host does not execute XGETBV\n";
        return;
    }
    const auto enabled = xcr0();
    if ((enabled & 7) != 7) {
        std::cout << "skipped: XSAVEC and XRSTOR stub execution, XCR0 does not enable x87, SSE and AVX state\n";
        return;
    }
    const auto matcher = Codegen::MakeAmd64OnlyInstructionMatcher(Codegen::Amd64OnlyTarget::Rosetta);
    Harness harness;
    const auto& layout = harness.Places();
    Machine machine{};
    std::array<std::uint8_t, 1024> stateA{};
    std::array<std::uint8_t, 1024> stateB{};
    makeState(stateA.data(), 0x027F, 0x3F80);
    makeState(stateB.data(), 0x0E7F, 0x5F80);
    std::memcpy(machine.In, stateA.data(), 1024);
    harness.Load({0xC3});
    prepare(machine, layout, Mode::Rdi, layout.Area, 0, 0x202);
    run(machine);
    const auto loadedA = fields(machine.Out);
    require(same(loadedA, fields(stateA.data())), "The test harness does not round-trip x87, SSE and AVX state");
    std::memcpy(machine.In, stateB.data(), 1024);
    run(machine);
    const auto loadedB = fields(machine.Out);
    std::vector<std::uint64_t> masks{0, 1, 2, 3, 4, 5, 6, 7, 0xFFFFFFFFFFFFFFFFull, 0x0000000100000006ull};
    std::erase_if(masks, [&](std::uint64_t mask) { return (mask & enabled & ~7ull) != 0; });
    std::array<std::uint8_t, 1024> fill{};
    std::uint64_t runs = 0;
    std::uint64_t outside = 0;
    for (const bool wide : {false, true}) {
        for (const auto& mode : kModes) {
            const auto saveSite = site(kGroup9, kXsaveExtension, wide, mode.Operand);
            const auto loadSite = site(kGroup15, kXrstorExtension, wide, mode.Operand);
            const auto codeAddress = reinterpret_cast<std::uint64_t>(layout.Code);
            const auto saveAddress = mode.Kind == Mode::Rip ? reinterpret_cast<std::uint64_t>(layout.Area) - saveSite.size() : codeAddress;
            const auto loadAddress = mode.Kind == Mode::Rip ? reinterpret_cast<std::uint64_t>(layout.Area) - loadSite.size() : codeAddress;
            const auto saveStub = stub(*matcher, saveSite, saveAddress, codeAddress);
            const auto loadStub = stub(*matcher, loadSite, loadAddress, codeAddress);
            for (const auto requested : masks) {
                const std::uint64_t flags = (runs & 1) != 0 ? 0xCD7 : 0x202;
                for (auto& byte : fill) byte = static_cast<std::uint8_t>(next());
                std::memcpy(layout.Area, fill.data(), 1024);
                std::memcpy(layout.Reference, fill.data(), 1024);
                std::memcpy(machine.In, stateA.data(), 1024);
                harness.Load(saveStub);
                prepare(machine, layout, mode.Kind, layout.Area, requested, flags);
                const auto mask = effectiveMask(machine);
                if ((mask & enabled & ~7ull) != 0) {
                    ++outside;
                    continue;
                }
                const auto rfbm = mask & enabled;
                run(machine);
                ++runs;
                require(same(fields(machine.Out), loadedA), "XSAVEC stub changed x87, SSE or AVX state");
                harness.Load(native(kGroup15, kXsaveExtension, wide));
                prepare(machine, layout, Mode::Rdi, layout.Reference, mask, flags);
                run(machine);
                for (std::size_t at = 0; at < 1024; ++at) {
                    if ((at >= 512 && at < 528) || at == 5) continue;
                    const bool kept = at >= 24 && at < 32 && (rfbm & 6) == 4;
                    if (layout.Area[at] != (kept ? fill[at] : layout.Reference[at]))
                        fail(kept ? "XSAVEC stub wrote MXCSR for an AVX-only mask" : "XSAVEC stub area differs from XSAVE outside the header", mode.Operand.Name, wide, mask, ~0ull);
                }
                if (get<std::uint64_t>(layout.Area, 512) != rfbm || get<std::uint64_t>(layout.Area, 520) != (rfbm | kHeaderCompacted))
                    fail("XSAVEC stub header is not XSTATE_BV = RFBM, XCOMP_BV = RFBM | 1 << 63", mode.Operand.Name, wide, mask, ~0ull);
                std::memset(layout.Area + 528, 0, 48);
                std::array<std::uint8_t, 1024> compacted{};
                std::memcpy(compacted.data(), layout.Area, 1024);
                std::array<std::uint8_t, 1024> standard{};
                std::memcpy(standard.data(), layout.Reference, 1024);
                put<std::uint64_t>(standard.data(), 512, get<std::uint64_t>(standard.data(), 512) & rfbm);
                std::memset(standard.data() + 520, 0, 56);
                if ((rfbm & 6) == 0) put<std::uint32_t>(standard.data(), 24, 0x7F80);
                for (const auto restore : masks) {
                    std::memcpy(layout.Area, compacted.data(), 1024);
                    std::memcpy(machine.In, stateB.data(), 1024);
                    harness.Load(loadStub);
                    prepare(machine, layout, mode.Kind, layout.Area, restore, flags ^ 0xCD5);
                    const auto restoreMask = effectiveMask(machine);
                    if ((restoreMask & enabled & ~7ull) != 0) {
                        ++outside;
                        continue;
                    }
                    run(machine);
                    ++runs;
                    if (!same(fields(machine.Out), compactedRestore(compacted.data(), restoreMask & enabled, loadedB)))
                        fail("XRSTOR stub state differs from the SDM compacted form", mode.Operand.Name, wide, mask, restoreMask);
                    require(std::memcmp(layout.Area, compacted.data(), 1024) == 0, "XRSTOR stub wrote to its area");
                    std::memcpy(layout.Area, standard.data(), 1024);
                    run(machine);
                    ++runs;
                    const auto lowered = fields(machine.Out);
                    std::memcpy(layout.Reference, standard.data(), 1024);
                    harness.Load(native(kGroup15, kXrstorExtension, wide));
                    prepare(machine, layout, Mode::Rdi, layout.Reference, restoreMask, flags ^ 0xCD5);
                    run(machine);
                    if (!same(lowered, fields(machine.Out)))
                        fail("XRSTOR stub on a standard area differs from XRSTOR", mode.Operand.Name, wide, mask, restoreMask);
                    std::memcpy(layout.Reference, standard.data(), 1024);
                }
            }
        }
    }
    std::cout << runs << " XSAVEC and XRSTOR stub executions\n";
    if (outside != 0)
        std::cout << "skipped: " << outside << " XSAVEC and XRSTOR stub executions whose [rax] area address requests state beyond x87, SSE and AVX\n";
}

#else

void execution() { std::cout << "XSAVEC and XRSTOR execution checks require a Linux/macOS x86-64 build\n"; }

#endif

}

int main() {
    try {
        decoding();
        stubBytes();
        matching();
        execution();
        std::cout << "XSAVEC and XRSTOR lowering checks passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
