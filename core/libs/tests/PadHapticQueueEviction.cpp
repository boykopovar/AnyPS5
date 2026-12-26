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
    PadAudioHapticQueue queue;
    queue.Queue(1, 1, 2, 20, 70);
    queue.Queue(2, 0, 10000, 5, 6);
    Require(queue.Read(0) == std::array<std::uint8_t, 2>{5, 6}, "inactive source does not contribute early");
    Require(queue.Read(1) == std::array<std::uint8_t, 2>{20, 70}, "active sources combine by channel maximum");
}

}

int main() {
    TestSourcesRemainIndependent();
    return 0;
}
