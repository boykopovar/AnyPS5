#include "BdaAbi.hpp"
#include "IntermediateRepresentation/IrProgram.hpp"
#include "Optimization/DeadCodeEliminator.hpp"
#include "Optimization/RedundantValueEliminator.hpp"
#include "Recompiler.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <functional>
#include <initializer_list>
#include <set>
#include <span>
#include <spirv/unified1/spirv.hpp>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace ShaderRecompiler;

namespace {

struct Builder {
    IrProgram program;
    IrBlock* block = nullptr;

    Builder() {
        block = &newBlock();
        program.SetEntryBlock(*block);
    }

    IrBlock& newBlock() {
        auto& created = program.CreateBlock();
        program.BlockOrder().push_back(&created);
        return created;
    }

    IrValue& constant(std::uint32_t value) {
        auto& created = program.CreateValue(IrOpcode::Void, IrType::U32);
        created.SetImmediateU32(value);
        return created;
    }

    IrValue& floatConstant(std::uint32_t bits) {
        auto& created = program.CreateValue(IrOpcode::Void, IrType::F32);
        created.SetImmediateU32(bits);
        return created;
    }

    IrValue& truth() {
        auto& created = program.CreateValue(IrOpcode::Void, IrType::Bool);
        created.SetImmediateBool(true);
        return created;
    }

    IrValue& emit(IrOpcode opcode, IrType type, std::initializer_list<IrValue*> arguments, std::uint64_t flags = 0u) {
        auto& created = program.CreateValue(opcode, type, flags);
        for (auto* argument : arguments) created.AddArgument(argument);
        block->AppendInstruction(&created);
        return created;
    }

    IrValue& unknown() {
        return emit(IrOpcode::LaneId, IrType::U32, {});
    }

    IrValue& flush(IrValue& bits) {
        auto& exponent = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &constant(0x7f800000u)});
        auto& denormal = emit(IrOpcode::IEqual32, IrType::Bool, {&exponent, &constant(0u)});
        auto& sign = emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &constant(0x80000000u)});
        return emit(IrOpcode::SelectU32, IrType::U32, {&denormal, &sign, &bits});
    }

    void keep(IrValue& value) {
        static_cast<void>(emit(IrOpcode::ReferenceU32, IrType::Void, {&value}));
    }

    std::uint32_t eliminate() {
        return RedundantValueEliminator{}.Eliminate(program).replacedValues;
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

bool AllUsed(const std::vector<IrValue*>& values) {
    for (const auto* value : values) {
        if (!value->HasUses()) return false;
    }
    return true;
}

bool PureSpirv(std::uint32_t opcode) {
    switch (opcode) {
        case spv::OpBitcast:
        case spv::OpUConvert:
        case spv::OpSConvert:
        case spv::OpFConvert:
        case spv::OpConvertFToU:
        case spv::OpConvertFToS:
        case spv::OpConvertUToF:
        case spv::OpConvertSToF:
        case spv::OpCompositeConstruct:
        case spv::OpCompositeExtract:
        case spv::OpSNegate:
        case spv::OpFNegate:
        case spv::OpIAdd:
        case spv::OpISub:
        case spv::OpIMul:
        case spv::OpFAdd:
        case spv::OpFSub:
        case spv::OpFMul:
        case spv::OpShiftLeftLogical:
        case spv::OpShiftRightLogical:
        case spv::OpShiftRightArithmetic:
        case spv::OpBitwiseAnd:
        case spv::OpBitwiseOr:
        case spv::OpBitwiseXor:
        case spv::OpNot:
        case spv::OpBitFieldInsert:
        case spv::OpBitFieldUExtract:
        case spv::OpBitFieldSExtract:
        case spv::OpBitReverse:
        case spv::OpBitCount:
        case spv::OpSelect:
        case spv::OpIEqual:
        case spv::OpINotEqual:
        case spv::OpULessThan:
        case spv::OpULessThanEqual:
        case spv::OpUGreaterThan:
        case spv::OpUGreaterThanEqual:
        case spv::OpSLessThan:
        case spv::OpSLessThanEqual:
        case spv::OpSGreaterThan:
        case spv::OpSGreaterThanEqual:
        case spv::OpFOrdEqual:
        case spv::OpFOrdNotEqual:
        case spv::OpFOrdLessThan:
        case spv::OpFOrdGreaterThan:
        case spv::OpFOrdLessThanEqual:
        case spv::OpFOrdGreaterThanEqual:
        case spv::OpFUnordEqual:
        case spv::OpFUnordNotEqual:
        case spv::OpFUnordLessThan:
        case spv::OpFUnordGreaterThan:
        case spv::OpFUnordLessThanEqual:
        case spv::OpFUnordGreaterThanEqual:
        case spv::OpIsNan:
        case spv::OpLogicalAnd:
        case spv::OpLogicalOr:
        case spv::OpLogicalNot:
        case spv::OpLogicalEqual:
        case spv::OpLogicalNotEqual:
            return true;
        default:
            return false;
    }
}

std::size_t RepeatedInBlock(std::span<const std::uint32_t> words) {
    if (words.size() < 5 || words[0] != spv::MagicNumber) throw std::runtime_error("the recompiler returned no SPIR-V module");
    std::size_t repeated = 0;
    std::set<std::vector<std::uint32_t>> seen;
    for (std::size_t offset = 5; offset < words.size();) {
        const auto count = words[offset] >> spv::WordCountShift;
        if (count == 0 || count > words.size() - offset) throw std::runtime_error("the recompiler returned a malformed SPIR-V instruction");
        const auto opcode = words[offset] & spv::OpCodeMask;
        if (opcode == spv::OpLabel) seen.clear();
        if (PureSpirv(opcode) && count >= 3) {
            std::vector<std::uint32_t> key{opcode, words[offset + 1]};
            key.insert(key.end(), words.begin() + static_cast<std::ptrdiff_t>(offset + 3), words.begin() + static_cast<std::ptrdiff_t>(offset + count));
            if (!seen.insert(std::move(key)).second) ++repeated;
        }
        offset += count;
    }
    return repeated;
}

std::size_t NanComparisons16(std::span<const std::uint32_t> words) {
    if (words.size() < 5 || words[0] != spv::MagicNumber) throw std::runtime_error("the recompiler returned no SPIR-V module");
    std::set<std::uint32_t> int32Types;
    std::set<std::uint32_t> inf16Constants;
    std::size_t comparisons = 0u;
    for (std::size_t offset = 5u; offset < words.size();) {
        const auto count = words[offset] >> spv::WordCountShift;
        if (count == 0u || count > words.size() - offset) throw std::runtime_error("the recompiler returned a malformed SPIR-V instruction");
        const auto opcode = words[offset] & spv::OpCodeMask;
        if (opcode == spv::OpTypeInt && count >= 4u && words[offset + 2u] == 32u && words[offset + 3u] == 0u) int32Types.insert(words[offset + 1u]);
        if (opcode == spv::OpConstant && count == 4u && int32Types.contains(words[offset + 1u]) && words[offset + 3u] == 0x7c00u) inf16Constants.insert(words[offset + 2u]);
        if (opcode == spv::OpUGreaterThan && count == 5u && inf16Constants.contains(words[offset + 4u])) ++comparisons;
        offset += count;
    }
    return comparisons;
}

std::vector<std::uint32_t> Recompiled(std::span<const std::uint32_t> code, bool nativeFloat16 = false, bool float16HostNans = false) {
    const std::array<std::uint32_t, 4> userData{0x10000000u, 0x00100000u, 0x40u, 0x00027facu};
    const std::array<std::uint32_t, 2> basicCapabilities{1u, 61u};
    const std::array<std::uint32_t, 4> float16Capabilities{
        static_cast<std::uint32_t>(spv::CapabilityShader),
        static_cast<std::uint32_t>(spv::CapabilityFloat16),
        static_cast<std::uint32_t>(spv::CapabilityRoundingModeRTE),
        static_cast<std::uint32_t>(spv::CapabilityDenormPreserve),
    };
    const std::array<std::string_view, 1> extensions{"SPV_KHR_storage_buffer_storage_class"};
    RecompileRequest request{};
    request.shader = {ShaderStage::Compute, 0x20000u, code, 0, {}};
    request.context.waveSize = 64;
    request.context.userDataBaseRegister = 0;
    request.context.userData = userData;
    request.context.compute = ShaderComputeStageInfo{{64u, 1u, 1u}, 0u, {false, false, false}, false, 1u};
    request.target.vulkanVersion = 0x00403000u;
    request.target.spirvVersion = 0x00010600u;
    request.target.subgroupSize = 32u;
    request.target.bdaAbiVersion = ShaderRecompiler::BdaAbi::Version;
    request.target.float16DenormPreserve = nativeFloat16;
    request.target.float16HostNans = float16HostNans;
    if (nativeFloat16) request.target.supportedCapabilities = float16Capabilities;
    else request.target.supportedCapabilities = basicCapabilities;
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

}

int main() {
    bool passed = true;

    passed &= run("a value recomputed from the same operands in one block is replaced by the first", [] {
        Builder b;
        auto& source = b.unknown();
        auto& first = b.flush(source);
        auto& second = b.flush(source);
        b.keep(first);
        b.keep(second);
        return b.eliminate() == 4u && !second.HasUses() && first.UseCount() == 2u;
    });

    passed &= run("values that differ in an immediate, an operand or the opcode stay", [] {
        Builder b;
        auto& source = b.unknown();
        auto& other = b.unknown();
        auto& masked = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&source, &b.constant(0x7f800000u)});
        auto& otherMask = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&source, &b.constant(0x80000000u)});
        auto& otherSource = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&other, &b.constant(0x7f800000u)});
        auto& otherOpcode = b.emit(IrOpcode::BitwiseOr32, IrType::U32, {&source, &b.constant(0x7f800000u)});
        b.keep(masked);
        b.keep(otherMask);
        b.keep(otherSource);
        b.keep(otherOpcode);
        return b.eliminate() == 0u && AllUsed({&masked, &otherMask, &otherSource, &otherOpcode});
    });

    passed &= run("values that differ only in flags, the result type or the type of an immediate stay", [] {
        Builder b;
        auto& source = b.unknown();
        auto& plain = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&source, &b.constant(0x3f800000u)});
        auto& flagged = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&source, &b.constant(0x3f800000u)}, 1u);
        auto& otherType = b.emit(IrOpcode::BitwiseAnd32, IrType::F32, {&source, &b.constant(0x3f800000u)});
        auto& floatImmediate = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&source, &b.floatConstant(0x3f800000u)});
        b.keep(plain);
        b.keep(flagged);
        b.keep(otherType);
        b.keep(floatImmediate);
        return b.eliminate() == 0u && AllUsed({&plain, &flagged, &otherType, &floatImmediate});
    });

    passed &= run("four-operand expressions retain distinct trailing immediates across a large block", [] {
        Builder b;
        auto& source = b.unknown();
        std::vector<IrValue*> reads;
        std::vector<IrValue*> duplicates;
        std::vector<IrValue*> different;
        for (std::uint32_t index = 0; index < 256u; ++index) {
            const auto composite = [&](std::uint32_t last) -> IrValue& {
                return b.emit(IrOpcode::CompositeConstructU32x4, IrType::U32x4, {&source, &b.constant(index), &b.constant(7u), &b.constant(last)});
            };
            auto& first = composite(0u);
            auto& second = composite(0u);
            auto& changed = composite(1u);
            auto& firstRead = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&first, &b.constant(3u)});
            auto& secondRead = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&second, &b.constant(3u)});
            auto& changedRead = b.emit(IrOpcode::CompositeExtractU32x4, IrType::U32, {&changed, &b.constant(3u)});
            for (auto* read : {&firstRead, &secondRead, &changedRead}) b.keep(*read);
            reads.push_back(&firstRead);
            duplicates.push_back(&second);
            duplicates.push_back(&secondRead);
            different.push_back(&changedRead);
        }
        if (b.eliminate() != 512u || !AllUsed(different)) return false;
        for (const auto* duplicate : duplicates) if (duplicate->HasUses()) return false;
        for (const auto* read : reads) if (read->UseCount() != 2u) return false;
        return true;
    });

    passed &= run("float immediates compare by bits: +0 and -0 and two NaN payloads stay apart, one NaN merges", [] {
        Builder b;
        auto& x = b.emit(IrOpcode::BitCastF32U32, IrType::F32, {&b.unknown()});
        auto& plusZero = b.emit(IrOpcode::FPAdd32, IrType::F32, {&x, &b.floatConstant(0x00000000u)});
        auto& minusZero = b.emit(IrOpcode::FPAdd32, IrType::F32, {&x, &b.floatConstant(0x80000000u)});
        auto& quiet = b.emit(IrOpcode::FPMax32, IrType::F32, {&x, &b.floatConstant(0x7fc00000u)});
        auto& sameQuiet = b.emit(IrOpcode::FPMax32, IrType::F32, {&x, &b.floatConstant(0x7fc00000u)});
        auto& otherPayload = b.emit(IrOpcode::FPMax32, IrType::F32, {&x, &b.floatConstant(0x7fc00001u)});
        for (auto* value : {&plusZero, &minusZero, &quiet, &sameQuiet, &otherPayload}) b.keep(b.emit(IrOpcode::BitCastU32F32, IrType::U32, {value}));
        return b.eliminate() == 2u && !sameQuiet.HasUses() && AllUsed({&quiet, &plusZero, &minusZero, &otherPayload});
    });

    passed &= run("a value recomputed in a dominated block is replaced, one in a sibling block stays", [] {
        Builder b;
        IrBlock& head = *b.block;
        IrBlock& then = b.newBlock();
        IrBlock& otherwise = b.newBlock();
        IrBlock& merge = b.newBlock();
        head.AddBranch(&then);
        head.AddBranch(&otherwise);
        then.AddBranch(&merge);
        otherwise.AddBranch(&merge);
        auto& source = b.unknown();
        auto& other = b.unknown();
        auto& first = b.emit(IrOpcode::BitCastF32U32, IrType::F32, {&source});
        b.keep(first);
        b.block = &then;
        auto& dominated = b.emit(IrOpcode::BitCastF32U32, IrType::F32, {&source});
        auto& thenOnly = b.emit(IrOpcode::BitCastF32U32, IrType::F32, {&other});
        b.keep(dominated);
        b.keep(thenOnly);
        b.block = &otherwise;
        auto& sibling = b.emit(IrOpcode::BitCastF32U32, IrType::F32, {&other});
        b.keep(sibling);
        b.block = &merge;
        auto& merged = b.emit(IrOpcode::BitCastF32U32, IrType::F32, {&other});
        b.keep(merged);
        return b.eliminate() == 1u && !dominated.HasUses() && first.UseCount() == 2u && AllUsed({&thenOnly, &sibling, &merged});
    });

    passed &= run("GetSrtResource and ReadConst with the same operands merge in a dominated block, while another slot or a sibling block stays", [] {
        Builder b;
        IrBlock& head = *b.block;
        IrBlock& then = b.newBlock();
        IrBlock& otherwise = b.newBlock();
        IrBlock& merge = b.newBlock();
        head.AddBranch(&then);
        head.AddBranch(&otherwise);
        then.AddBranch(&merge);
        otherwise.AddBranch(&merge);
        auto& srtHead = b.emit(IrOpcode::GetSrtResource, IrType::SrtResource, {&b.constant(0u)});
        auto& readHead = b.emit(IrOpcode::ReadConst, IrType::U32, {&srtHead, &b.constant(2u)});
        b.keep(readHead);
        b.block = &then;
        auto& srtDominated = b.emit(IrOpcode::GetSrtResource, IrType::SrtResource, {&b.constant(0u)});
        auto& readDominated = b.emit(IrOpcode::ReadConst, IrType::U32, {&srtDominated, &b.constant(2u)});
        auto& readOtherSlot = b.emit(IrOpcode::ReadConst, IrType::U32, {&srtDominated, &b.constant(3u)});
        auto& srtThenOnly = b.emit(IrOpcode::GetSrtResource, IrType::SrtResource, {&b.constant(1u)});
        auto& readThenOnly = b.emit(IrOpcode::ReadConst, IrType::U32, {&srtThenOnly, &b.constant(4u)});
        b.keep(readDominated);
        b.keep(readOtherSlot);
        b.keep(readThenOnly);
        b.block = &otherwise;
        auto& srtSibling = b.emit(IrOpcode::GetSrtResource, IrType::SrtResource, {&b.constant(1u)});
        auto& readSibling = b.emit(IrOpcode::ReadConst, IrType::U32, {&srtSibling, &b.constant(4u)});
        b.keep(readSibling);
        b.block = &merge;
        auto& srtMerge = b.emit(IrOpcode::GetSrtResource, IrType::SrtResource, {&b.constant(0u)});
        auto& readMerge = b.emit(IrOpcode::ReadConst, IrType::U32, {&srtMerge, &b.constant(2u)});
        b.keep(readMerge);
        return b.eliminate() == 4u && !srtDominated.HasUses() && !readDominated.HasUses() && !srtMerge.HasUses() && !readMerge.HasUses() && srtHead.UseCount() == 4u && readHead.UseCount() == 3u && AllUsed({&readOtherSlot, &srtThenOnly, &readThenOnly, &srtSibling, &readSibling});
    });

    passed &= run("two ReadConst instructions of the same slot separated by a store to the table address stay", [] {
        Builder b;
        auto& tableAddress = b.emit(IrOpcode::GetAddressResource, IrType::AddressResource, {&b.constant(0x1000u), &b.constant(0u)});
        auto& tableRead = b.emit(IrOpcode::LoadAddressU32, IrType::U32, {&tableAddress, &b.constant(8u), &b.constant(0u), &b.truth()});
        b.program.Resources().srtReads.push_back({&tableRead, 0u});
        auto& srt = b.emit(IrOpcode::GetSrtResource, IrType::SrtResource, {});
        auto& first = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        static_cast<void>(b.emit(IrOpcode::StoreAddressU32, IrType::Void, {&tableAddress, &b.constant(8u), &b.constant(0u), &b.constant(7u), &b.truth()}));
        auto& second = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(first);
        b.keep(second);
        return b.eliminate() == 0u && AllUsed({&first, &second});
    });

    passed &= run("a store on one branch keeps ReadConst in the merge block while the clean sibling branch reuses the head read", [] {
        Builder b;
        IrBlock& head = *b.block;
        IrBlock& then = b.newBlock();
        IrBlock& otherwise = b.newBlock();
        IrBlock& merge = b.newBlock();
        head.AddBranch(&then);
        head.AddBranch(&otherwise);
        then.AddBranch(&merge);
        otherwise.AddBranch(&merge);
        auto& tableAddress = b.emit(IrOpcode::GetAddressResource, IrType::AddressResource, {&b.constant(0x1000u), &b.constant(0u)});
        auto& tableRead = b.emit(IrOpcode::LoadAddressU32, IrType::U32, {&tableAddress, &b.constant(8u), &b.constant(0u), &b.truth()});
        b.program.Resources().srtReads.push_back({&tableRead, 0u});
        auto& srt = b.emit(IrOpcode::GetSrtResource, IrType::SrtResource, {});
        auto& readHead = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(readHead);
        b.block = &then;
        static_cast<void>(b.emit(IrOpcode::StoreAddressU32, IrType::Void, {&tableAddress, &b.constant(8u), &b.constant(0u), &b.constant(7u), &b.truth()}));
        auto& readThenAfterStore = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(readThenAfterStore);
        b.block = &otherwise;
        auto& readOtherwise = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(readOtherwise);
        b.block = &merge;
        auto& readMerge = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(readMerge);
        return b.eliminate() == 1u && !readOtherwise.HasUses() && readHead.UseCount() == 2u && AllUsed({&readHead, &readThenAfterStore, &readMerge});
    });

    passed &= run("a loop without a clobber reuses its dominating ReadConst", [] {
        Builder b;
        IrBlock& header = b.newBlock();
        IrBlock& body = b.newBlock();
        IrBlock& exit = b.newBlock();
        b.block->AddBranch(&header);
        header.AddBranch(&body);
        header.AddBranch(&exit);
        body.AddBranch(&header);
        auto& srt = b.emit(IrOpcode::GetSrtResource, IrType::SrtResource, {});
        auto& beforeLoop = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(beforeLoop);
        std::vector<IrValue*> reads;
        for (auto* block : {&header, &body, &exit}) {
            b.block = block;
            auto& read = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
            b.keep(read);
            reads.push_back(&read);
        }
        return b.eliminate() == 3u && beforeLoop.UseCount() == 4u && std::ranges::none_of(reads, [](const auto* read) { return read->HasUses(); });
    });

    passed &= run("a store on a loop backedge prevents reusing a pre-loop ReadConst in the loop header", [] {
        Builder b;
        IrBlock& header = b.newBlock();
        IrBlock& body = b.newBlock();
        IrBlock& exit = b.newBlock();
        b.block->AddBranch(&header);
        header.AddBranch(&body);
        header.AddBranch(&exit);
        body.AddBranch(&header);
        auto& tableAddress = b.emit(IrOpcode::GetAddressResource, IrType::AddressResource, {&b.constant(0x1000u), &b.constant(0u)});
        auto& tableRead = b.emit(IrOpcode::LoadAddressU32, IrType::U32, {&tableAddress, &b.constant(8u), &b.constant(0u), &b.truth()});
        b.program.Resources().srtReads.push_back({&tableRead, 0u});
        auto& srt = b.emit(IrOpcode::GetSrtResource, IrType::SrtResource, {});
        auto& beforeLoop = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(beforeLoop);
        b.block = &header;
        auto& inHeader = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(inHeader);
        b.block = &body;
        auto& inBodyBeforeStore = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        static_cast<void>(b.emit(IrOpcode::StoreAddressU32, IrType::Void, {&tableAddress, &b.constant(8u), &b.constant(0u), &b.constant(7u), &b.truth()}));
        auto& inBodyAfterStore = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(inBodyBeforeStore);
        b.keep(inBodyAfterStore);
        b.block = &exit;
        auto& afterLoop = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(afterLoop);
        return b.eliminate() == 2u && !inBodyBeforeStore.HasUses() && !afterLoop.HasUses() && beforeLoop.UseCount() == 1u && inHeader.UseCount() == 3u && AllUsed({&beforeLoop, &inHeader, &inBodyAfterStore});
    });

    passed &= run("a store in an inner loop propagates to the outer loop header across fixed-point iterations", [] {
        Builder b;
        IrBlock& outerHeader = b.newBlock();
        IrBlock& innerHeader = b.newBlock();
        IrBlock& innerBody = b.newBlock();
        IrBlock& outerLatch = b.newBlock();
        IrBlock& exit = b.newBlock();
        b.block->AddBranch(&outerHeader);
        outerHeader.AddBranch(&innerHeader);
        outerHeader.AddBranch(&exit);
        innerHeader.AddBranch(&innerBody);
        innerHeader.AddBranch(&outerLatch);
        innerBody.AddBranch(&innerHeader);
        outerLatch.AddBranch(&outerHeader);
        auto& tableAddress = b.emit(IrOpcode::GetAddressResource, IrType::AddressResource, {&b.constant(0x1000u), &b.constant(0u)});
        auto& tableRead = b.emit(IrOpcode::LoadAddressU32, IrType::U32, {&tableAddress, &b.constant(8u), &b.constant(0u), &b.truth()});
        b.program.Resources().srtReads.push_back({&tableRead, 0u});
        auto& srt = b.emit(IrOpcode::GetSrtResource, IrType::SrtResource, {});
        auto& beforeOuter = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(beforeOuter);
        b.block = &outerHeader;
        auto& inOuterHeader = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(inOuterHeader);
        b.block = &innerHeader;
        auto& inInnerHeader = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(inInnerHeader);
        b.block = &innerBody;
        static_cast<void>(b.emit(IrOpcode::StoreAddressU32, IrType::Void, {&tableAddress, &b.constant(8u), &b.constant(0u), &b.constant(7u), &b.truth()}));
        b.block = &outerLatch;
        auto& inOuterLatch = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(inOuterLatch);
        b.block = &exit;
        auto& inExit = b.emit(IrOpcode::ReadConst, IrType::U32, {&srt, &b.constant(0u)});
        b.keep(inExit);
        return b.eliminate() == 2u && !inOuterLatch.HasUses() && !inExit.HasUses() && beforeOuter.UseCount() == 1u && inOuterHeader.UseCount() == 2u && inInnerHeader.UseCount() == 2u && AllUsed({&beforeOuter, &inOuterHeader, &inInnerHeader});
    });

    passed &= run("a loop body reuses a value of its header, the loop exit does not reuse a value of the body", [] {
        Builder b;
        IrBlock& header = b.newBlock();
        IrBlock& body = b.newBlock();
        IrBlock& exit = b.newBlock();
        b.block->AddBranch(&header);
        header.AddBranch(&body);
        header.AddBranch(&exit);
        body.AddBranch(&header);
        auto& source = b.unknown();
        auto& other = b.unknown();
        b.block = &header;
        auto& inHeader = b.emit(IrOpcode::IAdd32, IrType::U32, {&source, &b.constant(1u)});
        b.keep(inHeader);
        b.block = &body;
        auto& inBody = b.emit(IrOpcode::IAdd32, IrType::U32, {&source, &b.constant(1u)});
        auto& bodyOnly = b.emit(IrOpcode::IAdd32, IrType::U32, {&other, &b.constant(1u)});
        b.keep(inBody);
        b.keep(bodyOnly);
        b.block = &exit;
        auto& afterLoop = b.emit(IrOpcode::IAdd32, IrType::U32, {&other, &b.constant(1u)});
        b.keep(afterLoop);
        return b.eliminate() == 1u && !inBody.HasUses() && inHeader.UseCount() == 2u && AllUsed({&bodyOnly, &afterLoop});
    });

    passed &= run("a branch condition that is replaced names the value that stays", [] {
        Builder b;
        auto& source = b.unknown();
        auto& first = b.emit(IrOpcode::IEqual32, IrType::Bool, {&source, &b.constant(0u)});
        auto& second = b.emit(IrOpcode::IEqual32, IrType::Bool, {&source, &b.constant(0u)});
        b.keep(b.emit(IrOpcode::SelectU32, IrType::U32, {&first, &source, &b.constant(1u)}));
        b.keep(b.emit(IrOpcode::SelectU32, IrType::U32, {&second, &b.constant(1u), &source}));
        BlockInfo info;
        info.condition = &second;
        b.program.Metadata().blockInfo.push_back(info);
        return b.eliminate() == 1u && b.program.Metadata().blockInfo.front().condition == &first;
    });

    passed &= run("descriptor dwords name the surviving values after redundancy and dead code elimination", [] {
        Builder b;
        auto& input = b.unknown();
        DescriptorSource descriptor;
        descriptor.dwordCount = 8u;
        std::array<IrValue*, 8> kept{};
        std::array<IrValue*, 8> removed{};
        for (std::uint32_t index = 0; index < 8u; ++index) {
            auto& first = b.emit(IrOpcode::IAdd32, IrType::U32, {&input, &b.constant(index + 1u)});
            auto& second = b.emit(IrOpcode::IAdd32, IrType::U32, {&input, &b.constant(index + 1u)});
            b.keep(first);
            b.keep(second);
            descriptor.dwords[index] = &second;
            kept[index] = &first;
            removed[index] = &second;
        }
        b.program.Resources().descriptorSources.push_back(descriptor);
        b.program.Resources().descriptorSources.emplace_back();
        if (b.eliminate() != 8u) return false;
        DeadCodeEliminator{}.Eliminate(b.program);
        const auto& descriptors = b.program.Resources().descriptorSources;
        for (std::size_t index = 0; index < kept.size(); ++index) {
            if (descriptors[0].dwords[index] != kept[index] || kept[index]->Parent() != b.block || removed[index]->Parent() != nullptr || descriptors[1].dwords[index] != nullptr) return false;
        }
        return true;
    });

    passed &= run("a selected table column keeps its surviving runtime offset", [] {
        Builder b;
        auto& input = b.unknown();
        auto& first = b.emit(IrOpcode::IMul32, IrType::U32, {&input, &b.constant(48u)});
        auto& second = b.emit(IrOpcode::IMul32, IrType::U32, {&input, &b.constant(48u)});
        b.keep(first);
        b.keep(second);
        DescriptorSource selection;
        selection.dwordCount = 1u;
        selection.dwords[0] = &second;
        DescriptorSource image;
        image.tableColumn.emplace();
        image.tableColumn->selected = true;
        image.tableColumn->selection = 0u;
        b.program.Resources().descriptorSources = {selection, image};
        if (b.eliminate() != 1u) return false;
        DeadCodeEliminator{}.Eliminate(b.program);
        const auto& descriptors = b.program.Resources().descriptorSources;
        const auto selected = descriptors[1].tableColumn->selection;
        return descriptors[selected].dwords[0] == &first && first.Parent() == b.block && second.Parent() == nullptr;
    });

    passed &= run("lane reads are not merged", [] {
        Builder b;
        auto& first = b.unknown();
        auto& second = b.unknown();
        b.keep(first);
        b.keep(second);
        return b.eliminate() == 0u && second.HasUses();
    });

    passed &= run("cross-lane reads with the same operands are not merged", [] {
        Builder b;
        auto& source = b.unknown();
        std::vector<IrValue*> values;
        for (int copy = 0; copy < 2; ++copy) {
            values.push_back(&b.emit(IrOpcode::ReadFirstLane, IrType::U32, {&source, &b.truth()}));
            values.push_back(&b.emit(IrOpcode::ReadLane, IrType::U32, {&source, &b.constant(3u)}));
            values.push_back(&b.emit(IrOpcode::DppMoveU32, IrType::U32, {&source, &b.truth()}));
            values.push_back(&b.emit(IrOpcode::SwizzleU32, IrType::U32, {&source, &b.constant(0x1fu), &b.truth()}));
        }
        for (auto* value : values) b.keep(*value);
        return b.eliminate() == 0u && AllUsed(values);
    });

    passed &= run("loads of one address are not merged, with no store, a store or a barrier between them", [] {
        Builder b;
        auto& address = b.unknown();
        std::vector<IrValue*> loads;
        loads.push_back(&b.emit(IrOpcode::LoadShared, IrType::U32, {&address}));
        loads.push_back(&b.emit(IrOpcode::LoadShared, IrType::U32, {&address}));
        static_cast<void>(b.emit(IrOpcode::StoreShared, IrType::Void, {&address, &b.constant(7u)}));
        loads.push_back(&b.emit(IrOpcode::LoadShared, IrType::U32, {&address}));
        static_cast<void>(b.emit(IrOpcode::Barrier, IrType::Void, {}));
        loads.push_back(&b.emit(IrOpcode::LoadShared, IrType::U32, {&address}));
        for (auto* load : loads) b.keep(*load);
        return b.eliminate() == 0u && AllUsed(loads);
    });

    passed &= run("atomics with the same operands are not merged", [] {
        Builder b;
        auto& address = b.unknown();
        auto& first = b.emit(IrOpcode::SharedAtomicIAdd32, IrType::U32, {&address, &b.constant(1u), &b.truth()});
        auto& second = b.emit(IrOpcode::SharedAtomicIAdd32, IrType::U32, {&address, &b.constant(1u), &b.truth()});
        b.keep(first);
        b.keep(second);
        return b.eliminate() == 0u && AllUsed({&first, &second});
    });

    passed &= run("phis with the same incoming values are not merged", [] {
        Builder b;
        IrBlock& left = b.newBlock();
        IrBlock& right = b.newBlock();
        IrBlock& merge = b.newBlock();
        b.block->AddBranch(&left);
        b.block->AddBranch(&right);
        left.AddBranch(&merge);
        right.AddBranch(&merge);
        auto& one = b.unknown();
        auto& two = b.unknown();
        b.block = &merge;
        auto& first = b.emit(IrOpcode::Phi, IrType::U32, {});
        auto& second = b.emit(IrOpcode::Phi, IrType::U32, {});
        for (auto* phi : {&first, &second}) {
            phi->AddPhiOperand(&left, &one);
            phi->AddPhiOperand(&right, &two);
        }
        b.keep(first);
        b.keep(second);
        return b.eliminate() == 0u && AllUsed({&first, &second});
    });

    passed &= run("float operations with the same operands in the same order are merged", [] {
        Builder b;
        auto& lhs = b.emit(IrOpcode::BitCastF32U32, IrType::F32, {&b.unknown()});
        auto& rhs = b.emit(IrOpcode::BitCastF32U32, IrType::F32, {&b.unknown()});
        auto& first = b.emit(IrOpcode::FPMul32, IrType::F32, {&lhs, &rhs});
        auto& second = b.emit(IrOpcode::FPMul32, IrType::F32, {&lhs, &rhs});
        auto& swapped = b.emit(IrOpcode::FPMul32, IrType::F32, {&rhs, &lhs});
        b.keep(b.emit(IrOpcode::BitCastU32F32, IrType::U32, {&first}));
        b.keep(b.emit(IrOpcode::BitCastU32F32, IrType::U32, {&second}));
        b.keep(b.emit(IrOpcode::BitCastU32F32, IrType::U32, {&swapped}));
        return b.eliminate() == 2u && !second.HasUses() && swapped.HasUses();
    });

    passed &= run("a block that the entry does not reach throws", [] {
        Builder b;
        static_cast<void>(b.newBlock());
        try {
            static_cast<void>(b.eliminate());
        } catch (const std::runtime_error&) {
            return true;
        }
        return false;
    });

    passed &= run("a wave64 shader that reads one register in several float operations computes nothing twice in a block", [] {
        const std::array<std::uint32_t, 7> code{
            0x10020100u,
            0x10040300u,
            0x10060500u,
            0x06020503u,
            0xe0700000u, 0x80000100u,
            0xbf810000u,
        };
        const auto module = Recompiled(code);
        const auto repeated = RepeatedInBlock(module);
        if (repeated != 0u) std::fprintf(stderr, "  %zu pure instructions repeat an earlier one in their block of the %zu-word module\n", repeated, module.size());
        return repeated == 0u;
    });

    passed &= run("normal-factor result NaN queries reuse their input predicate without replacing payloads", [] {
        struct Case { std::uint32_t factor; bool reusable; bool mismatched; bool quiet; std::uint64_t flags; };
        constexpr std::array<Case, 8> cases{{
            {0x4019999au, true, false, false, 0u}, {0xbf000000u, true, false, true, 0u},
            {0u, false, false, false, 0u}, {1u, false, false, false, 0u},
            {0x7f800000u, false, false, false, 0u}, {0x7fc12345u, false, false, false, 0u},
            {0x4019999au, false, true, false, 0u}, {0x4019999au, false, false, false, 1u},
        }};
        bool valid = true;
        for (const auto& test : cases) {
            Builder b;
            auto& source = b.unknown();
            const auto isNan = [&](IrValue& bits, std::uint64_t flags = 0u) -> IrValue& { return b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &b.constant(0x7fffffffu)}), &b.constant(0x7f800000u)}, flags); };
            auto& predicate = isNan(source);
            auto& input = test.mismatched ? b.emit(IrOpcode::BitwiseXor32, IrType::U32, {&source, &b.constant(1u)}) : source;
            auto& argument = b.emit(IrOpcode::BitCastF32U32, IrType::F32, {&input});
            auto& product = b.emit(IrOpcode::FPMul32, IrType::F32, {&b.floatConstant(test.factor), &argument});
            auto& selected = test.quiet ? b.emit(IrOpcode::BitwiseOr32, IrType::U32, {&source, &b.constant(0x00400000u)}) : source;
            auto& repaired = b.emit(IrOpcode::SelectU32, IrType::U32, {&predicate, &selected, &b.emit(IrOpcode::BitCastU32F32, IrType::U32, {&product})});
            auto& query = isNan(repaired, test.flags);
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query});
            b.keep(repaired);
            b.eliminate();
            valid &= test.reusable ? !query.HasUses() && observer.Argument(0)->Resolve() == predicate.Resolve() : query.HasUses();
            valid &= repaired.HasUses();
        }
        return valid;
    });

    passed &= run("repaired result NaN predicates preserve payload trees", [] {
        struct Case { std::uint32_t fallback; bool quiet; bool mismatch; std::uint64_t flags; bool reusable; };
        constexpr std::array<Case, 6> cases{{
            {0xffc00000u, false, false, 0u, true}, {0x7fc12345u, true, false, 0u, true},
            {0x7f800000u, false, false, 0u, false}, {0u, true, false, 0u, false},
            {0xffc00000u, false, true, 0u, false}, {0xffc00000u, true, false, 1u, false},
        }};
        bool valid = true;
        for (const auto& test : cases) {
            Builder b;
            auto& source = b.unknown();
            const auto isNan = [&](IrValue& bits) -> IrValue& { return b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &b.constant(0x7fffffffu)}), &b.constant(0x7f800000u)}); };
            auto& predicate = isNan(source);
            auto& payload = b.unknown();
            auto& selected = test.quiet ? b.emit(IrOpcode::BitwiseOr32, IrType::U32, {&payload, &b.constant(0x00400000u)}) : payload;
            auto& nan = b.emit(IrOpcode::SelectU32, IrType::U32, {&isNan(payload), &selected, &b.constant(test.fallback)});
            auto& repaired = b.emit(IrOpcode::SelectU32, IrType::U32, {&predicate, &nan, test.mismatch ? &payload : &source}, test.flags);
            auto& query = isNan(repaired);
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query});
            b.keep(repaired);
            b.eliminate();
            valid &= test.reusable ? !query.HasUses() && observer.Argument(0)->Resolve() == predicate.Resolve() : query.HasUses();
            valid &= repaired.HasUses();
        }
        return valid;
    });

    passed &= run("metadata follows lifted predicates through later CSE replacements", [] {
        Builder b;
        auto& raw = b.unknown();
        const auto isNan = [&](IrValue& bits) -> IrValue& { return b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &b.constant(0x7fffffffu)}), &b.constant(0x7f800000u)}); };
        auto& firstPredicate = isNan(raw);
        auto& secondPredicate = isNan(raw);
        auto& firstRepair = b.emit(IrOpcode::SelectU32, IrType::U32, {&firstPredicate, &b.constant(0xffc00000u), &raw});
        auto& secondRepair = b.emit(IrOpcode::SelectU32, IrType::U32, {&secondPredicate, &b.constant(0xffc00000u), &raw});
        auto& firstQuery = isNan(firstRepair);
        auto& secondQuery = isNan(secondRepair);
        auto& firstObserver = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&firstQuery});
        auto& secondObserver = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&secondQuery});
        BlockInfo info;
        info.condition = &secondQuery;
        b.program.Metadata().blockInfo.push_back(info);
        b.eliminate();
        auto* surviving = firstObserver.Argument(0)->Resolve();
        return secondObserver.Argument(0)->Resolve() == surviving && b.program.Metadata().blockInfo.front().condition == surviving && surviving->HasUses();
    });

    passed &= run("NaN status lifts through payload selection without altering payloads", [] {
        for (bool mismatch : {false, true}) {
            Builder b;
            auto& raw = b.unknown();
            auto& extra = b.emit(IrOpcode::BitwiseXor32, IrType::U32, {&raw, &b.constant(0x7fc12345u)});
            const auto isNan = [&](IrValue& bits) -> IrValue& { return b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &b.constant(0x7fffffffu)}), &b.constant(0x7f800000u)}); };
            auto& base = isNan(raw);
            auto& canonical = b.emit(IrOpcode::SelectU32, IrType::U32, {&base, &b.constant(0xffc00000u), &raw});
            auto& condition = isNan(extra);
            auto& payload = mismatch ? raw : extra;
            auto& repaired = b.emit(IrOpcode::SelectU32, IrType::U32, {&condition, &payload, &canonical});
            auto& query = isNan(repaired);
            BlockInfo info;
            info.condition = &query;
            b.program.Metadata().blockInfo.push_back(info);
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query});
            b.keep(repaired);
            b.eliminate();
            if (mismatch) { if (!query.HasUses()) return false; }
            else {
                auto* combined = observer.Argument(0)->Resolve();
                if (b.program.Metadata().blockInfo.front().condition != combined) return false;
                if (query.HasUses() || combined->Opcode() != IrOpcode::LogicalOr || combined->Argument(0)->Resolve() != base.Resolve() || combined->Argument(1)->Resolve() != condition.Resolve()) return false;
            }
            if (!repaired.HasUses()) return false;
        }
        return true;
    });

    passed &= run("f16 nested NaN payload trees preserve semantics across wrappers and reject non-NaN fallbacks", [] {
        enum class Wrapper { None, Mask16, Extract0_16, SignFlip, OrShift16, OrMaskHigh, Extract1_16, Extract0_14, Extract0_33, OrShift14, OrShift32, FloatMask };
        struct Case {
            std::uint32_t fallback;
            bool quiet;
            bool andGuard;
            bool orGuard;
            bool mismatch;
            std::uint64_t flags;
            Wrapper wrapper;
            bool reusable;
        };
        constexpr std::array<Case, 20> cases{{
            {0xfe00u, false, false, false, false, 0u, Wrapper::None, true},
            {0x7e15u, true, false, false, false, 0u, Wrapper::None, true},
            {0xfe00u, true, true, false, false, 0u, Wrapper::None, true},
            {0x7e15u, true, false, false, false, 0u, Wrapper::Mask16, true},
            {0xfe00u, true, true, false, false, 0u, Wrapper::Extract0_16, true},
            {0xfe00u, false, false, false, false, 0u, Wrapper::SignFlip, true},
            {0xfe00u, true, false, false, false, 0u, Wrapper::OrShift16, true},
            {0xfe00u, true, false, false, false, 0u, Wrapper::OrMaskHigh, true},
            {0x7c00u, false, false, false, false, 0u, Wrapper::None, false},
            {0u, true, false, false, false, 0u, Wrapper::None, false},
            {0xfe00u, false, false, true, false, 0u, Wrapper::None, false},
            {0xfe00u, false, false, false, true, 0u, Wrapper::None, false},
            {0xfe00u, true, false, false, false, 1u, Wrapper::None, false},
            {0xfe00u, true, false, false, false, 0u, Wrapper::Extract1_16, false},
            {0xfe00u, true, false, false, false, 0u, Wrapper::Extract0_14, false},
            {0xfe00u, true, false, false, false, 0u, Wrapper::Extract0_33, false},
            {0xfe00u, true, false, false, false, 0u, Wrapper::OrShift14, false},
            {0xfe00u, true, false, false, false, 0u, Wrapper::OrShift32, false},
            {0xfe00u, true, false, false, false, 0u, Wrapper::FloatMask, false},
            {0x7d00u, false, true, false, false, 0u, Wrapper::OrMaskHigh, true},
        }};
        bool valid = true;
        for (const auto& test : cases) {
            Builder b;
            auto& source = b.unknown();
            auto& payload = b.unknown();
            auto& flag = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&b.unknown(), &b.constant(0u)});
            const auto isNan16 = [&](IrValue& bits, std::uint64_t flags = 0u) -> IrValue& {
                auto& mag = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &b.constant(0x7fffu)});
                return b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&mag, &b.constant(0x7c00u)}, flags);
            };
            const auto wrap = [&](IrValue& value) -> IrValue& {
                switch (test.wrapper) {
                    case Wrapper::None: return value;
                    case Wrapper::Mask16: return b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&value, &b.constant(0xffffu)});
                    case Wrapper::Extract0_16: return b.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&value, &b.constant(0u), &b.constant(16u)});
                    case Wrapper::SignFlip: return b.emit(IrOpcode::BitwiseXor32, IrType::U32, {&value, &b.constant(0x8000u)});
                    case Wrapper::OrShift16: return b.emit(IrOpcode::BitwiseOr32, IrType::U32, {&b.emit(IrOpcode::ShiftLeftLogical32, IrType::U32, {&b.unknown(), &b.constant(16u)}), &value});
                    case Wrapper::OrMaskHigh: return b.emit(IrOpcode::BitwiseOr32, IrType::U32, {&value, &b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&b.unknown(), &b.constant(0xffff0000u)})});
                    case Wrapper::Extract1_16: return b.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&value, &b.constant(1u), &b.constant(16u)});
                    case Wrapper::Extract0_14: return b.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&value, &b.constant(0u), &b.constant(14u)});
                    case Wrapper::Extract0_33: return b.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&value, &b.constant(0u), &b.constant(33u)});
                    case Wrapper::OrShift14: return b.emit(IrOpcode::BitwiseOr32, IrType::U32, {&b.emit(IrOpcode::ShiftLeftLogical32, IrType::U32, {&b.unknown(), &b.constant(14u)}), &value});
                    case Wrapper::OrShift32: return b.emit(IrOpcode::BitwiseOr32, IrType::U32, {&b.emit(IrOpcode::ShiftLeftLogical32, IrType::U32, {&b.unknown(), &b.constant(32u)}), &value});
                    case Wrapper::FloatMask: return b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&value, &b.floatConstant(0x7fffu)});
                }
                return value;
            };
            auto& predicate = isNan16(source);
            auto& payloadNan = isNan16(payload);
            IrValue* guard = &payloadNan;
            if (test.andGuard) guard = &b.emit(IrOpcode::LogicalAnd, IrType::Bool, {&payloadNan, &flag});
            else if (test.orGuard) guard = &b.emit(IrOpcode::LogicalOr, IrType::Bool, {&payloadNan, &flag});
            auto& selected = test.quiet ? b.emit(IrOpcode::BitwiseOr32, IrType::U32, {&payload, &b.constant(0x0200u)}) : payload;
            auto& nan = b.emit(IrOpcode::SelectU32, IrType::U32, {guard, &selected, &b.constant(test.fallback)});
            auto& repaired = b.emit(IrOpcode::SelectU32, IrType::U32, {&predicate, &nan, test.mismatch ? &payload : &source}, test.flags);
            auto& wrapped = wrap(repaired);
            auto& query = isNan16(wrapped);
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query});
            b.keep(repaired);
            b.eliminate();
            valid &= test.reusable ? !query.HasUses() && observer.Argument(0)->Resolve() == predicate.Resolve() : query.HasUses();
            valid &= repaired.HasUses();
        }
        return valid;
    });

    passed &= run("f16 sequential payload chains balance instruction cost and preserve NaN status", [] {
        const auto isNan16 = [](Builder& b, IrValue& bits) -> IrValue& {
            auto& mag = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &b.constant(0x7fffu)});
            return b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&mag, &b.constant(0x7c00u)});
        };
        const auto quiet16 = [](Builder& b, IrValue& bits) -> IrValue& {
            return b.emit(IrOpcode::BitwiseOr32, IrType::U32, {&bits, &b.constant(0x0200u)});
        };
        bool valid = true;
        {
            Builder b;
            auto& x = b.unknown();
            auto& y = b.unknown();
            auto& basePred = isNan16(b, x);
            auto& outerPred = isNan16(b, y);
            auto& inner = b.emit(IrOpcode::SelectU32, IrType::U32, {&basePred, &b.constant(0xfe00u), &x});
            auto& outer = b.emit(IrOpcode::SelectU32, IrType::U32, {&outerPred, &quiet16(b, y), &inner});
            auto& mag = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&outer, &b.constant(0x7fffu)});
            auto& query = b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&mag, &b.constant(0x7c00u)});
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query});
            b.keep(outer);
            b.keep(mag);
            b.eliminate();
            auto* combined = observer.Argument(0)->Resolve();
            valid &= !query.HasUses() && combined->Opcode() == IrOpcode::LogicalOr && combined->Argument(0)->Resolve() == &basePred && combined->Argument(1)->Resolve() == &outerPred;
        }
        for (bool shareMagnitude : {false, true}) {
            Builder b;
            auto& lane = b.unknown();
            auto& lhs = b.unknown();
            auto& rhs = b.unknown();
            auto& basePred = isNan16(b, lane);
            auto& rhsPred = isNan16(b, rhs);
            auto& lhsPred = isNan16(b, lhs);
            auto& step0 = b.emit(IrOpcode::SelectU32, IrType::U32, {&basePred, &b.constant(0xfe00u), &lane});
            auto& step1 = b.emit(IrOpcode::SelectU32, IrType::U32, {&rhsPred, &quiet16(b, rhs), &step0});
            auto& step2 = b.emit(IrOpcode::SelectU32, IrType::U32, {&lhsPred, &quiet16(b, lhs), &step1});
            auto& mag = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&step2, &b.constant(0x7fffu)});
            auto& query = b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&mag, &b.constant(0x7c00u)});
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query});
            b.keep(step2);
            if (shareMagnitude) b.keep(mag);
            b.eliminate();
            valid &= shareMagnitude ? query.HasUses() : (!query.HasUses() && observer.Argument(0)->Resolve()->Opcode() == IrOpcode::LogicalOr);
        }
        {
            Builder b;
            auto& lane = b.unknown();
            auto& src = b.unknown();
            auto& copy = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&src, &b.constant(0xffffu)});
            auto& basePred = isNan16(b, lane);
            auto& p1 = isNan16(b, src);
            auto& p2 = isNan16(b, copy);
            auto& step0 = b.emit(IrOpcode::SelectU32, IrType::U32, {&basePred, &b.constant(0xfe00u), &lane});
            auto& step1 = b.emit(IrOpcode::SelectU32, IrType::U32, {&p1, &quiet16(b, src), &step0});
            auto& step2 = b.emit(IrOpcode::SelectU32, IrType::U32, {&p2, &quiet16(b, copy), &step1});
            auto& mag = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&step2, &b.constant(0x7fffu)});
            auto& query = b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&mag, &b.constant(0x7c00u)});
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query});
            b.keep(step2);
            b.keep(mag);
            b.eliminate();
            auto* combined = observer.Argument(0)->Resolve();
            valid &= !query.HasUses() && combined->Opcode() == IrOpcode::LogicalOr && combined->Argument(0)->Resolve() == &basePred && combined->Argument(1)->Resolve() == &p2;
        }
        for (bool keepPayload : {false, true}) {
            Builder b;
            auto& lane = b.unknown();
            auto& b0 = b.unknown();
            auto& b1 = b.unknown();
            auto& b2 = b.unknown();
            auto& notInvalid = b.emit(IrOpcode::INotEqual32, IrType::Bool, {&b.unknown(), &b.constant(0u)});
            auto& basePred = isNan16(b, lane);
            auto& p2 = b.emit(IrOpcode::LogicalAnd, IrType::Bool, {&isNan16(b, b2), &notInvalid});
            auto& p1 = isNan16(b, b1);
            auto& p0 = isNan16(b, b0);
            auto& s0 = b.emit(IrOpcode::SelectU32, IrType::U32, {&basePred, &b.constant(0xfe00u), &lane});
            auto& s1 = b.emit(IrOpcode::SelectU32, IrType::U32, {&p2, &quiet16(b, b2), &s0});
            auto& s2 = b.emit(IrOpcode::SelectU32, IrType::U32, {&p1, &quiet16(b, b1), &s1});
            auto& s3 = b.emit(IrOpcode::SelectU32, IrType::U32, {&p0, &quiet16(b, b0), &s2});
            auto& query = isNan16(b, s3);
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query});
            if (keepPayload) b.keep(s3);
            b.eliminate();
            valid &= keepPayload ? query.HasUses() : (!query.HasUses() && observer.Argument(0)->Resolve()->Opcode() == IrOpcode::LogicalOr && s3.UseCount() == 1u);
        }
        struct ChainBudgetCase { bool keepPenultimate; bool keepLastQuiet; bool lift; };
        constexpr std::array<ChainBudgetCase, 3> chainBudgetCases{{
            {true, true, false},
            {true, false, true},
            {false, true, true},
        }};
        for (const auto& test : chainBudgetCases) {
            Builder b;
            auto& lane = b.unknown();
            auto& b0 = b.unknown();
            auto& b1 = b.unknown();
            auto& b2 = b.unknown();
            auto& b3 = b.unknown();
            auto& basePred = isNan16(b, lane);
            auto& p3 = isNan16(b, b3);
            auto& p2 = isNan16(b, b2);
            auto& p1 = isNan16(b, b1);
            auto& p0 = isNan16(b, b0);
            auto& q3 = quiet16(b, b3);
            auto& q2 = quiet16(b, b2);
            auto& q1 = quiet16(b, b1);
            auto& q0 = quiet16(b, b0);
            auto& s0 = b.emit(IrOpcode::SelectU32, IrType::U32, {&basePred, &b.constant(0xfe00u), &lane});
            auto& s1 = b.emit(IrOpcode::SelectU32, IrType::U32, {&p3, &q3, &s0});
            auto& s2 = b.emit(IrOpcode::SelectU32, IrType::U32, {&p2, &q2, &s1});
            auto& s3 = b.emit(IrOpcode::SelectU32, IrType::U32, {&p1, &q1, &s2});
            auto& s4 = b.emit(IrOpcode::SelectU32, IrType::U32, {&p0, &q0, &s3});
            auto& mag = b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&s4, &b.constant(0x7fffu)});
            auto& query = b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&mag, &b.constant(0x7c00u)});
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query});
            if (test.keepPenultimate) b.keep(s3);
            if (test.keepLastQuiet) b.keep(q0);
            b.eliminate();
            if (test.lift) {
                auto* combined = observer.Argument(0)->Resolve();
                valid &= !query.HasUses() && combined->Opcode() == IrOpcode::LogicalOr;
            } else {
                valid &= query.HasUses();
            }
            if (test.keepPenultimate) valid &= s3.HasUses();
            if (test.keepLastQuiet) valid &= q0.HasUses();
        }
        {
            Builder b;
            auto& x = b.unknown();
            auto& y = b.unknown();
            auto& z = b.unknown();
            auto& inner = b.emit(IrOpcode::SelectU32, IrType::U32, {&isNan16(b, x), &b.constant(0xfe00u), &x});
            auto& outer = b.emit(IrOpcode::SelectU32, IrType::U32, {&isNan16(b, y), &z, &inner});
            auto& query = isNan16(b, outer);
            b.keep(query);
            b.keep(outer);
            b.eliminate();
            valid &= query.HasUses();
        }
        return valid;
    });

    passed &= run("f16 normal-factor FPMul16x2 NaN predicates reuse input predicate on both lanes", [] {
        enum class LaneShape { LowDirect, LowInnerSelect, LowWrapped, HighShrPacked, HighBfeRaw, HighShlInner, HighBadMask, MismatchOperand, NonZeroFlags };
        struct Case { std::uint32_t factor; LaneShape shape; bool reusable; };
        constexpr std::array<Case, 14> cases{{
            {0x40004000u, LaneShape::LowDirect, true},
            {0x0000bc00u, LaneShape::LowInnerSelect, true},
            {0x00003c00u, LaneShape::LowWrapped, true},
            {0x40000000u, LaneShape::HighShrPacked, true},
            {0xbc004000u, LaneShape::HighBfeRaw, true},
            {0x44000000u, LaneShape::HighShlInner, true},
            {0x00000000u, LaneShape::LowDirect, false},
            {0x00010001u, LaneShape::LowDirect, false},
            {0x02000200u, LaneShape::HighShrPacked, false},
            {0x7c007c00u, LaneShape::LowDirect, false},
            {0x7e007e00u, LaneShape::HighShrPacked, false},
            {0x40004000u, LaneShape::HighBadMask, false},
            {0x40004000u, LaneShape::MismatchOperand, false},
            {0x40004000u, LaneShape::NonZeroFlags, false},
        }};
        bool valid = true;
        for (const auto& test : cases) {
            Builder b;
            auto& raw = b.unknown();
            auto& lo = b.unknown();
            const auto isNan16 = [&](IrValue& bits) -> IrValue& {
                return b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &b.constant(0x7fffu)}), &b.constant(0x7c00u)});
            };
            IrValue* source = &raw;
            IrValue* mulArg = &raw;
            if (test.shape == LaneShape::LowWrapped) {
                mulArg = &b.emit(IrOpcode::BitwiseXor32, IrType::U32, {&b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&raw, &b.constant(0xffffu)}), &b.constant(0x8000u)});
            } else if (test.shape == LaneShape::HighShrPacked || test.shape == LaneShape::HighShlInner) {
                source = &b.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&raw, &b.constant(16u), &b.constant(16u)});
                if (test.shape == LaneShape::HighShrPacked) {
                    mulArg = &b.emit(IrOpcode::BitwiseOr32, IrType::U32, {
                        &b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&lo, &b.constant(0xffffu)}),
                        &b.emit(IrOpcode::ShiftLeftLogical32, IrType::U32, {source, &b.constant(16u)}),
                    });
                } else {
                    mulArg = &b.emit(IrOpcode::ShiftLeftLogical32, IrType::U32, {source, &b.constant(16u)});
                }
            } else if (test.shape == LaneShape::HighBfeRaw) {
                source = &b.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&raw, &b.constant(16u), &b.constant(16u)});
                mulArg = &raw;
            } else if (test.shape == LaneShape::HighBadMask) {
                source = &b.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&raw, &b.constant(16u), &b.constant(16u)});
                mulArg = &b.emit(IrOpcode::BitwiseOr32, IrType::U32, {
                    &b.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&lo, &b.constant(0u), &b.constant(17u)}),
                    &b.emit(IrOpcode::ShiftLeftLogical32, IrType::U32, {source, &b.constant(16u)}),
                });
            } else if (test.shape == LaneShape::MismatchOperand) {
                mulArg = &lo;
            }
            const std::uint64_t mulFlags = test.shape == LaneShape::NonZeroFlags ? 1u : 0u;
            auto& product = b.emit(IrOpcode::FPMul16x2, IrType::U32, {&b.constant(test.factor), mulArg}, mulFlags);
            IrValue* lane = &product;
            if (test.shape == LaneShape::HighShrPacked || test.shape == LaneShape::HighShlInner || test.shape == LaneShape::HighBadMask) {
                lane = &b.emit(IrOpcode::ShiftRightLogical32, IrType::U32, {&product, &b.constant(16u)});
            } else if (test.shape == LaneShape::HighBfeRaw) {
                lane = &b.emit(IrOpcode::BitFieldUExtract, IrType::U32, {&product, &b.constant(16u), &b.constant(16u)});
            }
            if (test.shape == LaneShape::LowInnerSelect || test.shape == LaneShape::HighShlInner) {
                lane = &b.emit(IrOpcode::SelectU32, IrType::U32, {&isNan16(*lane), &b.constant(0xfe00u), lane});
            }
            auto& predicate = isNan16(*source);
            auto& quieted = b.emit(IrOpcode::BitwiseOr32, IrType::U32, {source, &b.constant(0x0200u)});
            auto& repaired = b.emit(IrOpcode::SelectU32, IrType::U32, {&predicate, &quieted, lane});
            auto& query = isNan16(repaired);
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query});
            b.keep(repaired);
            b.eliminate();
            valid &= test.reusable ? !query.HasUses() && observer.Argument(0)->Resolve() == predicate.Resolve() : query.HasUses();
            valid &= repaired.HasUses();
        }
        return valid;
    });

    passed &= run("transitive f16 NaN predicate lifting resolves chains regardless of block order and preserves metadata", [] {
        for (bool reverseCreation : {false, true}) {
            Builder b;
            auto& raw = b.unknown();
            const auto isNan16 = [&](IrValue& bits) -> IrValue& {
                return b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &b.constant(0x7fffu)}), &b.constant(0x7c00u)});
            };
            IrBlock& entry = *b.block;
            IrBlock* useBlock = nullptr;
            IrBlock* defBlock = nullptr;
            if (reverseCreation) {
                useBlock = &b.program.CreateBlock();
                defBlock = &b.program.CreateBlock();
            } else {
                defBlock = &b.program.CreateBlock();
                useBlock = &b.program.CreateBlock();
            }
            b.program.BlockOrder() = {&entry, defBlock, useBlock};
            entry.AddBranch(defBlock);
            defBlock->AddBranch(useBlock);

            b.block = defBlock;
            auto& predicate = isNan16(raw);
            auto& product = b.emit(IrOpcode::FPMul16x2, IrType::U32, {&b.constant(0x40004000u), &raw});
            auto& repaired1 = b.emit(IrOpcode::SelectU32, IrType::U32, {&predicate, &raw, &product});
            auto& query1 = isNan16(repaired1);

            b.block = useBlock;
            auto& repaired2 = b.emit(IrOpcode::SelectU32, IrType::U32, {&query1, &b.constant(0xfe00u), &repaired1});
            auto& query2 = isNan16(repaired2);
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query2});
            b.keep(repaired2);

            BlockInfo info;
            info.condition = &query2;
            b.program.Metadata().blockInfo.push_back(info);

            b.eliminate();
            if (query1.HasUses() || query2.HasUses()) return false;
            if (observer.Argument(0)->Resolve() != &predicate) return false;
            if (b.program.Metadata().blockInfo.front().condition != &predicate) return false;
        }
        return true;
    });

    passed &= run("multiple f16 lifted ORs in one block stay ordered before their queries", [] {
        Builder b;
        const auto isNan16 = [&](IrValue& bits) -> IrValue& {
            return b.emit(IrOpcode::UGreaterThan32, IrType::Bool, {&b.emit(IrOpcode::BitwiseAnd32, IrType::U32, {&bits, &b.constant(0x7fffu)}), &b.constant(0x7c00u)});
        };
        std::array<IrValue*, 4> basePreds{};
        std::array<IrValue*, 4> outerPreds{};
        std::array<IrValue*, 4> queries{};
        std::array<IrValue*, 4> observers{};
        for (std::size_t i = 0u; i < 4u; ++i) {
            auto& x = b.unknown();
            auto& y = b.unknown();
            auto& basePred = isNan16(x);
            auto& outerPred = isNan16(y);
            auto& inner = b.emit(IrOpcode::SelectU32, IrType::U32, {&basePred, &b.constant(0xfe00u), &x});
            auto& quiet = b.emit(IrOpcode::BitwiseOr32, IrType::U32, {&y, &b.constant(0x0200u)});
            auto& outer = b.emit(IrOpcode::SelectU32, IrType::U32, {&outerPred, &quiet, &inner});
            auto& query = isNan16(outer);
            auto& observer = b.emit(IrOpcode::ReferenceU32, IrType::Void, {&query});
            b.keep(outer);
            basePreds[i] = &basePred;
            outerPreds[i] = &outerPred;
            queries[i] = &query;
            observers[i] = &observer;
        }
        b.eliminate();
        std::unordered_map<const IrValue*, std::size_t> order;
        std::size_t position = 0u;
        for (const IrValue* inst : b.block->Instructions()) order.emplace(inst, position++);
        for (std::size_t i = 0u; i < 4u; ++i) {
            if (queries[i]->HasUses()) return false;
            IrValue* combined = observers[i]->Argument(0)->Resolve();
            if (combined->Parent() != b.block || combined->Opcode() != IrOpcode::LogicalOr) return false;
            if (!order.contains(combined) || !order.contains(queries[i]) || !order.contains(observers[i])) return false;
            if (order.at(outerPreds[i]) >= order.at(combined) || order.at(basePreds[i]) >= order.at(combined)) return false;
            if (order.at(combined) >= order.at(queries[i]) || order.at(queries[i]) >= order.at(observers[i])) return false;
        }
        return true;
    });

    passed &= run("through Recompile, chained f16 NaN checks collapse intermediate selects", [] {
        const std::array<std::uint32_t, 8> scalarChain{
            0xe03c1000u, 0x80000400u,
            0xbf8c3f70u,
            0x64140b04u,
            0x6a160b0au,
            0xe0701000u, 0x80000b00u,
            0xbf810000u,
        };
        const auto scalarCount = NanComparisons16(Recompiled(scalarChain));
        const std::array<std::uint32_t, 12> nativePackedChain{
            0xe03c1000u, 0x80000400u,
            0xbf8c3f70u,
            0x7e0c02ffu, 0x40004000u,
            0xcc10400au, 0x18020d04u,
            0xcc0f400bu, 0x18020b0au,
            0xe0701000u, 0x80000b00u,
            0xbf810000u,
        };
        const auto nativeCount = NanComparisons16(Recompiled(nativePackedChain, true, false));
        if (scalarCount == 0u || scalarCount > 8u || nativeCount == 0u || nativeCount > 16u) {
            std::fprintf(stderr, "  f16 NaN comparisons: scalar=%zu, native=%zu\n", scalarCount, nativeCount);
            return false;
        }
        return true;
    });

    return passed ? 0 : 1;
}
