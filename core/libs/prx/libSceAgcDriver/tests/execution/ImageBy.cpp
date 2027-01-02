#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ColorTargetLayout.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Width = 61;
constexpr std::uint32_t Height = 33;
constexpr std::uint32_t Levels = 2;
constexpr std::size_t Bytes = 16384;
std::uint32_t FillValue(std::uint32_t index) { return (index & 1u) != 0u ? 0x20u + index : 0x60u + index; }
constexpr std::uint32_t R8UInt = 5;
constexpr std::uint32_t R16UInt = 11;
constexpr std::uint32_t Rg8UInt = 18;
constexpr std::uint32_t R32UInt = 20;
constexpr std::uint32_t R32Float = 22;
constexpr std::uint32_t Rgba8UInt = 60;
constexpr std::uint32_t Identity = 0xfacu;
constexpr std::uint32_t Z64KBX = 24;
constexpr std::size_t ZBytes = 65536;
constexpr std::array<std::uint32_t, 6> Swizzles{0xf2eu, 0x977u, 0x924u, 0x000u, 0x249u, 0xde5u};
alignas(256) std::array<std::uint8_t, Bytes> Texels{};
alignas(256) std::array<std::uint8_t, ZBytes * 2u> ZStorage{};
const std::span<std::uint8_t, ZBytes> ZTexels(ZStorage.data() + ((ZBytes - reinterpret_cast<std::uintptr_t>(ZStorage.data()) % ZBytes) % ZBytes), ZBytes);
alignas(256) std::array<std::uint32_t, Threads * 4> Input{};
alignas(256) std::array<std::uint32_t, Threads * 4> Output{};

struct Format {
    std::uint32_t id;
    std::uint32_t bytes;
    std::uint32_t components;
};

std::vector<std::uint32_t> Code(std::uint32_t opcode, std::uint32_t dmask) {
    std::vector<std::uint32_t> code{0x34060084u, 0xe0381000u, 0x80031e03u, 0xbf8c3f70u};
    for (std::uint32_t index = 0; index < 4u; ++index) {
        code.push_back(0x7e0002ffu | ((10u + index) << 17u));
        code.push_back(FillValue(index));
    }
    code.push_back(0xf0000008u | (opcode << 18u) | (dmask << 8u));
    code.push_back(0x00010a1eu);
    code.push_back(0xbf8c3f70u);
    code.push_back(0xe0781000u);
    code.push_back(0x80000a03u);
    code.push_back(0xbf810000u);
    return code;
}

std::array<std::uint32_t, 8> Descriptor(std::uint32_t format, std::uint32_t swizzle, const void* base = Texels.data(), std::uint32_t levels = Levels, std::uint32_t swizzleMode = 0u) {
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    return {static_cast<std::uint32_t>(address >> 8u), static_cast<std::uint32_t>(address >> 40u) | (format << 20u) | (((Width - 1u) & 3u) << 30u),
        ((Width - 1u) >> 2u) | ((Height - 1u) << 14u), swizzle | ((levels - 1u) << 16u) | (swizzleMode << 20u) | (9u << 28u), 0u, (levels - 1u) << 4u, 0u, 0u};
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

std::uint32_t TexelValue(std::uint32_t level, std::uint32_t x, std::uint32_t y, std::uint32_t component, std::uint32_t bytes) {
    const auto value = level * 0x9e37u + y * 0x51u + x * 0x13u + component * 0x2bu + 1u;
    return bytes == 1u ? value & 0xffu : value & 0xffffu;
}

std::uint64_t TexelOffset(const AgcDriver::Graphics::TileMipLayout& mip, const Format& format, std::uint32_t x, std::uint32_t y, std::uint32_t component) {
    return mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + (x * format.components + component) * format.bytes;
}

void FillTexels(const Format& format) {
    Texels.fill(0xeeu);
    const auto descriptor = Descriptor(format.id, 0xfacu);
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(descriptor));
    Require(surface.mips.size() == Levels, "image BY mip count");
    for (std::uint32_t level = 0; level < Levels; ++level) {
        const auto& mip = surface.mips[level];
        const auto width = std::max(Width >> level, 1u);
        const auto height = std::max(Height >> level, 1u);
        for (std::uint32_t y = 0; y < height; ++y) {
            for (std::uint32_t x = 0; x < width; ++x) {
                for (std::uint32_t component = 0; component < format.components; ++component) {
                    const auto value = TexelValue(level, x, y, component, format.bytes);
                    const auto offset = TexelOffset(mip, format, x, y, component);
                    Require(offset + format.bytes <= Texels.size(), "image BY texture size");
                    std::memcpy(Texels.data() + offset, &value, format.bytes);
                }
            }
        }
    }
}

constexpr std::array<std::uint32_t, 16> Xs{0u, 1u, 2u, 3u, 5u, 6u, 7u, Width - 4u, Width - 3u, Width - 2u, Width - 1u, Width, 29u, 30u, 0xffffffffu, 0x80000000u};
constexpr std::array<std::uint32_t, 3> Mips{0u, 1u, Levels};

void FillInput() {
    constexpr std::array<std::uint32_t, 5> ys{0u, 1u, 2u, Height, 0xffffffffu};
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        Input[thread * 4u + 0u] = Xs[thread % Xs.size()];
        Input[thread * 4u + 1u] = ys[(thread * 3u) % ys.size()];
        Input[thread * 4u + 2u] = Mips[(thread / 2u) % Mips.size()];
        Input[thread * 4u + 3u] = 0u;
    }
}

void FillStoreInput() {
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        Input[thread * 4u + 0u] = Xs[thread % Xs.size()];
        Input[thread * 4u + 1u] = thread;
        Input[thread * 4u + 2u] = Mips[(thread / 2u) % Mips.size()];
        Input[thread * 4u + 3u] = 0u;
    }
}

auto CompileImageBy(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, const std::array<std::uint32_t, 8>& descriptor) {
    std::vector<std::uint32_t> userData(16, 0u);
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    std::copy(output.begin(), output.end(), userData.begin());
    std::copy(descriptor.begin(), descriptor.end(), userData.begin() + 4);
    std::copy(input.begin(), input.end(), userData.begin() + 12);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory}, device.Target(), {0, 0, 0, 128}};
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Run(AgcDriver::VulkanDevice& device, std::uint32_t opcode, const std::array<std::uint32_t, 8>& descriptor, std::uint32_t dmask) {
    const auto code = Code(opcode, dmask);
    const auto result = CompileImageBy(device, code, descriptor);
    device.Dispatch(result, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Run(AgcDriver::VulkanDevice& device, std::uint32_t opcode, std::uint32_t format, std::uint32_t dmask, std::uint32_t swizzle = Identity) {
    Run(device, opcode, Descriptor(format, swizzle), dmask);
}

void Check(AgcDriver::VulkanDevice& device, std::uint32_t opcode, const Format& format, std::uint32_t dmask, std::uint32_t swizzle = Identity) {
    const auto elements = (opcode & 1u) != 0u ? 4u : 2u;
    const bool mip = (opcode & 8u) != 0u;
    const auto dwords = static_cast<std::uint32_t>(std::popcount(dmask));
    const auto name = "image BY opcode " + std::to_string(opcode) + " format " + std::to_string(format.id) + " dmask " + std::to_string(dmask) + " swizzle " + std::to_string(swizzle);
    FillTexels(format);
    FillInput();
    const auto initial = Texels;
    Output.fill(0xdeadbeefu);
    Run(device, opcode, format.id, dmask, swizzle);
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const auto x = Input[thread * 4u + 0u];
        const auto y = Input[thread * 4u + 1u];
        const auto level = mip ? Input[thread * 4u + 2u] : 0u;
        const auto width = level < Levels ? std::max(Width >> level, 1u) : 0u;
        const auto height = level < Levels ? std::max(Height >> level, 1u) : 0u;
        const bool inside = level < Levels && x < width && width - x >= elements && y < height;
        const auto first = x & ~(elements - 1u);
        for (std::uint32_t index = 0; index < 4u; ++index) {
            auto expected = FillValue(index);
            if (index < dwords) expected = inside ? TexelValue(level, first + index / format.components, y, index % format.components, format.bytes) : 0u;
            const auto actual = Output[thread * 4u + index];
            Require(actual == expected, name + ": thread " + std::to_string(thread) + " (x " + std::to_string(x) + ", y " + std::to_string(y) + ", mip " + std::to_string(level) + ") v" + std::to_string(10u + index) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
        }
    }
    Require(Texels == initial, name + ": the load changed the texture");
}

void CheckDepthBits(AgcDriver::VulkanDevice& device, std::uint32_t swizzle) {
    const auto name = "image BY2 of a 64KB_Z_X 16_UINT image with swizzle " + std::to_string(swizzle);
    const AgcDriver::Graphics::ColorTargetLayout layout(Width, Height, AgcDriver::Graphics::ColorTileMode::Z64KBX, 2u);
    Require(layout.Bytes() <= ZTexels.size(), name + ": surface size");
    std::ranges::fill(ZTexels, std::uint8_t{0xeeu});
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const auto value = TexelValue(0u, x, y, 0u, 2u);
            std::memcpy(ZTexels.data() + layout.Offset(x, y), &value, 2u);
        }
    }
    FillInput();
    Output.fill(0xdeadbeefu);
    Run(device, 0x42u, Descriptor(R16UInt, swizzle, ZTexels.data(), 1u, Z64KBX), 0x3u);
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const auto x = Input[thread * 4u + 0u];
        const auto y = Input[thread * 4u + 1u];
        const bool inside = x < Width && Width - x >= 2u && y < Height;
        for (std::uint32_t index = 0; index < 4u; ++index) {
            const auto expected = index >= 2u ? FillValue(index) : inside ? TexelValue(0u, (x & ~1u) + index, y, 0u, 2u) : 0u;
            const auto actual = Output[thread * 4u + index];
            Require(actual == expected, name + ": thread " + std::to_string(thread) + " (x " + std::to_string(x) + ", y " + std::to_string(y) + ") v" + std::to_string(10u + index) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
        }
    }
}

void CheckStore(AgcDriver::VulkanDevice& device, std::uint32_t opcode, const Format& format, std::uint32_t dmask, std::uint32_t swizzle = Identity) {
    const auto elements = (opcode & 1u) != 0u ? 4u : 2u;
    const bool mip = (opcode & 8u) != 0u;
    const auto name = "image BY store opcode " + std::to_string(opcode) + " format " + std::to_string(format.id) + " dmask " + std::to_string(dmask) + " swizzle " + std::to_string(swizzle);
    FillTexels(format);
    FillStoreInput();
    auto expected = Texels;
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(Descriptor(format.id, 0xfacu)));
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        const auto x = Input[thread * 4u + 0u];
        const auto y = Input[thread * 4u + 1u];
        const auto level = mip ? Input[thread * 4u + 2u] : 0u;
        const auto width = level < Levels ? std::max(Width >> level, 1u) : 0u;
        const auto height = level < Levels ? std::max(Height >> level, 1u) : 0u;
        if (!(level < Levels && x < width && width - x >= elements && y < height)) continue;
        const auto groupTexels = 4u / (format.bytes * format.components);
        const auto laneInGroup = x % groupTexels;
        for (std::uint32_t element = 0u; element < elements && laneInGroup + element < groupTexels; ++element) {
            for (std::uint32_t component = 0; component < format.components; ++component) {
                const auto lane = element * format.components + component;
                const auto value = std::min(FillValue(lane), format.bytes == 1u ? 0xffu : 0xffffu);
                std::memcpy(expected.data() + TexelOffset(surface.mips[level], format, x + element, y, component), &value, format.bytes);
            }
        }
    }
    Output.fill(0xdeadbeefu);
    Run(device, opcode, format.id, dmask, swizzle);
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(Texels.data()), Texels.size(), nullptr, "test");
    device.WaitIdle();
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        for (std::uint32_t index = 0; index < 4u; ++index) {
            Require(Output[thread * 4u + index] == FillValue(index), name + ": the store changed the source registers");
        }
    }
    std::uint32_t differences = 0;
    for (std::uint32_t level = 0; level < Levels; ++level) {
        const auto& mip = surface.mips[level];
        const auto width = std::max(Width >> level, 1u);
        const auto height = std::max(Height >> level, 1u);
        for (std::uint32_t y = 0; y < height; ++y) {
            for (std::uint32_t x = 0; x < width; ++x) {
                for (std::uint32_t component = 0; component < format.components; ++component) {
                    const auto offset = TexelOffset(mip, format, x, y, component);
                    for (std::uint32_t byte = 0; byte < format.bytes; ++byte) {
                        if (Texels[offset + byte] != expected[offset + byte]) {
                            ++differences;
                            if (differences <= 40u) std::cerr << name << ": level " << level << " x " << x << " y " << y << " component " << component << " byte " << byte << " got " << static_cast<std::uint32_t>(Texels[offset + byte]) << ", expected " << static_cast<std::uint32_t>(expected[offset + byte]) << "\n";
                        }
                    }
                }
            }
        }
    }
    Require(differences == 0u, name + ": stored texels mismatch (" + std::to_string(differences) + " differences)");
    Require(Texels == expected, name + ": the store changed memory outside the texel surface");
}

void CheckUnfitting(AgcDriver::VulkanDevice& device, std::uint32_t opcode, const Format& format, std::uint32_t dmask, std::uint32_t swizzle = Identity) {
    const bool store = (opcode & 0x10u) != 0u;
    const auto dwords = store ? 0u : static_cast<std::uint32_t>(std::popcount(dmask));
    const auto name = "image BY unfitting opcode " + std::to_string(opcode) + " format " + std::to_string(format.id) + " dmask " + std::to_string(dmask) + " swizzle " + std::to_string(swizzle);
    FillTexels(format);
    if (store) FillStoreInput();
    else FillInput();
    const auto initial = Texels;
    Output.fill(0xdeadbeefu);
    Run(device, opcode, format.id, dmask, swizzle);
    AgcDriver::Graphics::StorageTexture::FlushPending(reinterpret_cast<std::uintptr_t>(Texels.data()), Texels.size(), nullptr, "test");
    device.WaitIdle();
    for (std::uint32_t thread = 0; thread < Threads; ++thread) {
        for (std::uint32_t index = 0; index < 4u; ++index) {
            const auto expected = index < dwords ? 0u : FillValue(index);
            const auto actual = Output[thread * 4u + index];
            Require(actual == expected, name + ": thread " + std::to_string(thread) + " v" + std::to_string(10u + index) + " is " + std::to_string(actual) + ", expected " + std::to_string(expected));
        }
    }
    Require(Texels == initial, name + ": the texture changed");
}

void Refused(AgcDriver::VulkanDevice& device, std::uint32_t opcode, std::uint32_t format, std::uint32_t dmask, std::uint32_t swizzle, const char* reason) {
    bool refused = false;
    try { Run(device, opcode, format, dmask, swizzle); }
    catch (const std::exception& error) { refused = std::string(error.what()).find(reason) != std::string::npos; }
    Require(refused, "image BY opcode " + std::to_string(opcode) + " format " + std::to_string(format) + " was not refused");
}

void RefuseExtraBase(AgcDriver::VulkanDevice& device) {
    auto descriptor = Descriptor(R8UInt, 0xfacu);
    descriptor[1] = (descriptor[1] & 0x3fffffffu) | (3u << 30u);
    descriptor[2] = (511u >> 2u) | (255u << 14u);
    descriptor[3] = 0xfacu | (10u << 12u) | (10u << 16u) | (9u << 28u);
    descriptor[5] = 11u << 4u;
    for (const auto opcode : {0x42u, 0x43u, 0x4au, 0x4bu}) {
        const auto code = Code(opcode, (opcode & 1u) != 0u ? 0xfu : 0x3u);
        bool refused = false;
        try { static_cast<void>(CompileImageBy(device, code, descriptor)); }
        catch (const std::exception& error) { refused = std::string_view(error.what()).find("an image_load at a base level past the chain") != std::string_view::npos; }
        Require(refused, "BY image opcode " + std::to_string(opcode) + " did not refuse an extra-base sampled load");
    }
    std::cout << "BY2/BY4 extra-base compiler refusals passed (no dispatch)\n";
}

}

int main(int argc, char** argv) {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Require(argc == 1 || (argc == 2 && std::string_view(argv[1]) == "--extra-base"), "unknown image BY test mode");
        if (argc == 2) {
            RefuseExtraBase(*device);
            return 0;
        }
        GuestAllocations::Mutation().Add(Texels.data(), Bytes, true, true, true);
        GuestAllocations::Mutation().Add(ZStorage.data(), ZStorage.size(), true, true, true);
        AgcDriver::GuestMemory::CollectWrites(reinterpret_cast<std::uintptr_t>(ZTexels.data()), ZBytes);
        constexpr Format r8{R8UInt, 1u, 1u};
        constexpr Format r16{R16UInt, 2u, 1u};
        constexpr Format rg8{Rg8UInt, 1u, 2u};
        for (const auto opcode : {0x42u, 0x4au}) {
            Check(*device, opcode, r8, 0x3u);
            Check(*device, opcode, r16, 0x3u);
            Check(*device, opcode, rg8, 0xfu);
        }
        for (const auto opcode : {0x43u, 0x4bu}) Check(*device, opcode, r8, 0xfu);
        for (const auto swizzle : Swizzles) {
            for (const auto opcode : {0x42u, 0x4au}) {
                Check(*device, opcode, r8, 0x3u, swizzle);
                Check(*device, opcode, r16, 0x3u, swizzle);
                Check(*device, opcode, rg8, 0xfu, swizzle);
            }
            for (const auto opcode : {0x43u, 0x4bu}) Check(*device, opcode, r8, 0xfu, swizzle);
        }
        CheckDepthBits(*device, Identity);
        for (const auto swizzle : Swizzles) CheckDepthBits(*device, swizzle);
        constexpr Format r32{R32UInt, 4u, 1u};
        constexpr Format rgba8{Rgba8UInt, 1u, 4u};
        for (const auto swizzle : {Identity, 0xf2eu, 0x977u, 0x924u, 0x000u, 0x249u, 0xde5u}) {
            for (const auto opcode : {0x52u, 0x5au}) {
                CheckStore(*device, opcode, r8, 0x3u, swizzle);
                CheckStore(*device, opcode, r16, 0x3u, swizzle);
                CheckStore(*device, opcode, rg8, 0xfu, swizzle);
            }
            for (const auto opcode : {0x53u, 0x5bu}) CheckStore(*device, opcode, r8, 0xfu, swizzle);
        }
        for (const auto opcode : {0x42u, 0x43u, 0x4au, 0x4bu, 0x52u, 0x53u, 0x5au, 0x5bu}) {
            const bool four = (opcode & 1u) != 0u;
            for (std::uint32_t dmask = 1u; dmask < 16u; ++dmask) {
                if (dmask != (four ? 0xfu : 0x3u)) CheckUnfitting(*device, opcode, r8, dmask);
            }
            for (const auto& format : {r32, rgba8}) {
                if (!four) CheckUnfitting(*device, opcode, format, 0x3u);
                CheckUnfitting(*device, opcode, format, 0xfu);
            }
            CheckUnfitting(*device, opcode, r16, 0xfu);
            CheckUnfitting(*device, opcode, rg8, four ? 0xfu : 0x3u);
            CheckUnfitting(*device, opcode, r8, 0x5u, 0xf2eu);
            Refused(*device, opcode, R32Float, 0xfu, Identity, "in a measured format");
        }
        GuestAllocations::Mutation().Remove(ZStorage.data());
        GuestAllocations::Mutation().Remove(Texels.data());
        std::cout << "image BY2/BY4 execution tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
