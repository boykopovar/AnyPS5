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
static_assert(std::is_same_v<decltype(&_ZN3WTF6String6numberEd), String (APS5_VABI*)(double)>);

void Check(double value, std::string_view expected, std::source_location location = std::source_location::current()) {
    const String result = _ZN3WTF6String6numberEd(value);
    if (!result.impl || !(result.impl->hashAndFlags & 4) ||
        std::string_view(static_cast<const char*>(result.impl->data), result.impl->length) != expected) {
        std::fprintf(stderr, "WtfStringNumberDouble failed at line %u\n", location.line());
        std::abort();
    }
    const unsigned references = result.impl->refCount;
    const String copied(result);
    if (copied.impl != result.impl || copied.impl->refCount != references + 2) std::abort();
}

}

int main() {
    Check(0.0, "0");
    Check(-0.0, "0");
    Check(0.1, "0.1");
    Check(1.0000000000000002, "1.0000000000000002");
    Check(1e-6, "0.000001");
    Check(1e-7, "1e-7");
    Check(1e20, "100000000000000000000");
    Check(1e21, "1e+21");
    Check(std::numeric_limits<double>::denorm_min(), "5e-324");
    Check(std::numeric_limits<double>::min(), "2.2250738585072014e-308");
    Check(std::numeric_limits<double>::max(), "1.7976931348623157e+308");
    Check(std::numeric_limits<double>::infinity(), "Infinity");
    Check(-std::numeric_limits<double>::infinity(), "-Infinity");
    Check(std::numeric_limits<double>::quiet_NaN(), "NaN");
}
