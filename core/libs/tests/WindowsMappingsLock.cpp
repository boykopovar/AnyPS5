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

static void ExpectStoreWaits(GuestArena::WindowsMappings& mappings, std::uintptr_t importAt, std::size_t importBytes, std::uintptr_t storeAt) {
    Require(mappings.BeginPointerImport(importAt, importBytes));
    std::atomic<bool> stored{false};
    std::atomic<bool> ended{false};
    std::atomic<bool> early{false};
    std::thread writer([&] {
        Require(mappings.BeginHostWrite(storeAt, 64));
        if (!ended.load(std::memory_order_acquire)) early.store(true, std::memory_order_release);
        stored.store(true, std::memory_order_release);
        mappings.EndHostWrite(storeAt, 64);
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    Require(!stored.load(std::memory_order_acquire));
    ended.store(true, std::memory_order_release);
    mappings.EndPointerImport(importAt, importBytes);
    writer.join();
    Require(stored.load(std::memory_order_acquire));
    Require(!early.load(std::memory_order_acquire));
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
        std::thread late([&] {
            Require(mappings.BeginHostWrite(start + 4096, 64));
            nested.store(true, std::memory_order_release);
            mappings.EndHostWrite(start + 4096, 64);
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        Require(!nested.load(std::memory_order_acquire));
        mappings.EndPointerImport(start, 65536);
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        Require(!nested.load(std::memory_order_acquire));
        mappings.EndPointerImport(start, 65536);
        late.join();
        Require(nested.load(std::memory_order_acquire));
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
        while (made.load(std::memory_order_acquire) < 2) Sleep(1);
        const auto began = std::chrono::steady_clock::now();
        const auto opened = mappings.BeginHostWrite(start + 8192, 64);
        const auto waited = std::chrono::steady_clock::now() - began;
        const auto refused = !mappings.BeginPointerImport(start, bytes);
        if (opened) mappings.EndHostWrite(start + 8192, 64);
        importing.store(false, std::memory_order_release);
        importer.join();
        Require(opened && refused);
        Require(waited < std::chrono::seconds(1));
    }
    mappings.ForgetSection(section);
    CloseHandle(section);
}

int main() {
    try {
        CheckConcurrentCollect();
        CheckPointerImportsAgainstStores();
        CheckStoreBeforeChainedImports();
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    std::puts("Windows mappings lock tests passed");
    return 0;
}
