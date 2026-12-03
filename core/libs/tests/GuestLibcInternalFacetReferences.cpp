#include "prx/libSceLibcInternal/include/FacetReferences.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <thread>
#include <vector>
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
    std::fprintf(stderr, "libc internal locale::facet references: %s\n", message);
    std::exit(1);
}

template<typename TCall>
bool ThrowsInvalidArgument(TCall&& call) {
    try {
        call();
        return false;
    } catch (const std::invalid_argument&) {
        return true;
    }
}

struct GuardedPages {
    unsigned char* base = nullptr;
    std::size_t pageSize = 4096;

    GuardedPages() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        pageSize = info.dwPageSize ? static_cast<std::size_t>(info.dwPageSize) : 4096;
        base = static_cast<unsigned char*>(VirtualAlloc(nullptr, pageSize * 3, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        Require(base != nullptr, "guarded pages allocation succeeds");
        const GuestLocale::Facet initial{nullptr, 3, 0x5a5a5a5au};
        std::memcpy(base + pageSize, &initial, sizeof(initial));
        DWORD oldProtect = 0;
        Require(VirtualProtect(base + pageSize, pageSize, PAGE_READONLY, &oldProtect) != 0, "read-only page protection succeeds");
        Require(VirtualProtect(base + pageSize * 2, pageSize, PAGE_NOACCESS, &oldProtect) != 0, "guard page protection succeeds");
#else
        const long size = sysconf(_SC_PAGESIZE);
        pageSize = size > 0 ? static_cast<std::size_t>(size) : 4096;
        void* mapped = mmap(nullptr, pageSize * 3, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(mapped != MAP_FAILED, "guarded pages allocation succeeds");
        base = static_cast<unsigned char*>(mapped);
        const GuestLocale::Facet initial{nullptr, 3, 0x5a5a5a5au};
        std::memcpy(base + pageSize, &initial, sizeof(initial));
        Require(mprotect(base + pageSize, pageSize, PROT_READ) == 0, "read-only page protection succeeds");
        Require(mprotect(base + pageSize * 2, pageSize, PROT_NONE) == 0, "guard page protection succeeds");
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

void CheckGuardedPointers() {
    GuardedPages pages;
    auto* guardFacet = reinterpret_cast<GuestLocale::Facet*>(pages.Guard());
    auto* readOnlyFacet = reinterpret_cast<GuestLocale::Facet*>(pages.ReadOnly());
    auto* misalignedFacet = reinterpret_cast<GuestLocale::Facet*>(pages.base + 1);
    auto* splitFacet = reinterpret_cast<GuestLocale::Facet*>(pages.Guard() - offsetof(GuestLocale::Facet, references));

    errno = EAGAIN;
    Require(ThrowsInvalidArgument([&] { _ZNSt6locale5facet7_IncrefEv_nid_postfix(guardFacet); }), "_Incref rejects guard page facet");
    Require(errno == EAGAIN, "_Incref preserves errno on guard page");
    Require(ThrowsInvalidArgument([&] { _ZNSt6locale5facet7_DecrefEv_nid_postfix(guardFacet); }), "_Decref rejects guard page facet");
    Require(errno == EAGAIN, "_Decref preserves errno on guard page");
    Require(ThrowsInvalidArgument([&] { _ZNSt6locale5facet7_IncrefEv_nid_postfix(readOnlyFacet); }), "_Incref rejects read-only facet");
    Require(errno == EAGAIN, "_Incref preserves errno on read-only page");
    Require(ThrowsInvalidArgument([&] { _ZNSt6locale5facet7_DecrefEv_nid_postfix(readOnlyFacet); }), "_Decref rejects read-only facet");
    Require(errno == EAGAIN, "_Decref preserves errno on read-only page");
    Require(readOnlyFacet->references == 3, "read-only facet count stays untouched");
    Require(ThrowsInvalidArgument([&] { _ZNSt6locale5facet7_IncrefEv_nid_postfix(misalignedFacet); }), "_Incref rejects misaligned facet");
    Require(ThrowsInvalidArgument([&] { _ZNSt6locale5facet7_DecrefEv_nid_postfix(misalignedFacet); }), "_Decref rejects misaligned facet");
    Require(ThrowsInvalidArgument([&] { _ZNSt6locale5facet7_IncrefEv_nid_postfix(splitFacet); }), "_Incref rejects cross-page guard references");
    Require(ThrowsInvalidArgument([&] { _ZNSt6locale5facet7_DecrefEv_nid_postfix(splitFacet); }), "_Decref rejects cross-page guard references");
    Require(errno == EAGAIN, "guarded probes preserve errno");
}

} // namespace

int main() {
    GuestLocale::Facet facet{nullptr, 0, 0x5a5a5a5au};
    _ZNSt6locale5facet7_IncrefEv_nid_postfix(&facet);
    _ZNSt6locale5facet7_IncrefEv_nid_postfix(&facet);
    Require(facet.references == 2 && facet.vtable == nullptr && facet.reserved == 0x5a5a5a5au, "_Incref adds one to the 32-bit count and touches nothing else");
    Require(_ZNSt6locale5facet7_DecrefEv_nid_postfix(&facet) == nullptr && facet.references == 1, "_Decref returns null while references remain");
    Require(_ZNSt6locale5facet7_DecrefEv_nid_postfix(&facet) == &facet && facet.references == 0, "_Decref returns the facet when the last reference goes");

    constexpr int Threads = 8;
    constexpr int Rounds = 20000;
    std::vector<std::thread> workers;
    for (int index = 0; index < Threads; ++index)
        workers.emplace_back([&] { for (int round = 0; round < Rounds; ++round) _ZNSt6locale5facet7_IncrefEv_nid_postfix(&facet); });
    for (auto& worker : workers) worker.join();
    Require(facet.references == Threads * Rounds, "concurrent _Incref calls are not lost");
    std::atomic<int> released{0};
    workers.clear();
    for (int index = 0; index < Threads; ++index)
        workers.emplace_back([&] {
            for (int round = 0; round < Rounds; ++round)
                if (_ZNSt6locale5facet7_DecrefEv_nid_postfix(&facet) == &facet) released.fetch_add(1);
        });
    for (auto& worker : workers) worker.join();
    Require(facet.references == 0 && released.load() == 1, "exactly one concurrent _Decref sees the last reference go");

    Require(ThrowsInvalidArgument([] { _ZNSt6locale5facet7_IncrefEv_nid_postfix(nullptr); }) &&
        ThrowsInvalidArgument([] { _ZNSt6locale5facet7_DecrefEv_nid_postfix(nullptr); }), "a null facet throws std::invalid_argument");
    CheckGuardedPointers();
    return 0;
}
