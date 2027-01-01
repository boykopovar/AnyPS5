#include "BdaAbi.hpp"
#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/NanPayloadEliminator.hpp"
#include "Recompiler.hpp"
#include "RdnaDecoder/RdnaInstruction.hpp"
#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <exception>
#include <functional>
#include <initializer_list>
#include <set>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <string_view>
#include <vector>

using namespace ShaderRecompiler;

namespace {

struct Builder {
    IrProgram program;
    IrBlock* block = nullptr;

    Builder() {
        auto& created = program.CreateBlock();
        program.BlockOrder().push_back(&created);
        program.SetEntryBlock(created);
        block = &created;
    }

    IrValue& constant(std::uint32_t value) {
        auto& created = program.CreateValue(IrOpcode::Void, IrType::U32);
        created.SetImmediateU32(value);
        return created;
    }

    IrValue& number(std::uint32_t bits) {
        auto& created = program.CreateValue(IrOpcode::Void, IrType::F32);
        created.SetImmediateF32(std::bit_cast<float>(bits));
        return created;
    }

    IrValue& emit(IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments) {
        auto& created = program.CreateValue(opcode, type);
        for (auto* argument : arguments) created.AddArgument(argument);
        block->AppendInstruction(&created);
        return created;
    }

    IrValue& unknown() {
        return emit(IrOpcode::LaneId, IrType::U32, {});
    }

    IrValue& f32(IrValue& bits) {
        return emit(IrOpcode::BitCastF32U32, IrType::F32, {&bits});
    }

    IrValue& bits(IrValue& value) {
        return emit(IrOpcode::BitCastU32F32, IrType::U32, {&value});
    }

    IrValue& isNan(IrValue& value) {
        return emit(IrOpcode::UGreaterThan32, IrType::Bool, {&emit(IrOpcode::BitwiseAnd32, IrType::U32, {&value, &constant(0x7fffffffu)}), &constant(0x7f800000u)});
    }

    IrValue& isNan16(IrValue& value) {
        return emit(IrOpcode::UGreaterThan32, IrType::Bool, {&emit(IrOpcode::BitwiseAnd32, IrType::U32, {&value, &constant(0x7fffu)}), &constant(0x7c00u)});
    }

    IrValue& select(IrValue& condition, IrValue& taken, IrValue& otherwise) {
        return emit(IrOpcode::SelectU32, IrType::U32, {&condition, &taken, &otherwise});
    }

    IrValue& nanRule(IrOpcode opcode, IrValue& lhs, IrValue& rhs) {
        auto& result = bits(emit(opcode, IrType::F32, {&f32(lhs), &f32(rhs)}));
        auto& nan = select(isNan(rhs), rhs, select(isNan(lhs), lhs, constant(0xffc00000u)));
        return select(isNan(result), nan, result);
    }

    IrValue& convertF32FromF16Bits(IrValue& raw) {
        auto& low = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&raw, &constant(0xffffu)});
        auto& u16 = emit(IrOpcode::ConvertU16U32, IrType::U16, {&low});
        auto& f16 = emit(IrOpcode::BitCastF16U16, IrType::F16, {&u16});
        return emit(IrOpcode::ConvertF32F16, IrType::F32, {&f16});
    }

    IrValue& convertF16BitsFromF32(IrValue& value) {
        auto& f16 = emit(IrOpcode::ConvertF16F32, IrType::F16, {&value});
        auto& u16 = emit(IrOpcode::BitCastU16F16, IrType::U16, {&f16});
        return emit(IrOpcode::ConvertU32U16, IrType::U32, {&u16});
    }

    IrValue& nanRule16(IrOpcode opcode, IrValue& lhs, IrValue& rhs, bool quietInput = false) {
        auto& sum = emit(opcode, IrType::F32, {&convertF32FromF16Bits(lhs), &convertF32FromF16Bits(rhs)});
        auto& word = convertF16BitsFromF32(sum);
        auto& lhsHalf = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&lhs, &constant(0xffffu)});
        auto& rhsHalf = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&rhs, &constant(0xffffu)});
        auto& lhsNanVal = quietInput ? emit(IrOpcode::BitwiseOr32, IrType::U32, {&lhsHalf, &constant(0x0200u)}) : lhsHalf;
        auto& rhsNanVal = quietInput ? emit(IrOpcode::BitwiseOr32, IrType::U32, {&rhsHalf, &constant(0x0200u)}) : rhsHalf;
        auto& s0 = select(isNan16(word), constant(0xfe00u), word);
        auto& s1 = select(isNan16(rhsHalf), rhsNanVal, s0);
        return select(isNan16(lhsHalf), lhsNanVal, s1);
    }

    IrValue& conditionalNanRule16(IrValue& lhs, IrValue& rhs, IrValue& invalid) {
        auto& sum = emit(IrOpcode::FPAdd32, IrType::F32, {&convertF32FromF16Bits(lhs), &convertF32FromF16Bits(rhs)});
        auto& word = convertF16BitsFromF32(sum);
        return select(emit(IrOpcode::LogicalAnd, IrType::Bool, {&isNan16(word), &invalid}), constant(0xfe00u), word);
    }

    IrValue& packLanes16(IrValue& low, IrValue& high) {
        auto& lo = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&low, &constant(0xffffu)});
        auto& hi = emit(IrOpcode::ShiftLeftLogical32, IrType::U32, {&emit(IrOpcode::BitwiseAnd32, IrType::U32, {&high, &constant(0xffffu)}), &constant(16u)});
        return emit(IrOpcode::BitwiseOr32, IrType::U32, {&lo, &hi});
    }

    IrValue& packedNanRule16(IrOpcode opcode, IrValue& lhs, IrValue& rhs) {
        auto& result = emit(opcode, IrType::U32, {&lhs, &rhs});
        auto& lo = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&result, &constant(0xffffu)});
        auto& hi = emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&result, &constant(16u)});
        auto& l0 = emit(IrOpcode::BitFieldUExtract, IrType::U32, {&lhs, &constant(0u), &constant(16u)});
        auto& l1 = emit(IrOpcode::BitFieldUExtract, IrType::U32, {&lhs, &constant(16u), &constant(16u)});
        auto& r0 = emit(IrOpcode::BitFieldUExtract, IrType::U32, {&rhs, &constant(0u), &constant(16u)});
        auto& r1 = emit(IrOpcode::BitFieldUExtract, IrType::U32, {&rhs, &constant(16u), &constant(16u)});
        auto& loFix = select(isNan16(l0), l0, select(isNan16(r0), r0, select(isNan16(lo), constant(0xfe00u), lo)));
        auto& hiFix = select(isNan16(l1), l1, select(isNan16(r1), r1, select(isNan16(hi), constant(0xfe00u), hi)));
        return packLanes16(loFix, hiFix);
    }

    IrValue& clampF16(IrValue& value, bool dx10) {
        auto& magnitude = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&value, &constant(0x7fffu)});
        auto& zero = emit(IrOpcode::LogicalOr, IrType::Bool, {
            &emit(IrOpcode::UGreaterThan32, IrType::Bool, {&value, &constant(0x7fffu)}),
            &emit(IrOpcode::UGreaterThan32, IrType::Bool, {&magnitude, &constant(0x7c00u)}),
        });
        auto& limited = select(emit(IrOpcode::UGreaterThan32, IrType::Bool, {&magnitude, &constant(0x3c00u)}), constant(0x3c00u), value);
        auto& clamped = select(zero, constant(0u), limited);
        return dx10 ? clamped : select(emit(IrOpcode::UGreaterThan32, IrType::Bool, {&magnitude, &constant(0x7c00u)}), value, clamped);
    }

    IrValue& flushF16(IrValue& value) {
        auto& magnitude = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&value, &constant(0x7fffu)});
        auto& tiny = emit(IrOpcode::ULessThan32, IrType::Bool, {&magnitude, &constant(0x0400u)});
        auto& sign = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&value, &constant(0x8000u)});
        return select(tiny, sign, value);
    }

    IrValue& conditionalNanRule(IrValue& lhs, IrValue& rhs) {
        auto& result = emit(IrOpcode::FPMul32, IrType::F32, {&f32(lhs), &f32(rhs)});
        auto& invalid = program.CreateValue(IrOpcode::Void, IrType::U1);
        invalid.SetImmediateBool(false);
        return bits(emit(IrOpcode::NanPropagateF32, IrType::F32, {&result, &constant(5u), &invalid, &f32(lhs), &f32(rhs), &f32(lhs)}));
    }

    IrValue& saturate(IrValue& value) {
        return bits(emit(IrOpcode::FPSaturate32, IrType::F32, {&f32(value)}));
    }

    IrValue& flush(IrValue& value) {
        auto& exponent = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&value, &constant(0x7f800000u)});
        auto& denormal = emit(IrOpcode::IEqual32, IrType::Bool, {&exponent, &constant(0u)});
        auto& sign = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&value, &constant(0x80000000u)});
        return select(denormal, sign, value);
    }

    void keep(IrValue& value) {
        static_cast<void>(emit(IrOpcode::ReferenceU32, IrType::Void, {&value}));
    }

    NanPayloadEliminationStats eliminate(const ShaderPixelInputInfo* pixel = nullptr) {
        return NanPayloadEliminator{}.Eliminate(program, pixel);
    }
};

bool expect(const char* name, bool condition) {
    if (!condition) std::fprintf(stderr, "%s\n", name);
    return condition;
}

bool run(const char* name, const std::function<bool()>& test) {
    try {
        return expect(name, test());
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s: %s\n", name, error.what());
        return false;
    }
}

std::vector<std::uint32_t> Recompiled(std::span<const std::uint32_t> code, bool nativeF16 = false) {
    const std::array<std::uint32_t, 4> userData{0x10000000u, 0x00100000u, 0x40u, 0x00027facu};
    const std::array<std::uint32_t, 4> baseCapabilities{1u, 61u, spv::CapabilityDenormPreserve, spv::CapabilitySignedZeroInfNanPreserve};
    const std::array<std::uint32_t, 7> f16Capabilities{
        1u, 61u, spv::CapabilityDenormPreserve, spv::CapabilitySignedZeroInfNanPreserve,
        spv::CapabilityFloat16, spv::CapabilityInt16, spv::CapabilityRoundingModeRTE,
    };
    const std::array<std::string_view, 1> extensions{"SPV_KHR_storage_buffer_storage_class"};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0x20000u, code, 0, {}};
    request.context.waveSize = 32;
    request.context.floatMode = ShaderFloatMode{0xf0u, true, false, false};
    request.context.userDataBaseRegister = 0;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    request.target.vulkanVersion = 0x00403000u;
    request.target.spirvVersion = 0x00010600u;
    request.target.subgroupSize = 32u;
    request.target.float32DenormPreserve = true;
    request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
    if (nativeF16) request.target.supportedCapabilities = f16Capabilities;
    else request.target.supportedCapabilities = baseCapabilities;
    request.target.supportedExtensions = extensions;
    request.target.maxWorkgroupSize = {1024u, 1024u, 64u};
    request.target.maxWorkgroupInvocations = 1024;
    request.target.maxWorkgroupSharedMemoryBytes = 49152;
    request.layout = {0, 0, 0, 128};
    request.useCache = false;
    const auto result = Recompile(request);
    const auto& words = result.spirv.Words();
    return {words.begin(), words.end()};
}

std::size_t NanTests(std::span<const std::uint32_t> words, std::uint32_t threshold = 0x7f800000u) {
    if (words.size() < 5 || words[0] != spv::MagicNumber) throw std::runtime_error("the recompiler returned no SPIR-V module");
    std::set<std::uint32_t> infinities;
    std::size_t tests = 0;
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> spv::WordCountShift;
        if (count == 0 || count > words.size() - offset) throw std::runtime_error("the recompiler returned a malformed SPIR-V instruction");
        const auto opcode = words[offset] & spv::OpCodeMask;
        if (opcode == spv::OpConstant && count == 4 && words[offset + 3] == threshold) infinities.insert(words[offset + 2]);
        if (opcode == spv::OpFUnordNotEqual && count == 5 && words[offset + 3] == words[offset + 4]) ++tests;
        if (opcode == spv::OpUGreaterThan && count == 5 && infinities.contains(words[offset + 4])) ++tests;
        offset += count;
    }
    return tests;
}

}

int main() {
    bool passed = true;

    passed &= run("an f32 NaN result that is only clamped drops its payload selects", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        b.keep(b.saturate(sum));
        const auto stats = b.eliminate();
        return stats.removedSelects >= 1u && !sum.HasUses();
    });

    passed &= run("conditional NaN repair is removed through a clamp but retained at a raw sink", [] {
        Builder clamped;
        auto& discarded = clamped.conditionalNanRule(clamped.unknown(), clamped.unknown());
        clamped.keep(clamped.saturate(discarded));
        clamped.eliminate();
        Builder raw;
        auto& observed = raw.conditionalNanRule(raw.unknown(), raw.unknown());
        raw.keep(observed);
        raw.eliminate();
        return discarded.Argument(0)->Opcode() != IrOpcode::NanPropagateF32 && observed.Argument(0)->Opcode() == IrOpcode::NanPropagateF32;
    });

    passed &= run("a conditional repair feeding an observed chain stays while a clamped branch is removed", [] {
        Builder b;
        auto& first = b.conditionalNanRule(b.unknown(), b.unknown());
        auto& clamped = b.conditionalNanRule(first, b.unknown());
        auto& observed = b.conditionalNanRule(first, b.unknown());
        b.keep(b.saturate(clamped));
        b.keep(observed);
        b.eliminate();
        return first.Argument(0)->Opcode() == IrOpcode::NanPropagateF32 && observed.Argument(0)->Opcode() == IrOpcode::NanPropagateF32 && clamped.Argument(0)->Opcode() != IrOpcode::NanPropagateF32;
    });

    passed &= run("a clamped repair is removed beside a long chain of observed ones", [] {
        Builder b;
        auto& clamped = b.conditionalNanRule(b.unknown(), b.unknown());
        b.keep(b.saturate(clamped));
        IrValue* link = &b.unknown();
        std::vector<IrValue*> chain;
        for (int index = 0; index < 20; ++index) {
            chain.push_back(&b.conditionalNanRule(*link, b.unknown()));
            link = &b.emit(IrOpcode::BitwiseXor32, IrType::U32, {chain.back(), &b.constant(0x7f800000u)});
        }
        b.keep(*link);
        const auto stats = b.eliminate();
        const bool chainKept = std::ranges::all_of(chain, [](const IrValue* value) { return value->Argument(0)->Opcode() == IrOpcode::NanPropagateF32; });
        return stats.removedSelects == 1u && chainKept && clamped.Argument(0)->Opcode() != IrOpcode::NanPropagateF32;
    });

    passed &= run("a condition shared by every step of a mask chain is evaluated once per step", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        IrValue* mask = &b.emit(IrOpcode::IEqual32, IrType::Bool, {&b.unknown(), &b.constant(1u)});
        for (int step = 0; step < 24; ++step) mask = &b.emit(IrOpcode::LogicalAnd, IrType::Bool, {mask, mask});
        b.keep(b.saturate(b.select(*mask, sum, b.unknown())));
        const auto stats = b.eliminate();
        return stats.removedSelects >= 1u && !sum.HasUses() && stats.conditionSteps != 0u && stats.conditionSteps < 4096u;
    });

    passed &= run("bit work on conditional repair remains observable through a clamp", [] {
        Builder b;
        auto& repaired = b.conditionalNanRule(b.unknown(), b.unknown());
        auto& changed = b.emit(IrOpcode::BitwiseXor32, IrType::U32, {&repaired, &b.constant(0x7f800000u)});
        b.keep(b.saturate(changed));
        b.eliminate();
        return repaired.Argument(0)->Opcode() == IrOpcode::NanPropagateF32;
    });

    passed &= run("an f32 NaN result kept as raw bits keeps every select", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        b.keep(sum);
        return b.eliminate().removedSelects == 0u && sum.HasUses();
    });

    passed &= run("integer work on the result bits keeps the selects", [] {
        Builder b;
        auto& product = b.nanRule(IrOpcode::FPMul32, b.unknown(), b.unknown());
        b.keep(b.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&product, &b.constant(16u)}));
        return b.eliminate().removedSelects == 0u && product.HasUses();
    });

    passed &= run("a sign flip passes the payload on to a raw sink", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        b.keep(b.emit(IrOpcode::BitwiseXor32, IrType::U32, {&sum, &b.constant(0x80000000u)}));
        return b.eliminate().removedSelects == 0u && sum.HasUses();
    });

    passed &= run("exponent and ordered tests of the result only see NaN-ness", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        auto& infinite = b.emit(IrOpcode::IEqual32, IrType::Bool, {&b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&sum, &b.constant(0x7f800000u)}), &b.constant(0x7f800000u)});
        auto& below = b.emit(IrOpcode::FPOrdLessThan32, IrType::Bool, {&b.f32(sum), &b.f32(b.constant(0x3f000000u))});
        b.keep(b.select(b.emit(IrOpcode::LogicalOr, IrType::Bool, {&infinite, &below}), b.constant(1u), b.constant(0u)));
        return b.eliminate().removedSelects >= 1u && !sum.HasUses();
    });

    passed &= run("a NaN test in one iteration does not hide a payload carried from the iteration before", [] {
        for (const bool carried : {true, false}) {
            Builder b;
            auto& entry = *b.block;
            auto& loop = b.program.CreateBlock();
            auto& exit = b.program.CreateBlock();
            b.program.BlockOrder().push_back(&loop);
            b.program.BlockOrder().push_back(&exit);
            entry.AddBranch(&loop);
            loop.AddBranch(&loop);
            loop.AddBranch(&exit);
            b.block = &loop;
            auto& previous = b.emit(IrOpcode::Phi, IrType::U32, {});
            auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
            auto& next = b.emit(IrOpcode::IAdd32, IrType::U32, {&sum, &b.constant(1u)});
            previous.AddPhiOperand(&entry, &b.constant(0u));
            previous.AddPhiOperand(&loop, &next);
            b.keep(b.select(b.isNan(sum), b.constant(0u), carried ? previous : next));
            const auto stats = b.eliminate();
            if (carried ? stats.removedSelects != 0u || !sum.HasUses() : stats.removedSelects == 0u || sum.HasUses()) return false;
        }
        return true;
    });

    passed &= run("a flush to a signed zero passes a NaN through unchanged", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        b.keep(b.saturate(b.flush(sum)));
        return b.eliminate().removedSelects >= 1u && !sum.HasUses();
    });

    passed &= run("a minimum or maximum against a number never returns the NaN", [] {
        for (const auto opcode : {IrOpcode::FPMin32, IrOpcode::FPMax32, IrOpcode::FPMinTri32, IrOpcode::FPMaxTri32, IrOpcode::FPMedTri32}) {
            const bool ternary = opcode != IrOpcode::FPMin32 && opcode != IrOpcode::FPMax32;
            for (std::size_t position = 0; position < (ternary ? 3u : 2u); ++position) {
                Builder b;
                auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
                std::array<IrValue*, 3> arguments{&b.f32(sum), &b.f32(sum), &b.f32(sum)};
                arguments[position] = &b.number(0x3f000000u);
                auto& result = ternary ? b.emit(opcode, IrType::F32, {arguments[0], arguments[1], arguments[2]}) : b.emit(opcode, IrType::F32, {arguments[0], arguments[1]});
                b.keep(b.bits(result));
                b.eliminate();
                if (sum.HasUses()) return false;
            }
        }
        return true;
    });

    passed &= run("a minimum or maximum that can return the NaN keeps the selects at a raw sink", [] {
        for (const auto opcode : {IrOpcode::FPMin32, IrOpcode::FPMax32, IrOpcode::FPMinTri32, IrOpcode::FPMaxTri32, IrOpcode::FPMedTri32}) {
            const bool ternary = opcode != IrOpcode::FPMin32 && opcode != IrOpcode::FPMax32;
            for (const bool nanConstant : {false, true}) {
                Builder b;
                auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
                auto& other = nanConstant ? b.number(0x7fc00000u) : b.f32(b.unknown());
                b.keep(b.bits(ternary ? b.emit(opcode, IrType::F32, {&b.f32(sum), &other, &other}) : b.emit(opcode, IrType::F32, {&b.f32(sum), &other})));
                b.eliminate();
                if (!sum.HasUses()) return false;
            }
        }
        return true;
    });

    passed &= run("a pack that rounds toward zero keeps its two halves apart", [] {
        for (const bool observeHigh : {false, true}) {
            Builder b;
            auto& low = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
            auto& high = b.nanRule(IrOpcode::FPMul32, b.unknown(), b.unknown());
            auto& packed = b.emit(IrOpcode::PackFloat2x16Rtz, IrType::U32, {&b.f32(low), &b.f32(high)});
            auto& lowHalf = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&packed, &b.constant(0xffffu)});
            auto& highHalf = b.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&packed, &b.constant(16u)});
            b.keep(observeHigh ? highHalf : lowHalf);
            b.keep(b.clampF16(observeHigh ? lowHalf : highHalf, true));
            b.eliminate();
            if ((observeHigh ? low : high).HasUses() || !(observeHigh ? high : low).HasUses()) return false;
        }
        return true;
    });

    passed &= run("bit work before a pack that rounds toward zero keeps the selects", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        auto& changed = b.emit(IrOpcode::BitwiseXor32, IrType::U32, {&sum, &b.constant(0x7f800000u)});
        auto& packed = b.emit(IrOpcode::PackFloat2x16Rtz, IrType::U32, {&b.f32(changed), &b.number(0x3f800000u)});
        b.keep(b.clampF16(b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&packed, &b.constant(0xffffu)}), true));
        b.eliminate();
        return sum.HasUses();
    });

    passed &= run("an f16 NaN result reinterpreted as f32 for a pack that rounds toward zero keeps its selects", [] {
        Builder b;
        auto& sum = b.nanRule16(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        auto& packed = b.emit(IrOpcode::PackFloat2x16Rtz, IrType::U32, {&b.f32(sum), &b.number(0x3f800000u)});
        b.keep(b.clampF16(b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&packed, &b.constant(0xffffu)}), true));
        b.eliminate();
        return sum.HasUses();
    });

    passed &= run("bit work on the non-NaN arm of a NaN guard is never taken for a NaN", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        auto& halved = b.emit(IrOpcode::ISub32, IrType::U32, {&sum, &b.constant(0x00800000u)});
        b.keep(b.saturate(b.select(b.isNan(sum), sum, halved)));
        return b.eliminate().removedSelects >= 1u && !sum.HasUses();
    });

    passed &= run("bit work outside a NaN guard reaches the clamp and keeps the selects", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        auto& halved = b.emit(IrOpcode::ISub32, IrType::U32, {&sum, &b.constant(0x00800000u)});
        b.keep(b.saturate(halved));
        return b.eliminate().removedSelects == 0u && sum.HasUses();
    });

    passed &= run("a NaN result feeding a later NaN rule is removed only when that rule's result is unobserved", [] {
        Builder b;
        auto& first = b.nanRule(IrOpcode::FPMul32, b.unknown(), b.unknown());
        auto& second = b.nanRule(IrOpcode::FPAdd32, first, b.unknown());
        auto& third = b.nanRule(IrOpcode::FPAdd32, first, b.unknown());
        b.keep(b.saturate(second));
        b.keep(third);
        b.eliminate();
        return first.HasUses() && third.HasUses() && !second.HasUses();
    });

    passed &= run("an integer compare of the raw result bits sees the payload and keeps the selects", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        auto& same = b.emit(IrOpcode::IEqual32, IrType::Bool, {&sum, &b.constant(0x7fc00000u)});
        b.keep(b.select(same, b.constant(1u), b.constant(0u)));
        return b.eliminate().removedSelects == 0u && sum.HasUses();
    });

    passed &= run("an integer compare of the raw result bits with a number gives the same answer for every NaN", [] {
        for (const auto opcode : {IrOpcode::IEqual32, IrOpcode::INotEqual32}) {
            Builder b;
            auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
            auto& one = b.emit(opcode, IrType::Bool, {&sum, &b.constant(0x3f800000u)});
            b.keep(b.select(one, b.constant(1u), b.constant(0u)));
            b.eliminate();
            if (sum.HasUses()) return false;
        }
        return true;
    });

    passed &= run("an xor that clears the exponent turns the payload into a value the clamp sees", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        auto& flipped = b.emit(IrOpcode::BitwiseXor32, IrType::U32, {&sum, &b.constant(0x7f800000u)});
        b.keep(b.saturate(flipped));
        return b.eliminate().removedSelects == 0u && sum.HasUses();
    });

    passed &= run("a compare of the magnitude against a constant inside the NaN range keeps the selects", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        auto& magnitude = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&sum, &b.constant(0x7fffffffu)});
        auto& above = b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&magnitude, &b.constant(0x7fc00000u)});
        b.keep(b.select(above, b.constant(1u), b.constant(0u)));
        return b.eliminate().removedSelects == 0u && sum.HasUses();
    });

    passed &= run("a compare of the magnitude against the infinity bits gives the same answer for every NaN", [] {
        Builder b;
        auto& sum = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
        auto& magnitude = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&sum, &b.constant(0x7fffffffu)});
        auto& above = b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&magnitude, &b.constant(0x7f800000u)});
        b.keep(b.select(above, b.constant(1u), b.constant(0u)));
        return b.eliminate().removedSelects >= 1u && !sum.HasUses();
    });

    passed &= run("an f16 NaN result clamped with dx10Clamp drops all payload selects", [] {
        Builder b;
        auto& sum = b.nanRule16(IrOpcode::FPAdd32, b.unknown(), b.unknown(), true);
        b.keep(b.clampF16(sum, true));
        return b.eliminate().removedSelects == 3u && !sum.HasUses();
    });

    passed &= run("an f16 NaN result clamped without dx10Clamp keeps its payload selects", [] {
        Builder b;
        auto& sum = b.nanRule16(IrOpcode::FPAdd32, b.unknown(), b.unknown(), true);
        b.keep(b.clampF16(sum, false));
        return b.eliminate().removedSelects == 0u && sum.HasUses();
    });

    passed &= run("an f16 NaN result stored raw keeps its payload selects", [] {
        Builder b;
        auto& sum = b.nanRule16(IrOpcode::FPAdd32, b.unknown(), b.unknown(), false);
        b.keep(sum);
        return b.eliminate().removedSelects == 0u && sum.HasUses();
    });

    passed &= run("conditional f16 NaN repair is removed through clampF16 and kept when raw", [] {
        Builder clamped;
        auto& invalidFlag = clamped.emit(IrOpcode::IEqual32, IrType::Bool, {&clamped.unknown(), &clamped.constant(1u)});
        auto& discarded = clamped.conditionalNanRule16(clamped.unknown(), clamped.unknown(), invalidFlag);
        clamped.keep(clamped.clampF16(discarded, true));
        const auto clampedStats = clamped.eliminate();
        Builder raw;
        auto& rawFlag = raw.emit(IrOpcode::IEqual32, IrType::Bool, {&raw.unknown(), &raw.constant(1u)});
        auto& observed = raw.conditionalNanRule16(raw.unknown(), raw.unknown(), rawFlag);
        raw.keep(observed);
        const auto rawStats = raw.eliminate();
        return clampedStats.removedSelects == 1u && !discarded.HasUses() && rawStats.removedSelects == 0u && observed.HasUses();
    });

    passed &= run("an f16 NaN result flushed to signed zero and clamped drops its selects", [] {
        Builder b;
        auto& sum = b.nanRule16(IrOpcode::FPAdd32, b.unknown(), b.unknown(), true);
        b.keep(b.clampF16(b.flushF16(sum), true));
        return b.eliminate().removedSelects == 3u && !sum.HasUses();
    });

    passed &= run("an f16 NaN overflow guard that is only clamped drops its selects", [] {
        Builder b;
        auto& sum = b.nanRule16(IrOpcode::FPAdd32, b.unknown(), b.unknown(), true);
        auto& magnitude = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&sum, &b.constant(0x7fffu)});
        auto& overflow = b.emit(IrOpcode::LogicalAnd, IrType::Bool, {
            &b.emit(IrOpcode::IEqual32, IrType::Bool, {&magnitude, &b.constant(0x7c00u)}),
            &b.emit(IrOpcode::INotEqual32, IrType::Bool, {&b.unknown(), &b.constant(1u)}),
        });
        auto& guarded = b.select(overflow, b.emit(IrOpcode::BitwiseOr32, IrType::U32, {&b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&sum, &b.constant(0x8000u)}), &b.constant(0x7bffu)}), sum);
        b.keep(b.clampF16(guarded, true));
        return b.eliminate().removedSelects == 3u && !sum.HasUses();
    });

    passed &= run("an f16 NaN converted to f32 and saturated drops selects but raw f32 bits keep them", [] {
        Builder sat;
        auto& sumSat = sat.nanRule16(IrOpcode::FPAdd32, sat.unknown(), sat.unknown(), true);
        sat.keep(sat.saturate(sat.bits(sat.convertF32FromF16Bits(sumSat))));
        const auto satStats = sat.eliminate();
        Builder raw;
        auto& sumRaw = raw.nanRule16(IrOpcode::FPAdd32, raw.unknown(), raw.unknown(), true);
        raw.keep(raw.bits(raw.convertF32FromF16Bits(sumRaw)));
        const auto rawStats = raw.eliminate();
        return satStats.removedSelects == 3u && !sumSat.HasUses() && rawStats.removedSelects == 0u && sumRaw.HasUses();
    });

    passed &= run("packed f16 lane isolation drops selects only on the clamped lane", [] {
        const auto laneIsSelect = [](const IrValue& packed, bool highLane) {
            const IrValue* value = packed.Argument(highLane ? 1u : 0u)->Resolve()->Argument(0)->Resolve();
            if (highLane) value = value->Argument(0)->Resolve();
            return value->Opcode() == IrOpcode::SelectU32;
        };

        Builder lowClamped;
        auto& packedLow = lowClamped.packedNanRule16(IrOpcode::FPAdd16x2, lowClamped.unknown(), lowClamped.unknown());
        lowClamped.keep(lowClamped.clampF16(lowClamped.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&packedLow, &lowClamped.constant(0xffffu)}), true));
        lowClamped.keep(lowClamped.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&packedLow, &lowClamped.constant(16u)}));
        const auto lowStats = lowClamped.eliminate();
        if (lowStats.removedSelects != 3u || laneIsSelect(packedLow, false) || !laneIsSelect(packedLow, true)) return false;

        Builder highClamped;
        auto& packedHigh = highClamped.packedNanRule16(IrOpcode::FPAdd16x2, highClamped.unknown(), highClamped.unknown());
        highClamped.keep(highClamped.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&packedHigh, &highClamped.constant(0xffffu)}));
        highClamped.keep(highClamped.clampF16(highClamped.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&packedHigh, &highClamped.constant(16u)}), true));
        const auto highStats = highClamped.eliminate();
        return highStats.removedSelects == 3u && laneIsSelect(packedHigh, false) && !laneIsSelect(packedHigh, true);
    });

    passed &= run("chained packed f16 math clamped on both lanes drops selects while an observed branch stays", [] {
        Builder b;
        auto& first = b.packedNanRule16(IrOpcode::FPAdd16x2, b.unknown(), b.unknown());
        auto& clampedProduct = b.packedNanRule16(IrOpcode::FPMul16x2, first, b.unknown());
        auto& observedProduct = b.packedNanRule16(IrOpcode::FPMul16x2, first, b.unknown());
        b.keep(b.clampF16(b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&clampedProduct, &b.constant(0xffffu)}), true));
        b.keep(b.clampF16(b.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&clampedProduct, &b.constant(16u)}), true));
        b.keep(observedProduct);
        const auto stats = b.eliminate();
        const auto hasSelect = [](const IrValue& packed) {
            const IrValue* lo = packed.Argument(0)->Resolve()->Argument(0)->Resolve();
            const IrValue* hi = packed.Argument(1)->Resolve()->Argument(0)->Resolve()->Argument(0)->Resolve();
            return lo->Opcode() == IrOpcode::SelectU32 || hi->Opcode() == IrOpcode::SelectU32;
        };
        return stats.removedSelects == 6u && !hasSelect(clampedProduct) && hasSelect(observedProduct) && hasSelect(first);
    });

    passed &= run("f16 quiet bit, sign bit, xor exponent clear, equality, and in-range compare keep selects", [] {
        Builder quietBit;
        auto& qSum = quietBit.nanRule16(IrOpcode::FPAdd32, quietBit.unknown(), quietBit.unknown(), true);
        quietBit.keep(quietBit.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&qSum, &quietBit.constant(0x0200u)}));
        if (quietBit.eliminate().removedSelects != 0u || !qSum.HasUses()) return false;

        Builder signBit;
        auto& sSum = signBit.nanRule16(IrOpcode::FPAdd32, signBit.unknown(), signBit.unknown(), false);
        signBit.keep(signBit.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&sSum, &signBit.constant(0x8000u)}));
        if (signBit.eliminate().removedSelects != 0u || !sSum.HasUses()) return false;

        Builder clearedExp;
        auto& xSum = clearedExp.nanRule16(IrOpcode::FPAdd32, clearedExp.unknown(), clearedExp.unknown(), false);
        clearedExp.keep(clearedExp.clampF16(clearedExp.emit(IrOpcode::BitwiseXor32, IrType::U32, {&xSum, &clearedExp.constant(0x7c00u)}), true));
        if (clearedExp.eliminate().removedSelects != 0u || !xSum.HasUses()) return false;

        Builder equalCheck;
        auto& eSum = equalCheck.nanRule16(IrOpcode::FPAdd32, equalCheck.unknown(), equalCheck.unknown(), false);
        equalCheck.keep(equalCheck.select(equalCheck.emit(IrOpcode::IEqual32, IrType::Bool, {&eSum, &equalCheck.constant(0x7e00u)}), equalCheck.constant(1u), equalCheck.constant(0u)));
        if (equalCheck.eliminate().removedSelects != 0u || !eSum.HasUses()) return false;

        Builder rangeCompare;
        auto& rSum = rangeCompare.nanRule16(IrOpcode::FPAdd32, rangeCompare.unknown(), rangeCompare.unknown(), false);
        auto& rMag = rangeCompare.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&rSum, &rangeCompare.constant(0x7fffu)});
        rangeCompare.keep(rangeCompare.select(rangeCompare.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&rMag, &rangeCompare.constant(0x7e00u)}), rangeCompare.constant(1u), rangeCompare.constant(0u)));
        if (rangeCompare.eliminate().removedSelects != 0u || !rSum.HasUses()) return false;

        Builder upperDiff;
        auto& uIn = upperDiff.unknown();
        auto& withHigh = upperDiff.emit(IrOpcode::BitwiseOr32, IrType::U32, {&uIn, &upperDiff.constant(0x3c000000u)});
        auto& mixedSelect = upperDiff.select(upperDiff.isNan16(uIn), upperDiff.constant(0xfe00u), withHigh);
        upperDiff.keep(upperDiff.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&mixedSelect, &upperDiff.constant(16u)}));
        if (upperDiff.eliminate().removedSelects != 0u || !mixedSelect.HasUses()) return false;

        return true;
    });

    passed &= run("PackHalf2x16 keeps selects when both components share a cause through bitcasts", [] {
        for (const bool reversePairOrder : {false, true}) {
            for (const bool observeHigh : {false, true}) {
                Builder b;
                auto& s = b.nanRule(IrOpcode::FPAdd32, b.unknown(), b.unknown());
                auto& a = b.f32(s);
                auto& bitcastChain = b.f32(b.bits(a));
                auto& pair = reversePairOrder
                    ? b.emit(IrOpcode::CompositeConstructF32x2, IrType::F32x2, {&bitcastChain, &a})
                    : b.emit(IrOpcode::CompositeConstructF32x2, IrType::F32x2, {&a, &bitcastChain});
                auto& packed = b.emit(IrOpcode::PackHalf2x16, IrType::U32, {&pair});
                auto& low = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&packed, &b.constant(0xffffu)});
                auto& high = b.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&packed, &b.constant(16u)});
                b.keep(observeHigh ? b.clampF16(low, true) : low);
                b.keep(observeHigh ? high : b.clampF16(high, true));
                if (b.eliminate().removedSelects != 0u || !s.HasUses()) return false;
            }
        }
        return true;
    });

    passed &= run("zeroUpper16 rejects out-of-range shift and bitfield extract counts", [] {
        Builder oversizedShift;
        auto& sIn = oversizedShift.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&oversizedShift.unknown(), &oversizedShift.constant(32u)});
        auto& sSel = oversizedShift.select(oversizedShift.isNan16(sIn), oversizedShift.constant(0xfe00u), sIn);
        oversizedShift.keep(oversizedShift.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&sSel, &oversizedShift.constant(16u)}));
        if (oversizedShift.eliminate().removedSelects != 0u || !sSel.HasUses()) return false;

        Builder overflowingExtract;
        auto& eIn = overflowingExtract.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&overflowingExtract.unknown(), &overflowingExtract.constant(24u), &overflowingExtract.constant(16u)});
        auto& eSel = overflowingExtract.select(overflowingExtract.isNan16(eIn), overflowingExtract.constant(0xfe00u), eIn);
        overflowingExtract.keep(overflowingExtract.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&eSel, &overflowingExtract.constant(16u)}));
        if (overflowingExtract.eliminate().removedSelects != 0u || !eSel.HasUses()) return false;

        Builder dynamicOffset;
        auto& dIn = dynamicOffset.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&dynamicOffset.unknown(), &dynamicOffset.unknown(), &dynamicOffset.constant(16u)});
        auto& dSel = dynamicOffset.select(dynamicOffset.isNan16(dIn), dynamicOffset.constant(0xfe00u), dIn);
        dynamicOffset.keep(dynamicOffset.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&dSel, &dynamicOffset.constant(16u)}));
        if (dynamicOffset.eliminate().removedSelects != 0u || !dSel.HasUses()) return false;

        Builder validExtract;
        auto& vIn = validExtract.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&validExtract.unknown(), &validExtract.constant(16u), &validExtract.constant(16u)});
        auto& vSel = validExtract.select(validExtract.isNan16(vIn), validExtract.constant(0xfe00u), vIn);
        validExtract.keep(validExtract.clampF16(vSel, true));
        if (validExtract.eliminate().removedSelects != 1u || vSel.HasUses()) return false;

        return true;
    });

    passed &= run("quiet-bit xor on widened f16 or f32 NaNs keeps repair selects", [] {
        Builder widened;
        auto& u = widened.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&widened.unknown(), &widened.constant(0xffffu)});
        auto& sel = widened.select(widened.isNan16(u), widened.constant(0x7e00u), u);
        auto& widenedBits = widened.bits(widened.convertF32FromF16Bits(sel));
        widened.keep(widened.saturate(widened.emit(IrOpcode::BitwiseXor32, IrType::U32, {&widenedBits, &widened.constant(0x00400000u)})));
        const auto widenedStats = widened.eliminate();
        if (widenedStats.candidates == 0u || widenedStats.removedSelects != 0u || !sel.HasUses()) return false;

        Builder float32;
        auto& sum = float32.nanRule(IrOpcode::FPAdd32, float32.unknown(), float32.unknown());
        float32.keep(float32.saturate(float32.emit(IrOpcode::BitwiseXor32, IrType::U32, {&sum, &float32.constant(0x00400000u)})));
        if (float32.eliminate().removedSelects != 0u || !sum.HasUses()) return false;

        return true;
    });

    passed &= run("through Recompile, clamped add and multiply stored to a buffer drops the NaN tests an unclamped one keeps", [] {
        std::array<std::uint32_t, 6> clamped{
            0x06020100u,
            0xd5038002u, 0x00020301u,
            0xe0700000u, 0x80000200u,
            0xbf810000u,
        };
        std::array<std::uint32_t, 6> unclamped{
            0x06020100u,
            0xd5030002u, 0x00020301u,
            0xe0700000u, 0x80000200u,
            0xbf810000u,
        };
        for (const auto opcode : {0xd5030002u, 0xd5080002u}) {
            clamped[1] = opcode | 0x8000u;
            unclamped[1] = opcode;
            const auto kept = NanTests(Recompiled(unclamped));
            const auto left = NanTests(Recompiled(clamped));
            if (left != 0u || kept == 0u) {
                std::fprintf(stderr, "  opcode %08x: %zu NaN tests with clamp, %zu without; expected none with clamp and some without\n", opcode, left, kept);
                return false;
            }
        }
        return true;
    });

    passed &= run("through Recompile, clamped scalar and packed f16 shaders drop the NaN tests unclamped ones keep", [] {
        for (const bool nativeF16 : {false, true}) {
            std::array<std::uint32_t, 6> scalarClamped{
                0x06020100u,
                0xd5328002u, 0x00020301u,
                0xe0700000u, 0x80000200u,
                0xbf810000u,
            };
            std::array<std::uint32_t, 6> scalarUnclamped{
                0x06020100u,
                0xd5320002u, 0x00020301u,
                0xe0700000u, 0x80000200u,
                0xbf810000u,
            };
            for (const auto opcode : {0xd5320002u, 0xd5350002u}) {
                scalarClamped[1] = opcode | 0x8000u;
                scalarUnclamped[1] = opcode;
                const auto kept = NanTests(Recompiled(scalarUnclamped, nativeF16), 0x7c00u);
                const auto left = NanTests(Recompiled(scalarClamped, nativeF16), 0x7c00u);
                if (kept <= 1u || left != 1u) {
                    std::fprintf(stderr, "  scalar f16 (native=%d) %08x: %zu NaN16 tests with clamp, %zu without\n", nativeF16 ? 1 : 0, opcode, left, kept);
                    return false;
                }
            }
            const std::array<std::uint32_t, 8> packedUnclamped{
                0x06020100u,
                0xcc0f4002u, 0x18020301u,
                0xcc104002u, 0x18020302u,
                0xe0700000u, 0x80000200u,
                0xbf810000u,
            };
            const std::array<std::uint32_t, 8> packedClamped{
                0x06020100u,
                0xcc0f4002u, 0x18020301u,
                0xcc10c002u, 0x18020302u,
                0xe0700000u, 0x80000200u,
                0xbf810000u,
            };
            const auto packedKept = NanTests(Recompiled(packedUnclamped, nativeF16), 0x7c00u);
            const auto packedLeft = NanTests(Recompiled(packedClamped, nativeF16), 0x7c00u);
            if (packedKept <= packedLeft || (nativeF16 ? packedLeft > 2u : packedLeft != 0u)) {
                std::fprintf(stderr, "  packed f16 (native=%d): %zu NaN16 tests with clamp, %zu without\n", nativeF16 ? 1 : 0, packedLeft, packedKept);
                return false;
            }
        }
        return true;
    });

    passed &= run("clamped FMA, MAD, transcendentals, and min/max drop upstream NaN payload selects", [] {
        for (const auto opcode : {IrOpcode::FPFma32, IrOpcode::FPMad32}) {
            Builder b;
            auto& repaired = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& fused = b.bits(b.emit(opcode, IrType::F32, {&b.f32(repaired), &b.f32(b.unknown()), &b.f32(b.unknown())}));
            b.keep(b.saturate(fused));
            b.eliminate();
            if (repaired.Argument(0)->Opcode() == IrOpcode::NanPropagateF32) return false;
        }
        for (const auto opcode : {IrOpcode::FPRecip32, IrOpcode::FPRecipIFlag32, IrOpcode::FPRecipSqrt32, IrOpcode::FPSin, IrOpcode::FPCos, IrOpcode::FPLog2}) {
            Builder b;
            auto& repaired = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& unary = b.bits(b.emit(opcode, IrType::F32, {&b.f32(repaired)}));
            b.keep(b.saturate(unary));
            b.eliminate();
            if (repaired.Argument(0)->Opcode() == IrOpcode::NanPropagateF32) return false;
        }
        for (const auto opcode : {IrOpcode::FPMin32, IrOpcode::FPMax32}) {
            Builder b;
            auto& repaired = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& reduced = b.bits(b.emit(opcode, IrType::F32, {&b.f32(repaired), &b.f32(b.unknown())}));
            b.keep(b.saturate(reduced));
            b.eliminate();
            if (repaired.Argument(0)->Opcode() == IrOpcode::NanPropagateF32) return false;
        }
        return true;
    });

    passed &= run("extracting a lane from a composite keeps payload tracking per lane", [] {
        Builder b;
        auto& repaired = b.conditionalNanRule(b.unknown(), b.unknown());
        auto& packed = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&repaired, &b.unknown(), &b.unknown(), &b.unknown()});
        auto& extracted = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&packed, &b.constant(0u)});
        b.keep(b.saturate(extracted));
        b.eliminate();
        return repaired.Argument(0)->Opcode() != IrOpcode::NanPropagateF32;
    });

    passed &= run("a sample address drops a repair only when every address word is f32", [] {
        const auto sampled = [](std::uint32_t sampleFlags) {
            Builder b;
            MemoryInfo memory{};
            memory.kind = ResourceKind::Image;
            memory.imageSampleFlags = sampleFlags;
            b.program.Resources().memoryInfo.push_back(memory);
            auto& repaired = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& address = b.emit(IrOpcode::MakeImageAddress, IrType::ImageAddress, {&repaired, &b.unknown()});
            auto& image = b.emit(IrOpcode::GetImageResource, IrType::ImageResource, {});
            auto& sampler = b.emit(IrOpcode::GetSamplerResource, IrType::SamplerResource, {});
            MemoryFlags flags{0u, 0u};
            std::uint64_t bits = 0;
            std::memcpy(&bits, &flags, sizeof(flags));
            auto& sample = b.program.CreateValue(IrOpcode::ImageSampleRaw, IrType::U32x4, bits);
            for (auto* argument : {&image, &sampler, &address}) sample.AddArgument(argument);
            b.block->AppendInstruction(&sample);
            b.keep(b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&sample, &b.constant(0u)}));
            b.eliminate();
            return repaired.Argument(0)->Opcode() != IrOpcode::NanPropagateF32;
        };
        return sampled(RdnaImageSampleFlagDerivative) && !sampled(RdnaImageSampleFlagDerivative | RdnaImageSampleFlagG16) && !sampled(RdnaImageSampleFlagA16);
    });

    passed &= run("a permlane carries a repaired NaN through its data operands and observes it in its lane selectors", [] {
        const auto permuted = [](std::size_t operand) {
            Builder b;
            auto& repaired = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& active = b.program.CreateValue(IrOpcode::Void, IrType::U1);
            active.SetImmediateBool(true);
            std::array<IrValue*, 5> arguments{&b.unknown(), &b.unknown(), &b.unknown(), &active, &b.unknown()};
            arguments[operand] = &repaired;
            auto& lanes = b.emit(IrOpcode::Permlane16U32, IrType::U32, {arguments[0], arguments[1], arguments[2], arguments[3], arguments[4]});
            b.keep(b.saturate(lanes));
            b.eliminate();
            return repaired.Argument(0)->Opcode() != IrOpcode::NanPropagateF32;
        };
        return permuted(0u) && permuted(4u) && !permuted(1u) && !permuted(2u);
    });

    passed &= run("SetAttribute to Null, en==0, or mode==0 unconditionally drops NanPropagateF32", [] {
        const auto drops = [](ExportTargetKind kind, std::uint32_t en, std::uint8_t mode) {
            Builder b;
            ExportInfo exp{};
            exp.kind = kind;
            exp.index = 0u;
            exp.en = en;
            b.program.Metadata().exportInfo.push_back(exp);
            auto& repaired = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& vec = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&repaired, &b.constant(0u), &b.constant(0u), &b.constant(0u)});
            ExportFlags flags{0u, 0u};
            std::uint64_t fbits = 0;
            std::memcpy(&fbits, &flags, sizeof(flags));
            auto& sa = b.program.CreateValue(IrOpcode::SetAttribute, IrType::Void, fbits);
            sa.AddArgument(&vec);
            sa.AddArgument(&b.constant(1u));
            b.block->AppendInstruction(&sa);
            ShaderPixelInputInfo pixel{};
            pixel.targetOutputMode[0] = mode;
            const auto stats = b.eliminate(&pixel);
            return stats.removedSelects >= 1u && stats.guardedPropagations == 0u && repaired.Argument(0)->Opcode() != IrOpcode::NanPropagateF32;
        };
        return drops(ExportTargetKind::Null, 0xfu, 9u) && drops(ExportTargetKind::Mrt, 0u, 9u) && drops(ExportTargetKind::Mrt, 0xfu, 0u);
    });

    passed &= run("mixed Arbitrary and NanPayloadF32 into one float MRT tags only the innocent NanPropagateF32", [] {
        Builder b;
        ExportInfo exp{};
        exp.kind = ExportTargetKind::Mrt;
        exp.index = 1u;
        exp.en = 0xfu;
        exp.compr = false;
        b.program.Metadata().exportInfo.push_back(exp);
        auto& innocent = b.conditionalNanRule(b.unknown(), b.unknown());
        auto& culprit = b.conditionalNanRule(b.unknown(), b.unknown());
        auto& culpritBits = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&culprit, &b.constant(0x0000ffffu)});
        auto& vec = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&innocent, &culpritBits, &b.constant(0u), &b.constant(0u)});
        ExportFlags flags{0u, 0u};
        std::uint64_t fbits = 0;
        std::memcpy(&fbits, &flags, sizeof(flags));
        auto& sa = b.program.CreateValue(IrOpcode::SetAttribute, IrType::Void, fbits);
        sa.AddArgument(&vec);
        sa.AddArgument(&b.constant(1u));
        b.block->AppendInstruction(&sa);
        ShaderPixelInputInfo pixel{};
        pixel.targetOutputMode[1] = 9u;
        const auto stats = b.eliminate(&pixel);
        const auto innocentFlags = innocent.Argument(0)->Argument(1)->Resolve()->ImmediateU32();
        const auto culpritFlags = culprit.Argument(0)->Argument(1)->Resolve()->ImmediateU32();
        return stats.guardedPropagations == 1u && (innocentFlags & 0xff00u) == 0x0200u && (culpritFlags & 0xff00u) == 0u;
    });

    passed &= run("FPExp2, flushTinyProduct, BitFieldUExtract exponent, UMax32/UMin32, and BpermuteU32 drop unused NaN payloads", [] {
        {
            Builder b;
            auto& repaired = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& exp2 = b.bits(b.emit(IrOpcode::FPExp2, IrType::F32, {&b.f32(repaired)}));
            auto& mag = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&repaired, &b.constant(0x7fffffffu)});
            auto& guard = b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&mag, &b.constant(0x7f800000u)});
            auto& guarded = b.select(guard, repaired, exp2);
            b.keep(b.saturate(guarded));
            b.eliminate();
            if (repaired.Argument(0)->Opcode() == IrOpcode::NanPropagateF32) return false;
        }
        {
            Builder b;
            auto& lhs = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& rhs = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& prod = b.bits(b.emit(IrOpcode::FPMul32, IrType::F32, {&b.f32(lhs), &b.f32(rhs)}));
            auto& mag = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&prod, &b.constant(0x7fffffffu)});
            auto& shifted = b.emit(IrOpcode::ISub32, IrType::U32, {&mag, &b.constant(1u)});
            auto& tiny = b.emit(IrOpcode::ULessThan32, IrType::Bool, {&shifted, &b.constant(0x207fffffu)});
            auto& signXor = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&b.emit(IrOpcode::BitwiseXor32, IrType::U32, {&lhs, &rhs}), &b.constant(0x80000000u)});
            auto& flushed = b.select(tiny, signXor, prod);
            b.keep(b.saturate(flushed));
            b.eliminate();
            if (lhs.Argument(0)->Opcode() == IrOpcode::NanPropagateF32 || rhs.Argument(0)->Opcode() == IrOpcode::NanPropagateF32) return false;
        }
        {
            Builder b;
            auto& repaired = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& exponent = b.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&repaired, &b.constant(23u), &b.constant(8u)});
            auto& isInfNan = b.emit(IrOpcode::IEqual32, IrType::Bool, {&exponent, &b.constant(0xffu)});
            auto& selected = b.select(isInfNan, repaired, b.constant(0u));
            b.keep(b.saturate(selected));
            b.eliminate();
            if (repaired.Argument(0)->Opcode() == IrOpcode::NanPropagateF32) return false;
        }
        {
            Builder b;
            auto& maxVal = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& clampedMax = b.emit(IrOpcode::UMax32, IrType::U32, {&maxVal, &b.constant(0x00800000u)});
            b.keep(b.saturate(clampedMax));
            auto& minVal = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& clampedMin = b.emit(IrOpcode::UMin32, IrType::U32, {&minVal, &b.constant(0x00800000u)});
            b.keep(clampedMin);
            b.eliminate();
            if (maxVal.Argument(0)->Opcode() == IrOpcode::NanPropagateF32 || minVal.Argument(0)->Opcode() == IrOpcode::NanPropagateF32) return false;
        }
        {
            Builder b;
            auto& data = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& index = b.conditionalNanRule(b.unknown(), b.unknown());
            auto& active = b.program.CreateValue(IrOpcode::Void, IrType::U1);
            active.SetImmediateBool(true);
            auto& perm = b.emit(IrOpcode::BpermuteU32, IrType::U32, {&data, &index, &active});
            b.keep(b.saturate(perm));
            b.eliminate();
            if (data.Argument(0)->Opcode() == IrOpcode::NanPropagateF32 || index.Argument(0)->Opcode() != IrOpcode::NanPropagateF32) return false;
        }
        return true;
    });

    passed &= run("compressed FP16 and uncompressed F32 MRTs reject mismatched NaN payload widths", [] {
        const auto runCase = [](bool compr, std::uint8_t mode, bool f16Source) {
            Builder b;
            ExportInfo exp{};
            exp.kind = ExportTargetKind::Mrt;
            exp.index = 0u;
            exp.en = 0xfu;
            exp.compr = compr;
            b.program.Metadata().exportInfo.push_back(exp);
            auto& repaired = f16Source
                ? b.convertF16BitsFromF32(b.f32(b.conditionalNanRule(b.unknown(), b.unknown())))
                : b.conditionalNanRule(b.unknown(), b.unknown());
            auto& vec = b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&repaired, &b.constant(0u), &b.constant(0u), &b.constant(0u)});
            ExportFlags flags{0u, 0u};
            std::uint64_t fbits = 0;
            std::memcpy(&fbits, &flags, sizeof(flags));
            auto& sa = b.program.CreateValue(IrOpcode::SetAttribute, IrType::Void, fbits);
            sa.AddArgument(&vec);
            sa.AddArgument(&b.constant(1u));
            b.block->AppendInstruction(&sa);
            ShaderPixelInputInfo pixel{};
            pixel.targetOutputMode[0] = mode;
            const auto stats = b.eliminate(&pixel);
            return std::pair{stats.guardedPropagations, stats.removedSelects};
        };
        const auto f32IntoCompressed = runCase(true, 4u, false);
        const auto f16IntoUncompressed = runCase(false, 9u, true);
        const auto f16IntoCompressed = runCase(true, 4u, true);
        const auto f32IntoUncompressed = runCase(false, 9u, false);
        return f32IntoCompressed.first == 0u && f32IntoCompressed.second == 0u &&
               f16IntoUncompressed.first == 0u && f16IntoUncompressed.second == 0u &&
               f16IntoCompressed.first == 1u &&
               f32IntoUncompressed.first == 1u;
    });

    passed &= run("through Recompile, a fragment shader guarded by ExportNanPayloadMask specializes out when its MRT bit is clear", [] {
        const std::array<std::uint32_t, 6> code{
            0x06020100u,
            0xd5080002u, 0x00020301u,
            0xf800080fu, 0x02020202u,
            0xbf810000u,
        };
        const std::array<std::uint32_t, 4> caps{1u, 61u, spv::CapabilityDenormPreserve, spv::CapabilitySignedZeroInfNanPreserve};
        const std::array<std::string_view, 1> exts{"SPV_KHR_storage_buffer_storage_class"};
        const auto compileMask = [&](std::uint8_t mask) {
            ShaderPixelStageInfo pixel{};
            pixel.wave32 = true;
            pixel.targetOutputMode[0] = 9u;
            pixel.targetExportMapping.fill(0xe4u);
            pixel.targetNanPayloadMask = mask;
            RecompileRequest req{};
            req.shader = {ShaderStage::Fragment, 0x40000u, code, 0, {}};
            req.context.waveSize = 32;
            req.context.floatMode = ShaderFloatMode{0xf0u, true, false, false};
            req.context.pixel = pixel;
            req.target.vulkanVersion = 0x00403000u;
            req.target.spirvVersion = 0x00010600u;
            req.target.subgroupSize = 32u;
            req.target.float32DenormPreserve = true;
            req.target.inlineNanRepairs = true;
            req.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
            req.target.supportedCapabilities = caps;
            req.target.supportedExtensions = exts;
            req.layout = {0, 0, 0, 128};
            req.useCache = false;
            return Recompile(req);
        };
        const auto withBit = compileMask(0xffu);
        const auto withoutBit = compileMask(0xfeu);
        const auto nanOn = NanTests(withBit.spirv.Words());
        const auto nanOff = NanTests(withoutBit.spirv.Words());
        return nanOn > 0u && nanOff == 0u && withoutBit.spirv.Words().size() < withBit.spirv.Words().size();
    });

    return passed ? 0 : 1;
}
