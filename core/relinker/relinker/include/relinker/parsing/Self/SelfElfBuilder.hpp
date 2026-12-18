#pragma once

#include <relinker/parsing/Self/SelfTypes.hpp>

namespace Relinker::Self {

std::vector<std::uint8_t> BuildSelfElf(Bytes data, const Image& image, std::size_t limit);

}
