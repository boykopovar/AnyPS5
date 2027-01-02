#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <limits>
#include <cstdio>
#include <cstdlib>

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WebCore viewport check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static bool AlmostEqual(float a, float b, float eps = 1e-4f) {
    return std::abs(a - b) <= eps;
}

static WebCore::ViewportAttributes Compute(const WebCore::ViewportArguments& args, int desktopWidth = 980, int deviceWidth = 320,
                                           int deviceHeight = 480, float dpr = 1.0f, WebCore::IntSize visible = {320, 480}) {
    return _ZN7WebCore25computeViewportAttributesENS_17ViewportArgumentsEiiifNS_7IntSizeE(args, desktopWidth, deviceWidth, deviceHeight, dpr, visible);
}

static WebCore::ViewportArguments Args(WebCore::ViewportArguments::Type type) {
    WebCore::ViewportArguments args;
    args.type = type;
    return args;
}

static void TestImplicit() {
    WebCore::ViewportAttributes r = Compute(Args(WebCore::ViewportArguments::Implicit));
    Require(AlmostEqual(r.minimumScale, 0.25f));
    Require(AlmostEqual(r.maximumScale, 5.0f));
    Require(AlmostEqual(r.initialScale, 320.0f / 980.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 980.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 1470.0f));
    Require(r.userScalable == -1.0f);
    Require(r.orientation == -1.0f);
    Require(r.shrinkToFit == -1.0f);
    Require(r.viewportFit == WebCore::ViewportFit::Auto);

    WebCore::ViewportArguments wide = Args(WebCore::ViewportArguments::Implicit);
    wide.width = 20000.0f;
    r = Compute(wide);
    Require(AlmostEqual(r.initialScale, 0.25f));
    Require(AlmostEqual(r.layoutSize.m_width, 20000.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 30000.0f));
}

static void TestViewportMeta() {
    WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.width = WebCore::ViewportArguments::ValueDeviceWidth;
    WebCore::ViewportAttributes r = Compute(args);
    Require(AlmostEqual(r.initialScale, 1.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 480.0f));

    args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.width = WebCore::ViewportArguments::ValueDeviceHeight;
    r = Compute(args);
    Require(AlmostEqual(r.initialScale, 320.0f / 480.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 480.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 720.0f));

    args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.width = 20000.0f;
    args.minZoom = 0.01f;
    args.zoom = 0.01f;
    args.maxZoom = 50.0f;
    r = Compute(args);
    Require(AlmostEqual(r.minimumScale, 0.1f));
    Require(AlmostEqual(r.maximumScale, 10.0f));
    Require(AlmostEqual(r.initialScale, 0.1f));
    Require(AlmostEqual(r.layoutSize.m_width, 10000.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 15000.0f));

    args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.height = 960.0f;
    r = Compute(args);
    Require(AlmostEqual(r.initialScale, 0.5f));
    Require(AlmostEqual(r.layoutSize.m_width, 980.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 960.0f));

    args.zoom = 1.0f;
    r = Compute(args);
    Require(AlmostEqual(r.initialScale, 1.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 640.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 960.0f));

    args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.zoom = 2.0f;
    r = Compute(args);
    Require(AlmostEqual(r.initialScale, 2.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 160.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 240.0f));

    args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.width = 100.0f;
    args.zoom = 1.0f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 480.0f));
}

static void TestCssDeviceAdaptation() {
    WebCore::ViewportAttributes r = Compute(Args(WebCore::ViewportArguments::CSSDeviceAdaptation));
    Require(AlmostEqual(r.initialScale, 1.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 480.0f));

    WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.minWidth = WebCore::ViewportArguments::ValueDeviceHeight;
    args.maxWidth = 1000.0f;
    r = Compute(args);
    Require(AlmostEqual(r.initialScale, 320.0f / 480.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 480.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 720.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.minZoom = 3.0f;
    args.maxZoom = 2.0f;
    args.zoom = 1.0f;
    r = Compute(args);
    Require(AlmostEqual(r.minimumScale, 3.0f));
    Require(AlmostEqual(r.maximumScale, 3.0f));
    Require(AlmostEqual(r.initialScale, 3.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f / 3.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 160.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.minHeight = WebCore::ViewportArguments::ValueDeviceWidth;
    args.maxHeight = 100.0f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_height, 320.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));
}

static void TestScaleAndBoundaryBranches() {
    WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.minZoom = 3.0f;
    args.maxZoom = 2.0f;
    WebCore::ViewportAttributes r = Compute(args);
    Require(AlmostEqual(r.minimumScale, 3.0f));
    Require(AlmostEqual(r.maximumScale, 3.0f));

    args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.minZoom = 8.0f;
    r = Compute(args);
    Require(AlmostEqual(r.minimumScale, 5.0f));
    Require(AlmostEqual(r.maximumScale, 5.0f));

    args = Args(WebCore::ViewportArguments::Implicit);
    args.width = 10.0f;
    r = Compute(args);
    Require(AlmostEqual(r.initialScale, 5.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 10.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 15.0f));
}

static void TestCssUnclampedAndDerived() {
    WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.width = 20000.0f;
    WebCore::ViewportAttributes r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 20000.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 30000.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.zoom = 1.0f;
    args.height = 960.0f;
    r = Compute(args);
    Require(AlmostEqual(r.initialScale, 1.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 640.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 960.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.maxZoom = 0.5f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 640.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 960.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.minWidth = 0.5f;
    args.maxWidth = 0.5f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 1.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 1.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.minHeight = 0.5f;
    args.maxHeight = 0.5f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 1.0f));
}

static void TestZoomAndDeviceKeywordResolution() {
    WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::Implicit);
    args.zoom = 2.0f;
    WebCore::ViewportAttributes r = Compute(args);
    Require(AlmostEqual(r.initialScale, 2.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 160.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 240.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.minZoom = 2.0f;
    r = Compute(args);
    Require(AlmostEqual(r.minimumScale, 2.0f));
    Require(AlmostEqual(r.maximumScale, 5.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 480.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.width = 100.0f;
    args.zoom = 2.0f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 160.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 240.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.maxWidth = WebCore::ViewportArguments::ValueDeviceWidth;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 480.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.maxHeight = WebCore::ViewportArguments::ValueDeviceHeight;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 480.0f));

    args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.height = 20000.0f;
    args.zoom = 1.0f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 10000.0f * 320.0f / 480.0f, 1e-2f));
    Require(AlmostEqual(r.layoutSize.m_height, 10000.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.minWidth = 500.0f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 500.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 750.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.maxWidth = 200.0f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 200.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 300.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.minHeight = 700.0f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 700.0f));

    args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.maxHeight = 100.0f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 100.0f));
}

static void TestDeviceKeywordTruncatesLikeInt() {
    WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.width = -2.9f;
    WebCore::ViewportAttributes r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));

    args.width = -3.5f;
    r = Compute(args);
    Require(AlmostEqual(r.layoutSize.m_width, 480.0f));
}

static void TestNonFiniteAndHugeWidthDoNotResolveKeyword() {
    const float inf = std::numeric_limits<float>::infinity();
    const float values[] = {inf, -inf, 3.0e9f, -3.0e9f, 2147483648.0f, -2147483904.0f, std::numeric_limits<float>::max(), std::numeric_limits<float>::lowest()};
    for (float value : values) {
        WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::Implicit);
        args.width = value;
        WebCore::ViewportAttributes r = Compute(args);
        Require(r.layoutSize.m_width == value);
        Require(AlmostEqual(r.initialScale, 0.25f));

        args = Args(WebCore::ViewportArguments::Implicit);
        args.height = value;
        r = Compute(args);
        Require(r.layoutSize.m_height == value);
    }

    WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::CSSDeviceAdaptation);
    args.minWidth = inf;
    args.maxHeight = -inf;
    WebCore::ViewportAttributes r = Compute(args);
    Require(r.layoutSize.m_width == inf);
    Require(r.layoutSize.m_height == 1.0f);
}

static void TestNanWidthDoesNotResolveKeyword() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::Implicit);
    args.width = nan;
    args.height = nan;
    WebCore::ViewportAttributes r = Compute(args);
    Require(std::isnan(r.layoutSize.m_width));
    Require(std::isnan(r.layoutSize.m_height));
    Require(AlmostEqual(r.initialScale, 0.25f));

}

static void TestLargestIntRangeValuesAreNotKeywords() {
    WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::Implicit);
    args.width = -2147483648.0f;
    WebCore::ViewportAttributes r = Compute(args);
    Require(r.layoutSize.m_width == -2147483648.0f);

    args.width = 2147483520.0f;
    r = Compute(args);
    Require(r.layoutSize.m_width == 2147483520.0f);
}

static void TestDevicePixelRatio() {
    WebCore::ViewportAttributes r = Compute(Args(WebCore::ViewportArguments::Implicit), 980, 640, 960, 2.0f, {640, 960});
    Require(AlmostEqual(r.initialScale, 320.0f / 980.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 980.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 1470.0f));

    WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.width = WebCore::ViewportArguments::ValueDeviceWidth;
    r = Compute(args, 980, 640, 960, 2.0f, {640, 960});
    Require(AlmostEqual(r.initialScale, 1.0f));
    Require(AlmostEqual(r.layoutSize.m_width, 320.0f));
    Require(AlmostEqual(r.layoutSize.m_height, 480.0f));
}

static void TestPassThrough() {
    WebCore::ViewportArguments args = Args(WebCore::ViewportArguments::ViewportMeta);
    args.userZoom = 0.0f;
    args.orientation = 2.0f;
    args.shrinkToFit = 3.0f;
    args.viewportFit = WebCore::ViewportFit::Cover;
    WebCore::ViewportAttributes r = Compute(args);
    Require(r.userScalable == 0.0f);
    Require(r.orientation == 2.0f);
    Require(r.shrinkToFit == 3.0f);
    Require(r.viewportFit == WebCore::ViewportFit::Cover);
}

static void TestRestrictMinimumScale() {
    WebCore::ViewportAttributes r{};
    r.minimumScale = 0.25f;
    r.layoutSize = {1000.0f, 1000.0f};
    _ZN7WebCore40restrictMinimumScaleFactorToViewportSizeERNS_18ViewportAttributesENS_7IntSizeEf(r, {500, 300}, 1.0f);
    Require(AlmostEqual(r.minimumScale, 0.5f));

    r.minimumScale = 0.25f;
    _ZN7WebCore40restrictMinimumScaleFactorToViewportSizeERNS_18ViewportAttributesENS_7IntSizeEf(r, {500, 300}, 2.0f);
    Require(AlmostEqual(r.minimumScale, 0.25f));

    r.minimumScale = 0.25f;
    r.layoutSize = {4000.0f, 4000.0f};
    _ZN7WebCore40restrictMinimumScaleFactorToViewportSizeERNS_18ViewportAttributesENS_7IntSizeEf(r, {500, 300}, 1.0f);
    Require(AlmostEqual(r.minimumScale, 0.25f));

    r.layoutSize = {1000.0f, 100.0f};
    _ZN7WebCore40restrictMinimumScaleFactorToViewportSizeERNS_18ViewportAttributesENS_7IntSizeEf(r, {500, 300}, 1.0f);
    Require(AlmostEqual(r.minimumScale, 3.0f));
}

static void TestContentContained() {
    WebCore::ViewportAttributes r{};
    r.minimumScale = 0.4f;
    WebCore::IntSize viewport{400, 300};
    Require(AlmostEqual(_ZN7WebCore44computeMinimumScaleFactorForContentContainedERKNS_18ViewportAttributesERKNS_7IntSizeES5_(r, viewport, WebCore::IntSize{800, 1200}), 0.5f));
    Require(AlmostEqual(_ZN7WebCore44computeMinimumScaleFactorForContentContainedERKNS_18ViewportAttributesERKNS_7IntSizeES5_(r, viewport, WebCore::IntSize{1600, 300}), 1.0f));
    Require(AlmostEqual(_ZN7WebCore44computeMinimumScaleFactorForContentContainedERKNS_18ViewportAttributesERKNS_7IntSizeES5_(r, viewport, WebCore::IntSize{1600, 1200}), 0.4f));
}

static void TestRestrictToInitialScale() {
    WebCore::ViewportAttributes r{};
    r.initialScale = 1.5f;
    r.minimumScale = 0.25f;
    r.maximumScale = 5.0f;
    r.userScalable = 0.0f;
    _ZN7WebCore50restrictScaleFactorToInitialScaleIfNotUserScalableERNS_18ViewportAttributesE(r);
    Require(r.minimumScale == 1.5f);
    Require(r.maximumScale == 1.5f);

    r.minimumScale = 0.25f;
    r.maximumScale = 5.0f;
    r.userScalable = 1.0f;
    _ZN7WebCore50restrictScaleFactorToInitialScaleIfNotUserScalableERNS_18ViewportAttributesE(r);
    Require(r.minimumScale == 0.25f);
    Require(r.maximumScale == 5.0f);

    r.userScalable = -1.0f;
    _ZN7WebCore50restrictScaleFactorToInitialScaleIfNotUserScalableERNS_18ViewportAttributesE(r);
    Require(r.minimumScale == 0.25f);
    Require(r.maximumScale == 5.0f);
}

struct RecordedViewportError {
    WebCore::ViewportErrorCode code;
    std::u16string message;
};

struct RecordingViewportErrorHandler {
    WebCore::ViewportErrorCallableWrapper base;
    std::vector<RecordedViewportError> errors;
};

static void APS5_VABI RecordViewportError(WebCore::ViewportErrorCallableWrapper* self, WebCore::ViewportErrorCode code, const NKWebKit::WtfAbi::String& message) {
    std::u16string text;
    for (unsigned i = 0; i < message.impl->length; ++i) {
        text += (message.impl->hashAndFlags & 4u) ? static_cast<const unsigned char*>(message.impl->data)[i] : static_cast<const char16_t*>(message.impl->data)[i];
    }
    reinterpret_cast<RecordingViewportErrorHandler*>(self)->errors.push_back({code, text});
}

static const WebCore::ViewportErrorCallableWrapperVtable RecordingViewportErrorVtable{nullptr, nullptr, RecordViewportError};

static NKWebKit::WtfAbi::StringView View(const char* text) {
    return {text, static_cast<unsigned>(std::strlen(text)), true};
}

static std::vector<RecordedViewportError> SetFeature(WebCore::ViewportArguments& args, NKWebKit::WtfAbi::StringView key, NKWebKit::WtfAbi::StringView value, bool viewportFitEnabled = true) {
    RecordingViewportErrorHandler recorder{{&RecordingViewportErrorVtable}, {}};
    WebCore::ViewportErrorHandler handler{&recorder.base};
    _ZN7WebCore18setViewportFeatureERNS_17ViewportArgumentsEN3WTF10StringViewES3_bRKNS2_8FunctionIFvNS_17ViewportErrorCodeERKNS2_6StringEEEE(args, key, value, viewportFitEnabled, handler);
    return recorder.errors;
}

static std::vector<RecordedViewportError> SetFeature(WebCore::ViewportArguments& args, const char* key, const char* value, bool viewportFitEnabled = true) {
    return SetFeature(args, View(key), View(value), viewportFitEnabled);
}

static void TestSetViewportFeatureSizes() {
    WebCore::ViewportArguments args;
    Require(SetFeature(args, "WIDTH", "Device-Width").empty());
    Require(args.width == WebCore::ViewportArguments::ValueDeviceWidth);
    Require(args.widthWasExplicit);
    Require(SetFeature(args, "width", "-5").empty());
    Require(args.width == WebCore::ViewportArguments::ValueAuto);
    Require(!args.widthWasExplicit);
    Require(SetFeature(args, "width", " 320").empty());
    Require(args.width == 320.0f);
    Require(args.widthWasExplicit);
    Require(SetFeature(args, "height", "device-height").empty());
    Require(args.height == WebCore::ViewportArguments::ValueDeviceHeight);

    auto errors = SetFeature(args, "height", "480px");
    Require(args.height == 480.0f);
    Require(errors.size() == 1);
    Require(errors[0].code == WebCore::TruncatedViewportArgumentValueError);
    Require(errors[0].message == u"Viewport argument value \"480px\" for key \"height\" was truncated to its numeric prefix.");

    errors = SetFeature(args, "width", "auto");
    Require(args.width == 0.0f);
    Require(args.widthWasExplicit);
    Require(errors.size() == 1);
    Require(errors[0].code == WebCore::UnrecognizedViewportArgumentValueError);
    Require(errors[0].message == u"Viewport argument value \"auto\" for key \"width\" is invalid, and has been ignored.");
}

static void TestSetViewportFeatureScales() {
    WebCore::ViewportArguments args;
    Require(SetFeature(args, "initial-scale", "yes").empty());
    Require(args.zoom == 1.0f);
    Require(SetFeature(args, "minimum-scale", "NO").empty());
    Require(args.minZoom == 0.0f);
    Require(SetFeature(args, "maximum-scale", "device-height").empty());
    Require(args.maxZoom == 10.0f);
    Require(SetFeature(args, "initial-scale", "-1").empty());
    Require(args.zoom == WebCore::ViewportArguments::ValueAuto);
    Require(SetFeature(args, "minimum-scale", "0.5").empty());
    Require(args.minZoom == 0.5f);

    auto errors = SetFeature(args, "maximum-scale", "12");
    Require(args.maxZoom == 12.0f);
    Require(errors.size() == 1);
    Require(errors[0].code == WebCore::MaximumScaleTooLargeError);
    Require(errors[0].message == u"Viewport maximum-scale cannot be larger than 10.0. The maximum-scale will be set to 10.0.");

    errors = SetFeature(args, "initial-scale", "2;");
    Require(args.zoom == 2.0f);
    Require(errors.size() == 1);
    Require(errors[0].message == u"Viewport argument value \"2;\" for key \"initial-scale\" was truncated to its numeric prefix. Note that ';' is not a separator in viewport values. The list should be comma-separated.");
}

static void TestSetViewportFeatureBooleans() {
    WebCore::ViewportArguments args;
    Require(SetFeature(args, "user-scalable", "no").empty());
    Require(args.userZoom == 0.0f);
    Require(SetFeature(args, "user-scalable", "Device-Width").empty());
    Require(args.userZoom == 1.0f);
    Require(SetFeature(args, "user-scalable", "-1").empty());
    Require(args.userZoom == 1.0f);
    Require(SetFeature(args, "user-scalable", "0.9").empty());
    Require(args.userZoom == 0.0f);
    Require(SetFeature(args, "shrink-to-fit", "YES").empty());
    Require(args.shrinkToFit == 1.0f);

    auto errors = SetFeature(args, "shrink-to-fit", "maybe");
    Require(args.shrinkToFit == 0.0f);
    Require(errors.size() == 1);
    Require(errors[0].code == WebCore::UnrecognizedViewportArgumentValueError);
}

static void TestSetViewportFeatureViewportFit() {
    WebCore::ViewportArguments args;
    Require(SetFeature(args, "viewport-fit", "COVER").empty());
    Require(args.viewportFit == WebCore::ViewportFit::Cover);
    Require(SetFeature(args, "viewport-fit", "contain").empty());
    Require(args.viewportFit == WebCore::ViewportFit::Contain);

    auto errors = SetFeature(args, "viewport-fit", "fill");
    Require(args.viewportFit == WebCore::ViewportFit::Auto);
    Require(errors.size() == 1);
    Require(errors[0].message == u"Viewport argument value \"fill\" for key \"viewport-fit\" is invalid, and has been ignored.");

    args.viewportFit = WebCore::ViewportFit::Cover;
    errors = SetFeature(args, "viewport-fit", "contain", false);
    Require(args.viewportFit == WebCore::ViewportFit::Cover);
    Require(errors.size() == 1);
    Require(errors[0].code == WebCore::UnrecognizedViewportArgumentKeyError);
    Require(errors[0].message == u"Viewport argument key \"viewport-fit\" not recognized and ignored.");
}

static void TestSetViewportFeatureUnknownKeyAndWideStrings() {
    WebCore::ViewportArguments args;
    auto errors = SetFeature(args, "minimal-ui", "");
    Require(errors.size() == 1);
    Require(errors[0].code == WebCore::UnrecognizedViewportArgumentKeyError);
    Require(errors[0].message == u"Viewport argument key \"minimal-ui\" not recognized and ignored.");

    const char16_t key[] = u"WİDTH";
    errors = SetFeature(args, NKWebKit::WtfAbi::StringView{key, 5, false}, View("1"));
    Require(errors.size() == 1);
    Require(errors[0].message == u"Viewport argument key \"WİDTH\" not recognized and ignored.");

    const char16_t width[] = u"width";
    const char16_t value[] = u"640.5 ";
    errors = SetFeature(args, NKWebKit::WtfAbi::StringView{width, 5, false}, NKWebKit::WtfAbi::StringView{value, 6, false});
    Require(args.width == 640.5f);
    Require(errors.size() == 1);
    Require(errors[0].message == u"Viewport argument value \"640.5 \" for key \"width\" was truncated to its numeric prefix.");

    WebCore::ViewportErrorHandler none{nullptr};
    _ZN7WebCore18setViewportFeatureERNS_17ViewportArgumentsEN3WTF10StringViewES3_bRKNS2_8FunctionIFvNS_17ViewportErrorCodeERKNS2_6StringEEEE(args, View("bogus"), View("1"), true, none);
}

struct ViewportArgumentsForm {
    std::uint32_t sdkVersion;
    std::size_t size;
    std::size_t viewportFitSize;
    std::size_t widthWasExplicit;
};

static constexpr std::size_t ViewportFitOffset = 52;
static constexpr unsigned char GuardByte = 0xa5;
using GuardedBytes = std::array<unsigned char, 96>;

static constexpr ViewportArgumentsForm ViewportArgumentsForms[] = {
    {0x05ffffff, 60, 4, 56},
    {0x08ffffff, 60, 4, 56},
    {0x09000000, 56, 1, 53},
};

static GuardedBytes GuardedArguments(WebCore::ViewportArguments::Type type) {
    GuardedBytes bytes;
    bytes.fill(GuardByte);
    const WebCore::ViewportArguments arguments = Args(type);
    std::memcpy(bytes.data(), &arguments, ViewportFitOffset);
    return bytes;
}

static void TestSetViewportFeatureWritesTheFormOfTheProgram() {
    for (const auto& form : ViewportArgumentsForms) {
        ProgramSdkVersion::Set(form.sdkVersion);
        GuardedBytes bytes = GuardedArguments(WebCore::ViewportArguments::ViewportMeta);
        auto& arguments = reinterpret_cast<WebCore::ViewportArguments&>(bytes);
        for (const char* key : {"height", "initial-scale", "minimum-scale", "maximum-scale", "user-scalable", "shrink-to-fit"})
            Require(SetFeature(arguments, key, "1").empty());
        Require(std::all_of(bytes.begin() + ViewportFitOffset, bytes.end(), [](unsigned char byte) { return byte == GuardByte; }));

        GuardedBytes expected = bytes;
        std::fill_n(expected.begin() + ViewportFitOffset, form.viewportFitSize, 0);
        expected[ViewportFitOffset] = 2;
        Require(SetFeature(arguments, "viewport-fit", "cover").empty());
        Require(bytes == expected);

        const float width = 320;
        std::memcpy(expected.data() + offsetof(WebCore::ViewportArguments, width), &width, sizeof(width));
        expected[form.widthWasExplicit] = 1;
        Require(SetFeature(arguments, "width", "320").empty());
        Require(bytes == expected);
        Require(std::all_of(bytes.begin() + form.size, bytes.end(), [](unsigned char byte) { return byte == GuardByte; }));
    }
}

template<typename TArguments, typename TAttributes>
static void TestComputeViewportAttributesReadsTheFormOfTheProgram(std::uint32_t sdkVersion) {
    using Function = void*(APS5_VABI*)(void* result, TArguments args, int, int, int, float, WebCore::IntSize);
    const auto compute = reinterpret_cast<Function>(reinterpret_cast<void*>(_ZN7WebCore25computeViewportAttributesENS_17ViewportArgumentsEiiifNS_7IntSizeE));
    ProgramSdkVersion::Set(sdkVersion);
    TArguments args;
    args.type = TArguments::ViewportMeta;
    args.viewportFit = decltype(args.viewportFit)::Contain;
    args.widthWasExplicit = true;
    GuardedBytes result;
    result.fill(GuardByte);
    Require(compute(result.data(), args, 980, 320, 480, 1.0f, {320, 480}) == result.data());
    decltype(args.viewportFit) viewportFit;
    std::memcpy(&viewportFit, result.data() + offsetof(TAttributes, viewportFit), sizeof(viewportFit));
    Require(viewportFit == args.viewportFit);
    Require(std::all_of(result.begin() + sizeof(TAttributes), result.end(), [](unsigned char byte) { return byte == GuardByte; }));
}

int main() {
    ProgramSdkVersion::Set(0x09000000);
    TestImplicit();
    TestViewportMeta();
    TestCssDeviceAdaptation();
    TestScaleAndBoundaryBranches();
    TestCssUnclampedAndDerived();
    TestZoomAndDeviceKeywordResolution();
    TestDeviceKeywordTruncatesLikeInt();
    TestNonFiniteAndHugeWidthDoNotResolveKeyword();
    TestNanWidthDoesNotResolveKeyword();
    TestLargestIntRangeValuesAreNotKeywords();
    TestDevicePixelRatio();
    TestPassThrough();
    TestRestrictMinimumScale();
    TestContentContained();
    TestRestrictToInitialScale();
    TestSetViewportFeatureSizes();
    TestSetViewportFeatureScales();
    TestSetViewportFeatureBooleans();
    TestSetViewportFeatureViewportFit();
    TestSetViewportFeatureUnknownKeyAndWideStrings();
    TestSetViewportFeatureWritesTheFormOfTheProgram();
    TestComputeViewportAttributesReadsTheFormOfTheProgram<WebCore::ViewportArguments613, WebCore::ViewportAttributes610>(0x05ffffff);
    TestComputeViewportAttributesReadsTheFormOfTheProgram<WebCore::ViewportArguments613, WebCore::ViewportAttributes613>(0x08000000);
    TestComputeViewportAttributesReadsTheFormOfTheProgram<WebCore::ViewportArguments, WebCore::ViewportAttributes>(0x09000000);
    return 0;
}
