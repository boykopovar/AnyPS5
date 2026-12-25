#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/TextureTiling.hpp"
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
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t Threads = 32;
constexpr std::uint32_t Words = 8;
constexpr std::uint32_t ResultWord = 4;
constexpr std::uint32_t Size = 8;
constexpr std::uint32_t Faces = 6;
constexpr std::uint32_t Elements = 2;
constexpr std::uint32_t Layers = Faces * Elements;
constexpr std::uint32_t SlicesPerElement = 8;
constexpr std::uint32_t StoreThreads = Size * Size * Layers;
constexpr std::uint32_t Format32Float = 22;
constexpr std::uint32_t TypeCube = 11;
constexpr std::uint32_t Type2DArray = 13;
constexpr std::uint32_t ClampEdge = 2;
constexpr std::size_t BlockBytes = 65536;
constexpr double Tolerance = 0.25;
alignas(256) std::array<std::uint32_t, Threads * Words> Buffer{};
alignas(256) std::array<std::uint32_t, StoreThreads * 4u> StoreInput{};

alignas(256) constexpr std::array<std::uint32_t, 10> SampleCode{
    0x34020085u, 0xe03c1000u, 0x80000201u, 0xbf8c3f70u, 0xf09c0f18u, 0x00610502u, 0xbf8c3f70u, 0xe0781010u, 0x80000501u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 10> GatherCode{
    0x34020085u, 0xe03c1000u, 0x80000201u, 0xbf8c3f70u, 0xf11c0118u, 0x00610502u, 0xbf8c3f70u, 0xe0781010u, 0x80000501u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 12> SampleBesidePlaneCode{
    0x34020085u, 0xe03c1000u, 0x80000201u, 0xbf8c3f70u, 0xf09c0118u, 0x00610502u, 0xf09c0118u, 0x00640602u, 0xbf8c3f70u, 0xe0741010u, 0x80000501u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 9> StoreCode{
    0x8f118510u, 0x4a020011u, 0x34020284u, 0xe0381000u, 0x80000201u, 0xbf8c3f70u, 0xf0201128u, 0x00010502u, 0xbf810000u,
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "image sample cube seams: cannot allocate the guest block");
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

    std::uint8_t* Data() const { return block; }

private:
    std::uint8_t* block = nullptr;
};

struct Source {
    const char* name;
    double offset;
    std::uint32_t elements;
};

constexpr Source Uploaded{"uploaded", 0.0, Elements};
constexpr Source StoredAsArray{"stored through a 2D array T#", 20000.0, Elements};
constexpr Source StoredAsCube{"stored through a cube T#", 40000.0, 1u};

struct Sample {
    std::uint32_t face;
    double x;
    double y;
};

struct FacePoint {
    std::uint32_t face;
    double s;
    double t;
};

Sample SampleOf(std::uint32_t tid) {
    constexpr double low = 0.25;
    constexpr double high = static_cast<double>(Size) - 0.25;
    if (tid < Faces * 4u) {
        const double along = static_cast<double>((tid * 3u) % Size) + 0.5;
        switch (tid % 4u) {
            case 0u: return {tid / 4u, low, along};
            case 1u: return {tid / 4u, high, along};
            case 2u: return {tid / 4u, along, low};
            default: return {tid / 4u, along, high};
        }
    }
    if (tid < Faces * 5u) {
        const auto corner = tid % 4u;
        return {tid - Faces * 4u, (corner & 1u) != 0u ? high : low, (corner & 2u) != 0u ? high : low};
    }
    return tid % 2u == 0u ? Sample{2u, 3.5, 4.5} : Sample{5u, 4.0, 2.75};
}

std::array<double, 3> Direction(std::uint32_t face, double s, double t) {
    switch (face) {
        case 0u: return {1.0, -t, -s};
        case 1u: return {-1.0, -t, s};
        case 2u: return {s, 1.0, t};
        case 3u: return {s, -1.0, -t};
        case 4u: return {s, -t, 1.0};
        default: return {-s, -t, -1.0};
    }
}

FacePoint PointOf(const std::array<double, 3>& direction) {
    const auto [x, y, z] = direction;
    const double ax = std::fabs(x);
    const double ay = std::fabs(y);
    const double az = std::fabs(z);
    if (az >= ax && az >= ay) return z >= 0.0 ? FacePoint{4u, x / az, -y / az} : FacePoint{5u, -x / az, -y / az};
    if (ay >= ax) return y >= 0.0 ? FacePoint{2u, x / ay, z / ay} : FacePoint{3u, x / ay, -z / ay};
    return x >= 0.0 ? FacePoint{0u, -z / ax, -y / ax} : FacePoint{1u, z / ax, -y / ax};
}

double Value(std::uint32_t layer, std::uint32_t x, std::uint32_t y, const Source& source) {
    return 1000.0 * static_cast<double>(layer + 1u) + 10.0 * static_cast<double>(x) + static_cast<double>(y) + source.offset;
}

double Texel(std::uint32_t face, std::int32_t x, std::int32_t y, std::uint32_t element, const Source& source) {
    constexpr auto size = static_cast<std::int32_t>(Size);
    const bool outsideX = x < 0 || x >= size;
    const bool outsideY = y < 0 || y >= size;
    if (!outsideX && !outsideY) return Value(element * Faces + face, static_cast<std::uint32_t>(x), static_cast<std::uint32_t>(y), source);
    Require(!(outsideX && outsideY), "image sample cube seams: a corner texel has no single value");
    constexpr double beyond = 1.0 + 1.0 / 1024.0;
    const auto coordinate = [&](std::int32_t index) { return std::clamp(2.0 * (static_cast<double>(index) + 0.5) / static_cast<double>(Size) - 1.0, -beyond, beyond); };
    const auto neighbour = PointOf(Direction(face, coordinate(x), coordinate(y)));
    Require(neighbour.face != face, "image sample cube seams: a texel outside a face did not leave it");
    const auto index = [](double value) { return static_cast<std::uint32_t>(std::clamp(static_cast<std::int32_t>(std::floor((value + 1.0) * 0.5 * static_cast<double>(Size))), 0, size - 1)); };
    return Value(element * Faces + neighbour.face, index(neighbour.s), index(neighbour.t), source);
}

struct Range {
    double low;
    double high;
};

Range TexelRange(std::uint32_t face, std::int32_t x, std::int32_t y, std::uint32_t element, const Source& source) {
    constexpr auto size = static_cast<std::int32_t>(Size);
    if ((x < 0 || x >= size) && (y < 0 || y >= size)) {
        const auto insideX = std::clamp(x, 0, size - 1);
        const auto insideY = std::clamp(y, 0, size - 1);
        const std::array<double, 3> adjacent{Texel(face, insideX, insideY, element, source), Texel(face, x, insideY, element, source), Texel(face, insideX, y, element, source)};
        return {*std::ranges::min_element(adjacent), *std::ranges::max_element(adjacent)};
    }
    const double value = Texel(face, x, y, element, source);
    return {value, value};
}

std::array<Range, 4> ExpectedTexels(const Sample& sample, std::uint32_t element, const Source& source) {
    const auto x = static_cast<std::int32_t>(std::floor(sample.x - 0.5));
    const auto y = static_cast<std::int32_t>(std::floor(sample.y - 0.5));
    return {TexelRange(sample.face, x, y + 1, element, source), TexelRange(sample.face, x + 1, y + 1, element, source), TexelRange(sample.face, x + 1, y, element, source), TexelRange(sample.face, x, y, element, source)};
}

Range ExpectedSample(const Sample& sample, std::uint32_t element, const Source& source) {
    const auto texels = ExpectedTexels(sample, element, source);
    const double ax = sample.x - 0.5 - std::floor(sample.x - 0.5);
    const double ay = sample.y - 0.5 - std::floor(sample.y - 0.5);
    const std::array<double, 4> weights{(1.0 - ax) * ay, ax * ay, ax * (1.0 - ay), (1.0 - ax) * (1.0 - ay)};
    Range range{0.0, 0.0};
    for (std::size_t index = 0; index < texels.size(); ++index) {
        range.low += weights[index] * texels[index].low;
        range.high += weights[index] * texels[index].high;
    }
    return range;
}

std::uint32_t Bits(double value) {
    return std::bit_cast<std::uint32_t>(static_cast<float>(value));
}

std::array<std::uint32_t, 8> TextureDescriptor(const GuestBlock& texels, std::uint32_t type) {
    const auto address = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(texels.Data()));
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32Float << 20u) | (((Size - 1u) & 3u) << 30u),
        ((Size - 1u) >> 2u) | ((Size - 1u) << 14u),
        0xfacu | (type << 28u),
        Layers - 1u,
        0u,
        0u,
        0u,
    };
}

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void FillTexture(const GuestBlock& texels) {
    std::fill_n(texels.Data(), BlockBytes, std::uint8_t{0});
    const auto surface = AgcDriver::Graphics::DescribeSurface(AgcDriver::Graphics::DecodeTextureResource(TextureDescriptor(texels, TypeCube)));
    Require(surface.layers == Layers && surface.mips.size() == 1u && surface.guestBytes <= BlockBytes, "image sample cube seams: the cubes do not fit the texel storage");
    const auto& mip = surface.mips[0];
    for (std::uint32_t layer = 0; layer < Layers; ++layer) {
        for (std::uint32_t y = 0; y < mip.height; ++y) {
            for (std::uint32_t x = 0; x < mip.width; ++x) {
                const auto bits = Bits(Value(layer, x, y, Uploaded));
                std::copy_n(reinterpret_cast<const std::uint8_t*>(&bits), 4u, texels.Data() + surface.GuestLayerOffset(layer) + mip.tiledOffset + static_cast<std::uint64_t>(y) * mip.pitchBytes + x * 4u);
            }
        }
    }
}

void Dispatch(AgcDriver::VulkanDevice& device, std::span<const std::uint32_t> code, std::span<const std::uint32_t> userData, std::uint32_t groups) {
    const ShaderRecompiler::ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {groups > 1u, false, false}, false, 1};
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    device.Dispatch(result, groups, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void StoreTexture(AgcDriver::VulkanDevice& device, const GuestBlock& texels, std::uint32_t type, const Source& source) {
    for (std::uint32_t texel = 0; texel < StoreThreads; ++texel) {
        const auto x = texel % Size;
        const auto y = texel / Size % Size;
        const auto layer = texel / (Size * Size);
        auto* words = &StoreInput[texel * 4u];
        words[0] = x;
        words[1] = y;
        words[2] = layer;
        words[3] = Bits(Value(layer, x, y, source));
    }
    std::vector<std::uint32_t> userData(16, 0u);
    const auto buffer = BufferDescriptor(StoreInput.data(), static_cast<std::uint32_t>(sizeof(StoreInput)));
    const auto texture = TextureDescriptor(texels, type);
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    Dispatch(device, StoreCode, userData, source.elements * Faces * Size * Size / Threads);
}

std::vector<std::uint32_t> Prepare(const GuestBlock& block, std::uint32_t element) {
    Buffer.fill(0xdeadbeefu);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto sample = SampleOf(tid);
        auto* words = &Buffer[tid * Words];
        words[0] = Bits(1.0 + sample.x / static_cast<double>(Size));
        words[1] = Bits(1.0 + sample.y / static_cast<double>(Size));
        words[2] = Bits(static_cast<double>(element * SlicesPerElement + sample.face));
    }
    std::vector<std::uint32_t> userData(24, 0u);
    const auto buffer = BufferDescriptor(Buffer.data(), static_cast<std::uint32_t>(sizeof(Buffer)));
    const auto texture = TextureDescriptor(block, TypeCube);
    const std::array<std::uint32_t, 4> sampler{ClampEdge | (ClampEdge << 3u) | (ClampEdge << 6u), 0xfffu << 12u, (1u << 20u) | (1u << 22u) | (1u << 26u), 0u};
    std::copy(buffer.begin(), buffer.end(), userData.begin());
    std::copy(texture.begin(), texture.end(), userData.begin() + 4);
    std::copy(sampler.begin(), sampler.end(), userData.begin() + 12);
    const auto plane = TextureDescriptor(block, Type2DArray);
    std::copy(plane.begin(), plane.end(), userData.begin() + 16);
    return userData;
}

void Run(AgcDriver::VulkanDevice& device, const GuestBlock& block, bool gather, std::uint32_t element, const Source& source) {
    const auto userData = Prepare(block, element);
    Dispatch(device, gather ? std::span<const std::uint32_t>(GatherCode) : std::span<const std::uint32_t>(SampleCode), std::span(userData).first(16), 1u);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto sample = SampleOf(tid);
        const auto texels = ExpectedTexels(sample, element, source);
        for (std::uint32_t component = 0; component < (gather ? 4u : 1u); ++component) {
            const double value = std::bit_cast<float>(Buffer[tid * Words + ResultWord + component]);
            const auto expected = gather ? texels[component] : ExpectedSample(sample, element, source);
            const auto bounds = expected.low == expected.high ? std::to_string(expected.low) : std::to_string(expected.low) + " to " + std::to_string(expected.high) + " (a corner texel is the host's choice from its three neighbours)";
            Require(value >= expected.low - Tolerance && value <= expected.high + Tolerance, std::string(gather ? "cube gather" : "bilinear cube sample") + " across a face edge, cube " + std::to_string(element) + " " + source.name + ": thread " + std::to_string(tid) + " at texel (" + std::to_string(sample.x) + ", " + std::to_string(sample.y) + ") of face " + std::to_string(sample.face) + " returned " + std::to_string(value) + " in component " + std::to_string(component) + ", expected " + bounds);
        }
    }
}

void RunBesidePlane(AgcDriver::VulkanDevice& device, const GuestBlock& block, const Source& source) {
    const auto userData = Prepare(block, 0u);
    Dispatch(device, SampleBesidePlaneCode, userData, 1u);
    for (std::uint32_t tid = 0; tid < Threads; ++tid) {
        const auto sample = SampleOf(tid);
        const auto expected = ExpectedSample(sample, 0u, source);
        const double cube = std::bit_cast<float>(Buffer[tid * Words + ResultWord]);
        const double plane = std::bit_cast<float>(Buffer[tid * Words + ResultWord + 1u]);
        const double corner = Value(sample.face, Size - 1u, Size - 1u, source);
        const auto where = "thread " + std::to_string(tid) + " returned " + std::to_string(cube) + " and " + std::to_string(plane);
        Require(cube >= expected.low - Tolerance && cube <= expected.high + Tolerance, "a cube sample beside a 2D array of the same heap lost its face edges: " + where);
        Require(std::fabs(plane - corner) <= Tolerance, "a 2D array sample beside a cube of the same heap does not read its own layer: " + where);
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        if (!TargetHasCapability(device->Target(), spv::CapabilitySampledCubeArray)) {
            std::puts("image sample cube seams tests skipped: the device has no imageCubeArray or no VK_EXT_non_seamless_cube_map");
            return VulkanTestSkipped;
        }
        const GuestBlock texels;
        FillTexture(texels);
        const auto check = [&](const Source& source) {
            for (std::uint32_t element = 0; element < source.elements; ++element) {
                Run(*device, texels, false, element, source);
                Run(*device, texels, true, element, source);
            }
        };
        check(Uploaded);
        RunBesidePlane(*device, texels, Uploaded);
        StoreTexture(*device, texels, Type2DArray, StoredAsArray);
        check(StoredAsArray);
        StoreTexture(*device, texels, TypeCube, StoredAsCube);
        check(StoredAsCube);
        std::puts("image sample cube seams tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
