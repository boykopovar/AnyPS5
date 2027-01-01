#include <codegen/x86/UnlistedFunctions.hpp>
#include <codegen/x86/X64InstructionDecoder.hpp>
#include <codegen/CodegenException.hpp>
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <iterator>
#include <optional>

namespace Codegen {

namespace {

constexpr std::uint8_t kPadding = 0xcc;
constexpr std::uint64_t kFunctionAlignment = 16;
constexpr std::uint8_t kFramePrologue[] = {0x55, 0x48, 0x89, 0xe5};
constexpr std::uint8_t kFaultingOpcodes[] = {
    0x06, 0x07, 0x0e, 0x16, 0x17, 0x1e, 0x1f, 0x27, 0x2f, 0x37, 0x3f, 0x60, 0x61, 0x6c, 0x6d, 0x6e, 0x6f, 0x82, 0x9a, 0xce, 0xd4, 0xd5, 0xd6,
    0xe4, 0xe5, 0xe6, 0xe7, 0xea, 0xec, 0xed, 0xee, 0xef, 0xf4, 0xfa, 0xfb,
};

struct Step {
    std::size_t Begin;
    std::size_t End;
    ControlFlowKind Flow;
    std::optional<std::int64_t> Target;
    std::optional<std::int64_t> Loaded;
    bool Nop;
};

class SegmentWalker {
public:
    SegmentWalker(const std::uint8_t* code, const std::size_t size, const std::uint64_t address) : code(code), size(size), address(address), callTargets(size), pointerTargets(size) {}

    void NotePointer(const std::uint64_t value) {
        if (value >= address && value - address < size) pointerTargets[static_cast<std::size_t>(value - address)] = true;
    }

    void CollectEntries(const std::size_t begin, const std::size_t end) {
        for (auto at = begin; at < end;) {
            const auto step = decode(at, end);
            if (!step) { ++at; continue; }
            if (step->Flow == ControlFlowKind::Call && step->Target && *step->Target >= 0 && static_cast<std::size_t>(*step->Target) < size) callTargets[static_cast<std::size_t>(*step->Target)] = true;
            if (step->Loaded) NotePointer(address + static_cast<std::uint64_t>(*step->Loaded));
            at = step->End;
        }
    }

    void FindFunctions(const std::size_t begin, const std::size_t end, std::vector<RedZoneFunction>& found) const {
        std::vector<Step> region;
        for (auto at = begin; at < end;) {
            if (code[at] == kPadding) {
                split(region, begin, found);
                region.clear();
                ++at;
                continue;
            }
            const auto step = decode(at, end);
            if (!step) {
                region.clear();
                while (at < end && code[at] != kPadding) ++at;
                continue;
            }
            region.push_back(*step);
            at = step->End;
        }
        split(region, begin, found);
    }

private:
    std::optional<Step> decode(const std::size_t at, const std::size_t end) const {
        try {
            const auto info = decoder.DecodeInstruction(code + at, end - at);
            if (info.Length == 0 || info.Length > end - at) return std::nullopt;
            if (!info.IsTwoByteOpcode && code[at + info.OpcodeOffset] == info.Opcode && std::find(std::begin(kFaultingOpcodes), std::end(kFaultingOpcodes), info.Opcode) != std::end(kFaultingOpcodes)) return std::nullopt;
            Step step{at, at + info.Length, info.FlowKind, std::nullopt, std::nullopt, false};
            if (info.HasBranchTarget && !info.HasRipRelativeDisp) step.Target = static_cast<std::int64_t>(step.End) + info.BranchDisp;
            if (info.HasRipRelativeDisp && !info.IsTwoByteOpcode && info.Opcode == 0x8d && info.RipRelativeDispOffset + 4 <= info.Length) {
                std::int32_t displacement = 0;
                std::memcpy(&displacement, code + at + info.RipRelativeDispOffset, sizeof(displacement));
                step.Loaded = static_cast<std::int64_t>(step.End) + displacement;
            }
            step.Nop = info.IsTwoByteOpcode ? info.Opcode == 0x1f : info.Opcode == 0x90 && (info.RexPrefix & 1) == 0 && code[at + info.OpcodeOffset] == 0x90;
            return step;
        } catch (const CodegenException&) {
            return std::nullopt;
        }
    }

    static bool leaves(const ControlFlowKind flow) {
        return flow == ControlFlowKind::Return || flow == ControlFlowKind::UnconditionalJump || flow == ControlFlowKind::IndirectJump || flow == ControlFlowKind::Trap;
    }

    bool setsFrame(const std::size_t at) const {
        return size - at >= sizeof(kFramePrologue) && std::equal(std::begin(kFramePrologue), std::end(kFramePrologue), code + at);
    }

    void split(const std::vector<Step>& region, const std::size_t gap, std::vector<RedZoneFunction>& found) const {
        std::vector<std::int64_t> branches;
        bool dispatches = false;
        for (const auto& step : region) {
            if (step.Target && step.Flow != ControlFlowKind::Call) branches.push_back(*step.Target);
            dispatches = dispatches || step.Flow == ControlFlowKind::IndirectJump;
        }
        std::sort(branches.begin(), branches.end());
        std::optional<std::size_t> start;
        auto last = region.empty() ? std::size_t{0} : region.front().Begin;
        bool exited = true;
        const auto close = [&] {
            if (start && exited) found.push_back({address + *start, address + last});
            start.reset();
        };
        for (const auto& step : region) {
            if (step.Nop) continue;
            const bool aligned = (address + step.Begin) % kFunctionAlignment == 0 || step.Begin == gap;
            const auto branch = std::lower_bound(branches.begin(), branches.end(), static_cast<std::int64_t>(last));
            const bool first = last == region.front().Begin;
            const bool separate = exited && (first || branch == branches.end() || *branch > static_cast<std::int64_t>(step.Begin));
            const bool entered = callTargets[step.Begin] || (exited && (pointerTargets[step.Begin] || setsFrame(step.Begin)));
            const bool follows = separate && aligned && (!dispatches || first);
            if (entered || follows || (separate && !dispatches)) close();
            if (entered || follows) start = step.Begin;
            last = step.End;
            exited = leaves(step.Flow);
        }
        close();
    }

    const std::uint8_t* code;
    std::size_t size;
    std::uint64_t address;
    std::vector<bool> callTargets;
    std::vector<bool> pointerTargets;
    X64InstructionDecoder decoder;
};

}

std::vector<RedZoneFunction> FindUnlistedFunctions(
    const std::vector<std::uint8_t>& fileBytes,
    const std::vector<Domain::ProgramHeader>& codeSegments,
    const std::vector<RedZoneFunction>& listed,
    const std::vector<Domain::CodeRange>& data
) {
    std::vector<RedZoneFunction> found;
    for (const auto& segment : codeSegments) {
        if (segment.Offset > fileBytes.size() || segment.FileSize > fileBytes.size() - segment.Offset) continue;
        const auto size = static_cast<std::size_t>(segment.FileSize);
        const auto merged = [&](const auto& ranges) {
            std::vector<Domain::CodeRange> inside;
            for (const auto& range : ranges)
                if (range.End > range.Begin && range.End > segment.MappedAddress && range.Begin < segment.MappedAddress + size)
                    inside.push_back({std::max(range.Begin, segment.MappedAddress) - segment.MappedAddress, std::min<std::uint64_t>(range.End - segment.MappedAddress, size)});
            return inside;
        };
        const auto between = [&](std::vector<Domain::CodeRange> ranges, const auto& visit) {
            std::sort(ranges.begin(), ranges.end(), [](const auto& left, const auto& right) { return left.Begin < right.Begin; });
            std::size_t cursor = 0;
            for (const auto& range : ranges) {
                if (range.Begin > cursor) visit(cursor, static_cast<std::size_t>(range.Begin));
                cursor = std::max(cursor, static_cast<std::size_t>(range.End));
            }
            if (cursor < size) visit(cursor, size);
        };
        auto known = merged(data);
        SegmentWalker walker(fileBytes.data() + segment.Offset, size, segment.MappedAddress);
        for (std::size_t at = 0; at + sizeof(std::uint64_t) <= fileBytes.size(); at += sizeof(std::uint64_t)) {
            const auto holder = std::find_if(codeSegments.begin(), codeSegments.end(), [&](const Domain::ProgramHeader& code) { return at >= code.Offset && at - code.Offset < code.FileSize; });
            if (holder != codeSegments.end()) {
                at = static_cast<std::size_t>((holder->Offset + holder->FileSize - 1) / sizeof(std::uint64_t) * sizeof(std::uint64_t));
                continue;
            }
            std::uint64_t value = 0;
            std::memcpy(&value, fileBytes.data() + at, sizeof(value));
            walker.NotePointer(value);
        }
        between(known, [&](const std::size_t begin, const std::size_t end) { walker.CollectEntries(begin, end); });
        const auto functions = merged(listed);
        known.insert(known.end(), functions.begin(), functions.end());
        between(known, [&](const std::size_t begin, const std::size_t end) { walker.FindFunctions(begin, end, found); });
    }
    return found;
}

}
