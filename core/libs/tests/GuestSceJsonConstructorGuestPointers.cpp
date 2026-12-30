#include "prx/libSceJson/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

using namespace SceJson;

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

}

int main() {
    GuardedPages pages;
    Initializer initializer {};
    _ZN3sce4Json11InitializerC1Ev_nid_no_patch(&initializer);
    CHECK(!initializer.initialized);
    InitParameter parameter {&allocator, &liveAllocations, 0};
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

    auto* mappedInitializer = reinterpret_cast<Initializer*>(pages.mapped + 128);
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
    CHECK(Faults([] { _ZN3sce4Json11InitializerC1Ev_nid_no_patch(nullptr); }));
    CHECK(Faults([] { _ZN3sce4Json11InitializerC2Ev_nid_no_patch(nullptr); }));

    auto* unmappedRoot = reinterpret_cast<RootParam*>(pages.unmapped);
    auto* unmappedInitializer = reinterpret_cast<Initializer*>(pages.unmapped);
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC1Ev_nid_no_patch(unmappedRoot); }));
    CHECK(Faults([&] { _ZN3sce4Json9RootParamC2Ev_nid_no_patch(unmappedRoot); }));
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

    CHECK(_ZN3sce4Json11Initializer9terminateEv_nid_no_patch(&initializer) == 0);
    _ZN3sce4Json11InitializerD1Ev_nid_no_patch(&initializer);
    CHECK(liveAllocations == 0);
    return 0;
}
