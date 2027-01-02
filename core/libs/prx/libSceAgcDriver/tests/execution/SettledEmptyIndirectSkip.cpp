#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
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
#include <array>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using Path = AgcDriver::Graphics::IndirectDrawPath;

constexpr std::uint32_t Width = 192;
constexpr std::uint32_t Height = 128;
constexpr std::uint32_t DistanceVector = 0x00400000u;
constexpr std::uint32_t SetContextReg = 0x69u;
constexpr std::uint32_t SetShReg = 0x76u;
constexpr std::uint32_t SetUconfigReg = 0x79u;
constexpr std::byte Kept{0x40};

constexpr std::size_t Block = 65536;
constexpr std::size_t PoolBytes = Block;
constexpr std::size_t ColorBytes = Width * Height * 4;
constexpr std::size_t VertexOffset = 0x2000;
constexpr std::size_t RecordOffset = 0x3000;

std::byte* ColorMemory = nullptr;
std::byte* Pool = nullptr;

alignas(256) constexpr std::array<std::uint32_t, 10> VertexCode{
    0xe0382000, 0x80020005, 0xe0382010, 0x80020405, 0xbf8c3f70,
    0xf80000cf, 0x03020100, 0xf80008df, 0x07060504, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> PixelCode{
    0x7e0002f2, 0x7e0202f2, 0x7e0402f2, 0x7e0602f2, 0xf800080f, 0x03020100, 0xbf810000,
};

alignas(256) constexpr std::array<std::uint32_t, 7> AddressWriterCode{0x7e000202u, 0x7e020203u, 0x7e040204u, 0x7e060280u, 0xdc7c8000u, 0x00000003u, 0xbf810000u};

alignas(256) constexpr std::array<std::uint32_t, 7> BufferWriterCode{0x7e000204u, 0x7e020205u, 0x7e040206u, 0x7e060207u, 0xe07c0000u, 0x80000000u, 0xbf810000u};

struct Vertex {
    std::array<float, 4> position;
    std::array<float, 4> distances;
};

std::array<Vertex, 3> Vertices{};

constexpr std::array<float, 3> PositionX{-3.0f, 1.0f, 1.0f};
constexpr std::array<float, 3> PositionY{-1.0f, -1.0f, 3.0f};

struct RegisteredShader {
    Shader shader;
    ShaderUserData userData;
};
RegisteredShader VertexShader{};
RegisteredShader PixelShader{};

const std::vector<std::pair<std::uint32_t, std::uint32_t>> ContextBaseline{
    {0x2d5, 0x2000},
    {0x1b6, 0}, {0x200, 0}, {0x203, 0x800},
    {0x2dc, 0xaa00}, {0x2f8, 0}, {0x292, 2}, {0x293, 0},
    {0x80, 0}, {0x8d, 0}, {0x83, 0xffff}, {0x8c, 0xa},
    {0x2f9, 0x2d}, {0x313, 0x6000}, {0x30e, 0xffffffff}, {0x30f, 0xffffffff},
    {0x206, 0x43f}, {0x204, 0x80000}, {0x205, 0x240},
    {0x8e, 0xf}, {0x8f, 0xf}, {0x202, 0xcc0010},
    {0x1c4, 0}, {0x1c5, 9}, {0x1c3, 4}, {0x31c, 0x28028},
    {0x31b, 0}, {0x31d, 0}, {0x3b8, 0x9000000}, {0x1e0, 0},
    {0xc, 0},
    {0x81, 0x80000000}, {0x90, 0x80000000}, {0x94, 0x80000000},
    {0xb4, 0}, {0xb5, std::bit_cast<std::uint32_t>(1.0f)}, {0x114, 0}, {0x113, std::bit_cast<std::uint32_t>(1.0f)},
};

enum class Producer { None, Address, Buffer, Store };

std::byte* AllocateWatched(std::size_t bytes) {
#ifdef _WIN32
    void* block = GuestArena::GuestArenaAllocate_nid_postfix(bytes, Block);
    GuestArena::GuestArenaCommit_nid_postfix(block, bytes, PAGE_READWRITE, bytes);
#else
    void* raw = mmap(nullptr, bytes + Block, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (raw == MAP_FAILED) throw std::runtime_error("settled empty indirect skip: cannot map the watched block");
    const auto begin = reinterpret_cast<std::uintptr_t>(raw);
    const auto aligned = (begin + Block - 1) & ~static_cast<std::uintptr_t>(Block - 1);
    if (aligned != begin) munmap(raw, aligned - begin);
    if (aligned + bytes != begin + bytes + Block) munmap(reinterpret_cast<void*>(aligned + bytes), begin + Block - aligned);
    void* block = reinterpret_cast<void*>(aligned);
    GuestWriteWatch::GuestWriteWatchRegister_nid_postfix(block, bytes);
#endif
    return static_cast<std::byte*>(block);
}

void Register(RegisteredShader& registered, const void* code, std::uint32_t bytes, std::uint8_t type) {
    registered.shader.file_header = 0x34333231u;
    registered.shader.version = 0x18u;
    registered.shader.user_data = &registered.userData;
    registered.shader.code = code;
    registered.shader.header_size = sizeof(RegisteredShader);
    registered.shader.shader_size = bytes;
    registered.shader.type = type;
    AgcDriverRegisterShader_nid_postfix(&registered.shader);
}

std::uint32_t Low(std::uintptr_t address) {
    return static_cast<std::uint32_t>(address);
}

std::uint32_t High(std::uintptr_t address) {
    return static_cast<std::uint32_t>(static_cast<std::uint64_t>(address) >> 32u);
}

std::uintptr_t PoolAt(std::size_t offset) {
    return reinterpret_cast<std::uintptr_t>(Pool + offset);
}

void SetRegister(std::vector<std::uint32_t>& words, std::uint32_t opcode, std::uint32_t offset, std::uint32_t value) {
    words.push_back(0xc0010000u | (opcode << 8u));
    words.push_back(offset);
    words.push_back(value);
}

void Dispatch(std::vector<std::uint32_t>& words, const void* program, std::span<const std::uint32_t> userData) {
    const auto code = reinterpret_cast<std::uintptr_t>(program);
    SetRegister(words, SetShReg, 0x20c, static_cast<std::uint32_t>(code >> 8u));
    SetRegister(words, SetShReg, 0x20d, static_cast<std::uint32_t>(static_cast<std::uint64_t>(code) >> 40u) & 0xffu);
    for (const std::uint32_t threads : {0x207u, 0x208u, 0x209u}) SetRegister(words, SetShReg, threads, 1u);
    SetRegister(words, SetShReg, 0x212, 0u);
    SetRegister(words, SetShReg, 0x213, static_cast<std::uint32_t>(userData.size()) << 1u);
    for (std::uint32_t i = 0; i < userData.size(); ++i) SetRegister(words, SetShReg, 0x240 + i, userData[i]);
    words.insert(words.end(), {0xc0031500u, 1u, 1u, 1u, 0x41u});
}

void Produce(std::vector<std::uint32_t>& words, Producer producer, std::array<std::uint32_t, 4> record) {
    const auto target = PoolAt(RecordOffset);
    if (producer == Producer::Address) {
        const std::array<std::uint32_t, 5> userData{Low(target), High(target), record[0], record[1], record[2]};
        Dispatch(words, AddressWriterCode.data(), userData);
        return;
    }
    if (producer == Producer::Store) {
        words.insert(words.end(), {0xc0063700u, 0x04100500u, Low(target), High(target), record[0], record[1], record[2], record[3]});
        return;
    }
    const std::array<std::uint32_t, 8> userData{Low(target), High(target) & 0xffffu, 16u, 0x31016facu, record[0], record[1], record[2], record[3]};
    Dispatch(words, BufferWriterCode.data(), userData);
}

std::vector<std::uint32_t> Commands(Producer producer, std::array<std::uint32_t, 4> produced) {
    std::vector<std::uint32_t> words;
    if (producer != Producer::None && producer != Producer::Store) Produce(words, producer, produced);
    const auto colorAddress = reinterpret_cast<std::uintptr_t>(ColorMemory);
    const auto vertexAddress = reinterpret_cast<std::uintptr_t>(VertexCode.data());
    const auto pixelAddress = reinterpret_cast<std::uintptr_t>(PixelCode.data());
    for (const auto& [offset, value] : ContextBaseline) SetRegister(words, SetContextReg, offset, value);
    SetRegister(words, SetContextReg, 0x207, DistanceVector);
    SetRegister(words, SetContextReg, 0x318, static_cast<std::uint32_t>(colorAddress >> 8u));
    SetRegister(words, SetContextReg, 0x390, static_cast<std::uint32_t>(static_cast<std::uint64_t>(colorAddress) >> 40u));
    SetRegister(words, SetContextReg, 0x3b0, ((Width - 1u) << 14u) | (Height - 1u));
    SetRegister(words, SetContextReg, 0x10f, std::bit_cast<std::uint32_t>(Width / 2.0f));
    SetRegister(words, SetContextReg, 0x110, std::bit_cast<std::uint32_t>(Width / 2.0f));
    SetRegister(words, SetContextReg, 0x111, std::bit_cast<std::uint32_t>(-(Height / 2.0f)));
    SetRegister(words, SetContextReg, 0x112, std::bit_cast<std::uint32_t>(Height / 2.0f));
    const auto extent = (Height << 16u) | Width;
    SetRegister(words, SetContextReg, 0xd, extent);
    SetRegister(words, SetContextReg, 0x82, extent);
    SetRegister(words, SetContextReg, 0x91, extent);
    SetRegister(words, SetContextReg, 0x95, extent);
    SetRegister(words, SetUconfigReg, 0x242, 4u);
    SetRegister(words, SetShReg, 0x008, static_cast<std::uint32_t>(pixelAddress >> 8u));
    SetRegister(words, SetShReg, 0x009, static_cast<std::uint32_t>(static_cast<std::uint64_t>(pixelAddress) >> 40u));
    SetRegister(words, SetShReg, 0x00b, 0u);
    SetRegister(words, SetShReg, 0x0c8, static_cast<std::uint32_t>(vertexAddress >> 8u));
    SetRegister(words, SetShReg, 0x0c9, static_cast<std::uint32_t>(static_cast<std::uint64_t>(vertexAddress) >> 40u));
    SetRegister(words, SetShReg, 0x08b, 4u << 1u);
    const auto vertices = PoolAt(VertexOffset);
    const std::array<std::uint32_t, 4> descriptor{Low(vertices), (High(vertices) & 0xffffu) | (static_cast<std::uint32_t>(sizeof(Vertex)) << 16u), static_cast<std::uint32_t>(Vertices.size()), 0x01016facu};
    for (std::uint32_t i = 0; i < descriptor.size(); ++i) SetRegister(words, SetShReg, 0x08c + i, descriptor[i]);
    words.insert(words.end(), {0xc0021100u, 1u, Low(PoolAt(0)), High(PoolAt(0))});
    SetRegister(words, SetUconfigReg, 0x24a, 0u);
    if (producer == Producer::Store) Produce(words, producer, produced);
    words.insert(words.end(), {0xc0032400u, static_cast<std::uint32_t>(RecordOffset), 0u, 0u, 2u});
    return words;
}

struct Counts {
    std::uint64_t skipped;
    std::uint64_t resolved;
    std::array<std::uint64_t, static_cast<std::size_t>(Path::Count)> paths;
    std::uint64_t checks;
};

Counts Take() {
    return {AgcDriver::Graphics::EmptyIndirectDrawCount(), AgcDriver::Graphics::ResolvedDrawResourcesForTest(), AgcDriver::Graphics::IndirectDrawCounts(), AgcDriver::Graphics::IndirectRecordCheckCountForTest()};
}

struct Outcome {
    std::uint64_t skipped;
    std::uint64_t resolved;
    std::uint64_t paths;
    std::uint64_t gpu;
    std::uint64_t notImported;
    std::size_t changed;
    std::size_t drawn;
    std::uint64_t checks;
};

Outcome Run(Producer producer, std::array<std::uint32_t, 4> stored, std::array<std::uint32_t, 4> produced) {
    std::memset(Pool, 0, PoolBytes);
    std::memcpy(Pool + VertexOffset, Vertices.data(), sizeof(Vertex) * Vertices.size());
    std::memcpy(Pool + RecordOffset, stored.data(), sizeof(stored));
    std::memset(ColorMemory, std::to_integer<int>(Kept), ColorBytes);
    const auto before = Take();
    auto words = Commands(producer, produced);
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "settled empty indirect skip: the submission failed");
    AgcDriverWaitIdle_nid_postfix();
    const auto after = Take();
    std::vector<std::byte> colors(ColorBytes);
    AgcDriver::GuestMemory::Read(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(ColorMemory)), colors);
    Outcome outcome{after.skipped - before.skipped, after.resolved - before.resolved, 0, 0, 0, 0, 0, after.checks - before.checks};
    for (std::size_t path = 0; path < after.paths.size(); ++path) outcome.paths += after.paths[path] - before.paths[path];
    outcome.gpu = after.paths[static_cast<std::size_t>(Path::Gpu)] - before.paths[static_cast<std::size_t>(Path::Gpu)];
    outcome.notImported = after.paths[static_cast<std::size_t>(Path::NotImported)] - before.paths[static_cast<std::size_t>(Path::NotImported)];
    for (std::size_t byte = 0; byte < colors.size(); ++byte) outcome.changed += colors[byte] != Kept ? 1u : 0u;
    for (std::uint32_t pixel = 0; pixel < Width * Height; ++pixel) outcome.drawn += std::to_integer<std::uint8_t>(colors[pixel * 4u]) == 255u ? 1u : 0u;
    return outcome;
}

std::string Describe(const Outcome& outcome) {
    return std::to_string(outcome.skipped) + " skipped as empty, " + std::to_string(outcome.resolved) + " resource builds, " + std::to_string(outcome.paths) + " records read after the resource build (" + std::to_string(outcome.gpu) + " by the GPU), " + std::to_string(outcome.changed) + " target bytes changed, " + std::to_string(outcome.drawn) + " pixels drawn, " + std::to_string(outcome.checks) + " checks for pending records";
}

std::string EmptySkipped(const char* name, std::array<std::uint32_t, 4> record) {
    const auto outcome = Run(Producer::None, record, {});
    if (outcome.skipped != 1 || outcome.resolved != 0 || outcome.paths != 0 || outcome.changed != 0) return std::string(name) + ": " + Describe(outcome) + ", expected it skipped once before its resource build and the target unchanged";
    return {};
}

std::string EmptyBuilt(const char* name, std::array<std::uint32_t, 4> record) {
    const auto outcome = Run(Producer::None, record, {});
    if (outcome.skipped != 0 || outcome.resolved != 1 || outcome.paths != 1 || outcome.changed != 0) return std::string(name) + ": " + Describe(outcome) + ", expected today's path with APS5_NO_EMPTY_INDIRECT_SKIP: one resource build, its records read after it, the target unchanged";
    return {};
}

std::string Drawn(const char* name, Producer producer, std::array<std::uint32_t, 4> stored, std::array<std::uint32_t, 4> produced, bool gpuRead) {
    const auto outcome = Run(producer, stored, produced);
    if (outcome.skipped != 0 || outcome.resolved != 1 || outcome.drawn != Width * Height) return std::string(name) + ": " + Describe(outcome) + ", expected one resource build and the whole target drawn";
    if (gpuRead && outcome.gpu + outcome.notImported != 1) return std::string(name) + ": " + Describe(outcome) + ", expected the GPU to read the records its producer wrote, with no CPU read before";
    return {};
}

std::string LearnedDrawn(const char* name) {
    const auto outcome = Run(Producer::None, {3u, 1u, 0u, 0u}, {});
    if (outcome.skipped != 0 || outcome.resolved != 1 || outcome.drawn != Width * Height || outcome.checks != 0) return std::string(name) + ": " + Describe(outcome) + ", expected the whole target drawn without a check for pending records";
    return {};
}

std::string LearnedSkipped(const char* name) {
    const auto outcome = Run(Producer::None, {0u, 1u, 0u, 0u}, {});
    if (outcome.skipped != 1 || outcome.resolved != 0 || outcome.changed != 0 || outcome.checks == 0) return std::string(name) + ": " + Describe(outcome) + ", expected it skipped before its resource build after a check for pending records";
    return {};
}

std::string StoreEmptied(const char* name) {
    const auto outcome = Run(Producer::Store, {3u, 1u, 0u, 0u}, {0u, 0u, 0u, 0u});
    if (outcome.skipped != 1 || outcome.resolved != 0 || outcome.changed != 0) return std::string(name) + ": " + Describe(outcome) + ", expected it skipped before its resource build";
    return {};
}

std::string Emptied(const char* name, Producer producer) {
    const auto outcome = Run(producer, {3u, 1u, 0u, 0u}, {0u, 0u, 0u, 0u});
    if (outcome.skipped != 0 || outcome.resolved != 1 || outcome.changed != 0) return std::string(name) + ": " + Describe(outcome) + ", expected one resource build and the target unchanged";
    return {};
}

}

int main(int argc, char** argv) {
#ifdef _WIN32
    _putenv_s("APS5_PROFILE_DRAW", "1");
#else
    setenv("APS5_PROFILE_DRAW", "1", 1);
#endif
    const bool off = argc > 1 && std::string(argv[1]) == "--off";
    try {
        if (off) Require(std::getenv("APS5_NO_EMPTY_INDIRECT_SKIP") != nullptr, "--off needs APS5_NO_EMPTY_INDIRECT_SKIP=1");
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        ColorMemory = AllocateWatched(2 * Block);
        Pool = AllocateWatched(PoolBytes);
        GuestAllocations::Mutation().Add(Pool, PoolBytes, true, true, true);
        Register(VertexShader, VertexCode.data(), sizeof(VertexCode), 2);
        Register(PixelShader, PixelCode.data(), sizeof(PixelCode), 1);
        for (std::size_t i = 0; i < Vertices.size(); ++i) Vertices[i] = {{PositionX[i], PositionY[i], 0.5f, 1.0f}, {-1.0f, -1.0f, -1.0f, 0.0f}};
        std::vector<std::string> failures;
        const auto check = [&](std::string failure, const char* name) {
            if (failure.empty()) std::cout << name << ": passed\n";
            else failures.push_back(std::move(failure));
        };
        if (off) {
            check(EmptyBuilt("a settled indirect draw with no vertices", {0u, 1u, 0u, 0u}), "a settled indirect draw with no vertices");
            check(Drawn("a settled indirect draw of one triangle", Producer::None, {3u, 1u, 0u, 0u}, {}, false), "a settled indirect draw of one triangle");
        } else {
            check(EmptySkipped("a settled indirect draw with no vertices", {0u, 1u, 0u, 0u}), "a settled indirect draw with no vertices");
            check(EmptySkipped("a settled indirect draw with no instances", {3u, 0u, 0u, 0u}), "a settled indirect draw with no instances");
            check(Drawn("an indirect draw whose empty record an address-based dispatch rewrites", Producer::Address, {0u, 0u, 0u, 0u}, {3u, 1u, 0u, 0u}, true), "an indirect draw whose empty record an address-based dispatch rewrites");
            check(Drawn("an indirect draw whose empty record a buffer store rewrites", Producer::Buffer, {0u, 0u, 0u, 0u}, {3u, 1u, 0u, 0u}, true), "an indirect draw whose empty record a buffer store rewrites");
            check(Drawn("a settled indirect draw of one triangle", Producer::None, {3u, 1u, 0u, 0u}, {}, false), "a settled indirect draw of one triangle");
            check(LearnedDrawn("an indirect draw of one triangle whose program read its records on the CPU before"), "an indirect draw of one triangle whose program read its records on the CPU before");
            check(LearnedSkipped("an empty indirect draw whose program read its records on the CPU before"), "an empty indirect draw whose program read its records on the CPU before");
            check(StoreEmptied("an indirect draw whose record a store of its queue empties"), "an indirect draw whose record a store of its queue empties");
            check(Drawn("such a draw whose empty record a store of its queue rewrites", Producer::Store, {0u, 0u, 0u, 0u}, {3u, 1u, 0u, 0u}, false), "such a draw whose empty record a store of its queue rewrites");
            check(Drawn("such a draw whose empty record a dispatch rewrites", Producer::Address, {0u, 0u, 0u, 0u}, {3u, 1u, 0u, 0u}, false), "such a draw whose empty record a dispatch rewrites");
            check(Emptied("an indirect draw whose record a dispatch empties", Producer::Address), "an indirect draw whose record a dispatch empties");
        }
        for (const auto& failure : failures) std::cerr << failure << '\n';
        AgcDriverShutdown_nid_postfix();
        if (!failures.empty()) return 1;
        std::cout << "settled empty indirect skip tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
