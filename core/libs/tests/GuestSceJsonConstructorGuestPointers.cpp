#include "prx/libSceJson/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace SceJson;

constexpr int ErrorNotInitialized = static_cast<int>(0x80848110);
constexpr int ErrorAlreadyInitialized = static_cast<int>(0x80848111);

namespace {

long liveAllocations = 0;

void Require(bool condition, int line) {
    if (condition) return;
    std::fprintf(stderr, "libSceJson constructor guest pointer test failed at line %d\n", line);
    std::abort();
}

#define CHECK(cond) Require((cond), __LINE__)

template<typename TCall>
bool Faults(TCall&& call) {
    try {
        call();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

template<typename TCall>
bool FaultsAs(TCall&& call, const char* function) {
    try {
        call();
    } catch (const GuestFaultError& error) {
        return std::string(error.what()).find(function) != std::string::npos;
    }
    return false;
}

void* APS5_VABI TestAllocate(MemAllocator*, std::size_t size, void* userData) {
    CHECK(userData == &liveAllocations);
    ++liveAllocations;
    return std::malloc(size);
}

void APS5_VABI TestDeallocate(MemAllocator*, void* pointer, void* userData) {
    CHECK(userData == &liveAllocations);
    if (pointer != nullptr) --liveAllocations;
    std::free(pointer);
}

void* const AllocatorVtable[] = {nullptr, nullptr, reinterpret_cast<void*>(&TestAllocate), reinterpret_cast<void*>(&TestDeallocate)};
MemAllocator allocator {AllocatorVtable};

struct GuardedPages {
    std::size_t pageSize = 0;
    std::uint8_t* mapped = nullptr;
    std::uint8_t* unmapped = nullptr;
    std::uint8_t* readOnly = nullptr;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize;
        mapped = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE, PAGE_NOACCESS));
        CHECK(mapped != nullptr);
        CHECK(VirtualAlloc(mapped, pageSize, MEM_COMMIT, PAGE_READWRITE) == mapped);
        unmapped = mapped + pageSize;
        readOnly = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        CHECK(readOnly != nullptr);
        std::memset(readOnly, 0xa5, pageSize);
        DWORD previous = 0;
        CHECK(VirtualProtect(readOnly, pageSize, PAGE_READONLY, &previous) != 0);
#else
        pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        void* region = mmap(nullptr, pageSize * 2, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(region != MAP_FAILED);
        CHECK(mprotect(region, pageSize, PROT_READ | PROT_WRITE) == 0);
        mapped = static_cast<std::uint8_t*>(region);
        unmapped = mapped + pageSize;
        void* readonlyRegion = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(readonlyRegion != MAP_FAILED);
        readOnly = static_cast<std::uint8_t*>(readonlyRegion);
        std::memset(readOnly, 0xa5, pageSize);
        CHECK(mprotect(readOnly, pageSize, PROT_READ) == 0);
#endif
        std::memset(mapped, 0xa5, pageSize);
    }

    ~GuardedPages() {
#ifdef _WIN32
        if (mapped) VirtualFree(mapped, 0, MEM_RELEASE);
        if (readOnly) VirtualFree(readOnly, 0, MEM_RELEASE);
#else
        if (mapped) munmap(mapped, pageSize * 2);
        if (readOnly) munmap(readOnly, pageSize);
#endif
    }
};

void CheckRootParamConstructed(const RootParam& root) {
    CHECK(root.callback == nullptr);
    CHECK(root.context == nullptr);
    CHECK(root.nullValue != nullptr);
    CHECK(root.nullValue->type == TypeNull);
}

void CheckBytes(const void* memory, unsigned char expected, std::size_t bytes) {
    const auto* data = static_cast<const unsigned char*>(memory);
    for (std::size_t index = 0; index < bytes; ++index) CHECK(data[index] == expected);
}

void SetPageWritable(void* page, std::size_t size, bool writable) {
#ifdef _WIN32
    DWORD previous = 0;
    CHECK(VirtualProtect(page, size, writable ? PAGE_READWRITE : PAGE_READONLY, &previous) != 0);
#else
    CHECK(mprotect(page, size, writable ? (PROT_READ | PROT_WRITE) : PROT_READ) == 0);
#endif
}

template<typename TObject>
void PlaceObject(void* destination, const TObject& object) {
    std::memcpy(destination, &object, sizeof(object));
}

template<typename TObject>
TObject LoadObject(const void* source) {
    TObject object {};
    std::memcpy(&object, source, sizeof(object));
    return object;
}

void CheckScalarSetters(Value* value) {
    _ZN3sce4Json5Value3setEb_nid_no_patch(value, true);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeBoolean);
    CHECK(*_ZNK3sce4Json5Value10getBooleanEv_nid_no_patch(value));
    _ZN3sce4Json5Value3setEl_nid_no_patch(value, -7);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeInteger);
    CHECK(*_ZNK3sce4Json5Value10getIntegerEv_nid_no_patch(value) == -7);
    _ZN3sce4Json5Value3setEm_nid_no_patch(value, 9);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeUInteger);
    CHECK(*_ZNK3sce4Json5Value11getUIntegerEv_nid_no_patch(value) == 9);
    _ZN3sce4Json5Value3setEd_nid_no_patch(value, 1.5);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeReal);
    CHECK(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(value) == 1.5);
    _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(value, TypeNull);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeNull);
    _ZN3sce4Json5Value3setEb_nid_no_patch(value, false);
    _ZN3sce4Json5Value5clearEv_nid_no_patch(value);
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeNull);
}

int openedReads = 0;

void CountOpenedReads(std::uintptr_t, std::uintptr_t) {
    ++openedReads;
}

void CheckTrappedPage(GuardedPages& pages) {
#ifdef _WIN32
    constexpr std::size_t blockBytes = 65536;
    if (!GuestArena::GuestArenaAvailable_nid_postfix()) {
        std::fprintf(stderr, "trapped page not checked: there is no guest arena\n");
        return;
    }
    auto* const page = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(blockBytes, blockBytes));
    CHECK(page != nullptr);
    GuestArena::GuestArenaCommit_nid_postfix(page, blockBytes, PAGE_READWRITE, blockBytes);
    std::memset(page, 0xa5, blockBytes);
    const auto address = reinterpret_cast<std::uintptr_t>(page);
#else
    auto* const page = pages.mapped;
    const auto address = reinterpret_cast<std::uintptr_t>(page);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(page, pages.pageSize);
    if (!GuestWriteWatch::GuestWriteWatchCovers_nid_postfix(address, pages.pageSize)) {
        std::fprintf(stderr, "trapped page not checked: the write watch does not cover the page\n");
        return;
    }
#endif
    if (!GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&CountOpenedReads)) {
        std::fprintf(stderr, "trapped page not checked: read traps are not available\n");
        return;
    }
    auto* value = reinterpret_cast<Value*>(page);
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(value);
    const auto trapped = [&](auto&& call) {
        openedReads = 0;
        CHECK(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(address, pages.pageSize));
        call();
        CHECK(openedReads == 1);
        GuestWriteWatch::GuestWriteWatchReleaseReads_nid_postfix(address, pages.pageSize);
    };
    trapped([&] { _ZN3sce4Json5Value3setEb_nid_no_patch(value, true); });
    trapped([&] { _ZN3sce4Json5Value3setEl_nid_no_patch(value, -7); });
    trapped([&] { _ZN3sce4Json5Value3setEm_nid_no_patch(value, 9); });
    trapped([&] { _ZN3sce4Json5Value3setEd_nid_no_patch(value, 1.5); });
    CHECK(*_ZNK3sce4Json5Value7getRealEv_nid_no_patch(value) == 1.5);
    trapped([&] { _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(value, TypeString); });
    trapped([&] { _ZN3sce4Json5Value5clearEv_nid_no_patch(value); });
    CHECK(_ZNK3sce4Json5Value7getTypeEv_nid_no_patch(value) == TypeNull);
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(value);
    auto* root = reinterpret_cast<RootParam*>(page + 128);
    _ZN3sce4Json9RootParamC1Ev_nid_no_patch(root);
    trapped([&] { _ZN3sce4Json9RootParamD1Ev_nid_no_patch(root); });
#ifdef _WIN32
    GuestArena::GuestArenaReset_nid_postfix(page, blockBytes);
    GuestArena::GuestArenaRelease_nid_postfix(page, blockBytes);
#else
    CHECK(GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(page, pages.pageSize));
#endif
    std::puts("trapped page checked");
}

}

int main() {
    GuardedPages pages;
    Initializer initializer {};
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&initializer);
    CHECK(!initializer.initialized);
    InitParameter parameter {&allocator, &liveAllocations, 0};

    auto* unmappedInitializer = reinterpret_cast<Initializer*>(pages.unmapped);
    auto* unmappedParameter = reinterpret_cast<InitParameter*>(pages.unmapped);
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(nullptr, &parameter); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&initializer, nullptr); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(unmappedInitializer, &parameter); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&initializer, unmappedParameter); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(!initializer.initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr);
    CHECK(liveAllocations == 0);

    Initializer alreadyInitialized {true};
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, alreadyInitialized);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    CHECK(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(reinterpret_cast<Initializer*>(pages.readOnly), &parameter) == ErrorAlreadyInitialized);
    CHECK(LoadObject<Initializer>(pages.readOnly).initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr);

    Initializer pending {};
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, pending);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(reinterpret_cast<Initializer*>(pages.readOnly), &parameter); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(!LoadObject<Initializer>(pages.readOnly).initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr);
    CHECK(liveAllocations == 0);

    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, parameter);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    Initializer readOnlyParameterInitializer {};
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&readOnlyParameterInitializer);
    CHECK(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&readOnlyParameterInitializer, reinterpret_cast<InitParameter*>(pages.readOnly)) == 0);
    CHECK(readOnlyParameterInitializer.initialized);
    CHECK(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(&readOnlyParameterInitializer) == 0);
    CHECK(liveAllocations == 0);

    auto* straddlingParameter = pages.mapped + pages.pageSize - 8;
    PlaceObject(pages.mapped + 32, parameter);
    std::memcpy(straddlingParameter, pages.mapped + 32, 8);
    Initializer straddlingParameterInitializer {};
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&straddlingParameterInitializer);
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&straddlingParameterInitializer, reinterpret_cast<InitParameter*>(straddlingParameter)); }, "_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch"));
    CHECK(!straddlingParameterInitializer.initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch == nullptr);
    CHECK(liveAllocations == 0);
    std::memset(pages.mapped + pages.pageSize - 8, 0xa5, 8);

    auto* mappedInitializer = reinterpret_cast<Initializer*>(pages.mapped + 128);
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(mappedInitializer);
    CHECK(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(mappedInitializer, &parameter) == 0);
    CHECK(mappedInitializer->initialized);
    CHECK(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(mappedInitializer) == 0);
    CHECK(!mappedInitializer->initialized);
    CHECK(liveAllocations == 0);

    SetPageWritable(pages.readOnly, pages.pageSize, true);
    std::memset(pages.readOnly, 0xa5, pages.pageSize);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    std::memset(pages.mapped, 0xa5, pages.pageSize);

    CHECK(_ZN3sce4Json11Initializer10initializeEPKNS0_13InitParameterE_nid_no_patch(&initializer, &parameter) == 0);

    RootParam root {};
    std::memset(&root, 0xa5, sizeof(root));
    _ZN3sce4Json9RootParamC1Ev_nid_no_patch(&root);
    CheckRootParamConstructed(root);
    _ZN3sce4Json9RootParamD1Ev_nid_no_patch(&root);

    RootParam rootC2 {};
    std::memset(&rootC2, 0xa5, sizeof(rootC2));
    _ZN3sce4Json9RootParamC2Ev_nid_no_patch(&rootC2);
    CheckRootParamConstructed(rootC2);
    _ZN3sce4Json9RootParamD2Ev_nid_no_patch(&rootC2);

    Initializer initializerC2 {};
    initializerC2.initialized = true;
    _ZN3sce4Json11InitializerC2Ev_nid_no_patch(&initializerC2);
    CHECK(!initializerC2.initialized);

    auto* mappedRoot = reinterpret_cast<RootParam*>(pages.mapped + 64);
    std::memset(mappedRoot, 0xa5, sizeof(RootParam));
    _ZN3sce4Json9RootParamC1Ev_nid_no_patch(mappedRoot);
    CheckRootParamConstructed(*mappedRoot);
    _ZN3sce4Json9RootParamD1Ev_nid_no_patch(mappedRoot);

    mappedInitializer->initialized = true;
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(mappedInitializer);
    CHECK(!mappedInitializer->initialized);

    auto* lastByteInitializer = reinterpret_cast<Initializer*>(pages.mapped + pages.pageSize - 1);
    *lastByteInitializer = Initializer{true};
    _ZN3sce4Json11InitializerC2Ev_nid_no_patch(lastByteInitializer);
    CHECK(!lastByteInitializer->initialized);
    std::memset(pages.mapped + pages.pageSize - 8, 0xa5, 8);

    const long allocationsBeforeFaults = liveAllocations;

    CHECK(Faults([] { _ZN3sce4Json9RootParamC1Ev_nid_no_patch(nullptr); }));
    CHECK(Faults([] { _ZN3sce4Json9RootParamC2Ev_nid_no_patch(nullptr); }));
    CHECK(FaultsAs([] { _ZN3sce4Json9RootParamD1Ev_nid_no_patch(nullptr); }, "_ZN3sce4Json9RootParamD1Ev_nid_no_patch"));
    CHECK(FaultsAs([] { _ZN3sce4Json9RootParamD2Ev_nid_no_patch(nullptr); }, "_ZN3sce4Json9RootParamD2Ev_nid_no_patch"));
    CHECK(Faults([] { _ZN3sce4Json11InitializerC1Ev_nid_no_patch(nullptr); }));
    CHECK(Faults([] { _ZN3sce4Json11InitializerC2Ev_nid_no_patch(nullptr); }));

    auto* unmappedRoot = reinterpret_cast<RootParam*>(pages.unmapped);
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC1Ev_nid_no_patch(unmappedRoot); }));
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC2Ev_nid_no_patch(unmappedRoot); }));
    CHECK(FaultsAs([&] { _ZN3sce4Json9RootParamD1Ev_nid_no_patch(unmappedRoot); }, "_ZN3sce4Json9RootParamD1Ev_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json9RootParamD2Ev_nid_no_patch(unmappedRoot); }, "_ZN3sce4Json9RootParamD2Ev_nid_no_patch"));
    CHECK(Faults([&] { _ZN3sce4Json11InitializerC1Ev_nid_no_patch(unmappedInitializer); }));
    CHECK(Faults([&] { _ZN3sce4Json11InitializerC2Ev_nid_no_patch(unmappedInitializer); }));

    auto* readOnlyRoot = reinterpret_cast<RootParam*>(pages.readOnly);
    auto* readOnlyInitializer = reinterpret_cast<Initializer*>(pages.readOnly);
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC1Ev_nid_no_patch(readOnlyRoot); }));
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC2Ev_nid_no_patch(readOnlyRoot); }));
    CHECK(Faults([&] { _ZN3sce4Json11InitializerC1Ev_nid_no_patch(readOnlyInitializer); }));
    CHECK(Faults([&] { _ZN3sce4Json11InitializerC2Ev_nid_no_patch(readOnlyInitializer); }));
    CheckBytes(pages.readOnly, 0xa5, sizeof(RootParam));

    auto* straddlingRoot = reinterpret_cast<RootParam*>(pages.mapped + pages.pageSize - 8);
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC1Ev_nid_no_patch(straddlingRoot); }));
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC2Ev_nid_no_patch(straddlingRoot); }));
    CheckBytes(pages.mapped + pages.pageSize - 8, 0xa5, 8);

    CHECK(liveAllocations == allocationsBeforeFaults);

    Value hostValue {};
    _ZN3sce4Json5ValueC1Ev_nid_no_patch(&hostValue);
    CheckScalarSetters(&hostValue);

    auto* mappedValue = pages.mapped + 64;
    PlaceObject(mappedValue, hostValue);
    CheckScalarSetters(reinterpret_cast<Value*>(mappedValue));
    _ZN3sce4Json5ValueD1Ev_nid_no_patch(reinterpret_cast<Value*>(mappedValue));

    auto* unmappedValue = reinterpret_cast<Value*>(pages.unmapped);
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEb_nid_no_patch(nullptr, true); }, "_ZN3sce4Json5Value3setEb_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEb_nid_no_patch(unmappedValue, true); }, "_ZN3sce4Json5Value3setEb_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEl_nid_no_patch(unmappedValue, 1); }, "_ZN3sce4Json5Value3setEl_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEm_nid_no_patch(unmappedValue, 2); }, "_ZN3sce4Json5Value3setEm_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEd_nid_no_patch(unmappedValue, 3.5); }, "_ZN3sce4Json5Value3setEd_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(unmappedValue, TypeBoolean); }, "_ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value5clearEv_nid_no_patch(unmappedValue); }, "_ZN3sce4Json5Value5clearEv_nid_no_patch"));

    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, hostValue);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    auto* readOnlyValue = reinterpret_cast<Value*>(pages.readOnly);
    const Value readOnlyBefore = LoadObject<Value>(pages.readOnly);
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEb_nid_no_patch(readOnlyValue, true); }, "_ZN3sce4Json5Value3setEb_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEl_nid_no_patch(readOnlyValue, 1); }, "_ZN3sce4Json5Value3setEl_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEm_nid_no_patch(readOnlyValue, 2); }, "_ZN3sce4Json5Value3setEm_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEd_nid_no_patch(readOnlyValue, 3.5); }, "_ZN3sce4Json5Value3setEd_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(readOnlyValue, TypeInteger); }, "_ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value5clearEv_nid_no_patch(readOnlyValue); }, "_ZN3sce4Json5Value5clearEv_nid_no_patch"));
    CHECK(std::memcmp(pages.readOnly, &readOnlyBefore, sizeof(Value)) == 0);

    auto* straddlingValue = pages.mapped + pages.pageSize - 8;
    std::memcpy(straddlingValue, &hostValue, 8);
    const unsigned char straddlingBefore[8] = {
        straddlingValue[0], straddlingValue[1], straddlingValue[2], straddlingValue[3],
        straddlingValue[4], straddlingValue[5], straddlingValue[6], straddlingValue[7]};
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEb_nid_no_patch(reinterpret_cast<Value*>(straddlingValue), true); }, "_ZN3sce4Json5Value3setEb_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEl_nid_no_patch(reinterpret_cast<Value*>(straddlingValue), 1); }, "_ZN3sce4Json5Value3setEl_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEm_nid_no_patch(reinterpret_cast<Value*>(straddlingValue), 2); }, "_ZN3sce4Json5Value3setEm_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setEd_nid_no_patch(reinterpret_cast<Value*>(straddlingValue), 3.5); }, "_ZN3sce4Json5Value3setEd_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch(reinterpret_cast<Value*>(straddlingValue), TypeReal); }, "_ZN3sce4Json5Value3setENS0_9ValueTypeE_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json5Value5clearEv_nid_no_patch(reinterpret_cast<Value*>(straddlingValue)); }, "_ZN3sce4Json5Value5clearEv_nid_no_patch"));
    CHECK(std::memcmp(straddlingValue, straddlingBefore, 8) == 0);
    std::memset(pages.mapped + pages.pageSize - 8, 0xa5, 8);

    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer9terminateEv_nid_no_patch(nullptr); }, "_ZN3sce4Json11Initializer9terminateEv_nid_no_patch"));
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer9terminateEv_nid_no_patch(unmappedInitializer); }, "_ZN3sce4Json11Initializer9terminateEv_nid_no_patch"));
    CHECK(initializer.initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch != nullptr);

    Initializer idle {false};
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, idle);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    CHECK(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(reinterpret_cast<Initializer*>(pages.readOnly)) == ErrorNotInitialized);
    CHECK(!LoadObject<Initializer>(pages.readOnly).initialized);

    Initializer live {true};
    SetPageWritable(pages.readOnly, pages.pageSize, true);
    PlaceObject(pages.readOnly, live);
    SetPageWritable(pages.readOnly, pages.pageSize, false);
    CHECK(FaultsAs([&] { _ZN3sce4Json11Initializer9terminateEv_nid_no_patch(reinterpret_cast<Initializer*>(pages.readOnly)); }, "_ZN3sce4Json11Initializer9terminateEv_nid_no_patch"));
    CHECK(LoadObject<Initializer>(pages.readOnly).initialized);
    CHECK(initializer.initialized);
    CHECK(_ZN3sce4Json11s_initparamE_nid_no_patch != nullptr);

    _ZN3sce4Json5ValueD1Ev_nid_no_patch(&hostValue);
    CheckTrappedPage(pages);
    CHECK(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(&initializer) == 0);
    _ZN3sce4Json11InitializerD1Ev_nid_no_patch(&initializer);
    CHECK(liveAllocations == 0);
    return 0;
}
