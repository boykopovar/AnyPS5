#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_GUESTWRITEWATCH_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_GUESTWRITEWATCH_HPP

#include <cstddef>
#include <cstdint>

namespace GuestWriteWatch {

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
bool GuestWriteWatchBeginPublication_nid_no_patch(std::uintptr_t address, std::size_t bytes);
void GuestWriteWatchEndPublication_nid_no_patch();
std::uint64_t GuestWriteWatchPublicationGeneration_nid_postfix();
void GuestWriteWatchSetPublicationInvalidator_nid_postfix(void (*callback)(std::uintptr_t address, std::size_t bytes));
bool GuestWriteWatchHandleFault_nid_postfix(std::uintptr_t address, bool write);
bool GuestWriteWatchCollect_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context);
bool GuestWriteWatchCollectReporting_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void (*unreached)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context);
bool GuestWriteWatchBeginHostWrite_nid_postfix(const void* pointer, std::size_t bytes);
bool GuestWriteWatchTryBeginHostWrite_nid_postfix(const void* pointer, std::size_t bytes);
void GuestWriteWatchEndHostWrite_nid_postfix(const void* pointer, std::size_t bytes);
void GuestWriteWatchBeginOwnStore_nid_postfix(std::uintptr_t address, std::size_t bytes);
void GuestWriteWatchEndOwnStore_nid_postfix(std::uintptr_t address, std::size_t bytes);
void GuestWriteWatchProtectionChanged_nid_postfix(const void* pointer, std::size_t bytes, int protection);
int GuestWriteWatchProtect_nid_postfix(void* pointer, std::size_t bytes, int protection);
int GuestWriteWatchProtection_nid_postfix(std::uintptr_t address, std::uintptr_t limit, std::uintptr_t* runEnd);
bool GuestWriteWatchCollectArmed_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context);
bool GuestWriteWatchCollectArmedReporting_nid_postfix(std::uintptr_t address, std::size_t bytes, void (*written)(void* context, std::uintptr_t begin, std::uintptr_t end), void (*unreached)(void* context, std::uintptr_t begin, std::uintptr_t end), void* context);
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
void GuestWriteWatchSetWriteSink_nid_no_patch(void (*sink)(std::uintptr_t begin, std::uintptr_t end) noexcept);
bool GuestWriteWatchArmWrites_nid_no_patch(std::uintptr_t address, std::size_t bytes);
bool GuestWriteWatchWritesArmed_nid_no_patch(std::uintptr_t address, std::size_t bytes);
bool GuestWriteWatchWritesPostponed_nid_no_patch(std::uintptr_t address, std::size_t bytes, bool& used);
std::uint64_t GuestWriteWatchWriteOpens_nid_no_patch();
bool GuestWriteWatchRetryStore_nid_no_patch(std::uintptr_t address);
void GuestWriteWatchHoldWritable_nid_no_patch(const void* pointer, std::size_t bytes);
void GuestWriteWatchReleaseWritable_nid_no_patch(const void* pointer, std::size_t bytes);
bool GuestWriteWatchAwaitsReadTrap_nid_postfix(std::uint64_t thread);
bool GuestWriteWatchBeginUntrappedAccess_nid_postfix(const void* pointer, std::size_t bytes);
void GuestWriteWatchEndUntrappedAccess_nid_postfix(const void* pointer, std::size_t bytes);

}

class WritableHold {
public:
    WritableHold(const void* pointer, std::size_t bytes) : pointer(pointer), bytes(bytes) {
        GuestWriteWatchHoldWritable_nid_no_patch(pointer, bytes);
    }
    ~WritableHold() {
        GuestWriteWatchReleaseWritable_nid_no_patch(pointer, bytes);
    }
    WritableHold(const WritableHold&) = delete;
    WritableHold& operator=(const WritableHold&) = delete;

private:
    const void* pointer;
    std::size_t bytes;
};

}

#endif
