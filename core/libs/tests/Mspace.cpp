#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

#include "GuardedBuffer.hpp"

static void Require(bool value) {
    if (!value) { std::fputs("Mspace check failed\n", stderr); std::abort(); }
}
static void CheckPaf() {
    alignas(64) static std::array<unsigned char, 65536> storage{};
    bool rejected = false;
    int options = 0;
    try { sceLibcPafMspaceCreate_nid_postfix("paf", storage.data(), storage.size(), 0, &options); }
    catch (const std::runtime_error&) { rejected = true; }
    Require(rejected);
    void* arena = sceLibcPafMspaceCreate_nid_postfix("paf", storage.data(), storage.size(), 0, nullptr);
    Require(arena == storage.data());
    Require(sceLibcMspaceIsHeapEmpty_nid_postfix(arena) == 1 && sceLibcPafMspaceIsHeapEmpty_nid_postfix(arena) == 1);
    const int owner = 0;
    auto* block = static_cast<unsigned char*>(sceLibcPafMspaceMalloc_nid_postfix(arena, 40, &owner));
    Require(block != nullptr && sceLibcMspaceMallocUsableSize_nid_postfix(block) >= 40);
    Require(sceLibcMspaceIsHeapEmpty_nid_postfix(arena) == 0 && sceLibcPafMspaceIsHeapEmpty_nid_postfix(arena) == 0);
    std::memset(block, 0x5a, 40);
    auto* zeroed = static_cast<unsigned char*>(sceLibcPafMspaceCalloc_nid_postfix(arena, 4, 8, arena));
    Require(zeroed != nullptr && zeroed[0] == 0 && zeroed[31] == 0);
    block = static_cast<unsigned char*>(sceLibcPafMspaceRealloc_nid_postfix(arena, block, 4000, &owner));
    Require(block != nullptr && block[0] == 0x5a && block[39] == 0x5a);
    block = static_cast<unsigned char*>(sceLibcPafMspaceReallocalign_nid_postfix(arena, block, 256, 64, &owner));
    Require(block != nullptr && reinterpret_cast<std::uintptr_t>(block) % 256 == 0 && block[39] == 0x5a);
    auto* aligned = static_cast<unsigned char*>(sceLibcPafMspaceMemalign_nid_postfix(arena, 128, 50, &owner));
    Require(aligned != nullptr && reinterpret_cast<std::uintptr_t>(aligned) % 128 == 0);
    Require(sceLibcPafMspaceMemalign_nid_postfix(arena, 0, 50, &owner) == nullptr && *__error_nid_postfix() == 22);
    Require(sceLibcPafMspaceMemalign_nid_postfix(arena, 15, 50, &owner) == nullptr && *__error_nid_postfix() == 22);
    void* posixAligned = nullptr;
    Require(sceLibcPafMspacePosixMemalign_nid_postfix(arena, &posixAligned, 256, 60, &owner) == 0);
    Require(posixAligned != nullptr && reinterpret_cast<std::uintptr_t>(posixAligned) % 256 == 0);
    Require(sceLibcPafMspacePosixMemalign_nid_postfix(arena, nullptr, 256, 60, &owner) == 22);
    Require(sceLibcPafMspacePosixMemalign_nid_postfix(arena, &posixAligned, 15, 60, &owner) == 22);
    MallocManagedSize viaPaf{}, viaMspace{}, fastPaf{}, fastMspace{};
    viaPaf.size = viaMspace.size = fastPaf.size = fastMspace.size = sizeof(MallocManagedSize);
    viaPaf.version = viaMspace.version = fastPaf.version = fastMspace.version = 1;
    Require(sceLibcPafMspaceMallocStats_nid_postfix(arena, &viaPaf) == sceLibcMspaceMallocStats_nid_postfix(arena, &viaMspace));
    Require(sceLibcPafMspaceMallocStatsFast_nid_postfix(arena, &fastPaf) == sceLibcMspaceMallocStatsFast_nid_postfix(arena, &fastMspace));
    Require(viaPaf.currentInuseSize == viaMspace.currentInuseSize && viaPaf.currentInuseSize > 0);
    Require(fastPaf.currentInuseSize == fastMspace.currentInuseSize);
    sceLibcPafMspaceFree_nid_postfix(arena, block, &owner);
    sceLibcPafMspaceFree_nid_postfix(arena, zeroed, arena);
    sceLibcPafMspaceFree_nid_postfix(arena, aligned, &owner);
    sceLibcPafMspaceFree_nid_postfix(arena, posixAligned, &owner);
    sceLibcPafMspaceFree_nid_postfix(arena, nullptr, &owner);

    Require(sceLibcMspaceIsHeapEmpty_nid_postfix(arena) == 1 && sceLibcPafMspaceIsHeapEmpty_nid_postfix(arena) == 1);
    Require(sceLibcPafMspaceDestroy_nid_postfix(arena) == 0);
    Require(sceLibcPafMspaceDestroy_nid_postfix(arena) == -1);
    Require(sceLibcMspaceIsHeapEmpty_nid_postfix(arena) == 0);
    Require(sceLibcMspaceIsHeapEmpty_nid_postfix(nullptr) == 0);
}
static void CheckAlignment() {
    alignas(32) static std::array<unsigned char, 65536 + 16> storage{};
    void* arena = sceLibcMspaceCreate_nid_postfix("aligned", storage.data() + 16, 65536, 0);
    Require(arena != nullptr);
    const auto aligned = [](const void* pointer) { return pointer && (reinterpret_cast<std::uintptr_t>(pointer) & 31u) == 0; };
    void* blocks[64] = {};
    for (std::size_t index = 0; index < 64; ++index) {
        blocks[index] = sceLibcMspaceMalloc_nid_postfix(arena, index + 1);
        Require(aligned(blocks[index]));
        std::memset(blocks[index], 0xa5, index + 1);
    }
    void* zeroed = sceLibcMspaceCalloc_nid_postfix(arena, 3, 13);
    Require(aligned(zeroed));
    blocks[0] = sceLibcMspaceRealloc_nid_postfix(arena, blocks[0], 600);
    Require(aligned(blocks[0]));
    void* small = sceLibcMspaceMemalign_nid_postfix(arena, 16, 40);
    Require(aligned(small));
    void* moved = sceLibcMspaceReallocalign_nid_postfix(arena, nullptr, 8, 40);
    Require(aligned(moved));
    void* posix = nullptr;
    Require(sceLibcMspacePosixMemalign_nid_postfix(arena, &posix, 8, 40) == 0 && aligned(posix));
    for (void* block : blocks) sceLibcMspaceFree_nid_postfix(arena, block);
    for (void* block : {zeroed, small, moved, posix}) sceLibcMspaceFree_nid_postfix(arena, block);
    Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
}
static void CheckAdjacentBlocks() {
    alignas(32) static std::array<unsigned char, 65536> storage{};
    void* arena = sceLibcMspaceCreate_nid_postfix("adjacent", storage.data(), storage.size(), 0);
    Require(arena != nullptr);
    const auto end = [](void* block) { return static_cast<unsigned char*>(block) + sceLibcMspaceMallocUsableSize_nid_postfix(block); };
    std::array<void*, 96> blocks{};
    for (std::size_t index = 0; index < blocks.size(); ++index) {
        blocks[index] = sceLibcMspaceMalloc_nid_postfix(arena, index % 48 + 1);
        Require(blocks[index] != nullptr);
        if (index > 0) Require(blocks[index] == end(blocks[index - 1]));
    }
    void* last = blocks.back();
    Require(sceLibcMspaceRealloc_nid_postfix(arena, last, 80) == last);
    void* after = sceLibcMspaceMalloc_nid_postfix(arena, 16);
    Require(after == end(last));
    MallocManagedSize stats{sizeof(MallocManagedSize), 1, 0, 0, 0, 0, 0};
    Require(sceLibcMspaceMallocStats_nid_postfix(arena, &stats) == 0);
    Require(stats.currentInuseSize == static_cast<std::size_t>(end(after) - static_cast<unsigned char*>(blocks[0])));
    Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
}
static void CheckMovedBlockKeepsUsableBytes() {
    alignas(32) static std::array<unsigned char, 65536> storage{};
    void* arena = sceLibcMspaceCreate_nid_postfix("moved", storage.data(), storage.size(), 0);
    Require(arena != nullptr);
    const auto fill = [](void* block) {
        const auto usable = sceLibcMspaceMallocUsableSize_nid_postfix(block);
        Require(usable > 1);
        for (std::size_t index = 0; index < usable; ++index) static_cast<unsigned char*>(block)[index] = static_cast<unsigned char>(index + 1);
        return usable;
    };
    const auto kept = [](const void* block, std::size_t usable) {
        for (std::size_t index = 0; index < usable; ++index) if (static_cast<const unsigned char*>(block)[index] != static_cast<unsigned char>(index + 1)) return false;
        return true;
    };
    void* block = sceLibcMspaceMalloc_nid_postfix(arena, 1);
    const auto usable = fill(block);
    Require(sceLibcMspaceMalloc_nid_postfix(arena, 1) != nullptr);
    void* moved = sceLibcMspaceRealloc_nid_postfix(arena, block, 4096);
    Require(moved != nullptr && moved != block && kept(moved, usable));
    void* other = sceLibcMspaceMalloc_nid_postfix(arena, 1);
    const auto otherUsable = fill(other);
    Require(sceLibcMspaceMalloc_nid_postfix(arena, 1) != nullptr);
    void* realigned = sceLibcMspaceReallocalign_nid_postfix(arena, other, 256, 4096);
    Require(realigned != nullptr && realigned != other && kept(realigned, otherUsable));
    Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
}
static void CheckUnwritableResult() {
#ifdef _WIN32
    const std::size_t pageSize = 4096;
    void* page = VirtualAlloc(nullptr, pageSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(page != nullptr);
#else
    const std::size_t pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
    void* page = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(page != MAP_FAILED);
#endif
    std::memset(page, 0, pageSize);
#ifdef _WIN32
    DWORD oldProtect = 0;
    Require(VirtualProtect(page, pageSize, PAGE_READONLY, &oldProtect) != 0);
#else
    Require(mprotect(page, pageSize, PROT_READ) == 0);
#endif
    auto* readOnlyResult = static_cast<void**>(page);
    auto* unmappedResult = reinterpret_cast<void**>(std::uintptr_t{0x10});
    auto rejectsKeepingErrno = [](auto call) {
        errno = 71;
        bool caught = false;
        try { call(); }
        catch (const std::invalid_argument&) { caught = true; }
        return caught && errno == 71;
    };
    alignas(16) static std::array<unsigned char, 16384> storage{};
    void* arena = sceLibcMspaceCreate_nid_postfix("result", storage.data(), storage.size(), 0);
    Require(arena != nullptr);
    const int owner = 0;
    Require(rejectsKeepingErrno([&] { sceLibcMspacePosixMemalign_nid_postfix(arena, unmappedResult, 64, 4096); }));
    Require(sceLibcMspaceIsHeapEmpty_nid_postfix(arena) == 1);
    Require(rejectsKeepingErrno([&] { sceLibcMspacePosixMemalign_nid_postfix(arena, readOnlyResult, 64, 4096); }));
    Require(sceLibcMspaceIsHeapEmpty_nid_postfix(arena) == 1 && *readOnlyResult == nullptr);
    Require(rejectsKeepingErrno([&] { sceLibcPafMspacePosixMemalign_nid_postfix(arena, readOnlyResult, 64, 4096, &owner); }));
    Require(sceLibcMspaceIsHeapEmpty_nid_postfix(arena) == 1 && *readOnlyResult == nullptr);
    void* whole = sceLibcMspaceMalloc_nid_postfix(arena, storage.size() - 256);
    Require(whole != nullptr);
    sceLibcMspaceFree_nid_postfix(arena, whole);
    Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
#ifdef _WIN32
    VirtualFree(page, 0, MEM_RELEASE);
#else
    munmap(page, pageSize);
#endif
}

static void CheckReallocalignInPlace() {
    alignas(64) unsigned char backing[1088]{};
    void* handle = sceLibcMspaceCreate_nid_postfix("reallocalign", backing, sizeof(backing), 0);
    Require(handle == backing);
    void* ptr = sceLibcMspaceMemalign_nid_postfix(handle, 64, 512);
    Require(ptr != nullptr);
    Require((reinterpret_cast<std::uintptr_t>(ptr) & 63) == 0);
    auto* bytes = static_cast<unsigned char*>(ptr);
    for (std::size_t i = 0; i < 512; ++i) bytes[i] = static_cast<unsigned char>((i * 7 + 13) & 0xff);
    void* grown = sceLibcMspaceReallocalign_nid_postfix(handle, ptr, 64, 768);
    Require(grown == ptr);
    for (std::size_t i = 0; i < 512; ++i) {
        Require(static_cast<const unsigned char*>(grown)[i] == static_cast<unsigned char>((i * 7 + 13) & 0xff));
    }
    Require(sceLibcMspaceMallocUsableSize_nid_postfix(grown) == 768);
    MallocManagedSize stats{};
    std::memset(&stats, 0x5a, sizeof(stats));
    stats.size = sizeof(stats);
    stats.version = 1;
    Require(sceLibcMspaceMallocStats_nid_postfix(handle, &stats) == 0);
    Require(stats.maxSystemSize == sizeof(backing));
    Require(stats.currentSystemSize == sizeof(backing));
    Require(stats.currentInuseSize == 768);
    Require(stats.maxInuseSize == 768);
    sceLibcMspaceFree_nid_postfix(handle, grown);
    Require(sceLibcMspaceDestroy_nid_postfix(handle) == 0);
}

static void CheckShrunkBlockGivesBackItsTail() {
    const auto check = [](auto&& resize) {
        alignas(64) static std::array<unsigned char, 65536> storage{};
        void* arena = sceLibcMspaceCreate_nid_postfix("shrink", storage.data(), storage.size(), 0);
        Require(arena == storage.data());
        auto* block = static_cast<unsigned char*>(sceLibcMspaceMalloc_nid_postfix(arena, 40000));
        Require(block != nullptr);
        for (int i = 0; i < 1000; ++i) block[i] = static_cast<unsigned char>(i);
        Require(resize(arena, block, 1000) == block);
        void* second = sceLibcMspaceMalloc_nid_postfix(arena, 40000);
        if (second == nullptr) std::fputs("a block shrunk to 1000 bytes still holds its old 40000\n", stderr);
        Require(second != nullptr);
        std::memset(second, 0xff, 40000);
        for (int i = 0; i < 1000; ++i) Require(block[i] == static_cast<unsigned char>(i));
        sceLibcMspaceFree_nid_postfix(arena, second);
        MallocManagedSize stats{sizeof(MallocManagedSize), 1, 0, 0, 0, 0, 0};
        Require(sceLibcMspaceMallocStats_nid_postfix(arena, &stats) == 0);
        Require(stats.currentInuseSize == sceLibcMspaceMallocUsableSize_nid_postfix(block) && stats.currentInuseSize < 2000);
        sceLibcMspaceFree_nid_postfix(arena, block);
        Require(sceLibcMspaceMalloc_nid_postfix(arena, storage.size() - 256) != nullptr);
        Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
    };
    check([](void* arena, void* block, std::size_t size) { return sceLibcMspaceRealloc_nid_postfix(arena, block, size); });
    check([](void* arena, void* block, std::size_t size) { return sceLibcMspaceReallocalign_nid_postfix(arena, block, 32, size); });
}

static void CheckAcceptedFlags() {
    alignas(64) static std::array<unsigned char, 65536> storage{};
    void* diagnostics = sceLibcMspaceCreate_nid_postfix("diagnostics", storage.data(), storage.size(), 4);
    Require(diagnostics == storage.data());
    Require(sceLibcMspaceDestroy_nid_postfix(diagnostics) == 0);
    void* both = sceLibcMspaceCreate_nid_postfix("both", storage.data(), storage.size(), 5);
    Require(both == storage.data());
    Require(sceLibcMspaceDestroy_nid_postfix(both) == 0);
    *__error_nid_postfix() = 0;
    Require(sceLibcMspaceCreate_nid_postfix("unknown", storage.data(), storage.size(), 8) == nullptr);
    Require(*__error_nid_postfix() == 22);
}

static void CheckUnreadableArena() {
    auto faults = [](auto&& call, const char* exportName) {
        try {
            call();
        } catch (const std::runtime_error& error) {
            const std::string message = error.what();
            return message.starts_with(exportName) && message.find("faults on") != std::string::npos;
        }
        return false;
    };
    {
        GuardedBuffer guard;
        const std::size_t size = 4064;
        auto* base = guard.At<char>(size);
        void* arena = sceLibcMspaceCreate_nid_postfix("readonly", base, size, 0);
        Require(arena == base);
        guard.ReadOnly();
        MallocManagedSize beforeCalloc{sizeof(MallocManagedSize), 1, 0, 0, 0, 0, 0};
        Require(sceLibcMspaceMallocStats_nid_postfix(arena, &beforeCalloc) == 0);
        Require(faults([&] { sceLibcMspaceCalloc_nid_postfix(arena, 1, 64); }, "sceLibcMspaceCalloc_nid_postfix"));
        MallocManagedSize afterCalloc{sizeof(MallocManagedSize), 1, 0, 0, 0, 0, 0};
        Require(sceLibcMspaceMallocStats_nid_postfix(arena, &afterCalloc) == 0);
        Require(afterCalloc.currentInuseSize == beforeCalloc.currentInuseSize);
        Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
    }
    {
        GuardedBuffer guard;
        const std::size_t size = 4064;
        auto* base = guard.At<char>(size);
        void* arena = sceLibcMspaceCreate_nid_postfix("readonly", base, size, 0);
        Require(arena == base);
        void* first = sceLibcMspaceMalloc_nid_postfix(arena, 64);
        void* second = sceLibcMspaceMalloc_nid_postfix(arena, 64);
        void* tail = sceLibcMspaceMalloc_nid_postfix(arena, size - 64 - 128);
        Require(first != nullptr && second != nullptr && tail != nullptr);
        sceLibcMspaceFree_nid_postfix(arena, tail);
        guard.ReadOnly();
        Require(faults([&] { sceLibcMspaceRealloc_nid_postfix(arena, first, 256); }, "sceLibcMspaceRealloc_nid_postfix"));
        Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
    }
    {
        GuardedBuffer guard;
        const std::size_t size = 4064;
        auto* base = guard.At<char>(size);
        void* arena = sceLibcMspaceCreate_nid_postfix("readonly", base, size, 0);
        Require(arena == base);
        void* first = sceLibcMspaceMalloc_nid_postfix(arena, 64);
        void* second = sceLibcMspaceMalloc_nid_postfix(arena, 64);
        void* tail = sceLibcMspaceMalloc_nid_postfix(arena, size - 64 - 128);
        Require(first != nullptr && second != nullptr && tail != nullptr);
        sceLibcMspaceFree_nid_postfix(arena, tail);
        guard.ReadOnly();
        Require(faults([&] { sceLibcMspaceReallocalign_nid_postfix(arena, first, 32, 256); },
                       "sceLibcMspaceReallocalign_nid_postfix"));
        Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
    }
}

static void CheckReallocUnreadableSource() {
#ifdef _WIN32
    const std::size_t pageSize = 4096;
    void* memory = VirtualAlloc(nullptr, pageSize * 4, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    Require(memory != nullptr);
#else
    const std::size_t pageSize = static_cast<std::size_t>(sysconf(_SC_PAGESIZE) > 0 ? sysconf(_SC_PAGESIZE) : 4096);
    void* memory = mmap(nullptr, pageSize * 4, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    Require(memory != MAP_FAILED);
#endif
    const auto openFirstPage = [&](bool open) {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(memory, pageSize, open ? PAGE_READWRITE : PAGE_NOACCESS, &previous) != 0);
#else
        Require(mprotect(memory, pageSize, open ? PROT_READ | PROT_WRITE : PROT_NONE) == 0);
#endif
    };
    const auto inUse = [](void* arena) {
        MallocManagedSize stats{sizeof(MallocManagedSize), 1, 0, 0, 0, 0, 0};
        Require(sceLibcMspaceMallocStats_nid_postfix(arena, &stats) == 0);
        return stats.currentInuseSize;
    };
    const auto check = [&](auto&& resize) {
        void* arena = sceLibcMspaceCreate_nid_postfix("source", memory, pageSize * 4, 0);
        Require(arena == memory);
        void* block = sceLibcMspaceMalloc_nid_postfix(arena, pageSize);
        Require(block != nullptr && sceLibcMspaceMalloc_nid_postfix(arena, 64) != nullptr);
        const auto before = inUse(arena);
        openFirstPage(false);
        bool faulted = false;
        try {
            resize(arena, block, pageSize + pageSize / 2);
        } catch (const GuestFaultError&) {
            faulted = true;
        }
        openFirstPage(true);
        Require(faulted && inUse(arena) == before);
        Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
    };
    check([](void* arena, void* block, std::size_t size) { return sceLibcMspaceRealloc_nid_postfix(arena, block, size); });
    check([](void* arena, void* block, std::size_t size) { return sceLibcMspaceReallocalign_nid_postfix(arena, block, 32, size); });
#ifdef _WIN32
    VirtualFree(memory, 0, MEM_RELEASE);
#else
    munmap(memory, pageSize * 4);
#endif
}

static void CheckStatsBlock() {
    alignas(64) static std::array<unsigned char, 65536> storage{};
    void* arena = sceLibcMspaceCreate_nid_postfix("stats", storage.data(), storage.size(), 0);
    Require(arena == storage.data());
    void* block = sceLibcMspaceMalloc_nid_postfix(arena, 1024);
    Require(block != nullptr);
    using Stats = decltype(&sceLibcMspaceMallocStats_nid_postfix);
    const auto faults = [](Stats stats, void* heap, MallocManagedSize* target, const std::string& name) {
        errno = 71;
        try {
            stats(heap, target);
        } catch (const std::runtime_error& error) {
            return std::string(error.what()).starts_with(name + " called with an input the console module faults on") && errno == 71;
        }
        return false;
    };
    const std::array<std::pair<Stats, const char*>, 2> functions{{{sceLibcMspaceMallocStats_nid_postfix, "sceLibcMspaceMallocStats"},
                                                                  {sceLibcMspaceMallocStatsFast_nid_postfix, "sceLibcMspaceMallocStatsFast"}}};
    for (const auto& [stats, name] : functions) {
        for (const unsigned version : {0u, 1u, 2u, 0xaaaau}) {
            for (const unsigned size : {0u, 8u, 0x27u, 0x28u, 0x29u, 0x30u, 0x40u, 0xffffu}) {
                if (size == sizeof(MallocManagedSize) && version == 1) continue;
                MallocManagedSize record;
                std::memset(&record, 0xaa, sizeof(record));
                record.size = static_cast<std::uint16_t>(size);
                record.version = static_cast<std::uint16_t>(version);
                const MallocManagedSize before = record;
                Require(stats(arena, &record) == 1);
                Require(std::memcmp(&record, &before, sizeof(record)) == 0);
            }
        }
        MallocManagedSize record;
        std::memset(&record, 0xaa, sizeof(record));
        record.size = sizeof(record);
        record.version = 1;
        Require(stats(arena, &record) == 0);
        Require(record.size == sizeof(record) && record.version == 1 && record.reserved == 0xaaaaaaaau);
        Require(record.maxSystemSize == storage.size() && record.currentSystemSize == storage.size());
        Require(record.maxInuseSize == 1024 && record.currentInuseSize == 1024);
        Require(stats(arena, nullptr) == 0);
        record.version = 0;
        Require(faults(stats, arena, reinterpret_cast<MallocManagedSize*>(0x10), name));
        Require(faults(stats, nullptr, &record, name));
        Require(faults(stats, reinterpret_cast<void*>(0x10), &record, name));
        GuardedBuffer guarded;
        auto* const page = guarded.At<MallocManagedSize>(1);
        page->size = sizeof(record);
        page->version = 1;
        guarded.ReadOnly();
        Require(faults(stats, arena, page, name));
    }
    sceLibcMspaceFree_nid_postfix(arena, block);
    Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
}

int main() {
    CheckStatsBlock();
    CheckUnwritableResult();
    CheckUnreadableArena();
    CheckReallocUnreadableSource();
    CheckPaf();
    CheckAlignment();
    CheckAcceptedFlags();
    CheckAdjacentBlocks();
    CheckMovedBlockKeepsUsableBytes();
    CheckReallocalignInPlace();
    CheckShrunkBlockGivesBackItsTail();
    alignas(16) std::array<unsigned char, 65536> storage{};
    void* arena = sceLibcMspaceCreate_nid_postfix("test", storage.data(), storage.size(), 0);
    Require(arena != nullptr);
    Require(sceLibcMspaceCreate_nid_postfix("overlap", storage.data(), storage.size(), 0) == nullptr);
    auto* first = static_cast<unsigned char*>(sceLibcMspaceCalloc_nid_postfix(arena, 32, 4));
    Require(first > storage.data() && first + 128 <= storage.data() + storage.size());
    for (int i = 0; i < 128; ++i) { Require(first[i] == 0); first[i] = static_cast<unsigned char>(i); }
    void* blocker = sceLibcMspaceMalloc_nid_postfix(arena, 128);
    MallocManagedSize beforeOverflow{sizeof(MallocManagedSize), 1, 0, 0, 0, 0, 0};
    Require(sceLibcMspaceMallocStats_nid_postfix(arena, &beforeOverflow) == 0);
    for (std::size_t delta = 0; delta < 16; ++delta) {
        const auto size = std::numeric_limits<std::size_t>::max() - delta;
        *__error_nid_postfix() = 0;
        Require(sceLibcMspaceRealloc_nid_postfix(arena, first, size) == nullptr);
        Require(*__error_nid_postfix() == 12);
        *__error_nid_postfix() = 0;
        Require(sceLibcMspaceReallocalign_nid_postfix(arena, first, 16, size) == nullptr);
        Require(*__error_nid_postfix() == 12);
        Require(sceLibcMspaceMallocUsableSize_nid_postfix(first) == 128);
        for (int i = 0; i < 128; ++i) Require(first[i] == i);
        MallocManagedSize afterOverflow{sizeof(MallocManagedSize), 1, 0, 0, 0, 0, 0};
        Require(sceLibcMspaceMallocStats_nid_postfix(arena, &afterOverflow) == 0);
        Require(afterOverflow.currentInuseSize == beforeOverflow.currentInuseSize);
        Require(afterOverflow.maxInuseSize == beforeOverflow.maxInuseSize);
    }
    auto* grown = static_cast<unsigned char*>(sceLibcMspaceRealloc_nid_postfix(arena, first, 4096));
    Require(grown && grown != first);
    for (int i = 0; i < 128; ++i) Require(grown[i] == i);
    Require(sceLibcMspaceMallocUsableSize_nid_postfix(grown) >= 4096);
    Require(sceLibcMspaceRealloc_nid_postfix(arena, grown, storage.size()) == nullptr);
    Require(grown[127] == 127);
    void* aligned = nullptr;
    Require(sceLibcMspacePosixMemalign_nid_postfix(arena, &aligned, 4096, 1024) == 0);
    Require((reinterpret_cast<std::uintptr_t>(aligned) & 4095) == 0);
    void* unchanged = aligned;
    Require(sceLibcMspacePosixMemalign_nid_postfix(arena, &unchanged, 3, 8) == 22 && unchanged == aligned);
    Require(sceLibcMspaceCalloc_nid_postfix(arena, std::numeric_limits<std::size_t>::max(), 2) == nullptr);
    sceLibcMspaceFree_nid_postfix(arena, blocker);
    sceLibcMspaceFree_nid_postfix(arena, aligned);

    Require(sceLibcMspaceRealloc_nid_postfix(arena, grown, 0) == nullptr);
    void* large = sceLibcMspaceMalloc_nid_postfix(arena, storage.size() - 256);
    Require(large != nullptr); // freeing coalesced all the fragmented blocks
    sceLibcMspaceFree_nid_postfix(arena, large);

    void* head = sceLibcMspaceMalloc_nid_postfix(arena, 64);
    Require(head != nullptr && sceLibcMspaceRealloc_nid_postfix(arena, head, 1024) == head);
    Require(sceLibcMspaceMallocUsableSize_nid_postfix(head) == 1024);
    sceLibcMspaceFree_nid_postfix(arena, head);

    std::array<void*, 2000> small{};
    for (auto& pointer : small) {
        pointer = sceLibcMspaceMalloc_nid_postfix(arena, 16);
        Require(pointer != nullptr);
    }
    for (std::size_t i = 0; i < small.size(); i += 2) sceLibcMspaceFree_nid_postfix(arena, small[i]);
    Require(sceLibcMspaceMalloc_nid_postfix(arena, storage.size() - 256) == nullptr);
    for (std::size_t i = 1; i < small.size(); i += 2) sceLibcMspaceFree_nid_postfix(arena, small[i]);
    large = sceLibcMspaceMalloc_nid_postfix(arena, storage.size() - 256);
    Require(large != nullptr);
    sceLibcMspaceFree_nid_postfix(arena, large);

    std::array<std::thread, 4> workers;
    for (auto& worker : workers) worker = std::thread([&] {
        for (int i = 0; i < 1000; ++i) {
            void* pointer = sceLibcMspaceMalloc_nid_postfix(arena, 97);
            Require(pointer != nullptr);
            std::memset(pointer, 42, 97);
            Require(sceLibcMspaceMallocUsableSize_nid_postfix(pointer) >= 97);
            sceLibcMspaceFree_nid_postfix(arena, pointer);

        }
    });
    for (auto& worker : workers) worker.join();
    MallocManagedSize stats{sizeof(MallocManagedSize), 1, 0, 0, 0, 0, 0};
    Require(sceLibcMspaceMallocStats_nid_postfix(arena, &stats) == 0);
    Require(stats.currentSystemSize == storage.size() && stats.maxSystemSize == storage.size());
    Require(stats.currentInuseSize == 0 && stats.maxInuseSize >= storage.size() - 256);
    MallocManagedSize shortStats{8, 1, 0, 0, 0, 0, 0};
    Require(sceLibcMspaceMallocStatsFast_nid_postfix(arena, &shortStats) == 1);
    void* memaligned = sceLibcMspaceMemalign_nid_postfix(arena, 256, 100);
    Require(memaligned && (reinterpret_cast<std::uintptr_t>(memaligned) & 255) == 0);
    Require(sceLibcMspaceMemalign_nid_postfix(arena, 24, 100) == nullptr);
    void* alignedAlloc = sceLibcMspaceAlignedAlloc_nid_postfix(arena, 128, 256);
    Require(alignedAlloc && (reinterpret_cast<std::uintptr_t>(alignedAlloc) & 127) == 0);
    Require(sceLibcMspaceAlignedAlloc_nid_postfix(arena, 24, 100) == nullptr);
    unsigned char* realigned = static_cast<unsigned char*>(sceLibcMspaceReallocalign_nid_postfix(arena, nullptr, 64, 64));
    Require(realigned && (reinterpret_cast<std::uintptr_t>(realigned) & 63) == 0);
    for (int i = 0; i < 64; ++i) realigned[i] = static_cast<unsigned char>(i + 1);
    unsigned char* regrown = static_cast<unsigned char*>(sceLibcMspaceReallocalign_nid_postfix(arena, realigned, 64, 256));
    Require(regrown && (reinterpret_cast<std::uintptr_t>(regrown) & 63) == 0);
    for (int i = 0; i < 64; ++i) Require(regrown[i] == static_cast<unsigned char>(i + 1));
    *__error_nid_postfix() = 0;
    Require(sceLibcMspaceReallocalign_nid_postfix(arena, regrown, 0, 16) == regrown);
    Require(sceLibcMspaceReallocalign_nid_postfix(arena, regrown, 3, 16) == regrown);
    Require(sceLibcMspaceReallocalign_nid_postfix(arena, regrown, std::size_t{1} << 63, 16) == nullptr);
    Require(sceLibcMspaceReallocalign_nid_postfix(arena, regrown, 64, 0) == regrown && regrown[31] == 32);
    Require(*__error_nid_postfix() == 0);
    unsigned char* rounded = static_cast<unsigned char*>(sceLibcMspaceReallocalign_nid_postfix(arena, nullptr, 100, 0));
    Require(rounded && (reinterpret_cast<std::uintptr_t>(rounded) & 127) == 0);
    Require(sceLibcMspaceMallocStatsFast_nid_postfix(arena, &stats) == 0 && stats.currentInuseSize >= 100);
    sceLibcMspaceFree_nid_postfix(arena, memaligned);

    void* region = sceLibcMspaceMalloc_nid_postfix(arena, 8192);
    Require(region != nullptr);
    Require(sceLibcMspaceCreate_nid_postfix("outside", static_cast<unsigned char*>(region) + 8192, 4096, 0) == nullptr);
    void* nested = sceLibcMspaceCreate_nid_postfix("nested", region, 8192, 1);
    Require(nested == region);
    void* inner = sceLibcMspaceMalloc_nid_postfix(nested, 64);
    Require(inner > region && inner < static_cast<unsigned char*>(region) + 8192);
    Require(sceLibcMspaceMallocUsableSize_nid_postfix(inner) == 64 && sceLibcMspaceMallocUsableSize_nid_postfix(region) == 8192);
    Require(sceLibcMspaceCreate_nid_postfix("flags", storage.data(), storage.size(), 2) == nullptr);
    Require(sceLibcMspaceDestroy_nid_postfix(nested) == 0);
    sceLibcMspaceFree_nid_postfix(arena, region);

    Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
    Require(sceLibcMspaceMalloc_nid_postfix(arena, 8) == nullptr);
    Require(sceLibcMspaceCreate_nid_postfix("reuse", storage.data(), storage.size(), 0) == arena);
    Require(sceLibcMspaceDestroy_nid_postfix(arena) == 0);
}
