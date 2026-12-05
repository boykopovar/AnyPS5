#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <string>

using NKWebKit::WtfAbi::String;

namespace {

void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WTF string number check failed at line %d\n", line);
        std::abort();
    }
}

#define Require(value) Check((value), __LINE__)

constexpr unsigned KeepTrailingZeros = 0;
constexpr unsigned TruncateTrailingZeros = 1;

std::string Text(const String& string) {
    if (!string.impl) return {};
    const auto* impl = string.impl;
    if (!impl->length) return {};
    Require((impl->hashAndFlags & 4u) != 0);
    return {static_cast<const char*>(impl->data), impl->length};
}

std::string Number(double value) {
    return Text(_ZN3WTF6String6numberEd(value));
}

std::string Number(float value) {
    return Text(_ZN3WTF6String6numberEf(value));
}

std::string Precision(double value, unsigned precision, unsigned policy = KeepTrailingZeros) {
    return Text(_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(value, precision, policy));
}

std::string Precision(float value, unsigned precision, unsigned policy = KeepTrailingZeros) {
    return Text(_ZN3WTF6String28numberToStringFixedPrecisionEfjNS_29TrailingZerosTruncatingPolicyE(value, precision, policy));
}

std::string Fixed(double value, unsigned decimalPlaces) {
    return Text(_ZN3WTF6String24numberToStringFixedWidthEdj(value, decimalPlaces));
}

}  // namespace

int main() {
    Require(Number(0.0) == "0");
    Require(Number(-0.0) == "0");
    Require(Number(1.0) == "1");
    Require(Number(-1.5) == "-1.5");
    Require(Number(0.1) == "0.1");
    Require(Number(0.1 + 0.2) == "0.30000000000000004");
    Require(Number(123456789012345680000.0) == "123456789012345680000");
    Require(Number(1e21) == "1e+21");
    Require(Number(1.5e300) == "1.5e+300");
    Require(Number(0.000001) == "0.000001");
    Require(Number(0.0000001) == "1e-7");
    Require(Number(1.2345e-7) == "1.2345e-7");
    Require(Number(5e-324) == "5e-324");
    Require(Number(std::numeric_limits<double>::max()) == "1.7976931348623157e+308");
    Require(Number(std::numeric_limits<double>::infinity()) == "Infinity");
    Require(Number(-std::numeric_limits<double>::infinity()) == "-Infinity");
    Require(Number(std::numeric_limits<double>::quiet_NaN()) == "NaN");

    Require(Number(0.1f) == "0.1");
    Require(Number(1.0f / 3.0f) == "0.33333334");
    Require(Number(16777216.0f) == "16777216");
    Require(Number(-0.0f) == "0");
    Require(Number(1e-7f) == "1e-7");
    Require(Number(std::numeric_limits<float>::infinity()) == "Infinity");

    Require(Precision(0.0, 3) == "0.00");
    Require(Precision(-0.0, 1) == "0");
    Require(Precision(1.0, 1) == "1");
    Require(Precision(123.456, 4) == "123.5");
    Require(Precision(123.456, 2) == "1.2e+2");
    Require(Precision(123.0, 3) == "123");
    Require(Precision(2.5, 1) == "3");
    Require(Precision(0.125, 2) == "0.13");
    Require(Precision(-0.125, 2) == "-0.13");
    Require(Precision(9.99, 2) == "10");
    Require(Precision(99.99, 3) == "100");
    Require(Precision(999.9, 3) == "1.00e+3");
    Require(Precision(0.000001234, 3) == "0.00000123");
    Require(Precision(0.0000001234, 3) == "1.23e-7");
    Require(Precision(1.5, 6) == "1.50000");
    Require(Precision(1.5, 6, TruncateTrailingZeros) == "1.5");
    Require(Precision(2.0, 6, TruncateTrailingZeros) == "2");
    Require(Precision(1.0e-7, 6, TruncateTrailingZeros) == "1e-7");
    Require(Precision(1.5e-7, 6, TruncateTrailingZeros) == "1.5e-7");
    Require(Precision(120.0, 2, TruncateTrailingZeros) == "1.2e+2");
    Require(Precision(0.1f, 6) == "0.100000");
    Require(Precision(0.1f, 9) == "0.100000001");
    Require(Precision(1.0 / 3.0, 100).size() == 102);
    Require(Precision(1.0, 0).empty());
    Require(Precision(1.0, 101).empty());
    Require(Precision(std::numeric_limits<double>::infinity(), 0) == "Infinity");
    Require(Precision(std::numeric_limits<double>::quiet_NaN(), 5) == "NaN");

    Require(Fixed(0.0, 0) == "0");
    Require(Fixed(1.005, 2) == "1.00");
    Require(Fixed(2.5, 0) == "3");
    Require(Fixed(-1.25, 1) == "-1.3");
    Require(Fixed(123.456, 2) == "123.46");
    Require(Fixed(0.000001, 7) == "0.0000010");
    Require(Fixed(1e20, 1) == "100000000000000000000.0");
    Require(Fixed(1e21, 2).empty());
    Require(Fixed(1.0, 101).empty());
    Require(Fixed(std::numeric_limits<double>::infinity(), 2) == "Infinity");

    std::puts("WTF string number tests passed");
    return 0;
}
