#include "BdaAbi.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "RdnaDecoder/RdnaVectorOpDecoder.hpp"
#include "Translation/TranslationContext.hpp"
#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace ShaderRecompiler;

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

RdnaInstruction DecodeInstruction(std::span<const std::uint32_t> words) {
    const RdnaInstruction instruction = DecodeRdnaInstruction(0u, words, 0u);
    Require(IsVectorAluOpcode(instruction.op), "expected a vector ALU opcode");
    return instruction;
}

bool HasOpcode(const IrBlock& block, IrOpcode opcode) {
    for (const auto* value : block.Instructions()) {
        if (value->Opcode() == opcode) return true;
    }
    return false;
}

void CheckTranslationModes(const std::string& name, std::span<const std::uint32_t> words, RdnaOpcode expectedOp) {
    const RdnaInstruction instruction = DecodeInstruction(words);
    Require(instruction.op == expectedOp, name + ": unexpected decoded opcode");

    for (const std::uint32_t floatModeBits : {0xc0u, 0xf0u}) {
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.SetFloatMode(ShaderFloatMode{floatModeBits, true, false, false});
        context.SetFloat32DenormPreserve(true);
        context.SetFloat32FlushToZero(false);
        context.TranslateInstruction(instruction);
        Require(HasOpcode(block, IrOpcode::FPMad32), name + ": expected FPMad32 in denormal mode");
        Require(!HasOpcode(block, IrOpcode::FPFma32), name + ": unexpected FPFma32");
        Require(!HasOpcode(block, IrOpcode::FPMul32), name + ": unexpected FPMul32");
    }

    for (const std::uint32_t floatModeBits : {0xd0u, 0xe0u}) {
        for (const bool preserve : {true, false}) {
            IrProgram program;
            auto& block = program.CreateBlock();
            program.SetEntryBlock(block);
            TranslationContext context(program, block, 256);
            context.SetFloatMode(ShaderFloatMode{floatModeBits, true, false, false});
            context.SetFloat32DenormPreserve(preserve);
            context.SetFloat32FlushToZero(!preserve);
            context.TranslateInstruction(instruction);
            Require(HasOpcode(block, IrOpcode::FPMul32), name + ": expected FPMul32 in mode " + std::to_string(floatModeBits));
            Require(HasOpcode(block, IrOpcode::FPAdd32), name + ": expected FPAdd32 in mode " + std::to_string(floatModeBits));
            Require(!HasOpcode(block, IrOpcode::FPMad32), name + ": FPMad32 leaked in mode " + std::to_string(floatModeBits));
            Require(!HasOpcode(block, IrOpcode::FPFma32), name + ": unexpected FPFma32");
            Require(HasOpcode(block, IrOpcode::SelectF32), name + ": missing denormal flush selects");
        }
    }

    for (const std::uint32_t floatModeBits : {0xd1u, 0xd2u, 0xd3u, 0xe1u, 0xe2u, 0xe3u}) {
        IrProgram program;
        auto& block = program.CreateBlock();
        program.SetEntryBlock(block);
        TranslationContext context(program, block, 256);
        context.SetFloatMode(ShaderFloatMode{floatModeBits, true, false, false});
        context.SetFloat32DenormPreserve(true);
        context.SetFloat32FlushToZero(false);
        context.TranslateInstruction(instruction);
        std::size_t rounded = 0u;
        for (const auto* value : block.Instructions()) rounded += value->Opcode() == IrOpcode::FPInterpolateF32 ? 1u : 0u;
        Require(rounded == 2u, name + ": expected the product and the sum rounded once each in mode " + std::to_string(floatModeBits) + ", got " + std::to_string(rounded));
        Require(!HasOpcode(block, IrOpcode::FPMad32) && !HasOpcode(block, IrOpcode::FPFma32) && !HasOpcode(block, IrOpcode::FPAdd32), name + ": a sum rounded to nearest leaked in mode " + std::to_string(floatModeBits));
    }
}

void CheckRecompile(const std::string& name, std::span<const std::uint32_t> code, std::uint32_t floatModeBits, bool preserve) {
    const std::array<std::uint32_t, 4> capabilities{spv::CapabilityShader, spv::CapabilityGroupNonUniform, spv::CapabilityDenormPreserve, spv::CapabilityDenormFlushToZero};
    const std::array<std::uint32_t, 8> userData{0x10000000u, 0x00100000u, 0x400u, 0x31016facu, 0x20000000u, 0x00100000u, 0x400u, 0x31016facu};
    const std::array<std::string_view, 2> extensions{"SPV_KHR_storage_buffer_storage_class", "SPV_KHR_float_controls"};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0x20000u, code, 0, {}};
    request.context.waveSize = 64;
    request.context.userDataBaseRegister = 0;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    request.context.floatMode = ShaderFloatMode{floatModeBits, true, false, false};
    request.target.vulkanVersion = 0x00403000u;
    request.target.spirvVersion = 0x00010600u;
    request.target.subgroupSize = 64;
    request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
    request.target.supportedCapabilities = capabilities;
    request.target.supportedExtensions = extensions;
    request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
    request.target.maxWorkgroupInvocations = 1024;
    request.target.maxWorkgroupSharedMemoryBytes = 49152;
    request.target.float32DenormPreserve = preserve;
    request.target.float32FlushToZero = !preserve;
    request.layout = {0, 0, 0, 128};
    request.useCache = false;
    const auto result = Recompile(request);
    Require(!result.spirv.empty(), name + ": recompile returned empty SPIR-V");
}

}

int main() {
    const std::array<std::uint32_t, 2> madWords{0xd541000au, 0x041a0b04u};
    const std::array<std::uint32_t, 1> macVop2Words{0x3e160b04u};
    const std::array<std::uint32_t, 2> macVop3Words{0xd51f000cu, 0x00020b04u};
    const std::array<std::uint32_t, 2> madmkWords{0x401a0d04u, 0x3f000000u};
    const std::array<std::uint32_t, 2> madakWords{0x421c0b04u, 0x00800000u};

    CheckTranslationModes("v_mad_f32", madWords, RdnaOpcode::VMadF32);
    CheckTranslationModes("v_mac_f32", macVop2Words, RdnaOpcode::VMacF32);
    CheckTranslationModes("v_mac_f32_e64", macVop3Words, RdnaOpcode::VMacF32);
    CheckTranslationModes("v_madmk_f32", madmkWords, RdnaOpcode::VMadmkF32);
    CheckTranslationModes("v_madak_f32", madakWords, RdnaOpcode::VMadakF32);

    const std::array<std::uint32_t, 11> runtimeMadShader{
        0x34020084u, 0x34040085u, 0xe03c1000u, 0x80000401u, 0xbf8c3f70u, 0xbfa5000fu,
        0xd541000au, 0x041a0b04u, 0xe0781000u, 0x80010a02u, 0xbf810000u,
    };
    const std::array<std::uint32_t, 13> fullShader{
        0x34020084u, 0x34040085u, 0xe03c1000u, 0x80000401u, 0xbf8c3f70u, 0xd541000au,
        0x041a0b04u, 0x3e140b04u, 0xd51f000au, 0x00020b04u, 0xe0781000u, 0x80010a02u,
        0xbf810000u,
    };
    const std::array<std::uint32_t, 12> literalShader{
        0x34020084u, 0x34040085u, 0xe03c1000u, 0x80000401u, 0xbf8c3f70u, 0x40140d04u,
        0x3f000000u, 0x42140b04u, 0x00800000u, 0xe0781000u, 0x80010a02u, 0xbf810000u,
    };

    for (const std::uint32_t mode : {0xd0u, 0xe0u}) {
        for (const bool preserve : {true, false}) {
            CheckRecompile("mad_mac", fullShader, mode, preserve);
            CheckRecompile("madmk_madak", literalShader, mode, preserve);
            CheckRecompile("runtime_s_denorm_mode", runtimeMadShader, mode, preserve);
        }
    }
    return 0;
}
