#include "prx/libSceAgcDriver/Execution/include/NativeUnaryF32Probe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"

#include <array>
#include <bit>
#include <optional>
#include <span>
#include <utility>

namespace AgcDriver {
namespace {

using ShaderRecompiler::NativeUnaryF32;

constexpr std::array<std::uint32_t, 32> Thresholds{
    0x00000001u, 0x00400000u, 0x00800000u, 0x7f800000u, 0x7fc00000u, 0x7fc12345u, 0x7e800000u, 0x7f000000u,
    0x42fc0000u, 0x42fe0000u, 0x43000000u, 0x43150000u, 0x43160000u, 0x3e000000u, 0x3f600000u, 0x3f800000u,
    0x3f900000u, 0x32800000u, 0x33000000u, 0x3d000000u, 0x3f000000u, 0x3f3504f3u, 0x3fb504f3u, 0x40000000u,
    0x40490fdbu, 0x40800000u, 0x41200000u, 0x42c80000u, 0x4b000000u, 0x4b800000u, 0x1f800000u, 0x5f800000u,
};
constexpr std::array<std::uint32_t, 4> Significands{0u, 1u, 0x2aaaaau, 0x7fffffu};
constexpr std::uint32_t Neighbours = 4;
constexpr std::uint32_t Rows = 2u * (256u * Significands.size() + Neighbours * Thresholds.size());
constexpr std::uint32_t LaneThreads = 64;
static_assert(Rows % LaneThreads == 0u);

enum Vop1 : std::uint32_t { Move = 0x01u, Exp2 = 0x25u, Log2 = 0x27u, Rcp = 0x2au, Rsq = 0x2eu, Sqrt = 0x33u };

struct Step {
    std::uint32_t blamedFirst;
    std::uint32_t outer;
    std::uint32_t instruction;
};

constexpr std::uint32_t Results = 24;
constexpr std::uint32_t Bounded = 16;
constexpr std::uint32_t BoundedBits = 0x3fffffffu;
constexpr std::uint32_t Half = 0xf0u;
constexpr std::uint32_t LaneInput = 0x104u;
constexpr std::uint32_t UniformInput = 9u;
constexpr std::uint32_t LaneMagnitude = 0x105u;
constexpr std::uint32_t UniformMagnitude = 10u;
constexpr std::uint32_t LaneBounded = 0x106u;
constexpr std::uint32_t UniformBounded = 11u;

constexpr std::uint32_t Destination(std::uint32_t result) { return 10u + result; }
constexpr std::uint32_t Source(std::uint32_t result) { return 0x100u + Destination(result); }
constexpr std::uint32_t Unary(Vop1 opcode, std::uint32_t result, std::uint32_t source) { return 0x7e000000u | (Destination(result) << 17u) | (opcode << 9u) | source; }
constexpr std::uint32_t Multiply(std::uint32_t result, std::uint32_t source, std::uint32_t other) { return 0x10000000u | (Destination(result) << 17u) | (Destination(other) << 9u) | source; }

constexpr std::size_t StepCount = Results + 13u;

constexpr std::array<Step, StepCount> Steps(bool uniform) {
    const std::uint32_t input = uniform ? UniformInput : LaneInput;
    const std::uint32_t magnitude = uniform ? UniformMagnitude : LaneMagnitude;
    const std::uint32_t bounded = uniform ? UniformBounded : LaneBounded;
    return {{
        {NativeUnaryF32::Rcp, 0u, Unary(Rcp, 0, input)},
        {NativeUnaryF32::Rsq, 0u, Unary(Rsq, 1, input)},
        {NativeUnaryF32::Sqrt, 0u, Unary(Sqrt, 2, input)},
        {NativeUnaryF32::Exp2, 0u, Unary(Exp2, 3, input)},
        {NativeUnaryF32::Log2, 0u, Unary(Log2, 4, input)},
        {NativeUnaryF32::Rcp, 0u, Unary(Rcp, 5, Source(0))},
        {NativeUnaryF32::Sqrt, NativeUnaryF32::Rcp, Unary(Rcp, 6, Source(2))},
        {NativeUnaryF32::Rsq, NativeUnaryF32::Rcp, Unary(Rcp, 7, Source(1))},
        {NativeUnaryF32::Log2, NativeUnaryF32::Exp2, Unary(Exp2, 8, Source(4))},
        {NativeUnaryF32::Exp2, NativeUnaryF32::Log2, Unary(Log2, 9, Source(3))},
        {NativeUnaryF32::Sqrt, 0u, Multiply(10, Source(2), 2)},
        {NativeUnaryF32::Log2, NativeUnaryF32::Exp2, Multiply(11, Half, 4)},
        {NativeUnaryF32::Sqrt, NativeUnaryF32::Rcp, Unary(Sqrt, 12, magnitude)},
        {NativeUnaryF32::Sqrt, NativeUnaryF32::Rcp, Multiply(13, input, 2)},
        {NativeUnaryF32::Rsq, 0u, Multiply(14, input, 1)},
        {NativeUnaryF32::Rcp, NativeUnaryF32::Sqrt, Unary(Sqrt, 15, Source(0))},
        {NativeUnaryF32::Sqrt, 0u, Unary(Move, Bounded, bounded)},
        {NativeUnaryF32::Sqrt, NativeUnaryF32::Rcp, Unary(Sqrt, 17, Source(Bounded))},
        {NativeUnaryF32::Rcp, 0u, Unary(Rcp, 18, Source(Bounded))},
        {NativeUnaryF32::Rsq, NativeUnaryF32::Rcp, Unary(Rsq, 19, Source(Bounded))},
        {NativeUnaryF32::Rcp, NativeUnaryF32::Sqrt, Unary(Rcp, 20, Source(Bounded))},
        {NativeUnaryF32::Log2, NativeUnaryF32::Exp2, Unary(Log2, 21, Source(Bounded))},
        {NativeUnaryF32::Log2, NativeUnaryF32::Exp2, Unary(Log2, 22, Source(Bounded))},
        {NativeUnaryF32::Rsq, 0u, Unary(Rsq, 23, Source(Bounded))},
        {NativeUnaryF32::Log2, NativeUnaryF32::Exp2, Unary(Exp2, 11, Source(11))},
        {NativeUnaryF32::Sqrt, NativeUnaryF32::Rcp, Unary(Rcp, 12, Source(12))},
        {NativeUnaryF32::Sqrt, NativeUnaryF32::Rcp, Unary(Rcp, 13, Source(13))},
        {NativeUnaryF32::Sqrt, NativeUnaryF32::Rcp, Unary(Rcp, 17, Source(17))},
        {NativeUnaryF32::Rcp, 0u, Unary(Rcp, 18, Source(18))},
        {NativeUnaryF32::Rsq, NativeUnaryF32::Rcp, Unary(Rcp, 19, Source(19))},
        {NativeUnaryF32::Rcp, NativeUnaryF32::Sqrt, Unary(Sqrt, 20, Source(20))},
        {NativeUnaryF32::Log2, NativeUnaryF32::Exp2, Unary(Exp2, 21, Source(21))},
        {NativeUnaryF32::Log2, NativeUnaryF32::Exp2, Multiply(22, Half, 22)},
        {NativeUnaryF32::Log2, NativeUnaryF32::Exp2, Unary(Exp2, 22, Source(22))},
        {NativeUnaryF32::Rsq, 0u, Multiply(23, Source(Bounded), 23)},
        {NativeUnaryF32::Sqrt, 0u, Unary(Sqrt, Bounded, Source(Bounded))},
        {NativeUnaryF32::Sqrt, 0u, Multiply(Bounded, Source(Bounded), Bounded)},
    }};
}

constexpr std::size_t StepsBegin = 13;
constexpr std::size_t StoresBegin = StepsBegin + StepCount;
constexpr std::size_t CodeWords = StoresBegin + Results / 2u + 1u;

constexpr std::array<std::uint32_t, CodeWords> Assemble(bool uniform) {
    std::array<std::uint32_t, CodeWords> code{
        0xd7460001u, 0x04010008u | ((uniform ? 0x80u : 0x86u) << 9u), 0x34040282u, 0x160602ffu, Results * 4u,
        0xe0301000u, 0x80000402u, 0xbf8c3f70u, 0x7e120504u, uniform ? 0x870a09ffu : 0x360a08ffu, 0x7fffffffu,
        uniform ? 0x870b09ffu : 0x360c08ffu, BoundedBits,
    };
    const auto steps = Steps(uniform);
    for (std::size_t index = 0; index < steps.size(); ++index) code[StepsBegin + index] = steps[index].instruction;
    for (std::uint32_t store = 0; store < Results / 4u; ++store) {
        code[StoresBegin + store * 2u] = 0xe0781000u | (store * 16u);
        code[StoresBegin + store * 2u + 1u] = 0x80010003u | (Destination(store * 4u) << 8u);
    }
    code.back() = 0xbf810000u;
    return code;
}

alignas(256) constexpr auto LaneCode = Assemble(false);
alignas(256) constexpr auto UniformCode = Assemble(true);
alignas(256) std::array<std::uint32_t, Rows> Input{};
alignas(256) std::array<std::uint32_t, Rows * Results> Output{};

std::array<std::uint32_t, 4> BufferDescriptor(std::span<const std::uint32_t> data) {
    const auto address = reinterpret_cast<std::uintptr_t>(data.data());
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(data.size_bytes()), 0x31016facu};
}

void FillInput() {
    std::size_t row = 0;
    for (const std::uint32_t sign : {0u, 0x80000000u}) {
        for (std::uint32_t exponent = 0; exponent < 256u; ++exponent) {
            for (const auto significand : Significands) Input[row++] = sign | (exponent << 23u) | significand;
        }
        for (const auto threshold : Thresholds) {
            for (std::uint32_t neighbour = 0; neighbour < Neighbours; ++neighbour) Input[row++] = sign | (threshold - 1u + neighbour);
        }
    }
}

std::vector<std::uint32_t> Run(VulkanDevice& device, ShaderRecompiler::SpirvTarget target, bool uniform, bool ieeeMode, std::uint32_t native) {
    const auto code = std::span<const std::uint32_t>(uniform ? UniformCode : LaneCode);
    const std::uint32_t threads = uniform ? 1u : LaneThreads;
    std::vector<std::uint32_t> userData;
    for (const auto& descriptor : {BufferDescriptor(Input), BufferDescriptor(Output)}) userData.insert(userData.end(), descriptor.begin(), descriptor.end());
    const std::array<ShaderRecompiler::MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderRecompiler::ShaderComputeStageInfo compute{{threads, 1, 1}, 0u, {true, false, false}, false, 1};
    target.nativeUnaryF32 = native;
    ShaderRecompiler::RecompileRequest request{
        {ShaderRecompiler::ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.gcnGuestShaders = false;
    request.context.floatMode = ieeeMode ? ShaderRecompiler::ShaderFloatMode{0x00u, false, true, false} : ShaderRecompiler::ShaderFloatMode{0xc0u, true, false, false};
    const auto result = ShaderRecompiler::Recompile(request);
    Output.fill(0xdeadbeefu);
    device.Dispatch(result, Rows / threads, 1, 1, {}, reinterpret_cast<std::uintptr_t>(code.data()));
    device.WaitIdle();
    return {Output.begin(), Output.end()};
}

}

std::vector<NativeUnaryF32Samples> SampleEmulatedUnaryF32(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    FillInput();
    std::vector<NativeUnaryF32Samples> runs;
    for (const bool ieeeMode : {false, true}) {
        for (const bool uniform : {false, true}) {
            NativeUnaryF32Samples samples{ieeeMode, uniform, {}, {}, {}, Run(device, target, uniform, ieeeMode, 0u), {}};
            for (const auto input : Input) {
                for (std::uint32_t result = 0; result < Results; ++result) {
                    samples.inputs.push_back(result < Bounded ? input : input & BoundedBits);
                    const auto step = Steps(uniform)[result];
                    samples.functions.push_back(step.blamedFirst | step.outer);
                    samples.blamedFirst.push_back(step.blamedFirst);
                }
            }
            runs.push_back(std::move(samples));
        }
    }
    return runs;
}

void SampleNativeUnaryF32(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target, std::uint32_t native, std::vector<NativeUnaryF32Samples>& runs) {
    for (auto& run : runs) run.native = Run(device, target, run.uniform, run.ieeeMode, native);
}

NativeUnaryF32ProbeResult JudgeNativeUnaryF32(const std::vector<NativeUnaryF32Samples>& runs, std::uint32_t native) {
    NativeUnaryF32ProbeResult result;
    std::uint32_t wrong = 0;
    for (const bool chained : {false, true}) {
        const auto wrongAlone = wrong;
        for (const auto& run : runs) {
            for (std::size_t index = 0; index < run.emulated.size(); ++index) {
                if (std::has_single_bit(run.functions[index]) == chained) continue;
                ++result.compared;
                if (run.emulated[index] == run.native[index]) continue;
                ++result.mismatches;
                const bool nan = (run.inputs[index] & 0x7fffffffu) > 0x7f800000u;
                const auto shift = nan ? run.ieeeMode ? NativeUnaryF32::QuietNanShift : NativeUnaryF32::KeptNanShift : 0u;
                const auto flags = run.functions[index] << shift;
                const auto first = run.blamedFirst[index] << shift;
                if (!chained || (flags & wrongAlone) == 0u) wrong |= (native & first) != 0u ? first : flags;
            }
        }
    }
    const auto functions = result.compared != 0u ? native & ~wrong & NativeUnaryF32::Functions : 0u;
    result.native = native & ~wrong & (functions | (functions << NativeUnaryF32::KeptNanShift) | (functions << NativeUnaryF32::QuietNanShift));
    return result;
}

NativeUnaryF32ProbeResult ChooseNativeUnaryF32(std::vector<NativeUnaryF32Samples>& runs, const std::function<void(std::uint32_t)>& sample) {
    const auto judged = [&](std::uint32_t native) {
        sample(native);
        return JudgeNativeUnaryF32(runs, native);
    };
    const auto confirm = [&](std::uint32_t native) {
        while (native != 0u) {
            const auto chosen = judged(native);
            if (chosen.mismatches == 0u) return native;
            native = chosen.native != native ? chosen.native : 0u;
        }
        return 0u;
    };
    auto result = judged(NativeUnaryF32::All);
    if (result.mismatches == 0u) return result;
    result.native = confirm(result.native);
    const auto selectedNans = judged(NativeUnaryF32::Functions).native & ~result.native;
    if (selectedNans == 0u) return result;
    const auto wider = confirm(result.native | selectedNans);
    if ((wider & result.native) == result.native) result.native = wider;
    return result;
}

NativeUnaryF32ProbeResult ProbeNativeUnaryF32(VulkanDevice& device, const ShaderRecompiler::SpirvTarget& target) {
    auto runs = SampleEmulatedUnaryF32(device, target);
    return ChooseNativeUnaryF32(runs, [&](std::uint32_t native) { SampleNativeUnaryF32(device, target, native, runs); });
}

std::string DescribeNativeUnaryF32(std::uint32_t native) {
    const auto names = [&](std::uint32_t shift) {
        std::string text;
        for (const auto& [function, name] : {std::pair{NativeUnaryF32::Rcp, " rcp"}, std::pair{NativeUnaryF32::Rsq, " rsq"}, std::pair{NativeUnaryF32::Sqrt, " sqrt"}, std::pair{NativeUnaryF32::Exp2, " exp2"}, std::pair{NativeUnaryF32::Log2, " log2"}}) {
            if ((native & (function << shift)) != 0u) text += name;
        }
        return text.empty() ? std::string(" none") : text;
    };
    return "f32 functions with native special values:" + names(0u) + "; with native NaN results:" + names(NativeUnaryF32::KeptNanShift) + " (IEEE_MODE clear)," + names(NativeUnaryF32::QuietNanShift) + " (IEEE_MODE set)";
}

}
