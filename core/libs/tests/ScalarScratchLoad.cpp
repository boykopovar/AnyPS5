#include "Translation/TranslationContext.hpp"
#include "RdnaDecoder/RdnaMemoryOpDecoder.hpp"
#include <array>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

using namespace ShaderRecompiler;

namespace {

void Require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error("scalar scratch load: " + message);
}

void Check(std::uint32_t opcode, RdnaOpcode expected, std::uint32_t dwords) {
    const std::array<std::uint32_t, 2> code{
        (0x3du << 26u) | (opcode << 18u) | (2u << 6u) | 1u,
        (125u << 25u) | 0x10u
    };
    const RdnaInstruction instruction = DecodeRdnaSmem(0u, code, 0u);
    Require(instruction.op == expected, "instruction opcode mismatch");
    Require(instruction.family == RdnaInstructionFamily::SMEM, "instruction family is not SMEM");
    Require(instruction.dataDwordCount == dwords, "instruction dword count mismatch");
    Require(instruction.destination.kind == RdnaOperandKind::ScalarRegister, "destination is not a scalar register");
    Require(instruction.destination.reg == 2u, "destination register index mismatch");
    Require(instruction.source0.kind == RdnaOperandKind::ScalarRegister, "base is not a scalar register");
    Require(instruction.source0.reg == 2u, "base register index mismatch");
    Require(instruction.memoryOffset == 0x10u, "memory offset mismatch");

    IrProgram program;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    TranslationContext context(program, block, 256);
    context.TranslateInstruction(instruction);

    std::uint32_t scratchResources = 0u;
    std::vector<const IrValue*> loads;
    for (const auto* value : block.Instructions()) {
        if (value->Opcode() == IrOpcode::GetScratchResource) ++scratchResources;
        if (value->Opcode() == IrOpcode::LoadAddressU32) loads.push_back(value);
    }
    Require(scratchResources == 1u, "the scratch resource was not fetched exactly once");
    Require(loads.size() == dwords, "the load count does not match the instruction dword count");

    for (std::uint32_t component = 0u; component < dwords; ++component) {
        const MemoryInfo& memory = program.Resources().memoryInfo.at(loads[component]->Flags<MemoryFlags>().index);
        Require(memory.kind == ResourceKind::Scratch, "the component load does not target scratch");
        Require(memory.offset == 0x10u + component * 4u, "the component memory offset mismatch");
        Require(memory.dataDwords == 1u, "the component load spans more than one dword");
        Require(memory.componentIndex == component, "the component index mismatch");

        const IrValue* write = nullptr;
        for (const auto* user : loads[component]->Uses()) {
            if (user->Opcode() == IrOpcode::SetScalarRegister) write = user;
        }
        Require(write != nullptr, "a loaded component was not written to a scalar register");
        Require(write->Argument(0)->Register().bank == RegisterBank::Scalar, "the component target is not in the scalar bank");
        Require(write->Argument(0)->Register().index == 2u + component, "the component destination register mismatch");
    }
}

}

int main() {
    Check(0x05u, RdnaOpcode::SScratchLoadDword, 1u);
    Check(0x06u, RdnaOpcode::SScratchLoadDwordx2, 2u);
    Check(0x07u, RdnaOpcode::SScratchLoadDwordx4, 4u);
    return 0;
}
