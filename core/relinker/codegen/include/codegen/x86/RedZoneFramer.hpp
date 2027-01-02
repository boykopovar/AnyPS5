#ifndef CODEGEN_X86_REDZONEFRAMER_HPP
#define CODEGEN_X86_REDZONEFRAMER_HPP

#include <codegen/CodegenTypes.hpp>
#include <domain/Types.hpp>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace Codegen {

struct RedZoneFunction {
    std::uint64_t Begin = 0;
    std::uint64_t End = 0;
};

struct RedZoneFrameReport {
    std::size_t Functions = 0;
    std::size_t RedZoneFunctions = 0;
    std::size_t Framed = 0;
    std::size_t FramedByCall = 0;
    std::size_t FramedWithoutFramePointer = 0;
    std::size_t Exits = 0;
    std::size_t WidenedPrologues = 0;
    std::size_t WidenedExits = 0;
    std::size_t WidenedOperands = 0;
    std::size_t MovedOperands = 0;
    std::size_t OperandStubs = 0;
    std::size_t StubbedOperands = 0;
    std::size_t Relocated = 0;
    std::size_t RelocatedOperands = 0;
    std::size_t OutOfRange = 0;
    std::size_t Guarded = 0;
    std::size_t GuardStubs = 0;
    std::size_t GuardedStores = 0;
    std::size_t ResolvedJumpTables = 0;
    std::size_t IslandStubs = 0;
    std::size_t MovedBlocks = 0;
    std::vector<Domain::VirtualAddress> LoweredSites;
    std::map<std::string, std::size_t> Skipped;
    std::map<std::string, std::size_t> NotRelocated;
};

struct RedZoneStoreGuards {
    std::vector<Domain::ProgramHeader> TableSegments;
};

struct RedZoneDisplacement {
    Domain::FileByteOffset Offset;
    Domain::VirtualAddress Address;
    std::vector<std::uint8_t> Bytes;
};

bool StubKeepsRedZone(const TrampolineSite& site);
bool StubStoresBelowRedZone(const TrampolineSite& site, std::int64_t loweredByLeaf);
void LowerRspAroundStub(TrampolineSite& site);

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
    const RedZoneStoreGuards* storeGuards = nullptr
);

}

#endif
