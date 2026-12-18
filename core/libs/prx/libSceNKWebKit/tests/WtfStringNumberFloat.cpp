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
static_assert(std::is_same_v<decltype(&_ZN3WTF6String6numberEf), String (APS5_VABI*)(float)>);

void Check(float value, std::string_view expected, std::source_location location = std::source_location::current()) {
    const String result = _ZN3WTF6String6numberEf(value);
    if (!result.impl || !(result.impl->hashAndFlags & 4) ||
        std::string_view(static_cast<const char*>(result.impl->data), result.impl->length) != expected) {
        std::fprintf(stderr, "WtfStringNumberFloat failed at line %u\n", location.line());
        std::abort();
    }
    const unsigned references = result.impl->refCount;
    const String copied(result);
    if (copied.impl != result.impl || copied.impl->refCount != references + 2) std::abort();
}

}

int main() {
    Check(0.0f, "0");
    Check(-0.0f, "0");
    Check(0.1f, "0.1");
    Check(1.0000001f, "1.0000001");
    Check(1e-6f, "0.000001");
    Check(1e-7f, "1e-7");
    Check(1e20f, "100000000000000000000");
    Check(1e21f, "1e+21");
    Check(std::numeric_limits<float>::denorm_min(), "1e-45");
    Check(std::numeric_limits<float>::min(), "1.1754944e-38");
    Check(std::numeric_limits<float>::max(), "3.4028235e+38");
    Check(std::numeric_limits<float>::infinity(), "Infinity");
    Check(-std::numeric_limits<float>::infinity(), "-Infinity");
    Check(std::numeric_limits<float>::quiet_NaN(), "NaN");
}
