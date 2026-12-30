#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/tests/ProgramSdkVersion.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <emmintrin.h>
#ifdef __APPLE__
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "WebCore geometry check failed at line %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static bool AlmostEqual(float a, float b, float eps = 1e-4f) {
    return std::abs(a - b) <= eps;
}

static bool AlmostEqual(double a, double b, double eps = 1e-6) {
    return std::abs(a - b) <= eps;
}

template <typename Function>
static bool FaultsAsNotImplemented(Function function, const char* name) {
    try {
        static_cast<void>(function());
    } catch (const std::runtime_error& error) {
        return std::string(error.what()) == std::string(name) + " not implemented";
    }
    return false;
}

static void* MapReadOnlyPage() {
#ifdef _WIN32
    void* page = VirtualAlloc(nullptr, 4096, MEM_RESERVE | MEM_COMMIT, PAGE_READONLY);
    Require(page != nullptr);
#else
    void* page = mmap(nullptr, 4096, PROT_READ, MAP_ANON | MAP_PRIVATE, -1, 0);
    Require(page != MAP_FAILED);
#endif
    return page;
}

static void UnmapPage(void* page) {
#ifdef _WIN32
    Require(VirtualFree(page, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(page, 4096) == 0);
#endif
}

template <typename T>
class MappedObject {
public:
    MappedObject() {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        const std::size_t page = info.dwPageSize;
        size_ = ((sizeof(T) + page - 1) / page) * page;
        base_ = VirtualAlloc(nullptr, size_, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        Require(base_ != nullptr);
#else
        const std::size_t page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
        size_ = ((sizeof(T) + page - 1) / page) * page;
        base_ = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(base_ != MAP_FAILED);
#endif
        new (base_) T{};
    }
    ~MappedObject() {
        if (!base_)
            return;
        get()->~T();
#ifdef _WIN32
        VirtualFree(base_, 0, MEM_RELEASE);
#else
        munmap(base_, size_);
#endif
    }
    MappedObject(const MappedObject&) = delete;
    MappedObject& operator=(const MappedObject&) = delete;
    T* get() const { return static_cast<T*>(base_); }
    T& ref() const { return *get(); }

private:
    void* base_ = nullptr;
    std::size_t size_ = 0;
};

static std::uintptr_t g_expectedHostWriteAddress = 0;
static std::size_t g_expectedHostWriteSize = 0;
static std::size_t g_expectedHostWriteHits = 0;

static void ClobberErrnoHostWriteHook(std::uintptr_t address, std::size_t bytes) {
    if (address == g_expectedHostWriteAddress && bytes == g_expectedHostWriteSize)
        ++g_expectedHostWriteHits;
    errno = EIO;
}

struct ScopedHostWriteHook {
    ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(&ClobberErrnoHostWriteHook);
    }
    ~ScopedHostWriteHook() {
        GuestArena::GuestArenaSetHostWriteHook_nid_no_patch(nullptr);
    }
};

static void TestFindIntersection() {
    using Point = WebCore::FloatPoint;
    using Intersection = bool (APS5_VABI *)(const Point*, const Point*, const Point*, const Point*, Point*);
    const Intersection intersect = _ZN7WebCore16findIntersectionERKNS_10FloatPointES2_S2_S2_RS0_;
    const Point a{0, 1}, b{2, 5}, c{0, 7}, d{2, 1};
    const Point top{4, 3}, bottom{4, -2};
    const Point parallel{2, 11};
    const Point sentinel{-17, 39};
    struct Program { std::uint32_t sdk; bool usesSlope; };
    constexpr Program programs[] = {{0x05ffffff, true}, {0x06000000, true}, {0, true}, {0x09000000, false}};
    for (const auto& [sdk, usesSlope] : programs) {
        ProgramSdkVersion::Set(sdk);
        Point out = sentinel;
        Require(intersect(&a, &b, &c, &d, &out));
        Require(AlmostEqual(out.m_x, 1.2f) && AlmostEqual(out.m_y, 3.4f));

        Require(intersect(&top, &bottom, &a, &b, &out));
        Require(out.m_x == 4 && out.m_y == 9);
        Point alias = a;
        Require(intersect(&alias, &b, &bottom, &top, &alias));
        Require(alias.m_x == 4 && alias.m_y == 9);

        out = sentinel;
        Require(!intersect(&a, &b, &c, &parallel, &out));
        Require(!intersect(&a, &b, &b, &a, &out));
        Require(!intersect(&top, &bottom, &a, &c, &out));
        Require(out.m_x == sentinel.m_x && out.m_y == sentinel.m_y);

        Require(intersect(&top, &top, &a, &b, &out) == usesSlope);
        Require(out.m_x == (usesSlope ? 4 : sentinel.m_x) && out.m_y == (usesSlope ? 9 : sentinel.m_y));
        out = sentinel;
        Require(intersect(&a, &b, &top, &top, &out) == usesSlope);
        Require(out.m_x == (usesSlope ? 4 : sentinel.m_x) && out.m_y == (usesSlope ? 9 : sentinel.m_y));

        constexpr float tiny = 0x1p-80f;
        const Point origin{}, right{tiny, 0}, above{0, tiny}, diagonal{tiny, tiny};
        out = sentinel;
        Require(intersect(&origin, &diagonal, &above, &right, &out) == usesSlope);
        Require(out.m_x == (usesSlope ? tiny / 2 : sentinel.m_x) && out.m_y == (usesSlope ? tiny / 2 : sentinel.m_y));
    }

    constexpr auto name = "_ZN7WebCore16findIntersectionERKNS_10FloatPointES2_S2_S2_RS0_";
    Point out = sentinel;
    Require(FaultsAsNotImplemented([&] { return intersect(&a, &b, &c, nullptr, &out); }, name));
    Require(out.m_x == sentinel.m_x && out.m_y == sentinel.m_y);
    auto* readOnly = static_cast<Point*>(MapReadOnlyPage());
    Require(!intersect(&a, &b, &c, &parallel, readOnly));
    Require(FaultsAsNotImplemented([&] { return intersect(&a, &b, &c, &d, readOnly); }, name));
    UnmapPage(readOnly);
}

static void TestFloatPoint() {
    WebCore::FloatPoint np = _ZN7WebCore10FloatPoint15narrowPrecisionEdd(12.345, 67.890);
    Require(AlmostEqual(np.m_x, 12.345f));
    Require(AlmostEqual(np.m_y, 67.890f));

    WebCore::FloatPoint norm{3.0f, 4.0f};
    _ZN7WebCore10FloatPoint9normalizeEv(&norm);
    Require(AlmostEqual(norm.m_x, 0.6f));
    Require(AlmostEqual(norm.m_y, 0.8f));

    WebCore::FloatPoint zeroNorm{0.0f, 0.0f};
    _ZN7WebCore10FloatPoint9normalizeEv(&zeroNorm);
    Require(AlmostEqual(zeroNorm.m_x, 0.0f));
    Require(AlmostEqual(zeroNorm.m_y, 0.0f));

    WebCore::IntPoint ip{10, 25};
    WebCore::FloatPoint fp1;
    _ZN7WebCore10FloatPointC1ERKNS_8IntPointE(&fp1, ip);
    Require(AlmostEqual(fp1.m_x, 10.0f));
    Require(AlmostEqual(fp1.m_y, 25.0f));

    WebCore::FloatPoint fp2;
    _ZN7WebCore10FloatPointC2ERKNS_8IntPointE(&fp2, ip);
    Require(AlmostEqual(fp2.m_x, 10.0f));
    Require(AlmostEqual(fp2.m_y, 25.0f));

    WebCore::AffineTransform at;
    _ZN7WebCore15AffineTransform9translateEdd(&at, 15.0, -5.0);
    WebCore::FloatPoint tp = _ZNK7WebCore10FloatPoint15matrixTransformERKNS_15AffineTransformE(&fp1, at);
    Require(AlmostEqual(tp.m_x, 25.0f));
    Require(AlmostEqual(tp.m_y, 20.0f));

    WebCore::TransformationMatrix tm;
    _ZN7WebCore20TransformationMatrix15scaleNonUniformEdd(&tm, 2.0, 3.0);
    WebCore::FloatPoint tmp = _ZNK7WebCore10FloatPoint15matrixTransformERKNS_20TransformationMatrixE(&fp1, tm);
    Require(AlmostEqual(tmp.m_x, 20.0f));
    Require(AlmostEqual(tmp.m_y, 75.0f));

    WebCore::FloatPoint minP{0.0f, 0.0f};
    WebCore::FloatPoint maxP{100.0f, 100.0f};
    WebCore::FloatPoint outP{-10.0f, 120.0f};
    WebCore::FloatPoint clamped = _ZNK7WebCore10FloatPoint18constrainedBetweenERKS0_S2_(&outP, minP, maxP);
    Require(AlmostEqual(clamped.m_x, 0.0f));
    Require(AlmostEqual(clamped.m_y, 100.0f));
}

static void TestFloatSize() {
    WebCore::FloatSize sz1{0.0f, 0.0f};
    Require(_ZNK7WebCore9FloatSize6isZeroEv(&sz1));
    WebCore::FloatSize sz2{1.0f, 0.0f};
    Require(!_ZNK7WebCore9FloatSize6isZeroEv(&sz2));

    WebCore::FloatSize minS{5.0f, 10.0f};
    WebCore::FloatSize maxS{50.0f, 60.0f};
    WebCore::FloatSize curS{1.0f, 100.0f};
    WebCore::FloatSize clamped = _ZNK7WebCore9FloatSize18constrainedBetweenERKS0_S2_(&curS, minS, maxS);
    Require(AlmostEqual(clamped.m_width, 5.0f));
    Require(AlmostEqual(clamped.m_height, 60.0f));
}

static void TestFloatSizeFromIntSize() {
    WebCore::IntSize dimensions{-17, 23};

    MappedObject<WebCore::FloatSize> c1Obj;
    auto& c1 = c1Obj.ref();
    _ZN7WebCore9FloatSizeC1ERKNS_7IntSizeE(&c1, dimensions);
    Require(c1.m_width == -17.0f);
    Require(c1.m_height == 23.0f);

    dimensions = {std::numeric_limits<int>::min(), std::numeric_limits<int>::max()};
    MappedObject<WebCore::FloatSize> c2Obj;
    auto& c2 = c2Obj.ref();
    _ZN7WebCore9FloatSizeC2ERKNS_7IntSizeE(&c2, dimensions);
    Require(c2.m_width == static_cast<float>(std::numeric_limits<int>::min()));
    Require(c2.m_height == static_cast<float>(std::numeric_limits<int>::max()));

    auto* readOnly = static_cast<WebCore::FloatSize*>(MapReadOnlyPage());
    {
        const ScopedHostWriteHook hook;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnly);
        g_expectedHostWriteSize = sizeof(WebCore::FloatSize);
        g_expectedHostWriteHits = 0;
        errno = 41;
        bool threw = false;
        try {
            _ZN7WebCore9FloatSizeC1ERKNS_7IntSizeE(readOnly, dimensions);
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        Require(threw);
        Require(g_expectedHostWriteHits == 1 && errno == 41);
    }
    UnmapPage(readOnly);
}

static void TestFloatRect() {
    WebCore::IntRect ir{WebCore::IntPoint{5, 10}, WebCore::IntSize{20, 30}};
    WebCore::FloatRect fr1;
    _ZN7WebCore9FloatRectC1ERKNS_7IntRectE(&fr1, ir);
    Require(AlmostEqual(fr1.m_location.m_x, 5.0f));
    Require(AlmostEqual(fr1.m_location.m_y, 10.0f));
    Require(AlmostEqual(fr1.m_size.m_width, 20.0f));
    Require(AlmostEqual(fr1.m_size.m_height, 30.0f));

    WebCore::FloatRect fr2;
    _ZN7WebCore9FloatRectC2ERKNS_7IntRectE(&fr2, ir);
    Require(AlmostEqual(fr2.m_location.m_x, 5.0f));
    Require(AlmostEqual(fr2.m_size.m_width, 20.0f));

    _ZN7WebCore9FloatRect5scaleEff(&fr1, 2.0f, 3.0f);
    Require(AlmostEqual(fr1.m_location.m_x, 10.0f));
    Require(AlmostEqual(fr1.m_location.m_y, 30.0f));
    Require(AlmostEqual(fr1.m_size.m_width, 40.0f));
    Require(AlmostEqual(fr1.m_size.m_height, 90.0f));

    WebCore::FloatRect rA{WebCore::FloatPoint{0.0f, 0.0f}, WebCore::FloatSize{10.0f, 10.0f}};
    WebCore::FloatRect rB{WebCore::FloatPoint{5.0f, 5.0f}, WebCore::FloatSize{15.0f, 15.0f}};
    _ZN7WebCore9FloatRect5uniteERKS0_(&rA, rB);
    Require(AlmostEqual(rA.m_location.m_x, 0.0f));
    Require(AlmostEqual(rA.m_location.m_y, 0.0f));
    Require(AlmostEqual(rA.m_size.m_width, 20.0f));
    Require(AlmostEqual(rA.m_size.m_height, 20.0f));

    WebCore::FloatRect rInter{WebCore::FloatPoint{0.0f, 0.0f}, WebCore::FloatSize{10.0f, 10.0f}};
    WebCore::FloatRect rOther{WebCore::FloatPoint{4.0f, 3.0f}, WebCore::FloatSize{10.0f, 10.0f}};
    _ZN7WebCore9FloatRect9intersectERKS0_(&rInter, rOther);
    Require(AlmostEqual(rInter.m_location.m_x, 4.0f));
    Require(AlmostEqual(rInter.m_location.m_y, 3.0f));
    Require(AlmostEqual(rInter.m_size.m_width, 6.0f));
    Require(AlmostEqual(rInter.m_size.m_height, 7.0f));

    WebCore::FloatRect rDisjoint{WebCore::FloatPoint{50.0f, 50.0f}, WebCore::FloatSize{10.0f, 10.0f}};
    Require(!_ZNK7WebCore9FloatRect10intersectsERKS0_(&rInter, rDisjoint));
    Require(!_ZNK7WebCore9FloatRect21inclusivelyIntersectsERKS0_(&rInter, rDisjoint));

    WebCore::FloatRect rTouch{WebCore::FloatPoint{10.0f, 3.0f}, WebCore::FloatSize{5.0f, 5.0f}};
    Require(!_ZNK7WebCore9FloatRect10intersectsERKS0_(&rInter, rTouch));
    Require(_ZNK7WebCore9FloatRect21inclusivelyIntersectsERKS0_(&rInter, rTouch));

    WebCore::FloatPoint insidePt{5.0f, 4.0f};
    Require(_ZNK7WebCore9FloatRect8containsERKNS_10FloatPointENS0_12ContainsModeE(
        &rInter, insidePt, 0u));
    WebCore::FloatPoint outsidePt{0.0f, 0.0f};
    Require(!_ZNK7WebCore9FloatRect8containsERKNS_10FloatPointENS0_12ContainsModeE(
        &rInter, outsidePt, 0u));

    WebCore::FloatRect smallInside{WebCore::FloatPoint{5.0f, 4.0f}, WebCore::FloatSize{2.0f, 2.0f}};
    Require(_ZNK7WebCore9FloatRect8containsERKS0_(&rInter, smallInside));

    WebCore::FloatRect rExt{WebCore::FloatPoint{10.0f, 10.0f}, WebCore::FloatSize{10.0f, 10.0f}};
    WebCore::FloatPoint rExtPoint{25.0f, 25.0f};
    _ZN7WebCore9FloatRect6extendERKNS_10FloatPointE(&rExt, rExtPoint);
    Require(AlmostEqual(rExt.m_location.m_x, 10.0f));
    Require(AlmostEqual(rExt.m_location.m_y, 10.0f));
    Require(AlmostEqual(rExt.m_size.m_width, 15.0f));
    Require(AlmostEqual(rExt.m_size.m_height, 15.0f));
}

static void TestFloatQuad() {
    WebCore::FloatQuad q{
        WebCore::FloatPoint{0.0f, 0.0f},
        WebCore::FloatPoint{10.0f, 0.0f},
        WebCore::FloatPoint{10.0f, 10.0f},
        WebCore::FloatPoint{0.0f, 10.0f}
    };
    WebCore::FloatRect bb = _ZNK7WebCore9FloatQuad11boundingBoxEv(&q);
    Require(AlmostEqual(bb.m_location.m_x, 0.0f));
    Require(AlmostEqual(bb.m_location.m_y, 0.0f));
    Require(AlmostEqual(bb.m_size.m_width, 10.0f));
    Require(AlmostEqual(bb.m_size.m_height, 10.0f));

    Require(_ZNK7WebCore9FloatQuad13isRectilinearEv(&q));

    WebCore::FloatPoint inside{5.0f, 5.0f};
    WebCore::FloatPoint outside{15.0f, 5.0f};
    Require(_ZNK7WebCore9FloatQuad13containsPointERKNS_10FloatPointE(&q, inside));
    Require(!_ZNK7WebCore9FloatQuad13containsPointERKNS_10FloatPointE(&q, outside));

    WebCore::FloatQuad smallQ{
        WebCore::FloatPoint{2.0f, 2.0f},
        WebCore::FloatPoint{8.0f, 2.0f},
        WebCore::FloatPoint{8.0f, 8.0f},
        WebCore::FloatPoint{2.0f, 8.0f}
    };
    Require(_ZNK7WebCore9FloatQuad12containsQuadERKS0_(&q, smallQ));
}

static void TestFloatRoundedRect() {
    WebCore::FloatRect rect{WebCore::FloatPoint{0.0f, 0.0f}, WebCore::FloatSize{100.0f, 100.0f}};
    WebCore::FloatRoundedRect::Radii radii{
        WebCore::FloatSize{10.0f, 10.0f},
        WebCore::FloatSize{10.0f, 10.0f},
        WebCore::FloatSize{10.0f, 10.0f},
        WebCore::FloatSize{10.0f, 10.0f}
    };
    WebCore::FloatRoundedRect frr1;
    _ZN7WebCore16FloatRoundedRectC1ERKNS_9FloatRectERKNS0_5RadiiE(&frr1, rect, radii);
    Require(AlmostEqual(frr1.m_rect.m_size.m_width, 100.0f));
    Require(AlmostEqual(frr1.m_radii.m_topLeft.m_width, 10.0f));

    WebCore::FloatRoundedRect frr2;
    _ZN7WebCore16FloatRoundedRectC2ERKNS_9FloatRectERKNS0_5RadiiE(&frr2, rect, radii);
    Require(AlmostEqual(frr2.m_rect.m_size.m_width, 100.0f));
}

static void TestIntPointIntSizeIntRect() {
    WebCore::FloatPoint fp{15.7f, 25.2f};
    WebCore::IntPoint ip1;
    _ZN7WebCore8IntPointC1ERKNS_10FloatPointE(&ip1, fp);
    Require(ip1.m_x == 15);
    Require(ip1.m_y == 25);

    WebCore::IntPoint ip2;
    _ZN7WebCore8IntPointC2ERKNS_10FloatPointE(&ip2, fp);
    Require(ip2.m_x == 15);

    WebCore::IntPoint minP{0, 0};
    WebCore::IntPoint maxP{10, 10};
    WebCore::IntPoint testP{15, -5};
    WebCore::IntPoint clamped = _ZNK7WebCore8IntPoint18constrainedBetweenERKS0_S2_(&testP, minP, maxP);
    Require(clamped.m_x == 10);
    Require(clamped.m_y == 0);

    WebCore::FloatSize fs{20.0f, 30.0f};
    WebCore::IntSize is1;
    _ZN7WebCore7IntSizeC1ERKNS_9FloatSizeE(&is1, fs);
    Require(is1.m_width == 20);
    Require(is1.m_height == 30);

    WebCore::IntSize is2;
    _ZN7WebCore7IntSizeC2ERKNS_9FloatSizeE(&is2, fs);
    Require(is2.m_width == 20);

    WebCore::IntSize minS{5, 5};
    WebCore::IntSize maxS{50, 50};
    WebCore::IntSize testS{0, 100};
    WebCore::IntSize clampedS = _ZNK7WebCore7IntSize18constrainedBetweenERKS0_S2_(&testS, minS, maxS);
    Require(clampedS.m_width == 5);
    Require(clampedS.m_height == 50);

    WebCore::IntRect ir{WebCore::IntPoint{10, 20}, WebCore::IntSize{30, 40}};
    _ZN7WebCore7IntRect5scaleEf(&ir, 2.0f);
    Require(ir.m_location.m_x == 20);
    Require(ir.m_location.m_y == 40);
    Require(ir.m_size.m_width == 60);
    Require(ir.m_size.m_height == 80);

    WebCore::IntRect irA{WebCore::IntPoint{0, 0}, WebCore::IntSize{10, 10}};
    WebCore::IntRect irB{WebCore::IntPoint{5, 5}, WebCore::IntSize{15, 15}};
    _ZN7WebCore7IntRect5uniteERKS0_(&irA, irB);
    Require(irA.m_location.m_x == 0);
    Require(irA.m_size.m_width == 20);

    WebCore::IntRect irInter{WebCore::IntPoint{0, 0}, WebCore::IntSize{10, 10}};
    WebCore::IntRect irInterTarget{WebCore::IntPoint{3, 3}, WebCore::IntSize{10, 10}};
    _ZN7WebCore7IntRect9intersectERKS0_(&irInter, irInterTarget);
    Require(irInter.m_location.m_x == 3);
    Require(irInter.m_size.m_width == 7);

    Require(_ZNK7WebCore7IntRect10intersectsERKS0_(&irInter, irInterTarget));
    WebCore::IntRect insideRect{WebCore::IntPoint{4, 4}, WebCore::IntSize{2, 2}};
    Require(_ZNK7WebCore7IntRect8containsERKS0_(&irInter, insideRect));

    WebCore::LayoutRect lr{WebCore::LayoutPoint{64, 128}, WebCore::LayoutSize{192, 256}};
    WebCore::IntRect irFromLr1;
    _ZN7WebCore7IntRectC1ERKNS_10LayoutRectE(&irFromLr1, lr);
    Require(irFromLr1.m_location.m_x == 1);
    Require(irFromLr1.m_location.m_y == 2);
    Require(irFromLr1.m_size.m_width == 3);
    Require(irFromLr1.m_size.m_height == 4);

    WebCore::IntRect irFromLr2;
    _ZN7WebCore7IntRectC2ERKNS_10LayoutRectE(&irFromLr2, lr);
    Require(irFromLr2.m_location.m_x == 1);

    WebCore::FloatRect fr{WebCore::FloatPoint{5.0f, 6.0f}, WebCore::FloatSize{7.0f, 8.0f}};
    WebCore::IntRect irFromFr1;
    _ZN7WebCore7IntRectC1ERKNS_9FloatRectE(&irFromFr1, fr);
    Require(irFromFr1.m_location.m_x == 5);
    Require(irFromFr1.m_size.m_width == 7);

    WebCore::IntRect irFromFr2;
    _ZN7WebCore7IntRectC2ERKNS_9FloatRectE(&irFromFr2, fr);
    Require(irFromFr2.m_location.m_x == 5);
}

static void TestLayoutRect() {
    WebCore::FloatRect fr{WebCore::FloatPoint{1.5f, 2.25f}, WebCore::FloatSize{10.0f, 20.0f}};
    WebCore::LayoutRect lr1;
    _ZN7WebCore10LayoutRectC1ERKNS_9FloatRectE(&lr1, fr);
    Require(lr1.m_location.m_x.m_value == static_cast<int>(std::round(1.5f * 64.0f)));
    Require(lr1.m_location.m_y.m_value == static_cast<int>(std::round(2.25f * 64.0f)));

    WebCore::LayoutRect lr2;
    _ZN7WebCore10LayoutRectC2ERKNS_9FloatRectE(&lr2, fr);
    Require(lr2.m_location.m_x.m_value == lr1.m_location.m_x.m_value);

    _ZN7WebCore10LayoutRect5scaleEf(&lr1, 2.0f);
    Require(lr1.m_location.m_x.m_value == static_cast<int>(std::round(3.0f * 64.0f)));

    WebCore::LayoutRect lrA{WebCore::LayoutPoint{0, 0}, WebCore::LayoutSize{640, 640}};
    WebCore::LayoutRect lrB{WebCore::LayoutPoint{320, 320}, WebCore::LayoutSize{640, 640}};
    _ZN7WebCore10LayoutRect5uniteERKS0_(&lrA, lrB);
    Require(lrA.m_location.m_x.m_value == 0);
    Require(lrA.m_size.m_width.m_value == 960);

    WebCore::LayoutRect insideLr{WebCore::LayoutPoint{64, 64}, WebCore::LayoutSize{128, 128}};
    Require(_ZNK7WebCore10LayoutRect8containsERKS0_(&lrA, insideLr));
}

static WebCore::Color RawColor(std::uint64_t bits) {
    WebCore::Color color;
    color.m_colorAndFlags = bits;
    return color;
}

static void TestColorMoveAssignEqual() {
    constexpr std::uint64_t first = 0x11040000FF0000FFull;
    constexpr std::uint64_t second = 0x110400000000FFFFull;

    MappedObject<WebCore::Color> sameObj;
    auto& same = sameObj.ref();
    same = RawColor(first);
    _ZN7WebCore5ColoraSEOS0_(&same, std::move(same));
    Require(same.m_colorAndFlags == first);

    MappedObject<WebCore::Color> targetObj;
    auto& target = targetObj.ref();
    target = RawColor(first);
    MappedObject<WebCore::Color> equalObj;
    auto& equal = equalObj.ref();
    equal = RawColor(first);
    _ZN7WebCore5ColoraSEOS0_(&target, std::move(equal));
    Require(target.m_colorAndFlags == first);
    Require(equal.m_colorAndFlags == first);

    MappedObject<WebCore::Color> invalidObj;
    auto& invalid = invalidObj.ref();
    invalid = RawColor(0);
    MappedObject<WebCore::Color> alsoInvalidObj;
    auto& alsoInvalid = alsoInvalidObj.ref();
    alsoInvalid = RawColor(0);
    _ZN7WebCore5ColoraSEOS0_(&invalid, std::move(alsoInvalid));
    Require(invalid.m_colorAndFlags == 0 && alsoInvalid.m_colorAndFlags == 0);

    MappedObject<WebCore::Color> differentObj;
    auto& different = differentObj.ref();
    different = RawColor(second);
    _ZN7WebCore5ColoraSEOS0_(&target, std::move(different));
    Require(target.m_colorAndFlags == second);
    Require(different.m_colorAndFlags == 0);

    MappedObject<WebCore::Color> fromInvalidObj;
    auto& fromInvalid = fromInvalidObj.ref();
    fromInvalid = RawColor(0);
    _ZN7WebCore5ColoraSEOS0_(&target, std::move(fromInvalid));
    Require(target.m_colorAndFlags == 0 && fromInvalid.m_colorAndFlags == 0);

    MappedObject<WebCore::Color> nearlyEqualObj;
    auto& nearlyEqual = nearlyEqualObj.ref();
    nearlyEqual = RawColor(first ^ 1ull);
    MappedObject<WebCore::Color> originalObj;
    auto& original = originalObj.ref();
    original = RawColor(first);
    _ZN7WebCore5ColoraSEOS0_(&original, std::move(nearlyEqual));
    Require(original.m_colorAndFlags == (first ^ 1ull));
    Require(nearlyEqual.m_colorAndFlags == 0);

    MappedObject<WebCore::Color> flaggedObj;
    auto& flagged = flaggedObj.ref();
    flagged = RawColor(first | (1ull << 48));
    MappedObject<WebCore::Color> plainObj;
    auto& plain = plainObj.ref();
    plain = RawColor(first);
    _ZN7WebCore5ColoraSEOS0_(&plain, std::move(flagged));
    Require(plain.m_colorAndFlags == (first | (1ull << 48)));
    Require(flagged.m_colorAndFlags == 0);

    WebCore::Color copied = RawColor(first);
    WebCore::Color source = RawColor(first);
    _ZN7WebCore5ColoraSERKS0_(&copied, source);
    Require(copied.m_colorAndFlags == first && source.m_colorAndFlags == first);
    _ZN7WebCore5ColoraSERKS0_(&copied, copied);
    Require(copied.m_colorAndFlags == first);
}

struct GuestColorComponents {
    std::uint32_t refCount;
    float components[4];
};

static GuestColorComponents* NewColorComponents(std::uint32_t refCount, float red, float alpha = 1.0f) {
    auto* components = static_cast<GuestColorComponents*>(_ZN3WTF10fastMallocEm(sizeof(GuestColorComponents)));
    *components = {refCount, {red, 0.5f, 0.25f, alpha}};
    return components;
}

static std::uint64_t OutOfLineBits(const GuestColorComponents* components, std::uint64_t flags = 0x0C, std::uint64_t colorSpace = 5) {
    return reinterpret_cast<std::uintptr_t>(components) | (flags << 48) | (colorSpace << 56);
}

static void TestColorOutOfLineConstructors() {
    auto* components = NewColorComponents(1, 0.1f);
    const std::uint64_t bits = OutOfLineBits(components);
    WebCore::Color source = RawColor(bits);
    WebCore::Color first = RawColor(0);
    WebCore::Color second = RawColor(0);
    _ZN7WebCore5ColorC1ERKS0_(&first, source);
    _ZN7WebCore5ColorC2ERKS0_(&second, source);
    Require(first.m_colorAndFlags == bits && second.m_colorAndFlags == bits && components->refCount == 3);

    WebCore::Color moved = RawColor(0);
    WebCore::Color movedAgain = RawColor(0);
    _ZN7WebCore5ColorC1EOS0_(&moved, std::move(first));
    _ZN7WebCore5ColorC2EOS0_(&movedAgain, std::move(moved));
    Require(movedAgain.m_colorAndFlags == bits && first.m_colorAndFlags == 0 && moved.m_colorAndFlags == 0);
    Require(components->refCount == 3);
    _ZN3WTF8fastFreeEPv(components);
}

static void TestColorOutOfLineCopyAssign() {
    auto* old = NewColorComponents(2, 0.1f);
    auto* incoming = NewColorComponents(1, 0.2f);
    WebCore::Color target = RawColor(OutOfLineBits(old));
    const WebCore::Color source = RawColor(OutOfLineBits(incoming));
    _ZN7WebCore5ColoraSERKS0_(&target, source);
    Require(target.m_colorAndFlags == source.m_colorAndFlags && old->refCount == 1 && incoming->refCount == 2);

    _ZN7WebCore5ColoraSERKS0_(&target, target);
    Require(target.m_colorAndFlags == source.m_colorAndFlags && incoming->refCount == 2);

    auto* equal = NewColorComponents(1, 0.2f);
    _ZN7WebCore5ColoraSERKS0_(&target, RawColor(OutOfLineBits(equal)));
    Require(target.m_colorAndFlags == source.m_colorAndFlags && equal->refCount == 1 && incoming->refCount == 2);
    _ZN7WebCore5ColoraSERKS0_(&target, RawColor(OutOfLineBits(equal, 0x0C, 6)));
    Require(target.m_colorAndFlags == OutOfLineBits(equal, 0x0C, 6) && equal->refCount == 2 && incoming->refCount == 1);
    _ZN7WebCore5ColoraSERKS0_(&target, RawColor(OutOfLineBits(equal, 0x0D, 6)));
    Require(target.m_colorAndFlags == OutOfLineBits(equal, 0x0D, 6) && equal->refCount == 2);

    constexpr std::uint64_t inlineBits = 0x11040000FF0000FFull;
    _ZN7WebCore5ColoraSERKS0_(&target, RawColor(inlineBits));
    Require(target.m_colorAndFlags == inlineBits && equal->refCount == 1);
    _ZN7WebCore5ColoraSERKS0_(&target, source);
    Require(target.m_colorAndFlags == source.m_colorAndFlags && incoming->refCount == 2);

    auto* none = NewColorComponents(1, 0.3f, std::numeric_limits<float>::quiet_NaN());
    WebCore::Color self = RawColor(OutOfLineBits(none));
    _ZN7WebCore5ColoraSERKS0_(&self, self);
    Require(self.m_colorAndFlags == OutOfLineBits(none) && none->refCount == 1);
    _ZN7WebCore5ColoraSEOS0_(&self, std::move(self));
    Require(self.m_colorAndFlags == OutOfLineBits(none) && none->refCount == 1);
    auto* alsoNone = NewColorComponents(1, 0.3f, std::numeric_limits<float>::quiet_NaN());
    _ZN7WebCore5ColoraSERKS0_(&self, RawColor(OutOfLineBits(alsoNone)));
    Require(self.m_colorAndFlags == OutOfLineBits(none) && none->refCount == 1 && alsoNone->refCount == 1);

    _ZN7WebCore5ColoraSERKS0_(&self, RawColor(inlineBits));
    Require(self.m_colorAndFlags == inlineBits);
    for (auto* components : {old, incoming, equal, alsoNone}) _ZN3WTF8fastFreeEPv(components);
}

static void TestColorOutOfLineMoveAssign() {
    auto* old = NewColorComponents(2, 0.1f);
    auto* incoming = NewColorComponents(1, 0.2f);
    auto* equal = NewColorComponents(1, 0.2f);
    WebCore::Color target = RawColor(OutOfLineBits(old));
    WebCore::Color source = RawColor(OutOfLineBits(incoming));
    _ZN7WebCore5ColoraSEOS0_(&target, std::move(source));
    Require(target.m_colorAndFlags == OutOfLineBits(incoming) && source.m_colorAndFlags == 0);
    Require(old->refCount == 1 && incoming->refCount == 1);

    WebCore::Color same = RawColor(OutOfLineBits(equal));
    _ZN7WebCore5ColoraSEOS0_(&target, std::move(same));
    Require(target.m_colorAndFlags == OutOfLineBits(incoming) && same.m_colorAndFlags == OutOfLineBits(equal));
    Require(incoming->refCount == 1 && equal->refCount == 1);

    WebCore::Color invalid = RawColor(0);
    _ZN7WebCore5ColoraSEOS0_(&target, std::move(invalid));
    Require(target.m_colorAndFlags == 0);
    for (auto* components : {old, equal}) _ZN3WTF8fastFreeEPv(components);
}

static void TestColorOutOfLineFaults() {
    const std::uint64_t unreadableBits = (0x0Cull << 48) | (5ull << 56) | 0x10;
    WebCore::Color bad = RawColor(unreadableBits);
    WebCore::Color target = RawColor(0x55667788ull);
    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC1ERKS0_(&target, bad); return 0; }, "_ZN7WebCore5ColorC1ERKS0_"));
    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColoraSERKS0_(&target, bad); return 0; }, "_ZN7WebCore5ColoraSERKS0_"));
    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColoraSEOS0_(&bad, std::move(target)); return 0; }, "_ZN7WebCore5ColoraSEOS0_"));
    Require(bad.m_colorAndFlags == unreadableBits && target.m_colorAndFlags == 0x55667788ull);

    auto* components = NewColorComponents(1, 0.1f);
    auto* readOnly = static_cast<WebCore::Color*>(MapReadOnlyPage());
    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC1ERKS0_(readOnly, RawColor(OutOfLineBits(components))); return 0; }, "_ZN7WebCore5ColorC1ERKS0_"));
    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColoraSERKS0_(readOnly, RawColor(OutOfLineBits(components))); return 0; }, "_ZN7WebCore5ColoraSERKS0_"));
    Require(components->refCount == 1);
    _ZN3WTF8fastFreeEPv(components);
}

struct OutOfLineColorCase {
    std::uint64_t colorSpace;
    float components[4];
    std::uint64_t lightened;
    std::uint64_t darkened;
    double lightness;
    double luminance;
};

static const OutOfLineColorCase outOfLineColorCases[] = {
    {0, {0.200000003f, 0.600000024f, 0.899999976f, 0.5f}, 0x1104000000B9FF80ull, 0x11040000005C7E80ull, 0.41229119896888733, 0.2723483145236969},
    {1, {0.899999976f, 0.100000001f, 0.300000012f, 1.0f}, 0x11040000FF004FFFull, 0x11040000A00032FFull, 0.47960707545280457, 0.19303746521472931},
    {2, {1.20000005f, -0.200000003f, 0.400000006f, 1.0f}, 0x11040000FF9BA0FFull, 0x11040000AB686BFFull, 0.80467963218688965, 0.4358406662940979},
    {3, {0.100000001f, 0.800000012f, 0.200000003f, 0.25f}, 0x1104000000FF5D40ull, 0x1104000000732A40ull, 0.39014628529548645, 0.42261043190956116},
    {4, {0.5f, 0.0500000007f, 1.39999998f, 1.0f}, 0x11040000B064FFFFull, 0x110400007643ABFFull, 0.69558662176132202, 0.24314717948436737},
    {5, {0.699999988f, -0.100000001f, 0.200000003f, 1.0f}, 0x11040000FF0062FFull, 0x110400008C0035FFull, 0.43885517120361328, 0.1421353667974472},
    {6, {-0.300000012f, 0.5f, 0.800000012f, 1.0f}, 0x1104000000CFFFFFull, 0x11040000004656FFull, 0.33442339301109314, 0.21404373645782471},
    {7, {1.29999995f, 0.5f, -0.200000003f, 0.75f}, 0x11040000FFB695BFull, 0x11040000AB7A64BFull, 0.79275357723236084, 0.53838157653808594},
    {8, {210.0f, 50.0f, 40.0f, 1.0f}, 0x110400004F9EEDFFull, 0x11040000172E45FFull, 0.40000000596046448, 0.12505926191806793},
    {9, {120.0f, 20.0f, 30.0f, 0.5f}, 0x1104000049FF4980ull, 0x110400001B5E1B80ull, 0.44999998807907104, 0.3298165500164032},
    {10, {60.0f, 70.0f, 40.0f, 1.0f}, 0x11040000FF6949FFull, 0x110400009A3F2CFFull, 0.60034424066543579, 0.27332067489624023},
    {11, {50.0f, 60.0f, -40.0f, 1.0f}, 0x11040000FF5BFFFFull, 0x11040000692569FFull, 0.50240057706832886, 0.18497949838638306},
    {12, {0.200000003f, 0.400000006f, 0.600000024f, 1.0f}, 0x110400009BD5FFFFull, 0x11040000486377FFull, 0.64113342761993408, 0.37191063165664673},
    {13, {0.699999988f, 0.300000012f, 150.0f, 1.0f}, 0x1104000000FF5EFFull, 0x11040000006E28FFull, 0.38053667545318604, 0.3906821608543396},
    {14, {0.600000024f, 0.100000001f, -0.100000001f, 1.0f}, 0x11040000DB88FFFFull, 0x11040000573665FFull, 0.5580708384513855, 0.19891068339347839},
    {15, {0.300000012f, 0.600000024f, 0.100000001f, 1.0f}, 0x1104000000FF00FFull, 0x11040000005E00FFull, 0.34890040755271912, 0.31611672043800354},
    {16, {0.899999976f, 0.800000012f, 0.0500000007f, 1.0f}, 0x11040000FFD800FFull, 0x11040000A28900FFull, 0.48231258988380432, 0.64712077379226685},
    {17, {0.25f, 0.5f, 0.75f, 0.400000006f}, 0x1104000055AAFF66ull, 0x1104000024476B66ull, 0.5, 0.20161581039428711},
    {18, {0.300000012f, 0.200000003f, 0.5f, 1.0f}, 0x11040000C36DFFFFull, 0x11040000643883FFull, 0.60103476047515869, 0.20400531589984894},
    {19, {0.300000012f, 0.400000006f, 0.200000003f, 1.0f}, 0x11040000C3FF96FFull, 0x110400004B6239FFull, 0.56635493040084839, 0.40000000596046448},
    {17, {std::numeric_limits<float>::quiet_NaN(), 0.5f, 0.75f, std::numeric_limits<float>::quiet_NaN()}, 0x1104000000AAFF00ull, 0x1104000000476B00ull, 0.375, 0.19079756736755371},
    {17, {0.0f, 0.0f, 0.0f, 0.5f}, 0x1104000054545480ull, 0x1104000000000080ull, 0, 0},
    {17, {1.0f, 1.0f, 1.0f, 1.0f}, 0x11040000FFFFFFFFull, 0x11040000ABABABFFull, 1, 1},
    {17, {1.5f, -0.5f, 0.5f, 1.0f}, 0x11040000FF0055FFull, 0x11040000FF0063FFull, 0.5, 0.22809113562107086},
    {4, {2.0f, 2.0f, 2.0f, 1.0f}, 0x11040000FFFFFFFFull, 0x11040000ABABABFFull, 0.99999994039535522, 2},
    {11, {std::numeric_limits<float>::quiet_NaN(), 20.0f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::quiet_NaN()}, 0x1104000057001500ull, 0x1104000000000000ull, 0.0057449382729828358, -0.00014011649182066321},
};

static void TestColorOutOfLineOperations() {
    for (const auto& expected : outOfLineColorCases) {
        auto* components = NewColorComponents(1, 0.0f);
        std::copy_n(expected.components, 4, components->components);
        const WebCore::Color color = RawColor(OutOfLineBits(components, 0x0D, expected.colorSpace));
        WebCore::Color result = RawColor(0);
        Require(_ZNK7WebCore5Color9lightenedEv(&result, &color)->m_colorAndFlags == expected.lightened);
        Require(_ZNK7WebCore5Color8darkenedEv(&result, &color)->m_colorAndFlags == expected.darkened);
        Require(AlmostEqual(_ZNK7WebCore5Color9lightnessEv(&color), expected.lightness));
        Require(AlmostEqual(_ZNK7WebCore5Color9luminanceEv(&color), expected.luminance));
        Require(components->refCount == 1);
        _ZN3WTF8fastFreeEPv(components);
    }
}

static void TestColorOutOfLineWithAlpha() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const std::array<std::array<float, 2>, 4> alphas{{{0.5f, 0.5f}, {2.0f, 1.0f}, {-1.0f, 0.0f}, {nan, nan}}};
    auto* components = NewColorComponents(1, nan, 0.75f);
    for (std::uint64_t space = 0; space < 20; ++space) {
        for (const auto& [requested, stored] : alphas) {
            const std::uint64_t flags = space % 2 ? 0x0D : 0x0E;
            const WebCore::Color color = RawColor(OutOfLineBits(components, flags, space));
            WebCore::Color result = RawColor(0);
            _ZNK7WebCore5Color14colorWithAlphaEf(&result, &color, requested);
            auto* copy = reinterpret_cast<GuestColorComponents*>(result.m_colorAndFlags & 0xFFFFFFFFFFFFull);
            Require(copy != components && copy->refCount == 1 && components->refCount == 1);
            Require(result.m_colorAndFlags == OutOfLineBits(copy, space % 2 ? 0x0D : 0x0C, space));
            Require(std::isnan(copy->components[0]) && copy->components[1] == 0.5f && copy->components[2] == 0.25f);
            Require(std::isnan(stored) ? std::isnan(copy->components[3]) : copy->components[3] == stored);
            _ZN3WTF8fastFreeEPv(copy);
        }
    }
    _ZN3WTF8fastFreeEPv(components);
}

static void TestColorOutOfLineEndlessGamutMapping() {
    auto* components = NewColorComponents(1, 1.15330863f, 0.536822259f);
    components->components[1] = 1.0194664f;
    components->components[2] = 100.0f;
    const WebCore::Color color = RawColor(OutOfLineBits(components, 0x0C, 2));
    WebCore::Color result = RawColor(0);
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color8darkenedEv(&result, &color); }, "_ZNK7WebCore5Color8darkenedEv"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color9lightenedEv(&result, &color); }, "_ZNK7WebCore5Color9lightenedEv"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color9lightnessEv(&color); }, "_ZNK7WebCore5Color9lightnessEv"));
    Require(result.m_colorAndFlags == 0);
    _ZN3WTF8fastFreeEPv(components);
}

static void TestColorOutOfLineOperationFaults() {
    const WebCore::Color bad = RawColor((0x0Cull << 48) | (5ull << 56) | 0x10);
    WebCore::Color result = RawColor(0);
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color14colorWithAlphaEf(&result, &bad, 0.5f); }, "_ZNK7WebCore5Color14colorWithAlphaEf"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color8darkenedEv(&result, &bad); }, "_ZNK7WebCore5Color8darkenedEv"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color9lightenedEv(&result, &bad); }, "_ZNK7WebCore5Color9lightenedEv"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color9lightnessEv(&bad); }, "_ZNK7WebCore5Color9lightnessEv"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color9luminanceEv(&bad); }, "_ZNK7WebCore5Color9luminanceEv"));
    Require(result.m_colorAndFlags == 0);
}

static std::size_t LiveHeapBytes() {
#ifdef _WIN32
    _HEAPINFO entry{};
    std::size_t bytes = 0;
    while (_heapwalk(&entry) == _HEAPOK) {
        if (entry._useflag == _USEDENTRY) bytes += entry._size;
    }
    return bytes;
#elif defined(__APPLE__)
    malloc_statistics_t statistics{};
    malloc_zone_statistics(nullptr, &statistics);
    return statistics.size_in_use;
#else
    return mallinfo2().uordblks;
#endif
}

static void TestColorOutOfLineWithAlphaUnwritableResult() {
    auto* components = NewColorComponents(1, 0.25f);
    const WebCore::Color color = RawColor(OutOfLineBits(components));
    auto* readOnly = static_cast<WebCore::Color*>(MapReadOnlyPage());
    const auto fails = [&] {
        return FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color14colorWithAlphaEf(readOnly, &color, 0.5f); }, "_ZNK7WebCore5Color14colorWithAlphaEf");
    };
    Require(fails());
    constexpr std::size_t calls = 4096;
    const std::size_t before = LiveHeapBytes();
    for (std::size_t call = 0; call < calls; ++call) Require(fails());
    Require(LiveHeapBytes() < before + calls * sizeof(GuestColorComponents) / 2);
    Require(components->refCount == 1);
    UnmapPage(readOnly);
    _ZN3WTF8fastFreeEPv(components);
}

static void TestRoundedRect() {
    WebCore::LayoutRect lr{WebCore::LayoutPoint{0, 0}, WebCore::LayoutSize{6400, 6400}};
    WebCore::LayoutSize sz{640, 640};
    WebCore::RoundedRect rr1;
    _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS_10LayoutSizeES6_S6_S6_(&rr1, lr, sz, sz, sz, sz);
    Require(rr1.m_radii.m_topLeft.m_width.m_value == 640);

    WebCore::LayoutSize maxWidth{std::numeric_limits<int>::max(), 0};
    WebCore::RoundedRect overflowing;
    _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS_10LayoutSizeES6_S6_S6_(&overflowing, lr, maxWidth, maxWidth, WebCore::LayoutSize{0, 0}, WebCore::LayoutSize{0, 0});
    Require(!_ZNK7WebCore11RoundedRect8containsERKNS_10LayoutRectE(&overflowing, lr));

    WebCore::LayoutRect maxLr{WebCore::LayoutPoint{0, 0}, WebCore::LayoutSize{std::numeric_limits<int>::max(), 6400}};
    WebCore::RoundedRect saturating;
    _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS_10LayoutSizeES6_S6_S6_(&saturating, maxLr, maxWidth, maxWidth, WebCore::LayoutSize{0, 0}, WebCore::LayoutSize{0, 0});
    WebCore::LayoutRect smallLr{WebCore::LayoutPoint{64, 64}, WebCore::LayoutSize{128, 128}};
    Require(_ZNK7WebCore11RoundedRect8containsERKNS_10LayoutRectE(&saturating, smallLr));

    WebCore::RoundedRect rr2;
    _ZN7WebCore11RoundedRectC2ERKNS_10LayoutRectERKNS_10LayoutSizeES6_S6_S6_(&rr2, lr, sz, sz, sz, sz);
    Require(rr2.m_radii.m_topLeft.m_width.m_value == 640);

    WebCore::LayoutRect insideLr{WebCore::LayoutPoint{1280, 1280}, WebCore::LayoutSize{640, 640}};
    Require(_ZNK7WebCore11RoundedRect8containsERKNS_10LayoutRectE(&rr1, insideLr));
}

constexpr int LayoutIntMax = std::numeric_limits<int>::max();
constexpr int LayoutIntMin = std::numeric_limits<int>::min();
constexpr int LayoutBig = 0x40000000;
constexpr int LayoutWide = 0x60000000;
constexpr int LayoutInfiniteOrigin = -1073741808;
constexpr int LayoutInfiniteExtent = 2147483615;

static WebCore::LayoutRect RawLayoutRect(int x, int y, int width, int height) {
    return WebCore::LayoutRect{WebCore::LayoutPoint{x, y}, WebCore::LayoutSize{width, height}};
}

static bool SameLayoutRect(const WebCore::LayoutRect& rect, int x, int y, int width, int height) {
    return rect.m_location.m_x.m_value == x && rect.m_location.m_y.m_value == y
        && rect.m_size.m_width.m_value == width && rect.m_size.m_height.m_value == height;
}

static bool UniteGives(WebCore::LayoutRect self, const WebCore::LayoutRect& other, int x, int y, int width, int height) {
    _ZN7WebCore10LayoutRect5uniteERKS0_(&self, other);
    return SameLayoutRect(self, x, y, width, height);
}

static bool LayoutContains(const WebCore::LayoutRect& self, const WebCore::LayoutRect& other) {
    return _ZNK7WebCore10LayoutRect8containsERKS0_(&self, other);
}

static bool ScaleGives(WebCore::LayoutRect self, float factor, int x, int y, int width, int height) {
    _ZN7WebCore10LayoutRect5scaleEf(&self, factor);
    return SameLayoutRect(self, x, y, width, height);
}

static bool RoundedContains(const WebCore::LayoutRect& rect, const WebCore::LayoutSize& topLeft, const WebCore::LayoutSize& topRight,
    const WebCore::LayoutSize& bottomLeft, const WebCore::LayoutSize& bottomRight, const WebCore::LayoutRect& other) {
    WebCore::RoundedRect rounded;
    _ZN7WebCore11RoundedRectC1ERKNS_10LayoutRectERKNS_10LayoutSizeES6_S6_S6_(&rounded, rect, topLeft, topRight, bottomLeft, bottomRight);
    return _ZNK7WebCore11RoundedRect8containsERKNS_10LayoutRectE(&rounded, other);
}

static bool FloatSizeIsZero(float width, float height) {
    const WebCore::FloatSize size{width, height};
    return _ZNK7WebCore9FloatSize6isZeroEv(&size);
}

static void TestFloatSizeIsZeroThreshold() {
    const float epsilon = std::numeric_limits<float>::epsilon();
    const float below = std::nextafter(epsilon, 0.0f);
    Require(FloatSizeIsZero(0.0f, 0.0f));
    Require(FloatSizeIsZero(1e-8f, 0.0f));
    Require(FloatSizeIsZero(0.0f, 1e-8f));
    Require(FloatSizeIsZero(-1e-8f, -1e-8f));
    Require(FloatSizeIsZero(below, below));
    Require(FloatSizeIsZero(-below, below));
    Require(!FloatSizeIsZero(epsilon, 0.0f));
    Require(!FloatSizeIsZero(0.0f, epsilon));
    Require(!FloatSizeIsZero(-epsilon, 0.0f));
    Require(!FloatSizeIsZero(0.0f, -epsilon));
    Require(!FloatSizeIsZero(1e-8f, 1.0f));
    Require(!FloatSizeIsZero(1.0f, 1e-8f));
    Require(!FloatSizeIsZero(-1.0f, 0.0f));
}

static void TestLayoutRectSaturatedEdges() {
    Require(UniteGives(RawLayoutRect(0, 0, 640, 640), RawLayoutRect(320, 320, 640, 640), 0, 0, 960, 960));
    Require(UniteGives(RawLayoutRect(LayoutBig, 0, LayoutBig, 64), RawLayoutRect(0, 0, 64, 64), 0, 0, LayoutIntMax, 64));
    Require(UniteGives(RawLayoutRect(LayoutIntMin, 0, 64, 64), RawLayoutRect(LayoutBig, 0, LayoutBig, 64), LayoutIntMin, 0, LayoutIntMax, 64));
    Require(UniteGives(RawLayoutRect(0, LayoutBig, 64, LayoutBig), RawLayoutRect(0, LayoutIntMin, 64, 64), 0, LayoutIntMin, 64, LayoutIntMax));
    Require(UniteGives(RawLayoutRect(0, LayoutIntMin, 64, 64), RawLayoutRect(0, LayoutBig, 64, LayoutBig), 0, LayoutIntMin, 64, LayoutIntMax));
    Require(UniteGives(RawLayoutRect(LayoutBig, LayoutBig, LayoutBig, LayoutBig), RawLayoutRect(0, 0, 0, 64),
        LayoutBig, LayoutBig, LayoutBig, LayoutBig));
    Require(UniteGives(RawLayoutRect(LayoutBig, LayoutBig, 0, LayoutBig), RawLayoutRect(LayoutWide, LayoutWide, LayoutWide, LayoutWide),
        LayoutWide, LayoutWide, LayoutWide, LayoutWide));

    Require(LayoutContains(RawLayoutRect(LayoutBig, 0, LayoutBig, 64), RawLayoutRect(LayoutBig, 0, 64, 64)));
    Require(LayoutContains(RawLayoutRect(LayoutBig, 0, LayoutBig, 64), RawLayoutRect(0x50000000, 0, 0x50000000, 64)));
    Require(!LayoutContains(RawLayoutRect(0, 0, 640, 640), RawLayoutRect(0x7FFFFF00, 0, 0x200, 64)));
    Require(LayoutContains(RawLayoutRect(0, LayoutBig, 64, LayoutBig), RawLayoutRect(0, LayoutBig, 64, 64)));
    Require(!LayoutContains(RawLayoutRect(0, 0, 640, 640), RawLayoutRect(0, 0x7FFFFF00, 64, 0x200)));
    Require(!LayoutContains(RawLayoutRect(0, 0, 640, 640), RawLayoutRect(600, 0, 64, 64)));
    Require(!LayoutContains(RawLayoutRect(0, 0, 640, 640), RawLayoutRect(0, 600, 64, 64)));
    Require(!LayoutContains(RawLayoutRect(64, 64, 640, 640), RawLayoutRect(0, 64, 64, 64)));
    Require(!LayoutContains(RawLayoutRect(64, 64, 640, 640), RawLayoutRect(64, 0, 64, 64)));
    Require(LayoutContains(RawLayoutRect(0, 0, 640, 640), RawLayoutRect(64, 64, 128, 128)));
}

static void TestLayoutRectScaleInfinite() {
    const int origin = LayoutInfiniteOrigin;
    const int extent = LayoutInfiniteExtent;
    Require(origin == (LayoutIntMin + 32) / 2 && extent == LayoutIntMax - 32);
    Require(ScaleGives(RawLayoutRect(origin, origin, extent, extent), 2.0f, origin, origin, extent, extent));
    Require(ScaleGives(RawLayoutRect(origin, origin, extent, extent), 0.5f, origin, origin, extent, extent));
    Require(ScaleGives(RawLayoutRect(LayoutIntMin / 2, LayoutIntMin / 2, extent, extent), 2.0f,
        LayoutIntMin, LayoutIntMin, LayoutIntMax, LayoutIntMax));
    Require(ScaleGives(RawLayoutRect(origin + 64, origin, extent, extent), 2.0f, -2147483520, LayoutIntMin, LayoutIntMax, LayoutIntMax));
    Require(ScaleGives(RawLayoutRect(origin, origin + 64, extent, extent), 2.0f, LayoutIntMin, -2147483520, LayoutIntMax, LayoutIntMax));
    Require(ScaleGives(RawLayoutRect(origin, origin, 64, extent), 2.0f, LayoutIntMin, LayoutIntMin, 128, LayoutIntMax));
    Require(ScaleGives(RawLayoutRect(origin, origin, extent, 64), 2.0f, LayoutIntMin, LayoutIntMin, LayoutIntMax, 128));
    Require(ScaleGives(RawLayoutRect(96, 144, 640, 1280), 2.0f, 192, 288, 1280, 2560));
}

static void TestRoundedRectSaturatedCorners() {
    const WebCore::LayoutSize none{0, 0};
    const WebCore::LayoutSize circle{640, 640};
    const WebCore::LayoutSize narrow{128, 640};
    const WebCore::LayoutSize flat{640, 128};
    const WebCore::LayoutSize thin{32, 640};
    const WebCore::LayoutSize low{640, 32};
    const WebCore::LayoutSize slim{64, 640};
    const WebCore::LayoutSize shallow{640, 64};
    const int edge = LayoutIntMax - 128;

    Require(RoundedContains(RawLayoutRect(LayoutBig, 0, LayoutBig, 64), none, none, none, none, RawLayoutRect(LayoutBig, 0, 64, 64)));
    Require(RoundedContains(RawLayoutRect(0, LayoutBig, 64, LayoutBig), none, none, none, none, RawLayoutRect(0, LayoutBig, 64, 64)));

    const WebCore::LayoutRect wideX = RawLayoutRect(LayoutWide, 0, LayoutWide, 6400);
    const WebCore::LayoutRect wideY = RawLayoutRect(0, LayoutWide, 6400, LayoutWide);
    const WebCore::LayoutRect wideBoth = RawLayoutRect(LayoutWide, LayoutWide, LayoutWide, LayoutWide);
    Require(!RoundedContains(wideX, none, circle, none, none, RawLayoutRect(edge, 0, 64, 64)));
    Require(RoundedContains(wideX, none, circle, none, none, RawLayoutRect(edge, 640, 64, 64)));
    Require(!RoundedContains(wideY, none, none, circle, none, RawLayoutRect(0, edge, 64, 64)));
    Require(RoundedContains(wideY, none, none, circle, none, RawLayoutRect(640, edge, 64, 64)));
    Require(!RoundedContains(wideBoth, none, none, none, circle, RawLayoutRect(edge, edge, 64, 64)));
    Require(RoundedContains(wideBoth, none, none, none, circle, RawLayoutRect(LayoutIntMax - 1280, edge, 64, 64)));

    Require(RoundedContains(wideX, none, narrow, none, none, RawLayoutRect(edge, 320, 64, 64)));
    Require(RoundedContains(wideX, none, thin, none, none, RawLayoutRect(edge, 0, 64, 64)));
    Require(RoundedContains(wideY, none, none, flat, none, RawLayoutRect(320, edge, 64, 64)));
    Require(RoundedContains(wideY, none, none, low, none, RawLayoutRect(0, edge, 64, 64)));
    Require(RoundedContains(wideBoth, none, none, none, narrow, RawLayoutRect(edge, 2147483200, 64, 64)));
    Require(RoundedContains(wideBoth, none, none, none, flat, RawLayoutRect(2147483200, edge, 64, 64)));
    Require(RoundedContains(wideBoth, none, none, none, thin, RawLayoutRect(edge, edge, 64, 64)));
    Require(RoundedContains(wideBoth, none, none, none, low, RawLayoutRect(edge, edge, 64, 64)));

    Require(!RoundedContains(RawLayoutRect(LayoutIntMax - 100, 0, 640, 6400), circle, none, none, none,
        RawLayoutRect(LayoutIntMax - 100, 0, 10, 10)));
    Require(!RoundedContains(RawLayoutRect(0, LayoutIntMax - 100, 6400, 640), circle, none, none, none,
        RawLayoutRect(0, LayoutIntMax - 100, 10, 10)));
    Require(!RoundedContains(RawLayoutRect(2147482944, 0, 640, 6400), slim, none, none, none, RawLayoutRect(2147482944, 320, 64, 64)));
    Require(!RoundedContains(RawLayoutRect(0, 2147482944, 6400, 640), shallow, none, none, none, RawLayoutRect(320, 2147482944, 64, 64)));
    Require(!RoundedContains(RawLayoutRect(0, 2147482944, 6400, 640), none, shallow, none, none, RawLayoutRect(6000, 2147482944, 64, 64)));
    Require(!RoundedContains(RawLayoutRect(2147482944, 0, 640, 6400), none, none, slim, none, RawLayoutRect(2147482944, 6000, 64, 64)));

    const WebCore::LayoutRect box = RawLayoutRect(0, 0, 6400, 6400);
    Require(!RoundedContains(box, circle, circle, circle, circle, RawLayoutRect(0, 0, 64, 64)));
    Require(!RoundedContains(box, circle, circle, circle, circle, RawLayoutRect(6336, 0, 64, 64)));
    Require(!RoundedContains(box, circle, circle, circle, circle, RawLayoutRect(0, 6336, 64, 64)));
    Require(!RoundedContains(box, circle, circle, circle, circle, RawLayoutRect(6336, 6336, 64, 64)));
    Require(RoundedContains(box, circle, circle, circle, circle, RawLayoutRect(1280, 1280, 640, 640)));
    Require(!RoundedContains(box, none, none, none, none, RawLayoutRect(6400, 0, 64, 64)));
    Require(RoundedContains(box, none, none, none, none, RawLayoutRect(6336, 6336, 64, 64)));
}

static void TestColor() {
    WebCore::Color c1;
    c1.m_colorAndFlags = 0xFF0000FFull;

    WebCore::Color cCopy;
    _ZN7WebCore5ColorC1ERKS0_(&cCopy, c1);
    Require(cCopy.m_colorAndFlags == c1.m_colorAndFlags);

    WebCore::Color cCopy2;
    _ZN7WebCore5ColorC2ERKS0_(&cCopy2, c1);
    Require(cCopy2.m_colorAndFlags == c1.m_colorAndFlags);

    MappedObject<WebCore::Color> cMoveSrcObj;
    auto& cMoveSrc = cMoveSrcObj.ref();
    cMoveSrc = c1;
    MappedObject<WebCore::Color> cMoveObj;
    auto& cMove = cMoveObj.ref();
    _ZN7WebCore5ColorC1EOS0_(&cMove, std::move(cMoveSrc));
    Require(cMove.m_colorAndFlags == c1.m_colorAndFlags);

    MappedObject<WebCore::Color> cAssignObj;
    auto& cAssign = cAssignObj.ref();
    _ZN7WebCore5ColoraSERKS0_(&cAssign, c1);
    Require(cAssign.m_colorAndFlags == c1.m_colorAndFlags);

    MappedObject<WebCore::Color> cMoveAssignObj;
    auto& cMoveAssign = cMoveAssignObj.ref();
    _ZN7WebCore5ColoraSEOS0_(&cMoveAssign, std::move(cAssign));
    Require(cMoveAssign.m_colorAndFlags == c1.m_colorAndFlags);

    WebCore::Color cAlpha;
    cAlpha.m_colorAndFlags = 0xFFFFFFFFull;
    Require(_ZNK7WebCore5Color14colorWithAlphaEf(&cAlpha, &c1, 0.5f) == &cAlpha);
    Require((cAlpha.m_colorAndFlags & 0xFF) == 128);
    Require(((cAlpha.m_colorAndFlags ^ c1.m_colorAndFlags) & 0xFFFFFF00ull) == 0);

    WebCore::Color cWhite;
    cWhite.m_colorAndFlags = 0xFFFFFFFFull;
    Require(AlmostEqual(_ZNK7WebCore5Color9lightnessEv(&cWhite), 1.0));
    Require(AlmostEqual(_ZNK7WebCore5Color9luminanceEv(&cWhite), 1.0));

    WebCore::Color cBlack;
    cBlack.m_colorAndFlags = 0x000000FFull;
    Require(AlmostEqual(_ZNK7WebCore5Color9lightnessEv(&cBlack), 0.0));
    Require(AlmostEqual(_ZNK7WebCore5Color9luminanceEv(&cBlack), 0.0));

    WebCore::Color cDarkened;
    Require(_ZNK7WebCore5Color8darkenedEv(&cDarkened, &cWhite) == &cDarkened);
    Require((cDarkened.m_colorAndFlags & 0xFFFFFFFFull) == 0xABABABFFull);

    WebCore::Color cLightened;
    cLightened.m_colorAndFlags = 0xFFFFFFFFull;
    Require(_ZNK7WebCore5Color9lightenedEv(&cLightened, &cBlack) == &cLightened);
    Require((cLightened.m_colorAndFlags & 0xFFFFFFFFull) == 0x545454FFull);
}

static void TestColorGuestPointers() {
    auto* unreadable = reinterpret_cast<WebCore::Color*>(0x10);
    auto* readOnly = static_cast<WebCore::Color*>(MapReadOnlyPage());
    MappedObject<WebCore::Color> sourceObj;
    auto& source = sourceObj.ref();
    source.m_colorAndFlags = 0x11223344ull;
    MappedObject<WebCore::Color> targetObj;
    auto& target = targetObj.ref();
    target.m_colorAndFlags = 0x55667788ull;

    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC1ERKS0_(&target, *unreadable); return 0; }, "_ZN7WebCore5ColorC1ERKS0_"));
    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC2ERKS0_(&target, *unreadable); return 0; }, "_ZN7WebCore5ColorC2ERKS0_"));
    Require(target.m_colorAndFlags == 0x55667788ull);
    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC1ERKS0_(readOnly, source); return 0; }, "_ZN7WebCore5ColorC1ERKS0_"));
    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC2ERKS0_(readOnly, source); return 0; }, "_ZN7WebCore5ColorC2ERKS0_"));

    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC1EOS0_(&target, std::move(*unreadable)); return 0; }, "_ZN7WebCore5ColorC1EOS0_"));
    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC2EOS0_(&target, std::move(*unreadable)); return 0; }, "_ZN7WebCore5ColorC2EOS0_"));
    Require(target.m_colorAndFlags == 0x55667788ull);
    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC1EOS0_(readOnly, std::move(source)); return 0; }, "_ZN7WebCore5ColorC1EOS0_"));
    Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC2EOS0_(readOnly, std::move(source)); return 0; }, "_ZN7WebCore5ColorC2EOS0_"));
    Require(source.m_colorAndFlags == 0x11223344ull);
    {
        const ScopedHostWriteHook hook;
        g_expectedHostWriteAddress = reinterpret_cast<std::uintptr_t>(readOnly);
        g_expectedHostWriteSize = sizeof(WebCore::Color);
        g_expectedHostWriteHits = 0;
        errno = 42;
        Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC1EOS0_(&target, std::move(*readOnly)); return 0; }, "_ZN7WebCore5ColorC1EOS0_"));
        Require(g_expectedHostWriteHits == 1 && errno == 42);
        g_expectedHostWriteHits = 0;
        errno = 43;
        Require(FaultsAsNotImplemented([&] { _ZN7WebCore5ColorC2EOS0_(&target, std::move(*readOnly)); return 0; }, "_ZN7WebCore5ColorC2EOS0_"));
        Require(g_expectedHostWriteHits == 1 && errno == 43);
        g_expectedHostWriteHits = 0;
        errno = 44;
        Require(FaultsAsNotImplemented([&] { return _ZN7WebCore5ColoraSEOS0_(&target, std::move(*readOnly)); }, "_ZN7WebCore5ColoraSEOS0_"));
        Require(g_expectedHostWriteHits == 1 && errno == 44);
    }
    Require(target.m_colorAndFlags == 0x55667788ull);

    target.m_colorAndFlags = 0x55667788ull;
    Require(FaultsAsNotImplemented([&] { return _ZN7WebCore5ColoraSERKS0_(unreadable, source); }, "_ZN7WebCore5ColoraSERKS0_"));
    Require(FaultsAsNotImplemented([&] { return _ZN7WebCore5ColoraSERKS0_(&target, *unreadable); }, "_ZN7WebCore5ColoraSERKS0_"));
    Require(FaultsAsNotImplemented([&] { return _ZN7WebCore5ColoraSERKS0_(readOnly, source); }, "_ZN7WebCore5ColoraSERKS0_"));
    Require(FaultsAsNotImplemented([&] { return _ZN7WebCore5ColoraSEOS0_(unreadable, std::move(source)); }, "_ZN7WebCore5ColoraSEOS0_"));
    Require(FaultsAsNotImplemented([&] { return _ZN7WebCore5ColoraSEOS0_(&target, std::move(*unreadable)); }, "_ZN7WebCore5ColoraSEOS0_"));
    Require(FaultsAsNotImplemented([&] { return _ZN7WebCore5ColoraSEOS0_(readOnly, std::move(source)); }, "_ZN7WebCore5ColoraSEOS0_"));
    Require(target.m_colorAndFlags == 0x55667788ull && source.m_colorAndFlags == 0x11223344ull);
    Require(_ZN7WebCore5ColoraSERKS0_(&target, source) == &target && target.m_colorAndFlags == 0x11223344ull);

    WebCore::Color derived;
    derived.m_colorAndFlags = 0x55667788ull;
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color14colorWithAlphaEf(&derived, unreadable, 0.5f); }, "_ZNK7WebCore5Color14colorWithAlphaEf"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color8darkenedEv(&derived, unreadable); }, "_ZNK7WebCore5Color8darkenedEv"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color9lightenedEv(&derived, unreadable); }, "_ZNK7WebCore5Color9lightenedEv"));
    Require(derived.m_colorAndFlags == 0x55667788ull);
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color14colorWithAlphaEf(readOnly, &source, 0.5f); }, "_ZNK7WebCore5Color14colorWithAlphaEf"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color8darkenedEv(readOnly, &source); }, "_ZNK7WebCore5Color8darkenedEv"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color9lightenedEv(readOnly, &source); }, "_ZNK7WebCore5Color9lightenedEv"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color9lightnessEv(unreadable); }, "_ZNK7WebCore5Color9lightnessEv"));
    Require(FaultsAsNotImplemented([&] { return _ZNK7WebCore5Color9luminanceEv(unreadable); }, "_ZNK7WebCore5Color9luminanceEv"));
    Require(AlmostEqual(_ZNK7WebCore5Color9lightnessEv(readOnly), 0.0));
    UnmapPage(readOnly);
}

static void TestAffineTransform() {
    WebCore::AffineTransform at;
    Require(_ZNK7WebCore15AffineTransform10isIdentityEv(&at));

    _ZN7WebCore15AffineTransform9translateEdd(&at, 10.0, 20.0);
    Require(!_ZNK7WebCore15AffineTransform10isIdentityEv(&at));

    WebCore::FloatPoint p{0.0f, 0.0f};
    WebCore::FloatPoint mp = _ZNK7WebCore15AffineTransform8mapPointERKNS_10FloatPointE(&at, p);
    Require(AlmostEqual(mp.m_x, 10.0f));
    Require(AlmostEqual(mp.m_y, 20.0f));

    WebCore::IntPoint ip{5, 5};
    WebCore::IntPoint mip = _ZNK7WebCore15AffineTransform8mapPointERKNS_8IntPointE(&at, ip);
    Require(mip.m_x == 15);
    Require(mip.m_y == 25);

    _ZN7WebCore15AffineTransform12makeIdentityEv(&at);
    Require(_ZNK7WebCore15AffineTransform10isIdentityEv(&at));

    _ZN7WebCore15AffineTransform5scaleEd(&at, 2.0);
    Require(AlmostEqual(_ZNK7WebCore15AffineTransform6xScaleEv(&at), 2.0));
    Require(AlmostEqual(_ZNK7WebCore15AffineTransform6yScaleEv(&at), 2.0));

    WebCore::FloatSize scaleSz{1.5f, 0.5f};
    _ZN7WebCore15AffineTransform5scaleERKNS_9FloatSizeE(&at, scaleSz);
    Require(AlmostEqual(_ZNK7WebCore15AffineTransform6xScaleEv(&at), 3.0));
    Require(AlmostEqual(_ZNK7WebCore15AffineTransform6yScaleEv(&at), 1.0));

    WebCore::FloatPoint transPt{2.0f, 3.0f};
    _ZN7WebCore15AffineTransform9translateERKNS_10FloatPointE(&at, transPt);

    WebCore::FloatSize transSz{1.0f, 2.0f};
    _ZN7WebCore15AffineTransform9translateERKNS_9FloatSizeE(&at, transSz);

    WebCore::AffineTransform skewT;
    _ZN7WebCore15AffineTransform4skewEdd(&skewT, 0.0, 45.0);
    Require(!_ZNK7WebCore15AffineTransform10isIdentityEv(&skewT));

    WebCore::AffineTransform shearT;
    _ZN7WebCore15AffineTransform5shearEdd(&shearT, 0.2, 0.3);
    Require(!_ZNK7WebCore15AffineTransform10isIdentityEv(&shearT));

    WebCore::AffineTransform multT;
    _ZN7WebCore15AffineTransform8multiplyERKS0_(&multT, skewT);

    _ZN7WebCore15AffineTransform12makeIdentityEv(&at);
    _ZN7WebCore15AffineTransform5flipXEv(&at);
    Require(AlmostEqual(at.m_transform[0], -1.0));

    _ZN7WebCore15AffineTransform5flipYEv(&at);
    Require(AlmostEqual(at.m_transform[3], -1.0));

    _ZN7WebCore15AffineTransform12makeIdentityEv(&at);
    _ZN7WebCore15AffineTransform6rotateEd(&at, 90.0);
    WebCore::FloatPoint rp = _ZNK7WebCore15AffineTransform8mapPointERKNS_10FloatPointE(
        &at, WebCore::FloatPoint{1.0f, 0.0f});
    Require(AlmostEqual(rp.m_x, 0.0f));
    Require(AlmostEqual(rp.m_y, 1.0f));

    _ZN7WebCore15AffineTransform12makeIdentityEv(&at);
    _ZN7WebCore15AffineTransform15scaleNonUniformEdd(&at, 2.0, 3.0);
    WebCore::FloatRect fr{WebCore::FloatPoint{10.0f, 10.0f}, WebCore::FloatSize{5.0f, 5.0f}};
    WebCore::FloatRect mfr = _ZNK7WebCore15AffineTransform7mapRectERKNS_9FloatRectE(&at, fr);
    Require(AlmostEqual(mfr.m_location.m_x, 20.0f));
    Require(AlmostEqual(mfr.m_location.m_y, 30.0f));
    Require(AlmostEqual(mfr.m_size.m_width, 10.0f));
    Require(AlmostEqual(mfr.m_size.m_height, 15.0f));

    WebCore::IntRect ir{WebCore::IntPoint{10, 10}, WebCore::IntSize{5, 5}};
    WebCore::IntRect mir = _ZNK7WebCore15AffineTransform7mapRectERKNS_7IntRectE(&at, ir);
    Require(mir.m_location.m_x == 20);
    Require(mir.m_size.m_width == 10);

    WebCore::FloatSize fsz{10.0f, 20.0f};
    WebCore::FloatSize mfsz = _ZNK7WebCore15AffineTransform7mapSizeERKNS_9FloatSizeE(&at, fsz);
    Require(AlmostEqual(mfsz.m_width, 20.0f));
    Require(AlmostEqual(mfsz.m_height, 60.0f));

    WebCore::IntSize isz{10, 20};
    WebCore::IntSize misz = _ZNK7WebCore15AffineTransform7mapSizeERKNS_7IntSizeE(&at, isz);
    Require(misz.m_width == 20);
    Require(misz.m_height == 60);

    WebCore::FloatQuad q{
        WebCore::FloatPoint{0.0f, 0.0f},
        WebCore::FloatPoint{10.0f, 0.0f},
        WebCore::FloatPoint{10.0f, 10.0f},
        WebCore::FloatPoint{0.0f, 10.0f}
    };
    WebCore::FloatQuad mq = _ZNK7WebCore15AffineTransform7mapQuadERKNS_9FloatQuadE(&at, q);
    Require(AlmostEqual(mq.m_p2.m_x, 20.0f));

    WebCore::TransformationMatrix tm = _ZNK7WebCore15AffineTransform22toTransformationMatrixEv(&at);
    Require(AlmostEqual(tm.m_matrix[0][0], 2.0));
    Require(AlmostEqual(tm.m_matrix[1][1], 3.0));
}

static void TestRectanglesOutOfRange() {
    const WebCore::AffineTransform quarterTurn{{0.0, 1.0, -1.0, 0.0, 0.0, 0.0}};
    const WebCore::FloatRect endless{{0.0f, 0.0f}, {std::numeric_limits<float>::infinity(), 10.0f}};
    const WebCore::FloatRect turned = _ZNK7WebCore15AffineTransform7mapRectERKNS_9FloatRectE(&quarterTurn, endless);
    Require(turned.x() == 0.0f && turned.y() == 0.0f && turned.width() == 0.0f && std::isinf(turned.height()));
    const WebCore::AffineTransform backTurn{{0.0, -1.0, 1.0, 0.0, 0.0, 0.0}};
    const WebCore::FloatRect turnedBack = _ZNK7WebCore15AffineTransform7mapRectERKNS_9FloatRectE(&backTurn, endless);
    Require(turnedBack.x() == 0.0f && turnedBack.width() == 0.0f && std::isinf(turnedBack.y()) && std::isinf(turnedBack.height()));

    const WebCore::AffineTransform widen{{5.0, 0.0, 0.0, 1.0, 0.0, 0.0}};
    const WebCore::IntSize size = _ZNK7WebCore15AffineTransform7mapSizeERKNS_7IntSizeE(&widen, WebCore::IntSize{1 << 30, 3});
    Require(size.m_width == 1 << 30 && size.m_height == 3);
    const WebCore::IntPoint point = _ZNK7WebCore15AffineTransform8mapPointERKNS_8IntPointE(&widen, WebCore::IntPoint{1 << 30, 3});
    Require(point.m_x == 1 << 30 && point.m_y == 3);

    const WebCore::IntRect centered{WebCore::IntPoint{-(1 << 30), 0}, WebCore::IntSize{std::numeric_limits<int>::max(), 2}};
    const WebCore::IntRect rect = _ZNK7WebCore15AffineTransform7mapRectERKNS_7IntRectE(&widen, centered);
    Require(rect.m_location.m_x == std::numeric_limits<int>::min() && rect.m_size.m_width == std::numeric_limits<int>::max());
    Require(rect.m_location.m_y == 0 && rect.m_size.m_height == 2);
}

static void TestAspectRatioAddsEachSideAlone() {
    const WebCore::FloatRect wide{{0.0f, 0.0f}, {2.1f, 10.0f}};
    const WebCore::FloatRect inside = _ZN7WebCore36largestRectWithAspectRatioInsideRectEfRKNS_9FloatRectE(1.0f, wide);
    Require(inside.width() == 2.1f && inside.height() == 0x1.0cccce0p+1f);
    const WebCore::FloatRect tall{{0.0f, 0.0f}, {10.0f, 2.1f}};
    const WebCore::FloatRect narrowed = _ZN7WebCore36largestRectWithAspectRatioInsideRectEfRKNS_9FloatRectE(1.0f, tall);
    Require(narrowed.height() == 2.1f && narrowed.width() == 0x1.0cccce0p+1f);
}

static void TestTransformationMatrix() {
    WebCore::TransformationMatrix tm;
    Require(_ZNK7WebCore20TransformationMatrix12isInvertibleEv(&tm));

    _ZN7WebCore20TransformationMatrix11translate3dEddd(&tm, 5.0, 10.0, 15.0);
    Require(AlmostEqual(tm.m_matrix[3][0], 5.0));
    Require(AlmostEqual(tm.m_matrix[3][1], 10.0));
    Require(AlmostEqual(tm.m_matrix[3][2], 15.0));

    _ZN7WebCore20TransformationMatrix9translateEdd(&tm, 5.0, 5.0);
    Require(AlmostEqual(tm.m_matrix[3][0], 10.0));
    Require(AlmostEqual(tm.m_matrix[3][1], 15.0));

    WebCore::FloatPoint p{0.0f, 0.0f};
    WebCore::FloatPoint mp = _ZNK7WebCore20TransformationMatrix8mapPointERKNS_10FloatPointE(&tm, p);
    Require(AlmostEqual(mp.m_x, 10.0f));
    Require(AlmostEqual(mp.m_y, 15.0f));

    WebCore::TransformationMatrix scaleMat;
    _ZN7WebCore20TransformationMatrix5scaleEd(&scaleMat, 3.0);
    _ZN7WebCore20TransformationMatrix5flipXEv(&scaleMat);
    Require(AlmostEqual(scaleMat.m_matrix[0][0], -3.0));
    _ZN7WebCore20TransformationMatrix5flipYEv(&scaleMat);
    Require(AlmostEqual(scaleMat.m_matrix[1][1], -3.0));
    _ZN7WebCore20TransformationMatrix8multiplyERKS0_(&tm, scaleMat);

    WebCore::TransformationMatrix rotMat;
    _ZN7WebCore20TransformationMatrix6rotateEd(&rotMat, 90.0);
    Require(AlmostEqual(rotMat.m_matrix[0][1], 1.0));

    for (const double turns : {360.0, -360.0, 720.0, 3600.0, 0.0, -0.0}) {
        WebCore::TransformationMatrix turned;
        Require(&_ZN7WebCore20TransformationMatrix6rotateEd(&turned, turns) == &turned);
        Require(turned.m_matrix[0][0] == 1.0 && turned.m_matrix[0][1] == 0.0);
        Require(turned.m_matrix[1][0] == 0.0 && turned.m_matrix[1][1] == 1.0);
        const WebCore::IntRect whole{WebCore::IntPoint{0, 0}, WebCore::IntSize{100, 100}};
        const WebCore::IntRect mapped = _ZNK7WebCore20TransformationMatrix7mapRectERKNS_7IntRectE(&turned, whole);
        Require(mapped.m_location.m_x == 0 && mapped.m_location.m_y == 0);
        Require(mapped.m_size.m_width == 100 && mapped.m_size.m_height == 100);
    }
    WebCore::TransformationMatrix sheared;
    _ZN7WebCore20TransformationMatrix4skewEdd(&sheared, 30.0, 45.0);
    const WebCore::TransformationMatrix shearedBefore = sheared;
    _ZN7WebCore20TransformationMatrix6rotateEd(&sheared, 360.0);
    for (int row = 0; row < 4; ++row)
        for (int column = 0; column < 4; ++column)
            Require(sheared.m_matrix[row][column] == shearedBefore.m_matrix[row][column]);
    WebCore::TransformationMatrix half;
    _ZN7WebCore20TransformationMatrix6rotateEd(&half, 180.0);
    Require(half.m_matrix[0][0] == -1.0 && half.m_matrix[1][1] == -1.0);
    Require(half.m_matrix[0][1] != 0.0 && AlmostEqual(half.m_matrix[0][1], 0.0));

    WebCore::TransformationMatrix rot3dMat;
    _ZN7WebCore20TransformationMatrix8rotate3dEddd(&rot3dMat, 0.0, 90.0, 0.0);
    Require(_ZNK7WebCore20TransformationMatrix12isInvertibleEv(&rot3dMat));

    WebCore::TransformationMatrix skewMat;
    _ZN7WebCore20TransformationMatrix4skewEdd(&skewMat, 30.0, 45.0);
    Require(_ZNK7WebCore20TransformationMatrix12isInvertibleEv(&skewMat));

    _ZN7WebCore20TransformationMatrix10makeAffineEv(&tm);
    Require(AlmostEqual(tm.m_matrix[0][2], 0.0));
    Require(AlmostEqual(tm.m_matrix[3][2], 0.0));

    WebCore::AffineTransform at = _ZNK7WebCore20TransformationMatrix17toAffineTransformEv(&tm);
    Require(AlmostEqual(at.m_transform[0], tm.m_matrix[0][0]));

    WebCore::FloatRect srcR{WebCore::FloatPoint{0.0f, 0.0f}, WebCore::FloatSize{100.0f, 100.0f}};
    WebCore::FloatRect dstR{WebCore::FloatPoint{50.0f, 50.0f}, WebCore::FloatSize{200.0f, 200.0f}};
    WebCore::TransformationMatrix r2r = _ZN7WebCore20TransformationMatrix10rectToRectERKNS_9FloatRectES3_(srcR, dstR);
    Require(AlmostEqual(r2r.m_matrix[0][0], 2.0));
    Require(AlmostEqual(r2r.m_matrix[1][1], 2.0));
    Require(AlmostEqual(r2r.m_matrix[3][0], 50.0));
    Require(AlmostEqual(r2r.m_matrix[3][1], 50.0));

    WebCore::FloatQuad q{
        WebCore::FloatPoint{0.0f, 0.0f},
        WebCore::FloatPoint{10.0f, 0.0f},
        WebCore::FloatPoint{10.0f, 10.0f},
        WebCore::FloatPoint{0.0f, 10.0f}
    };
    WebCore::FloatQuad mq = _ZNK7WebCore20TransformationMatrix7mapQuadERKNS_9FloatQuadE(&r2r, q);
    Require(AlmostEqual(mq.m_p1.m_x, 50.0f));
    Require(AlmostEqual(mq.m_p2.m_x, 70.0f));

    WebCore::FloatRect mr = _ZNK7WebCore20TransformationMatrix7mapRectERKNS_9FloatRectE(&r2r, srcR);
    Require(AlmostEqual(mr.m_location.m_x, 50.0f));
    Require(AlmostEqual(mr.m_size.m_width, 200.0f));

    WebCore::TransformationMatrix fromAt1;
    _ZN7WebCore20TransformationMatrixC1ERKNS_15AffineTransformE(&fromAt1, at);
    Require(AlmostEqual(fromAt1.m_matrix[0][0], at.m_transform[0]));

    WebCore::TransformationMatrix fromAt2;
    _ZN7WebCore20TransformationMatrixC2ERKNS_15AffineTransformE(&fromAt2, at);
    Require(AlmostEqual(fromAt2.m_matrix[0][0], at.m_transform[0]));
}

static WebCore::TransformationMatrix ReferencePerspective(const WebCore::TransformationMatrix& input, double perspective) {
    const std::array<double, 16> transform{
        1.0, 0.0, 0.0, 0.0,
        0.0, 1.0, 0.0, 0.0,
        0.0, 0.0, 1.0, perspective != 0.0 ? -1.0 / perspective : 0.0,
        0.0, 0.0, 0.0, 1.0
    };
    WebCore::TransformationMatrix result;
    for (unsigned row = 0; row < 4; ++row) {
        for (unsigned column = 0; column < 4; column += 2) {
            auto value = _mm_mul_pd(_mm_loadu_pd(&input.m_matrix[0][column]), _mm_set1_pd(transform[row * 4]));
            for (unsigned term = 1; term < 4; ++term) {
                value = _mm_add_pd(value, _mm_mul_pd(_mm_loadu_pd(&input.m_matrix[term][column]),
                                                  _mm_set1_pd(transform[row * 4 + term])));
            }
            _mm_storeu_pd(&result.m_matrix[row][column], value);
        }
    }
    return result;
}

static void RequirePerspectiveResult(const WebCore::TransformationMatrix& actual, const WebCore::TransformationMatrix& expected) {
    for (unsigned row = 0; row < 4; ++row) {
        for (unsigned column = 0; column < 4; ++column) {
            const double value = actual.m_matrix[row][column];
            const double reference = expected.m_matrix[row][column];
            if (std::isnan(reference)) {
                Require(std::isnan(value));
            } else if (reference == 0.0 || std::isinf(reference)) {
                Require(std::bit_cast<std::uint64_t>(value) == std::bit_cast<std::uint64_t>(reference));
            } else {
                Require(std::isfinite(value));
                Require(std::abs(value - reference) <= 8.0 * std::numeric_limits<double>::epsilon()
                    * std::max(std::abs(value), std::abs(reference)));
            }
        }
    }
}

static void TestApplyPerspective() {
    static_assert(sizeof(WebCore::TransformationMatrix) == 128);
    static_assert(alignof(WebCore::TransformationMatrix) == 16);
    struct GuardedMatrix {
        std::array<std::uint64_t, 2> before;
        WebCore::TransformationMatrix value;
        std::array<std::uint64_t, 2> after;
    };
    static_assert(offsetof(GuardedMatrix, value) == 16);
    static_assert(offsetof(GuardedMatrix, after) == 144);
    const std::array<std::uint64_t, 2> canary{0x123456789abcdef0ULL, 0xfedcba9876543210ULL};
    std::array<WebCore::TransformationMatrix, 7> inputs;
    inputs[1].m_matrix[3][0] = 5.0;
    inputs[1].m_matrix[3][1] = -7.0;
    inputs[1].m_matrix[3][2] = 12.0;
    inputs[2].m_matrix[0][0] = 2.0;
    inputs[2].m_matrix[1][1] = 3.0;
    inputs[2].m_matrix[2][2] = -4.0;
    inputs[3].m_matrix[2][3] = -0.125;
    for (unsigned row = 0; row < 4; ++row) {
        for (unsigned column = 0; column < 4; ++column) {
            const double magnitude = 1.0 + row * 4 + column;
            inputs[4].m_matrix[row][column] = column % 2 ? -magnitude : magnitude;
            inputs[5].m_matrix[row][column] = -0.0;
        }
    }
    inputs[6].m_matrix[0][0] = std::numeric_limits<double>::infinity();
    inputs[6].m_matrix[1][1] = std::numeric_limits<double>::quiet_NaN();
    inputs[6].m_matrix[3][2] = -std::numeric_limits<double>::infinity();
    const std::array<double, 12> perspectives{
        4.0, -8.0, 0.0, -0.0,
        std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity(),
        std::numeric_limits<double>::quiet_NaN(),
        std::numeric_limits<double>::min(), -std::numeric_limits<double>::min(),
        std::numeric_limits<double>::denorm_min(), -std::numeric_limits<double>::denorm_min(), 3.25
    };
    auto* applyPerspective = &_ZN7WebCore20TransformationMatrix16applyPerspectiveEd;
    for (const auto& input : inputs) {
        const auto original = std::bit_cast<std::array<std::uint64_t, 16>>(input);
        for (double perspective : perspectives) {
            GuardedMatrix guarded{canary, input, canary};
            const auto expected = ReferencePerspective(input, perspective);
            Require(&applyPerspective(&guarded.value, perspective) == &guarded.value);
            RequirePerspectiveResult(guarded.value, expected);
            Require(guarded.before == canary && guarded.after == canary);
        }
        GuardedMatrix guarded{canary, input, canary};
        auto expected = input;
        for (double perspective : {4.0, -8.0, 16.0, 0.0}) {
            expected = ReferencePerspective(expected, perspective);
            Require(&applyPerspective(&guarded.value, perspective) == &guarded.value);
            RequirePerspectiveResult(guarded.value, expected);
            Require(guarded.before == canary && guarded.after == canary);
        }
        Require((std::bit_cast<std::array<std::uint64_t, 16>>(input) == original));
    }
    WebCore::TransformationMatrix identity;
    applyPerspective(&identity, 4.0);
    Require(identity.m_matrix[2][3] == -0.25);
    auto translated = inputs[1];
    applyPerspective(&translated, 4.0);
    Require(translated.m_matrix[2][0] == -1.25);
    Require(translated.m_matrix[2][1] == 1.75);
    Require(translated.m_matrix[2][2] == -2.0);
}

static void TestMatrixTransformOperation() {
    WebCore::MatrixTransformOperation op{};
    op.m_a = 2.0;
    op.m_b = 0.5;
    op.m_c = -0.5;
    op.m_d = 3.0;
    op.m_e = 100.0;
    op.m_f = 200.0;

    WebCore::TransformationMatrix tm = _ZNK7WebCore24MatrixTransformOperation6matrixEv(&op);
    Require(AlmostEqual(tm.m_matrix[0][0], 2.0));
    Require(AlmostEqual(tm.m_matrix[0][1], 0.5));
    Require(AlmostEqual(tm.m_matrix[1][0], -0.5));
    Require(AlmostEqual(tm.m_matrix[1][1], 3.0));
    Require(AlmostEqual(tm.m_matrix[3][0], 100.0));
    Require(AlmostEqual(tm.m_matrix[3][1], 200.0));
    Require(AlmostEqual(tm.m_matrix[2][2], 1.0));
    Require(AlmostEqual(tm.m_matrix[3][3], 1.0));
}

static void TestIntRectScaleOverflowGivesIntMin() {
    WebCore::IntRect ir{WebCore::IntPoint{1000000000, -1000000000}, WebCore::IntSize{1000000000, 3}};
    _ZN7WebCore7IntRect5scaleEf(&ir, 10.0f);
    Require(ir.m_location.m_x == std::numeric_limits<int>::min());
    Require(ir.m_location.m_y == std::numeric_limits<int>::min());
    Require(ir.m_size.m_width == std::numeric_limits<int>::min());
    Require(ir.m_size.m_height == 30);
}

static bool BackendSizeIs(float width, float height, float scale, int expectedWidth, int expectedHeight) {
    WebCore::FloatSize size{width, height};
    WebCore::IntSize result = _ZN7WebCore18ImageBufferBackend20calculateBackendSizeERKNS_9FloatSizeEf(size, scale);
    return result.m_width == expectedWidth && result.m_height == expectedHeight;
}

static void TestCalculateBackendSize() {
    Require(BackendSizeIs(10.2f, 5.1f, 2.0f, 21, 11));
    Require(BackendSizeIs(100.0f, 50.0f, 1.0f, 100, 50));
    Require(BackendSizeIs(0.1f, 0.1f, 1.0f, 1, 1));
    Require(BackendSizeIs(-0.5f, 4.0f, 1.0f, 0, 0));
    Require(BackendSizeIs(0.0f, 10.0f, 1.0f, 0, 0));
    Require(BackendSizeIs(10.0f, -3.0f, 1.0f, 0, 0));
    Require(BackendSizeIs(10.0f, 10.0f, 0.0f, 0, 0));
    Require(BackendSizeIs(10.0f, 10.0f, -1.0f, 0, 0));
    Require(BackendSizeIs(3e9f, 10.0f, 1.0f, 0, 0));
    Require(BackendSizeIs(10.0f, 2147483648.0f, 1.0f, 0, 0));
    Require(BackendSizeIs(std::numeric_limits<float>::quiet_NaN(), 10.0f, 1.0f, 0, 0));
    Require(BackendSizeIs(10.0f, std::numeric_limits<float>::infinity(), 1.0f, 0, 0));
    Require(BackendSizeIs(1073741824.0f, 1.0f, 1.0f, 0, 0));
    Require(BackendSizeIs(1073741823.0f, 1.0f, 1.0f, 0, 0));
    Require(BackendSizeIs(536870912.0f, 1.0f, 1.0f, 536870912, 1));
    Require(BackendSizeIs(1.0f, 1000000000.0f, 1.0f, 1, 1000000000));
    Require(BackendSizeIs(70000.0f, 70000.0f, 1.0f, 0, 0));
    Require(BackendSizeIs(32768.0f, 32767.0f, 1.0f, 32768, 32767));
    Require(BackendSizeIs(32768.0f, 32768.0f, 1.0f, 0, 0));
    Require(BackendSizeIs(1.0f, 1073741824.0f, 1.0f, 0, 0));
}

int main() {
    TestFindIntersection();
    ProgramSdkVersion::Set(0x09000000);
    TestFloatPoint();
    TestFloatSize();
    TestFloatSizeFromIntSize();
    TestFloatRect();
    TestFloatQuad();
    TestFloatRoundedRect();
    TestIntPointIntSizeIntRect();
    TestColorMoveAssignEqual();
    TestColorOutOfLineConstructors();
    TestColorOutOfLineCopyAssign();
    TestColorOutOfLineMoveAssign();
    TestColorOutOfLineFaults();
    TestColorOutOfLineOperations();
    TestColorOutOfLineWithAlpha();
    TestColorOutOfLineOperationFaults();
    TestColorOutOfLineWithAlphaUnwritableResult();
    TestColorOutOfLineEndlessGamutMapping();
    TestLayoutRect();
    TestRoundedRect();
    TestFloatSizeIsZeroThreshold();
    TestLayoutRectSaturatedEdges();
    TestLayoutRectScaleInfinite();
    TestRoundedRectSaturatedCorners();
    TestColor();
    TestColorGuestPointers();
    TestAffineTransform();
    TestRectanglesOutOfRange();
    TestAspectRatioAddsEachSideAlone();
    TestTransformationMatrix();
    TestApplyPerspective();
    TestMatrixTransformOperation();
    TestIntRectScaleOverflowGivesIntMin();
    TestCalculateBackendSize();
    return 0;
}
