/* $OpenBSD: stack.c,v 1.28 2024/03/02 11:20:36 tb Exp $ */
/* Copyright (C) 1995-1998 Eric Young (eay@cryptsoft.com)
 * All rights reserved.
 *
 * This package is an SSL implementation written
 * by Eric Young (eay@cryptsoft.com).
 * The implementation was written so as to conform with Netscapes SSL.
 *
 * This library is free for commercial and non-commercial use as long as
 * the following conditions are aheared to.  The following conditions
 * apply to all code found in this distribution, be it the RC4, RSA,
 * lhash, DES, etc., code; not just the SSL code.  The SSL documentation
 * included with this distribution is covered by the same copyright terms
 * except that the holder is Tim Hudson (tjh@cryptsoft.com).
 *
 * Copyright remains Eric Young's, and as such any Copyright notices in
 * the code are not to be removed.
 * If this package is used in a product, Eric Young should be given attribution
 * as the author of the parts of the library used.
 * This can be in the form of a textual message at program startup or
 * in documentation (online or textual) provided with the package.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *    "This product includes cryptographic software written by
 *     Eric Young (eay@cryptsoft.com)"
 *    The word 'cryptographic' can be left out if the rouines from the library
 *    being used are not cryptographic related :-).
 * 4. If you include any Windows specific code (or a derivative thereof) from
 *    the apps directory (application code) you must include an acknowledgement:
 *    "This product includes software written by Tim Hudson (tjh@cryptsoft.com)"
 *
 * THIS SOFTWARE IS PROVIDED BY ERIC YOUNG ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 * The licence and distribution terms for any publically available version or
 * derivative of this code cannot be changed.  i.e. this code cannot simply be
 * copied and put under another distribution licence
 * [including the GNU Public Licence.]
 */

#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <cerrno>
#include <cstdint>
#include <limits>
#include <memory>
#include <stdexcept>

namespace {

constexpr int MinimumNodes = 4;

struct ErrnoRestore {
    int saved = errno;
    ~ErrnoRestore() { errno = saved; }
};

}

extern "C" {

LibreSslStack* APS5_VABI sk_new_nid_postfix(StackCompare compare) {
    auto* const stack = static_cast<LibreSslStack*>(malloc_nid_postfix(sizeof(LibreSslStack)));
    if (!stack) return nullptr;
    auto** const elements = static_cast<char**>(reallocarray_nid_postfix(nullptr, MinimumNodes, sizeof(char*)));
    if (!elements) {
        free_nid_postfix(stack);
        return nullptr;
    }
    for (int index = 0; index < MinimumNodes; ++index) elements[index] = nullptr;
    stack->data = elements;
    stack->comp = compare;
    stack->numAlloc = MinimumNodes;
    stack->num = 0;
    stack->sorted = 0;
    return stack;
}

void* APS5_VABI sk_value_nid_disambig1_nid_postfix(const LibreSslStack* stack, int index) {
    if (!stack || index < 0) return nullptr;
    LibreSslStack guestStack{};
    int savedErrno = errno;
    bool copied = GuestCopyIn_nid_no_patch(&guestStack, stack, sizeof(guestStack));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("sk_value: unreadable stack");
    if (index >= guestStack.num) return nullptr;
    if (!guestStack.data) throw std::invalid_argument("sk_value: null element array");
    const auto base = reinterpret_cast<std::uintptr_t>(guestStack.data);
    const auto offset = static_cast<std::size_t>(index) * sizeof(char*);
    if (base > std::numeric_limits<std::uintptr_t>::max() - offset - sizeof(char*)) {
        throw std::invalid_argument("sk_value: unreadable element array");
    }
    char* element = nullptr;
    savedErrno = errno;
    copied = GuestCopyIn_nid_no_patch(&element, reinterpret_cast<const char*>(base + offset), sizeof(element));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("sk_value: unreadable element array");
    return element;
}

void* APS5_VABI sk_pop_nid_disambig1_nid_postfix(LibreSslStack* stack) {
    if (!stack) return nullptr;
    LibreSslStack guestStack{};
    int savedErrno = errno;
    bool copied = GuestCopyIn_nid_no_patch(&guestStack, stack, sizeof(guestStack));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("sk_pop: unreadable stack");
    if (guestStack.num <= 0) return nullptr;
    if (!guestStack.data) throw std::invalid_argument("sk_pop: null element array");
    const auto base = reinterpret_cast<std::uintptr_t>(guestStack.data);
    const auto offset = static_cast<std::size_t>(guestStack.num - 1) * sizeof(char*);
    if (base > std::numeric_limits<std::uintptr_t>::max() - offset - sizeof(char*)) {
        throw std::invalid_argument("sk_pop: unreadable element array");
    }
    char* element = nullptr;
    savedErrno = errno;
    copied = GuestCopyIn_nid_no_patch(&element, reinterpret_cast<const char*>(base + offset), sizeof(element));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("sk_pop: unreadable element array");
    const int count = guestStack.num - 1;
    savedErrno = errno;
    copied = GuestCopyOut_nid_no_patch(&stack->num, &count, sizeof(count));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("sk_pop: unwritable stack");
    return element;
}

int APS5_VABI sk_num_nid_disambig1_nid_postfix(const LibreSslStack* stack) {
    if (!stack) return -1;
    LibreSslStack guestStack{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&guestStack, stack, sizeof(guestStack));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("sk_num: unreadable stack");
    return guestStack.num;
}

int APS5_VABI sk_push_nid_postfix(LibreSslStack* stack, void* element) {
    if (!stack) throw std::invalid_argument("sk_push: null stack");
    LibreSslStack guestStack{};
    if (!GuestCopyIn_nid_no_patch(&guestStack, stack, sizeof(guestStack)) || !GuestWritable_nid_no_patch(stack, sizeof(*stack))) {
        throw std::invalid_argument("sk_push: invalid stack");
    }
    if (guestStack.num < 0) throw std::invalid_argument("sk_push: negative element count");
    if (static_cast<long long>(guestStack.numAlloc) <= static_cast<long long>(guestStack.num) + 1) {
        if (guestStack.numAlloc > std::numeric_limits<int>::max() / 2) throw std::length_error("sk_push: element array cannot double");
        if (guestStack.numAlloc <= 0 || guestStack.num > guestStack.numAlloc || (!guestStack.data && guestStack.num != 0)) {
            throw std::invalid_argument("sk_push: invalid element array size");
        }
        auto** const previous = guestStack.data;
        if (previous && !GuestWritable_nid_no_patch(previous, sizeof(char*))) {
            throw std::invalid_argument("sk_push: unwritable element array");
        }
        std::unique_ptr<char*, decltype(&free_nid_postfix)> grown(
            static_cast<char**>(reallocarray_nid_postfix(nullptr, guestStack.numAlloc, 2 * sizeof(char*))), free_nid_postfix);
        if (!grown) return 0;
        const ErrnoRestore restoreErrno;
        const auto usedBytes = static_cast<std::size_t>(guestStack.num) * sizeof(char*);
        if (usedBytes != 0) {
            const GuestArena::HostWrite elementsWrite(grown.get(), usedBytes);
            if (!elementsWrite.Open() || !GuestWritable_nid_no_patch(grown.get(), usedBytes) ||
                !GuestCopyIn_nid_no_patch(grown.get(), previous, usedBytes)) {
                throw std::invalid_argument("sk_push: cannot copy element array");
            }
        }
        guestStack.data = grown.get();
        guestStack.numAlloc *= 2;
        if (!GuestCopyOut_nid_no_patch(stack, &guestStack, sizeof(guestStack))) {
            throw std::invalid_argument("sk_push: unwritable stack");
        }
        grown.release();
        free_nid_postfix(previous);
    }
    if (!guestStack.data) throw std::invalid_argument("sk_push: null element array");
    const auto base = reinterpret_cast<std::uintptr_t>(guestStack.data);
    const auto offset = static_cast<std::size_t>(guestStack.num) * sizeof(char*);
    if (base > std::numeric_limits<std::uintptr_t>::max() - offset - sizeof(char*)) {
        throw std::invalid_argument("sk_push: unwritable element array");
    }
    auto* const slot = reinterpret_cast<void*>(base + offset);
    {
        const ErrnoRestore restoreErrno;
        const GuestArena::HostWrite slotWrite(slot, sizeof(char*));
        if (!slotWrite.Open() || !GuestWritable_nid_no_patch(slot, sizeof(char*))) {
            throw std::invalid_argument("sk_push: unwritable element array");
        }
        guestStack.data[guestStack.num] = static_cast<char*>(element);
    }
    ++guestStack.num;
    guestStack.sorted = 0;
    if (!GuestCopyOut_nid_no_patch(stack, &guestStack, sizeof(guestStack))) {
        throw std::invalid_argument("sk_push: unwritable stack");
    }
    return guestStack.num;
}

void APS5_VABI sk_pop_free_nid_disambig1_nid_postfix(LibreSslStack* stack, StackElementFree release) {
    if (!stack) return;
    LibreSslStack guestStack{};
    int savedErrno = errno;
    bool copied = GuestCopyIn_nid_no_patch(&guestStack, stack, sizeof(guestStack));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument("sk_pop_free: unreadable stack");
    if (guestStack.num > 0) {
        if (!guestStack.data) throw std::invalid_argument("sk_pop_free: null element array");
        const auto base = reinterpret_cast<std::uintptr_t>(guestStack.data);
        const auto span = static_cast<std::size_t>(guestStack.num) * sizeof(char*);
        if (base > std::numeric_limits<std::uintptr_t>::max() - span) {
            throw std::invalid_argument("sk_pop_free: unreadable element array");
        }
        for (int index = 0; index < guestStack.num; ++index) {
            char* element = nullptr;
            savedErrno = errno;
            copied = GuestCopyIn_nid_no_patch(&element,
                reinterpret_cast<const char*>(base + static_cast<std::size_t>(index) * sizeof(char*)), sizeof(element));
            errno = savedErrno;
            if (!copied) throw std::invalid_argument("sk_pop_free: unreadable element array");
            if (!element) continue;
            if (!release) throw std::invalid_argument("sk_pop_free: null free function");
            release(element);
        }
    }
    free_nid_postfix(guestStack.data);
    free_nid_postfix(stack);
}

void APS5_VABI sk_free_nid_postfix(LibreSslStack* stack) {
    if (!stack) return;
    LibreSslStack guestStack{};
    if (!GuestCopyIn_nid_no_patch(&guestStack, stack, sizeof(guestStack))) throw std::invalid_argument("sk_free: unreadable stack");
    free_nid_postfix(guestStack.data);
    free_nid_postfix(stack);
}

}
