#include "prx/libSceNKWebKit/include/WebCoreExports.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libSceNKWebKit/tests/GuestPages.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <source_location>
#include <stdexcept>
#include <string_view>

namespace {

constexpr auto Map = _ZN7WebCore19makeMapBetweenRectsERKNS_9FloatRectES2_;
using Rect = std::array<float, 4>;
using Matrix = std::array<double, 6>;

struct Input {
    alignas(float) std::array<unsigned char, 20> bytes;

    Input(Rect rect, bool flags, unsigned char fill) {
        bytes.fill(fill);
        std::memcpy(bytes.data(), rect.data(), 8);
        if (flags) {
            bytes[8] = fill & 1;
            bytes[9] = 1 - bytes[8];
        }
        std::memcpy(bytes.data() + (flags ? 12 : 8), rect.data() + 2, 8);
    }

    const WebCore::FloatRect* Get() const { return reinterpret_cast<const WebCore::FloatRect*>(bytes.data()); }
};

void Expect(const WebCore::AffineTransform& result, Matrix expected,
            std::source_location location = std::source_location::current()) {
    for (std::size_t i = 0; i < expected.size(); ++i) {
        const double value = result.m_transform[i];
        if (std::isnan(expected[i]) ? std::isnan(value) : value == expected[i] && std::signbit(value) == std::signbit(expected[i]))
            continue;
        std::fprintf(stderr, "makeMapBetweenRects line %u component %zu: expected %a, got %a\n",
            static_cast<unsigned>(location.line()), i, expected[i], value);
        std::abort();
    }
}

void ExpectRefusal(const WebCore::FloatRect* source, const WebCore::FloatRect* destination) {
    try {
        static_cast<void>(Map(source, destination));
    } catch (const std::runtime_error& error) {
        if (std::string_view(error.what()) == "_ZN7WebCore19makeMapBetweenRectsERKNS_9FloatRectES2_ not implemented") return;
        throw;
    }
    std::abort();
}

void Check(std::uint32_t sdk, bool flags) {
    ProgramSdkVersion::Set(sdk);
    const auto map = [flags](Rect a, Rect b) {
        return Map(Input(a, flags, 0xa5).Get(), Input(b, flags, 0x5a).Get());
    };
    constexpr float inf = std::numeric_limits<float>::infinity();
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    Expect(map({10, 10, 100, 100}, {70, 70, 200, 50}), {2, 0, 0, 0.5, 60, 60});
    Expect(map({-1, 1, 3, 7}, {16777216, -16777216, 1, 2}), {0x1.555556p-2, 0, 0, 0x1.24924ap-2, 16777216, -16777216});
    Expect(map({0, 0, 4, 2}, {-0.0f, 0, -8, -6}), {-2, -0.0, -0.0, -3, 0, 0});
    Expect(map({0, 0, 0, 2}, {7, 9, 8, 6}), {inf, nan, 0, 3, 7, 9});
    Expect(map({0, 0, 2, 0}, {7, 9, 0, 0}), {0, 0, nan, nan, 7, 9});
    Expect(map({0, 0, 2, -0.0f}, {7, 9, 4, 6}), {2, 0, nan, -inf, 7, 9});
    Expect(map({0, 1, 2, 3}, {inf, 7, 4, 9}), {2, 0, 0, 3, inf, 6});

    GuestPages pages;
    const auto size = flags ? 20u : 16u;
    const Input a({1, 2, 3, 7}, flags, 0xa5);
    const Input b({4, 7, 6, 21}, flags, 0x5a);
    std::memcpy(pages.LastBytes(size), a.bytes.data(), size);
    pages.MakeReadOnly();
    const auto* exact = reinterpret_cast<const WebCore::FloatRect*>(pages.LastBytes(size));
    const auto* truncated = reinterpret_cast<const WebCore::FloatRect*>(pages.LastBytes(size - 1));
    Expect(Map(exact, exact), {1, 0, 0, 1, 0, 0});
    Expect(Map(exact, b.Get()), {2, 0, 0, 3, 3, 5});
    Expect(Map(b.Get(), exact), {0.5, 0, 0, 0x1.555556p-2, -3, -5});
    ExpectRefusal(truncated, exact);
    ExpectRefusal(exact, truncated);
    ExpectRefusal(nullptr, exact);
    ExpectRefusal(exact, nullptr);
}

}

int main() {
    Check(0, true);
    Check(0x05ffffff, false);
    Check(0x06000000, true);
    Check(0x08ffffff, true);
    Check(0x09000000, false);
    return 0;
}
