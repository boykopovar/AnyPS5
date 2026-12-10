#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t Slots = 8;
constexpr std::uint32_t Checked = 8;
constexpr std::uint32_t InputBytes = 256;
constexpr std::uint32_t ViewBytes = 60;
constexpr std::uint32_t ResultBytes = Lanes * Slots * 4;
constexpr std::uint32_t StoredBytes = 8 * 28;
constexpr std::uint32_t Fill = 0xdeadbeefu;
constexpr std::uint32_t RawBuffers = 2;
constexpr std::uint32_t TypedBuffers = 2;
alignas(256) std::array<std::uint8_t, InputBytes> Input{};
alignas(256) std::array<std::uint32_t, 384> Output{};

alignas(256) constexpr std::array<std::uint32_t, 56> Code{
    0x34020082, 0x34040085, 0x34100081, 0x4a101082, 0x34140081, 0x4a141500, 0x4a141481, 0x34180083,
    0x4a1a00ff, 0x5a5abe00, 0x4a1c00ff, 0x7f7f7f91, 0x4a1e00ff, 0xa1b2c300, 0x4a2000bc, 0xe0301000,
    0x80000301, 0xe0301000, 0x80010401, 0xe0341004, 0x80010501, 0xe0281000, 0x80010708, 0xe0201000,
    0x8001090a, 0xe8281002, 0x80011101, 0xf4200402, 0xfa000006, 0xbf8c0000, 0x7e160210, 0xe0701000,
    0x80020302, 0xe0701004, 0x80020402, 0xe0701008, 0x80020502, 0xe070100c, 0x80020602, 0xe0701010,
    0x80020702, 0xe0701014, 0x80020902, 0xe0701018, 0x80020b02, 0xe070101c, 0x80021102, 0xe0701000,
    0x80030f0c, 0xe0601004, 0x80030e0c, 0xe0681006, 0x80030d0c, 0xe82c1005, 0x8003100c, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 11> PairCode{
    0x34040083, 0x7e0a0281, 0x7e0c0280, 0xe0345000, 0x80010300, 0xe1480100, 0x80020500, 0xbf8c0000,
    0xe0741000, 0x80020302, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 10> AtomicCode{
    0x34040082, 0x4a040408, 0x4a020081, 0xe0c85000, 0x80000102, 0xbf8c3f70, 0x34060082, 0xe0701000,
    0x80010103, 0xbf810000,
};

constexpr std::array<std::uint32_t, 7> FormattedLoadCode(std::uint32_t format, std::uint32_t offset) {
    return {0x34020082, 0xe8001000u | (format << 19u) | offset, 0x80000201, 0xbf8c0000, 0xe0701000, 0x80010201, 0xbf810000};
}

constexpr std::array<std::uint32_t, 6> FormattedStoreCode(std::uint32_t format, std::uint32_t offset) {
    return {0x34020082, 0x4a0400ff, 0x0000c300, 0xe8041000u | (format << 19u) | offset, 0x80000201, 0xbf810000};
}

constexpr std::uint32_t Format16UInt = 11;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format16_16UInt = 27;
alignas(256) constexpr auto Load16Code = FormattedLoadCode(Format16UInt, 2);
alignas(256) constexpr auto Load32Code = FormattedLoadCode(Format32UInt, 0);
alignas(256) constexpr auto Load16_16Code = FormattedLoadCode(Format16_16UInt, 0);
alignas(256) constexpr auto Store16Code = FormattedStoreCode(Format16UInt, 0);

constexpr const char* Names[Checked] = {
    "aligned dword", "dword", "dwordx2[0]", "dwordx2[1]", "ushort", "ubyte", "s_buffer_load_dword", "tbuffer_load_format_x 8_UINT",
};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

std::uint32_t ViewDword(const std::uint8_t* view, std::uint32_t dword) {
    if (dword >= ViewBytes / 4) return 0;
    std::uint32_t value = 0;
    std::memcpy(&value, view + dword * 4u, sizeof(value));
    return value;
}

std::uint32_t ViewField(const std::uint8_t* view, std::uint32_t byte, std::uint32_t mask) {
    return (ViewDword(view, byte / 4u) >> ((byte % 4u) * 8u)) & mask;
}

std::uint8_t FillByte(std::size_t offset) {
    return static_cast<std::uint8_t>(Fill >> ((offset % 4u) * 8u));
}

ShaderRecompiler::RecompileRequest Request(std::span<const std::uint32_t> code, const std::vector<std::uint32_t>& userData, const ShaderRecompiler::SpirvTarget& target, std::span<const ShaderRecompiler::MemoryRegion> memory) {
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return request;
}

bool RuntimeWords(const char* group) {
    return std::getenv("APS5_NO_RUNTIME_BUFFER_WORDS") == nullptr && std::getenv(group) == nullptr;
}

bool RuntimeReadOnlyAlignment() {
    return RuntimeWords("APS5_NO_RUNTIME_BUFFER_ALIGNMENT");
}

bool RuntimeWrittenAlignment() {
    return RuntimeReadOnlyAlignment() && std::getenv("APS5_RUNTIME_WRITTEN_BUFFER_ALIGNMENT") != nullptr;
}

void RequireModule(const ShaderRecompiler::SpirvContentHash& module, const ShaderRecompiler::SpirvContentHash& base, bool runtime, const std::string& what) {
    Require((module == base) == runtime, "buffer unaligned base: " + what + (runtime ? " got another module although the fields that differ are read at run time" : " kept the module although the fields that differ are specialization constants"));
}

bool ExactRobustLoads(AgcDriver::VulkanDevice& device) {
    return device.Target().robustBufferAccess2 && device.Target().exactRobustLoads;
}

void RequireStrideModule(const ShaderRecompiler::SpirvContentHash& module, const ShaderRecompiler::SpirvContentHash& base, bool runtime, bool lengthChecked, const std::string& what) {
    if (runtime || !lengthChecked) RequireModule(module, base, runtime, what);
    else Require(module == base, "buffer unaligned base: " + what + " got another module although its stride reaches only the scalar read's size check, which a device without exact robust loads leaves to the binding's length when the V# base and size are constant multiples of 4");
}

struct Binding {
    std::uint32_t viewOffset = 0;
    std::uint32_t storeOffset = 0;
    std::uint32_t viewStride = 0;
    std::uint32_t rawModeBits = 0;
};

std::vector<std::uint32_t> MainUserData(const Binding& binding, std::uint32_t viewBytes = ViewBytes, std::uint32_t storedBytes = StoredBytes) {
    auto* output = reinterpret_cast<std::uint8_t*>(Output.data());
    std::array<std::array<std::uint32_t, 4>, 4> descriptors{BufferDescriptor(Input.data(), InputBytes), BufferDescriptor(Input.data() + binding.viewOffset, viewBytes), BufferDescriptor(Output.data(), ResultBytes), BufferDescriptor(output + ResultBytes + binding.storeOffset, storedBytes)};
    descriptors[1][1] |= binding.viewStride << 16u;
    descriptors[0][3] ^= binding.rawModeBits;
    descriptors[2][3] ^= binding.rawModeBits;
    std::vector<std::uint32_t> userData;
    for (const auto& descriptor : descriptors) userData.insert(userData.end(), descriptor.begin(), descriptor.end());
    return userData;
}

ShaderRecompiler::SpirvContentHash MainModule(AgcDriver::VulkanDevice& device, const std::vector<std::uint32_t>& userData) {
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(Code.data()), std::as_bytes(std::span(Code))}}};
    return ShaderRecompiler::Recompile(Request(Code, userData, device.Target(), memory)).spirv.ContentHash();
}

ShaderRecompiler::SpirvContentHash Run(AgcDriver::VulkanDevice& device, const Binding& binding) {
    const auto viewOffset = binding.viewOffset;
    const auto storeOffset = binding.storeOffset;
    for (std::uint32_t index = 0; index < InputBytes; ++index) Input[index] = static_cast<std::uint8_t>(index * 37u + 11u + (index >> 3u));
    Output.fill(Fill);
    auto* output = reinterpret_cast<std::uint8_t*>(Output.data());
    const auto* view = Input.data() + viewOffset;
    const auto* alignedView = view - (viewOffset & 3u);
    const auto userData = MainUserData(binding);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(Code.data()), std::as_bytes(std::span(Code))}}};
    const auto result = ShaderRecompiler::Recompile(Request(Code, userData, device.Target(), memory));
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Code.data()));
    device.WaitIdle();
    const auto run = "view +" + std::to_string(viewOffset) + ", stores +" + std::to_string(storeOffset) + ", view stride " + std::to_string(binding.viewStride) + ", raw mode bits " + Hex(binding.rawModeBits);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        std::uint32_t aligned = 0;
        std::memcpy(&aligned, Input.data() + lane * 4u, sizeof(aligned));
        std::uint32_t scalar = 0;
        std::memcpy(&scalar, Input.data() + (viewOffset & ~3u) + 4u, sizeof(scalar));
        const std::uint32_t expected[Checked] = {aligned, ViewDword(alignedView, lane), ViewDword(view, lane + 1u), ViewDword(view, lane + 2u), ViewField(view, lane * 2u + 2u, 0xffffu), ViewField(view, lane * 3u + 1u, 0xffu), scalar, ViewField(view, lane * 4u + 2u, 0xffu)};
        for (std::uint32_t slot = 0; slot < Checked; ++slot) {
            const auto actual = Output[lane * Slots + slot];
            Require(actual == expected[slot], "buffer unaligned base " + run + ": lane " + std::to_string(lane) + " " + Names[slot] + " is " + Hex(actual) + ", expected " + Hex(expected[slot]));
        }
    }
    const auto subgroup = device.Target().subgroupSize;
    for (std::size_t offset = ResultBytes; offset < Output.size() * 4u; ++offset) {
        const auto relative = static_cast<std::int64_t>(offset) - static_cast<std::int64_t>(ResultBytes + storeOffset);
        const auto dword = relative + static_cast<std::int64_t>(storeOffset & 3u);
        auto expected = FillByte(offset);
        if (relative >= 0 && relative < StoredBytes && relative % 8 >= 4) {
            const auto lane = static_cast<std::uint32_t>(relative / 8);
            const auto byte = static_cast<std::uint32_t>(relative % 8);
            if (byte == 4u) expected = static_cast<std::uint8_t>(0x91u + lane);
            else if (byte == 5u) expected = static_cast<std::uint8_t>(0x3cu + lane);
            else expected = static_cast<std::uint8_t>((0xbe00u + lane) >> ((byte - 6u) * 8u));
        } else if (relative >= 0 && dword < StoredBytes && dword % 8 < 4) expected = static_cast<std::uint8_t>((0xa1b2c300u + static_cast<std::uint32_t>(dword / 8)) >> ((dword % 8) * 8u));
        const auto unordered = subgroup < Lanes && relative >= 0 && relative < StoredBytes && relative % 8 >= 4 && dword < StoredBytes && dword % 8 < 4;
        const auto earlier = unordered ? static_cast<std::uint8_t>((0xa1b2c300u + static_cast<std::uint32_t>(dword / 8)) >> ((dword % 8) * 8u)) : expected;
        Require(output[offset] == expected || output[offset] == earlier, "buffer unaligned base " + run + ": stored byte " + std::to_string(offset - ResultBytes) + " is " + Hex(output[offset]) + ", expected " + Hex(expected));
    }
    return result.spirv.ContentHash();
}

void RunPair(AgcDriver::VulkanDevice& device, std::uint32_t viewOffset) {
    auto code = PairCode;
    const bool int64Atomics = TargetHasCapability(device.Target(), spv::CapabilityInt64Atomics);
    if (!int64Atomics) {
        code[5] = 0xbf800000u;
        code[6] = 0xbf800000u;
    }
    for (std::uint32_t index = 0; index < InputBytes; ++index) Input[index] = static_cast<std::uint8_t>(index * 53u + 7u + (index >> 2u));
    Output.fill(Fill);
    const auto* view = Input.data() + viewOffset;
    std::vector<std::uint32_t> userData;
    for (const auto& descriptor : {BufferDescriptor(Input.data(), InputBytes), BufferDescriptor(view, ViewBytes), BufferDescriptor(Output.data(), ResultBytes)}) {
        userData.insert(userData.end(), descriptor.begin(), descriptor.end());
    }
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(std::span(code))}}};
    const auto result = ShaderRecompiler::Recompile(Request(code, userData, device.Target(), memory));
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    const auto run = "buffer unaligned base glc dwordx2, view +" + std::to_string(viewOffset);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        for (std::uint32_t half = 0; half < 2u; ++half) {
            const auto actual = Output[lane * 2u + half];
            const auto expected = ViewDword(view, lane / 4u + half);
            Require(actual == expected, run + ": lane " + std::to_string(lane) + " dword " + std::to_string(half) + " is " + Hex(actual) + ", expected " + Hex(expected));
        }
    }
    if (int64Atomics) Require(Output[Lanes * 2u] == Fill + Lanes && Output[Lanes * 2u + 1u] == Fill, run + ": the 64-bit atomic is " + Hex(Output[Lanes * 2u + 1u]) + Hex(Output[Lanes * 2u]));
}

auto RecompileFormatted(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::uint8_t* view, std::uint32_t viewBytes) {
    std::vector<std::uint32_t> userData;
    for (const auto& descriptor : {BufferDescriptor(view, viewBytes), BufferDescriptor(Output.data(), ResultBytes)}) {
        userData.insert(userData.end(), descriptor.begin(), descriptor.end());
    }
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    return ShaderRecompiler::Recompile(Request(code, userData, device.Target(), memory));
}

void RunFormattedFault(AgcDriver::VulkanDevice& device, const std::string& name, std::span<const std::uint32_t> code, std::uint32_t viewOffset) {
    const auto run = "buffer unaligned base " + name + ", view +" + std::to_string(viewOffset);
    try {
        static_cast<void>(RecompileFormatted(device, code, Input.data() + viewOffset, ViewBytes));
    } catch (const std::exception& error) {
        Require(std::string(error.what()).find("is a formatted buffer access through a V# whose base is not aligned to its element") != std::string::npos, run + ": unexpected error: " + error.what());
        return;
    }
    throw std::runtime_error(run + ": a formatted access the hardware faults on was recompiled");
}

void RunFormattedLoad(AgcDriver::VulkanDevice& device, std::uint32_t viewOffset) {
    for (std::uint32_t index = 0; index < InputBytes; ++index) Input[index] = static_cast<std::uint8_t>(index * 29u + 5u + (index >> 4u));
    Output.fill(Fill);
    const auto* view = Input.data() + viewOffset;
    const auto result = RecompileFormatted(device, Load16Code, view, ViewBytes);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Load16Code.data()));
    device.WaitIdle();
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto expected = ViewField(view, lane * 4u + 2u, 0xffffu);
        Require(Output[lane] == expected, "buffer unaligned base tbuffer_load_format_x 16_UINT, view +" + std::to_string(viewOffset) + ": lane " + std::to_string(lane) + " is " + Hex(Output[lane]) + ", expected " + Hex(expected));
    }
}

void RunFormattedStore(AgcDriver::VulkanDevice& device, std::uint32_t viewOffset) {
    Output.fill(Fill);
    auto* output = reinterpret_cast<std::uint8_t*>(Output.data());
    const auto result = RecompileFormatted(device, Store16Code, output + viewOffset, Lanes * 4u);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(Store16Code.data()));
    device.WaitIdle();
    for (std::size_t offset = 0; offset < Output.size() * 4u; ++offset) {
        const auto relative = static_cast<std::int64_t>(offset) - static_cast<std::int64_t>(viewOffset);
        auto expected = FillByte(offset);
        if (relative >= 0 && relative < Lanes * 4 && relative % 4 < 2) expected = static_cast<std::uint8_t>((0xc300u + static_cast<std::uint32_t>(relative / 4)) >> ((relative % 4) * 8));
        Require(output[offset] == expected, "buffer unaligned base tbuffer_store_format_x 16_UINT, view +" + std::to_string(viewOffset) + ": byte " + std::to_string(offset) + " is " + Hex(output[offset]) + ", expected " + Hex(expected));
    }
}

std::vector<std::uint32_t> AtomicUserData(std::uint32_t misalignment, std::uint32_t bytes, std::uint32_t addend) {
    std::vector<std::uint32_t> userData;
    for (const auto& descriptor : {BufferDescriptor(reinterpret_cast<std::uint8_t*>(Output.data()) + misalignment, bytes), BufferDescriptor(Output.data() + 128, Lanes * 4u)}) {
        userData.insert(userData.end(), descriptor.begin(), descriptor.end());
    }
    userData.push_back(addend);
    return userData;
}

ShaderRecompiler::SpirvContentHash AtomicModule(AgcDriver::VulkanDevice& device, std::uint32_t misalignment, std::uint32_t bytes) {
    const auto userData = AtomicUserData(misalignment, bytes, 4u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(AtomicCode.data()), std::as_bytes(std::span(AtomicCode))}}};
    return ShaderRecompiler::Recompile(Request(AtomicCode, userData, device.Target(), memory)).spirv.ContentHash();
}

ShaderRecompiler::SpirvContentHash DispatchAtomic(AgcDriver::VulkanDevice& device, std::uint32_t misalignment, std::uint32_t addend) {
    Output.fill(Fill);
    const auto userData = AtomicUserData(misalignment, (Lanes + 2u) * 4u, addend);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(AtomicCode.data()), std::as_bytes(std::span(AtomicCode))}}};
    const auto result = ShaderRecompiler::Recompile(Request(AtomicCode, userData, device.Target(), memory));
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(AtomicCode.data()));
    device.WaitIdle();
    return result.spirv.ContentHash();
}

ShaderRecompiler::SpirvContentHash RunAtomic(AgcDriver::VulkanDevice& device, std::uint32_t misalignment) {
    const auto module = DispatchAtomic(device, misalignment, 4u - misalignment);
    const auto run = "buffer unaligned base atomic, view +" + std::to_string(misalignment) + ", offset lane * 4 + " + std::to_string(4u - misalignment);
    for (std::uint32_t word = 0; word < 128u; ++word) {
        const auto expected = word >= 1u && word <= Lanes ? Fill + word : Fill;
        Require(Output[word] == expected, run + ": dword " + std::to_string(word) + " is " + Hex(Output[word]) + ", expected " + Hex(expected));
    }
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Require(Output[128u + lane] == Fill, run + ": lane " + std::to_string(lane) + " returned " + Hex(Output[128u + lane]) + ", expected " + Hex(Fill));
    return module;
}

void RunAtomicContainingDword(AgcDriver::VulkanDevice& device) {
    DispatchAtomic(device, 2u, 0u);
    for (std::uint32_t word = 0; word < 128u; ++word) {
        const auto expected = word >= 1u && word < Lanes ? Fill + word + 1u : Fill;
        Require(Output[word] == expected, "buffer unaligned base atomic, view +2, offset lane * 4: dword " + std::to_string(word) + " is " + Hex(Output[word]) + ", expected " + Hex(expected) + ": a 32-bit atomic off a DWORD boundary acts on its containing dword");
    }
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Require(Output[128u + lane] == Fill, "buffer unaligned base atomic, view +2, offset lane * 4: lane " + std::to_string(lane) + " returned " + Hex(Output[128u + lane]) + ", expected " + Hex(Fill));
}

void RunSharedModules(AgcDriver::VulkanDevice& device) {
    const bool readOnly = RuntimeReadOnlyAlignment();
    const bool written = RuntimeWrittenAlignment();
    const bool stride = RuntimeWords("APS5_NO_RUNTIME_BUFFER_STRIDE");
    const bool format = RuntimeWords("APS5_NO_RUNTIME_BUFFER_FORMAT");
    const bool exactLoads = ExactRobustLoads(device);
    const auto base = Run(device, {});
    ShaderRecompiler::SpirvContentHash moved{};
    for (const auto& [view, store] : {std::pair{2u, 1u}, std::pair{3u, 3u}, std::pair{1u, 2u}}) {
        const auto module = Run(device, {view, store});
        if (view == 2u) moved = module;
        RequireModule(module, base, readOnly && written, "the view at +" + std::to_string(view) + " with the stores at +" + std::to_string(store));
    }
    RequireStrideModule(Run(device, {0u, 0u, 16u}), base, stride, !exactLoads && !readOnly, "a view with a stride of 16");
    RequireModule(Run(device, {2u, 1u, 16u}), moved, stride, "a view at +2 with a stride of 16 and the stores at +1");
    RequireModule(Run(device, {0u, 0u, 0u, 2u << 28u}), base, format, "the raw input and result buffers with another bounds mode");
    const auto atomic = RunAtomic(device, 1u);
    for (const auto misalignment : {2u, 3u}) {
        const auto module = RunAtomic(device, misalignment);
        if (written) RequireModule(module, atomic, true, "an atomic buffer at +" + std::to_string(misalignment));
    }
    std::printf("buffer unaligned base: dispatches whose bound buffers differ in base misalignment, stride or raw bounds mode: alignment %s, written alignment %s, stride %s, raw dword 3 %s, exact robust loads %s\n", readOnly ? "at run time" : "constants", written ? "at run time" : "constants", stride ? "at run time" : "constants", format ? "at run time" : "constants", exactLoads ? "yes" : "no");
}

void RunRecompiledModules(AgcDriver::VulkanDevice& device) {
    const bool readOnly = RuntimeReadOnlyAlignment();
    const bool written = RuntimeWrittenAlignment();
    const bool stride = RuntimeWords("APS5_NO_RUNTIME_BUFFER_STRIDE");
    const bool format = RuntimeWords("APS5_NO_RUNTIME_BUFFER_FORMAT");
    const bool typed = format && std::getenv("APS5_RUNTIME_TYPED_BUFFER_FORMAT") != nullptr;
    const auto module = [&](const Binding& binding, std::uint32_t viewBytes = ViewBytes, std::uint32_t storedBytes = StoredBytes) { return MainModule(device, MainUserData(binding, viewBytes, storedBytes)); };
    const auto base = module({});
    if (readOnly) RequireModule(module({}, ViewBytes - 2u), base, true, "a view two bytes shorter");
    RequireModule(module({0u, 0u, 0x8010u}), base, stride, "a view with the swizzle flag and a stride of 16");
    RequireModule(module({0u, 2u}, ViewBytes, StoredBytes - 3u), base, written, "a stored-to buffer at +2 and three bytes shorter");
    if (written) RequireModule(module({}, ViewBytes, StoredBytes - 2u), base, true, "a stored-to buffer two bytes shorter");
    const auto atomic = AtomicModule(device, 0u, (Lanes + 2u) * 4u);
    if (written) RequireModule(AtomicModule(device, 0u, (Lanes + 2u) * 4u - 1u), atomic, true, "an atomic buffer one byte shorter");
    std::uint32_t kept = 0;
    std::string which;
    for (std::uint32_t buffer = 0; buffer < 4u; ++buffer) {
        auto userData = MainUserData({});
        userData[buffer * 4u + 3u] ^= 2u << 28u;
        const bool same = MainModule(device, userData) == base;
        kept += same ? 1u : 0u;
        which += std::string(which.empty() ? "" : ", ") + "buffer " + std::to_string(buffer) + (same ? " kept" : " changed");
    }
    const auto expected = (format ? RawBuffers : 0u) + (typed ? TypedBuffers : 0u);
    std::printf("buffer unaligned base: the module after another bounds mode in V# dword 3 (%s): %s\n", typed ? "at run time for raw and tbuffer-only buffers" : format ? "at run time for raw buffers" : "a constant", which.c_str());
    Require(kept == expected, "buffer unaligned base: " + std::to_string(kept) + " buffers kept the module after another bounds mode, expected " + std::to_string(expected) + " (" + which + ")");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        RunSharedModules(*device);
        RunRecompiledModules(*device);
        RunPair(*device, 1);
        RunPair(*device, 2);
        RunPair(*device, 3);
        RunFormattedLoad(*device, 2);
        RunFormattedStore(*device, 2);
        for (const auto view : {1u, 3u}) {
            RunFormattedFault(*device, "tbuffer_load_format_x 16_UINT", Load16Code, view);
            RunFormattedFault(*device, "tbuffer_store_format_x 16_UINT", Store16Code, view);
        }
        for (const auto view : {1u, 2u, 3u}) {
            RunFormattedFault(*device, "tbuffer_load_format_x 32_UINT", Load32Code, view);
            RunFormattedFault(*device, "tbuffer_load_format_x 16_16_UINT", Load16_16Code, view);
        }
        RunAtomicContainingDword(*device);
        std::puts("buffer unaligned base tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
