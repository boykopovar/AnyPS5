#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/DumpedText.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#if !defined(_WIN32)
#include <dlfcn.h>
#endif

using WebCore::AffineTransform;
using WebCore::FloatPoint;
using WebCore::FloatQuad;
using WebCore::IntPoint;
using WebCore::IntRect;
using WebCore::IntSize;
using WebCore::LayoutRect;
using WebCore::TransformationMatrix;

static unsigned sdkVersion;

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "FloatSizeAbi check failed at line %d with SDK version %08x\n", line, sdkVersion);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

struct Size8 {
    float width{0.0f};
    float height{0.0f};

    Size8() = default;
    Size8(float width, float height) : width(width), height(height) {}
    bool HasFlags(bool, bool) const { return true; }
    void SetFlags(bool, bool) {}
};

struct Size12 {
    bool hasIntrinsicWidth{false};
    bool hasIntrinsicHeight{false};
    float width{0.0f};
    float height{0.0f};

    Size12() = default;
    Size12(float width, float height) : width(width), height(height) {}
    bool HasFlags(bool width, bool height) const { return hasIntrinsicWidth == width && hasIntrinsicHeight == height; }
    void SetFlags(bool width, bool height) {
        hasIntrinsicWidth = width;
        hasIntrinsicHeight = height;
    }
};

template<typename TSize>
struct Rect {
    float x{0.0f};
    float y{0.0f};
    TSize size;
};

template<typename TSize>
struct RoundedRect {
    Rect<TSize> rect;
    TSize radii[4];
};

template<typename TSize>
struct AbsoluteConstraints {
    TSize alignmentOffset;
    FloatPoint layerPosition;
};

template<typename TSize>
struct FixedConstraints {
    const void* vtable;
    TSize alignmentOffset;
    unsigned anchorEdges;
    Rect<TSize> viewportRect;
    FloatPoint layerPosition;
};

template<typename TSize>
struct StickyConstraints {
    const void* vtable;
    TSize alignmentOffset;
    unsigned anchorEdges;
    float left, right, top, bottom;
    Rect<TSize> constrainingRect, containingBlockRect, stickyBoxRect;
    TSize stickyOffset;
    FloatPoint layerPosition;
};

template<typename TSize>
struct Attributes {
    TSize layoutSize;
    float initialScale, minimumScale, maximumScale, userScalable, orientation, shrinkToFit;
    int viewportFit;
};

struct Items {
    const void* buffer;
    unsigned capacity;
    unsigned size;
};

template<typename TValue>
struct Guarded {
    static constexpr unsigned char Fill = 0xA5;

    std::array<unsigned char, 16> before;
    TValue value;
    std::array<unsigned char, 32> after;

    explicit Guarded(const TValue& initial = {}) : value(initial) {
        before.fill(Fill);
        after.fill(Fill);
    }
    bool IsIntact() const {
        for (const auto byte : before) {
            if (byte != Fill) return false;
        }
        for (const auto byte : after) {
            if (byte != Fill) return false;
        }
        return true;
    }
};

template<typename TSize>
static bool Is(const TSize& size, float width, float height) {
    return size.width == width && size.height == height;
}

template<typename TSize>
static bool Is(const Rect<TSize>& rect, float x, float y, float width, float height) {
    return rect.x == x && rect.y == y && Is(rect.size, width, height);
}

static bool Is(const IntRect& rect, int x, int y, int width, int height) {
    return rect.m_location.m_x == x && rect.m_location.m_y == y && rect.m_size.m_width == width && rect.m_size.m_height == height;
}

static bool Is(const LayoutRect& rect, float x, float y, float width, float height) {
    return rect.m_location.m_x.m_value == x * 64 && rect.m_location.m_y.m_value == y * 64 && rect.m_size.m_width.m_value == width * 64
        && rect.m_size.m_height.m_value == height * 64;
}

template<typename TFunction, typename TExport>
static TFunction* As(TExport* function) {
    return reinterpret_cast<TFunction*>(function);
}

template<typename TSize>
static void TestConstructors() {
    using FloatRect = Rect<TSize>;
    const IntSize intSize{3, 4};
    for (const auto construct : {&_ZN7WebCore9FloatSizeC1ERKNS_7IntSizeE, &_ZN7WebCore9FloatSizeC2ERKNS_7IntSizeE}) {
        Guarded<TSize> size;
        size.value.SetFlags(true, true);
        As<void APS5_VABI(TSize*, const IntSize&)>(construct)(&size.value, intSize);
        Require(Is(size.value, 3, 4) && size.value.HasFlags(false, false) && size.IsIntact());
    }
    const IntRect intRect{{1, 2}, intSize};
    for (const auto construct : {&_ZN7WebCore9FloatRectC1ERKNS_7IntRectE, &_ZN7WebCore9FloatRectC2ERKNS_7IntRectE}) {
        Guarded<FloatRect> rect;
        rect.value.size.SetFlags(true, true);
        As<void APS5_VABI(FloatRect*, const IntRect&)>(construct)(&rect.value, intRect);
        Require(Is(rect.value, 1, 2, 3, 4) && rect.value.size.HasFlags(false, false) && rect.IsIntact());
    }
    FloatRect source{1, 2, {3, 4}};
    source.size.SetFlags(false, true);
    TSize radii[4]{{1, 2}, {3, 4}, {5, 6}, {7, 8}};
    radii[3].SetFlags(true, false);
    for (const auto construct : {&_ZN7WebCore16FloatRoundedRectC1ERKNS_9FloatRectERKNS0_5RadiiE, &_ZN7WebCore16FloatRoundedRectC2ERKNS_9FloatRectERKNS0_5RadiiE}) {
        Guarded<RoundedRect<TSize>> rounded;
        As<void APS5_VABI(RoundedRect<TSize>*, const FloatRect&, const TSize*)>(construct)(&rounded.value, source, radii);
        Require(Is(rounded.value.rect, 1, 2, 3, 4) && rounded.value.rect.size.HasFlags(false, true) && rounded.IsIntact());
        for (int i = 0; i < 4; ++i) Require(Is(rounded.value.radii[i], 1 + 2 * i, 2 + 2 * i) && rounded.value.radii[i].HasFlags(i == 3, false));
    }
}

template<typename TSize>
static void TestConversions() {
    using FloatRect = Rect<TSize>;
    const TSize size{200.75f, 100.25f};
    const FloatRect rect{10.5f, 20.25f, {30.5f, 40.75f}};
    for (const auto construct : {&_ZN7WebCore7IntSizeC1ERKNS_9FloatSizeE, &_ZN7WebCore7IntSizeC2ERKNS_9FloatSizeE}) {
        IntSize result;
        As<void APS5_VABI(IntSize*, const TSize&)>(construct)(&result, size);
        Require(result.m_width == 200 && result.m_height == 100);
    }
    for (const auto construct : {&_ZN7WebCore7IntRectC1ERKNS_9FloatRectE, &_ZN7WebCore7IntRectC2ERKNS_9FloatRectE}) {
        IntRect result;
        As<void APS5_VABI(IntRect*, const FloatRect&)>(construct)(&result, rect);
        Require(Is(result, 10, 20, 30, 40));
    }
    for (const auto construct : {&_ZN7WebCore10LayoutRectC1ERKNS_9FloatRectE, &_ZN7WebCore10LayoutRectC2ERKNS_9FloatRectE}) {
        LayoutRect result;
        As<void APS5_VABI(LayoutRect*, const FloatRect&)>(construct)(&result, rect);
        Require(Is(result, 10.5f, 20.25f, 30.5f, 40.75f));
    }
    Require(Is(As<IntRect APS5_VABI(const FloatRect&)>(&_ZN7WebCore14roundedIntRectERKNS_9FloatRectE)(rect), 11, 20, 31, 41));
    Require(Is(As<IntRect APS5_VABI(const FloatRect&)>(&_ZN7WebCore16enclosingIntRectERKNS_9FloatRectE)(rect), 10, 20, 31, 41));
    Require(Is(As<LayoutRect APS5_VABI(const FloatRect&)>(&_ZN7WebCore19enclosingLayoutRectERKNS_9FloatRectE)(rect), 10.5f, 20.25f, 30.5f, 40.75f));

    const FloatRect other{21, 81, {61, 163}};
    const auto matrix = As<TransformationMatrix APS5_VABI(const FloatRect&, const FloatRect&)>(&_ZN7WebCore20TransformationMatrix10rectToRectERKNS_9FloatRectES3_)(rect, other);
    Require(matrix.m_matrix[0][0] == 2 && matrix.m_matrix[1][1] == 4 && matrix.m_matrix[3][0] == 10.5 && matrix.m_matrix[3][1] == 60.75);

    const FloatRect total{0, 0, {512, 512}};
    const auto exposedEdges = As<unsigned APS5_VABI(const FloatRect&, const FloatRect&)>(&_ZN7WebCore25TextureMapperBackingStore25calculateExposedTileEdgesERKNS_9FloatRectES3_);
    Require(exposedEdges(total, FloatRect{0, 0, {256, 256}}) == (WebCore::TextureMapper::LeftEdge | WebCore::TextureMapper::TopEdge));
    Require(exposedEdges(total, FloatRect{256, 256, {256, 256}}) == (WebCore::TextureMapper::RightEdge | WebCore::TextureMapper::BottomEdge));

    AffineTransform transform{{1, 2, 3, 4, 5, 6}};
    As<void* APS5_VABI(AffineTransform*, const TSize&)>(&_ZN7WebCore15AffineTransform5scaleERKNS_9FloatSizeE)(&transform, {2, 3});
    Require(transform.m_transform[0] == 2 && transform.m_transform[1] == 4 && transform.m_transform[2] == 9 && transform.m_transform[3] == 12);
    As<void* APS5_VABI(AffineTransform*, const TSize&)>(&_ZN7WebCore15AffineTransform9translateERKNS_9FloatSizeE)(&transform, {10, 1});
    Require(transform.m_transform[4] == 34 && transform.m_transform[5] == 58);
}

template<typename TSize>
static void TestPredicates() {
    using FloatRect = Rect<TSize>;
    const auto isZero = As<bool APS5_VABI(const TSize*)>(&_ZNK7WebCore9FloatSize6isZeroEv);
    for (const TSize& size : {TSize{0, 5}, TSize{5, 0}, TSize{5, 5}}) Require(!isZero(&size));
    const TSize zero;
    Require(isZero(&zero));

    const FloatRect self{10, 20, {30, 40}};
    const auto intersects = As<bool APS5_VABI(const FloatRect*, const FloatRect&)>(&_ZNK7WebCore9FloatRect10intersectsERKS0_);
    const auto inclusivelyIntersects = As<bool APS5_VABI(const FloatRect*, const FloatRect&)>(&_ZNK7WebCore9FloatRect21inclusivelyIntersectsERKS0_);
    const auto contains = As<bool APS5_VABI(const FloatRect*, const FloatRect&)>(&_ZNK7WebCore9FloatRect8containsERKS0_);
    const auto containsPoint = As<bool APS5_VABI(const FloatRect*, const FloatPoint&, int)>(&_ZNK7WebCore9FloatRect8containsERKNS_10FloatPointENS0_12ContainsModeE);
    const FloatRect inside{12, 22, {5, 5}}, wide{12, 22, {50, 5}}, tall{12, 22, {5, 50}}, touching{0, 0, {10, 20}}, apart{0, 0, {5, 5}};
    Require(intersects(&self, inside) && intersects(&self, wide) && !intersects(&self, touching) && !intersects(&self, apart));
    Require(inclusivelyIntersects(&self, inside) && inclusivelyIntersects(&self, touching) && !inclusivelyIntersects(&self, apart));
    Require(contains(&self, inside) && !contains(&self, wide) && !contains(&self, tall) && !contains(&self, apart));
    Require(containsPoint(&self, {39, 59}, 0) && !containsPoint(&self, {41, 25}, 0) && !containsPoint(&self, {15, 61}, 0));
}

template<typename TSize>
static void TestInPlace() {
    using FloatRect = Rect<TSize>;
    Guarded<FloatRect> rect{{1, 2, {3, 4}}};
    rect.value.size.SetFlags(false, true);
    As<void APS5_VABI(FloatRect*, float, float)>(&_ZN7WebCore9FloatRect5scaleEff)(&rect.value, 2, 3);
    Require(Is(rect.value, 2, 6, 6, 12));
    As<void APS5_VABI(FloatRect*, const FloatPoint&)>(&_ZN7WebCore9FloatRect6extendERKNS_10FloatPointE)(&rect.value, {20, 30});
    Require(Is(rect.value, 2, 6, 18, 24));
    const auto unite = As<void APS5_VABI(FloatRect*, const FloatRect&)>(&_ZN7WebCore9FloatRect5uniteERKS0_);
    const auto intersect = As<void APS5_VABI(FloatRect*, const FloatRect&)>(&_ZN7WebCore9FloatRect9intersectERKS0_);
    unite(&rect.value, {1, 1, {4, 4}});
    Require(Is(rect.value, 1, 1, 19, 29));
    unite(&rect.value, {0, 0, {0, 100}});
    Require(Is(rect.value, 1, 1, 19, 29));
    intersect(&rect.value, {5, 5, {100, 5}});
    Require(Is(rect.value, 5, 5, 15, 5) && rect.value.size.HasFlags(false, true));
    intersect(&rect.value, {50, 50, {1, 1}});
    Require(Is(rect.value, 0, 0, 0, 0) && rect.value.size.HasFlags(false, true) && rect.IsIntact());

    FloatRect source{1, 2, {3, 4}};
    source.size.SetFlags(true, false);
    unite(&rect.value, source);
    Require(Is(rect.value, 1, 2, 3, 4) && rect.value.size.HasFlags(true, false) && rect.IsIntact());
}

template<typename TSize>
static void TestReturnedValues() {
    using FloatRect = Rect<TSize>;
    FloatRect rect{10, 20, {30, 40}};
    rect.size.SetFlags(false, true);
    const FloatRect copy = rect;
    const auto largest = As<FloatRect APS5_VABI(float, const FloatRect&)>(&_ZN7WebCore36largestRectWithAspectRatioInsideRectEfRKNS_9FloatRectE)(1, rect);
    const auto smallest = As<FloatRect APS5_VABI(float, const FloatRect&)>(&_ZN7WebCore37smallestRectWithAspectRatioAroundRectEfRKNS_9FloatRectE)(1, rect);
    Require(Is(largest, 10, 25, 30, 30) && largest.size.HasFlags(false, true) && Is(smallest, 5, 20, 40, 40) && smallest.size.HasFlags(false, true));
    const FloatRect fraction{10.25f, 20.75f, {30, 40.5f}};
    Require(Is(As<FloatRect APS5_VABI(const FloatRect&, float)>(&_ZN7WebCore25encloseRectToDevicePixelsERKNS_9FloatRectEf)(fraction, 2), 10, 20.5f, 30.5f, 41));

    const AffineTransform scale{{2, 0, 0, 3, 5, 6}}, move{{1, 0, 0, 1, 5, 6}};
    const auto mapAffine = As<FloatRect APS5_VABI(const AffineTransform*, const FloatRect&)>(&_ZNK7WebCore15AffineTransform7mapRectERKNS_9FloatRectE);
    const auto scaled = mapAffine(&scale, rect), moved = mapAffine(&move, rect);
    Require(Is(scaled, 25, 66, 60, 120) && scaled.size.HasFlags(false, false) && Is(moved, 15, 26, 30, 40) && moved.size.HasFlags(false, true));
    Require(Is(As<TSize APS5_VABI(const AffineTransform*, const TSize&)>(&_ZNK7WebCore15AffineTransform7mapSizeERKNS_9FloatSizeE)(&scale, rect.size), 60, 120));
    TransformationMatrix matrix;
    const auto mapMatrix = As<FloatRect APS5_VABI(const TransformationMatrix*, const FloatRect&)>(&_ZNK7WebCore20TransformationMatrix7mapRectERKNS_9FloatRectE);
    const auto same = mapMatrix(&matrix, rect);
    matrix.m_matrix[0][0] = 2;
    const auto stretched = mapMatrix(&matrix, rect);
    Require(Is(same, 10, 20, 30, 40) && same.size.HasFlags(false, true) && Is(stretched, 20, 20, 60, 40) && stretched.size.HasFlags(false, false));
    Require(std::memcmp(&rect, &copy, sizeof(rect)) == 0);

    const TSize self{5, 7};
    Require(Is(As<TSize APS5_VABI(const TSize*, const TSize&, const TSize&)>(&_ZNK7WebCore9FloatSize18constrainedBetweenERKS0_S2_)(&self, {1, 8}, {4, 9}), 4, 8));

    const FloatQuad quads[2]{{{1, 2}, {3, 2}, {3, 4}, {1, 4}}, {{10, 20}, {30, 21}, {29, 40}, {11, 39}}};
    const Items quadItems{quads, 2, 2};
    Require(Is(As<FloatRect APS5_VABI(const FloatQuad*)>(&_ZNK7WebCore9FloatQuad11boundingBoxEv)(&quads[1]), 10, 20, 20, 20));
    Require(Is(As<FloatRect APS5_VABI(const Items&)>(&_ZN7WebCore19unitedBoundingBoxesERKN3WTF6VectorINS_9FloatQuadELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE)(quadItems), 1, 2, 29, 38));
    const FloatRect rects[2]{{1, 2, {3, 4}}, {5, 6, {7, 8}}};
    const Items rectItems{rects, 2, 2};
    Require(Is(As<FloatRect APS5_VABI(const Items&)>(&_ZN7WebCore9unionRectERKN3WTF6VectorINS_9FloatRectELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE)(rectItems), 1, 2, 11, 12));

    using NKWebKit::WebCoreAbi::DOMRectList;
    for (const auto construct : {&_ZN7WebCore11DOMRectListC1ERKN3WTF6VectorINS_9FloatRectELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE,
             &_ZN7WebCore11DOMRectListC2ERKN3WTF6VectorINS_9FloatRectELm0ENS1_15CrashOnOverflowELm16ENS1_10FastMallocEEE}) {
        alignas(DOMRectList) std::byte storage[sizeof(DOMRectList)];
        auto* list = reinterpret_cast<DOMRectList*>(storage);
        As<void APS5_VABI(DOMRectList*, const Items&)>(construct)(list, rectItems);
        Require(list->items.size == 2 && list->items.buffer[1]->x == 5 && list->items.buffer[1]->y == 6 && list->items.buffer[1]->width == 7 && list->items.buffer[1]->height == 8);
        _ZN7WebCore11DOMRectListD1Ev(list);
    }
}

template<typename TSize>
static void TestConstraints() {
    using FloatRect = Rect<TSize>;
    const FloatRect box{10, 20, {30, 40}}, viewport{100, 200, {300, 400}};
    const auto fixedPosition = As<FloatPoint APS5_VABI(const FixedConstraints<TSize>*, const FloatRect*)>(&_ZNK7WebCore32FixedPositionViewportConstraints28layerPositionForViewportRectERKNS_9FloatRectE);
    FixedConstraints<TSize> fixedConstraints{nullptr, {1, 2}, 5, box, {3, 4}};
    const FloatPoint leftTop = fixedPosition(&fixedConstraints, &viewport);
    fixedConstraints.anchorEdges = 10;
    const FloatPoint rightBottom = fixedPosition(&fixedConstraints, &viewport);
    Require(leftTop.m_x == 93 && leftTop.m_y == 184 && rightBottom.m_x == 363 && rightBottom.m_y == 544);

    const FloatRect constraining{100, 150, {200, 250}};
    const StickyConstraints<TSize> sticky{nullptr, {1, 2}, 5, 5, 6, 7, 8, box, {0, 0, {500, 600}}, {50, 60, {70, 80}}, {9, 10}, {3, 4}};
    const FloatPoint stickyPosition = As<FloatPoint APS5_VABI(const StickyConstraints<TSize>*, const FloatRect*)>(&_ZNK7WebCore33StickyPositionViewportConstraints32layerPositionForConstrainingRectERKNS_9FloatRectE)(&sticky, &constraining);
    Require(stickyPosition.m_x == 3 + 55 - 9 && stickyPosition.m_y == 4 + 97 - 10);
}

template<typename TSize>
static void TestViewportAttributes() {
    WebCore::ViewportArguments arguments;
    arguments.type = WebCore::ViewportArguments::ViewportMeta;
    arguments.width = 400;
    arguments.zoom = 2;
    Guarded<Attributes<TSize>> result;
    const auto compute = As<void* APS5_VABI(Attributes<TSize>*, WebCore::ViewportArguments, int, int, int, float, IntSize)>(&_ZN7WebCore25computeViewportAttributesENS_17ViewportArgumentsEiiifNS_7IntSizeE);
    Require(compute(&result.value, arguments, 980, 1280, 720, 2, {640, 480}) == &result.value && result.IsIntact());
    Require(Is(result.value.layoutSize, 400, 300) && result.value.initialScale == 2 && result.value.minimumScale == 0.25f && result.value.maximumScale == 5);
    std::memset(&result.value, 0xA5, sizeof(result.value));
    arguments.viewportFit = WebCore::ViewportFit::Cover;
    Require(compute(&result.value, arguments, 980, 1280, 720, 2, {640, 480}) == &result.value && result.IsIntact());
    Require(sdkVersion < 0x09000000 ? result.value.viewportFit == 2 : (result.value.viewportFit & 0xFF) == 2);

    Guarded<Attributes<TSize>> attributes{{{200, 100}, 1.5f, 0.1f, 5, 0, -1, 0, 0}};
    const auto minimumScale = As<float APS5_VABI(const Attributes<TSize>*, const IntSize&, const IntSize&)>(&_ZN7WebCore44computeMinimumScaleFactorForContentContainedERKNS_18ViewportAttributesERKNS_7IntSizeES5_);
    Require(minimumScale(&attributes.value, {1, 1}, {100, 100}) == 0.1f);
    As<void APS5_VABI(Attributes<TSize>*, IntSize, float)>(&_ZN7WebCore40restrictMinimumScaleFactorToViewportSizeERNS_18ViewportAttributesENS_7IntSizeEf)(&attributes.value, {300, 100}, 1);
    Require(attributes.value.minimumScale == 1.5f);
    attributes.value.initialScale = 3;
    As<void APS5_VABI(Attributes<TSize>*)>(&_ZN7WebCore50restrictScaleFactorToInitialScaleIfNotUserScalableERNS_18ViewportAttributesE)(&attributes.value);
    Require(attributes.value.minimumScale == 3 && attributes.value.maximumScale == 3 && attributes.IsIntact());
}

template<typename TValue, typename TExport>
static std::string Dumped(TExport* dump, const TValue& value) {
    using NKWebKit::WtfAbi::TextStream;
    return DumpedText([&](TextStream& stream) { As<TextStream& APS5_VABI(TextStream&, const TValue&)>(dump)(stream, value); });
}

template<typename TSize>
static void TestDumps() {
    using FloatRect = Rect<TSize>;
    const FloatRect rect{1, 2, {3, 4}};
    Require(Dumped(&_ZN7WebCorelsERN3WTF10TextStreamERKNS_9FloatSizeE, rect.size) == "width=3 height=4");
    Require(Dumped(&_ZN7WebCorelsERN3WTF10TextStreamERKNS_9FloatRectE, rect) == "(1,2) width=3 height=4");
    const std::string rounded = Dumped(&_ZN7WebCorelsERN3WTF10TextStreamERKNS_16FloatRoundedRectE, RoundedRect<TSize>{rect, {{1, 2}, {3, 4}, {5, 6}, {7, 8}}});
    Require(rounded == (sdkVersion < 0x09000000
        ? "1.00 2.00 3.00 4.00\ntopLeft=1.00 2.00\ntopRight=3.00 4.00\nbottomLeft=5.00 6.00\nbottomRight=7.00 8.00"
        : "(1,2) width=3 height=4 (top-left width=1 height=2) (top-right width=3 height=4) (bottom-left width=5 height=6) (bottom-right width=7 height=8)"));
    Require(Dumped(&_ZN7WebCorelsERN3WTF10TextStreamERKNS_27AbsolutePositionConstraintsE, AbsoluteConstraints<TSize>{{1, 2}, {3, 4}}).find("(3,4)") != std::string::npos);
    const std::string fixedConstraints = Dumped(&_ZN7WebCorelsERN3WTF10TextStreamERKNS_32FixedPositionViewportConstraintsE, FixedConstraints<TSize>{nullptr, {1, 2}, 5, rect, {5, 6}});
    Require(fixedConstraints.find("(1,2) width=3 height=4") != std::string::npos && fixedConstraints.find("(5,6)") != std::string::npos);
}

template<typename TSize>
static TSize APS5_VABI ImageSize(const void*, int) {
    return {30, 40};
}

template<typename TSize>
static void TestCursor() {
    std::array<void*, 64> vtable;
    vtable.fill(reinterpret_cast<void*>(&ImageSize<TSize>));
    struct {
        void** vtable;
        unsigned refCount;
    } image{vtable.data(), 1};
    const IntPoint hotSpot{25, 35};
    for (const auto construct : {&_ZN7WebCore6CursorC1EPNS_5ImageERKNS_8IntPointE, &_ZN7WebCore6CursorC2EPNS_5ImageERKNS_8IntPointE}) {
        alignas(NKWebKit::WebCoreAbi::Cursor) std::byte storage[sizeof(NKWebKit::WebCoreAbi::Cursor)]{};
        auto* cursor = reinterpret_cast<NKWebKit::WebCoreAbi::Cursor*>(storage);
        construct(cursor, &image, &hotSpot);
        Require(cursor->hotSpot.m_x == 25 && cursor->hotSpot.m_y == 35);
    }
}

template<typename TSize>
static void TestTranslate(bool typeFollowsQuirk) {
    struct Length {
        float value;
        std::array<std::uint8_t, 4> bytes;
    };
    const auto length = [&](float value, std::uint8_t type) {
        Length result{value, {0, 0, 1, 0}};
        result.bytes[typeFollowsQuirk] = type;
        return result;
    };
    constexpr std::uint8_t percent = 2, fixed = 3;
    struct {
        const void* vtable;
        unsigned refCount;
        unsigned type;
        Length x, y, z;
    } translate{nullptr, 1, 0, length(50, percent), length(25, percent), length(3, fixed)};
    TransformationMatrix matrix;
    const auto apply = As<bool APS5_VABI(const void*, TransformationMatrix&, const TSize&)>(&_ZNK7WebCore27TranslateTransformOperation5applyERNS_20TransformationMatrixERKNS_9FloatSizeE);
    Require(apply(&translate, matrix, {200, 100}));
    Require(matrix.m_matrix[3][0] == 100 && matrix.m_matrix[3][1] == 25 && matrix.m_matrix[3][2] == 3);
    translate.x = translate.y = translate.z;
    Require(!apply(&translate, matrix, {200, 100}));
}

template<typename TSize>
static void TestProgram(unsigned version, bool typeFollowsQuirk) {
    sdkVersion = version;
    ProgramSdkVersion::Set(version);
    TestConstructors<TSize>();
    TestConversions<TSize>();
    TestPredicates<TSize>();
    TestInPlace<TSize>();
    TestReturnedValues<TSize>();
    TestConstraints<TSize>();
    TestViewportAttributes<TSize>();
    TestDumps<TSize>();
    TestCursor<TSize>();
    TestTranslate<TSize>(typeFollowsQuirk);
}

[[gnu::noinline]] static void FillStack() {
    volatile unsigned char bytes[0x4000];
    for (auto& byte : bytes) byte = 0xA5;
}

struct SizeBits {
    unsigned flags;
    float width, height;
};

struct RectBits {
    float x, y;
    SizeBits size;
};

template<typename TWrite>
static void RequireNoStrayBytes(TWrite write) {
    RectBits rect;
    std::memset(&rect, 0xA5, sizeof(rect));
    FillStack();
    write(&rect);
    Require(!rect.size.flags);
}

static void TestPadding() {
    const IntRect intRect{{1, 2}, {3, 4}};
    for (const auto construct : {&_ZN7WebCore9FloatRectC1ERKNS_7IntRectE, &_ZN7WebCore9FloatRectC2ERKNS_7IntRectE})
        RequireNoStrayBytes([&](RectBits* rect) { As<void APS5_VABI(RectBits*, const IntRect&)>(construct)(rect, intRect); });
    for (const auto construct : {&_ZN7WebCore9FloatSizeC1ERKNS_7IntSizeE, &_ZN7WebCore9FloatSizeC2ERKNS_7IntSizeE})
        RequireNoStrayBytes([&](RectBits* rect) { As<void APS5_VABI(SizeBits*, const IntSize&)>(construct)(&rect->size, intRect.m_size); });

    const RectBits rect{10, 20, {0, 30, 40}};
    const auto isClean = [](const RectBits& result) { return !result.size.flags; };
    const AffineTransform scale{{2, 0, 0, 3, 5, 6}};
    TransformationMatrix matrix;
    matrix.m_matrix[0][0] = 2;
    const FloatQuad quad{{1, 2}, {3, 2}, {3, 4}, {1, 4}};
    const Items quads{&quad, 1, 1}, rects{&rect, 1, 1};
    FillStack();
    Require(isClean(As<RectBits APS5_VABI(const AffineTransform*, const RectBits&)>(&_ZNK7WebCore15AffineTransform7mapRectERKNS_9FloatRectE)(&scale, rect)));
    FillStack();
    Require(isClean(As<RectBits APS5_VABI(const TransformationMatrix*, const RectBits&)>(&_ZNK7WebCore20TransformationMatrix7mapRectERKNS_9FloatRectE)(&matrix, rect)));
    FillStack();
    Require(isClean(As<RectBits APS5_VABI(const RectBits&, float)>(&_ZN7WebCore25encloseRectToDevicePixelsERKNS_9FloatRectEf)(rect, 2)));
    FillStack();
    Require(isClean(As<RectBits APS5_VABI(const FloatQuad*)>(&_ZNK7WebCore9FloatQuad11boundingBoxEv)(&quad)));
    FillStack();
    Require(isClean(As<RectBits APS5_VABI(const Items&)>(&_ZN7WebCore19unitedBoundingBoxesERKN3WTF6VectorINS_9FloatQuadELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE)(quads)));
    FillStack();
    Require(isClean(As<RectBits APS5_VABI(const Items&)>(&_ZN7WebCore9unionRectERKN3WTF6VectorINS_9FloatRectELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE)(rects)));
    FillStack();
    Require(!As<SizeBits APS5_VABI(const AffineTransform*, const SizeBits&)>(&_ZNK7WebCore15AffineTransform7mapSizeERKNS_9FloatSizeE)(&scale, rect.size).flags);
    FillStack();
    Require(!As<SizeBits APS5_VABI(const SizeBits*, const SizeBits&, const SizeBits&)>(&_ZNK7WebCore9FloatSize18constrainedBetweenERKS0_S2_)(&rect.size, rect.size, rect.size).flags);
}

static std::uintptr_t ExportAddress(const char* name) {
#if defined(_WIN32)
    return reinterpret_cast<std::uintptr_t>(GetProcAddress(GetModuleHandleW(L"libSceNKWebKit.prx"), name));
#else
    return reinterpret_cast<std::uintptr_t>(dlsym(RTLD_DEFAULT, name));
#endif
}

static void TestMemberPointers() {
    for (const char* const name : {
             "_ZN7WebCore19unitedBoundingBoxesERKN3WTF6VectorINS_9FloatQuadELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE",
             "_ZN7WebCore25computeViewportAttributesENS_17ViewportArgumentsEiiifNS_7IntSizeE",
             "_ZN7WebCore25encloseRectToDevicePixelsERKNS_9FloatRectEf",
             "_ZN7WebCore36largestRectWithAspectRatioInsideRectEfRKNS_9FloatRectE",
             "_ZN7WebCore37smallestRectWithAspectRatioAroundRectEfRKNS_9FloatRectE",
             "_ZN7WebCore9unionRectERKN3WTF6VectorINS_9FloatRectELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEE",
             "_ZNK7WebCore15AffineTransform7mapRectERKNS_9FloatRectE",
             "_ZNK7WebCore15AffineTransform7mapSizeERKNS_9FloatSizeE",
             "_ZNK7WebCore20TransformationMatrix7mapRectERKNS_9FloatRectE",
             "_ZNK7WebCore9FloatQuad11boundingBoxEv",
             "_ZNK7WebCore9FloatSize18constrainedBetweenERKS0_S2_",
         }) {
        const std::uintptr_t address = ExportAddress(name);
        Require(address && !(address & 1));
    }
}

int main() {
    static_assert(sizeof(Size8) == 8 && sizeof(Rect<Size8>) == 16);
    static_assert(sizeof(Size12) == 12 && sizeof(Rect<Size12>) == 20);
    TestProgram<Size8>(0x05000000, true);
    TestProgram<Size12>(0x08000000, false);
    TestPadding();
    TestProgram<Size8>(0x09000000, false);
    TestMemberPointers();
    std::puts("FloatSizeAbi passed");
    return 0;
}
