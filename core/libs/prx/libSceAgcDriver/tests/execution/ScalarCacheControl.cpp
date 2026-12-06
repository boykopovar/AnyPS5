#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <map>
#include <ranges>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t InputOffset = 0u;
constexpr std::uint32_t OutputOffset = 0x8000u;

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "scalar cache control: cannot allocate guest memory block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
};

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

std::array<std::uint32_t, 4> BufferDescriptor(std::uint64_t address, std::uint32_t bytes) {
    return {
        static_cast<std::uint32_t>(address),
        static_cast<std::uint32_t>((address >> 32u) & 0xffffu),
        bytes,
        0x31016facu,
    };
}

ShaderRecompiler::RecompileResult Compile(std::span<const std::uint32_t> code, std::uint32_t threads, std::uint32_t waveSize, std::span<const std::uint32_t> userData, const ShaderRecompiler::SpirvTarget& target) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> regions{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 0u, {false, false, false}, false, 1u};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0u, {}},
        {waveSize, 0u, userData, compute, std::nullopt, std::nullopt, regions},
        target,
        {0u, 0u, 0u, 128u},
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void VerifySpirvContracts(const ShaderRecompiler::SpirvTarget& target, std::uint64_t inputAddress, std::uint64_t outputAddress) {
    struct Module {
        std::map<std::uint32_t, std::string> names;
        std::map<std::uint32_t, std::vector<std::uint32_t>> decorations;
        std::vector<std::string> bufferLoads;
        std::vector<bool> bdaReadCoherent;
    };

    const auto inspect = [&](std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData) {
        const auto compiled = Compile(code, 32u, 32u, userData, target);
        const auto words = compiled.spirv.Words();
        Module module;
        std::map<std::uint32_t, std::uint32_t> bases;
        std::map<std::uint32_t, bool> physicalPtrTypes;
        std::map<std::uint32_t, std::uint32_t> valueTypes;
        std::uint32_t entryId = 0;
        for (std::size_t cursor = 5; cursor < words.size();) {
            const auto count = words[cursor] >> 16u;
            const auto opcode = words[cursor] & 0xffffu;
            Require(count != 0u && count <= words.size() - cursor, "scalar cache control: truncated SPIR-V instruction");
            if (opcode == spv::OpEntryPoint && count > 2u) entryId = words[cursor + 2u];
            if (opcode == spv::OpName && count > 2u) module.names[words[cursor + 1u]] = reinterpret_cast<const char*>(&words[cursor + 2u]);
            if (opcode == spv::OpDecorate && count > 2u) module.decorations[words[cursor + 1u]].push_back(words[cursor + 2u]);
            if (opcode == spv::OpTypePointer && count > 3u && words[cursor + 2u] == spv::StorageClassPhysicalStorageBuffer) physicalPtrTypes[words[cursor + 1u]] = true;
            if (opcode == spv::OpAccessChain || opcode == spv::OpInBoundsAccessChain) {
                const auto found = bases.find(words[cursor + 3u]);
                bases[words[cursor + 2u]] = found == bases.end() ? words[cursor + 3u] : found->second;
            }
            if (opcode == spv::OpConvertUToPtr && count > 3u) valueTypes[words[cursor + 2u]] = words[cursor + 1u];
            cursor += count;
        }
        const auto base = [&](std::uint32_t pointer) {
            const auto found = bases.find(pointer);
            const auto variable = found == bases.end() ? pointer : found->second;
            const auto name = module.names.find(variable);
            return name == module.names.end() ? std::string() : name->second;
        };
        bool inEntry = false;
        const std::uint32_t coherentMask = static_cast<std::uint32_t>(spv::MemoryAccessMakePointerVisibleMask) | static_cast<std::uint32_t>(spv::MemoryAccessNonPrivatePointerMask);
        for (std::size_t cursor = 5; cursor < words.size();) {
            const auto count = words[cursor] >> 16u;
            const auto opcode = words[cursor] & 0xffffu;
            if (opcode == spv::OpFunction && count > 2u) inEntry = words[cursor + 2u] == entryId;
            if (opcode == spv::OpFunctionEnd) inEntry = false;
            if (inEntry && opcode == spv::OpLoad && count > 3u) {
                const auto buffer = base(words[cursor + 3u]);
                if (buffer.starts_with("buffers")) module.bufferLoads.push_back(buffer);
                const auto typeIt = valueTypes.find(words[cursor + 3u]);
                if (typeIt != valueTypes.end() && physicalPtrTypes.contains(typeIt->second)) {
                    const std::uint32_t mask = count > 4u ? words[cursor + 4u] : 0u;
                    module.bdaReadCoherent.push_back((mask & coherentMask) == coherentMask);
                }
            }
            if (inEntry && opcode == spv::OpFunctionCall && count > 3u) {
                const auto calleeIt = module.names.find(words[cursor + 3u]);
                if (calleeIt != module.names.end() && calleeIt->second.starts_with("read_bda_")) {
                    module.bdaReadCoherent.push_back(calleeIt->second.find("_coherent") != std::string::npos);
                }
            }
            cursor += count;
        }
        return module;
    };

    const auto declared = [](const Module& module, std::string_view name) {
        return std::ranges::any_of(module.names, [&](const auto& entry) { return entry.second == name; });
    };
    const auto decorated = [](const Module& module, std::string_view name, spv::Decoration decoration) {
        for (const auto& [id, variable] : module.names) {
            if (variable != name) continue;
            const auto found = module.decorations.find(id);
            return found != module.decorations.end() && std::ranges::find(found->second, static_cast<std::uint32_t>(decoration)) != found->second.end();
        }
        return false;
    };

    const auto inDesc = BufferDescriptor(inputAddress, 64u);
    const auto outDesc = BufferDescriptor(outputAddress, 64u);
    const std::vector<std::uint32_t> descUserData{
        inDesc[0], inDesc[1], inDesc[2], inDesc[3],
        outDesc[0], outDesc[1], outDesc[2], outDesc[3],
    };

    const auto joinStrings = [](const std::vector<std::string>& items) {
        std::string out;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (i > 0) out += ",";
            out += items[i];
        }
        return out;
    };
    const auto joinBools = [](const std::vector<bool>& items) {
        std::string out;
        for (std::size_t i = 0; i < items.size(); ++i) {
            if (i > 0) out += ",";
            out += items[i] ? "1" : "0";
        }
        return out;
    };

    const auto dedupStrings = [](const std::vector<std::string>& items) {
        std::vector<std::string> out;
        for (const auto& item : items) {
            if (out.empty() || out.back() != item) out.push_back(item);
        }
        return out;
    };

    const std::array<std::uint32_t, 12> bufGlcOnly{
        0x7e200500u, 0x8f108210u, 0xf4210300u, 0x20000000u, 0xf4200340u, 0x20000000u,
        0xbf8cc07fu, 0x800c0d0cu, 0x7e02020cu, 0xe0701000u, 0x80010100u, 0xbf810000u,
    };
    const auto mGlcOnly = inspect(bufGlcOnly, descUserData);
    Require(declared(mGlcOnly, "buffers_coherent") && decorated(mGlcOnly, "buffers_coherent", spv::DecorationCoherent), "scalar cache control: s_buffer_load glc did not create coherent buffer view");
    Require(!decorated(mGlcOnly, "buffers", spv::DecorationCoherent), "scalar cache control: s_buffer_load glc made non-glc buffer view coherent without invalidation");
    Require(dedupStrings(mGlcOnly.bufferLoads) == std::vector<std::string>{"buffers_coherent", "buffers"}, "scalar cache control: unexpected buffer load views with s_buffer_load glc: [" + joinStrings(mGlcOnly.bufferLoads) + "]");

    const std::array<std::uint32_t, 14> bufGlcDiscard{
        0x7e200500u, 0x8f108210u, 0xf4210300u, 0x20000000u, 0xf4a00000u, 0xfa000000u, 0xf4200340u, 0x20000000u,
        0xbf8cc07fu, 0x800c0d0cu, 0x7e02020cu, 0xe0701000u, 0x80010100u, 0xbf810000u,
    };
    const auto mGlcDiscard = inspect(bufGlcDiscard, descUserData);
    Require(!declared(mGlcDiscard, "buffers_coherent") && decorated(mGlcDiscard, "buffers", spv::DecorationCoherent), "scalar cache control: s_dcache_discard did not promote buffers to Coherent");
    Require(dedupStrings(mGlcDiscard.bufferLoads) == std::vector<std::string>{"buffers"}, "scalar cache control: unexpected buffer loads after s_dcache_discard: [" + joinStrings(mGlcDiscard.bufferLoads) + "]");

    const std::array<std::uint32_t, 14> bufGlcDiscardX2{
        0x7e200500u, 0x8f108210u, 0xf4210300u, 0x20000000u, 0xf4a40000u, 0xfa000000u, 0xf4200340u, 0x20000000u,
        0xbf8cc07fu, 0x800c0d0cu, 0x7e02020cu, 0xe0701000u, 0x80010100u, 0xbf810000u,
    };
    const auto mGlcDiscardX2 = inspect(bufGlcDiscardX2, descUserData);
    Require(!declared(mGlcDiscardX2, "buffers_coherent") && decorated(mGlcDiscardX2, "buffers", spv::DecorationCoherent), "scalar cache control: s_dcache_discard_x2 did not promote buffers to Coherent");

    const std::array<std::uint32_t, 14> bufGlcWb{
        0x7e200500u, 0x8f108210u, 0xf4210300u, 0x20000000u, 0xf4840000u, 0x00000000u, 0xf4200340u, 0x20000000u,
        0xbf8cc07fu, 0x800c0d0cu, 0x7e02020cu, 0xe0701000u, 0x80010100u, 0xbf810000u,
    };
    const auto mGlcWb = inspect(bufGlcWb, descUserData);
    Require(declared(mGlcWb, "buffers_coherent") && !decorated(mGlcWb, "buffers", spv::DecorationCoherent), "scalar cache control: s_dcache_wb unexpectedly acted as cache invalidation");

    const std::vector<std::uint32_t> bdaUserData{
        static_cast<std::uint32_t>(inputAddress), static_cast<std::uint32_t>(inputAddress >> 32u),
        static_cast<std::uint32_t>(outputAddress), static_cast<std::uint32_t>(outputAddress >> 32u),
    };
    const std::array<std::uint32_t, 12> bdaGlcOnly{
        0x7e200500u, 0x8f108210u, 0xf4010300u, 0x20000000u, 0xf4000340u, 0x20000000u,
        0xbf8cc07fu, 0x800c0d0cu, 0x7e02020cu, 0xdc708000u, 0x00020100u, 0xbf810000u,
    };
    const auto dedupBools = [](const std::vector<bool>& items) {
        std::vector<bool> out;
        for (const bool item : items) {
            if (out.empty() || out.back() != item) out.push_back(item);
        }
        return out;
    };

    const auto mBdaGlc = inspect(bdaGlcOnly, bdaUserData);
    Require(dedupBools(mBdaGlc.bdaReadCoherent) == std::vector<bool>{true, false}, "scalar cache control: s_load glc + plain BDA reads=[" + joinBools(mBdaGlc.bdaReadCoherent) + "]");

    const std::array<std::uint32_t, 14> bdaGlcDiscard{
        0x7e200500u, 0x8f108210u, 0xf4010300u, 0x20000000u, 0xf4a00000u, 0xfa000000u, 0xf4000340u, 0x20000000u,
        0xbf8cc07fu, 0x800c0d0cu, 0x7e02020cu, 0xdc708000u, 0x00020100u, 0xbf810000u,
    };
    const auto mBdaDiscard = inspect(bdaGlcDiscard, bdaUserData);
    Require(mBdaDiscard.bdaReadCoherent.size() >= 2u && dedupBools(mBdaDiscard.bdaReadCoherent) == std::vector<bool>{true}, "scalar cache control: s_load after s_dcache_discard BDA reads=[" + joinBools(mBdaDiscard.bdaReadCoherent) + "]");

    const std::array<std::uint32_t, 14> bdaPlainDiscard{
        0x7e200500u, 0x8f108210u, 0xf4a00000u, 0xfa000000u, 0xf4000300u, 0x20000000u, 0xf4000340u, 0x20000000u,
        0xbf8cc07fu, 0x800c0d0cu, 0x7e02020cu, 0xdc708000u, 0x00020100u, 0xbf810000u,
    };
    const auto mBdaPlainDiscard = inspect(bdaPlainDiscard, bdaUserData);
    Require(mBdaPlainDiscard.bdaReadCoherent.size() >= 2u && dedupBools(mBdaPlainDiscard.bdaReadCoherent) == std::vector<bool>{false}, "scalar cache control: s_dcache_discard without coherent ops BDA reads=[" + joinBools(mBdaPlainDiscard.bdaReadCoherent) + "]");
}

constexpr std::array<std::uint32_t, 71> ExecBufferWave32Code{
    0x7e200500u, 0x87109f10u, 0x8f108210u, 0x7d840080u, 0xbe923c6au, 0xbf880013u, 0x7e1402ffu, 0x11112222u,
    0x7e1602ffu, 0x33334444u, 0x7e1802ffu, 0x55556666u, 0x7e1a02ffu, 0x77778888u, 0xe0705010u, 0x80000a00u,
    0xe0705014u, 0x80000b00u, 0xe0705018u, 0x80000c00u, 0xe070501cu, 0x80000d00u, 0xbbfd0000u, 0xf4840000u,
    0x00000000u, 0x887e127eu, 0xbf8a0000u, 0x80119010u, 0xf4210500u, 0x22000000u, 0x80119410u, 0xf4204540u,
    0x22000000u, 0x80119810u, 0xf4214580u, 0x22000000u, 0xbf8cc07fu, 0xbe9e0300u, 0xbe9f0301u, 0xbeea0300u,
    0xbeeb0301u, 0xf4a0000fu, 0xfa000020u, 0xf4a00035u, 0xfa1ffffcu, 0x881e8300u, 0xbe9d03bfu, 0xf4a4000fu,
    0x3a000043u, 0xf47c0000u, 0x00000000u, 0xbf8cc07fu, 0x80119c10u, 0xf42005c0u, 0x22000000u, 0xbf8cc07fu,
    0x34040084u, 0x7e060214u, 0x7e080215u, 0x7e0a0216u, 0x7e0c0217u, 0xe0701000u, 0x80010302u, 0xe0701004u,
    0x80010402u, 0xe0701008u, 0x80010502u, 0xe070100cu, 0x80010602u, 0xbbfd0000u, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 71> ExecBufferWave64Code{
    0x7e200500u, 0x87109f10u, 0x8f108210u, 0x7d840080u, 0xbe92246au, 0xbf880013u, 0x7e1402ffu, 0x11112222u,
    0x7e1602ffu, 0x33334444u, 0x7e1802ffu, 0x55556666u, 0x7e1a02ffu, 0x77778888u, 0xe0705010u, 0x80000a00u,
    0xe0705014u, 0x80000b00u, 0xe0705018u, 0x80000c00u, 0xe070501cu, 0x80000d00u, 0xbbfd0000u, 0xf4840000u,
    0x00000000u, 0x88fe127eu, 0xbf8a0000u, 0x80119010u, 0xf4210500u, 0x22000000u, 0x80119410u, 0xf4204540u,
    0x22000000u, 0x80119810u, 0xf4214580u, 0x22000000u, 0xbf8cc07fu, 0xbe9e0300u, 0xbe9f0301u, 0xbeea0300u,
    0xbeeb0301u, 0xf4a0000fu, 0xfa000020u, 0xf4a00035u, 0xfa1ffffcu, 0x881e8300u, 0xbe9d03bfu, 0xf4a4000fu,
    0x3a000043u, 0xf47c0000u, 0x00000000u, 0xbf8cc07fu, 0x80119c10u, 0xf42005c0u, 0x22000000u, 0xbf8cc07fu,
    0x34040084u, 0x7e060214u, 0x7e080215u, 0x7e0a0216u, 0x7e0c0217u, 0xe0701000u, 0x80010302u, 0xe0701004u,
    0x80010402u, 0xe0701008u, 0x80010502u, 0xe070100cu, 0x80010602u, 0xbbfd0000u, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 66> ExecBdaWave32Code{
    0x7e200500u, 0x87109f10u, 0x8f108210u, 0x7d840080u, 0xbe923c6au, 0xbf880014u, 0x7e120280u, 0x7e1402ffu,
    0xa1a1b2b2u, 0x7e1602ffu, 0xc3c3d4d4u, 0x7e1802ffu, 0xe5e5f6f6u, 0x7e1a02ffu, 0x13572468u, 0xdc718010u,
    0x00000a09u, 0xdc718014u, 0x00000b09u, 0xdc718018u, 0x00000c09u, 0xdc71801cu, 0x00000d09u, 0xbbfd0000u,
    0xf4840000u, 0x00000000u, 0x887e127eu, 0xbf8a0000u, 0x80119010u, 0xf4010500u, 0x22000000u, 0x80119410u,
    0xf4004540u, 0x22000000u, 0x80119810u, 0xf4014580u, 0x22000000u, 0xbf8cc07fu, 0xbeea0300u, 0xbeeb0301u,
    0xf4a00035u, 0xfa000000u, 0xf4a40000u, 0xfa000040u, 0xf47c0000u, 0x00000000u, 0xbf8cc07fu, 0x80119c10u,
    0xf40005c0u, 0x22000000u, 0xbf8cc07fu, 0x34040084u, 0x7e060214u, 0x7e080215u, 0x7e0a0216u, 0x7e0c0217u,
    0xdc708000u, 0x00020302u, 0xdc708004u, 0x00020402u, 0xdc708008u, 0x00020502u, 0xdc70800cu, 0x00020602u,
    0xbbfd0000u, 0xbf810000u,
};

constexpr std::array<std::uint32_t, 66> ExecBdaWave64Code{
    0x7e200500u, 0x87109f10u, 0x8f108210u, 0x7d840080u, 0xbe92246au, 0xbf880014u, 0x7e120280u, 0x7e1402ffu,
    0xa1a1b2b2u, 0x7e1602ffu, 0xc3c3d4d4u, 0x7e1802ffu, 0xe5e5f6f6u, 0x7e1a02ffu, 0x13572468u, 0xdc718010u,
    0x00000a09u, 0xdc718014u, 0x00000b09u, 0xdc718018u, 0x00000c09u, 0xdc71801cu, 0x00000d09u, 0xbbfd0000u,
    0xf4840000u, 0x00000000u, 0x88fe127eu, 0xbf8a0000u, 0x80119010u, 0xf4010500u, 0x22000000u, 0x80119410u,
    0xf4004540u, 0x22000000u, 0x80119810u, 0xf4014580u, 0x22000000u, 0xbf8cc07fu, 0xbeea0300u, 0xbeeb0301u,
    0xf4a00035u, 0xfa000000u, 0xf4a40000u, 0xfa000040u, 0xf47c0000u, 0x00000000u, 0xbf8cc07fu, 0x80119c10u,
    0xf40005c0u, 0x22000000u, 0xbf8cc07fu, 0x34040084u, 0x7e060214u, 0x7e080215u, 0x7e0a0216u, 0x7e0c0217u,
    0xdc708000u, 0x00020302u, 0xdc708004u, 0x00020402u, 0xdc708008u, 0x00020502u, 0xdc70800cu, 0x00020602u,
    0xbbfd0000u, 0xbf810000u,
};

void RunExecution(AgcDriver::VulkanDevice& device, GuestBlock& guest, bool bda, std::uint32_t waveSize, const ShaderRecompiler::SpirvTarget& target, const std::string& label) {
    const std::uint32_t threads = waveSize * 2u;
    std::memset(guest.Data(), 0xee, BlockBytes);
    auto* words = reinterpret_cast<std::uint32_t*>(guest.Data());
    for (std::uint32_t i = 0; i < 16u; ++i) words[i] = 0xdead0000u + i;

    const auto base = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(guest.Data()));
    const std::uint64_t inputAddress = base + InputOffset;
    const std::uint64_t outputAddress = base + OutputOffset;

    std::vector<std::uint32_t> userData;
    std::span<const std::uint32_t> code;
    if (bda) {
        userData = {
            static_cast<std::uint32_t>(inputAddress), static_cast<std::uint32_t>(inputAddress >> 32u),
            static_cast<std::uint32_t>(outputAddress), static_cast<std::uint32_t>(outputAddress >> 32u),
        };
        code = waveSize == 32u ? std::span<const std::uint32_t>(ExecBdaWave32Code) : std::span<const std::uint32_t>(ExecBdaWave64Code);
    } else {
        const auto inDesc = BufferDescriptor(inputAddress, 256u);
        const auto outDesc = BufferDescriptor(outputAddress, threads * 16u);
        userData = {
            inDesc[0], inDesc[1], inDesc[2], inDesc[3],
            outDesc[0], outDesc[1], outDesc[2], outDesc[3],
        };
        code = waveSize == 32u ? std::span<const std::uint32_t>(ExecBufferWave32Code) : std::span<const std::uint32_t>(ExecBufferWave64Code);
    }

    const auto result = Compile(code, threads, waveSize, userData, target);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();

    const std::array<std::uint32_t, 4> expected = bda
        ? std::array<std::uint32_t, 4>{0xa1a1b2b2u, 0xc3c3d4d4u, 0xe5e5f6f6u, 0x13572468u}
        : std::array<std::uint32_t, 4>{0x11112222u, 0x33334444u, 0x55556666u, 0x77778888u};

    const auto* output = reinterpret_cast<const std::uint32_t*>(guest.Data() + OutputOffset);
    for (std::uint32_t tid = 0; tid < threads; ++tid) {
        for (std::uint32_t slot = 0; slot < 4u; ++slot) {
            const std::uint32_t actual = output[tid * 4u + slot];
            Require(actual == expected[slot], "scalar cache control (" + label + ") lane " + std::to_string(tid) + " slot " + std::to_string(slot) + " is " + Hex(actual) + ", expected " + Hex(expected[slot]));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestBlock guest;
        const auto base = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(guest.Data()));
        const auto native = device->Target();
        const auto split = device->ComputeTarget(32);

        VerifySpirvContracts(native, base + InputOffset, base + OutputOffset);
        if (native.subgroupSize < 32u) {
            std::printf("execution skipped, subgroup size %u cannot hold a wave32\n", native.subgroupSize);
        } else {
            for (const bool bda : {false, true}) {
                const std::string kind = bda ? "bda" : "buffer";
                RunExecution(*device, guest, bda, 32u, native, kind + " wave32");
                RunExecution(*device, guest, bda, 64u, native, kind + " wave64");
                if (split.subgroupSize != native.subgroupSize) {
                    RunExecution(*device, guest, bda, 64u, split, kind + " wave64 split");
                }
            }
        }
        std::puts("scalar cache control tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
