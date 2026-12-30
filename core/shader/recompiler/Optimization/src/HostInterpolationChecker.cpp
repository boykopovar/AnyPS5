#include "Optimization/HostInterpolationChecker.hpp"
#include "IntermediateRepresentation/IdMap.hpp"
#include "IntermediateRepresentation/IrBlock.hpp"
#include "IntermediateRepresentation/IrMetadata/StageIO.hpp"
#include "Optimization/DeadCodeEliminator.hpp"
#include "Optimization/MaskedSelectEliminator.hpp"
#include <algorithm>
#include <array>
#include <vector>

namespace ShaderRecompiler {
namespace {

bool isCopy(const IrValue& value) {
    return value.IsIdentity() || value.Opcode() == IrOpcode::BitCastF32U32 || value.Opcode() == IrOpcode::BitCastU32F32;
}

const IrValue* lookThrough(const IrValue* value) {
    value = value->Resolve();
    while (value->Opcode() == IrOpcode::BitCastF32U32 || value->Opcode() == IrOpcode::BitCastU32F32) value = value->Argument(0)->Resolve();
    return value;
}

const IrValue* partialOf(const IrValue& interpolation) {
    const auto* exec = interpolation.Argument(4)->Resolve();
    const auto* value = lookThrough(interpolation.Argument(3));
    while (value->Opcode() == IrOpcode::SelectU32) {
        if (value->Argument(0)->Resolve() != exec) return value;
        value = lookThrough(value->Argument(1));
    }
    return value;
}

bool isBarycentric(const IrValue& value) {
    if (value.Opcode() != IrOpcode::GetBuiltin) return false;
    return IsBarycentricInput(static_cast<StageInputKind>(value.Argument(0)->Resolve()->ImmediateU32()));
}

StageInputKind barycentricKind(const IrValue& value) {
    return static_cast<StageInputKind>(value.Argument(0)->Resolve()->ImmediateU32());
}

bool isBarycentric(const IrValue& value, StageInputKind pair, std::uint32_t component) {
    return isBarycentric(value) && BarycentricInputOf(barycentricKind(value)) == pair && value.Argument(1)->Resolve()->ImmediateU32() == component;
}

template<typename TAccept>
bool usesAll(const IrValue& value, const TAccept& accept) {
    for (const auto& use : value.OperandUses()) {
        if (isCopy(*use.user)) {
            if (!usesAll(*use.user, accept)) return false;
        } else if (!accept(*use.user, use.operand)) {
            return false;
        }
    }
    return true;
}

bool sameCondition(const IrValue& left, const IrValue& right) {
    return left.Argument(0)->Resolve() == right.Argument(0)->Resolve();
}

bool partialSelect(const IrValue& select) {
    return usesAll(select, [&](const IrValue& user, std::size_t operand) {
        return (user.Opcode() == IrOpcode::InterpolateHostP2 && operand == 3u) || (user.Opcode() == IrOpcode::SelectU32 && operand == 2u && sameCondition(user, select));
    });
}

bool sameParameter(const IrValue& left, const IrValue& right) {
    return left.Argument(0)->Resolve()->ImmediateU32() == right.Argument(0)->Resolve()->ImmediateU32() && left.Argument(1)->Resolve()->ImmediateU32() == right.Argument(1)->Resolve()->ImmediateU32();
}

std::uint32_t firstVertexInputs(const IrProgram& program, const ShaderPixelInputInfo& pixel) {
    std::uint32_t firstVertex = 0;
    std::uint32_t other = 0;
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (inst->Opcode() != IrOpcode::GetInterpolationParameter && inst->Opcode() != IrOpcode::GetInterpolationParameterF16) continue;
            const auto input = inst->Argument(0)->Resolve()->ImmediateU32();
            if (input >= 32u || !pixel.InputIsPassthrough(input) || pixel.InputIsDefault(input)) continue;
            const bool vertexZero = inst->Opcode() == IrOpcode::GetInterpolationParameter && inst->Argument(2)->Resolve()->ImmediateU32() == 2u;
            (vertexZero ? firstVertex : other) |= 1u << input;
        }
    }
    return firstVertex & ~other;
}

bool exact(const IrValue& inst, const IrProgram& program, const ShaderPixelInputInfo& pixel, std::uint32_t firstVertex, std::vector<IrValue*>& selects) {
    if (inst.Opcode() == IrOpcode::InterpolateHostP1) {
        return usesAll(inst, [&](const IrValue& user, std::size_t operand) {
            if (user.Opcode() == IrOpcode::InterpolateHostP2 && operand == 3u) return true;
            if (user.Opcode() != IrOpcode::SelectU32 || operand != 1u || !partialSelect(user)) return false;
            selects.push_back(const_cast<IrValue*>(&user));
            return true;
        });
    }
    if (inst.Opcode() == IrOpcode::GetInterpolationParameter) {
        const auto input = inst.Argument(0)->Resolve()->ImmediateU32();
        return pixel.InputIsDefault(input) || (inst.Argument(2)->Resolve()->ImmediateU32() == 2u && (pixel.InputIsFlat(input) || (input < 32u && (firstVertex >> input & 1u) != 0u)));
    }
    if (inst.Opcode() != IrOpcode::InterpolateHostP2) return true;
    const auto* partial = partialOf(inst);
    if (partial->Opcode() != IrOpcode::InterpolateHostP1 || !sameParameter(inst, *partial)) return false;
    const auto& metadata = program.Metadata();
    const auto kind = pixel.InputIsLinear(inst.Argument(0)->Resolve()->ImmediateU32(), metadata.pixelLinearInputs, metadata.pixelPerspectiveInputs) ? StageInputKind::BaryCoordNoPerspective : StageInputKind::BaryCoordSmooth;
    const auto* i = lookThrough(partial->Argument(2));
    const auto* j = lookThrough(inst.Argument(2));
    return isBarycentric(*i, kind, 0u) && isBarycentric(*j, kind, 1u) && barycentricKind(*i) == barycentricKind(*j);
}

bool sharesSlots(const IrProgram& program, const ShaderPixelInputInfo& pixel, std::uint32_t firstVertex) {
    constexpr std::uint32_t unassigned = 3u;
    std::array<std::uint32_t, 32> interpolation {};
    interpolation.fill(unassigned);
    const auto& metadata = program.Metadata();
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (inst->Opcode() != IrOpcode::GetAttribute && inst->Opcode() != IrOpcode::GetInterpolationParameter) continue;
            const auto input = inst->Argument(0)->Resolve()->ImmediateU32();
            if (input >= pixel.inputNum || pixel.InputIsDefault(input)) continue;
            const auto mode = pixel.InputIsFlat(input) || (input < 32u && (firstVertex >> input & 1u) != 0u) ? 2u : pixel.InputIsLinear(input, metadata.pixelLinearInputs, metadata.pixelPerspectiveInputs) ? 1u : 0u;
            auto& slot = interpolation[pixel.InputSlot(input)];
            if (slot != unassigned && slot != mode) return true;
            slot = mode;
        }
    }
    return false;
}

bool isHostInterpolation(const IrValue& inst) {
    return inst.Opcode() == IrOpcode::InterpolateHostP1 || inst.Opcode() == IrOpcode::InterpolateHostP2;
}

std::uint32_t inputBit(const IrValue& inst) {
    const auto input = inst.Argument(0)->Resolve()->ImmediateU32();
    return input < 32u ? 1u << input : 0u;
}

struct InputPositions {
    std::uint32_t standard = 0;
    std::uint32_t center = 0;
    std::uint32_t sample = 0;

    [[nodiscard]] std::uint32_t Several() const { return (standard & center) | (standard & sample) | (center & sample); }
};

void addPosition(const IrValue& inst, InputPositions& positions) {
    const auto kind = barycentricKind(*lookThrough(inst.Argument(2)));
    const bool center = kind == StageInputKind::BaryCoordSmoothCenter || kind == StageInputKind::BaryCoordNoPerspectiveCenter;
    (center ? positions.center : BarycentricInputOf(kind) != kind ? positions.sample : positions.standard) |= inputBit(inst);
}

bool sharesSlotWithHalfRead(const IrProgram& program, const ShaderPixelInputInfo& pixel, std::uint32_t inputs) {
    std::uint32_t slots = 0;
    for (std::uint32_t input = 0; input < 32u && input < pixel.inputNum; ++input) {
        if ((inputs >> input & 1u) != 0u && !pixel.InputIsDefault(input)) slots |= 1u << pixel.InputSlot(input);
    }
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (inst->Opcode() != IrOpcode::GetInterpolationParameterF16) continue;
            const auto input = inst->Argument(0)->Resolve()->ImmediateU32();
            if (input >= pixel.inputNum || pixel.InputHalfIsDefault(input, inst->Argument(3)->Resolve()->ImmediateU32() != 0u)) continue;
            if ((slots >> pixel.InputSlot(input) & 1u) != 0u) return true;
        }
    }
    return false;
}

void setPositions(IrProgram& program, const InputPositions& positions) {
    program.Metadata().pixelCenterInputs = positions.center;
    program.Metadata().pixelSampleInputs = positions.sample;
}

std::uint32_t withoutSharedSlots(std::uint32_t host, std::uint32_t used, const IrProgram& program, const ShaderPixelInputInfo& pixel) {
    const auto& metadata = program.Metadata();
    const auto declared = [&](std::uint32_t input) { return input < pixel.inputNum && !(pixel.InputIsDefault(input) && (!pixel.InputIsFp16(input) || pixel.InputHalfIsDefault(input, true))); };
    const auto mode = [&](std::uint32_t input) { return pixel.InputIsFlat(input) ? 2u : pixel.InputIsLinear(input, metadata.pixelLinearInputs, metadata.pixelPerspectiveInputs) ? 1u : 0u; };
    std::uint32_t kept = host;
    for (std::uint32_t input = 0; input < 32u; ++input) {
        if ((host >> input & 1u) == 0u || !declared(input)) continue;
        for (std::uint32_t other = 0; other < 32u; ++other) {
            if ((used >> other & 1u) == 0u || !declared(other) || pixel.InputSlot(other) != pixel.InputSlot(input)) continue;
            if ((host >> other & 1u) == 0u || mode(other) != mode(input)) kept &= ~(1u << input);
        }
    }
    return kept;
}

bool isImmediate(const IrValue* value, std::uint32_t bits) {
    return value->HasImmediate() && value->ImmediateU32() == bits;
}

const IrValue* maskedOperand(const IrValue* value, IrOpcode opcode, std::uint32_t bits) {
    if (value->Opcode() != opcode || value->ArgumentCount() != 2u) return nullptr;
    const IrValue* lhs = value->Argument(0)->Resolve();
    const IrValue* rhs = value->Argument(1)->Resolve();
    if (isImmediate(rhs, bits)) return lhs;
    if (isImmediate(lhs, bits)) return rhs;
    return nullptr;
}

const IrValue* bitsOf(const IrValue* value) {
    value = value->Resolve();
    while ((value->Opcode() == IrOpcode::BitCastU32F32 || value->Opcode() == IrOpcode::BitCastF32U32) && value->ArgumentCount() == 1u) value = value->Argument(0)->Resolve();
    return value;
}

bool testsForNan(const IrValue* condition, const IrValue* arm) {
    condition = condition->Resolve();
    const IrValue* bits = bitsOf(arm);
    if (const IrValue* quieted = maskedOperand(bits, IrOpcode::BitwiseOr32, 0x00400000u)) bits = bitsOf(quieted);
    if (condition->Opcode() == IrOpcode::FPIsNan32 && condition->ArgumentCount() == 1u) return bitsOf(condition->Argument(0)) == bits;
    if (condition->Opcode() != IrOpcode::UGreaterThan32 || condition->ArgumentCount() != 2u || !isImmediate(condition->Argument(1)->Resolve(), 0x7f800000u)) return false;
    const IrValue* magnitude = maskedOperand(condition->Argument(0)->Resolve(), IrOpcode::BitwiseAnd32, 0x7fffffffu);
    return magnitude != nullptr && bitsOf(magnitude) == bits;
}

bool isNanGuardSelect(const IrValue& user, std::size_t operand) {
    return operand == 1u && user.ArgumentCount() == 3u && testsForNan(user.Argument(0), user.Argument(1));
}

bool isMagnitudeSpecialCheck(const IrValue& user) {
    return user.Opcode() == IrOpcode::IEqual32 && user.ArgumentCount() == 2u &&
           (maskedOperand(&user, IrOpcode::IEqual32, 0u) != nullptr ||
            maskedOperand(&user, IrOpcode::IEqual32, 0x7f800000u) != nullptr);
}

bool isLog2RepairArm(const IrValue* arm, const IrValue* compared) {
    arm = arm->Resolve();
    if (arm->Opcode() == IrOpcode::SelectU32 && arm->ArgumentCount() == 3u &&
        isMagnitudeSpecialCheck(*arm->Argument(0)->Resolve()) && bitsOf(arm->Argument(1)) == compared) {
        arm = arm->Argument(2)->Resolve();
    }
    const IrValue* inner = bitsOf(arm);
    return inner->Opcode() == IrOpcode::FPLog2 && inner->ArgumentCount() == 1u && bitsOf(inner->Argument(0)) == compared;
}

bool isLog2OneCheck(const IrValue& user) {
    const IrValue* compared = maskedOperand(&user, IrOpcode::IEqual32, 0x3f800000u);
    if (compared == nullptr) return false;
    compared = bitsOf(compared);
    return user.HasUses() && std::ranges::all_of(user.OperandUses(), [&](const auto& use) {
        return use.operand == 0u && use.user->Opcode() == IrOpcode::SelectU32 && use.user->ArgumentCount() == 3u &&
               isImmediate(use.user->Argument(1)->Resolve(), 0u) && isLog2RepairArm(use.user->Argument(2), compared);
    });
}

bool isExactOperation(const IrValue& user) {
    switch (user.Opcode()) {
        case IrOpcode::FFloor32:
        case IrOpcode::FPFloor32:
        case IrOpcode::FPFloor64:
        case IrOpcode::FPTrunc32:
        case IrOpcode::FPTrunc64:
        case IrOpcode::FFract32:
        case IrOpcode::FPFract32:
        case IrOpcode::FPFract64:
        case IrOpcode::FCeil32:
        case IrOpcode::FPCeil32:
        case IrOpcode::FPCeil64:
        case IrOpcode::FPRoundEven32:
        case IrOpcode::FPRoundEven64:
        case IrOpcode::ConvertFToI32:
        case IrOpcode::ConvertFToU32:
        case IrOpcode::ConvertS32F32:
        case IrOpcode::ConvertU32F32:
        case IrOpcode::ConvertS32F64:
        case IrOpcode::ConvertU32F64:
        case IrOpcode::FPOrdEqual32:
        case IrOpcode::FPUnordEqual32:
        case IrOpcode::FPOrdNotEqual32:
        case IrOpcode::FPUnordNotEqual32:
        case IrOpcode::CompareEqual:
        case IrOpcode::CompareNotEqual:
            return true;
        case IrOpcode::IEqual32:
        case IrOpcode::INotEqual32:
            return !isLog2OneCheck(user);
        default:
            return false;
    }
}

bool reachesExactOperation(const IrValue& root) {
    std::vector<const IrValue*> worklist;
    IdMap<IrValue, bool> visited;
    const auto push = [&](const IrValue* value) {
        value = value->Resolve();
        if (visited.Emplace(value, true)) worklist.push_back(value);
    };
    push(&root);
    while (!worklist.empty()) {
        const IrValue* current = worklist.back();
        worklist.pop_back();
        for (const auto& use : current->OperandUses()) {
            const IrValue& user = *use.user;
            if (isExactOperation(user)) return true;
            if (user.IsIdentity() || user.Opcode() == IrOpcode::BitCastU32F32 || user.Opcode() == IrOpcode::BitCastF32U32 ||
                user.Opcode() == IrOpcode::Phi || user.Opcode() == IrOpcode::FPAbs32 || user.Opcode() == IrOpcode::FPNeg32 ||
                user.Opcode() == IrOpcode::ConvertF64F32 || user.Opcode() == IrOpcode::FPMin32 || user.Opcode() == IrOpcode::FPMax32 ||
                user.Opcode() == IrOpcode::FPMinTri32 || user.Opcode() == IrOpcode::FPMaxTri32 || user.Opcode() == IrOpcode::FPMedTri32 ||
                user.Opcode() == IrOpcode::FPSaturate32) {
                push(&user);
            } else if ((user.Opcode() == IrOpcode::Select || user.Opcode() == IrOpcode::SelectU32 || user.Opcode() == IrOpcode::SelectF32) &&
                       (use.operand == 1u || use.operand == 2u) && !isNanGuardSelect(user, use.operand)) {
                push(&user);
            } else if ((user.Opcode() == IrOpcode::ReadFirstLane || user.Opcode() == IrOpcode::ReadLane) && use.operand == 0u) {
                push(&user);
            } else if (maskedOperand(&user, IrOpcode::BitwiseXor32, 0x80000000u) == current) {
                push(&user);
            } else if (maskedOperand(&user, IrOpcode::BitwiseAnd32, 0x7fffffffu) == current) {
                for (const auto& absUse : user.OperandUses()) {
                    const IrValue& absUser = *absUse.user;
                    if (isExactOperation(absUser) && !isMagnitudeSpecialCheck(absUser)) return true;
                    if (absUser.IsIdentity() || absUser.Opcode() == IrOpcode::BitCastF32U32 || absUser.Opcode() == IrOpcode::Phi ||
                        maskedOperand(&absUser, IrOpcode::BitwiseXor32, 0x80000000u) == &user ||
                        ((absUser.Opcode() == IrOpcode::ReadFirstLane || absUser.Opcode() == IrOpcode::ReadLane) && absUse.operand == 0u)) {
                        push(&absUser);
                    } else if ((absUser.Opcode() == IrOpcode::Select || absUser.Opcode() == IrOpcode::SelectU32 || absUser.Opcode() == IrOpcode::SelectF32) &&
                               (absUse.operand == 1u || absUse.operand == 2u) && !isNanGuardSelect(absUser, absUse.operand)) {
                        push(&absUser);
                    }
                }
            }
        }
    }
    return false;
}

bool removeHostInterpolation(IrProgram& program, const std::vector<IrValue*>& selects) {
    for (auto* select : selects) select->ReplaceAllUsesWith(select->Argument(2));
    for (const auto& block : program.Blocks()) {
        auto& instructions = block->Instructions();
        for (auto it = instructions.begin(); it != instructions.end();) {
            IrValue* inst = *it;
            if (inst->Opcode() != IrOpcode::InterpolateHostP2) {
                ++it;
                continue;
            }
            inst->Invalidate();
            inst->SetParent(nullptr);
            it = instructions.erase(it);
        }
    }
    DeadCodeEliminator{}.Eliminate(program);
    if (MaskedSelectEliminator{}.Eliminate(program).removedSelects != 0u) DeadCodeEliminator{}.Eliminate(program);
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (inst->Opcode() == IrOpcode::InterpolateHostP1) return false;
        }
    }
    return true;
}

}

bool HostInterpolationChecker::Lower(IrProgram& program, const ShaderPixelInputInfo& pixel, bool barycentricBuiltins, bool firstVertexFlat, bool refuseExactUses) const {
    if ((program.Metadata().pixelLinearInputs & program.Metadata().pixelPerspectiveInputs) != 0u) return false;
    const auto firstVertex = firstVertexFlat ? firstVertexInputs(program, pixel) : 0u;
    std::vector<IrValue*> selects;
    InputPositions positions;
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (!exact(*inst, program, pixel, firstVertex, selects)) return false;
            if (inst->Opcode() == IrOpcode::InterpolateHostP2) addPosition(*inst, positions);
            if (refuseExactUses && inst->Opcode() == IrOpcode::GetAttribute) {
                const auto input = inst->Argument(0)->Resolve()->ImmediateU32();
                if (input < pixel.inputNum && !pixel.InputIsDefault(input) && !pixel.InputIsFlat(input) &&
                    !(input < 32u && (firstVertex >> input & 1u) != 0u) && reachesExactOperation(*inst)) {
                    return false;
                }
            }
        }
    }
    if (positions.Several() != 0u) return false;
    if (sharesSlots(program, pixel, firstVertex) || sharesSlotWithHalfRead(program, pixel, positions.center | positions.sample)) return false;
    if (!removeHostInterpolation(program, selects)) return false;
    bool smooth = false;
    bool noPerspective = false;
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (!isBarycentric(*inst)) continue;
            const auto kind = static_cast<StageInputKind>(inst->Argument(0)->Resolve()->ImmediateU32());
            if (!barycentricBuiltins || BarycentricInputOf(kind) != kind) return false;
            (kind == StageInputKind::BaryCoordSmooth ? smooth : noPerspective) = true;
        }
    }
    if (smooth && noPerspective) return false;
    program.Metadata().pixelFirstVertexInputs = firstVertex;
    setPositions(program, positions);
    return true;
}

std::uint32_t HostInterpolationChecker::HostInputs(const IrProgram& program, const ShaderPixelInputInfo& pixel, bool refuseExactUses) const {
    std::uint32_t interpolated = 0;
    const auto bothPairs = program.Metadata().pixelLinearInputs & program.Metadata().pixelPerspectiveInputs;
    std::uint32_t perVertex = bothPairs;
    std::vector<IrValue*> selects;
    InputPositions positions;
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (inst->Opcode() == IrOpcode::GetInterpolationParameter || inst->Opcode() == IrOpcode::GetInterpolationParameterF16) perVertex |= inputBit(*inst);
            if (refuseExactUses && inst->Opcode() == IrOpcode::GetAttribute) {
                const auto input = inst->Argument(0)->Resolve()->ImmediateU32();
                if (input < pixel.inputNum && !pixel.InputIsDefault(input) && !pixel.InputIsFlat(input) && reachesExactOperation(*inst)) {
                    perVertex |= inputBit(*inst);
                }
            }
            if (!isHostInterpolation(*inst)) continue;
            interpolated |= inputBit(*inst);
            if ((bothPairs & inputBit(*inst)) == 0u && exact(*inst, program, pixel, 0u, selects)) {
                if (inst->Opcode() == IrOpcode::InterpolateHostP2) addPosition(*inst, positions);
                continue;
            }
            perVertex |= inputBit(*inst);
            if (inst->Opcode() != IrOpcode::InterpolateHostP2) continue;
            if (const auto* partial = partialOf(*inst); partial->Opcode() == IrOpcode::InterpolateHostP1) perVertex |= inputBit(*partial);
        }
    }
    perVertex |= positions.Several();
    return withoutSharedSlots(interpolated & ~perVertex, interpolated | perVertex, program, pixel);
}

bool HostInterpolationChecker::LowerHostInputs(IrProgram& program, const ShaderPixelInputInfo& pixel) const {
    std::vector<IrValue*> selects;
    InputPositions positions;
    for (const auto& block : program.Blocks()) {
        for (const IrValue* inst : block->Instructions()) {
            if (!isHostInterpolation(*inst)) continue;
            if (!exact(*inst, program, pixel, 0u, selects)) return false;
            if (inst->Opcode() == IrOpcode::InterpolateHostP2) addPosition(*inst, positions);
        }
    }
    if (positions.Several() != 0u || !removeHostInterpolation(program, selects)) return false;
    setPositions(program, positions);
    return true;
}

}
