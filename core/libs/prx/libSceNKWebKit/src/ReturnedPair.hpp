#pragma once

#include <cstdint>

namespace NKWebKit::WebCoreAbi {

struct ReturnedPair {
    std::uint64_t first;
    std::uint64_t second;
};

static_assert(sizeof(ReturnedPair) == 16);

}  // namespace NKWebKit::WebCoreAbi
