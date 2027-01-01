#ifndef RELINKER_ANALYSIS_UNUSED_NID_FILTER_STRICTREACHABILITY_HPP
#define RELINKER_ANALYSIS_UNUSED_NID_FILTER_STRICTREACHABILITY_HPP

#include <relinker/domain/Types.hpp>
#include <map>
#include <set>
#include <span>

namespace Relinker::UnusedNidFilter {

struct StrictCodeRegion {
    VirtualAddress Begin;
    VirtualAddress End;
    std::vector<VirtualAddress> ExtraTargets;
};

struct StrictDataRegion {
    VirtualAddress Address;
    std::vector<std::uint8_t> Bytes;
};

struct TlsImageRange {
    VirtualAddress Begin;
    VirtualAddress End;
};

struct StrictReachabilityInput {
    std::vector<std::uint8_t> Text;
    VirtualAddress TextVaddr = 0;
    std::vector<VirtualAddress> Entries;
    std::map<VirtualAddress, VirtualAddress> Pointers;
    std::set<VirtualAddress> ImportSlots;
    std::vector<StrictCodeRegion> Functions;
    std::vector<StrictDataRegion> Data;
    std::vector<TlsImageRange> TlsImages;
    bool TlsModeled = false;
};

struct StrictReachabilityResult {
    std::set<VirtualAddress> ImportSlots;
    std::set<VirtualAddress> DirectImportSlots;
    std::size_t InstructionCount = 0;
    std::size_t IndirectTransfers = 0;
    std::size_t LiveRegions = 0;
    std::size_t TotalRegions = 0;
    std::size_t AddressTakenRoots = 0;
};

StrictReachabilityResult AnalyzeStrictReachability(const StrictReachabilityInput& input);

std::vector<VirtualAddress> ReadRelativeTableTargets(const std::vector<StrictDataRegion>& data, VirtualAddress base, VirtualAddress textVaddr, std::size_t textSize);

std::vector<VirtualAddress> ReadRelativeTableTargets(std::span<const std::uint8_t> text, VirtualAddress base, VirtualAddress textVaddr);

}

#endif
