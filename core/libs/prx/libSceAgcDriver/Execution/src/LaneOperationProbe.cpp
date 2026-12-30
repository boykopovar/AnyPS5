#include "prx/libSceAgcDriver/Execution/include/LaneOperationProbe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <exception>
#include <span>
#include <utility>
#include <vector>

namespace AgcDriver {
namespace {

using ShaderRecompiler::ShaderStage;

constexpr std::uint32_t MaxLanes = 64;
constexpr std::uint32_t InputRows = 3;
constexpr std::uint32_t ResultRows = 16;
constexpr std::uint32_t CounterRow = 15;
constexpr std::uint32_t LdsDwords = 256;
constexpr std::uint32_t CounterStart = 0x1000;
constexpr std::uint32_t AppendStart = 1000;
constexpr std::uint32_t Untouched = 0x5eed0001u;
constexpr std::size_t NamedMismatches = 4;
alignas(256) std::array<std::uint32_t, MaxLanes * InputRows> Input{};
alignas(256) std::array<std::uint32_t, MaxLanes * ResultRows> Output{};

alignas(256) constexpr std::array<std::uint32_t, 68> Straight32Code{
    0xbe94037eu, 0x34020082u, 0x160a0083u, 0x4a0a0affu, 0x00000100u, 0xe0301000u, 0x80000201u, 0xe0300004u, 0x80000600u, 0xbf8c3f70u,
    0x7e100505u, 0x7e260506u, 0xbefe03ffu, 0xffff0000u, 0x7e120502u, 0xbefe03a0u, 0x7e140502u, 0xbefe03ffu, 0x80000000u, 0x7e160505u,
    0xbefe0380u, 0x7e180502u, 0xbefe03c8u, 0x7e1a0502u, 0x7e1c0502u, 0x7e1e0502u, 0x7e200500u, 0x7e300501u, 0xbefe0314u, 0x810d0e0du,
    0x810d0f0du, 0xd7600011u, 0x00011b02u, 0xd7600012u, 0x00002102u, 0x7e3c0208u, 0xe0701000u, 0x80011e01u, 0x7e3c0209u, 0xe0701100u,
    0x80011e01u, 0x7e3c020au, 0xe0701200u, 0x80011e01u, 0x7e3c020bu, 0xe0701300u, 0x80011e01u, 0x7e3c020cu, 0xe0701400u, 0x80011e01u,
    0x7e3c020du, 0xe0701500u, 0x80011e01u, 0x7e3c0211u, 0xe0701600u, 0x80011e01u, 0xe0300000u, 0x18000700u, 0xbf8c3f70u, 0x7e3c0212u,
    0xe0701700u, 0x80011e01u, 0x7e3c0213u, 0xe0701800u, 0x80011e01u, 0xe0701900u, 0x80010701u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 71> Straight64Code{
    0xbe94047eu, 0x34020082u, 0x160a0083u, 0x4a0a0affu, 0x00000100u, 0xe0301000u, 0x80000201u, 0xe0300004u, 0x80000600u, 0xbf8c3f70u,
    0x7e100505u, 0x7e260506u, 0xbefe0380u, 0xbeff03c1u, 0x7e120502u, 0xbefe0380u, 0xbeff03a0u, 0x7e140502u, 0xbefe0380u, 0xbeff03ffu,
    0x80000000u, 0x7e160505u, 0xbefe0480u, 0x7e180502u, 0xbefe03c8u, 0xbeff03c1u, 0x7e1a0502u, 0x7e1c0502u, 0x7e1e0502u, 0x7e200500u,
    0x7e300501u, 0xbefe0414u, 0x810d0e0du, 0x810d0f0du, 0xd7600011u, 0x00015b02u, 0xd7600012u, 0x00002102u, 0x7e3c0208u, 0xe0701000u,
    0x80011e01u, 0x7e3c0209u, 0xe0701100u, 0x80011e01u, 0x7e3c020au, 0xe0701200u, 0x80011e01u, 0x7e3c020bu, 0xe0701300u, 0x80011e01u,
    0x7e3c020cu, 0xe0701400u, 0x80011e01u, 0x7e3c020du, 0xe0701500u, 0x80011e01u, 0x7e3c0211u, 0xe0701600u, 0x80011e01u, 0xe0300000u,
    0x18000700u, 0xbf8c3f70u, 0x7e3c0212u, 0xe0701700u, 0x80011e01u, 0x7e3c0213u, 0xe0701800u, 0x80011e01u, 0xe0701900u, 0x80010701u,
    0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 68> Flow32Code{
    0xbe94037eu, 0x34020082u, 0xe0301000u, 0x80000201u, 0xe0301100u, 0x80000301u, 0xe0301200u, 0x80000401u, 0x7e1002ffu, 0x5eed0001u,
    0x7e1a02ffu, 0x5eed0001u, 0x7e1802c1u, 0xbe890380u, 0xbf8c3f70u, 0xbf0aff09u, 0x00000800u, 0xbf840008u, 0x7e100503u, 0x7e0e0209u,
    0x7d840608u, 0xbe963c6au, 0x4a0c0e08u, 0xb7890100u, 0x897e167eu, 0xbf89fff5u, 0xbefe0314u, 0x7d82008au, 0xbe963c6au, 0xbf880002u,
    0x7e140502u, 0x7e10020au, 0xbefe0314u, 0x7e127504u, 0x7d8a12c1u, 0xbe963c6au, 0xbe98037eu, 0x7e160509u, 0xbe8c137eu, 0xd760000du,
    0x00001902u, 0xbe8e0f7eu, 0xd765000au, 0x0001007eu, 0x7d841480u, 0xbe9a3c6au, 0xbf880003u, 0x7e18020eu, 0xe0c84f00u, 0x80010c00u,
    0xbf8c3f70u, 0xbefe0318u, 0x7e1e050cu, 0x4a1a140fu, 0xbefe0314u, 0xe0701000u, 0x80010601u, 0xe0701100u, 0x80010801u, 0x7e3c020bu,
    0xe0701200u, 0x80011e01u, 0x7e3c020du, 0xe0701300u, 0x80011e01u, 0xe0701400u, 0x80010d01u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 70> Flow64Code{
    0xbe94047eu, 0x34020082u, 0xe0301000u, 0x80000201u, 0xe0301100u, 0x80000301u, 0xe0301200u, 0x80000401u, 0x7e1002ffu, 0x5eed0001u,
    0x7e1a02ffu, 0x5eed0001u, 0x7e1802c1u, 0xbe890380u, 0xbf8c3f70u, 0xbf0aff09u, 0x00000800u, 0xbf840008u, 0x7e100503u, 0x7e0e0209u,
    0x7d840608u, 0xbe96246au, 0x4a0c0e08u, 0xb7890100u, 0x89fe167eu, 0xbf89fff5u, 0xbefe0414u, 0x7d82008au, 0xbe96246au, 0xbf880002u,
    0x7e140502u, 0x7e10020au, 0xbefe0414u, 0x7e127504u, 0x7d8a12c1u, 0xbe96246au, 0xbe98047eu, 0x7e160509u, 0xbe8c147eu, 0xd760000du,
    0x00001902u, 0xbe8e107eu, 0xd765000au, 0x0001007eu, 0xd766000au, 0x0002147fu, 0x7d841480u, 0xbe9a246au, 0xbf880003u, 0x7e18020eu,
    0xe0c84f00u, 0x80010c00u, 0xbf8c3f70u, 0xbefe0418u, 0x7e1e050cu, 0x4a1a140fu, 0xbefe0414u, 0xe0701000u, 0x80010601u, 0xe0701100u,
    0x80010801u, 0x7e3c020bu, 0xe0701200u, 0x80011e01u, 0x7e3c020du, 0xe0701300u, 0x80011e01u, 0xe0701400u, 0x80010d01u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 56> Share32Code{
    0xbe94037eu, 0x34020082u, 0x7e060280u, 0x7e0802ffu, 0x000003e8u, 0x7e1602ffu, 0x5eed0001u, 0x7e1802ffu, 0x5eed0001u, 0xbefc03c1u,
    0xbefe0381u, 0xd8340010u, 0x00000403u, 0xbefe0314u, 0xbf8cc07fu, 0xd8f80010u, 0x0a000000u, 0xbefe03ffu, 0xffff0000u, 0xd8f80010u,
    0x0b000000u, 0xbefe03a0u, 0xd8f40010u, 0x0c000000u, 0xbefe0314u, 0xbf8cc07fu, 0xd8d80010u, 0x0d000003u, 0xe0301000u, 0x80000501u,
    0xbf8c0070u, 0x4a0a0afau, 0xff016105u, 0x4a0a0afau, 0xff016305u, 0x4a0a0afau, 0xff016705u, 0x4a0a0afau, 0xff016f05u, 0xd7780006u,
    0x03058305u, 0x4a0a0d05u, 0xd7600008u, 0x00010105u, 0xe0701000u, 0x80010a01u, 0xe0701100u, 0x80010b01u, 0xe0701200u, 0x80010c01u,
    0xe0701300u, 0x80010d01u, 0x7e3c0208u, 0xe0701400u, 0x80011e01u, 0xbf810000u,
};

alignas(256) constexpr std::array<std::uint32_t, 61> Share64Code{
    0xbe94047eu, 0x34020082u, 0x7e060280u, 0x7e0802ffu, 0x000003e8u, 0x7e1602ffu, 0x5eed0001u, 0x7e1802ffu, 0x5eed0001u, 0xbefc03c1u,
    0xbefe0381u, 0xbeff0380u, 0xd8340010u, 0x00000403u, 0xbefe0414u, 0xbf8cc07fu, 0xd8f80010u, 0x0a000000u, 0xbefe0380u, 0xbeff03c1u,
    0xd8f80010u, 0x0b000000u, 0xbefe0380u, 0xbeff03a0u, 0xd8f40010u, 0x0c000000u, 0xbefe0414u, 0xbf8cc07fu, 0xd8d80010u, 0x0d000003u,
    0xe0301000u, 0x80000501u, 0xbf8c0070u, 0x4a0a0afau, 0xff016105u, 0x4a0a0afau, 0xff016305u, 0x4a0a0afau, 0xff016705u, 0x4a0a0afau,
    0xff016f05u, 0xd7780006u, 0x03058305u, 0x4a0a0d05u, 0xd7600008u, 0x00010105u, 0xd7600009u, 0x00014105u, 0x81080908u, 0xe0701000u,
    0x80010a01u, 0xe0701100u, 0x80010b01u, 0xe0701200u, 0x80010c01u, 0xe0701300u, 0x80010d01u, 0x7e3c0208u, 0xe0701400u, 0x80011e01u,
    0xbf810000u,
};

constexpr std::uint32_t Loaded(std::uint32_t lane) {
    return 0x51000000u + lane * 0x00010203u;
}

constexpr std::uint32_t Key(std::uint32_t lane) {
    return 0xc0de0000u + lane * 7u % 5u;
}

constexpr bool Searched(std::uint32_t lane) {
    return lane % 4u == 3u;
}

constexpr std::uint32_t InLastRows(std::uint32_t lane, std::uint32_t wave) {
    return lane + wave - 32u;
}

struct Form {
    const char* name;
    std::uint32_t (*expected)(std::uint32_t lane, std::uint32_t wave);
};

struct Program {
    std::span<const std::uint32_t> wave32;
    std::span<const std::uint32_t> wave64;
    std::span<const Form> forms;
    bool branches;
};

constexpr auto StraightForms = std::to_array<Form>({
    {"v_readfirstlane with all lanes", [](std::uint32_t, std::uint32_t) { return 0x100u; }},
    {"v_readfirstlane with the upper half", [](std::uint32_t, std::uint32_t wave) { return Loaded(wave / 2u); }},
    {"v_readfirstlane with one lane", [](std::uint32_t, std::uint32_t wave) { return Loaded(InLastRows(5u, wave)); }},
    {"v_readfirstlane with the last lane", [](std::uint32_t, std::uint32_t wave) { return 0x100u + 3u * (wave - 1u); }},
    {"v_readfirstlane with no lane", [](std::uint32_t, std::uint32_t) { return Loaded(0u); }},
    {"v_readfirstlane three times in a row", [](std::uint32_t, std::uint32_t) { return 3u * Loaded(3u); }},
    {"v_readlane of a fixed lane", [](std::uint32_t, std::uint32_t wave) { return Loaded(InLastRows(13u, wave)); }},
    {"v_readlane of a lane from v_readfirstlane", [](std::uint32_t, std::uint32_t) { return Loaded(3u); }},
    {"v_readfirstlane of a value all lanes share", [](std::uint32_t, std::uint32_t) { return Loaded(1u); }},
    {"a load at an offset from v_readfirstlane", [](std::uint32_t, std::uint32_t) { return Loaded(3u); }}
});

constexpr auto FlowForms = std::to_array<Form>({
    {"v_readfirstlane in a waterfall loop", [](std::uint32_t lane, std::uint32_t) { return Key(lane) + 0x100u * (lane % 5u); }},
    {"v_readfirstlane behind a branch", [](std::uint32_t lane, std::uint32_t) { return lane > 10u ? Loaded(11u) : Untouched; }},
    {"v_readfirstlane of a bit search", [](std::uint32_t, std::uint32_t) { return 9u; }},
    {"v_readlane of a searched lane", [](std::uint32_t, std::uint32_t) { return Loaded(3u); }},
    {"v_readfirstlane of a counter one lane raised", [](std::uint32_t lane, std::uint32_t) { return Searched(lane) ? CounterStart + lane / 4u : Untouched; }}
});

constexpr auto SharedForms = std::to_array<Form>({
    {"ds_append with all lanes", [](std::uint32_t, std::uint32_t) { return AppendStart; }},
    {"ds_append with the upper half", [](std::uint32_t lane, std::uint32_t wave) { return lane >= wave / 2u ? AppendStart + wave : Untouched; }},
    {"ds_consume with one lane", [](std::uint32_t lane, std::uint32_t wave) { return lane == InLastRows(5u, wave) ? AppendStart + wave * 3u / 2u : Untouched; }},
    {"the counter of ds_append and ds_consume", [](std::uint32_t, std::uint32_t wave) { return AppendStart + wave * 3u / 2u - 1u; }},
    {"a sum with DPP", [](std::uint32_t, std::uint32_t wave) { return wave * Loaded(0u) + (Loaded(1u) - Loaded(0u)) * (wave * (wave - 1u) / 2u); }}
});

constexpr std::array<Program, 3> Programs{{{Straight32Code, Straight64Code, StraightForms, false}, {Flow32Code, Flow64Code, FlowForms, true}, {Share32Code, Share64Code, SharedForms, false}}};

std::array<std::uint32_t, 4> BufferDescriptor(const void* data, std::uint32_t bytes) {
    const auto address = reinterpret_cast<std::uintptr_t>(data);
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), bytes, 0x31016facu};
}

ShaderRecompiler::RecompileResult Prepare(const ShaderRecompiler::SpirvTarget& target, std::span<const std::uint32_t> code, std::uint32_t wave) {
    for (std::uint32_t lane = 0; lane < MaxLanes; ++lane) {
        Input[lane] = Loaded(lane);
        Input[MaxLanes + lane] = Key(lane);
        Input[2u * MaxLanes + lane] = Searched(lane) ? 1u << (lane / 4u + 9u) : 0u;
    }
    Output.fill(0xdeadbeefu);
    Output[CounterRow * MaxLanes] = CounterStart;
    std::vector<std::uint32_t> userData(8, 0u);
    const auto input = BufferDescriptor(Input.data(), static_cast<std::uint32_t>(sizeof(Input)));
    const auto output = BufferDescriptor(Output.data(), static_cast<std::uint32_t>(sizeof(Output)));
    std::copy(input.begin(), input.end(), userData.begin());
    std::copy(output.begin(), output.end(), userData.begin() + 4);
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{wave, 1, 1}, LdsDwords, {false, false, false}, false, 1};
    ShaderRecompiler::RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {wave, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.gcnGuestShaders = false;
    return ShaderRecompiler::Recompile(request);
}

void Compare(LaneOperationProbeResult& result, std::span<const Form> forms, std::uint32_t wave) {
    for (std::size_t row = 0; row < forms.size(); ++row) {
        ++result.compared;
        LaneOperationMismatch mismatch{"wave" + std::to_string(wave) + " " + forms[row].name, 0u, wave};
        for (std::uint32_t lane = 0; lane < wave; ++lane) {
            const auto expected = forms[row].expected(lane, wave);
            const auto actual = Output[row * MaxLanes + lane];
            if (actual == expected || mismatch.wrongLanes++ != 0u) continue;
            mismatch.lane = lane;
            mismatch.expected = expected;
            mismatch.actual = actual;
        }
        if (mismatch.wrongLanes != 0u) result.wrong.push_back(std::move(mismatch));
    }
}

}

LaneOperationProbeResult ProbeLaneOperations(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& wave32, const ShaderRecompiler::SpirvTarget& wave64) {
    LaneOperationProbeResult result;
    for (const std::uint32_t wave : {32u, 64u}) {
        const auto& target = wave == 32u ? wave32 : wave64;
        for (const auto& program : Programs) {
            const auto name = "wave" + std::to_string(wave) + " " + program.forms.front().name + " and " + std::to_string(program.forms.size() - 1u) + " more";
            if (program.branches && target.subgroupSize < 32u) {
                result.unchecked.push_back(name + ": lanes are exchanged behind a branch only in subgroups of 32 lanes or more");
                continue;
            }
            const auto code = wave == 32u ? program.wave32 : program.wave64;
            bool submitting = false;
            try {
                const auto shader = Prepare(target, code, wave);
                submitting = true;
                device.Dispatch(shader, 1, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
                device.WaitIdle();
                Compare(result, program.forms, wave);
            } catch (const std::exception& error) {
                result.incomplete = true;
                result.unchecked.push_back(name + ": " + error.what());
                if (!submitting) continue;
                result.unchecked.back() += ", and nothing after it";
                return result;
            }
        }
    }
    return result;
}

std::string DescribeLaneOperations(const LaneOperationProbeResult& result) {
    auto text = std::to_string(result.wrong.size()) + " of " + std::to_string(result.compared) + " lane operations return wrong results";
    const char* separator = ": ";
    for (const auto& mismatch : std::span(result.wrong).first(std::min(result.wrong.size(), NamedMismatches))) {
        char values[96];
        std::snprintf(values, sizeof(values), " (%u of %u lanes, lane %u got 0x%08x, expected 0x%08x)", mismatch.wrongLanes, mismatch.lanes, mismatch.lane, mismatch.actual, mismatch.expected);
        text += separator + mismatch.form + values;
        separator = ", ";
    }
    if (result.wrong.size() > NamedMismatches) text += " and " + std::to_string(result.wrong.size() - NamedMismatches) + " more";
    separator = "; not checked: ";
    for (const auto& reason : result.unchecked) {
        text += separator + reason;
        separator = ", ";
    }
    return text;
}

}
