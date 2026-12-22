#include "prx/libSceLibcInternal/include/FacetReferences.hpp"
#include "prx/libc/include/GuestLocale.hpp"
#include "prx/libc/include/General.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

void Require(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "libc internal locale::facet references: %s\n", message);
    std::exit(1);
}

unsigned char* ReadOnlyPage() {
#ifdef _WIN32
    auto* page = static_cast<unsigned char*>(VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(page != nullptr, "read-only page allocation");
    std::memset(page, 0, 4096);
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0, "read-only page protection");
#else
    void* mapped = mmap(nullptr, 4096, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(mapped != MAP_FAILED, "read-only page mapping");
    auto* page = static_cast<unsigned char*>(mapped);
    std::memset(page, 0, 4096);
    Require(mprotect(page, 4096, PROT_READ) == 0, "read-only page protection");
#endif
    return page;
}

void UnmapPage(unsigned char* page) {
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0, "read-only page release");
#else
    Require(munmap(page, 4096) == 0, "read-only page release");
#endif
}

template<typename TCall>
bool ThrowsGuestFault(TCall&& call, const char* name) {
    try {
        call();
        return false;
    } catch (const GuestFaultError& error) {
        return std::string(error.what()).starts_with(std::string(name) + " called with an input the console module faults on");
    }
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

    Require(ThrowsGuestFault([] { _ZNSt6locale5facet7_IncrefEv_nid_postfix(nullptr); }, "_ZNSt6locale5facet7_IncrefEv_nid_postfix") &&
        ThrowsGuestFault([] { _ZNSt6locale5facet7_DecrefEv_nid_postfix(nullptr); }, "_ZNSt6locale5facet7_DecrefEv_nid_postfix"),
        "a null facet faults the guest");
    Require(ThrowsGuestFault([] { _ZNSt6locale5facet7_IncrefEv_nid_postfix(reinterpret_cast<GuestLocale::Facet*>(std::uintptr_t{0x10})); }, "_ZNSt6locale5facet7_IncrefEv_nid_postfix") &&
        ThrowsGuestFault([] { _ZNSt6locale5facet7_DecrefEv_nid_postfix(reinterpret_cast<GuestLocale::Facet*>(std::uintptr_t{0x10})); }, "_ZNSt6locale5facet7_DecrefEv_nid_postfix"),
        "an unreadable facet faults the guest");

    unsigned char* page = ReadOnlyPage();
    auto* readOnly = reinterpret_cast<GuestLocale::Facet*>(page);
    Require(ThrowsGuestFault([&] { _ZNSt6locale5facet7_IncrefEv_nid_postfix(readOnly); }, "_ZNSt6locale5facet7_IncrefEv_nid_postfix") &&
        ThrowsGuestFault([&] { _ZNSt6locale5facet7_DecrefEv_nid_postfix(readOnly); }, "_ZNSt6locale5facet7_DecrefEv_nid_postfix") && page[8] == 0,
        "a read-only facet faults the guest without writing the count");
    UnmapPage(page);
    return 0;
}
