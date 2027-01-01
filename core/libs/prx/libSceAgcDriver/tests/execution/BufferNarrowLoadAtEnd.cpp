#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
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

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t Slots = 4;
constexpr std::uint32_t Checked = 3;
constexpr std::uint32_t Fill = 0xdeadbeefu;
constexpr std::uint32_t RawWord3 = 0x31016facu;
constexpr std::uint32_t Format8UInt = 5;
constexpr std::uint32_t Format16UInt = 11;
alignas(256) std::array<std::uint8_t, 256> Input{};
alignas(256) std::array<std::uint32_t, Lanes * Slots> Output{};

alignas(256) constexpr std::array<std::uint32_t, 15> Code{
    0x34020084, 0xe0201000, 0x80000200, 0xe0281000, 0x80000300, 0xe0002000, 0x80010400, 0xbf8c0000,
    0xe0701000, 0x80020201, 0xe0701004, 0x80020301, 0xe0701008, 0x80020401, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 5> StoreCode{0x4a0200ff, 0x00000080, 0xe0601000, 0x80000100, 0xbf810000};

constexpr const char* Names[Checked] = {"buffer_load_ubyte", "buffer_load_ushort", "buffer_load_format_x"};

std::array<std::uint32_t, 4> Descriptor(const void* data, std::uint32_t stride, std::uint32_t records, std::uint32_t word3) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), records, word3};
}

std::uint32_t Element(const std::uint8_t* view, std::uint32_t bytes, std::uint32_t offset, std::uint32_t size) {
    if (offset + size > bytes) return 0u;
    std::uint32_t value = 0;
    for (std::uint32_t byte = 0; byte < size; ++byte) value |= static_cast<std::uint32_t>(view[offset + byte]) << (byte * 8u);
    return value;
}

std::uint8_t Initial(std::size_t index) {
    return static_cast<std::uint8_t>((index * 38u + 11u) | 1u);
}

void Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData) {
    for (std::size_t index = 0; index < Input.size(); ++index) Input[index] = Initial(index);
    Output.fill(Fill);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Store(AgcDriver::VulkanDevice& device, std::uint32_t misalignment, std::uint32_t bytes) {
    const std::size_t first = 128u + misalignment;
    const auto descriptor = Descriptor(Input.data() + first, 0u, bytes, RawWord3);
    Dispatch(device, StoreCode, descriptor);
    for (std::size_t index = 0; index < Input.size(); ++index) {
        const auto expected = index >= first && index < first + bytes ? static_cast<std::uint8_t>(0x80u + index - first) : Initial(index);
        if (Input[index] == expected) continue;
        char text[160];
        std::snprintf(text, sizeof(text), "buffer_store_byte into a view of %u bytes at +%u left 0x%02x in byte %d of the view, expected 0x%02x", bytes, misalignment, Input[index], static_cast<int>(index) - static_cast<int>(first), expected);
        throw std::runtime_error(std::string("buffer narrow store at end: ") + text);
    }
}

void Run(AgcDriver::VulkanDevice& device, std::uint32_t misalignment, std::uint32_t bytes, std::uint32_t size) {
    const auto* view = Input.data() + 128u + misalignment;
    const auto format = size == 2u ? Format16UInt : Format8UInt;
    std::vector<std::uint32_t> userData;
    for (const auto& descriptor : {Descriptor(view, 0u, bytes, RawWord3), Descriptor(view, size, bytes / size, (format << 12u) | 4u), Descriptor(Output.data(), 0u, sizeof(Output), RawWord3)}) {
        userData.insert(userData.end(), descriptor.begin(), descriptor.end());
    }
    Dispatch(device, Code, userData);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const std::array<std::uint32_t, Checked> expected{Element(view, bytes, lane, 1u), Element(view, bytes, lane, 2u), Element(view, bytes, lane * size, size)};
        for (std::uint32_t slot = 0; slot < Checked; ++slot) {
            const auto actual = Output[lane * Slots + slot];
            if (actual == expected[slot]) continue;
            char text[160];
            std::snprintf(text, sizeof(text), "%s of element %u in a view of %u bytes at +%u (format %u) is 0x%08x, expected 0x%08x", Names[slot], lane, bytes, misalignment, format, actual, expected[slot]);
            throw std::runtime_error(std::string("buffer narrow load at end: ") + text);
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        for (std::uint32_t misalignment = 0; misalignment < 4u; ++misalignment) {
            for (std::uint32_t bytes = 1; bytes <= 9u; ++bytes) {
                Run(*device, misalignment, bytes, 1u);
                Store(*device, misalignment, bytes);
                if (misalignment % 2u == 0u && bytes % 2u == 0u) Run(*device, misalignment, bytes, 2u);
            }
        }
        std::puts("buffer narrow load at end tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
