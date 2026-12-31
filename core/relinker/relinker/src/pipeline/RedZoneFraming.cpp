#include <relinker/pipeline/RedZoneFraming.hpp>
#include <relinker/analysis/UnusedNidFilter/EhFrameReader.hpp>
#include <elfpatcher/windows/WindowsLoadImage.hpp>
#include <io/BufferUtils.hpp>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <sstream>

namespace Relinker {

std::vector<Codegen::RedZoneDisplacement> FrameImageRedZone(std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const std::vector<Domain::CodeRange>& tables, std::vector<Codegen::TrampolineSite>& trampolines, RedZoneCoverage& coverage, const std::function<void(std::string_view)>& message, const std::string& label, const bool required, const std::vector<std::uint8_t>& relaData, RedZoneImageSummary* summary) {
    RedZoneImageSummary localSummary;
    std::vector<Domain::ProgramHeader> codeSegments;
    for (const auto& header : headers) if (header.Type == 1 && (header.Flags & 1) != 0) codeSegments.push_back(header);
    std::vector<Domain::ProgramHeader> tableSegments;
    for (const auto& header : headers) if (header.Type == 1 && (header.Flags & 1) == 0) tableSegments.push_back(header);
    std::vector<Codegen::RedZoneFunction> functions;
    for (const auto& region : UnusedNidFilter::ReadExceptionFunctions(bytes, headers, {}, {}))
        if (std::any_of(codeSegments.begin(), codeSegments.end(), [&](const Domain::ProgramHeader& segment) { return region.Begin >= segment.MappedAddress && region.End > region.Begin && region.End - segment.MappedAddress <= segment.FileSize; }))
            functions.push_back({region.Begin, region.End});
    localSummary.HasBounds = !functions.empty();
    if (!localSummary.HasBounds) {
        const auto pieces = Codegen::SplitUncoveredCode(bytes, codeSegments, functions, tables);
        localSummary.SplitFunctions = pieces.size();
        if (!pieces.empty()) {
            message("Red-zone framing: " + std::to_string(pieces.size()) + " functions taken from code outside .eh_frame bounds, split at int3 padding and call targets in " + label + '\n');
            functions.insert(functions.end(), pieces.begin(), pieces.end());
        }
    }
    if (functions.empty()) {
        if (summary != nullptr) *summary = std::move(localSummary);
        if (required) throw Domain::RelinkerException("Red-zone framing needs function bounds from the executable's .eh_frame, and it has none");
        ++coverage.ImagesWithoutBounds;
        message("Red-zone framing: " + label + " has no function bounds in .eh_frame and is not framed\n");
        return {};
    }
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    Codegen::RedZoneStoreGuards storeGuards;
    for (const auto& header : headers) if (header.Type == 1) storeGuards.TableSegments.push_back(header);
    std::map<std::uint64_t, std::uint64_t> relativeAddends;
    for (std::size_t at = 0; at + 24 <= relaData.size(); at += 24) {
        std::uint64_t offset = 0;
        std::uint64_t info = 0;
        std::uint64_t addend = 0;
        std::memcpy(&offset, relaData.data() + at, 8);
        std::memcpy(&info, relaData.data() + at + 8, 8);
        std::memcpy(&addend, relaData.data() + at + 16, 8);
        if ((info & 0xffffffffu) == 8) relativeAddends.emplace(offset, addend);
    }
    auto framed = Codegen::FrameRedZoneFunctions(bytes, codeSegments, functions, trampolines, report, displacements, tables, true, tableSegments, &storeGuards, relativeAddends);
    Codegen::ApplyRedZoneSiteEdits(trampolines, report.SiteEdits);
    for (const auto& moved : displacements) {
        if (moved.Offset > bytes.size() || moved.Bytes.size() > bytes.size() - moved.Offset)
            throw Domain::RelinkerException("Red-zone displacement exceeds source image", moved.Offset);
        std::copy(moved.Bytes.begin(), moved.Bytes.end(), bytes.begin() + static_cast<std::ptrdiff_t>(moved.Offset));
    }
    std::size_t skipped = 0;
    for (const auto& [reason, count] : report.Skipped) skipped += count;
    coverage.Leaves += report.RedZoneFunctions;
    coverage.Unframed += skipped;
    localSummary.Framed = true;
    localSummary.Skipped = skipped;
    localSummary.Unexamined = report.UncoveredBelowRsp;
    localSummary.Unframed = RedZoneUnframedRanges(report.Unframed);
    { std::ostringstream text; text << "Red-zone framing: " << report.Functions << " functions, " << report.RedZoneFunctions << " leaf functions keep values below RSP, " << report.Framed << " framed (" << report.FramedWithoutFramePointer << " without a frame pointer, " << report.MovedOperands << " rsp operands moved, " << report.StubbedOperands << " in " << report.OperandStubs << " operand stubs; " << report.Exits << " exits) in " << label << '\n'; message(text.str()); }
    if (report.FramedByCall != 0) { std::ostringstream text; text << "Red-zone framing: " << report.FramedByCall << " leaves without pushes framed through their entry, as their exits were too short to patch, in " << label << '\n'; message(text.str()); }
    if (report.FramedWithCalls != 0) { std::ostringstream text; text << "Red-zone framing: " << report.FramedWithCalls << " frame-pointer functions that call keep values below RSP and are framed too in " << label << '\n'; message(text.str()); }
    if (report.WidenedPrologues != 0 || report.WidenedExits != 0) { std::ostringstream text; text << "Red-zone framing: " << report.WidenedPrologues << " prologues widened over the instructions after them and " << report.WidenedExits << " exits over the instructions before them, as they were shorter than a jump (" << report.WidenedOperands << " rsp operands moved into their stubs) in " << label << '\n'; message(text.str()); }
    if (report.Relocated != 0) { std::ostringstream text; text << "Red-zone framing: " << report.Relocated << " leaves the in-place framing refused relocated whole into framed stubs (" << report.RelocatedOperands << " rsp operands moved" << (report.RelocatedCases != 0 ? ", " + std::to_string(report.RelocatedCases) + " jump-table cases" : "") << ") in " << label << '\n'; message(text.str()); }
    if (report.EditedStubs != 0) { std::ostringstream text; text << "Red-zone framing: " << report.EditedStubs << " rsp operands that Intel conversion stubs took in from the instructions after an instruction they lower were moved in those stubs in " << label << '\n'; message(text.str()); }
    if (report.UncoveredRanges != 0) {
        std::ostringstream text;
        text << "Red-zone framing: " << report.UncoveredRanges << " code ranges (" << report.UncoveredBytes << " bytes) outside every function's .eh_frame bounds, not examined; " << report.UncoveredPltRanges << " hold PLT-style jumps, " << report.UncoveredBelowRsp << " access memory below rsp";
        for (std::size_t index = 0; index < report.UncoveredBelowRspAddresses.size() && index < 8; ++index) text << (index == 0 ? " (at 0x" : ", 0x") << std::hex << report.UncoveredBelowRspAddresses[index] << std::dec;
        if (!report.UncoveredBelowRspAddresses.empty()) text << (report.UncoveredBelowRspAddresses.size() > 8 ? ", ...)" : ")");
        text << " in " << label << '\n';
        message(text.str());
    }
    for (const auto& [reason, count] : report.Skipped) {
        std::ostringstream text;
        text << "Red-zone framing: skipped " << count << ": " << reason;
        std::size_t listed = 0;
        for (const auto& range : report.Unframed) {
            if (range.Reason != reason) continue;
            if (listed == 8) { text << ", ..."; break; }
            text << (listed == 0 ? " (at 0x" : ", 0x") << std::hex << range.Begin << std::dec;
            if (!range.FirstReason.empty() && range.FirstReason != reason) text << " after \"" << range.FirstReason << '"';
            ++listed;
        }
        if (listed != 0) text << ')';
        text << " in " << label << '\n';
        message(text.str());
    }
    for (const auto& [reason, count] : report.NotRelocated) { std::ostringstream text; text << "Red-zone framing: not relocated " << count << ": " << reason << " in " << label << '\n'; message(text.str()); }
    if (report.Guarded != 0) { std::ostringstream text; text << "Red-zone framing: " << report.Guarded << " leaves that could not be framed or relocated keep rsp lowered past the red zone around their " << report.GuardedStores << " stores (" << report.GuardStubs << " store stubs, " << report.ResolvedJumpTables << " jump tables read, " << report.IslandStubs << " stores too short for a jump reached through padding or through " << report.MovedBlocks << " blocks moved out of the way; " << report.LoweredSites.size() << " stubs of other patches keep rsp lowered) in " << label << '\n'; message(text.str()); }
    std::size_t narrowed = 0;
    std::uint64_t leafBytes = 0;
    for (const auto& range : report.Unframed) {
        if (!range.Live || range.End <= range.Begin) continue;
        ++narrowed;
        leafBytes += range.End - range.Begin;
    }
    if (narrowed != 0) {
        std::uint64_t liveBytes = 0;
        for (const auto& range : report.Unframed) {
            if (!range.Live) continue;
            for (const auto& span : *range.Live) {
                const auto begin = std::max(span.Begin, range.Begin);
                const auto end = std::min(span.End, range.End);
                if (end > begin) liveBytes += end - begin;
            }
        }
        std::ostringstream text;
        text << "Red-zone framing: " << narrowed << " of the " << report.Unframed.size() << " leaves left unframed (" << leafBytes << " bytes) keep only the " << liveBytes << " bytes of instructions from which a value below rsp can still be read in the mark in " << label << '\n';
        message(text.str());
    }
    if (!localSummary.Unframed.empty()) {
        std::uint64_t bytesLeft = 0;
        for (const auto& range : localSummary.Unframed) bytesLeft += range.End - range.Begin;
        std::ostringstream text;
        text << "Red-zone framing: " << localSummary.Unframed.size() << " code ranges (" << bytesLeft << " bytes) keep their red zone and go into the mark of " << label << '\n';
        message(text.str());
    }
    for (auto& site : trampolines)
        if (std::find(report.LoweredSites.begin(), report.LoweredSites.end(), site.Address) != report.LoweredSites.end()) Codegen::LowerRspAroundStub(site);
    trampolines.insert(trampolines.end(), std::make_move_iterator(framed.begin()), std::make_move_iterator(framed.end()));
    if (summary != nullptr) *summary = std::move(localSummary);
    return displacements;
}

std::vector<std::uint8_t> RedZoneCoverageRecord(const RedZoneCoverage& coverage) {
    const auto clamp = [](const std::uint64_t value) { return static_cast<std::uint32_t>(std::min<std::uint64_t>(value, std::numeric_limits<std::uint32_t>::max())); };
    std::vector<std::uint8_t> record(12);
    Io::WriteU32(record, 0, clamp(coverage.Leaves));
    Io::WriteU32(record, 4, clamp(coverage.Unframed));
    Io::WriteU32(record, 8, clamp(coverage.ImagesWithoutBounds));
    return record;
}

bool RedZoneFramingComplete(const RedZoneImageSummary& result) {
    return result.Skipped == 0 && result.Unexamined == 0;
}

std::vector<RedZoneAddressRange> RedZoneUnframedRanges(const std::vector<Codegen::RedZoneUnframed>& unframed) {
    std::vector<RedZoneAddressRange> ranges;
    for (const auto& range : unframed) {
        if (range.End <= range.Begin) continue;
        if (!range.Live) {
            ranges.push_back({range.Begin, range.End});
            continue;
        }
        for (const auto& span : *range.Live) {
            const auto begin = std::max(span.Begin, range.Begin);
            const auto end = std::min(span.End, range.End);
            if (end > begin) ranges.push_back({begin, end});
        }
    }
    std::sort(ranges.begin(), ranges.end(), [](const RedZoneAddressRange& left, const RedZoneAddressRange& right) { return left.Begin < right.Begin; });
    std::vector<RedZoneAddressRange> merged;
    for (const auto& range : ranges) {
        if (!merged.empty() && range.Begin <= merged.back().End) merged.back().End = std::max(merged.back().End, range.End);
        else merged.push_back(range);
    }
    return merged;
}

std::optional<std::vector<RedZoneRvaRange>> RedZoneRvaRanges(const std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const std::vector<RedZoneAddressRange>& unframed) {
    std::vector<RedZoneRvaRange> ranges;
    if (unframed.empty()) return ranges;
    try {
        const Elfpatcher::Windows::WindowsLoadImage image(bytes, headers, false);
        for (const auto& range : unframed) {
            const auto begin = image.GetRva(range.Begin, range.End - range.Begin);
            ranges.push_back({begin, static_cast<std::uint32_t>(begin + (range.End - range.Begin))});
        }
    } catch (const Domain::RelinkerException&) {
        return std::nullopt;
    }
    std::sort(ranges.begin(), ranges.end(), [](const RedZoneRvaRange& left, const RedZoneRvaRange& right) { return left.Begin < right.Begin; });
    std::vector<RedZoneRvaRange> merged;
    for (const auto& range : ranges) {
        if (!merged.empty() && range.Begin <= merged.back().End) merged.back().End = std::max(merged.back().End, range.End);
        else merged.push_back(range);
    }
    return merged;
}

namespace {

constexpr std::size_t kSectionHeaderBytes = 40;
constexpr std::size_t kPeSignatureBytes = 4;
constexpr std::size_t kCoffHeaderBytes = 20;
constexpr std::uint32_t kRangesSectionCharacteristics = 0x40000040u;

bool appendRangeTable(std::vector<std::uint8_t>& image, const std::vector<RedZoneRvaRange>& ranges, std::uint32_t& tableRva) {
    const std::size_t peOffset = Io::ReadU32(image, 0x3c);
    const std::size_t coff = peOffset + kPeSignatureBytes;
    const std::size_t optional = coff + kCoffHeaderBytes;
    if (peOffset < 0x40 || optional + 64 > image.size() || Io::ReadU32(image, peOffset) != 0x4550 || Io::ReadU16(image, optional) != 0x20b) return false;
    const std::size_t sections = Io::ReadU16(image, coff + 2);
    const std::size_t optionalBytes = Io::ReadU16(image, coff + 16);
    const std::uint32_t sectionAlignment = Io::ReadU32(image, optional + 32);
    const std::uint32_t fileAlignment = Io::ReadU32(image, optional + 36);
    const std::uint32_t imageBytes = Io::ReadU32(image, optional + 56);
    const std::uint32_t headerBytes = Io::ReadU32(image, optional + 60);
    if (optionalBytes < 64 || sections >= 96 || sectionAlignment < 0x1000 || (sectionAlignment & (sectionAlignment - 1)) != 0 || fileAlignment < 0x200 || (fileAlignment & (fileAlignment - 1)) != 0 || imageBytes % sectionAlignment != 0) return false;
    const std::size_t table = optional + optionalBytes;
    const std::size_t slot = table + sections * kSectionHeaderBytes;
    if (slot + kSectionHeaderBytes > headerBytes || slot + kSectionHeaderBytes > image.size()) return false;
    if (!std::all_of(image.begin() + static_cast<std::ptrdiff_t>(slot), image.begin() + static_cast<std::ptrdiff_t>(slot + kSectionHeaderBytes), [](const std::uint8_t value) { return value == 0; })) return false;
    const std::uint64_t dataBytes = std::uint64_t{ranges.size()} * RedZoneTableEntryBytes;
    const std::uint64_t rawBytes = Io::AlignUp64(dataBytes, fileAlignment);
    const std::uint64_t rawOffset = Io::AlignUp64(std::uint64_t{image.size()}, fileAlignment);
    const std::uint64_t memoryBytes = Io::AlignUp64(dataBytes, sectionAlignment);
    if (dataBytes == 0 || rawOffset + rawBytes > 0x7fffffffu || std::uint64_t{imageBytes} + memoryBytes > 0x77000000u) return false;
    constexpr std::string_view name = ".rzgap";
    std::copy(name.begin(), name.end(), image.begin() + static_cast<std::ptrdiff_t>(slot));
    Io::WriteU32(image, slot + 8, static_cast<std::uint32_t>(dataBytes));
    Io::WriteU32(image, slot + 12, imageBytes);
    Io::WriteU32(image, slot + 16, static_cast<std::uint32_t>(rawBytes));
    Io::WriteU32(image, slot + 20, static_cast<std::uint32_t>(rawOffset));
    Io::WriteU32(image, slot + 36, kRangesSectionCharacteristics);
    image.resize(static_cast<std::size_t>(rawOffset), 0);
    for (const auto& range : ranges) {
        Io::AppendU32(image, range.Begin);
        Io::AppendU32(image, range.End);
    }
    image.resize(static_cast<std::size_t>(rawOffset + rawBytes), 0);
    Io::WriteU16(image, coff + 2, static_cast<std::uint16_t>(sections + 1));
    Io::WriteU32(image, optional + 8, static_cast<std::uint32_t>(Io::ReadU32(image, optional + 8) + rawBytes));
    Io::WriteU32(image, optional + 56, static_cast<std::uint32_t>(imageBytes + memoryBytes));
    tableRva = imageBytes;
    return true;
}

}

bool MarkRedZoneFramed(std::vector<std::uint8_t>& image, const std::vector<RedZoneRvaRange>& unframed) {
    constexpr std::size_t dosHeaderBytes = 0x40;
    if (image.size() < dosHeaderBytes || image[0] != 'M' || image[1] != 'Z' || Io::ReadU32(image, 0x3c) < dosHeaderBytes) return false;
    const auto mark = image.begin() + static_cast<std::ptrdiff_t>(RedZoneMarkOffset);
    const auto reserved = image.begin() + static_cast<std::ptrdiff_t>(RedZoneTableRvaOffset);
    if (!std::all_of(mark, mark + static_cast<std::ptrdiff_t>(RedZoneMark.size()), [](const std::uint8_t value) { return value == 0; })) return false;
    if (unframed.empty()) {
        std::copy(RedZoneMark.begin(), RedZoneMark.end(), mark);
        return true;
    }
    if (!std::all_of(reserved, reserved + 12, [](const std::uint8_t value) { return value == 0; })) return false;
    std::uint32_t tableRva = 0;
    if (!appendRangeTable(image, unframed, tableRva)) return false;
    std::copy(RedZoneRangesMark.begin(), RedZoneRangesMark.end(), image.begin() + static_cast<std::ptrdiff_t>(RedZoneMarkOffset));
    Io::WriteU32(image, RedZoneTableRvaOffset, tableRva);
    Io::WriteU32(image, RedZoneTableCountOffset, static_cast<std::uint32_t>(unframed.size()));
    return true;
}

}
