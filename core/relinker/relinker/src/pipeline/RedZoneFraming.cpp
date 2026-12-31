#include <relinker/pipeline/RedZoneFraming.hpp>
#include <relinker/analysis/UnusedNidFilter/EhFrameReader.hpp>
#include <io/BufferUtils.hpp>
#include <algorithm>
#include <cstring>
#include <iterator>
#include <limits>
#include <map>
#include <sstream>

namespace Relinker {

std::vector<Codegen::RedZoneDisplacement> FrameImageRedZone(std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const std::vector<Domain::CodeRange>& tables, std::vector<Codegen::TrampolineSite>& trampolines, RedZoneCoverage& coverage, const std::function<void(std::string_view)>& message, const std::string& label, const bool required, const std::vector<std::uint8_t>& relaData) {
    std::vector<Domain::ProgramHeader> codeSegments;
    for (const auto& header : headers) if (header.Type == 1 && (header.Flags & 1) != 0) codeSegments.push_back(header);
    std::vector<Domain::ProgramHeader> tableSegments;
    for (const auto& header : headers) if (header.Type == 1 && (header.Flags & 1) == 0) tableSegments.push_back(header);
    std::vector<Codegen::RedZoneFunction> functions;
    for (const auto& region : UnusedNidFilter::ReadExceptionFunctions(bytes, headers, {}, {}))
        if (std::any_of(codeSegments.begin(), codeSegments.end(), [&](const Domain::ProgramHeader& segment) { return region.Begin >= segment.MappedAddress && region.End > region.Begin && region.End - segment.MappedAddress <= segment.FileSize; }))
            functions.push_back({region.Begin, region.End});
    if (functions.empty()) {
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
    for (const auto& [reason, count] : report.Skipped) { std::ostringstream text; text << "Red-zone framing: skipped " << count << ": " << reason << " in " << label << '\n'; message(text.str()); }
    for (const auto& [reason, count] : report.NotRelocated) { std::ostringstream text; text << "Red-zone framing: not relocated " << count << ": " << reason << " in " << label << '\n'; message(text.str()); }
    if (report.Guarded != 0) { std::ostringstream text; text << "Red-zone framing: " << report.Guarded << " leaves that could not be framed or relocated keep rsp lowered past the red zone around their " << report.GuardedStores << " stores (" << report.GuardStubs << " store stubs, " << report.ResolvedJumpTables << " jump tables read, " << report.IslandStubs << " stores too short for a jump reached through padding or through " << report.MovedBlocks << " blocks moved out of the way; " << report.LoweredSites.size() << " stubs of other patches keep rsp lowered) in " << label << '\n'; message(text.str()); }
    for (auto& site : trampolines)
        if (std::find(report.LoweredSites.begin(), report.LoweredSites.end(), site.Address) != report.LoweredSites.end()) Codegen::LowerRspAroundStub(site);
    trampolines.insert(trampolines.end(), std::make_move_iterator(framed.begin()), std::make_move_iterator(framed.end()));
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

}
