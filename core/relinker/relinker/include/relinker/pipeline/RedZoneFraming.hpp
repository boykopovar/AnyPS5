#ifndef RELINKER_PIPELINE_REDZONEFRAMING_HPP
#define RELINKER_PIPELINE_REDZONEFRAMING_HPP

#include <codegen/CodegenTypes.hpp>
#include <domain/Types.hpp>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Relinker {

struct RedZoneCoverage {
    std::uint64_t Leaves = 0;
    std::uint64_t Unframed = 0;
    std::uint64_t ImagesWithoutBounds = 0;

    bool Complete() const { return Unframed == 0 && ImagesWithoutBounds == 0; }
};

void FrameImageRedZone(const std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const std::vector<Domain::CodeRange>& tables, std::vector<Codegen::TrampolineSite>& trampolines, RedZoneCoverage& coverage, const std::function<void(std::string_view)>& message, const std::string& label, bool requiredBounds = false, bool requiredDecode = false);

std::vector<std::uint8_t> RedZoneCoverageRecord(const RedZoneCoverage& coverage);

}

#endif
