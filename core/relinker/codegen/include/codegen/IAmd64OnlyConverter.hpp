#ifndef CODEGEN_IAMD64ONLYCONVERTER_HPP
#define CODEGEN_IAMD64ONLYCONVERTER_HPP

#include <codegen/CodegenTypes.hpp>
#include <domain/Types.hpp>
#include <memory>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace Codegen {

class IAmd64OnlyConverter {
public:
    virtual ~IAmd64OnlyConverter() = default;

    [[nodiscard]] virtual ConvertResult Convert(std::vector<std::uint8_t> fileBytes, const std::vector<Domain::ProgramHeader>& segments, const std::vector<Domain::CodeRange>& dataRanges = {}, const std::vector<Domain::CodeRange>& unwindRanges = {}, const std::vector<Domain::CodeRange>& patchedRanges = {}) const = 0;
};

std::unique_ptr<IAmd64OnlyConverter> MakeAmd64OnlyConverter(Amd64OnlyTarget target = Amd64OnlyTarget::Intel, std::function<void(std::uint64_t, std::uint64_t)> progress = {}, bool keepSegmentAccesses = false, bool reportRosettaHostFeatures = false);

[[nodiscard]] std::string DescribeKept(const Amd64OnlySubstitutionReport& report, std::string_view module = {});

}

#endif
