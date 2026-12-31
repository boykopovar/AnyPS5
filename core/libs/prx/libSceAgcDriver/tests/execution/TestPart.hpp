#pragma once

#include <charconv>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

struct TestPart {
    std::uint32_t index = 0;
    std::uint32_t count = 1;
    bool Holds(std::size_t item) const { return item % count == index; }
};

inline TestPart ParseTestPart(std::string_view value) {
    TestPart part;
    const auto end = value.data() + value.size();
    const auto index = std::from_chars(value.data(), end, part.index);
    if (index.ec == std::errc{} && index.ptr != end && *index.ptr == '/') {
        const auto count = std::from_chars(index.ptr + 1, end, part.count);
        if (count.ec == std::errc{} && count.ptr == end && part.index < part.count) return part;
    }
    throw std::invalid_argument("the part must be K/N with K < N, not " + std::string(value));
}
