#include "prx/libSceNKWebKit/include/LineIntersectionExports.hpp"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>

static void Check(bool condition, int line) {
    if (!condition) {
        std::fprintf(stderr, "line intersection failure at %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

int main() {
    const auto intersect = _ZN7WebCore16findIntersectionERKNS_10FloatPointES2_S2_S2_RS0_;
    WebCore::FloatPoint output{99, 98};
    Require(intersect({0, 0}, {4, 4}, {0, 4}, {4, 0}, output));
    Require(output.m_x == 2 && output.m_y == 2);
    Require(intersect({0, 0}, {1, 0}, {4, -1}, {4, 1}, output));
    Require(output.m_x == 4 && output.m_y == 0);
    output = {99, 98};
    Require(!intersect({0, 0}, {1, 1}, {2, 2}, {3, 3}, output));
    Require(output.m_x == 99 && output.m_y == 98);
    Require(!intersect({0, 0}, {0, 0}, {0, 1}, {1, 1}, output));
    Require(output.m_x == 99 && output.m_y == 98);
    WebCore::FloatPoint first{0, 0};
    Require(intersect(first, {4, 4}, {0, 4}, {4, 0}, first));
    Require(first.m_x == 2 && first.m_y == 2);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    Require(intersect({nan, 0}, {1, 1}, {0, 1}, {1, 0}, output));
    Require(std::isnan(output.m_x) && std::isnan(output.m_y));
    const auto* invalid = reinterpret_cast<const WebCore::FloatPoint*>(0x10);
    bool threw = false;
    try { intersect(*invalid, {1, 1}, {0, 1}, {1, 0}, output); }
    catch (const std::runtime_error&) { threw = true; }
    Require(threw);
    auto* invalidOutput = reinterpret_cast<WebCore::FloatPoint*>(0x10);
    Require(!intersect({0, 0}, {1, 1}, {2, 2}, {3, 3}, *invalidOutput));
    threw = false;
    try { intersect({0, 0}, {4, 4}, {0, 4}, {4, 0}, *invalidOutput); }
    catch (const std::runtime_error&) { threw = true; }
    Require(threw);
}
