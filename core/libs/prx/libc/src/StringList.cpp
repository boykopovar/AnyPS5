/*
 * Copyright (c) 1994 Christos Zoulas
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS
 * OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

/* Adapted from FreeBSD release/11.4.0 lib/libc/gen/stringlist.c: https://github.com/freebsd/freebsd-src/blob/8c639945a44588f6cfdddfb057bb5aad88735da0/lib/libc/gen/stringlist.c */
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>

namespace {

constexpr std::size_t StringListChunk = 20;
constexpr std::size_t StringListNameChunk = 4096;
constexpr std::size_t StringListNameLimit = 65536;
constexpr int NameTooLong = 63;
constexpr int NoMemory = 12;

[[noreturn]] void StringListFailed() {
    std::fprintf(stderr, "stringlist: %s\n", std::strerror(ENOMEM));
    exit_nid_postfix(1);
    std::abort();
}

StringList LoadList(StringList* list, const char* caller) {
    StringList current{};
    if (!GuestCopyIn_nid_no_patch(&current, list, sizeof(current))) GuestFault_nid_no_patch(caller);
    return current;
}

void StoreList(StringList* list, const StringList& current, const char* caller) {
    if (!GuestCopyOut_nid_no_patch(list, &current, sizeof(current))) GuestFault_nid_no_patch(caller);
}

char* LoadElement(const StringList& list, std::size_t index, const char* caller) {
    char* element = nullptr;
    if (!GuestCopyIn_nid_no_patch(&element, list.sl_str + index, sizeof(element))) GuestFault_nid_no_patch(caller);
    return element;
}

void StoreElement(const StringList& list, std::size_t index, char* element, const char* caller) {
    if (!GuestCopyOut_nid_no_patch(list.sl_str + index, &element, sizeof(element))) GuestFault_nid_no_patch(caller);
}

bool LoadName(const char* name, std::string& wanted, const char* caller) {
    for (std::size_t capacity = StringListNameChunk;; capacity *= 2) {
        const int error = CopyGuestString_nid_no_patch(name, capacity, wanted);
        if (error == 0) return true;
        if (error == NameTooLong) {
            if (capacity >= StringListNameLimit) return false;
            continue;
        }
        if (error == NoMemory) throw std::bad_alloc();
        GuestFault_nid_no_patch(caller);
    }
}

}

extern "C" StringList* APS5_VABI sl_init_nid_postfix() {
    auto* list = static_cast<StringList*>(malloc_nid_postfix(sizeof(StringList)));
    if (list == nullptr) StringListFailed();
    list->sl_cur = 0;
    list->sl_max = StringListChunk;
    list->sl_str = static_cast<char**>(malloc_nid_postfix(list->sl_max * sizeof(char*)));
    if (list->sl_str == nullptr) StringListFailed();
    return list;
}

extern "C" int APS5_VABI sl_add_nid_postfix(StringList* list, char* name) {
    StringList current = LoadList(list, __func__);
    if (!GuestWritable_nid_no_patch(list, sizeof(StringList))) GuestFault_nid_no_patch(__func__);
    if (current.sl_cur == current.sl_max - 1) {
        if (!GuestWritable_nid_no_patch(current.sl_str, current.sl_max * sizeof(char*))) GuestFault_nid_no_patch(__func__);
        current.sl_max += StringListChunk;
        current.sl_str = static_cast<char**>(reallocf_nid_postfix(current.sl_str, current.sl_max * sizeof(char*)));
        if (current.sl_str == nullptr) {
            StoreList(list, current, __func__);
            return -1;
        }
    }
    StoreElement(current, current.sl_cur++, name, __func__);
    StoreList(list, current, __func__);
    return 0;
}

extern "C" void APS5_VABI sl_free_nid_postfix(StringList* list, int all) {
    if (list == nullptr) return;
    const StringList current = LoadList(list, __func__);
    if (current.sl_str != nullptr) {
        if (all) {
            for (std::size_t i = 0; i < current.sl_cur; ++i) free_nid_postfix(LoadElement(current, i, __func__));
        }
        free_nid_postfix(current.sl_str);
    }
    free_nid_postfix(list);
}

extern "C" char* APS5_VABI sl_find_nid_postfix(StringList* list, const char* name) {
    if (list == nullptr) return nullptr;
    const StringList current = LoadList(list, __func__);
    if (current.sl_cur == 0) return nullptr;
    std::string wanted;
    if (!LoadName(name, wanted, __func__)) return nullptr;
    for (std::size_t i = 0; i < current.sl_cur; ++i) {
        char* element = LoadElement(current, i, __func__);
        std::string stored;
        if (!LoadName(element, stored, __func__)) continue;
        if (stored == wanted) return element;
    }
    return nullptr;
}
