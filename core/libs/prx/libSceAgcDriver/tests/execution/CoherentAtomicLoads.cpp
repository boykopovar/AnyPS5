#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t MaxTickets = 1024;
constexpr std::uint32_t SingleByteTickets = 192;

alignas(256) constexpr std::array<std::uint32_t, 34> Code{
    0x360000bfu, 0xbefe0481u, 0x7e020281u, 0xe0c84000u, 0x80000100u, 0xbf8c3f70u, 0xd7600004u, 0x00010101u, 0xbefe04c1u,
    0x4a3a0004u, 0x4e3a3ac0u, 0xd4830008u, 0x00023a80u, 0x7e3c0281u, 0xbefe0408u, 0xbf880002u, 0xe030e004u,
    0x80001e1du, 0xbefe04c1u, 0xbf8c3f70u, 0x7d843c80u, 0xbf13806au, 0xbf85fff7u, 0xd7600005u, 0x00017f1eu, 0x7e060205u, 0x4a060681u, 0xbefe0481u,
    0x7e040204u, 0x4a040481u, 0xe0706000u, 0x80000302u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 40> FormattedCode{
    0x360000bfu, 0xbefe0481u, 0x7e020281u, 0xe0c84000u, 0x80000100u, 0xbf8c3f70u, 0xd7600004u, 0x00010101u, 0xbefe04c1u,
    0x7e0e02ffu, MaxTickets + 1u, 0xe000e000u, 0x80000607u, 0xbf8c3f70u,
    0x4a3a0004u, 0x4e3a3ac0u, 0xd4830008u, 0x00023a80u, 0x7e3c0281u, 0xbefe0408u, 0xbf880002u, 0xe000e004u,
    0x80001e1du, 0xbefe04c1u, 0xbf8c3f70u, 0x7d843c80u, 0xbf13806au, 0xbf85fff7u, 0xd7600005u, 0x00017f1eu, 0x7e060205u, 0x4a060681u, 0x4a060706u, 0xbefe0481u,
    0x7e040204u, 0x4a040481u, 0xe0706000u, 0x80000302u, 0xbf810000u,
};
alignas(256) constexpr std::array<std::uint32_t, 35> AddressedHalfwordCode{
    0xbe8c0404u, 0x360000bfu, 0xbefe0481u, 0x7e020281u, 0xe0c84000u, 0x80000100u, 0xbf8c3f70u, 0xd7600004u, 0x00010101u, 0xbefe04c1u,
    0x4a3a0004u, 0x4e3a3ac0u, 0x343e3a82u, 0xd4830008u, 0x00023a80u, 0x7e3c0281u, 0xbefe0408u, 0xbf880002u, 0xdc299004u,
    0x1e0c001fu, 0xbefe04c1u, 0xbf8c3f70u, 0x7d843c80u, 0xbf13806au, 0xbf85fff7u, 0xd7600005u, 0x00017f1eu, 0x7e060205u, 0x4a060681u, 0xbefe0481u,
    0x7e040204u, 0x4a040481u, 0xe0706000u, 0x80000302u, 0xbf810000u,
};
alignas(256) std::array<std::uint32_t, MaxTickets + 2> Flags{};

struct WaitingProgram {
    const char* name;
    std::span<const std::uint32_t> code;
    bool loadsOutsideLoop;
    std::uint32_t tickets;
};

constexpr std::array<WaitingProgram, 2> Programs{{{"dword loads", Code, false, MaxTickets}, {"formatted loads", FormattedCode, true, MaxTickets}}};
constexpr WaitingProgram AddressedProgram{"halfword loads through a guest address", AddressedHalfwordCode, false, SingleByteTickets};

std::array<std::uint32_t, 4> FlagsDescriptor() {
    const auto address = reinterpret_cast<std::uintptr_t>(Flags.data());
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu) | (4u << 16u), static_cast<std::uint32_t>(Flags.size()), 0x10014204u};
}

std::array<std::uint32_t, 6> WaitUserData() {
    const auto descriptor = FlagsDescriptor();
    const auto address = reinterpret_cast<std::uintptr_t>(Flags.data());
    return {descriptor[0], descriptor[1], descriptor[2], descriptor[3], static_cast<std::uint32_t>(address), static_cast<std::uint32_t>(address >> 32u)};
}

struct AddressedCase {
    const char* name;
    std::span<const std::uint32_t> code;
    bool inLoop;
    bool runtimeDescriptors = false;
};

std::size_t ReachableBarriers(std::span<const std::uint32_t> spirv) {
    struct Function {
        std::size_t barriers = 0;
        std::vector<std::uint32_t> callees;
    };
    std::unordered_map<std::uint32_t, Function> functions;
    std::uint32_t entry = 0;
    Function* current = nullptr;
    for (std::size_t cursor = 5; cursor < spirv.size();) {
        const auto length = spirv[cursor] >> 16u;
        Require(length != 0 && length <= spirv.size() - cursor, "coherent addressed loads: truncated SPIR-V instruction");
        const auto op = spirv[cursor] & 0xffffu;
        if (op == spv::OpEntryPoint) entry = spirv[cursor + 2];
        if (op == spv::OpFunction) current = &functions[spirv[cursor + 2]];
        if (op == spv::OpMemoryBarrier && current != nullptr) ++current->barriers;
        if (op == spv::OpFunctionCall && current != nullptr) current->callees.push_back(spirv[cursor + 3]);
        cursor += length;
    }
    Require(functions.contains(entry), "coherent addressed loads: the entry point has no function");
    std::vector<std::uint32_t> pending{entry};
    std::unordered_set<std::uint32_t> seen{entry};
    std::size_t barriers = 0;
    while (!pending.empty()) {
        const auto& function = functions.at(pending.back());
        pending.pop_back();
        barriers += function.barriers;
        for (const auto callee : function.callees) {
            if (seen.insert(callee).second) pending.push_back(callee);
        }
    }
    return barriers;
}

void CheckAddressedLoads(AgcDriver::VulkanDevice& device) {
    alignas(256) static const auto dwordLoop = [] {
        auto code = AddressedHalfwordCode;
        code[18] = 0xdc319004u;
        return code;
    }();
    alignas(256) static constexpr std::array<std::uint32_t, 11> dwordOnce{
        0xbe8c0404u, 0x360000bfu, 0x343e0082u, 0xdc319000u, 0x1e0c001fu, 0xbf8c3f70u, 0x7e040300u, 0x7e06031eu, 0xe0706000u, 0x80000302u, 0xbf810000u,
    };
    alignas(256) static constexpr std::array<std::uint32_t, 11> halfwordOnce{
        0xbe8c0404u, 0x360000bfu, 0x343e0082u, 0xdc299000u, 0x1e0c001fu, 0xbf8c3f70u, 0x7e040300u, 0x7e06031eu, 0xe0706000u, 0x80000302u, 0xbf810000u,
    };
    const std::array<AddressedCase, 5> cases{{{"halfword in a loop", AddressedHalfwordCode, true}, {"dword in a loop", dwordLoop, true}, {"halfword outside loops", halfwordOnce, false}, {"dword outside loops", dwordOnce, false}, {"formatted in a loop after one outside it", FormattedCode, true, true}}};
    const auto registers = WaitUserData();
    const std::vector<std::uint32_t> userData(registers.begin(), registers.end());
    const ShaderRecompiler::ShaderComputeStageInfo compute{{64, 1, 1}, 0, {false, false, false}, false, 1};
    for (const auto& item : cases) {
        const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(item.code.data()), std::as_bytes(item.code)}}};
        std::array<std::size_t, 2> reachable{};
        for (const bool barriers : {false, true}) {
            ShaderRecompiler::RecompileRequest request{
                {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(item.code.data()), item.code, 0, {}},
                {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
                device.Target(),
                {0, 0, 0, 128}
            };
            request.useCache = false;
            request.target.coherentLoopLoadBarriers = barriers;
            request.target.runtimeBufferDescriptors = item.runtimeDescriptors;
            const auto result = ShaderRecompiler::Recompile(request);
            reachable[barriers] = ReachableBarriers(result.spirv.Words());
        }
        Require(item.inLoop ? reachable[1] > reachable[0] : reachable[1] == reachable[0], std::string("coherent addressed loads: ") + item.name + (item.inLoop ? " has no barrier" : " has a barrier it does not need"));
    }
}

void CheckLoads(AgcDriver::VulkanDevice& device, const WaitingProgram& program, bool atomic, bool barriers) {
    const auto descriptor = FlagsDescriptor();
    const std::vector<std::uint32_t> userData(descriptor.begin(), descriptor.end());
    const auto code = program.code;
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{64, 1, 1}, 0, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {64, 0, userData, compute, std::nullopt, std::nullopt, memory},
        device.Target(),
        {0, 0, 0, 128}
    };
    request.useCache = false;
    const auto result = ShaderRecompiler::Recompile(request);
    const auto spirv = result.spirv.Words();
    std::size_t atomicLoads = 0;
    std::size_t volatileLoads = 0;
    std::size_t orderedLoads = 0;
    bool afterBarrier = false;
    for (std::size_t cursor = 5; cursor < spirv.size();) {
        const auto length = spirv[cursor] >> 16u;
        Require(length != 0 && length <= spirv.size() - cursor, "coherent atomic loads: truncated SPIR-V instruction");
        const auto op = spirv[cursor] & 0xffffu;
        if (op == spv::OpAtomicLoad) ++atomicLoads;
        if (op == spv::OpLoad && length > 4u && (spirv[cursor + 4] & spv::MemoryAccessVolatileMask) != 0u) {
            ++volatileLoads;
            if (afterBarrier) ++orderedLoads;
        }
        afterBarrier = op == spv::OpMemoryBarrier;
        cursor += length;
    }
    if (atomic) {
        Require(volatileLoads == 0u, "coherent atomic loads: a glc buffer load is still a volatile load");
        Require(atomicLoads >= 1u, "coherent atomic loads: the glc flag load in the waiting loop is not an atomic load");
    } else {
        Require(volatileLoads >= 1u, "coherent atomic loads: the glc flag load in the waiting loop is not a volatile load without APS5_COHERENT_ATOMIC_LOADS");
        Require((orderedLoads != 0u) == barriers, barriers ? "coherent atomic loads: the glc flag load in the waiting loop has no barrier before it" : "coherent atomic loads: the glc flag load has a barrier the target does not ask for");
        if (barriers && program.loadsOutsideLoop) Require(volatileLoads == 2u * orderedLoads, "coherent atomic loads: a glc formatted load outside the waiting loop shares its barrier");
    }
}

void Dispatch(std::span<const std::uint32_t> code, std::uint32_t groups, std::uint32_t waves) {
    const auto data = WaitUserData();
    const auto program = reinterpret_cast<std::uintptr_t>(code.data());
    std::vector<std::uint32_t> words{
        0xc0037600u, 0x207, waves * 64u, 1, 1,
        0xc0027600u, 0x20c, static_cast<std::uint32_t>(program >> 8u), static_cast<std::uint32_t>(program >> 40u),
        0xc0017600u, 0x213, (6u << 1u) | (1u << 7u),
        0xc0067600u, 0x240, data[0], data[1], data[2], data[3], data[4], data[5],
        0xc0031500u, groups, 1, 1, 0x41u,
    };
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Submit(&packet, 0);
    AgcDriverWaitIdle_nid_postfix();
    AgcDriver::GuestMemory::FlushGpuWrites(reinterpret_cast<std::uintptr_t>(Flags.data()), sizeof(Flags));
}

}

int main() {
    try {
        const bool atomic = std::getenv("APS5_COHERENT_ATOMIC_LOADS") != nullptr;
        bool waits = atomic;
        bool loopBarriers = false;
        {
            const auto device = OpenVulkanTestDevice();
            if (!device) return VulkanTestSkipped;
            if (SkipWithoutSharedMemoryStores()) return VulkanTestSkipped;
            loopBarriers = device->Target().coherentLoopLoadBarriers;
            const bool barriers = !atomic && loopBarriers;
            CheckAddressedLoads(*device);
            waits = atomic || barriers;
            if (waits && SkipOnLlvmpipe(*device, "the waiting dispatch with coherent atomic loads never finishes (recorded batch still running on the GPU after 10 s)")) return VulkanTestSkipped;
            for (const auto& program : Programs) CheckLoads(*device, program, atomic, barriers);
        }
        if (!waits) {
            AgcDriverShutdown_nid_postfix();
            std::puts("coherent atomic loads tests passed (volatile loads; the waiting dispatch runs only with atomic loads or barriers)");
            return 0;
        }
        std::vector<WaitingProgram> programs(Programs.begin(), Programs.end());
        if (loopBarriers) programs.push_back(AddressedProgram);
        for (const auto& program : programs) for (const std::uint32_t waves : {1u, 4u}) {
            for (const std::uint32_t tickets : {64u, program.tickets}) {
                const auto name = std::string("coherent atomic loads: ") + program.name + ", " + std::to_string(tickets) + " tickets, " + std::to_string(waves) + " waves per group: ";
                Flags.fill(0u);
                Dispatch(program.code, tickets / waves, waves);
                Require(Flags[0] == tickets, name + std::to_string(Flags[0]) + " taken");
                for (std::uint32_t ticket = 0; ticket < tickets; ++ticket) {
                    Require(Flags[ticket + 1u] == ticket + 2u, name + "ticket " + std::to_string(ticket) + " published " + std::to_string(Flags[ticket + 1u]) + ", expected its predecessor's value plus one");
                }
            }
        }
        AgcDriverShutdown_nid_postfix();
        std::puts("coherent atomic loads tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        AgcDriverShutdown_nid_postfix();
        return 1;
    }
}
