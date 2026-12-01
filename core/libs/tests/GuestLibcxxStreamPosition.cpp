#include "prx/libc/include/LibcxxStreamPosition.hpp"
#include <algorithm>
#include <array>
#include <limits>

namespace {

bool IsFailedPosition(const LibcxxStreamPosition& position) {
    return position.offset == -1 && std::ranges::all_of(position.state, [](auto byte) { return byte == 0; });
}

}

int main() {
    std::array<std::uint64_t, 16> buffer{};
    buffer.fill(0x12345678);
    const auto original = buffer;
    LibcxxStreamPosition input{};
    std::ranges::fill(input.state, 0x7d);
    input.offset = 345;
    for (auto mode : {0u, 1u, 3u, 0xffffffffu}) {
        for (auto direction : {0, 1, 2}) {
            for (auto offset : {std::numeric_limits<std::int64_t>::min(), std::int64_t{0}, std::numeric_limits<std::int64_t>::max()}) {
                if (!IsFailedPosition(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix(
                        buffer.data(), offset, direction, mode))) return 1;
            }
        }
        if (!IsFailedPosition(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix(
                buffer.data(), input, mode))) return 1;
    }
    return buffer == original ? 0 : 1;
}
