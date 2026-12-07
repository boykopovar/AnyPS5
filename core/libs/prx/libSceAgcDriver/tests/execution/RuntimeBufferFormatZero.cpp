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

constexpr std::size_t BlockBytes = 65536;
constexpr std::uint32_t Fill = 0xdeadbeefu;
constexpr std::uint32_t Marker = 0x600d600du;
constexpr std::uint32_t Prefill = 0xeeeeeeeeu;

constexpr std::array<std::uint32_t, 64> Payload{
    0x80ff7f00u, 0x81017f80u, 0x7e00fc00u, 0x80010001u, 0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u,
    0xffffffffu, 0x00000000u, 0x55555555u, 0xaaaaaaaau, 0x33323130u, 0x37363534u, 0x3b3a3938u, 0x3f3e3d3cu,
    0x43424140u, 0x47464544u, 0x4b4a4948u, 0x4f4e4d4cu, 0x53525150u, 0x57565554u, 0x5b5a5958u, 0x5f5e5d5cu,
    0x63626160u, 0x67666564u, 0x6b6a6968u, 0x6f6e6d6cu, 0x73727170u, 0x77767574u, 0x7b7a7978u, 0x7f7e7d7cu,
    0x83828180u, 0x87868584u, 0x8b8a8988u, 0x8f8e8d8cu, 0x93929190u, 0x97969594u, 0x9b9a9998u, 0x9f9e9d9cu,
    0xa3a2a1a0u, 0xa7a6a5a4u, 0xabaaa9a8u, 0xafaeadacu, 0xb3b2b1b0u, 0xb7b6b5b4u, 0xbbbab9b8u, 0xbfbebdbcu,
    0xc3c2c1c0u, 0xc7c6c5c4u, 0xcbcac9c8u, 0xcfcecdccu, 0xd3d2d1d0u, 0xd7d6d5d4u, 0xdbdad9d8u, 0xdfdedddcu,
    0xe3e2e1e0u, 0xe7e6e5e4u, 0xebeae9e8u, 0xefeeedecu, 0xf3f2f1f0u, 0xf7f6f5f4u, 0xfbfaf9f8u, 0xfffefdfcu,
};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "runtime buffer format zero: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
        std::copy(Payload.begin(), Payload.end(), Words(256u, Payload.size()).begin());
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

    std::span<std::uint32_t> Control() { return Words(0u, 8u); }
    std::span<std::uint32_t> Data() { return Words(256u, Payload.size()); }
    std::span<std::uint32_t> Output() { return Words(768u, 8u); }
    std::span<std::uint32_t> Slot() { return Words(1024u, 8u); }

private:
    std::span<std::uint32_t> Words(std::size_t offset, std::size_t count) { return {reinterpret_cast<std::uint32_t*>(block + offset), count}; }

    std::uint8_t* block = nullptr;
};

alignas(256) constexpr std::array<std::uint32_t, 28> RuntimeLoad{
    0xe0380000u, 0x80000200u, 0xe03c0010u, 0x80000600u, 0xbf8c3f70u, 0x7e100502u, 0x7e120503u, 0x7e140504u,
    0x7e160505u, 0x7e180508u, 0x7e1402ffu, 0xdeadbeefu, 0x7e1602ffu, 0xdeadbeefu, 0x7e1802ffu, 0xdeadbeefu,
    0x7e1a02ffu, 0xdeadbeefu, 0xe00c3000u, 0x0c020a06u, 0xbf8c3f70u, 0xe0780000u, 0x80010a00u, 0x7e1c02ffu,
    0x600d600du, 0xe0700010u, 0x80010e00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 22> UserLoad{
    0xe03c0010u, 0x80000600u, 0xbf8c3f70u, 0x7e180508u, 0x7e1402ffu, 0xdeadbeefu, 0x7e1602ffu, 0xdeadbeefu,
    0x7e1802ffu, 0xdeadbeefu, 0x7e1a02ffu, 0xdeadbeefu, 0xe00c3000u, 0x0c020a06u, 0xbf8c3f70u, 0xe0780000u,
    0x80010a00u, 0x7e1c02ffu, 0x600d600du, 0xe0700010u, 0x80010e00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 22> RuntimeStore{
    0xe0380000u, 0x80000200u, 0xbf8c3f70u, 0x7e100502u, 0x7e120503u, 0x7e140504u, 0x7e160505u, 0x7e1402ffu,
    0x3f000000u, 0x7e1602ffu, 0xbf000000u, 0x7e1802ffu, 0x3fc00000u, 0x7e1a02ffu, 0x3fc00000u, 0xe01c0000u,
    0x80020a00u, 0x7e1c02ffu, 0x600d600du, 0xe0700010u, 0x80010e00u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 15> UserStore{
    0x7e1402ffu, 0x3f000000u, 0x7e1602ffu, 0xbf000000u, 0x7e1802ffu, 0x3fc00000u, 0x7e1a02ffu, 0x3fc00000u,
    0xe01c0000u, 0x80020a00u, 0x7e1c02ffu, 0x600d600du, 0xe0700010u, 0x80010e00u, 0xbf810000u,
};

constexpr std::size_t Word3Read = 8;
constexpr std::uint32_t MoveWord3 = 0xbe8b03ffu;

struct LoadRow {
    const char* name;
    std::array<std::uint32_t, 4> input;
    std::array<std::uint32_t, 4> expected;
};

constexpr std::array<LoadRow, 6> LoadRows{{
    {"buffer-load-format-xyzw-formats-8/fmt0-a", {0x00000000u, 0x00000100u, 0x31000facu, 0x00000000u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}},
    {"buffer-load-format-xyzw-formats-8/fmt0-b", {0x00000000u, 0x00000100u, 0x31000facu, 0x00000010u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}},
    {"buffer-load-format-xyzw-formats-8/fmt0-c", {0x00000000u, 0x00000100u, 0x31000facu, 0x00000020u}, {0x00000000u, 0x00000000u, 0x00000000u, 0x00000000u}},
    {"buffer-load-format-xyzw-formats-8/32-32-32-32float-a", {0x00000000u, 0x00000100u, 0x3104dfacu, 0x00000000u}, {0x80ff7f00u, 0x81017f80u, 0x7e00fc00u, 0x80010001u}},
    {"buffer-load-format-xyzw-formats-8/32-32-32-32float-b", {0x00000000u, 0x00000100u, 0x3104dfacu, 0x00000010u}, {0x7fff8000u, 0xffff0000u, 0x7f800001u, 0x00000001u}},
    {"buffer-load-format-xyzw-formats-8/32-32-32-32float-c", {0x00000000u, 0x00000100u, 0x3104dfacu, 0x00000020u}, {0xffffffffu, 0x00000000u, 0x55555555u, 0xaaaaaaaau}},
}};

struct StoreRow {
    const char* name;
    std::uint32_t word3;
    std::array<std::uint32_t, 8> expected;
};

constexpr std::array<StoreRow, 2> StoreRows{{
    {"buffer-store-format-xyzw-word3-fields/fmt0", 0x31000facu, {Prefill, Prefill, Prefill, Prefill, Prefill, Prefill, Prefill, Prefill}},
    {"buffer-store-format-xyzw-word3-fields/fmt56-identity", 0x31038facu, {0xffff0080u, Prefill, Prefill, Prefill, Prefill, Prefill, Prefill, Prefill}},
}};

enum class Path { Runtime, ConstantWord3, Specialized, Registration };

const char* Name(Path path) {
    switch (path) {
        case Path::Runtime: return "run-time V#";
        case Path::ConstantWord3: return "run-time V# with a constant word 3";
        case Path::Specialized: return "specialized V#";
        case Path::Registration: return "registration-module V#";
    }
    return "";
}

std::array<std::uint32_t, 4> Descriptor(const void* pointer, std::uint32_t word1, std::uint32_t records, std::uint32_t word3) {
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return {static_cast<std::uint32_t>(address), (word1 & 0xffff0000u) | static_cast<std::uint32_t>((address >> 32u) & 0xffffu), records, word3};
}

std::string Hex(std::uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", value);
    return text;
}

bool Named(const ShaderRecompiler::RecompileResult& shader, std::string_view expected) {
    const auto words = shader.spirv.Words();
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> spv::WordCountShift;
        Require(count != 0u && count <= words.size() - offset, "runtime buffer format zero: malformed SPIR-V");
        if ((words[offset] & spv::OpCodeMask) == spv::OpName && count >= 3u && std::string_view(reinterpret_cast<const char*>(&words[offset + 2u])) == expected) return true;
        offset += count;
    }
    return false;
}

ShaderRecompiler::RecompileResult Compile(AgcDriver::VulkanDevice& device, GuestBlock& guest, std::span<const std::uint32_t> code, Path path, const std::array<std::uint32_t, 4>& descriptor) {
    const auto control = Descriptor(guest.Control().data(), 0u, static_cast<std::uint32_t>(guest.Control().size_bytes()), 0x31016facu);
    const auto output = Descriptor(guest.Output().data(), 0u, static_cast<std::uint32_t>(guest.Output().size_bytes()), 0x31016facu);
    std::array<std::uint32_t, 12> userData{};
    std::copy(control.begin(), control.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    if (path == Path::Specialized || path == Path::Registration) std::copy(descriptor.begin(), descriptor.end(), userData.begin() + 8);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{1, 1, 1}, 0u, {false, false, false}, false, 1};
    auto target = device.ComputeTarget(32);
    target.registrationModules = path == Path::Registration;
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    return ShaderRecompiler::Recompile(request);
}

void Dispatch(AgcDriver::VulkanDevice& device, const ShaderRecompiler::RecompileResult& shader, std::span<const std::uint32_t> code) {
    device.Dispatch(shader, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
}

void Loads(AgcDriver::VulkanDevice& device, GuestBlock& guest, Path path) {
    for (const auto& row : LoadRows) {
        const auto descriptor = Descriptor(guest.Data().data(), row.input[0], row.input[1], row.input[2]);
        std::copy(descriptor.begin(), descriptor.end(), guest.Control().begin());
        guest.Control()[4] = (row.input[3] >> 12u) & 0xfffu;
        guest.Control()[5] = row.input[3] & 0xfffu;
        guest.Control()[6] = row.input[3] >> 24u;
        std::vector<std::uint32_t> words(RuntimeLoad.begin(), RuntimeLoad.end());
        if (path == Path::ConstantWord3) {
            words.erase(words.begin() + Word3Read);
            words.insert(words.begin() + Word3Read, {MoveWord3, row.input[2]});
        }
        if (path == Path::Specialized || path == Path::Registration) words.assign(UserLoad.begin(), UserLoad.end());
        alignas(256) std::array<std::uint32_t, 32> code{};
        std::copy(words.begin(), words.end(), code.begin());
        const std::span<const std::uint32_t> program(code.data(), words.size());
        const std::string context = std::string("runtime buffer format zero, ") + Name(path) + ", " + row.name;
        const auto shader = Compile(device, guest, program, path, descriptor);
        Require(Named(shader, "load_formatted_gpu_buffer_x4") == (path == Path::Runtime), context + ": the load did not take the expected recompiler path");
        std::fill(guest.Output().begin(), guest.Output().end(), Fill);
        Dispatch(device, shader, program);
        Require(guest.Output()[4] == Marker, context + ": the invocation stopped at the load");
        for (std::uint32_t component = 0; component < 4u; ++component) {
            const auto actual = guest.Output()[component];
            Require(actual == row.expected[component], context + " component " + std::to_string(component) + " is " + Hex(actual) + ", measured " + Hex(row.expected[component]));
        }
    }
}

void Stores(AgcDriver::VulkanDevice& device, GuestBlock& guest, Path path) {
    for (const auto& row : StoreRows) {
        const auto descriptor = Descriptor(guest.Slot().data(), 0u, static_cast<std::uint32_t>(guest.Slot().size_bytes()), row.word3);
        std::copy(descriptor.begin(), descriptor.end(), guest.Control().begin());
        const std::span<const std::uint32_t> program = path == Path::Runtime ? std::span<const std::uint32_t>(RuntimeStore) : std::span<const std::uint32_t>(UserStore);
        const std::string context = std::string("runtime buffer format zero, ") + Name(path) + ", " + row.name;
        const auto shader = Compile(device, guest, program, path, descriptor);
        Require(Named(shader, "store_formatted_gpu_buffer_x4") == (path == Path::Runtime), context + ": the store did not take the expected recompiler path");
        std::fill(guest.Output().begin(), guest.Output().end(), Fill);
        std::fill(guest.Slot().begin(), guest.Slot().end(), Prefill);
        Dispatch(device, shader, program);
        Require(guest.Output()[4] == Marker, context + ": the invocation stopped at the store");
        for (std::uint32_t word = 0; word < 8u; ++word) {
            const auto actual = guest.Slot()[word];
            Require(actual == row.expected[word], context + " slot dword " + std::to_string(word) + " is " + Hex(actual) + ", measured " + Hex(row.expected[word]));
        }
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        GuestBlock guest;
        for (const auto path : {Path::Runtime, Path::ConstantWord3, Path::Specialized, Path::Registration}) Loads(*device, guest, path);
        for (const auto path : {Path::Runtime, Path::Specialized, Path::Registration}) Stores(*device, guest, path);
        std::puts("runtime buffer format zero tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
