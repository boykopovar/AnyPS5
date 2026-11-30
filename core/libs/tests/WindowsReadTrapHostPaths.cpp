#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include <windows.h>

using namespace GuestWriteWatch;

namespace {

constexpr std::size_t Page = 4096;
constexpr std::size_t Block = 65536;
constexpr std::uint8_t Fresh = 0x11;
constexpr std::uint8_t Stored = 0xab;
constexpr std::uint8_t FromFile = 0x77;

std::atomic<unsigned> resolved{0};
std::atomic<unsigned> hooked{0};

void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

void Resolve(std::uintptr_t begin, std::uintptr_t end) {
    std::memset(reinterpret_cast<void*>(begin), Stored, end - begin);
    resolved.fetch_add(1, std::memory_order_acq_rel);
}

DWORD Protection(const void* page) {
    MEMORY_BASIC_INFORMATION memory{};
    Require(VirtualQuery(page, &memory, sizeof(memory)) == sizeof(memory), "cannot query the page");
    return memory.State == MEM_COMMIT ? memory.Protect : 0;
}

std::size_t TrappedBytes(const std::uint8_t* base) {
    std::size_t trapped = 0;
    GuestWriteWatchReadTraps_nid_postfix(reinterpret_cast<std::uintptr_t>(base), Block, +[](void* context, std::uintptr_t begin, std::uintptr_t end) { *static_cast<std::size_t*>(context) += end - begin; }, &trapped);
    return trapped;
}

struct Region {
    Region() {
        base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Block, Block));
        Require(base != nullptr, "cannot reserve guest memory");
        GuestArena::GuestArenaCommit_nid_postfix(base, Block, PAGE_READWRITE, Block);
        std::memset(base, Fresh, Block);
    }

    ~Region() {
        GuestArena::GuestArenaReset_nid_postfix(base, Block);
        GuestArena::GuestArenaRelease_nid_postfix(base, Block);
    }

    std::uintptr_t Address(std::size_t page = 0) const {
        return reinterpret_cast<std::uintptr_t>(base) + page * Page;
    }

    std::uint8_t ReadFromThread(std::size_t offset) const {
        std::uint8_t value = 0;
        std::thread reader([&] { value = static_cast<volatile std::uint8_t*>(base)[offset]; });
        reader.join();
        return value;
    }

    std::uint8_t* base = nullptr;
};

enum class Mapping { Direct, Shared, File };

struct Backing {
    explicit Backing(std::size_t bytes = Block) : bytes(bytes) {
        section = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_EXECUTE_READWRITE, 0, static_cast<DWORD>(bytes), nullptr);
        Require(section != nullptr, "cannot create the direct memory backing");
    }

    ~Backing() {
        Release();
        GuestArena::GuestArenaForgetSection_nid_postfix(section);
        CloseHandle(section);
    }

    std::uint8_t* Map(std::size_t length, std::uint64_t offset = 0, Mapping mapping = Mapping::Direct) {
        auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(length, Block));
        Require(base != nullptr, "cannot reserve guest memory");
        mapped.emplace_back(base, length);
        if (mapping == Mapping::Direct) GuestArena::GuestArenaMapDirect_nid_postfix(base, length, section, offset, PAGE_READWRITE);
        else if (mapping == Mapping::Shared) GuestArena::GuestArenaMap_nid_postfix(base, length, section, offset, PAGE_READWRITE);
        else GuestArena::GuestArenaMapFile_nid_postfix(base, length, section, offset, PAGE_READWRITE, PAGE_EXECUTE_READWRITE, static_cast<std::size_t>(bytes - offset));
        return base;
    }

    std::uint8_t* Map() {
        return Map(bytes);
    }

    void Release() {
        for (const auto& [base, length] : mapped) {
            GuestArena::GuestArenaReset_nid_postfix(base, length);
            GuestArena::GuestArenaRelease_nid_postfix(base, length);
        }
        mapped.clear();
    }

    std::size_t bytes;
    HANDLE section = nullptr;
    std::vector<std::pair<std::uint8_t*, std::size_t>> mapped;
};

struct TempFile {
    explicit TempFile(bool filled) {
        wchar_t directory[MAX_PATH];
        Require(GetTempPathW(MAX_PATH, directory) != 0, "cannot find the temporary directory");
        wchar_t name[MAX_PATH];
        Require(GetTempFileNameW(directory, L"rtp", 0, name) != 0, "cannot name a temporary file");
        handle = CreateFileW(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
        Require(handle != INVALID_HANDLE_VALUE, "cannot create a temporary file");
        if (!filled) return;
        std::vector<std::uint8_t> bytes(Page, FromFile);
        DWORD done = 0;
        Require(WriteFile(handle, bytes.data(), static_cast<DWORD>(bytes.size()), &done, nullptr) != 0 && done == bytes.size(), "cannot fill the temporary file");
        Rewind();
    }

    ~TempFile() {
        if (handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }

    void Rewind() const {
        Require(SetFilePointer(handle, 0, nullptr, FILE_BEGIN) == 0, "cannot rewind the temporary file");
    }

    std::uint64_t Size() const {
        LARGE_INTEGER size{};
        Require(GetFileSizeEx(handle, &size) != 0, "cannot size the temporary file");
        return static_cast<std::uint64_t>(size.QuadPart);
    }

    HANDLE handle = INVALID_HANDLE_VALUE;
};

void CheckReadFile() {
    Region region;
    TempFile file(true);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), Page), "a read-write page was not trapped");
    DWORD done = 0;
    Require(ReadFile(file.handle, region.base + Page, 16, &done, nullptr) == 0, "a system call read into a trapped page without failing");
    Require(GetLastError() == ERROR_NOACCESS && done == 0, "a system call into a trapped page failed with another error or copied bytes");
    Require(resolved.load() == 0 && Protection(region.base + Page) == PAGE_NOACCESS, "a refused system call changed the trap");
    file.Rewind();
    {
        const GuestArena::HostWrite destination(region.base + Page, 16);
        Require(destination.Open(), "a host write over read-write guest memory was refused");
        Require(resolved.load() == 1, "a host write did not store the trapped page first");
        Require(ReadFile(file.handle, region.base + Page, 16, &done, nullptr) != 0 && done == 16, "a system call into a page under a host write failed");
    }
    Require(region.base[Page] == FromFile && region.base[Page + 15] == FromFile, "the resolver's store overwrote the bytes a system call read");
    Require(region.base[Page + 16] == Stored, "the resolver did not store the rest of the page before the system call");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(1), Page);
}

void StoreTrapped(std::uintptr_t address, std::size_t bytes) {
    hooked.fetch_add(1, std::memory_order_acq_rel);
    const auto* pointer = reinterpret_cast<const void*>(address);
    GuestWriteWatchBeginHostWrite_nid_postfix(pointer, bytes);
    GuestWriteWatchEndHostWrite_nid_postfix(pointer, bytes);
}

void CheckWriteFile() {
    Region region;
    TempFile file(false);
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), Page), "a read-write page was not trapped");
    DWORD done = 0;
    Require(WriteFile(file.handle, region.base + Page, 16, &done, nullptr) == 0, "a system call wrote from a trapped page without failing");
    Require(GetLastError() == ERROR_INVALID_USER_BUFFER, "a system call from a trapped page failed with another error");
    Require(done == 0 && file.Size() == 0, "a refused system call from a trapped page still wrote bytes");
    Require(resolved.load() == 0 && Protection(region.base + Page) == PAGE_NOACCESS, "a refused system call changed the trap");
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(&StoreTrapped);
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(region.base + Page, 16);
    GuestArena::GuestArenaSetHostReadHook_nid_no_patch(nullptr);
    Require(hooked.load() == 1 && resolved.load() == 1, "the host-read hook did not store the trapped page");
    Require(WriteFile(file.handle, region.base + Page, 16, &done, nullptr) != 0 && done == 16, "a system call from a page the host-read hook stored failed");
    file.Rewind();
    std::uint8_t written[16]{};
    Require(ReadFile(file.handle, written, sizeof(written), &done, nullptr) != 0 && done == sizeof(written), "cannot read back the written bytes");
    for (const auto byte : written) Require(byte == Stored, "a system call wrote bytes a trap had not stored");
}

void CheckAlias() {
    Backing backing;
    auto* base = backing.Map();
    std::memset(base, Fresh, Block);
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    Require(GuestWriteWatchTrapReads_nid_postfix(address + Page, Page), "a resident read-write page was not trapped");
    Require(Protection(base + Page) == PAGE_NOACCESS, "a trapped resident page stayed accessible");
    const auto held = GuestWriteWatchReadTrapGeneration_nid_postfix();
    auto* alias = static_cast<std::uint8_t*>(GuestArena::GuestArenaMapAlias_nid_postfix(address, Block));
    Require(alias != nullptr, "cannot alias the resident run");
    Require(GuestWriteWatchReadTrapGeneration_nid_postfix() != held, "an alias over a trapped page kept the generation of the trap");
    Require(resolved.load() == 0 && alias[Page] == Fresh, "an alias over a trapped page ran the resolver");
    Require(TrappedBytes(base) == 0, "a page was still reported as trapped after an alias dropped its trap");
    Require(Protection(base + Page) == PAGE_READWRITE, "an alias left the page of a dropped trap closed");
    Require(alias[Page] == base[Page], "a read through the alias saw other bytes than a read of the guest address");
    base[Page] = 0x66;
    Require(alias[Page] == 0x66, "the alias does not share the guest page");
    Require(!GuestWriteWatchTrapReads_nid_postfix(address + 2 * Page, Page), "a page that has an alias was trapped");
    GuestArena::GuestArenaUnmapAlias_nid_postfix(alias);
}

void CheckDoubleMap(Mapping mapping) {
    Backing backing;
    auto* first = backing.Map();
    std::memset(first, Fresh, Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(first) + Page, Page), "a resident read-write page was not trapped");
    auto* second = backing.Map(Block, 0, mapping);
    Require(resolved.load() == 1, "mapping a section again did not store the trap on its resident mapping");
    Require(TrappedBytes(first) == 0 && Protection(first + Page) == PAGE_READWRITE, "the first mapping stayed trapped after a second mapping took its pages");
    Require(first[Page] == Stored && second[Page] == Stored, "a read of direct memory mapped twice saw bytes the trap had not stored");
    Require(!GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(first) + 2 * Page, Page), "a page of direct memory mapped twice was trapped");
    Require(!GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(second) + 2 * Page, Page), "the second mapping of direct memory was trapped");
}

void CheckDoubleMapOffset() {
    Backing backing(2 * Block);
    auto* first = backing.Map();
    std::memset(first, Fresh, 2 * Block);
    const auto address = reinterpret_cast<std::uintptr_t>(first);
    Require(GuestWriteWatchTrapReads_nid_postfix(address + Block + Page, Page), "a resident page of the second block was not trapped");
    auto* second = backing.Map(Block, Block);
    Require(resolved.load() == 1, "mapping the second block again did not store the trap in it");
    Require(first[Block + Page] == Stored && second[Page] == Stored, "a read of the second block mapped twice saw bytes the trap had not stored");
    Backing whole(2 * Block);
    first = whole.Map();
    std::memset(first, Fresh, 2 * Block);
    const auto again = reinterpret_cast<std::uintptr_t>(first);
    Require(GuestWriteWatchTrapReads_nid_postfix(again + Page, Page), "a resident page of the first block was not trapped");
    const auto runs = [&] {
        std::uintptr_t start = 0;
        std::uintptr_t end = 0;
        return GuestArena::GuestArenaResidentSpan_nid_postfix(again, 2 * Block, &start, &end) && start == again && end == again + 2 * Block;
    };
    Require(runs(), "the remapped section is not one resident run");
    static_cast<void>(whole.Map(Block, Block));
    Require(resolved.load() == 2, "mapping one block of a resident run again did not store the trap elsewhere in the run");
    Require(first[Page] == Stored && TrappedBytes(first) == 0, "a trap in a demoted resident run was kept");
    Backing split(2 * Block);
    auto* run = split.Map(Block, 0);
    static_cast<void>(split.Map(Block, Block));
    std::memset(run, Fresh, Block);
    Require(GuestWriteWatchTrapReads_nid_postfix(reinterpret_cast<std::uintptr_t>(run) + Page, Page), "a page of the first run of a section was not trapped");
    static_cast<void>(split.Map(Block, Block));
    Require(resolved.load() == 2, "mapping one run of a section again stored a trap in another run of it");
    Require(TrappedBytes(run) == Page && Protection(run + Page) == PAGE_NOACCESS, "mapping one run of a section again dropped a trap in another run of it");
}

std::atomic<std::uintptr_t> failingBegin{0};
std::atomic<bool> writeBeforeFailing{false};
constexpr std::uint8_t Partial = 0x22;

void ResolveOrFail(std::uintptr_t begin, std::uintptr_t end) {
    const auto failing = failingBegin.load(std::memory_order_acquire);
    if (failing != 0 && begin < failing + Block && failing < end) {
        if (writeBeforeFailing.load(std::memory_order_acquire)) *reinterpret_cast<volatile std::uint8_t*>(begin) = Partial;
        throw std::runtime_error("the resolver failed");
    }
    Resolve(begin, end);
}

void CheckFenceFailure() {
    Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&ResolveOrFail), "cannot set the read trap resolver");
    Backing split(2 * Block);
    auto* first = split.Map(Block, 0);
    auto* second = split.Map(Block, Block);
    std::memset(first, Fresh, Block);
    std::memset(second, Fresh, Block);
    const auto firstAddress = reinterpret_cast<std::uintptr_t>(first);
    const auto secondAddress = reinterpret_cast<std::uintptr_t>(second);
    Require(GuestWriteWatchTrapReads_nid_postfix(firstAddress + Page, Page) && GuestWriteWatchTrapReads_nid_postfix(secondAddress + Page, Page), "a page of each run of the section was not trapped");
    failingBegin.store(secondAddress, std::memory_order_release);
    bool threw = false;
    try {
        static_cast<void>(split.Map(2 * Block, 0));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    failingBegin.store(0, std::memory_order_release);
    Require(threw, "a failing resolver under a section fence did not fail the mapping");
    Require(resolved.load() == 1 && first[Page] == Stored, "the fence did not store the trap in the first run before the failure");
    Require(GuestWriteWatchTrapReads_nid_postfix(firstAddress + 2 * Page, Page), "a run fenced before a failed fence could not be trapped again");
    GuestWriteWatchReleaseReads_nid_postfix(firstAddress + 2 * Page, Page);
    Require(TrappedBytes(second) == Page && Protection(second + Page) == PAGE_NOACCESS, "a failed resolution dropped or opened its trap");
    GuestWriteWatchBeginHostWrite_nid_postfix(second + Page, Page);
    GuestWriteWatchEndHostWrite_nid_postfix(second + Page, Page);
    Require(resolved.load() == 2 && second[Page] == Stored, "a host write on the thread of a failed resolution did not run the resolver again");
    Require(GuestWriteWatchTrapReads_nid_postfix(secondAddress + Page, Page), "a page could not be trapped again after a retried resolution");
    failingBegin.store(secondAddress, std::memory_order_release);
    writeBeforeFailing.store(true, std::memory_order_release);
    threw = false;
    try {
        static_cast<void>(split.Map(2 * Block, 0));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    failingBegin.store(0, std::memory_order_release);
    writeBeforeFailing.store(false, std::memory_order_release);
    Require(threw, "a failing resolver under a section fence did not fail the mapping again");
    Require(TrappedBytes(second) == Page && Protection(second + Page) == PAGE_NOACCESS, "a failed resolution left open a page its resolver had opened");
    std::uint8_t value = 0;
    std::thread reader([&] { value = static_cast<volatile std::uint8_t*>(second)[Page]; });
    reader.join();
    Require(value == Stored && second[Page + 1] == Stored && resolved.load() == 3, "a read on another thread after a failed resolution did not run the resolver again");
}

void CheckImportRefused() {
    Backing writable;
    Backing readOnly;
    auto* base = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(2 * Block, Block));
    Require(base != nullptr, "cannot reserve guest memory");
    GuestArena::GuestArenaMapDirect_nid_postfix(base, Block, writable.section, 0, PAGE_READWRITE);
    GuestArena::GuestArenaMap_nid_postfix(base + Block, Block, readOnly.section, 0, PAGE_READONLY);
    std::memset(base, Fresh, Block);
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    Require(GuestWriteWatchTrapReads_nid_postfix(address + Page, Page), "a resident read-write page was not trapped");
    Require(!GuestArena::GuestArenaBeginHostImport_nid_no_patch(base, 2 * Block), "a host import over read-only shared memory was not refused");
    Require(resolved.load() == 1 && base[Page] == Stored, "a refused host import did not store the trap over its range first");
    Require(GuestWriteWatchTrapReads_nid_postfix(address + Page, Page), "a page could not be trapped again after a refused host import");
    GuestWriteWatchReleaseReads_nid_postfix(address + Page, Page);
    GuestArena::GuestArenaReset_nid_postfix(base, 2 * Block);
    GuestArena::GuestArenaRelease_nid_postfix(base, 2 * Block);
}

void CheckAliasImport() {
    Backing backing(2 * Block);
    auto* base = backing.Map();
    std::memset(base, Fresh, 2 * Block);
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    Require(GuestWriteWatchTrapReads_nid_postfix(address + Page, Page), "a resident read-write page was not trapped");
    const auto held = GuestWriteWatchReadTrapGeneration_nid_postfix();
    bool refused = false;
    bool threw = false;
    try {
        static_cast<void>(GuestArena::GuestArenaMapAliasForImport_nid_no_patch(address, Block, &refused));
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && refused, "an import alias of part of a resident run was not refused for its bounds");
    Require(resolved.load() == 0, "a refused import alias ran the resolver");
    Require(GuestWriteWatchReadTrapGeneration_nid_postfix() != held, "a refused import alias dropped a trap without changing the generation");
    Require(TrappedBytes(base) == 0 && Protection(base + Page) == PAGE_READWRITE && base[Page] == Fresh, "a refused import alias left a dropped trap's page closed");
    Require(GuestWriteWatchTrapReads_nid_postfix(address + Page, Page), "a page was not trapped again after a refused import alias");
    const auto again = GuestWriteWatchReadTrapGeneration_nid_postfix();
    auto* alias = static_cast<std::uint8_t*>(GuestArena::GuestArenaMapAliasForImport_nid_no_patch(address, 2 * Block, &refused));
    Require(alias != nullptr && !refused, "cannot alias the whole resident run for an import");
    Require(GuestWriteWatchReadTrapGeneration_nid_postfix() != again && resolved.load() == 0, "an import alias over a trapped page did not drop its trap");
    Require(TrappedBytes(base) == 0 && alias[Page] == base[Page], "a read through an import alias saw other bytes than a read of the guest address");
    GuestArena::GuestArenaUnmapAlias_nid_postfix(alias);
}

void CheckResetWatch() {
    Region region;
    if (!GuestArena::GuestArenaWriteWatched_nid_postfix()) std::exit(77);
    void* pages[16]{};
    std::size_t count = 16;
    Require(GuestArena::GuestArenaCollectWrites_nid_postfix(region.Address(), Block, pages, &count, true), "cannot take the writes of the new range");
    region.base[Page] = 0x55;
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), Page), "a written page was not trapped");
    count = 16;
    Require(GuestArena::GuestArenaCollectWrites_nid_postfix(region.Address(), Block, pages, &count, true), "cannot collect over a trapped page");
    Require(count == 1 && pages[0] == region.base + Page, "a collect over a trapped page did not report the page written before the trap");
    Require(Protection(region.base + Page) == PAGE_NOACCESS && resolved.load() == 0, "a write watch reset opened or resolved a trapped page");
    Require(TrappedBytes(region.base) == Page, "a write watch reset dropped the trap");
    Require(region.ReadFromThread(Page) == Stored, "a read of a trapped page after a write watch reset did not see the resolver's store");
    count = 16;
    Require(GuestArena::GuestArenaCollectWrites_nid_postfix(region.Address(), Block, pages, &count, true), "cannot collect after the trap resolved");
    Require(count == 1 && pages[0] == region.base + Page, "the resolver's store into a page whose write watch was reset was not reported");
}

void CheckImport() {
    Region region;
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(1), 2 * Page), "a read-write range was not trapped");
    {
        const GuestArena::HostImportAccess access(region.base + Page, 2 * Page);
        Require(resolved.load() == 1, "a host import over a trapped range did not store it first");
        Require(Protection(region.base + Page) == PAGE_READWRITE && Protection(region.base + 2 * Page) == PAGE_READWRITE, "a host import left a trapped page closed");
        Require(region.base[Page] == Stored && region.base[3 * Page - 1] == Stored, "a host import saw bytes the trap had not stored");
        Require(!GuestWriteWatchTrapReads_nid_postfix(region.Address(2), Page), "a page under a host import was trapped");
    }
    Require(GuestWriteWatchTrapReads_nid_postfix(region.Address(2), Page), "a page was not trapped after its host import ended");
    GuestWriteWatchReleaseReads_nid_postfix(region.Address(2), Page);
    Require(resolved.load() == 1, "ending a host import ran the resolver");
}

}

int main(int argc, char** argv) {
    try {
        Require(argc == 2, "expected readfile, writefile, alias, aliasimport, doublemap, mapshared, mapfile, mapoffset, resetwatch, import, importrefused or fencefailure");
        const std::string mode = argv[1];
        Require(GuestWriteWatchSetReadTrapResolver_nid_postfix(&Resolve), "cannot set the read trap resolver");
        if (mode == "readfile") CheckReadFile();
        else if (mode == "writefile") CheckWriteFile();
        else if (mode == "alias") CheckAlias();
        else if (mode == "doublemap") CheckDoubleMap(Mapping::Direct);
        else if (mode == "mapshared") CheckDoubleMap(Mapping::Shared);
        else if (mode == "mapfile") CheckDoubleMap(Mapping::File);
        else if (mode == "mapoffset") CheckDoubleMapOffset();
        else if (mode == "aliasimport") CheckAliasImport();
        else if (mode == "resetwatch") CheckResetWatch();
        else if (mode == "import") CheckImport();
        else if (mode == "importrefused") CheckImportRefused();
        else if (mode == "fencefailure") CheckFenceFailure();
        else throw std::runtime_error("unknown mode");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
