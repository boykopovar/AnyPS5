// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/bmalloc/bmalloc/PerProcess.cpp
/*
 * Copyright (C) 2018 Apple Inc. All rights reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE. 
 */

#include "prx/libSceNKWebKit/include/BmallocPerProcessExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>
#include <new>
#include <string>

using namespace NKWebKit::BmallocAbi;

namespace {

std::mutex mutex;
std::array<PerProcessData*, 100> table{};
constexpr std::size_t MaximumDisambiguator = 1u << 16;

void* AllocateZeroed(std::size_t size, std::size_t alignment) {
    const std::size_t allocated = std::max<std::size_t>(size, 1);
    void* memory = ::operator new(allocated, std::align_val_t{std::max(alignment, alignof(std::max_align_t))});
    return std::memset(memory, 0, allocated);
}

}  // namespace

extern "C" {

PerProcessData* APS5_VABI _ZN7bmalloc17getPerProcessDataEjPKcmm(unsigned hash, const char* disambiguator, std::size_t size, std::size_t alignment) {
    const std::lock_guard lock(mutex);
    const char* const function = __func__;
    PerProcessData*& bucket = table[hash % table.size()];
    return NKWebKit::WithProgramLayout<PerProcessData616, PerProcessData613, PerProcessData616>([&]<typename Layout>(std::type_identity<Layout>) {
        auto* const first = reinterpret_cast<Layout*>(bucket);
        for (Layout* entry = first; entry; entry = entry->next) {
            const PerProcessData& data = entry->data;
            if (!disambiguator || !data.disambiguator) GuestFault_nid_no_patch(function);
            std::string stored;
            std::string wanted;
            if (CopyGuestString_nid_no_patch(data.disambiguator, MaximumDisambiguator, stored) != 0 ||
                CopyGuestString_nid_no_patch(disambiguator, MaximumDisambiguator, wanted) != 0)
                GuestFault_nid_no_patch(function);
            if (stored != wanted) continue;
            if (data.size != size || data.alignment != alignment) GuestFault_nid_no_patch(function);
            return &entry->data;
        }
        auto* const entry = new Layout{};
        entry->data = {disambiguator, AllocateZeroed(size, alignment), size, alignment};
        entry->next = first;
        bucket = &entry->data;
        return bucket;
    });
}

}
