#include "prx/libSceNKWebKit/include/BmallocIsoPagesExports.hpp"
#include "prx/libSceNKWebKit/include/BmallocPerProcessExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdk.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libkernel/include/Api.hpp"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace NKWebKit::BmallocAbi;

constexpr std::size_t PageSize = 16384;

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "check failed at line %d\n", line);
    std::fflush(stderr);
    std::abort();
}

#define Require(value) Check((value), __LINE__)

template<typename TAction>
bool Faults(TAction action) {
    try {
        action();
    } catch (const GuestFaultError&) {
        return true;
    }
    return false;
}

struct Directory : IsoDirectory {
    std::vector<unsigned> decommitted;
};

void APS5_VABI DidDecommit(IsoDirectory* self, unsigned index) {
    static_cast<Directory*>(self)->decommitted.push_back(index);
}

const IsoDirectoryVtable directoryVtable{nullptr, nullptr, &DidDecommit};

struct Heap : IsoHeapImplBase {
    DeferredDecommitVector next;
    int scavenges = 0;
};

void APS5_VABI Scavenge(IsoHeapImplBase* self, DeferredDecommitVector* deferredDecommits) {
    auto& heap = *static_cast<Heap*>(self);
    Require(!deferredDecommits->buffer && !deferredDecommits->size && !deferredDecommits->capacity);
    *deferredDecommits = heap.next;
    ++heap.scavenges;
}

const void* const heapVtable[] = {nullptr, nullptr, reinterpret_cast<const void*>(&Scavenge)};

bool IsMapped(void* address) {
    VirtualQueryInfo info{};
    return sceKernelVirtualQuery(address, 0, &info, sizeof(info)) == 0;
}

std::byte* AllocatePage() {
    return static_cast<std::byte*>(_ZN7bmalloc11IsoPageBase18allocatePageMemoryEv());
}

void TestPages() {
    std::vector<std::byte*> pages;
    for (int index = 0; index < 40; ++index) {
        std::byte* page = AllocatePage();
        Require(page && reinterpret_cast<std::uintptr_t>(page) % PageSize == 0);
        Require(std::all_of(page, page + PageSize, [](std::byte value) { return value == std::byte{}; }));
        std::fill(page, page + PageSize, std::byte{0x5A});
        pages.push_back(page);
    }
    std::sort(pages.begin(), pages.end());
    Require(std::adjacent_find(pages.begin(), pages.end(), [](std::byte* first, std::byte* second) { return second - first < static_cast<std::ptrdiff_t>(PageSize); }) == pages.end());
    for (std::byte* page : pages) {
        Require(page[0] == std::byte{0x5A} && page[PageSize - 1] == std::byte{0x5A});
        Require(munmap_nid_postfix(page, PageSize) == 0);
    }
    IsoPageBase* shared = _ZN7bmalloc13IsoSharedPage9tryCreateEv();
    Require(shared && reinterpret_cast<std::uintptr_t>(shared) % PageSize == 0 && shared->flags == 3);
    Require(munmap_nid_postfix(shared, PageSize) == 0);
}

void TestScavenge() {
    std::byte* pages = static_cast<std::byte*>(mmap_nid_postfix(nullptr, 8 * PageSize, 3, 0x1002, -1, 0));
    Require(pages != reinterpret_cast<std::byte*>(-1));
    Directory first;
    Directory second;
    first.vtable = second.vtable = &directoryVtable;
    auto* buffer = static_cast<DeferredDecommit*>(mmap_nid_postfix(nullptr, 2 * PageSize, 3, 0x1002, -1, 0));
    std::size_t size = 0;
    for (const unsigned index : {6u, 1u, 0u, 7u, 3u}) buffer[size++] = {index < 4 ? &first : &second, reinterpret_cast<std::uintptr_t>(pages + index * PageSize), index};
    Heap heap{};
    heap.vptr = heapVtable;
    heap.next = {buffer, size, 2 * PageSize / sizeof(DeferredDecommit)};
    _ZN7bmalloc15IsoHeapImplBase11scavengeNowEv(&heap);
    Require(heap.scavenges == 1);
    Require((first.decommitted == std::vector<unsigned>{0, 1, 3}) && (second.decommitted == std::vector<unsigned>{6, 7}));
    Require(!IsMapped(buffer) && !IsMapped(reinterpret_cast<std::byte*>(buffer) + PageSize) && IsMapped(pages));
    pages[0] = std::byte{1};

    heap.next = {};
    _ZN7bmalloc15IsoHeapImplBase11scavengeNowEv(&heap);
    Require(heap.scavenges == 2 && first.decommitted.size() == 3);

    const auto page = reinterpret_cast<std::uintptr_t>(pages);
    DeferredDecommit list[] = {{&first, page + 3 * PageSize, 9}, {&second, page, 5}, {&second, page + PageSize / 2, 6}};
    DeferredDecommitVector overlapping{list, 3, 3};
    Require(Faults([&] { _ZN7bmalloc15IsoHeapImplBase16finishScavengingERNS_6VectorINS_16DeferredDecommitEEE(&heap, &overlapping); }));
    Require(first.decommitted.size() == 3 && second.decommitted.size() == 2);
    DeferredDecommitVector sorted{list, 2, 3};
    list[0] = {&first, page + 3 * PageSize, 9};
    list[1] = {&second, page, 5};
    _ZN7bmalloc15IsoHeapImplBase16finishScavengingERNS_6VectorINS_16DeferredDecommitEEE(&heap, &sorted);
    Require(first.decommitted.back() == 9 && second.decommitted.back() == 5 && list[0].page == page);
    DeferredDecommit none{&first, 0, 0};
    DeferredDecommitVector withoutPage{&none, 1, 1};
    Require(Faults([&] { _ZN7bmalloc15IsoHeapImplBase16finishScavengingERNS_6VectorINS_16DeferredDecommitEEE(&heap, &withoutPage); }));
    Require(Faults([] { _ZN7bmalloc15IsoHeapImplBase11scavengeNowEv(nullptr); }));
    Require(munmap_nid_postfix(pages, 8 * PageSize) == 0);
}

void TestPerProcessData(std::uint32_t sdkVersion, unsigned hash, unsigned initializedWord, unsigned nextWord) {
    ProgramSdk::Use(sdkVersion);
    PerProcessData* data = _ZN7bmalloc17getPerProcessDataEjPKcmm(hash, "first", 40, 16);
    Require(std::string(data->disambiguator) == "first" && data->size == 40 && data->alignment == 16);
    const auto* words = reinterpret_cast<const std::uintptr_t*>(data);
    Require(words[2] == 40 && words[3] == 16 && !words[4] && !(words[5] & 0xFF) && !(words[initializedWord] & 0xFF) && !words[nextWord]);
    Require(std::all_of(static_cast<char*>(data->memory), static_cast<char*>(data->memory) + 40, [](char value) { return value == 0; }));
    const std::string copy = "first";
    Require(_ZN7bmalloc17getPerProcessDataEjPKcmm(hash, copy.c_str(), 40, 16) == data);
    Require(_ZN7bmalloc17getPerProcessDataEjPKcmm(hash + 100, "first", 40, 16) == data);
    Require(_ZN7bmalloc17getPerProcessDataEjPKcmm(hash + 1, "first", 40, 16) != data);
    PerProcessData* other = _ZN7bmalloc17getPerProcessDataEjPKcmm(hash + 200, "second", 5000, 4096);
    Require(other != data && reinterpret_cast<PerProcessData* const*>(other)[nextWord] == data && reinterpret_cast<std::uintptr_t>(other->memory) % 4096 == 0);
    Require(_ZN7bmalloc17getPerProcessDataEjPKcmm(hash, "first", 40, 16) == data);
    Require(Faults([&] { _ZN7bmalloc17getPerProcessDataEjPKcmm(hash, "first", 41, 16); }));
    Require(Faults([&] { _ZN7bmalloc17getPerProcessDataEjPKcmm(hash, "first", 40, 8); }));
    Require(Faults([&] { _ZN7bmalloc17getPerProcessDataEjPKcmm(hash, nullptr, 40, 16); }));
}

void TestPerProcessDataAcrossThreads() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> result;
        for (int index = 0; index < 300; ++index) result.push_back("shared " + std::to_string(index));
        return result;
    }();
    std::vector<std::atomic<PerProcessData*>> found(names.size());
    std::vector<std::thread> threads;
    for (int thread = 0; thread < 4; ++thread) {
        threads.emplace_back([&, thread] {
            for (std::size_t step = 0; step < names.size(); ++step) {
                const std::size_t index = thread % 2 ? names.size() - 1 - step : step;
                PerProcessData* data = _ZN7bmalloc17getPerProcessDataEjPKcmm(static_cast<unsigned>(index % 90), names[index].c_str(), index + 1, 8);
                PerProcessData* expected = nullptr;
                Require(found[index].compare_exchange_strong(expected, data) || expected == data);
            }
        });
    }
    for (std::thread& thread : threads) thread.join();
}

void TestPerProcessDataWithoutName() {
    Require(_ZN7bmalloc17getPerProcessDataEjPKcmm(99, nullptr, 8, 8));
    Require(Faults([] { _ZN7bmalloc17getPerProcessDataEjPKcmm(99, "third", 8, 8); }));
}

}

void TestPerProcessDataUnreadableNames() {
    const unsigned hash = 424242u;
    PerProcessData* data = _ZN7bmalloc17getPerProcessDataEjPKcmm(hash, "stable-name", 24, 8);
    Require(data != nullptr && std::string(data->disambiguator) == "stable-name");
    const std::string copy = "stable-name";
    Require(_ZN7bmalloc17getPerProcessDataEjPKcmm(hash, copy.c_str(), 24, 8) == data);
    auto* const page = static_cast<std::byte*>(mmap_nid_postfix(nullptr, PageSize, 3, 0x1002, -1, 0));
    Require(page != reinterpret_cast<std::byte*>(-1));
    Require(mprotect_nid_postfix(page, PageSize, 0) == 0);
    Require(Faults([&] { _ZN7bmalloc17getPerProcessDataEjPKcmm(hash, reinterpret_cast<const char*>(page), 24, 8); }));
    Require(munmap_nid_postfix(page, PageSize) == 0);

    auto* const stored = static_cast<std::byte*>(mmap_nid_postfix(nullptr, PageSize, 3, 0x1002, -1, 0));
    Require(stored != reinterpret_cast<std::byte*>(-1));
    std::memcpy(stored, "stored-name", 12);
    const unsigned storedHash = 424343u;
    Require(_ZN7bmalloc17getPerProcessDataEjPKcmm(storedHash, reinterpret_cast<const char*>(stored), 24, 8) != nullptr);
    Require(mprotect_nid_postfix(stored, PageSize, 0) == 0);
    const std::string storedCopy = "stored-name";
    Require(Faults([&] { _ZN7bmalloc17getPerProcessDataEjPKcmm(storedHash, storedCopy.c_str(), 24, 8); }));
    Require(munmap_nid_postfix(stored, PageSize) == 0);
}

int main() {
    ProgramSdk::Install();
    TestPages();
    TestScavenge();
    TestPerProcessData(ProgramSdk::Sdk300, 91, 5, 6);
    TestPerProcessData(ProgramSdk::Sdk800, 93, 6, 7);
    TestPerProcessData(ProgramSdk::Sdk900, 95, 5, 6);
    TestPerProcessDataAcrossThreads();
    TestPerProcessDataWithoutName();
    TestPerProcessDataUnreadableNames();
    std::printf("bmalloc iso page tests passed\n");
    return 0;
}
