#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>
#include <windows.h>

namespace {

constexpr std::size_t Page = 4096;
constexpr std::size_t Block = 65536;
constexpr auto Bound = std::chrono::seconds(5);

void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "guest copy-out host stack check failed at line %d\n", line);
    std::fflush(stderr);
    std::_Exit(1);
}
#define Require(value) Check((value), __LINE__)

bool Reached(const std::atomic<bool>& flag, std::chrono::steady_clock::duration bound = Bound) {
    const auto until = std::chrono::steady_clock::now() + bound;
    while (!flag.load(std::memory_order_acquire)) {
        if (std::chrono::steady_clock::now() > until) return false;
        std::this_thread::yield();
    }
    return true;
}

std::uintptr_t Address(const void* pointer) {
    return reinterpret_cast<std::uintptr_t>(pointer);
}

NT_TIB* Tib() {
    return reinterpret_cast<NT_TIB*>(NtCurrentTeb());
}

struct StackBoundsOver {
    void* base = Tib()->StackBase;
    void* limit = Tib()->StackLimit;

    StackBoundsOver(unsigned char* low, std::size_t bytes) {
        Tib()->StackLimit = low;
        Tib()->StackBase = low + bytes;
    }
    ~StackBoundsOver() {
        Tib()->StackLimit = limit;
        Tib()->StackBase = base;
    }
    StackBoundsOver(const StackBoundsOver&) = delete;
    StackBoundsOver& operator=(const StackBoundsOver&) = delete;
};

bool CopyOutAsStack(unsigned char* low, std::size_t bytes, void* destination, const void* source, std::size_t length) {
    Require(GuestArena::GuestArenaContains_nid_postfix(low, bytes) && Address(__builtin_frame_address(0)) > Address(low) + bytes);
    const StackBoundsOver bounds(low, bytes);
    return GuestCopyOut_nid_no_patch(destination, source, length);
}

unsigned char* Allocate(std::size_t bytes) {
    auto* memory = static_cast<unsigned char*>(GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block));
    Require(memory != nullptr);
    return memory;
}

unsigned char* Private(std::size_t bytes) {
    auto* memory = Allocate(bytes);
    GuestArena::GuestArenaCommit_nid_postfix(memory, bytes, PAGE_READWRITE, Block);
    return memory;
}

std::vector<void*> Collected(unsigned char* memory, std::size_t bytes) {
    std::vector<void*> pages(bytes / Page + 1);
    std::size_t count = pages.size();
    Require(GuestArena::GuestArenaCollectWrites_nid_postfix(Address(memory), bytes, pages.data(), &count, true) && count < pages.size());
    pages.resize(count);
    return pages;
}

std::atomic<bool> holdMappings{false};
std::atomic<bool> mappingsHeld{false};
std::atomic<bool> releaseMappings{false};

bool HoldInsideCollect() {
    if (holdMappings.exchange(false, std::memory_order_acq_rel)) {
        mappingsHeld.store(true, std::memory_order_release);
        Reached(releaseMappings, 4 * Bound);
    }
    return false;
}

void CheckHeldMappingsLock() {
    auto* memory = Private(2 * Block);
    memory[0] = 1;
    Collected(memory, Block);
    releaseMappings.store(false);
    mappingsHeld.store(false);
    GuestArena::GuestArenaSetArmGate_nid_no_patch(HoldInsideCollect);
    holdMappings.store(true, std::memory_order_release);
    std::thread holder([&] { Collected(memory, Block); });
    const bool held = Reached(mappingsHeld);
    std::atomic<bool> stackDone{false};
    std::atomic<bool> arenaStarted{false};
    std::atomic<bool> arenaDone{false};
    const std::uint64_t value = 0x1122334455667788ull;
    std::uint64_t seen = 0;
    bool stackCopied = false;
    bool arenaCopied = false;
    std::thread guestStack([&] {
        arenaStarted.store(true, std::memory_order_release);
        arenaCopied = CopyOutAsStack(memory + Block, Block, memory + Block + 512, &value, sizeof(value));
        arenaDone.store(true, std::memory_order_release);
    });
    std::thread hostStack([&] {
        std::uint64_t output = 0;
        stackCopied = GuestCopyOut_nid_no_patch(&output, &value, sizeof(value));
        seen = output;
        stackDone.store(true, std::memory_order_release);
    });
    const bool passed = Reached(stackDone);
    const bool started = Reached(arenaStarted);
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    const bool arenaPassed = arenaDone.load(std::memory_order_acquire);
    releaseMappings.store(true, std::memory_order_release);
    holder.join();
    hostStack.join();
    guestStack.join();
    GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr);
    Require(held && started);
    Require(passed && stackCopied && seen == value);
    Require(!arenaPassed);
    Require(arenaCopied && std::memcmp(memory + Block + 512, &value, sizeof(value)) == 0);
}

void CheckRefusals() {
    const unsigned char source[32] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17};
    errno = 71;
    auto* const limit = static_cast<unsigned char*>(Tib()->StackLimit);
    MEMORY_BASIC_INFORMATION below{};
    Require(VirtualQuery(limit - 1, &below, sizeof(below)) == sizeof(below));
    Require(below.State != MEM_COMMIT || (below.Protect & PAGE_GUARD) != 0);
    unsigned char kept[8];
    std::memcpy(kept, limit, sizeof(kept));
    Require(!GuestCopyOut_nid_no_patch(limit - 8, source, 8));
    Require(!GuestCopyOut_nid_no_patch(limit - 8, source, 16));
    Require(Tib()->StackLimit == limit && std::memcmp(kept, limit, sizeof(kept)) == 0);
    MEMORY_BASIC_INFORMATION after{};
    Require(VirtualQuery(limit - 1, &after, sizeof(after)) == sizeof(after));
    Require(after.State == below.State && after.Protect == below.Protect);
    auto* const base = static_cast<unsigned char*>(Tib()->StackBase);
    MEMORY_BASIC_INFORMATION above{};
    if (VirtualQuery(base, &above, sizeof(above)) == sizeof(above) && above.State != MEM_COMMIT) Require(!GuestCopyOut_nid_no_patch(base - 8, source, 16));
    Require(!GuestCopyOut_nid_no_patch(nullptr, source, 8));
    Require(!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(0x10), source, 8));

    alignas(Page) unsigned char pages[4 * Page];
    std::memset(pages, 0x5a, sizeof(pages));
    auto* const middle = pages + Page;
    DWORD previous = 0;
    Require(VirtualProtect(middle, Page, PAGE_READONLY, &previous) && previous == PAGE_READWRITE);
    const bool readOnly = GuestCopyOut_nid_no_patch(middle + 64, source, sizeof(source));
    const bool acrossReadOnly = GuestCopyOut_nid_no_patch(middle - 16, source, sizeof(source));
    Require(VirtualProtect(middle, Page, PAGE_NOACCESS, &previous));
    const bool noAccess = GuestCopyOut_nid_no_patch(middle + 64, source, sizeof(source));
    Require(VirtualProtect(middle, Page, PAGE_READWRITE, &previous));
    Require(!readOnly && !acrossReadOnly && !noAccess);
    Require(std::all_of(middle, middle + Page, [](unsigned char byte) { return byte == 0x5a; }));
    Require(GuestCopyOut_nid_no_patch(middle - 16, source, sizeof(source)) && std::memcmp(middle - 16, source, sizeof(source)) == 0);
    std::vector<unsigned char> large(3 * Page);
    for (std::size_t index = 0; index < large.size(); ++index) large[index] = static_cast<unsigned char>(index * 31 >> 3);
    for (const std::size_t length : {Page - 1, Page, Page + 1, 2 * Page + 1}) {
        std::memset(pages, 0, sizeof(pages));
        Require(GuestCopyOut_nid_no_patch(pages + 7, large.data(), length));
        Require(pages[6] == 0 && pages[7 + length] == 0 && std::memcmp(pages + 7, large.data(), length) == 0);
    }
    Require(errno == 71);
}

void ExpectReported(unsigned char* memory, std::size_t bytes) {
    const std::uint64_t value = 0xa1b2c3d4e5f60718ull;
    std::memset(memory, 1, bytes);
    Collected(memory, bytes);
    for (std::size_t round = 0; round < 6; ++round) Require(Collected(memory, bytes).empty());
    for (const std::size_t at : {std::size_t{64}, 5 * Page - 4}) {
        Require(CopyOutAsStack(memory, bytes, memory + at, &value, sizeof(value)));
        Require(std::memcmp(memory + at, &value, sizeof(value)) == 0);
        const auto pages = Collected(memory, bytes);
        for (const auto page : {at / Page, (at + sizeof(value) - 1) / Page}) Require(std::find(pages.begin(), pages.end(), memory + page * Page) != pages.end());
        Require(Collected(memory, bytes).empty());
    }
}

void CheckTrackedViews() {
    constexpr std::size_t bytes = 4 * Block;
    const auto section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, 2 * bytes, nullptr);
    Require(section != nullptr);
    auto* shared = Allocate(bytes);
    GuestArena::GuestArenaMap_nid_postfix(shared, bytes, section, 0, PAGE_READWRITE);
    ExpectReported(shared, bytes);
    GuestArena::GuestArenaSetProtection_nid_postfix(Address(shared), Block, PAGE_READONLY);
    const std::uint64_t value = 7;
    Require(!CopyOutAsStack(shared, bytes, shared + 128, &value, sizeof(value)) && shared[128] == 1);
    auto* direct = Allocate(bytes);
    GuestArena::GuestArenaMapDirect_nid_postfix(direct, bytes, section, bytes, PAGE_READWRITE);
    ExpectReported(direct, bytes);
    auto* committed = Private(bytes);
    ExpectReported(committed, bytes);
    auto* armed = Private(bytes);
    GuestArena::GuestArenaSetArmGate_nid_no_patch([] { return true; });
    std::memset(armed, 1, bytes);
    Collected(armed, bytes);
    for (std::size_t round = 0; round < 6; ++round) Collected(armed, bytes);
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(armed, &memory, sizeof(memory)) == sizeof(memory) && memory.Protect == PAGE_READONLY);
    ExpectReported(armed, bytes);
    GuestArena::GuestArenaSetArmGate_nid_no_patch(nullptr);
}

std::atomic<int> hookCalls{0};
std::atomic<bool> hookEntered{false};
std::atomic<bool> hookReleased{false};
thread_local bool hookedThread = false;

void HoldFirstHostWrite(std::uintptr_t, std::size_t) {
    if (!hookedThread || hookCalls.fetch_add(1, std::memory_order_acq_rel) != 0) return;
    hookEntered.store(true, std::memory_order_release);
    Reached(hookReleased);
}

enum class ImportPhase { OpenBefore, OpensDuring, EndsDuring };

void CheckImport(ImportPhase phase) {
    std::atomic<unsigned char*> target{nullptr};
    std::atomic<bool> go{false};
    std::atomic<bool> done{false};
    std::uint64_t seen = 0;
    bool copied = false;
    const std::uint64_t value = 0x0102030405060708ull;
    hookCalls.store(0);
    hookEntered.store(false);
    hookReleased.store(false);
    if (phase != ImportPhase::OpenBefore) GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(HoldFirstHostWrite);
    std::thread writer([&] {
        alignas(Page) unsigned char output[Page] = {};
        hookedThread = true;
        target.store(output, std::memory_order_release);
        if (!Reached(go)) return;
        copied = GuestCopyOut_nid_no_patch(output, &value, sizeof(value));
        done.store(true, std::memory_order_release);
        std::memcpy(&seen, output, sizeof(seen));
    });
    while (target.load(std::memory_order_acquire) == nullptr) std::this_thread::yield();
    auto* const page = target.load(std::memory_order_acquire);
    if (phase == ImportPhase::OpenBefore) {
        Require(GuestArena::GuestArenaBeginPointerImport_nid_no_patch(page, Page, false));
        go.store(true, std::memory_order_release);
    } else {
        go.store(true, std::memory_order_release);
        Require(Reached(hookEntered));
        Require(GuestArena::GuestArenaBeginPointerImport_nid_no_patch(page, Page, false));
        if (phase == ImportPhase::EndsDuring) GuestArena::GuestArenaEndPointerImport_nid_no_patch(page, Page);
        hookReleased.store(true, std::memory_order_release);
    }
    bool early = false;
    if (phase != ImportPhase::EndsDuring) {
        const auto until = std::chrono::steady_clock::now() + Bound;
        while (!GuestArena::GuestArenaHostStoresOverlap_nid_no_patch(page, Page) && !done.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < until) std::this_thread::yield();
        early = done.load(std::memory_order_acquire);
        GuestArena::GuestArenaEndPointerImport_nid_no_patch(page, Page);
    }
    writer.join();
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(!early);
    Require(copied && seen == value);
    if (phase != ImportPhase::OpenBefore) Require(hookCalls.load() == 2);
}

void CheckRefusedFence() {
    const auto section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, Block, nullptr);
    Require(section != nullptr);
    auto* direct = Allocate(Block);
    GuestArena::GuestArenaMapDirect_nid_postfix(direct, Block, section, 0, PAGE_READWRITE);
    bool refused = false;
    try {
        GuestArena::GuestArenaBeginPointerImport_nid_no_patch(direct, Block, true);
    } catch (const std::logic_error&) {
        refused = true;
    }
    Require(refused);
}

void CheckImportsLoseNoStore() {
    constexpr auto duration = std::chrono::milliseconds(1500);
    struct Writer {
        std::atomic<unsigned char*> page{nullptr};
        std::uint64_t rounds = 0;
        std::uint64_t lost = 0;
        std::uint64_t failed = 0;
    };
    std::atomic<bool> stop{false};
    Writer writers[2];
    std::vector<std::thread> threads;
    for (auto& writer : writers) {
        threads.emplace_back([&] {
            alignas(Page) unsigned char output[Page] = {};
            writer.page.store(output, std::memory_order_release);
            for (std::uint64_t value = 1; !stop.load(std::memory_order_acquire); ++value) {
                if (!GuestCopyOut_nid_no_patch(output, &value, sizeof(value))) ++writer.failed;
                for (int spin = 0; spin < 8; ++spin) YieldProcessor();
                std::uint64_t seen = 0;
                for (std::size_t index = 0; index < sizeof(seen); ++index) seen |= static_cast<std::uint64_t>(std::atomic_ref<unsigned char>(output[index]).load(std::memory_order_acquire)) << (8 * index);
                if (seen != value) ++writer.lost;
                ++writer.rounds;
            }
            while (writer.page.load(std::memory_order_acquire) != nullptr) std::this_thread::yield();
        });
    }
    for (auto& writer : writers) while (writer.page.load(std::memory_order_acquire) == nullptr) std::this_thread::yield();
    std::uint64_t imports = 0;
    const auto until = std::chrono::steady_clock::now() + duration;
    while (std::chrono::steady_clock::now() < until) {
        for (auto& writer : writers) {
            auto* const page = writer.page.load(std::memory_order_acquire);
            if (!GuestArena::GuestArenaBeginPointerImport_nid_no_patch(page, Page, false)) continue;
            std::atomic_ref<unsigned char> first(*page);
            const auto old = first.load(std::memory_order_acquire);
            for (int spin = 0; spin < 40; ++spin) YieldProcessor();
            first.store(old, std::memory_order_release);
            GuestArena::GuestArenaEndPointerImport_nid_no_patch(page, Page);
            ++imports;
        }
        std::this_thread::yield();
    }
    stop.store(true, std::memory_order_release);
    for (auto& writer : writers) writer.page.store(nullptr, std::memory_order_release);
    for (auto& thread : threads) thread.join();
    std::printf("two threads: %llu and %llu copies beside %llu imports, lost %llu and %llu\n", static_cast<unsigned long long>(writers[0].rounds), static_cast<unsigned long long>(writers[1].rounds),
        static_cast<unsigned long long>(imports), static_cast<unsigned long long>(writers[0].lost), static_cast<unsigned long long>(writers[1].lost));
    Require(imports > 100);
    for (const auto& writer : writers) Require(writer.rounds > 1000 && writer.lost == 0 && writer.failed == 0);
}

void CheckWriteLog() {
    std::uint64_t output = 0;
    const std::uint64_t value = 3;
    const auto since = GuestArena::GuestArenaWriteSerial_nid_no_patch();
    Require(GuestCopyOut_nid_no_patch(&output, &value, sizeof(value)) && output == value);
    const auto now = GuestArena::GuestArenaWriteSerial_nid_no_patch();
    const auto begin = Address(&output);
    Require(now != since);
    Require(GuestArena::GuestArenaWrittenOverSince_nid_no_patch(since, now, begin, begin + sizeof(output)) == GuestArena::HostWriteOver);
    Require(!GuestArena::GuestArenaWriteOpenOver_nid_no_patch(begin, begin + sizeof(output)));
}

void OnWorker(void (*check)()) {
    std::thread(check).join();
}

}

int main(int argc, char** argv) {
    Require(GuestArena::GuestArenaAvailable_nid_postfix());
    if (argc > 1 && std::string_view(argv[1]) == "--write-log") {
        CheckWriteLog();
        OnWorker(CheckWriteLog);
        std::puts("guest copy-out host stack write log tests passed");
        return 0;
    }
    CheckRefusals();
    OnWorker(CheckRefusals);
    OnWorker(CheckTrackedViews);
    CheckHeldMappingsLock();
    CheckRefusedFence();
    CheckHeldMappingsLock();
    CheckImport(ImportPhase::OpenBefore);
    CheckImport(ImportPhase::OpensDuring);
    CheckImport(ImportPhase::EndsDuring);
    CheckImportsLoseNoStore();
    std::puts("guest copy-out host stack tests passed");
    return 0;
}
