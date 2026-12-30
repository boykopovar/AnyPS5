#include "prx/libcairo/libcairo.hpp"
#include "prx/libc/include/General.hpp"
#include "tests/GuardedBuffer.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

struct Values {
    cairo_antialias_t antialias;
    cairo_subpixel_order_t subpixel_order;
    cairo_hint_style_t hint_style;
    cairo_hint_metrics_t hint_metrics;
};

static_assert(sizeof(Values) == sizeof(int) * 4);
static_assert(std::is_same_v<decltype(cairo_font_options_create()), cairo_font_options_t*>);
static_assert(std::is_same_v<decltype(cairo_font_options_get_antialias(nullptr)), cairo_antialias_t>);
static_assert(std::is_same_v<decltype(cairo_font_options_destroy(nullptr)), void>);

constexpr Values sample{CAIRO_ANTIALIAS_GRAY, CAIRO_SUBPIXEL_ORDER_BGR, CAIRO_HINT_STYLE_SLIGHT,
    CAIRO_HINT_METRICS_OFF};
constexpr CairoMatrix identity{1, 0, 0, 1, 0, 0};

void Require(bool valid, const char* reason) {
    if (valid) return;
    std::fprintf(stderr, "cairo font options: %s\n", reason);
    std::abort();
}

Values ReadValues(const cairo_font_options_t* options) {
    Values values{};
    std::memcpy(&values, options, sizeof(values));
    return values;
}

void RequireValues(const cairo_font_options_t* options, Values expected) {
    auto values = ReadValues(options);
    Require(values.antialias == expected.antialias, "antialias was not retained");
    Require(values.subpixel_order == expected.subpixel_order, "subpixel order was not retained");
    Require(values.hint_style == expected.hint_style, "hint style was not retained");
    Require(values.hint_metrics == expected.hint_metrics, "hint metrics were not retained");
}

cairo_font_options_t* OptionsFrom(const Values& values) {
    auto* options = cairo_font_options_create();
    cairo_font_options_set_antialias(options, values.antialias);
    cairo_font_options_set_subpixel_order(options, values.subpixel_order);
    cairo_font_options_set_hint_style(options, values.hint_style);
    cairo_font_options_set_hint_metrics(options, values.hint_metrics);
    return options;
}

std::size_t PageSize() {
#ifdef _WIN32
    SYSTEM_INFO info{};
    GetSystemInfo(&info);
    return info.dwPageSize;
#else
    const long page = sysconf(_SC_PAGESIZE);
    Require(page > 0, "page size");
    return static_cast<std::size_t>(page);
#endif
}

void MakeWritableAfter(GuardedBuffer& buffer) {
#ifdef _WIN32
    DWORD previous = 0;
    Require(VirtualProtect(buffer.Front<unsigned char>() + PageSize(), PageSize(), PAGE_READWRITE, &previous) != 0,
            "following page writable");
#else
    Require(mprotect(buffer.Front<unsigned char>() + PageSize(), PageSize(), PROT_READ | PROT_WRITE) == 0,
            "following page writable");
#endif
}

template <typename TCall>
void RequireFault(TCall&& call, const char* name) {
    errno = EDOM;
    bool faulted = false;
    try {
        call();
    } catch (const GuestFaultError& error) {
        faulted = std::string(error.what()).find(name) != std::string::npos;
    }
    Require(faulted, name);
    Require(errno == EDOM, "guest fault preserves errno");
}

cairo_font_options_t* UnmappedOptions() {
    return reinterpret_cast<cairo_font_options_t*>(std::uintptr_t{0x10});
}

void CallCopy(cairo_font_options_t* options) {
    auto* copy = cairo_font_options_copy(options);
    Require(copy != nullptr && copy != options, "copy allocated a new object");
    RequireValues(copy, ReadValues(options));
    cairo_font_options_destroy(copy);
}

void CallGetAntialias(cairo_font_options_t* options) {
    Require(cairo_font_options_get_antialias(options) == ReadValues(options).antialias,
            "getter returns stored antialias");
}

void CallSetAntialias(cairo_font_options_t* options) {
    cairo_font_options_set_antialias(options, CAIRO_ANTIALIAS_BEST);
    Require(ReadValues(options).antialias == CAIRO_ANTIALIAS_BEST, "set antialias stores the value");
}

void CallSetHintStyle(cairo_font_options_t* options) {
    cairo_font_options_set_hint_style(options, CAIRO_HINT_STYLE_FULL);
    Require(ReadValues(options).hint_style == CAIRO_HINT_STYLE_FULL, "set hint style stores the value");
}

void CallSetHintMetrics(cairo_font_options_t* options) {
    cairo_font_options_set_hint_metrics(options, CAIRO_HINT_METRICS_ON);
    Require(ReadValues(options).hint_metrics == CAIRO_HINT_METRICS_ON, "set hint metrics stores the value");
}

void CallSetSubpixelOrder(cairo_font_options_t* options) {
    cairo_font_options_set_subpixel_order(options, CAIRO_SUBPIXEL_ORDER_VBGR);
    Require(ReadValues(options).subpixel_order == CAIRO_SUBPIXEL_ORDER_VBGR, "set subpixel order stores the value");
}

void CallSetFontOptions(cairo_font_options_t* options) {
    auto* surface = cairo_image_surface_create(0, 8, 8);
    auto* context = cairo_create(surface);
    cairo_set_font_options(context, options);
    cairo_destroy(context);
    cairo_surface_destroy(surface);
}

void CallScaledFontCreate(cairo_font_options_t* options) {
    auto* font = cairo_scaled_font_create(nullptr, &identity, &identity, options);
    Require(font != nullptr, "scaled font create returns a handle");
    cairo_scaled_font_destroy(font);
}

void CallScaledFontGetFontOptions(cairo_font_options_t* options) {
    auto* font = cairo_scaled_font_create(nullptr, &identity, &identity, nullptr);
    cairo_scaled_font_get_font_options(font, options);
    cairo_scaled_font_destroy(font);
}

struct ExportCase {
    const char* name;
    void (*call)(cairo_font_options_t*);
    bool writes;
    bool reads;
};

constexpr ExportCase cases[] = {
    {"cairo_font_options_copy", CallCopy, false, true},
    {"cairo_font_options_get_antialias", CallGetAntialias, false, true},
    {"cairo_font_options_set_antialias", CallSetAntialias, true, true},
    {"cairo_font_options_set_hint_style", CallSetHintStyle, true, true},
    {"cairo_font_options_set_hint_metrics", CallSetHintMetrics, true, true},
    {"cairo_font_options_set_subpixel_order", CallSetSubpixelOrder, true, true},
    {"cairo_set_font_options", CallSetFontOptions, false, true},
    {"cairo_scaled_font_create", CallScaledFontCreate, false, true},
    {"cairo_scaled_font_get_font_options", CallScaledFontGetFontOptions, true, false},
};

void Fill(void* destination, const Values& values) {
    std::memcpy(destination, &values, sizeof(values));
}

Values Load(const void* source) {
    Values values{};
    std::memcpy(&values, source, sizeof(values));
    return values;
}

void CheckValidHeap() {
    for (const auto& entry : cases) {
        auto* options = OptionsFrom(sample);
        entry.call(options);
        cairo_font_options_destroy(options);
    }
}

void CheckNull() {
    auto* nil = cairo_font_options_copy(nullptr);
    Require(nil != nullptr && nil == cairo_font_options_copy(nil), "null copy does not return the shared error object");
    Require(cairo_font_options_get_antialias(nullptr) == CAIRO_ANTIALIAS_DEFAULT,
            "null getter does not return the default antialias mode");
    cairo_font_options_set_antialias(nullptr, CAIRO_ANTIALIAS_BEST);
    cairo_font_options_set_hint_style(nullptr, CAIRO_HINT_STYLE_FULL);
    cairo_font_options_set_hint_metrics(nullptr, CAIRO_HINT_METRICS_ON);
    cairo_font_options_set_subpixel_order(nullptr, CAIRO_SUBPIXEL_ORDER_VBGR);
    cairo_font_options_set_antialias(nil, CAIRO_ANTIALIAS_BEST);
    cairo_font_options_set_hint_style(nil, CAIRO_HINT_STYLE_FULL);
    cairo_font_options_set_hint_metrics(nil, CAIRO_HINT_METRICS_ON);
    cairo_font_options_set_subpixel_order(nil, CAIRO_SUBPIXEL_ORDER_VBGR);
    Require(cairo_font_options_get_antialias(nil) == CAIRO_ANTIALIAS_DEFAULT, "error object can be changed");
    cairo_font_options_destroy(nullptr);
    cairo_font_options_destroy(nil);

    auto* surface = cairo_image_surface_create(0, 8, 8);
    auto* context = cairo_create(surface);
    cairo_set_font_options(context, nullptr);
    cairo_destroy(context);
    cairo_surface_destroy(surface);

    auto* font = cairo_scaled_font_create(nullptr, &identity, &identity, nullptr);
    cairo_scaled_font_get_font_options(font, nullptr);
    auto* created = cairo_font_options_create();
    cairo_scaled_font_get_font_options(font, created);
    cairo_font_options_destroy(created);
    cairo_scaled_font_destroy(font);
}

void CheckUnmapped() {
    auto* bad = UnmappedOptions();
    for (const auto& entry : cases) {
        RequireFault([&] { entry.call(bad); }, entry.name);
    }
}

void CheckReadOnly() {
    for (const auto& entry : cases) {
        GuardedBuffer page;
        Fill(page.Front(), sample);
        page.ReadOnly();
        auto* options = page.Front<cairo_font_options_t>();
        if (entry.writes) {
            RequireFault([&] { entry.call(options); }, entry.name);
            Require(Load(page.Front()).antialias == sample.antialias &&
                    Load(page.Front()).subpixel_order == sample.subpixel_order &&
                    Load(page.Front()).hint_style == sample.hint_style &&
                    Load(page.Front()).hint_metrics == sample.hint_metrics,
                    "rejected write leaves guest bytes intact");
        } else {
            entry.call(options);
            Require(Load(page.Front()).antialias == sample.antialias, "read-only options stay unchanged");
        }
    }
}

void CheckStraddleUnmapped() {
    const auto page = PageSize();
    for (const auto& entry : cases) {
        GuardedBuffer buffer;
        auto* bytes = buffer.Front<unsigned char>() + page - 3;
        Fill(buffer.Front(), sample);
        std::memcpy(bytes, &sample, 3);
        auto* options = reinterpret_cast<cairo_font_options_t*>(bytes);
        RequireFault([&] { entry.call(options); }, entry.name);
        Require(std::memcmp(bytes, &sample, 3) == 0, "straddle fault leaves mapped prefix intact");
    }
}

void CheckStraddleValid() {
    const auto page = PageSize();
    for (const auto& entry : cases) {
        GuardedBuffer buffer;
        MakeWritableAfter(buffer);
        auto* bytes = buffer.Front<unsigned char>() + page - 3;
        std::memcpy(bytes, &sample, sizeof(sample));
        auto* options = reinterpret_cast<cairo_font_options_t*>(bytes);
        if (entry.reads || entry.writes) entry.call(options);
        if (!entry.writes) {
            Require(Load(bytes).antialias == sample.antialias, "valid straddle read keeps values");
        }
    }
}

void CheckLifecycle() {
    for (int iteration = 0; iteration != 4096; ++iteration) {
        auto* original = cairo_font_options_create();
        auto* nil = cairo_font_options_copy(nullptr);
        Require(original != nullptr && original != nil, "create did not allocate a mutable object");
        RequireValues(original, {CAIRO_ANTIALIAS_DEFAULT, CAIRO_SUBPIXEL_ORDER_DEFAULT,
                                 CAIRO_HINT_STYLE_DEFAULT, CAIRO_HINT_METRICS_DEFAULT});
        Require(cairo_font_options_get_antialias(original) == CAIRO_ANTIALIAS_DEFAULT,
                "new options have nondefault antialiasing");

        const auto antialias = static_cast<cairo_antialias_t>(iteration % 9 - 1);
        const auto subpixel = static_cast<cairo_subpixel_order_t>(iteration % 7 - 1);
        const auto style = static_cast<cairo_hint_style_t>(iteration % 8 - 1);
        const auto metrics = static_cast<cairo_hint_metrics_t>(iteration % 5 - 1);
        cairo_font_options_set_antialias(original, antialias);
        cairo_font_options_set_subpixel_order(original, subpixel);
        cairo_font_options_set_hint_style(original, style);
        cairo_font_options_set_hint_metrics(original, metrics);
        RequireValues(original, {antialias, subpixel, style, metrics});
        Require(cairo_font_options_get_antialias(original) == antialias,
                "getter rejects an enum value that Cairo accepts");

        auto* copy = cairo_font_options_copy(original);
        Require(copy != nullptr && copy != original && copy != nil, "copy did not allocate a new object");
        RequireValues(copy, {antialias, subpixel, style, metrics});
        cairo_font_options_set_antialias(copy, CAIRO_ANTIALIAS_BEST);
        cairo_font_options_set_subpixel_order(copy, CAIRO_SUBPIXEL_ORDER_VBGR);
        cairo_font_options_set_hint_style(copy, CAIRO_HINT_STYLE_FULL);
        cairo_font_options_set_hint_metrics(copy, CAIRO_HINT_METRICS_ON);
        RequireValues(original, {antialias, subpixel, style, metrics});
        cairo_font_options_destroy(original);
        RequireValues(copy, {CAIRO_ANTIALIAS_BEST, CAIRO_SUBPIXEL_ORDER_VBGR,
                             CAIRO_HINT_STYLE_FULL, CAIRO_HINT_METRICS_ON});
        cairo_font_options_destroy(copy);
        cairo_font_options_destroy(nil);
    }
}

}

int main() {
    Require(CAIRO_ANTIALIAS_FAST == 4 && CAIRO_ANTIALIAS_GOOD == 5 && CAIRO_ANTIALIAS_BEST == 6,
            "antialias enum values differ from Cairo");
    Require(CAIRO_SUBPIXEL_ORDER_VBGR == 4 && CAIRO_HINT_STYLE_FULL == 4 && CAIRO_HINT_METRICS_ON == 2,
            "font hinting enum values differ from Cairo");

    CheckNull();
    CheckLifecycle();
    CheckValidHeap();
    CheckUnmapped();
    CheckReadOnly();
    CheckStraddleUnmapped();
    CheckStraddleValid();

    std::puts("cairo font options tests passed");
    return 0;
}
