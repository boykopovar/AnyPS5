#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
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
#include <atomic>
#include <bit>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t FetchBufferTableOffset = 0x000;
constexpr std::size_t FetchAttribTableOffset = 0x100;
constexpr std::size_t SlotsOffset = 0x400;
constexpr std::size_t StoredSlotsOffset = 0x800;
constexpr std::size_t VertexTableOffset = 0x200;
constexpr std::uint32_t SlotRecords = 32;
constexpr std::uint32_t OutputSlots = 32;
constexpr std::uint32_t Unwritten = 0xdeadbeefu;
constexpr std::uint32_t FetchIndexOffset = 5;
constexpr std::uint32_t FetchVertices = 3;
constexpr std::size_t ColorBytes = 65536;
constexpr std::uint32_t RenderTargetTileMode = 0x1b;
constexpr std::uint32_t SlotWord3 = 0x01014facu;
constexpr std::uint32_t SlotWord3Short = (SlotWord3 & ~(0x7fu << 12u)) | (11u << 12u);
constexpr std::uint32_t ReadSlot = 0x00070103u;
constexpr std::size_t PointerCellOffset = 0x300;
constexpr std::uint32_t Format32UInt = 20;
constexpr std::uint32_t Type2D = 9;
constexpr std::uint32_t TextureSide = 64;
constexpr std::uint32_t OneBits = 0x3f800000u;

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

struct PlainHeader {
    Shader shader{};
    ShaderUserData userData{};
};

alignas(8) PlainHeader PixelShaderHeader{};

alignas(256) constexpr std::array<std::uint32_t, 12> ReadVertexCode{
    0x7e000280u,
    0xe0001000u, 0x80020100u,
    0xbf8c3f70u,
    0xe0701000u, 0x80030100u,
    0x7e200280u, 0x7e2202f2u,
    0xf80008cfu, 0x11101010u,
    0xbf810000u, 0xbf810000u,
};

alignas(256) std::array<std::array<std::uint32_t, 64>, 6> ReadVertexCopies{};
std::array<PlainHeader, 6> ReadVertexHeaders{};

void RegisterReadVertex(std::size_t copy) {
    std::copy(ReadVertexCode.begin(), ReadVertexCode.end(), ReadVertexCopies[copy].begin());
    auto& header = ReadVertexHeaders[copy];
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(PlainHeader);
    header.shader.shader_size = static_cast<std::uint32_t>(sizeof(ReadVertexCode));
    header.shader.code = ReadVertexCopies[copy].data();
    header.shader.type = 2;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

alignas(256) constexpr std::array<std::uint32_t, 16> TableReadVertexCode{
    0xf4080404u, 0xfa000000u,
    0xbf8cc07fu,
    0x7e000280u,
    0xe0001000u, 0x80040100u,
    0xbf8c3f70u,
    0xe0701000u, 0x80030100u,
    0x7e200280u, 0x7e2202f2u,
    0xf80008cfu, 0x11101010u,
    0xbf810000u, 0xbf810000u, 0xbf810000u,
};

alignas(256) std::array<std::uint32_t, 64> TableReadVertexCopy{};
PlainHeader TableReadVertexHeader{};

void RegisterTableReadVertex() {
    std::copy(TableReadVertexCode.begin(), TableReadVertexCode.end(), TableReadVertexCopy.begin());
    auto& header = TableReadVertexHeader;
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(PlainHeader);
    header.shader.shader_size = static_cast<std::uint32_t>(sizeof(TableReadVertexCode));
    header.shader.code = TableReadVertexCopy.data();
    header.shader.type = 2;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

alignas(256) constexpr std::array<std::uint32_t, 24> LoadedPointerVertexCode{
    0xf4040504u, 0xfa000000u,
    0xbf8cc07fu,
    0xf408040au, 0xfa000000u,
    0xbf8cc07fu,
    0x7e000280u,
    0xe0001000u, 0x80040100u,
    0xbf8c3f70u,
    0xe0701000u, 0x80030100u,
    0x7e200280u, 0x7e2202f2u,
    0xf80008cfu, 0x11101010u,
    0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 20> BranchImageVertexCode{
    0x7e000280u, 0x7e020280u, 0x7e040280u,
    0xbf06800au,
    0xbf850006u,
    0xf40c0404u, 0xfa000000u,
    0xbf8cc07fu,
    0xf0000108u, 0x00040200u,
    0xbf8c3f70u,
    0xe0701000u, 0x80030200u,
    0x7e200280u, 0x7e2202f2u,
    0xf80008cfu, 0x11101010u,
    0xbf810000u, 0xbf810000u, 0xbf810000u,
};

alignas(256) std::array<std::uint32_t, 64> LoadedPointerVertexCopy{};
alignas(256) std::array<std::uint32_t, 64> BranchImageVertexCopy{};
PlainHeader LoadedPointerVertexHeader{};
PlainHeader BranchImageVertexHeader{};

template <std::size_t Size>
void RegisterVertexCopy(const std::array<std::uint32_t, Size>& code, std::array<std::uint32_t, 64>& copy, PlainHeader& header) {
    std::copy(code.begin(), code.end(), copy.begin());
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(PlainHeader);
    header.shader.shader_size = static_cast<std::uint32_t>(sizeof(code));
    header.shader.code = copy.data();
    header.shader.type = 2;
    header.shader.user_data = &header.userData;
    AgcDriverRegisterShader_nid_postfix(&header.shader);
}

void RegisterPixel() {
    auto& header = PixelShaderHeader;
    header.shader.file_header = 0x34333231u;
    header.shader.version = 0x18u;
    header.shader.header_size = sizeof(PlainHeader);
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

std::array<std::uint32_t, 4> SlotDescriptor(std::uint64_t address, std::uint32_t word3 = SlotWord3, std::uint32_t stride = 4u) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (stride << 16u), SlotRecords * 4u / stride, word3};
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

void AppendDraw(std::vector<std::uint32_t>& commands, std::size_t copy, const GuestBlock& tables, const GuestBlock& output, const GuestBlock& target, std::uint32_t baseVertex, const std::uint32_t* vertexCode = nullptr, const std::vector<std::uint32_t>& vertexUser = {}) {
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
    const auto vertex = reinterpret_cast<std::uintptr_t>(vertexCode != nullptr ? vertexCode : VertexCopies[copy].data());
    Append(commands, 0x76, {0xc8, static_cast<std::uint32_t>(vertex >> 8u)});
    Append(commands, 0x76, {0xc9, static_cast<std::uint32_t>(vertex >> 40u)});
    const auto& words = vertexCode != nullptr ? vertexUser : std::vector<std::uint32_t>(user.begin(), user.end());
    Append(commands, 0x76, {0x8b, static_cast<std::uint32_t>(words.size()) << 1u});
    for (std::uint32_t word = 0; word < words.size(); ++word) Append(commands, 0x76, {0x8cu + word, words[word]});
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
    const auto recordedBefore = AgcDriver::DriverDetail::ThinRecorded();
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
    if (AgcDriver::DriverDetail::ThinDrawEnabled()) Expect(AgcDriver::DriverDetail::ThinRecorded() != recordedBefore, "no repeated draw was recorded on the thin path, so the test did not check its vertex offsets");
    std::printf("thin hits %llu of %zu repeated draws\n", static_cast<unsigned long long>(hits), 2 * Offsets.size());
    std::printf("repeated draws of one shader: every vertex offset matches its first draw\n");
}

std::uint32_t ReadStoredWord(const GuestBlock& block) {
    AgcDriver::GuestMemory::FlushGpuWrites(static_cast<std::uintptr_t>(block.At(0)), sizeof(std::uint32_t));
    std::uint32_t value = 0;
    std::memcpy(&value, block.Bytes(0), sizeof(value));
    return value;
}

void DrawReadVertex(std::size_t copy, const GuestBlock& tables, const GuestBlock& fetched, const GuestBlock& target, const GuestBlock& slots, const GuestBlock& stored, std::uint32_t word3, std::uint32_t stride = 4u) {
    const auto read = SlotDescriptor(slots.At(SlotsOffset), word3, stride);
    const auto write = OutputDescriptor(stored.At(0));
    const std::uint32_t unwritten = Unwritten;
    std::memcpy(stored.Bytes(0), &unwritten, sizeof(unwritten));
    std::vector<std::uint32_t> commands;
    AppendDraw(commands, 0, tables, fetched, target, 0, ReadVertexCopies[copy].data(), {read[0], read[1], read[2], read[3], write[0], write[1], write[2], write[3]});
    Submit(commands);
}

void RepeatedDrawsFollowBufferWord3() {
    GuestBlock tables, slots, target, fetched, stored;
    WriteSlots(slots, SlotsOffset, 0);
    WriteFetchTables(tables, slots);
    std::memcpy(slots.Bytes(SlotsOffset), &ReadSlot, sizeof(ReadSlot));
    const std::array<std::uint32_t, 2> words{SlotWord3, SlotWord3Short};
    std::array<std::uint32_t, 2> expected{};
    for (std::size_t index = 0; index < words.size(); ++index) {
        DrawReadVertex(index + 1u, tables, fetched, target, slots, stored, words[index]);
        expected[index] = ReadStoredWord(stored);
        Expect(expected[index] != Unwritten, "the reference draw with buffer word 3 " + std::to_string(words[index]) + " stored nothing");
    }
    Expect(expected[0] != expected[1], "the two buffer word 3 values stored the same value, so the test cannot tell a stale word 3 from the current one");
    for (int round = 0; round < 3; ++round) DrawReadVertex(0, tables, fetched, target, slots, stored, words[0]);
    const auto hitsBefore = AgcDriver::DriverDetail::ThinHits();
    const auto recordedBefore = AgcDriver::DriverDetail::ThinRecorded();
    for (std::size_t pass = 0; pass < 4; ++pass) {
        const auto index = (pass + 1u) % words.size();
        DrawReadVertex(0, tables, fetched, target, slots, stored, words[index]);
        const auto value = ReadStoredWord(stored);
        Expect(value == expected[index], "the repeated draw with buffer word 3 " + std::to_string(words[index]) + " stored " + std::to_string(value) + ", the first draw with that word 3 stored " + std::to_string(expected[index]));
    }
    const auto hits = AgcDriver::DriverDetail::ThinHits() - hitsBefore;
    if (AgcDriver::DriverDetail::ThinDrawEnabled()) Expect(AgcDriver::DriverDetail::ThinRecorded() != recordedBefore, "no repeated draw was recorded on the thin path, so the test did not check buffer word 3");
    std::printf("thin hits %llu of 4 repeated draws\n", static_cast<unsigned long long>(hits));
    std::printf("repeated draws of one shader reading through a user V#: a change to buffer word 3 alone is followed\n");
}

void RepeatedDrawsFollowBufferStride() {
    GuestBlock tables, slots, target, fetched, stored;
    WriteSlots(slots, SlotsOffset, 0);
    WriteFetchTables(tables, slots);
    std::memcpy(slots.Bytes(SlotsOffset), &ReadSlot, sizeof(ReadSlot));
    const std::array<std::uint32_t, 2> strides{4u, 8u};
    std::array<std::uint32_t, 2> expected{};
    for (std::size_t index = 0; index < strides.size(); ++index) {
        DrawReadVertex(index + 3u, tables, fetched, target, slots, stored, SlotWord3, strides[index]);
        expected[index] = ReadStoredWord(stored);
        Expect(expected[index] != Unwritten, "the reference draw with buffer stride " + std::to_string(strides[index]) + " stored nothing");
    }
    for (int round = 0; round < 3; ++round) DrawReadVertex(5, tables, fetched, target, slots, stored, SlotWord3, strides[0]);
    const auto hitsBefore = AgcDriver::DriverDetail::ThinHits();
    const auto recordedBefore = AgcDriver::DriverDetail::ThinRecorded();
    DrawReadVertex(5, tables, fetched, target, slots, stored, SlotWord3, strides[1]);
    Expect(AgcDriver::DriverDetail::ThinHits() == hitsBefore, "a draw whose buffer stride differs from the only registered template, with the same address, extent and word 3, took the thin path with the pipeline specialized for the old stride");
    Expect(ReadStoredWord(stored) == expected[1], "the draw with buffer stride 8 stored " + std::to_string(ReadStoredWord(stored)) + ", the first draw with that stride stored " + std::to_string(expected[1]));
    for (std::size_t pass = 0; pass < 4; ++pass) {
        const auto index = pass % strides.size();
        DrawReadVertex(5, tables, fetched, target, slots, stored, SlotWord3, strides[index]);
        const auto value = ReadStoredWord(stored);
        Expect(value == expected[index], "the repeated draw with buffer stride " + std::to_string(strides[index]) + " stored " + std::to_string(value) + ", the first draw with that stride stored " + std::to_string(expected[index]));
    }
    const auto hits = AgcDriver::DriverDetail::ThinHits() - hitsBefore;
    if (AgcDriver::DriverDetail::ThinDrawEnabled()) Expect(AgcDriver::DriverDetail::ThinRecorded() != recordedBefore, "no repeated draw was recorded on the thin path, so the test did not check buffer strides");
    std::printf("thin hits %llu of 5 repeated draws\n", static_cast<unsigned long long>(hits));
    std::printf("repeated draws of one shader reading through a user V#: a change to the buffer stride alone leaves the thin template\n");
}

std::atomic<bool> committerHeld{false};
std::atomic<bool> finishHookRan{false};
std::atomic<bool> committerHoldTimedOut{false};

void ReleaseCommitterAtThinFinish() {
    using AgcDriver::DriverDetail::DrawPipeline;
    if (!committerHeld.exchange(false)) return;
    finishHookRan = true;
    DrawPipeline::Queue0().Drain(DrawPipeline::DrainReason::Capture, 0x100, "thin finish test");
}

void QueuedCpuStoreOverThinReadTakesNormalPath() {
    using AgcDriver::DriverDetail::DrawPipeline;
    if (!AgcDriver::DriverDetail::ThinDrawEnabled()) return;
    GuestBlock tables, slots, target, fetched, stored;
    WriteSlots(slots, SlotsOffset, 0);
    WriteSlots(slots, StoredSlotsOffset, 16);
    const auto table = tables.At(VertexTableOffset);
    const auto readDescriptor = SlotDescriptor(slots.At(SlotsOffset));
    std::memcpy(tables.Bytes(VertexTableOffset), readDescriptor.data(), sizeof(readDescriptor));
    const auto write = OutputDescriptor(stored.At(0));
    const std::vector<std::uint32_t> user{static_cast<std::uint32_t>(table), static_cast<std::uint32_t>(table >> 32u), 0u, 0u, write[0], write[1], write[2], write[3]};
    const auto originalWord = readDescriptor[0];
    const auto storedWord = static_cast<std::uint32_t>(slots.At(StoredSlotsOffset));
    const auto appendDraw = [&](std::vector<std::uint32_t>& commands) {
        AppendDraw(commands, 0, tables, fetched, target, 0, TableReadVertexCopy.data(), user);
    };
    const auto draw = [&] {
        const std::uint32_t unwritten = Unwritten;
        std::memcpy(stored.Bytes(0), &unwritten, sizeof(unwritten));
        std::vector<std::uint32_t> commands;
        appendDraw(commands);
        Submit(commands);
        return ReadStoredWord(stored);
    };
    std::memcpy(tables.Bytes(VertexTableOffset), &storedWord, sizeof(storedWord));
    const auto storedValue = draw();
    std::memcpy(tables.Bytes(VertexTableOffset), &originalWord, sizeof(originalWord));
    const auto originalValue = draw();
    Expect(storedValue == 16u && originalValue == 0u, "the draws reading a V# from a table read " + std::to_string(originalValue) + " and " + std::to_string(storedValue) + " instead of 0 and 16");
    for (int round = 0; round < 3; ++round) Expect(draw() == originalValue, "a repeated draw over the original table read a different value");
    const auto warmHits = AgcDriver::DriverDetail::ThinHits();
    Expect(draw() == originalValue, "a repeated draw over the original table read a different value");
    Expect(AgcDriver::DriverDetail::ThinHits() != warmHits, "the repeated draw before the store did not take the thin path, so the test cannot check the store");
    const std::uint32_t unwritten = Unwritten;
    std::memcpy(stored.Bytes(0), &unwritten, sizeof(unwritten));
    committerHeld = true;
    finishHookRan = false;
    committerHoldTimedOut = false;
    AgcDriver::DriverDetail::SetThinFinishHook(&ReleaseCommitterAtThinFinish);
    DrawPipeline::Queue0().Enqueue(DrawPipeline::CommitKind::Other, [] {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(10);
        while (committerHeld.load() && std::chrono::steady_clock::now() < until) std::this_thread::yield();
        if (committerHeld.exchange(false)) committerHoldTimedOut = true;
    }, {});
    std::vector<std::uint32_t> commands;
    Append(commands, 0x37, {0x00100200u, static_cast<std::uint32_t>(table), static_cast<std::uint32_t>(table >> 32u), storedWord});
    appendDraw(commands);
    const auto hitsBefore = AgcDriver::DriverDetail::ThinHits();
    Submit(commands);
    AgcDriver::DriverDetail::SetThinFinishHook(nullptr);
    committerHeld = false;
    const auto raced = ReadStoredWord(stored);
    const auto hits = AgcDriver::DriverDetail::ThinHits() - hitsBefore;
    Expect(!committerHoldTimedOut, "the committer was held for 10 s: something waited for the queue before the thin draw finished");
    Expect(finishHookRan, "the draw after the queued store never reached the thin finish, so the test did not check it");
    Expect(raced == storedValue, "a draw after a queued WRITE_DATA over the V# it loads, stored by the committer after the thin read, read " + std::to_string(raced) + " through the old V# instead of " + std::to_string(storedValue));
    Expect(hits == 0, "a draw after a queued WRITE_DATA over the V# it loads, stored by the committer after the thin read, was recorded on the thin path");
    std::printf("a queued store over a loaded V# that lands after the thin read sends the draw to the normal path\n");
}

void RepeatedDrawsThroughALoadedPointerRecord() {
    GuestBlock tables, slots, target, fetched, stored;
    WriteSlots(slots, SlotsOffset, 0);
    std::memcpy(slots.Bytes(SlotsOffset), &ReadSlot, sizeof(ReadSlot));
    const auto readDescriptor = SlotDescriptor(slots.At(SlotsOffset));
    std::memcpy(tables.Bytes(VertexTableOffset), readDescriptor.data(), sizeof(readDescriptor));
    const auto descriptorAddress = tables.At(VertexTableOffset);
    std::memcpy(tables.Bytes(PointerCellOffset), &descriptorAddress, sizeof(descriptorAddress));
    const auto cell = tables.At(PointerCellOffset);
    const auto write = OutputDescriptor(stored.At(0));
    const std::vector<std::uint32_t> user{static_cast<std::uint32_t>(cell), static_cast<std::uint32_t>(cell >> 32u), 0u, 0u, write[0], write[1], write[2], write[3]};
    const auto draw = [&] {
        const std::uint32_t unwritten = Unwritten;
        std::memcpy(stored.Bytes(0), &unwritten, sizeof(unwritten));
        std::vector<std::uint32_t> commands;
        AppendDraw(commands, 0, tables, fetched, target, 0, LoadedPointerVertexCopy.data(), user);
        Submit(commands);
        return ReadStoredWord(stored);
    };
    const auto expected = draw();
    Expect(expected == ReadSlot, "the draw reading a V# through a loaded pointer stored " + std::to_string(expected) + " instead of " + std::to_string(ReadSlot));
    for (int round = 0; round < 3; ++round) draw();
    const auto recordedBefore = AgcDriver::DriverDetail::ThinRecorded();
    for (int round = 0; round < 6; ++round) {
        const auto value = draw();
        Expect(value == expected, "a repeated draw reading a V# through a loaded pointer stored " + std::to_string(value) + " instead of " + std::to_string(expected));
    }
    const auto recorded = AgcDriver::DriverDetail::ThinRecorded() - recordedBefore;
    if (AgcDriver::DriverDetail::ThinDrawEnabled()) Expect(recorded != 0, "no repeated draw reading a V# through a loaded pointer was recorded on the thin path");
    std::printf("thin records %llu of 6 repeated draws through a loaded pointer\n", static_cast<unsigned long long>(recorded));
}

std::array<std::uint32_t, 8> OneTextureDescriptor(std::uint64_t address) {
    return {
        static_cast<std::uint32_t>(address >> 8u),
        static_cast<std::uint32_t>((address >> 40u) & 0xffu) | (Format32UInt << 20u) | (((TextureSide - 1u) & 3u) << 30u),
        ((TextureSide - 1u) >> 2u) | ((TextureSide - 1u) << 14u),
        0xfacu | (RenderTargetTileMode << 20u) | (Type2D << 28u),
        0u,
        0u,
        0u,
        0u,
    };
}

void SkippedImageDoesNotShareTheTakenTemplate() {
    GuestBlock tables, texels, target, fetched, stored;
    for (std::size_t offset = 0; offset < BlockBytes; offset += sizeof(OneBits)) std::memcpy(texels.Bytes(offset), &OneBits, sizeof(OneBits));
    const auto texture = OneTextureDescriptor(texels.At(0));
    std::memcpy(tables.Bytes(VertexTableOffset), texture.data(), sizeof(texture));
    const auto table = tables.At(VertexTableOffset);
    const auto write = OutputDescriptor(stored.At(0));
    const auto draw = [&](std::uint32_t flag) {
        const std::uint32_t unwritten = Unwritten;
        std::memcpy(stored.Bytes(0), &unwritten, sizeof(unwritten));
        std::vector<std::uint32_t> commands;
        AppendDraw(commands, 0, tables, fetched, target, 0, BranchImageVertexCopy.data(), {static_cast<std::uint32_t>(table), static_cast<std::uint32_t>(table >> 32u), flag, 0u, write[0], write[1], write[2], write[3]});
        Submit(commands);
        return ReadStoredWord(stored);
    };
    const auto recordedBefore = AgcDriver::DriverDetail::ThinRecorded();
    for (int round = 0; round < 4; ++round) {
        const auto value = draw(0u);
        Expect(value == 0u, "a draw that skips the image stored " + std::to_string(value) + " instead of 0");
    }
    for (std::uint32_t pass = 0; pass < 8; ++pass) {
        const std::uint32_t flag = pass < 4u ? 1u : (pass & 1u);
        const auto value = draw(flag);
        const std::uint32_t expected = flag != 0u ? OneBits : 0u;
        Expect(value == expected, "after draws that skip the image, a draw with flag " + std::to_string(flag) + " stored " + std::to_string(value) + " instead of " + std::to_string(expected));
    }
    const auto recorded = AgcDriver::DriverDetail::ThinRecorded() - recordedBefore;
    if (AgcDriver::DriverDetail::ThinDrawEnabled()) Expect(recorded != 0, "no draw of the shader with an image behind a branch was recorded on the thin path, so the test did not check the branch");
    std::printf("thin records %llu of 12 draws with an image behind a branch\n", static_cast<unsigned long long>(recorded));
    std::printf("a draw that takes the branch to an image never reuses the template of a draw that skipped it\n");
}

alignas(256) constexpr std::array<std::uint32_t, 20> HeapImageVertexCode{
    0x7e000280u, 0x7e020280u, 0x7e040280u,
    0x7e280508u,
    0x8f148514u,
    0xf42c0604u, 0x28000000u,
    0xbf8cc07fu,
    0xf0000108u, 0x00060200u,
    0xbf8c3f70u,
    0xe0701000u, 0x80030200u,
    0x7e200280u, 0x7e2202f2u,
    0xf80008cfu, 0x11101010u,
    0xbf810000u, 0xbf810000u, 0xbf810000u,
};
alignas(256) std::array<std::uint32_t, 64> HeapImageVertexCopy{};
PlainHeader HeapImageVertexHeader{};

void TwoTablesKeepTheirOwnImages() {
    GuestBlock tables, first, second, target, fetched, stored;
    constexpr std::uint32_t TwoBits = 0x40000000u;
    for (std::size_t offset = 0; offset < BlockBytes; offset += 4) {
        std::memcpy(first.Bytes(offset), &OneBits, 4);
        std::memcpy(second.Bytes(offset), &TwoBits, 4);
    }
    const auto one = OneTextureDescriptor(first.At(0));
    const auto two = OneTextureDescriptor(second.At(0));
    constexpr std::size_t heaps[2]{0x1000, 0x2000};
    for (std::size_t record = 0; record < 2; ++record) {
        std::memcpy(tables.Bytes(heaps[0] + record * 32u), one.data(), sizeof(one));
        std::memcpy(tables.Bytes(heaps[1] + record * 32u), two.data(), sizeof(two));
    }
    const auto write = OutputDescriptor(stored.At(0));
    const auto draw = [&](std::uint32_t which) {
        const std::uint32_t unwritten = Unwritten;
        std::memcpy(stored.Bytes(0), &unwritten, sizeof(unwritten));
        const auto heap = tables.At(heaps[which]);
        std::vector<std::uint32_t> commands;
        AppendDraw(commands, 0, tables, fetched, target, 0, HeapImageVertexCopy.data(), {static_cast<std::uint32_t>(heap), static_cast<std::uint32_t>((heap >> 32u) & 0xffffu), 64u, 0x31016facu, write[0], write[1], write[2], write[3]});
        Submit(commands);
        return ReadStoredWord(stored);
    };
    int wrong = 0;
    for (std::uint32_t pass = 0; pass < 12; ++pass) {
        const std::uint32_t which = pass < 4u ? 0u : (pass < 6u ? 1u : (pass & 1u));
        const auto hits = AgcDriver::DriverDetail::ThinHits();
        const auto recorded = AgcDriver::DriverDetail::ThinRecorded();
        const auto value = draw(which);
        const auto expected = which != 0u ? TwoBits : OneBits;
        if (value != expected) ++wrong;
        std::printf("pass %2u table %u: %08x expected %08x %s, thin hits +%llu recorded +%llu\n", pass, which, value, expected, value == expected ? "ok" : "WRONG", static_cast<unsigned long long>(AgcDriver::DriverDetail::ThinHits() - hits), static_cast<unsigned long long>(AgcDriver::DriverDetail::ThinRecorded() - recorded));
    }
    Expect(wrong == 0, std::to_string(wrong) + " of 12 draws loaded the image of the other table");
}

void FullTableKeepsLiveTemplates() {
    using AgcDriver::DriverDetail::RegisterThinEntry;
    using AgcDriver::DriverDetail::ThinDrawEntry;
    using AgcDriver::DriverDetail::ThinEntryFor;
    constexpr std::uint64_t live = 0x7f00000000000001ull;
    const auto kept = std::make_shared<ThinDrawEntry>();
    RegisterThinEntry(live, kept);
    for (std::uint64_t index = 0; index < 20000; ++index) {
        auto refused = std::make_shared<ThinDrawEntry>();
        refused->refused = true;
        refused->dead.store(true, std::memory_order_relaxed);
        RegisterThinEntry(0x7e00000000000000ull + index, std::move(refused));
    }
    Expect(ThinEntryFor(live) == kept, "refused keys filling the template table evicted a live template");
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
        RegisterTableReadVertex();
        RegisterVertexCopy(LoadedPointerVertexCode, LoadedPointerVertexCopy, LoadedPointerVertexHeader);
        RegisterVertexCopy(BranchImageVertexCode, BranchImageVertexCopy, BranchImageVertexHeader);
        RegisterVertexCopy(HeapImageVertexCode, HeapImageVertexCopy, HeapImageVertexHeader);
        for (std::size_t copy = 0; copy < ReadVertexCopies.size(); ++copy) RegisterReadVertex(copy);
        RepeatedDrawsKeepTheirOwnOffsets();
        RepeatedDrawsFollowBufferWord3();
        RepeatedDrawsFollowBufferStride();
        QueuedCpuStoreOverThinReadTakesNormalPath();
        RepeatedDrawsThroughALoadedPointerRecord();
        SkippedImageDoesNotShareTheTakenTemplate();
        TwoTablesKeepTheirOwnImages();
        FullTableKeepsLiveTemplates();
        AgcDriverShutdown_nid_postfix();
        std::printf("thin draw offset tests passed\n");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        try { AgcDriverShutdown_nid_postfix(); } catch (...) {}
        return 1;
    }
}
