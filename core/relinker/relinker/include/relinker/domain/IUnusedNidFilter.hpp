#ifndef RELINKER_DOMAIN_IUNUSEDNIDFILTER_HPP
#define RELINKER_DOMAIN_IUNUSEDNIDFILTER_HPP

#include <relinker/domain/Types.hpp>
#include <map>
#include <vector>
#include <string>

namespace Relinker {

class IUnusedNidFilter {
public:
    virtual ~IUnusedNidFilter() = default;
    virtual std::vector<NidReference> Filter(
        const std::vector<NidReference>& nidRefs,
        const std::vector<std::uint8_t>& elfBytes,
        const std::vector<std::uint8_t>& textSection,
        VirtualAddress textVAddr,
        const std::vector<VirtualAddress>& extraEntries = {},
        const std::map<VirtualAddress, VirtualAddress>& extraPointers = {}
    ) = 0;
};

}

#endif
