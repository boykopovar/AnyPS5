#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#ifndef _WIN32
#include "prx/libc/include/GuestWriteWatch.hpp"
#endif
#include "prx/libkernel/include/Api.hpp"
#include "VulkanTestDevice.hpp"
#include <array>
#include <bit>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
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

constexpr std::size_t Unit = 0x10000;
constexpr std::size_t ColorUnits = 2;
constexpr std::size_t MemoryBytes = (ColorUnits + 1) * Unit;
constexpr std::size_t ColorBytes = Width * Height * 4;
constexpr std::size_t IndexOffset = 0x1000;
constexpr std::size_t VertexOffset = 0x2000;
constexpr std::size_t RecordOffset = 0x3000;
constexpr std::size_t CountOffset = 0x3100;
constexpr int CpuGpuReadWrite = 0x33;
constexpr std::array<std::uint32_t, 3> Indices{0, 1, 2};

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

using Words = std::array<std::uint32_t, 4>;

constexpr Words Triangle{3u, 1u, 0u, 0u};
constexpr Words Empty{0u, 1u, 0u, 0u};
constexpr Words OneRecord{1u, 0u, 0u, 0u};
constexpr Words NoRecord{0u, 0u, 0u, 0u};

enum class Shape { Direct, Indexed, IndexedCount };
enum class Producer { Address, Buffer };
enum class Written { AtTheDrawsAddress, AtTheOtherAddress };

struct Case {
    const char* name;
    Shape shape;
    Producer producer;
    Written written;
    bool drawn;
};

constexpr std::array Cases{
    Case{"a buffer store fills the records at the draw's address", Shape::Direct, Producer::Buffer, Written::AtTheDrawsAddress, true},
    Case{"a buffer store fills the records at another address", Shape::Direct, Producer::Buffer, Written::AtTheOtherAddress, true},
    Case{"a buffer store empties the records at another address", Shape::Direct, Producer::Buffer, Written::AtTheOtherAddress, false},
    Case{"an address store fills the records at another address", Shape::Direct, Producer::Address, Written::AtTheOtherAddress, true},
    Case{"an address store empties the records at another address", Shape::Direct, Producer::Address, Written::AtTheOtherAddress, false},
    Case{"a buffer store fills the records of an indexed draw at another address", Shape::Indexed, Producer::Buffer, Written::AtTheOtherAddress, true},
    Case{"a buffer store empties the records of an indexed draw at another address", Shape::Indexed, Producer::Buffer, Written::AtTheOtherAddress, false},
    Case{"a buffer store writes the count at another address", Shape::IndexedCount, Producer::Buffer, Written::AtTheOtherAddress, true},
    Case{"a buffer store clears the count at another address", Shape::IndexedCount, Producer::Buffer, Written::AtTheOtherAddress, false},
};

class Mapping {
public:
    Mapping(std::int64_t physical, std::size_t size, std::size_t alignment) : bytes(size) {
        Require(sceKernelMapDirectMemory(&address, bytes, CpuGpuReadWrite, 0, physical, alignment) == 0, "indirect records at another address: cannot map direct memory");
    }
    ~Mapping() { sceKernelMunmap(reinterpret_cast<std::uint64_t>(address), bytes); }
    Mapping(const Mapping&) = delete;
    Mapping& operator=(const Mapping&) = delete;

    std::byte* At(std::size_t offset) const { return static_cast<std::byte*>(address) + offset; }

private:
    std::size_t bytes;
    void* address = nullptr;
};

class DirectMemory {
public:
    DirectMemory() { Require(sceKernelAllocateDirectMemory(0, 0x7fffffffffll, MemoryBytes, Unit, 0, &physical) == 0, "indirect records at another address: cannot allocate direct memory"); }
    ~DirectMemory() { sceKernelReleaseDirectMemory(physical, MemoryBytes); }
    DirectMemory(const DirectMemory&) = delete;
    DirectMemory& operator=(const DirectMemory&) = delete;

    std::int64_t Physical() const { return physical; }

private:
    std::int64_t physical = 0;
};

struct Fixture {
    DirectMemory memory;
    Mapping whole{memory.Physical(), MemoryBytes, Unit};
    Mapping other{memory.Physical() + static_cast<std::int64_t>(ColorUnits * Unit), Unit, 2 * Unit};

    std::byte* Color() const { return whole.At(0); }
    std::byte* Pool(std::size_t offset) const { return whole.At(ColorUnits * Unit + offset); }
    std::byte* Other(std::size_t offset) const { return other.At(offset); }
};

bool ListsBothAddresses(const Fixture& fixture) {
#ifdef _WIN32
    static_cast<void>(fixture);
    return true;
#else
    std::array<std::uintptr_t, 8> ranges{};
    std::size_t count = 0;
    std::uint64_t stamp = 0;
    return GuestWriteWatch::GuestWriteWatchAliasRanges_nid_postfix(reinterpret_cast<std::uintptr_t>(fixture.Pool(0)), Unit, ranges.data(), ranges.size() / 2u, &count, &stamp) && count == 2u;
#endif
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

std::uint64_t Address(const void* pointer) {
    return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(pointer));
}

std::uint32_t Low(std::uint64_t address) {
    return static_cast<std::uint32_t>(address);
}

std::uint32_t High(std::uint64_t address) {
    return static_cast<std::uint32_t>(address >> 32u);
}

void SetRegister(std::vector<std::uint32_t>& words, std::uint32_t opcode, std::uint32_t offset, std::uint32_t value) {
    words.push_back(0xc0010000u | (opcode << 8u));
    words.push_back(offset);
    words.push_back(value);
}

void Dispatch(std::vector<std::uint32_t>& words, const void* program, std::span<const std::uint32_t> userData) {
    const auto code = Address(program);
    SetRegister(words, SetShReg, 0x20c, static_cast<std::uint32_t>(code >> 8u));
    SetRegister(words, SetShReg, 0x20d, static_cast<std::uint32_t>(code >> 40u) & 0xffu);
    for (const std::uint32_t threads : {0x207u, 0x208u, 0x209u}) SetRegister(words, SetShReg, threads, 1u);
    SetRegister(words, SetShReg, 0x212, 0u);
    SetRegister(words, SetShReg, 0x213, static_cast<std::uint32_t>(userData.size()) << 1u);
    for (std::uint32_t i = 0; i < userData.size(); ++i) SetRegister(words, SetShReg, 0x240 + i, userData[i]);
    words.insert(words.end(), {0xc0031500u, 1u, 1u, 1u, 0x41u});
}

void Produce(std::vector<std::uint32_t>& words, Producer producer, std::uint64_t target, const Words& values) {
    if (producer == Producer::Address) {
        const std::array<std::uint32_t, 5> userData{Low(target), High(target), values[0], values[1], values[2]};
        Dispatch(words, AddressWriterCode.data(), userData);
        return;
    }
    const std::array<std::uint32_t, 8> userData{Low(target), High(target) & 0xffffu, 16u, 0x31016facu, values[0], values[1], values[2], values[3]};
    Dispatch(words, BufferWriterCode.data(), userData);
}

std::vector<std::uint32_t> Draw(const Fixture& fixture, Shape shape) {
    std::vector<std::uint32_t> words;
    const auto color = Address(fixture.Color());
    const auto vertexCode = Address(VertexCode.data());
    const auto pixelCode = Address(PixelCode.data());
    for (const auto& [offset, value] : ContextBaseline) SetRegister(words, SetContextReg, offset, value);
    SetRegister(words, SetContextReg, 0x207, DistanceVector);
    SetRegister(words, SetContextReg, 0x318, static_cast<std::uint32_t>(color >> 8u));
    SetRegister(words, SetContextReg, 0x390, static_cast<std::uint32_t>(color >> 40u));
    SetRegister(words, SetContextReg, 0x3b0, ((Width - 1u) << 14u) | (Height - 1u));
    SetRegister(words, SetContextReg, 0x10f, std::bit_cast<std::uint32_t>(Width / 2.0f));
    SetRegister(words, SetContextReg, 0x110, std::bit_cast<std::uint32_t>(Width / 2.0f));
    SetRegister(words, SetContextReg, 0x111, std::bit_cast<std::uint32_t>(-(Height / 2.0f)));
    SetRegister(words, SetContextReg, 0x112, std::bit_cast<std::uint32_t>(Height / 2.0f));
    const auto extent = (Height << 16u) | Width;
    for (const std::uint32_t scissor : {0xdu, 0x82u, 0x91u, 0x95u}) SetRegister(words, SetContextReg, scissor, extent);
    SetRegister(words, SetUconfigReg, 0x242, 4u);
    SetRegister(words, SetShReg, 0x008, static_cast<std::uint32_t>(pixelCode >> 8u));
    SetRegister(words, SetShReg, 0x009, static_cast<std::uint32_t>(pixelCode >> 40u));
    SetRegister(words, SetShReg, 0x00b, 0u);
    SetRegister(words, SetShReg, 0x0c8, static_cast<std::uint32_t>(vertexCode >> 8u));
    SetRegister(words, SetShReg, 0x0c9, static_cast<std::uint32_t>(vertexCode >> 40u));
    SetRegister(words, SetShReg, 0x08b, 4u << 1u);
    const auto vertices = Address(fixture.Pool(VertexOffset));
    const Words descriptor{Low(vertices), (High(vertices) & 0xffffu) | (static_cast<std::uint32_t>(sizeof(Vertex)) << 16u), static_cast<std::uint32_t>(Vertices.size()), 0x01016facu};
    for (std::uint32_t i = 0; i < descriptor.size(); ++i) SetRegister(words, SetShReg, 0x08c + i, descriptor[i]);
    const auto records = Address(fixture.Pool(0));
    words.insert(words.end(), {0xc0021100u, 1u, Low(records), High(records)});
    SetRegister(words, SetUconfigReg, 0x24a, 0u);
    if (shape == Shape::Direct) {
        words.insert(words.end(), {0xc0032400u, static_cast<std::uint32_t>(RecordOffset), 0u, 0u, 2u});
        return words;
    }
    const auto indices = Address(fixture.Pool(IndexOffset));
    words.insert(words.end(), {0xc0012600u, Low(indices), High(indices)});
    SetRegister(words, SetUconfigReg, 0x243, 0x401u);
    if (shape == Shape::Indexed) {
        words.insert(words.end(), {0xc0032500u, static_cast<std::uint32_t>(RecordOffset), 0u, 0u, 0u});
        return words;
    }
    const auto count = Address(fixture.Pool(CountOffset));
    words.insert(words.end(), {0xc0083800u, static_cast<std::uint32_t>(RecordOffset), 0u, 0u, 1u << 30u, 1u, Low(count), High(count), 20u, 0u});
    return words;
}

void Submit(std::vector<std::uint32_t>& words) {
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&packet) == 0, "indirect records at another address: the submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

void Reset(const Fixture& fixture, const Words& record, const Words& count) {
    std::memset(fixture.Pool(0), 0, Unit);
    std::memcpy(fixture.Pool(IndexOffset), Indices.data(), sizeof(Indices));
    std::memcpy(fixture.Pool(VertexOffset), Vertices.data(), sizeof(Vertex) * Vertices.size());
    std::memcpy(fixture.Pool(RecordOffset), record.data(), sizeof(record));
    std::memcpy(fixture.Pool(CountOffset), count.data(), sizeof(count));
    std::memset(fixture.Color(), std::to_integer<int>(Kept), ColorBytes);
}

std::pair<std::size_t, std::size_t> Pixels(const Fixture& fixture) {
    std::vector<std::byte> colors(ColorBytes);
    AgcDriver::GuestMemory::Read(Address(fixture.Color()), colors);
    std::size_t drawn = 0;
    std::size_t kept = 0;
    for (std::uint32_t pixel = 0; pixel < Width * Height; ++pixel) {
        drawn += colors[pixel * 4u] == std::byte{0xff} ? 1u : 0u;
        kept += colors[pixel * 4u] == Kept ? 1u : 0u;
    }
    return {drawn, kept};
}

std::string Paths(const std::array<std::uint64_t, static_cast<std::size_t>(Path::Count)>& before) {
    const auto after = AgcDriver::Graphics::IndirectDrawCounts();
    std::string text;
    for (std::size_t path = 0; path < after.size(); ++path) {
        if (after[path] == before[path]) continue;
        text += (text.empty() ? "" : ", ") + std::to_string(after[path] - before[path]) + " " + AgcDriver::Graphics::IndirectDrawPathName(static_cast<Path>(path));
    }
    return text.empty() ? "none" : text;
}

std::string Run(const Fixture& fixture, const Case& test) {
    const bool count = test.shape == Shape::IndexedCount;
    const auto& before = count ? (test.drawn ? NoRecord : OneRecord) : (test.drawn ? Empty : Triangle);
    const auto& after = count ? (test.drawn ? OneRecord : NoRecord) : (test.drawn ? Triangle : Empty);
    Reset(fixture, count ? Triangle : before, count ? before : NoRecord);
    const auto paths = AgcDriver::Graphics::IndirectDrawCounts();
    const auto skipped = AgcDriver::Graphics::EmptyIndirectDrawCount();
    const auto offset = count ? CountOffset : RecordOffset;
    std::vector<std::uint32_t> words;
    Produce(words, test.producer, Address(test.written == Written::AtTheOtherAddress ? fixture.Other(offset) : fixture.Pool(offset)), after);
    const auto draw = Draw(fixture, test.shape);
    words.insert(words.end(), draw.begin(), draw.end());
    Submit(words);
    Words stored{};
    std::memcpy(stored.data(), fixture.Pool(offset), sizeof(stored));
    if (stored[0] != after[0]) return "the job left " + std::to_string(stored[0]) + " in the first word, expected " + std::to_string(after[0]);
    const auto [drawn, kept] = Pixels(fixture);
    if ((test.drawn ? drawn : kept) == std::size_t{Width} * Height) return {};
    return std::to_string(drawn) + " pixels drawn and " + std::to_string(kept) + " untouched of " + std::to_string(Width * Height) + ", expected all " + (test.drawn ? "drawn" : "untouched") + " (skipped as empty: " + std::to_string(AgcDriver::Graphics::EmptyIndirectDrawCount() - skipped) + ", records read as: " + Paths(paths) + ")";
}

}

int main() {
#ifdef _WIN32
    _putenv_s("APS5_PROFILE_DRAW", "1");
#else
    setenv("APS5_PROFILE_DRAW", "1", 1);
    setenv("APS5_WRITE_WATCH_IMPORTS", "watch", 1);
#endif
    try {
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
        }
        for (std::size_t i = 0; i < Vertices.size(); ++i) Vertices[i] = {{PositionX[i], PositionY[i], 0.5f, 1.0f}, {-1.0f, -1.0f, -1.0f, 0.0f}};
        Register(VertexShader, VertexCode.data(), sizeof(VertexCode), 2);
        Register(PixelShader, PixelCode.data(), sizeof(PixelCode), 1);
        std::size_t failed = 0;
        std::size_t skipped = 0;
        {
            const Fixture fixture;
            for (const auto& test : Cases) {
                const auto failure = Run(fixture, test);
                const bool listed = test.written == Written::AtTheDrawsAddress || ListsBothAddresses(fixture);
                if (failure.empty()) std::cout << test.name << ": passed\n";
                else if (listed) std::cerr << test.name << ": " << failure << '\n';
                else std::cout << test.name << ": skipped, this host does not list the addresses of a mapped memory\n";
                failed += !failure.empty() && listed ? 1u : 0u;
                skipped += !failure.empty() && !listed ? 1u : 0u;
            }
            AgcDriverShutdown_nid_postfix();
        }
        if (failed != 0) return 1;
        if (skipped != 0) return VulkanTestSkipped;
        std::cout << "indirect records at another address tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
