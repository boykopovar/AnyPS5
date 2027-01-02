#include "prx/libc/include/WindowsMappings.hpp"
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <source_location>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

static void Require(bool value, std::source_location location = std::source_location::current()) {
    if (!value) throw std::runtime_error("Windows mappings lock regression at " + std::to_string(location.line()));
}

static std::set<std::uintptr_t> Collected(GuestArena::WindowsMappings& mappings, std::uintptr_t address, std::size_t bytes) {
    std::vector<void*> pages(bytes / 4096 + 1);
    std::size_t count = pages.size();
    Require(mappings.Collect(address, bytes, pages.data(), &count, true));
    Require(count < pages.size());
    std::set<std::uintptr_t> result;
    for (std::size_t index = 0; index < count; ++index) result.insert(reinterpret_cast<std::uintptr_t>(pages[index]));
    return result;
}

static void CheckConcurrentCollect() {
    constexpr std::size_t bytes = 2 * 1024 * 1024;
    constexpr std::size_t workers = 8;
    constexpr std::size_t share = bytes / workers;
    constexpr std::size_t rounds = 400;
    auto& mappings = GuestArena::WindowsMappings::Get();
    auto* reserved = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * bytes));
    Require(reserved != nullptr);
    const auto start = (reinterpret_cast<std::uintptr_t>(reserved) + bytes - 1) & ~static_cast<std::uintptr_t>(bytes - 1);
    auto* base = reinterpret_cast<unsigned char*>(start);
    const auto section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, bytes, nullptr);
    Require(section != nullptr);
    mappings.Map(base, bytes, section, 0, PAGE_READWRITE, true, true);
    for (std::size_t at = 0; at < bytes; at += 4096) base[at] = 1;
    Collected(mappings, start, bytes);
    Require(Collected(mappings, start, bytes).empty());

    std::atomic<std::size_t> failures{0};
    std::vector<std::thread> threads;
    for (std::size_t worker = 0; worker < workers; ++worker) {
        threads.emplace_back([&, worker] {
            const auto first = start + worker * share;
            std::uint32_t state = 0x9e3779b9u * static_cast<std::uint32_t>(worker + 1);
            for (std::size_t round = 0; round < rounds; ++round) {
                std::set<std::uintptr_t> expected;
                for (std::size_t store = 0; store < 6; ++store) {
                    state = state * 1664525u + 1013904223u;
                    const auto page = first + (state >> 8) % (share / 4096) * 4096;
                    reinterpret_cast<unsigned char*>(page)[state & 4095] = static_cast<unsigned char>(round);
                    expected.insert(page);
                }
                state = state * 1664525u + 1013904223u;
                const auto hosted = first + (state >> 8) % (share / 4096) * 4096;
                if (!mappings.BeginHostWrite(hosted, 64)) ++failures;
                reinterpret_cast<unsigned char*>(hosted)[0] = static_cast<unsigned char>(round);
                mappings.EndHostWrite(hosted, 64);
                expected.insert(hosted);
                mappings.ForgetKnownZero(first, share);
                if (Collected(mappings, first, share) != expected) ++failures;
            }
        });
    }
    for (auto& thread : threads) thread.join();
    Require(failures.load() == 0);
    Require(Collected(mappings, start, bytes).empty());
    mappings.Reset(base, bytes);
    Require(VirtualFree(reserved, 2 * bytes, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS));
    Require(VirtualFree(reserved, 0, MEM_RELEASE));
    mappings.ForgetSection(section);
    CloseHandle(section);
}

struct SharedView {
    GuestArena::WindowsMappings& mappings;
    std::size_t bytes;
    unsigned char* reserved = nullptr;
    std::uintptr_t start = 0;

    SharedView(GuestArena::WindowsMappings& mappings, HANDLE section, std::size_t bytes, bool resident) : mappings(mappings), bytes(bytes) {
        reserved = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * bytes));
        Require(reserved != nullptr);
        start = (reinterpret_cast<std::uintptr_t>(reserved) + bytes - 1) & ~static_cast<std::uintptr_t>(bytes - 1);
        mappings.Map(reinterpret_cast<void*>(start), bytes, section, 0, PAGE_READWRITE, true, resident);
    }

    ~SharedView() {
        mappings.Reset(reinterpret_cast<void*>(start), bytes);
        VirtualFree(reserved, 2 * bytes, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS);
        VirtualFree(reserved, 0, MEM_RELEASE);
    }

    SharedView(const SharedView&) = delete;
    SharedView& operator=(const SharedView&) = delete;
};

static void Within(const char* what, void (*check)()) {
    std::atomic<bool> done{false};
    std::thread worker([&] {
        check();
        done.store(true, std::memory_order_release);
    });
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!done.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    if (!done.load(std::memory_order_acquire)) {
        std::fprintf(stderr, "Windows mappings lock regression: %s did not finish within 10 s\n", what);
        std::_Exit(1);
    }
    worker.join();
}

static bool StoreWaits(GuestArena::WindowsMappings& mappings, std::uintptr_t storeAt, std::uintptr_t importAt, std::size_t importBytes) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!mappings.HostStoresOverlap(storeAt, 64)) {
        if (std::chrono::steady_clock::now() > until) return false;
        std::this_thread::yield();
    }
    if (!mappings.BeginPointerImport(importAt, importBytes)) return true;
    mappings.EndPointerImport(importAt, importBytes);
    return false;
}

static void ExpectOpenImportHoldsStore(GuestArena::WindowsMappings& mappings, std::uintptr_t importAt, std::size_t importBytes, std::uintptr_t storeAt) {
    std::atomic<bool> stored{false};
    std::atomic<bool> ended{false};
    std::atomic<bool> early{false};
    std::thread writer([&] {
        const auto opened = mappings.BeginHostWrite(storeAt, 64);
        if (!ended.load(std::memory_order_acquire)) early.store(true, std::memory_order_release);
        stored.store(opened, std::memory_order_release);
        if (opened) mappings.EndHostWrite(storeAt, 64);
    });
    const auto waiting = StoreWaits(mappings, storeAt, importAt, importBytes);
    const auto before = stored.load(std::memory_order_acquire);
    ended.store(true, std::memory_order_release);
    mappings.EndPointerImport(importAt, importBytes);
    writer.join();
    Require(waiting);
    Require(!before);
    Require(stored.load(std::memory_order_acquire));
    Require(!early.load(std::memory_order_acquire));
}

static void ExpectStoreWaits(GuestArena::WindowsMappings& mappings, std::uintptr_t importAt, std::size_t importBytes, std::uintptr_t storeAt) {
    Require(mappings.BeginPointerImport(importAt, importBytes));
    ExpectOpenImportHoldsStore(mappings, importAt, importBytes, storeAt);
}

static void CheckPointerImportsAgainstStores() {
    constexpr std::size_t bytes = 1024 * 1024;
    auto& mappings = GuestArena::WindowsMappings::Get();
    const auto section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(section != nullptr);
    {
        SharedView view(mappings, section, bytes, true);
        const auto start = view.start;
        reinterpret_cast<unsigned char*>(start)[0] = 1;

        Require(!mappings.HostStoresOverlap(start, bytes));
        Require(mappings.BeginHostWrite(start + 65536, 4096));
        Require(mappings.HostStoresOverlap(start, bytes));
        Require(!mappings.HostStoresOverlap(start + 131072, 65536));
        Require(!mappings.BeginPointerImport(start, bytes));
        Require(!mappings.BeginPointerImport(start + 65536 + 4095, 1));
        Require(mappings.BeginPointerImport(start + 131072, 65536));
        mappings.EndPointerImport(start + 131072, 65536);
        Require(mappings.BeginPointerImport(start, 65536));
        mappings.EndPointerImport(start, 65536);
        mappings.EndHostWrite(start + 65536, 4096);
        Require(mappings.BeginPointerImport(start, bytes));
        mappings.EndPointerImport(start, bytes);

        ExpectStoreWaits(mappings, start, bytes, start + 8192);

        Require(mappings.BeginPointerImport(start, 65536));
        std::atomic<bool> apart{false};
        std::thread writer([&] {
            Require(mappings.BeginHostWrite(start + 65536, 64));
            apart.store(true, std::memory_order_release);
            mappings.EndHostWrite(start + 65536, 64);
        });
        writer.join();
        Require(apart.load(std::memory_order_acquire));
        Require(mappings.BeginPointerImport(start + 65536, 65536));
        mappings.EndPointerImport(start + 65536, 65536);
        mappings.EndPointerImport(start, 65536);

        static std::uintptr_t own = 0;
        own = start;
        Within("a host store over the storing thread's own host-pointer import", [] {
            auto& mappings = GuestArena::WindowsMappings::Get();
            Require(mappings.BeginPointerImport(own, 65536));
            Require(mappings.BeginHostWrite(own + 4096, 64));
            mappings.EndHostWrite(own + 4096, 64);
            mappings.EndPointerImport(own, 65536);
            Require(mappings.BeginHostWrite(own, 64));
            Require(!mappings.BeginPointerImport(own, 65536));
            mappings.EndHostWrite(own, 64);
        });

        Require(mappings.BeginPointerImport(start, 65536));
        Require(mappings.BeginPointerImport(start, 65536));
        std::atomic<bool> nested{false};
        std::atomic<int> endedImports{0};
        std::atomic<bool> early{false};
        std::thread late([&] {
            const auto opened = mappings.BeginHostWrite(start + 4096, 64);
            if (endedImports.load(std::memory_order_acquire) < 2) early.store(true, std::memory_order_release);
            nested.store(opened, std::memory_order_release);
            if (opened) mappings.EndHostWrite(start + 4096, 64);
        });
        const auto waitingBoth = StoreWaits(mappings, start + 4096, start, 65536);
        endedImports.store(1, std::memory_order_release);
        mappings.EndPointerImport(start, 65536);
        const auto waitingOne = StoreWaits(mappings, start + 4096, start, 65536);
        const auto passedOne = nested.load(std::memory_order_acquire);
        endedImports.store(2, std::memory_order_release);
        mappings.EndPointerImport(start, 65536);
        late.join();
        Require(waitingBoth && waitingOne);
        Require(!passedOne);
        Require(nested.load(std::memory_order_acquire));
        Require(!early.load(std::memory_order_acquire));
    }
    {
        SharedView first(mappings, section, bytes, false);
        SharedView second(mappings, section, bytes, false);
        reinterpret_cast<unsigned char*>(first.start)[0] = 2;
        Require(reinterpret_cast<unsigned char*>(second.start)[0] == 2);
        Require(mappings.BeginHostWrite(second.start + 32768, 64));
        Require(mappings.HostStoresOverlap(first.start, 65536));
        Require(!mappings.BeginPointerImport(first.start, 65536));
        Require(mappings.BeginPointerImport(first.start + 65536, 65536));
        mappings.EndPointerImport(first.start + 65536, 65536);
        mappings.EndHostWrite(second.start + 32768, 64);
        ExpectStoreWaits(mappings, first.start, 65536, second.start + 32768);
    }
    {
        SharedView first(mappings, section, bytes, false);
        Require(mappings.BeginPointerImport(first.start, 65536));
        SharedView later(mappings, section, bytes, false);
        reinterpret_cast<unsigned char*>(later.start)[0] = 3;
        Require(reinterpret_cast<unsigned char*>(first.start)[0] == 3);
        ExpectOpenImportHoldsStore(mappings, first.start, 65536, later.start + 32768);
    }
    mappings.ForgetSection(section);
    CloseHandle(section);

    auto* plain = static_cast<unsigned char*>(VirtualAlloc(nullptr, bytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(plain != nullptr);
    const auto address = reinterpret_cast<std::uintptr_t>(plain);
    Require(mappings.BeginHostWrite(address + 4096, 4096));
    Require(!mappings.BeginPointerImport(address, bytes));
    mappings.EndHostWrite(address + 4096, 4096);
    ExpectStoreWaits(mappings, address, bytes, address + bytes - 64);
    Require(VirtualFree(plain, 0, MEM_RELEASE));
}

static void CheckStoreBeforeChainedImports() {
    constexpr std::size_t bytes = 1024 * 1024;
    auto& mappings = GuestArena::WindowsMappings::Get();
    const auto section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(section != nullptr);
    {
        SharedView view(mappings, section, bytes, true);
        const auto start = view.start;
        std::atomic<bool> importing{true};
        std::atomic<std::size_t> made{0};
        std::thread importer([&] {
            const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (importing.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < until) {
                if (!mappings.BeginPointerImport(start, bytes)) {
                    std::this_thread::yield();
                    continue;
                }
                Sleep(2);
                mappings.EndPointerImport(start, bytes);
                made.fetch_add(1, std::memory_order_release);
            }
        });
        const auto startup = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (made.load(std::memory_order_acquire) < 2 && std::chrono::steady_clock::now() < startup) Sleep(1);
        if (made.load(std::memory_order_acquire) < 2) {
            importing.store(false, std::memory_order_release);
            importer.join();
            Require(false);
        }
        Require(mappings.BeginPointerImport(start, bytes));
        std::atomic<bool> opened{false};
        std::atomic<bool> stored{false};
        std::atomic<bool> release{false};
        std::chrono::steady_clock::time_point storedAt{};
        std::thread writer([&] {
            const auto open = mappings.BeginHostWrite(start + 8192, 64);
            storedAt = std::chrono::steady_clock::now();
            opened.store(open, std::memory_order_release);
            stored.store(true, std::memory_order_release);
            while (!release.load(std::memory_order_acquire)) Sleep(1);
            if (open) mappings.EndHostWrite(start + 8192, 64);
        });
        const auto waiting = StoreWaits(mappings, start + 8192, start, bytes);
        const auto before = stored.load(std::memory_order_acquire);
        const auto released = std::chrono::steady_clock::now();
        mappings.EndPointerImport(start, bytes);
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!stored.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < until) Sleep(1);
        if (!stored.load(std::memory_order_acquire)) {
            std::fputs("Windows mappings lock regression: a store waiting behind chained imports did not open within 5 s\n", stderr);
            std::_Exit(1);
        }
        const auto refused = !mappings.BeginPointerImport(start, bytes);
        if (!refused) mappings.EndPointerImport(start, bytes);
        release.store(true, std::memory_order_release);
        writer.join();
        importing.store(false, std::memory_order_release);
        importer.join();
        Require(waiting);
        Require(!before);
        Require(opened.load(std::memory_order_acquire) && refused);
        Require(storedAt - released < std::chrono::seconds(1));
    }
    mappings.ForgetSection(section);
    CloseHandle(section);
}

static LONG CALLBACK ResumeGuestWrite(EXCEPTION_POINTERS* info) {
    const auto* record = info->ExceptionRecord;
    if (record->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || record->NumberParameters < 2 || record->ExceptionInformation[0] != 1) return EXCEPTION_CONTINUE_SEARCH;
    return GuestArena::WindowsMappings::Get().HandleWrite(record->ExceptionInformation[1]) ? EXCEPTION_CONTINUE_EXECUTION : EXCEPTION_CONTINUE_SEARCH;
}

static DWORD ProtectionAt(std::uintptr_t address) {
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(reinterpret_cast<const void*>(address), &memory, sizeof(memory)) == sizeof(memory));
    return memory.Protect;
}

static void ExpectGuestStoreSurvives(GuestArena::WindowsMappings& mappings, volatile unsigned char* alias, std::uintptr_t importAt, std::size_t importBytes, std::size_t offset, std::uintptr_t storeAt, unsigned imports = 1) {
    const unsigned char before = alias[offset];
    const auto after = static_cast<unsigned char>(before + 1);
    std::atomic<bool> starting{false};
    std::atomic<bool> stored{false};
    std::thread guest([&] {
        starting.store(true, std::memory_order_release);
        *reinterpret_cast<volatile unsigned char*>(storeAt) = after;
        stored.store(true, std::memory_order_release);
    });
    while (!starting.load(std::memory_order_acquire)) std::this_thread::yield();
    const auto waiting = StoreWaits(mappings, storeAt, importAt, importBytes);
    const auto early = stored.load(std::memory_order_acquire);
    alias[offset] = before;
    for (unsigned open = imports; open > 1; --open) {
        mappings.EndPointerImport(importAt, importBytes);
        const auto still = StoreWaits(mappings, storeAt, importAt, importBytes);
        if (!still || stored.load(std::memory_order_acquire)) std::_Exit(1);
        alias[offset] = before;
    }
    mappings.EndPointerImport(importAt, importBytes);
    guest.join();
    Require(waiting);
    Require(!early);
    Require(alias[offset] == after);
}

static void CheckFencedImportsAgainstGuestStores() {
    constexpr std::size_t bytes = 1024 * 1024;
    constexpr std::size_t importBytes = 65536;
    auto& mappings = GuestArena::WindowsMappings::Get();
    auto* handler = AddVectoredExceptionHandler(1, ResumeGuestWrite);
    Require(handler != nullptr);
    const auto section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(section != nullptr);
    {
        SharedView view(mappings, section, bytes, true);
        const auto start = view.start;
        for (std::size_t at = 0; at < bytes; at += 4096) reinterpret_cast<unsigned char*>(start)[at] = 7;
        auto* alias = static_cast<volatile unsigned char*>(mappings.MapAlias(start, bytes));
        Require(alias != nullptr);
        Require(alias[4096] == 7);

        Require(mappings.BeginPointerImport(start, importBytes, true));
        Require(ProtectionAt(start) == PAGE_READONLY);
        Require(ProtectionAt(start + importBytes) == PAGE_READWRITE);
        ExpectGuestStoreSurvives(mappings, alias, start, importBytes, 4096, start + 4096);
        Require(ProtectionAt(start) == PAGE_READWRITE);
        Require(ProtectionAt(start + importBytes - 4096) == PAGE_READWRITE);

        Require(mappings.BeginPointerImport(start, importBytes, true));
        Require(mappings.BeginPointerImport(start, importBytes, true));
        ExpectGuestStoreSurvives(mappings, alias, start, importBytes, 0, start, 2);
        Require(ProtectionAt(start) == PAGE_READWRITE);

        SharedView second(mappings, section, bytes, false);
        Require(mappings.BeginPointerImport(start, importBytes, true));
        Require(ProtectionAt(second.start + 8192) == PAGE_READONLY);
        ExpectGuestStoreSurvives(mappings, alias, start, importBytes, 8192, second.start + 8192);
        Require(ProtectionAt(second.start + 8192) == PAGE_READWRITE);

        Require(mappings.BeginPointerImport(start, importBytes, true));
        {
            SharedView later(mappings, section, bytes, false);
            Require(ProtectionAt(later.start) == PAGE_READONLY);
            Require(ProtectionAt(later.start + importBytes) == PAGE_READWRITE);
            ExpectGuestStoreSurvives(mappings, alias, start, importBytes, 12288, later.start + 12288);
            Require(ProtectionAt(later.start) == PAGE_READWRITE);
        }

        Collected(mappings, start, bytes);
        Require(Collected(mappings, start, bytes).empty());
        Require(ProtectionAt(start) == PAGE_READONLY);
        Require(mappings.BeginPointerImport(start, importBytes, true));
        mappings.EndPointerImport(start, importBytes);
        Require(ProtectionAt(start) == PAGE_READONLY);
        Require(Collected(mappings, start, bytes).empty());
        Require(mappings.BeginPointerImport(start, importBytes, true));
        ExpectGuestStoreSurvives(mappings, alias, start, importBytes, 0, start);
        Require(Collected(mappings, start, bytes) == std::set<std::uintptr_t>{start});

        Require(mappings.BeginPointerImport(start, importBytes, true));
        std::atomic<bool> protectedWhileOpen{false};
        std::atomic<bool> ended{false};
        std::thread protector([&] {
            mappings.SetProtection(start, importBytes, PAGE_READWRITE);
            if (!ended.load(std::memory_order_acquire)) protectedWhileOpen.store(true, std::memory_order_release);
        });
        const auto waiting = StoreWaits(mappings, start, start, importBytes);
        ended.store(true, std::memory_order_release);
        mappings.EndPointerImport(start, importBytes);
        protector.join();
        Require(waiting);
        Require(!protectedWhileOpen.load(std::memory_order_acquire));
        mappings.UnmapAlias(const_cast<unsigned char*>(alias));
    }
    mappings.ForgetSection(section);
    CloseHandle(section);
    RemoveVectoredExceptionHandler(handler);
}

static void CheckFencedImportsLeavePinnedPagesWritable() {
    constexpr std::size_t bytes = 1024 * 1024;
    constexpr std::size_t importBytes = 4 * 65536;
    constexpr std::size_t pinnedAt = 65536;
    constexpr std::size_t pinnedBytes = 65536;
    auto& mappings = GuestArena::WindowsMappings::Get();
    const auto section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(section != nullptr);
    {
        SharedView view(mappings, section, bytes, true);
        const auto start = view.start;
        Require(mappings.Aliasable(start, bytes));
        mappings.Pin(start + pinnedAt, pinnedBytes);
        Require(!mappings.Aliasable(start, bytes));
        mappings.Unpin(start + pinnedAt, pinnedBytes);
        Require(mappings.Aliasable(start, bytes));

        auto* alias = mappings.MapAlias(start, bytes);
        Require(alias != nullptr);
        Require(mappings.Aliasable(start, bytes));
        mappings.Pin(start + pinnedAt, pinnedBytes);
        Require(!mappings.Aliasable(start, importBytes));
        Require(mappings.Aliasable(start + pinnedAt + pinnedBytes, importBytes));

        Require(mappings.BeginPointerImport(start, importBytes, true));
        Require(ProtectionAt(start) == PAGE_READONLY);
        for (std::size_t at = pinnedAt; at < pinnedAt + pinnedBytes; at += 4096) Require(ProtectionAt(start + at) == PAGE_READWRITE);
        Require(ProtectionAt(start + pinnedAt + pinnedBytes) == PAGE_READONLY);
        {
            SharedView later(mappings, section, bytes, false);
            Require(ProtectionAt(later.start) == PAGE_READONLY);
            Require(ProtectionAt(later.start + pinnedAt) == PAGE_READWRITE);
        }
        mappings.Unpin(start + pinnedAt, pinnedBytes);
        mappings.EndPointerImport(start, importBytes);
        for (std::size_t at = 0; at < importBytes; at += 4096) Require(ProtectionAt(start + at) == PAGE_READWRITE);

        Require(mappings.BeginPointerImport(start, importBytes, true));
        Require(ProtectionAt(start + pinnedAt) == PAGE_READONLY);
        mappings.EndPointerImport(start, importBytes);
        Require(ProtectionAt(start + pinnedAt) == PAGE_READWRITE);
        mappings.UnmapAlias(alias);
    }
    mappings.ForgetSection(section);
    CloseHandle(section);
}

static void CheckKeptTrackingOverMixedImport() {
    constexpr std::size_t bytes = 1024 * 1024;
    constexpr std::size_t half = bytes / 2;
    auto& mappings = GuestArena::WindowsMappings::Get();
    auto* handler = AddVectoredExceptionHandler(1, ResumeGuestWrite);
    Require(handler != nullptr);
    const auto section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, bytes, nullptr);
    Require(section != nullptr);
    {
        auto* reserved = static_cast<unsigned char*>(mappings.Reserve(nullptr, 2 * bytes));
        Require(reserved != nullptr);
        const auto start = (reinterpret_cast<std::uintptr_t>(reserved) + bytes - 1) & ~static_cast<std::uintptr_t>(bytes - 1);
        mappings.Map(reinterpret_cast<void*>(start), half, section, 0, PAGE_READWRITE, true, true);
        mappings.Map(reinterpret_cast<void*>(start + half), half, section, half, PAGE_READWRITE, true, true);
        auto* first = mappings.MapAlias(start, half);
        Require(first != nullptr);
        mappings.KeepTracking(start, half);
        mappings.CompareWhenShared(start + half, half, true);
        Require(!mappings.Aliasable(start + half, half));
        Require(mappings.Aliasable(start, bytes));
        auto* alias = mappings.MapAlias(start, bytes);
        Require(alias != nullptr);
        mappings.KeepTracking(start, bytes);
        Collected(mappings, start, bytes);
        Require(Collected(mappings, start, bytes).empty());
        *reinterpret_cast<volatile unsigned char*>(start + half) = 1;
        Require(Collected(mappings, start, bytes) == std::set<std::uintptr_t>{start + half});
        mappings.UnmapAlias(alias);
        mappings.UnmapAlias(first);
        mappings.Reset(reinterpret_cast<void*>(start), bytes);
        VirtualFree(reserved, 2 * bytes, MEM_RELEASE | MEM_COALESCE_PLACEHOLDERS);
        VirtualFree(reserved, 0, MEM_RELEASE);
    }
    mappings.ForgetSection(section);
    CloseHandle(section);
    RemoveVectoredExceptionHandler(handler);
}

int main() {
    try {
        CheckConcurrentCollect();
        CheckPointerImportsAgainstStores();
        CheckStoreBeforeChainedImports();
        CheckFencedImportsAgainstGuestStores();
        CheckFencedImportsLeavePinnedPagesWritable();
        CheckKeptTrackingOverMixedImport();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    std::puts("Windows mappings lock tests passed");
    return 0;
}
