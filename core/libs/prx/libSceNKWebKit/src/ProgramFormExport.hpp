#pragma once

#include "prx/libc/include/general/AsmMacros.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

namespace NKWebKit {

template<typename TForm, typename TForm613>
const void* ProgramForm(TForm* form, TForm613* form613) {
    if (ProgramWebKitVersion() == WebKitVersion::V613) return reinterpret_cast<const void*>(form613);
    return reinterpret_cast<const void*>(form);
}

}  // namespace NKWebKit

#define NKWEBKIT_JUMP_TO_PROGRAM_FORM(selector) \
    "push %rdi\n"                               \
    "push %rsi\n"                               \
    "push %rdx\n"                               \
    "push %rcx\n"                               \
    "push %r8\n"                                \
    "push %r9\n"                                \
    "sub $24, %rsp\n"                           \
    "movsd %xmm0, (%rsp)\n"                     \
    "movsd %xmm1, 8(%rsp)\n"                    \
    "call " APS5_ASM_SYMBOL(selector) "\n"      \
    "movsd (%rsp), %xmm0\n"                     \
    "movsd 8(%rsp), %xmm1\n"                    \
    "add $24, %rsp\n"                           \
    "pop %r9\n"                                 \
    "pop %r8\n"                                 \
    "pop %rcx\n"                                \
    "pop %rdx\n"                                \
    "pop %rsi\n"                                \
    "pop %rdi\n"                                \
    "jmp *%rax\n"
