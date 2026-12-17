#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace Relinker {

class SelfReader {
public:
    static bool IsSelf(std::span<const std::uint8_t> data);
    static std::vector<std::uint8_t> Unwrap(std::span<const std::uint8_t> data, std::size_t limit = SIZE_MAX);
};

}
