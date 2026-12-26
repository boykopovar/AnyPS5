#include "prx/libc/include/LibcxxStreamPosition.hpp"
#include <algorithm>
#include <array>
#include <iterator>
#include <limits>

namespace {

bool IsFailedPosition(const LibcxxStreamPosition& position) {
    return position.offset == -1 && std::ranges::all_of(position.state, [](auto byte) { return byte == 0; });
}

struct PositionVtable {
    std::array<std::uintptr_t, 4> beforeSeek{};
    decltype(&_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix) seekOffset{};
    decltype(&_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix) seekPosition{};
};

static_assert(offsetof(PositionVtable, seekOffset) == 0x20);
static_assert(offsetof(PositionVtable, seekPosition) == 0x28);

struct PositionFixture {
    const PositionVtable* vtable;
    std::int64_t offset{};
    std::int32_t direction{};
    std::uint32_t mode{};
    LibcxxStreamPosition input{};
    LibcxxStreamPosition result{};
    unsigned seekOffsetCalls{};
    unsigned seekPositionCalls{};
};

LibcxxStreamPosition MakePosition(std::int64_t offset, std::uint8_t seed) {
    LibcxxStreamPosition position{};
    position.offset = offset;
    for (std::size_t i = 0; i < std::size(position.state); ++i) {
        position.state[i] = static_cast<std::uint8_t>(seed + i * 37);
    }
    return position;
}

bool SamePosition(const LibcxxStreamPosition& a, const LibcxxStreamPosition& b) {
    return a.offset == b.offset && std::ranges::equal(a.state, b.state);
}

LibcxxStreamPosition APS5_VABI CaptureSeekOffset(void* self, std::int64_t offset, std::int32_t direction, std::uint32_t mode) {
    auto& fixture = *static_cast<PositionFixture*>(self);
    fixture.offset = offset;
    fixture.direction = direction;
    fixture.mode = mode;
    ++fixture.seekOffsetCalls;
    return fixture.result;
}

LibcxxStreamPosition APS5_VABI CaptureSeekPosition(void* self, LibcxxStreamPosition position, std::uint32_t mode) {
    auto& fixture = *static_cast<PositionFixture*>(self);
    fixture.input = position;
    fixture.mode = mode;
    ++fixture.seekPositionCalls;
    return fixture.result;
}

bool TestPublicPositioning() {
    const PositionVtable derived{{}, CaptureSeekOffset, CaptureSeekPosition};
    PositionFixture fixture{&derived};

    constexpr std::int64_t offset = -0x120000000LL;
    constexpr std::int32_t direction = 2;
    constexpr std::uint32_t mode = 0x18;
    fixture.result = MakePosition(0x230000000LL, 0x27);
    const auto offsetResult = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE10pubseekoffExNS_8ios_base7seekdirEj_nid_postfix(&fixture, offset, direction, mode);
    if (!SamePosition(offsetResult, fixture.result) || fixture.offset != offset || fixture.direction != direction ||
        fixture.mode != mode || fixture.seekOffsetCalls != 1 || fixture.seekPositionCalls != 0) {
        return false;
    }

    const auto position = MakePosition(0x340000000LL, 0x79);
    fixture.result = MakePosition(-1, 0x42);
    const auto positionResult = _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE10pubseekposENS_4fposI11__mbstate_tEEj_nid_postfix(&fixture, position, 8);
    if (!SamePosition(positionResult, fixture.result) || !SamePosition(fixture.input, position) ||
        fixture.mode != 8 || fixture.seekOffsetCalls != 1 || fixture.seekPositionCalls != 1) {
        return false;
    }

    const PositionVtable base{{}, _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix, _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix};
    fixture.vtable = &base;
    return IsFailedPosition(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE10pubseekoffExNS_8ios_base7seekdirEj_nid_postfix(&fixture, offset, direction, mode)) &&
        IsFailedPosition(_ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE10pubseekposENS_4fposI11__mbstate_tEEj_nid_postfix(&fixture, position, mode));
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
    return buffer == original && TestPublicPositioning() ? 0 : 1;
}
