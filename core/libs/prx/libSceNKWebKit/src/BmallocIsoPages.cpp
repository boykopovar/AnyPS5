// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/bmalloc/bmalloc/IsoHeapImpl.cpp
/*
 * Copyright (C) 2017 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/include/BmallocIsoPagesExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <algorithm>
#include <cstdint>
#include <new>

using namespace NKWebKit::BmallocAbi;

namespace {

constexpr std::size_t PageSize = 16384;
constexpr int ProtectionReadWrite = 3;
constexpr int MapPrivateAnonymous = 0x1002;
constexpr int AdviceFree = 5;

template<typename TObject>
TObject& Checked(TObject* object, const char* function) {
    if (!object) GuestFault_nid_no_patch(function);
    return *object;
}

class DeferredDecommitList {
public:
    DeferredDecommitList() = default;
    DeferredDecommitList(const DeferredDecommitList&) = delete;
    DeferredDecommitList& operator=(const DeferredDecommitList&) = delete;
    ~DeferredDecommitList() {
        if (list.buffer) munmap_nid_postfix(list.buffer, (list.capacity * sizeof(DeferredDecommit) + PageSize - 1) / PageSize * PageSize);
    }

    DeferredDecommitVector list{};
};

}  // namespace

extern "C" {

void APS5_VABI _ZN7bmalloc15IsoHeapImplBase11scavengeNowEv(IsoHeapImplBase* self) {
    IsoHeapImplBase& heap = Checked(self, __func__);
    DeferredDecommitList deferred;
    reinterpret_cast<IsoHeapScavenge>(const_cast<void*>(heap.vptr[2]))(&heap, &deferred.list);
    _ZN7bmalloc15IsoHeapImplBase16finishScavengingERNS_6VectorINS_16DeferredDecommitEEE(&heap, &deferred.list);
}

void APS5_VABI _ZN7bmalloc15IsoHeapImplBase16finishScavengingERNS_6VectorINS_16DeferredDecommitEEE(IsoHeapImplBase*, DeferredDecommitVector* deferredDecommits) {
    const DeferredDecommitVector& deferred = Checked(deferredDecommits, __func__);
    DeferredDecommit* const end = deferred.buffer + deferred.size;
    std::sort(deferred.buffer, end, [](const DeferredDecommit& first, const DeferredDecommit& second) { return first.page < second.page; });
    for (DeferredDecommit* runStart = deferred.buffer; runStart != end;) {
        if (!runStart->page) GuestFault_nid_no_patch(__func__);
        DeferredDecommit* runEnd = runStart + 1;
        std::uintptr_t next = runStart->page + PageSize;
        while (runEnd != end && runEnd->page == next) {
            ++runEnd;
            next += PageSize;
        }
        if (runEnd != end && runEnd->page < next) GuestFault_nid_no_patch(__func__);
        madvise_nid_postfix(reinterpret_cast<void*>(runStart->page), next - runStart->page, AdviceFree);
        for (; runStart != runEnd; ++runStart) runStart->directory->vtable->didDecommit(runStart->directory, runStart->pageIndex);
    }
}

void* APS5_VABI _ZN7bmalloc11IsoPageBase18allocatePageMemoryEv() {
    void* mapped = mmap_nid_postfix(nullptr, PageSize, ProtectionReadWrite, MapPrivateAnonymous, -1, 0);
    return mapped == reinterpret_cast<void*>(-1) ? nullptr : mapped;
}

IsoPageBase* APS5_VABI _ZN7bmalloc13IsoSharedPage9tryCreateEv() {
    void* memory = _ZN7bmalloc11IsoPageBase18allocatePageMemoryEv();
    return memory ? new (memory) IsoPageBase{IsoPageIsShared | IsoPageEligibilityHasBeenNoted} : nullptr;
}

}
