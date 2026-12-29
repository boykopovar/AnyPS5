#include "BdaAbi.hpp"
#include "prx/libSceAgcDriver/Execution/include/NativeUnaryF32Probe.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "Recompiler.hpp"
#include "VulkanTestDevice.hpp"
#include <spirv/unified1/GLSL.std.450.h>
#include <spirv/unified1/spirv.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using AgcDriver::Graphics::Require;
using namespace ShaderRecompiler;

constexpr std::uint32_t Threads = 64;
constexpr std::uint32_t Nop = 0xbf800000u;
constexpr std::uint32_t KeptNans = NativeUnaryF32::Functions << NativeUnaryF32::KeptNanShift;
constexpr std::uint32_t QuietNans = NativeUnaryF32::Functions << NativeUnaryF32::QuietNanShift;
constexpr ShaderFloatMode IeeeClear{0xc0u, true, false, false};
constexpr ShaderFloatMode IeeeSet{0xc0u, true, true, false};
constexpr ShaderFloatMode KeptDenormals{0xf0u, true, false, false};

struct Function {
    std::uint32_t bit;
    std::uint32_t instruction;
    const char* name;
};

constexpr std::array<Function, 6> Functions{{
    {NativeUnaryF32::Rcp, 0x7e145504u, "v_rcp_f32"}, {NativeUnaryF32::Rcp, 0x7e145704u, "v_rcp_iflag_f32"}, {NativeUnaryF32::Rsq, 0x7e145d04u, "v_rsq_f32"},
    {NativeUnaryF32::Sqrt, 0x7e146704u, "v_sqrt_f32"}, {NativeUnaryF32::Exp2, 0x7e144b04u, "v_exp_f32"}, {NativeUnaryF32::Log2, 0x7e144f04u, "v_log_f32"},
}};

std::array<std::uint32_t, 4> BufferDescriptor(std::span<const std::uint32_t> data) {
    const auto address = reinterpret_cast<std::uintptr_t>(data.data());
    return {static_cast<std::uint32_t>(address), static_cast<std::uint32_t>((address >> 32u) & 0xffffu), static_cast<std::uint32_t>(data.size_bytes()), 0x31016facu};
}

std::vector<std::uint32_t> Compile(std::uint32_t instruction, std::uint32_t native, const ShaderFloatMode& mode, std::uint32_t nextWord = Nop, std::array<std::uint32_t, 2> move = {Nop, Nop}) {
    constexpr std::array<std::uint32_t, 8> capabilities{
        spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityGroupNonUniformBallot, spv::CapabilityInt64,
        spv::CapabilityPhysicalStorageBufferAddresses, spv::CapabilityStorageBuffer8BitAccess, spv::CapabilitySignedZeroInfNanPreserve, spv::CapabilityDenormFlushToZero,
    };
    constexpr std::array<std::string_view, 4> extensions{"SPV_KHR_physical_storage_buffer", "SPV_KHR_8bit_storage", "SPV_KHR_float_controls", "SPV_KHR_storage_buffer_storage_class"};
    alignas(256) const std::array<std::uint32_t, 11> code{0x34020082u, 0xe0301000u, 0x80000401u, 0xbf8c3f70u, move[0], move[1], instruction, nextWord, 0xe0701000u, 0x80010a01u, 0xbf810000u};
    std::vector<std::uint32_t> input(Threads), output(Threads), userData;
    for (const auto& data : {std::span<const std::uint32_t>(input), std::span<const std::uint32_t>(output)}) {
        const auto descriptor = BufferDescriptor(data);
        userData.insert(userData.end(), descriptor.begin(), descriptor.end());
    }
    SpirvTarget target{};
    target.vulkanVersion = 0x00403000u;
    target.spirvVersion = 0x00010600u;
    target.subgroupSize = 32;
    target.bdaAbiVersion = BdaAbi::Version;
    target.supportedCapabilities = capabilities;
    target.supportedExtensions = extensions;
    target.maxWorkgroupSize = {1024, 1024, 64};
    target.maxWorkgroupInvocations = 1024;
    target.maxWorkgroupSharedMemoryBytes = 49152;
    target.float32FlushToZero = true;
    target.nativeUnaryF32 = native;
    const std::span<const std::uint32_t> words(code);
    const std::array<MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(words.data()), std::as_bytes(words)}}};
    const ShaderComputeStageInfo compute{{Threads, 1, 1}, 0u, {false, false, false}, false, 1};
    RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(words.data()), words, 0, {}},
        {32, 0, userData, compute, std::nullopt, std::nullopt, memory},
        target,
        {0, 0, 0, 128}
    };
    request.useCache = false;
    request.gcnGuestShaders = false;
    request.context.floatMode = mode;
    return Recompile(request).spirv.Copy();
}

std::uint32_t Count(std::span<const std::uint32_t> words, spv::Op opcode, std::optional<GLSLstd450> extended = std::nullopt) {
    std::uint32_t found = 0;
    for (std::size_t cursor = 5; cursor < words.size();) {
        const auto count = words[cursor] >> 16u;
        Require(count != 0u && cursor + count <= words.size(), "native unary f32: malformed SPIR-V");
        if ((words[cursor] & 0xffffu) == static_cast<std::uint32_t>(opcode) && (!extended.has_value() || words[cursor + 4u] == static_cast<std::uint32_t>(*extended))) ++found;
        cursor += count;
    }
    return found;
}

std::uint32_t Selects(std::span<const std::uint32_t> words) { return Count(words, spv::OpSelect); }

std::uint32_t Maxima(std::span<const std::uint32_t> words) { return Count(words, spv::OpExtInst, GLSLstd450UMax); }

std::vector<std::uint32_t> WithoutNoContraction(std::span<const std::uint32_t> words) {
    std::vector<std::uint32_t> kept(words.begin(), words.begin() + 5);
    for (std::size_t cursor = 5; cursor < words.size(); cursor += words[cursor] >> 16u) {
        const auto instruction = words.subspan(cursor, words[cursor] >> 16u);
        if ((instruction[0] & 0xffffu) == spv::OpDecorate && instruction[2] == spv::DecorationNoContraction) continue;
        kept.insert(kept.end(), instruction.begin(), instruction.end());
    }
    return kept;
}

void VerifyForms() {
    for (const auto& function : Functions) {
        const auto name = std::string("native unary f32: ") + function.name;
        const auto kept = function.bit << NativeUnaryF32::KeptNanShift;
        const auto quiet = function.bit << NativeUnaryF32::QuietNanShift;
        for (const auto& mode : {IeeeClear, IeeeSet}) {
            const auto nans = mode.ieeeMode ? quiet : kept;
            const auto otherNans = mode.ieeeMode ? kept : quiet;
            const auto emulated = Compile(function.instruction, 0u, mode);
            const auto native = Selects(Compile(function.instruction, function.bit | nans, mode));
            const auto selectedNan = Selects(Compile(function.instruction, function.bit, mode));
            Require(selectedNan == native + 1u, name + " with native special values and an emulated NaN has " + std::to_string(selectedNan) + " selects, without the NaN " + std::to_string(native));
            Require(Selects(emulated) >= native + 3u, name + " has " + std::to_string(Selects(emulated)) + " selects emulated and " + std::to_string(native) + " native");
            Require(Selects(Compile(function.instruction, function.bit | otherNans, mode)) == selectedNan, name + " drops its NaN select for the other IEEE_MODE");
            const auto keptApart = function.bit == NativeUnaryF32::Sqrt ? NativeUnaryF32::Rcp : 0u;
            Require(Compile(function.instruction, NativeUnaryF32::All & ~(function.bit | kept | quiet | keptApart), mode) == emulated, name + " changes with the flags of the other functions");
            Require(Compile(function.instruction, nans, mode) == emulated, name + " drops its NaN select without native special values");
        }
        if (function.bit == NativeUnaryF32::Sqrt) {
            const auto emulated = Compile(function.instruction, 0u, IeeeClear);
            const auto keptApart = Compile(function.instruction, NativeUnaryF32::Rcp, IeeeClear);
            Require(Maxima(keptApart) == Maxima(emulated) + 1u && Selects(keptApart) == Selects(emulated), name + " with selected special values is open to a native v_rcp_f32");
            Require(Maxima(Compile(function.instruction, NativeUnaryF32::All, IeeeClear)) == Maxima(emulated), name + " is native and still kept apart from v_rcp_f32");
        }
        const auto literalInstruction = (function.instruction & ~0x1ffu) | 0xffu;
        const bool reciprocal = function.bit == NativeUnaryF32::Rcp;
        const bool exponential = function.bit == NativeUnaryF32::Exp2;
        for (const std::uint32_t literal : {0x00000001u, 0x80000001u, 0x7f800000u, 0x7f800001u, exponential ? 0xc2fc0001u : reciprocal ? 0xff800000u : 0xbf800000u}) {
            for (const auto& mode : {IeeeClear, IeeeSet}) {
                const auto text = name + " leaves the constant " + std::to_string(literal) + " to the driver";
                Require(WithoutNoContraction(Compile(literalInstruction, NativeUnaryF32::All, mode, literal)) == WithoutNoContraction(Compile(literalInstruction, 0u, mode, literal)), text);
                const std::array<std::uint32_t, 2> move{0x7e0802ffu, literal};
                Require(WithoutNoContraction(Compile(function.instruction, NativeUnaryF32::All, mode, Nop, move)) == WithoutNoContraction(Compile(function.instruction, 0u, mode, Nop, move)), text + " when a register holds it");
            }
        }
        Require(Compile(function.instruction, NativeUnaryF32::All, KeptDenormals) == Compile(function.instruction, 0u, KeptDenormals), name + " is native in a shader that keeps f32 denormals");
    }
}

void VerifyJudgement() {
    constexpr std::array<std::uint32_t, 4> inputs{0x3f800000u, 0x7f800001u, 0xff800000u, 0xffc12345u};
    Require(AgcDriver::JudgeNativeUnaryF32({}, NativeUnaryF32::All).native == 0u, "native unary f32: a probe without results turned a native form on");
    for (const bool ieeeMode : {false, true}) {
        constexpr auto chain = NativeUnaryF32::Rcp | NativeUnaryF32::Sqrt;
        AgcDriver::NativeUnaryF32Samples samples{ieeeMode, false, {}, {}, {}, {}, {}};
        for (const auto functions : {NativeUnaryF32::Rcp, NativeUnaryF32::Rsq, NativeUnaryF32::Sqrt, NativeUnaryF32::Exp2, NativeUnaryF32::Log2, chain}) {
            for (const auto input : inputs) {
                samples.inputs.push_back(input);
                samples.functions.push_back(functions);
                samples.blamedFirst.push_back(functions == chain ? NativeUnaryF32::Sqrt : functions);
            }
        }
        samples.emulated.assign(samples.inputs.size(), 0x3f800000u);
        samples.native = samples.emulated;
        Require(AgcDriver::JudgeNativeUnaryF32({samples}, NativeUnaryF32::All).native == NativeUnaryF32::All, "native unary f32: equal results left a function emulated");
        for (std::size_t planted = 0; planted < samples.native.size(); ++planted) {
            samples.native[planted] ^= 1u;
            const bool nan = (samples.inputs[planted] & 0x7fffffffu) > 0x7f800000u;
            const auto without = [&](std::uint32_t functions) {
                const auto nans = functions << (ieeeMode ? NativeUnaryF32::QuietNanShift : NativeUnaryF32::KeptNanShift);
                return NativeUnaryF32::All & ~(nan ? nans : functions | (functions << NativeUnaryF32::KeptNanShift) | (functions << NativeUnaryF32::QuietNanShift));
            };
            const auto judged = AgcDriver::JudgeNativeUnaryF32({samples}, NativeUnaryF32::All);
            const auto stayed = AgcDriver::JudgeNativeUnaryF32({samples}, judged.native);
            samples.native[planted] ^= 1u;
            Require(judged.mismatches == 1u && judged.native == without(samples.blamedFirst[planted]), "native unary f32: the wrong result planted at " + std::to_string(planted) + " left the flags " + std::to_string(judged.native));
            Require(stayed.native == without(samples.functions[planted]), "native unary f32: the wrong result that stays at " + std::to_string(planted) + " left the flags " + std::to_string(stayed.native));
        }
    }
    constexpr auto chain = NativeUnaryF32::Exp2 | NativeUnaryF32::Log2;
    AgcDriver::NativeUnaryF32Samples chained{false, false, {0x3f800000u, 0x3f800000u}, {NativeUnaryF32::Exp2, chain}, {NativeUnaryF32::Exp2, NativeUnaryF32::Log2}, {0u, 0u}, {1u, 1u}};
    Require(AgcDriver::JudgeNativeUnaryF32({chained}, NativeUnaryF32::Functions).native == (NativeUnaryF32::Functions & ~NativeUnaryF32::Exp2), "native unary f32: a chain with a function that is wrong alone turned its other function off");
}

void VerifyChoice() {
    constexpr std::uint32_t number = 0x00000001u;
    constexpr std::uint32_t nan = 0x7f800001u;
    constexpr auto keptNans = [](std::uint32_t functions) { return functions << NativeUnaryF32::KeptNanShift; };
    constexpr std::uint32_t rcp = NativeUnaryF32::Rcp;
    constexpr std::uint32_t rootChain = rcp | NativeUnaryF32::Sqrt;
    enum class Driver { MergesTwoReciprocals, MergesReciprocalOfRoot };
    for (const auto driver : {Driver::MergesTwoReciprocals, Driver::MergesReciprocalOfRoot}) {
        AgcDriver::NativeUnaryF32Samples samples{};
        const auto add = [&](std::uint32_t input, std::uint32_t functions, std::uint32_t first) {
            samples.inputs.push_back(input);
            samples.functions.push_back(functions);
            samples.blamedFirst.push_back(first);
            samples.emulated.push_back(0u);
        };
        for (const auto input : {number, nan}) {
            for (const auto function : {rcp, NativeUnaryF32::Rsq, NativeUnaryF32::Sqrt, NativeUnaryF32::Exp2, NativeUnaryF32::Log2}) add(input, function, function);
        }
        const auto chain = samples.inputs.size();
        const bool reciprocals = driver == Driver::MergesTwoReciprocals;
        add(number, reciprocals ? rcp : rootChain, reciprocals ? rcp : NativeUnaryF32::Sqrt);
        std::vector<AgcDriver::NativeUnaryF32Samples> runs{samples};
        std::uint32_t calls = 0;
        const auto chosen = AgcDriver::ChooseNativeUnaryF32(runs, [&](std::uint32_t native) {
            Require(++calls < 16u, "native unary f32: the choice did not end");
            auto& run = runs.front();
            run.native = run.emulated;
            for (std::size_t index = 0; index < chain; ++index) {
                const auto function = run.functions[index];
                if (reciprocals && function == rcp && run.inputs[index] == nan && (native & keptNans(rcp)) != 0u) run.native[index] = 1u;
            }
            const bool merges = reciprocals ? (native & (rcp | keptNans(rcp))) == (rcp | keptNans(rcp)) : (native & rootChain) == rootChain;
            if (merges) run.native[chain] = 1u;
        });
        const auto wrong = reciprocals ? keptNans(rcp) : NativeUnaryF32::Sqrt | keptNans(NativeUnaryF32::Sqrt) | (NativeUnaryF32::Sqrt << NativeUnaryF32::QuietNanShift);
        const auto quiet = reciprocals ? rcp << NativeUnaryF32::QuietNanShift : 0u;
        Require(chosen.native == (NativeUnaryF32::All & ~(wrong | quiet)), std::string("native unary f32: a driver that merges ") + (reciprocals ? "two reciprocals once their NaN selection is gone" : "a reciprocal with the root it reads") + " was left with the flags " + std::to_string(chosen.native));
    }
}

void VerifyDevice(AgcDriver::VulkanDevice& device) {
    const auto target = device.Target();
    const auto probe = AgcDriver::ProbeNativeUnaryF32(device, target);
    std::printf("%s; %u of %u results differ\n", AgcDriver::DescribeNativeUnaryF32(probe.native).c_str(), probe.mismatches, probe.compared);
    Require(probe.compared != 0u, "native unary f32: nothing was compared");
    Require(target.nativeUnaryF32 == probe.native || std::getenv("APS5_NO_NATIVE_F32_UNARY") != nullptr, "native unary f32: the device runs with the flags " + std::to_string(target.nativeUnaryF32) + ", the probe says " + std::to_string(probe.native));
    auto runs = AgcDriver::SampleEmulatedUnaryF32(device, target);
    AgcDriver::SampleNativeUnaryF32(device, target, probe.native, runs);
    std::array<std::uint32_t, 3> known{};
    for (const auto& run : runs) {
        for (std::size_t index = 0; index < run.inputs.size(); ++index) {
            const auto expect = [&](std::uint32_t function, std::uint32_t input, std::uint32_t value, std::uint32_t& count) {
                if (run.functions[index] != function || run.inputs[index] != input) return;
                ++count;
                Require(run.emulated[index] == value, "native unary f32: the emulated result of " + std::to_string(input) + " is " + std::to_string(run.emulated[index]));
            };
            expect(NativeUnaryF32::Rsq, 0xbf800000u, 0xffc00000u, known[0]);
            expect(NativeUnaryF32::Sqrt, 0x7f800001u, run.ieeeMode ? 0x7fc00001u : 0x7f800001u, known[1]);
            expect(NativeUnaryF32::Exp2, 0x43000000u, 0x7f800000u, known[2]);
        }
    }
    for (const auto count : known) Require(count != 0u, "native unary f32: the probe left out a known special value");
    const auto chosen = AgcDriver::JudgeNativeUnaryF32(runs, probe.native);
    Require(chosen.mismatches == 0u, "native unary f32: " + std::to_string(chosen.mismatches) + " results of the chosen forms differ from the emulated ones");
}

}

int main(int argc, char** argv) {
    try {
        VerifyForms();
        VerifyJudgement();
        VerifyChoice();
        if (argc == 2 && std::string_view(argv[1]) == "--offline") {
            std::puts("f32 rcp, rsq, sqrt, exp2 and log2 drop their special values and NaN results only where the probe allows it");
            return 0;
        }
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        VerifyDevice(*device);
        std::puts("native unary f32 probe tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
