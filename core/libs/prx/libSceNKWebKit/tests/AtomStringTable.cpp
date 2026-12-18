#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>
#include <type_traits>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

namespace {

using NKWebKit::WtfAbi::AtomStringTable;
using NKWebKit::WtfAbi::AtomStringTableDeletedCountOffset;
using NKWebKit::WtfAbi::AtomStringTableKeyCountOffset;
using NKWebKit::WtfAbi::AtomStringTableMetadataSize;
using NKWebKit::WtfAbi::AtomStringTableSizeMaskOffset;
using NKWebKit::WtfAbi::AtomStringTableSizeOffset;
using NKWebKit::WtfAbi::PackedStringImplPtr;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringImpl;

using DestructorFn = void (APS5_VABI *)(AtomStringTable*);
static_assert(std::is_same_v<decltype(&_ZN3WTF15AtomStringTableD1Ev), DestructorFn>);
static_assert(std::is_same_v<decltype(&_ZN3WTF15AtomStringTableD2Ev), DestructorFn>);
static_assert(sizeof(AtomStringTable) == 8);
static_assert(sizeof(PackedStringImplPtr) == 6);

constexpr unsigned kStringKindIsAtomFlag = 1u << 4;
constexpr unsigned kStringKindIsSymbolFlag = 1u << 5;
constexpr unsigned kStaticRefCountFlag = 1u;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "AtomStringTable check failed at line %u\n", location.line());
        std::abort();
    }
}

template<class Function>
void RequireThrows(Function function) {
    bool threw = false;
    try {
        function();
    } catch (const std::exception&) {
        threw = true;
    }
    Require(threw);
}

struct GuardedTable {
    std::uint64_t before = 0x1122334455667788ULL;
    AtomStringTable table{};
    std::uint64_t after = 0x8877665544332211ULL;

    void CheckGuards() const {
        Require(before == 0x1122334455667788ULL && after == 0x8877665544332211ULL);
    }
};

PackedStringImplPtr EncodePackedPtr(const void* ptr) {
    PackedStringImplPtr encoded{};
    const auto value = reinterpret_cast<std::uintptr_t>(ptr);
    std::memcpy(encoded.storage.data(), &value, sizeof(encoded.storage));
    return encoded;
}

PackedStringImplPtr* AllocateHashTable(unsigned tableSize, unsigned keyCount, unsigned deletedCount) {
    const std::size_t totalBytes = AtomStringTableMetadataSize + std::size_t{tableSize} * sizeof(PackedStringImplPtr);
    auto* raw = static_cast<unsigned char*>(_ZN3WTF16fastZeroedMallocEm(totalBytes));
    Require(raw != nullptr);
    auto* table = reinterpret_cast<PackedStringImplPtr*>(raw + AtomStringTableMetadataSize);
    auto* metadata = reinterpret_cast<unsigned*>(table);
    metadata[AtomStringTableSizeOffset] = tableSize;
    metadata[AtomStringTableSizeMaskOffset] = tableSize ? tableSize - 1u : 0u;
    metadata[AtomStringTableKeyCountOffset] = keyCount;
    metadata[AtomStringTableDeletedCountOffset] = deletedCount;
    return table;
}

unsigned char* MapGuardedPage() {
#ifdef _WIN32
    void* pages = VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    Require(pages != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(static_cast<unsigned char*>(pages) + 4096, 4096, PAGE_NOACCESS, &previous) != 0);
#else
    void* pages = mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(pages != MAP_FAILED);
    Require(mprotect(static_cast<unsigned char*>(pages) + 4096, 4096, PROT_NONE) == 0);
#endif
    return static_cast<unsigned char*>(pages);
}

void ProtectReadOnly(void* page) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READONLY, &previous) != 0);
#else
    Require(mprotect(page, 4096, PROT_READ) == 0);
#endif
}

void ProtectReadWrite(void* page) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(page, 4096, PAGE_READWRITE, &previous) != 0);
#else
    Require(mprotect(page, 4096, PROT_READ | PROT_WRITE) == 0);
#endif
}

void UnmapPages(void* pages) {
#ifdef _WIN32
    Require(VirtualFree(pages, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(pages, 8192) == 0);
#endif
}

void TestNullTable() {
    for (auto destroy : {&_ZN3WTF15AtomStringTableD1Ev, &_ZN3WTF15AtomStringTableD2Ev}) {
        GuardedTable guarded;
        guarded.table.table = nullptr;
        destroy(&guarded.table);
        guarded.CheckGuards();
        Require(guarded.table.table == nullptr);
    }
    std::printf("AtomStringTable: null table handled cleanly\n");
}

void TestEmptyAllocatedTable() {
    for (auto destroy : {&_ZN3WTF15AtomStringTableD1Ev, &_ZN3WTF15AtomStringTableD2Ev}) {
        GuardedTable guarded;
        guarded.table.table = AllocateHashTable(8, 0, 2);
        guarded.table.table[1] = EncodePackedPtr(reinterpret_cast<const void*>(std::uintptr_t{1}));
        guarded.table.table[5] = EncodePackedPtr(reinterpret_cast<const void*>(std::uintptr_t{0xBAD0ULL}));
        destroy(&guarded.table);
        guarded.CheckGuards();
    }
    std::printf("AtomStringTable: empty allocated table freed without reading entries\n");
}

void TestClearsAtomFlagsOnLiveEntries() {
    for (auto destroy : {&_ZN3WTF15AtomStringTableD1Ev, &_ZN3WTF15AtomStringTableD2Ev}) {
        const unsigned char text8[] = "atom_key";
        const char16_t text16[] = u"atom_\u03c0";
        String first = _ZN3WTF10StringImpl6createEPKhj(text8, 8);
        String second = _ZN3WTF10StringImpl6createEPKDsj(text16, 6);
        String nonAtom = _ZN3WTF10StringImpl6createEPKhj(text8, 4);

        const unsigned firstOriginalFlags = first.impl->hashAndFlags | 0x12340000u | 8u;
        const unsigned secondOriginalFlags = second.impl->hashAndFlags | 0x00AB0000u | 8u;
        const unsigned nonAtomOriginalFlags = (nonAtom.impl->hashAndFlags & ~kStringKindIsAtomFlag) | 0x00CD0000u;

        first.impl->hashAndFlags = firstOriginalFlags | kStringKindIsAtomFlag;
        second.impl->hashAndFlags = secondOriginalFlags | kStringKindIsAtomFlag;
        nonAtom.impl->hashAndFlags = nonAtomOriginalFlags;

        const unsigned firstRefBefore = first.impl->refCount;
        const unsigned secondRefBefore = second.impl->refCount;
        const unsigned nonAtomRefBefore = nonAtom.impl->refCount;

        GuardedTable guarded;
        guarded.table.table = AllocateHashTable(16, 3, 2);
        guarded.table.table[0] = EncodePackedPtr(reinterpret_cast<const void*>(std::uintptr_t{1}));
        guarded.table.table[2] = EncodePackedPtr(first.impl);
        guarded.table.table[7] = EncodePackedPtr(reinterpret_cast<const void*>(std::uintptr_t{1}));
        guarded.table.table[9] = EncodePackedPtr(second.impl);
        guarded.table.table[14] = EncodePackedPtr(nonAtom.impl);

        destroy(&guarded.table);
        guarded.CheckGuards();

        Require(first.impl->hashAndFlags == (firstOriginalFlags & ~kStringKindIsAtomFlag));
        Require(second.impl->hashAndFlags == (secondOriginalFlags & ~kStringKindIsAtomFlag));
        Require(nonAtom.impl->hashAndFlags == nonAtomOriginalFlags);
        Require(first.impl->refCount == firstRefBefore);
        Require(second.impl->refCount == secondRefBefore);
        Require(nonAtom.impl->refCount == nonAtomRefBefore);
        Require(std::memcmp(first.impl->data, text8, 8) == 0);
        Require(std::memcmp(second.impl->data, text16, 6 * sizeof(char16_t)) == 0);
    }
    std::printf("AtomStringTable: clears isAtom flag on live entries and skips empty/deleted slots\n");
}

void TestErrorHandlingAndGuestMemorySafety() {
    for (auto destroy : {&_ZN3WTF15AtomStringTableD1Ev, &_ZN3WTF15AtomStringTableD2Ev}) {
        RequireThrows([&] { destroy(nullptr); });
        RequireThrows([&] { destroy(reinterpret_cast<AtomStringTable*>(0x10)); });

        AtomStringTable underflow{};
        underflow.table = reinterpret_cast<PackedStringImplPtr*>(8);
        RequireThrows([&] { destroy(&underflow); });

        AtomStringTable zeroSizeNonEmpty{};
        zeroSizeNonEmpty.table = AllocateHashTable(0, 1, 0);
        RequireThrows([&] { destroy(&zeroSizeNonEmpty); });
        _ZN3WTF8fastFreeEPv(reinterpret_cast<unsigned char*>(zeroSizeNonEmpty.table) - AtomStringTableMetadataSize);
    }

    unsigned char* page = MapGuardedPage();
    auto* guardedSelf = reinterpret_cast<AtomStringTable*>(page + 4096 - 4);
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(guardedSelf); });

    auto* guardedMetaTable = reinterpret_cast<PackedStringImplPtr*>(page + 4096 + 8);
    AtomStringTable badMeta{guardedMetaTable};
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&badMeta); });

    auto* liveImpl = reinterpret_cast<StringImpl*>(page);
    liveImpl->refCount = 2u;
    liveImpl->length = 3u;
    liveImpl->data = nullptr;
    liveImpl->hashAndFlags = kStringKindIsAtomFlag | 4u;

    AtomStringTable readOnlyEntryTable{};
    readOnlyEntryTable.table = AllocateHashTable(8, 1, 0);
    readOnlyEntryTable.table[3] = EncodePackedPtr(liveImpl);
    ProtectReadOnly(page);
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&readOnlyEntryTable); });
    Require((liveImpl->hashAndFlags & kStringKindIsAtomFlag) != 0);
    ProtectReadWrite(page);

    liveImpl->refCount = 2u | kStaticRefCountFlag;
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&readOnlyEntryTable); });

    liveImpl->refCount = 2u;
    liveImpl->hashAndFlags = kStringKindIsSymbolFlag | kStringKindIsAtomFlag;
    RequireThrows([&] { _ZN3WTF15AtomStringTableD2Ev(&readOnlyEntryTable); });
    Require((liveImpl->hashAndFlags & kStringKindIsAtomFlag) != 0);

    auto* unreadableImpl = reinterpret_cast<StringImpl*>(page + 4096 - 8);
    readOnlyEntryTable.table[3] = EncodePackedPtr(unreadableImpl);
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&readOnlyEntryTable); });

    auto* meta = reinterpret_cast<unsigned*>(readOnlyEntryTable.table);
    meta[AtomStringTableSizeOffset] = 0xFFFFFFFFu;
    meta[AtomStringTableSizeMaskOffset] = 0xFFFFFFFEu;
    meta[AtomStringTableKeyCountOffset] = 1u;
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&readOnlyEntryTable); });

    meta[AtomStringTableSizeOffset] = 8u;
    meta[AtomStringTableSizeMaskOffset] = 7u;
    meta[AtomStringTableKeyCountOffset] = 9u;
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&readOnlyEntryTable); });

    meta[AtomStringTableKeyCountOffset] = 2u;
    meta[AtomStringTableDeletedCountOffset] = 7u;
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&readOnlyEntryTable); });

    meta[AtomStringTableSizeOffset] = 6u;
    meta[AtomStringTableSizeMaskOffset] = 5u;
    meta[AtomStringTableKeyCountOffset] = 1u;
    meta[AtomStringTableDeletedCountOffset] = 0u;
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&readOnlyEntryTable); });

    meta[AtomStringTableSizeOffset] = 8u;
    meta[AtomStringTableSizeMaskOffset] = 6u;
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&readOnlyEntryTable); });

    meta[AtomStringTableSizeOffset] = 16u;
    meta[AtomStringTableSizeMaskOffset] = 15u;
    meta[AtomStringTableKeyCountOffset] = 0u;
    meta[AtomStringTableDeletedCountOffset] = 0u;
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&readOnlyEntryTable); });

    liveImpl->hashAndFlags = kStringKindIsAtomFlag | 4u;
    readOnlyEntryTable.table[3] = EncodePackedPtr(liveImpl);
    readOnlyEntryTable.table[4] = EncodePackedPtr(liveImpl);
    meta[AtomStringTableSizeOffset] = 8u;
    meta[AtomStringTableSizeMaskOffset] = 7u;
    meta[AtomStringTableKeyCountOffset] = 1u;
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&readOnlyEntryTable); });
    Require((liveImpl->hashAndFlags & kStringKindIsAtomFlag) != 0);

    auto* forgedTable = reinterpret_cast<PackedStringImplPtr*>(page + 64 + AtomStringTableMetadataSize);
    auto* forgedMeta = reinterpret_cast<unsigned*>(forgedTable);
    forgedMeta[AtomStringTableSizeOffset] = 8u;
    forgedMeta[AtomStringTableSizeMaskOffset] = 7u;
    forgedMeta[AtomStringTableKeyCountOffset] = 0u;
    forgedMeta[AtomStringTableDeletedCountOffset] = 0u;
    AtomStringTable forged{forgedTable};
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&forged); });

    struct ForgedAllocationHeader {
        const void* raw;
        std::size_t size;
    };
    static_assert(sizeof(ForgedAllocationHeader) == 16);
    auto* forgedHeader = reinterpret_cast<ForgedAllocationHeader*>(page + 48);
    forgedHeader->raw = page + 48;
    forgedHeader->size = 64;
    forgedMeta[AtomStringTableSizeOffset] = 8u;
    forgedMeta[AtomStringTableSizeMaskOffset] = 7u;
    forgedMeta[AtomStringTableKeyCountOffset] = 0u;
    forgedMeta[AtomStringTableDeletedCountOffset] = 0u;
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&forged); });
    RequireThrows([&] { _ZN3WTF15AtomStringTableD2Ev(&forged); });

    auto* realBuffer = static_cast<unsigned char*>(_ZN3WTF16fastZeroedMallocEm(256));
    Require(realBuffer != nullptr);
    auto* interiorHeader = reinterpret_cast<ForgedAllocationHeader*>(realBuffer + 48);
    interiorHeader->raw = realBuffer + 48;
    interiorHeader->size = 64;
    auto* interiorTable = reinterpret_cast<PackedStringImplPtr*>(realBuffer + 64 + AtomStringTableMetadataSize);
    auto* interiorMeta = reinterpret_cast<unsigned*>(interiorTable);
    interiorMeta[AtomStringTableSizeOffset] = 8u;
    interiorMeta[AtomStringTableSizeMaskOffset] = 7u;
    interiorMeta[AtomStringTableKeyCountOffset] = 0u;
    interiorMeta[AtomStringTableDeletedCountOffset] = 0u;
    AtomStringTable interiorForged{interiorTable};
    RequireThrows([&] { _ZN3WTF15AtomStringTableD1Ev(&interiorForged); });
    RequireThrows([&] { _ZN3WTF15AtomStringTableD2Ev(&interiorForged); });
    _ZN3WTF8fastFreeEPv(realBuffer);

    _ZN3WTF8fastFreeEPv(reinterpret_cast<unsigned char*>(readOnlyEntryTable.table) - AtomStringTableMetadataSize);
    UnmapPages(page);
    std::printf("AtomStringTable: invalid pointers, metadata, and protected guest memory throw safely\n");
}

}  // namespace

int main() {
    const auto beforeNotImplemented = NotImplementedCalls_nid_no_patch();
    TestNullTable();
    TestEmptyAllocatedTable();
    TestClearsAtomFlagsOnLiveEntries();
    TestErrorHandlingAndGuestMemorySafety();
    Require(NotImplementedCalls_nid_no_patch() == beforeNotImplemented);
}
