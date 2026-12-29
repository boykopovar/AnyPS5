#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/AsmMacros.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

extern "C" [[noreturn]] void APS5_VABI NKWebKitFrameFault_nid_no_patch(const char* function) {
    GuestFault_nid_no_patch(function);
}

__asm__(".text\n" APS5_ASM_FUNCTION("_ZNK7WebCore5Frame6pageIDEv")
        "test %rdi, %rdi\n"
        "jz 1f\n"
        "mov 0xa0(%rdi), %rdi\n"
        "test %rdi, %rdi\n"
        "jz 1f\n"
        "jmp " APS5_ASM_SYMBOL("_ZNK7WebCore11FrameLoader6pageIDEv") "\n"
        "1:\n"
        "lea 2f(%rip), %rdi\n"
        "jmp " APS5_ASM_SYMBOL("NKWebKitFrameFault_nid_no_patch") "\n"
        "2:\n"
        ".asciz \"_ZNK7WebCore5Frame6pageIDEv\"\n"
        APS5_ASM_FUNCTION_END("_ZNK7WebCore5Frame6pageIDEv"));

__asm__(".text\n" APS5_ASM_FUNCTION("_ZNK7WebCore5Frame7frameIDEv")
        "test %rdi, %rdi\n"
        "jz 1f\n"
        "mov 0xa0(%rdi), %rdi\n"
        "test %rdi, %rdi\n"
        "jz 1f\n"
        "jmp " APS5_ASM_SYMBOL("_ZNK7WebCore11FrameLoader7frameIDEv") "\n"
        "1:\n"
        "lea 2f(%rip), %rdi\n"
        "jmp " APS5_ASM_SYMBOL("NKWebKitFrameFault_nid_no_patch") "\n"
        "2:\n"
        ".asciz \"_ZNK7WebCore5Frame7frameIDEv\"\n"
        APS5_ASM_FUNCTION_END("_ZNK7WebCore5Frame7frameIDEv"));

__asm__(".text\n" APS5_ASM_FUNCTION("_ZNK7WebCore8Document6pageIDEv")
        "test %rdi, %rdi\n"
        "jz 1f\n"
        "mov 0x188(%rdi), %rax\n"
        "test %rax, %rax\n"
        "jz 1f\n"
        "mov 0x8(%rax), %rax\n"
        "test %rax, %rax\n"
        "jz 1f\n"
        "mov 0xa0(%rax), %rdi\n"
        "test %rdi, %rdi\n"
        "jz 1f\n"
        "jmp " APS5_ASM_SYMBOL("_ZNK7WebCore11FrameLoader6pageIDEv") "\n"
        "1:\n"
        "lea 2f(%rip), %rdi\n"
        "jmp " APS5_ASM_SYMBOL("NKWebKitFrameFault_nid_no_patch") "\n"
        "2:\n"
        ".asciz \"_ZNK7WebCore8Document6pageIDEv\"\n"
        APS5_ASM_FUNCTION_END("_ZNK7WebCore8Document6pageIDEv"));

__asm__(".text\n" APS5_ASM_FUNCTION("_ZNK7WebCore9FrameView12tiledBackingEv")
        "test %rdi, %rdi\n"
        "jz 1f\n"
        "mov 0x128(%rdi), %rax\n"
        "test %rax, %rax\n"
        "jz 1f\n"
        "mov 0xc0(%rax), %rax\n"
        "test %rax, %rax\n"
        "jz 3f\n"
        "mov 0x578(%rax), %rax\n"
        "test %rax, %rax\n"
        "jz 3f\n"
        "mov 0xa0(%rax), %rax\n"
        "test %rax, %rax\n"
        "jz 1f\n"
        "mov 0xe8(%rax), %rdi\n"
        "test %rdi, %rdi\n"
        "jz 3f\n"
        "jmp " APS5_ASM_SYMBOL("_ZNK7WebCore18RenderLayerBacking12tiledBackingEv") "\n"
        "3:\n"
        "xor %eax, %eax\n"
        "ret\n"
        "1:\n"
        "lea 2f(%rip), %rdi\n"
        "jmp " APS5_ASM_SYMBOL("NKWebKitFrameFault_nid_no_patch") "\n"
        "2:\n"
        ".asciz \"_ZNK7WebCore9FrameView12tiledBackingEv\"\n"
        APS5_ASM_FUNCTION_END("_ZNK7WebCore9FrameView12tiledBackingEv"));
