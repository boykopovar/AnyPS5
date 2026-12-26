#include "prx/libScePad/include/PadAudioHapticQueue.hpp"

#include <array>
#include <cstdio>
#include <cstdlib>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "Pad haptic queue: %s\n", message);
        std::abort();
    }
}

void TestSourcesRemainIndependent() {
    constexpr std::uint64_t capacity = PadAudioHapticQueue::MaxBlocksPerSource;
    PadAudioHapticQueue queue;
    for (std::uint64_t index = 0; index <= capacity; ++index) {
        const std::uint8_t large = index == 1 ? 20 : (index == capacity ? 33 : 10);
        const std::uint8_t small = index == 1 ? 70 : (index == capacity ? 77 : 11);
        queue.Queue(1, index, index + 1, large, small);
    }
    queue.Queue(2, 0, capacity * 2, 5, 6);
    Require(queue.Read(0) == std::array<std::uint8_t, 2>{5, 6}, "inactive source does not contribute early");
    Require(queue.Read(1) == std::array<std::uint8_t, 2>{20, 70}, "active sources combine by channel maximum");
    Require(queue.Read(capacity) == std::array<std::uint8_t, 2>{33, 77}, "last retained source interval still plays");
}

}

int main() {
    TestSourcesRemainIndependent();
    return 0;
}
