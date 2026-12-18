#include "prx/libSceNKWebKit/include/RectMapExports.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>

static void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "rectangle map failure at %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

int main() {
    const auto map = _ZN7WebCore19makeMapBetweenRectsERKNS_9FloatRectES2_;
    const WebCore::FloatRect from{{3, 5}, {2, 4}};
    const WebCore::FloatRect to{{9, 17}, {6, 8}};
    const auto result = map(from, to);
    Require((result.m_transform == std::array<double, 6>{3, 0, 0, 2, 6, 12}));
    Require(from.m_location.m_x == 3 && to.m_location.m_y == 17);
    const auto identity = map(from, from);
    Require(identity.m_transform == WebCore::AffineTransform{}.m_transform);
    const auto reflected = map({{0, 0}, {-2, 4}}, {{0, 0}, {6, -8}});
    Require(reflected.m_transform[0] == -3 && reflected.m_transform[3] == -2);
    Require(std::signbit(reflected.m_transform[1]) && std::signbit(reflected.m_transform[2]));
    const auto empty = map({{0, 0}, {0, 4}}, {{0, 0}, {6, 8}});
    Require(std::isinf(empty.m_transform[0]) && std::isnan(empty.m_transform[1]));
    const auto zero = map({{0, 0}, {0, 0}}, {{0, 0}, {0, 0}});
    Require(std::isnan(zero.m_transform[0]) && std::isnan(zero.m_transform[3]));
    const float infinity = std::numeric_limits<float>::infinity();
    const auto infinite = map({{0, 0}, {1, 1}}, {{infinity, -infinity}, {2, 3}});
    Require(infinite.m_transform[4] == infinity && infinite.m_transform[5] == -infinity);
    const auto* invalid = reinterpret_cast<const WebCore::FloatRect*>(0x10);
    for (bool first : {false, true}) {
        bool threw = false;
        try { static_cast<void>(first ? map(*invalid, to) : map(from, *invalid)); }
        catch (const std::runtime_error&) { threw = true; }
        Require(threw);
    }
}
