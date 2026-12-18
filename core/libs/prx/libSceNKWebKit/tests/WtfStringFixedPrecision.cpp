#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>

namespace {

using NKWebKit::WtfAbi::String;

static_assert(!std::is_trivially_destructible_v<String>);
static_assert(std::is_same_v<decltype(&_ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE), String (APS5_VABI*)(double, unsigned, std::int32_t)>);

void Check(double value, unsigned precision, std::int32_t trailingZerosPolicy, std::string_view expected, std::source_location location = std::source_location::current()) {
    const String result = _ZN3WTF6String28numberToStringFixedPrecisionEdjNS_29TrailingZerosTruncatingPolicyE(value, precision, trailingZerosPolicy);
    if (!result.impl || !(result.impl->hashAndFlags & 4) ||
        std::string_view(static_cast<const char*>(result.impl->data), result.impl->length) != expected) {
        std::fprintf(stderr, "WtfStringFixedPrecision failed at line %u\n", location.line());
        std::abort();
    }
    const unsigned references = result.impl->refCount;
    const String copied(result);
    if (copied.impl != result.impl || copied.impl->refCount != references + 2) std::abort();
}

}

int main() {
    Check(1.25, 4, 0, "1.250");
    Check(1.25, 4, 1, "1.25");
    Check(1.25, 4, 2, "1.250");
    Check(0.0, 3, 0, "0.00");
    Check(-0.0, 3, 1, "0");
    Check(-1.25, 2, 0, "-1.3");
    Check(9.999, 3, 0, "10.0");
    Check(1e-6, 3, 0, "0.00000100");
    Check(1e-7, 3, 0, "1.00e-7");
    Check(1e-8, 3, 0, "1.00e-8");
    Check(1e5, 3, 0, "1.00e+5");
    Check(1e5, 3, 1, "1e+5");
    Check(1.0, 0, 0, "");
    Check(1.0, 100, 0, "1." + std::string(99, '0'));
    Check(1.0, 101, 0, "");
    Check(1.0, 120, 1, "");
    Check(1.0, 121, 1, "");
    Check(1.0, std::numeric_limits<unsigned>::max(), 1, "");
    Check(std::numeric_limits<double>::infinity(), 3, 0, "Infinity");
    Check(std::numeric_limits<double>::quiet_NaN(), 3, 1, "NaN");
    Check(std::numeric_limits<double>::infinity(), 101, 0, "Infinity");
    Check(std::numeric_limits<double>::quiet_NaN(), 120, 1, "NaN");
}
