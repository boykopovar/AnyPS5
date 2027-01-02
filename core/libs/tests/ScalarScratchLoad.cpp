#include "IntermediateRepresentation/IrOpcode.hpp"
#include "Translation/TranslationContext.hpp"
#include "RdnaDecoder/RdnaMemoryOpDecoder.hpp"
#include <array>
#include <cstdint>
#include <stdexcept>

using namespace ShaderRecompiler;
static void Require(bool value, const char* message = "scalar scratch load regression") { if (!value) throw std::runtime_error(message); }

static bool Immediate(const IrValue* value, std::uint32_t expected) {
    if (value == nullptr) return false;
    const IrValue* resolved = value->Resolve();
    return resolved->HasImmediate() && resolved->ImmediateU32() == expected;
}

static bool ScalarIndex(const IrValue* value, std::uint32_t index) {
    if (value == nullptr) return false;
    const IrValue* resolved = value->Resolve();
    if (resolved->Opcode() != IrOpcode::GetScalarRegister || resolved->ArgumentCount() != 1u) return false;
    const IrValue* reg = resolved->Argument(0)->Resolve();
    return reg->Register().bank == RegisterBank::Scalar && reg->Register().index == index;
}

static void RequireBaseLow(const IrValue* value, bool vccBase) {
    const IrValue* resolved = value == nullptr ? nullptr : value->Resolve();
    if (vccBase) {
        Require(resolved != nullptr && resolved->Opcode() == IrOpcode::GetVccLo, "the scratch base low word does not come from VCC");
        return;
    }
    Require(ScalarIndex(resolved, 2u), "the scratch base low word does not come from s2");
}

static void RequireBaseHigh(const IrValue* value, bool vccBase) {
    const IrValue* resolved = value == nullptr ? nullptr : value->Resolve();
    if (vccBase) {
        Require(resolved != nullptr && resolved->Opcode() == IrOpcode::GetVccHi, "the scratch base high word does not come from VCC");
        return;
    }
    Require(ScalarIndex(resolved, 3u), "the scratch base high word does not come from s3");
}

static bool IsLaneBytes(const IrValue* value, std::uint32_t strideBytes) {
    const IrValue* resolved = value == nullptr ? nullptr : value->Resolve();
    if (resolved == nullptr || resolved->Opcode() != IrOpcode::IMul32 || resolved->ArgumentCount() != 2u) return false;
    const IrValue* left = resolved->Argument(0)->Resolve();
    const IrValue* right = resolved->Argument(1)->Resolve();
    return (left->Opcode() == IrOpcode::LaneId && Immediate(right, strideBytes)) ||
           (right->Opcode() == IrOpcode::LaneId && Immediate(left, strideBytes));
}

static void CheckLoad(std::uint32_t opcode, RdnaOpcode expected, std::uint32_t dwords, bool vccBase) {
    const std::array<std::uint32_t, 2> code{
        (0x3du << 26u) | (opcode << 18u) | (2u << 6u) | (vccBase ? 53u : 1u),
        (8u << 25u) | 0x10u
    };
    const RdnaInstruction instruction = DecodeRdnaSmem(0u, code, 0u);
    Require(instruction.op == expected, "instruction opcode mismatch");
    Require(instruction.family == RdnaInstructionFamily::SMEM, "instruction family is not SMEM");
    Require(instruction.dataDwordCount == dwords, "instruction dword count mismatch");
    Require(instruction.destination.kind == RdnaOperandKind::ScalarRegister, "destination is not a scalar register");
    Require(instruction.destination.reg == 2u, "destination register index mismatch");
    Require(vccBase ? instruction.source0.kind == RdnaOperandKind::VccLo : instruction.source0.kind == RdnaOperandKind::ScalarRegister && instruction.source0.reg == 2u, "base operand mismatch");
    Require(instruction.source1.kind == RdnaOperandKind::ScalarRegister && instruction.source1.reg == 8u, "soffset register mismatch");
    Require(instruction.memoryOffset == 0x10u, "memory offset mismatch");

    IrProgram program;
    program.Info().scratchDwords = 16u;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    TranslationContext context(program, block, 256);
    context.TranslateInstruction(instruction);

    std::uint32_t resources = 0u;
    std::uint32_t loads = 0u;
    std::uint32_t broadcasts = 0u;
    std::uint32_t carryAdds = 0u;
    std::uint32_t scaledLows = 0u;
    std::uint32_t scaledHighs = 0u;
    std::uint32_t signedShifts = 0u;
    const IrValue* baseAdd = nullptr;
    const IrValue* scaledLow = nullptr;
    const IrValue* scaledHigh = nullptr;
    std::array<const IrValue*, 16> loadValues{};
    for (const auto* value : block.Instructions()) {
        if (value->Opcode() == IrOpcode::GetScratchResource) ++resources;
        if (value->Opcode() == IrOpcode::LoadAddressU32) {
            Require(loads < loadValues.size(), "too many scratch loads");
            loadValues[loads] = value;
            ++loads;
        }
        if (value->Opcode() == IrOpcode::ReadFirstLane) ++broadcasts;
        if (value->Opcode() == IrOpcode::IAddCarry32) { baseAdd = value; ++carryAdds; }
        if (value->Opcode() == IrOpcode::ShiftLeftLogical32 && value->ArgumentCount() == 2u &&
            Immediate(value->Argument(1), 6u) && ScalarIndex(value->Argument(0), 8u)) {
            scaledLow = value;
            ++scaledLows;
        }
        if (value->Opcode() == IrOpcode::ShiftRightLogical32 && value->ArgumentCount() == 2u &&
            Immediate(value->Argument(1), 26u) && ScalarIndex(value->Argument(0), 8u)) {
            scaledHigh = value;
            ++scaledHighs;
        }
        if (value->Opcode() == IrOpcode::ShiftRightArithmetic32) ++signedShifts;
    }
    Require(resources == 1u, "the scratch resource was not fetched exactly once");
    Require(loads == dwords, "the load count does not match the instruction dword count");
    Require(broadcasts == dwords, "each component was not broadcast from lane 0");
    Require(carryAdds == 1u && baseAdd != nullptr, "the base carry add was not emitted exactly once");
    Require(scaledLows == 1u && scaledHighs == 1u, "the soffset was not scaled as an unsigned 64-byte offset");
    Require(signedShifts == 0u, "the soffset was sign-extended");

    RequireBaseLow(baseAdd->Argument(0), vccBase);
    const IrValue* addend = baseAdd->Argument(1)->Resolve();
    Require(addend->Opcode() == IrOpcode::ShiftLeftLogical32 && Immediate(addend->Argument(1), 6u) && ScalarIndex(addend->Argument(0), 8u), "the carry add addend is not the scaled soffset");

    for (std::uint32_t component = 0u; component < dwords; ++component) {
        const IrValue* load = loadValues[component];
        Require(load->ArgumentCount() == 4u, "the load argument count mismatch");
        const IrValue* low = load->Argument(1)->Resolve();
        Require(low->Opcode() == IrOpcode::ISub32, "the address low word is not lane-adjusted");
        const IrValue* lowSum = low->Argument(0)->Resolve();
        Require(lowSum->Opcode() == IrOpcode::CompositeExtractU32x2 && lowSum->Argument(0) == baseAdd && Immediate(lowSum->Argument(1), 0u), "the address low word does not extract the carry add low half");
        Require(IsLaneBytes(low->Argument(1), 64u), "the lane adjustment does not subtract the scratch stride");

        const IrValue* high = load->Argument(2)->Resolve();
        Require(high->Opcode() == IrOpcode::IAdd32, "the address high word is not a sum");
        const IrValue* highAddend = high->Argument(1)->Resolve();
        Require(highAddend->Opcode() == IrOpcode::ShiftRightLogical32 && Immediate(highAddend->Argument(1), 26u) && ScalarIndex(highAddend->Argument(0), 8u), "the address high word does not add the scaled soffset high bits");
        const IrValue* carried = high->Argument(0)->Resolve();
        Require(carried->Opcode() == IrOpcode::IAdd32, "the address high word does not add the base with carry");
        RequireBaseHigh(carried->Argument(0), vccBase);
        const IrValue* carry = carried->Argument(1)->Resolve();
        Require(carry->Opcode() == IrOpcode::CompositeExtractU32x2 && carry->Argument(0) == baseAdd && Immediate(carry->Argument(1), 1u), "the carry does not extract the carry add high half");

        const MemoryInfo& memory = program.Resources().memoryInfo.at(load->Flags<MemoryFlags>().index);
        Require(memory.kind == ResourceKind::Scratch, "the component load does not target scratch");
        Require(memory.offset == 0x10u + component * 4u, "the component memory offset mismatch");
        Require(memory.dataDwords == 1u, "the component load spans more than one dword");
        Require(memory.componentIndex == component, "the component index mismatch");
    }
}

static void CheckStore(std::uint32_t opcode, RdnaOpcode expected, std::uint32_t dwords) {
    const std::array<std::uint32_t, 2> code{
        (0x3du << 26u) | (opcode << 18u) | (4u << 6u) | 1u,
        (8u << 25u) | 0x10u
    };
    const RdnaInstruction instruction = DecodeRdnaSmem(0u, code, 0u);
    Require(instruction.op == expected, "store opcode mismatch");
    Require(instruction.family == RdnaInstructionFamily::SMEM, "store family is not SMEM");
    Require(instruction.dataDwordCount == dwords, "store dword count mismatch");
    Require(instruction.destination.kind == RdnaOperandKind::ScalarRegister && instruction.destination.reg == 4u, "store data register mismatch");
    Require(instruction.source0.kind == RdnaOperandKind::ScalarRegister && instruction.source0.reg == 2u, "store base operand mismatch");
    Require(instruction.memoryOffset == 0x10u, "store memory offset mismatch");

    IrProgram program;
    program.Info().scratchDwords = 16u;
    auto& block = program.CreateBlock();
    program.SetEntryBlock(block);
    TranslationContext context(program, block, 256);
    context.TranslateInstruction(instruction);

    std::uint32_t resources = 0u;
    std::uint32_t stores = 0u;
    std::uint32_t carries = 0u;
    std::uint32_t broadcasts = 0u;
    std::array<const IrValue*, 16> storeValues{};
    for (const auto* value : block.Instructions()) {
        if (value->Opcode() == IrOpcode::GetScratchResource) ++resources;
        if (value->Opcode() == IrOpcode::StoreAddressU32) {
            Require(stores < storeValues.size(), "too many scratch stores");
            storeValues[stores] = value;
            ++stores;
        }
        if (value->Opcode() == IrOpcode::IAddCarry32) ++carries;
        if (value->Opcode() == IrOpcode::ReadFirstLane) ++broadcasts;
    }
    Require(resources == 1u, "the scratch resource was not fetched exactly once");
    Require(stores == dwords, "the store count does not match the instruction dword count");
    Require(carries == 1u, "the base carry add was not emitted exactly once");
    Require(broadcasts == 0u, "a scratch store broadcast a loaded value");

    for (std::uint32_t component = 0u; component < dwords; ++component) {
        const IrValue* store = storeValues[component];
        Require(store->ArgumentCount() == 5u, "the store argument count mismatch");
        const IrValue* low = store->Argument(1)->Resolve();
        Require(low->Opcode() == IrOpcode::ISub32 && IsLaneBytes(low->Argument(1), 64u), "the store low word is not lane-adjusted");
        const IrValue* high = store->Argument(2)->Resolve();
        Require(high->Opcode() == IrOpcode::IAdd32, "the store high word is not a sum");
        Require(ScalarIndex(store->Argument(3), 4u + component), "the store data register mismatch");
        const MemoryInfo& memory = program.Resources().memoryInfo.at(store->Flags<MemoryFlags>().index);
        Require(memory.kind == ResourceKind::Scratch, "the component store does not target scratch");
        Require(memory.offset == 0x10u + component * 4u, "the component store offset mismatch");
        Require(memory.dataDwords == 1u, "the component store spans more than one dword");
        Require(memory.componentIndex == component, "the component store index mismatch");
    }
}

int main() {
    CheckLoad(0x05u, RdnaOpcode::SScratchLoadDword, 1u, false);
    CheckLoad(0x06u, RdnaOpcode::SScratchLoadDwordx2, 2u, false);
    CheckLoad(0x07u, RdnaOpcode::SScratchLoadDwordx4, 4u, false);
    CheckLoad(0x05u, RdnaOpcode::SScratchLoadDword, 1u, true);
    CheckLoad(0x06u, RdnaOpcode::SScratchLoadDwordx2, 2u, true);
    CheckLoad(0x07u, RdnaOpcode::SScratchLoadDwordx4, 4u, true);
    CheckStore(0x15u, RdnaOpcode::SScratchStoreDword, 1u);
    CheckStore(0x16u, RdnaOpcode::SScratchStoreDwordx2, 2u);
    CheckStore(0x17u, RdnaOpcode::SScratchStoreDwordx4, 4u);
    return 0;
}