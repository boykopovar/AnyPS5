#include <relinker/parsing/Self/SelfReader.hpp>
#include <relinker/parsing/Self/SelfParser.hpp>
#include <relinker/parsing/Self/SelfSegmentLayout.hpp>
#include <relinker/parsing/Self/SelfElfBuilder.hpp>

namespace Relinker {

bool SelfReader::IsSelf(Self::Bytes data) {
    return Self::IsSelf(data);
}

std::size_t SelfReader::Measure(Self::Bytes data) {
    auto image = Self::ParseSelf(data);
    Self::PlaceSelfSegments(data, image);
    return Self::BuildSelfElf(data, image, SIZE_MAX, nullptr);
}

std::vector<std::uint8_t> SelfReader::Unwrap(Self::Bytes data, std::size_t limit) {
    auto image = Self::ParseSelf(data);
    Self::PlaceSelfSegments(data, image);
    std::vector<std::uint8_t> output;
    Self::BuildSelfElf(data, image, limit, &output);
    return output;
}

}
