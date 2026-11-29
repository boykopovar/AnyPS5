#include <atomic>
#include <cstdint>

extern "C" __attribute__((visibility("default"))) void LateGuestSpin(std::atomic<std::uint64_t>* progress, const std::atomic<bool>* stop) {
    while (!stop->load()) progress->fetch_add(1);
}
