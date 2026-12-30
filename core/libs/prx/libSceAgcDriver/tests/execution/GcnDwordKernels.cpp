#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/BufferCopy.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Memory/DwordPatternFill.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using AgcDriver::DriverDetail::GcnDwordCopyRange;
using AgcDriver::DriverDetail::MatchesGcnDwordCopyKernel;
using AgcDriver::DriverDetail::MatchGcnDwordPairFill;

alignas(256) constexpr std::array<std::uint32_t, 10> FillCode{0xbeeb03ffu, 0x00000008u, 0x936ac008u, 0xd2ba0002u, 0x0401006au, 0x7e000204u, 0x7e020205u, 0xe0142000u, 0x80000002u, 0xbf810000u};
alignas(256) constexpr std::array<std::uint32_t, 12> CopyCode{0xbeeb03ffu, 0x00000009u, 0x936ac008u, 0xd2ba0000u, 0x0401006au, 0xe0002000u, 0x80000100u, 0x7da80006u, 0xbf8c0f70u, 0xe0102000u, 0x80010100u, 0xbf810000u};
constexpr std::uint32_t Untouched = 0xcafebabeu;
constexpr std::uint32_t PairFormat = 0x1805c02cu;
constexpr std::uint32_t SourceFormat = 0x20024004u;
constexpr std::uint32_t DestinationFormat = 0x18024004u;
constexpr std::uint64_t From = 0x240a00000ull;
constexpr std::uint64_t To = 0x280600000ull;
const ShaderRecompiler::ShaderComputeStageInfo Compute{{64, 1, 1}, 0, {true, false, false}, false, 1};
constexpr std::array<std::uint32_t, 5> Dispatch{0xc0031500u, 4, 1, 1, 0x41u};

std::uint32_t Low(std::uint64_t address) { return static_cast<std::uint32_t>(address); }
std::uint32_t High(std::uint64_t address, std::uint32_t stride) { return static_cast<std::uint32_t>((address >> 32u) & 0xfffu) | (stride << 16u); }

std::vector<std::uint32_t> FillData(std::uint64_t output, std::uint32_t records, std::uint32_t first = 0xfffffff0u, std::uint32_t second = 0xfffffff0u, std::uint32_t format = PairFormat, std::uint32_t stride = 8) {
    return {Low(output), High(output, stride), records, format, first, second, 0, 0};
}

std::vector<std::uint32_t> CopyData(std::uint64_t source, std::uint32_t sourceRecords, std::uint64_t destination, std::uint32_t destinationRecords, std::uint32_t sourceStride = 4, std::uint32_t destinationStride = 4) {
    return {Low(source), High(source, sourceStride), sourceRecords, SourceFormat, Low(destination), High(destination, destinationStride), destinationRecords, DestinationFormat};
}

void FillMatchTests() {
    const auto data = FillData(To, 1024, 1, 2);
    const auto fill = MatchGcnDwordPairFill(Dispatch, FillCode, data, Compute);
    Require(fill && fill->base == To && fill->bytes == 2048 && fill->pattern == std::array<std::uint32_t, 4>{1, 2, 1, 2}, "the GCN dword pair fill was not taken as a fill of 256 pairs");
    auto high = data;
    high[1] |= 0xb000u;
    const auto masked = MatchGcnDwordPairFill(Dispatch, FillCode, high, Compute);
    Require(masked && masked->base == To, "the descriptor bits above the 44-bit base were taken into the address");
    const auto clamped = MatchGcnDwordPairFill(Dispatch, FillCode, FillData(To, 64), Compute);
    Require(clamped && clamped->bytes == 512, "the fill exceeded the descriptor's records");
    for (std::size_t word = 0; word < FillCode.size(); ++word) {
        auto altered = FillCode;
        altered[word] ^= 1u;
        Require(!MatchGcnDwordPairFill(Dispatch, altered, data, Compute), "a different shader matched the GCN dword pair fill");
    }
    Require(!MatchGcnDwordPairFill(Dispatch, std::span(FillCode).first(9), data, Compute), "a truncated fill shader matched");
    for (const std::uint32_t format : {0x18024004u, 0x1805802cu, 0x1805c025u, 0x1885c02cu, 0x5805c02cu}) Require(!MatchGcnDwordPairFill(Dispatch, FillCode, FillData(To, 1024, 1, 2, format), Compute), "a descriptor that does not store two plain dwords matched");
    Require(!MatchGcnDwordPairFill(Dispatch, FillCode, FillData(To, 1024, 1, 2, PairFormat, 16), Compute), "a stride other than 8 bytes matched the fill");
    Require(!MatchGcnDwordPairFill(Dispatch, FillCode, FillData(To + 8, 1024), Compute), "a fill not aligned to 16 bytes matched");
    Require(!MatchGcnDwordPairFill(Dispatch, FillCode, FillData(To, 63), Compute), "a fill not filling 16-byte units matched");
    auto swizzled = data;
    swizzled[1] |= 1u << 31u;
    Require(!MatchGcnDwordPairFill(Dispatch, FillCode, swizzled, Compute), "a swizzled descriptor matched the fill");
    auto extra = data;
    extra.push_back(0);
    Require(!MatchGcnDwordPairFill(Dispatch, FillCode, extra, Compute), "a different user SGPR count matched the fill");
    auto partial = Dispatch;
    partial[4] |= 0x20u;
    Require(!MatchGcnDwordPairFill(partial, FillCode, data, Compute), "a dispatch in thread dimensions matched the fill");
    auto rows = Dispatch;
    rows[2] = 2;
    Require(!MatchGcnDwordPairFill(rows, FillCode, data, Compute), "a dispatch of two rows matched the fill");
}

void CopyMatchTests() {
    const auto data = CopyData(From, 1024, To, 1024);
    Require(MatchesGcnDwordCopyKernel(CopyCode, data, Compute), "the GCN dword copy was not recognized");
    for (std::size_t word = 0; word < CopyCode.size(); ++word) {
        auto altered = CopyCode;
        altered[word] ^= 1u;
        Require(!MatchesGcnDwordCopyKernel(altered, data, Compute), "a different shader matched the GCN dword copy");
    }
    Require(!MatchesGcnDwordCopyKernel(std::span(CopyCode).first(11), data, Compute), "a truncated copy shader matched");
    Require(!MatchesGcnDwordCopyKernel(CopyCode, CopyData(From, 1024, To, 1024, 8), Compute) && !MatchesGcnDwordCopyKernel(CopyCode, CopyData(From, 1024, To, 1024, 4, 8), Compute), "a stride other than 4 bytes matched the copy");
    for (const std::size_t word : {3u, 7u}) {
        for (const std::uint32_t flip : {1u << 12u, 1u << 15u, 1u, 1u << 23u, 1u << 30u}) {
            auto changed = data;
            changed[word] ^= flip;
            Require(!MatchesGcnDwordCopyKernel(CopyCode, changed, Compute), "descriptors that do not copy plain dwords matched");
        }
        auto swizzled = data;
        swizzled[word - 2] |= 1u << 31u;
        Require(!MatchesGcnDwordCopyKernel(CopyCode, swizzled, Compute), "a swizzled descriptor matched the copy");
    }
    auto extra = data;
    extra.push_back(0);
    Require(!MatchesGcnDwordCopyKernel(CopyCode, extra, Compute), "a different user SGPR count matched the copy");
    auto high = data;
    high[1] |= 0xb000u;
    high[5] |= 0x7000u;
    const auto copy = GcnDwordCopyRange(high, 4);
    Require(copy && copy->source == From && copy->destination == To && copy->bytes == 1024, "4 groups were not taken as a copy of 256 dwords");
    const auto clamped = GcnDwordCopyRange(CopyData(From, 1024, To, 100), 4);
    Require(clamped && clamped->bytes == 400, "the copy exceeded the destination's records");
    Require(!GcnDwordCopyRange(CopyData(From, 100, To, 1024), 4), "a source with fewer records than the copy was taken");
    Require(!GcnDwordCopyRange(CopyData(From, 1024, To, 0), 4), "a copy of 0 bytes was taken");
    Require(!GcnDwordCopyRange(CopyData(From + 2, 1024, To, 1024), 4) && !GcnDwordCopyRange(CopyData(From, 1024, To + 2, 1024), 4), "a copy not aligned to 4 bytes was taken");
    Require(!GcnDwordCopyRange(CopyData(From, 0x500000, To, 0x500000), 0x14000), "a copy above 16 MiB was taken");
}

std::vector<std::uint32_t> Commands(const std::vector<std::uint32_t>& data, std::uint32_t groups, const std::uint32_t* code) {
    std::vector<std::uint32_t> words;
    const auto registers = [&](std::uint32_t first, std::span<const std::uint32_t> values) {
        words.push_back(0xc0007600u | (static_cast<std::uint32_t>(values.size()) << 16u));
        words.push_back(first);
        words.insert(words.end(), values.begin(), values.end());
    };
    const std::array<std::uint32_t, 3> shape{64, 1, 1};
    registers(0x207, shape);
    const auto address = reinterpret_cast<std::uintptr_t>(code);
    const std::array<std::uint32_t, 2> program{static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u)};
    registers(0x20c, program);
    const std::array<std::uint32_t, 1> resource{(static_cast<std::uint32_t>(data.size()) << 1u) | (1u << 7u)};
    registers(0x213, resource);
    registers(0x240, data);
    words.insert(words.end(), {0xc0031500u, groups, 1, 1, 0x41u});
    return words;
}

class LowBlock {
public:
    static constexpr std::size_t Bytes = 65536;

    LowBlock() : block(static_cast<std::uint32_t*>(GuestArena::GuestArenaAllocate_nid_postfix(Bytes, Bytes))) {
        Require(block != nullptr, "cannot allocate the test block in the guest arena");
        try {
            GuestArena::GuestArenaCommit_nid_postfix(block, Bytes, 0x04u, Bytes);
        } catch (...) {
            Release();
            throw;
        }
    }

    ~LowBlock() { Release(); }
    LowBlock(const LowBlock&) = delete;
    LowBlock& operator=(const LowBlock&) = delete;

    std::uintptr_t Address() const { return reinterpret_cast<std::uintptr_t>(block); }
    bool Addressable() const { return Address() + Bytes <= (std::uintptr_t{1} << 44u); }
    std::uint32_t* Words(std::size_t offset) const { return block + offset; }

private:
    void Release() {
        GuestArena::GuestArenaReset_nid_postfix(block, Bytes);
        GuestArena::GuestArenaRelease_nid_postfix(block, Bytes);
    }

    std::uint32_t* block = nullptr;
};

std::uint64_t Taken() {
    using namespace AgcDriver::DriverDetail;
    return copyPathCounts[CopyCpu].load() + copyPathCounts[CopyGpu].load() + copyPathCounts[CopyAliased].load();
}

bool ExecuteTests() {
    const LowBlock block;
    if (!block.Addressable()) {
        std::printf("GCN fill and copy execution skipped, the guest arena block at 0x%llx lies above the 44-bit GCN V# address range\n", static_cast<unsigned long long>(block.Address()));
        return false;
    }
    ShaderRecompiler::SetGcnGuestShaders(true);
    constexpr std::size_t Words = 1024;
    auto* source = block.Words(0);
    auto* destination = block.Words(4096);
    const auto from = reinterpret_cast<std::uintptr_t>(source);
    const auto to = reinterpret_cast<std::uintptr_t>(destination);
    struct Case {
        std::uint32_t groups, records, sourceRecords;
        bool hle;
        const char* what;
    };
    constexpr std::array<Case, 4> cases{{
        {4, 256, 256, true, "every launched thread"},
        {4, 100, 256, true, "fewer records than threads"},
        {2, 512, 512, true, "fewer threads than records"},
        {4, 256, 90, false, "a source shorter than the copy"},
    }};
    const auto run = [&](const std::vector<std::uint32_t>& words) {
        Packet packet{const_cast<std::uint32_t*>(words.data()), static_cast<std::uint32_t>(words.size()), 0, {}};
        AgcDriver::Submit(&packet, 0);
        AgcDriverWaitIdle_nid_postfix();
        AgcDriver::GuestMemory::FlushGpuWrites(to, Words * 4u);
        std::vector<std::uint32_t> stored(Words);
        AgcDriver::GuestMemory::Read(to, std::as_writable_bytes(std::span(stored)), 4);
        return stored;
    };
    const bool hleEnabled = std::getenv("APS5_NO_COPY_HLE") == nullptr;
    for (const auto& item : cases) {
        std::fill(destination, destination + Words, Untouched);
        const auto filled = run(Commands(FillData(to, item.records, 0x11111111u, 0x22222222u), item.groups, FillCode.data()));
        const auto count = std::min(item.groups * 64u, item.records);
        for (std::size_t i = 0; i < Words; ++i) Require(filled[i] == (i >= count * 2u ? Untouched : i % 2u == 0 ? 0x11111111u : 0x22222222u), std::string("GCN pair fill, ") + item.what + ": word " + std::to_string(i) + " is " + std::to_string(filled[i]));
        for (std::size_t i = 0; i < Words; ++i) source[i] = static_cast<std::uint32_t>(i) * 2654435761u + 1u;
        std::fill(destination, destination + Words, Untouched);
        const auto taken = Taken();
        const auto copied = run(Commands(CopyData(from, item.sourceRecords, to, item.records), item.groups, CopyCode.data()));
        Require(Taken() - taken == (item.hle && hleEnabled ? 1u : 0u), std::string("GCN dword copy took the wrong path, ") + item.what);
        for (std::size_t i = 0; i < Words; ++i) Require(copied[i] == (i >= count ? Untouched : i < item.sourceRecords ? source[i] : 0u), std::string("GCN dword copy, ") + item.what + ": word " + std::to_string(i) + " is " + std::to_string(copied[i]));
    }
    return true;
}

}

int main() {
    try {
        if (std::getenv("APS5_NO_FILL_HLE") == nullptr) FillMatchTests();
        if (std::getenv("APS5_NO_COPY_HLE") == nullptr) CopyMatchTests();
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        const bool executed = ExecuteTests();
        AgcDriverShutdown_nid_postfix();
        if (!executed) return VulkanTestSkipped;
        std::puts("GCN dword fill and copy tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
