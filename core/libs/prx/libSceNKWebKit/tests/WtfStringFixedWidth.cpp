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
static_assert(std::is_same_v<decltype(&_ZN3WTF6String24numberToStringFixedWidthEdj), String (APS5_VABI*)(double, unsigned)>);

void Check(double value, unsigned decimalPlaces, std::string_view expected, std::source_location location = std::source_location::current()) {
    const String result = _ZN3WTF6String24numberToStringFixedWidthEdj(value, decimalPlaces);
    if (!result.impl || !(result.impl->hashAndFlags & 4) ||
        std::string_view(static_cast<const char*>(result.impl->data), result.impl->length) != expected) {
        std::fprintf(stderr, "WtfStringFixedWidth failed at line %u\n", location.line());
        std::abort();
    }
    const unsigned references = result.impl->refCount;
    const String copied(result);
    if (copied.impl != result.impl || copied.impl->refCount != references + 2) std::abort();
}

}

int main() {
    Check(1.25, 1, "1.3");
    Check(-1.25, 1, "-1.3");
    Check(2.55, 1, "2.5");
    Check(9.999, 2, "10.00");
    Check(-0.0001, 2, "-0.00");
    Check(-0.0, 2, "0.00");
    Check(1.0, 0, "1");
    Check(0.0, 100, std::string("0.") + std::string(100, '0'));
    Check(1.0, 101, "");
    Check(1.0, std::numeric_limits<unsigned>::max(), "");
    Check(1e21, 2, "");
    Check(std::numeric_limits<double>::infinity(), 2, "Infinity");
    Check(-std::numeric_limits<double>::infinity(), 2, "-Infinity");
    Check(std::numeric_limits<double>::quiet_NaN(), 2, "NaN");
}
