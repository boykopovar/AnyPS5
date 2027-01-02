#include <cstdio>

#if defined(__x86_64__)
#define WITH_FUSED_MULTIPLY_ADD [[gnu::noinline, gnu::target("fma")]]
#else
#define WITH_FUSED_MULTIPLY_ADD [[gnu::noinline]]
#endif

namespace {

template <typename Float>
WITH_FUSED_MULTIPLY_ADD Float MultiplyAdd(Float first, Float second, Float third) {
    return first * second + third;
}

template <typename Float>
WITH_FUSED_MULTIPLY_ADD Float MultiplyThenAdd(Float first, Float second, Float third) {
    const auto product = first * second;
    return product + third;
}

template <typename Float>
bool RoundsTwice(const char* type, Float step) {
    volatile Float factor = Float{1} + step;
    volatile Float negated = -(Float{1} + step * 2);
    const Float together = MultiplyAdd<Float>(factor, factor, negated);
    const Float apart = MultiplyThenAdd<Float>(factor, factor, negated);
    if (together == 0 && apart == 0) return true;
    std::fprintf(stderr, "a * b + c in %s was computed with one rounding: %a in one expression, %a in two, instead of 0\n", type, static_cast<double>(together), static_cast<double>(apart));
    return false;
}

}

int main() {
#if defined(__x86_64__)
    if (!__builtin_cpu_supports("fma")) {
        std::puts("this CPU has no fused multiply-add");
        return 77;
    }
#endif
    const bool single = RoundsTwice("float", 0x1p-12f);
    const bool twice = RoundsTwice("double", 0x1p-27);
    return single && twice ? 0 : 1;
}
