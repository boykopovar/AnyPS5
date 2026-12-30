#include "prx/libcairo/include/ContextFontOptions.hpp"
#include "prx/libcairo/include/InventoryExports.hpp"
#include "prx/libcairo/include/FontOptions.hpp"
#include "prx/libcairo/include/ScaledFontOptions.hpp"
#include "prx/libc/include/General.hpp"
#include <cerrno>
#include <cmath>
#include <cstdlib>

namespace {

struct CairoFontOptionsStorage {
    cairo_antialias_t antialias;
    cairo_subpixel_order_t subpixel_order;
    cairo_hint_style_t hint_style;
    cairo_hint_metrics_t hint_metrics;
};

const CairoFontOptionsStorage nilOptions{};

const CairoFontOptionsStorage* Storage(const cairo_font_options_t* options) {
    return reinterpret_cast<const CairoFontOptionsStorage*>(options);
}

bool Invalid(const cairo_font_options_t* options) {
    return options == nullptr || Storage(options) == &nilOptions;
}

cairo_font_options_t* Nil() {
    return reinterpret_cast<cairo_font_options_t*>(const_cast<CairoFontOptionsStorage*>(&nilOptions));
}

CairoFontOptionsStorage ReadOptions(const cairo_font_options_t* options, const char* function) {
    CairoFontOptionsStorage storage{};
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&storage, options, sizeof(storage));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
    return storage;
}

void WriteOptions(cairo_font_options_t* options, const CairoFontOptionsStorage& storage, const char* function) {
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(options, sizeof(storage));
    const bool ok = writable && GuestCopyOut_nid_no_patch(options, &storage, sizeof(storage));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
}

}

bool CairoFontOptionsRead(const cairo_font_options_t* options, CairoFontOptionsValues& values) {
    if (Invalid(options)) return false;
    const auto* storage = Storage(options);
    values = {storage->antialias, storage->subpixel_order, storage->hint_style, storage->hint_metrics};
    return true;
}

extern "C" {

cairo_font_options_t* APS5_VABI cairo_font_options_create() {
    auto* options = std::calloc(1, sizeof(CairoFontOptionsStorage));
    return options != nullptr ? static_cast<cairo_font_options_t*>(options) : Nil();
}

cairo_font_options_t* APS5_VABI cairo_font_options_copy(const cairo_font_options_t* original) {
    if (Invalid(original)) return Nil();
    const auto storage = ReadOptions(original, __func__);
    auto* options = cairo_font_options_create();
    if (options != Nil()) WriteOptions(options, storage, __func__);
    return options;
}

void APS5_VABI cairo_font_options_destroy(cairo_font_options_t* options) {
    if (!Invalid(options)) std::free(options);
}

void APS5_VABI cairo_font_options_set_antialias(cairo_font_options_t* options, cairo_antialias_t antialias) {
    if (Invalid(options)) return;
    auto storage = ReadOptions(options, __func__);
    storage.antialias = antialias;
    WriteOptions(options, storage, __func__);
}

cairo_antialias_t APS5_VABI cairo_font_options_get_antialias(const cairo_font_options_t* options) {
    return Invalid(options) ? CAIRO_ANTIALIAS_DEFAULT : ReadOptions(options, __func__).antialias;
}

void APS5_VABI cairo_font_options_set_hint_style(cairo_font_options_t* options, cairo_hint_style_t hint_style) {
    if (Invalid(options)) return;
    auto storage = ReadOptions(options, __func__);
    storage.hint_style = hint_style;
    WriteOptions(options, storage, __func__);
}

void APS5_VABI cairo_font_options_set_hint_metrics(cairo_font_options_t* options, cairo_hint_metrics_t hint_metrics) {
    if (Invalid(options)) return;
    auto storage = ReadOptions(options, __func__);
    storage.hint_metrics = hint_metrics;
    WriteOptions(options, storage, __func__);
}

void APS5_VABI cairo_font_options_set_subpixel_order(cairo_font_options_t* options, cairo_subpixel_order_t subpixel_order) {
    if (Invalid(options)) return;
    auto storage = ReadOptions(options, __func__);
    storage.subpixel_order = subpixel_order;
    WriteOptions(options, storage, __func__);
}

void APS5_VABI cairo_set_font_options(CairoContext* context, const cairo_font_options_t* options) {
    if (options == nullptr) {
        CairoContextSetFontOptions(context, nullptr);
    } else if (Invalid(options)) {
        CairoContextSetFontOptionsError(context);
    } else {
        const auto storage = ReadOptions(options, __func__);
        const CairoContextFontOptions values{
            storage.antialias, storage.subpixel_order, storage.hint_style, storage.hint_metrics};
        CairoContextSetFontOptions(context, &values);
    }
}

CairoScaledFont* APS5_VABI cairo_scaled_font_create(CairoFontFace* face, const CairoMatrix* fontMatrix,
    const CairoMatrix* ctm, const cairo_font_options_t* options) {
    const int previousErrno = errno;
    CairoMatrix matrix{}, transform{};
    const bool fontReadable = !fontMatrix || GuestCopyIn_nid_no_patch(&matrix, fontMatrix, sizeof(matrix));
    const bool readsCtm = fontMatrix && fontReadable && std::isfinite(matrix.xx * matrix.yy - matrix.yx * matrix.xy);
    const bool readable = fontReadable &&
        (!ctm || !readsCtm || GuestCopyIn_nid_no_patch(&transform, ctm, sizeof(transform)));
    errno = previousErrno;
    CairoContextFontOptions values{};
    if (!Invalid(options)) {
        const auto storage = ReadOptions(options, __func__);
        values = {storage.antialias, storage.subpixel_order, storage.hint_style, storage.hint_metrics};
    }
    return CairoScaledFontCreate_nid_no_patch(face, fontMatrix ? &matrix : nullptr, ctm ? &transform : nullptr,
        options ? &values : nullptr, options && Invalid(options), !readable);
}

void APS5_VABI cairo_scaled_font_get_font_options(CairoScaledFont* scaledFont, cairo_font_options_t* options) {
    if (Invalid(options)) return;
    const auto values = CairoScaledFontOptions_nid_no_patch(scaledFont);
    WriteOptions(options, {static_cast<cairo_antialias_t>(values.antialias),
        static_cast<cairo_subpixel_order_t>(values.subpixelOrder),
        static_cast<cairo_hint_style_t>(values.hintStyle), static_cast<cairo_hint_metrics_t>(values.hintMetrics)},
        __func__);
}

}
