#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::uint32_t WaveSize = 64;
constexpr std::uint32_t MaxThreads = 128;
constexpr std::uint32_t Width = 64;
constexpr std::uint32_t Height = 64;

constexpr std::uint32_t Fields = 6;
alignas(256) std::array<std::uint32_t, MaxThreads * Fields> Results{};
alignas(256) std::array<std::byte, Width * Height * 4> Pixels{};
alignas(16) std::array<std::uint32_t, 8> Descriptor{};

constexpr std::uint32_t Sop1(std::uint32_t op, std::uint32_t dst, std::uint32_t src) {
    return 0xbe800000u | (dst << 16u) | (op << 8u) | src;
}

constexpr std::uint32_t Sop2(std::uint32_t op, std::uint32_t dst, std::uint32_t src0, std::uint32_t src1) {
    return 0x80000000u | (op << 23u) | (dst << 16u) | (src1 << 8u) | src0;
}

constexpr std::uint32_t Vop1(std::uint32_t op, std::uint32_t dst, std::uint32_t src) {
    return 0x7e000000u | (dst << 17u) | (op << 9u) | src;
}

constexpr std::uint32_t Vop2(std::uint32_t op, std::uint32_t dst, std::uint32_t src0, std::uint32_t vsrc1) {
    return (op << 25u) | (dst << 17u) | (vsrc1 << 9u) | src0;
}

alignas(256) constexpr auto MeshSpannedCode = std::to_array<std::uint32_t>({
    0xf40c0204u, 0xfa000000u,
    Sop2(0x20u, 12u, 3u, 0x80u + 24u),
    Sop2(0x0eu, 12u, 12u, 0x80u + 15u),
    Sop2(0x1eu, 13u, 12u, 0x80u + 16u),
    Vop2(0x1bu, 1u, 0x80u + 63u, 2u),
    Vop2(0x1au, 3u, 0x80u + 1u, 1u),
    Vop2(0x25u, 3u, 0x100u + 1u, 3u),
    Vop2(0x25u, 3u, 0x80u + 7u, 3u),
    Vop2(0x25u, 3u, 13u, 3u),
    Vop2(0x1bu, 4u, 0x80u + 1u, 1u),
    0x7d8a0880u,
    Sop1(0x10u, 14u, 106u),
    Sop2(0x12u, 14u, 14u, 0x80u + 32u),
    Vop1(0x01u, 5u, 106u),
    Vop1(0x01u, 6u, 107u),
    Vop2(0x1du, 5u, 0xffu, 5u), 0xaaaaaaaau,
    Vop2(0x1du, 6u, 0xffu, 6u), 0xaaaaaaaau,
    Vop1(0x01u, 7u, 14u),
    0xd760000fu, ((0x80u + 5u) << 9u) | (0x100u + 3u),
    0xd7600010u, ((0x80u + 47u) << 9u) | (0x100u + 3u),
    Sop2(0x00u, 17u, 13u, 0x80u + 22u),
    Sop2(0x12u, 15u, 15u, 17u),
    Sop2(0x00u, 18u, 13u, 0xffu), 148u,
    Sop2(0x12u, 16u, 16u, 18u),
    0x7d860280u + 35u,
    Sop1(0x24u, 20u, 106u),
    Vop1(0x02u, 22u, 0x100u + 3u),
    Sop1(0x04u, 126u, 20u),
    Sop2(0x00u, 23u, 13u, 0xffu), 112u,
    Sop2(0x12u, 22u, 22u, 23u),
    Vop1(0x01u, 8u, 15u),
    Vop1(0x01u, 9u, 16u),
    Vop1(0x01u, 10u, 22u),
    0xbf8cc07fu,
    0xe0702000u, 0x80020502u,
    0xe0702004u, 0x80020602u,
    0xe0702008u, 0x80020702u,
    0xe070200cu, 0x80020802u,
    0xe0702010u, 0x80020902u,
    0xe0702014u, 0x80020a02u,
    0xbf900009u,
    0xf8000941u, 0x00000000u,
    0xf80008cfu, 0x00000000u,
    0xbf810000u,
});

alignas(256) constexpr std::array<std::uint32_t, 4> PixelCode{0x7e0e02f2u, 0xf800180fu, 0x07070707u, 0xbf810000u};

struct Header {
    Shader shader{};
    ShaderUserData users{};
};

Header MeshHeader{};
Header PixelHeader{};

void Register(Header& header, const std::uint32_t* code, std::size_t size, std::uint8_t type) {
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(header);
    header.shader.shader_size = static_cast<std::uint32_t>(size);
    header.shader.code = code;
    header.shader.type = type;
    header.shader.user_data = &header.users;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

void Write(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::uint32_t offset, std::uint32_t value) {
    commands.insert(commands.end(), {0xc0010000u | (opcode << 8u), offset, value});
}

void Draw(std::uint32_t threads) {
    Results.fill(0xdeadbeefu);
    const std::uint32_t groupPrimitives = threads / 4u;
    const std::uint32_t groupVertices = groupPrimitives * 3u;
    const auto color = reinterpret_cast<std::uintptr_t>(Pixels.data());
    const auto geometry = reinterpret_cast<std::uintptr_t>(MeshSpannedCode.data());
    const auto pixel = reinterpret_cast<std::uintptr_t>(PixelCode.data());
    const auto table = reinterpret_cast<std::uintptr_t>(Descriptor.data());
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x20}, {0x1ff, threads}, {0x2ce, 3}, {0x29b, 2}, {0x2ab, 4}, {0x260, 0},
        {0x1b6, 1}, {0x1b3, 2}, {0x1b4, 2}, {0x191, 0},
        {0x207, 0}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, ((Height - 1u) << 14u) | (Width - 1u)},
        {0x3b8, 0x9000000}, {0x1e0, 0}, {0xc, 0}, {0xd, (Height << 16u) | Width},
        {0x81, 0x80000000}, {0x82, (Height << 16u) | Width},
        {0x90, 0x80000000}, {0x91, (Height << 16u) | Width},
        {0x94, 0x80000000}, {0x95, (Height << 16u) | Width},
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)},
        {0x10f, std::bit_cast<std::uint32_t>(32.0f)}, {0x110, std::bit_cast<std::uint32_t>(32.0f)},
        {0x111, std::bit_cast<std::uint32_t>(32.0f)}, {0x112, std::bit_cast<std::uint32_t>(32.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)}
    };
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> shaders{
        {0xc8, static_cast<std::uint32_t>(geometry >> 8u)}, {0xc9, static_cast<std::uint32_t>(geometry >> 40u)},
        {0x8a, 0x600c0000u}, {0x8b, (32u << 19u) | (3u << 16u) | (2u << 1u)},
        {0x8c, static_cast<std::uint32_t>(table)}, {0x8d, static_cast<std::uint32_t>(table >> 32u)},
        {0x8, static_cast<std::uint32_t>(pixel >> 8u)}, {0x9, static_cast<std::uint32_t>(pixel >> 40u)}, {0xb, 0}
    };
    std::vector<std::uint32_t> commands;
    Write(commands, 0x79, 0x242, 4u);
    Write(commands, 0x79, 0x25b, (groupVertices << 9u) | groupPrimitives);
    for (const auto& [offset, value] : context) Write(commands, 0x69, offset, value);
    for (const auto& [offset, value] : shaders) Write(commands, 0x76, offset, value);
    commands.insert(commands.end(), {0xc0012d00u, groupVertices, 2u});
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "mesh spanned wave submission failed");
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Results.data()), sizeof(Results));
}

void Measure(const ShaderRecompiler::SpirvTarget& target, std::uint32_t threads) {
    const std::uint32_t groupPrimitives = threads / 4u;
    const std::uint32_t groupVertices = groupPrimitives * 3u;
    const auto table = reinterpret_cast<std::uintptr_t>(Descriptor.data());
    std::vector<std::uint32_t> userData(12, 0u);
    userData[8] = static_cast<std::uint32_t>(table);
    userData[9] = static_cast<std::uint32_t>(table >> 32u);
    const std::span<const std::uint32_t> code(MeshSpannedCode);
    const std::array<ShaderRecompiler::MemoryRegion, 2> memory{{
        {reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)},
        {table, std::as_bytes(std::span(Descriptor))}
    }};
    const auto runCompile = [&](bool spanned) {
        auto copy = target;
        copy.meshSpannedWaves = spanned;
        ShaderRecompiler::RecompileRequest request{
            {ShaderRecompiler::ShaderStage::Mesh, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
            {WaveSize, 0, userData, std::nullopt, std::nullopt, ShaderRecompiler::ShaderVertexStageInfo{}, memory},
            copy,
            {0, 0, 0, ShaderRecompiler::MeshDrawPushOffsetBytes},
            ShaderRecompiler::GraphicsCompileContext{0, {}, ShaderRecompiler::MeshConfiguration{4u, groupPrimitives, groupVertices, groupVertices, groupPrimitives, threads, 0u, 0u, 4u}, std::nullopt, {0u, 0u, 0u, 1u}}
        };
        request.useCache = false;
        const auto start = std::chrono::steady_clock::now();
        const auto result = ShaderRecompiler::Recompile(request);
        const auto ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        return std::pair{result, ms};
    };
    const auto [spannedResult, spannedMs] = runCompile(target.meshSpannedWaves);
    const auto [twoLaneResult, twoLaneMs] = runCompile(false);
    std::printf("threads=%u spanned=%d spirv_words=%zu (%.2f ms) two_lane_words=%zu (%.2f ms)\n",
                threads, spannedResult.fullSubgroups ? 1 : 0, spannedResult.spirv.size(), spannedMs, twoLaneResult.spirv.size(), twoLaneMs);
}

}

int main() {
    try {
        const auto address = reinterpret_cast<std::uintptr_t>(Results.data());
        Descriptor = {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | ((Fields * 4u) << 16u), MaxThreads, 0x11016facu, 0u, 0u, 0u, 0u};
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (!TargetHasCapability(device->Target(), spv::CapabilityMeshShadingEXT)) {
                std::puts("skipped, the device has no VK_EXT_mesh_shader");
                return VulkanTestSkipped;
            }
            if (device->DeviceName().starts_with("llvmpipe")) {
                std::puts("skipped, the device has no mesh shader compiler that handles these programs (llvmpipe)");
                return VulkanTestSkipped;
            }
            Measure(device->Target(), 64u);
            Measure(device->Target(), 128u);
        }
        Register(MeshHeader, MeshSpannedCode.data(), sizeof(MeshSpannedCode), 2);
        Register(PixelHeader, PixelCode.data(), sizeof(PixelCode), 1);
        static constexpr std::array<const char*, Fields> fieldNames{"vcc_lo", "vcc_hi", "bcnt1", "readlane5", "readlane47", "readfirstlane35"};
        for (const std::uint32_t threads : {64u, 128u}) {
            Draw(threads);
            for (std::uint32_t thread = 0; thread < threads; ++thread) {
                for (std::uint32_t field = 0; field < Fields; ++field) {
                    const auto value = Results[thread * Fields + field];
                    Require(value == 0u,
                            "threads=" + std::to_string(threads) + " thread " + std::to_string(thread) + " " + fieldNames[field] + " xor=" + std::to_string(value));
                }
            }
        }
        AgcDriverShutdown_nid_postfix();
        std::cout << "mesh spanned wave execution tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
