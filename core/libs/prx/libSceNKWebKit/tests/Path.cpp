#include "prx/libSceNKWebKit/include/PathExports.hpp"
#include "prx/libSceNKWebKit/tests/CutGuest.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libcairo/include/Context.hpp"
#include "prx/libcairo/include/Surface.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <vector>

using namespace NKWebKit::WebCoreAbi;
using WebCore::FloatPoint;

static void Check(bool value, int line) {
    if (value) return;
    std::fprintf(stderr, "Path check failed at line %d\n", line);
    std::abort();
}
#define Require(value) Check((value), __LINE__)

static bool IsPoint(const FloatPoint& point, float x, float y) {
    return point.m_x == x && point.m_y == y;
}

static bool HasBounds(const Path& path, float x, float y, float width, float height) {
    struct Bounds {
        FloatPoint location;
        bool hasIntrinsicWidth;
        bool hasIntrinsicHeight;
        float width;
        float height;
    };
    using FastBoundingRect = Bounds(APS5_VABI*)(const Path*);
    const Bounds bounds = reinterpret_cast<FastBoundingRect>(&_ZNK7WebCore4Path16fastBoundingRectEv)(&path);
    return IsPoint(bounds.location, x, y) && !bounds.hasIntrinsicWidth && !bounds.hasIntrinsicHeight && bounds.width == width && bounds.height == height;
}

template<typename TValue>
static TValue Read(const void* object, std::size_t offset) {
    TValue value;
    std::memcpy(&value, static_cast<const char*>(object) + offset, sizeof(value));
    return value;
}

static bool HasElements(const Path& path) {
    return Read<bool>(&path, 24);
}

static std::uint32_t CapacityOf(const Path& path) {
    return Read<std::uint32_t>(&path, 16);
}

static std::uint32_t SizeOf(const Path& path) {
    return Read<std::uint32_t>(&path, 20);
}

struct Collector {
    PathFunctionWrapper wrapper;
    std::vector<PathElement> elements;
};

static void APS5_VABI Collect(PathFunctionWrapper* self, const PathElement& element) {
    reinterpret_cast<Collector*>(self)->elements.push_back(element);
}

static std::vector<PathElement> ElementsOf(const Path& path) {
    const PathFunctionVtable vtable{nullptr, nullptr, Collect};
    Collector collector{{&vtable}, {}};
    const PathFunction function{&collector.wrapper};
    _ZNK7WebCore4Path5applyERKN3WTF8FunctionIFvRKNS_11PathElementEEEE(&path, function);
    Require(_ZNK7WebCore4Path12elementCountEv(&path) == collector.elements.size());
    return collector.elements;
}

static constexpr auto AddUniform = &_ZN7WebCore4Path14addRoundedRectERKNS_9FloatRectERKNS_9FloatSizeENS0_19RoundedRectStrategyE;
static constexpr auto AddCorners = &_ZN7WebCore4Path14addRoundedRectERKNS_16FloatRoundedRectENS0_19RoundedRectStrategyE;

static void TestRoundedRects() {
    using Type = PathElementType;
    using WebCore::FloatRect613;
    using WebCore::FloatRoundedRect613;
    using WebCore::FloatSize613;
    Path path;
    _ZN7WebCore4PathC1Ev(&path);
    const FloatRect613 rect{{2, 3}, {30, 20}};
    const FloatRoundedRect613 rounded{rect, {{4, 3}, {6, 5}, {7, 4}, {8, 9}}};
    for (const FloatSize613 size : {FloatSize613{0, 10}, FloatSize613{5, -1}}) {
        const FloatRect613 empty{{1, 2}, size};
        AddUniform(&path, empty, {2, 3}, 0);
        AddCorners(&path, {empty, rounded.m_radii}, 1);
        Require(!path.context && ElementsOf(path).empty());
    }

    const auto checkCurve = [](const PathElement& element, FloatPoint first, FloatPoint second, FloatPoint end) {
        const auto nearPoint = [](FloatPoint a, FloatPoint b) {
            return std::abs(a.m_x - b.m_x) < 0.00001f && std::abs(a.m_y - b.m_y) < 0.00001f;
        };
        Require(element.type == Type::CurveTo);
        Require(nearPoint(element.points[0], first) && nearPoint(element.points[1], second));
        Require(IsPoint(element.points[2], end.m_x, end.m_y));
    };
    for (const std::uint8_t strategy : {0, 1}) {
        _ZN7WebCore4Path5clearEv(&path);
        AddCorners(&path, rounded, strategy);
        const auto steps = ElementsOf(path);
        Require(steps.size() == 11 && HasBounds(path, 2, 3, 30, 20));
        Require(steps[0].type == Type::MoveTo && IsPoint(steps[0].points[0], 6, 3));
        Require(steps[1].type == Type::LineTo && IsPoint(steps[1].points[0], 26, 3));
        checkCurve(steps[2], {29.31371f, 3}, {32, 5.238575f}, {32, 8});
        Require(steps[3].type == Type::LineTo && IsPoint(steps[3].points[0], 32, 14));
        checkCurve(steps[4], {32, 18.970565f}, {28.41828f, 23}, {24, 23});
        Require(steps[5].type == Type::LineTo && IsPoint(steps[5].points[0], 9, 23));
        checkCurve(steps[6], {5.134005f, 23}, {2, 21.20914f}, {2, 19});
        Require(steps[7].type == Type::LineTo && IsPoint(steps[7].points[0], 2, 6));
        checkCurve(steps[8], {2, 4.343145f}, {3.79086f, 3}, {6, 3});
        Require(steps[9].type == Type::CloseSubpath && steps[10].type == Type::MoveTo && IsPoint(steps[10].points[0], 6, 3));
    }

    const auto checkUniform = [&](FloatSize613 size, float startX, float endY) {
        _ZN7WebCore4Path5clearEv(&path);
        AddUniform(&path, rect, size, 0);
        const auto steps = ElementsOf(path);
        Require(steps.size() == 11 && IsPoint(steps[0].points[0], startX, 3));
        Require(steps[2].type == Type::CurveTo && IsPoint(steps[2].points[2], 32, endY));
    };
    checkUniform({-1, 12}, 14, 13);
    checkUniform({5, -2}, 7, 8);
    checkUniform({25, 40}, 17, 13);
    checkUniform({0, 4}, 2, 7);
    checkUniform({3, 0}, 5, 3);
    _ZN7WebCore4Path5clearEv(&path);
    AddUniform(&path, rect, {-1, -2}, 1);
    const auto square = ElementsOf(path);
    Require(square.size() == 7 && square[4].type == Type::LineTo && IsPoint(square[4].points[0], 2, 3));
    Require(square[5].type == Type::CloseSubpath && square[6].type == Type::MoveTo);

    const auto checkFallback = [&](FloatRoundedRect613::Radii radii) {
        _ZN7WebCore4Path5clearEv(&path);
        AddCorners(&path, {rect, radii}, 0);
        const auto steps = ElementsOf(path);
        Require(steps.size() == 6 && HasBounds(path, 2, 3, 30, 20));
        Require(steps[0].type == Type::MoveTo && IsPoint(steps[0].points[0], 2, 3));
        Require(steps[1].type == Type::LineTo && IsPoint(steps[1].points[0], 32, 3));
        Require(steps[2].type == Type::LineTo && IsPoint(steps[2].points[0], 32, 23));
        Require(steps[3].type == Type::LineTo && IsPoint(steps[3].points[0], 2, 23));
        Require(steps[4].type == Type::CloseSubpath && steps[5].type == Type::MoveTo && IsPoint(steps[5].points[0], 2, 3));
    };
    checkFallback({{16, 1}, {15, 1}, {}, {}});
    checkFallback({{}, {}, {17, 1}, {14, 1}});
    checkFallback({{1, 11}, {}, {1, 10}, {}});
    checkFallback({{}, {1, 11}, {}, {1, 10}});
    checkFallback({{}, {}, {-1, 1}, {}});

    _ZN7WebCore4Path5clearEv(&path);
    const FloatRect613 narrow{{131072, 3}, {0.003f, 10}};
    cairo_rectangle(path.context, narrow.x(), narrow.y(), narrow.width(), narrow.height());
    const auto reference = _ZNK7WebCore4Path16fastBoundingRectEv(&path);
    Require(reference.width() == 1.0f / 256);
    _ZN7WebCore4Path5clearEv(&path);
    AddCorners(&path, {narrow, {{1, 1}, {}, {}, {}}}, 0);
    Require(HasBounds(path, reference.x(), reference.y(), reference.width(), reference.height()));
    const auto retained = ElementsOf(path);
    Require(retained.size() == 6 && IsPoint(retained[1].points[0], 131072, 3));
    Require(IsPoint(retained[2].points[0], 131072, 13) && IsPoint(retained[3].points[0], 131072, 13));

    _ZN7WebCore4Path5clearEv(&path);
    path.elements.reset();
    AddCorners(&path, rounded, 1);
    Require(!HasElements(path) && HasBounds(path, 2, 3, 30, 20));
    const auto walked = ElementsOf(path);
    Require(walked.size() == 11 && walked[2].type == Type::CurveTo && IsPoint(walked[2].points[2], 32, 8));
    _ZN7WebCore4PathD1Ev(&path);
}

static void TestDrawing(Path& path) {
    Require(_ZNK7WebCore4Path6isNullEv(&path) && HasElements(path) && HasBounds(path, 0, 0, 0, 0));
    _ZN7WebCore4Path6moveToERKNS_10FloatPointE(&path, {1, 2});
    _ZN7WebCore4Path9addLineToERKNS_10FloatPointE(&path, {4, -2});
    _ZN7WebCore4Path14addQuadCurveToERKNS_10FloatPointES3_(&path, {4, 4}, {10, 4});
    _ZN7WebCore4Path16addBezierCurveToERKNS_10FloatPointES3_S3_(&path, {10, 5}, {11, 6}, {12, 7});
    _ZN7WebCore4Path12closeSubpathEv(&path);
    Require(!_ZNK7WebCore4Path6isNullEv(&path) && HasBounds(path, 1, -2, 11, 9));
    const std::vector<PathElement> elements = ElementsOf(path);
    Require(elements.size() == 6 && CapacityOf(path) == 16);
    for (int i = 0; i < 5; ++i) Require(elements[i].type == static_cast<PathElementType>(i));
    Require(IsPoint(elements[2].points[0], 4, 4) && IsPoint(elements[2].points[1], 10, 4) && IsPoint(elements[2].points[2], 0, 0));
    Require(IsPoint(elements[3].points[2], 12, 7));
    const auto* const stored = Read<const char*>(&path, 8);
    Require(SizeOf(path) == 6 && Read<std::uint8_t>(stored, 24) == 0 && Read<std::uint8_t>(stored, 28 + 24) == 1 && Read<float>(stored, 28) == 4);
    Require(elements[5].type == PathElementType::MoveTo && IsPoint(elements[5].points[0], 1, 2));
}

static void TestCopies(Path& path) {
    Path copy;
    _ZN7WebCore4PathC1ERKS0_(&copy, path);
    Require(copy.context && copy.context != path.context);
    Require(CapacityOf(copy) == 6 && HasElements(copy) && ElementsOf(copy).size() == 6 && HasBounds(copy, 1, -2, 11, 9));
    Require(_ZN7WebCore4PathaSERKS0_(&copy, path) == &copy && CapacityOf(copy) == 6 && SizeOf(copy) == 6);

    Path moved;
    _ZN7WebCore4PathC2EOS0_(&moved, copy);
    Require(_ZNK7WebCore4Path6isNullEv(&copy) && HasElements(copy) && !SizeOf(copy) && !CapacityOf(copy) && ElementsOf(moved).size() == 6);
    _ZN7WebCore4Path14addQuadCurveToERKNS_10FloatPointES3_(&copy, {3, 3}, {6, 0});
    _ZN7WebCore4Path12closeSubpathEv(&copy);
    Require(ElementsOf(copy).size() == 3 && ElementsOf(copy)[0].type == PathElementType::QuadCurveTo);
    copy.elements.reset();
    const std::vector<PathElement> walked = ElementsOf(copy);
    Require(walked.size() == 4 && walked[1].type == PathElementType::CurveTo && walked[2].type == PathElementType::CloseSubpath);
    Require(IsPoint(walked[0].points[0], 2, 2) && IsPoint(walked[1].points[0], 2, 2));
    Require(IsPoint(walked[1].points[1], 4, 2) && IsPoint(walked[1].points[2], 6, 0));
    _ZN7WebCore4Path9addLineToERKNS_10FloatPointE(&copy, {7, 7});
    Path withoutElements;
    _ZN7WebCore4PathC1ERKS0_(&withoutElements, copy);
    Require(!HasElements(withoutElements) && ElementsOf(withoutElements).size() == 5);

    Require(_ZN7WebCore4PathaSEOS0_(&copy, moved) == &copy);
    Require(!moved.context && HasElements(moved) && !SizeOf(moved) && ElementsOf(copy).size() == 6);
    Require(_ZN7WebCore4PathaSEOS0_(&copy, withoutElements) == &copy && !HasElements(copy) && ElementsOf(copy).size() == 5);
    _ZN7WebCore4PathaSERKS0_(&copy, path);
    Require(HasElements(copy) && ElementsOf(copy).size() == 6);
    Path other;
    _ZN7WebCore4PathC1Ev(&other);
    _ZN7WebCore4Path6moveToERKNS_10FloatPointE(&other, {40, 50});
    Require(HasBounds(other, 40, 50, 0, 0));
    _ZN7WebCore4PathaSEOS0_(&other, copy);
    Require(!copy.context && SizeOf(copy) == 1 && SizeOf(other) == 6);
    _ZN7WebCore4PathaSEOS0_(&copy, other);
    Path target;
    _ZN7WebCore4PathC1ERKS0_(&target, path);
    _ZN7WebCore4PathaSERKS0_(&target, moved);
    Require(!target.context && HasElements(target) && !SizeOf(target) && !CapacityOf(target));
    _ZN7WebCore4Path5clearEv(&copy);
    Require(copy.context && HasElements(copy) && !CapacityOf(copy) && ElementsOf(copy).empty());
    _ZN7WebCore4PathaSERKS0_(&copy, moved);
    Require(!copy.context && HasElements(copy));
    Path fromNull;
    _ZN7WebCore4PathC2ERKS0_(&fromNull, copy);
    Require(!fromNull.context && !HasElements(fromNull));
    for (Path* item : {&copy, &moved, &withoutElements, &other, &target, &fromNull}) _ZN7WebCore4PathD2Ev(item);
}

static void TestEmptySubpath() {
    Path path;
    _ZN7WebCore4PathC1Ev(&path);
    _ZN7WebCore4Path12closeSubpathEv(&path);
    const std::vector<PathElement> elements = ElementsOf(path);
    Require(HasElements(path) && elements.size() == 1 && elements[0].type == PathElementType::CloseSubpath);
    _ZN7WebCore4PathD1Ev(&path);
}

static bool HasScale(const Path& path, double scale) {
    CairoMatrix matrix{};
    cairo_get_matrix(path.context, &matrix);
    return matrix.xx == scale && matrix.yy == scale && matrix.xy == 0 && matrix.yx == 0 && matrix.x0 == 0 && matrix.y0 == 0;
}

static void TestMatrix() {
    Path path;
    _ZN7WebCore4PathC2Ev(&path);
    _ZN7WebCore4Path6moveToERKNS_10FloatPointE(&path, {2, 4});
    _ZN7WebCore4Path9addLineToERKNS_10FloatPointE(&path, {6, 12});
    Require(HasScale(path, 1));
    cairo_scale(path.context, 2, 2);
    Require(HasBounds(path, 1, 2, 2, 4));

    Path copy;
    _ZN7WebCore4PathC1ERKS0_(&copy, path);
    Require(HasScale(copy, 2) && HasBounds(copy, 1, 2, 2, 4));
    _ZN7WebCore4Path5clearEv(&copy);
    Require(HasScale(copy, 1) && HasBounds(copy, 0, 0, 0, 0));
    _ZN7WebCore4Path9addLineToERKNS_10FloatPointE(&copy, {30, 40});
    Require(HasBounds(copy, 0, 0, 0, 0));
    _ZN7WebCore4PathaSERKS0_(&copy, path);
    Require(HasScale(copy, 2) && HasBounds(copy, 1, 2, 2, 4));
    _ZN7WebCore4PathD2Ev(&copy);
    _ZN7WebCore4PathD1Ev(&path);
}

static void APS5_VABI CountDestroyed(void* count) {
    ++*static_cast<int*>(count);
}

static void TestSurfaceEndsWithPath() {
    Path path;
    _ZN7WebCore4PathC1Ev(&path);
    _ZN7WebCore4Path6moveToERKNS_10FloatPointE(&path, {1, 2});
    static const CairoUserDataKey key{};
    int destroyed = 0;
    Require(cairo_surface_set_user_data(cairo_get_target(path.context), &key, &destroyed, CountDestroyed) == 0);
    Path copy;
    _ZN7WebCore4PathC1ERKS0_(&copy, path);
    Require(cairo_get_target(copy.context) != cairo_get_target(path.context) && destroyed == 0);
    _ZN7WebCore4PathD1Ev(&path);
    Require(destroyed == 1);
    _ZN7WebCore4PathD1Ev(&copy);
}

template<typename TFunction>
static bool Stops(TFunction function) {
    const auto before = NotImplementedCalls_nid_no_patch();
    try {
        function();
    } catch (const std::runtime_error&) {
        return NotImplementedCalls_nid_no_patch() == before + 1;
    }
    return false;
}

static void TestOtherVersions(Path& path) {
    const FloatPoint point{1, 2};
    alignas(8) unsigned char storage[64]{};
    Path& target = *reinterpret_cast<Path*>(storage);
    const PathFunctionVtable vtable{nullptr, nullptr, Collect};
    Collector collector{{&vtable}, {}};
    const PathFunction function{&collector.wrapper};
    for (const std::uint32_t version : {0x05000000U, 0x09000000U}) {
        ProgramSdkVersion::Set(version);
        Require(Stops([&] { _ZN7WebCore4PathC1Ev(&target); }) && Stops([&] { _ZN7WebCore4PathC2Ev(&target); }));
        Require(Stops([&] { _ZN7WebCore4PathC1EOS0_(&target, path); }) && Stops([&] { _ZN7WebCore4PathC2EOS0_(&target, path); }));
        Require(Stops([&] { _ZN7WebCore4PathC1ERKS0_(&target, path); }) && Stops([&] { _ZN7WebCore4PathC2ERKS0_(&target, path); }));
        Require(Stops([&] { _ZN7WebCore4PathD1Ev(&path); }) && Stops([&] { _ZN7WebCore4PathD2Ev(&path); }));
        Require(Stops([&] { _ZN7WebCore4PathaSEOS0_(&target, path); }) && Stops([&] { _ZN7WebCore4PathaSERKS0_(&target, path); }));
        Require(Stops([&] { _ZN7WebCore4Path5clearEv(&path); }) && Stops([&] { _ZNK7WebCore4Path6isNullEv(&path); }));
        Require(Stops([&] { _ZNK7WebCore4Path12elementCountEv(&path); }) && Stops([&] { _ZNK7WebCore4Path16fastBoundingRectEv(&path); }));
        Require(Stops([&] { _ZNK7WebCore4Path5applyERKN3WTF8FunctionIFvRKNS_11PathElementEEEE(&path, function); }));
        Require(Stops([&] { _ZN7WebCore4Path6moveToERKNS_10FloatPointE(&path, point); }));
        Require(Stops([&] { _ZN7WebCore4Path9addLineToERKNS_10FloatPointE(&path, point); }));
        Require(Stops([&] { _ZN7WebCore4Path14addQuadCurveToERKNS_10FloatPointES3_(&path, point, point); }));
        Require(Stops([&] { _ZN7WebCore4Path16addBezierCurveToERKNS_10FloatPointES3_S3_(&path, point, point, point); }));
        Require(Stops([&] { _ZN7WebCore4Path12closeSubpathEv(&path); }));
        Require(Stops([&] { AddUniform(&path, {{1, 2}, {10, 8}}, {2, 2}, 0); }));
        Require(Stops([&] { AddCorners(&path, {{{1, 2}, {10, 8}}, {}}, 1); }));
    }
    ProgramSdkVersion::Set(0x08000000);
    Require(collector.elements.empty() && ElementsOf(path).size() == 6);
    for (const unsigned char byte : storage) Require(!byte);
}

static void TestUnreachableArguments(Path& path) {
    const FloatPoint point{1, 2};
    CutGuest<FloatPoint> cutPoint(point);
    CutGuest<Path> cutPath;
    CutGuest<PathFunction> cutFunction;
    const auto refusesPath = [&](auto function) { Require(RefusesGuest([&] { function(cutPath.Get()); }) && cutPath.IsUntouched()); };
    const auto refusesPoint = [&](auto function) { Require(RefusesGuest(function) && ElementsOf(path).size() == 6); };
    refusesPath(&_ZN7WebCore4PathC1Ev);
    refusesPath(&_ZN7WebCore4PathC2Ev);
    refusesPath(&_ZN7WebCore4PathD1Ev);
    refusesPath(&_ZN7WebCore4PathD2Ev);
    refusesPath(&_ZN7WebCore4Path5clearEv);
    refusesPath(&_ZN7WebCore4Path12closeSubpathEv);
    const WebCore::FloatRoundedRect613 rounded{{{1, 2}, {10, 8}}, {{2, 2}, {}, {}, {}}};
    CutGuest<WebCore::FloatRoundedRect613> cutRounded(rounded);
    CutGuest<WebCore::FloatRect613> cutRect(rounded.m_rect);
    CutGuest<WebCore::FloatSize613> cutSize(rounded.m_radii.m_topLeft);
    refusesPath([&](Path* self) { AddCorners(self, rounded, 0); });
    refusesPath([&](Path* self) { AddUniform(self, rounded.m_rect, {2, 2}, 1); });
    refusesPoint([&] { AddCorners(&path, *cutRounded, 0); });
    refusesPoint([&] { AddUniform(&path, *cutRect, {2, 2}, 0); });
    refusesPoint([&] { AddUniform(&path, rounded.m_rect, *cutSize, 0); });
    refusesPath(&_ZNK7WebCore4Path6isNullEv);
    refusesPath(&_ZNK7WebCore4Path12elementCountEv);
    refusesPath(&_ZNK7WebCore4Path16fastBoundingRectEv);
    refusesPath([&](Path* self) { _ZN7WebCore4Path6moveToERKNS_10FloatPointE(self, point); });
    refusesPath([&](Path* self) { _ZN7WebCore4Path9addLineToERKNS_10FloatPointE(self, point); });
    refusesPath([&](Path* self) { _ZN7WebCore4Path14addQuadCurveToERKNS_10FloatPointES3_(self, point, point); });
    refusesPath([&](Path* self) { _ZN7WebCore4Path16addBezierCurveToERKNS_10FloatPointES3_S3_(self, point, point, point); });
    for (const auto move : {&_ZN7WebCore4PathC1EOS0_, &_ZN7WebCore4PathC2EOS0_}) {
        refusesPath([&](Path* self) { move(self, path); });
        refusesPoint([&] { move(&path, *cutPath); });
    }
    for (const auto copy : {&_ZN7WebCore4PathC1ERKS0_, &_ZN7WebCore4PathC2ERKS0_}) {
        refusesPath([&](Path* self) { copy(self, path); });
        refusesPoint([&] { copy(&path, *cutPath); });
    }
    refusesPath([&](Path* self) { _ZN7WebCore4PathaSEOS0_(self, path); });
    refusesPoint([&] { _ZN7WebCore4PathaSEOS0_(&path, *cutPath); });
    refusesPath([&](Path* self) { _ZN7WebCore4PathaSERKS0_(self, path); });
    refusesPoint([&] { _ZN7WebCore4PathaSERKS0_(&path, *cutPath); });
    refusesPoint([&] { _ZNK7WebCore4Path5applyERKN3WTF8FunctionIFvRKNS_11PathElementEEEE(&path, *cutFunction); });
    refusesPoint([&] { _ZN7WebCore4Path6moveToERKNS_10FloatPointE(&path, *cutPoint); });
    refusesPoint([&] { _ZN7WebCore4Path9addLineToERKNS_10FloatPointE(&path, *cutPoint); });
    refusesPoint([&] { _ZN7WebCore4Path14addQuadCurveToERKNS_10FloatPointES3_(&path, *cutPoint, point); });
    refusesPoint([&] { _ZN7WebCore4Path14addQuadCurveToERKNS_10FloatPointES3_(&path, point, *cutPoint); });
    refusesPoint([&] { _ZN7WebCore4Path16addBezierCurveToERKNS_10FloatPointES3_S3_(&path, *cutPoint, point, point); });
    refusesPoint([&] { _ZN7WebCore4Path16addBezierCurveToERKNS_10FloatPointES3_S3_(&path, point, *cutPoint, point); });
    refusesPoint([&] { _ZN7WebCore4Path16addBezierCurveToERKNS_10FloatPointES3_S3_(&path, point, point, *cutPoint); });
}

int main() {
    ProgramSdkVersion::Set(0x08000000);
    alignas(Path) unsigned char storage[sizeof(Path)];
    std::memset(storage, 0xAA, sizeof(storage));
    Path& path = *reinterpret_cast<Path*>(storage);
    _ZN7WebCore4PathC1Ev(&path);
    TestDrawing(path);
    TestRoundedRects();
    TestCopies(path);
    TestEmptySubpath();
    TestMatrix();
    TestSurfaceEndsWithPath();
    TestOtherVersions(path);
    TestUnreachableArguments(path);
    _ZN7WebCore4PathD1Ev(&path);
}
