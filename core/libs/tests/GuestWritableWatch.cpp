#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <array>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#elif defined(__linux__)
#include <sys/mman.h>
#endif

namespace {

constexpr int Skipped = 77;
constexpr std::size_t Page = 0x4000;
constexpr std::size_t Bytes = 0x10000;
constexpr std::uint32_t ReadOnly = 0x02;
constexpr std::uint32_t ReadWrite = 0x04;
constexpr std::uint8_t Stored = 0xab;

std::atomic<unsigned> resolved{0};
std::uintptr_t basenameWriteAddress = 0;
std::size_t basenameWriteBytes = 0;
unsigned basenameWriteCalls = 0;

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void Resolve(std::uintptr_t begin, std::uintptr_t end) {
    std::memset(reinterpret_cast<void*>(begin), Stored, end - begin);
    resolved.fetch_add(1, std::memory_order_acq_rel);
}

class Region {
public:
    explicit Region(bool shared) : base(static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Bytes))) {
        Require(base != nullptr, "cannot reserve guest memory");
#ifdef _WIN32
        if (shared) {
            const HANDLE section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(Bytes), nullptr);
            Require(section != nullptr, "cannot create the shared backing");
            GuestArena::GuestArenaMap_nid_postfix(base, Bytes, section, 0, PAGE_READWRITE);
            CloseHandle(section);
        } else {
            GuestArena::GuestArenaCommit_nid_postfix(base, Bytes, ReadWrite, Bytes);
        }
#else
        static_cast<void>(shared);
        GuestArena::GuestArenaCommit_nid_postfix(base, Bytes, ReadWrite, Bytes);
        GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(base, Bytes);
#endif
        std::memset(base, 0x11, Bytes);
    }

    ~Region() {
#ifndef _WIN32
        GuestWriteWatch::GuestWriteWatchUnregister_nid_postfix(base, Bytes);
#endif
        GuestArena::GuestArenaReset_nid_postfix(base, Bytes);
        GuestArena::GuestArenaRelease_nid_postfix(base, Bytes);
    }

    Region(const Region&) = delete;
    Region& operator=(const Region&) = delete;

    std::uint8_t* Data(std::size_t offset = 0) const { return base + offset; }
    std::uintptr_t Address(std::size_t offset = 0) const { return reinterpret_cast<std::uintptr_t>(base) + offset; }

    bool Collect() const {
#ifdef _WIN32
        std::array<void*, Bytes / 0x1000> pages{};
        std::size_t count = pages.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(Address(), Bytes, pages.data(), &count, true), "cannot collect tracked writes");
        return count != 0;
#else
        bool written = false;
        Require(GuestWriteWatch::GuestWriteWatchCollect_nid_postfix(Address(), Bytes,
            [](void* context, std::uintptr_t, std::uintptr_t) { *static_cast<bool*>(context) = true; }, &written), "cannot collect tracked writes");
        return written;
#endif
    }

    void Arm() const {
        static_cast<void>(Collect());
        Require(!Collect(), "the region did not become clean");
#ifdef _WIN32
        MEMORY_BASIC_INFORMATION memory{};
        Require(VirtualQuery(base, &memory, sizeof(memory)) == sizeof(memory) && memory.Protect == PAGE_READONLY, "the write watch did not arm the region");
#endif
    }

    void Protect(std::uint32_t protection) const {
#ifdef _WIN32
        DWORD previous = 0;
        Require(VirtualProtect(base, Bytes, protection, &previous) != 0, "cannot protect guest memory");
#endif
        GuestArena::GuestArenaSetProtection_nid_postfix(Address(), Bytes, protection);
    }

private:
    std::uint8_t* base;
};

bool Writable(void* destination, std::size_t bytes) {
    errno = 71;
    const bool writable = GuestWritable_nid_no_patch(destination, bytes);
    Require(errno == 71, "the probe changed errno");
    return writable;
}

void CheckWatchedPages() {
    const Region region(true);
    region.Arm();
    Require(Writable(region.Data(8), 16), "a watched page was refused");
#ifdef __linux__
    Require(!region.Collect(), "the probe counted as a write");
#endif
    region.Arm();
    Require(Writable(region.Data(Page - 8), 16), "a range over two watched pages was refused");
    region.Arm();
    const std::uint32_t value = 0x12345678;
    Require(Writable(region.Data(12), sizeof(value)) && GuestCopyOut_nid_no_patch(region.Data(12), &value, sizeof(value)), "a probed page could not be written");
    Require(std::memcmp(region.Data(12), &value, sizeof(value)) == 0 && region.Collect(), "a write after the probe was lost");
}

void CheckBasenameWatchedOutput() {
    const Region region(true);
    region.Arm();
    constexpr char expected[] = "leaf";
    char* const output = reinterpret_cast<char*>(region.Data(Page - 2));
    basenameWriteAddress = reinterpret_cast<std::uintptr_t>(output);
    basenameWriteBytes = 0;
    basenameWriteCalls = 0;
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch([](std::uintptr_t address, std::size_t bytes) {
        ++basenameWriteCalls;
        if (address == basenameWriteAddress) basenameWriteBytes = bytes;
    });
    const char* result = basename_r_nid_postfix("parent/leaf", output);
    GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    Require(result == output && std::strcmp(output, expected) == 0, "basename could not write across watched pages");
    Require(basenameWriteCalls == 1 && basenameWriteBytes == sizeof(expected), "basename did not prepare the output once");
    Require(region.Collect(), "the watch missed the basename output");
}

void CheckReadOnlyPages() {
    for (const bool shared : {false, true}) {
        const Region region(shared);
        Require(Writable(region.Data(), Bytes), "writable guest memory was refused");
        region.Protect(ReadOnly);
        Require(!Writable(region.Data(8), 16), "read-only guest memory was accepted");
        region.Protect(ReadWrite);
        Require(Writable(region.Data(8), 16), "guest memory made writable again was refused");
    }
}

void CheckWatchedReadOnlyPages() {
    const Region region(true);
    region.Arm();
    region.Protect(ReadOnly);
    Require(!Writable(region.Data(8), 16), "a watched page the guest made read-only was accepted");
    region.Protect(ReadWrite);
}

void CheckTrappedPages() {
    const Region region(false);
    Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(region.Address(Page), Page), "a read-write page was not trapped");
    Require(Writable(region.Data(Page + 8), 16), "a trapped page was refused");
    Require(Writable(region.Data(Page - 8), 16) && Writable(region.Data(), Bytes), "a range with a trapped page was refused");
    Require(resolved.load() == 0, "the probe resolved the trap");
    const std::uint32_t value = 0x12345678;
    Require(GuestCopyOut_nid_no_patch(region.Data(Page + 8), &value, sizeof(value)), "a trapped page could not be written");
    Require(resolved.load() == 1 && region.Data()[Page] == Stored && std::memcmp(region.Data(Page + 8), &value, sizeof(value)) == 0, "a write after the probe lost the trapped contents");
    Require(Writable(region.Data(), Bytes) && resolved.load() == 1, "a resolved trap was resolved again");
#ifndef _WIN32
    Require(GuestWriteWatch::GuestWriteWatchTrapReads_nid_postfix(region.Address(Page), Page), "a resolved page was not trapped again");
    region.Protect(ReadOnly);
    Require(!Writable(region.Data(Page + 8), 16), "a trapped page the guest made read-only was accepted");
    region.Protect(ReadWrite);
    Require(Writable(region.Data(), Bytes), "a trapped page made writable again was refused");
#endif
}

#ifdef __linux__
void CheckPlainPages() {
    constexpr std::size_t hostPage = 0x1000;
    constexpr std::size_t pages = 20;
    auto* const memory = static_cast<std::uint8_t*>(mmap(nullptr, pages * hostPage, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    Require(memory != MAP_FAILED, "cannot map plain pages");
    std::memset(memory, 0x3c, 2 * hostPage);
    Require(Writable(memory + hostPage - 8, 16) && GuestReadable_nid_no_patch(memory + hostPage - 8, 16), "two plain pages were refused");
    Require(memory[0] == 0x3c && memory[hostPage - 1] == 0x3c && memory[hostPage] == 0x3c && memory[2 * hostPage] == 0, "the probe changed the contents");
    Require(Writable(memory, pages * hostPage) && GuestReadable_nid_no_patch(memory, pages * hostPage), "many plain pages were refused");
    Require(mprotect(memory + hostPage, hostPage, PROT_READ) == 0, "cannot protect a plain page");
    Require(!Writable(memory + hostPage, 1) && !Writable(memory + hostPage - 8, 16) && !Writable(memory, pages * hostPage), "a read-only plain page was accepted");
    Require(GuestReadable_nid_no_patch(memory + hostPage - 8, 16), "a read-only plain page is not readable");
    Require(Writable(memory + hostPage - 1, 1) && Writable(memory + 2 * hostPage, 1), "a neighbour of a read-only page was refused");
    Require(mprotect(memory + hostPage, hostPage, PROT_NONE) == 0, "cannot close a plain page");
    Require(!Writable(memory + hostPage, 1) && !GuestReadable_nid_no_patch(memory + hostPage, 1) && !GuestReadable_nid_no_patch(memory + hostPage - 8, 16), "a closed plain page was accepted");
    Require(munmap(memory, pages * hostPage) == 0 && !Writable(memory, 1) && !GuestReadable_nid_no_patch(memory, 1), "an unmapped page was accepted");
}

void CheckWritesWhileProbed() {
    const Region region(false);
    std::atomic<bool> stop{false};
    std::thread probe([&] { while (!stop.load(std::memory_order_relaxed)) static_cast<void>(GuestWritable_nid_no_patch(region.Data(8), 16)); });
    unsigned lost = 0;
    for (unsigned round = 0; round < 20000; ++round) {
        static_cast<void>(region.Collect());
        region.Data()[round % Page] = static_cast<std::uint8_t>(round);
        if (!region.Collect()) ++lost;
    }
    stop.store(true, std::memory_order_relaxed);
    probe.join();
    Require(lost == 0, "the watch lost a write while the page was probed");
}
#endif

void CheckInvalidRanges() {
    const Region region(false);
    Require(!Writable(nullptr, 1), "a null range was accepted");
    Require(!Writable(reinterpret_cast<void*>(UINTPTR_MAX - 3), 8), "a range past the address space was accepted");
    Require(Writable(nullptr, 0), "an empty range was refused");
}

}

int main() {
    try {
        if (!GuestArena::GuestArenaAvailable_nid_postfix()) return Skipped;
        CheckInvalidRanges();
        CheckReadOnlyPages();
#ifdef __linux__
        CheckPlainPages();
#endif
#ifdef _WIN32
        if (!GuestArena::GuestArenaWriteWatched_nid_postfix()) return Skipped;
#else
        if (!GuestWriteWatch::GuestWriteWatchAvailable_nid_postfix()) return Skipped;
#endif
        CheckWatchedPages();
        CheckBasenameWatchedOutput();
        CheckWatchedReadOnlyPages();
#ifdef __linux__
        CheckWritesWhileProbed();
#endif
        Require(GuestWriteWatch::GuestWriteWatchSetReadTrapResolver_nid_postfix(&Resolve), "cannot set the read trap resolver");
        CheckTrappedPages();
        std::puts("guest writability probes passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
