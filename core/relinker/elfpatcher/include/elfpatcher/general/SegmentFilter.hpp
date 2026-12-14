#ifndef ELFPATCHER_FILTERING_SEGMENTFILTER_HPP
#define ELFPATCHER_FILTERING_SEGMENTFILTER_HPP

#include <elfpatcher/general/ISegmentFilter.hpp>
#include <utility>
#include <vector>

namespace Elfpatcher {

class SegmentFilter : public ISegmentFilter {
public:
    explicit SegmentFilter(bool lazyBinding = false, std::vector<std::uint64_t> jumpSlotOffsets = {})
        : _lazyBinding(lazyBinding), jumpSlotOffsets(std::move(jumpSlotOffsets)) {}
    bool ShouldSkip(const Domain::ProgramHeader& ph) const override;

private:
    bool _lazyBinding;
    std::vector<std::uint64_t> jumpSlotOffsets;
    [[nodiscard]] bool _isSceSpecificSegment(std::uint32_t type) const;
};

}

#endif
