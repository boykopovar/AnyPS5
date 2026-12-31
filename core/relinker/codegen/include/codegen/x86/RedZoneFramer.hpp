#ifndef CODEGEN_X86_REDZONEFRAMER_HPP
#define CODEGEN_X86_REDZONEFRAMER_HPP

#include <codegen/CodegenTypes.hpp>
#include <domain/Types.hpp>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Codegen {

struct RedZoneFunction {
    std::uint64_t Begin = 0;
    std::uint64_t End = 0;
};

struct RedZoneUnframed {
    std::uint64_t Begin = 0;
    std::uint64_t End = 0;
    std::string Reason;
    std::string FirstReason;
    std::optional<std::vector<RedZoneFunction>> Live;
};

struct RedZoneSiteEdit {
    std::size_t Site = 0;
    std::size_t BodyOffset = 0;
    std::vector<std::uint8_t> Bytes;
    std::size_t ReplacedLength = 0;
};

struct RedZoneFrameReport {
    std::size_t Functions = 0;
    std::size_t RedZoneFunctions = 0;
    std::size_t Framed = 0;
    std::size_t FramedByCall = 0;
    std::size_t FramedWithoutFramePointer = 0;
    std::size_t FramedWithCalls = 0;
    std::size_t Exits = 0;
    std::size_t WidenedPrologues = 0;
    std::size_t WidenedExits = 0;
    std::size_t WidenedOperands = 0;
    std::size_t MovedOperands = 0;
    std::size_t OperandStubs = 0;
    std::size_t StubbedOperands = 0;
    std::size_t Relocated = 0;
    std::size_t RelocatedCases = 0;
    std::size_t RelocatedOperands = 0;
    std::size_t OutOfRange = 0;
    std::size_t Guarded = 0;
    std::size_t GuardStubs = 0;
    std::size_t GuardedStores = 0;
    std::size_t ResolvedJumpTables = 0;
    std::size_t IslandStubs = 0;
    std::size_t MovedBlocks = 0;
    std::size_t EditedStubs = 0;
    std::size_t UncoveredRanges = 0;
    std::size_t UncoveredBytes = 0;
    std::size_t UncoveredPltRanges = 0;
    std::size_t UncoveredBelowRsp = 0;
    std::vector<std::uint64_t> UncoveredBelowRspAddresses;
    std::vector<RedZoneUnframed> Unframed;
    std::vector<RedZoneSiteEdit> SiteEdits;
    std::vector<Domain::VirtualAddress> LoweredSites;
    std::map<std::string, std::size_t> Skipped;
    std::map<std::string, std::size_t> NotRelocated;
};

struct RedZoneStoreGuards {
    std::vector<Domain::ProgramHeader> TableSegments;
};

struct RedZoneDisplacement {
    Domain::FileByteOffset Offset;
    std::vector<std::uint8_t> Bytes;
};

bool StubKeepsRedZone(const TrampolineSite& site);
void LowerRspAroundStub(TrampolineSite& site);
void ApplyRedZoneSiteEdits(std::vector<TrampolineSite>& sites, const std::vector<RedZoneSiteEdit>& edits);
std::vector<RedZoneFunction> SplitUncoveredCode(
    const std::vector<std::uint8_t>& fileBytes,
    const std::vector<Domain::ProgramHeader>& codeSegments,
    const std::vector<RedZoneFunction>& functions,
    const std::vector<Domain::CodeRange>& data = {}
);

std::vector<TrampolineSite> FrameRedZoneFunctions(
    const std::vector<std::uint8_t>& fileBytes,
    const std::vector<Domain::ProgramHeader>& codeSegments,
    const std::vector<RedZoneFunction>& functions,
    const std::vector<TrampolineSite>& existing,
    RedZoneFrameReport& report,
    std::vector<RedZoneDisplacement>& displacements,
    const std::vector<Domain::CodeRange>& data = {},
    bool relocateRefused = false,
    const std::vector<Domain::ProgramHeader>& tableSegments = {},
    const RedZoneStoreGuards* storeGuards = nullptr,
    const std::map<std::uint64_t, std::uint64_t>& relativeAddends = {}
);

}

#endif
