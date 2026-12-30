#include <atomic>

extern "C" void SpinUntil(std::atomic<int>* entered, const std::atomic<int>* stop) {
    *entered = 1;
    while (*stop == 0) {}
}
