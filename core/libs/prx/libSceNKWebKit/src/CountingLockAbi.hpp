#pragma once

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WtfAbi {

struct CountingLock {
    std::uint32_t word{0};
};

static_assert(sizeof(CountingLock) == 4);
static_assert(alignof(CountingLock) == 4);
static_assert(offsetof(CountingLock, word) == 0);

}  // namespace NKWebKit::WtfAbi
