#ifndef RELINKER_ANALYSIS_REFERENCEDTAIL_HPP
#define RELINKER_ANALYSIS_REFERENCEDTAIL_HPP

#include <domain/IProgress.hpp>
#include <relinker/domain/ISyscallScanner.hpp>
#include <relinker/domain/RelinkResult.hpp>
#include <optional>
#include <string_view>
#include <vector>

namespace Relinker {

struct ReferencedTail {
    std::vector<RelinkPatch> Patches;
    std::vector<VirtualAddress> Continuations;
    bool Routed = false;
};

ReferencedTail ScanReferencedTail(ISyscallScanner& scanner, Domain::IProgress& progress, const std::vector<std::uint8_t>& bytes, const std::vector<ProgramHeader>& headers, std::string_view input, std::optional<VirtualAddress> pathconfSlot);

}

#endif
