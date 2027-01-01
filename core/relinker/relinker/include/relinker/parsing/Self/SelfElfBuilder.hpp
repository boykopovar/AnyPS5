#pragma once

#include <relinker/parsing/Self/SelfTypes.hpp>

namespace Relinker::Self {

std::size_t BuildSelfElf(Bytes data, const Image& image, std::size_t limit, std::vector<std::uint8_t>* result);

}
