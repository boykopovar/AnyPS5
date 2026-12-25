#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_GUESTWRITEWATCH_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_GUESTWRITEWATCH_HPP

#include <cstddef>
#include <cstdint>

namespace GuestWriteWatch {

constexpr unsigned GuestWriteTrapTitle = 0u;
constexpr unsigned GuestWriteTrapHost = 1u;

extern "C" {

bool GuestWriteWatchAvailable_nid_postfix();
const char* GuestWriteWatchUnavailableReason_nid_postfix();
void GuestWriteWatchRegister_nid_postfix(const void* pointer, std::size_t bytes);
bool GuestWriteWatchUnregister_nid_postfix(const void* pointer, std::size_t bytes, bool keepAliases = false);
bool GuestWriteWatchAlias_nid_postfix(const void* first, const void* second, std::size_t bytes);
bool GuestWriteWatchAliasRanges_nid_postfix(std::uintptr_t address, std::size_t bytes, std::uintptr_t* ranges, std::size_t capacity, std::size_t* count, std::uint64_t* stamp);
std::uint64_t GuestWriteWatchAliasSerial_nid_postfix();
std::uint64_t GuestWriteWatchLinkSerial_nid_postfix();
bool GuestWriteWatchCovers_nid_postfix(std::uintptr_t address, std::size_t bytes);
bool GuestWriteWatchOverlaps_nid_postfix(std::uintptr_t address, std::size_t bytes);
bool GuestWriteWatchHandleFault_nid_postfix(std::uintptr_t address);
bool GuestWriteWatchCollect_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context);
void GuestWriteWatchBeginHostWrite_nid_postfix(const void* pointer, std::size_t bytes);
bool GuestWriteWatchTryBeginHostWrite_nid_postfix(const void* pointer, std::size_t bytes);
void GuestWriteWatchEndHostWrite_nid_postfix(const void* pointer, std::size_t bytes);
void GuestWriteWatchBeginOwnStore_nid_postfix(std::uintptr_t address, std::size_t bytes);
void GuestWriteWatchEndOwnStore_nid_postfix(std::uintptr_t address, std::size_t bytes);
void GuestWriteWatchProtectionChanged_nid_postfix(const void* pointer, std::size_t bytes, int protection);
int GuestWriteWatchProtect_nid_postfix(void* pointer, std::size_t bytes, int protection);
int GuestWriteWatchProtection_nid_postfix(std::uintptr_t address, std::uintptr_t limit, std::uintptr_t* runEnd);
bool GuestWriteWatchCollectArmed_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context);
bool GuestWriteWatchCollectFresh_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context);
bool GuestWriteWatchSetReadTrapResolver_nid_postfix(void (*resolve)(std::uintptr_t begin, std::uintptr_t end));
void GuestWriteWatchSetReadTrapBypass_nid_postfix(bool (*bypass)());
void GuestWriteWatchSetReadTrapLock_nid_postfix(void (*acquire)(), void (*release)());
bool GuestWriteWatchTrapReads_nid_postfix(std::uintptr_t address, std::size_t bytes);
void GuestWriteWatchReadTraps_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*trapped)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context);
bool GuestWriteWatchResolveReadTrapsLater_nid_postfix(std::uintptr_t address, std::size_t bytes);
void GuestWriteWatchReleaseReads_nid_postfix(std::uintptr_t address, std::size_t bytes);
void GuestWriteWatchRearmReadTraps_nid_postfix();
std::uint64_t GuestWriteWatchReadTrapGeneration_nid_postfix();
bool GuestWriteWatchAwaitsReadTrap_nid_postfix(std::uint64_t thread);
bool GuestWriteWatchBeginUntrappedAccess_nid_postfix(const void* pointer, std::size_t bytes);
void GuestWriteWatchEndUntrappedAccess_nid_postfix(const void* pointer, std::size_t bytes);
bool GuestWriteWatchWriteTrapsAvailable_nid_postfix();
std::size_t GuestWriteWatchArmWrites_nid_postfix(std::uintptr_t address, std::size_t bytes);
bool GuestWriteWatchWritesArmed_nid_postfix(std::uintptr_t address, std::size_t bytes);
void GuestWriteWatchDisarmWrites_nid_postfix(std::uintptr_t address, std::size_t bytes);
void GuestWriteWatchOpenWriteTraps_nid_postfix(std::uintptr_t address, std::size_t bytes);
void GuestWriteWatchSetWriteTrapSink_nid_postfix(void (*sink)(std::uintptr_t begin, std::uintptr_t end, unsigned reason));
void GuestWriteWatchWriteTrapCounts_nid_postfix(std::uint64_t* fired, std::uint64_t* nanoseconds, std::uint64_t* armedPages, std::uint64_t* hostOpened, std::uint64_t* rearms);
bool GuestWriteWatchWriteTrapsActive_nid_no_patch();
std::uint64_t GuestWriteWatchWriteTrapChanges_nid_no_patch();
std::uintptr_t GuestWriteWatchWriteTrapExtent_nid_no_patch(std::uintptr_t address, std::uintptr_t limit, bool* armed);
int GuestWriteWatchBeginQuietWrite_nid_no_patch(const void* pointer, std::size_t bytes);
void GuestWriteWatchEndQuietWrite_nid_no_patch(int slot);
void GuestWriteWatchWriteTrapState_nid_no_patch(bool* installed, bool* everArmed, std::size_t* registered, std::size_t* quiet);

}

}

#endif
