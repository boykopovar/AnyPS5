#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/ThinDraw.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgc/Shader/include/ShaderConstants.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestWriteWatch.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t FetchBufferTableOffset = 0x000;
constexpr std::size_t FetchAttribTableOffset = 0x100;
constexpr std::size_t SlotsOffset = 0x400;
constexpr std::uint32_t SlotRecords = 32;
constexpr std::uint32_t OutputSlots = 32;
constexpr std::uint32_t Unwritten = 0xdeadbeefu;
constexpr std::uint32_t FetchIndexOffset = 5;
constexpr std::uint32_t FetchVertices = 3;
constexpr std::size_t ColorBytes = 65536;
constexpr std::uint32_t RenderTargetTileMode = 0x1b;

alignas(256) constexpr std::array<std::uint32_t, 30> FetchVertexCode{
    0x7e020305u, 0x7e040308u,
    0xd70f6a05u, 0x00020a10u,
    0xd70f6a08u, 0x00021011u,
    0xf4080506u, 0xfa000000u,
    0xf4080606u, 0xfa000010u,
    0x02060b08u,
    0xbf8cc07fu,
    0xe0002000u, 0x80050a03u,
    0xe0002000u, 0x80060b03u,
    0xbf8c3f70u,
    0x4a08170au, 0x34080884u,
    0x7e180301u, 0x7e1a0302u, 0x7e1c0305u, 0x7e1e0308u,
    0xe0781000u, 0x80020c04u,
    0x7e200280u, 0x7e2202f2u,
    0xf80008cfu, 0x11101010u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 8> PixelCode{0x7e000200u, 0x7e020280u, 0xf800180fu, 0x00010100u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u};

struct FetchHeader {
    Shader shader{};
    ShaderUserData userData{};
    std::array<std::uint16_t, ShaderRegs::AGC_DIRECT_RESOURCE_TYPE_COUNT> direct{};
    std::array<ShaderSemantic, 2> semantics{};
};

constexpr std::array<std::uint32_t, 4> Offsets{0, 1, 2, 5};
alignas(256) std::array<std::array<std::uint32_t, 64>, Offsets.size() + 1> VertexCopies{};
std::array<FetchHeader, Offsets.size() + 1> VertexHeaders{};

void RegisterFetchVertex(std::size_t copy) {
    std::copy(FetchVertexCode.begin(), FetchVertexCode.end(), VertexCopies[copy].begin());
    auto& header = VertexHeaders[copy];
    header.direct.fill(ShaderRegs::AGC_ILLEGAL_DIRECT_OFFSET);
    header.direct[static_cast<std::size_t>(ShaderRegs::AgcDirectResourceType::PtrVertexBufferTable)] = 4;
    header.direct[static_cast<std::size_t>(ShaderRegs::AgcDirectResourceType::PtrVertexAttribDescTable)] = 6;
    header.userData.direct_resource_offset = header.direct.data();
    header.userData.direct_resource_count = static_cast<std::uint16_t>(header.direct.size());
    header.semantics[0].semantic = 0;
    header.semantics[0].hardware_mapping = 10;
    header.semantics[0].size_in_elements = 1;
    header.semantics[1].semantic = 1;
    header.semantics[1].hardware_mapping = 11;
    header.semantics[1].size_in_elements = 1;
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(FetchHeader);
    header.shader.shader_size = static_cast<std::uint32_t>(sizeof(FetchVertexCode));
    header.shader.code = VertexCopies[copy].data();
    header.shader.type = 2;
    header.shader.user_data = &header.userData;
    header.shader.input_semantics = header.semantics.data();
    header.shader.num_input_semantics = static_cast<std::uint32_t>(header.semantics.size());
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

struct PixelHeader {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) PixelHeader PixelShaderHeader{};

void RegisterPixel() {
    auto& header = PixelShaderHeader;
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(PixelHeader);
    header.shader.shader_size = static_cast<std::uint32_t>(sizeof(PixelCode));
    header.shader.code = PixelCode.data();
    header.shader.type = 1;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(GuestArena::GuestArenaAllocate_nid_postfix(BlockBytes, 65536));
        if (block != nullptr) GuestArena::GuestArenaCommit_nid_postfix(block, BlockBytes, PAGE_READWRITE, BlockBytes);
#else
        constexpr std::uintptr_t alignment = 65536;
        void* mapped = mmap(nullptr, BlockBytes + alignment, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (mapped != MAP_FAILED) {
            const auto begin = reinterpret_cast<std::uintptr_t>(mapped);
            const auto aligned = (begin + alignment - 1) & ~(alignment - 1);
            if (aligned != begin) munmap(mapped, aligned - begin);
            if (aligned + BlockBytes != begin + BlockBytes + alignment) munmap(reinterpret_cast<void*>(aligned + BlockBytes), begin + alignment - aligned);
            block = reinterpret_cast<std::uint8_t*>(aligned);
            GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, BlockBytes);
        }
#endif
        Require(block != nullptr, "thin draw offsets: cannot allocate a guest block");
        std::memset(block, 0, BlockBytes);
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint64_t At(std::size_t offset) const { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(block + offset)); }
    std::uint8_t* Bytes(std::size_t offset) const { return block + offset; }

private:
    std::uint8_t* block = nullptr;
};

std::array<std::uint32_t, 4> SlotDescriptor(std::uint64_t address) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), SlotRecords, 0x01014facu};
}

std::array<std::uint32_t, 4> OutputDescriptor(std::uint64_t address) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), OutputSlots * 16u, 0x31016facu};
}

void WriteSlots(const GuestBlock& block, std::size_t offset, std::uint32_t shift) {
    for (std::uint32_t record = 0; record < SlotRecords; ++record) {
        const std::uint32_t slot = record + shift;
        std::memcpy(block.Bytes(offset + record * sizeof(slot)), &slot, sizeof(slot));
    }
}

void WriteFetchTables(const GuestBlock& tables, const GuestBlock& slots) {
    const std::array<std::uint32_t, 2> attributes{0u, 1u | (1u << 26u)};
    std::memcpy(tables.Bytes(FetchAttribTableOffset), attributes.data(), sizeof(attributes));
    const auto descriptor = SlotDescriptor(slots.At(SlotsOffset));
    std::memcpy(tables.Bytes(FetchBufferTableOffset), descriptor.data(), sizeof(descriptor));
    const auto instance = SlotDescriptor(slots.At(SlotsOffset));
    std::memcpy(tables.Bytes(FetchBufferTableOffset + 16u), instance.data(), sizeof(instance));
}

void Append(std::vector<std::uint32_t>& commands, std::uint32_t opcode, std::initializer_list<std::uint32_t> payload) {
    commands.push_back(0xc0000000u | (static_cast<std::uint32_t>(payload.size() - 1) << 16u) | (opcode << 8u));
    commands.insert(commands.end(), payload);
}

void AppendDraw(std::vector<std::uint32_t>& commands, std::size_t copy, const GuestBlock& tables, const GuestBlock& output, const GuestBlock& target, std::uint32_t baseVertex) {
    const auto color = target.At(0);
    const auto pixel = reinterpret_cast<std::uintptr_t>(PixelCode.data());
    const float scale = 32.0f;
    const std::vector<std::pair<std::uint32_t, std::uint32_t>> context{
        {0x2d5, 0x2000},
        {0x1b6, 0}, {0x207, 0}, {0x200, 0}, {0x203, 0x800},
        {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
        {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
        {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
        {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
        {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
        {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
        {0x31b, 0}, {0x31d, 0}, {0x3b0, (63u << 14u) | 3u},
        {0x3b8, 0x9000000u | (RenderTargetTileMode << 14u)}, {0x1e0, 0},
        {0xc, 0}, {0xd, 0x40040},
        {0x81, 0x80000000}, {0x82, 0x40040},
        {0x90, 0x80000000}, {0x91, 0x40040},
        {0x94, 0x80000000}, {0x95, 0x40040},
        {0x318, static_cast<std::uint32_t>(color >> 8u)}, {0x390, static_cast<std::uint32_t>(color >> 40u)},
        {0x10f, std::bit_cast<std::uint32_t>(scale)}, {0x110, std::bit_cast<std::uint32_t>(scale)},
        {0x111, std::bit_cast<std::uint32_t>(-2.0f)}, {0x112, std::bit_cast<std::uint32_t>(2.0f)},
        {0x113, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0},
        {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)},
        {0x2fe, 0}, {0x302, 0}, {0x306, 0}, {0x30a, 0},
    };
    const auto stored = OutputDescriptor(output.At(0));
    const auto buffers = tables.At(FetchBufferTableOffset);
    const auto attributes = tables.At(FetchAttribTableOffset);
    const std::array<std::uint32_t, 10> user{stored[0], stored[1], stored[2], stored[3], static_cast<std::uint32_t>(buffers), static_cast<std::uint32_t>(buffers >> 32u), static_cast<std::uint32_t>(attributes), static_cast<std::uint32_t>(attributes >> 32u), baseVertex, 0u};
    Append(commands, 0x79, {0x242, 4});
    Append(commands, 0x79, {0x24a, FetchIndexOffset});
    for (const auto& [offset, value] : context) Append(commands, 0x69, {offset, value});
    const auto vertex = reinterpret_cast<std::uintptr_t>(VertexCopies[copy].data());
    Append(commands, 0x76, {0xc8, static_cast<std::uint32_t>(vertex >> 8u)});
    Append(commands, 0x76, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)});
    Append(commands, 0x76, {0x8b, static_cast<std::uint32_t>(user.size()) << 1u});
    for (std::uint32_t word = 0; word < user.size(); ++word) Append(commands, 0x76, {0x8cu + word, user[word]});
    Append(commands, 0x76, {0x008, static_cast<std::uint32_t>(pixel >> 8u), static_cast<std::uint32_t>(pixel >> 40u)});
    Append(commands, 0x76, {0x00b, 1u << 1u});
    Append(commands, 0x76, {0x00c, std::bit_cast<std::uint32_t>(1.0f)});
    Append(commands, 0x2d, {3, 2});
}

void Submit(std::vector<std::uint32_t>& commands) {
    Packet packet{commands.data(), static_cast<std::uint32_t>(commands.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "thin draw offsets: the draw submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

using FetchOutput = std::array<std::uint32_t, OutputSlots * 4u>;

void ClearFetchOutput(const GuestBlock& output) {
    FetchOutput words;
    words.fill(Unwritten);
    std::memcpy(output.Bytes(0), words.data(), sizeof(words));
}

FetchOutput ReadFetchOutput(const GuestBlock& output) {
    AgcDriver::GuestMemory::FlushGpuWrites(static_cast<std::uintptr_t>(output.At(0)), sizeof(FetchOutput));
    FetchOutput words;
    std::memcpy(words.data(), output.Bytes(0), sizeof(words));
    return words;
}

void Expect(bool condition, const std::string& what) {
    if (!condition) throw std::runtime_error("thin draw offsets: " + what);
}

void RepeatedDrawsKeepTheirOwnOffsets() {
    GuestBlock tables, slots, target, repeated;
    std::array<GuestBlock, Offsets.size()> references;
    WriteSlots(slots, SlotsOffset, 0);
    WriteFetchTables(tables, slots);
    std::array<FetchOutput, Offsets.size()> expected{};
    for (std::size_t index = 0; index < Offsets.size(); ++index) {
        ClearFetchOutput(references[index]);
        std::vector<std::uint32_t> commands;
        AppendDraw(commands, index + 1, tables, references[index], target, Offsets[index]);
        Submit(commands);
        expected[index] = ReadFetchOutput(references[index]);
        Expect(std::any_of(expected[index].begin(), expected[index].end(), [](std::uint32_t word) { return word != Unwritten; }), "the reference draw with vertex offset " + std::to_string(Offsets[index]) + " wrote no fetched output");
    }
    for (std::size_t index = 1; index < Offsets.size(); ++index) {
        Expect(expected[index] != expected[0], "the reference draw with vertex offset " + std::to_string(Offsets[index]) + " wrote the same output as the one with no offset, so the test cannot tell a folded offset from a dropped one");
    }
    for (int round = 0; round < 3; ++round) {
        std::vector<std::uint32_t> commands;
        ClearFetchOutput(repeated);
        AppendDraw(commands, 0, tables, repeated, target, Offsets[0]);
        Submit(commands);
    }
    const auto hitsBefore = AgcDriver::DriverDetail::ThinHits();
    for (std::size_t pass = 0; pass < 2 * Offsets.size(); ++pass) {
        const auto index = (pass + 1u) % Offsets.size();
        std::vector<std::uint32_t> commands;
        ClearFetchOutput(repeated);
        AppendDraw(commands, 0, tables, repeated, target, Offsets[index]);
        Submit(commands);
        const auto output = ReadFetchOutput(repeated);
        for (std::size_t word = 0; word < output.size(); ++word) {
            Expect(output[word] == expected[index][word], "the repeated draw with vertex offset " + std::to_string(Offsets[index]) + ": output word " + std::to_string(word) + " is " + std::to_string(output[word]) + ", the first draw with that offset wrote " + std::to_string(expected[index][word]));
        }
    }
    const auto hits = AgcDriver::DriverDetail::ThinHits() - hitsBefore;
    if (std::getenv("APS5_NO_THIN_DRAW") == nullptr) Expect(hits != 0, "no repeated draw took the thin path, so the test did not check its vertex offsets");
    std::printf("thin hits %llu of %zu repeated draws\n", static_cast<unsigned long long>(hits), 2 * Offsets.size());
    std::printf("repeated draws of one shader: every vertex offset matches its first draw\n");
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_DRAW_PIPELINE", "1");
    _putenv_s("APS5_WRITE_WATCH_IMPORTS", "watch");
#else
    setenv("APS5_DRAW_PIPELINE", "1", 1);
    setenv("APS5_WRITE_WATCH_IMPORTS", "watch", 1);
#endif
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        for (std::size_t copy = 0; copy < VertexCopies.size(); ++copy) RegisterFetchVertex(copy);
        RegisterPixel();
        RepeatedDrawsKeepTheirOwnOffsets();
        AgcDriverShutdown_nid_postfix();
        std::printf("thin draw offset tests passed\n");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { AgcDriverShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
