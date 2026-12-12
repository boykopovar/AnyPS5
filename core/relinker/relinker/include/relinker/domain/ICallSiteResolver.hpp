#ifndef RELINKER_DOMAIN_ICALLSITERESOLVER_HPP
#define RELINKER_DOMAIN_ICALLSITERESOLVER_HPP

#include <relinker/domain/Types.hpp>
#include <vector>

namespace Relinker {

struct CallSiteTargetRange {
    VirtualAddress Address = 0;
    ByteCount Size = 0;
};

class ICallSiteResolver {
public:
    virtual ~ICallSiteResolver() = default;

    virtual std::vector<FileByteOffset> ResolveCallSites(
        const std::vector<std::uint8_t>& textSection,
        FileByteOffset textSectionVAddr,
        VirtualAddress targetGotOrPltAddress,
        ByteCount targetGotOrPltSize,
        const std::vector<CodeRange>& unwindRanges = {}
    ) = 0;

    virtual std::vector<std::vector<FileByteOffset>> ResolveCallSitesBatch(
        const std::vector<std::uint8_t>& textSection,
        const FileByteOffset textSectionVAddr,
        const std::vector<CallSiteTargetRange>& targets,
        const std::vector<CodeRange>& unwindRanges = {}
    ) {
        std::vector<std::vector<FileByteOffset>> results;
        results.reserve(targets.size());
        for (const auto& target : targets) {
            results.push_back(ResolveCallSites(textSection, textSectionVAddr, target.Address, target.Size, unwindRanges));
        }
        return results;
    }
};

}

#endif
