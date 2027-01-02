#include <relinker/pipeline/RedZoneFraming.hpp>
#include <relinker/analysis/UnusedNidFilter/EhFrameReader.hpp>
#include <codegen/CodegenException.hpp>
#include <codegen/x86/RedZoneFramer.hpp>
#include <io/BufferUtils.hpp>
#include <algorithm>
#include <iterator>
#include <limits>
#include <sstream>

namespace Relinker {

void FrameImageRedZone(const std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const std::vector<Domain::CodeRange>& tables, std::vector<Codegen::TrampolineSite>& trampolines, RedZoneCoverage& coverage, const std::function<void(std::string_view)>& message, const std::string& label, const bool requiredBounds, const bool requiredDecode) {
    std::vector<Domain::ProgramHeader> codeSegments;
    for (const auto& header : headers) if (header.Type == 1 && (header.Flags & 1) != 0) codeSegments.push_back(header);
    std::vector<Domain::ProgramHeader> tableSegments;
    for (const auto& header : headers) if (header.Type == 1 && (header.Flags & 1) == 0) tableSegments.push_back(header);
    std::vector<Codegen::RedZoneFunction> functions;
    for (const auto& region : UnusedNidFilter::ReadExceptionFunctions(bytes, headers, {}, {}))
        if (std::any_of(codeSegments.begin(), codeSegments.end(), [&](const Domain::ProgramHeader& segment) { return region.Begin >= segment.MappedAddress && region.End > region.Begin && region.End - segment.MappedAddress <= segment.FileSize; }))
            functions.push_back({region.Begin, region.End});
    if (functions.empty()) {
        if (requiredBounds) throw Domain::RelinkerException("Red-zone framing needs function bounds from the executable's .eh_frame, and it has none");
        ++coverage.ImagesWithoutBounds;
        message("Red-zone framing: " + label + " has no function bounds in .eh_frame and is not framed\n");
        return;
    }
    Codegen::RedZoneFrameReport report;
    std::vector<Codegen::RedZoneDisplacement> displacements;
    Codegen::RedZoneStoreGuards storeGuards;
    for (const auto& header : headers) if (header.Type == 1) storeGuards.TableSegments.push_back(header);
    std::vector<Codegen::TrampolineSite> framed;
    try {
        framed = Codegen::FrameRedZoneFunctions(bytes, codeSegments, functions, trampolines, report, displacements, tables, true, tableSegments, &storeGuards);
    } catch (const Codegen::CodegenException& error) {
        if (requiredDecode) throw;
        ++coverage.ImagesWithoutBounds;
        message("Red-zone framing: " + label + " is not framed: " + error.what() + '\n');
        return;
    }
    for (auto& moved : displacements) {
        if (moved.Offset > bytes.size() || moved.Bytes.size() > bytes.size() - moved.Offset)
            throw Domain::RelinkerException("Red-zone displacement exceeds source image", moved.Offset);
        const auto original = bytes.begin() + static_cast<std::ptrdiff_t>(moved.Offset);
        const auto length = moved.Bytes.size();
        framed.push_back({moved.Offset, moved.Address, length, {original, original + static_cast<std::ptrdiff_t>(length)}, std::move(moved.Bytes), 0, {}, true});
    }
    std::size_t skipped = 0;
    for (const auto& [reason, count] : report.Skipped) skipped += count;
    coverage.Leaves += report.RedZoneFunctions;
    coverage.Unframed += skipped;
    { std::ostringstream text; text << "Red-zone framing: " << report.Functions << " functions, " << report.RedZoneFunctions << " leaf functions keep values below RSP, " << report.Framed << " framed (" << report.FramedWithoutFramePointer << " without a frame pointer, " << report.MovedOperands << " rsp operands moved, " << report.StubbedOperands << " in " << report.OperandStubs << " operand stubs; " << report.Exits << " exits) in " << label << '\n'; message(text.str()); }
    if (report.FramedByCall != 0) { std::ostringstream text; text << "Red-zone framing: " << report.FramedByCall << " leaves without pushes framed through their entry, as their exits were too short to patch, in " << label << '\n'; message(text.str()); }
    if (report.WidenedPrologues != 0 || report.WidenedExits != 0) { std::ostringstream text; text << "Red-zone framing: " << report.WidenedPrologues << " prologues widened over the instructions after them and " << report.WidenedExits << " exits over the instructions before them, as they were shorter than a jump (" << report.WidenedOperands << " rsp operands moved into their stubs) in " << label << '\n'; message(text.str()); }
    if (report.Relocated != 0) { std::ostringstream text; text << "Red-zone framing: " << report.Relocated << " leaves the in-place framing refused relocated whole into framed stubs (" << report.RelocatedOperands << " rsp operands moved) in " << label << '\n'; message(text.str()); }
    for (const auto& [reason, count] : report.Skipped) { std::ostringstream text; text << "Red-zone framing: skipped " << count << ": " << reason << " in " << label << '\n'; message(text.str()); }
    for (const auto& [reason, count] : report.NotRelocated) { std::ostringstream text; text << "Red-zone framing: not relocated " << count << ": " << reason << " in " << label << '\n'; message(text.str()); }
    if (report.Guarded != 0) { std::ostringstream text; text << "Red-zone framing: " << report.Guarded << " leaves that could not be framed or relocated keep rsp lowered past the red zone around their " << report.GuardedStores << " stores (" << report.GuardStubs << " store stubs, " << report.ResolvedJumpTables << " jump tables read, " << report.IslandStubs << " stores too short for a jump reached through padding or through " << report.MovedBlocks << " blocks moved out of the way; " << report.LoweredSites.size() << " stubs of other patches keep rsp lowered) in " << label << '\n'; message(text.str()); }
    for (auto& site : trampolines)
        if (std::find(report.LoweredSites.begin(), report.LoweredSites.end(), site.Address) != report.LoweredSites.end()) Codegen::LowerRspAroundStub(site);
    trampolines.insert(trampolines.end(), std::make_move_iterator(framed.begin()), std::make_move_iterator(framed.end()));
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
