#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "IntermediateRepresentation/IrMetadata/DescriptorBinding.hpp"
#include "VulkanTestDevice.hpp"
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
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Results = 4;
constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Records = 64;
constexpr std::uint32_t PairSite = 0x1c;
constexpr std::uint32_t DwordSite = 0x2c;
constexpr std::uint32_t OffsetRegister = 11;
constexpr std::uint32_t NullOffset = 0x7du;
alignas(256) std::array<std::uint32_t, 4> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "lifted scalar offsets: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, false, true);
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

struct Copy {
    std::int32_t pair = 0;
    std::int32_t dword = 0;
    std::uint32_t scalarOffset = 0;
    std::uint32_t dwordOffsetRegister = OffsetRegister;

    std::vector<std::uint32_t> Words() const {
        const auto word1 = [](std::uint32_t reg, std::int32_t offset) { return (reg << 25u) | (static_cast<std::uint32_t>(offset) & 0x1fffffu); };
        return {
            0xe0300000u, 0x80000200u, 0xbf8c3f70u, 0x7e1e0502u, 0xbe8c0308u, 0xbe8d0309u, 0xbe8e030au,
            0xf4240406u, word1(OffsetRegister, pair),
            0xbf800000u, 0xbf800000u,
            0xf4200486u, word1(dwordOffsetRegister, dword),
            0xbf8cc07fu, 0x7e060210u, 0x7e080211u, 0x7e0a0212u, 0x340c0084u,
            0xe0701000u, 0x80010306u, 0xe0701004u, 0x80010406u, 0xe0701008u, 0x80010506u,
            0xbf810000u,
        };
    }
};

const std::array<Copy, 6> Copies{{
    {0x4, 0x10, 0u},
    {0x8, 0x0, 4u},
    {-4, 0x14, 8u},
    {-4, 0x4, 0u},
    {0x38, 0x3c, 4u},
    {0xffffc, -0x100000, 0x40u},
}};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

struct Built {
    std::vector<std::uint32_t> code;
    std::vector<std::uint32_t> userData;
    std::array<ShaderRecompiler::MemoryRegion, 2> memory{};
    ShaderRecompiler::RecompileResult result;
};

Built Build(GuestBlock& guest, const Copy& copy) {
    Built built;
    built.code = copy.Words();
    built.userData.assign(12, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    const auto data = BufferDescriptor(guest.Data(), Records);
    std::copy(input.begin(), input.end(), built.userData.begin());
    std::copy(output.begin(), output.end(), built.userData.begin() + 4);
    std::copy(data.begin(), data.begin() + 3, built.userData.begin() + 8);
    built.userData[OffsetRegister] = copy.scalarOffset;
    const std::span<const std::uint32_t> code(built.code);
    const std::span<const std::uint8_t> guestBytes(guest.Data(), 256);
    built.memory = {{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}, {reinterpret_cast<std::uintptr_t>(guest.Data()), std::as_bytes(guestBytes)}}};
    return built;
}

ShaderRecompiler::RecompileRequest RequestFor(Built& built, AgcDriver::VulkanDevice& device, const std::vector<std::uint32_t>& lifted, std::uint32_t pushBytes) {
    const std::span<const std::uint32_t> code(built.code);
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, built.userData, compute, std::nullopt, std::nullopt, built.memory},
        device.Target(),
        {0, 0, 0, pushBytes}
    };
    request.useCache = false;
    request.context.liftedOffsets = lifted;
    return request;
}

struct Outcome {
    std::vector<std::uint32_t> spirv;
    std::vector<std::uint32_t> output;
    std::vector<std::uint32_t> liftedValues;
};

Outcome Run(AgcDriver::VulkanDevice& device, GuestBlock& guest, const Copy& copy, const std::vector<std::uint32_t>& lifted, std::uint32_t pushBytes, std::uint32_t tamper = 0u) {
    auto built = Build(guest, copy);
    const auto request = RequestFor(built, device, lifted, pushBytes);
    auto result = ShaderRecompiler::Recompile(request);
    if (tamper != 0u) {
        Require(!result.liftedOffsetValues.empty(), "lifted scalar offsets: nothing to tamper with");
        const auto word = result.shaderDataDwords - static_cast<std::uint32_t>(result.liftedOffsetValues.size());
        if (pushBytes != 0u) {
            std::uint32_t value = 0;
            std::memcpy(&value, result.pushConstants.data() + word * 4u, 4u);
            value += tamper;
            std::memcpy(result.pushConstants.data() + word * 4u, &value, 4u);
        } else {
            const auto data = std::ranges::find_if(result.bindings, [](const ShaderRecompiler::DescriptorBinding& binding) { return binding.role == ShaderRecompiler::DescriptorRole::ShaderData; });
            Require(data != result.bindings.end(), "lifted scalar offsets: no shader data binding");
            data->guestDescriptor[word] += tamper;
        }
    }
    Input.fill(0x31016facu);
    Output.fill(0xdeadbeefu);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(built.code.data()));
    device.WaitIdle();
    const auto words = result.spirv.Words();
    return {std::vector<std::uint32_t>(words.begin(), words.end()), std::vector<std::uint32_t>(Output.begin(), Output.end()), result.liftedOffsetValues};
}

std::string Describe(const Copy& copy, std::uint32_t pushBytes) {
    return "copy (pair " + Hex(static_cast<std::uint32_t>(copy.pair)) + ", dword " + Hex(static_cast<std::uint32_t>(copy.dword)) + ", s11 " + Hex(copy.scalarOffset) + (pushBytes != 0u ? ", push data)" : ", shader data buffer)");
}

void RequireSameOutput(const Outcome& actual, const Outcome& literal, const std::string& what) {
    for (std::size_t index = 0; index < literal.output.size(); ++index) {
        if (index % Results == Results - 1u) continue;
        Require(actual.output[index] == literal.output[index], what + ": word " + std::to_string(index) + " is " + Hex(actual.output[index]) + ", the literal module wrote " + Hex(literal.output[index]));
    }
}

bool Throws(AgcDriver::VulkanDevice& device, GuestBlock& guest, const Copy& copy, const std::vector<std::uint32_t>& lifted, std::uint32_t pushBytes) {
    try {
        auto built = Build(guest, copy);
        static_cast<void>(ShaderRecompiler::Recompile(RequestFor(built, device, lifted, pushBytes)));
    } catch (const ShaderRecompiler::LiftedOffsetError&) {
        return true;
    }
    return false;
}

void VerifyLayout(AgcDriver::VulkanDevice& device, GuestBlock& guest, std::uint32_t pushBytes) {
    const std::vector<std::uint32_t> both{PairSite, DwordSite};
    std::vector<std::uint32_t> liftedModule;
    std::vector<std::vector<std::uint32_t>> literalModules;
    bool someRead = false;
    for (const auto& copy : Copies) {
        const auto what = Describe(copy, pushBytes);
        const auto literal = Run(device, guest, copy, {}, pushBytes);
        Require(literal.liftedValues.empty(), what + ": a literal build has lifted values");
        for (std::size_t index = 0; index < literal.output.size(); ++index) {
            if (index % Results != Results - 1u) Require(literal.output[index] != 0xdeadbeefu, what + ": the literal module did not store word " + std::to_string(index));
            someRead = someRead || (literal.output[index] & 0xffffff00u) == 0xa0000000u;
        }
        const auto lifted = Run(device, guest, copy, both, pushBytes);
        RequireSameOutput(lifted, literal, what + ", lifted");
        Require(lifted.liftedValues == std::vector<std::uint32_t>{static_cast<std::uint32_t>(copy.pair), static_cast<std::uint32_t>(copy.dword)}, what + ": the lifted values are not the copy's immediates");
        if (liftedModule.empty()) liftedModule = lifted.spirv;
        Require(lifted.spirv == liftedModule, what + ": the lifted module differs from the first copy's");
        literalModules.push_back(literal.spirv);
        for (const auto& wrong : {std::vector<std::uint32_t>{PairSite}, std::vector<std::uint32_t>{DwordSite}}) {
            RequireSameOutput(Run(device, guest, copy, wrong, pushBytes), literal, what + ", lifted at one site only");
        }
        const auto tampered = Run(device, guest, copy, both, pushBytes, 0x8u);
        bool differs = false;
        for (std::size_t index = 0; index < literal.output.size(); ++index) differs = differs || (index % Results != Results - 1u && tampered.output[index] != literal.output[index]);
        if (copy.pair >= 0 && copy.pair + 8 < static_cast<std::int32_t>(Records)) Require(differs, what + ": a wrong lifted value did not change the output (negative control)");
    }
    Require(someRead, "lifted scalar offsets: no copy read the guest buffer");
    for (std::size_t first = 0; first < literalModules.size(); ++first) {
        for (std::size_t second = first + 1u; second < literalModules.size(); ++second) Require(literalModules[first] != literalModules[second], "lifted scalar offsets: the literal modules of copies " + std::to_string(first) + " and " + std::to_string(second) + " are the same, so the test proves nothing");
    }
}

void VerifyRefusals(AgcDriver::VulkanDevice& device, GuestBlock& guest) {
    const auto& copy = Copies[0];
    Require(!Throws(device, guest, copy, {PairSite, DwordSite}, 128u), "refusals: the control build failed");
    Require(Throws(device, guest, copy, {PairSite, DwordSite + 4u}, 128u), "refusals: the second word of a load was accepted");
    Require(Throws(device, guest, copy, {PairSite - 4u}, 128u), "refusals: the instruction word before a load was accepted");
    Require(Throws(device, guest, copy, {0x0}, 128u), "refusals: a MUBUF offset was accepted");
    Require(Throws(device, guest, copy, {0x10}, 128u), "refusals: an s_mov was accepted");
    Require(Throws(device, guest, copy, {DwordSite, PairSite}, 128u), "refusals: an unsorted set was accepted");
    Copy nullOffset = copy;
    nullOffset.dwordOffsetRegister = NullOffset;
    Require(!Throws(device, guest, nullOffset, {PairSite}, 128u), "refusals: the null-offset control build failed");
    Require(Throws(device, guest, nullOffset, {DwordSite}, 128u), "refusals: a load with the null offset was accepted");
    const auto literal = [&] {
        auto built = Build(guest, copy);
        return ShaderRecompiler::Recompile(RequestFor(built, device, {}, 128u));
    }();
    Require(literal.shaderDataDwords != 0u && literal.shaderDataDwords + 2u <= 32u, "refusals: unexpected shader data size " + std::to_string(literal.shaderDataDwords));
    const auto tight = literal.shaderDataDwords * 4u;
    Require(!Throws(device, guest, copy, {}, tight), "refusals: the literal build does not fit its own push block");
    Require(Throws(device, guest, copy, {PairSite, DwordSite}, tight), "refusals: lifted words that do not fit the push block were accepted");
    Require(!Throws(device, guest, copy, {PairSite, DwordSite}, tight + 8u), "refusals: lifted words that fit the push block were refused");
}

}

int main(int argc, char** argv) {
    try {
        const std::string part = argc == 2 ? argv[1] : "push";
        if (part != "push" && part != "shader-data" && part != "refusals") {
            std::cerr << "lifted scalar offsets: unknown part " << part << '\n';
            return 1;
        }
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestBlock guest;
        std::memset(guest.Data(), 0, BlockBytes);
        for (std::uint32_t i = 0; i < 64; ++i) {
            const std::uint32_t value = 0xa0000000u | i;
            std::memcpy(guest.Data() + i * 4u, &value, sizeof(value));
        }
        if (part == "push") VerifyLayout(*device, guest, 128u);
        if (part == "shader-data") VerifyLayout(*device, guest, 0u);
        if (part == "refusals") VerifyRefusals(*device, guest);
        std::printf("lifted scalar offset tests passed (%s)\n", part.c_str());
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
