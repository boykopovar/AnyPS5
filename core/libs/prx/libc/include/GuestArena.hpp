#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_GUESTARENA_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_GUESTARENA_HPP

#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>

#ifdef _WIN32
struct _EXCEPTION_POINTERS;
struct _MEMORY_BASIC_INFORMATION;
#endif

namespace GuestArena {

namespace Hooks {

inline std::atomic<void (*)(std::uintptr_t, std::size_t)> hostWriteHook{nullptr};

inline void PrepareHostWrite(const void* pointer, std::size_t bytes) {
    const auto hook = hostWriteHook.load(std::memory_order_acquire);
    if (hook == nullptr || bytes == 0) return;
    const int saved = errno;
    hook(reinterpret_cast<std::uintptr_t>(pointer), bytes);
    errno = saved;
}

}

#ifdef ANYPS5_ENABLE_ASAN
inline constexpr std::uintptr_t GuestAddressOffset = 0x0000100000000000ull;
#else
inline constexpr std::uintptr_t GuestAddressOffset = 0;
#endif

#ifdef ANYPS5_ENABLE_TSAN
inline constexpr std::uintptr_t MapperWindowStart = 0x00007E8000000000ull;
#else
inline constexpr std::uintptr_t MapperWindowStart = 0x0000080000000000ull + GuestAddressOffset;
#endif
inline constexpr std::size_t MapperWindowBytes = std::size_t{512} << 30;

#ifndef _WIN32
using SharedBackingResolver = bool (*)(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* offset);
using SharedBackingWriter = bool (*)(std::uintptr_t address, const void* source, std::size_t bytes);
using SharedBackingHostFallback = bool (*)(std::uintptr_t address, std::size_t bytes);
struct SharedBackingRun {
    std::uint64_t offset;
    std::size_t bytes;
};
using SharedBackingRunsResolver = bool (*)(std::uintptr_t address, std::size_t bytes, int* file, SharedBackingRun* runs, std::size_t capacity, std::size_t* count);
#endif

extern "C" {

bool GuestArenaAvailable_nid_postfix();
bool GuestArenaContains_nid_postfix(const void* pointer, std::size_t bytes);
void* GuestArenaAllocate_nid_postfix(std::size_t bytes, std::size_t alignment);
void* GuestArenaAllocateAtOrAbove_nid_postfix(std::uintptr_t hint, std::size_t bytes, std::size_t alignment);
void* GuestArenaAllocateFromHint_nid_postfix(std::uintptr_t hint, std::size_t bytes, std::size_t alignment);
std::uintptr_t GuestArenaHighestFree_nid_no_patch(std::size_t bytes, std::size_t alignment);
bool GuestArenaNextUsed_nid_no_patch(std::uintptr_t address, std::uintptr_t* start, std::uintptr_t* end);
bool GuestArenaOverlapsSystemReserved_nid_no_patch(std::uintptr_t start, std::size_t bytes);
void GuestArenaMarkUsed_nid_postfix(const void* pointer, std::size_t bytes);
void GuestArenaRelease_nid_postfix(const void* pointer, std::size_t bytes);
// The reserved range, and whether it was reserved with page write watching (Windows MEM_WRITE_WATCH).
void GuestArenaRange_nid_postfix(std::uintptr_t* base, std::size_t* bytes);
bool GuestArenaWriteWatched_nid_postfix();
void GuestArenaMapperWindow_nid_no_patch(std::uintptr_t* base, std::size_t* bytes, int* error);
bool GuestArenaMapperOnly_nid_no_patch(const void* pointer, std::size_t bytes);
void GuestArenaBeginMapperAccess_nid_no_patch();
void GuestArenaEndMapperAccess_nid_no_patch();
void GuestArenaRequireMapperAccess_nid_no_patch(const void* pointer, std::size_t bytes);
bool GuestArenaFixedTarget_nid_no_patch(const void* pointer, std::size_t bytes);
void GuestArenaSetProtection_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uint32_t protection);
void GuestArenaCommit_nid_postfix(void* pointer, std::size_t bytes, std::uint32_t protection, std::size_t granule);
void GuestArenaReset_nid_postfix(void* pointer, std::size_t bytes);
void GuestArenaSetAccessObserver_nid_postfix(void (*callback)(std::uintptr_t address, std::size_t bytes));
#ifdef _WIN32
bool GuestArenaHandleWrite_nid_postfix(std::uintptr_t address);
bool GuestArenaHandleRead_nid_postfix(std::uintptr_t address);
bool GuestArenaQuerySettled_nid_no_patch(std::uintptr_t address, _MEMORY_BASIC_INFORMATION* memory);
bool GuestArenaReadSettled_nid_no_patch(std::uintptr_t source, void* destination, std::size_t bytes);
bool GuestArenaCopyOwned_nid_no_patch(std::uintptr_t source, void* destination, std::size_t bytes);
bool GuestArenaCopyGuarded_nid_no_patch(std::uintptr_t source, void* destination, std::size_t bytes);
bool GuestArenaCompareOwned_nid_no_patch(std::uintptr_t source, const void* expected, std::size_t bytes, bool* equal);
bool GuestArenaOwned_nid_no_patch(std::uintptr_t source, std::size_t bytes);
bool GuestArenaDigestGuarded_nid_no_patch(std::uintptr_t source, std::uint64_t* lanes, std::size_t bytes);
bool GuestArenaRecoverRead_nid_no_patch(_EXCEPTION_POINTERS* exception);
bool GuestArenaStoreOwned_nid_no_patch(std::uintptr_t destination, const void* source, std::size_t bytes);
bool GuestArenaStoreGuarded_nid_no_patch(std::uintptr_t destination, const void* source, std::size_t bytes);
bool GuestArenaRecoverWrite_nid_no_patch(_EXCEPTION_POINTERS* exception);
void GuestArenaPinWritable_nid_postfix(const void* pointer, std::size_t bytes);
void GuestArenaUnpinWritable_nid_postfix(const void* pointer, std::size_t bytes);
bool GuestArenaProtection_nid_postfix(std::uintptr_t address, std::uint32_t* protection);
void GuestArenaOpenWriteNotices_nid_no_patch(std::uintptr_t first, std::uintptr_t end);
bool GuestArenaPrivateBlocksArmed_nid_no_patch();
bool GuestArenaCollectWrites_nid_postfix(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool clear);
bool GuestArenaCollectArmedWrites_nid_postfix(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool clear);
bool GuestArenaCollectFreshWrites_nid_postfix(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count, bool clear);
bool GuestArenaHostRegionOverlaps_nid_postfix(std::uintptr_t address, std::size_t bytes);
std::size_t GuestArenaHostRegions_nid_no_patch(std::uintptr_t* regions, std::size_t capacity);
bool GuestArenaHostRegionIndexActive_nid_no_patch();
std::uint64_t GuestArenaCommitGeneration_nid_postfix();
void GuestArenaSetPrivateMappingObserver_nid_postfix(void (*callback)(std::uintptr_t address, std::size_t bytes, std::uint64_t generation));
void GuestArenaMap_nid_postfix(void* pointer, std::size_t bytes, void* section, std::uint64_t offset, std::uint32_t protection);
void GuestArenaMapDirect_nid_postfix(void* pointer, std::size_t bytes, void* section, std::uint64_t offset, std::uint32_t protection);
void GuestArenaMapZero_nid_postfix(void* pointer, std::size_t bytes);
void GuestArenaMapFile_nid_postfix(void* pointer, std::size_t bytes, void* section, std::uint64_t offset, std::uint32_t protection, std::uint32_t viewProtection, std::size_t sectionBytes);
void* GuestArenaMapAlias_nid_postfix(std::uintptr_t address, std::size_t bytes);
void* GuestArenaMapAliasForImport_nid_no_patch(std::uintptr_t address, std::size_t bytes, bool* boundsRefused);
void GuestArenaUnmapAlias_nid_postfix(void* alias);
bool GuestArenaResidentSpan_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uintptr_t* start, std::uintptr_t* end);
void GuestArenaCompareWhenShared_nid_no_patch(std::uintptr_t address, std::size_t bytes);
void GuestArenaSetArmResident_nid_no_patch(bool on);
void GuestArenaCompareResidentWhenShared_nid_no_patch(std::uintptr_t address, std::size_t bytes);
void GuestArenaCollectWritesSkippingRefused_nid_no_patch(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count);
void GuestArenaComparedPages_nid_no_patch(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count);
void GuestArenaTakeUnreportedPages_nid_no_patch(std::uintptr_t address, std::size_t bytes, void** pages, std::size_t* count);
void GuestArenaKnownZero_nid_no_patch(std::uintptr_t address, std::size_t bytes, void (*zero)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context);
void GuestArenaForgetKnownZero_nid_no_patch(std::uintptr_t address, std::size_t bytes);
std::uint64_t GuestArenaKnownZeroMarks_nid_no_patch();
void GuestArenaForgetSection_nid_postfix(void* section);
bool GuestArenaBeginHostImport_nid_no_patch(void* pointer, std::size_t bytes);
void GuestArenaEndHostImport_nid_no_patch(void* pointer, std::size_t bytes);
bool GuestArenaBeginPointerImport_nid_no_patch(const void* pointer, std::size_t bytes);
void GuestArenaEndPointerImport_nid_no_patch(const void* pointer, std::size_t bytes);
bool GuestArenaHostStoresOverlap_nid_no_patch(const void* pointer, std::size_t bytes);
std::uint64_t GuestArenaReplacements_nid_no_patch();
bool GuestArenaReplacedSince_nid_no_patch(std::uint64_t replacements);
bool GuestArenaForgetReusableSection_nid_no_patch(void* section);
#else
void GuestArenaSetSharedBacking_nid_postfix(SharedBackingResolver resolver);
void GuestArenaSetSharedBackingWriter_nid_no_patch(SharedBackingWriter writer);
bool GuestArenaWriteSharedBacking_nid_no_patch(std::uintptr_t address, const void* source, std::size_t bytes);
bool GuestArenaSharedBacking_nid_postfix(std::uintptr_t address, std::size_t bytes, int* file, std::uint64_t* offset);
void GuestArenaSetSharedBackingRuns_nid_postfix(SharedBackingRunsResolver resolver);
bool GuestArenaSharedBackingRuns_nid_postfix(std::uintptr_t address, std::size_t bytes, int* file, SharedBackingRun* runs, std::size_t capacity, std::size_t* count);
void GuestArenaSetSharedBackingHostFallback_nid_no_patch(SharedBackingHostFallback fallback);
bool GuestArenaSharedBackingHostFallback_nid_no_patch(std::uintptr_t address, std::size_t bytes);
bool GuestArenaOverlapsHostRegion_nid_no_patch(std::uintptr_t address, std::size_t bytes);
void GuestArenaReleaseHostRegion_nid_no_patch(const void* pointer, std::size_t bytes);
#endif
bool GuestArenaArmOwned_nid_no_patch(std::uintptr_t address, std::size_t bytes, std::uint64_t* words, std::size_t count, unsigned flags);
bool GuestArenaOwnedUnchanged_nid_no_patch(std::uintptr_t address, std::size_t bytes, const std::uint64_t* words, std::size_t count);
bool GuestArenaBeginHostWrite_nid_postfix(void* pointer, std::size_t bytes);
bool GuestArenaTryBeginHostWrite_nid_no_patch(void* pointer, std::size_t bytes);
void GuestArenaEndHostWrite_nid_postfix(void* pointer, std::size_t bytes);
void GuestArenaSetHostWriteHook_nid_no_patch(void (*hook)(std::uintptr_t address, std::size_t bytes));
void GuestArenaSetHostReadHook_nid_no_patch(void (*hook)(std::uintptr_t address, std::size_t bytes));
void GuestArenaSetArmGate_nid_no_patch(bool (*gate)());
bool GuestArenaArmsUnderImports_nid_no_patch();
void GuestArenaSetWriteSink_nid_no_patch(void (*sink)(std::uintptr_t begin, std::uintptr_t end) noexcept);
bool GuestArenaCanArmWriteNotices_nid_no_patch(std::uintptr_t address, std::size_t bytes);
bool GuestArenaArmWriteNotices_nid_no_patch(std::uintptr_t address, std::size_t bytes);
bool GuestArenaWriteNoticesArmed_nid_no_patch(std::uintptr_t address, std::size_t bytes);
void GuestArenaHoldArming_nid_no_patch(std::uintptr_t address, std::size_t bytes);
void GuestArenaReleaseArming_nid_no_patch(std::uintptr_t address, std::size_t bytes);
bool GuestArenaArmingHeld_nid_no_patch(std::uintptr_t address, std::size_t bytes);
enum class ArmingOutlook : std::uint8_t { Never, Now, AfterUse };
ArmingOutlook GuestArenaArmingOutlook_nid_no_patch(std::uintptr_t address, std::size_t bytes);
using ArmingEndSink = void (*)(std::uintptr_t begin, std::uintptr_t end) noexcept;
ArmingEndSink GuestArenaSetArmingEndSink_nid_no_patch(ArmingEndSink sink);
void GuestArenaAwaitArmingEnds_nid_no_patch(std::ptrdiff_t change);
std::uint64_t GuestArenaArmingReleases_nid_no_patch();
std::uint64_t GuestArenaWriteNoticePages_nid_no_patch();
void GuestArenaPrepareHostRead_nid_no_patch(const void* pointer, std::size_t bytes);
std::uint64_t GuestArenaBeginWrite_nid_no_patch(std::uintptr_t address, std::size_t bytes, bool hostWrite, bool* ranged) noexcept;
void GuestArenaEndWrite_nid_no_patch(std::uint64_t token) noexcept;
void GuestArenaSetOpenWriteHook_nid_no_patch(void (*hook)());
bool GuestArenaNoteStore_nid_no_patch(std::uintptr_t address, std::size_t bytes);
void GuestArenaNoteStoreAnywhere_nid_no_patch();
std::uint64_t GuestArenaWriteSerial_nid_no_patch();
int GuestArenaWrittenOverSince_nid_no_patch(std::uint64_t since, std::uint64_t now, std::uintptr_t begin, std::uintptr_t end);
bool GuestArenaWriteOpenOver_nid_no_patch(std::uintptr_t begin, std::uintptr_t end);
void GuestArenaWriteLogCounts_nid_no_patch(std::uint64_t* hostWrites, std::uint64_t* hostWritesAnywhere, std::uint64_t* aliased);
bool GuestArenaAliasRanges_nid_no_patch(std::uintptr_t address, std::size_t bytes, std::uintptr_t* ranges, std::size_t capacity, std::size_t* count, std::uint64_t* stamp = nullptr);
std::uint64_t GuestArenaAliasSerial_nid_no_patch();

}

enum WrittenOver : int { NotWritten = 0, StoreOver = 1, StoreAnywhere = 2, HostWriteOver = 3, HostWriteAnywhere = 4 };

class HostWrite {
public:
    struct TryTag {};
    static constexpr TryTag Try{};
    HostWrite(void* pointer, std::size_t bytes) : pointer(pointer), bytes(bytes), open(GuestArenaBeginHostWrite_nid_postfix(pointer, bytes)), token(open ? GuestArenaBeginWrite_nid_no_patch(reinterpret_cast<std::uintptr_t>(pointer), bytes, true, nullptr) : 0) {}
    HostWrite(void* pointer, std::size_t bytes, TryTag) : pointer(pointer), bytes(bytes), open(GuestArenaTryBeginHostWrite_nid_no_patch(pointer, bytes)), token(open ? GuestArenaBeginWrite_nid_no_patch(reinterpret_cast<std::uintptr_t>(pointer), bytes, true, nullptr) : 0) {}
    ~HostWrite() {
        if (open) GuestArenaEndHostWrite_nid_postfix(pointer, bytes);
        GuestArenaEndWrite_nid_no_patch(token);
    }
    HostWrite(const HostWrite&) = delete;
    HostWrite& operator=(const HostWrite&) = delete;
    bool Open() const { return open; }

private:
    void* pointer;
    std::size_t bytes;
    bool open;
    std::uint64_t token;
};

#ifdef _WIN32
inline bool HostRefusedBuffer(unsigned long error) {
    constexpr unsigned long NoAccess = 998;
    constexpr unsigned long InvalidUserBuffer = 1784;
    return error == NoAccess || error == InvalidUserBuffer;
}

template <typename TTransfer>
void RetryWhileReplaced(TTransfer refused) {
    const int error = errno;
    for (;;) {
        const auto replacements = GuestArenaReplacements_nid_no_patch();
        if (!refused() || !GuestArenaReplacedSince_nid_no_patch(replacements)) return;
        errno = error;
    }
}
#endif

class MapperAccess {
public:
    MapperAccess() { GuestArenaBeginMapperAccess_nid_no_patch(); }
    ~MapperAccess() { GuestArenaEndMapperAccess_nid_no_patch(); }
    MapperAccess(const MapperAccess&) = delete;
    MapperAccess& operator=(const MapperAccess&) = delete;
};

#ifdef _WIN32
class HostImportAccess {
public:
    HostImportAccess(void* pointer, std::size_t bytes) : pointer(pointer), bytes(bytes), open(GuestArenaBeginHostImport_nid_no_patch(pointer, bytes)) {}
    ~HostImportAccess() {
        if (open) GuestArenaEndHostImport_nid_no_patch(pointer, bytes);
    }
    HostImportAccess(const HostImportAccess&) = delete;
    HostImportAccess& operator=(const HostImportAccess&) = delete;

private:
    void* pointer;
    std::size_t bytes;
    bool open;
};

class PointerImportWindow {
public:
    PointerImportWindow(const void* pointer, std::size_t bytes) : pointer(pointer), bytes(bytes), open(GuestArenaBeginPointerImport_nid_no_patch(pointer, bytes)) {}
    ~PointerImportWindow() {
        if (open) GuestArenaEndPointerImport_nid_no_patch(pointer, bytes);
    }
    PointerImportWindow(const PointerImportWindow&) = delete;
    PointerImportWindow& operator=(const PointerImportWindow&) = delete;
    bool Open() const { return open; }

private:
    const void* pointer;
    std::size_t bytes;
    bool open;
};
#endif

}

#endif
