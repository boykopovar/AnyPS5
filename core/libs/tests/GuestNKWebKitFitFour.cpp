#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/WebCoreTypes.hpp"

#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif

static void Check(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "FloatRect fit 4 check failed at %d\n", line);
        std::abort();
    }
}
#define Require(value) Check((value), __LINE__)

static bool Equals(const WebCore::FloatRect& rect, float x, float y, float width, float height) {
    return rect.m_location.m_x == x && rect.m_location.m_y == y &&
        rect.m_size.m_width == width && rect.m_size.m_height == height;
}

template <typename TFunction>
static void Throws(TFunction function) {
    bool threw = false;
    try { function(); } catch (const std::runtime_error&) { threw = true; }
    Require(threw);
}

static unsigned char* Map() {
#ifdef _WIN32
    auto* result = static_cast<unsigned char*>(VirtualAlloc(nullptr, 8192, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
    Require(result != nullptr);
    DWORD previous = 0;
    Require(VirtualProtect(result + 4096, 4096, PAGE_NOACCESS, &previous) != 0);
#else
    auto* result = static_cast<unsigned char*>(mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON, -1, 0));
    Require(result != MAP_FAILED);
    Require(mprotect(result + 4096, 4096, PROT_NONE) == 0);
#endif
    return result;
}

int main() {
    std::array<WebCore::FloatPoint, 4> points{{{8.0f, -3.0f}, {-2.0f, 7.0f}, {4.0f, -9.0f}, {12.0f, 5.0f}}};
    WebCore::FloatRect rect{{100.0f, 100.0f}, {-7.0f, -7.0f}};
    errno = EDOM;
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(&rect, points[0], points[1], points[2], points[3]);
    Require(errno == EDOM);
    Require(Equals(rect, -2.0f, -9.0f, 14.0f, 16.0f));
    for (std::size_t rotation = 0; rotation < points.size(); ++rotation) {
        const auto first = points.front();
        for (std::size_t i = 1; i < points.size(); ++i) points[i - 1] = points[i];
        points.back() = first;
        _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(&rect, points[0], points[1], points[2], points[3]);
        Require(Equals(rect, -2.0f, -9.0f, 14.0f, 16.0f));
    }
    rect.m_location = points.front();
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(&rect, rect.m_location, points[1], points[2], points[3]);
    Require(Equals(rect, -2.0f, -9.0f, 14.0f, 16.0f));
    for (auto& point : points) point = {3.0f, 4.0f};
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(&rect, points[0], points[1], points[2], points[3]);
    Require(Equals(rect, 3.0f, 4.0f, 0.0f, 0.0f));
    for (auto& point : points) point = {0.0f, 0.0f};
    points[0] = {-0.0f, -0.0f};
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(&rect, points[0], points[1], points[2], points[3]);
    Require(std::signbit(rect.m_location.m_x) && std::signbit(rect.m_location.m_y));
    Require(rect.m_size.m_width == 0.0f && !std::signbit(rect.m_size.m_width));
    const float infinity = std::numeric_limits<float>::infinity();
    points[0] = {-infinity, -infinity};
    points[1] = {infinity, infinity};
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(&rect, points[0], points[1], points[2], points[3]);
    Require(Equals(rect, -infinity, -infinity, infinity, infinity));
    for (auto& point : points) point = {2.0f, 3.0f};
    points[1] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::quiet_NaN()};
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(&rect, points[0], points[1], points[2], points[3]);
    Require(Equals(rect, 2.0f, 3.0f, 0.0f, 0.0f));
    points[1] = {4.0f, 5.0f};
    points[2] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::quiet_NaN()};
    points[3] = {-10.0f, 20.0f};
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(&rect, points[0], points[1], points[2], points[3]);
    Require(Equals(rect, 2.0f, 3.0f, 2.0f, 2.0f));
    points[0] = points[2];
    _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(&rect, points[0], points[1], points[2], points[3]);
    Require(std::isnan(rect.m_location.m_x) && std::isnan(rect.m_location.m_y));
    Require(std::isnan(rect.m_size.m_width) && std::isnan(rect.m_size.m_height));
    for (auto& point : points) point = {2.0f, 3.0f};
    rect = {{5.0f, 6.0f}, {7.0f, 8.0f}};
    const auto original = rect;
    auto* mapping = Map();
    const auto* bad = reinterpret_cast<const WebCore::FloatPoint*>(mapping + 4092);
    errno = ERANGE;
    Throws([&] { _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(&rect, *bad, points[1], points[2], points[3]); });
    Require(errno == ERANGE);
    Require(std::memcmp(&rect, &original, sizeof(rect)) == 0);
    auto* partial = reinterpret_cast<WebCore::FloatRect*>(mapping + 4088);
    std::memset(mapping + 4088, 0x5a, 8);
    Throws([&] { _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(partial, points[0], points[1], points[2], points[3]); });
    for (unsigned i = 0; i < 8; ++i) Require(mapping[4088 + i] == 0x5a);
    Throws([&] { _ZN7WebCore9FloatRect11fitToPointsERKNS_10FloatPointES3_S3_S3_(nullptr, points[0], points[1], points[2], points[3]); });
#ifdef _WIN32
    Require(VirtualFree(mapping, 0, MEM_RELEASE) != 0);
#else
    Require(munmap(mapping, 8192) == 0);
#endif
}
