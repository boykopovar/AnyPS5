#include <relinker/analysis/UnusedNidFilter.hpp>
#include <relinker/analysis/UnusedNidFilter/IEntryPointCollector.hpp>
#include <relinker/analysis/UnusedNidFilter/IControlFlowGraph.hpp>
#include <relinker/analysis/UnusedNidFilter/IGotAccessIndex.hpp>
#include <relinker/analysis/UnusedNidFilter/IRelativeRelocationIndex.hpp>
#include <relinker/analysis/UnusedNidFilter/EhFrameReader.hpp>
#include <relinker/parsing/ElfReader.hpp>
#include <elfpatcher/general/ElfConstants.hpp>
#include <limits>

namespace Relinker {

namespace {

class MergedRelativeRelocationIndex : public UnusedNidFilter::IRelativeRelocationIndex {
public:
    MergedRelativeRelocationIndex(
        std::unique_ptr<UnusedNidFilter::IRelativeRelocationIndex> base,
        const std::map<VirtualAddress, VirtualAddress>& extra
    ) : _targets(base->SlotTargets()) {
        for (const auto& [slot, target] : extra) {
            if (slot > std::numeric_limits<VirtualAddress>::max() - 8)
                throw RelinkerException("Relocation target address overflow", slot);
            const auto [it, inserted] = _targets.emplace(slot, target);
            if (!inserted && it->second != target)
                throw RelinkerException("Conflicting relative relocation targets for slot", slot);
        }
    }

    std::optional<VirtualAddress> TargetOfSlot(VirtualAddress slotVaddr) const override {
        const auto it = _targets.find(slotVaddr);
        if (it == _targets.end()) return std::nullopt;
        return it->second;
    }

    std::vector<VirtualAddress> Targets() const override {
        std::vector<VirtualAddress> result;
        result.reserve(_targets.size());
        for (const auto& entry : _targets) result.push_back(entry.second);
        return result;
    }

    std::map<VirtualAddress, VirtualAddress> SlotTargets() const override {
        return _targets;
    }

private:
    std::map<VirtualAddress, VirtualAddress> _targets;
};

}

class CfgBackedNidFilter : public IUnusedNidFilter {
public:
    std::vector<NidReference> Filter(
        const std::vector<NidReference>& nidRefs,
        const std::vector<std::uint8_t>& elfBytes,
        const std::vector<std::uint8_t>& textSection,
        VirtualAddress textVAddr,
        const std::vector<VirtualAddress>& extraEntries,
        const std::map<VirtualAddress, VirtualAddress>& extraPointers
    ) override {
        if (textSection.empty()) throw RelinkerException("Cannot filter NIDs: text section is empty");
        if (textSection.size() > std::numeric_limits<VirtualAddress>::max() - textVAddr)
            throw RelinkerException("Cannot filter NIDs: text section range exceeds the address space");
        for (const auto& ref : nidRefs) {
            if (ref.RelocationAddress > std::numeric_limits<VirtualAddress>::max() - 8)
                throw RelinkerException("Cannot filter NIDs: relocation slot address overflow", ref.RelocationAddress);
        }

        auto relativeRelocations = UnusedNidFilter::BuildRelativeRelocationIndex(elfBytes);
        if (!extraPointers.empty())
            relativeRelocations = std::make_unique<MergedRelativeRelocationIndex>(std::move(relativeRelocations), extraPointers);
        auto collector = UnusedNidFilter::MakeEntryPointCollector();
        auto entries = collector->Collect(elfBytes, textVAddr, textSection.size(), *relativeRelocations);
        for (const auto entry : extraEntries)
            if (entry >= textVAddr && entry - textVAddr < textSection.size()) entries.push_back(entry);

        const ElfReader reader(elfBytes);
        const auto headers = reader.ReadProgramHeaders();
        std::set<VirtualAddress> importSlots;
        for (const auto& ref : nidRefs) importSlots.insert(ref.RelocationAddress);
        std::set<VirtualAddress> unwindTargets;
        for (const auto& function : UnusedNidFilter::ReadExceptionFunctions(elfBytes, headers, relativeRelocations->SlotTargets(), importSlots))
            unwindTargets.insert(function.ExtraTargets.begin(), function.ExtraTargets.end());
        for (const auto target : unwindTargets)
            if (target >= textVAddr && target - textVAddr < textSection.size()) entries.push_back(target);

        if (entries.empty()) throw RelinkerException("Cannot filter NIDs: no entry points found");

        VirtualAddress primary = entries[0];
        std::vector<VirtualAddress> extra(entries.begin() + 1, entries.end());

        std::vector<UnusedNidFilter::StrictDataRegion> data;
        for (const auto& segment : headers) {
            if (segment.Type != 1 || (segment.Flags & 1) != 0 || (segment.Flags & 6) == 0 || segment.FileSize == 0) continue;
            data.push_back({segment.MappedAddress, reader.ReadSegment(segment)});
        }

        std::vector<UnusedNidFilter::TlsImageRange> tlsImages;
        for (const auto& segment : headers) {
            if (segment.Type != Elfpatcher::PT_TLS) continue;
            if (segment.MemorySize > std::numeric_limits<VirtualAddress>::max() - segment.MappedAddress)
                throw RelinkerException("Cannot filter NIDs: PT_TLS segment address overflow", segment.MappedAddress);
            tlsImages.push_back({segment.MappedAddress, segment.MappedAddress + segment.MemorySize});
        }

        auto cfg = UnusedNidFilter::BuildAddressTakenControlFlowGraph(textSection, textVAddr, primary, extra, *relativeRelocations, data);
        auto index = UnusedNidFilter::BuildGotAccessIndex(*cfg, textSection, textVAddr, tlsImages, true);

        std::vector<NidReference> result;
        for (const auto& ref : nidRefs)
            if (ref.RelocationTypeValue != Elfpatcher::R_X86_64_GLOB_DAT || unwindTargets.contains(ref.RelocationAddress)
                || index->IsGotSlotAccessed(ref.RelocationAddress))
                result.push_back(ref);
        return result;
    }
};

std::shared_ptr<IUnusedNidFilter> MakeUnusedNidFilter() {
    return std::make_shared<CfgBackedNidFilter>();
}

}
