#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ReturnedOptional.hpp"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <optional>
#include <stdexcept>

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "AffineTransform construct and inverse check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static bool AlmostEqual(double a, double b) {
    return std::abs(a - b) <= 1e-12;
}

static bool Equals(const WebCore::AffineTransform& t, const std::array<double, 6>& expected) {
    for (std::size_t i = 0; i < expected.size(); ++i) {
        if (!AlmostEqual(t.m_transform[i], expected[i])) return false;
    }
    return true;
}

static WebCore::AffineTransform Garbage() {
    WebCore::AffineTransform t;
    std::memset(&t, 0xA5, sizeof(t));
    return t;
}

static WebCore::AffineTransform Make(double a, double b, double c, double d, double e, double f) {
    WebCore::AffineTransform t = Garbage();
    _ZN7WebCore15AffineTransformC1Edddddd(&t, a, b, c, d, e, f);
    return t;
}

static void TestConstructors() {
    WebCore::AffineTransform complete = Garbage();
    _ZN7WebCore15AffineTransformC1Ev(&complete);
    Require(Equals(complete, {1.0, 0.0, 0.0, 1.0, 0.0, 0.0}));

    WebCore::AffineTransform base = Garbage();
    _ZN7WebCore15AffineTransformC2Ev(&base);
    Require(Equals(base, {1.0, 0.0, 0.0, 1.0, 0.0, 0.0}));

    WebCore::AffineTransform values = Make(2.0, -3.0, 0.5, 4.0, 10.0, -20.0);
    Require(Equals(values, {2.0, -3.0, 0.5, 4.0, 10.0, -20.0}));

    WebCore::AffineTransform baseValues = Garbage();
    _ZN7WebCore15AffineTransformC2Edddddd(&baseValues, -1.0, 0.25, 7.0, -8.0, 0.0, 3.5);
    Require(Equals(baseValues, {-1.0, 0.25, 7.0, -8.0, 0.0, 3.5}));
}

static std::optional<WebCore::AffineTransform> Inverse(NKWebKit::WebKitVersion version, const WebCore::AffineTransform& transform) {
    return ReturnedOptional::Read<WebCore::AffineTransform>(version, _ZNK7WebCore15AffineTransform7inverseEv, &transform);
}

static void TestInverseGeneral(NKWebKit::WebKitVersion version) {
    const auto t = Make(2.0, 1.0, -1.0, 3.0, 5.0, -7.0);
    const auto inverse = Inverse(version, t);
    Require(inverse && Equals(*inverse, {3.0 / 7.0, -1.0 / 7.0, 1.0 / 7.0, 2.0 / 7.0, -8.0 / 7.0, 19.0 / 7.0}));

    auto product = t;
    _ZN7WebCore15AffineTransform8multiplyERKS0_(&product, *inverse);
    Require(Equals(product, {1.0, 0.0, 0.0, 1.0, 0.0, 0.0}));
}

static void TestInverseTranslation(NKWebKit::WebKitVersion version) {
    const auto inverse = Inverse(version, Make(1.0, 0.0, 0.0, 1.0, 12.5, -4.0));
    Require(inverse && Equals(*inverse, {1.0, 0.0, 0.0, 1.0, -12.5, 4.0}));

    WebCore::AffineTransform identity;
    _ZN7WebCore15AffineTransformC1Ev(&identity);
    const auto identityInverse = Inverse(version, identity);
    Require(identityInverse && Equals(*identityInverse, {1.0, 0.0, 0.0, 1.0, 0.0, 0.0}));
}

static void TestInverseSingular(NKWebKit::WebKitVersion version) {
    Require(!Inverse(version, Make(2.0, 4.0, 1.0, 2.0, 3.0, 3.0)));
    Require(!Inverse(version, Make(0.0, 0.0, 0.0, 0.0, 1.0, 1.0)));

    const double infinity = std::numeric_limits<double>::infinity();
    Require(!Inverse(version, Make(infinity, 0.0, 0.0, 1.0, 0.0, 0.0)));

    const double nan = std::numeric_limits<double>::quiet_NaN();
    Require(!Inverse(version, Make(1.0, nan, 0.0, 1.0, 0.0, 0.0)));

    const double huge = std::numeric_limits<double>::max();
    Require(!Inverse(version, Make(huge, 0.0, 0.0, huge, 0.0, 0.0)));
}

static void TestInverseWithoutResult() {
    const auto t = Make(2.0, 1.0, -1.0, 3.0, 5.0, -7.0);
    bool threw = false;
    try {
        _ZNK7WebCore15AffineTransform7inverseEv(nullptr, &t);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    Require(threw);
}

int main() {
    TestConstructors();
    ReturnedOptional::ForEachProgram([](NKWebKit::WebKitVersion version) {
        TestInverseGeneral(version);
        TestInverseTranslation(version);
        TestInverseSingular(version);
    });
    TestInverseWithoutResult();
    return 0;
}
