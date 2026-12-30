#include "prx/libSceAgc/Patch/include/WaitRegMem.hpp"
#include "prx/libSceAgc/include/Agc.hpp"

#include "prx/libSceAgc/Command/include/Memory.hpp"
#include "prx/libSceAgc/Command/include/Packet.hpp"
#include <array>
#include <cstdint>
#include <cstddef>
#include "SceTypes.hpp"
#include "prx/libc/include/General.hpp"

namespace {

constexpr int InvalidPacket = static_cast<int>(0x8a6c000cu);

using WaitWords = std::array<std::uint32_t, 16>;

void ReadWords(WaitWords& packet, const std::uint32_t* cmd, std::size_t first, std::size_t count, const char* function) {
    Agc::Command::Require(GuestCopyIn_nid_no_patch(packet.data() + first, cmd + first, count * sizeof(packet[0])), function, "packet is not readable");
}

bool ReadWait(const std::uint32_t* cmd, WaitWords& packet, const char* function) {
    Agc::Command::CheckAddress(reinterpret_cast<std::uintptr_t>(cmd), 4, function);
    ReadWords(packet, cmd, 0, 1, function);
    if ((packet[0] & 0xffffff00u) != Agc::Command::Header(0x79u, 4)) return false;
    ReadWords(packet, cmd, 1, 3, function);
    const auto tag = packet[2] & 0xffff0000u;
    if (packet[1] != 0x342u || (tag != 0xc8010000u && tag != 0xc8020000u)) return false;
    ReadWords(packet, cmd, 4, 1, function);
    const auto opcode = (packet[4] >> 8u) & 0xffu;
    if (opcode != 0x3cu && opcode != 0x93u) return false;
    const std::size_t words = tag == 0xc8010000u ? 14u : 16u;
    ReadWords(packet, cmd, 5, words - 5u, function);
    Agc::Command::ValidateWait(packet.data(), function);
    return true;
}

void WriteWaitWords(std::uint32_t* cmd, const WaitWords& packet, std::size_t first, std::size_t count, const char* function) {
    Agc::Command::Require(GuestCopyOut_nid_no_patch(cmd + first, packet.data() + first, count * sizeof(packet[0])), function, "packet is not writable");
}

bool IsWriteData(const std::uint32_t* cmd, const char* function) {
    Agc::Command::CheckAddress(reinterpret_cast<std::uintptr_t>(cmd), 4, function);
    return ((cmd[0] >> 8u) & 0xffu) == 0x37u;
}

void ValidateWriteData(const std::uint32_t* cmd, const char* function) {
    Agc::Command::Require(IsWriteData(cmd, function), function, "not a WRITE_DATA packet");
}

int SetWriteDataAddress(std::uint32_t* cmd, std::uint64_t address, bool compute, const char* function) {
    ValidateWriteData(cmd, function);
    Agc::Command::Require(compute || (address & 3u) == 0, function, "misaligned write address");
    cmd[2] = static_cast<std::uint32_t>(address);
    cmd[3] = static_cast<std::uint32_t>(address >> 32u);
    return 0;
}

int SetWriteDataDst(std::uint32_t* cmd, std::uint8_t dst, bool compute, const char* function) {
    ValidateWriteData(cmd, function);
    Agc::Command::CheckBits(dst, compute ? 0xfu : 0x1fu, function);
    Agc::Command::Require(dst != 0 || (cmd[1] & (1u << 20u)) == 0, function, "register writes do not support write confirmation");
    const auto mask = compute ? 0xfu << 8u : (1u << 30u) | (0xfu << 8u);
    const auto destination = compute ? static_cast<std::uint32_t>(dst) << 8u : ((dst & 1u) << 30u) | ((dst & 0x1eu) << 7u);
    cmd[1] = (cmd[1] & ~mask) | destination;
    return 0;
}

int SetWriteDataCachePolicy(std::uint32_t* cmd, std::uint8_t cachePolicy, const char* function) {
    ValidateWriteData(cmd, function);
    Agc::Command::CheckBits(cachePolicy, 3, function);
    cmd[1] = (cmd[1] & ~(3u << 25u)) | (static_cast<std::uint32_t>(cachePolicy) << 25u);
    return 0;
}

}

extern "C" {

int APS5_VABI sceAgcWaitRegMemPatchAddress(std::uint32_t* cmd, const volatile void* address) {
    WaitWords packet{};
    if (!ReadWait(cmd, packet, __func__)) return InvalidPacket;
    auto* wait = packet.data() + 4;
    const auto guestAddress = reinterpret_cast<std::uintptr_t>(address);
    const auto is32Bit = ((wait[0] >> 8u) & 0xffu) == 0x3cu;
    const auto lowMask = is32Bit ? 3u : 7u;
    if (guestAddress != 0) Agc::Command::CheckAddress(guestAddress, is32Bit ? 4 : 8, __func__);
    Agc::Command::CheckBits(guestAddress, 0xffffffffffffull, __func__);
    packet[2] = (packet[2] & 0xffff0000u) | (static_cast<std::uint32_t>(guestAddress >> 32u) & 0xffffu);
    packet[3] = static_cast<std::uint32_t>(guestAddress);
    wait[2] = (static_cast<std::uint32_t>(guestAddress) & ~lowMask) | (wait[2] & lowMask);
    wait[3] = (static_cast<std::uint32_t>(guestAddress >> 32u) & 0x3ffffu) | (wait[3] & 0xfffc0000u);
    WriteWaitWords(cmd, packet, 2, 6, __func__);
    return 0;
}

int APS5_VABI sceAgcWaitRegMemPatchReference(std::uint32_t* cmd, std::uint32_t reference) {
    WaitWords packet{};
    if (!ReadWait(cmd, packet, __func__)) return InvalidPacket;
    packet[8] = reference;
    WriteWaitWords(cmd, packet, 8, 1, __func__);
    return 0;
}

int APS5_VABI sceAgcWaitRegMemPatchMask(std::uint32_t* cmd, std::uint32_t mask) {
    WaitWords packet{};
    if (!ReadWait(cmd, packet, __func__)) return InvalidPacket;
    const std::size_t index = ((packet[4] >> 8u) & 0xffu) == 0x3cu ? 9u : 10u;
    packet[index] = mask;
    WriteWaitWords(cmd, packet, index, 1, __func__);
    return 0;
}

int APS5_VABI sceAgcWaitRegMemPatchCompareFunction(std::uint32_t* cmd, std::uint8_t compareFunction) {
    WaitWords packet{};
    if (!ReadWait(cmd, packet, __func__)) return InvalidPacket;
    Agc::Command::Require(compareFunction <= 6, __func__, "invalid wait comparison");
    packet[5] = (packet[5] & ~7u) | compareFunction;
    WriteWaitWords(cmd, packet, 5, 1, __func__);
    return 0;
}

int APS5_VABI sceAgcWriteDataPatchSetAddressOrOffset(std::uint32_t* cmd, std::uint64_t address) {
    if (!IsWriteData(cmd, __func__)) return InvalidPacket;
    return SetWriteDataAddress(cmd, address, false, __func__);
}

int APS5_VABI sceAgcAsyncWriteDataPatchSetAddressOrOffset(std::uint32_t* cmd, std::uint64_t address) {
    return SetWriteDataAddress(cmd, address, true, __func__);
}

int APS5_VABI sceAgcWriteDataPatchSetDst(std::uint32_t* cmd, std::uint8_t dst) {
    return SetWriteDataDst(cmd, dst, false, __func__);
}

int APS5_VABI sceAgcAsyncWriteDataPatchSetDst(std::uint32_t* cmd, std::uint8_t dst) {
    return SetWriteDataDst(cmd, dst, true, __func__);
}

int APS5_VABI sceAgcWriteDataPatchSetCachePolicy(std::uint32_t* cmd, std::uint8_t cachePolicy) {
    return SetWriteDataCachePolicy(cmd, cachePolicy, __func__);
}

int APS5_VABI sceAgcAsyncWriteDataPatchSetCachePolicy(std::uint32_t* cmd, std::uint8_t cachePolicy) {
    return SetWriteDataCachePolicy(cmd, cachePolicy, __func__);
}

int APS5_VABI sceAgcAcquireMemSetEngine(std::uint32_t* packet, std::uint8_t engine) {
    Agc::Command::CheckAddress(reinterpret_cast<std::uintptr_t>(packet), 4, __func__);
    std::array<std::uint32_t, 2> words{};
    Agc::Command::Require(GuestCopyIn_nid_no_patch(words.data(), packet, sizeof(words)), __func__, "packet is not readable");
    if (((words[0] >> 8u) & 0xffu) != 0x58u) {
        return static_cast<int>(0x8a6c000c);
    }
    words[1] = (words[1] & 0x7fffffffu) | (static_cast<std::uint32_t>(engine) << 31u);
    Agc::Command::Require(GuestCopyOut_nid_no_patch(packet + 1, &words[1], sizeof(words[1])), __func__, "packet is not writable");
    return 0;
}

}
