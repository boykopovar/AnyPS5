#include <codegen/x86/IAmd64OnlyInstructionMatcher.hpp>
#include <codegen/x86/DecodedInstruction.hpp>
#include <codegen/x86/Amd64OnlySubstitutionTable.hpp>
#include <codegen/x86/Sse4aLowering.hpp>
#include <codegen/x86/Sse4aOperands.hpp>
#include <codegen/x86/ClzeroLowering.hpp>
#include <codegen/x86/ClzeroOperands.hpp>
#include <codegen/x86/ReciprocalLowering.hpp>
#include <codegen/x86/ReciprocalOperands.hpp>
#include <codegen/x86/Sha256Lowering.hpp>
#include <codegen/x86/Sha256Operands.hpp>
#include <codegen/x86/Sha1Lowering.hpp>
#include <codegen/x86/Sha1Operands.hpp>
#include <codegen/x86/StubBodyBuilder.hpp>
#include <codegen/x86/ScalarCompareOperands.hpp>
#include <codegen/x86/ScalarResult.hpp>
#include <codegen/x86/WideStoreLowering.hpp>
#include <codegen/x86/WideStoreOperands.hpp>
#include <codegen/x86/MaskedStoreLowering.hpp>
#include <codegen/x86/AndnLowering.hpp>
#include <codegen/x86/BlsLowering.hpp>
#include <codegen/x86/ShiftLowering.hpp>
#include <codegen/x86/BitfieldLowering.hpp>
#include <codegen/x86/X64InstructionDecoder.hpp>
#include <codegen/x86/X64OpcodeConstants.hpp>
#include <codegen/x86/MulxLowering.hpp>
#include <codegen/x86/CountLowering.hpp>
#include <codegen/x86/MovbeLowering.hpp>
#include <codegen/x86/Avx2TwinLowering.hpp>
#include <codegen/x86/LaneSplitLowering.hpp>
#include <codegen/x86/FmaLowering.hpp>
#include <codegen/x86/VariableShiftLowering.hpp>
#include <codegen/x86/GatherLowering.hpp>
#include <codegen/x86/PermuteLowering.hpp>
#include <codegen/x86/WidenBroadcastLowering.hpp>
#include <codegen/x86/F16cLowering.hpp>
#include <codegen/CodegenException.hpp>
#include <algorithm>
#include <array>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace Codegen {

namespace {

using namespace Amd64OnlySubstitutionTable;

constexpr std::size_t kMaxInstructionLength = 15;

consteval std::array<std::uint8_t, 256> _makePrefixTable() {
    using namespace X64OpcodeConstants;
    std::array<std::uint8_t, 256> table{};
    table[PrefixLock] = 1;
    table[PrefixRepne] = 1;
    table[PrefixRep] = 1;
    table[PrefixSegCs] = 1;
    table[PrefixSegSs] = 1;
    table[PrefixSegDs] = 1;
    table[PrefixSegEs] = 1;
    table[PrefixSegFs] = 1;
    table[PrefixSegGs] = 1;
    table[PrefixOperandSize] = 1;
    table[PrefixAddressSize] = 1;
    for (std::size_t b = RexMin; b <= RexMax; ++b)
        table[b] = 2;
    return table;
}

inline constexpr std::array<std::uint8_t, 256> kPrefixClass = _makePrefixTable();

Amd64OnlyMatch _unsupported(const Entry& entry, const std::size_t length) {
    return Amd64OnlyMatch{entry.Name, length, Amd64OnlyLowering::Unsupported, {}, {}, 0};
}

const Entry& _sse4aEntry(const Sse4aOperands& operands) {
    if (operands.RegisterForm)
        return operands.Insertq ? kInsertqRegisterForm : kExtrqRegisterForm;
    return operands.Insertq ? kInsertq : kExtrq;
}

const Entry& _reciprocalEntry(const ReciprocalOperands& operands) {
    const bool squareRoot = operands.Operation == ReciprocalOperation::ReciprocalSquareRoot;
    if (operands.Scalar && operands.Vex)
        return squareRoot ? kVrsqrtss : kVrcpss;
    if (operands.Scalar)
        return squareRoot ? kRsqrtss : kRcpss;
    if (!operands.Vex)
        return squareRoot ? kRsqrtps : kRcpps;
    return squareRoot ? kVrsqrtps : kVrcpps;
}

const Entry& _sha256Entry(const Sha256Operands& operands) {
    switch (operands.Operation) {
    case Sha256Operation::Rnds2:
        return kSha256rnds2;
    case Sha256Operation::Msg1:
        return kSha256msg1;
    case Sha256Operation::Msg2:
        return kSha256msg2;
    }
    return kSha256rnds2;
}

const Entry& _sha1Entry(const Sha1Operands& operands) {
    switch (operands.Operation) {
    case Sha1Operation::Rnds4:
        return kSha1rnds4;
    case Sha1Operation::Nexte:
        return kSha1nexte;
    case Sha1Operation::Msg1:
        return kSha1msg1;
    case Sha1Operation::Msg2:
        return kSha1msg2;
    }
    return kSha1rnds4;
}

Amd64OnlyMatch _trampoline(std::string name, const std::size_t length, LoweredBody body, const bool optional = false, const bool window = false) {
    return Amd64OnlyMatch{std::move(name), length, Amd64OnlyLowering::Trampoline, {}, std::move(body.Bytes), body.ReturnBranchOffset, optional, std::move(body.Relocations), window};
}

void _moveTrailing(StubBodyBuilder& body, std::span<const std::uint8_t> trailing) {
    const X64InstructionDecoder decoder;
    while (!trailing.empty()) {
        const auto info = decoder.DecodeInstruction(trailing.data(), trailing.size());
        if (info.Length == 0 || info.Length > trailing.size())
            throw CodegenException("Trailing bytes do not split into whole instructions");
        body.Move(trailing.first(info.Length), info.HasRipRelativeDisp ? std::optional<std::size_t>(info.RipRelativeDispOffset) : std::nullopt);
        trailing = trailing.subspan(info.Length);
    }
}

template<typename TEmit>
LoweredBody _outOfLine(const std::size_t length, const std::span<const std::uint8_t> trailing, const TEmit& emit) {
    StubBodyBuilder body;
    emit(body);
    body.Advance(length);
    _moveTrailing(body, trailing);
    return body.Finish();
}

Amd64OnlyMatch _inPlace(const Entry& entry, const std::size_t length, std::vector<std::uint8_t> replacement) {
    while (replacement.size() < length) {
        const auto& nop = kNops[std::min<std::size_t>(length - replacement.size(), std::size(kNops)) - 1];
        replacement.insert(replacement.end(), nop.Bytes, nop.Bytes + nop.Size);
    }
    return Amd64OnlyMatch{entry.Name, length, Amd64OnlyLowering::InPlace, std::move(replacement), {}, 0};
}

void _emitRdpru(StubBodyBuilder& body) {
    body.Raw(std::span<const std::uint8_t>(kLeaRspBelowRedZone.Bytes, kLeaRspBelowRedZone.Size));
    body.Raw(std::span<const std::uint8_t>(kRdpruTrampolineBytes, sizeof(kRdpruTrampolineBytes)));
    body.Raw(std::span<const std::uint8_t>(kLeaRspRestore.Bytes, kLeaRspRestore.Size));
}

constexpr std::uint8_t kMcommitStc = 0xF9;

void _emitScalarCompare(StubBodyBuilder& body, const DecodedInstruction& instr, const ScalarCompareOperands& operands) {
    const std::span<const std::uint8_t> bytes(instr.Data, instr.Length);
    if (operands.RipDisplacementOffset)
        body.RipRelative(bytes, *operands.RipDisplacementOffset, operands.RipTarget);
    else
        body.Raw(bytes);
}

void _emitUnchanged(StubBodyBuilder& body, const DecodedInstruction& instr) {
    const std::span<const std::uint8_t> bytes(instr.Data, instr.Length);
    const auto info = X64InstructionDecoder().DecodeInstruction(instr.Data, instr.Length);
    if (!info.HasRipRelativeDisp) {
        body.Raw(bytes);
        return;
    }
    std::int32_t displacement = 0;
    std::memcpy(&displacement, instr.Data + info.RipRelativeDispOffset, sizeof(displacement));
    body.RipRelative(bytes, info.RipRelativeDispOffset, static_cast<std::int64_t>(instr.Length) + displacement);
}

bool _isClzeroOpcode(const DecodedInstruction& instr) {
    const auto pos = instr.OpcodeOffset();
    return pos + 2 < instr.Length && instr.Data[pos] == X64OpcodeConstants::TwoByteOpcodeEscape && instr.Data[pos + 1] == X64OpcodeConstants::TwoByteGrp7 && instr.Data[pos + 2] == 0xFC;
}

std::vector<std::uint8_t> _rdpidReplacement(const DecodedInstruction& instr) {
    using namespace X64OpcodeConstants;
    const auto opcode = instr.OpcodeOffset();
    const auto rex = opcode > 0 && instr.Data[opcode - 1] >= RexMin && instr.Data[opcode - 1] <= RexMax ? instr.Data[opcode - 1] : 0;
    const auto reg = static_cast<std::uint8_t>((instr.Data[opcode + 2] & ModRmRmMask) | ((rex & 1) << 3));
    std::vector<std::uint8_t> bytes;
    if (reg >= 8)
        bytes.push_back(0x41);
    bytes.push_back(static_cast<std::uint8_t>(0xB8 + (reg & 7)));
    bytes.insert(bytes.end(), 4, 0);
    return bytes;
}

std::vector<std::uint8_t> _rdtscpReplacement(const DecodedInstruction& instr) {
    std::vector<std::uint8_t> bytes(instr.Data, instr.Data + instr.Length);
    bytes.push_back(0xB9);
    bytes.insert(bytes.end(), 4, 0);
    return bytes;
}

bool _isCpuid(const DecodedInstruction& instr) {
    const auto opcode = instr.OpcodeOffset();
    if (opcode + 1 >= instr.Length || instr.Data[opcode] != 0x0F || instr.Data[opcode + 1] != 0xA2)
        return false;
    for (std::size_t index = 0; index < opcode; ++index) {
        const auto prefix = instr.Data[index];
        if (prefix != X64OpcodeConstants::PrefixOperandSize && (prefix < X64OpcodeConstants::RexMin || prefix > X64OpcodeConstants::RexMax))
            return false;
    }
    return true;
}

void _emitCpuidFeatures(StubBodyBuilder& body) {
    constexpr std::uint32_t kLeaf1Ecx = 0x7C401000u;
    constexpr std::uint32_t kLeaf7Ebx = 0x128u;
    constexpr std::uint32_t kExtendedEcx = 0x20u;
    std::vector<std::uint8_t> bytes;
    const auto byte = [&](const std::uint8_t value) { bytes.push_back(value); };
    const auto dword = [&](const std::uint32_t value) {
        for (std::uint32_t index = 0; index < 4; ++index) byte(static_cast<std::uint8_t>(value >> (8u * index)));
    };
    const auto jump = [&](const std::uint8_t opcode) {
        byte(opcode);
        const auto location = bytes.size();
        byte(0);
        return location;
    };
    const auto patch = [&](const std::size_t location, const std::size_t target) {
        bytes[location] = static_cast<std::uint8_t>(static_cast<std::int64_t>(target) - static_cast<std::int64_t>(location) - 1);
    };
    body.Raw(std::span<const std::uint8_t>(Amd64OnlySubstitutionTable::kLeaRspBelowRedZone.Bytes, Amd64OnlySubstitutionTable::kLeaRspBelowRedZone.Size));
    byte(0x9C);
    byte(0x56);
    byte(0x57);
    byte(0x89);
    byte(0xC6);
    byte(0x89);
    byte(0xCF);
    byte(0x0F);
    byte(0xA2);
    byte(0x83);
    byte(0xFE);
    byte(0x01);
    const auto leaf1Miss = jump(0x75);
    byte(0x81);
    byte(0xC9);
    dword(kLeaf1Ecx);
    const auto leaf1Done = jump(0xEB);
    const auto leaf7 = bytes.size();
    patch(leaf1Miss, leaf7);
    byte(0x83);
    byte(0xFE);
    byte(0x07);
    const auto leaf7Miss = jump(0x75);
    byte(0x85);
    byte(0xFF);
    const auto subleafMiss = jump(0x75);
    byte(0x81);
    byte(0xCB);
    dword(kLeaf7Ebx);
    const auto leaf7Done = jump(0xEB);
    const auto extended = bytes.size();
    patch(leaf7Miss, extended);
    byte(0x81);
    byte(0xFE);
    dword(0x80000001u);
    const auto extendedMiss = jump(0x75);
    byte(0x83);
    byte(0xC9);
    byte(static_cast<std::uint8_t>(kExtendedEcx));
    const auto done = bytes.size();
    patch(leaf1Done, done);
    patch(subleafMiss, done);
    patch(leaf7Done, done);
    patch(extendedMiss, done);
    byte(0x5F);
    byte(0x5E);
    byte(0x9D);
    body.Raw(bytes);
    body.Raw(std::span<const std::uint8_t>(Amd64OnlySubstitutionTable::kLeaRspRestore.Bytes, Amd64OnlySubstitutionTable::kLeaRspRestore.Size));
}

bool _validWait(const DecodedInstruction& instr) {
    const auto opcode = instr.Data + instr.OpcodeOffset();
    return instr.Length <= kMaxInstructionLength && std::find(instr.Data, opcode, X64OpcodeConstants::PrefixLock) == opcode;
}

class Amd64OnlyInstructionMatcher : public IAmd64OnlyInstructionMatcher {
public:
    explicit Amd64OnlyInstructionMatcher(const Amd64OnlyTarget target, const bool reportRosettaHostFeatures) : _target(target), _reportRosettaHostFeatures(reportRosettaHostFeatures) {}

    [[nodiscard]] std::optional<Amd64OnlyMatch> Match(
        const std::uint8_t* data,
        std::size_t length,
        std::span<const std::uint8_t> trailing = {},
        std::span<const std::uint8_t> following = {}
    ) const override;

    [[nodiscard]] std::optional<Amd64OnlyMatch> MatchSequence(
        std::span<const std::span<const std::uint8_t>> instructions,
        std::span<const std::uint8_t> trailing
    ) const override;

    void EmitOutOfLine(
        StubBodyBuilder& body,
        std::span<const std::uint8_t> instruction,
        bool allowInPlace = false
    ) const override;

private:
    Amd64OnlyTarget _target;
    bool _reportRosettaHostFeatures;

    [[nodiscard]] bool _lowersBmi() const { return _target == Amd64OnlyTarget::Rosetta || _target == Amd64OnlyTarget::Avx; }
    Sse4aLowering _lowering;
    Sha256Lowering _sha256Lowering;
    Sha1Lowering _sha1Lowering;
    ClzeroLowering _clzeroLowering;
    ReciprocalLowering _reciprocalLowering;
    WideStoreLowering _wideStoreLowering;

    [[nodiscard]] Amd64OnlyMatch _matchMovnts(const DecodedInstruction& instr, const Entry& entry) const;
    [[nodiscard]] Amd64OnlyMatch _matchSse4a(const DecodedInstruction& instr, const Entry& entry, const Entry& registerFormEntry, std::span<const std::uint8_t> trailing) const;
    [[nodiscard]] Amd64OnlyMatch _matchSha256(const DecodedInstruction& instr, std::span<const std::uint8_t> trailing) const;
    [[nodiscard]] Amd64OnlyMatch _matchSha1(const DecodedInstruction& instr, std::span<const std::uint8_t> trailing) const;
    [[nodiscard]] Amd64OnlyMatch _matchClzero(const DecodedInstruction& instr, std::span<const std::uint8_t> trailing) const;
    [[nodiscard]] Amd64OnlyMatch _matchRdpru(const DecodedInstruction& instr, std::span<const std::uint8_t> trailing) const;
    [[nodiscard]] Amd64OnlyMatch _matchMcommit(const DecodedInstruction& instr) const;
    [[nodiscard]] std::optional<Amd64OnlyMatch> _matchScalarResult(const DecodedInstruction& instr, std::span<const std::uint8_t> trailing, std::span<const std::uint8_t> following) const;
    [[nodiscard]] std::optional<Amd64OnlyMatch> _matchRosettaVex(const DecodedInstruction& instr, std::uint8_t lead, std::span<const std::uint8_t> trailing, std::span<const std::uint8_t> following) const;
    [[nodiscard]] const char* _emitOutOfLine(StubBodyBuilder& body, const DecodedInstruction& instr) const;
    [[nodiscard]] const char* _emitInPlace(StubBodyBuilder& body, const DecodedInstruction& instr) const;
};

Amd64OnlyMatch Amd64OnlyInstructionMatcher::_matchMovnts(const DecodedInstruction& instr, const Entry& entry) const {
    using namespace X64OpcodeConstants;
    const auto opcodeOffset = instr.OpcodeOffset();
    if (std::find(instr.Data, instr.Data + opcodeOffset, PrefixLock) != instr.Data + opcodeOffset)
        throw CodegenException("MOVNTSS/MOVNTSD with a LOCK prefix");
    if (opcodeOffset + 2 >= instr.Length)
        throw CodegenException("MOVNTSS/MOVNTSD truncated before its ModRM byte");
    const auto modrm = instr.Data[opcodeOffset + 2];
    if (((modrm >> ModRmModShift) & ModRmModMask) == ModRmModRegister)
        throw CodegenException("MOVNTSS/MOVNTSD with a register operand");
    std::vector<std::uint8_t> replacement(instr.Data, instr.Data + instr.Length);
    replacement[opcodeOffset + 1] = kMovsStoreOpcode;
    return Amd64OnlyMatch{entry.Name, instr.Length, Amd64OnlyLowering::InPlace, std::move(replacement), {}, 0};
}

Amd64OnlyMatch Amd64OnlyInstructionMatcher::_matchSse4a(const DecodedInstruction& instr, const Entry& entry, const Entry& registerFormEntry, std::span<const std::uint8_t> trailing) const {
    const auto operands = DecodeSse4a(instr.Data, instr.Length);
    if (!operands.RegisterForm && trailing.empty()) {
        if (auto inPlace = _lowering.LowerInPlace(operands, instr.Length))
            return Amd64OnlyMatch{entry.Name, instr.Length, Amd64OnlyLowering::InPlace, std::move(*inPlace), {}, 0};
    }
    const auto& name = operands.RegisterForm ? registerFormEntry.Name : entry.Name;
    return _trampoline(name, instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { _lowering.EmitOutOfLine(body, operands); }), false, true);
}

Amd64OnlyMatch Amd64OnlyInstructionMatcher::_matchSha256(const DecodedInstruction& instr, std::span<const std::uint8_t> trailing) const {
    const auto operands = DecodeSha256(instr.Data, instr.Length);
    return _trampoline(_sha256Entry(operands).Name, instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { _sha256Lowering.EmitOutOfLine(body, operands); }), false, true);
}

Amd64OnlyMatch Amd64OnlyInstructionMatcher::_matchSha1(const DecodedInstruction& instr, std::span<const std::uint8_t> trailing) const {
    const auto operands = DecodeSha1(instr.Data, instr.Length);
    return _trampoline(_sha1Entry(operands).Name, instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { _sha1Lowering.EmitOutOfLine(body, operands); }), false, true);
}

Amd64OnlyMatch Amd64OnlyInstructionMatcher::_matchClzero(const DecodedInstruction& instr, std::span<const std::uint8_t> trailing) const {
    const auto operands = DecodeClzero(instr.Data, instr.Length);
    return _trampoline(kClzero.Name, instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { _clzeroLowering.EmitOutOfLine(body, operands); }), false, true);
}

Amd64OnlyMatch Amd64OnlyInstructionMatcher::_matchRdpru(const DecodedInstruction& instr, std::span<const std::uint8_t> trailing) const {
    if (!_validWait(instr))
        return _unsupported(kRdpru, instr.Length);
    return _trampoline(kRdpru.Name, instr.Length, _outOfLine(instr.Length, trailing, [](StubBodyBuilder& body) { _emitRdpru(body); }), false, true);
}

Amd64OnlyMatch Amd64OnlyInstructionMatcher::_matchMcommit(const DecodedInstruction& instr) const {
    if (!_validWait(instr))
        return _unsupported(kMcommit, instr.Length);
    return _inPlace(kMcommit, instr.Length, {kMcommitStc});
}

std::optional<Amd64OnlyMatch> Amd64OnlyInstructionMatcher::_matchScalarResult(const DecodedInstruction& instr, const std::span<const std::uint8_t> trailing, const std::span<const std::uint8_t> following) const {
    if (_target != Amd64OnlyTarget::Rosetta || !ReloadFollowsScalarResult({instr.Data, instr.Length}, following))
        return std::nullopt;
    auto match = _trampoline(kScalarResult.Name, instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { _emitUnchanged(body, instr); }), true);
    match.PlacedLast = true;
    return match;
}

std::optional<Amd64OnlyMatch> Amd64OnlyInstructionMatcher::_matchRosettaVex(const DecodedInstruction& instr, const std::uint8_t lead, std::span<const std::uint8_t> trailing, const std::span<const std::uint8_t> following) const {
    if (lead == X64OpcodeConstants::OneByteVex3) {
        if (const auto andn = DecodeAndn(instr.Data, instr.Length))
            return _trampoline("ANDN", instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { EmitAndn(body, *andn); }));
        if (const auto bls = DecodeBls(instr.Data, instr.Length))
            return _trampoline(BlsName(bls->Operation), instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { EmitBls(body, *bls); }));
        if (const auto shift = DecodeShift(instr.Data, instr.Length)) {
            const bool preserveFlags = !trailing.empty() || !FlagsDeadAfter(following);
            return _trampoline(ShiftName(shift->Operation), instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { EmitShift(body, *shift, preserveFlags); }));
        }
        if (const auto bitfield = DecodeBitfield(instr.Data, instr.Length))
            return _trampoline(BitfieldName(bitfield->Operation), instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { EmitBitfield(body, *bitfield); }));
    }
    if (_target == Amd64OnlyTarget::Rosetta) {
        if (const auto wide = DecodeVexWideStore(instr.Data, instr.Length))
            return _trampoline(kWideStore.Name, instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { _wideStoreLowering.EmitOutOfLine(body, *wide); }), false, true);
        if (const auto compare = DecodeScalarCompare(instr.Data, instr.Length))
            return _trampoline(kScalarCompare.Name, instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { _emitScalarCompare(body, instr, *compare); }), true);
        if (lead == X64OpcodeConstants::OneByteVex3) {
            if (const auto masked = DecodeMaskedStore(instr.Data, instr.Length))
                return _trampoline(masked->Name, instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { EmitMaskedStore(body, *masked); }));
            if (const auto probed = DecodeHalfFloatStore(instr.Data, instr.Length))
                return _trampoline(probed->Name, instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { EmitProbedStore(body, *probed); }));
        }
    }
    if (lead == X64OpcodeConstants::OneByteVex3) {
        if (const auto mulx = DecodeMulx(instr.Data, instr.Length))
            return _trampoline("MULX", instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { EmitMulx(body, *mulx); }));
    }
    return _matchScalarResult(instr, trailing, following);
}

const char* Amd64OnlyInstructionMatcher::_emitOutOfLine(StubBodyBuilder& body, const DecodedInstruction& instr) const {
    if (_reportRosettaHostFeatures && _isCpuid(instr)) {
        _emitCpuidFeatures(body);
        return kCpuidFeatures.Name;
    }
    if (const auto twin = _target == Amd64OnlyTarget::Avx ? DecodeAvx2Twin(instr.Data, instr.Length) : std::nullopt) {
        EmitAvx2Twin(body, *twin);
        return twin->Name;
    }
    if (const auto split = _target == Amd64OnlyTarget::Avx ? DecodeLaneSplit(instr.Data, instr.Length) : std::nullopt) {
        EmitLaneSplit(body, *split);
        return "256-bit integer";
    }
    if (const auto fused = _target == Amd64OnlyTarget::Avx ? DecodeFma(instr.Data, instr.Length) : std::nullopt) {
        EmitFma(body, *fused);
        return fused->Name;
    }
    if (const auto permute = _target == Amd64OnlyTarget::Avx ? DecodePermute(instr.Data, instr.Length) : std::nullopt) {
        EmitPermute(body, *permute);
        return permute->Name;
    }
    if (const auto widen = _target == Amd64OnlyTarget::Avx ? DecodeWidenBroadcast(instr.Data, instr.Length) : std::nullopt) {
        EmitWidenBroadcast(body, *widen);
        return widen->Name;
    }
    if (const auto shift = _target == Amd64OnlyTarget::Avx ? DecodeVariableShift(instr.Data, instr.Length) : std::nullopt) {
        EmitVariableShift(body, *shift);
        return shift->Name;
    }
    if (const auto gather = _target == Amd64OnlyTarget::Avx ? DecodeGather(instr.Data, instr.Length) : std::nullopt) {
        EmitGather(body, *gather);
        return gather->Name;
    }
    if (const auto f16c = _target == Amd64OnlyTarget::Avx ? DecodeF16c(instr.Data, instr.Length) : std::nullopt) {
        EmitF16c(body, *f16c);
        return f16c->Name;
    }
    if (instr.IsExtrq() || instr.IsInsertq()) {
        const auto operands = DecodeSse4a(instr.Data, instr.Length);
        _lowering.EmitOutOfLine(body, operands);
        return _sse4aEntry(operands).Name;
    }
    if (instr.IsSha256()) {
        const auto operands = DecodeSha256(instr.Data, instr.Length);
        _sha256Lowering.EmitOutOfLine(body, operands);
        return _sha256Entry(operands).Name;
    }
    if (instr.IsSha1()) {
        const auto operands = DecodeSha1(instr.Data, instr.Length);
        _sha1Lowering.EmitOutOfLine(body, operands);
        return _sha1Entry(operands).Name;
    }
    if (instr.IsClzero()) {
        _clzeroLowering.EmitOutOfLine(body, DecodeClzero(instr.Data, instr.Length));
        return kClzero.Name;
    }
    if (const auto reciprocal = DecodeReciprocal(instr.Data, instr.Length)) {
        _reciprocalLowering.EmitOutOfLine(body, *reciprocal);
        return _reciprocalEntry(*reciprocal).Name;
    }
    if (instr.IsRdpru()) {
        if (!_validWait(instr))
            return nullptr;
        _emitRdpru(body);
        return kRdpru.Name;
    }
    if (instr.IsMcommit()) {
        if (!_validWait(instr))
            return nullptr;
        body.Raw(std::span<const std::uint8_t>(&kMcommitStc, 1));
        return kMcommit.Name;
    }
    if (_lowersBmi() && instr.IsRdpid()) {
        body.Raw(_rdpidReplacement(instr));
        return kRdpid.Name;
    }
    if (const auto andn = _lowersBmi() ? DecodeAndn(instr.Data, instr.Length) : std::nullopt) {
        EmitAndn(body, *andn);
        return "ANDN";
    }
    if (const auto bls = _lowersBmi() ? DecodeBls(instr.Data, instr.Length) : std::nullopt) {
        EmitBls(body, *bls);
        return BlsName(bls->Operation);
    }
    if (const auto shift = _lowersBmi() ? DecodeShift(instr.Data, instr.Length) : std::nullopt) {
        EmitShift(body, *shift);
        return ShiftName(shift->Operation);
    }
    if (const auto bitfield = _lowersBmi() ? DecodeBitfield(instr.Data, instr.Length) : std::nullopt) {
        EmitBitfield(body, *bitfield);
        return BitfieldName(bitfield->Operation);
    }
    if (const auto count = _target == Amd64OnlyTarget::Avx ? DecodeCount(instr.Data, instr.Length) : std::nullopt) {
        EmitCount(body, *count);
        return CountName(count->Operation);
    }
    if (const auto movbe = _target == Amd64OnlyTarget::Avx ? DecodeMovbe(instr.Data, instr.Length) : std::nullopt) {
        EmitMovbe(body, *movbe);
        return "MOVBE";
    }
    if (_target == Amd64OnlyTarget::Rosetta && instr.IsRdtscp()) {
        body.Raw(_rdtscpReplacement(instr));
        return kRdtscp.Name;
    }
    if (const auto wide = _target == Amd64OnlyTarget::Rosetta ? DecodeVexWideStore(instr.Data, instr.Length) : std::nullopt) {
        _wideStoreLowering.EmitOutOfLine(body, *wide);
        return kWideStore.Name;
    }
    if (const auto compare = _target == Amd64OnlyTarget::Rosetta ? DecodeScalarCompare(instr.Data, instr.Length) : std::nullopt) {
        _emitScalarCompare(body, instr, *compare);
        return kScalarCompare.Name;
    }
    if (_target == Amd64OnlyTarget::Rosetta && IsScalarResult({instr.Data, instr.Length})) {
        _emitUnchanged(body, instr);
        return kScalarResult.Name;
    }
    if (const auto masked = _target == Amd64OnlyTarget::Rosetta ? DecodeMaskedStore(instr.Data, instr.Length) : std::nullopt) {
        EmitMaskedStore(body, *masked);
        return masked->Name;
    }
    if (const auto probed = _target == Amd64OnlyTarget::Rosetta ? DecodeHalfFloatStore(instr.Data, instr.Length) : std::nullopt) {
        EmitProbedStore(body, *probed);
        return probed->Name;
    }
    if (const auto mulx = _lowersBmi() ? DecodeMulx(instr.Data, instr.Length) : std::nullopt) {
        EmitMulx(body, *mulx);
        return "MULX";
    }
    return nullptr;
}

const char* Amd64OnlyInstructionMatcher::_emitInPlace(StubBodyBuilder& body, const DecodedInstruction& instr) const {
    if (const auto inPlace = Match(instr.Data, instr.Length); inPlace && inPlace->Lowering == Amd64OnlyLowering::InPlace) {
        for (const auto* entry : {&kMovntss, &kMovntsd, &kMonitorx, &kMwaitx, &kRdseed, &kXsaveopt, &kClwb, &kClflush, &kClflushopt}) {
            if (inPlace->InstructionName != entry->Name)
                continue;
            const X64InstructionDecoder decoder;
            const std::span<const std::uint8_t> replacement(inPlace->ReplacementBytes);
            for (std::size_t offset = 0; offset < replacement.size();) {
                const auto info = decoder.DecodeInstruction(replacement.data() + offset, replacement.size() - offset);
                if (info.Length == 0 || info.Length > replacement.size() - offset)
                    throw CodegenException("In-place replacement does not split into whole instructions");
                const auto part = replacement.subspan(offset, info.Length);
                if (info.HasRipRelativeDisp) {
                    std::int32_t displacement = 0;
                    std::memcpy(&displacement, part.data() + info.RipRelativeDispOffset, sizeof(displacement));
                    body.RipRelative(part, info.RipRelativeDispOffset, static_cast<std::int64_t>(offset + info.Length) + displacement);
                } else {
                    body.Raw(part);
                }
                offset += info.Length;
            }
            return entry->Name;
        }
    }
    return nullptr;
}

void Amd64OnlyInstructionMatcher::EmitOutOfLine(StubBodyBuilder& body, const std::span<const std::uint8_t> instruction, const bool allowInPlace) const {
    const DecodedInstruction instr{instruction.data(), instruction.size()};
    const auto* emitted = _emitOutOfLine(body, instr);
    if (emitted == nullptr && allowInPlace)
        emitted = _emitInPlace(body, instr);
    if (emitted == nullptr)
        throw CodegenException("AMD-only instruction has no out-of-line lowering");
    body.Advance(instruction.size());
}

std::optional<Amd64OnlyMatch> Amd64OnlyInstructionMatcher::MatchSequence(
    std::span<const std::span<const std::uint8_t>> instructions,
    std::span<const std::uint8_t> trailing
) const {
    if (instructions.empty())
        return std::nullopt;
    StubBodyBuilder body;
    const char* name = nullptr;
    for (const auto& instruction : instructions) {
        const DecodedInstruction instr{instruction.data(), instruction.size()};
        auto emitted = _emitOutOfLine(body, instr);
        if (emitted == nullptr && name != nullptr)
            emitted = _emitInPlace(body, instr);
        if (emitted == nullptr)
            return std::nullopt;
        if (name == nullptr)
            name = emitted;
        body.Advance(instr.Length);
    }
    _moveTrailing(body, trailing);
    const DecodedInstruction first{instructions.front().data(), instructions.front().size()};
    const bool optional = DecodeReciprocal(first.Data, first.Length).has_value() || (_lowersBmi() && (first.IsRdpid() || first.IsRdtscp()));
    return _trampoline(name, instructions.front().size(), body.Finish(), optional);
}

std::optional<Amd64OnlyMatch> Amd64OnlyInstructionMatcher::Match(
    const std::uint8_t* data,
    std::size_t length,
    std::span<const std::uint8_t> trailing,
    const std::span<const std::uint8_t> following
) const {
    using namespace X64OpcodeConstants;
    std::size_t pos = 0;
    bool seenRex = false;
    while (pos < length) {
        const auto kind = kPrefixClass[data[pos]];
        if (kind == 0)
            break;
        if (kind == 2)
            seenRex = true;
        ++pos;
    }
    if (pos >= length)
        return std::nullopt;
    const auto lead = data[pos];

    if (_target == Amd64OnlyTarget::FlushOnly) {
        if (lead != TwoByteOpcodeEscape || pos + 1 >= length || data[pos + 1] != 0xAE)
            return std::nullopt;
        const DecodedInstruction instr{data, length};
        const Entry* flush = instr.IsClflush() ? &kClflush : instr.IsClflushopt() ? &kClflushopt : instr.IsClwb() ? &kClwb : nullptr;
        if (flush == nullptr)
            return std::nullopt;
        const auto opcode = instr.Data + pos;
        if (std::find(instr.Data, opcode, PrefixLock) != opcode)
            return std::nullopt;
        auto match = _inPlace(*flush, length, {});
        match.MovableNop = true;
        return match;
    }

    if (lead == TwoByteOpcodeEscape) {
        if (pos + 1 >= length)
            return std::nullopt;
        const DecodedInstruction instr{data, length};
        switch (data[pos + 1]) {
        case 0x2B:
            if (instr.IsMovntss())
                return _matchMovnts(instr, kMovntss);
            if (instr.IsMovntsd())
                return _matchMovnts(instr, kMovntsd);
            return std::nullopt;
        case 0x78:
        case 0x79:
            if (instr.IsExtrq())
                return _matchSse4a(instr, kExtrq, kExtrqRegisterForm, trailing);
            if (instr.IsInsertq())
                return _matchSse4a(instr, kInsertq, kInsertqRegisterForm, trailing);
            return std::nullopt;
        case 0x38:
            if (instr.IsSha256())
                return _matchSha256(instr, trailing);
            if (instr.IsSha1())
                return _matchSha1(instr, trailing);
            if (_target == Amd64OnlyTarget::Avx) {
                if (const auto movbe = DecodeMovbe(data, length))
                    return _trampoline("MOVBE", length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { EmitMovbe(body, *movbe); }), false, true);
            }
            return std::nullopt;
        case 0x3A:
            if (instr.IsSha1())
                return _matchSha1(instr, trailing);
            return _matchScalarResult(instr, trailing, following);
        case 0x51:
        case 0x5A:
            return _matchScalarResult(instr, trailing, following);
        case 0x01:
            if (instr.IsMonitorx())
                return _validWait(instr) ? _inPlace(kMonitorx, length, {}) : _unsupported(kMonitorx, length);
            if (instr.IsMwaitx())
                return _validWait(instr) ? _inPlace(kMwaitx, length, std::vector<std::uint8_t>(kPause.Bytes, kPause.Bytes + kPause.Size)) : _unsupported(kMwaitx, length);
            if (instr.IsClzero())
                return _matchClzero(instr, trailing);
            if (_isClzeroOpcode(instr))
                return _unsupported(kClzero, length);
            if (instr.IsRdpru())
                return _matchRdpru(instr, trailing);
            if (instr.IsMcommit())
                return _matchMcommit(instr);
            if (_target == Amd64OnlyTarget::Rosetta && instr.IsRdtscp())
                return _trampoline(kRdtscp.Name, length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { body.Raw(_rdtscpReplacement(instr)); }), true);
            return std::nullopt;
        case 0x52:
        case 0x53:
            if (const auto reciprocal = DecodeReciprocal(data, length))
                return _trampoline(_reciprocalEntry(*reciprocal).Name, length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { _reciprocalLowering.EmitOutOfLine(body, *reciprocal); }), true);
            return std::nullopt;
        case 0xBC:
        case 0xBD:
            if (_target == Amd64OnlyTarget::Avx) {
                if (const auto count = DecodeCount(data, length))
                    return _trampoline(CountName(count->Operation), length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { EmitCount(body, *count); }), false, true);
            }
            return std::nullopt;
        case 0xC7:
            if (!_lowersBmi())
                return std::nullopt;
            if (_target == Amd64OnlyTarget::Rosetta && instr.IsRdseed()) {
                std::vector<std::uint8_t> replacement(instr.Data, instr.Data + instr.Length);
                replacement[instr.OpcodeOffset() + 2] &= static_cast<std::uint8_t>(~(1u << ModRmRegShift));
                return Amd64OnlyMatch{kRdseed.Name, instr.Length, Amd64OnlyLowering::InPlace, std::move(replacement), {}, 0};
            }
            if (instr.IsRdpid())
                return _trampoline(kRdpid.Name, instr.Length, _outOfLine(instr.Length, trailing, [&](StubBodyBuilder& body) { body.Raw(_rdpidReplacement(instr)); }), true);
            return std::nullopt;
        case 0xAE: {
            const Entry* flush = instr.IsClflush() ? &kClflush : instr.IsClflushopt() ? &kClflushopt : instr.IsClwb() ? &kClwb : nullptr;
            if (flush != nullptr) {
                const auto opcode = instr.Data + pos;
                if (std::find(instr.Data, opcode, PrefixLock) != opcode)
                    throw CodegenException(std::string(flush->Name) + " with a LOCK prefix");
                auto match = _inPlace(*flush, length, {});
                match.MovableNop = true;
                return match;
            }
            if (_target == Amd64OnlyTarget::Rosetta && instr.IsXsaveopt()) {
                std::vector<std::uint8_t> replacement(instr.Data, instr.Data + instr.Length);
                replacement[instr.OpcodeOffset() + 2] &= static_cast<std::uint8_t>(~(2u << ModRmRegShift));
                return Amd64OnlyMatch{kXsaveopt.Name, instr.Length, Amd64OnlyLowering::InPlace, std::move(replacement), {}, 0};
            }
            return std::nullopt;
        }
        case 0xA2:
            if (_lowersBmi() && _reportRosettaHostFeatures && _isCpuid(instr))
                return _trampoline(kCpuidFeatures.Name, length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { _emitCpuidFeatures(body); }), true);
            return std::nullopt;
        case 0xC2:
            if (_target == Amd64OnlyTarget::Rosetta) {
                if (const auto compare = DecodeScalarCompare(data, length))
                    return _trampoline(kScalarCompare.Name, length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { _emitScalarCompare(body, instr, *compare); }), true);
            }
            return std::nullopt;
        default:
            return std::nullopt;
        }
    }

    if (seenRex || (lead != OneByteVex3 && lead != OneByteVex2))
        return std::nullopt;

    if (const auto reciprocal = DecodeReciprocal(data, length))
        return _trampoline(_reciprocalEntry(*reciprocal).Name, length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { _reciprocalLowering.EmitOutOfLine(body, *reciprocal); }), true);

    if (_target == Amd64OnlyTarget::Avx) {
        if (lead == OneByteVex3) {
            if (auto twin = DecodeAvx2Twin(data, length))
                return Amd64OnlyMatch{twin->Name, length, Amd64OnlyLowering::InPlace, std::move(twin->Replacement), {}, 0};
        }
        if (const auto split = DecodeLaneSplit(data, length))
            return _trampoline("256-bit integer", length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { EmitLaneSplit(body, *split); }), false, true);
        if (lead == OneByteVex3) {
            if (const auto fused = DecodeFma(data, length))
                return _trampoline(fused->Name, length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { EmitFma(body, *fused); }), false, true);
            if (const auto permute = DecodePermute(data, length))
                return _trampoline(permute->Name, length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { EmitPermute(body, *permute); }), false, true);
            if (const auto widen = DecodeWidenBroadcast(data, length))
                return _trampoline(widen->Name, length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { EmitWidenBroadcast(body, *widen); }), false, true);
            if (const auto f16c = DecodeF16c(data, length))
                return _trampoline(f16c->Name, length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { EmitF16c(body, *f16c); }), false, true);
            if (const auto shift = DecodeVariableShift(data, length))
                return _trampoline(shift->Name, length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { EmitVariableShift(body, *shift); }), false, true);
            if (const auto gather = DecodeGather(data, length))
                return _trampoline(gather->Name, length, _outOfLine(length, trailing, [&](StubBodyBuilder& body) { EmitGather(body, *gather); }), false, true);
        }
    }

    if (!_lowersBmi())
        return std::nullopt;

    return _matchRosettaVex(DecodedInstruction{data, length}, lead, trailing, following);
}

}

std::unique_ptr<IAmd64OnlyInstructionMatcher> MakeAmd64OnlyInstructionMatcher(const Amd64OnlyTarget target, const bool reportRosettaHostFeatures) {
    return std::make_unique<Amd64OnlyInstructionMatcher>(target, reportRosettaHostFeatures);
}

}
