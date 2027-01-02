#include <relinker/analysis/CodeInstructionCollector.hpp>
#include <relinker/analysis/UnusedNidFilter/IControlFlowGraph.hpp>
#include <relinker/analysis/UnusedNidFilter/EhFrameReader.hpp>
#include <relinker/analysis/SceCodeExtent.hpp>
#include <relinker/analysis/RelativeJumpTables.hpp>
#include <relinker/parsing/ElfReader.hpp>
#include <relinker/parsing/RelrRelocations.hpp>
#include <codegen/IInstructionScanner.hpp>
#include <codegen/x86/X64InstructionDecoder.hpp>
#include <codegen/CodegenException.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <io/BufferUtils.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <iterator>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_set>
#include <utility>
#include <vector>

namespace Relinker {

namespace {

class CodePointers : public UnusedNidFilter::IRelativeRelocationIndex {
public:
    std::map<Domain::VirtualAddress, Domain::VirtualAddress> Values;
    std::optional<Domain::VirtualAddress> TargetOfSlot(Domain::VirtualAddress address) const override {
        const auto found = Values.find(address);
        if (found == Values.end()) return std::nullopt;
        return found->second;
    }
    std::vector<Domain::VirtualAddress> Targets() const override {
        std::vector<Domain::VirtualAddress> result;
        for (const auto& [slot, target] : Values) result.push_back(target);
        return result;
    }
    std::map<Domain::VirtualAddress, Domain::VirtualAddress> SlotTargets() const override {
        return Values;
    }
};

constexpr std::uint16_t RegisterBit(const unsigned index) { return static_cast<std::uint16_t>(1u << index); }

constexpr std::size_t MaxZeroPaddingAfterTransfer = 64;

bool UsedAsCodeAddress(const std::uint8_t* code, const std::size_t available, const std::size_t begin, const unsigned computed) {
    constexpr std::uint16_t arguments = RegisterBit(7) | RegisterBit(6) | RegisterBit(2) | RegisterBit(1) | RegisterBit(8) | RegisterBit(9);
    constexpr std::uint16_t preserved = RegisterBit(3) | RegisterBit(5) | RegisterBit(12) | RegisterBit(13) | RegisterBit(14) | RegisterBit(15);
    constexpr std::array<std::uint8_t, 17> groups{0x80, 0x81, 0x82, 0x83, 0x8f, 0xc0, 0xc1, 0xc6, 0xc7, 0xd0, 0xd1, 0xd2, 0xd3, 0xf6, 0xf7, 0xfe, 0xff};
    const Codegen::X64InstructionDecoder decoder;
    std::vector<std::tuple<std::size_t, std::uint16_t, int>> pending{{begin, RegisterBit(computed), 0}};
    std::vector<std::tuple<std::size_t, std::uint16_t, int>> deferred;
    std::set<std::pair<std::size_t, std::uint16_t>> visited;
    const auto follow = [&](std::size_t position, std::uint16_t tracked, int count) {
        for (; count < 64 && position < available; ++count) {
            if (!visited.emplace(position, tracked).second || visited.size() > 256) return false;
            Codegen::DecodedInstructionInfo info;
            try {
                info = decoder.DecodeInstruction(code + position, available - position);
            } catch (const Codegen::CodegenException&) {
                return false;
            }
            const auto* bytes = code + position;
            position += info.Length;
            const auto start = info.OpcodeOffset;
            if (start >= info.Length) return false;
            if (bytes[start] == 0xc4 || bytes[start] == 0xc5 || bytes[start] == 0x62 || (bytes[start] == 0x8f && start + 1 < info.Length && (bytes[start + 1] & 0x38) != 0)) return false;
            const auto op = info.Opcode;
            const bool twoByte = info.IsTwoByteOpcode;
            const auto rex = info.RexPrefix;
            using enum Codegen::ControlFlowKind;
            if (!info.HasModRm) {
                const auto low = static_cast<unsigned>((op & 7) | ((rex & 1) << 3));
                if (!twoByte && op >= 0x50 && op <= 0x57) {
                    if (tracked & RegisterBit(low)) return true;
                    continue;
                }
                if (!twoByte && ((op >= 0x58 && op <= 0x5f) || (op >= 0xb8 && op <= 0xbf))) {
                    tracked &= static_cast<std::uint16_t>(~RegisterBit(low));
                    if (tracked == 0) return false;
                    continue;
                }
                if (!twoByte && op == 0x90 && low == 0) {
                    if ((tracked & RegisterBit(0)) == 0) continue;
                    deferred.emplace_back(position, tracked, count + 1);
                    return false;
                }
                if ((!twoByte && ((op >= 0x90 && op <= 0x97) || (op >= 0xb0 && op <= 0xb7))) || (twoByte && op >= 0xc8 && op <= 0xcf))
                    if (tracked & (RegisterBit(low) | RegisterBit(0))) return false;
                if (info.FlowKind == UnconditionalJump && info.HasBranchTarget) {
                    const auto target = static_cast<std::int64_t>(position) + info.BranchDisp;
                    if (target < 0) return false;
                    position = static_cast<std::size_t>(target);
                    continue;
                }
                if (info.FlowKind == ConditionalBranch) {
                    const auto target = static_cast<std::int64_t>(position) + info.BranchDisp;
                    if (info.HasBranchTarget && target >= 0) pending.emplace_back(static_cast<std::size_t>(target), tracked, count + 1);
                    continue;
                }
                if (info.FlowKind == Call && (tracked & arguments) == 0) {
                    tracked &= preserved;
                    if (tracked == 0) return false;
                    continue;
                }
                if (info.FlowKind == Call || info.FlowKind == UnconditionalJump) return (tracked & arguments) != 0;
                if (info.FlowKind == Return) return (tracked & RegisterBit(0)) != 0;
                if (info.FlowKind != Sequential) return false;
                continue;
            }
            const auto modrm = info.ModRmByte;
            const auto mod = modrm >> 6;
            const auto reg = static_cast<unsigned>(((modrm >> 3) & 7) | ((rex & 4) << 1));
            const auto rm = static_cast<unsigned>((modrm & 7) | ((rex & 1) << 3));
            std::uint16_t memory = 0;
            if (mod != 3) {
                const auto modrmPosition = start + (twoByte ? (op == 0x38 || op == 0x3a ? 3 : 2) : 1);
                if ((modrm & 7) == 4 && modrmPosition + 1 < info.Length) {
                    const auto sib = bytes[modrmPosition + 1];
                    const auto index = static_cast<unsigned>(((sib >> 3) & 7) | ((rex & 2) << 2));
                    if (index != 4) memory |= RegisterBit(index);
                    if ((sib & 7) != 5 || mod != 0) memory |= RegisterBit((sib & 7) | ((rex & 1) << 3));
                } else if ((modrm & 7) != 5 || mod != 0) {
                    memory |= RegisterBit(rm);
                }
            }
            if (memory & tracked) {
                if (twoByte && op == 0x1f) deferred.emplace_back(position, tracked, count + 1);
                return false;
            }
            if (!twoByte && op == 0xff && (info.ModRmRegField == 2 || info.ModRmRegField == 4)) {
                if ((mod == 3 && (tracked & RegisterBit(rm))) || (tracked & arguments)) return true;
                if (info.ModRmRegField == 4) return false;
                tracked &= preserved;
                if (tracked == 0) return false;
                continue;
            }
            if (twoByte && op >= 0x40 && op <= 0x4f && mod == 3 && (tracked & RegisterBit(rm))) deferred.emplace_back(position, static_cast<std::uint16_t>(tracked | RegisterBit(reg)), count + 1);
            if (twoByte || (op >= 0xd8 && op <= 0xdf)) continue;
            const bool group = std::find(groups.begin(), groups.end(), op) != groups.end();
            const bool reads = op == 0x84 || op == 0x85 || (op >= 0x38 && op <= 0x3b) || ((op == 0x80 || op == 0x81 || op == 0x83) && info.ModRmRegField == 7) || ((op == 0xf6 || op == 0xf7) && info.ModRmRegField < 2);
            if (op == 0x89 && (tracked & RegisterBit(reg))) {
                if (mod != 3) return true;
                tracked |= RegisterBit(rm);
                continue;
            }
            if (op == 0x89 && mod == 3) {
                tracked &= static_cast<std::uint16_t>(~RegisterBit(rm));
                if (tracked == 0) return false;
                continue;
            }
            if ((op == 0x8b || op == 0x8d) && !(mod == 3 && (tracked & RegisterBit(rm)))) {
                tracked &= static_cast<std::uint16_t>(~RegisterBit(reg));
                if (tracked == 0) return false;
                continue;
            }
            if (op == 0x8b) {
                tracked |= RegisterBit(reg);
                continue;
            }
            if (!reads && ((mod == 3 && (tracked & RegisterBit(rm))) || (!group && (tracked & RegisterBit(reg))))) return false;
            if (info.FlowKind != Sequential && info.FlowKind != ConditionalBranch) return false;
        }
        return false;
    };
    while (!pending.empty() || !deferred.empty()) {
        auto& next = pending.empty() ? deferred : pending;
        const auto [position, tracked, count] = next.back();
        next.pop_back();
        if (follow(position, tracked, count)) return true;
    }
    return false;
}

class CodeAddresses {
public:
    explicit CodeAddresses(const std::vector<Domain::ProgramHeader>& headers) {
        for (const auto& header : headers)
            if (header.Type == 1 && (header.Flags & 1) != 0 && header.FileSize != 0)
                segments.push_back({header.MappedAddress, header.FileSize, {}});
    }

    bool Insert(const std::uint64_t address) {
        for (auto& segment : segments) {
            if (address < segment.Begin || address - segment.Begin >= segment.Size) continue;
            if (segment.Bits.empty()) {
                const auto words = segment.Size / 64 + (segment.Size % 64 != 0 ? 1 : 0);
                if (words > std::numeric_limits<std::size_t>::max())
                    throw Domain::RelinkerException("Code analysis: executable segment bitmap size overflows", address);
                segment.Bits.resize(static_cast<std::size_t>(words));
            }
            const auto offset = address - segment.Begin;
            auto& word = segment.Bits[static_cast<std::size_t>(offset / 64)];
            const auto bit = std::uint64_t{1} << (offset % 64);
            if ((word & bit) != 0) return false;
            word |= bit;
            ++count;
            return true;
        }
        throw Domain::RelinkerException("Code analysis: instruction outside the executable segments", address);
    }

    bool Contains(const std::uint64_t address) const {
        for (const auto& segment : segments) {
            if (address < segment.Begin || address - segment.Begin >= segment.Size) continue;
            const auto offset = address - segment.Begin;
            return !segment.Bits.empty() && ((segment.Bits[static_cast<std::size_t>(offset / 64)] >> (offset % 64)) & 1) != 0;
        }
        return false;
    }

    void Erase(const std::uint64_t address) {
        for (auto& segment : segments) {
            if (address < segment.Begin || address - segment.Begin >= segment.Size) continue;
            if (segment.Bits.empty()) return;
            const auto offset = address - segment.Begin;
            auto& word = segment.Bits[static_cast<std::size_t>(offset / 64)];
            const auto bit = std::uint64_t{1} << (offset % 64);
            if ((word & bit) != 0) {
                word &= ~bit;
                --count;
            }
            return;
        }
    }

    std::size_t Count() const { return count; }

    std::vector<std::uint64_t> Sorted() const {
        std::vector<const Segment*> order;
        for (const auto& segment : segments) order.push_back(&segment);
        std::stable_sort(order.begin(), order.end(), [](const Segment* left, const Segment* right) { return left->Begin < right->Begin; });
        std::vector<std::uint64_t> result;
        result.reserve(count);
        for (const auto* segment : order)
            for (std::size_t index = 0; index < segment->Bits.size(); ++index)
                for (auto word = segment->Bits[index]; word != 0; word &= word - 1)
                    result.push_back(segment->Begin + index * 64 + static_cast<std::uint64_t>(std::countr_zero(word)));
        if (!std::is_sorted(result.begin(), result.end())) std::sort(result.begin(), result.end());
        return result;
    }

private:
    struct Segment {
        std::uint64_t Begin;
        std::uint64_t Size;
        std::vector<std::uint64_t> Bits;
    };
    std::vector<Segment> segments;
    std::size_t count = 0;
};

}

std::vector<Domain::VirtualAddress> CodeInstructionCollector::Collect(const std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const std::function<void(std::uint64_t, std::uint64_t)>& progress, std::vector<Domain::VirtualAddress>* entryRoots, const std::function<void(std::string_view)>& message, const bool functionSymbolRoots, const std::optional<std::vector<Domain::VirtualAddress>>& tailEntries, std::vector<Domain::CodeRange>* tailRanges) const {
    std::uint64_t lastProgress = 0;
    const auto report = [&](std::uint64_t completed) {
        if (completed <= lastProgress) return;
        lastProgress = completed;
        if (progress) progress(completed, 10000);
    };
    const auto range = [&](std::uint64_t offset, std::uint64_t size) {
        if (offset > bytes.size() || size > bytes.size() - offset) throw Domain::RelinkerException("Code analysis: file range exceeds image", offset);
    };
    const auto fileOffset = [&](std::uint64_t address, std::uint64_t size) {
        for (const auto& header : headers) {
            if (header.Type != 1 || address < header.MappedAddress || address - header.MappedAddress > header.FileSize || size > header.FileSize - (address - header.MappedAddress)) continue;
            const auto relative = address - header.MappedAddress;
            if (relative > std::numeric_limits<std::uint64_t>::max() - header.Offset)
                throw Domain::RelinkerException("Code analysis: file range exceeds image", header.Offset);
            const auto offset = header.Offset + relative;
            range(offset, size);
            return offset;
        }
        throw Domain::RelinkerException("Code analysis: unmapped address", address);
    };
    auto codeHeaders = headers;
    const auto isCode = [&](std::uint64_t address) {
        for (const auto& header : codeHeaders) if (header.Type == 1 && (header.Flags & 1) != 0 && address >= header.MappedAddress && address - header.MappedAddress < header.FileSize) return true;
        return false;
    };
    std::map<std::uint64_t, std::uint64_t> tags;
    const Domain::ProgramHeader* sceSegment = nullptr;
    bool hasDynamic = false;
    for (const auto& header : headers) {
        if (header.Type == 0x61000000) {
            if (sceSegment != nullptr) throw Domain::RelinkerException("Code analysis: multiple PT_SCE_DYNLIBDATA segments", header.Offset);
            range(header.Offset, header.FileSize);
            sceSegment = &header;
        }
        if (header.Type != 2) continue;
        if (hasDynamic) throw Domain::RelinkerException("Code analysis: invalid dynamic segment");
        hasDynamic = true;
        range(header.Offset, header.FileSize);
        bool terminated = false;
        for (std::uint64_t offset = header.Offset; header.Offset + header.FileSize - offset >= 16; offset += 16) {
            const auto tag = Io::ReadU64(bytes, offset);
            if (tag == 0) { terminated = true; break; }
            const auto value = Io::ReadU64(bytes, offset + 8);
            if (tag == 1 || (tag >= 0x61000000 && tag != 0x6ffffef5 && tag != 0x6100003f && (tag < 0x61000027 || tag > 0x6100003b))) continue;
            const auto [position, inserted] = tags.emplace(tag, value);
            if (!inserted && position->second != value) throw Domain::RelinkerException("Code analysis: conflicting duplicate dynamic tag", offset);
        }
        if (!terminated) throw Domain::RelinkerException("Code analysis: unterminated dynamic segment");
    }
    const auto value = [&](std::uint64_t standard, std::uint64_t sce) -> std::optional<std::uint64_t> {
        if (tags.contains(standard) && tags.contains(sce)) throw Domain::RelinkerException("Code analysis: ambiguous dynamic tag");
        if (tags.contains(standard)) return tags.at(standard);
        if (tags.contains(sce)) return tags.at(sce);
        return std::nullopt;
    };
    const auto table = [&](std::uint64_t standard, std::uint64_t sce, std::uint64_t size) {
        const auto address = value(standard, sce);
        if (!address) throw Domain::RelinkerException("Code analysis: missing table");
        if (tags.contains(standard)) return fileOffset(*address, size);
        if (sceSegment == nullptr) throw Domain::RelinkerException("Code analysis: invalid SCE table", *address);
        if (*address > sceSegment->FileSize || size > sceSegment->FileSize - *address)
            throw Domain::RelinkerException("Code analysis: SCE table exceeds PT_SCE_DYNLIBDATA", *address);
        const auto offset = sceSegment->Offset + *address;
        range(offset, size);
        return offset;
    };
    std::vector<Domain::CodeRange> sceFunctions;
    std::vector<Domain::ProgramHeader> tailHeaders;
    const auto trimToCode = [&](Domain::ProgramHeader& header, std::uint64_t end, bool interpreterAnywhere) {
        const std::span<const std::uint8_t> segment(bytes.data() + header.Offset, header.FileSize);
        auto begin = header.MappedAddress;
        for (const auto& interpreter : headers)
            if (interpreter.Type == 3 && interpreter.MappedAddress < end &&
                (interpreterAnywhere ? interpreter.MappedAddress >= begin : interpreter.MappedAddress == begin))
                begin = interpreter.MappedAddress + std::min(interpreter.FileSize, end - interpreter.MappedAddress);
        const std::string_view loaderPath("/libexec/ld-elf.so.1", 21);
        if (begin == header.MappedAddress && end - begin > loaderPath.size() && std::equal(loaderPath.begin(), loaderPath.end(), segment.begin())) begin += loaderPath.size();
        header.Offset += begin - header.MappedAddress;
        header.MappedAddress = begin;
        header.FileSize = end - begin;
    };
    if (sceSegment != nullptr) {
        const auto unwindFunctions = UnusedNidFilter::ReadExceptionFunctions(bytes, headers, {}, {});
        for (const auto& function : unwindFunctions) sceFunctions.push_back({function.Begin, function.End});
        sceFunctions = Codegen::MergeCodeRanges(std::move(sceFunctions));
        for (auto& header : codeHeaders) {
            if (header.Type != 1 || (header.Flags & 1) == 0) continue;
            range(header.Offset, header.FileSize);
            const std::span<const std::uint8_t> segment(bytes.data() + header.Offset, header.FileSize);
            const auto end = FindSceCodeEnd(segment, header.MappedAddress, unwindFunctions, value(3, 0x61000027).value_or(0), value(2, 0x6100002d).value_or(0)).value_or(header.MappedAddress + header.FileSize);
            if (tailEntries && end - header.MappedAddress < header.FileSize) {
                auto tail = header;
                tail.Offset += end - header.MappedAddress;
                tail.FileSize -= end - header.MappedAddress;
                tail.MappedAddress = end;
                tailHeaders.push_back(tail);
            }
            trimToCode(header, end, true);
        }
    } else {
        for (auto& header : codeHeaders) {
            if (header.Type != 1 || (header.Flags & 1) == 0) continue;
            range(header.Offset, header.FileSize);
            trimToCode(header, header.MappedAddress + header.FileSize, false);
        }
    }
    const auto inTail = [&](std::uint64_t address) {
        return std::any_of(tailHeaders.begin(), tailHeaders.end(), [&](const auto& header) { return address >= header.MappedAddress && address - header.MappedAddress < header.FileSize; });
    };
    std::set<std::uint64_t> tailRoots;
    std::set<std::uint64_t> tailReferences;
    std::set<std::uint64_t> tailAnchors;
    const auto addTailRoot = [&](std::uint64_t address) { if (inTail(address)) tailRoots.insert(address); };
    if (tailEntries)
        for (const auto entry : *tailEntries) addTailRoot(entry);
    CodeAddresses roots(codeHeaders);
    CodeAddresses rangeOnlyRoots(codeHeaders);
    std::vector<std::uint64_t> rootOrder;
    std::set<std::uint64_t> functionEntries;
    std::map<std::uint64_t, std::uint64_t> functions;
    std::map<std::uint64_t, std::uint64_t> unwindRanges;
    std::set<std::uint64_t> unwindBegins;
    std::map<std::uint64_t, std::uint64_t> tables;
    const auto inTable = [&](std::uint64_t address) { const auto after = tables.upper_bound(address); return after != tables.begin() && address < std::prev(after)->second; };
    const auto addRoot = [&](std::uint64_t address) {
        if (!isCode(address) || inTable(address)) return;
        if (roots.Insert(address)) rootOrder.push_back(address);
        else rangeOnlyRoots.Erase(address);
    };
    const auto sceFunctionAfter = [&](std::uint64_t address) {
        return std::upper_bound(sceFunctions.begin(), sceFunctions.end(), address, [](std::uint64_t value, const Domain::CodeRange& function) { return value < function.Begin; });
    };
    const auto insideSceFunction = [&](std::uint64_t address) {
        const auto after = sceFunctionAfter(address);
        return after != sceFunctions.begin() && address < std::prev(after)->End;
    };
    const auto nearSceFunctionEnd = [&](std::uint64_t address) {
        const auto after = sceFunctionAfter(address);
        if (after == sceFunctions.begin()) return false;
        const auto end = std::prev(after)->End;
        return address >= end && address - end < 256;
    };
    const auto codeAt = [&](std::uint64_t address) {
        for (const auto& header : codeHeaders)
            if (header.Type == 1 && (header.Flags & 1) != 0 && address >= header.MappedAddress && address - header.MappedAddress < header.FileSize)
                return std::span<const std::uint8_t>(bytes.data() + header.Offset + (address - header.MappedAddress), header.FileSize - (address - header.MappedAddress));
        return std::span<const std::uint8_t>();
    };
    const auto absoluteFsAccess = [](const std::uint8_t* code, const Codegen::DecodedInstructionInfo& info) {
        return info.SegmentPrefix == 0x64 && info.OpcodeOffset + 2 < info.Length && (code[info.OpcodeOffset + 1] & 0xc7) == 0x04 && code[info.OpcodeOffset + 2] == 0x25;
    };
    struct GapRun {
        bool Transfer = false;
        bool AbsoluteFsAccess = false;
    };
    const auto decodeGapRun = [&](std::uint64_t address) {
        const auto after = sceFunctionAfter(address);
        const auto limit = after == sceFunctions.end() ? std::numeric_limits<std::uint64_t>::max() : after->Begin;
        const Codegen::X64InstructionDecoder probe;
        GapRun run;
        for (std::size_t count = 0; count < 256 && address < limit; ++count) {
            const auto code = codeAt(address);
            if (code.empty()) return run;
            const auto available = std::min<std::uint64_t>(code.size(), limit - address);
            Codegen::DecodedInstructionInfo info;
            try {
                info = probe.DecodeInstruction(code.data(), available);
            } catch (const Codegen::CodegenException&) {
                return run;
            }
            if (info.Length == 0 || info.Length > available) return run;
            if (absoluteFsAccess(code.data(), info)) run.AbsoluteFsAccess = true;
            switch (info.FlowKind) {
                case Codegen::ControlFlowKind::UnconditionalJump:
                case Codegen::ControlFlowKind::Return:
                case Codegen::ControlFlowKind::IndirectJump:
                case Codegen::ControlFlowKind::Trap:
                    run.Transfer = true;
                    return run;
                default:
                    break;
            }
            address += info.Length;
        }
        return run;
    };
    std::set<std::uint64_t> dataTargets;
    const auto addPointerRoot = [&](std::uint64_t address) {
        if (inTail(address)) tailReferences.insert(address);
        if (sceFunctions.empty() || !isCode(address) || insideSceFunction(address)) {
            addRoot(address);
            return;
        }
        const auto run = decodeGapRun(address);
        if (run.AbsoluteFsAccess || (address % 16 == 0 && nearSceFunctionEnd(address) && run.Transfer)) addRoot(address);
        else dataTargets.insert(address);
    };
    const auto inFunction = [&](std::uint64_t address) { const auto after = functions.upper_bound(address); return after != functions.begin() && address < std::prev(after)->second; };
    const auto reachesPortIo = [&](std::uint64_t address) {
        const Codegen::X64InstructionDecoder probe;
        const auto code = codeAt(address);
        std::size_t offset = 0;
        for (std::size_t count = 0; count < 256 && offset < code.size(); ++count) {
            const auto available = code.size() - offset;
            Codegen::DecodedInstructionInfo info;
            try {
                info = probe.DecodeInstruction(code.data() + offset, available);
            } catch (const Codegen::CodegenException&) {
                return false;
            }
            if (info.Length == 0 || info.Length > available || info.OpcodeOffset >= info.Length) return false;
            const auto opcode = code[offset + info.OpcodeOffset];
            if ((opcode >= 0x6c && opcode <= 0x6f) || (opcode >= 0xe4 && opcode <= 0xe7) || (opcode >= 0xec && opcode <= 0xef)) return true;
            if (info.FlowKind != Codegen::ControlFlowKind::Sequential && info.FlowKind != Codegen::ControlFlowKind::ConditionalBranch) return false;
            offset += info.Length;
        }
        return false;
    };
    const auto addAddressTakenRoot = [&](std::uint64_t address, const std::uint8_t* code, const Codegen::DecodedInstructionInfo& info) {
        if (!info.HasRipRelativeDisp || code[info.OpcodeOffset] != 0x8d) return;
        if (!(info.RexPrefix & 8)) {
            if (tailHeaders.empty()) return;
            const auto full = address + info.Length + static_cast<std::uint64_t>(static_cast<std::int64_t>(std::bit_cast<std::int32_t>(Io::ReadU32(bytes, fileOffset(address, info.Length) + info.RipRelativeDispOffset))));
            const bool operandSize16 = std::find(code, code + info.OpcodeOffset, std::uint8_t{0x66}) != code + info.OpcodeOffset;
            const auto computed = operandSize16 ? static_cast<std::uint16_t>(full) : static_cast<std::uint32_t>(full);
            for (const auto target : {full, static_cast<std::uint64_t>(computed)})
                if (inTail(target)) tailReferences.insert(target);
            return;
        }
        const auto displacement = std::bit_cast<std::int32_t>(Io::ReadU32(bytes, fileOffset(address, info.Length) + info.RipRelativeDispOffset));
        auto target = address + info.Length + static_cast<std::int64_t>(displacement);
        if (info.AddressSize32) target = static_cast<std::uint32_t>(target);
        if (!sceFunctions.empty() || functions.empty() || !isCode(target) || inTable(target) || inFunction(target)) {
            addPointerRoot(target);
            return;
        }
        const auto following = codeAt(address);
        const auto computed = static_cast<unsigned>(((info.ModRmByte >> 3) & 7) | ((info.RexPrefix & 4) << 1));
        if (UsedAsCodeAddress(following.data(), following.size(), info.Length, computed) && !reachesPortIo(target)) addRoot(target);
        else dataTargets.insert(target);
    };
    const auto addFunction = [&](std::uint64_t begin, std::uint64_t size, bool symbolAlias) {
        if (size == 0) return;
        if (!isCode(begin) || size > std::numeric_limits<std::uint64_t>::max() - begin)
            throw Domain::RelinkerException("Code analysis: invalid function range", begin);
        bool mapped = false;
        for (const auto& header : headers) {
            if (header.Type != 1 || (header.Flags & 1) == 0 || begin < header.MappedAddress || begin - header.MappedAddress >= header.FileSize) continue;
            if (size > header.FileSize - (begin - header.MappedAddress))
                throw Domain::RelinkerException("Code analysis: function exceeds executable segment", begin);
            range(header.Offset + begin - header.MappedAddress, size);
            mapped = true;
            break;
        }
        if (!mapped) throw Domain::RelinkerException("Code analysis: function is not file-backed", begin);
        const auto [position, inserted] = functions.emplace(begin, begin + size);
        if (!inserted && !symbolAlias && position->second != begin + size) {
            if (position->second < begin + size || unwindBegins.contains(begin))
                throw Domain::RelinkerException("Code analysis: conflicting function ranges", begin);
            position->second = begin + size;
        }
        if (!symbolAlias) unwindBegins.insert(begin);
        position->second = std::max(position->second, begin + size);
        if (roots.Insert(begin)) rangeOnlyRoots.Insert(begin);
    };
    range(0, 64);
    const auto addEntry = [&](std::uint64_t address) {
        addRoot(address);
        addTailRoot(address);
    };
    if (const auto entry = Io::ReadU64(bytes, 24); entry != 0) addEntry(entry);
    if (const auto init = value(12, 0x6000000c)) addEntry(*init);
    if (const auto fini = value(13, 0x6000000d)) addEntry(*fini);
    const auto symbolBytes = value(0x6100003f, 0xffffffffffffffffull);
    std::uint64_t symbolCount = 0;
    if (symbolBytes) {
        if (*symbolBytes % 24 != 0) throw Domain::RelinkerException("Code analysis: invalid symbol table size");
        symbolCount = *symbolBytes / 24;
    } else if (tags.contains(4)) {
        const auto address = tags.at(4);
        const auto header = fileOffset(address, 8);
        const auto nbucket = Io::ReadU32(bytes, header);
        const auto nchain = Io::ReadU32(bytes, header + 4);
        if (nbucket == 0 || nchain == 0)
            throw Domain::RelinkerException("Code analysis: invalid SysV hash header", address);
        if (static_cast<std::uint64_t>(nbucket) > (std::numeric_limits<std::uint32_t>::max() - 8) / 4 ||
            static_cast<std::uint64_t>(nchain) > (std::numeric_limits<std::uint32_t>::max() - 8 - static_cast<std::uint64_t>(nbucket) * 4) / 4)
            throw Domain::RelinkerException("Code analysis: invalid SysV hash geometry", address);
        const std::uint64_t hashSize = 8 + static_cast<std::uint64_t>(nbucket) * 4 + static_cast<std::uint64_t>(nchain) * 4;
        const auto start = fileOffset(address, hashSize);
        for (std::uint64_t index = 0; index < nbucket; ++index) {
            const auto bucket = Io::ReadU32(bytes, start + 8 + index * 4);
            if (bucket >= nchain)
                throw Domain::RelinkerException("Code analysis: invalid SysV hash bucket index", address);
        }
        for (std::uint64_t index = 0; index < nchain; ++index) {
            const auto chain = Io::ReadU32(bytes, start + 8 + static_cast<std::uint64_t>(nbucket) * 4 + index * 4);
            if (chain >= nchain)
                throw Domain::RelinkerException("Code analysis: invalid SysV hash chain index", address);
        }
        symbolCount = nchain;
    } else if (tags.contains(0x6ffffef5)) {
        const auto address = tags.at(0x6ffffef5);
        const auto header = fileOffset(address, 16);
        const auto bucketCount = Io::ReadU32(bytes, header);
        const auto firstSymbol = Io::ReadU32(bytes, header + 4);
        const auto bloomCount = Io::ReadU32(bytes, header + 8);
        if (bucketCount == 0 || bloomCount == 0 || firstSymbol == 0)
            throw Domain::RelinkerException("Code analysis: invalid GNU hash header", address);
        const std::uint64_t bucketOffset = 16 + static_cast<std::uint64_t>(bloomCount) * 8;
        const auto chainOffset = bucketOffset + static_cast<std::uint64_t>(bucketCount) * 4;
        if (chainOffset > std::numeric_limits<std::uint64_t>::max() - address)
            throw Domain::RelinkerException("Code analysis: invalid GNU hash header", address);
        const auto start = fileOffset(address, chainOffset);
        std::uint64_t lastBucket = 0;
        for (std::uint64_t index = 0; index < bucketCount; ++index) {
            const auto bucket = Io::ReadU32(bytes, start + bucketOffset + index * 4);
            if (bucket != 0 && bucket < firstSymbol)
                throw Domain::RelinkerException("Code analysis: invalid GNU hash bucket", address);
            lastBucket = std::max(lastBucket, static_cast<std::uint64_t>(bucket));
        }
        symbolCount = firstSymbol;
        if (lastBucket != 0) {
            symbolCount = lastBucket;
            for (;;) {
                if (symbolCount - firstSymbol > (std::numeric_limits<std::uint64_t>::max() - chainOffset) / 4)
                    throw Domain::RelinkerException("Code analysis: invalid GNU hash chain", address);
                const auto offset = chainOffset + (symbolCount - firstSymbol) * 4;
                if (offset > std::numeric_limits<std::uint64_t>::max() - address)
                    throw Domain::RelinkerException("Code analysis: invalid GNU hash chain", address);
                const auto chain = Io::ReadU32(bytes, fileOffset(address + offset, 4));
                ++symbolCount;
                if (symbolCount > std::numeric_limits<std::uint32_t>::max() || symbolCount > bytes.size() / 24)
                    throw Domain::RelinkerException("Code analysis: invalid GNU hash chain", address);
                if (chain & 1) break;
            }
        } else {
            const auto symbolOffset = table(6, 0x61000039, symbolCount * 24);
            symbolCount = ElfReader(bytes).ReadDynamicSymbolCount(symbolOffset, firstSymbol);
        }
    }
    std::uint64_t symbols = 0;
    if (symbolCount != 0) {
        if (value(11, 0x6100003b) != 24) throw Domain::RelinkerException("Code analysis: invalid symbol entry size");
        symbols = table(6, 0x61000039, symbolCount * 24);
        for (std::uint64_t index = 0; index < symbolCount; ++index) {
            const auto offset = symbols + index * 24;
            const auto section = Io::ReadU16(bytes, offset + 6);
            if (tailRanges && section != 0 && section < Elfpatcher::SHN_LORESERVE && (bytes[offset + 4] & 15) != Elfpatcher::STT_TLS && inTail(Io::ReadU64(bytes, offset + 8)))
                tailAnchors.insert(Io::ReadU64(bytes, offset + 8));
            if ((bytes[offset + 4] & 15) == 2 && section != 0 && section != Elfpatcher::SHN_ABS) {
                const auto address = Io::ReadU64(bytes, offset + 8);
                if (inTail(address)) {
                    tailRoots.insert(address);
                    continue;
                }
                if (functionSymbolRoots && !isCode(address))
                    throw Domain::RelinkerException("Code analysis: function entry is not executable and file-backed", address);
                if (functionSymbolRoots) functionEntries.insert(address);
                addRoot(address);
                if (!functionSymbolRoots) addFunction(address, Io::ReadU64(bytes, offset + 16), true);
            }
        }
    } else if (sceSegment != nullptr && tags.contains(0x61000039)) {
        (void)table(6, 0x61000039, 0);
    }
    CodePointers pointers;
    std::set<std::uint64_t> importSlots;
    std::set<std::uint64_t> relativeSlots;
    const auto relocationRange = [&](std::uint64_t addressTag, std::uint64_t sceAddressTag, std::uint64_t sizeTag, std::uint64_t sceSizeTag) -> std::pair<std::uint64_t, std::uint64_t> {
        const auto size = value(sizeTag, sceSizeTag);
        if (!size) {
            if (sceSegment != nullptr && tags.contains(sceAddressTag)) (void)table(addressTag, sceAddressTag, 0);
            return {0, 0};
        }
        if (*size % 24 != 0) throw Domain::RelinkerException("Code analysis: invalid relocation table size");
        if (*size == 0) {
            if (sceSegment != nullptr && tags.contains(sceAddressTag)) (void)table(addressTag, sceAddressTag, 0);
            return {0, 0};
        }
        return {table(addressTag, sceAddressTag, *size), *size};
    };
    const auto [relaOffset, relaSize] = relocationRange(7, 0x6100002f, 8, 0x61000031);
    const auto [pltOffset, pltSize] = relocationRange(23, 0x61000029, 2, 0x6100002d);
    if (relaSize != 0 && pltSize != 0 && relaOffset < pltOffset + pltSize && pltOffset < relaOffset + relaSize
        && relaOffset % 24 != pltOffset % 24)
        throw Domain::RelinkerException("Code analysis: unaligned overlapping relocation tables", pltOffset);
    const auto readRelocations = [&](std::uint64_t start, std::uint64_t size, bool plt) {
        for (std::uint64_t offset = start; offset < start + size; offset += 24) {
            if (!plt && offset >= pltOffset && offset - pltOffset < pltSize) continue;
            const auto slot = Io::ReadU64(bytes, offset);
            const auto info = Io::ReadU64(bytes, offset + 8);
            const auto type = static_cast<std::uint32_t>(info);
            const auto index = info >> 32;
            const auto addend = Io::ReadU64(bytes, offset + 16);
            if (type == 8) {
                const auto hasSymbol = index != 0 && index < symbolCount;
                const auto symbol = hasSymbol ? symbols + index * 24 : 0;
                const auto zeroSectionSymbol = hasSymbol && (bytes[symbol + 4] & 15) == 3 && Io::ReadU64(bytes, symbol + 8) == 0;
                const auto matchingDefinedSymbol = hasSymbol && Io::ReadU16(bytes, symbol + 6) != 0
                    && addend <= static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())
                    && Io::ReadU64(bytes, symbol + 8) == addend;
                const auto [recorded, inserted] = pointers.Values.emplace(slot, addend);
                const auto replaces = !plt && index == 0 && !inserted && relativeSlots.contains(slot);
                if ((index != 0 && !zeroSectionSymbol && !matchingDefinedSymbol) || (!inserted && recorded->second != addend && !replaces)) throw Domain::RelinkerException("Code analysis: invalid relative relocation", slot);
                if (replaces) recorded->second = addend;
                if (!plt && index == 0) relativeSlots.insert(slot);
                addPointerRoot(addend);
            } else if (type == 1 || type == 6 || type == 7) {
                if (index != 0 && index >= symbolCount) throw Domain::RelinkerException("Code analysis: invalid relocation symbol", slot);
                const auto symbol = symbols + index * 24;
                if (type == 1 && inTail(addend) && (index == 0 || std::all_of(bytes.begin() + static_cast<std::ptrdiff_t>(symbol), bytes.begin() + static_cast<std::ptrdiff_t>(symbol + 24), [](std::uint8_t byte) { return byte == 0; }))) {
                    pointers.Values.emplace(slot, addend);
                    tailReferences.insert(addend);
                }
                if (index == 0 || Io::ReadU16(bytes, symbol + 6) == 0) importSlots.insert(slot);
                else {
                    const auto target = Io::ReadU64(bytes, symbol + 8) + addend;
                    const auto [recorded, inserted] = pointers.Values.emplace(slot, target);
                    if (!inserted && recorded->second != target) throw Domain::RelinkerException("Code analysis: duplicate pointer relocation", slot);
                    addPointerRoot(target);
                }
            }
        }
    };
    std::vector<Domain::DynamicTag> relrTags;
    for (const auto tag : {35, 36, 37})
        if (tags.contains(tag)) relrTags.push_back({tag, tags.at(tag)});
    for (const auto& [slot, target] : ReadRelrRelocations(bytes, headers, relrTags)) {
        pointers.Values.emplace(slot, target);
        addPointerRoot(target);
    }
    readRelocations(relaOffset, relaSize, false);
    readRelocations(pltOffset, pltSize, true);
    for (const auto& [addressTag, sizeTag] : {std::pair{25u, 27u}, std::pair{26u, 28u}, std::pair{32u, 33u}}) {
        const auto address = value(addressTag, 0x60000000 + addressTag);
        const auto size = value(sizeTag, 0x60000000 + sizeTag);
        if (size && !address) throw Domain::RelinkerException("Code analysis: incomplete initializer array");
        if (!size || *size == 0) continue;
        if (*size % 8 != 0) throw Domain::RelinkerException("Code analysis: invalid initializer array size");
        const auto offset = fileOffset(*address, *size);
        for (std::uint64_t index = 0; index < *size; index += 8) {
            const auto relocated = pointers.TargetOfSlot(*address + index);
            const auto target = relocated ? *relocated : Io::ReadU64(bytes, offset + index);
            if (target == 0 || target == std::numeric_limits<std::uint64_t>::max()) continue;
            if (inTail(target)) {
                tailRoots.insert(target);
                continue;
            }
            if (!isCode(target)) throw Domain::RelinkerException("Code analysis: initializer lies outside code", target);
            roots.Insert(target);
        }
    }
    for (const auto& function : UnusedNidFilter::ReadExceptionFunctions(bytes, headers, pointers.Values, importSlots)) {
        if (function.End <= function.Begin) throw Domain::RelinkerException("Code analysis: invalid unwind function range", function.Begin);
        unwindRanges.emplace(function.Begin, function.End);
        addFunction(function.Begin, function.End - function.Begin, false);
        for (const auto target : function.ExtraTargets) addEntry(target);
    }
    if (sceSegment != nullptr || !functions.empty()) {
        const std::vector<std::pair<std::uint64_t, std::uint64_t>> ranges(functions.begin(), functions.end());
        for (const auto& header : codeHeaders) {
            if (header.Type != 1 || (header.Flags & 1) == 0) continue;
            const std::span<const std::uint8_t> segment(bytes.data() + header.Offset, header.FileSize);
            for (const auto& table : FindRelativeJumpTables(segment, header.MappedAddress, ranges)) {
                tables.emplace(table.Begin, table.End);
                auto& end = functions.at(table.Function);
                end = std::min(end, table.Begin);
            }
        }
        for (const auto address : functionEntries)
            if (inTable(address)) throw Domain::RelinkerException("Code analysis: function entry lies in a jump table", address);
        for (const auto address : roots.Sorted())
            if (inTable(address)) roots.Erase(address);
    }
    if (roots.Count() == 0 && tailRoots.empty()) throw Domain::RelinkerException("Code analysis: no code entry points");
    for (const auto& header : headers)
        if (header.Type == 1 && (header.Flags & 1) != 0 && header.FileSize != 0) range(header.Offset, header.FileSize);
    CodeAddresses instructionStarts(headers);
    const Codegen::X64InstructionDecoder decoder;
    const auto pointerTransfer = [&](std::uint64_t address, const Codegen::DecodedInstructionInfo& info) -> std::optional<std::uint64_t> {
        if (!info.HasRipRelativeDisp || info.SegmentPrefix != 0 || (info.FlowKind != Codegen::ControlFlowKind::Call && info.FlowKind != Codegen::ControlFlowKind::UnconditionalJump)) return std::nullopt;
        const auto displacement = std::bit_cast<std::int32_t>(Io::ReadU32(bytes, fileOffset(address, info.Length) + info.RipRelativeDispOffset));
        auto slot = address + info.Length + static_cast<std::uint64_t>(static_cast<std::int64_t>(displacement));
        if (info.AddressSize32) slot = static_cast<std::uint32_t>(slot);
        return pointers.TargetOfSlot(slot);
    };
    const auto addTailTransfers = [&](std::uint64_t address, const Codegen::DecodedInstructionInfo& info) {
        if (tailHeaders.empty()) return;
        const auto next = address + info.Length;
        if (info.HasBranchTarget && !info.HasRipRelativeDisp) addTailRoot(next + static_cast<std::uint64_t>(info.BranchDisp));
        else if (const auto target = pointerTransfer(address, info)) addTailRoot(*target);
        if (info.FlowKind == Codegen::ControlFlowKind::Sequential || info.FlowKind == Codegen::ControlFlowKind::ConditionalBranch) addTailRoot(next);
    };
    std::vector<std::pair<std::uint64_t, std::uint64_t>> skipped;
    std::vector<std::uint64_t> staticTargets;
    std::uint64_t functionBytes = 0;
    for (const auto& [begin, end] : functions) functionBytes += end - begin;
    std::uint64_t decodedBytes = 0;
    report(1000);
    const auto executableSpan = [&](std::uint64_t address) -> std::optional<std::pair<std::uint64_t, std::uint64_t>> {
        for (const auto& header : headers) {
            if (header.Type != 1 || (header.Flags & 1) == 0) continue;
            if (address < header.MappedAddress || address - header.MappedAddress >= header.FileSize) continue;
            range(header.Offset, header.FileSize);
            const auto relative = address - header.MappedAddress;
            if (relative > std::numeric_limits<std::uint64_t>::max() - header.Offset)
                throw Domain::RelinkerException("Code analysis: file range exceeds image", header.Offset);
            return std::pair{header.Offset + relative, header.MappedAddress + header.FileSize};
        }
        return std::nullopt;
    };
    std::set<std::uint64_t> discardedFunctions;
    const auto insideEnclosingInstruction = [&](std::uint64_t begin, std::uint64_t end) {
        for (auto outer = functions.lower_bound(begin); outer != functions.begin();) {
            --outer;
            const auto [outerBegin, outerEnd] = *outer;
            if (outerEnd <= begin || end > outerEnd || discardedFunctions.contains(outerBegin)) continue;
            const auto offset = fileOffset(outerBegin, outerEnd - outerBegin);
            for (auto address = outerBegin; address < begin;) {
                try {
                    const auto length = decoder.DecodeInstruction(bytes.data() + offset + address - outerBegin, outerEnd - address).Length;
                    if (length == 0 || length > outerEnd - address) break;
                    address += length;
                } catch (const Codegen::CodegenException&) {
                    break;
                }
                if (address > begin) return true;
            }
        }
        return false;
    };
    std::uint64_t decodedEnd = 0;
    for (const auto& [begin, end] : functions) {
        if (begin < decodedEnd && rangeOnlyRoots.Contains(begin) && insideEnclosingInstruction(begin, end)) {
            discardedFunctions.insert(begin);
            roots.Erase(begin);
            continue;
        }
        decodedEnd = std::max(decodedEnd, end);
        const auto nextUnwind = unwindRanges.upper_bound(begin);
        for (auto address = begin; address < end;) {
            const auto span = executableSpan(address);
            if (!span)
                throw Domain::RelinkerException("Code analysis: function is not file-backed", address);
            const auto [offset, availableEnd] = *span;
            Codegen::DecodedInstructionInfo info;
            bool crossing = false;
            try {
                info = decoder.DecodeInstruction(bytes.data() + offset, availableEnd - address);
            } catch (const Codegen::CodegenException& error) {
                const auto tailBytes = end - address;
                bool tailHasFsPrefix = false;
                for (auto probe = address; probe < std::min(end, availableEnd); ++probe) {
                    const auto b = bytes[offset + probe - address];
                    if (b == 0x64) {
                        tailHasFsPrefix = true;
                        break;
                    }
                    if (b != 0x66 && b != 0x67 && b != 0xf0 && b != 0xf2 && b != 0xf3 &&
                        b != 0x2e && b != 0x36 && b != 0x3e && b != 0x26 && (b < 0x40 || b > 0x4f)) {
                        break;
                    }
                }
                if (tailBytes > 15 || tailHasFsPrefix)
                    throw Domain::RelinkerException(std::string("Code analysis: ") + error.what(), address);
                if (message) {
                    std::ostringstream text;
                    text << "Code analysis: skipped an undecodable tail at 0x" << std::hex << address;
                    message(text.str());
                }
                skipped.emplace_back(address, end);
                break;
            }
            if (info.Length == 0 || address + info.Length > availableEnd)
                throw Domain::RelinkerException("Code analysis: instruction crosses the executable segment", address);
            crossing = address + info.Length > end;
            const bool terminator = info.FlowKind == Codegen::ControlFlowKind::UnconditionalJump ||
                                    info.FlowKind == Codegen::ControlFlowKind::IndirectJump ||
                                    info.FlowKind == Codegen::ControlFlowKind::Return ||
                                    info.FlowKind == Codegen::ControlFlowKind::Trap;
            if (crossing) {
                if (address == begin) {
                    bool tailHasFsPrefix = false;
                    for (auto probe = address; probe < end; ++probe) {
                        const auto byte = bytes[offset + probe - address];
                        if (byte == 0x64) { tailHasFsPrefix = true; break; }
                        if (byte != 0x66 && byte != 0x67 && byte != 0xf0 && byte != 0xf2 && byte != 0xf3 &&
                            byte != 0x2e && byte != 0x36 && byte != 0x3e && byte != 0x26 && (byte < 0x40 || byte > 0x4f)) break;
                    }
                    if (tailHasFsPrefix) {
                        try {
                            static_cast<void>(decoder.DecodeInstruction(bytes.data() + offset, end - address));
                        } catch (const Codegen::CodegenException& error) {
                            throw Domain::RelinkerException(std::string("Code analysis: ") + error.what(), address);
                        }
                        throw Domain::RelinkerException("Code analysis: Instruction truncated after prefixes", address);
                    }
                }
                const bool tls = info.HasMemoryOperand && (info.SegmentPrefix == 0x64 || info.SegmentPrefix == 0x65);
                const bool intoNext = nextUnwind != unwindRanges.end() && address + info.Length > nextUnwind->first;
                if (!terminator || tls || intoNext) {
                    if (tls)
                        throw Domain::RelinkerException("Code analysis: instruction crosses function boundary", address);
                    if (message) {
                        std::ostringstream text;
                        text << "Code analysis: skipped a range that ends inside an instruction at 0x" << std::hex << address;
                        message(text.str());
                    }
                    skipped.emplace_back(address, end);
                    break;
                }
            }
            instructionStarts.Insert(address);
            addAddressTakenRoot(address, bytes.data() + offset, info);
            if (info.HasBranchTarget && !info.HasRipRelativeDisp) {
                const auto target = address + info.Length + static_cast<std::uint64_t>(info.BranchDisp);
                staticTargets.push_back(target);
                addRoot(target);
            }
            address += info.Length;
            decodedBytes += info.Length;
            if (crossing) break;
            if (progress && (decodedBytes & 65535) < info.Length) report(1000 + 2500 * std::min(decodedBytes, functionBytes) / functionBytes);
        }
    }
    report(3500);
    std::uint64_t scanBytes = 0;
    for (const auto& header : headers) if (header.Type == 1 && (header.Flags & 1) != 0) scanBytes += header.FileSize;
    std::uint64_t scannedBytes = 0;
    for (const auto& header : headers) {
        if (header.Type != 1 || (header.Flags & 1) == 0 || header.FileSize < 16) continue;
        range(header.Offset, header.FileSize);
        const auto* text = bytes.data() + header.Offset;
        const auto size = static_cast<std::size_t>(header.FileSize);
        const auto paddedStart = [&](std::size_t address) { return address % 16 == 0 && address >= 2 && text[address - 1] == 0xcc && text[address - 2] == 0xcc; };
        const auto nextPaddedStart = [&](std::size_t address) {
            address = (address + 16) & ~std::size_t{15};
            while (address < size && !paddedStart(address)) {
                if (progress && address % 65536 == 0) report(3500 + 2500 * (scannedBytes + address) / scanBytes);
                address += 16;
            }
            return address;
        };
        bool afterTransfer = false;
        for (std::size_t position = nextPaddedStart(0); position < size;) {
            if (progress && position % 65536 < 16) report(3500 + 2500 * (scannedBytes + position) / scanBytes);
            std::size_t paddingEnd = position;
            if (afterTransfer) {
                const auto limit = std::min(size, position + MaxZeroPaddingAfterTransfer);
                while (paddingEnd < limit && text[paddingEnd] == 0) ++paddingEnd;
                if (paddingEnd % 16 != 0 && paddingEnd < limit) paddingEnd = position;
                while (paddingEnd > position && paddingEnd % 16 != 0) --paddingEnd;
            }
            afterTransfer = false;
            if (paddingEnd != position) {
                position = paddingEnd;
                continue;
            }
            if (position + 1 < size && text[position] == 0 && text[position + 1] == 0) {
                position = nextPaddedStart(position);
                continue;
            }
            Codegen::DecodedInstructionInfo info;
            try {
                info = decoder.DecodeInstruction(text + position, size - position);
            } catch (const Codegen::CodegenException&) {
                position = nextPaddedStart(position);
                continue;
            }
            if (info.Length == 0 || info.Length > size - position) {
                position = nextPaddedStart(position);
                continue;
            }
            const auto next = position + info.Length;
            const auto crossed = (position & ~std::size_t{15}) + 16;
            if (crossed < next && paddedStart(crossed)) {
                position = crossed;
                continue;
            }
            if (absoluteFsAccess(text + position, info)) addRoot(header.MappedAddress + position);
            afterTransfer = info.FlowKind != Codegen::ControlFlowKind::Sequential && info.FlowKind != Codegen::ControlFlowKind::ConditionalBranch;
            position = next;
        }
        scannedBytes += header.FileSize;
    }
    report(6000);
    const auto decodeInSegment = [&](std::uint64_t address) -> std::optional<Codegen::DecodedInstructionInfo> {
        for (const auto& header : headers) {
            if (header.Type != 1 || (header.Flags & 1) == 0 || address < header.MappedAddress || address - header.MappedAddress >= header.FileSize) continue;
            const auto offset = address - header.MappedAddress;
            try {
                const auto info = decoder.DecodeInstruction(bytes.data() + header.Offset + offset, header.FileSize - offset);
                if (info.Length == 0 || info.Length > header.FileSize - offset) return std::nullopt;
                return info;
            } catch (const Codegen::CodegenException&) {
                return std::nullopt;
            }
        }
        return std::nullopt;
    };
    const auto decodesInSegment = [&](std::uint64_t address) { return decodeInSegment(address).has_value(); };
    const auto tlsAccessCrosses = [&](std::uint64_t address, std::uint64_t boundary) {
        if (address >= boundary) return false;
        const auto info = decodeInSegment(address);
        return info && info->HasMemoryOperand && (info->SegmentPrefix == 0x64 || info->SegmentPrefix == 0x65) && address + info->Length > boundary;
    };
    std::sort(staticTargets.begin(), staticTargets.end());
    staticTargets.erase(std::unique(staticTargets.begin(), staticTargets.end()), staticTargets.end());
    for (const auto target : staticTargets) {
        for (const auto& [skipBegin, skipEnd] : skipped) {
            if (target < skipBegin || target >= skipEnd) continue;
            if (!decodesInSegment(target))
                throw Domain::RelinkerException("Code analysis: branch into skipped range tail", target);
            if (tlsAccessCrosses(target, skipEnd))
                throw Domain::RelinkerException("Code analysis: instruction crosses function boundary", target);
        }
    }
    std::size_t previousRoots = 0;
    std::size_t previousTailRoots = 0;
    std::vector<std::vector<std::uint8_t>> tailReachable(tailHeaders.size());
    std::vector<std::vector<bool>> decodedInstructions(codeHeaders.size());
    std::vector<std::vector<std::uint8_t>> sectionReachable(codeHeaders.size());
    std::vector<std::size_t> followedRoots(codeHeaders.size());
    rootOrder = roots.Sorted();
    do {
        previousRoots = roots.Count();
        previousTailRoots = tailRoots.size();
        for (std::size_t i = 0; i < codeHeaders.size(); ++i) {
            const auto& header = codeHeaders[i];
            if (header.Type != 1 || (header.Flags & 1) == 0 || header.FileSize == 0) continue;
            range(header.Offset, header.FileSize);
            std::vector<std::uint64_t> entries;
            for (auto& next = followedRoots[i]; next < rootOrder.size(); ++next)
                if (const auto root = rootOrder[next]; root >= header.MappedAddress && root - header.MappedAddress < header.FileSize) entries.push_back(root);
            if (entries.empty()) continue;
            std::sort(entries.begin(), entries.end());
            const std::span<const std::uint8_t> text(bytes.data() + header.Offset, header.FileSize);
            auto& decoded = decodedInstructions[i];
            if (decoded.empty()) decoded.resize(header.FileSize);
            auto& reached = sectionReachable[i];
            if (reached.empty()) reached.resize(header.FileSize);
            for (const auto address : UnusedNidFilter::ExtendControlFlowGraph(text, header.MappedAddress, entries.front(), entries, pointers, sceFunctions.empty() && functions.empty(), reached, [&](std::uint64_t count) { report(6000 + 2500 * count / std::max<std::uint64_t>(scanBytes, 1)); }, inTable, functionSymbolRoots)) {
                const auto offset = address - header.MappedAddress;
                if (offset >= decoded.size()) throw Domain::RelinkerException("Code analysis: reachable address outside its section", address);
                if (decoded[offset]) continue;
                decoded[offset] = true;
                instructionStarts.Insert(address);
                const auto info = decoder.DecodeInstruction(text.data() + offset, text.size() - offset);
                addAddressTakenRoot(address, text.data() + offset, info);
                addTailTransfers(address, info);
                if (info.HasBranchTarget && !info.HasRipRelativeDisp) {
                    const auto target = address + info.Length + static_cast<std::uint64_t>(info.BranchDisp);
                    if (functionSymbolRoots && (!isCode(target) || inTable(target)))
                        throw Domain::RelinkerException("Code analysis: branch target is not executable and file-backed", target);
                    addRoot(target);
                }
                if (functionSymbolRoots && info.HasRipRelativeDisp && info.SegmentPrefix == 0 && (info.FlowKind == Codegen::ControlFlowKind::Call || info.FlowKind == Codegen::ControlFlowKind::UnconditionalJump)) {
                    const auto displacement = std::bit_cast<std::int32_t>(Io::ReadU32(bytes, header.Offset + offset + info.RipRelativeDispOffset));
                    auto slot = address + info.Length + static_cast<std::uint64_t>(static_cast<std::int64_t>(displacement));
                    if (info.AddressSize32) slot = static_cast<std::uint32_t>(slot);
                    if (const auto target = pointers.TargetOfSlot(slot)) {
                        if (!isCode(*target) || inTable(*target))
                            throw Domain::RelinkerException("Code analysis: branch target is not executable and file-backed", *target);
                        addRoot(*target);
                    }
                }
                if (functionSymbolRoots && (info.FlowKind == Codegen::ControlFlowKind::Sequential || info.FlowKind == Codegen::ControlFlowKind::ConditionalBranch || info.FlowKind == Codegen::ControlFlowKind::Call || info.FlowKind == Codegen::ControlFlowKind::IndirectCall)) {
                    const auto next = address + info.Length;
                    if (!isCode(next) || inTable(next))
                        throw Domain::RelinkerException("Code analysis: fall-through is not executable and file-backed", next);
                    if (next - header.MappedAddress >= header.FileSize) addRoot(next);
                }
            }
        }
        for (std::size_t i = 0; i < tailHeaders.size(); ++i) {
            const auto& header = tailHeaders[i];
            const std::vector<std::uint64_t> entries(tailRoots.lower_bound(header.MappedAddress), tailRoots.lower_bound(header.MappedAddress + header.FileSize));
            if (entries.empty()) continue;
            const std::span<const std::uint8_t> text(bytes.data() + header.Offset, header.FileSize);
            auto& reached = tailReachable[i];
            if (reached.empty()) reached.resize(header.FileSize);
            for (const auto address : UnusedNidFilter::ExtendControlFlowGraph(text, header.MappedAddress, entries.front(), entries, pointers, false, reached)) {
                const auto offset = address - header.MappedAddress;
                instructionStarts.Insert(address);
                const auto info = decoder.DecodeInstruction(text.data() + offset, text.size() - offset);
                addAddressTakenRoot(address, text.data() + offset, info);
                const auto follow = [&](std::uint64_t target, const char* reason) {
                    if ((!isCode(target) && !inTail(target)) || inTable(target)) throw Domain::RelinkerException(reason, target);
                    addEntry(target);
                };
                const auto next = address + info.Length;
                if (info.HasBranchTarget && !info.HasRipRelativeDisp) follow(next + static_cast<std::uint64_t>(info.BranchDisp), "Code analysis: branch target is not executable and file-backed");
                else if (const auto target = pointerTransfer(address, info)) follow(*target, "Code analysis: branch target is not executable and file-backed");
                if (offset + info.Length < header.FileSize) continue;
                if (info.FlowKind == Codegen::ControlFlowKind::Sequential || info.FlowKind == Codegen::ControlFlowKind::ConditionalBranch)
                    follow(next, "Code analysis: fall-through is not executable and file-backed");
                else if ((info.FlowKind == Codegen::ControlFlowKind::Call || info.FlowKind == Codegen::ControlFlowKind::IndirectCall) && (isCode(next) || inTail(next)) && !inTable(next))
                    addEntry(next);
            }
        }
    } while (roots.Count() != previousRoots || tailRoots.size() != previousTailRoots);
    auto instructionList = instructionStarts.Sorted();
    for (const auto& [skipBegin, skipEnd] : skipped) {
        for (auto at = std::lower_bound(instructionList.begin(), instructionList.end(), skipBegin); at != instructionList.end() && *at < skipEnd; ++at)
            if (tlsAccessCrosses(*at, skipEnd))
                throw Domain::RelinkerException("Code analysis: instruction crosses function boundary", *at);
    }
    report(8500);
    const auto& instructions = instructionList;
    std::uint64_t checked = 0;
    std::uint64_t previousEnd = 0;
    const Domain::ProgramHeader* cachedHeader = nullptr;
    const auto findCodeHeader = [&](std::uint64_t addr) -> const Domain::ProgramHeader* {
        if (cachedHeader != nullptr && cachedHeader->Type == 1 && (cachedHeader->Flags & 1) != 0 && addr >= cachedHeader->MappedAddress && addr - cachedHeader->MappedAddress < cachedHeader->FileSize)
            return cachedHeader;
        for (const auto& header : headers) {
            if (header.Type == 1 && (header.Flags & 1) != 0 && addr >= header.MappedAddress && addr - header.MappedAddress < header.FileSize) {
                cachedHeader = &header;
                return cachedHeader;
            }
        }
        return nullptr;
    };
    for (const auto address : instructions) {
        if (progress && checked % 4096 == 0) report(8500 + 1499 * checked / instructions.size());
        ++checked;
        if (address < previousEnd) {
            if (inTail(address)) throw Domain::RelinkerException("Code analysis: overlapping instruction boundaries", address);
            std::uint64_t spanEnd = previousEnd;
            try {
                if (const auto* header = findCodeHeader(address)) {
                    const auto offset = address - header->MappedAddress;
                    const auto length = decoder.DecodeInstruction(bytes.data() + header->Offset + offset, header->FileSize - offset).Length;
                    if (length != 0 && length <= header->FileSize - offset)
                        spanEnd = std::max(spanEnd, address + length);
                }
            } catch (const Codegen::CodegenException&) {
            }
            bool spanHasFsPrefix = false;
            if (const auto* header = findCodeHeader(address)) {
                const auto base = header->Offset + address - header->MappedAddress;
                try {
                    const auto dec = decoder.DecodeInstruction(bytes.data() + base, bytes.size() - base);
                    if (dec.SegmentPrefix == 0x64 && dec.HasMemoryOperand) spanHasFsPrefix = true;
                } catch (const Codegen::CodegenException&) {}
            }
            if (!spanHasFsPrefix) {
                const auto previous = std::lower_bound(instructions.begin(), instructions.end(), address);
                if (previous != instructions.begin()) {
                    const auto previousStart = *std::prev(previous);
                    if (const auto* header = findCodeHeader(previousStart)) {
                        const auto base = header->Offset + previousStart - header->MappedAddress;
                        try {
                            const auto dec = decoder.DecodeInstruction(bytes.data() + base, bytes.size() - base);
                            if (dec.SegmentPrefix == 0x64 && dec.HasMemoryOperand) spanHasFsPrefix = true;
                        } catch (const Codegen::CodegenException&) {}
                    }
                }
            }
            if (spanHasFsPrefix) throw Domain::RelinkerException("Code analysis: overlapping instruction boundaries", address);
            previousEnd = spanEnd;
            continue;
        }
        if (const auto* header = findCodeHeader(address)) {
            const auto offset = address - header->MappedAddress;
            previousEnd = address + decoder.DecodeInstruction(bytes.data() + header->Offset + offset, header->FileSize - offset).Length;
            if (inTail(address))
                if (const auto reference = tailReferences.upper_bound(address); reference != tailReferences.end() && *reference < previousEnd)
                    throw Domain::RelinkerException("Code analysis: reference enters an analyzed instruction", *reference);
        }
    }
    report(10000);
    std::erase_if(dataTargets, [&](std::uint64_t address) { return roots.Contains(address) || inTable(address); });
    if (!dataTargets.empty() && message) {
        std::ostringstream text;
        text << "Took " << std::dec << dataTargets.size() << " pointer target(s) outside the unwind functions as data, the first at 0x" << std::hex << *dataTargets.begin() << '\n';
        message(text.str());
    }
    if (entryRoots) {
        dataTargets.insert(tailRoots.begin(), tailRoots.end());
        dataTargets.insert(tailReferences.begin(), tailReferences.end());
        dataTargets.insert(tailAnchors.begin(), tailAnchors.end());
        const auto codeRoots = roots.Sorted();
        entryRoots->clear();
        entryRoots->reserve(codeRoots.size() + dataTargets.size());
        std::set_union(codeRoots.begin(), codeRoots.end(), dataTargets.begin(), dataTargets.end(), std::back_inserter(*entryRoots));
    }
    if (tailRanges) {
        tailRanges->clear();
        for (const auto address : instructions) {
            if (!inTail(address)) continue;
            const auto offset = fileOffset(address, 1);
            const auto end = address + decoder.DecodeInstruction(bytes.data() + offset, bytes.size() - offset).Length;
            if (!tailRanges->empty() && tailRanges->back().End == address) tailRanges->back().End = end;
            else tailRanges->push_back({address, end});
        }
    }
    return instructionList;
}

}
