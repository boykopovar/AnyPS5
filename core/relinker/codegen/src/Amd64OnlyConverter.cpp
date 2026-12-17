#include <codegen/IAmd64OnlyConverter.hpp>
#include <codegen/IInstructionScanner.hpp>
#include <codegen/CodegenException.hpp>
#include <codegen/x86/Amd64OnlySubstitutionTable.hpp>
#include <codegen/x86/DecodedInstruction.hpp>
#include <codegen/x86/X64InstructionDecoder.hpp>
#include <codegen/x86/X64OpcodeConstants.hpp>
#include <codegen/x86/IAmd64OnlyInstructionMatcher.hpp>
#include <codegen/x86/StubBodyBuilder.hpp>
#include <algorithm>
#include <cstring>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

namespace Codegen {

namespace {

template<typename TOperation>
auto _atFileOffset(const Domain::FileByteOffset base, const TOperation& operation) {
    try {
        return operation();
    } catch (const CodegenException& e) {
        throw CodegenException(e.what(), base + e.FailureOffset);
    }
}

constexpr std::int64_t kShortJumpSize = 2;
constexpr std::uint32_t kLoadSegment = 1;
constexpr std::uint32_t kExecutableSegment = 1;
constexpr std::uint8_t kLea = 0x8D;
constexpr std::uint64_t kIslandSearchBytes = 0x100;
constexpr std::size_t kFlagScanBytes = 0x80;

struct Placement {
    std::vector<TrampolineSite> Sites;
    std::vector<std::size_t> Claimed;
    std::vector<std::size_t> Consumed;
    std::size_t ReplacementLength = 0;
};

class WindowPlacer {
public:
    WindowPlacer(
        std::vector<std::uint8_t>& seg,
        const std::vector<InstructionMatch>& matches,
        const Domain::ProgramHeader& ph,
        const std::set<std::uint64_t>& branchTargets,
        const std::set<std::size_t>& pending,
        const std::set<std::size_t>& movableNops,
        const std::set<std::size_t>& claimed,
        const IAmd64OnlyInstructionMatcher& matcher,
        const bool keepSegmentAccesses
    ) : _seg(seg), _matches(matches), _ph(ph), _branchTargets(branchTargets), _pending(pending), _movableNops(movableNops), _claimed(claimed), _matcher(matcher), _keepSegmentAccesses(keepSegmentAccesses) {}

    [[nodiscard]] std::optional<Placement> Window(const std::size_t index) const {
        std::optional<Placement> fallback;
        for (const bool avoidSegment : {true, false}) {
            if (!avoidSegment && _keepSegmentAccesses)
                break;
            if (const auto last = _forwardEnd(index, avoidSegment)) {
                if (auto placement = _relocate(index, index, *last))
                    return placement;
            }
            if (const auto first = _backwardStart(index, avoidSegment)) {
                if (auto placement = _relocate(index, *first, index))
                    return placement;
            }
            if (!fallback && index + 1 < _matches.size() && _pending.contains(index + 1) && !_claimed.contains(index + 1) && !_keptSegment(index + 1, avoidSegment))
                fallback = _relocate(index, index, index + 1, true);
        }
        return fallback;
    }

    [[nodiscard]] std::optional<Placement> Island(const std::size_t index) {
        const auto store = _address(index);
        for (const bool useReturnPadding : {false, true}) {
            for (std::size_t distance = 1;; ++distance) {
                bool inReach = false;
                for (const bool before : {true, false}) {
                    if (before ? distance > index : index + distance >= _matches.size())
                        continue;
                    const auto start = before ? index - distance : index + distance;
                    if (_address(start) + kIslandSearchBytes < store || _address(start) > store + kIslandSearchBytes)
                        continue;
                    inReach = true;
                    auto placement = useReturnPadding ? _returnPaddingAt(index, start) : _islandAt(index, start);
                    if (placement)
                        return placement;
                }
                if (!inReach)
                    break;
            }
        }
        return std::nullopt;
    }

private:
    std::vector<std::uint8_t>& _seg;
    const std::vector<InstructionMatch>& _matches;
    const Domain::ProgramHeader& _ph;
    const std::set<std::uint64_t>& _branchTargets;
    const std::set<std::size_t>& _pending;
    const std::set<std::size_t>& _movableNops;
    const std::set<std::size_t>& _claimed;
    const IAmd64OnlyInstructionMatcher& _matcher;
    const bool _keepSegmentAccesses;
    X64InstructionDecoder _decoder;

    [[nodiscard]] std::uint64_t _address(const std::size_t index) const { return _ph.MappedAddress + _matches[index].Offset; }
    [[nodiscard]] std::uint64_t _end(const std::size_t index) const { return _address(index) + _matches[index].Length; }
    [[nodiscard]] static std::int64_t _distance(const std::uint64_t to, const std::uint64_t from) { return static_cast<std::int64_t>(to - from); }
    [[nodiscard]] std::span<const std::uint8_t> _bytes(const std::size_t index) const { return {_seg.data() + _matches[index].Offset, _matches[index].Length}; }
    [[nodiscard]] DecodedInstructionInfo _info(const std::size_t index) const { return _decoder.DecodeInstruction(_seg.data() + _matches[index].Offset, _matches[index].Length); }

    [[nodiscard]] bool _entered(const std::uint64_t start, const std::uint64_t end) const {
        const auto hit = _branchTargets.upper_bound(start);
        return hit != _branchTargets.end() && *hit < end;
    }

    [[nodiscard]] bool _int3(const std::size_t index) const {
        const auto bytes = _bytes(index);
        return bytes.size() == 1 && bytes[0] == X64OpcodeConstants::OneByteInt3;
    }

    [[nodiscard]] bool _padding(const std::size_t index) const {
        if (_movableNops.contains(index))
            return false;
        const auto info = _info(index);
        if (info.IsTwoByteOpcode)
            return info.Opcode == X64OpcodeConstants::TwoByteNopModRm;
        if (info.Opcode != X64OpcodeConstants::OneByteNop)
            return _int3(index);
        const auto prefixes = _bytes(index).first(info.OpcodeOffset);
        return (info.RexPrefix & X64OpcodeConstants::RexBBit) == 0 && std::find(prefixes.begin(), prefixes.end(), X64OpcodeConstants::PrefixRep) == prefixes.end();
    }

    [[nodiscard]] bool _mayBeEntered(const std::size_t index) const {
        for (auto previous = index; previous > 0; --previous) {
            if (_end(previous - 1) != _address(previous) || _blocksFollowing(previous - 1))
                return true;
            if (!_padding(previous - 1))
                return false;
        }
        return true;
    }

    [[nodiscard]] bool _enteredWithin(const std::size_t first, const std::size_t last) const {
        if (_entered(_address(first), _end(last)))
            return true;
        for (auto index = first + 1; index <= last; ++index) {
            if (!_int3(index) && _mayBeEntered(index))
                return true;
        }
        return false;
    }

    [[nodiscard]] bool _blocksFollowing(const std::size_t index) const {
        const auto kind = _info(index).FlowKind;
        return kind != ControlFlowKind::Sequential && kind != ControlFlowKind::ConditionalBranch;
    }

    [[nodiscard]] bool _keptSegment(const std::size_t index, const bool avoidSegment) const {
        return (avoidSegment || _keepSegmentAccesses) && _info(index).SegmentPrefix != 0;
    }

    [[nodiscard]] bool _movable(const std::size_t index, const bool last, const bool avoidSegment = false) const {
        return !_claimed.contains(index) && !_pending.contains(index) && (last || !_blocksFollowing(index)) && !_keptSegment(index, avoidSegment);
    }

    [[nodiscard]] TrampolineSite _site(const std::uint64_t start, const std::size_t length, LoweredBody body) const {
        const auto offset = static_cast<std::size_t>(start - _ph.MappedAddress);
        return {
            static_cast<Domain::FileByteOffset>(_ph.Offset + offset),
            static_cast<Domain::VirtualAddress>(start),
            length,
            std::vector<std::uint8_t>(_seg.begin() + static_cast<std::ptrdiff_t>(offset), _seg.begin() + static_cast<std::ptrdiff_t>(offset + length)),
            std::move(body.Bytes),
            body.ReturnBranchOffset,
            std::move(body.Relocations)
        };
    }

    [[nodiscard]] bool _spansJump(const std::size_t first, const std::size_t last) const {
        return _end(last) - _address(first) >= Amd64OnlySubstitutionTable::kJmpRel32.Size;
    }

    [[nodiscard]] std::optional<std::size_t> _forwardEnd(const std::size_t index, const bool avoidSegment) const {
        for (auto last = index + 1; last < _matches.size(); ++last) {
            const bool spans = _spansJump(index, last);
            if (_pending.contains(last)) {
                if (_claimed.contains(last) || _keptSegment(last, avoidSegment))
                    return std::nullopt;
            } else if (!_movable(last, spans, avoidSegment)) {
                return std::nullopt;
            }
            if (spans)
                return last;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::size_t> _backwardStart(const std::size_t index, const bool avoidSegment) const {
        for (auto first = index; first > 0; --first) {
            if (!_movable(first - 1, false, avoidSegment))
                return std::nullopt;
            if (_spansJump(first - 1, index))
                return first - 1;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<Placement> _relocate(const std::size_t index, const std::size_t first, const std::size_t last, const bool allowInPlace = false) const {
        if (!_spansJump(first, last) || _enteredWithin(first, last))
            return std::nullopt;
        StubBodyBuilder body;
        Placement placement;
        try {
            for (auto k = first; k <= last; ++k) {
                if (_pending.contains(k)) {
                    _matcher.EmitOutOfLine(body, _bytes(k), allowInPlace);
                    if (k != index)
                        placement.Consumed.push_back(k);
                } else {
                    body.MoveControlFlow(_bytes(k), _info(k));
                }
                placement.Claimed.push_back(k);
            }
        } catch (const CodegenException&) {
            return std::nullopt;
        }
        placement.Sites.push_back(_site(_address(first), static_cast<std::size_t>(_end(last) - _address(first)), body.Finish()));
        placement.ReplacementLength = placement.Sites.back().Body.size();
        return placement;
    }

    [[nodiscard]] std::optional<Placement> _islandAt(const std::size_t index, const std::size_t start) {
        using Amd64OnlySubstitutionTable::kJmpRel32;
        std::size_t head = 0;
        for (auto last = start; last < _matches.size(); ++last) {
            if (!_movable(last, true) || _enteredWithin(start, last))
                return std::nullopt;
            if (head == 0 && _end(last) - _address(start) >= kJmpRel32.Size)
                head = static_cast<std::size_t>(_end(last) - _address(start));
            const auto island = _address(start) + head;
            const auto reach = _distance(island, _address(index) + kShortJumpSize);
            if (head != 0 && (reach < std::numeric_limits<std::int8_t>::min() || reach > std::numeric_limits<std::int8_t>::max()))
                return std::nullopt;
            if (head != 0 && _end(last) >= island + kJmpRel32.Size) {
                try {
                    return _buildIsland(index, start, last, head);
                } catch (const CodegenException&) {
                    return std::nullopt;
                }
            }
            if (_blocksFollowing(last))
                return std::nullopt;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<Placement> _returnPaddingAt(const std::size_t index, const std::size_t start) {
        using Amd64OnlySubstitutionTable::kJmpRel32;
        if (start == 0 || start + kJmpRel32.Size >= _matches.size() ||
            _info(start - 1).FlowKind != ControlFlowKind::Return || !_int3(start) ||
            _end(start - 1) != _address(start))
            return std::nullopt;

        const auto first = start + 1;
        const auto island = _address(first);
        const auto reach = _distance(island, _address(index) + kShortJumpSize);
        if (reach < std::numeric_limits<std::int8_t>::min() || reach > std::numeric_limits<std::int8_t>::max())
            return std::nullopt;

        const auto target = _branchTargets.lower_bound(island);
        if (target != _branchTargets.end() && *target < island + kJmpRel32.Size)
            return std::nullopt;

        Placement placement;
        for (std::size_t byte = 0; byte < kJmpRel32.Size; ++byte) {
            const auto padding = first + byte;
            if (!_int3(padding) || !_movable(padding, true) || _address(padding) != island + byte)
                return std::nullopt;
            placement.Claimed.push_back(padding);
        }
        try {
            _appendIsland(placement, index, island);
        } catch (const CodegenException&) {
            return std::nullopt;
        }
        return placement;
    }

    [[nodiscard]] Placement _buildIsland(const std::size_t index, const std::size_t start, const std::size_t last, const std::size_t head) {
        using Amd64OnlySubstitutionTable::kJmpRel32;
        const auto windowStart = _address(start);
        const auto windowEnd = _end(last);
        const auto island = windowStart + head;
        Placement placement;

        StubBodyBuilder moved;
        for (auto k = start; k <= last; ++k) {
            moved.MoveControlFlow(_bytes(k), _info(k));
            placement.Claimed.push_back(k);
        }
        if (!_blocksFollowing(last))
            moved.JumpTo(static_cast<std::int64_t>(windowEnd - windowStart));
        placement.Sites.push_back(_site(windowStart, head, moved.Finish()));
        _appendIsland(placement, index, island);
        return placement;
    }

    void _appendIsland(Placement& placement, const std::size_t index, const std::uint64_t island) {
        using Amd64OnlySubstitutionTable::kJmpRel32;
        const auto store = _address(index);
        StubBodyBuilder lowered;
        lowered.Seek(_distance(store, island));
        _matcher.EmitOutOfLine(lowered, _bytes(index));
        lowered.JumpTo(_distance(_end(index), island));
        placement.Sites.push_back(_site(island, kJmpRel32.Size, lowered.Finish()));
        placement.ReplacementLength = placement.Sites.back().Body.size();
        placement.Claimed.push_back(index);

        const auto offset = _matches[index].Offset;
        std::fill_n(_seg.begin() + static_cast<std::ptrdiff_t>(offset), _matches[index].Length, Amd64OnlySubstitutionTable::kTrapFill);
        _seg[offset] = X64OpcodeConstants::OneByteJmpRel8;
        _seg[offset + 1] = static_cast<std::uint8_t>(static_cast<std::int8_t>(_distance(island, store + kShortJumpSize)));
    }
};

class Amd64OnlyConverter : public IAmd64OnlyConverter {
public:
    Amd64OnlyConverter(const Amd64OnlyTarget target, std::function<void(std::uint64_t, std::uint64_t)> progress, const bool keepSegmentAccesses, const bool reportRosettaHostFeatures) : _matcher(MakeAmd64OnlyInstructionMatcher(target, reportRosettaHostFeatures)), progress(std::move(progress)), _keepSegmentAccesses(keepSegmentAccesses), _flushOnly(target == Amd64OnlyTarget::FlushOnly) {}

    [[nodiscard]] ConvertResult Convert(
        std::vector<std::uint8_t> fileBytes,
        const std::vector<Domain::ProgramHeader>& segments,
        const std::vector<Domain::CodeRange>& dataRanges,
        const std::vector<Domain::CodeRange>& unwindRanges
    ) const override;

private:
    struct Pending {
        std::size_t Index;
        InstructionMatch Instruction;
        Amd64OnlyMatch Substitution;
    };

    std::unique_ptr<IAmd64OnlyInstructionMatcher> _matcher;
    std::function<void(std::uint64_t, std::uint64_t)> progress;
    bool _keepSegmentAccesses = false;
    bool _flushOnly = false;

    void _convertSegment(
        std::vector<std::uint8_t>& fileBytes,
        const Domain::ProgramHeader& ph,
        const std::vector<Domain::ProgramHeader>& segments,
        const std::vector<Domain::CodeRange>& dataRanges,
        const std::vector<Domain::CodeRange>& unwindRanges,
        ConvertResult& result,
        std::uint64_t completed,
        std::uint64_t total
    ) const;

    [[nodiscard]] static std::set<std::uint64_t> _collectBranchTargets(
        const std::vector<std::uint8_t>& seg,
        const std::vector<InstructionMatch>& matches,
        const Domain::ProgramHeader& ph,
        const std::vector<std::uint8_t>& fileBytes,
        const std::vector<Domain::ProgramHeader>& segments
    );
};

std::set<std::uint64_t> Amd64OnlyConverter::_collectBranchTargets(
    const std::vector<std::uint8_t>& seg,
    const std::vector<InstructionMatch>& matches,
    const Domain::ProgramHeader& ph,
    const std::vector<std::uint8_t>& fileBytes,
    const std::vector<Domain::ProgramHeader>& segments
) {
    const auto startsInstruction = [&](const std::uint64_t address) {
        const auto offset = address - ph.MappedAddress;
        const auto match = std::lower_bound(matches.begin(), matches.end(), offset, [](const InstructionMatch& item, const std::uint64_t value) { return item.Offset < value; });
        return match != matches.end() && match->Offset == offset;
    };
    const auto pastPrefixes = [&](const std::uint64_t address) {
        const auto offset = address - ph.MappedAddress;
        const auto after = std::upper_bound(matches.begin(), matches.end(), offset, [](const std::uint64_t value, const InstructionMatch& item) { return value < item.Offset; });
        if (after == matches.begin())
            return false;
        const auto& match = *std::prev(after);
        const auto inside = offset - match.Offset;
        return inside != 0 && inside < match.Length && inside > DecodedInstruction{seg.data() + match.Offset, match.Length}.OpcodeOffset();
    };
    const X64InstructionDecoder decoder;
    std::set<std::uint64_t> targets;
    for (const auto& match : matches) {
        const auto info = decoder.DecodeInstruction(seg.data() + match.Offset, match.Length);
        const auto next = ph.MappedAddress + match.Offset + info.Length;
        if (info.HasBranchTarget && !info.HasRipRelativeDisp) {
            const auto displacement = static_cast<std::uint64_t>(info.BranchDisp);
            const auto target = next + displacement;
            const auto wrapped = info.BranchDisp < 0 ? target > next : target < next;
            if (!wrapped && !pastPrefixes(target))
                targets.insert(target);
        } else if (info.HasRipRelativeDisp && info.Opcode == kLea) {
            std::int32_t displacement;
            std::memcpy(&displacement, seg.data() + match.Offset + info.RipRelativeDispOffset, sizeof(displacement));
            const auto prefixes = std::span(seg).subspan(match.Offset, info.OpcodeOffset);
            const bool tableAddress32 = info.AddressSize32 || ((info.RexPrefix & X64OpcodeConstants::RexWBit) == 0 &&
                std::find(prefixes.begin(), prefixes.end(), X64OpcodeConstants::PrefixOperandSize) == prefixes.end());
            if (!tableAddress32) {
                if (displacement < 0 && next < static_cast<std::uint64_t>(-static_cast<std::int64_t>(displacement)))
                    continue;
                if (displacement > 0 && std::numeric_limits<std::uint64_t>::max() - next < static_cast<std::uint64_t>(displacement))
                    continue;
            }
            auto table = next + static_cast<std::uint64_t>(static_cast<std::int64_t>(displacement));
            if (tableAddress32) table = static_cast<std::uint32_t>(table);
            for (const auto& data : segments) {
                if (data.Type != kLoadSegment || table < data.MappedAddress || table - data.MappedAddress >= data.FileSize)
                    continue;
                if (data.Offset > fileBytes.size() || data.FileSize > fileBytes.size() - data.Offset)
                    throw CodegenException("Segment exceeds the file", data.Offset);
                for (auto entry = table; entry - data.MappedAddress + sizeof(std::int32_t) <= data.FileSize; entry += sizeof(std::int32_t)) {
                    std::int32_t relative;
                    std::memcpy(&relative, fileBytes.data() + data.Offset + (entry - data.MappedAddress), sizeof(relative));
                    if (!info.AddressSize32) {
                        if (relative < 0 && table < static_cast<std::uint64_t>(-static_cast<std::int64_t>(relative)))
                            break;
                        if (relative > 0 && std::numeric_limits<std::uint64_t>::max() - table < static_cast<std::uint64_t>(relative))
                            break;
                    }
                    const auto target = info.AddressSize32
                        ? static_cast<std::uint64_t>(static_cast<std::uint32_t>(table + static_cast<std::uint64_t>(static_cast<std::int64_t>(relative))))
                        : table + static_cast<std::uint64_t>(static_cast<std::int64_t>(relative));
                    if (!startsInstruction(target))
                        break;
                    targets.insert(target);
                }
            }
        }
    }
    return targets;
}

void Amd64OnlyConverter::_convertSegment(
    std::vector<std::uint8_t>& fileBytes,
    const Domain::ProgramHeader& ph,
    const std::vector<Domain::ProgramHeader>& segments,
    const std::vector<Domain::CodeRange>& dataRanges,
    const std::vector<Domain::CodeRange>& unwindRanges,
    ConvertResult& result,
    std::uint64_t completed,
    std::uint64_t total
) const {
    if (ph.Offset > fileBytes.size() || ph.FileSize > fileBytes.size() - ph.Offset)
        throw CodegenException("Code segment exceeds the file", ph.Offset);
    const auto segOffset = static_cast<std::size_t>(ph.Offset);
    const auto segSize = static_cast<std::size_t>(ph.FileSize);

    std::vector<std::uint8_t> seg(
        fileBytes.begin() + static_cast<std::ptrdiff_t>(segOffset),
        fileBytes.begin() + static_cast<std::ptrdiff_t>(segOffset + segSize)
    );

    std::vector<Domain::CodeRange> data;
    for (const auto& range : dataRanges)
        if (range.End > ph.MappedAddress && range.Begin < ph.MappedAddress + segSize)
            data.push_back({range.Begin > ph.MappedAddress ? range.Begin - ph.MappedAddress : 0, std::min<std::uint64_t>(range.End - ph.MappedAddress, segSize)});
    data = MergeCodeRanges(std::move(data));
    std::vector<Domain::CodeRange> unwind;
    for (const auto& range : unwindRanges)
        if (range.End > range.Begin && range.End > ph.MappedAddress && range.Begin < ph.MappedAddress + segSize)
            unwind.push_back({range.Begin > ph.MappedAddress ? range.Begin - ph.MappedAddress : 0, std::min<std::uint64_t>(range.End - ph.MappedAddress, segSize)});
    const auto scanner = MakeInstructionScanner([&](auto offset, auto) { if (progress) progress(completed + offset, total); }, std::move(unwind), _flushOnly);
    const auto overlapsData = [&](const InstructionMatch& match) {
        const auto range = std::upper_bound(data.begin(), data.end(), match.Offset, [](const std::uint64_t offset, const Domain::CodeRange& item) { return offset < item.End; });
        return range != data.end() && range->Begin < match.Offset + match.Length;
    };
    for (const auto& range : data)
        std::fill(seg.begin() + static_cast<std::ptrdiff_t>(range.Begin), seg.begin() + static_cast<std::ptrdiff_t>(range.End), std::uint8_t{0x90});
    if (_flushOnly) {
        _atFileOffset(ph.Offset, [&] {
            scanner->VisitCodeSection(seg, 0, seg.size(), [&](const InstructionMatch& match) {
                if (overlapsData(match)) return;
                const auto offset = static_cast<std::size_t>(match.Offset);
                const auto substitution = _matcher->Match(seg.data() + offset, match.Length);
                if (!substitution) return;
                const auto& bytes = substitution->ReplacementBytes;
                if (substitution->Lowering != Amd64OnlyLowering::InPlace || bytes.size() != match.Length)
                    throw CodegenException("Invalid cache flush replacement", match.Offset);
                const auto fileOffset = segOffset + offset;
                std::copy(bytes.begin(), bytes.end(), fileBytes.data() + fileOffset);
                result.Reports.push_back({substitution->InstructionName, fileOffset, match.Length, bytes.size(), substitution->Lowering});
                ++result.ReplacedCount;
            });
        });
        if (progress) progress(completed + std::uint64_t{3} * segSize, total);
        return;
    }
    auto matches = _atFileOffset(ph.Offset, [&] { return scanner->ScanCodeSection(seg, 0, seg.size()); });
    for (const auto& range : data)
        std::copy_n(fileBytes.data() + segOffset + range.Begin, range.End - range.Begin, seg.data() + range.Begin);
    std::erase_if(matches, overlapsData);

    if (progress) progress(completed + segSize, total);
    std::vector<Pending> pending;
    for (std::size_t index = 0; index < matches.size(); ++index) {
        if (progress && index != 0 && index % 4096 == 0) progress(completed + segSize + matches[index].Offset, total);
        const auto& match = matches[index];
        const auto next = match.Offset + match.Length;
        const std::span<const std::uint8_t> following(seg.data() + next, next < seg.size() ? std::min<std::size_t>(seg.size() - next, kFlagScanBytes) : 0);
        auto substitution = _atFileOffset(ph.Offset + match.Offset, [&] { return _matcher->Match(seg.data() + match.Offset, match.Length, {}, following); });
        if (substitution.has_value())
            pending.push_back({index, match, std::move(*substitution)});
    }
    if (progress) progress(completed + std::uint64_t{2} * segSize, total);
    if (pending.empty()) {
        if (progress) progress(completed + std::uint64_t{3} * segSize, total);
        return;
    }

    const bool needsBranchTargets = std::any_of(pending.begin(), pending.end(), [](const Pending& item) {
        return item.Substitution.Lowering == Amd64OnlyLowering::Trampoline;
    });
    auto branchTargets = needsBranchTargets ? _collectBranchTargets(seg, matches, ph, fileBytes, segments) : std::set<std::uint64_t>{};
    for (const auto& range : data) branchTargets.insert(ph.MappedAddress + range.Begin);

    const auto writeInPlace = [&](const Pending& item) {
        const auto& match = item.Instruction;
        const auto& bytes = item.Substitution.ReplacementBytes;
        if (bytes.size() != match.Length)
            throw CodegenException("Intel substitution changes the instruction length", ph.Offset + match.Offset);
        std::copy(bytes.begin(), bytes.end(), seg.begin() + static_cast<std::ptrdiff_t>(match.Offset));
    };
    std::set<std::size_t> pendingIndices;
    std::set<std::size_t> movableNops;
    for (const auto& item : pending) {
        if (item.Substitution.MovableNop) {
            writeInPlace(item);
            movableNops.insert(item.Index);
        } else {
            pendingIndices.insert(item.Index);
        }
    }
    std::set<std::size_t> claimed;
    std::set<std::size_t> consumed;

    std::size_t processed = 0;
    for (const auto& item : pending) {
        if (progress && processed != 0 && processed % 256 == 0) progress(completed + std::uint64_t{2} * segSize + item.Instruction.Offset, total);
        ++processed;
        if (consumed.contains(item.Index))
            continue;
        const auto& match = item.Instruction;
        const auto& substitution = item.Substitution;
        const auto fileOffset = static_cast<Domain::FileByteOffset>(ph.Offset + match.Offset);
        const auto address = static_cast<Domain::VirtualAddress>(ph.MappedAddress + match.Offset);
        std::size_t replacementLength = 0;

        switch (substitution.Lowering) {
        case Amd64OnlyLowering::InPlace: {
            if (!substitution.MovableNop)
                writeInPlace(item);
            replacementLength = substitution.ReplacementBytes.size();
            ++result.ReplacedCount;
            break;
        }
        case Amd64OnlyLowering::Trampoline: {
            if (substitution.RelocatableWindow && match.Length < Amd64OnlySubstitutionTable::kJmpRel32.Size) {
                WindowPlacer placer(seg, matches, ph, branchTargets, pendingIndices, movableNops, claimed, *_matcher, _keepSegmentAccesses);
                auto placement = placer.Window(item.Index);
                if (!placement)
                    placement = placer.Island(item.Index);
                if (!placement)
                    throw CodegenException("No room for a jump to the stub of " + substitution.InstructionName + " within its neighbours or a nearby island", fileOffset);
                for (auto& site : placement->Sites)
                    result.Trampolines.push_back(std::move(site));
                claimed.insert(placement->Claimed.begin(), placement->Claimed.end());
                consumed.insert(placement->Consumed.begin(), placement->Consumed.end());
                replacementLength = placement->ReplacementLength;
                break;
            }
            std::vector<std::size_t> taken;
            try {
                std::size_t siteLength = match.Length;
                auto stub = substitution;
                if (siteLength < Amd64OnlySubstitutionTable::kJmpRel32.Size) {
                    const X64InstructionDecoder decoder;
                    std::vector<std::span<const std::uint8_t>> sequence{std::span<const std::uint8_t>(seg.data() + match.Offset, match.Length)};
                    std::size_t trailingBytes = 0;
                    for (auto next = item.Index + 1; siteLength < Amd64OnlySubstitutionTable::kJmpRel32.Size; ++next) {
                        if (next >= matches.size() || matches[next].Offset != match.Offset + siteLength)
                            throw CodegenException("AMD-only instruction too short for a jump and not followed by an instruction", fileOffset);
                        if (claimed.contains(next))
                            throw CodegenException("AMD-only instruction too short for a jump is followed by an instruction another stub already moved", ph.Offset + matches[next].Offset);
                        const auto& following = matches[next];
                        const std::span<const std::uint8_t> bytes(seg.data() + following.Offset, following.Length);
                        const auto info = decoder.DecodeInstruction(bytes.data(), bytes.size());
                        const bool amdOnly = _matcher->Match(bytes.data(), bytes.size()).has_value();
                        const bool keepSegment = _keepSegmentAccesses && info.SegmentPrefix != 0;
                        if (amdOnly && trailingBytes == 0 && !keepSegment) {
                            sequence.push_back(bytes);
                            taken.push_back(next);
                        } else if (amdOnly || info.FlowKind != ControlFlowKind::Sequential || info.HasBranchTarget || keepSegment) {
                            throw CodegenException("AMD-only instruction too short for a jump is followed by an instruction that cannot move", ph.Offset + following.Offset);
                        } else {
                            trailingBytes += following.Length;
                        }
                        siteLength += following.Length;
                    }
                    const std::span<const std::uint8_t> trailing(seg.data() + match.Offset + siteLength - trailingBytes, trailingBytes);
                    auto relocated = _atFileOffset(fileOffset, [&] { return _matcher->MatchSequence(sequence, trailing); });
                    if (!relocated.has_value() || relocated->Lowering != Amd64OnlyLowering::Trampoline)
                        throw CodegenException("AMD-only instruction sequence has no out-of-line lowering", fileOffset);
                    stub = std::move(*relocated);
                }
                const auto hit = branchTargets.upper_bound(address);
                if (hit != branchTargets.end() && *hit < address + siteLength)
                    throw CodegenException("Branch enters an AMD-only instruction", ph.Offset + (*hit - ph.MappedAddress));
                const auto begin = seg.begin() + static_cast<std::ptrdiff_t>(match.Offset);
                result.Trampolines.push_back({
                    fileOffset,
                    address,
                    siteLength,
                    std::vector<std::uint8_t>(begin, begin + static_cast<std::ptrdiff_t>(siteLength)),
                    stub.StubBody,
                    stub.ReturnBranchOffset,
                    stub.Relocations
                });
                replacementLength = stub.StubBody.size();
                consumed.insert(taken.begin(), taken.end());
                for (auto k = item.Index; k < matches.size() && matches[k].Offset < match.Offset + siteLength; ++k)
                    claimed.insert(k);
            } catch (const CodegenException&) {
                if (!substitution.Optional)
                    throw;
                ++result.KeptCount;
                result.Reports.push_back({substitution.InstructionName, fileOffset, match.Length, 0, Amd64OnlyLowering::Kept});
                continue;
            }
            break;
        }
        case Amd64OnlyLowering::Kept:
        case Amd64OnlyLowering::Unsupported:
            throw CodegenException("AMD-only instruction without Intel lowering: " + substitution.InstructionName, fileOffset);
        }

        result.Reports.push_back({substitution.InstructionName, fileOffset, match.Length, replacementLength, substitution.Lowering});
    }

    if (seg.size() != segSize)
        throw CodegenException("Code segment size changed during Intel conversion", ph.Offset);
    std::copy(seg.begin(), seg.end(), fileBytes.begin() + static_cast<std::ptrdiff_t>(segOffset));
    if (progress) progress(completed + std::uint64_t{3} * segSize, total);
}

ConvertResult Amd64OnlyConverter::Convert(
    std::vector<std::uint8_t> fileBytes,
    const std::vector<Domain::ProgramHeader>& segments,
    const std::vector<Domain::CodeRange>& dataRanges,
    const std::vector<Domain::CodeRange>& unwindRanges
) const {
    ConvertResult result{};
    std::uint64_t total = 0;
    for (const auto& ph : segments) {
        if (ph.Type != kLoadSegment || (ph.Flags & kExecutableSegment) == 0) continue;
        if (ph.FileSize > (std::numeric_limits<std::uint64_t>::max() - total) / 3) throw CodegenException("Instruction conversion progress size overflow");
        total += 3 * ph.FileSize;
    }
    if (progress) progress(0, total);
    std::uint64_t completed = 0;
    for (const auto& ph : segments) {
        if (ph.Type != kLoadSegment || (ph.Flags & kExecutableSegment) == 0) continue;
        _convertSegment(fileBytes, ph, segments, dataRanges, unwindRanges, result, completed, total);
        completed += 3 * ph.FileSize;
    }
    if (progress) progress(total, total);
    result.Bytes = std::move(fileBytes);
    return result;
}

}

std::unique_ptr<IAmd64OnlyConverter> MakeAmd64OnlyConverter(const Amd64OnlyTarget target, std::function<void(std::uint64_t, std::uint64_t)> progress, const bool keepSegmentAccesses, const bool reportRosettaHostFeatures) {
    return std::make_unique<Amd64OnlyConverter>(target, std::move(progress), keepSegmentAccesses, reportRosettaHostFeatures);
}

}
