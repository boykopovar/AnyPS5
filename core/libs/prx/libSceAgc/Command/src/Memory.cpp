#include "prx/libSceAgc/Command/include/Memory.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

namespace Agc::Command {

std::uint32_t* WriteAcquireMem(CommandBuffer* buffer, std::uint32_t engine, std::uint32_t cbDbOp, std::uint32_t gcrControl, const volatile void* base, std::uint64_t sizeBytes, std::uint32_t pollCycles, const char* function, bool returnNull) {
    constexpr std::uint64_t lastPage = (1ull << 40u) - 1u;
    const auto requested = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(base));
    const bool wholeRange = (cbDbOp & 0x04004000u) != 0;
    const std::uint64_t page = wholeRange ? 1u : requested >> 8u;
    const std::uint64_t blocks = !wholeRange && sizeBytes <= (lastPage << 8u) - (requested & 0xffu) ? (sizeBytes + (requested & 0xffu) + 0xffu) >> 8u : page < lastPage ? lastPage - page : 0;
    const auto control = gcrControl & 0x7ffffu;
    constexpr std::uint32_t wordCount = 8;
    const std::array<std::uint32_t, wordCount> words{Header(0x58u, wordCount), ((engine & 1u) << 31u) | (cbDbOp & 0x06007fc0u), static_cast<std::uint32_t>(blocks), static_cast<std::uint32_t>(blocks >> 32u) & 0xffu,
        static_cast<std::uint32_t>(page), static_cast<std::uint32_t>(page >> 32u) & 0xffffffu, std::min(pollCycles >> 4u, 0xffffu), control | ((control & 0x4000u) << 1u)};
    auto* packet = returnNull ? TryAllocate(buffer, wordCount, function) : Allocate(buffer, wordCount, function);
    if (packet == nullptr) return nullptr;
    std::copy(words.begin(), words.end(), packet);
    return packet;
}

std::uint32_t* WriteDma(CommandBuffer* buffer, bool compute, std::uint8_t engine, std::uint8_t dst, std::uint8_t dstCachePolicy, std::uint64_t dstAddress, std::uint8_t src, std::uint8_t srcCachePolicy, std::uint64_t srcAddress, std::uint32_t numBytes, std::uint8_t waitForPrevious, std::uint8_t writeConfirm, std::uint8_t blockEngine, const char* function) {
    engine &= 1u;
    dst &= 0xfu;
    dstCachePolicy &= 3u;
    srcCachePolicy &= 3u;
    CheckBits(waitForPrevious, 1, function);
    CheckBits(writeConfirm, 1, function);
    CheckBits(blockEngine, 1, function);
    CheckBits(numBytes, 0x3ffffffu, function);
    if (src == 0x14u || src == 0x24u || (!compute && src == 0x64u) || (compute && src == 0x25u)) {
        const auto slot = src == 0x14u ? 0u : src == 0x24u ? 1u : 2u;
        srcAddress = (engine == 1 ? 0x30148u : 0x30174u) + slot * 8u;
    } else {
        src &= 0xfu;
    }
    const auto control = engine | (static_cast<std::uint32_t>(srcCachePolicy) << 13u) | ((dst & 3u) << 20u) | (static_cast<std::uint32_t>(dstCachePolicy) << 25u) | ((src & 3u) << 29u) | (static_cast<std::uint32_t>(blockEngine) << 31u);
    const auto command = numBytes | ((src & 4u) << 24u) | ((dst & 4u) << 25u) | ((src & 8u) << 25u) | ((dst & 8u) << 26u) | (static_cast<std::uint32_t>(waitForPrevious) << 30u) | (static_cast<std::uint32_t>(writeConfirm) << 31u);
    return Emit(buffer, 0x50u, {control, static_cast<std::uint32_t>(srcAddress), static_cast<std::uint32_t>(srcAddress >> 32u), static_cast<std::uint32_t>(dstAddress), static_cast<std::uint32_t>(dstAddress >> 32u), command}, function);
}

std::uint32_t* WriteCopyData(CommandBuffer* buffer, bool compute, std::uint8_t dst, std::uint8_t dstCachePolicy, std::uint64_t dstAddress, std::uint8_t src, std::uint8_t srcCachePolicy, std::uint64_t srcAddressOrImmediate, std::uint8_t itemSize, std::uint8_t writeConfirm, const char* function) {
    dstCachePolicy &= 3u;
    srcCachePolicy &= 3u;
    CheckBits(itemSize, 1, function);
    CheckBits(writeConfirm, 1, function);
    const auto srcSelect = compute ? static_cast<std::uint32_t>(src) & 0xfu : (static_cast<std::uint32_t>(src) >> 1u) & 0xfu;
    const auto dstSelect = compute ? static_cast<std::uint32_t>(dst) & 0xfu : (static_cast<std::uint32_t>(dst) >> 1u) & 0xfu;
    const auto engine = compute ? 0u : static_cast<std::uint32_t>(src) & 1u;
    Require(srcSelect != 5 || itemSize != 0 || (srcAddressOrImmediate >> 32u) == 0, function, "immediate exceeds the 32-bit item size");
    const auto control = srcSelect | (dstSelect << 8u) | (static_cast<std::uint32_t>(srcCachePolicy) << 13u) | (static_cast<std::uint32_t>(itemSize) << 16u) | (static_cast<std::uint32_t>(writeConfirm) << 20u) | (static_cast<std::uint32_t>(dstCachePolicy) << 25u) | (engine << 30u);
    return Emit(buffer, 0x40u, {control, static_cast<std::uint32_t>(srcAddressOrImmediate), static_cast<std::uint32_t>(srcAddressOrImmediate >> 32u), static_cast<std::uint32_t>(dstAddress), static_cast<std::uint32_t>(dstAddress >> 32u)}, function);
}

std::uint32_t* WriteAtomicMem(CommandBuffer* buffer, std::uint8_t engine, std::uint8_t atomicOp, std::uint8_t command, std::uint8_t cachePolicy, std::uint64_t address, std::uint64_t srcData, std::uint64_t compareData, std::uint16_t loopInterval, const char* function) {
    const auto control = (atomicOp & 0x7fu) | ((static_cast<std::uint32_t>(command) & 0xfu) << 8u) | ((static_cast<std::uint32_t>(cachePolicy) & 3u) << 25u) | ((static_cast<std::uint32_t>(engine) & 3u) << 30u);
    return Emit(buffer, 0x1eu, {control, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), static_cast<std::uint32_t>(srcData), static_cast<std::uint32_t>(srcData >> 32u), static_cast<std::uint32_t>(compareData), static_cast<std::uint32_t>(compareData >> 32u), (static_cast<std::uint32_t>(loopInterval) >> 6u) & 0x3ffu}, function);
}

std::uint32_t* WritePrimeUtcl2(CommandBuffer* buffer, bool compute, std::uint32_t cachePermission, std::uint32_t primeMode, const volatile void* address, std::uint32_t pageCount, const char* function) {
    const auto guestAddress = reinterpret_cast<std::uintptr_t>(address);
    const auto control = (cachePermission & 7u) | ((primeMode & 1u) << 3u) | (compute ? 0u : 0x40000000u);
    return Emit(buffer, 0x5du, {control, static_cast<std::uint32_t>(guestAddress) & ~0x3fffu, static_cast<std::uint32_t>(guestAddress >> 32u), pageCount & 0x3fffu}, function);
}

std::uint32_t* WriteData(CommandBuffer* buffer, bool compute, std::uint8_t dst, std::uint8_t cachePolicy, std::uint64_t address, const void* data, std::uint32_t count, std::uint8_t increment, std::uint8_t writeConfirm, const char* function) {
    Require(data != nullptr && count != 0 && count <= 0x3ffdu, function, "invalid write data payload");
    CheckBits(dst, compute ? 0xfu : 0x1fu, function);
    CheckBits(cachePolicy, 3, function);
    CheckBits(increment, 1, function);
    CheckBits(writeConfirm, 1, function);
    Require(compute || (address & 3u) == 0, function, "misaligned write address");
    Require(dst != 0 || writeConfirm == 0, function, "register writes do not support write confirmation");
    std::array<std::uint32_t, 64> inlineSnapshot;
    std::vector<std::uint32_t> heapSnapshot(count > inlineSnapshot.size() ? count : 0u);
    auto* snapshot = count > inlineSnapshot.size() ? heapSnapshot.data() : inlineSnapshot.data();
    std::memcpy(snapshot, data, count * sizeof(std::uint32_t));
    const auto destination = compute ? static_cast<std::uint32_t>(dst) << 8u : ((dst & 1u) << 30u) | ((dst & 0x1eu) << 7u);
    auto* packet = Allocate(buffer, count + 4u, function);
    packet[0] = Header(0x37u, count + 4u);
    packet[1] = destination | (static_cast<std::uint32_t>(increment) << 16u) | (static_cast<std::uint32_t>(writeConfirm) << 20u) | (static_cast<std::uint32_t>(cachePolicy) << 25u);
    packet[2] = static_cast<std::uint32_t>(address);
    packet[3] = static_cast<std::uint32_t>(address >> 32u);
    std::copy_n(snapshot, count, packet + 4);
    return packet;
}

std::uint32_t* WriteWait(CommandBuffer* buffer, bool compute, std::uint8_t size, std::uint8_t compareFunction, std::uint8_t operation, std::uint8_t cachePolicy, const volatile void* address, std::uint64_t reference, std::uint64_t mask, std::uint32_t pollCycles, const char* function) {
    if (size > 1u) return nullptr;
    Require(compareFunction <= 6, function, "invalid wait comparison");
    CheckBits(operation, size == 0 ? 0xfu : 7u, function);
    Require((pollCycles >> 4u) <= 0xffffu, function, "wait poll interval overflow");
    if (size == 0) {
        // 32-bit waits only use the low halves; guests commonly pass a full 64-bit mask.
        reference &= 0xffffffffu;
        mask &= 0xffffffffu;
    }
    const auto guestAddress = reinterpret_cast<std::uintptr_t>(address);
    // The address may be left null and filled in later with sceAgcWaitRegMemPatchAddress.
    if (guestAddress != 0 && size == 0) CheckAddress(guestAddress, 4, function);
    CheckBits(guestAddress, 0xffffffffffffull, function);
    const auto waitSize = size == 0 ? 7u : 9u;
    const auto tagFlags = compute ? 0u : 4u;
    auto* packet = Allocate(buffer, waitSize + 7u, function);
    packet[0] = Header(0x79u, 4, tagFlags);
    packet[1] = 0x342u;
    packet[2] = (size == 0 ? 0xc8010000u : 0xc8020000u) | static_cast<std::uint32_t>(guestAddress >> 32u);
    packet[3] = static_cast<std::uint32_t>(guestAddress);
    auto* wait = packet + 4;
    wait[0] = Header(size == 0 ? 0x3cu : 0x93u, waitSize);
    const auto opBits = size == 0 ? ((operation & 3u) << 8u) | ((operation & 0xcu) << 4u) : ((operation & 1u) << 8u) | ((operation & 6u) << 5u);
    wait[1] = 0x10u | compareFunction | opBits | ((static_cast<std::uint32_t>(cachePolicy) & 3u) << 25u);
    wait[2] = static_cast<std::uint32_t>(guestAddress) & (size == 0 ? ~0u : ~7u);
    wait[3] = static_cast<std::uint32_t>(guestAddress >> 32u);
    wait[4] = static_cast<std::uint32_t>(reference);
    if (size == 0) {
        wait[5] = static_cast<std::uint32_t>(mask);
    } else {
        wait[5] = static_cast<std::uint32_t>(reference >> 32u);
        wait[6] = static_cast<std::uint32_t>(mask);
        wait[7] = static_cast<std::uint32_t>(mask >> 32u);
    }
    wait[waitSize - 1u] = pollCycles >> 4u;
    wait[waitSize] = Header(0x79u, 3, tagFlags);
    wait[waitSize + 1u] = 0x342u;
    wait[waitSize + 2u] = 0xc8000000u;
    return packet;
}

std::uint32_t* ValidateWait(std::uint32_t* packet, const char* function) {
    CheckAddress(reinterpret_cast<std::uintptr_t>(packet), 4, function);
    const auto tagFlags = packet[0] & 0xffu;
    Require((tagFlags == 0 || tagFlags == 4u) && packet[0] == Header(0x79u, 4, tagFlags) && packet[1] == 0x342u, function, "invalid wait wrapper");
    const auto tag = packet[2] & 0xffff0000u;
    Require(tag == 0xc8010000u || tag == 0xc8020000u, function, "invalid wait tag");
    const auto size = tag == 0xc8010000u ? 7u : 9u;
    auto* wait = packet + 4;
    ValidatePacket(wait, size == 7 ? 0x3cu : 0x93u, size, function);
    Require(wait[size] == Header(0x79u, 3, tagFlags) && wait[size + 1u] == 0x342u && wait[size + 2u] == 0xc8000000u, function, "invalid wait end tag");
    return wait;
}

}
