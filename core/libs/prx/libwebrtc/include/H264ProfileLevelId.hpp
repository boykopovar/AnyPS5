#pragma once

#include <cstddef>
#include <cstdint>

struct WebRtcH264ProfileLevelId {
    std::int32_t profile;
    std::int32_t level;
};

static_assert(sizeof(WebRtcH264ProfileLevelId) == 8);
static_assert(offsetof(WebRtcH264ProfileLevelId, level) == 4);
