#include "Translation/TranslationContext.hpp"
#include "RdnaDecoder/RdnaImageOpDecoder.hpp"
#include <array>
#include <bit>
#include <stdexcept>
#include <unordered_map>
#include <vector>

using namespace ShaderRecompiler;
static void Require(bool value) { if (!value) throw std::runtime_error("image msaa load regression"); }
static std::uint32_t Word0(std::uint32_t dmask, std::uint32_t dimension) {
    return (0x3cu << 26u) | (dmask << 8u) | (dimension << 3u) | 1u;
}
static RdnaInstruction Decode(std::uint32_t word0, std::uint32_t word1) {
    const std::array<std::uint32_t, 2> code{word0, word1};
    return DecodeRdnaMimg(0u, code, 0u);
}
static bool Rejects(std::uint32_t word0, std::uint32_t word1) {
    try {
        (void)Decode(word0, word1);
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}
struct Form {
    std::uint32_t dmask;
    bool d16;
    std::vector<std::uint32_t> data;
};
static void Check(std::uint32_t dimension, bool a16, std::uint32_t components, std::uint32_t fragmentDword, std::uint32_t fragmentShift, std::uint32_t vdata, const Form& form) {
    const std::uint32_t word1 = (form.d16 ? 0x80000000u : 0u) | (a16 ? 0x40000000u : 0u) | (vdata << 8u);
    const RdnaInstruction instruction = Decode(Word0(form.dmask, dimension), word1);
    Require(instruction.op == RdnaOpcode::ImageMsaaLoad);
    Require(instruction.family == RdnaInstructionFamily::MIMG);
    Require(IsImageOpcode(instruction.op));
    Require(instruction.imageOpcodeId == 0x80u);
    Require(instruction.imageAddressComponents == components);
    Require(instruction.dataComponents == static_cast<std::uint32_t>(std::popcount(form.dmask)));
    Require(instruction.dataDwordCount == form.data.size());
    IrProgram program;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    TranslationContext context(program, block, 256);
    context.TranslateInstruction(instruction);
    std::array<std::uint32_t, 256> registers{};
    registers.fill(0xdeadbeefu);
    const std::uint32_t guestWord = (5u << fragmentShift) | (fragmentShift != 0u ? 2u : 0u);
    registers[fragmentDword] = guestWord;
    std::array<std::uint32_t, 256> expected = registers;
    for (std::size_t index = 0u; index < form.data.size(); ++index) {
        expected[vdata + index] = form.data[index];
    }
    if (form.d16 && std::popcount(form.dmask) % 2 != 0) {
        expected[vdata + form.data.size() - 1u] |= registers[vdata + form.data.size() - 1u] & 0xffff0000u;
    }
    std::unordered_map<const IrValue*, std::uint32_t> values;
    const auto value = [&](const IrValue* source) {
        source = source->Resolve();
        return source->HasImmediate() ? source->ImmediateU32() : values.at(source);
    };
    for (auto* inst : block.Instructions()) {
        switch (inst->Opcode()) {
        case IrOpcode::GetVectorRegister: values[inst] = registers.at(inst->Argument(0)->Register().index); break;
        case IrOpcode::SetVectorRegister: registers.at(inst->Argument(0)->Register().index) = value(inst->Argument(1)); break;
        case IrOpcode::IAdd32: values[inst] = value(inst->Argument(0)) + value(inst->Argument(1)); break;
        case IrOpcode::BitwiseAnd32: values[inst] = value(inst->Argument(0)) & value(inst->Argument(1)); break;
        case IrOpcode::BitwiseOr32: values[inst] = value(inst->Argument(0)) | value(inst->Argument(1)); break;
        case IrOpcode::ShiftLeftLogical32: values[inst] = value(inst->Argument(0)) << value(inst->Argument(1)); break;
        case IrOpcode::SelectU32: values[inst] = value(inst->Argument(1)); break;
        case IrOpcode::CompositeExtractU32x4:
            Require(value(inst->Argument(1)) == 0u);
            values[inst] = value(inst->Argument(0));
            break;
        case IrOpcode::ImageRead: {
            const auto& memory = program.Resources().memoryInfo[inst->Flags<MemoryFlags>().index];
            Require(memory.dmask == 1u && memory.dataDwords == 1u && memory.dataBits == (form.d16 ? 16u : 32u));
            const IrValue* address = inst->Argument(1)->Resolve();
            Require(address->Opcode() == IrOpcode::MakeImageAddress);
            const std::uint32_t word = value(address->Argument(fragmentDword));
            Require(((word ^ guestWord) & ~(7u << fragmentShift)) == 0u);
            values[inst] = 0x1000u + ((word >> fragmentShift) & 7u);
            break;
        }
        default: break;
        }
    }
    Require(registers == expected);
}
int main() {
    const std::array<Form, 7> forms{{
        {0xfu, false, {0x1004u, 0x1005u, 0x1006u, 0x1007u}},
        {0x8u, false, {0x1007u}},
        {0x9u, false, {0x1004u, 0x1007u}},
        {0x1u, false, {0x1004u}},
        {0xfu, true, {0x10051004u, 0x10071006u}},
        {0xau, true, {0x10071005u}},
        {0xeu, true, {0x10061005u, 0x00001007u}},
    }};
    for (const Form& form : forms) {
        for (const std::uint32_t vdata : {0u, 8u}) {
            Check(6u, false, 3u, 2u, 0u, vdata, form);
            Check(7u, false, 4u, 3u, 0u, vdata, form);
            Check(6u, true, 3u, 1u, 0u, vdata, form);
            Check(7u, true, 4u, 1u, 16u, vdata, form);
        }
    }
    Require(Rejects(Word0(0x1u, 1u), 0u));
    Require(Rejects(Word0(0x0u, 6u), 0u));
    Require(Rejects(Word0(0x1u, 6u) | 0x00010000u, 0u));
}
