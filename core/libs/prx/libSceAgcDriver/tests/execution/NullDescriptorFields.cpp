#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Optimization/DescriptorBindingBuilder.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Lanes = 32;
constexpr std::uint32_t InputBytes = Lanes * 4u;
constexpr std::uint32_t Fill = 0xdeadbeefu;
constexpr std::uint32_t Format16UInt = 11;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t ImageFormat32UInt = 20;
constexpr std::uint32_t ImageFormat32Float = 22;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t UndefinedImageFormat = 100;
alignas(256) std::array<std::uint32_t, Lanes> Input{};
alignas(256) std::array<std::uint32_t, Lanes * 4u> Output{};
alignas(256) std::array<std::uint32_t, Lanes> Texels{};

constexpr std::array<std::uint32_t, 16> BufferCode(std::uint32_t marker) {
    return {0x34020082u, 0xe0001000u, 0x80000201u, 0xe0301000u, 0x80000301u, 0xbf8c0000u,
            0xe0101000u, 0x80000201u, 0xe0701000u, 0x80000301u,
            0xe0701000u, 0x80010201u, 0xe0701080u, 0x80010301u, 0xbf800000u | marker, 0xbf810000u};
}

constexpr std::array<std::uint32_t, 10> LoadImageCode(std::uint32_t marker) {
    return {0x7e3c0300u, 0x7e3e0280u, 0xf0000f08u, 0x00010a1eu, 0xbf8c3f70u, 0x34060084u, 0xe0781000u, 0x80000a03u, 0xbf800000u | marker, 0xbf810000u};
}

constexpr std::array<std::uint32_t, 13> SampleImageCode(std::uint32_t marker) {
    return {0x7e580d00u, 0x065858f0u, 0x105858ffu, 0x3d000000u, 0x7e5a02f0u, 0xf09c0f08u, 0x00610a2cu, 0xbf8c3f70u, 0x34060084u, 0xe0781000u, 0x80000a03u, 0xbf800000u | marker, 0xbf810000u};
}

constexpr std::array<std::uint32_t, 7> PixelBufferCode(std::uint32_t marker) {
    return {0xe0000000u, 0x80010700u, 0xbf8c0f70u, 0xf800180fu, 0x07070707u, 0xbf800000u | marker, 0xbf810000u};
}

constexpr std::array<std::uint32_t, 9> PixelImageCode(std::uint32_t marker) {
    return {0x7e3c0280u, 0x7e3e0280u, 0xf0000f08u, 0x00010a1eu, 0xbf8c3f70u, 0xf800180fu, 0x0d0c0b0au, 0xbf800000u | marker, 0xbf810000u};
}

alignas(256) constexpr std::array PixelBufferCodes{PixelBufferCode(24u), PixelBufferCode(25u)};
alignas(256) constexpr std::array PixelImageCodes{PixelImageCode(26u), PixelImageCode(27u)};

alignas(256) constexpr std::array BufferCodes{BufferCode(0u), BufferCode(1u), BufferCode(2u), BufferCode(3u), BufferCode(4u), BufferCode(5u), BufferCode(6u), BufferCode(7u)};
alignas(256) constexpr std::array LoadImageCodes{LoadImageCode(8u), LoadImageCode(9u), LoadImageCode(10u), LoadImageCode(11u), LoadImageCode(12u), LoadImageCode(13u)};
alignas(256) constexpr std::array SampleImageCodes{SampleImageCode(16u), SampleImageCode(17u), SampleImageCode(18u), SampleImageCode(19u), SampleImageCode(20u), SampleImageCode(21u)};

std::array<std::uint32_t, 4> Buffer(std::uintptr_t address, std::uint32_t records, std::uint32_t format, std::uint32_t selectors = 0xfacu) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), records, 0x31000000u | (format << 12u) | selectors};
}

std::array<std::uint32_t, 4> Buffer(const void* data, std::uint32_t records, std::uint32_t format) {
    return Buffer(reinterpret_cast<std::uintptr_t>(data), records, format);
}

std::array<std::uint32_t, 8> Image(std::uintptr_t address, std::uint32_t type, std::uint32_t format) {
    return {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (format << 20u) | (((Lanes - 1u) & 3u) << 30u),
            (Lanes - 1u) >> 2u, 0xfacu | (type << 28u), 0u, 0u, 0u, 0u};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

std::uint32_t Pattern(std::uint32_t lane) {
    return 0x9e3779b9u * (lane + 1u) ^ 0x01234567u;
}

struct Outcome {
    std::uint64_t pipeline = 0;
    std::vector<std::uint32_t> spirv;
    std::array<std::uint32_t, Lanes * 4u> output{};

    bool SameModule(const Outcome& other) const { return pipeline == other.pipeline && spirv == other.spirv; }
};

Outcome Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::vector<std::uint32_t> userData, const ShaderRecompiler::SpirvTarget& target, const std::string& name) {
    Output.fill(Fill);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Lanes, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {Lanes, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = true;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    Outcome outcome;
    outcome.pipeline = result.PipelineVariantId();
    outcome.spirv = result.spirv.Copy();
    outcome.output = Output;
    Require(outcome.pipeline != 0u && !outcome.spirv.empty(), name + ": no specialized module");
    return outcome;
}

struct Setting {
    bool registration;
    bool nullDescriptor;
    std::string name;
};

ShaderRecompiler::SpirvTarget TargetFor(const AgcDriver::VulkanDevice& device, const Setting& setting) {
    auto target = device.Target();
    target.registrationModules = setting.registration;
    target.nullDescriptor = setting.nullDescriptor;
    return target;
}

Outcome RunBuffer(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const ShaderRecompiler::SpirvTarget& target, const std::array<std::uint32_t, 4>& slot, const std::string& name) {
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Input[lane] = Pattern(lane);
    std::vector<std::uint32_t> userData(slot.begin(), slot.end());
    const auto output = Buffer(Output.data(), sizeof(Output), Format32UInt);
    userData.insert(userData.end(), output.begin(), output.end());
    auto outcome = Dispatch(device, code, userData, target, name);
    ShaderRecompiler::DescriptorValue words;
    std::copy(slot.begin(), slot.end(), words.dwords.begin());
    words.dwordCount = 4u;
    const bool present = ShaderRecompiler::BufferDescriptorPresent(words);
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        Require(Input[lane] == Pattern(lane), name + ": a store through the slot changed its backing memory");
        const auto expected = present ? Input[lane] : 0u;
        Require(outcome.output[lane] == expected, name + ": lane " + std::to_string(lane) + " buffer_load_format_x is " + Hex(outcome.output[lane]) + ", expected " + Hex(expected));
        Require(outcome.output[Lanes + lane] == expected, name + ": lane " + std::to_string(lane) + " buffer_load_dword is " + Hex(outcome.output[Lanes + lane]) + ", expected " + Hex(expected));
    }
    return outcome;
}

void Buffers(AgcDriver::VulkanDevice& device, const Setting& setting, std::size_t first) {
    const auto target = TargetFor(device, setting);
    const auto prefix = setting.name + ": ";
    const auto& boundFirst = BufferCodes.at(first);
    const auto bound = RunBuffer(device, boundFirst, target, Buffer(Input.data(), InputBytes, Format32UInt), prefix + "bound 32_UINT V#");
    const auto zero = RunBuffer(device, boundFirst, target, {0u, 0u, 0u, 0u}, prefix + "zero V#");
    Require(!zero.SameModule(bound), prefix + "a zero V# shared the bound 32_UINT V#'s module");
    const auto templateNull = RunBuffer(device, boundFirst, target, Buffer(nullptr, InputBytes, Format32UInt), prefix + "32_UINT V# with address 0");
    Require(templateNull.SameModule(bound), prefix + "a 32_UINT V# with address 0 did not share the bound 32_UINT V#'s module");
    const auto noRecords = RunBuffer(device, boundFirst, target, Buffer(Input.data(), 0u, Format32UInt), prefix + "32_UINT V# with 0 records");
    Require(noRecords.SameModule(bound), prefix + "a 32_UINT V# with 0 records did not share the bound 32_UINT V#'s module");
    const auto other = RunBuffer(device, boundFirst, target, Buffer(nullptr, InputBytes, Format16UInt), prefix + "16_UINT V# with address 0");
    Require(!other.SameModule(bound) && !other.SameModule(zero), prefix + "a 16_UINT V# with address 0 shared the module of the bound 32_UINT V# or the zero V#");
    const auto again = RunBuffer(device, boundFirst, target, Buffer(nullptr, InputBytes, Format16UInt), prefix + "16_UINT V# with address 0 again");
    Require(again.SameModule(other), prefix + "the same 16_UINT V# with address 0 changed modules");
    const std::array<std::pair<std::array<std::uint32_t, 4>, std::string>, 3> rejected{{
        {Buffer(std::uintptr_t{0u}, InputBytes, 0x7fu), "V# with address 0 and format 127, which the host refuses"},
        {Buffer(reinterpret_cast<std::uintptr_t>(Input.data()) + 2u, 0u, Format32UInt), "32_UINT V# with 0 records and a base 2 bytes past a dword"},
        {Buffer(std::uintptr_t{0u}, InputBytes, Format32UInt, 0xfaau), "32_UINT V# with address 0 and the reserved DST_SEL 2 for x"},
    }};
    for (const auto& [slot, name] : rejected) {
        const auto fallback = RunBuffer(device, boundFirst, target, slot, prefix + name);
        Require(fallback.SameModule(zero), prefix + name + " did not fall back to the zero V#'s module");
    }
}

void BufferOrder(AgcDriver::VulkanDevice& device, const Setting& setting, std::size_t index) {
    const auto target = TargetFor(device, setting);
    const auto prefix = setting.name + ": ";
    const auto& nullFirst = BufferCodes.at(index);
    const auto early = RunBuffer(device, nullFirst, target, Buffer(nullptr, InputBytes, Format32UInt), prefix + "32_UINT V# with address 0 before any bound V#");
    const auto late = RunBuffer(device, nullFirst, target, Buffer(Input.data(), InputBytes, Format32UInt), prefix + "bound 32_UINT V# after a V# with address 0");
    Require(late.SameModule(early), prefix + "the bound 32_UINT V# did not share the module of the earlier 32_UINT V# with address 0");
}

void FillTexels() {
    Texels.fill(0u);
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(Image(reinterpret_cast<std::uintptr_t>(Texels.data()), Type2D, ImageFormat32UInt)));
    Require(!surface.mips.empty() && surface.mips[0].tiledOffset + Lanes * 4u <= sizeof(Texels), "null descriptor fields: texture layout");
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) {
        const auto value = 0x3f800000u + lane;
        std::memcpy(reinterpret_cast<std::uint8_t*>(Texels.data()) + surface.mips[0].tiledOffset + lane * 4u, &value, 4u);
    }
}

Outcome RunImage(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const ShaderRecompiler::SpirvTarget& target, const std::array<std::uint32_t, 8>& slot, const std::array<std::uint32_t, 4>& sampler, const std::string& name) {
    FillTexels();
    std::vector<std::uint32_t> userData(16, 0u);
    const auto output = Buffer(Output.data(), sizeof(Output), Format32UInt);
    std::copy(output.begin(), output.end(), userData.begin());
    std::copy(slot.begin(), slot.end(), userData.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 12);
    return Dispatch(device, code, userData, target, name);
}

void RequireNullReads(const Outcome& outcome, const Outcome& zero, const std::string& name) {
    for (std::uint32_t index = 0; index < Lanes * 4u; ++index) {
        Require(outcome.output[index] == zero.output[index], name + ": lane " + std::to_string(index / 4u) + " component " + std::to_string(index % 4u) + " is " + Hex(outcome.output[index]) + ", the zero T# gives " + Hex(zero.output[index]));
    }
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Require(zero.output[lane * 4u] == 0u, name + ": the zero T# read " + Hex(zero.output[lane * 4u]) + " in lane " + std::to_string(lane));
}

void LoadImages(AgcDriver::VulkanDevice& device, const Setting& setting, std::size_t index) {
    const auto target = TargetFor(device, setting);
    const auto prefix = setting.name + ": ";
    const auto& code = LoadImageCodes.at(index);
    const std::array<std::uint32_t, 4> noSampler{};
    const auto texels = reinterpret_cast<std::uintptr_t>(Texels.data());
    const auto bound = RunImage(device, code, target, Image(texels, Type2D, ImageFormat32UInt), noSampler, prefix + "image_load through a bound 32_UINT T#");
    for (std::uint32_t lane = 0; lane < Lanes; ++lane) Require(bound.output[lane * 4u] == 0x3f800000u + lane, prefix + "image_load through a bound 32_UINT T#: lane " + std::to_string(lane) + " read " + Hex(bound.output[lane * 4u]));
    const auto zero = RunImage(device, code, target, {}, noSampler, prefix + "image_load through a zero T#");
    Require(!zero.SameModule(bound), prefix + "a zero T# shared the bound 32_UINT T#'s module");
    const auto formatless = RunImage(device, code, target, Image(0u, Type2D, 0u), noSampler, prefix + "image_load through a T# with address 0 and no format");
    RequireNullReads(formatless, zero, prefix + "image_load through a T# with address 0 and no format");
    const auto templateNull = RunImage(device, code, target, Image(0u, Type2D, ImageFormat32UInt), noSampler, prefix + "image_load through a 32_UINT T# with address 0");
    RequireNullReads(templateNull, zero, prefix + "image_load through a 32_UINT T# with address 0");
    const bool ownMode = setting.registration || setting.nullDescriptor;
    Require(templateNull.SameModule(bound) == ownMode, prefix + "a 32_UINT T# with address 0 " + (ownMode ? "did not share the bound 32_UINT T#'s module" : "left mode 0 without nullDescriptor in a specialized module"));
    Require(templateNull.SameModule(formatless) != ownMode, prefix + "a 32_UINT T# with address 0 " + (ownMode ? "kept mode 0 like a T# with no format" : "did not keep mode 0 like a T# with no format"));
    const auto undefined = RunImage(device, code, target, Image(0u, Type2D, UndefinedImageFormat), noSampler, prefix + "image_load through a T# with address 0 and format 100");
    RequireNullReads(undefined, zero, prefix + "image_load through a T# with address 0 and format 100");
    Require(undefined.SameModule(formatless), prefix + "a T# with address 0 and the undefined format 100, which a bound T# may not have, did not fall back to mode 0");
}

void SampleImages(AgcDriver::VulkanDevice& device, const Setting& setting, std::size_t index) {
    const auto target = TargetFor(device, setting);
    const auto prefix = setting.name + ": ";
    const auto& code = SampleImageCodes.at(index);
    const std::array<std::uint32_t, 4> minimum{1u << 29u, 0x00fff000u, 1u << 20u, 0u};
    const auto texels = reinterpret_cast<std::uintptr_t>(Texels.data());
    const auto bound = RunImage(device, code, target, Image(texels, Type2D, ImageFormat32Float), minimum, prefix + "min-reduction sample of a bound 32_FLOAT T#");
    const auto zero = RunImage(device, code, target, {}, minimum, prefix + "min-reduction sample of a zero T#");
    const auto formatless = RunImage(device, code, target, Image(0u, Type2D, 0u), minimum, prefix + "min-reduction sample of a T# with address 0 and no format");
    RequireNullReads(formatless, zero, prefix + "min-reduction sample of a T# with address 0 and no format");
    const auto uintNull = RunImage(device, code, target, Image(0u, Type2D, ImageFormat32UInt), minimum, prefix + "min-reduction sample of a 32_UINT T# with address 0");
    RequireNullReads(uintNull, zero, prefix + "min-reduction sample of a 32_UINT T# with address 0");
    Require(uintNull.SameModule(formatless), prefix + "a 32_UINT T# with address 0, whose point-sampled mode a filtering min-reduction S# cannot take, did not fall back to mode 0");
    const auto floatNull = RunImage(device, code, target, Image(0u, Type2D, ImageFormat32Float), minimum, prefix + "min-reduction sample of a 32_FLOAT T# with address 0");
    RequireNullReads(floatNull, zero, prefix + "min-reduction sample of a 32_FLOAT T# with address 0");
    Require(floatNull.SameModule(bound), prefix + "a 32_FLOAT T# with address 0 took another module than the bound 32_FLOAT T#");
    const auto ones = [](std::array<std::uint32_t, 8> words) {
        words[3] = (words[3] & ~0xfffu) | 0x249u;
        return words;
    };
    const auto formatlessOnes = RunImage(device, code, target, ones(Image(0u, Type2D, 0u)), minimum, prefix + "min-reduction sample of a T# with address 0, no format and DST_SEL 1 for every component");
    for (std::uint32_t component = 0; component < Lanes * 4u; ++component) Require(formatlessOnes.output[component] == 1u, prefix + "min-reduction sample of a T# with address 0, no format and DST_SEL 1 for every component: lane " + std::to_string(component / 4u) + " component " + std::to_string(component % 4u) + " is " + Hex(formatlessOnes.output[component]) + ", expected the integer 1");
    const auto constantNull = RunImage(device, code, target, ones(Image(0u, Type2D, ImageFormat32Float)), minimum, prefix + "min-reduction sample of a 32_FLOAT T# with address 0 and DST_SEL 1 for every component");
    RequireNullReads(constantNull, zero, prefix + "min-reduction sample of a 32_FLOAT T# with address 0 and DST_SEL 1 for every component");
    Require(constantNull.SameModule(formatlessOnes), prefix + "a 32_FLOAT T# with address 0 and DST_SEL 1 for every component, whose bound mode returns the constants, did not keep mode 0");
}

struct Module {
    std::uint64_t pipeline = 0;
    std::vector<std::uint32_t> spirv;

    bool operator==(const Module&) const = default;
};

Module RecompilePixel(std::span<const std::uint32_t> code, const ShaderRecompiler::SpirvTarget& target, std::span<const std::uint32_t> slot, const std::string& name) {
    std::vector<std::uint32_t> userData(12, 0u);
    std::copy(slot.begin(), slot.end(), userData.begin() + 4);
    ShaderRecompiler::ShaderPixelStageInfo pixel{};
    pixel.inputAddr = ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionX) | ShaderRecompiler::PixelInputBit(ShaderRecompiler::PixelInput::PositionY);
    pixel.posX = true;
    pixel.posY = true;
    pixel.targetOutputMode[0] = 9;
    pixel.targetExportMapping.fill(0xe4u);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Fragment, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64u, 0, userData, std::nullopt, pixel, std::nullopt, memory},
        target,
        PixelPushLayout(0u, target)
    };
    request.useCache = true;
    const auto result = ShaderRecompiler::Recompile(request);
    Require(result.registrationModule, name + ": the pixel shader was not emitted in registration form");
    Module module{result.PipelineVariantId(), result.spirv.Copy()};
    Require(module.pipeline != 0u && !module.spirv.empty(), name + ": no specialized module");
    return module;
}

ShaderRecompiler::SpirvTarget RegistrationTarget(const AgcDriver::VulkanDevice& device, bool nullDescriptor) {
    auto target = device.Target();
    target.registrationModules = true;
    target.nullDescriptor = nullDescriptor;
    return target;
}

std::string RegistrationPrefix(bool nullDescriptor) {
    return std::string("registration, ") + (nullDescriptor ? "nullDescriptor" : "no nullDescriptor") + ": ";
}

void RegistrationBuffers(const AgcDriver::VulkanDevice& device, bool nullDescriptor, std::size_t index) {
    const auto target = RegistrationTarget(device, nullDescriptor);
    const auto prefix = RegistrationPrefix(nullDescriptor);
    const auto& bufferCode = PixelBufferCodes.at(index);
    const auto buffer = [&](const std::array<std::uint32_t, 4>& slot, const std::string& name) { return RecompilePixel(bufferCode, target, slot, prefix + name); };
    const auto bound = buffer(Buffer(Input.data(), InputBytes, Format32UInt), "bound 32_UINT V#");
    const auto zero = buffer({0u, 0u, 0u, 0u}, "zero V#");
    Require(bound != zero, prefix + "a zero V# shared the bound 32_UINT V#'s registration module");
    Require(buffer(Buffer(nullptr, InputBytes, Format32UInt), "32_UINT V# with address 0") == bound, prefix + "a 32_UINT V# with address 0 did not share the bound V#'s registration module");
    Require(buffer(Buffer(Input.data(), 0u, Format32UInt), "32_UINT V# with 0 records") == bound, prefix + "a 32_UINT V# with 0 records did not share the bound V#'s registration module");
    Require(buffer(Buffer(std::uintptr_t{0u}, InputBytes, 0x7fu), "V# with address 0 and format 127") == zero, prefix + "a V# with address 0 and format 127 did not fall back to the zero V#'s registration module");
    Require(buffer(Buffer(reinterpret_cast<std::uintptr_t>(Input.data()) + 2u, 0u, Format32UInt), "misaligned 32_UINT V# with 0 records") == zero, prefix + "a 32_UINT V# with 0 records and a base 2 bytes past a dword did not fall back to the zero V#'s registration module");
    Require(buffer(Buffer(std::uintptr_t{0u}, InputBytes, Format32UInt, 0xfaau), "32_UINT V# with address 0 and DST_SEL 2 for x") == zero, prefix + "a 32_UINT V# with address 0 and the reserved DST_SEL 2 did not fall back to the zero V#'s registration module");
}

void RegistrationImages(const AgcDriver::VulkanDevice& device, bool nullDescriptor, std::size_t index) {
    const auto target = RegistrationTarget(device, nullDescriptor);
    const auto prefix = RegistrationPrefix(nullDescriptor);
    const auto& imageCode = PixelImageCodes.at(index);
    const auto image = [&](const std::array<std::uint32_t, 8>& slot, const std::string& name) { return RecompilePixel(imageCode, target, slot, prefix + name); };
    const auto boundImage = image(Image(reinterpret_cast<std::uintptr_t>(Texels.data()), Type2D, ImageFormat32UInt), "bound 32_UINT T#");
    const auto formatless = image(Image(0u, Type2D, 0u), "T# with address 0 and no format");
    Require(boundImage != formatless, prefix + "a T# with no format shared the bound 32_UINT T#'s registration module");
    Require(image(Image(0u, Type2D, ImageFormat32UInt), "32_UINT T# with address 0") == boundImage, prefix + "a 32_UINT T# with address 0 did not share the bound T#'s registration module");
    Require(image(Image(0u, Type2D, UndefinedImageFormat), "T# with address 0 and format 100") == formatless, prefix + "a T# with address 0 and the undefined format 100 did not fall back to mode 0 in a registration module");
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestAllocations::Mutation().Add(Texels.data(), sizeof(Texels), true, true, true);
        const bool nullDescriptor = device->Target().nullDescriptor;
        std::printf("null descriptor fields: device registrationModules=%d nullDescriptor=%d\n", device->Target().registrationModules, nullDescriptor);
        const std::array<Setting, 2> settings{{
            {false, false, "compute, no nullDescriptor"},
            {false, true, "compute, nullDescriptor"},
        }};
        std::vector<std::string> failures;
        const auto section = [&](const std::string& name, const auto& run) {
            try {
                run();
                std::printf("null descriptor fields: %s passed\n", name.c_str());
            } catch (const std::exception& error) {
                std::printf("null descriptor fields: %s FAILED: %s\n", name.c_str(), error.what());
                failures.push_back(name);
            }
        };
        std::size_t index = 0;
        for (const auto& setting : settings) {
            const auto registration = RegistrationPrefix(setting.nullDescriptor);
            section(registration + "buffers", [&] { RegistrationBuffers(*device, setting.nullDescriptor, index); });
            section(registration + "images", [&] { RegistrationImages(*device, setting.nullDescriptor, index); });
            if (setting.nullDescriptor && !nullDescriptor) {
                std::printf("null descriptor fields: %s skipped, the device has no nullDescriptor\n", setting.name.c_str());
                ++index;
                continue;
            }
            section(setting.name + ": buffers", [&] { Buffers(*device, setting, index * 2u); });
            section(setting.name + ": dispatch order", [&] { BufferOrder(*device, setting, index * 2u + 1u); });
            section(setting.name + ": image loads", [&] { LoadImages(*device, setting, index); });
            if (device->SamplerFilterMinmax()) {
                section(setting.name + ": image samples", [&] { SampleImages(*device, setting, index); });
            } else {
                std::printf("null descriptor fields: %s: image samples skipped, the device has no min/max sampler reduction\n", setting.name.c_str());
            }
            ++index;
        }
        GuestAllocations::Mutation().Remove(Texels.data());
        Require(failures.empty(), std::to_string(failures.size()) + " null descriptor field sections failed");
        std::puts("null descriptor fields tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
