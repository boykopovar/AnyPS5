#define NOMINMAX
#include "prx/libc/include/WindowsMappings.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>
#include <iostream>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace {
using Mappings = GuestArena::WindowsMappings;
using Collection = Mappings::Collection;
constexpr std::size_t Small = 4096;
constexpr std::size_t Bytes = 65536;
std::atomic<unsigned> faults{0};
std::atomic<unsigned> readFaults{0};

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

LONG CALLBACK HandleWrite(EXCEPTION_POINTERS* exception) {
    const auto* record = exception->ExceptionRecord;
    if (record->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record->NumberParameters >= 2 && record->ExceptionInformation[0] == 0 && Mappings::Get().HandleRead(record->ExceptionInformation[1])) {
        ++readFaults;
        return EXCEPTION_CONTINUE_EXECUTION;
    }
    if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || record->NumberParameters < 2 || record->ExceptionInformation[0] != 1) return EXCEPTION_CONTINUE_SEARCH;
    if (!Mappings::Get().HandleWrite(record->ExceptionInformation[1])) return EXCEPTION_CONTINUE_SEARCH;
    ++faults;
    return EXCEPTION_CONTINUE_EXECUTION;
}

void StoreInto(unsigned char* address, unsigned char value) {
    std::atomic_signal_fence(std::memory_order_seq_cst);
    *static_cast<volatile unsigned char*>(address) = value;
    std::atomic_signal_fence(std::memory_order_seq_cst);
}

struct Region {
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    unsigned char* first = static_cast<unsigned char*>(Mappings::Get().Reserve(nullptr, Bytes));
    unsigned char* alias = static_cast<unsigned char*>(Mappings::Get().Reserve(nullptr, Bytes));

    Region() {
        Require(section && first && alias, "cannot allocate shared test memory");
        Mappings::Get().Map(first, Bytes, section, 0, PAGE_READWRITE);
        Mappings::Get().Map(alias, Bytes, section, 0, PAGE_READWRITE);
    }
    ~Region() {
        Mappings::Get().Reset(first, Bytes);
        Mappings::Get().Reset(alias, Bytes);
        VirtualFree(first, 0, MEM_RELEASE);
        VirtualFree(alias, 0, MEM_RELEASE);
        CloseHandle(section);
    }
    void Write(std::size_t page, unsigned char value) {
        StoreInto(first + page * Small, value);
    }
    std::set<std::size_t> Collect(Collection mode, std::size_t begin = 0, std::size_t count = 16, bool clear = true, bool useAlias = false, std::size_t capacity = 32) {
        auto* base = useAlias ? alias : first;
        const auto address = reinterpret_cast<std::uintptr_t>(base);
        auto cursor = address + begin * Small;
        const auto end = cursor + count * Small;
        std::set<std::size_t> result;
        while (cursor < end) {
            std::array<void*, 32> pages{};
            auto available = capacity;
            Require(Mappings::Get().Collect(cursor, end - cursor, pages.data(), &available, clear, mode), "shared collection failed");
            for (std::size_t i = 0; i < available; ++i) result.insert((reinterpret_cast<std::uintptr_t>(pages[i]) - address) / Small);
            if (available < capacity) break;
            cursor = reinterpret_cast<std::uintptr_t>(pages[available - 1]) + Small;
        }
        return result;
    }
    DWORD Protection(std::size_t page, bool useAlias = false) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery((useAlias ? alias : first) + page * Small, &info, sizeof(info)) == sizeof(info), "protection query failed");
        return info.Protect;
    }
};

std::set<std::size_t> Pages(std::size_t begin, std::size_t end) {
    std::set<std::size_t> result;
    for (auto page = begin; page < end; ++page) result.insert(page);
    return result;
}

void CheckZeroViewCollect() {
    constexpr std::size_t Page = 0x4000;
    Region region;
    auto& mappings = Mappings::Get();
    mappings.MapZero(region.first, 2 * Page);
    Require(region.Protection(0) == PAGE_READONLY && region.Protection(4) == PAGE_READONLY, "zero views were not read-only");
    Require(region.Collect(Collection::All) == Pages(8, 16), "collect did not skip read-only zero views");
    region.Write(8, 1);
    Require(region.Collect(Collection::Armed) == Pages(8, 9), "an armed write next to the zero views was missed");

    mappings.Reset(region.first + Page, Page);
    std::array<void*, Bytes / Small> written{};
    auto count = written.size();
    const auto address = reinterpret_cast<std::uintptr_t>(region.first);
    Require(!mappings.Collect(address, Bytes, written.data(), &count, true), "a reset zero view remained collectable");
    Require(region.Collect(Collection::All, 0, Page / Small).empty(), "resetting a zero view changed its neighbor");

    mappings.MapZero(region.first + Page, Page);
    Require(region.Collect(Collection::All).empty(), "a remapped zero view was reported written");
}

void CheckArmed() {
    Region region;
    Require(region.Collect(Collection::Armed).empty(), "import collected fresh memory");
    const auto before = faults.load();
    region.Write(0, 1);
    region.Write(4, 2);
    Require(faults == before, "import armed fresh memory");
    Require(region.Collect(Collection::All, 0, 1) == Pages(0, 1), "first partial collect failed");
    Require(region.Protection(0) == PAGE_READONLY && region.Protection(3) == PAGE_READWRITE, "partial collect did not protect only its page");
    region.Write(0, 3);
    region.Write(4, 4);
    Require(region.Collect(Collection::Armed) == Pages(0, 1), "armed collect lost a write or consumed fresh pages");
    Require(region.Protection(4) == PAGE_READWRITE, "armed collect protected another fresh view");
    Require(region.Collect(Collection::All) == Pages(1, 16), "ordinary collect lost fresh pages");
    Require(region.Collect(Collection::All).empty(), "cleared memory reports writes");
}

void CheckFresh() {
    Region region;
    Require(region.Collect(Collection::All, 0, 1) == Pages(0, 1), "cannot collect initial page");
    region.Write(0, 7);
    Require(region.Collect(Collection::Fresh) == Pages(1, 16), "fresh collect consumed an existing dirty page");
    Require(region.Collect(Collection::Fresh).empty(), "fresh collect repeated initial writes");
    Require(region.Collect(Collection::Armed) == Pages(0, 1), "fresh collect cleared an existing write");
    region.Write(9, 9);
    Require(region.Collect(Collection::Armed) == Pages(9, 10), "write after activation was missed");
}

void CheckAliasesAndCapacity() {
    Region region;
    Require(region.Collect(Collection::All, 0, 1) == Pages(0, 1), "initial collect failed");
    Require(region.Protection(0, true) == PAGE_READONLY, "alias was not protected");
    Require(region.Collect(Collection::Armed, 0, 16, true, true).empty(), "alias protection was mistaken for collection history");
    Require(region.Collect(Collection::Fresh, 0, 16, true, true, 1) == Pages(0, 16), "small output buffers lost fresh pages");
    Require(region.Collect(Collection::Fresh, 0, 16, true, true).empty(), "small output buffers did not finish fresh collection");
    static_cast<volatile unsigned char*>(region.alias)[0] = 8;
    Require(region.Collect(Collection::Armed) == Pages(0, 1), "alias write was missed or fresh neighbors were consumed");
    Require(region.Collect(Collection::Fresh) == Pages(1, 16), "alias collection changed another view's history");
    Mappings::Get().Reset(region.first, Bytes);
    Mappings::Get().Map(region.first, Bytes, region.section, 0, PAGE_READWRITE);
    Require(region.Collect(Collection::Armed).empty(), "remapped address kept old collection history");
    Require(region.Collect(Collection::Fresh) == Pages(0, 16), "remapped memory was not fresh");
}

void CheckPinsAndHostWrites() {
    Region region;
    const auto address = reinterpret_cast<std::uintptr_t>(region.first);
    Mappings::Get().Pin(address, 16384);
    Require(region.Collect(Collection::Fresh) == Pages(0, 16), "pinned fresh collection failed");
    Require(region.Protection(0) == PAGE_READWRITE, "pinned page was protected");
    Require(region.Collect(Collection::Armed) == Pages(0, 4), "pinned writes were trusted as clean");
    Mappings::Get().Unpin(address, 16384);
    Require(region.Collect(Collection::Armed) == Pages(0, 4), "unpin was not invalidated");
    Require(region.Collect(Collection::Armed).empty(), "unpin did not restore tracking");
    Require(Mappings::Get().BeginHostWrite(address, 16384), "host write refused");
    region.Write(0, 3);
    region.Collect(Collection::Armed);
    region.Write(0, 4);
    Mappings::Get().EndHostWrite(address, 16384);
    Require(region.Collect(Collection::Armed) == Pages(0, 4), "host write completion was missed");
    Require(region.Collect(Collection::Armed).empty(), "completed host write stayed dirty");
}

void CheckFailureAndHoles() {
    Region region;
    const auto address = reinterpret_cast<std::uintptr_t>(region.first);
    DWORD previous;
    Mappings::Get().SetProtection(address + 16384, 16384, PAGE_NOACCESS);
    Require(VirtualProtect(region.first + 16384, 16384, PAGE_NOACCESS, &previous), "cannot protect test page");
    std::array<void*, 32> pages{};
    auto count = pages.size();
    Require(!Mappings::Get().Collect(address, Bytes, pages.data(), &count, true, Collection::Fresh), "fresh inaccessible page accepted");
    Require(region.Protection(0) == PAGE_READWRITE, "failed collect changed an earlier page");
    Mappings::Get().SetProtection(address + 16384, 16384, PAGE_READWRITE);
    Require(VirtualProtect(region.first + 16384, 16384, PAGE_READWRITE, &previous), "cannot restore test page");
    Mappings::Get().Reset(region.first + 16384, 16384);
    Require(region.Collect(Collection::Fresh) == std::set<std::size_t>({0, 1, 2, 3, 8, 9, 10, 11, 12, 13, 14, 15}), "fresh collection did not tolerate an unmapped block neighbor");
    Require(region.Collect(Collection::Fresh).empty(), "holes caused fresh pages to repeat");
}

void CheckPrivate() {
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(memory != nullptr, "private reservation failed");
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    std::array<void*, 32> pages{};
    std::size_t count = pages.size();
    mappings.Collect(address, Bytes, pages.data(), &count, true);
    static_cast<volatile unsigned char*>(memory)[Small] = 3;
    count = pages.size();
    Require(mappings.Collect(address, Bytes, pages.data(), &count, true, Collection::Fresh) && count == 0, "fresh collect touched private memory");
    count = pages.size();
    Require(mappings.Collect(address, Bytes, pages.data(), &count, true, Collection::Armed) && count == 1 && pages[0] == memory + Small, "private write watch changed");
    mappings.Reset(memory, Bytes);
    VirtualFree(memory, 0, MEM_RELEASE);
}

std::vector<std::size_t> PageList(std::size_t begin, std::size_t end) {
    std::vector<std::size_t> result;
    for (auto page = begin; page < end; ++page) result.push_back(page);
    return result;
}

struct PageWalk {
    std::size_t capacity = 4;
    Collection mode = Collection::All;
    bool clear = true;
    bool skipRefused = false;
    std::size_t calls = SIZE_MAX;
    std::size_t firstPage = 0;
    std::size_t head = 0;
    std::size_t tail = 0;
};

std::vector<std::size_t> CollectPages(std::uintptr_t address, std::size_t pageCount, PageWalk walk) {
    std::vector<std::size_t> result;
    const auto end = address + pageCount * Small - walk.tail;
    for (auto cursor = address + walk.firstPage * Small + walk.head; cursor < end && walk.calls-- != 0;) {
        std::array<void*, 32> pages{};
        auto count = walk.capacity;
        Require(Mappings::Get().Collect(cursor, end - cursor, pages.data(), &count, walk.clear, walk.mode, walk.skipRefused), "page collection failed");
        for (std::size_t i = 0; i < count; ++i) {
            const auto page = (reinterpret_cast<std::uintptr_t>(pages[i]) - address) / Small;
            Require(result.empty() || page > result.back(), "a collect reported pages out of order or twice");
            result.push_back(page);
        }
        if (count < walk.capacity) break;
        cursor = reinterpret_cast<std::uintptr_t>(pages[count - 1]) + Small;
    }
    return result;
}

void CheckHostStoresKeepCollectedPages() {
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(memory != nullptr, "private reservation failed");
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    const auto pages = Bytes / Small;
    const auto write = [&] {
        for (std::size_t page = 2; page < 10; ++page) static_cast<volatile unsigned char*>(memory)[page * Small] = static_cast<unsigned char>(page);
    };
    const auto openStore = [&] { Require(mappings.BeginHostWrite(address, 2 * Small), "host write refused"); };
    const auto closeStore = [&] { mappings.EndHostWrite(address, 2 * Small); };
    CollectPages(address, pages, {.capacity = 32});
    write();
    Require(CollectPages(address, pages, {}) == PageList(2, 10), "a small page buffer lost private writes");
    openStore();
    Require(CollectPages(address, pages, {.capacity = 32}) == PageList(0, 2), "open host store pages were not reported");
    write();
    Require(CollectPages(address, pages, {}) == PageList(0, 10), "open host store pages pushed collected writes out of a small page buffer");
    write();
    Require(CollectPages(address, pages, {.skipRefused = true}) == PageList(0, 10), "open host store pages pushed writes out of a small buffer in a collect that skips refused pieces");
    write();
    Require(CollectPages(address, pages, {.clear = false}) == PageList(0, 10), "a peek beside an open host store missed writes");
    Require(CollectPages(address, pages, {}) == PageList(0, 10), "a peek beside an open host store consumed writes");
    Require(CollectPages(address, pages, {}) == PageList(0, 2), "collected writes were reported twice");
    write();
    Require(CollectPages(address, pages, {.calls = 1}) == PageList(0, 4), "the first page buffer beside an open host store changed");
    closeStore();
    Require(CollectPages(address, pages, {.firstPage = 4}) == PageList(4, 10), "a host store closed between page buffers lost writes");
    write();
    openStore();
    Require(CollectPages(address, pages, {.calls = 1}) == PageList(0, 4), "the first page buffer beside an open host store changed");
    closeStore();
    Require(CollectPages(address, pages, {.capacity = 32, .mode = Collection::Fresh}).empty(), "a fresh collect took private writes another collect left behind");
    Require(CollectPages(address, pages, {.capacity = 32, .mode = Collection::Armed}) == PageList(4, 10), "a fresh collect consumed private writes another collect left behind");
    mappings.Reset(memory, Bytes);
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckHostStoreSpanBoundaries() {
    auto& mappings = Mappings::Get();
    constexpr std::size_t pages = 16;
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, pages * Small));
    Require(memory != nullptr, "private reservation failed");
    mappings.Commit(memory, pages * Small, PAGE_READWRITE, pages * Small, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    struct Store {
        std::size_t offset;
        std::size_t bytes;
    };
    const auto check = [&](std::vector<std::size_t> written, std::vector<Store> stores, PageWalk walk, std::vector<std::size_t> expected, const char* message) {
        CollectPages(address, pages, {.capacity = 32});
        for (const auto page : written) static_cast<volatile unsigned char*>(memory)[page * Small + 8] = static_cast<unsigned char>(page + 1);
        for (const auto& store : stores) Require(mappings.BeginHostWrite(address + store.offset, store.bytes), "host write refused");
        Require(CollectPages(address, pages, walk) == expected, message);
        for (const auto& store : stores) mappings.EndHostWrite(address + store.offset, store.bytes);
    };
    check({0, 5, 9}, {{2 * Small, Small}}, {.capacity = 1}, {0, 2, 5, 9}, "a one-page buffer beside an open host store lost pages");
    check({0, 4, 12}, {{Small, 8 * Small}}, {.capacity = 3}, {0, 1, 2, 3, 4, 5, 6, 7, 8, 12}, "an open host store larger than the page buffer lost pages");
    check({0, 4, 10}, {{Small, 2 * Small}, {6 * Small, 2 * Small}}, {.capacity = 2}, {0, 1, 2, 4, 6, 7, 10}, "two separate open host stores lost pages");
    check({1, 5, 11}, {{2 * Small, 2 * Small}, {4 * Small, 2 * Small}}, {}, {1, 2, 3, 4, 5, 11}, "adjacent open host stores lost or repeated pages");
    check({1, 5, 11}, {{3 * Small, 4 * Small}, {5 * Small, 4 * Small}}, {}, {1, 3, 4, 5, 6, 7, 8, 11}, "overlapping open host stores lost or repeated pages");
    check({1, 2, 6, 11, 12}, {{4 * Small + 10, 20}, {8 * Small - 5, 10}}, {.head = 2 * Small + 100, .tail = 4 * Small + 50}, {2, 4, 6, 7, 8, 11}, "an unaligned collect beside unaligned open host stores lost or invented pages");
    check({3, 9}, {{5 * Small, 2 * Small}}, {.capacity = 2, .mode = Collection::Fresh}, {5, 6}, "a fresh collect beside an open host store changed");
    check({3, 9}, {{5 * Small, 2 * Small}}, {.capacity = 2, .mode = Collection::Armed}, {3, 5, 6, 9}, "an armed collect beside an open host store lost pages");
    mappings.Reset(memory, pages * Small);
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckFailedCollectReportsResetPages() {
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * Bytes));
    Require(memory != nullptr, "private reservation failed");
    mappings.Commit(memory, 2 * Bytes, PAGE_READWRITE, Bytes, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    CollectPages(address, 2 * Bytes / Small, {.capacity = 32});
    static_cast<volatile unsigned char*>(memory)[3 * Small] = 3;
    Require(mappings.BeginHostWrite(address, Small), "host write refused");
    Require(VirtualFree(memory + Bytes, Bytes, MEM_RELEASE | MEM_PRESERVE_PLACEHOLDER) != 0, "cannot release the second private allocation behind the mappings");
    std::array<void*, 32> found{};
    std::size_t count = found.size();
    Require(!mappings.Collect(address, 2 * Bytes, found.data(), &count, true), "a collect over a private allocation released behind the mappings succeeded");
    Require(count == 2 && found[0] == memory && found[1] == memory + 3 * Small, "a failed collect beside an open host store hid the pages it reset");
    mappings.EndHostWrite(address, Small);
    mappings.Reset(memory, 2 * Bytes);
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckRefusedCollectPassesReleasedAllocations() {
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * Bytes));
    Require(memory != nullptr, "private reservation failed");
    mappings.Commit(memory, 2 * Bytes, PAGE_READWRITE, Bytes, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    CollectPages(address, 2 * Bytes / Small, {.capacity = 32});
    static_cast<volatile unsigned char*>(memory)[Bytes + 4 * Small] = 4;
    static_cast<volatile unsigned char*>(memory)[Bytes + 5 * Small] = 5;
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0, "cannot release the first private allocation behind the mappings");
    std::array<void*, 32> found{};
    std::size_t count = found.size();
    Require(!mappings.Collect(address, 2 * Bytes, found.data(), &count, true), "a collect over a private allocation released behind the mappings succeeded");
    count = found.size();
    Require(mappings.Collect(address, 2 * Bytes, found.data(), &count, true, Collection::All, true), "a collect that skips refused pieces failed at a private allocation released behind the mappings");
    Require(count == 2 && found[0] == memory + Bytes + 4 * Small && found[1] == memory + Bytes + 5 * Small, "a collect that skips refused pieces stopped at a private allocation released behind the mappings");
    mappings.Reset(memory + Bytes, Bytes);
    VirtualFree(memory + Bytes, 0, MEM_RELEASE);
}

void CheckRefusedCollectPassesUnwatchedResidentRuns() {
    auto& mappings = Mappings::Get();
    const auto pages = Bytes / Small;
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    HANDLE shared = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * Bytes));
    Require(section && shared && memory, "cannot allocate unwatched resident test memory");
    mappings.ForgetSection(section);
    mappings.ForgetSection(shared);
    mappings.Map(memory, Bytes, section, 0, PAGE_READWRITE, false, true);
    mappings.Map(memory + Bytes, Bytes, shared, 0, PAGE_READWRITE);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    std::array<void*, 32> buffer{};
    std::size_t count = buffer.size();
    Require(!mappings.Collect(address, 2 * Bytes, buffer.data(), &count, true), "a collect over an unwatched resident run was not refused");
    count = buffer.size();
    Require(mappings.Collect(address, 2 * Bytes, buffer.data(), &count, true, Collection::All, true), "a collect that skips refused pieces failed at an unwatched resident run");
    Require(count == pages && buffer[0] == memory + Bytes && buffer[pages - 1] == memory + 2 * Bytes - Small, "a collect that skips refused pieces stopped at an unwatched resident run");
    Require(CollectPages(address, 2 * pages, {.capacity = 32, .skipRefused = true}).empty(), "a collect that skips refused pieces reported a view twice");
    mappings.Reset(memory + Bytes, Bytes);
    mappings.Reset(memory, Bytes);
    VirtualFree(memory, 2 * Bytes, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS);
    VirtualFree(memory, 0, MEM_RELEASE);
    mappings.ForgetSection(section);
    mappings.ForgetSection(shared);
    CloseHandle(section);
    CloseHandle(shared);
}

void CheckHostStoreBesideComparedView() {
    HANDLE section = nullptr;
    {
        Region region;
        section = region.section;
        const auto address = reinterpret_cast<std::uintptr_t>(region.first);
        const auto pages = Bytes / Small;
        CollectPages(address, pages, {.capacity = 32});
        Require(Mappings::Get().BeginHostWrite(address, 2 * Small), "host write refused");
        for (std::size_t page = 2; page < 10; ++page) region.Write(page, static_cast<unsigned char>(page));
        Require(CollectPages(address, pages, {.calls = 1}) == PageList(0, 4), "the first shared page buffer beside an open host store changed");
        Mappings::Get().CompareWhenShared(address, Bytes);
        Require(CollectPages(address, pages, {.capacity = 32, .skipRefused = true}) == PageList(0, 2), "a collect that skips refused pieces reported a compared view's writes");
        Mappings::Get().EndHostWrite(address, 2 * Small);
    }
    Mappings::Get().ForgetSection(section);
}

MEMORY_BASIC_INFORMATION RegionAt(const void* address) {
    MEMORY_BASIC_INFORMATION info{};
    Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info), "private commit query failed");
    return info;
}

void CheckZeroMapCarvesPlaceholders(bool largeViews) {
    auto& mappings = Mappings::Get();
    mappings.UseLargeZeroViews(largeViews);
    constexpr std::size_t Page = 16384;
    constexpr std::size_t Pages = 256;
    auto* holder = static_cast<unsigned char*>(mappings.Reserve(nullptr, (Pages + 4) * Page));
    Require(holder != nullptr, "cannot reserve zero map test pages");
    auto* start = holder + Page;
    const auto before = Mappings::MemoryQueries();
    mappings.MapZero(start, Pages * Page);
    Require(Mappings::MemoryQueries() - before < Pages, "mapping a fresh zero range queried each guest page");
    Require(RegionAt(holder).State == MEM_RESERVE && RegionAt(start + Pages * Page).State == MEM_RESERVE, "zero mapping replaced a neighboring reservation");
    for (std::size_t i = 0; i < Pages; ++i) {
        const auto* at = start + i * Page;
        const auto info = RegionAt(at);
        Require(info.Type == MEM_MAPPED && info.Protect == PAGE_READONLY && at[Page - 1] == 0, "a zero page is not mapped read-only");
        Require(largeViews || (info.AllocationBase == at && info.RegionSize == Page), "a zero page is not independently mapped without large zero views");
    }
    auto* middle = start + (Pages / 2) * Page;
    mappings.Reset(middle, Page);
    mappings.Commit(middle, Page, PAGE_READWRITE, Page, false);
    middle[0] = 73;
    Require(middle[-1] == 0 && middle[Page] == 0, "backing a middle page changed neighboring zero pages");
    mappings.MapZero(middle, Page);
    Require(middle[0] == 0 && RegionAt(middle).Protect == PAGE_READONLY, "returning one page to the zero mapping retained its old data or protection");
    mappings.Reset(start, Pages * Page);
    Require(RegionAt(start).State == MEM_RESERVE, "resetting the zero range retained a view");
    Require(VirtualFree(start, 0, MEM_RELEASE) && VirtualFree(holder, 0, MEM_RELEASE) && VirtualFree(start + Pages * Page, 0, MEM_RELEASE), "cannot release zero map test placeholders");
    mappings.UseLargeZeroViews(true);
}

struct ZeroRange {
    static constexpr std::size_t Page = 0x4000;
    static constexpr std::size_t View = 0x200000;
    std::size_t bytes;
    unsigned char* holder;
    unsigned char* start;

    ZeroRange(std::size_t lead, std::size_t length) : bytes(length), holder(static_cast<unsigned char*>(Mappings::Get().Reserve(nullptr, length + 2 * View))) {
        Require(holder != nullptr, "cannot reserve zero range test memory");
        const auto address = reinterpret_cast<std::uintptr_t>(holder);
        start = holder + (View - address % View) + lead;
        Mappings::Get().MapZero(start, bytes);
    }
    ~ZeroRange() {
        Mappings::Get().Reset(start, bytes);
        VirtualFree(start, 0, MEM_RELEASE);
        VirtualFree(start + bytes, 0, MEM_RELEASE);
        VirtualFree(holder, 0, MEM_RELEASE);
    }
    ZeroRange(const ZeroRange&) = delete;
    ZeroRange& operator=(const ZeroRange&) = delete;

    std::vector<std::size_t> Views() const {
        std::vector<std::size_t> starts;
        const void* allocation = nullptr;
        for (std::size_t at = 0; at < bytes;) {
            const auto info = RegionAt(start + at);
            if (info.Type == MEM_MAPPED && info.AllocationBase != allocation) starts.push_back(static_cast<std::size_t>(static_cast<unsigned char*>(info.AllocationBase) - start));
            allocation = info.AllocationBase;
            at = static_cast<std::size_t>(static_cast<unsigned char*>(info.BaseAddress) - start) + info.RegionSize;
        }
        return starts;
    }
    bool Zero(std::size_t begin, std::size_t end) const {
        for (auto at = begin; at < end; at += Page) {
            if (RegionAt(start + at).Protect != PAGE_READONLY || !std::all_of(start + at, start + at + Page, [](unsigned char value) { return value == 0; })) return false;
        }
        return true;
    }
    void Back(std::size_t begin, std::size_t length, unsigned char value) const {
        Mappings::Get().Reset(start + begin, length);
        Mappings::Get().Commit(start + begin, length, PAGE_READWRITE, length, false);
        std::memset(start + begin, value, length);
    }
    bool Holds(std::size_t begin, std::size_t length, unsigned char value) const {
        return std::all_of(start + begin, start + begin + length, [&](unsigned char byte) { return byte == value; });
    }
};

void CheckLargeZeroViewsSplit() {
    using Views = std::vector<std::size_t>;
    constexpr auto Page = ZeroRange::Page;
    constexpr auto View = ZeroRange::View;
    constexpr auto Lead = View - 3 * Page;
    constexpr auto Length = 3 * Page + 3 * View + 5 * Page;
    ZeroRange range(Lead, Length);
    Require(range.Views() == Views{0, 3 * Page, 3 * Page + View, 3 * Page + 2 * View, 3 * Page + 3 * View}, "a zero range was not mapped in the largest aligned views");
    Require(range.Zero(0, Length), "a large zero view is not read-only zeros");

    const auto first = 3 * Page;
    range.Back(first, Page, 1);
    Require(range.Views() == Views{0, first + Page, first + View, first + 2 * View, first + 3 * View}, "backing the front of a zero view split another view");
    range.Back(first + View - 2 * Page, 2 * Page, 2);
    Require(range.Views() == Views{0, first + Page, first + View, first + 2 * View, first + 3 * View}, "backing the end of a zero view split another view");
    range.Back(first + View + 8 * Page, 4 * Page, 3);
    Require(range.Views() == Views{0, first + Page, first + View, first + View + 12 * Page, first + 2 * View, first + 3 * View}, "backing the middle of a zero view did not leave one view on each side");
    Require(range.Holds(first, Page, 1) && range.Holds(first + View - 2 * Page, 2 * Page, 2) && range.Holds(first + View + 8 * Page, 4 * Page, 3), "splitting a zero view changed backed memory");
    Require(range.Zero(0, first) && range.Zero(first + Page, first + View - 2 * Page) && range.Zero(first + View, first + View + 8 * Page) && range.Zero(first + View + 12 * Page, Length), "splitting a zero view changed the zero pages beside it");

    const auto across = first + 2 * View - 6 * Page;
    range.Back(across, 10 * Page, 4);
    Require(range.Holds(across, 10 * Page, 4) && range.Zero(first + View + 12 * Page, across) && range.Zero(across + 10 * Page, Length), "backing the pages across two zero views changed their neighbors");

    Mappings::Get().MapZero(range.start + first, 3 * View);
    Require(range.Views() == Views{0, first, first + View, first + 2 * View, first + 3 * View}, "a zero mapping over split views did not return to large views");
    Mappings::Get().Reset(range.start, Length);
    const auto released = RegionAt(range.start);
    Require(released.State == MEM_RESERVE && released.BaseAddress == range.start && released.RegionSize == Length, "resetting split zero views did not leave one placeholder");
    Mappings::Get().MapZero(range.start, Length);
    Require(range.Views().size() == 5 && range.Zero(0, Length), "a reset zero range was not mapped again");
}

void CheckLargeZeroViewSplitKeepsProtection() {
    constexpr auto Page = ZeroRange::Page;
    ZeroRange range(0, ZeroRange::View);
    DWORD previous;
    Require(VirtualProtect(range.start + 4 * Page, 8 * Page, PAGE_NOACCESS, &previous), "cannot protect part of a zero view");
    range.Back(8 * Page, Page, 5);
    for (std::size_t page = 0; page < 16; ++page) {
        const auto expected = page == 8 ? PAGE_READWRITE : page >= 4 && page < 12 ? PAGE_NOACCESS : PAGE_READONLY;
        Require(RegionAt(range.start + page * Page).Protect == static_cast<DWORD>(expected), "splitting a zero view changed the protection of its pages");
    }
}

void CheckLargeZeroViewSharedMap() {
    constexpr auto Page = ZeroRange::Page;
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, 4 * Page, nullptr);
    Require(section != nullptr, "cannot create a section to map over zero views");
    {
        ZeroRange range(0, 2 * ZeroRange::View);
        const auto base = reinterpret_cast<std::uintptr_t>(range.start);
        mappings.Reset(range.start + 20 * Page, 4 * Page);
        mappings.Map(range.start + 20 * Page, 4 * Page, section, 0, PAGE_READWRITE);
        range.start[21 * Page] = 6;
        std::array<void*, 64> pages{};
        auto count = pages.size();
        Require(mappings.Collect(base, range.bytes, pages.data(), &count, true), "a range of large zero views and shared pages was not collectable");
        Require(std::find(pages.begin(), pages.begin() + count, range.start + 21 * Page) != pages.begin() + count, "a write beside large zero views was not collected");
        Require(std::all_of(pages.begin(), pages.begin() + count, [&](const void* page) { return page >= range.start + 20 * Page && page < range.start + 24 * Page; }), "a large zero view was reported written");
        Require(range.Zero(0, 20 * Page) && range.Zero(24 * Page, range.bytes), "mapping shared pages over a zero view changed its neighbors");
        mappings.Reset(range.start + 20 * Page, 4 * Page);
        count = pages.size();
        Require(!mappings.Collect(base, range.bytes, pages.data(), &count, true), "a hole between zero views remained collectable");
        mappings.MapZero(range.start + 20 * Page, 4 * Page);
        Require(range.Zero(0, range.bytes), "a hole between zero views was not filled with zeros");
    }
    CloseHandle(section);
}

void CheckLargeZeroViewSplitKeepsRacingReads() {
    constexpr auto Page = ZeroRange::Page;
    constexpr auto View = ZeroRange::View;
    constexpr std::size_t Rounds = 4096;
    constexpr unsigned Races = 16;
    ZeroRange range(0, Rounds * View);
    std::atomic<std::size_t> round{0};
    std::atomic<std::size_t> reading{Rounds};
    std::atomic<bool> changed{false};
    const auto before = readFaults.load();
    std::jthread reader([&](std::stop_token stop) {
        while (!stop.stop_requested()) {
            const auto current = round.load(std::memory_order_acquire);
            const auto* view = static_cast<const volatile unsigned char*>(range.start + current * View);
            if (view[0] != 0 || view[View / 2 + Page] != 0 || view[View - 1] != 0) changed.store(true);
            reading.store(current, std::memory_order_release);
        }
    });
    for (std::size_t current = 0; current < Rounds && readFaults - before < Races; ++current) {
        round.store(current, std::memory_order_release);
        while (reading.load(std::memory_order_acquire) != current) std::this_thread::yield();
        Mappings::Get().Reset(range.start + current * View + View / 2, Page);
    }
    reader.request_stop();
    reader.join();
    Require(!changed, "a read beside a split of its zero view did not return zero");
    Require(readFaults != before, "no read raced the split of its zero view");
}

void CheckPrivateCommitCarvesPlaceholders() {
    auto& mappings = Mappings::Get();
    constexpr std::size_t Page = 16384;
    constexpr std::size_t Pages = 256;
    constexpr std::size_t Span = Pages * Page;
    constexpr std::size_t Reserved = std::size_t{1} << 30;
    auto* holder = static_cast<unsigned char*>(mappings.Reserve(nullptr, Reserved));
    Require(holder != nullptr, "cannot reserve a placeholder for private commits");
    auto* memory = holder + Page;
    const auto page = [&](std::size_t index) { return memory + index * Page; };
    const auto at = [](const unsigned char* pointer) { return reinterpret_cast<std::uintptr_t>(pointer); };
    auto before = Mappings::MemoryQueries();
    auto created = mappings.Commit(memory, Span, PAGE_READWRITE, Page, true);
    const auto queries = Mappings::MemoryQueries() - before;
    Require(queries == 1, ("committing 256 fresh pages queried the address space " + std::to_string(queries) + " times").c_str());
    Require(created.size() == 1 && created[0].first == at(memory) && created[0].second == Span, "a fresh commit did not report its range as one created range");
    for (std::size_t index = 0; index < Pages; ++index) {
        const auto info = RegionAt(page(index));
        Require(info.State == MEM_COMMIT && info.Type == MEM_PRIVATE && info.AllocationBase == page(index) && info.RegionSize == Page && info.Protect == PAGE_READWRITE, "a committed page is not a read-write allocation of its own");
    }
    const auto prefix = RegionAt(holder);
    Require(prefix.State == MEM_RESERVE && prefix.AllocationBase == holder && prefix.RegionSize == Page, "the placeholder before the commit changed");
    const auto suffix = RegionAt(page(Pages));
    Require(suffix.State == MEM_RESERVE && suffix.AllocationBase == page(Pages) && suffix.RegionSize == Reserved - Page - Span, "the placeholder after the commit changed");
    for (std::size_t index = 0; index < Pages; ++index) page(index)[8] = static_cast<unsigned char>(index + 1);
    mappings.Reset(page(11), Page);
    const auto released = RegionAt(page(11));
    Require(released.State == MEM_RESERVE && released.AllocationBase == page(11) && released.RegionSize == Page, "a released page did not become a placeholder of its own");
    before = Mappings::MemoryQueries();
    created = mappings.Commit(page(11), Page, PAGE_READWRITE, Page, true);
    Require(Mappings::MemoryQueries() - before <= 1 && created.size() == 1 && created[0].first == at(page(11)) && created[0].second == Page && page(11)[8] == 0, "recommitting a released page was not one fresh allocation");
    for (std::size_t index = 0; index < Pages; ++index) {
        if (index != 11) Require(page(index)[8] == static_cast<unsigned char>(index + 1), "a release or commit changed a neighbouring page");
    }
    created = mappings.Commit(memory, Span, PAGE_READONLY, Page, true);
    Require(created.empty() && RegionAt(page(0)).Protect == PAGE_READONLY && RegionAt(page(Pages - 1)).Protect == PAGE_READONLY, "a protection change reported fresh memory or missed a page");
    mappings.Commit(memory, Span, PAGE_READWRITE, Page, true);
    std::array<void*, 32> written{};
    std::size_t count = written.size();
    mappings.Collect(at(page(40)), 4 * Page, written.data(), &count, true);
    page(41)[4096 + 3] = 1;
    count = written.size();
    Require(mappings.Collect(at(page(40)), 4 * Page, written.data(), &count, true, Collection::Armed) && count == 1 && written[0] == page(41) + 4096, "a carved page lost its write watch");
    mappings.Reset(page(20), 2 * Page);
    mappings.Reset(page(22), 2 * Page);
    created = mappings.Commit(page(20), 4 * Page, PAGE_READWRITE, 4 * Page, true);
    Require(created.size() == 1 && created[0].second == 4 * Page && RegionAt(page(23)).AllocationBase == page(20), "a commit over two placeholders was not one allocation");
    mappings.Reset(memory, Span);
    Require(VirtualFree(holder, Reserved, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS) && VirtualFree(holder, 0, MEM_RELEASE), "cannot release the private commit placeholder");
}

void CheckPrivateCommitEdgeLayouts() {
    auto& mappings = Mappings::Get();
    constexpr std::size_t Page = 16384;
    constexpr std::size_t Pages = 32;
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Pages * Page));
    Require(memory != nullptr, "cannot reserve a placeholder for private commit edges");
    const auto page = [&](std::size_t index) { return memory + index * Page; };
    const auto range = [&](std::size_t first, std::size_t count) { return std::make_pair(reinterpret_cast<std::uintptr_t>(page(first)), count * Page); };
    const auto region = [&](std::size_t first, std::size_t count, DWORD state) {
        const auto info = RegionAt(page(first));
        return info.State == state && info.AllocationBase == page(first) && info.RegionSize == count * Page;
    };
    const auto ownPages = [&](std::size_t first, std::size_t count) {
        for (auto index = first; index < first + count; ++index) {
            if (!region(index, 1, MEM_COMMIT)) return false;
        }
        return true;
    };
    auto before = Mappings::MemoryQueries();
    auto created = mappings.Commit(page(2), 4 * Page, PAGE_READWRITE, 4 * Page, true);
    Require(Mappings::MemoryQueries() - before <= 1 && created.size() == 1 && created[0] == range(2, 4), "a whole-range granule inside a placeholder was not one created range from one query");
    Require(region(0, 2, MEM_RESERVE) && region(2, 4, MEM_COMMIT) && region(6, Pages - 6, MEM_RESERVE), "a whole-range granule inside a placeholder was not one allocation between two placeholders");
    page(2)[8] = 0x5a;
    before = Mappings::MemoryQueries();
    created = mappings.Commit(page(0), 8 * Page, PAGE_READWRITE, Page, true);
    Require(Mappings::MemoryQueries() - before <= 3 && created.size() == 2 && created[0] == range(0, 2) && created[1] == range(6, 2), "a commit around a committed piece did not create exactly the placeholders around it");
    Require(ownPages(0, 2) && region(2, 4, MEM_COMMIT) && page(2)[8] == 0x5a && ownPages(6, 2) && region(8, Pages - 8, MEM_RESERVE), "a commit around a committed piece changed the piece or the layout");
    for (std::size_t index = 0; index < 8; ++index) page(index)[8] = static_cast<unsigned char>(index + 1);
    mappings.Reset(page(6), 2 * Page);
    Require(region(6, 2, MEM_RESERVE) && ownPages(0, 2) && region(2, 4, MEM_COMMIT) && page(1)[8] == 2 && page(5)[8] == 6 && region(8, Pages - 8, MEM_RESERVE), "a partial release of carved pages changed a neighbour");
    mappings.Reset(page(2), 4 * Page);
    before = Mappings::MemoryQueries();
    created = mappings.Commit(page(2), 4 * Page, PAGE_READWRITE, Page, true);
    Require(Mappings::MemoryQueries() - before <= 1 && created.size() == 1 && created[0] == range(2, 4) && ownPages(2, 4) && page(2)[8] == 0 && page(5)[8] == 0, "a fixed remap was not carved into fresh pages");
    Require(page(1)[8] == 2 && region(6, 2, MEM_RESERVE), "a fixed remap changed a neighbour");
    before = Mappings::MemoryQueries();
    created = mappings.Commit(page(6), 4 * Page, PAGE_READWRITE, Page, true);
    Require(Mappings::MemoryQueries() - before <= 2 && created.size() == 1 && created[0] == range(6, 4) && ownPages(6, 4) && region(10, Pages - 10, MEM_RESERVE), "a commit over adjacent placeholders was not carved page by page");
    bool refused = false;
    try {
        mappings.Commit(page(12), Page, PAGE_READWRITE, 0, true);
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    Require(refused && region(10, Pages - 10, MEM_RESERVE), "a zero commit granule was accepted or changed the placeholder");
    mappings.Commit(page(10), 3 * Page, PAGE_READWRITE, 3 * Page, true);
    mappings.Reset(page(10), 3 * Page);
    created = mappings.Commit(page(10), 4 * Page, PAGE_READWRITE, 2 * Page, true);
    Require(created.size() == 1 && created[0] == range(10, 4) && region(10, 2, MEM_COMMIT) && region(12, 2, MEM_COMMIT) && region(14, Pages - 14, MEM_RESERVE), "a granule crossing the end of a carved placeholder did not take the coalescing path");
    mappings.Reset(memory, 14 * Page);
    Require(VirtualFree(memory, Pages * Page, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS) && VirtualFree(memory, 0, MEM_RELEASE), "cannot release the private commit edge placeholder");
}

void CheckPrivateCommitTails() {
    auto& mappings = Mappings::Get();
    constexpr std::size_t Page = 16384;
    constexpr std::size_t Pages = 8;
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Pages * Page));
    Require(memory != nullptr, "cannot reserve a placeholder for private commit tails");
    const auto page = [&](std::size_t index) { return memory + index * Page; };
    const auto at = [](const unsigned char* pointer) { return reinterpret_cast<std::uintptr_t>(pointer); };
    const auto allocation = [](const unsigned char* base, std::size_t bytes, DWORD state) {
        const auto info = RegionAt(base);
        return info.State == state && info.AllocationBase == base && info.RegionSize == bytes;
    };
    const auto unwatched = [](unsigned char* base) {
        std::array<void*, 4> written{};
        ULONG_PTR count = written.size();
        DWORD granularity = 0;
        return GetWriteWatch(0, base, Small, written.data(), &count, &granularity) != 0;
    };
    auto before = Mappings::MemoryQueries();
    auto created = mappings.Commit(page(1), 2 * Page + Small, PAGE_READWRITE, Page, false);
    Require(Mappings::MemoryQueries() - before == 1 && created.size() == 1 && created[0].first == at(page(1)) && created[0].second == 2 * Page + Small, "a commit with a short last piece was not one created range from one query");
    Require(allocation(page(0), Page, MEM_RESERVE) && allocation(page(1), Page, MEM_COMMIT) && allocation(page(2), Page, MEM_COMMIT) && allocation(page(3), Small, MEM_COMMIT) && allocation(page(3) + Small, (Pages - 3) * Page - Small, MEM_RESERVE), "a short last piece was not its own allocation before the rest of the placeholder");
    page(3)[Small - 1] = 7;
    Require(unwatched(page(1)) && unwatched(page(3)), "an unwatched commit carved write-watched pages");
    before = Mappings::MemoryQueries();
    created = mappings.Commit(page(5), 3 * Page, PAGE_READWRITE, Page, true);
    Require(Mappings::MemoryQueries() - before == 1 && created.size() == 1 && created[0].first == at(page(5)) && created[0].second == 3 * Page, "a commit to the end of a placeholder was not one created range from one query");
    Require(allocation(page(3) + Small, 2 * Page - Small, MEM_RESERVE) && allocation(page(5), Page, MEM_COMMIT) && allocation(page(6), Page, MEM_COMMIT) && allocation(page(7), Page, MEM_COMMIT) && page(3)[Small - 1] == 7, "a commit to the end of a placeholder changed the placeholder before it or a neighbour");
    mappings.Reset(page(1), 2 * Page + Small);
    mappings.Reset(page(5), 3 * Page);
    Require(VirtualFree(memory, Pages * Page, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS) && VirtualFree(memory, 0, MEM_RELEASE), "cannot release the private commit tail placeholder");
}

std::set<std::size_t> CollectPages(unsigned char* base, Collection mode) {
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    auto cursor = address;
    const auto end = address + Bytes;
    std::set<std::size_t> result;
    while (cursor < end) {
        std::array<void*, 32> pages{};
        std::size_t available = pages.size();
        Require(Mappings::Get().Collect(cursor, end - cursor, pages.data(), &available, true, mode), "resident collection failed");
        for (std::size_t i = 0; i < available; ++i) result.insert((reinterpret_cast<std::uintptr_t>(pages[i]) - address) / Small);
        if (available < pages.size()) break;
        cursor = reinterpret_cast<std::uintptr_t>(pages[available - 1]) + Small;
    }
    return result;
}

void CheckPinnedResidentPageShared() {
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    auto* first = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    auto* second = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(section && first && second, "cannot allocate pinned resident test memory");
    mappings.ForgetSection(section);
    const auto address = reinterpret_cast<std::uintptr_t>(first);
    mappings.Map(first, Bytes, section, 0, PAGE_READWRITE, true, true);
    MEMORY_BASIC_INFORMATION info{};
    Require(VirtualQuery(first, &info, sizeof(info)) == sizeof(info) && info.Type == MEM_PRIVATE, "the pinned resident test memory is not resident");
    mappings.Pin(address, 16384);
    first[5] = 9;
    mappings.Map(second, Bytes, section, 0, PAGE_READWRITE, true, true);
    Require(second[5] == 9, "the second mapping does not share the pinned resident page");
    CollectPages(first, Collection::Fresh);
    Require(VirtualQuery(first, &info, sizeof(info)) == sizeof(info) && info.Protect == PAGE_READWRITE, "a pinned page was protected once its run became shared");
    Require(CollectPages(first, Collection::Armed) == Pages(0, 4), "a pinned page was trusted as clean once its run became shared");
    Require(CollectPages(first, Collection::Armed) == Pages(0, 4), "a pinned page stopped being reported once its run became shared");
    mappings.Unpin(address, 16384);
    Require(CollectPages(first, Collection::Armed) == Pages(0, 4), "unpin of a shared page was not invalidated");
    Require(CollectPages(first, Collection::Armed).empty(), "unpin of a shared page did not restore tracking");
    mappings.Reset(first, Bytes);
    mappings.Reset(second, Bytes);
    mappings.ForgetSection(section);
    VirtualFree(first, 0, MEM_RELEASE);
    VirtualFree(second, 0, MEM_RELEASE);
    CloseHandle(section);
}

void CheckLargeResidentRunCollects() {
    constexpr std::size_t Large = 0x40000;
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Large, nullptr);
    auto* first = static_cast<unsigned char*>(mappings.Reserve(nullptr, Large));
    Require(section && first, "cannot allocate large resident run test memory");
    mappings.ForgetSection(section);
    mappings.Map(first, Large, section, 0, PAGE_READWRITE, true, true);
    MEMORY_BASIC_INFORMATION info{};
    Require(VirtualQuery(first + Large - Small, &info, sizeof(info)) == sizeof(info) && info.Type == MEM_PRIVATE, "the large resident run test memory is not resident");
    const auto address = reinterpret_cast<std::uintptr_t>(first);
    const auto collect = [&](Collection mode) {
        std::set<std::size_t> result;
        auto cursor = address;
        while (cursor < address + Large) {
            std::array<void*, 32> pages{};
            std::size_t available = pages.size();
            Require(mappings.Collect(cursor, address + Large - cursor, pages.data(), &available, true, mode), "large resident run collection failed");
            for (std::size_t i = 0; i < available; ++i) result.insert((reinterpret_cast<std::uintptr_t>(pages[i]) - address) / Small);
            if (available < pages.size()) break;
            cursor = reinterpret_cast<std::uintptr_t>(pages[available - 1]) + Small;
        }
        return result;
    };
    collect(Collection::All);
    static_cast<volatile unsigned char*>(first)[3 * Small] = 1;
    static_cast<volatile unsigned char*>(first)[Large - Small] = 2;
    Require(collect(Collection::Fresh).empty(), "a fresh collect of a large resident run reported written pages");
    Require(collect(Collection::Armed) == std::set<std::size_t>{3, Large / Small - 1}, "a large resident run did not report its written pages");
    Require(collect(Collection::Armed).empty(), "a large resident run reported its written pages twice");
    mappings.Reset(first, Large);
    mappings.ForgetSection(section);
    VirtualFree(first, 0, MEM_RELEASE);
    CloseHandle(section);
}

void CheckForgottenSectionWithResidentRun() {
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    auto* first = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(section && first, "cannot allocate forgotten resident section test memory");
    mappings.ForgetSection(section);
    mappings.Map(first, Bytes, section, 0, PAGE_READWRITE, true, true);
    MEMORY_BASIC_INFORMATION info{};
    Require(VirtualQuery(first, &info, sizeof(info)) == sizeof(info) && info.Type == MEM_PRIVATE, "the forgotten resident section test memory is not resident");
    first[0] = 7;
    Require(!mappings.ForgetSection(section), "a section with a live resident run was reported blank");
    mappings.Reset(first, Bytes);
    mappings.ForgetSection(section);
    VirtualFree(first, 0, MEM_RELEASE);
    CloseHandle(section);
}

void CheckReplacedResidentRunKeepsTheNewRun(bool partial) {
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    auto* first = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    auto* second = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    auto* third = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(section && first && second && third, "cannot allocate replaced resident run test memory");
    const auto resident = [](unsigned char* address) {
        MEMORY_BASIC_INFORMATION info{};
        return VirtualQuery(address, &info, sizeof(info)) == sizeof(info) && info.Type == MEM_PRIVATE;
    };
    mappings.ForgetSection(section);
    mappings.Map(first, Bytes, section, 0, PAGE_READWRITE, true, true);
    first[0] = 1;
    mappings.ForgetSection(section);
    mappings.Map(second, Bytes, section, 0, PAGE_READWRITE, true, true);
    Require(resident(first) && resident(second), "the replaced resident run test memory is not resident");
    second[0] = 2;
    if (partial) {
        mappings.Reset(first + 16384, 16384);
    } else {
        mappings.Reset(first, Bytes);
    }
    mappings.Map(third, Bytes, section, 0, PAGE_READWRITE, true, true);
    Require(third[0] == 2, "a mapping after the replaced run was released did not see the run that replaced it");
    third[1] = 3;
    Require(second[1] == 3, "a mapping after the replaced run was released diverged from the run that replaced it");
    if (partial) mappings.Reset(first, Bytes);
    mappings.Reset(second, Bytes);
    mappings.Reset(third, Bytes);
    mappings.ForgetSection(section);
    VirtualFree(first, 0, MEM_RELEASE);
    VirtualFree(second, 0, MEM_RELEASE);
    VirtualFree(third, 0, MEM_RELEASE);
    CloseHandle(section);
}

void CheckForgottenSectionKeepsNoPages() {
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    auto* first = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    auto* second = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(section && first && second, "cannot allocate forgotten section test memory");
    const auto resident = [&](unsigned char* address) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info), "resident query failed");
        return info.State == MEM_COMMIT && info.Type == MEM_PRIVATE;
    };
    mappings.Map(first, Bytes, section, 0, PAGE_READWRITE, true, true);
    mappings.Map(second, Bytes, section, 0, PAGE_READWRITE, true, true);
    Require(!resident(first) && !resident(second), "a second mapping kept the first resident");
    mappings.ForgetSection(section);
    mappings.Reset(first, Bytes);
    mappings.Reset(second, Bytes);
    mappings.Map(first, Bytes, section, 0, PAGE_READWRITE, true, true);
    Require(resident(first), "a forgotten section's handle value kept its pages in the section");
    first[0] = 7;
    mappings.ForgetSection(section);
    mappings.Reset(first, Bytes);
    mappings.Map(first, Bytes, section, 0, PAGE_READWRITE, true, true);
    Require(resident(first) && first[0] == 0, "a forgotten section's handle value kept its unmapped bytes");
    mappings.Reset(first, Bytes);
    VirtualFree(first, 0, MEM_RELEASE);
    VirtualFree(second, 0, MEM_RELEASE);
    CloseHandle(section);
}

void CheckReleasedPrivateAllocation() {
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(memory != nullptr, "private reservation failed");
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    std::array<void*, 32> pages{};
    std::size_t count = pages.size();
    Require(mappings.Collect(address, Bytes, pages.data(), &count, true), "a collect over a committed private allocation failed");
    Require(VirtualFree(memory, 0, MEM_RELEASE) != 0, "cannot release the private allocation behind the mappings");
    bool collected = true;
    try {
        count = pages.size();
        collected = mappings.Collect(address, Bytes, pages.data(), &count, true);
    } catch (const std::exception& error) {
        Require(false, (std::string("a collect over a private allocation released behind the mappings threw: ") + error.what()).c_str());
    }
    Require(!collected, "a collect over a private allocation released behind the mappings succeeded");
}

void CheckVerifiedPrivateCollect() {
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(memory != nullptr, "private reservation failed");
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    std::array<void*, 64> pages{};
    std::size_t available = pages.size();
    Require(mappings.Collect(address, Bytes, pages.data(), &available, true), "a verified collect over a private allocation failed");
    static_cast<volatile unsigned char*>(memory)[Small] = 1;
    available = pages.size();
    Require(mappings.Collect(address, Bytes, pages.data(), &available, true) && available == 1 && reinterpret_cast<std::uintptr_t>(pages[0]) == address + Small, "a verified collect over a recorded private allocation lost its write");
    Require(VirtualFree(memory + 2 * Small, Small, MEM_DECOMMIT) != 0, "cannot decommit a private page in place");
    bool collected = false;
    try {
        available = pages.size();
        collected = mappings.Collect(address, Bytes, pages.data(), &available, true);
    } catch (const std::runtime_error& error) {
        Require(std::string(error.what()).find("APS5_VERIFY_DIRECT_COLLECT") != std::string::npos, error.what());
    }
    Require(!collected, "a collect over a recorded private allocation with a page decommitted in place succeeded under APS5_VERIFY_DIRECT_COLLECT");
    mappings.Reset(memory, Bytes);
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckConcurrentWrites() {
    Region region;
    std::atomic<bool> start{false};
    std::thread writer([&] {
        while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
        for (std::size_t page = 0; page < 16; ++page) region.Write(page, static_cast<unsigned char>(page + 1));
    });
    start.store(true, std::memory_order_release);
    region.Collect(Collection::Fresh);
    writer.join();
    for (std::size_t page = 0; page < 16; ++page) Require(region.first[page * Small] == page + 1, "activation lost a concurrent write");
    region.Collect(Collection::Armed);
    Require(region.Collect(Collection::Armed).empty(), "concurrent writes did not settle");
}

void CheckComparedWhenShared() {
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, 2 * Bytes, nullptr);
    auto* first = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * Bytes));
    auto* second = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * Bytes));
    Require(section && first && second, "cannot allocate compared sharing test memory");
    mappings.ForgetSection(section);
    const auto collect = [&](unsigned char* address, std::size_t bytes) {
        std::array<void*, 32> pages{};
        std::size_t count = pages.size();
        return mappings.Collect(reinterpret_cast<std::uintptr_t>(address), bytes, pages.data(), &count, true);
    };
    const auto protection = [](unsigned char* address) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info), "compared sharing protection query failed");
        return info;
    };
    mappings.Map(first, 2 * Bytes, section, 0, PAGE_READWRITE, true, true);
    Require(protection(first).Type == MEM_PRIVATE, "the compared sharing test memory is not resident");
    mappings.CompareWhenShared(reinterpret_cast<std::uintptr_t>(first), Bytes);
    Require(collect(first, 2 * Bytes), "a resident page to be compared when shared stopped being collected");
    mappings.Map(second, 2 * Bytes, section, 0, PAGE_READWRITE, true, true);
    Require(protection(first).Type == MEM_MAPPED && protection(second).Type == MEM_MAPPED, "a second mapping kept the first resident");
    Require(!collect(first, Bytes) && !collect(second, Bytes), "a page to be compared when shared was collected once shared");
    Require(!collect(first, 2 * Bytes), "a collect over a page to be compared when shared succeeded once shared");
    Require(protection(first).Protect == PAGE_READWRITE && protection(second).Protect == PAGE_READWRITE, "a page to be compared when shared was armed once shared");
    const auto before = faults.load();
    first[8] = 0x5a;
    second[Small + 8] = 0xa5;
    Require(faults.load() == before && second[8] == 0x5a && first[Small + 8] == 0xa5, "a store into a page to be compared when shared faulted once shared");
    Require(collect(first + Bytes, Bytes), "a shared page that was never to be compared stopped being collected");
    mappings.Reset(first, 2 * Bytes);
    mappings.Reset(second, 2 * Bytes);
    for (auto* reserved : {first, second}) {
        VirtualFree(reserved, 2 * Bytes, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS);
        VirtualFree(reserved, 0, MEM_RELEASE);
    }
    mappings.ForgetSection(section);
    CloseHandle(section);
}

void CheckResidentOnlyComparedWhenShared() {
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    auto* first = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    auto* second = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(section && first && second, "cannot allocate resident-only sharing test memory");
    mappings.ForgetSection(section);
    mappings.Map(first, Bytes, section, 0, PAGE_READWRITE, true, true);
    MEMORY_BASIC_INFORMATION info{};
    Require(VirtualQuery(first, &info, sizeof(info)) == sizeof(info) && info.Type == MEM_PRIVATE, "the resident-only sharing test memory is not resident");
    mappings.CompareWhenShared(reinterpret_cast<std::uintptr_t>(first), Bytes, true);
    mappings.Map(second, Bytes, section, 0, PAGE_READWRITE, true, true);
    std::array<void*, 32> pages{};
    std::size_t count = pages.size();
    Require(!mappings.Collect(reinterpret_cast<std::uintptr_t>(first), Bytes, pages.data(), &count, true), "a resident page marked to be compared was collected once shared");
    const auto before = faults.load();
    first[8] = 0x3c;
    Require(faults.load() == before && second[8] == 0x3c, "a store into a resident page marked to be compared faulted once shared");
    mappings.Reset(first, Bytes);
    mappings.Reset(second, Bytes);
    for (auto* reserved : {first, second}) {
        VirtualFree(reserved, Bytes, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS);
        VirtualFree(reserved, 0, MEM_RELEASE);
    }
    mappings.ForgetSection(section);
    CloseHandle(section);
    Region region;
    mappings.CompareWhenShared(reinterpret_cast<std::uintptr_t>(region.first), Bytes, true);
    Require(region.Collect(Collection::All, 0, 1) == Pages(0, 1), "marking only resident pages changed a shared view");
    Require(region.Protection(0) == PAGE_READONLY, "a shared view outside a resident-only mark was not armed");
}

void CheckComparedWhenSharedRemapped() {
    auto& mappings = Mappings::Get();
    constexpr std::size_t Page = 16384;
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Bytes, nullptr);
    std::array<unsigned char*, 3> reserved{};
    for (auto& address : reserved) address = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(section && reserved[0] && reserved[1] && reserved[2], "cannot allocate remapped compared sharing test memory");
    mappings.ForgetSection(section);
    const auto collect = [&](unsigned char* address) {
        std::array<void*, 32> pages{};
        std::size_t count = pages.size();
        return mappings.Collect(reinterpret_cast<std::uintptr_t>(address), Page, pages.data(), &count, true);
    };
    const auto memory = [](unsigned char* address) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info), "remapped compared sharing query failed");
        return info;
    };
    const auto share = [&] {
        mappings.Map(reserved[1], Page, section, 0, PAGE_READWRITE, true, true);
        mappings.Map(reserved[2], Page, section, 0, PAGE_READWRITE, true, true);
        Require(memory(reserved[1]).Type == MEM_MAPPED && memory(reserved[2]).Type == MEM_MAPPED, "the remapped page is not shared");
    };
    const auto unmapShared = [&] {
        mappings.Reset(reserved[1], Page);
        mappings.Reset(reserved[2], Page);
    };
    mappings.Map(reserved[0], Page, section, 0, PAGE_READWRITE, true, true);
    Require(memory(reserved[0]).Type == MEM_PRIVATE, "the remapped compared sharing test memory is not resident");
    mappings.CompareWhenShared(reinterpret_cast<std::uintptr_t>(reserved[0]), Page);
    mappings.Reset(reserved[0], Page);
    share();
    Require(!collect(reserved[1]) && !collect(reserved[2]), "a page to be compared when shared was collected after every view was unmapped and it was mapped again");
    Require(memory(reserved[1]).Protect == PAGE_READWRITE && memory(reserved[2]).Protect == PAGE_READWRITE, "a page to be compared when shared was armed after every view was unmapped and it was mapped again");
    const auto before = faults.load();
    reserved[1][8] = 0x6b;
    Require(faults.load() == before && reserved[2][8] == 0x6b, "a store into a remapped page to be compared faulted once shared");
    unmapShared();
    mappings.ForgetSection(section);
    share();
    Require(collect(reserved[1]) && memory(reserved[2]).Protect == PAGE_READONLY, "a forgotten section's handle value kept its pages compared when shared");
    unmapShared();
    for (auto* address : reserved) {
        VirtualFree(address, Bytes, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS);
        VirtualFree(address, 0, MEM_RELEASE);
    }
    mappings.ForgetSection(section);
    CloseHandle(section);
}

void CheckComparedPagesReportedOnce() {
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, 2 * Bytes, nullptr);
    std::array<unsigned char*, 3> reserved{};
    for (auto& address : reserved) address = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * Bytes));
    Require(section && reserved[0] && reserved[1] && reserved[2], "cannot allocate compared page report test memory");
    mappings.ForgetSection(section);
    const auto listed = [&](unsigned char* base, std::size_t begin, std::size_t count, bool unreported) {
        const auto address = reinterpret_cast<std::uintptr_t>(base);
        auto cursor = address + begin * Small;
        const auto end = cursor + count * Small;
        std::set<std::size_t> result;
        while (cursor < end) {
            std::array<void*, 3> pages{};
            std::size_t available = pages.size();
            mappings.ComparedPages(cursor, end - cursor, pages.data(), &available, unreported);
            for (std::size_t i = 0; i < available; ++i) result.insert((reinterpret_cast<std::uintptr_t>(pages[i]) - address) / Small);
            if (available < pages.size()) break;
            cursor = reinterpret_cast<std::uintptr_t>(pages[available - 1]) + Small;
        }
        return result;
    };
    auto* first = reserved[0];
    auto* second = reserved[1];
    mappings.Map(first, 2 * Bytes, section, 0, PAGE_READWRITE, true, true);
    mappings.CompareWhenShared(reinterpret_cast<std::uintptr_t>(first), Bytes);
    Require(listed(first, 0, 32, false).empty() && listed(first, 0, 32, true).empty(), "a resident page to be compared was listed before it was shared");
    mappings.Map(second, 2 * Bytes, section, 0, PAGE_READWRITE, true, true);
    Require(listed(first, 0, 32, false) == Pages(0, 16) && listed(second, 0, 32, false) == Pages(0, 16), "the compared pages of both mappings were not listed once shared");
    Require(listed(first, 2, 4, true) == Pages(2, 6), "a partial take did not report exactly its compared pages");
    std::set<std::size_t> rest = Pages(0, 2);
    rest.insert(6);
    for (std::size_t page = 7; page < 16; ++page) rest.insert(page);
    Require(listed(first, 0, 32, true) == rest, "a compared page was reported twice or not at all");
    Require(listed(first, 0, 32, true).empty() && listed(first, 0, 32, false) == Pages(0, 16), "a compared page was reported again, or a listing consumed its mark");
    Require(listed(second, 0, 32, true) == Pages(0, 16) && listed(second, 0, 32, true).empty(), "the second mapping's compared pages were not reported exactly once");
    mappings.CompareWhenShared(reinterpret_cast<std::uintptr_t>(first), Bytes);
    Require(listed(first, 0, 32, true).empty() && listed(second, 0, 32, true).empty(), "marking compared pages again reported them again");
    mappings.CompareWhenShared(reinterpret_cast<std::uintptr_t>(first + Bytes), Bytes);
    Require(listed(first, 16, 16, true) == Pages(16, 32) && listed(second, 16, 16, true) == Pages(16, 32), "shared pages newly marked to be compared were not reported in every mapping");
    mappings.Map(reserved[2], 2 * Bytes, section, 0, PAGE_READWRITE, true, true);
    Require(listed(reserved[2], 0, 32, true) == Pages(0, 32) && listed(first, 0, 32, true).empty(), "a new mapping of compared pages was not reported, or reported the others again");
    for (auto* address : reserved) mappings.Reset(address, 2 * Bytes);
    for (auto* address : reserved) {
        VirtualFree(address, 2 * Bytes, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS);
        VirtualFree(address, 0, MEM_RELEASE);
    }
    mappings.ForgetSection(section);
    CloseHandle(section);
}
}

namespace {
void CheckSharedMapQueriesPerMapping() {
    constexpr std::size_t Pages = 256;
    constexpr std::size_t Span = Pages * 16384;
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Span, nullptr);
    auto* memory = static_cast<unsigned char*>(Mappings::Get().Reserve(nullptr, Span));
    Require(section && memory, "cannot allocate shared test memory");
    const auto before = Mappings::MemoryQueries();
    Mappings::Get().Map(memory, Span, section, 0, PAGE_READWRITE);
    const auto queries = Mappings::MemoryQueries() - before;
    for (std::size_t page = 0; page < Pages; ++page) memory[page * 16384 + 8] = static_cast<unsigned char>(page);
    for (std::size_t page = 0; page < Pages; ++page) Require(memory[page * 16384 + 8] == static_cast<unsigned char>(page), "a shared page lost its store");
    Mappings::Get().Reset(memory, Span);
    VirtualFree(memory, 0, MEM_RELEASE);
    CloseHandle(section);
    Require(queries < Pages, ("a shared mapping queried the address space for every page: " + std::to_string(queries) + " queries for " + std::to_string(Pages) + " pages").c_str());
}

std::size_t MappedViews(const unsigned char* begin, std::size_t bytes) {
    std::set<void*> bases;
    for (auto cursor = begin; cursor < begin + bytes;) {
        MEMORY_BASIC_INFORMATION info{};
        Require(VirtualQuery(cursor, &info, sizeof(info)) == sizeof(info), "view query failed");
        if (info.Type == MEM_MAPPED) bases.insert(info.AllocationBase);
        cursor = static_cast<const unsigned char*>(info.BaseAddress) + info.RegionSize;
    }
    return bases.size();
}

DWORD ProtectionAt(const unsigned char* address) {
    MEMORY_BASIC_INFORMATION info{};
    Require(VirtualQuery(address, &info, sizeof(info)) == sizeof(info), "protection query failed");
    return info.State == MEM_COMMIT ? info.Protect : 0;
}

void CheckSplitRunReportsRacingStores() {
    auto& mappings = Mappings::Get();
    constexpr std::size_t Page = 16384;
    constexpr std::size_t Span = 64 * Page;
    constexpr std::size_t Rounds = 2000;
    constexpr std::size_t Races = 16;
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Span, nullptr);
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Span));
    Require(section && memory, "cannot allocate split run race test memory");
    mappings.ForgetSection(section);
    auto* target = memory + 50 * Page;
    const auto collect = [&](std::size_t first, std::size_t count, Collection collection) {
        std::array<void*, 32> pages{};
        std::size_t available = pages.size();
        Require(mappings.Collect(reinterpret_cast<std::uintptr_t>(memory + first * Page), count * Page, pages.data(), &available, true, collection), "split run race collection failed");
        std::set<std::size_t> result;
        for (std::size_t i = 0; i < available; ++i) result.insert((reinterpret_cast<std::uintptr_t>(pages[i]) - reinterpret_cast<std::uintptr_t>(memory)) / Small);
        return result;
    };
    std::atomic<std::size_t> round{0};
    std::atomic<std::size_t> finished{0};
    std::atomic<std::size_t> raced{0};
    std::atomic<bool> split{false};
    unsigned char value = 0;
    std::jthread writer([&](std::stop_token stop) {
        for (std::size_t seen = 0; !stop.stop_requested();) {
            const auto current = round.load(std::memory_order_acquire);
            if (current == seen) {
                std::this_thread::yield();
                continue;
            }
            seen = current;
            while (!split.load(std::memory_order_acquire) && !stop.stop_requested()) {
                MEMORY_BASIC_INFORMATION info{};
                if (VirtualQuery(target, &info, sizeof(info)) != sizeof(info) || info.State != MEM_COMMIT || info.Protect != PAGE_EXECUTE_READWRITE) continue;
                static_cast<volatile unsigned char*>(target)[8] = value;
                ++raced;
                break;
            }
            finished.store(seen, std::memory_order_release);
        }
    });
    for (std::size_t current = 1; current <= Rounds && raced < Races; ++current) {
        mappings.Map(memory, Span, section, 0, PAGE_READWRITE);
        for (std::size_t page = 12; page <= 50; page += 2) collect(page, 1, Collection::All);
        Require(ProtectionAt(target) == PAGE_READONLY && ProtectionAt(target - Page) == PAGE_READWRITE, "collection did not arm every other page of the run that races its split");
        const unsigned char before = target[8];
        value = static_cast<unsigned char>(before + 1);
        split.store(false, std::memory_order_relaxed);
        round.store(current, std::memory_order_release);
        mappings.Reset(memory + 10 * Page, Page);
        split.store(true, std::memory_order_release);
        while (finished.load(std::memory_order_acquire) != current) std::this_thread::yield();
        const bool stored = target[8] != before;
        Require(collect(12, 39, Collection::Armed) == (stored ? std::set<std::size_t>{50 * Page / Small} : std::set<std::size_t>{}), stored ? "a store that raced the split of its run was not reported" : "a split of a run reported a page nobody stored to");
    }
    writer.request_stop();
    writer.join();
    Require(raced > 0, "no store landed in the writable window of a split, so the race was not exercised");
    mappings.Reset(memory, Span);
    VirtualFree(memory, 0, MEM_RELEASE);
    mappings.ForgetSection(section);
    CloseHandle(section);
}

void CheckSharedRunIsOneView() {
    constexpr std::size_t Gib = std::size_t{1} << 30;
    HANDLE large = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, static_cast<DWORD>(Gib), nullptr);
    auto* whole = static_cast<unsigned char*>(Mappings::Get().Reserve(nullptr, Gib));
    Require(large && whole, "cannot allocate a shared gibibyte");
    Mappings::Get().Map(whole, Gib, large, 0, PAGE_READWRITE);
    const auto wholeViews = MappedViews(whole, Gib);
    whole[Gib - 1] = 1;
    Mappings::Get().Reset(whole, Gib);
    VirtualFree(whole, 0, MEM_RELEASE);
    CloseHandle(large);
    Require(wholeViews == 1, ("a shared gibibyte was mapped as " + std::to_string(wholeViews) + " views instead of one").c_str());

    constexpr std::size_t Page = 16384;
    constexpr std::size_t Pages = 64;
    constexpr std::size_t Span = Pages * Page;
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Span + Page, nullptr);
    auto* memory = static_cast<unsigned char*>(Mappings::Get().Reserve(nullptr, Span));
    auto* other = static_cast<unsigned char*>(Mappings::Get().Reserve(nullptr, Page));
    Require(section && memory && other, "cannot allocate shared test memory");
    Mappings::Get().Map(memory, Span, section, 0, PAGE_READWRITE);
    for (std::size_t page = 0; page < Pages; ++page) memory[page * Page + 8] = static_cast<unsigned char>(page + 1);
    Require(MappedViews(memory, Span) == 1, "a shared run was not mapped as one view");
    Mappings::Get().SetProtection(reinterpret_cast<std::uintptr_t>(memory + 5 * Page), Page, PAGE_READONLY);
    DWORD previous;
    Require(VirtualProtect(memory + 5 * Page, Page, PAGE_READONLY, &previous), "guest protection of one page failed");
    Require(MappedViews(memory, Span) == 1, "a per-page protection split the run");
    Mappings::Get().Map(other, Page, section, 30 * Page, PAGE_READWRITE);
    Require(MappedViews(memory, Span) == 1, "an alias of one page split the run");
    other[16] = 0x5a;
    Require(memory[30 * Page + 16] == 0x5a, "an alias store did not reach the run");
    std::array<void*, 32> collected{};
    std::size_t available = collected.size();
    Require(Mappings::Get().Collect(reinterpret_cast<std::uintptr_t>(memory + 50 * Page), Page, collected.data(), &available, true, Collection::All), "run collection failed");
    Require(ProtectionAt(memory + 50 * Page) == PAGE_READONLY, "collection did not arm the run's page");
    Mappings::Get().Reset(memory + 10 * Page, Page);
    Require(MappedViews(memory, Span) == 2, ("a partial unmap left " + std::to_string(MappedViews(memory, Span)) + " views instead of two").c_str());
    Require(ProtectionAt(memory + 10 * Page) == 0, "the unmapped page is still mapped");
    Mappings::Get().Map(memory + 20 * Page, Page, section, Span, PAGE_READWRITE);
    Require(MappedViews(memory, Span) == 4, ("a remap of one page left " + std::to_string(MappedViews(memory, Span)) + " views instead of four").c_str());
    Require(memory[20 * Page + 8] == 0, "the remapped page shows the old page");
    for (std::size_t page = 0; page < Pages; ++page) {
        if (page == 10 || page == 20) continue;
        Require(memory[page * Page + 8] == static_cast<unsigned char>(page + 1), ("a split lost page " + std::to_string(page)).c_str());
    }
    Require(ProtectionAt(memory + 5 * Page) == PAGE_READONLY && ProtectionAt(memory + 6 * Page) == PAGE_READWRITE, "a split lost a page protection");
    Require(ProtectionAt(memory + 50 * Page) == PAGE_READONLY, "a split dropped a write-tracking protection");
    const auto before = faults.load();
    memory[50 * Page + 8] = 0x77;
    Require(faults == before + 1, "a write to an armed page of a split run did not fault");
    memory[51 * Page + 8] = 0x78;
    available = collected.size();
    Require(Mappings::Get().Collect(reinterpret_cast<std::uintptr_t>(memory + 50 * Page), 2 * Page, collected.data(), &available, true, Collection::Armed), "armed collection failed");
    Require(available == 1 && collected[0] == memory + 50 * Page, "the split run lost a tracked write");
    Mappings::Get().Reset(memory, Span);
    Mappings::Get().Reset(other, Page);
    VirtualFree(memory, 0, MEM_RELEASE);
    VirtualFree(other, 0, MEM_RELEASE);
    CloseHandle(section);
}

void CheckCommitResetsEveryPageOfARunView() {
    auto& mappings = Mappings::Get();
    constexpr std::size_t Page = 16384;
    constexpr std::size_t Span = 4 * Page;
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Span, nullptr);
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Span));
    Require(section && memory, "cannot allocate recommitted run test memory");
    mappings.ForgetSection(section);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    const auto collect = [&](std::size_t page, std::size_t count, Collection collection) {
        std::array<void*, 32> pages{};
        std::size_t available = pages.size();
        Require(mappings.Collect(address + page * Page, count * Page, pages.data(), &available, true, collection), "recommitted run collection failed");
        std::set<std::size_t> result;
        for (std::size_t i = 0; i < available; ++i) result.insert((reinterpret_cast<std::uintptr_t>(pages[i]) - address) / Small);
        return result;
    };
    mappings.Map(memory, Span, section, 0, PAGE_READWRITE);
    Require(MappedViews(memory, Span) == 1, "the recommitted run was not mapped as one view");
    Require(collect(0, 4, Collection::All) == Pages(0, Span / Small), "the run's first collection did not report its fresh pages");
    MEMORY_BASIC_INFORMATION armed{};
    Require(VirtualQuery(memory, &armed, sizeof(armed)) == sizeof(armed) && armed.Protect == PAGE_READONLY && armed.RegionSize == Span, "collection did not arm every page of the run alike");
    mappings.Commit(memory, Span, PAGE_READWRITE, Page, false);
    Require(ProtectionAt(memory + 3 * Page) == PAGE_READWRITE, "Commit did not reprotect the whole run");
    memory[Page + 8] = 0x5a;
    Require(collect(1, 1, Collection::Armed) == Pages(4, 8), "a store into the second page of a run that Commit reprotected was not collected");
    Require(ProtectionAt(memory + Page) == PAGE_READONLY, "collection did not arm the second page of the recommitted run again");
    const auto before = faults.load();
    memory[Page + Small + 8] = 0x5b;
    Require(faults == before + 1, "a store into the rearmed second page of the run did not fault");
    Require(collect(1, 1, Collection::Armed) == Pages(5, 6), "a store into the rearmed second page of the run was not collected once");
    mappings.Commit(memory, Span, PAGE_READONLY, Page, false);
    for (std::size_t page = 0; page < 4; ++page) {
        std::uint32_t protection = 0;
        Require(mappings.Protection(address + page * Page, &protection) && protection == PAGE_READONLY, ("Commit left page " + std::to_string(page) + " of a run with its old guest protection").c_str());
    }
    mappings.Reset(memory, Span);
    VirtualFree(memory, 0, MEM_RELEASE);
    mappings.ForgetSection(section);
    CloseHandle(section);
}
}

std::set<std::size_t> KnownZeroPages(const void* base, std::size_t bytes) {
    struct Found {
        std::set<std::size_t> pages;
        std::uintptr_t base;
    } found{{}, reinterpret_cast<std::uintptr_t>(base)};
    Mappings::Get().KnownZero(found.base, bytes, [](void* context, std::uintptr_t begin, std::uintptr_t end) {
        auto& result = *static_cast<Found*>(context);
        for (auto at = begin; at < end; at += Small) result.pages.insert((at - result.base) / Small);
    }, &found);
    return found.pages;
}

std::set<std::size_t> PagesBelow(std::size_t count, std::set<std::size_t> without = {}) {
    std::set<std::size_t> pages;
    for (std::size_t page = 0; page < count; ++page) {
        if (!without.contains(page)) pages.insert(page);
    }
    return pages;
}

void CheckKnownZeroPrivate() {
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(memory != nullptr, "known zero private reservation failed");
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    const auto pages = Bytes / Small;
    Require(KnownZeroPages(memory, Bytes) == PagesBelow(pages), "a fresh watched commit is not known zero");
    Require(KnownZeroPages(memory + 3 * Small, 2 * Small) == std::set<std::size_t>{0, 1}, "a known zero query is not clipped to its range");
    static_cast<volatile unsigned char*>(memory)[Small] = 1;
    Require(KnownZeroPages(memory, Bytes) == PagesBelow(pages, {1}), "a written private page stayed known zero");
    static_cast<volatile unsigned char*>(memory)[5 * Small] = 2;
    std::array<void*, 32> written{};
    std::size_t count = written.size();
    Require(mappings.Collect(address, Bytes, written.data(), &count, true), "known zero private collect failed");
    Require(KnownZeroPages(memory, Bytes) == PagesBelow(pages, {1, 5}), "a collect that reset the write watch lost a written page");
    static_cast<volatile unsigned char*>(memory)[7 * Small] = 3;
    count = written.size();
    Require(mappings.Collect(address, Bytes, written.data(), &count, true, Collection::Fresh), "known zero fresh collect failed");
    count = written.size();
    Require(mappings.Collect(address, Bytes, written.data(), &count, true, Collection::Armed), "known zero armed collect failed");
    Require(KnownZeroPages(memory, Bytes) == PagesBelow(pages, {1, 5, 7}), "a fresh or armed collect lost a written page");
    Require(mappings.BeginHostWrite(address + 9 * Small, Small), "known zero host write failed");
    mappings.EndHostWrite(address + 9 * Small, Small);
    Require(KnownZeroPages(memory, Bytes) == PagesBelow(pages, {1, 5, 7, 9}), "a host write window stayed known zero");
    mappings.Reset(memory, Bytes);
    Require(KnownZeroPages(memory, Bytes).empty(), "a reset range stayed known zero");
    VirtualFree(memory, 0, MEM_RELEASE);
    auto* unwatched = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(unwatched != nullptr, "known zero unwatched reservation failed");
    mappings.Commit(unwatched, Bytes, PAGE_READWRITE, Bytes, false);
    Require(KnownZeroPages(unwatched, Bytes).empty(), "memory without a write watch is known zero");
    mappings.Reset(unwatched, Bytes);
    VirtualFree(unwatched, 0, MEM_RELEASE);
}

void CheckKnownZeroReadsBesideZeroPages() {
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(memory != nullptr, "known zero neighbour reservation failed");
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    const auto pages = Bytes / Small;
    static_cast<volatile unsigned char*>(memory)[Small] = 1;
    Require(KnownZeroPages(memory, Bytes) == PagesBelow(pages, {1}), "a written page among known zero pages stayed known zero");
    Require(KnownZeroPages(memory + Small, Small).empty(), "a read of a written page beside known zero pages reported a zero page");
    Require(KnownZeroPages(memory, Small) == std::set<std::size_t>{0}, "the page before a written page is no longer known zero");
    Require(KnownZeroPages(memory + 2 * Small, Small) == std::set<std::size_t>{0}, "the page after a written page is no longer known zero");
    mappings.ForgetKnownZero(address + 4 * Small, 4 * Small);
    Require(KnownZeroPages(memory + 4 * Small, 4 * Small).empty(), "a forgotten span beside known zero pages stayed known zero");
    Require(KnownZeroPages(memory, Bytes) == PagesBelow(pages, {1, 4, 5, 6, 7}), "forgetting a span changed its neighbours");
    mappings.ForgetKnownZero(address, Bytes);
    mappings.ForgetKnownZero(address, Bytes);
    Require(KnownZeroPages(memory, Bytes).empty(), "a range forgotten twice stayed known zero");
    mappings.Reset(memory, Bytes);
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    Require(KnownZeroPages(memory, Bytes) == PagesBelow(pages), "a range committed again after a forget is not known zero");
    mappings.Reset(memory, Bytes);
    Require(KnownZeroPages(memory, Bytes).empty(), "a reset range stayed known zero after a second commit");
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckKnownZeroReadsFarFromZeroPagesSkipTheLock() {
    constexpr std::size_t apart = std::size_t{4} << 30;
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, apart + Bytes));
    Require(memory != nullptr, "known zero far reservation failed");
    auto* other = memory + apart;
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    mappings.Commit(other, Bytes, PAGE_READWRITE, Bytes, true);
    for (std::size_t at = 0; at < Bytes; at += Small) static_cast<volatile unsigned char*>(memory)[at] = 1;
    Require(KnownZeroPages(memory, Bytes).empty(), "written pages stayed known zero");
    const auto before = Mappings::KnownZeroLocks();
    Require(KnownZeroPages(memory, Bytes).empty() && KnownZeroPages(memory + Small + 16, 8).empty(), "a second read of written pages reported a zero page");
    Require(Mappings::KnownZeroLocks() == before, "a read of written pages took the lock for known zero pages 4 GiB away");
    Require(KnownZeroPages(other, Bytes) == PagesBelow(Bytes / Small), "the pages 4 GiB away are no longer known zero");
    Require(Mappings::KnownZeroLocks() != before, "a read of known zero pages did not check them under the lock");
    mappings.Reset(memory, Bytes);
    mappings.Reset(other, Bytes);
    Require(KnownZeroPages(other, Bytes).empty(), "a reset range stayed known zero");
    Require(VirtualFree(memory, apart + Bytes, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS) != 0, "the far reservation was not coalesced");
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckKnownZeroResident() {
    constexpr std::size_t Large = 0x40000;
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Large, nullptr);
    auto* first = static_cast<unsigned char*>(mappings.Reserve(nullptr, Large));
    Require(section && first, "cannot allocate known zero resident test memory");
    mappings.ForgetSection(section);
    mappings.Map(first, Large, section, 0, PAGE_READWRITE, true, true);
    const auto address = reinterpret_cast<std::uintptr_t>(first);
    const auto pages = Large / Small;
    Require(KnownZeroPages(first, Large) == PagesBelow(pages), "a fresh resident run is not known zero");
    static_cast<volatile unsigned char*>(first)[2 * Small] = 7;
    std::array<void*, 64> written{};
    std::size_t count = written.size();
    Require(mappings.Collect(address, Large, written.data(), &count, true), "known zero resident collect failed");
    Require(KnownZeroPages(first, Large) == PagesBelow(pages, {2}), "a written resident page stayed known zero");
    Require(mappings.BeginHostWrite(address + 8 * Small, 4 * Small, false), "known zero host import failed");
    mappings.EndHostWrite(address + 8 * Small, 4 * Small, false);
    for (const auto page : KnownZeroPages(first, Large)) Require(page < 8 || page >= 12, "a host import window stayed known zero");
    mappings.Reset(first, Large);
    Require(KnownZeroPages(first, Large).empty(), "an evicted resident run stayed known zero");
    mappings.Map(first, Large, section, 0, PAGE_READWRITE, true, true);
    Require(!KnownZeroPages(first, Large).contains(2), "a resident page restored with its saved bytes is known zero");
    Require(static_cast<volatile unsigned char*>(first)[2 * Small] == 7, "a remapped resident run lost its saved bytes");
    mappings.Reset(first, Large);
    mappings.ForgetSection(section);
    VirtualFree(first, 0, MEM_RELEASE);
    CloseHandle(section);
}

void CheckKnownZeroFirstReads() {
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(memory != nullptr, "known zero first-read reservation failed");
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    static_cast<void>(static_cast<volatile unsigned char*>(memory)[2 * Small]);
    static_cast<volatile unsigned char*>(memory)[4 * Small] = 0;
    static_cast<volatile unsigned char*>(memory)[6 * Small] = 7;
    std::array<void*, 32> written{};
    std::size_t count = written.size();
    Require(mappings.Collect(address, Bytes, written.data(), &count, true), "known zero first-read collect failed");
    std::set<std::size_t> collected;
    for (std::size_t index = 0; index < count; ++index) collected.insert((static_cast<unsigned char*>(written[index]) - memory) / Small);
    Require(collected.contains(4), "a zero store into a never-written page was not collected as a write");
    Require(collected.contains(6), "a real store into a never-written page was not collected as a write");
    Require(collected.size() <= 3 && !collected.contains(0) && !collected.contains(1) && !collected.contains(3) && !collected.contains(5), "an untouched page was collected as a write");
    Require(KnownZeroPages(memory, Bytes) == PagesBelow(Bytes / Small, collected), "a collected page stayed known zero");
    mappings.Reset(memory, Bytes);
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckKnownZeroShared() {
    Region region;
    Require(KnownZeroPages(region.first, Bytes).empty(), "shared memory is known zero");
}

void CheckArmedPrivateBlocks() {
    Mappings::SetArmGate([] { return true; });
    struct Gate {
        ~Gate() { Mappings::SetArmGate(nullptr); }
    } gate;
    constexpr std::size_t Block = 0x10000;
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * Block));
    Require(memory != nullptr, "armed private reservation failed");
    mappings.Commit(memory, 2 * Block, PAGE_READWRITE, Block, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    const auto collect = [&] {
        std::set<std::size_t> result;
        std::array<void*, 64> pages{};
        std::size_t count = pages.size();
        Require(mappings.Collect(address, 2 * Block, pages.data(), &count, true), "armed private collection failed");
        for (std::size_t i = 0; i < count; ++i) result.insert((reinterpret_cast<std::uintptr_t>(pages[i]) - address) / Small);
        return result;
    };
    const auto arm = [&] {
        for (int walk = 0; walk < 4; ++walk) Require(collect().empty(), "a clean private block reported writes");
    };
    arm();
    Require(RegionAt(memory).Protect == PAGE_READONLY && RegionAt(memory + Block).Protect == PAGE_READONLY, "clean private blocks were not armed");
    std::uint64_t callsBefore = 0;
    std::uint64_t callsAfter = 0;
    std::uint64_t pieces = 0;
    mappings.CollectWork(&callsBefore, &pieces);
    Require(collect().empty(), "armed private blocks reported writes");
    mappings.CollectWork(&callsAfter, &pieces);
    Require(callsAfter == callsBefore, "a collect over armed private blocks made a system call");
    const auto faultsBefore = faults.load();
    static_cast<volatile unsigned char*>(memory)[Small] = 1;
    Require(faults.load() == faultsBefore + 1, "a write to an armed private block did not fault once");
    Require(RegionAt(memory).Protect == PAGE_READWRITE && RegionAt(memory + Block).Protect == PAGE_READONLY, "a write reopened the wrong private block");
    static_cast<volatile unsigned char*>(memory)[3 * Small] = 1;
    Require(collect() == std::set<std::size_t>{1, 3}, "writes to a reopened private block were not reported");
    Require(collect().empty(), "writes to a reopened private block were reported twice");
    Require(mappings.BeginHostWrite(address + Block, Small), "a host write over an armed private block was refused");
    Require(RegionAt(memory + Block).Protect == PAGE_READWRITE, "a host write did not reopen an armed private block");
    memory[Block] = 2;
    mappings.EndHostWrite(address + Block, Small);
    Require(collect().contains(Block / Small), "a host write into an armed private block was not reported");
    for (int fault = 0; fault < 4; ++fault) {
        arm();
        static_cast<volatile unsigned char*>(memory)[0] = static_cast<unsigned char>(fault);
        Require(collect().contains(0), "a write to a rearmed private block was not reported");
    }
    arm();
    Require(RegionAt(memory).Protect == PAGE_READWRITE, "a private block that keeps faulting was armed again");
    arm();
    Require(RegionAt(memory + Block).Protect == PAGE_READONLY, "a clean private block was not armed again");
    mappings.SetProtection(address + Block + 4 * Small, 4 * Small, PAGE_READWRITE);
    Require(RegionAt(memory + Block).Protect == PAGE_READWRITE && RegionAt(memory + Block + 12 * Small).Protect == PAGE_READWRITE, "a protection change inside an armed private block left the rest of it read-only");
    DWORD previous = 0;
    Require(VirtualProtect(memory + Block + 4 * Small, 4 * Small, PAGE_READWRITE, &previous) != 0, "cannot change the protection inside an armed private block");
    memory[Block + 12 * Small] = 4;
    Require(collect().contains(Block / Small + 12), "a write beside a protection change inside an armed private block was not reported");
    arm();
    Require(RegionAt(memory + Block).Protect == PAGE_READONLY, "a private block was not armed again after a partial protection change");
    mappings.SetProtection(address + Block, Block, PAGE_READWRITE);
    Require(VirtualProtect(memory + Block, Block, PAGE_READWRITE, &previous) != 0, "cannot change the protection of an armed private block");
    memory[Block + Small] = 3;
    Require(collect().contains(Block / Small + 1), "a write after a protection change was not reported");
    mappings.Reset(memory, 2 * Block);
    VirtualFree(memory, 0, MEM_RELEASE);
}

std::vector<std::pair<std::uintptr_t, std::uintptr_t>> storeNotices;

struct NoticeScope {
    explicit NoticeScope(bool armPrivate) {
        storeNotices.clear();
        Mappings::SetArmGate(armPrivate ? +[] { return true; } : +[] { return false; });
        Mappings::SetWriteSink(+[](std::uintptr_t begin, std::uintptr_t end) noexcept { storeNotices.emplace_back(begin, end); });
    }
    ~NoticeScope() {
        Mappings::SetWriteSink(nullptr);
        Mappings::SetArmGate(nullptr);
    }
    bool Take(std::uintptr_t address) {
        const bool covered = std::any_of(storeNotices.begin(), storeNotices.end(), [&](const auto& range) { return range.first <= address && address < range.second; });
        storeNotices.clear();
        return covered;
    }
};

void CheckPrivateWriteNotices() {
    constexpr std::size_t Block = 0x10000;
    NoticeScope notices(true);
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, 3 * Block));
    Require(memory != nullptr, "write notice reservation failed");
    mappings.Commit(memory, 3 * Block, PAGE_READWRITE, Block, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    StoreInto(memory + 2 * Small, 9);
    Require(!mappings.NoticesArmed(address, Small), "memory that was never armed reported armed notices");
    Require(mappings.ArmNotices(address + Small, Small) && mappings.ArmNotices(address, Block + Small), "a writable private range was not armed for write notices");
    Require(mappings.NoticesArmed(address, 2 * Block) && !mappings.NoticesArmed(address, 3 * Block), "armed notices do not cover exactly the armed blocks");
    Require(RegionAt(memory).Protect == PAGE_READONLY && RegionAt(memory + 2 * Block).Protect == PAGE_READWRITE, "arming write notices protected the wrong blocks");
    std::uint32_t protection = 0;
    Require(mappings.Protection(address, &protection) && protection == PAGE_READWRITE, "a block armed for write notices did not report the guest's protection");
    std::array<void*, 64> written{};
    std::size_t count = written.size();
    Require(mappings.Collect(address, Block, written.data(), &count, true) && count == 1 && written[0] == memory + 2 * Small, "a store made before arming was not collected afterwards");
    for (int round = 0; round < 8; ++round) {
        Require(mappings.ArmNotices(address, Block), "a block was not armed again after a store");
        storeNotices.clear();
        const auto before = faults.load();
        StoreInto(memory + 5 * Small + 8, static_cast<unsigned char>(round + 1));
        StoreInto(memory + 6 * Small, 1);
        Require(faults.load() == before + 1 && memory[5 * Small + 8] == round + 1, "a store into an armed block did not fault exactly once and land");
        Require(storeNotices.size() == 1 && notices.Take(address + 5 * Small), "a store into an armed block did not give exactly one notice");
        Require(!mappings.NoticesArmed(address, Small) && mappings.NoticesArmed(address + Block, Small), "a store opened the wrong block");
        protection = 0;
        Require(mappings.Protection(address, &protection) && protection == PAGE_READWRITE, "a block a store opened did not report the guest's protection");
        count = written.size();
        Require(mappings.Collect(address, Block, written.data(), &count, true) && count == 2, "a store that opened an armed block was not collected");
    }
    Require(mappings.ArmNotices(address, Block), "a block was not armed for the host write check");
    Require(mappings.BeginHostWrite(address, Small), "a host write over an armed block was refused");
    Require(notices.Take(address) && RegionAt(memory).Protect == PAGE_READWRITE, "a host write did not give a notice and open the block");
    Require(!mappings.ArmNotices(address, Small) && RegionAt(memory).Protect == PAGE_READWRITE, "a block was armed during a host write");
    mappings.EndHostWrite(address, Small);
    Require(mappings.ArmNotices(address, Small), "a block was not armed after its host write ended");
    storeNotices.clear();
    mappings.OpenNotices(address, address + Small);
    Require(notices.Take(address) && RegionAt(memory).Protect == PAGE_READWRITE, "opening the notices of a block did not give a notice and make it writable");
    Require(mappings.ArmNotices(address, Small), "a block was not armed for the protection check");
    storeNotices.clear();
    mappings.SetProtection(address, Block, PAGE_READWRITE);
    Require(notices.Take(address) && !mappings.NoticesArmed(address, Small), "a protection change over an armed block gave no notice");
    DWORD previous = 0;
    Require(VirtualProtect(memory, Block, PAGE_READWRITE, &previous) != 0, "cannot restore the protection of an armed block");
    Require(mappings.ArmNotices(address, Small), "a block was not armed for the recommit check");
    storeNotices.clear();
    mappings.Commit(memory, Block, PAGE_READWRITE, Block, true);
    Require(notices.Take(address) && RegionAt(memory).Protect == PAGE_READWRITE, "committing over an armed block gave no notice or left it read-only");
    Require(mappings.ArmNotices(address, Small), "a block was not armed for the unmap check");
    storeNotices.clear();
    mappings.Reset(memory, 3 * Block);
    Require(notices.Take(address) && !mappings.NoticesArmed(address, Small), "unmapping an armed block gave no notice");
    Require(!mappings.ArmNotices(address, Small), "unmapped memory was armed");
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckHeldArming() {
    constexpr std::size_t Block = 0x10000;
    NoticeScope notices(true);
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * Block));
    Require(memory != nullptr, "held arming reservation failed");
    mappings.Commit(memory, 2 * Block, PAGE_READWRITE, Block, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    std::array<void*, 64> written{};
    const auto walk = [&] {
        std::size_t count = written.size();
        Require(mappings.Collect(address, 2 * Block, written.data(), &count, true), "a private range was not collected while its arming was held");
        return count;
    };
    Require(mappings.ArmNotices(address, Block), "a block was not armed before its arming was held");
    storeNotices.clear();
    mappings.HoldArming(address + 3 * Small, Small);
    Require(notices.Take(address) && RegionAt(memory).Protect == PAGE_READWRITE, "holding the arming of an armed block gave no notice or left it read-only");
    mappings.HoldArming(address + 3 * Small, Small);
    Require(mappings.ArmingHeld(address, Small) && !mappings.ArmingHeld(address + Block, Block) && !mappings.ArmingHeld(address, 0), "a held page did not hold exactly its block");
    Require(!mappings.ArmNotices(address, Small) && !mappings.ArmNotices(address, 2 * Block), "a block was armed for write notices while its arming was held");
    Require(mappings.ArmNotices(address + Block, Block), "the block beside a held block was not armed");
    static_cast<void>(walk());
    const auto before = faults.load();
    StoreInto(memory + Small, 4);
    Require(faults.load() == before && walk() == 1 && written[0] == memory + Small, "a store into a held block faulted or was not collected");
    for (int turn = 0; turn < 8; ++turn) Require(walk() == 0 && RegionAt(memory).Protect == PAGE_READWRITE, "clean walks write-protected a block while its arming was held");
    mappings.ReleaseArming(address + 3 * Small, Small);
    Require(mappings.ArmingHeld(address, Small) && !mappings.ArmNotices(address, Small), "releasing one of two holds released the block");
    mappings.ReleaseArming(address + 3 * Small, Small);
    Require(!mappings.ArmingHeld(address, Small), "releasing the last hold did not release the block");
    Require(walk() == 0 && RegionAt(memory).Protect == PAGE_READONLY && !mappings.NoticesArmed(address, Small), "a clean walk after the release did not write-protect the block");
    Require(mappings.ArmNotices(address, Small) && RegionAt(memory).Protect == PAGE_READONLY, "a block was not armed after its hold was released");
    mappings.Reset(memory, 2 * Block);
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckArmingForgetsWrittenZeroPages() {
    NoticeScope notices(true);
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(memory != nullptr, "known zero arming reservation failed");
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    static_cast<volatile unsigned char*>(memory)[3 * Small] = 1;
    Require(mappings.ArmNotices(address, Bytes), "a fresh private block was not armed for write notices");
    Require(KnownZeroPages(memory, Bytes) == PagesBelow(Bytes / Small, {3}), "a page written before its block was armed stayed known zero");
    static_cast<volatile unsigned char*>(memory)[5 * Small] = 1;
    Require(KnownZeroPages(memory, Bytes) == PagesBelow(Bytes / Small, {3, 5}), "a page written after its block was armed stayed known zero");
    std::array<void*, 32> written{};
    std::size_t count = written.size();
    Require(mappings.Collect(address, Bytes, written.data(), &count, true) && count == 2, "arming a block over known zero pages lost a written page");
    mappings.Reset(memory, Bytes);
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckPrivateWriteNoticesNeedTheGate() {
    NoticeScope notices(false);
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    Require(memory != nullptr, "ungated write notice reservation failed");
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    Require(!mappings.ArmNotices(address, Small) && !mappings.NoticesArmed(address, Small) && RegionAt(memory).Protect == PAGE_READWRITE, "private memory was armed while private block arming is off");
    mappings.HoldArming(address, Small);
    const auto checks = mappings.HeldChecks();
    Require(!mappings.ArmNotices(address, Small) && !mappings.ArmingHeld(address, Small) && mappings.HeldChecks() == checks, "held ranges were searched while private block arming is off");
    mappings.ReleaseArming(address, Small);
    mappings.Reset(memory, Bytes);
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckSharedWriteNotices() {
    NoticeScope notices(false);
    auto& mappings = Mappings::Get();
    Region region;
    const auto first = reinterpret_cast<std::uintptr_t>(region.first);
    const auto alias = reinterpret_cast<std::uintptr_t>(region.alias);
    const auto arm = [&](std::uintptr_t address, std::size_t bytes) {
        static_cast<void>(region.Collect(Collection::All));
        return mappings.ArmNotices(address, bytes);
    };
    Require(!mappings.ArmNotices(first + Small, 2 * Small) && region.Protection(1) == PAGE_READWRITE && region.Protection(1, true) == PAGE_READWRITE, "a shared page no collect had armed was armed for write notices");
    Require(arm(first + Small, 2 * Small), "a shared range was not armed for write notices after a collect");
    Require(mappings.NoticesArmed(first + Small, 2 * Small) && !mappings.NoticesArmed(first, Small), "shared notices do not cover exactly the armed pages");
    Require(region.Protection(1) == PAGE_READONLY && region.Protection(1, true) == PAGE_READONLY, "a noticed shared range is writable through an alias");
    storeNotices.clear();
    region.Write(0, 4);
    Require(storeNotices.empty(), "a store into a shared page without notices gave one");
    storeNotices.clear();
    StoreInto(region.alias + Small, 3);
    Require(region.first[Small] == 3, "a store through an alias was lost");
    Require(std::any_of(storeNotices.begin(), storeNotices.end(), [&](const auto& range) { return range.first <= first + Small && first + Small < range.second; }) && notices.Take(alias + Small), "a store through an alias did not give a notice at every alias");
    Require(!mappings.NoticesArmed(first + Small, Small) && mappings.NoticesArmed(first + 2 * Small, Small), "a store opened the notices of the wrong shared page");
    Require(!mappings.ArmNotices(first + Small, Small), "a shared page a store had opened was armed again before the next collect");
    Require(arm(first, Small), "a shared page was not armed for the collect check");
    static_cast<void>(region.Collect(Collection::All));
    storeNotices.clear();
    region.Write(0, 5);
    Require(notices.Take(first), "a store after a collect gave no notice for an armed shared page");
    Require(arm(first, Small), "a shared page was not armed for the host write check");
    storeNotices.clear();
    Require(mappings.BeginHostWrite(first, Small), "a host write over an armed shared page was refused");
    Require(notices.Take(first) && !mappings.ArmNotices(first, Small), "a host write over a shared page gave no notice or did not refuse arming");
    mappings.EndHostWrite(first, Small);
    Require(arm(first, 2 * Small), "a shared page was not armed for the import check");
    storeNotices.clear();
    Require(mappings.BeginHostWrite(first, Small, false), "a host import over an armed shared page was refused");
    Require(notices.Take(first + Small) && !mappings.NoticesArmed(first + Small, Small) && !mappings.ArmNotices(first, Small), "a host import over a shared page gave no notice for the whole page or did not refuse arming");
    mappings.EndHostWrite(first, Small, false);
    Require(arm(first, Small), "a shared page was not armed for the pin check");
    storeNotices.clear();
    mappings.Pin(first, Small);
    Require(notices.Take(first) && !mappings.ArmNotices(first, Small), "pinning a shared page gave no notice or did not refuse arming");
    mappings.Unpin(first, Small);
    Require(arm(first, Small), "a shared page was not armed for the unmap check");
    storeNotices.clear();
    mappings.Reset(region.alias, Bytes);
    Require(notices.Take(alias), "unmapping an alias of an armed shared page gave no notice");
}

void CheckResidentWriteNotices() {
    constexpr std::size_t Large = 0x40000;
    NoticeScope notices(true);
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Large, nullptr);
    auto* resident = static_cast<unsigned char*>(mappings.Reserve(nullptr, Large));
    Require(section && resident, "cannot allocate resident write notice memory");
    mappings.Map(resident, Large, section, 0, PAGE_READWRITE, true, true);
    const auto address = reinterpret_cast<std::uintptr_t>(resident);
    Require(mappings.ArmNotices(address + Bytes, Small) && RegionAt(resident + Bytes).Protect == PAGE_READONLY && RegionAt(resident).Protect == PAGE_READWRITE, "a resident block was not armed for write notices");
    storeNotices.clear();
    StoreInto(resident + Bytes + 3 * Small, 4);
    Require(resident[Bytes + 3 * Small] == 4 && notices.Take(address + Bytes + 3 * Small), "a store into an armed resident block was lost or gave no notice");
    std::array<void*, 64> written{};
    std::size_t count = written.size();
    Require(mappings.Collect(address, Large, written.data(), &count, true), "a resident run with write notices was not collectable");
    Require(std::find(written.begin(), written.begin() + static_cast<std::ptrdiff_t>(count), resident + Bytes + 3 * Small) != written.begin() + static_cast<std::ptrdiff_t>(count), "a store that opened an armed resident block was not collected");
    mappings.Reset(resident, Large);
    mappings.ForgetSection(section);
    VirtualFree(resident, 0, MEM_RELEASE);
    CloseHandle(section);
}

std::atomic<unsigned char*> armRaceTarget{nullptr};
std::thread armRaceWriter;

void StoreWhileArming(std::uintptr_t block) {
    auto* target = armRaceTarget.exchange(nullptr);
    if (target == nullptr || reinterpret_cast<std::uintptr_t>(target) - block >= 0x10000) {
        if (target != nullptr) armRaceTarget.store(target);
        return;
    }
    const auto before = faults.load();
    armRaceWriter = std::thread([target] { *static_cast<volatile unsigned char*>(target) = 0x5a; });
    for (int wait = 0; wait < 50 && faults.load() == before; ++wait) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    Require(faults.load() == before, "a store into a block being armed was handled before the block was armed");
}

void CheckStoreWhileArming() {
    Mappings::SetArmGate([] { return true; });
    struct Gate {
        ~Gate() {
            Mappings::SetArmHook(nullptr);
            Mappings::SetArmGate(nullptr);
        }
    } gate;
    constexpr std::size_t Block = 0x10000;
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Block));
    Require(memory != nullptr, "arming race reservation failed");
    mappings.Commit(memory, Block, PAGE_READWRITE, Block, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    const auto collect = [&] {
        std::set<std::size_t> result;
        std::array<void*, 16> pages{};
        std::size_t count = pages.size();
        Require(mappings.Collect(address, Block, pages.data(), &count, true), "arming race collection failed");
        for (std::size_t i = 0; i < count; ++i) result.insert((reinterpret_cast<std::uintptr_t>(pages[i]) - address) / Small);
        return result;
    };
    armRaceTarget.store(memory + 5 * Small);
    Mappings::SetArmHook(StoreWhileArming);
    const auto faultsBefore = faults.load();
    for (int walk = 0; walk < 4 && armRaceTarget.load() != nullptr; ++walk) Require(collect().empty(), "a clean private block reported writes before the racing store");
    Mappings::SetArmHook(nullptr);
    Require(armRaceTarget.load() == nullptr && armRaceWriter.joinable(), "the clean private block was never armed");
    armRaceWriter.join();
    Require(faults.load() == faultsBefore + 1, "a store into a block being armed did not fault once");
    Require(memory[5 * Small] == 0x5a, "a store into a block being armed was lost");
    Require(RegionAt(memory).Protect == PAGE_READWRITE, "a store into a block being armed left it read-only");
    Require(collect() == std::set<std::size_t>{5}, "a store into a block being armed was not reported");
    mappings.Reset(memory, Block);
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckSmallBufferOverArmedFaults() {
    Mappings::SetArmGate([] { return true; });
    struct Gate {
        ~Gate() { Mappings::SetArmGate(nullptr); }
    } gate;
    constexpr std::size_t Block = 0x10000;
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Block));
    Require(memory != nullptr, "small buffer reservation failed");
    mappings.Commit(memory, Block, PAGE_READWRITE, Block, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    const auto collect = [&](std::size_t capacity) {
        std::set<std::size_t> result;
        std::array<void*, 16> pages{};
        std::size_t count = capacity;
        Require(mappings.Collect(address, Block, pages.data(), &count, true), "small buffer collection failed");
        Require(count <= capacity, "a collect reported more pages than its buffer holds");
        for (std::size_t i = 0; i < count; ++i) result.insert((reinterpret_cast<std::uintptr_t>(pages[i]) - address) / Small);
        return result;
    };
    for (int walk = 0; walk < 4; ++walk) Require(collect(16).empty(), "a clean private block reported writes");
    Require(RegionAt(memory).Protect == PAGE_READONLY, "the clean private block was not armed");
    const auto faultsBefore = faults.load();
    static_cast<volatile unsigned char*>(memory)[9 * Small] = 1;
    Require(faults.load() == faultsBefore + 1, "a write to an armed private block did not fault once");
    static_cast<volatile unsigned char*>(memory)[2 * Small] = 1;
    static_cast<volatile unsigned char*>(memory)[14 * Small] = 1;
    std::set<std::size_t> reported;
    for (int call = 0; call < 8; ++call) {
        const auto pages = collect(1);
        if (pages.empty()) break;
        reported.insert(pages.begin(), pages.end());
    }
    Require(reported == std::set<std::size_t>{2, 9, 14}, "a one-page buffer lost a write to a faulted armed block");
    Require(collect(16).empty(), "a one-page buffer left a write to a faulted armed block behind");
    mappings.Reset(memory, Block);
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckArmedResidentRun() {
    Mappings::SetArmGate([] { return true; });
    struct Gate {
        ~Gate() { Mappings::SetArmGate(nullptr); }
    } gate;
    constexpr std::size_t Large = 0x40000;
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Large, nullptr);
    auto* first = static_cast<unsigned char*>(mappings.Reserve(nullptr, Large));
    Require(section && first, "cannot allocate armed resident run test memory");
    mappings.ForgetSection(section);
    mappings.Map(first, Large, section, 0, PAGE_READWRITE, true, true);
    Require(RegionAt(first).Type == MEM_PRIVATE, "the armed resident run test memory is not resident");
    const auto address = reinterpret_cast<std::uintptr_t>(first);
    const auto collect = [&] {
        std::set<std::size_t> result;
        auto cursor = address;
        while (cursor < address + Large) {
            std::array<void*, 32> pages{};
            std::size_t available = pages.size();
            Require(mappings.Collect(cursor, address + Large - cursor, pages.data(), &available, true), "armed resident run collection failed");
            for (std::size_t i = 0; i < available; ++i) result.insert((reinterpret_cast<std::uintptr_t>(pages[i]) - address) / Small);
            if (available < pages.size()) break;
            cursor = reinterpret_cast<std::uintptr_t>(pages[available - 1]) + Small;
        }
        return result;
    };
    for (int walk = 0; walk < 5; ++walk) collect();
    Require(RegionAt(first + Large - Small).Protect == PAGE_READONLY, "a clean resident run was not armed");
    const auto faultsBefore = faults.load();
    static_cast<volatile unsigned char*>(first)[Large - Small] = 1;
    Require(faults.load() == faultsBefore + 1, "a write to an armed resident run did not fault once");
    Require(collect() == std::set<std::size_t>{Large / Small - 1}, "a write to an armed resident run was not reported");
    Require(collect().empty(), "a write to an armed resident run was reported twice");
    mappings.Reset(first, Large);
    mappings.ForgetSection(section);
    VirtualFree(first, 0, MEM_RELEASE);
}

void CheckKnownZeroReadsSkipFirstReadReports() {
    constexpr std::size_t Large = 8u << 20u;
    constexpr std::size_t Pages = Large / Small;
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Large));
    Require(memory != nullptr, "known zero read reservation failed");
    mappings.Commit(memory, Large, PAGE_READWRITE, Large, true);
    const auto address = reinterpret_cast<std::uintptr_t>(memory);
    std::vector<void*> written(Pages);
    const auto collect = [&] {
        std::size_t count = written.size();
        Require(mappings.Collect(address, Large, written.data(), &count, true), "known zero read collect failed");
        std::set<std::size_t> pages;
        for (std::size_t index = 0; index < count; ++index) pages.insert((static_cast<unsigned char*>(written[index]) - memory) / Small);
        return pages;
    };
    Require(collect().empty(), "a fresh watched commit reported writes");
    for (std::size_t page = 0; page < Pages / 4; ++page) static_cast<void>(static_cast<volatile unsigned char*>(memory)[page * Small]);
    std::array<unsigned char, Small> buffer{};
    for (std::size_t page = Pages / 4; page < Pages / 2; ++page) {
        SIZE_T read = 0;
        Require(ReadProcessMemory(GetCurrentProcess(), memory + page * Small, buffer.data(), buffer.size(), &read) && read == buffer.size(), "a read of a never-written page failed");
    }
    const auto reported = collect();
    for (const auto page : reported) Require(page < Pages / 2, "an untouched page was collected as a write");
    if (reported.empty()) std::cout << "first reads of demand-zero pages are not reported as writes on this system\n";
    else std::cout << "first reads of demand-zero pages reported " << reported.size() << " of " << Pages / 2 << " read pages as written\n";
    auto* half = memory + Large / 2;
    const auto halfAddress = reinterpret_cast<std::uintptr_t>(half);
    Require(KnownZeroPages(half, Large / 2) == PagesBelow(Pages / 2), "an untouched page is not known zero");
    std::vector<std::pair<std::uintptr_t, std::uintptr_t>> zero;
    mappings.KnownZero(halfAddress, Large / 2, [](void* context, std::uintptr_t begin, std::uintptr_t end) { static_cast<std::vector<std::pair<std::uintptr_t, std::uintptr_t>>*>(context)->emplace_back(begin, end); }, &zero);
    std::vector<unsigned char> copy(Large / 2, 0x5a);
    std::size_t done = 0;
    for (const auto& [begin, end] : zero) {
        const auto offset = static_cast<std::size_t>(begin - halfAddress);
        if (offset > done) std::memcpy(copy.data() + done, half + done, offset - done);
        std::memset(copy.data() + offset, 0, static_cast<std::size_t>(end - begin));
        done = static_cast<std::size_t>(end - halfAddress);
    }
    if (done < copy.size()) std::memcpy(copy.data() + done, half + done, copy.size() - done);
    Require(std::all_of(copy.begin(), copy.end(), [](unsigned char value) { return value == 0; }), "a read that skipped known-zero pages did not return zeros");
    Require(collect().empty(), "a read that skipped known-zero pages was collected as a write");
    static_cast<volatile unsigned char*>(half)[3 * Small + 5] = 0;
    Require(collect() == std::set<std::size_t>{Pages / 2 + 3}, "a zero store after a read that skipped known-zero pages was not collected");
    mappings.Reset(memory, Large);
    VirtualFree(memory, 0, MEM_RELEASE);
}

void CheckResidentRunNoAccessTransitions() {
    constexpr std::size_t Page = 16384;
    constexpr std::size_t Large = 4 * Bytes;
    constexpr std::size_t Chunk = 0x200000;
    auto& mappings = Mappings::Get();
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Large, nullptr);
    unsigned char* first = nullptr;
    for (int attempt = 0; attempt < 8 && first == nullptr; ++attempt) {
        auto* span = static_cast<unsigned char*>(VirtualAlloc(nullptr, 2 * Chunk, MEM_RESERVE, PAGE_NOACCESS));
        Require(span != nullptr, "cannot find an address range for the resident run");
        const auto aligned = (reinterpret_cast<std::uintptr_t>(span) + Chunk - 1) & ~static_cast<std::uintptr_t>(Chunk - 1);
        VirtualFree(span, 0, MEM_RELEASE);
        first = static_cast<unsigned char*>(mappings.Reserve(reinterpret_cast<void*>(aligned), Large));
    }
    Require(section && first, "cannot allocate resident no-access transition test memory");
    mappings.ForgetSection(section);
    const auto address = reinterpret_cast<std::uintptr_t>(first);
    const auto tryCollect = [&](std::uintptr_t at, std::size_t bytes, Collection mode = Collection::All) {
        std::array<void*, 64> pages{};
        std::size_t count = pages.size();
        const bool ok = mappings.Collect(at, bytes, pages.data(), &count, true, mode);
        std::set<std::size_t> result;
        if (ok) {
            for (std::size_t i = 0; i < count; ++i) result.insert((reinterpret_cast<std::uintptr_t>(pages[i]) - address) / Small);
        }
        return std::make_pair(ok, result);
    };
    DWORD previous;
    mappings.Map(first, Large, section, 0, PAGE_NOACCESS, true, true);
    Require(mappings.ResidentRunHasNoAccess(address), "a resident run mapped PAGE_NOACCESS did not mark hasNoAccess");
    Require(!tryCollect(address, Large).first, "a resident run mapped PAGE_NOACCESS was collected");
    mappings.SetProtection(address, Large, PAGE_READWRITE);
    Require(VirtualProtect(first, Large, PAGE_READWRITE, &previous), "cannot restore full resident run protection");
    Require(!mappings.ResidentRunHasNoAccess(address), "restoring a full resident run via SetProtection did not clear hasNoAccess");
    Require(tryCollect(address, Large).first, "a full resident run restored via SetProtection failed to collect");

    mappings.SetProtection(address + Page, Page, PAGE_NOACCESS);
    Require(VirtualProtect(first + Page, Page, PAGE_NOACCESS, &previous), "cannot protect first resident page no-access");
    Require(mappings.ResidentRunHasNoAccess(address), "protecting a page of a resident run PAGE_NOACCESS did not set hasNoAccess");
    Require(!tryCollect(address, Large).first, "a resident run with a PAGE_NOACCESS page was collected");
    Require(!tryCollect(address + Page, Page).first, "a PAGE_NOACCESS page of a resident run was collected");
    Require(tryCollect(address, Page).first, "an accessible prefix of a partially no-access resident run failed to collect");
    Require(tryCollect(address + 2 * Page, Large - 2 * Page).first, "an accessible suffix of a partially no-access resident run failed to collect");

    mappings.SetProtection(address + 3 * Page, Page, PAGE_NOACCESS);
    Require(VirtualProtect(first + 3 * Page, Page, PAGE_NOACCESS, &previous), "cannot protect second resident page no-access");
    mappings.SetProtection(address + Page, Page, PAGE_READWRITE);
    Require(VirtualProtect(first + Page, Page, PAGE_READWRITE, &previous), "cannot restore first resident page");
    Require(mappings.ResidentRunHasNoAccess(address), "restoring one of two PAGE_NOACCESS pages cleared hasNoAccess prematurely");
    Require(tryCollect(address + Page, Page).first, "a restored page of a partially no-access resident run failed to collect");
    Require(!tryCollect(address, Large).first, "a resident run with a remaining PAGE_NOACCESS page was collected");

    mappings.SetProtection(address + 3 * Page, Page, PAGE_READWRITE);
    Require(VirtualProtect(first + 3 * Page, Page, PAGE_READWRITE, &previous), "cannot restore second resident page");
    Require(!mappings.ResidentRunHasNoAccess(address), "restoring the last PAGE_NOACCESS page via SetProtection did not clear hasNoAccess");
    Require(tryCollect(address, Large).first, "a resident run restored via partial SetProtection failed to collect");

    mappings.Commit(first + 2 * Page, Page, PAGE_NOACCESS, Page, true);
    Require(mappings.ResidentRunHasNoAccess(address), "Commit PAGE_NOACCESS on a resident page did not set hasNoAccess");
    Require(!tryCollect(address, Large).first, "a resident run with a Commit PAGE_NOACCESS page was collected");
    mappings.Commit(first + 2 * Page, Page, PAGE_READWRITE, Page, true);
    Require(!mappings.ResidentRunHasNoAccess(address), "Commit PAGE_READWRITE restoring the last no-access page did not clear hasNoAccess");
    Require(tryCollect(address, Large).first, "a resident run restored via partial Commit failed to collect");

    mappings.Commit(first, Large, PAGE_NOACCESS, Page, true);
    Require(mappings.ResidentRunHasNoAccess(address), "Commit PAGE_NOACCESS over a full resident run did not set hasNoAccess");
    Require(!tryCollect(address, Large).first, "a resident run committed PAGE_NOACCESS was collected");
    mappings.Commit(first, Large, PAGE_READWRITE, Page, true);
    Require(!mappings.ResidentRunHasNoAccess(address), "Commit PAGE_READWRITE over a full resident run did not clear hasNoAccess");
    Require(tryCollect(address, Large).first, "a resident run restored via full Commit failed to collect");
    static_cast<volatile unsigned char*>(first)[2 * Page + Small] = 0x42;
    const auto [ok, written] = tryCollect(address, Large, Collection::Armed);
    Require(ok && written == std::set<std::size_t>{(2 * Page + Small) / Small}, "a restored resident run lost subsequent writes");

    mappings.Reset(first, Large);
    mappings.ForgetSection(section);
    VirtualFree(first, 0, MEM_RELEASE);
    CloseHandle(section);
}

void CheckKnownZeroMarks() {
    constexpr std::size_t Large = 0x40000;
    auto& mappings = Mappings::Get();
    auto* memory = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    auto* unwatched = static_cast<unsigned char*>(mappings.Reserve(nullptr, Bytes));
    HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE | SEC_RESERVE, 0, Large, nullptr);
    auto* resident = static_cast<unsigned char*>(mappings.Reserve(nullptr, Large));
    Require(memory && unwatched && section && resident, "cannot allocate known zero marks test memory");
    const auto before = mappings.KnownZeroMarks();
    mappings.Commit(memory, Bytes, PAGE_READWRITE, Bytes, true);
    const auto committed = mappings.KnownZeroMarks();
    Require(committed > before, "a watched commit did not advance the known zero marks");
    mappings.ForgetKnownZero(reinterpret_cast<std::uintptr_t>(memory), Bytes);
    Require(KnownZeroPages(memory, Bytes).empty(), "a forgotten range stayed known zero");
    mappings.Commit(unwatched, Bytes, PAGE_READWRITE, Bytes, false);
    Require(mappings.KnownZeroMarks() == committed, "forgetting or an unwatched commit advanced the known zero marks");
    mappings.ForgetSection(section);
    mappings.Map(resident, Large, section, 0, PAGE_READWRITE, true, true);
    Require(mappings.KnownZeroMarks() > committed, "a fresh resident run did not advance the known zero marks");
    mappings.Reset(resident, Large);
    mappings.ForgetSection(section);
    mappings.Reset(unwatched, Bytes);
    mappings.Reset(memory, Bytes);
    VirtualFree(resident, 0, MEM_RELEASE);
    VirtualFree(unwatched, 0, MEM_RELEASE);
    VirtualFree(memory, 0, MEM_RELEASE);
    CloseHandle(section);
}

int main(int argc, char** argv) {
    auto* handler = AddVectoredExceptionHandler(1, HandleWrite);
    try {
        Require(handler != nullptr, "cannot install test handler");
        if (argc > 1 && std::string(argv[1]) == "--verify-direct") {
            CheckVerifiedPrivateCollect();
            std::cout << "Windows verified private collect tests passed\n";
            RemoveVectoredExceptionHandler(handler);
            return 0;
        }
        CheckZeroViewCollect();
        CheckArmed();
        CheckFresh();
        CheckAliasesAndCapacity();
        CheckPinsAndHostWrites();
        CheckFailureAndHoles();
        CheckPrivate();
        CheckHostStoresKeepCollectedPages();
        CheckHostStoreBesideComparedView();
        CheckConcurrentWrites();
        CheckSplitRunReportsRacingStores();
        CheckForgottenSectionKeepsNoPages();
        CheckSharedMapQueriesPerMapping();
        CheckSharedRunIsOneView();
        CheckReleasedPrivateAllocation();
        CheckPinnedResidentPageShared();
        CheckForgottenSectionWithResidentRun();
        CheckLargeResidentRunCollects();
        CheckReplacedResidentRunKeepsTheNewRun(false);
        CheckReplacedResidentRunKeepsTheNewRun(true);
        CheckComparedWhenShared();
        CheckResidentOnlyComparedWhenShared();
        CheckComparedWhenSharedRemapped();
        CheckComparedPagesReportedOnce();
        CheckZeroMapCarvesPlaceholders(false);
        CheckZeroMapCarvesPlaceholders(true);
        CheckLargeZeroViewsSplit();
        CheckLargeZeroViewSplitKeepsProtection();
        CheckLargeZeroViewSharedMap();
        CheckLargeZeroViewSplitKeepsRacingReads();
        CheckPrivateCommitCarvesPlaceholders();
        CheckPrivateCommitEdgeLayouts();
        CheckPrivateCommitTails();
        CheckCommitResetsEveryPageOfARunView();
        CheckKnownZeroPrivate();
        CheckKnownZeroReadsBesideZeroPages();
        CheckKnownZeroReadsFarFromZeroPagesSkipTheLock();
        CheckKnownZeroResident();
        CheckKnownZeroShared();
        CheckKnownZeroFirstReads();
        CheckArmedPrivateBlocks();
        CheckPrivateWriteNotices();
        CheckHeldArming();
        CheckArmingForgetsWrittenZeroPages();
        CheckPrivateWriteNoticesNeedTheGate();
        CheckSharedWriteNotices();
        CheckResidentWriteNotices();
        CheckStoreWhileArming();
        CheckSmallBufferOverArmedFaults();
        CheckArmedResidentRun();
        CheckKnownZeroReadsSkipFirstReadReports();
        CheckKnownZeroMarks();
        CheckResidentRunNoAccessTransitions();
        CheckHostStoreSpanBoundaries();
        CheckFailedCollectReportsResetPages();
        CheckRefusedCollectPassesReleasedAllocations();
        CheckRefusedCollectPassesUnwatchedResidentRuns();
        std::cout << "Windows deferred write-watch tests passed\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    RemoveVectoredExceptionHandler(handler);
}
