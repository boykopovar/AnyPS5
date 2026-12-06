#include "Recompiler.hpp"
#include "BdaAbi.hpp"
#include "IntermediateRepresentation/IrBlock.hpp"
#include "IntermediateRepresentation/IrOpcode.hpp"
#include "IntermediateRepresentation/IrProgram.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Translation/TranslationContext.hpp"
#include <spirv/unified1/spirv.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

using namespace ShaderRecompiler;

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

std::size_t CountNonConstantInstructions(const IrBlock& block) {
    std::size_t count = 0u;
    for (const IrValue* value : block.Instructions()) {
        if (!value->HasImmediate()) ++count;
    }
    return count;
}

bool HasOpcode(const IrBlock& block, IrOpcode opcode) {
    for (const IrValue* value : block.Instructions()) {
        if (value->Opcode() == opcode) return true;
    }
    return false;
}

std::size_t FirstOpcodeIndex(const IrBlock& block, IrOpcode opcode) {
    std::size_t index = 0u;
    for (const IrValue* value : block.Instructions()) {
        if (value->Opcode() == opcode) return index;
        ++index;
    }
    return static_cast<std::size_t>(-1);
}

void ValidateSpirvFraming(std::span<const std::uint32_t> words) {
    Require(words.size() >= 5u, "compiled SPIR-V module too small");
    Require(words[0] == spv::MagicNumber, "compiled SPIR-V magic mismatch");
    Require(words[3] > 0u, "compiled SPIR-V ID bound must be non-zero");
    std::size_t offset = 5u;
    while (offset < words.size()) {
        const std::uint32_t wordCount = words[offset] >> 16u;
        Require(wordCount >= 1u && offset + wordCount <= words.size(), "compiled SPIR-V instruction framing error");
        offset += wordCount;
    }
    Require(offset == words.size(), "compiled SPIR-V module did not end cleanly");
}

SpirvTarget TestTarget() {
    static constexpr std::array<std::uint32_t, 6> capabilities{
        spv::CapabilityShader,
        spv::CapabilityImageGatherExtended,
        spv::CapabilityInt64,
        spv::CapabilityPhysicalStorageBufferAddresses,
        spv::CapabilityStorageBuffer8BitAccess,
        spv::CapabilityClipDistance,
    };
    static constexpr std::array<std::string_view, 2> extensions{
        "SPV_KHR_physical_storage_buffer",
        "SPV_KHR_8bit_storage",
    };
    SpirvTarget target{};
    target.vulkanVersion = 0x00401000u;
    target.spirvVersion = 0x00010300u;
    target.subgroupSize = 32u;
    target.bdaAbiVersion = BdaAbi::Version;
    target.supportedCapabilities = capabilities;
    target.supportedExtensions = extensions;
    target.maxWorkgroupSize = {1024u, 1024u, 64u};
    target.maxWorkgroupInvocations = 1024u;
    target.maxWorkgroupSharedMemoryBytes = 32768u;
    return target;
}

RecompileResult CompileCompute(std::span<const std::uint32_t> code, bool ieeeMode, std::uint32_t floatModeBits = 0xf0u) {
    static constexpr std::array<std::uint32_t, 8> userData{
        0x10000000u, 0x00000001u, 0x00001000u, 0x31016facu,
        0x10001000u, 0x00000001u, 0x00001000u, 0x31016facu,
    };
    const std::array<MemoryRegion, 1> memory{{{reinterpret_cast<std::uintptr_t>(code.data()), std::as_bytes(code)}}};
    const ShaderComputeStageInfo compute{{32u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    RecompileRequest request{
        {ShaderStage::Compute, reinterpret_cast<std::uintptr_t>(code.data()), code, 0u, {}},
        {32u, 0u, userData, compute, std::nullopt, std::nullopt, memory},
        TestTarget(),
        {0u, 0u, 0u, 128u},
    };
    request.useCache = false;
    request.context.floatMode = ShaderFloatMode{floatModeBits, true, ieeeMode, false};
    auto result = Recompile(request);
    ValidateSpirvFraming(result.spirv.Words());
    return result;
}

std::vector<std::uint32_t> WrapSingleOpShader(std::span<const std::uint32_t> opWords) {
    std::vector<std::uint32_t> code{
        0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    };
    code.insert(code.end(), opWords.begin(), opWords.end());
    code.insert(code.end(), {0xe0781000u, 0x80010a03u, 0xbf810000u});
    return code;
}

constexpr std::uint32_t Vop2Word(std::uint32_t op, std::uint32_t vdst, std::uint32_t src0, std::uint32_t vsrc1) {
    return (op << 25u) | (vdst << 17u) | (vsrc1 << 9u) | (256u + src0);
}

std::array<std::uint32_t, 2> Vop3Words(std::uint32_t op10, std::uint32_t vdst, std::uint32_t s0, std::uint32_t s1, std::uint32_t s2) {
    return {
        0xd4000000u | (op10 << 16u) | vdst,
        (256u + s0) | ((256u + s1) << 9u) | ((256u + s2) << 18u),
    };
}

std::array<std::uint32_t, 2> Vop3pWords(std::uint32_t op, std::uint32_t vdst, std::uint32_t s0, std::uint32_t s1) {
    return {
        0xcc004000u | (op << 16u) | vdst,
        0x18000000u | (256u + s0) | ((256u + s1) << 9u),
    };
}

struct SingleOpCase {
    const char* name;
    RdnaOpcode expectedOpcode;
    std::vector<std::uint32_t> words;
    std::size_t maxIrNonIeee;
    std::size_t maxIrIeee;
    std::size_t maxSpirvNonIeee;
    std::size_t maxSpirvIeee;
    bool ternaryKeySelect;
    bool packed;
};

void CheckSingleOps() {
    const std::array<SingleOpCase, 7> cases{{
        {"v_min_f16", RdnaOpcode::VMinF16, {Vop2Word(0x3au, 10u, 4u, 5u)}, 24u, 35u, 1830u, 1890u, false, false},
        {"v_max_f16", RdnaOpcode::VMaxF16, {Vop2Word(0x39u, 10u, 4u, 5u)}, 24u, 35u, 1834u, 1894u, false, false},
        {"v_min3_f16", RdnaOpcode::VMin3F16, {0xd751000au, 0x041a0b04u}, 34u, 54u, 1900u, 2010u, true, false},
        {"v_max3_f16", RdnaOpcode::VMax3F16, {0xd754000au, 0x041a0b04u}, 34u, 54u, 1905u, 2015u, true, false},
        {"v_med3_f16", RdnaOpcode::VMed3F16, {0xd757000au, 0x041a0b04u}, 42u, 62u, 1960u, 2070u, true, false},
        {"v_pk_min_f16", RdnaOpcode::VPkMinF16, {0xcc11400au, 0x18020b04u}, 40u, 62u, 1915u, 2030u, false, true},
        {"v_pk_max_f16", RdnaOpcode::VPkMaxF16, {0xcc12400au, 0x18020b04u}, 40u, 62u, 1920u, 2035u, false, true},
    }};
    for (const auto& entry : cases) {
        const auto inst = DecodeRdnaInstruction(0u, entry.words, 0u);
        Require(inst.op == entry.expectedOpcode, std::string("decoded opcode mismatch for ") + entry.name);
        const auto shader = WrapSingleOpShader(entry.words);
        for (const bool ieee : {false, true}) {
            IrProgram program;
            auto& block = program.CreateBlock();
            program.SetEntryBlock(block);
            TranslationContext ctx(program, block, 256u);
            ctx.SetFloatMode(ShaderFloatMode{0xf0u, true, ieee, false});
            ctx.TranslateInstruction(inst);
            const std::size_t irOps = CountNonConstantInstructions(block);
            const std::size_t maxIr = ieee ? entry.maxIrIeee : entry.maxIrNonIeee;
            Require(irOps <= maxIr, std::string(entry.name) + " exceeded IR op budget");
            Require(HasOpcode(block, IrOpcode::ULessThanEqual32), std::string(entry.name) + " missing key range check");
            Require(HasOpcode(block, IrOpcode::BitwiseNot32), std::string(entry.name) + " missing key reflection");
            if (entry.ternaryKeySelect) {
                Require(HasOpcode(block, IrOpcode::SMin32) || HasOpcode(block, IrOpcode::SMax32), std::string(entry.name) + " missing key-domain SMin32/SMax32");
            }
            if (entry.packed) {
                Require(!HasOpcode(block, IrOpcode::BitFieldUExtract) || irOps <= maxIr, std::string(entry.name) + " bloated packed lowering");
            }
            const auto compiled = CompileCompute(shader, ieee);
            const std::size_t maxWords = ieee ? entry.maxSpirvIeee : entry.maxSpirvNonIeee;
            Require(compiled.spirv.size() <= maxWords, std::string(entry.name) + " exceeded SPIR-V word budget");
            std::printf("%s (ieee=%d): ir_ops=%zu spirv_words=%zu\n", entry.name, ieee ? 1 : 0, irOps, compiled.spirv.size());
        }
        IrProgram flushProgram;
        auto& flushBlock = flushProgram.CreateBlock();
        flushProgram.SetEntryBlock(flushBlock);
        TranslationContext flushCtx(flushProgram, flushBlock, 256u);
        flushCtx.SetFloatMode(ShaderFloatMode{0x30u, true, false, false});
        flushCtx.TranslateInstruction(inst);
        const std::size_t firstFlush = FirstOpcodeIndex(flushBlock, IrOpcode::ULessThan32);
        const std::size_t firstKey = FirstOpcodeIndex(flushBlock, IrOpcode::ULessThanEqual32);
        Require(firstFlush != static_cast<std::size_t>(-1) && firstFlush < firstKey, std::string(entry.name) + " must flush f16 denormals before key computation");
        (void)CompileCompute(shader, false, 0x30u);
    }
}

void CheckCombinedAndWorkloadMix() {
    static constexpr std::array<std::uint32_t, 30> f16MinMaxNanCode{
        0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u, 0x7e140280u, 0x7e160280u, 0x7e180280u,
        0x7e1a0280u, 0x7e1c0280u, 0x7e1e0280u, 0x7e200280u, 0x7e220280u, 0x74140b04u, 0x72160b04u, 0xd751000cu,
        0x041a0b04u, 0xd754000du, 0x041a0b04u, 0xd757000eu, 0x041a0b04u, 0xd53a020fu, 0x22020b04u, 0xd5390110u,
        0x42020b04u, 0xe0781000u, 0x80010a03u, 0xe0781010u, 0x80010e03u, 0xbf810000u,
    };
    for (const bool ieee : {false, true}) {
        const auto compiled = CompileCompute(f16MinMaxNanCode, ieee);
        std::printf("F16MinMaxNan.Code (ieee=%d): spirv_words=%zu\n", ieee ? 1 : 0, compiled.spirv.size());
    }

    std::vector<std::uint32_t> mix{
        0x34020084u, 0x34060086u, 0xe0381000u, 0x80000401u, 0xbf8c3f70u,
    };
    std::uint32_t step = 0u;
    const auto nextDst = [&]() { return 4u + (step % 3u); };
    const auto emitVop3 = [&](std::uint32_t op10) {
        const std::uint32_t d = nextDst();
        const std::uint32_t s0 = 4u + ((step + 0u) % 3u);
        const std::uint32_t s1 = 4u + ((step + 1u) % 3u);
        const std::uint32_t s2 = 4u + ((step + 2u) % 3u);
        const auto w = Vop3Words(op10, d, s0, s1, s2);
        mix.push_back(w[0]);
        mix.push_back(w[1]);
        ++step;
    };
    for (std::uint32_t i = 0u; i < 398u; ++i) emitVop3(0x351u);
    for (std::uint32_t i = 0u; i < 434u; ++i) emitVop3(0x354u);
    for (std::uint32_t i = 0u; i < 308u; ++i) emitVop3(0x357u);
    for (std::uint32_t i = 0u; i < 102u; ++i) {
        const std::uint32_t d = nextDst();
        const std::uint32_t s0 = 4u + ((step + 0u) % 3u);
        const std::uint32_t s1 = 4u + ((step + 1u) % 3u);
        const auto w = Vop3pWords(0x12u, d, s0, s1);
        mix.push_back(w[0]);
        mix.push_back(w[1]);
        ++step;
    }
    mix.insert(mix.end(), {0xe0781000u, 0x80010403u, 0xbf810000u});
    const auto compiled = CompileCompute(mix, false);
    Require(compiled.spirv.size() <= 112000u, "issue27015 mix SPIR-V exceeded 112000 word budget");
    std::printf("issue27015_mix (398 min3 + 434 max3 + 308 med3 + 102 pk_max, ieee=0): spirv_words=%zu\n", compiled.spirv.size());
}

}

int main() {
    CheckSingleOps();
    CheckCombinedAndWorkloadMix();
    return 0;
}
