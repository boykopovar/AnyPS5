#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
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
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>
#include <spirv/unified1/spirv.hpp>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t LaneBytes = 16;
constexpr std::uint32_t RegionBytes = Threads * LaneBytes;
constexpr std::uint32_t Cases = 12;
constexpr std::uint8_t FillByte = 0xAB;
constexpr std::size_t BlockBytes = 65536;

struct StoreCase {
    const char* name;
    std::uint32_t opcode;
    std::uint32_t components;
    std::uint32_t selectors;
};

struct FormatCase {
    const char* name;
    std::uint32_t id;
    std::uint32_t channels;
    std::array<std::uint32_t, 4> bits;
};

constexpr std::uint32_t DstSel(std::uint32_t x, std::uint32_t y, std::uint32_t z, std::uint32_t w) {
    return (x & 7u) | ((y & 7u) << 3u) | ((z & 7u) << 6u) | ((w & 7u) << 9u);
}

constexpr std::uint32_t Identity = DstSel(4, 5, 6, 7);
constexpr std::uint32_t Reversed = DstSel(7, 6, 5, 4);

constexpr std::array<StoreCase, Cases> StoreCases{{
    {"buffer_store_format_x", 4u, 1u, Identity},
    {"buffer_store_format_x reversed", 4u, 1u, Reversed},
    {"buffer_store_format_xy", 5u, 2u, Identity},
    {"buffer_store_format_xy reversed", 5u, 2u, Reversed},
    {"buffer_store_format_xyz", 6u, 3u, Identity},
    {"buffer_store_format_xyz reversed", 6u, 3u, Reversed},
    {"buffer_store_format_xyzw", 7u, 4u, Identity},
    {"buffer_store_format_xyzw reversed", 7u, 4u, Reversed},
    {"buffer_store_format_xyzw x,x,x,x", 7u, 4u, DstSel(4, 4, 4, 4)},
    {"buffer_store_format_xyzw 0,0,0,0", 7u, 4u, DstSel(0, 0, 0, 0)},
    {"buffer_store_format_xyzw y,x,w,z", 7u, 4u, DstSel(5, 4, 7, 6)},
    {"buffer_store_format_xyzw z,0,x,1", 7u, 4u, DstSel(6, 0, 4, 1)},
}};

constexpr std::array<FormatCase, 5> Formats{{
    {"8_8_8_8_UINT", 60u, 4u, {8u, 8u, 8u, 8u}},
    {"32_32_32_32_UINT", 75u, 4u, {32u, 32u, 32u, 32u}},
    {"16_16_UINT", 27u, 2u, {16u, 16u, 0u, 0u}},
    {"32_UINT", 20u, 1u, {32u, 0u, 0u, 0u}},
    {"32_32_32_UINT", 72u, 3u, {32u, 32u, 32u, 0u}},
}};

alignas(256) std::array<std::uint32_t, Threads * 4u> Input{};
alignas(256) std::array<std::uint8_t, RegionBytes * Cases> Scratch{};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes, std::uint32_t word3) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, word3};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%02x", value);
    return text;
}

std::array<std::uint32_t, 4> ExpectedChannels(std::uint32_t channels, std::uint32_t selectors, const std::array<std::uint32_t, 4>& slots) {
    const auto select = [&](std::uint32_t index) { return (selectors >> (index * 3u)) & 7u; };
    const auto names = [](std::uint32_t selector) { return (selector & 4u) != 0u; };
    const auto source = [&](std::uint32_t selector, bool reversed) {
        std::uint32_t value = selector == 1u ? 1u : 0u;
        for (std::uint32_t index = 0; index < 4u; ++index) {
            if (selector == 4u + index) value = slots[reversed ? 3u - index : index];
        }
        return value;
    };
    std::array<std::uint32_t, 4> result{};
    if (channels == 1u) {
        result[0] = select(0) == 4u ? slots[0] : slots[3];
        return result;
    }
    const bool xIsX = select(0) == 4u;
    const bool yNames = names(select(1));
    const bool zConstant = !names(select(2));
    const bool pair = yNames && zConstant;
    const bool neither = !yNames && zConstant;
    if (channels == 2u) {
        result[0] = xIsX ? slots[0] : (neither ? slots[0] : (pair ? slots[1] : slots[3]));
        result[1] = xIsX ? (pair ? slots[1] : slots[3]) : (neither ? slots[3] : slots[0]);
        return result;
    }
    if (channels == 3u) {
        for (std::uint32_t component = 0; component < 3u; ++component) result[component] = slots[component];
        return result;
    }
    const bool own = select(1) == 5u;
    for (std::uint32_t component = 0; component < 4u; ++component) {
        result[component] = own ? source(select(component), false) : source(select(3u - component), true);
    }
    return result;
}

std::array<std::uint8_t, LaneBytes> ExpectedSlot(const FormatCase& format, const StoreCase& item, const std::array<std::uint32_t, 4>& slots) {
    std::array<std::uint8_t, LaneBytes> expected{};
    expected.fill(FillByte);
    const auto channels = ExpectedChannels(format.channels, item.selectors, slots);
    std::uint32_t offset = 0;
    for (std::uint32_t component = 0; component < format.channels; ++component) {
        const auto bits = format.bits[component];
        const auto mask = bits == 32u ? 0xffffffffu : ((1u << bits) - 1u);
        const auto value = channels[component] & mask;
        for (std::uint32_t byte = 0; byte < bits / 8u; ++byte) {
            expected[offset + byte] = static_cast<std::uint8_t>(value >> (byte * 8u));
        }
        offset += bits / 8u;
    }
    return expected;
}

std::vector<std::uint32_t> BuildCode() {
    std::vector<std::uint32_t> code{0x34020084u, 0xe0381000u, 0x80010401u, 0xbf8c3f70u};
    for (std::uint32_t index = 0; index < Cases; ++index) {
        const auto& item = StoreCases[index];
        code.push_back(0xe0001000u | (item.opcode << 18u));
        code.push_back(0x80000000u | ((2u + index) << 16u) | (4u << 8u) | 1u);
    }
    code.push_back(0xbf810000u);
    return code;
}

std::vector<std::uint32_t> BuildRuntimeCode(std::uint32_t components) {
    return {0xe0340000u, 0x80010200u, 0x34020084u, 0xe0381000u, 0x80030401u, 0xbf8c3f70u, 0x7e140502u, 0x7e160503u,
            0xe0001000u | ((3u + components) << 18u), 0x80020401u, 0xbf810000u};
}

void RunFormat(AgcDriver::VulkanDevice& device, const FormatCase& format) {
    Scratch.fill(FillByte);
    const auto program = BuildCode();
    std::vector<std::uint32_t> userData(8u + 4u * Cases, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(Input.size() * 4u), 0x31016facu);
    std::copy(input.begin(), input.end(), userData.begin() + 4);
    for (std::uint32_t index = 0; index < Cases; ++index) {
        const auto descriptor = BufferDescriptor(Scratch.data() + index * RegionBytes, RegionBytes, 0x31000000u | (format.id << 12u) | StoreCases[index].selectors);
        std::copy(descriptor.begin(), descriptor.end(), userData.begin() + 8u + index * 4u);
    }
    const std::span<const std::uint32_t> code(program);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void CheckBytes(const std::uint8_t* actual, const std::array<std::uint8_t, LaneBytes>& expected, const std::string& context) {
    for (std::uint32_t byte = 0; byte < LaneBytes; ++byte) {
        if (actual[byte] == expected[byte]) continue;
        Require(false, context + " byte " + std::to_string(byte) + " is " + Hex(actual[byte]) + ", expected " + Hex(expected[byte]));
    }
}

void CheckFormat(const FormatCase& format, const std::uint8_t* region) {
    for (std::uint32_t index = 0; index < Cases; ++index) {
        const auto& item = StoreCases[index];
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            std::array<std::uint32_t, 4> slots{};
            for (std::uint32_t component = 0; component < item.components; ++component) slots[component] = Input[tid * 4u + component];
            const auto expected = ExpectedSlot(format, item, slots);
            CheckBytes(region + index * RegionBytes + tid * LaneBytes, expected, std::string("formatted store dst_sel: ") + format.name + " " + item.name + " lane " + std::to_string(tid));
        }
    }
}

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "formatted store dst_sel: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
        std::copy(Input.begin(), Input.end(), InputWords());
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

    std::uint32_t* Control() { return reinterpret_cast<std::uint32_t*>(block); }
    std::uint32_t* InputWords() { return reinterpret_cast<std::uint32_t*>(block + 256); }
    std::uint8_t* Output() { return block + 1024; }

private:
    std::uint8_t* block = nullptr;
};

bool Named(const ShaderRecompiler::RecompileResult& shader, std::string_view expected) {
    const auto words = shader.spirv.Words();
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> spv::WordCountShift;
        Require(count != 0u && count <= words.size() - offset, "formatted store dst_sel: malformed SPIR-V");
        if ((words[offset] & spv::OpCodeMask) == spv::OpName && count >= 3u && std::string_view(reinterpret_cast<const char*>(&words[offset + 2u])) == expected) return true;
        offset += count;
    }
    return false;
}

ShaderRecompiler::RecompileResult CompileRuntime(AgcDriver::VulkanDevice& device, GuestBlock& guest, const std::vector<std::uint32_t>& program, std::uint32_t components) {
    std::array<std::uint32_t, 16> userData{};
    const auto control = BufferDescriptor(guest.Control(), 32u, 0x31016facu);
    const auto output = BufferDescriptor(guest.Output(), 0u, 0x31016facu);
    const auto input = BufferDescriptor(guest.InputWords(), static_cast<std::uint32_t>(Input.size() * 4u), 0x31016facu);
    std::copy(control.begin(), control.end(), userData.begin() + 4u);
    std::copy(output.begin(), output.end(), userData.begin() + 8u);
    std::copy(input.begin(), input.end(), userData.begin() + 12u);
    const std::span<const std::uint32_t> code(program);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    auto result = ShaderRecompiler::Recompile(request);
    Require(Named(result, "store_formatted_gpu_buffer_x" + std::to_string(components)), "formatted store dst_sel: the run-time descriptor store did not take the gpu descriptor path");
    return result;
}

void RunRuntimeFormat(AgcDriver::VulkanDevice& device, GuestBlock& guest, const FormatCase& format, const std::vector<ShaderRecompiler::RecompileResult>& shaders) {
    for (std::uint32_t index = 0; index < Cases; ++index) {
        const auto& item = StoreCases[index];
        guest.Control()[0] = RegionBytes;
        guest.Control()[1] = 0x31000000u | (format.id << 12u) | item.selectors;
        guest.Control()[2] = 0u;
        guest.Control()[3] = 0u;
        std::fill(guest.Output(), guest.Output() + RegionBytes, FillByte);
        device.Dispatch(shaders[item.components - 1u], 1, 1, 1);
        device.WaitIdle();
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            std::array<std::uint32_t, 4> slots{};
            for (std::uint32_t component = 0; component < item.components; ++component) slots[component] = Input[tid * 4u + component];
            const auto expected = ExpectedSlot(format, item, slots);
            CheckBytes(guest.Output() + tid * LaneBytes, expected, std::string("formatted store dst_sel runtime V#: ") + format.name + " " + item.name + " lane " + std::to_string(tid));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        for (std::uint32_t tid = 0; tid < Threads; ++tid) {
            for (std::uint32_t component = 0; component < 4u; ++component) {
                Input[tid * 4u + component] = (component + 1u) * 0x10u + tid;
            }
        }
        for (const auto& format : Formats) {
            RunFormat(*device, format);
            CheckFormat(format, Scratch.data());
        }
        GuestBlock guest;
        std::vector<ShaderRecompiler::RecompileResult> shaders;
        for (std::uint32_t components = 1u; components <= 4u; ++components) {
            const auto program = BuildRuntimeCode(components);
            shaders.push_back(CompileRuntime(*device, guest, program, components));
        }
        for (const auto& format : Formats) {
            RunRuntimeFormat(*device, guest, format, shaders);
        }
        std::puts("formatted store dst_sel tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
