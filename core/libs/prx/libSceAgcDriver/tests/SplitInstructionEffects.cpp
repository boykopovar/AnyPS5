#include "ControlFlow/GraphBuilder.hpp"
#include "ControlFlow/Structurizer.hpp"
#include "DecoderLlvmReference.hpp"
#include "IntermediateRepresentation/GuestRegister.hpp"
#include "RdnaDecoder/RdnaInstructionDecoder.hpp"
#include "Translation/InstructionTranslator.hpp"
#include "Translation/ShaderInputInfoBuilder.hpp"
#include <algorithm>
#include <bitset>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace ShaderRecompiler;

namespace {

constexpr std::uint32_t EndProgram = 0xbf810000u;
constexpr std::uint32_t Vcc = 106u;
constexpr std::uint32_t M0 = 124u;
constexpr std::uint32_t Scc = 127u;
constexpr std::size_t MinimumOpcodes = 1000u;

struct Written {
    std::bitset<256> vectors;
    std::bitset<128> scalars;
    bool anyVector = false;
    bool vcc = false;
    bool visible = false;
};

bool isVisible(IrOpcode opcode) {
    const auto buffer = BufferAccessOf(opcode);
    const auto address = AddressOpcodeInfoOf(opcode).access;
    const auto image = ImageOpcodeInfoOf(opcode).access;
    if (buffer == BufferAccess::Write || buffer == BufferAccess::Atomic || address == AddressAccess::Write || address == AddressAccess::Atomic || image == ImageAccess::Write || image == ImageAccess::Atomic) return true;
    return SharedAccessOf(opcode) != SharedAccess::None || opcode == IrOpcode::DataOrderedCount || opcode == IrOpcode::DataOrderedSwap || opcode == IrOpcode::Sendmsg || opcode == IrOpcode::ShaderClock || opcode == IrOpcode::RealtimeClock || opcode == IrOpcode::SetAttribute;
}

Written translate(const RdnaProgram& decoded, std::uint32_t waveSize) {
    auto cfg = GraphBuilder{}.Build(decoded);
    Structurizer{}.Structurize(cfg);
    GuestContext context{};
    context.waveSize = waveSize;
    context.compute = ShaderComputeStageInfo{{waveSize, 1u, 1u}, 256u, {false, false, false}, false, 1u, {}, 64u};
    TranslateOptions options{};
    options.stage = ShaderStageKind::Compute;
    options.waveSize = waveSize;
    options.userDataCount = 0;
    options.scratchDwords = 64u;
    options.sharedMemoryBytes = 1024u;
    options.float64 = true;
    options.float32DenormPreserve = true;
    options.inputInfo = BuildShaderStageInputInfo(ShaderStageKind::Compute, context, waveSize);
    const auto program = InstructionTranslator{}.Translate(decoded, cfg, options);
    Written written;
    bool entry = true;
    for (const auto& block : program.Blocks()) {
        if (std::exchange(entry, false)) continue;
        for (const auto* inst : block->Instructions()) {
            const auto scalar = [&](std::uint32_t reg) { written.scalars.set(reg); };
            switch (inst->Opcode()) {
                case IrOpcode::SetVectorRegister: written.vectors.set(inst->Argument(0)->Register().index); break;
                case IrOpcode::StoreVectorWindow:
                    if (inst->Argument(0)->HasImmediate()) written.vectors.set(program.Metadata().vectorWindowBase + inst->Argument(0)->ImmediateU32());
                    else written.anyVector = true;
                    break;
                case IrOpcode::SetScalarRegister:
                case IrOpcode::SetThreadBitScalarRegister: scalar(inst->Argument(0)->Register().index); break;
                case IrOpcode::SetVcc: written.vcc = true; break;
                case IrOpcode::SetVccLo: scalar(Vcc); break;
                case IrOpcode::SetVccHi: scalar(Vcc + 1u); break;
                case IrOpcode::SetM0: scalar(M0); break;
                case IrOpcode::SetScc: scalar(Scc); break;
                default: written.visible |= isVisible(inst->Opcode()); break;
            }
            if (AddressOpcodeInfoOf(inst->Opcode()).access == AddressAccess::Read) written.visible |= program.Resources().memoryInfo.at(inst->Flags<MemoryFlags>().index).kind == ResourceKind::Scratch;
        }
    }
    if (written.vcc && !written.scalars[Vcc] && !written.scalars[Vcc + 1u]) written.scalars.set(Vcc);
    return written;
}

struct Form {
    std::string name;
    std::vector<std::uint32_t> words;
};

std::vector<Form> formsOf(const DecoderLlvmReference::LlvmReading& reading) {
    const std::vector<std::uint32_t> words(reading.words.begin(), reading.words.begin() + reading.wordCount);
    std::vector<Form> forms{{std::string(reading.text), words}};
    const auto flip = [&](std::string_view what, std::uint32_t word, std::uint32_t bit) {
        auto flipped = words;
        flipped.at(word) ^= 1u << bit;
        forms.push_back({std::string(reading.text) + " with " + std::string(what) + " flipped", std::move(flipped)});
    };
    const auto rewritten = [&](std::string_view what, std::uint32_t source, std::uint32_t second) {
        if (words.size() != 1u) return;
        forms.push_back({std::string(reading.text) + " as " + std::string(what), {(words[0] & ~0x1ffu) | source, second}});
    };
    switch (GetRdnaInstructionFamily(words[0])) {
        case RdnaInstructionFamily::MUBUF:
            flip("glc", 0u, 14u);
            flip("lds", 0u, 16u);
            flip("tfe", 1u, 23u);
            break;
        case RdnaInstructionFamily::MTBUF:
            flip("glc", 0u, 14u);
            flip("tfe", 1u, 23u);
            break;
        case RdnaInstructionFamily::MIMG:
            flip("glc", 0u, 13u);
            flip("tfe", 0u, 16u);
            flip("lwe", 0u, 17u);
            flip("d16", 1u, 31u);
            break;
        case RdnaInstructionFamily::FLAT:
        case RdnaInstructionFamily::SMEM: flip("glc", 0u, 16u); break;
        case RdnaInstructionFamily::VOP1:
        case RdnaInstructionFamily::VOP2:
            rewritten("sdwa", 249u, 0x06061401u);
            rewritten("dpp16", 250u, 0xff00e401u);
            rewritten("dpp8", 233u, 0xfac68801u);
            break;
        case RdnaInstructionFamily::VOPC:
            rewritten("sdwa to s20", 249u, 0x06069401u);
            rewritten("sdwa to vcc", 249u, 0x06060001u);
            break;
        default: break;
    }
    return forms;
}

bool namesOddPair(const RdnaInstruction& instruction, std::uint32_t waveSize) {
    if (waveSize != 64u || instruction.op == RdnaOpcode::VReadlaneB32 || instruction.op == RdnaOpcode::VReadfirstlaneB32) return false;
    if (instruction.family != RdnaInstructionFamily::VOPC && instruction.family != RdnaInstructionFamily::VOP2 && instruction.family != RdnaInstructionFamily::VOP3) return false;
    const auto odd = [](const RdnaOperand& operand) { return operand.kind == RdnaOperandKind::VccHi || (operand.kind == RdnaOperandKind::ScalarRegister && operand.reg % 2u != 0u); };
    return odd(instruction.destination) || odd(instruction.destination2);
}

std::string registersOf(const auto& bits, char bank) {
    std::string text;
    for (std::size_t reg = 0; reg < bits.size(); ++reg) {
        if (bits[reg]) text += (text.empty() ? "" : " ") + std::string(1, bank) + std::to_string(reg);
    }
    return text;
}

}

int main() {
    std::set<RdnaOpcode> translated;
    std::set<RdnaOpcode> refused;
    std::size_t forms = 0;
    std::size_t failures = 0;
    for (const auto& reading : DecoderLlvmReference::LlvmReadings) {
        for (const auto& form : formsOf(reading)) {
            for (const std::uint32_t waveSize : {32u, 64u}) {
                auto code = form.words;
                code.push_back(EndProgram);
                std::optional<Written> written;
                RdnaInstruction instruction;
                try {
                    const auto decoded = RdnaInstructionDecoder{}.Decode(code);
                    instruction = decoded.instructions.front();
                    if (instruction.wordCount != form.words.size() || namesOddPair(instruction, waveSize)) continue;
                    written = translate(decoded, waveSize);
                } catch (const std::exception& error) {
                    refused.insert(reading.op);
                    if (std::getenv("LIST_REFUSED") != nullptr) std::printf("refused %s (wave%u): %s\n", form.name.c_str(), waveSize, error.what());
                    continue;
                }
                translated.insert(reading.op);
                ++forms;
                const auto effects = EffectsAcrossRounds(instruction, waveSize);
                const auto vectors = written->vectors & ~effects.vectors;
                const auto scalars = written->scalars & ~effects.scalars;
                const auto kept = effects.overwritten & ~written->scalars;
                std::string problem;
                if (vectors.any()) problem += " misses " + registersOf(vectors, 'v');
                if (written->anyVector && !effects.vectors.all()) problem += " misses a relative vector write";
                if (scalars.any()) problem += " misses " + registersOf(scalars, 's');
                if (kept.any()) problem += " overwrites nothing in " + registersOf(kept, 's');
                if (written->visible && !effects.runsOnce) problem += " would run in every round";
                if (effects.runsOnce && (written->vectors.any() || (written->scalars & ~std::bitset<128>{}.set(Scc)).any()) && !effects.losesResult) problem += " does not report its lost result";
                if (problem.empty()) continue;
                ++failures;
                std::fprintf(stderr, "split instruction effects: %s (wave%u):%s\n", form.name.c_str(), waveSize, problem.c_str());
            }
        }
    }
    std::string untranslated;
    std::size_t untranslatedCount = 0;
    for (const auto op : refused) {
        if (translated.contains(op)) continue;
        ++untranslatedCount;
        const auto reading = std::ranges::find(DecoderLlvmReference::LlvmReadings, op, &DecoderLlvmReference::LlvmReading::op);
        untranslated += ' ' + std::string(reading->text.substr(0, reading->text.find(' ')));
    }
    std::printf("split instruction effects: %zu opcodes in %zu forms match the translator; %zu opcodes do not translate alone in a compute program:%s\n", translated.size(), forms, untranslatedCount, untranslated.c_str());
    if (translated.size() < MinimumOpcodes) {
        std::fprintf(stderr, "split instruction effects: only %zu opcodes translate, expected at least %zu\n", translated.size(), MinimumOpcodes);
        return 1;
    }
    return failures == 0 ? 0 : 1;
}
