#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Inputs = 8;
constexpr std::uint32_t Results = 16;
constexpr std::uint32_t Format32_32UInt = 62;
constexpr std::uint32_t Format8_8_8_8UNorm = 56;
constexpr std::uint32_t Format32_32_32_32UInt = 77;
constexpr std::uint32_t Type2D = 9;
alignas(256) std::array<std::uint32_t, Threads * Inputs> Input{};
alignas(256) std::array<std::uint32_t, Threads * Results> Output{};
alignas(4096) std::array<std::array<std::uint32_t, 1024>, 2> Texels{};

alignas(256) constexpr std::array<std::uint32_t, 22> StoreFirst{
    0x34020085, 0x34060086, 0xe0381000, 0x80000401, 0x7e100300, 0x7e120280, 0x7e140304, 0x7e160305,
    0xf0200308, 0x00020a08, 0x7e180306, 0x7e1a0307, 0xf05c2308, 0x00020c08, 0xf0000308, 0x00020e08,
    0xbf8c3f70, 0xe0741000, 0x80010c03, 0xe0741008, 0x80010e03, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 32> AtomicFirst{
    0x34020085, 0x34060086, 0xe0381000, 0x80000401, 0x7e100300, 0x7e120280, 0xf0000308, 0x00020e08,
    0x7e180304, 0x7e1a0305, 0xf05c2308, 0x00020c08, 0xf0000308, 0x00021208, 0x7e140306, 0x7e160307,
    0xf0200308, 0x00020a08, 0x7e200280, 0x7e220280, 0xf0442308, 0x00021008, 0xbf8c3f70, 0xe0741000,
    0x80010e03, 0xe0741008, 0x80010c03, 0xe0741010, 0x80011203, 0xe0741018, 0x80011003, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 35> TwoImages{
    0x34020085, 0x34060086, 0xe0381000, 0x80000401, 0x7e100300, 0x7e120280, 0x7e140304, 0x7e160305,
    0xf0200308, 0x00020a08, 0x7e180306, 0x7e1a0307, 0xf05c2308, 0x00020c08, 0xf0000308, 0x00020e08,
    0xbf8c3f70, 0xe0741000, 0x80010c03, 0xe0741008, 0x80010e03, 0xf0200308, 0x00040a08, 0x7e180306,
    0x7e1a0307, 0xf05c2308, 0x00040c08, 0xf0000308, 0x00040e08, 0xbf8c3f70, 0xe0741010, 0x80010c03,
    0xe0741018, 0x80010e03, 0xbf810000,
};

constexpr std::array<std::array<std::uint64_t, 2>, 8> Edges{{
    {0x00000001ffffffffull, 0x0000000200000000ull}, {0x0000000200000000ull, 0x00000001ffffffffull},
    {0xffffffff00000000ull, 0x00000000ffffffffull}, {0x00000000ffffffffull, 0xffffffff00000000ull},
    {0x8000000000000001ull, 0x0000000180000000ull}, {0x0000000500000003ull, 0x0000000300000005ull},
    {0u, 0x0000000100000000ull}, {0x1111111122222222ull, 0x1111111122222222ull},
}};

std::uint64_t Word(const std::uint32_t* words) {
    return words[0] | static_cast<std::uint64_t>(words[1]) << 32u;
}

void SetWord(std::uint32_t* words, std::uint64_t value) {
    words[0] = static_cast<std::uint32_t>(value);
    words[1] = static_cast<std::uint32_t>(value >> 32u);
}

std::uint64_t Initial(std::uint32_t tid) {
    return (static_cast<std::uint64_t>(0x40000000u + tid) << 32u) | (0xc0000000u - 3u * tid);
}

void FillInput() {
    std::uint64_t state = 0x9e3779b97f4a7c15ull;
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        auto* words = &Input[tid * Inputs];
        for (std::uint32_t j = 0; j < 2u; ++j) {
            state = state * 6364136223846793005ull + 1442695040888963407ull;
            SetWord(words + 2u * j, state ^ (state << 29u));
        }
        if (tid < Edges.size()) {
            SetWord(words, Edges[tid][0]);
            SetWord(words + 2, Edges[tid][1]);
        }
    }
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::array<std::uint32_t, 8> TextureDescriptor(const void* data, std::uint32_t width, std::uint32_t height, std::uint32_t format) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((width - 1u) & 3u) << 30u),
        ((width - 1u) >> 2u) | ((height - 1u) << 14u),
        0xfacu | (Type2D << 28u),
        0u, 0u, 0u, 0u,
    };
}

std::vector<std::uint32_t> UserData(std::uint32_t surface) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(Output.size() * 4u));
    const auto texture = TextureDescriptor(Texels[surface].data(), Threads, 1u, Format32_32UInt);
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    std::copy(texture.begin(), texture.end(), userData.begin() + 8);
    return userData;
}

ShaderRecompiler::RecompileResult Compile(std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, const ShaderRecompiler::SpirvTarget& target) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Run(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::uint32_t surface) {
    Output.fill(0xdeadbeefu);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) SetWord(&Texels[surface][2u * tid], Initial(tid));
    const auto userData = UserData(surface);
    const auto result = Compile(code, userData, device.Target());
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

std::string Hex(std::uint64_t value) {
    char text[24];
    std::snprintf(text, sizeof(text), "0x%016llx", static_cast<unsigned long long>(value));
    return text;
}

void Expect(const char* program, const char* what, std::uint32_t tid, std::uint32_t slot, std::uint64_t expected) {
    const auto got = Word(&Output[tid * Results + 2u * slot]);
    Require(got == expected, std::string(program) + ": thread " + std::to_string(tid) + " " + what + " " + Hex(got) + ", expected " + Hex(expected));
}

void CheckStoreFirst(AgcDriver::VulkanDevice& device) {
    Run(device, StoreFirst, 0u);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto a = Word(&Input[tid * Inputs]);
        const auto b = Word(&Input[tid * Inputs + 2u]);
        Expect("store, 64-bit atomic max, load", "the atomic returned", tid, 0u, a);
        Expect("store, 64-bit atomic max, load", "the load returned", tid, 1u, std::max(a, b));
    }
}

void CheckAtomicFirst(AgcDriver::VulkanDevice& device) {
    Run(device, AtomicFirst, 1u);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto a = Word(&Input[tid * Inputs]);
        const auto b = Word(&Input[tid * Inputs + 2u]);
        const auto initial = Initial(tid);
        Expect("load, 64-bit atomic max, load, store", "the first load returned", tid, 0u, initial);
        Expect("load, 64-bit atomic max, load, store", "the atomic returned", tid, 1u, initial);
        Expect("load, 64-bit atomic max, load, store", "the load after the atomic returned", tid, 2u, std::max(initial, a));
        Expect("load, 64-bit atomic max, load, store", "the atomic after the store returned", tid, 3u, b);
    }
}

// Two 8888 texels per thread word, bytes 0x00 or 0xff only, so the UNORM load is exact (0.0 or 1.0).
std::uint64_t NarrowTexels(std::uint32_t tid) {
    constexpr std::array<std::uint32_t, 3> Patterns{0x000000ffu, 0x0000ff00u, 0x0000ffffu};
    return (static_cast<std::uint64_t>(Patterns[(2u * tid + 1u) % 3u]) << 32u) | Patterns[(2u * tid) % 3u];
}

// A two-component load of an 8888 UNORM texel returns R and G as floats.
std::uint64_t UnormPair(std::uint32_t texel) {
    const auto unorm = [](std::uint32_t byte) { return byte == 0u ? 0u : 0x3f800000u; };
    return (static_cast<std::uint64_t>(unorm((texel >> 8u) & 0xffu)) << 32u) | unorm(texel & 0xffu);
}

void CheckNarrowSecondImage(AgcDriver::VulkanDevice& device) {
    Output.fill(0xdeadbeefu);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        SetWord(&Texels[0][2u * tid], Initial(tid));
        SetWord(&Texels[1][2u * tid], NarrowTexels(tid));
    }
    auto userData = UserData(0u);
    userData.resize(24u, 0u);
    const auto narrow = TextureDescriptor(Texels[1].data(), Threads, 1u, Format8_8_8_8UNorm);
    std::copy(narrow.begin(), narrow.end(), userData.begin() + 16);
    const auto result = Compile(TwoImages, userData, device.Target());
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(TwoImages.data()));
    device.WaitIdle();
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto a = Word(&Input[tid * Inputs]);
        const auto b = Word(&Input[tid * Inputs + 2u]);
        Expect("two images, the second an 8888 T#", "the first image's atomic returned", tid, 0u, a);
        Expect("two images, the second an 8888 T#", "the first image's load returned", tid, 1u, std::max(a, b));
        Expect("two images, the second an 8888 T#", "the 8888 image's load returned", tid, 3u, UnormPair(Texels[1][tid]));
        Require(Word(&Texels[1][2u * tid]) == NarrowTexels(tid), "two images, the second an 8888 T#: thread " + std::to_string(tid) + " changed the 8888 image's memory to " + Hex(Word(&Texels[1][2u * tid])));
    }
}

void CheckWideSecondImageRefused(AgcDriver::VulkanDevice& device) {
    auto userData = UserData(0u);
    userData.resize(24u, 0u);
    const auto wide = TextureDescriptor(Texels[1].data(), Threads / 2u, 1u, Format32_32_32_32UInt);
    std::copy(wide.begin(), wide.end(), userData.begin() + 16);
    try {
        const auto result = Compile(TwoImages, userData, device.Target());
        device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(TwoImages.data()));
        device.WaitIdle();
    } catch (const std::exception& error) {
        Require(std::string(error.what()).find("64-bit atomic image descriptor uses an unsupported format 77") != std::string::npos, std::string("a 16-byte T# beside 64-bit atomics failed for another reason: ") + error.what());
        return;
    }
    throw std::runtime_error("64-bit atomics through a 16-byte T# were not refused");
}

bool HasImageFormat(std::span<const std::uint32_t> words, std::uint32_t format) {
    for (std::size_t at = 5; at < words.size();) {
        const auto count = words[at] >> 16u;
        if (count == 0u) return false;
        if ((words[at] & 0xffffu) == spv::OpTypeImage && count >= 9u && words[at + 8u] == format) return true;
        at += count;
    }
    return false;
}

void CheckOtherForm(const ShaderRecompiler::SpirvTarget& deviceTarget) {
    auto target = deviceTarget;
    std::vector<std::uint32_t> capabilities(target.supportedCapabilities.begin(), target.supportedCapabilities.end());
    const auto native = std::ranges::find(capabilities, static_cast<std::uint32_t>(spv::CapabilityInt64ImageEXT));
    const bool locked = native != capabilities.end();
    if (locked) capabilities.erase(native);
    else capabilities.push_back(spv::CapabilityInt64ImageEXT);
    target.supportedCapabilities = capabilities;
    const auto userData = UserData(0u);
    for (const auto code : {std::span<const std::uint32_t>(StoreFirst), std::span<const std::uint32_t>(AtomicFirst)}) {
        const auto result = Compile(code, userData, target);
        const auto words = result.spirv.Words();
        Require(HasImageFormat(words, locked ? spv::ImageFormatRg32ui : spv::ImageFormatR64ui) && !HasImageFormat(words, locked ? spv::ImageFormatR64ui : spv::ImageFormatRg32ui),
            std::string("a store beside 64-bit image atomics did not build its image as ") + (locked ? "Rg32ui under the texel lock" : "R64ui"));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        FillInput();
        CheckStoreFirst(*device);
        CheckAtomicFirst(*device);
        CheckOtherForm(device->Target());
        CheckNarrowSecondImage(*device);
        CheckWideSecondImageRefused(*device);
        std::puts("64-bit image atomics with stores tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
