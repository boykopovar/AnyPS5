#pragma once

#include "general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>

struct LibcxxStreamPosition {
    std::uint8_t state[128];
    std::int64_t offset;
};

static_assert(sizeof(LibcxxStreamPosition) == 136);
static_assert(offsetof(LibcxxStreamPosition, offset) == 128);

extern "C" {

LibcxxStreamPosition APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekoffExNS_8ios_base7seekdirEj_nid_postfix(
    void* self, std::int64_t offset, std::int32_t direction, std::uint32_t mode);
LibcxxStreamPosition APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE7seekposENS_4fposI11__mbstate_tEEj_nid_postfix(
    void* self, LibcxxStreamPosition position, std::uint32_t mode);

LibcxxStreamPosition APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE10pubseekoffExNS_8ios_base7seekdirEj_nid_postfix(
    void* self, std::int64_t offset, std::int32_t direction, std::uint32_t mode);
LibcxxStreamPosition APS5_VABI _ZNSt3__115basic_streambufIcNS_11char_traitsIcEEE10pubseekposENS_4fposI11__mbstate_tEEj_nid_postfix(
    void* self, LibcxxStreamPosition position, std::uint32_t mode);

}
