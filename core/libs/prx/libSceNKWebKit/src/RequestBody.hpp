#pragma once

#include <cstdint>
#include <vector>

namespace NKWebKit {

struct RequestBody {
    std::vector<std::uint8_t> bytes;
};

}  // namespace NKWebKit
