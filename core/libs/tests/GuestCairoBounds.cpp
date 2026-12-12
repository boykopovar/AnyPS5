#include "prx/libcairo/include/Context.hpp"
#include "prx/libcairo/include/Matrix.hpp"
#include "prx/libcairo/include/Path.hpp"
#include "prx/libcairo/include/Region.hpp"
#include "prx/libcairo/include/Surface.hpp"

#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (!condition) {
        std::fprintf(stderr, "Cairo bounds check failed at line %u\n", location.line());
        std::abort();
    }
}

bool Close(double a, double b) {
    if (!std::isfinite(a) || !std::isfinite(b)) return false;
    return std::abs(a - b) <= 1e-9 * (1.0 + std::abs(a) + std::abs(b));
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return static_cast<std::size_t>(info.dwPageSize);
#else
    const long size = sysconf(_SC_PAGESIZE);
    return size > 0 ? static_cast<std::size_t>(size) : 4096;
#endif
}

struct GuardSpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    GuardSpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize * 2, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        DWORD oldProtect = 0;
        Require(VirtualProtect(static_cast<std::byte*>(region) + pageSize, pageSize, PAGE_NOACCESS, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        Require(mprotect(static_cast<std::byte*>(region) + pageSize, pageSize, PROT_NONE) == 0);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~GuardSpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize * 2);
#endif
    }

    GuardSpan(const GuardSpan&) = delete;
    GuardSpan& operator=(const GuardSpan&) = delete;

    template <typename T>
    T* ExactEnd() const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T));
    }

    template <typename T>
    T* ExactArrayEnd(std::size_t count) const {
        return reinterpret_cast<T*>(base + pageSize - count * sizeof(T));
    }

    template <typename T>
    T* CrossingGuard(std::size_t spillBytes = 1) const {
        return reinterpret_cast<T*>(base + pageSize - sizeof(T) + spillBytes);
    }

    void FillWritable(unsigned char byte = 0x5A) const {
        std::memset(base, byte, pageSize);
    }
};

struct ReadOnlySpan {
    std::byte* base = nullptr;
    std::size_t pageSize = PageSize();

    ReadOnlySpan() {
#ifdef _WIN32
        void* region = VirtualAlloc(nullptr, pageSize, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        Require(region != nullptr);
        std::memset(region, 0, pageSize);
        CairoMatrix id{1.0, 0.0, 0.0, 1.0, 4.0, 8.0};
        std::memcpy(region, &id, sizeof(id));
        CairoRectangleInt rect{100, 100, 10, 12};
        std::memcpy(static_cast<std::byte*>(region) + 128, &rect, sizeof(rect));
        DWORD oldProtect = 0;
        Require(VirtualProtect(region, pageSize, PAGE_READONLY, &oldProtect) != 0);
        base = static_cast<std::byte*>(region);
#else
        void* region = mmap(nullptr, pageSize, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        Require(region != MAP_FAILED);
        std::memset(region, 0, pageSize);
        CairoMatrix id{1.0, 0.0, 0.0, 1.0, 4.0, 8.0};
        std::memcpy(region, &id, sizeof(id));
        CairoRectangleInt rect{100, 100, 10, 12};
        std::memcpy(static_cast<std::byte*>(region) + 128, &rect, sizeof(rect));
        Require(mprotect(region, pageSize, PROT_READ) == 0);
        base = static_cast<std::byte*>(region);
#endif
    }

    ~ReadOnlySpan() {
        if (!base) return;
#ifdef _WIN32
        VirtualFree(base, 0, MEM_RELEASE);
#else
        munmap(base, pageSize);
#endif
    }

    ReadOnlySpan(const ReadOnlySpan&) = delete;
    ReadOnlySpan& operator=(const ReadOnlySpan&) = delete;

    template <typename T>
    T* As(std::size_t offset = 0) const {
        return reinterpret_cast<T*>(base + offset);
    }
};

template <typename Call>
bool ThrowsRuntimeError(Call call) {
    try {
        call();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

template <typename Call>
bool ThrowsRuntimeErrorPreservingErrno(Call call) {
    errno = 71;
    bool threw = false;
    try {
        call();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    return threw && errno == 71;
}

CairoContext* CreateContext() {
    CairoSurface* surface = cairo_image_surface_create(0, 32, 32);
    Require(surface != nullptr);
    CairoContext* context = cairo_create(surface);
    cairo_surface_destroy(surface);
    Require(context != nullptr);
    return context;
}

void TestRegionBounds(const GuardSpan& guard, const ReadOnlySpan& ro) {
    CairoRegion* region = cairo_region_create();
    Require(region != nullptr);

    auto* exactRect = guard.ExactEnd<CairoRectangleInt>();
    *exactRect = {1, 2, 12, 14};
    Require(cairo_region_union_rectangle(region, exactRect) == 0);
    Require(cairo_region_union_rectangle(region, ro.As<CairoRectangleInt>(128)) == 0);
    Require(cairo_region_num_rectangles(region) == 2);

    Require(ThrowsRuntimeError([&] {
        cairo_region_union_rectangle(region, guard.CrossingGuard<CairoRectangleInt>());
    }));

    guard.FillWritable();
    cairo_region_get_rectangle(region, 0, exactRect);
    Require(exactRect->x == 1 && exactRect->y == 2 && exactRect->width == 12 && exactRect->height == 14);

    Require(ThrowsRuntimeError([&] {
        cairo_region_get_rectangle(region, 0, guard.CrossingGuard<CairoRectangleInt>());
    }));
    Require(ThrowsRuntimeError([&] {
        cairo_region_get_rectangle(region, 0, ro.As<CairoRectangleInt>(128));
    }));

    cairo_region_destroy(region);
}

void TestMatrixBounds(const GuardSpan& guard, const ReadOnlySpan& ro) {
    guard.FillWritable();
    auto* exactMat = guard.ExactEnd<CairoMatrix>();
    cairo_matrix_init_identity(exactMat);
    Require(Close(exactMat->xx, 1.0) && Close(exactMat->yy, 1.0) && Close(exactMat->x0, 0.0));

    cairo_matrix_init_translate(exactMat, 3.0, -5.0);
    Require(Close(exactMat->x0, 3.0) && Close(exactMat->y0, -5.0));

    cairo_matrix_translate(exactMat, 1.5, 2.5);
    Require(Close(exactMat->x0, 4.5) && Close(exactMat->y0, -2.5));

    Require(cairo_matrix_invert(exactMat) == 0);
    Require(Close(exactMat->x0, -4.5) && Close(exactMat->y0, 2.5));

    CairoMatrix out{};
    cairo_matrix_multiply(&out, ro.As<CairoMatrix>(), exactMat);
    Require(Close(out.x0, -0.5) && Close(out.y0, 10.5));

    Require(ThrowsRuntimeError([&] { cairo_matrix_init_identity(guard.CrossingGuard<CairoMatrix>()); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_init_identity(ro.As<CairoMatrix>()); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_init_translate(guard.CrossingGuard<CairoMatrix>(), 1.0, 2.0); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_multiply(&out, guard.CrossingGuard<CairoMatrix>(), exactMat); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_multiply(&out, exactMat, guard.CrossingGuard<CairoMatrix>()); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_multiply(guard.CrossingGuard<CairoMatrix>(), exactMat, exactMat); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_multiply(ro.As<CairoMatrix>(), exactMat, exactMat); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_translate(guard.CrossingGuard<CairoMatrix>(), 1.0, 1.0); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_invert(ro.As<CairoMatrix>()); }));

    double* exactDbl = guard.ExactEnd<double>();
    *exactDbl = 7.0;
    double localY = 9.0;
    cairo_matrix_transform_point(ro.As<CairoMatrix>(), exactDbl, &localY);
    Require(Close(*exactDbl, 11.0) && Close(localY, 17.0));

    *exactDbl = 5.0;
    localY = 9.0;
    cairo_matrix_transform_distance(ro.As<CairoMatrix>(), exactDbl, &localY);
    Require(Close(*exactDbl, 5.0) && Close(localY, 9.0));

    Require(ThrowsRuntimeError([&] { cairo_matrix_transform_point(ro.As<CairoMatrix>(), guard.CrossingGuard<double>(), &localY); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_transform_point(ro.As<CairoMatrix>(), &localY, guard.CrossingGuard<double>()); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_transform_point(ro.As<CairoMatrix>(), ro.As<double>(), &localY); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_transform_distance(ro.As<CairoMatrix>(), guard.CrossingGuard<double>(), &localY); }));
    Require(ThrowsRuntimeError([&] { cairo_matrix_transform_distance(ro.As<CairoMatrix>(), &localY, ro.As<double>()); }));
}

void TestContextAndToyTextBounds(const GuardSpan& guard, const ReadOnlySpan& ro) {
    CairoContext* context = CreateContext();
    cairo_rectangle(context, 1.0, 2.0, 10.0, 12.0);

    guard.FillWritable();
    auto* exactMat = guard.ExactEnd<CairoMatrix>();
    cairo_get_matrix(context, exactMat);
    Require(Close(exactMat->xx, 1.0) && Close(exactMat->yy, 1.0));
    cairo_set_matrix(context, ro.As<CairoMatrix>());
    cairo_transform(context, ro.As<CairoMatrix>());

    Require(ThrowsRuntimeErrorPreservingErrno([&] { cairo_get_matrix(context, guard.CrossingGuard<CairoMatrix>()); }));
    Require(ThrowsRuntimeErrorPreservingErrno([&] { cairo_get_matrix(context, ro.As<CairoMatrix>()); }));
    Require(ThrowsRuntimeErrorPreservingErrno([&] { cairo_set_matrix(context, guard.CrossingGuard<CairoMatrix>()); }));
    Require(ThrowsRuntimeErrorPreservingErrno([&] { cairo_transform(context, guard.CrossingGuard<CairoMatrix>()); }));

    cairo_identity_matrix(context);
    double* exactDashes = guard.ExactArrayEnd<double>(2);
    exactDashes[0] = 3.0;
    exactDashes[1] = 5.0;
    cairo_set_dash(context, exactDashes, 2, 1.0);
    double offset = 0.0;
    double retrieved[2]{};
    cairo_get_dash(context, retrieved, &offset);
    Require(Close(retrieved[0], 3.0) && Close(retrieved[1], 5.0) && Close(offset, 1.0));

    guard.FillWritable();
    double* exactOffset = guard.ExactEnd<double>();
    *exactOffset = 0.0;
    cairo_get_dash(context, retrieved, exactOffset);
    Require(Close(*exactOffset, 1.0));

    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_set_dash(context, reinterpret_cast<const double*>(guard.base + guard.pageSize - sizeof(double)), 2, 0.0);
    }));
    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_get_dash(context, reinterpret_cast<double*>(guard.base + guard.pageSize - sizeof(double)), &offset);
    }));
    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_get_dash(context, retrieved, guard.CrossingGuard<double>());
    }));
    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_get_dash(context, ro.As<double>(), &offset);
    }));

    double x1 = 91.0, y1 = 92.0, x2 = 93.0;
    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_path_extents(context, &x1, &y1, &x2, guard.CrossingGuard<double>());
    }));
    Require(Close(x1, 91.0) && Close(y1, 92.0) && Close(x2, 93.0));
    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_fill_extents(context, &x1, &y1, &x2, ro.As<double>());
    }));
    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_stroke_extents(context, guard.CrossingGuard<double>(), &y1, &x2, &x1);
    }));
    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_clip_extents(context, &x1, &y1, ro.As<double>(), &x2);
    }));

    guard.FillWritable();
    double* exactBound = guard.ExactEnd<double>();
    cairo_path_extents(context, &x1, &y1, &x2, exactBound);
    Require(Close(x1, 1.0) && Close(y1, 2.0) && Close(x2, 11.0) && Close(*exactBound, 14.0));

    cairo_move_to(context, 4.0, 5.0);
    guard.FillWritable();
    exactBound = guard.ExactEnd<double>();
    cairo_get_current_point(context, &x1, exactBound);
    Require(Close(x1, 4.0) && Close(*exactBound, 5.0));
    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_get_current_point(context, &x1, guard.CrossingGuard<double>());
    }));
    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_get_current_point(context, ro.As<double>(), &y1);
    }));

    *exactBound = 4.0;
    cairo_user_to_device(context, exactBound, &y1);
    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_user_to_device(context, guard.CrossingGuard<double>(), guard.CrossingGuard<double>());
    }));
    Require(ThrowsRuntimeErrorPreservingErrno([&] {
        cairo_device_to_user(context, ro.As<double>(), &y1);
    }));

    guard.FillWritable('a');
    char* textAtEnd = reinterpret_cast<char*>(guard.base + guard.pageSize - 6);
    std::memcpy(textAtEnd, "Sans\0", 5);
    cairo_select_font_face(context, textAtEnd, 0, 0);
    std::memcpy(textAtEnd, "Hello\0", 6);
    cairo_show_text(context, textAtEnd);

    guard.FillWritable('b');
    Require(ThrowsRuntimeErrorPreservingErrno([&] { cairo_select_font_face(context, textAtEnd, 0, 0); }));
    Require(ThrowsRuntimeErrorPreservingErrno([&] { cairo_show_text(context, textAtEnd); }));

    cairo_destroy(context);
}

}

int main() {
    GuardSpan guard;
    ReadOnlySpan ro;
    TestRegionBounds(guard, ro);
    TestMatrixBounds(guard, ro);
    TestContextAndToyTextBounds(guard, ro);
    return 0;
}
