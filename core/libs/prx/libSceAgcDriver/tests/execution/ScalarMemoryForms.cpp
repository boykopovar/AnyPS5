#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include "ExecutionHelpers.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <span>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#endif

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t BlockBytes = 0x10000u;
constexpr std::uint32_t SlotBytes = 32u;
constexpr std::uint32_t UnreturnedDistance = 8u;
constexpr std::uint32_t StoreArea = 0x400u;
constexpr std::uint32_t StoreBytes = 0x40u;
constexpr std::uint32_t TargetBytes = StoreArea + StoreBytes;
constexpr std::uint32_t ResultArea = 0x200u;
constexpr std::uint32_t EncodingX2 = 0x20u;
constexpr std::uint32_t BufferAtomicBase = 0x40u;
constexpr std::uint32_t AddressAtomicBase = 0x80u;
constexpr std::uint32_t BufferStoreBase = 0x18u;
constexpr std::uint32_t AddressStoreBase = 0x10u;
constexpr std::uint32_t BufferLoadDwordx4 = 0x0au;
constexpr std::uint32_t VccLo = 106u;
constexpr std::uint32_t CompareSwap = 1u;

constexpr std::array<const char*, 13> Names{"swap", "cmpswap", "add", "sub", "smin", "umin", "smax", "umax", "and", "or", "xor", "inc", "dec"};
constexpr std::uint32_t Operations = static_cast<std::uint32_t>(Names.size()) * 2u;
constexpr std::uint32_t OperationsPerProgram = 4u;
constexpr std::uint32_t Programs = (Operations + OperationsPerProgram - 1u) / OperationsPerProgram + 1u;
constexpr std::uint32_t StoreProgram = Programs - 1u;
constexpr std::uint32_t InputWords = (ResultArea + Operations * SlotBytes) / 4u;
constexpr std::array<std::uint32_t, 4> StoreValues{0x10213243u, 0x54657687u, 0x98a9bacbu, 0xdcedfe0fu};
constexpr std::array<std::uint32_t, 2> VccValues{0x0badf00du, 0x600df00du};

struct Operands {
    std::uint64_t memory;
    std::uint64_t data;
    std::uint64_t compare;
};

constexpr std::array<Operands, 6> Cases{{
    {0x0000000000000005ull, 0x0000000000000003ull, 0x0000000000000005ull},
    {0xffffffffffffffffull, 0x0000000000000001ull, 0x0000000000000000ull},
    {0x8000000080000000ull, 0x7fffffff7fffffffull, 0x7000000080000001ull},
    {0x0000000000000000ull, 0xffffffffffffffffull, 0x0000000000000000ull},
    {0x00000001ffffffffull, 0x0000000200000001ull, 0x00000001ffffffffull},
    {0x7fffffff00000000ull, 0x7fffffff00000000ull, 0x7fffffff00000001ull},
}};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(BlockBytes, BlockBytes));
#endif
        Require(block != nullptr, "scalar memory forms: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
};

alignas(256) std::array<std::uint32_t, InputWords> Exchange{};
struct alignas(256) Program {
    std::array<std::uint32_t, 256> words{};
};

std::array<Program, Programs> Code{};
bool Int64Atomics = true;

std::string Hex64(std::uint64_t value) {
    return Hex(static_cast<std::uint32_t>(value >> 32u)) + "'" + Hex(static_cast<std::uint32_t>(value));
}

std::span<const std::uint32_t> BuildCode(bool descriptor, std::uint32_t program) {
    auto& code = Code[program].words;
    std::size_t at = 0;
    const auto emit = [&](std::initializer_list<std::uint32_t> words) {
        for (const std::uint32_t word : words) code.at(at++) = word;
    };
    const auto smem = [&](std::uint32_t opcode, std::uint32_t data, std::uint32_t base, std::uint32_t offset, bool returns = false) {
        emit({0xf4000000u | (opcode << 18u) | (returns ? 1u << 16u : 0u) | (data << 6u) | (base >> 1u), 0xfa000000u | offset});
    };
    const std::uint32_t atomicBase = descriptor ? BufferAtomicBase : AddressAtomicBase;
    const std::uint32_t storeBase = descriptor ? BufferStoreBase : AddressStoreBase;
    const std::uint32_t firstOperation = std::min(program * OperationsPerProgram, Operations);
    for (std::uint32_t op = firstOperation; op < std::min(firstOperation + OperationsPerProgram, Operations); ++op) {
        if (op % 2u != 0u && !Int64Atomics) continue;
        const std::uint32_t opcode = atomicBase + op / 2u + (op % 2u) * EncodingX2;
        smem(BufferLoadDwordx4, 16u, 4u, op * 16u);
        smem(BufferLoadDwordx4, 20u, 4u, op * 16u);
        emit({0xbf8cc07fu});
        smem(opcode, 16u, 0u, op * SlotBytes, true);
        smem(opcode, 20u, 0u, op * SlotBytes + UnreturnedDistance);
        emit({0xbf8cc07fu});
        for (std::uint32_t index = 0; index < 8u; ++index) emit({0x7e000200u | ((10u + index) << 17u) | (16u + index)});
        emit({0xe0780000u | (ResultArea + op * SlotBytes), 0x80010a00u, 0xe0780000u | (ResultArea + op * SlotBytes + 16u), 0x80010e00u});
    }
    if (program == StoreProgram) {
        for (std::uint32_t index = 0; index < StoreValues.size(); ++index) emit({0xbe8003ffu | ((24u + index) << 16u), StoreValues[index]});
        for (std::uint32_t index = 0; index < VccValues.size(); ++index) emit({0xbe8003ffu | ((VccLo + index) << 16u), VccValues[index]});
        smem(storeBase, 24u, 0u, StoreArea);
        smem(storeBase + 1u, 24u, 0u, StoreArea + 0x08u);
        smem(storeBase + 2u, 24u, 0u, StoreArea + 0x10u);
        smem(storeBase, VccLo, 0u, StoreArea + 0x24u);
        smem(storeBase + 1u, VccLo, 0u, StoreArea + 0x28u);
    }
    emit({0xf4840000u, 0x00000000u, 0xbf810000u});
    return {code.data(), at};
}

std::uint64_t Apply(std::uint32_t operation, bool wide, std::uint64_t memory, std::uint64_t data, std::uint64_t compare) {
    const auto extend = [wide](std::uint64_t value) { return wide ? static_cast<std::int64_t>(value) : static_cast<std::int64_t>(static_cast<std::int32_t>(value)); };
    switch (operation) {
    case 0u: return data;
    case CompareSwap: return memory == compare ? data : memory;
    case 2u: return memory + data;
    case 3u: return memory - data;
    case 4u: return extend(data) < extend(memory) ? data : memory;
    case 5u: return std::min(memory, data);
    case 6u: return extend(data) > extend(memory) ? data : memory;
    case 7u: return std::max(memory, data);
    case 8u: return memory & data;
    case 9u: return memory | data;
    case 10u: return memory ^ data;
    case 11u: return memory >= data ? 0u : memory + 1u;
    default: return memory == 0u || memory > data ? data : memory - 1u;
    }
}

std::uint64_t Truncate(std::uint64_t value, bool wide) {
    return wide ? value : value & 0xffffffffu;
}

void Write(std::uint8_t* target, std::uint64_t value) {
    std::memcpy(target, &value, sizeof(value));
}

std::uint64_t Read(const std::uint8_t* source) {
    std::uint64_t value = 0;
    std::memcpy(&value, source, sizeof(value));
    return value;
}

std::uint64_t ExchangeValue(std::uint32_t word) {
    return Exchange[word] | (static_cast<std::uint64_t>(Exchange[word + 1u]) << 32u);
}

void Run(AgcDriver::VulkanDevice& device, std::uint8_t* target, bool descriptor, const Operands& operands) {
    std::memset(target, 0, TargetBytes);
    Exchange.fill(0u);
    for (std::uint32_t op = 0; op < Operations; ++op) {
        const bool wide = op % 2u != 0u;
        Write(target + op * SlotBytes, operands.memory);
        Write(target + op * SlotBytes + UnreturnedDistance, operands.memory);
        std::uint32_t* input = &Exchange[op * 4u];
        input[0] = static_cast<std::uint32_t>(operands.data);
        input[1] = static_cast<std::uint32_t>(wide ? operands.data >> 32u : operands.compare);
        input[2] = static_cast<std::uint32_t>(operands.compare);
        input[3] = static_cast<std::uint32_t>(operands.compare >> 32u);
    }
    const auto address = reinterpret_cast<std::uintptr_t>(target);
    const auto exchange = BufferDescriptor(Exchange.data(), static_cast<std::uint32_t>(Exchange.size() * 4u));
    std::vector<std::uint32_t> userData{static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u), 0u, 0u};
    if (descriptor) {
        const auto words = BufferDescriptor(target, TargetBytes);
        std::copy(words.begin(), words.end(), userData.begin());
    }
    userData.insert(userData.end(), exchange.begin(), exchange.end());
    for (std::uint32_t program = 0; program < Programs; ++program) {
        const auto code = BuildCode(descriptor, program);
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
        const ShaderRecompiler::ShaderComputeStageInfo compute{{1, 1, 1}, 0u, {false, false, false}, false, 1};
        ShaderRecompiler::RecompileRequest request{
            {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
            {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
            device.Target(),
            {0, 0, 0, 128}
        };
        request.useCache = false;
        device.Dispatch(ShaderRecompiler::Recompile(request), 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
        device.WaitIdle();
    }
}

void Check(const std::uint8_t* target, const std::string& form, const Operands& operands) {
    for (std::uint32_t op = 0; op < Operations; ++op) {
        const bool wide = op % 2u != 0u;
        if (wide && !Int64Atomics) continue;
        const std::uint32_t operation = op / 2u;
        const std::string name = form + "atomic_" + Names[operation] + (wide ? "_x2" : "") + " of " + Hex64(operands.memory) + " with " + Hex64(operands.data);
        const std::uint64_t before = Truncate(operands.memory, wide);
        const std::uint64_t data = Truncate(operands.data, wide);
        const std::uint64_t applied = Truncate(Apply(operation, wide, before, data, Truncate(operands.compare, wide)), wide);
        const std::uint64_t expected = wide ? applied : (operands.memory & 0xffffffff00000000ull) | applied;
        for (const std::uint32_t distance : {0u, UnreturnedDistance}) {
            const std::uint64_t actual = Read(target + op * SlotBytes + distance);
            Require(actual == expected, name + (distance == 0u ? " glc" : "") + " left " + Hex64(actual) + ", expected " + Hex64(expected));
        }
        const std::uint32_t result = (ResultArea + op * SlotBytes) / 4u;
        const std::uint64_t returned = Truncate(ExchangeValue(result), wide);
        Require(returned == before, name + " glc returned " + Hex64(returned) + ", expected " + Hex64(before));
        for (std::uint32_t word = 0; word < 4u; ++word) {
            Require(Exchange[result + 4u + word] == Exchange[op * 4u + word], name + " without glc changed data register " + std::to_string(word));
        }
    }
    std::array<std::uint32_t, StoreBytes / 4u> stored{};
    std::memcpy(stored.data(), target + StoreArea, StoreBytes);
    const std::array<std::uint32_t, StoreBytes / 4u> expected{
        StoreValues[0], 0u, StoreValues[0], StoreValues[1], StoreValues[0], StoreValues[1], StoreValues[2], StoreValues[3],
        0u, VccValues[0], VccValues[0], VccValues[1], 0u, 0u, 0u, 0u,
    };
    for (std::uint32_t word = 0; word < expected.size(); ++word) {
        Require(stored[word] == expected[word], form + "store: dword " + std::to_string(word) + " is " + Hex(stored[word]) + ", expected " + Hex(expected[word]));
    }
}

}

int main() {
    try {
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        Int64Atomics = TargetHasCapability(device->Target(), spv::CapabilityInt64Atomics);
        GuestBlock guest;
        for (const auto& operands : Cases) {
            Run(*device, guest.Data(), true, operands);
            Check(guest.Data(), "s_buffer_", operands);
            Run(*device, guest.Data(), false, operands);
            Check(guest.Data(), "s_", operands);
        }
        if (!Int64Atomics) std::puts("skipped the _x2 atomics, the device has no shaderBufferInt64Atomics");
        std::puts("scalar memory form tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
