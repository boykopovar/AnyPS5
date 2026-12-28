#include <atomic>

extern "C" __declspec(dllexport) void SpinUntil(std::atomic<int>* entered, const std::atomic<int>* stop) {
    *entered = 1;
    while (*stop == 0) {}
}
