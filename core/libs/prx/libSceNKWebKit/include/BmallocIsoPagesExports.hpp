#pragma once

#include "prx/libSceNKWebKit/include/BmallocIsoHeapExports.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::BmallocAbi {

struct IsoDirectory;

struct IsoDirectoryVtable {
    void (APS5_VABI* completeDestructor)(IsoDirectory* self);
    void (APS5_VABI* deletingDestructor)(IsoDirectory* self);
    void (APS5_VABI* didDecommit)(IsoDirectory* self, unsigned index);
};

struct IsoDirectory {
    const IsoDirectoryVtable* vtable;
};

struct DeferredDecommit {
    IsoDirectory* directory;
    std::uintptr_t page;
    unsigned pageIndex;
};

struct DeferredDecommitVector {
    DeferredDecommit* buffer;
    std::size_t size;
    std::size_t capacity;
};

struct IsoPageBase {
    std::uint8_t flags;
};

constexpr std::uint8_t IsoPageIsShared = 1;
constexpr std::uint8_t IsoPageEligibilityHasBeenNoted = 2;

using IsoHeapScavenge = void (APS5_VABI*)(IsoHeapImplBase* self, DeferredDecommitVector* deferredDecommits);

static_assert(sizeof(DeferredDecommit) == 24);
static_assert(offsetof(DeferredDecommit, page) == 8);
static_assert(offsetof(DeferredDecommit, pageIndex) == 16);
static_assert(sizeof(DeferredDecommitVector) == 24);
static_assert(offsetof(DeferredDecommitVector, size) == 8);
static_assert(offsetof(DeferredDecommitVector, capacity) == 16);
static_assert(sizeof(IsoPageBase) == 1);

}  // namespace NKWebKit::BmallocAbi

extern "C" {

void APS5_VABI _ZN7bmalloc15IsoHeapImplBase11scavengeNowEv(NKWebKit::BmallocAbi::IsoHeapImplBase* self);
void APS5_VABI _ZN7bmalloc15IsoHeapImplBase16finishScavengingERNS_6VectorINS_16DeferredDecommitEEE(NKWebKit::BmallocAbi::IsoHeapImplBase* self, NKWebKit::BmallocAbi::DeferredDecommitVector* deferredDecommits);
void* APS5_VABI _ZN7bmalloc11IsoPageBase18allocatePageMemoryEv();
NKWebKit::BmallocAbi::IsoPageBase* APS5_VABI _ZN7bmalloc13IsoSharedPage9tryCreateEv();

}
