#include "prx/libc/include/General.hpp"
#include "prx/libcairo/include/Path.hpp"

#include <CairoBackend.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <type_traits>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

static_assert(std::is_same_v<decltype(&cairo_transform), void (APS5_VABI*)(CairoContext*, const CairoMatrix*)>);
static_assert(std::is_same_v<decltype(&cairo_set_matrix), void (APS5_VABI*)(CairoContext*, const CairoMatrix*)>);
static_assert(std::is_same_v<decltype(&cairo_get_matrix), void (APS5_VABI*)(CairoContext*, CairoMatrix*)>);
static_assert(std::is_same_v<decltype(&cairo_user_to_device), void (APS5_VABI*)(CairoContext*, double*, double*)>);
static_assert(std::is_same_v<decltype(&cairo_user_to_device_distance), void (APS5_VABI*)(CairoContext*, double*, double*)>);
static_assert(std::is_same_v<decltype(&cairo_device_to_user), void (APS5_VABI*)(CairoContext*, double*, double*)>);
static_assert(std::is_same_v<decltype(&cairo_device_to_user_distance), void (APS5_VABI*)(CairoContext*, double*, double*)>);
static_assert(std::is_same_v<decltype(&cairo_set_dash), void (APS5_VABI*)(CairoContext*, const double*, int, double)>);
static_assert(std::is_same_v<decltype(&cairo_get_dash), void (APS5_VABI*)(CairoContext*, double*, double*)>);
static_assert(std::is_same_v<decltype(&cairo_get_current_point), void (APS5_VABI*)(CairoContext*, double*, double*)>);
static_assert(std::is_same_v<decltype(&cairo_path_extents), void (APS5_VABI*)(CairoContext*, double*, double*, double*, double*)>);
static_assert(std::is_same_v<decltype(&cairo_fill_extents), void (APS5_VABI*)(CairoContext*, double*, double*, double*, double*)>);
static_assert(std::is_same_v<decltype(&cairo_stroke_extents), void (APS5_VABI*)(CairoContext*, double*, double*, double*, double*)>);
static_assert(std::is_same_v<decltype(&cairo_clip_extents), void (APS5_VABI*)(CairoContext*, double*, double*, double*, double*)>);

namespace {

void Require(bool value, int line) {
    if (!value) {
        std::fprintf(stderr, "Cairo context guest pointer test failed at line %d\n", line);
        std::abort();
    }
}

#define CHECK(condition) Require((condition), __LINE__)

bool Close(double a, double b) {
    return std::abs(a - b) <= 1e-9 * (1.0 + std::abs(a) + std::abs(b));
}

struct ReadOnlyPage {
    void* address = nullptr;
    std::size_t size = 0;

    explicit ReadOnlyPage(const void* data, std::size_t bytes) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        size = info.dwPageSize;
        address = VirtualAlloc(nullptr, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        CHECK(address != nullptr);
        std::memcpy(address, data, bytes);
        DWORD previous = 0;
        CHECK(VirtualProtect(address, size, PAGE_READONLY, &previous) != 0);
#else
        const long page = sysconf(_SC_PAGESIZE);
        CHECK(page > 0);
        size = static_cast<std::size_t>(page);
        address = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(address != MAP_FAILED);
        std::memcpy(address, data, bytes);
        CHECK(mprotect(address, size, PROT_READ) == 0);
#endif
    }

    ~ReadOnlyPage() {
        if (!address) return;
#ifdef _WIN32
        VirtualFree(address, 0, MEM_RELEASE);
#else
        munmap(address, size);
#endif
    }
};

template <typename Fn>
void ExpectThrowsPreservingErrno(Fn&& fn, int line) {
    errno = 71;
    bool threw = false;
    try {
        fn();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    Require(threw && errno == 71, line);
}

#define EXPECT_REJECTED(...) ExpectThrowsPreservingErrno([&] { __VA_ARGS__; }, __LINE__)

#define EXPECT_FAULT(...)                                        \
    do {                                                         \
        const auto calls = NotImplementedCalls_nid_no_patch();   \
        EXPECT_REJECTED(__VA_ARGS__);                            \
        CHECK(NotImplementedCalls_nid_no_patch() == calls);      \
    } while (false)

CairoContext* CreateContext() {
    CairoSurface* surface = cairo_image_surface_create(0, 16, 16);
    CHECK(surface != nullptr);
    CairoContext* context = cairo_create(surface);
    cairo_surface_destroy(surface);
    CHECK(context != nullptr);
    return context;
}

void LongDashes() {
    constexpr int count = 5000;
    std::vector<double> dashes(count);
    for (int i = 0; i < count; ++i)
        dashes[static_cast<std::size_t>(i)] = 1.0 + i % 7;
    CairoContext* context = CreateContext();
    cairo_set_dash(context, dashes.data(), count, 2.5);
    CHECK(cairo_get_dash_count(context) == count);
    std::vector<double> retrieved(count, -1.0);
    double offset = -1.0;
    cairo_get_dash(context, retrieved.data(), &offset);
    CHECK(retrieved == dashes);
    CHECK(Close(offset, 2.5));
    cairo_destroy(context);
}

void InvalidDashFromCairo() {
    constexpr int count = 5000;
    std::vector<double> dashes(count, 3.0);
    dashes[4500] = -1.0;
    CairoContext* context = CreateContext();
    cairo_set_dash(context, dashes.data(), count, 0.0);
    CHECK(aps5_cairo_status(reinterpret_cast<cairo_t*>(context)) == CAIRO_STATUS_INVALID_DASH);
    cairo_destroy(context);
}

struct GuardedDoubles {
    void* base = nullptr;
    std::size_t bytes = 0;
    double* data = nullptr;

    explicit GuardedDoubles(std::size_t count) {
#ifdef _WIN32
        SYSTEM_INFO info{};
        GetSystemInfo(&info);
        const std::size_t page = info.dwPageSize;
#else
        const long pageSize = sysconf(_SC_PAGESIZE);
        CHECK(pageSize > 0);
        const auto page = static_cast<std::size_t>(pageSize);
#endif
        const std::size_t readable = (count * sizeof(double) + page - 1) / page * page;
        bytes = readable + page;
#ifdef _WIN32
        base = VirtualAlloc(nullptr, bytes, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        CHECK(base != nullptr);
        DWORD previous = 0;
        CHECK(VirtualProtect(static_cast<char*>(base) + readable, page, PAGE_NOACCESS, &previous) != 0);
#else
        base = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(base != MAP_FAILED);
        CHECK(mprotect(static_cast<char*>(base) + readable, page, PROT_NONE) == 0);
#endif
        data = reinterpret_cast<double*>(static_cast<char*>(base) + readable) - count;
        for (std::size_t i = 0; i < count; ++i)
            data[i] = 1.0 + static_cast<double>(i % 5);
    }

    ~GuardedDoubles() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, bytes);
#endif
    }
};

void UnreadableDashTail() {
    constexpr int count = 5000;
    const GuardedDoubles guarded(count);
    CairoContext* context = CreateContext();
    cairo_set_dash(context, guarded.data, count, 0.0);
    CHECK(cairo_get_dash_count(context) == count);
    EXPECT_FAULT(cairo_set_dash(context, guarded.data, count + 1, 0.0));
    EXPECT_FAULT(cairo_set_dash(context, guarded.data, 0x7fffffff, 0.0));
    CHECK(cairo_get_dash_count(context) == count);
    std::vector<double> retrieved(count);
    double offset = -1.0;
    cairo_get_dash(context, retrieved.data(), &offset);
    CHECK(std::equal(retrieved.begin(), retrieved.end(), guarded.data));
    guarded.data[count - 1] = 0.0;
    EXPECT_FAULT(cairo_set_dash(context, guarded.data, count + 1, 0.0));
    CHECK(cairo_get_dash_count(context) == count);
    cairo_destroy(context);

    guarded.data[count - 1] = -1.0;
    context = CreateContext();
    errno = 71;
    cairo_set_dash(context, guarded.data, count + 1, 0.0);
    CHECK(errno == 71);
    CHECK(aps5_cairo_status(reinterpret_cast<cairo_t*>(context)) == CAIRO_STATUS_INVALID_DASH);
    cairo_destroy(context);
}

void NegativeDashCount() {
    const GuardedDoubles guarded(1);
    CairoContext* context = CreateContext();
    const auto calls = NotImplementedCalls_nid_no_patch();
    EXPECT_REJECTED(cairo_set_dash(context, guarded.data, -1, 0.0));
    CHECK(NotImplementedCalls_nid_no_patch() == calls + 1);
    CHECK(aps5_cairo_status(reinterpret_cast<cairo_t*>(context)) == CAIRO_STATUS_SUCCESS);
    CHECK(cairo_get_dash_count(context) == 0);
    cairo_destroy(context);
}

void ContextInError() {
    CairoContext* context = CreateContext();
    const double negative = -1.0;
    cairo_set_dash(context, &negative, 1, 0.0);
    CHECK(aps5_cairo_status(reinterpret_cast<cairo_t*>(context)) == CAIRO_STATUS_INVALID_DASH);
    auto* badMatrix = reinterpret_cast<CairoMatrix*>(std::uintptr_t{0x10});
    auto* bad = reinterpret_cast<double*>(std::uintptr_t{0x10});
    errno = 71;
    cairo_set_matrix(context, badMatrix);
    cairo_transform(context, badMatrix);
    cairo_user_to_device(context, bad, bad);
    cairo_user_to_device_distance(context, bad, nullptr);
    cairo_device_to_user(context, nullptr, bad);
    cairo_device_to_user_distance(context, nullptr, nullptr);
    cairo_get_dash(context, bad, bad);
    cairo_set_dash(context, bad, 2, 0.0);
    cairo_set_dash(context, nullptr, 2, 0.0);
    CHECK(errno == 71);
    double offset = 99.0;
    cairo_get_dash(context, nullptr, &offset);
    CHECK(offset == 99.0);
    CairoMatrix matrix{};
    cairo_get_matrix(context, &matrix);
    CHECK(Close(matrix.xx, 1.0) && Close(matrix.yy, 1.0));
    EXPECT_FAULT(cairo_get_matrix(context, badMatrix));
    EXPECT_FAULT(cairo_get_current_point(context, bad, nullptr));
    EXPECT_FAULT(cairo_path_extents(context, bad, nullptr, nullptr, nullptr));
    EXPECT_FAULT(cairo_clip_extents(context, nullptr, nullptr, nullptr, bad));
    cairo_destroy(context);
}

} // namespace

int main() {
    CairoSurface* surface = cairo_image_surface_create(0, 128, 128);
    CHECK(surface != nullptr);
    CairoContext* context = cairo_create(surface);
    cairo_surface_destroy(surface);
    CHECK(context != nullptr);

    const std::array<double, 6> seeded{2.0, 0.0, 0.0, 3.0, 10.0, -5.0};
    const ReadOnlyPage roPage(seeded.data(), sizeof(seeded));
    auto* roMatrix = static_cast<CairoMatrix*>(roPage.address);
    auto* roDoubles = static_cast<double*>(roPage.address);

    const auto* badMatrixIn = reinterpret_cast<const CairoMatrix*>(std::uintptr_t{0x10});
    auto* badMatrixOut = reinterpret_cast<CairoMatrix*>(std::uintptr_t{0x10});
    auto* badDouble = reinterpret_cast<double*>(std::uintptr_t{0x10});

    EXPECT_FAULT(cairo_set_matrix(context, nullptr));
    EXPECT_FAULT(cairo_set_matrix(context, badMatrixIn));
    EXPECT_FAULT(cairo_transform(context, nullptr));
    EXPECT_FAULT(cairo_transform(context, badMatrixIn));
    EXPECT_FAULT(cairo_get_matrix(context, nullptr));
    EXPECT_FAULT(cairo_get_matrix(context, badMatrixOut));
    EXPECT_FAULT(cairo_get_matrix(context, roMatrix));

    const CairoMatrix scale{2.0, 0.0, 0.0, 3.0, 4.0, -5.0};
    cairo_set_matrix(context, &scale);
    CairoMatrix translate{1.0, 0.0, 0.0, 1.0, 1.0, 2.0};
    cairo_transform(context, &translate);
    CairoMatrix actual{};
    cairo_get_matrix(context, &actual);
    CHECK(Close(actual.xx, 2.0) && Close(actual.yy, 3.0) && Close(actual.x0, 6.0) && Close(actual.y0, 1.0));

    double x = 3.0;
    double y = 4.0;
    cairo_user_to_device(context, &x, &y);
    CHECK(Close(x, 12.0) && Close(y, 13.0));
    cairo_device_to_user(context, &x, &y);
    CHECK(Close(x, 3.0) && Close(y, 4.0));

    double dx = 5.0;
    double dy = -2.0;
    cairo_user_to_device_distance(context, &dx, &dy);
    CHECK(Close(dx, 10.0) && Close(dy, -6.0));
    cairo_device_to_user_distance(context, &dx, &dy);
    CHECK(Close(dx, 5.0) && Close(dy, -2.0));

    using CoordinateTransform = void (APS5_VABI*)(CairoContext*, double*, double*);
    const std::array<CoordinateTransform, 4> coordinateTransforms{
        cairo_user_to_device,
        cairo_user_to_device_distance,
        cairo_device_to_user,
        cairo_device_to_user_distance,
    };
    for (CoordinateTransform transform : coordinateTransforms) {
        double first = 7.0;
        double second = 11.0;
        EXPECT_FAULT(transform(context, nullptr, &second));
        CHECK(Close(second, 11.0));
        EXPECT_FAULT(transform(context, &first, nullptr));
        CHECK(Close(first, 7.0));
        EXPECT_FAULT(transform(context, badDouble, &second));
        CHECK(Close(second, 11.0));
        EXPECT_FAULT(transform(context, &first, badDouble));
        CHECK(Close(first, 7.0));
        EXPECT_FAULT(transform(context, roDoubles, &second));
        CHECK(Close(second, 11.0));
        EXPECT_FAULT(transform(context, &first, roDoubles));
        CHECK(Close(first, 7.0));
    }

    double backendAliased = 2.0;
    aps5_cairo_user_to_device(
        reinterpret_cast<cairo_t*>(context),
        &backendAliased,
        &backendAliased);

    double aliased = 2.0;
    cairo_user_to_device(context, &aliased, &aliased);
    CHECK(Close(aliased, backendAliased));

    EXPECT_FAULT(cairo_set_dash(context, nullptr, 2, 0.5));
    EXPECT_FAULT(cairo_set_dash(context, badDouble, 2, 0.5));
    const GuardedDoubles dashPattern(2);
    dashPattern.data[0] = 4.0;
    EXPECT_FAULT(cairo_set_dash(context, dashPattern.data, 0x7fffffff, 0.5));
    EXPECT_FAULT(cairo_set_dash(context, badDouble, 0x7fffffff, 0.5));
    cairo_set_dash(context, dashPattern.data, 2, 1.5);
    CHECK(cairo_get_dash_count(context) == 2);
    EXPECT_FAULT(cairo_set_dash(context, dashPattern.data, 0x7fffffff, 0.5));
    CHECK(cairo_get_dash_count(context) == 2);

    std::array<double, 2> outDashes{99.0, 99.0};
    double outOffset = 99.0;
    EXPECT_FAULT(cairo_get_dash(context, badDouble, &outOffset));
    EXPECT_FAULT(cairo_get_dash(context, roDoubles, &outOffset));
    CHECK(Close(outOffset, 99.0));
    EXPECT_FAULT(cairo_get_dash(context, outDashes.data(), roDoubles));
    CHECK(Close(outDashes[0], 99.0) && Close(outDashes[1], 99.0));
    cairo_get_dash(context, outDashes.data(), &outOffset);
    CHECK(Close(outDashes[0], 4.0) && Close(outDashes[1], 2.0) && Close(outOffset, 1.5));

    cairo_identity_matrix(context);
    cairo_new_path(context);
    cairo_move_to(context, 10.0, 20.0);
    cairo_line_to(context, 30.0, 50.0);

    double px = 77.0;
    double py = 88.0;
    EXPECT_FAULT(cairo_get_current_point(context, &px, roDoubles));
    EXPECT_FAULT(cairo_get_current_point(context, badDouble, &py));
    CHECK(Close(px, 77.0) && Close(py, 88.0));
    cairo_get_current_point(context, &px, nullptr);
    CHECK(Close(px, 30.0));
    cairo_get_current_point(context, nullptr, &py);
    CHECK(Close(py, 50.0));

    double x1 = 91.0;
    double y1 = 92.0;
    double x2 = 93.0;
    double y2 = 94.0;
    EXPECT_FAULT(cairo_path_extents(context, &x1, &y1, &x2, roDoubles));
    EXPECT_FAULT(cairo_path_extents(nullptr, &x1, nullptr, nullptr, roDoubles));
    EXPECT_FAULT(cairo_fill_extents(context, &x1, &y1, &x2, badDouble));
    EXPECT_FAULT(cairo_fill_extents(nullptr, &x1, nullptr, nullptr, roDoubles));
    EXPECT_FAULT(cairo_stroke_extents(context, &x1, &y1, &x2, roDoubles));
    EXPECT_FAULT(cairo_stroke_extents(nullptr, &x1, nullptr, nullptr, badDouble));
    EXPECT_FAULT(cairo_clip_extents(context, &x1, &y1, &x2, roDoubles));
    EXPECT_FAULT(cairo_clip_extents(nullptr, &x1, nullptr, nullptr, roDoubles));
    CHECK(Close(x1, 91.0) && Close(y1, 92.0) && Close(x2, 93.0) && Close(y2, 94.0));

    cairo_path_extents(context, &x1, &y1, &x2, &y2);
    CHECK(Close(x1, 10.0) && Close(y1, 20.0) && Close(x2, 30.0) && Close(y2, 50.0));
    cairo_stroke_extents(context, &x1, &y1, &x2, &y2);
    CHECK(x1 < 10.0 && y1 < 20.0 && x2 > 30.0 && y2 > 50.0);
    cairo_clip_extents(context, &x1, &y1, &x2, &y2);
    CHECK(Close(x1, 0.0) && Close(y1, 0.0) && Close(x2, 128.0) && Close(y2, 128.0));

    cairo_destroy(context);

    LongDashes();
    InvalidDashFromCairo();
    UnreadableDashTail();
    NegativeDashCount();
    ContextInError();
    std::puts("guest Cairo context guest pointer tests passed");
}
