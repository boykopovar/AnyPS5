#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;

constexpr std::uint32_t Lanes = 64;
constexpr std::uint32_t Groups = 7;
constexpr std::uint32_t UserData = 14;
constexpr std::uint32_t TableOffset = 0x270;
constexpr std::uint32_t TableEntries = Lanes + 1u;
constexpr std::uint32_t MaxCalls = 8;
constexpr std::uint32_t SetShReg = 0x76u;
constexpr std::uint32_t DispatchDirect = 0x15u;
constexpr std::uint32_t WriteData = 0x37u;
constexpr std::size_t BlockBytes = 65536;
constexpr std::size_t CallerOffset = 0x0000;
constexpr std::size_t CalleeOffset = 0x1000;
constexpr std::size_t WriterOffset = 0x1400;
constexpr std::size_t InputOffset = 0x2000;
constexpr std::size_t OutputOffset = 0x3000;
constexpr std::size_t TableBase = 0x4000;
constexpr std::size_t UserBlockOffset = 0x5000;
constexpr std::size_t WriterOutputOffset = 0x6000;

const std::array<std::vector<std::uint32_t>, 3>& Callees() {
    static const std::array<std::vector<std::uint32_t>, 3> callees{{
        {0xbf068000u, 0x4a020285u, 0xbe80200eu},
        {0x4a0202c0u, 0xbe80200eu},
        {0x34020281u, 0xbe80200eu},
    }};
    return callees;
}

const std::vector<std::uint32_t>& Writer() {
    static const std::vector<std::uint32_t> code{0x8f15860eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0x4a020285u, 0xe0701000u, 0x80010102u, 0xbf810000u};
    return code;
}

std::vector<std::uint32_t> LoopCaller() {
    std::vector<std::uint32_t> code{0x8f15860eu, 0x4a060015u, 0x34040682u, 0xe0301000u, 0x80000102u, 0xbf8c3f70u, 0xbeaa047eu, 0xbe960380u, 0x36080087u, 0x4a080881u};
    const auto loop = static_cast<std::int32_t>(code.size());
    code.insert(code.end(), {0x8f148416u, 0xf4080406u, 0xfa000270u, 0xbf8cc07fu, 0xf4280208u, 0x28000000u, 0xbf8cc07fu, 0xbe8e0308u, 0xbe8f0309u, 0xbe8e210eu, 0x80168116u, 0x7da20816u});
    code.push_back(0xbf890000u | (static_cast<std::uint32_t>(loop - static_cast<std::int32_t>(code.size() + 1u)) & 0xffffu));
    code.insert(code.end(), {0xbefe042au, 0xe0701000u, 0x80010102u, 0xbf810000u});
    return code;
}

std::uint32_t Served(std::uint32_t value, std::uint32_t callee) {
    switch (callee % 3u) {
        case 0: return value + 5u;
        case 1: return value + 64u;
        default: return value << 1u;
    }
}

std::uint32_t Expected(std::uint32_t input, std::uint32_t index) {
    auto value = input;
    const auto calls = (index % Lanes & (MaxCalls - 1u)) + 1u;
    for (std::uint32_t call = 0; call < calls; ++call) value = Served(value, call);
    return value;
}

std::uint64_t Address(const void* data) { return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(data)); }

std::uint8_t* NewBlock() {
#ifdef _WIN32
    auto* block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
    auto* block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
    Require(block != nullptr, "lookahead recompile refusal: cannot allocate a guest block");
    std::memset(block, 0, BlockBytes);
    GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    return block;
}

std::array<std::uint32_t, 4> BufferDescriptor(std::uint64_t address, std::uint32_t bytes) {
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

void SetRegister(std::vector<std::uint32_t>& words, std::uint32_t offset, std::uint32_t value) {
    words.push_back(0xc0010000u | (SetShReg << 8u));
    words.push_back(offset);
    words.push_back(value);
}

void AppendDispatch(std::vector<std::uint32_t>& packet, std::uint64_t code, const std::vector<std::uint32_t>& userData) {
    SetRegister(packet, 0x20c, static_cast<std::uint32_t>(code >> 8u));
    SetRegister(packet, 0x20d, static_cast<std::uint32_t>(code >> 40u) & 0xffu);
    SetRegister(packet, 0x212, 13u);
    SetRegister(packet, 0x207, Lanes);
    SetRegister(packet, 0x208, 1u);
    SetRegister(packet, 0x209, 1u);
    SetRegister(packet, 0x213, (static_cast<std::uint32_t>(userData.size()) << 1u) | (1u << 7u));
    for (std::uint32_t i = 0; i < userData.size(); ++i) SetRegister(packet, 0x240 + i, userData[i]);
    packet.insert(packet.end(), {0xc0000000u | (3u << 16u) | (DispatchDirect << 8u), Groups, 1u, 1u, 0x41u});
}

void AppendWrite(std::vector<std::uint32_t>& packet, std::uint64_t address, std::uint64_t value) {
    packet.insert(packet.end(), {0xc0000000u | (4u << 16u) | (WriteData << 8u), 5u << 8u, static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), static_cast<std::uint32_t>(value), static_cast<std::uint32_t>(value >> 32u)});
}

void Submit(std::vector<std::uint32_t>& packet) {
    Packet submission{packet.data(), static_cast<std::uint32_t>(packet.size()), 0, {}};
    Require(sceAgcDriverSubmitDcb(&submission) == 0, "lookahead recompile refusal: the submission failed");
    AgcDriverWaitIdle_nid_postfix();
    packet.clear();
}

void Check(const std::uint32_t* output, const char* what, auto expected) {
    std::array<std::uint32_t, Lanes * Groups> values{};
    AgcDriver::GuestMemory::Read(Address(output), std::as_writable_bytes(std::span(values)));
    for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
        if (values[index] != expected(index)) {
            char text[160];
            std::snprintf(text, sizeof(text), "lookahead recompile refusal: %s invocation %u holds 0x%08x, expected 0x%08x", what, index, values[index], expected(index));
            throw std::runtime_error(text);
        }
    }
}

}

int main() {
    try {
        if (!OpenVulkanTestDevice()) return VulkanTestSkipped;
        auto* block = NewBlock();
        const auto caller = LoopCaller();
        std::memcpy(block + CallerOffset, caller.data(), caller.size() * sizeof(std::uint32_t));
        std::memcpy(block + WriterOffset, Writer().data(), Writer().size() * sizeof(std::uint32_t));
        std::array<std::uint64_t, 3> targets{};
        for (std::size_t index = 0; index < Callees().size(); ++index) {
            const auto offset = CalleeOffset + index * 0x100u;
            std::memcpy(block + offset, Callees()[index].data(), Callees()[index].size() * sizeof(std::uint32_t));
            targets[index] = Address(block + offset);
        }
        auto* input = reinterpret_cast<std::uint32_t*>(block + InputOffset);
        auto* output = reinterpret_cast<std::uint32_t*>(block + OutputOffset);
        auto* writerOutput = reinterpret_cast<std::uint32_t*>(block + WriterOutputOffset);
        for (std::uint32_t index = 0; index < Lanes * Groups; ++index) {
            input[index] = 0x9e3779b9u * (index + 1u);
            output[index] = 0xdeadbeefu;
            writerOutput[index] = 0xdeadbeefu;
        }
        auto* table = reinterpret_cast<std::uint64_t*>(block + TableBase);
        for (std::uint32_t entry = 0; entry < Lanes; ++entry) table[entry * 2u] = targets[entry % 3u];
        table[Lanes * 2u] = targets[0] + 2u;
        const auto tableDescriptor = BufferDescriptor(Address(table), TableEntries * 16u);
        std::memcpy(block + UserBlockOffset + TableOffset, tableDescriptor.data(), sizeof(tableDescriptor));
        std::vector<std::uint32_t> userData(UserData, 0u);
        const auto inputDescriptor = BufferDescriptor(Address(input), Lanes * Groups * 4u);
        const auto outputDescriptor = BufferDescriptor(Address(output), Lanes * Groups * 4u);
        std::copy(inputDescriptor.begin(), inputDescriptor.end(), userData.begin());
        std::copy(outputDescriptor.begin(), outputDescriptor.end(), userData.begin() + 4);
        const auto userBlock = Address(block + UserBlockOffset);
        userData[12] = static_cast<std::uint32_t>(userBlock);
        userData[13] = static_cast<std::uint32_t>(userBlock >> 32u);
        auto writerData = userData;
        const auto writerDescriptor = BufferDescriptor(Address(writerOutput), Lanes * Groups * 4u);
        std::copy(writerDescriptor.begin(), writerDescriptor.end(), writerData.begin() + 4);
        std::vector<std::uint32_t> packet;
        AppendDispatch(packet, Address(block + WriterOffset), writerData);
        Submit(packet);
        for (std::uint32_t index = 0; index < Lanes * Groups; ++index) writerOutput[index] = 0xdeadbeefu;
        AppendDispatch(packet, Address(block + WriterOffset), writerData);
        AppendWrite(packet, Address(table + Lanes * 2u), targets[0]);
        AppendDispatch(packet, Address(block + CallerOffset), userData);
        Submit(packet);
        Check(writerOutput, "the writer's", [&](std::uint32_t index) { return input[index] + 5u; });
        Check(output, "the caller's", [&](std::uint32_t index) { return Expected(input[index], index); });
        AgcDriverShutdown_nid_postfix();
        std::puts("lookahead recompile refusal test passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
