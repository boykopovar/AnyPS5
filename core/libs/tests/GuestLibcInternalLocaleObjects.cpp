#include "prx/libSceLibcInternal/include/Api.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports2.hpp"
#include "prx/libSceLibcInternal/include/InventoryExports6.hpp"
#include "prx/libSceLibcInternal/include/RuntimeInternals.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal locale objects: %s\n", message);
    std::abort();
}

template <typename Function>
bool Throws(Function function) {
    try {
        function();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void* APS5_VABI TestAllocate(std::size_t size) { return std::malloc(size); }
std::array<std::uintptr_t, 2> freed{};
std::size_t freeCount = 0;
void* mappedImplementation = nullptr;

void APS5_VABI TestFree(void* pointer) {
    if (freeCount < freed.size()) freed[freeCount] = reinterpret_cast<std::uintptr_t>(pointer);
    ++freeCount;
    if (pointer != mappedImplementation) std::free(pointer);
}
void* APS5_VABI TestCalloc(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI TestReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI TestAlign(std::size_t, std::size_t size) { return std::malloc(size); }
void* APS5_VABI TestRealign(void* pointer, std::size_t size, std::size_t) { return std::realloc(pointer, size); }
int APS5_VABI TestPosixAlign(void** pointer, std::size_t, std::size_t size) {
    *pointer = std::malloc(size);
    return *pointer ? 0 : 12;
}

void CheckLocinfo() {
    alignas(16) std::array<std::byte, 80> bytes;
    bytes.fill(std::byte{0x5a});
    void* storage = bytes.data() + 8;
    sceLibcInternalLocinfoBaseConstructor_nid_no_patch(storage, "C");
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        Require(bytes[index] == (index >= 8 && index < 72 ? std::byte{} : std::byte{0x5a}), "the C2 constructor clears only the 64-byte object");
    }
    sceLibcInternalLocinfoBaseDestructor_nid_no_patch(storage);
    for (std::size_t index = 0; index < bytes.size(); ++index) {
        Require(bytes[index] == (index >= 8 && index < 72 ? std::byte{} : std::byte{0x5a}), "the D2 destructor leaves the storage untouched");
    }

    Require(Throws([&] { sceLibcInternalLocinfoBaseConstructor_nid_no_patch(storage, "unknown-locale"); }), "an unsupported locale name is rejected");
    Require(Throws([] { sceLibcInternalLocinfoBaseConstructor_nid_no_patch(nullptr, "C"); }), "a null object is rejected");
    Require(Throws([] { sceLibcInternalLocinfoBaseDestructor_nid_no_patch(nullptr); }), "destroying a null object is rejected");
}

void CheckLocimpCopy() {
    std::array<GuestLocale::Facet, 2> facets{};
    std::array<GuestLocale::Facet*, 3> slots{&facets[0], nullptr, &facets[1]};
    GuestLocale::Implementation source{};
    source.base.references = 7;
    source.facets = slots.data();
    source.facetCount = slots.size();
    source.category = 0x3f;
    source.transparent = true;
    source.name = "C";

    GuestLocale::Implementation expected{};
    GuestLocale::Implementation actual{};
    _ZNSt6locale7_LocimpC1ERKS0__nid_postfix(&expected, &source);
    sceLibcInternalLocimpBaseCopyConstructor_nid_no_patch(&actual, &source);

    Require(actual.base.vtable == expected.base.vtable && actual.base.vtable != nullptr, "the copy gets the same vtable as the C1 copy");
    Require(actual.base.references == 1, "the copy starts with one reference");
    Require(actual.facetCount == source.facetCount && actual.category == source.category, "the copy keeps the facet count and categories");
    Require(actual.transparent == source.transparent && actual.name == source.name, "the copy keeps the name and transparency");
    Require(actual.facets != nullptr && actual.facets != source.facets, "the copy owns a new facet vector");
    Require(std::memcmp(actual.facets, slots.data(), sizeof(slots)) == 0, "the copy shares the source facets");
    Require(source.base.references == 7 && source.facets == slots.data(), "the source is unchanged");

    GuestLocale::Implementation empty{};
    empty.name = "C";
    GuestLocale::Implementation emptyCopy{};
    sceLibcInternalLocimpBaseCopyConstructor_nid_no_patch(&emptyCopy, &empty);
    Require(emptyCopy.facetCount == 0 && emptyCopy.facets == nullptr, "a locale without facets copies no vector");

    Require(Throws([&] { sceLibcInternalLocimpBaseCopyConstructor_nid_no_patch(nullptr, &source); }), "a null object is rejected");
    Require(Throws([&] { sceLibcInternalLocimpBaseCopyConstructor_nid_no_patch(&emptyCopy, nullptr); }), "a null source is rejected");

    const auto first = reinterpret_cast<std::uintptr_t>(expected.facets);
    const auto second = reinterpret_cast<std::uintptr_t>(actual.facets);
    freeCount = 0;
    Require(LibcOwnsLocaleVtable_nid_no_patch(expected.base.vtable), "libc owns the copied locale table");
    GuestLocaleFacade copied{&expected};
    _ZNSt6localeD1Ev_nid_no_patch(&copied);
    Require(expected.base.references == 0 && freeCount == 0 && expected.facets[0] == &facets[0],
        "a copied locale counts down to zero without deleting its implementation or vector");
    _ZNSt6locale7_LocimpD1Ev_nid_no_patch(&expected);
    Require(freeCount == 1 && freed[0] == first, "D1 frees the first copy's vector only");
    Require(actual.facets[0] == &facets[0] && actual.facets[2] == &facets[1], "the second copy remains usable");
    _ZNSt6locale7_LocimpD2Ev_nid_no_patch(&actual);
    _ZNSt6locale7_LocimpD2Ev_nid_no_patch(&emptyCopy);
    Require(freeCount == 2 && freed[1] == second, "D2 frees the second copy's vector only");
}


GuestLocale::Facet* deletedFacet = nullptr;
int deleteCalls = 0;

void APS5_VABI CountingDestroy(GuestLocale::Facet*) {}
void APS5_VABI CountingDelete(GuestLocale::Facet* self) {
    deletedFacet = self;
    ++deleteCalls;
}
void APS5_VABI CountingRetain(GuestLocale::Facet* self) { ++self->references; }
GuestLocale::Facet* APS5_VABI CountingRelease(GuestLocale::Facet* self) { return --self->references == 0 ? self : nullptr; }

const GuestLocale::FacetVtable countingVtable{CountingDestroy, CountingDelete, CountingRetain, CountingRelease};

void CheckLocimpLifetime() {
    for (bool transparent : {false, true}) {
        GuestLocale::Implementation base{};
        GuestLocale::Implementation complete{};
        _ZNSt6locale7_LocimpC2Eb_nid_postfix(&base, transparent);
        _ZNSt6locale7_LocimpC1Eb_nid_postfix(&complete, transparent);
        Require(complete.base.vtable == base.base.vtable && complete.base.references == 1, "C1 matches the C2 vtable and starts with one reference");
        Require(complete.transparent == transparent && complete.category == 0 && std::strcmp(complete.name, "*") == 0,
            "C1 records transparency and the unnamed locale");
        Require(complete.facets == nullptr && complete.facetCount == 0, "C1 starts without a vector");
        freeCount = 0;
        _ZNSt6locale7_LocimpD1Ev_nid_no_patch(&complete);
        _ZNSt6locale7_LocimpD2Ev_nid_no_patch(&base);
        Require(freeCount == 0, "empty stack implementations own no heap storage");
    }

    GuestLocale::Facet borrowed{&countingVtable, 1, 0};
    auto* owned = static_cast<GuestLocale::Implementation*>(_Znwm_nid_postfix(sizeof(GuestLocale::Implementation)));
    _ZNSt6locale7_LocimpC1Eb_nid_postfix(owned, false);
    _ZNSt6locale7_Locimp7_AddfacEPNS_5facetEm_nid_postfix(owned, &borrowed, 3);
    const auto vector = reinterpret_cast<std::uintptr_t>(owned->facets);
    const auto object = reinterpret_cast<std::uintptr_t>(owned);
    freeCount = 0;
    _ZNSt6locale7_LocimpD0Ev_nid_postfix(owned);
    Require(freeCount == 2 && freed[0] == vector && freed[1] == object, "D0 frees the vector before the implementation");
    Require(borrowed.references == 1 && deleteCalls == 0, "D0 leaves borrowed facets alone");
}

void CheckEmptyLocale() {
    GuestLocaleFacade first{};
    Require(_ZNSt6locale5emptyEv_nid_no_patch(&first) == &first, "empty returns its result storage");
    auto* impl = first.implementation;
    Require(impl && impl->base.references == 1 && impl->transparent && impl->category == 0, "empty creates one transparent implementation");
    Require(impl->facets == nullptr && impl->facetCount == 0 && std::strcmp(impl->name, "*") == 0, "empty starts unnamed without facets");
    GuestLocale::Facet borrowed{&countingVtable, 1, 0};
    _ZNSt6locale7_Locimp7_AddfacEPNS_5facetEm_nid_postfix(impl, &borrowed, 2);
    GuestLocaleFacade alias{impl};
    impl->base.vtable->retain(&impl->base);
    freeCount = 0;
    _ZNSt6localeD1Ev_nid_no_patch(&first);
    Require(freeCount == 0 && impl->base.references == 1 && alias.implementation->facets[2] == &borrowed,
        "the retained alias keeps its facet vector alive");
    const auto vector = reinterpret_cast<std::uintptr_t>(impl->facets);
    const auto object = reinterpret_cast<std::uintptr_t>(impl);
    _ZNSt6localeD1Ev_nid_no_patch(&alias);
    Require(freeCount == 2 && freed[0] == vector && freed[1] == object, "the last alias releases the implementation and vector");
    Require(borrowed.references == 1 && deleteCalls == 0, "locale destruction leaves borrowed facets alone");

    GuestLocaleFacade none{};
    _ZNSt6localeD1Ev_nid_no_patch(&none);
    Require(freeCount == 2, "a null implementation releases nothing");

    GuestLocale::Implementation custom{};
    custom.base = {&countingVtable, 1, 0};
    GuestLocaleFacade facade{&custom};
    _ZNSt6localeD1Ev_nid_no_patch(&facade);
    Require(custom.base.references == 0 && deleteCalls == 1 && deletedFacet == &custom.base,
        "locale D1 uses the implementation's release and delete callbacks");
    deleteCalls = 0;
    deletedFacet = nullptr;
}

GuestLocale::Facet* releaseResult = nullptr;

GuestLocale::Facet* APS5_VABI RedirectRelease(GuestLocale::Facet* self) {
    --self->references;
    return releaseResult;
}

void CheckLocaleDispatch() {
    auto* classic = _ZNSt6locale7classicEv_nid_no_patch()->implementation;
    const auto references = classic->base.references;
    GuestLocaleFacade held{classic};
    classic->base.vtable->retain(&classic->base);
    freeCount = 0;
    _ZNSt6localeD1Ev_nid_no_patch(&held);
    Require(classic->base.references == references && freeCount == 0, "a classic locale drops its retained reference only");

    const auto* nativeTable = LibcLocimpVtable_nid_no_patch();
    Require(LibcOwnsLocaleVtable_nid_no_patch(classic->base.vtable) && LibcOwnsLocaleVtable_nid_no_patch(nativeTable),
        "libc owns the classic and native locale tables");
    auto callbacks = *nativeTable;
    Require(!LibcOwnsLocaleVtable_nid_no_patch(&callbacks) && !LibcOwnsLocaleVtable_nid_no_patch(nullptr),
        "a byte-identical clone and a null pointer are not owned tables");
    callbacks.deleteObject = CountingDelete;
    GuestLocale::Implementation custom{};
    custom.base = {&callbacks, 1, 0};
    GuestLocaleFacade facade{&custom};
    _ZNSt6localeD1Ev_nid_no_patch(&facade);
    Require(custom.base.references == 0 && deleteCalls == 1 && deletedFacet == &custom.base && freeCount == 0,
        "native release honors a replacement delete callback");
    deleteCalls = 0;
    deletedFacet = nullptr;

    callbacks = *LibcLocimpVtable_nid_no_patch();
    callbacks.release = RedirectRelease;
    custom.base.references = 1;
    GuestLocale::Facet other{&countingVtable, 0, 0};
    releaseResult = &other;
    _ZNSt6localeD1Ev_nid_no_patch(&facade);
    Require(custom.base.references == 0 && deleteCalls == 1 && deletedFacet == &other && freeCount == 0,
        "a replacement release dispatches deletion through the returned facet");
    deleteCalls = 0;
    deletedFacet = nullptr;

    GuestLocaleFacade native{};
    _ZNSt6locale5emptyEv_nid_no_patch(&native);
    const auto address = reinterpret_cast<std::uintptr_t>(native.implementation);
    custom.base.references = 1;
    releaseResult = &native.implementation->base;
    releaseResult->references = 0;
    _ZNSt6localeD1Ev_nid_no_patch(&facade);
    Require(custom.base.references == 0 && freeCount == 1 && freed[0] == address && deleteCalls == 0,
        "a replacement release can return a native implementation for deletion");
    releaseResult = nullptr;
}

void CheckDeletegloballocale() {
    GuestLocale::Implementation locale{};
    locale.base.vtable = &countingVtable;
    locale.base.references = 2;
    GuestLocale::Implementation* reference = &locale;

    _Deletegloballocale_nid_postfix(&reference);
    Require(locale.base.references == 1 && deleteCalls == 0, "a shared locale loses one reference and is kept");
    Require(reference == &locale, "the reference is left as it was");

    _Deletegloballocale_nid_postfix(&reference);
    Require(locale.base.references == 0 && deleteCalls == 1 && deletedFacet == &locale.base, "the last reference deletes the locale");

    GuestLocale::Implementation* none = nullptr;
    _Deletegloballocale_nid_postfix(&none);
    Require(deleteCalls == 1, "a null locale reference is ignored");

    Require(Throws([] { _Deletegloballocale_nid_postfix(nullptr); }), "a null pointer to the reference is rejected");
}

void CheckGlobalLocale() {
    Require(_Getgloballocale_nid_postfix() == nullptr, "the global locale starts null");

    GuestLocale::Implementation first{};
    first.base.vtable = &countingVtable;
    first.base.references = 3;
    GuestLocale::Implementation second{};
    second.base.vtable = &countingVtable;
    second.base.references = 1;

    _Setgloballocale_nid_postfix(&first);
    Require(_Getgloballocale_nid_postfix() == &first, "setting the global locale stores the pointer");
    Require(first.base.references == 3, "setting the global locale does not alter reference counts");

    _Setgloballocale_nid_postfix(&second);
    Require(_Getgloballocale_nid_postfix() == &second, "replacing the global locale updates the stored pointer");
    Require(first.base.references == 3 && second.base.references == 1, "replacing does not release or retain either locale");

    deletedFacet = nullptr;
    deleteCalls = 0;
    auto* stored = static_cast<GuestLocale::Implementation*>(_Getgloballocale_nid_postfix());
    _Deletegloballocale_nid_postfix(&stored);
    Require(second.base.references == 0 && deleteCalls == 1 && deletedFacet == &second.base, "the stored pointer works with _Deletegloballocale");

    _Setgloballocale_nid_postfix(nullptr);
    Require(_Getgloballocale_nid_postfix() == nullptr, "clearing the global locale stores null");
}

void CheckGuardedGuestPointers() {
    struct GuardedPages {
        unsigned char* base = nullptr;
        std::size_t pageSize = 4096;

        GuardedPages() {
#ifdef _WIN32
            SYSTEM_INFO info{};
            GetSystemInfo(&info);
            pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
            base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
            Require(base != nullptr, "allocate guarded pages");
#else
            const long size = sysconf(_SC_PAGESIZE);
            pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
            void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
            Require(mapped != MAP_FAILED, "allocate guarded pages");
            base = static_cast<unsigned char*>(mapped);
#endif
        }

        void Protect() {
#ifdef _WIN32
            DWORD oldProtect = 0;
            Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0, "protect read-only page");
            Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0, "protect guard page");
#else
            Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0, "protect read-only page");
            Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0, "protect guard page");
#endif
        }

        void SetTailWritable(bool writable) {
#ifdef _WIN32
            DWORD oldProtect = 0;
            Require(VirtualProtect(ReadOnly(), pageSize, writable ? PAGE_READWRITE : PAGE_READONLY, &oldProtect) != 0,
                "change split implementation protection");
#else
            Require(mprotect(ReadOnly(), pageSize, writable ? PROT_READ | PROT_WRITE : PROT_READ) == 0,
                "change split implementation protection");
#endif
        }

        ~GuardedPages() {
            if (!base) return;
#ifdef _WIN32
            VirtualFree(base, 0, MEM_RELEASE);
#else
            munmap(base, pageSize * 3);
#endif
        }

        unsigned char* ReadOnly() const { return base + pageSize; }
        unsigned char* Guard() const { return base + pageSize * 2; }
    };

    GuardedPages split;
    auto* impl = reinterpret_cast<GuestLocale::Implementation*>(split.ReadOnly() - sizeof(GuestLocale::Facet));
    mappedImplementation = impl;
    _ZNSt6locale7_LocimpC1Eb_nid_postfix(impl, false);
    GuestLocale::Facet borrowed{&countingVtable, 1, 0};
    _ZNSt6locale7_Locimp7_AddfacEPNS_5facetEm_nid_postfix(impl, &borrowed, 1);
    const auto vector = reinterpret_cast<std::uintptr_t>(impl->facets);
    GuestLocaleFacade facade{impl};
    split.SetTailWritable(false);
    freeCount = 0;
    bool rejected = false;
    try {
        _ZNSt6localeD1Ev_nid_no_patch(&facade);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    Require(rejected && freeCount == 0, "a protected implementation tail prevents the last release");
    Require(facade.implementation == impl && impl->base.references == 1, "failed release preserves the last reference");
    split.SetTailWritable(true);
    Require(impl->facets[1] == &borrowed, "failed release keeps the facet vector intact");
    _ZNSt6localeD1Ev_nid_no_patch(&facade);
    Require(freeCount == 2 && freed[0] == vector && freed[1] == reinterpret_cast<std::uintptr_t>(impl),
        "retry releases the vector and implementation exactly once");
    mappedImplementation = nullptr;

    GuardedPages pages;
    auto* roImpl = reinterpret_cast<GuestLocale::Implementation*>(pages.ReadOnly());
    _ZNSt6locale7_LocimpC2Eb_nid_postfix(roImpl, false);
    pages.Protect();

    GuestLocale::Implementation validImpl{};
    _ZNSt6locale7_LocimpC2Eb_nid_postfix(&validImpl, false);
    GuestLocaleFacade validFacade{&validImpl};
    GuestLocaleFacade outFacade{};

    auto* guarded = reinterpret_cast<GuestLocale::Implementation*>(pages.Guard());
    Require(Throws([&] { _ZNSt6locale7_LocimpC1Eb_nid_postfix(roImpl, true); }), "C1 rejects read-only storage");
    Require(Throws([&] { _ZNSt6locale7_LocimpD1Ev_nid_no_patch(guarded); }), "D1 rejects unreadable storage");
    Require(Throws([&] { _ZNSt6locale7_LocimpD2Ev_nid_no_patch(guarded); }), "D2 rejects unreadable storage");
    Require(Throws([&] { _ZNSt6locale7_LocimpD0Ev_nid_postfix(guarded); }), "D0 rejects unreadable storage");
    Require(Throws([&] { _ZNSt6locale5emptyEv_nid_no_patch(reinterpret_cast<GuestLocaleFacade*>(pages.ReadOnly())); }),
        "empty rejects read-only result storage");
    Require(Throws([&] { _ZNSt6localeD1Ev_nid_no_patch(reinterpret_cast<GuestLocaleFacade*>(pages.Guard())); }),
        "locale D1 rejects unreadable storage");

    errno = 53;
    Require(Throws([&] { _ZNSt6locale7_LocimpC2Eb_nid_postfix(reinterpret_cast<GuestLocale::Implementation*>(pages.Guard()), false); }),
        "_LocimpC2Eb rejects guard page");
    Require(Throws([&] { _ZNSt6locale7_LocimpC2Eb_nid_postfix(reinterpret_cast<GuestLocale::Implementation*>(pages.ReadOnly()), false); }),
        "_LocimpC2Eb rejects read-only page");

    Require(Throws([&] { _ZNSt6locale6globalERKS__nid_postfix(reinterpret_cast<GuestLocaleFacade*>(pages.Guard()), &validFacade); }),
        "locale::global rejects guard result");
    Require(Throws([&] { _ZNSt6locale6globalERKS__nid_postfix(reinterpret_cast<GuestLocaleFacade*>(pages.ReadOnly()), &validFacade); }),
        "locale::global rejects read-only result");
    Require(Throws([&] { _ZNSt6locale6globalERKS__nid_postfix(&outFacade, reinterpret_cast<const GuestLocaleFacade*>(pages.Guard())); }),
        "locale::global rejects guard locale");
    GuestLocaleFacade guardImplFacade{reinterpret_cast<GuestLocale::Implementation*>(pages.Guard())};
    Require(Throws([&] { _ZNSt6locale6globalERKS__nid_postfix(&outFacade, &guardImplFacade); }),
        "locale::global rejects guard locale implementation");
    GuestLocaleFacade roImplFacade{roImpl};
    Require(Throws([&] { _ZNSt6locale6globalERKS__nid_postfix(&outFacade, &roImplFacade); }),
        "locale::global rejects read-only locale implementation");

    Require(Throws([&] { _Deletegloballocale_nid_postfix(pages.Guard()); }),
        "_Deletegloballocale rejects guard reference");

    auto* guardLocale = reinterpret_cast<GuestLocale::Implementation*>(pages.Guard());
    Require(Throws([&] { _Deletegloballocale_nid_postfix(&guardLocale); }),
        "_Deletegloballocale rejects guard locale object");
    GuestLocale::Implementation* roLocaleRef = roImpl;
    Require(Throws([&] { _Deletegloballocale_nid_postfix(&roLocaleRef); }),
        "_Deletegloballocale rejects read-only locale object");

    GuestLocale::Implementation badVtableLocale{};
    badVtableLocale.base.vtable = reinterpret_cast<const GuestLocale::FacetVtable*>(pages.Guard());
    GuestLocale::Implementation* badVtableRef = &badVtableLocale;
    Require(Throws([&] { _Deletegloballocale_nid_postfix(&badVtableRef); }),
        "_Deletegloballocale rejects guard vtable");

    auto redirect = countingVtable;
    redirect.release = RedirectRelease;
    GuestLocale::Implementation source{};
    source.base = {&redirect, 1, 0};
    GuestLocaleFacade redirected{&source};
    releaseResult = &badVtableLocale.base;
    Require(Throws([&] { _ZNSt6localeD1Ev_nid_no_patch(&redirected); }) && source.base.references == 0 && deleteCalls == 0,
        "locale D1 checks the returned facet's vtable after release");
    releaseResult = nullptr;

    GuestLocale::FacetVtable nonExecVtable{CountingDestroy, CountingDelete, CountingRetain,
        reinterpret_cast<GuestLocale::Facet* (APS5_VABI*)(GuestLocale::Facet*)>(pages.ReadOnly())};
    GuestLocale::Implementation nonExecLocale{};
    nonExecLocale.base.vtable = &nonExecVtable;
    GuestLocale::Implementation* nonExecRef = &nonExecLocale;
    Require(Throws([&] { _Deletegloballocale_nid_postfix(&nonExecRef); }),
        "_Deletegloballocale rejects non-executable release callback");

    GuestLocale::FacetVtable nonExecDeleteVtable{CountingDestroy,
        reinterpret_cast<void (APS5_VABI*)(GuestLocale::Facet*)>(pages.ReadOnly()), CountingRetain, CountingRelease};
    GuestLocale::Implementation nonExecDeleteLocale{};
    nonExecDeleteLocale.base.vtable = &nonExecDeleteVtable;
    nonExecDeleteLocale.base.references = 1;
    GuestLocale::Implementation* nonExecDeleteRef = &nonExecDeleteLocale;
    Require(Throws([&] { _Deletegloballocale_nid_postfix(&nonExecDeleteRef); }),
        "_Deletegloballocale rejects non-executable delete callback");

    Require(errno == 53, "guarded pointer checks preserve errno");
}

}

int main() {
    const std::array<void*, 10> api{
        reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestFree),
        reinterpret_cast<void*>(&TestCalloc), reinterpret_cast<void*>(&TestReallocate),
        reinterpret_cast<void*>(&TestAlign), reinterpret_cast<void*>(&TestRealign),
        reinterpret_cast<void*>(&TestPosixAlign), nullptr, nullptr, nullptr};
    ApplicationHeapRegister_nid_no_patch(api.data());

    CheckGuardedGuestPointers();
    CheckLocinfo();
    CheckLocimpCopy();
    CheckLocimpLifetime();
    CheckEmptyLocale();
    CheckLocaleDispatch();
    CheckDeletegloballocale();
    CheckGlobalLocale();

    std::puts("libc internal _Locinfo, _Locimp base-object and global locale checks passed");
    return 0;
}
