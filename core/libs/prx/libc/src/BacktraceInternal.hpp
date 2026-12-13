#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace LibcBacktrace {

struct Frame {
    std::uint32_t offset;
    std::string module;
};

std::vector<Frame> CaptureFrames(int limit, const void* caller);

}
