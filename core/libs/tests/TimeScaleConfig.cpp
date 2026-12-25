#include "prx/libkernel/Time/include/TimeScaleConfig.hpp"

#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string_view>

namespace {

void Require(bool condition, const char* message) {
    if (!condition) {
        std::fprintf(stderr, "%s\n", message);
        std::abort();
    }
}

void CheckValid(const char* input, double expected) {
    errno = EAGAIN;
    const auto parsed = KernelTime::ParseTimeScale(input);
    Require(errno == EAGAIN, "ParseTimeScale modified errno on valid input");
    Require(parsed.warning.empty(), "ParseTimeScale emitted a warning for valid input");
    Require(std::fabs(parsed.scale - expected) <= expected * 1e-12, "ParseTimeScale returned an unexpected value");
}

void CheckInvalid(const char* input) {
    errno = EINVAL;
    const auto parsed = KernelTime::ParseTimeScale(input);
    Require(errno == EINVAL, "ParseTimeScale modified errno on invalid input");
    Require(parsed.scale == KernelTime::DefaultTimeScale, "ParseTimeScale did not fall back to 1.0 on invalid input");
    Require(parsed.warning.find("APS5_TIME_SCALE") != std::string::npos, "ParseTimeScale warning omitted variable name");
    Require(parsed.warning.find("1e-6") != std::string::npos && parsed.warning.find("1e6") != std::string::npos,
            "ParseTimeScale warning omitted valid range");
}

}

int main() {
    CheckValid(nullptr, 1.0);
    CheckValid("", 1.0);
    CheckValid("1", 1.0);
    CheckValid("0.5", 0.5);
    CheckValid("2.25", 2.25);
    CheckValid("+0.25", 0.25);
    CheckValid("1e-6", 1.0e-6);
    CheckValid("1e6", 1.0e6);

    for (const char* bad : {
             "0",
             "-0.5",
             "-1",
             "inf",
             "+inf",
             "-inf",
             "infinity",
             "nan",
             "NaN",
             "1e999",
             "1e-999",
             "1e-300",
             "1e7",
             "1e-7",
             "abc",
             "2abc",
             "0.5ms",
             " 0.5",
             "0.5 ",
             "\t1",
         }) {
        CheckInvalid(bad);
    }

    return 0;
}
