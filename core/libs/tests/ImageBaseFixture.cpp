extern "C" __declspec(dllexport) void SpinUntil(volatile int* entered, const volatile int* stop) {
    *entered = 1;
    while (*stop == 0) {}
}
