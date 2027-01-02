#include "prx/libSceAgc/Acb/include/Memory.hpp"
#include "prx/libSceAgc/DcbFlow/include/Memory.hpp"

#include "prx/libSceAgc/Command/include/Memory.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

extern "C" {

std::uint32_t* APS5_VABI sceAgcAcbAcquireMem(CommandBuffer* buf, std::uint32_t gcrControl, const volatile void* base, std::uint64_t sizeBytes, std::uint32_t pollCycles) {
#ifdef APS5_AGC_VSH
    GuestFault_nid_no_patch(__func__);
    return nullptr;
#else
    return Agc::Command::WriteAcquireMem(buf, 0, 0, gcrControl, base, sizeBytes, pollCycles, __func__);
#endif
}

uint32_t APS5_VABI sceAgcAcbAcquireMemGetSize(void) {
    return 32;
}

uint32_t* APS5_VABI sceAgcAcbCopyData(CommandBuffer* buf, uint8_t dst, uint8_t dst_cache_policy, uint64_t dst_address, uint8_t src, uint8_t src_cache_policy, uint64_t src_address_or_immediate, uint8_t item_size, uint8_t write_confirm) {
#ifdef APS5_AGC_VSH
    GuestFault_nid_no_patch(__func__);
    return nullptr;
#else
    return Agc::Command::WriteCopyData(buf, true, dst, dst_cache_policy, dst_address, src, src_cache_policy, src_address_or_immediate, item_size, write_confirm, __func__);
#endif
}

std::uint64_t APS5_VABI sceAgcAcbCopyDataGetSize() {
    return 24;
}

std::uint32_t* APS5_VABI sceAgcAcbDmaData(CommandBuffer* buf, std::uint8_t dst, std::uint8_t dstCachePolicy, std::uint64_t dstAddress, std::uint8_t src, std::uint8_t srcCachePolicy, std::uint64_t srcAddress, std::uint32_t numBytes, std::uint8_t waitForPrevious, std::uint8_t writeConfirm) {
#ifdef APS5_AGC_VSH
    GuestFault_nid_no_patch(__func__);
    return nullptr;
#else
    return Agc::Command::WriteDma(buf, true, 0, dst, dstCachePolicy, dstAddress, src, srcCachePolicy, srcAddress, numBytes, waitForPrevious, writeConfirm, 0, __func__);
#endif
}

std::uint32_t APS5_VABI sceAgcAcbDmaDataGetSize() {
    return 28;
}

std::uint32_t* APS5_VABI sceAgcAcbAtomicMem(CommandBuffer* buf, std::uint8_t atomicOp, std::uint8_t command, const volatile void* address, std::uint8_t cachePolicy, std::uint64_t srcData, std::uint64_t compareData, std::uint32_t loopInterval) {
#ifdef APS5_AGC_VSH
    GuestFault_nid_no_patch(__func__);
    return nullptr;
#else
    return Agc::Command::WriteAtomicMem(buf, 0, atomicOp, command, cachePolicy, reinterpret_cast<std::uintptr_t>(address), srcData, compareData, loopInterval, __func__);
#endif
}

std::uint32_t APS5_VABI sceAgcAcbAtomicMemGetSize() {
    return 36;
}

std::uint32_t APS5_VABI sceAgcAcbAtomicGdsGetSize() {
    return 44;
}

std::uint32_t* APS5_VABI sceAgcAcbPrimeUtcl2(CommandBuffer* buf, std::uint32_t cachePermission, std::uint32_t primeMode, const volatile void* address, std::uint32_t pageCount) {
#ifdef APS5_AGC_VSH
    GuestFault_nid_no_patch(__func__);
    return nullptr;
#else
    return Agc::Command::WritePrimeUtcl2(buf, true, cachePermission, primeMode, address, pageCount, __func__);
#endif
}

std::uint32_t APS5_VABI sceAgcAcbPrimeUtcl2GetSize() {
    return 20;
}

std::uint32_t* APS5_VABI sceAgcAcbWriteData(CommandBuffer* buf, std::uint8_t dst, std::uint8_t cachePolicy, std::uint64_t address, const void* data, std::uint32_t numDwords, std::uint8_t increment, std::uint8_t writeConfirm) {
#ifdef APS5_AGC_VSH
    GuestFault_nid_no_patch(__func__);
    return nullptr;
#else
    return Agc::Command::WriteData(buf, true, dst, cachePolicy, address, data, numDwords, increment, writeConfirm, __func__);
#endif
}

}
