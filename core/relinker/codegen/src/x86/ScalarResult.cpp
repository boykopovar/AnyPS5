#include <codegen/x86/ScalarResult.hpp>
#include <codegen/x86/ScalarPrefixes.hpp>
#include <codegen/x86/VexEncoding.hpp>
#include <codegen/x86/X64InstructionDecoder.hpp>
#include <codegen/CodegenException.hpp>

namespace Codegen {

namespace {

using namespace VexEncoding;

struct VectorOperation {
    std::uint8_t Map;
    std::uint8_t Prefix;
    std::uint8_t Opcode;
    std::uint8_t Destination;
    bool Memory;
    bool Vex;
};

std::optional<VectorOperation> _decode(const std::span<const std::uint8_t> code) {
    if (const auto vex = VexEncoding::Decode(code.data(), code.size())) {
        const bool storesHalves = vex->Map == Map0F3A && vex->Opcode == 0x1D;
        return VectorOperation{vex->Map, vex->Prefix, vex->Opcode, storesHalves ? vex->Rm : vex->Reg, vex->Memory.has_value(), true};
    }
    const auto legacy = ScalarLowering::ReadLegacyEncoding(code.data(), code.size());
    auto opcode = legacy.Opcode + 1;
    if (opcode + 1 >= code.size() || code[legacy.Opcode] != 0x0F)
        return std::nullopt;
    const auto map = code[opcode] == 0x38 ? Map0F38 : code[opcode] == 0x3A ? Map0F3A : Map0F;
    if (map != Map0F && ++opcode + 1 >= code.size())
        return std::nullopt;
    const auto prefix = legacy.Repeat ? PrefixF3 : legacy.RepeatNot ? PrefixF2 : legacy.OperandSize ? Prefix66 : std::uint8_t{0};
    const auto modrm = code[opcode + 1];
    return VectorOperation{map, prefix, code[opcode], static_cast<std::uint8_t>(((modrm >> 3) & 7) | ((legacy.Rex & 4) << 1)), (modrm >> 6) != 3, false};
}

bool _scalarResult(const VectorOperation& operation) {
    if (operation.Map == Map0F3A)
        return operation.Prefix == Prefix66 && (operation.Opcode == 0x0A || operation.Opcode == 0x0B);
    if (operation.Map != Map0F || operation.Prefix < PrefixF3)
        return false;
    return operation.Opcode == 0x51 || operation.Opcode == 0x5A;
}

bool _restoresRegisters(const VectorOperation& operation) {
    return operation.Map == Map0F && operation.Opcode == 0xAE && operation.Memory && (operation.Destination & 3) == 1;
}

bool _missedWrite(const VectorOperation& operation) {
    if (operation.Map == Map0F && operation.Opcode == 0x12)
        return operation.Prefix == 0 && !operation.Memory;
    if (operation.Map == Map0F3A)
        return operation.Prefix == Prefix66 && operation.Opcode == 0x1D && !operation.Memory;
    if (!operation.Vex || !operation.Memory)
        return false;
    if (operation.Map == Map0F38)
        return operation.Prefix == Prefix66 && operation.Opcode == 0x2A;
    if (operation.Map != Map0F)
        return false;
    switch (operation.Opcode) {
    case 0x10:
    case 0x28: return operation.Prefix <= Prefix66;
    case 0x6F: return operation.Prefix == Prefix66 || operation.Prefix == PrefixF3;
    case 0xF0: return operation.Prefix == PrefixF2;
    default: return false;
    }
}

bool _seenWrite(const VectorOperation& operation) {
    return operation.Map == Map0F && (operation.Opcode == 0x10 || operation.Opcode == 0x28 || (operation.Opcode >= 0x51 && operation.Opcode <= 0x5F));
}

}

bool IsScalarResult(const std::span<const std::uint8_t> instruction) {
    const auto operation = _decode(instruction);
    return operation && _scalarResult(*operation);
}

bool ReloadFollowsScalarResult(const std::span<const std::uint8_t> instruction, std::span<const std::uint8_t> following) {
    const X64InstructionDecoder decoder;
    const auto result = _decode(instruction);
    if (!result || !_scalarResult(*result) || following.empty() || decoder.DecodeInstruction(instruction.data(), instruction.size()).SegmentPrefix != 0)
        return false;
    while (!following.empty()) {
        DecodedInstructionInfo info{};
        try {
            info = decoder.DecodeInstruction(following.data(), following.size());
        } catch (const CodegenException&) {
            return true;
        }
        if (info.FlowKind != ControlFlowKind::Sequential && info.FlowKind != ControlFlowKind::Trap)
            return false;
        if (const auto next = _decode(following.first(info.Length))) {
            const bool same = next->Destination == result->Destination;
            if (_restoresRegisters(*next) || (same && _missedWrite(*next)))
                return true;
            if (same && _seenWrite(*next))
                return false;
        }
        following = following.subspan(info.Length);
    }
    return true;
}

}
