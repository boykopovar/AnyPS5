#include "prx/libSceNKWebKit/include/FloatRectFitExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramFloatTypes.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include "prx/libc/include/General.hpp"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <stdexcept>

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "FloatRectFit check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

template<typename TRect>
static bool Same(const TRect& rect, float x, float y, float width, float height) {
    return rect.x() == x && rect.y() == y && rect.width() == width && rect.height() == height;
}

template<typename TRect>
static WebCore::FloatRect* Guest(TRect& rect) {
    return reinterpret_cast<WebCore::FloatRect*>(&rect);
}

template<typename TFunction>
static bool IsRefused(TFunction function) {
    const auto before = NotImplementedCalls_nid_no_patch();
    try {
        function();
    } catch (const std::runtime_error&) {
        return NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}

template<typename TRect>
static void TestFit() {
    TRect rect;
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_(Guest(rect), {5, -1}, {2, 7});
    Require(Same(rect, 2, -1, 3, 8));
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_(Guest(rect), {5, -1}, {2, 7}, {9, -4});
    Require(Same(rect, 2, -4, 7, 11));
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(Guest(rect), {5, -1}, {2, 7}, {9, -4}, {-3, 8});
    Require(Same(rect, -3, -4, 12, 12));
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_(Guest(rect), rect.m_location, {1, 1});
    Require(Same(rect, -3, -4, 4, 5));
    const float nan = std::numeric_limits<float>::quiet_NaN();
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_(Guest(rect), {nan, 1}, {2, nan});
    Require(std::isnan(rect.x()) && rect.y() == 1 && std::isnan(rect.width()) && rect.height() == 0);
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(Guest(rect), {4, 1}, {5, 2}, {nan, 3}, {-3, 8});
    Require(Same(rect, 4, 1, 1, 7));

    const WebCore::FloatPoint point{1, 2};
    const auto& unmapped = *reinterpret_cast<const WebCore::FloatPoint*>(std::uintptr_t{0x10});
    Require(IsRefused([&] { _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_(nullptr, point, point); }));
    Require(IsRefused([&] { _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_(Guest(rect), point, unmapped); }));
    Require(IsRefused([&] { _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_(Guest(rect), point, point, unmapped); }));
    Require(IsRefused([&] { _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(Guest(rect), point, point, point, unmapped); }));
    Require(Same(rect, 4, 1, 1, 7));
}

static void TestIntrinsicFlags() {
    WebCore::FloatRect613 rect;
    rect.m_size.hasIntrinsicHeight = true;
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_(Guest(rect), {4, 1}, {5, 8});
    Require(Same(rect, 4, 1, 1, 7) && !rect.m_size.hasIntrinsicWidth && rect.m_size.hasIntrinsicHeight);
}

int main() {
    ProgramSdkVersion::Set(0x05000000);
    TestFit<WebCore::FloatRect>();
    ProgramSdkVersion::Set(0x08000000);
    TestFit<WebCore::FloatRect613>();
    TestIntrinsicFlags();
}
