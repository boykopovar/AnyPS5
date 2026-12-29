#ifndef RELINKER_PIPELINE_REDZONEFRAMING_HPP
#define RELINKER_PIPELINE_REDZONEFRAMING_HPP

#include <codegen/CodegenTypes.hpp>
#include <codegen/x86/RedZoneFramer.hpp>
#include <domain/Types.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace Relinker {

struct RedZoneAddressRange {
    std::uint64_t Begin = 0;
    std::uint64_t End = 0;
};

struct RedZoneRvaRange {
    std::uint32_t Begin = 0;
    std::uint32_t End = 0;
};

struct RedZoneCoverage {
    std::uint64_t Leaves = 0;
    std::uint64_t Unframed = 0;
    std::uint64_t ImagesWithoutBounds = 0;
    std::size_t GuestModules = 0;
    std::size_t UnmarkedGuestModules = 0;

    bool Complete() const { return Unframed == 0 && ImagesWithoutBounds == 0; }
};

struct RedZoneImageSummary {
    bool Framed = false;
    bool HasBounds = true;
    std::size_t Skipped = 0;
    std::size_t Unexamined = 0;
    std::size_t SplitFunctions = 0;
    std::vector<RedZoneAddressRange> Unframed;
};

inline constexpr std::size_t RedZoneMarkOffset = 0x28;
inline constexpr std::array<std::uint8_t, 8> RedZoneMark = {'A', 'P', 'S', '5', 'R', 'Z', '0', '1'};
inline constexpr std::array<std::uint8_t, 8> RedZoneRangesMark = {'A', 'P', 'S', '5', 'R', 'Z', '0', '2'};
inline constexpr std::size_t RedZoneTableRvaOffset = 0x30;
inline constexpr std::size_t RedZoneTableCountOffset = 0x34;
inline constexpr std::size_t RedZoneTableEntryBytes = 8;

std::vector<Codegen::RedZoneDisplacement> FrameImageRedZone(std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const std::vector<Domain::CodeRange>& tables, std::vector<Codegen::TrampolineSite>& trampolines, RedZoneCoverage& coverage, const std::function<void(std::string_view)>& message, const std::string& label, bool required = false, const std::vector<std::uint8_t>& relaData = {}, RedZoneImageSummary* summary = nullptr);

std::vector<std::uint8_t> RedZoneCoverageRecord(const RedZoneCoverage& coverage);
bool RedZoneFramingComplete(const RedZoneImageSummary& result);
std::vector<RedZoneAddressRange> RedZoneUnframedRanges(const std::vector<Codegen::RedZoneUnframed>& unframed);
std::optional<std::vector<RedZoneRvaRange>> RedZoneRvaRanges(const std::vector<std::uint8_t>& bytes, const std::vector<Domain::ProgramHeader>& headers, const std::vector<RedZoneAddressRange>& unframed);
bool MarkRedZoneFramed(std::vector<std::uint8_t>& image, const std::vector<RedZoneRvaRange>& unframed = {});

}

#endif
