#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <windows.h>

using namespace GuestWriteWatch;

namespace {

constexpr std::size_t Page = 4096;
constexpr std::size_t Block = 65536;
constexpr std::size_t Pages = Block / Page;

std::atomic<std::size_t> queries{0};
std::atomic<unsigned> resolved{0};

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

SIZE_T WINAPI CountedQuery(LPCVOID address, PMEMORY_BASIC_INFORMATION memory, SIZE_T size) {
    queries.fetch_add(1, std::memory_order_relaxed);
    return VirtualQuery(address, memory, size);
}

void CountQueriesOfLibc() {
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleA("libc.prx"));
    Require(base != 0, "cannot find libc.prx");
    const auto* headers = reinterpret_cast<const IMAGE_NT_HEADERS*>(base + reinterpret_cast<const IMAGE_DOS_HEADER*>(base)->e_lfanew);
    const auto* imports = reinterpret_cast<const IMAGE_IMPORT_DESCRIPTOR*>(base + headers->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    for (; imports->Name != 0; ++imports) {
        for (auto* slot = reinterpret_cast<std::uintptr_t*>(base + imports->FirstThunk); *slot != 0; ++slot) {
            if (*slot != reinterpret_cast<std::uintptr_t>(&VirtualQuery)) continue;
            DWORD previous = 0;
            Require(VirtualProtect(slot, sizeof(*slot), PAGE_READWRITE, &previous) != 0, "cannot open the imports of libc.prx");
            *slot = reinterpret_cast<std::uintptr_t>(&CountedQuery);
            return;
        }
    }
    throw std::runtime_error("libc.prx does not import VirtualQuery");
}

DWORD Protection(const void* page) {
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(page, &memory, sizeof(memory)) == sizeof(memory), "cannot query the page");
    return memory.State == MEM_COMMIT ? memory.Protect : 0;
}

class SharedViews {
public:
    SharedViews() : section(CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(Block), nullptr)) {
        Require(section != nullptr, "cannot create the direct memory backing");
        first = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Block, Block));
        Require(first != nullptr, "cannot reserve guest memory");
        second = first + Block;
        GuestArena::GuestArenaMapDirect_nid_postfix(first, Block, section, 0, PAGE_READWRITE);
        GuestArena::GuestArenaMapDirect_nid_postfix(second, Block, section, 0, PAGE_READWRITE);
    }

    ~SharedViews() {
        GuestArena::GuestArenaReset_nid_postfix(first, 2 * Block);
        GuestArena::GuestArenaRelease_nid_postfix(first, 2 * Block);
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    }

    SharedViews(const SharedViews&) = delete;
    SharedViews& operator=(const SharedViews&) = delete;

    std::size_t Collect() const {
        std::array<void*, Pages> written{};
        std::size_t count = written.size();
        Require(GuestArena::GuestArenaCollectWrites_nid_postfix(reinterpret_cast<std::uintptr_t>(first), Block, written.data(), &count, true), "cannot collect the writes of a shared view");
        return count;
    }

    std::size_t QueriesOfStores(std::uint8_t value) const {
        static_cast<void>(Collect());
        Require(Collect() == 0, "a collected shared view still reports writes");
        Require(Protection(first) == PAGE_READONLY && Protection(first + Block - Page) == PAGE_READONLY, "the write watch left a collected shared view writable");
        const auto before = queries.load();
        for (std::size_t page = 0; page < Pages; ++page) static_cast<volatile std::uint8_t*>(first)[page * Page + page] = value;
        const auto asked = queries.load() - before;
        for (std::size_t page = 0; page < Pages; ++page) Require(second[page * Page + page] == value, "a store into a watched page was lost");
        Require(Collect() == Pages, "the write watch did not record every store into a watched page");
        return asked;
    }

private:
    HANDLE section;
    std::uint8_t* first = nullptr;
    std::uint8_t* second = nullptr;
};

void StoresIntoWatchedPagesDoNotQueryThem() {
    CountQueriesOfLibc();
    const SharedViews views;
    const auto untrapped = views.QueriesOfStores(0x21);
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(+[](std::uintptr_t, std::uintptr_t) { resolved.fetch_add(1); }), "cannot set the read trap resolver");
    auto* other = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
    Require(other != nullptr, "cannot reserve guest memory for the trap");
    GuestArena::GuestArenaCommit_nid_postfix(other, Block, PAGE_READWRITE, Block);
    const auto trapped = reinterpret_cast<std::uintptr_t>(other) + Page;
    Require(GuestWriteWatchTrapReads_nid_postfix(trapped, Page), "a read-write page was not trapped");
    Require(views.QueriesOfStores(0x32) == untrapped, "a store into a watched page queries its region while a read trap is set elsewhere");
    GuestWriteWatchReleaseReads_nid_postfix(trapped, Page);
    Require(views.QueriesOfStores(0x43) == untrapped, "a store into a watched page queries its region after a read trap was released elsewhere");
    Require(resolved.load() == 0, "a store into a watched page ran the resolver");
    Require(GuestWriteWatchHandleFault_nid_postfix(trapped, true), "a fault on a page whose trap was released is not retried");
    GuestArena::GuestArenaReset_nid_postfix(other, Block);
    GuestArena::GuestArenaRelease_nid_postfix(other, Block);
}

}

int main() {
    try {
        StoresIntoWatchedPagesDoNotQueryThem();
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
