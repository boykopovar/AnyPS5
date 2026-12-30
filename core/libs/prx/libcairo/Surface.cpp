#include "prx/libcairo/include/Surface.hpp"
#include "prx/libc/include/General.hpp"

#include <CairoBackend.h>

#include <memory>
#include <new>

namespace {

struct UserData {
    void* data;
    CairoDestroyFunc destroy;
};

cairo_surface_t* Backend(CairoSurface* surface) {
    return reinterpret_cast<cairo_surface_t*>(surface);
}

CairoSurface* Guest(cairo_surface_t* surface) {
    return reinterpret_cast<CairoSurface*>(surface);
}

using OwnedSurface = std::unique_ptr<cairo_surface_t, decltype(&aps5_cairo_surface_destroy)>;

bool IsImage(cairo_surface_t* surface) {
    return surface && aps5_cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS
        && aps5_cairo_surface_get_type(surface) == CAIRO_SURFACE_TYPE_IMAGE;
}

OwnedSurface CreateArgb32(int width, int height) {
    OwnedSurface image(nullptr, aps5_cairo_surface_destroy);
    if (width <= 0 || height <= 0 || width > 32767 || height > 32767) return image;
    image.reset(aps5_cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height));
    if (!IsImage(image.get())) image.reset();
    return image;
}

void ReleaseBackingSurface(void* data) {
    aps5_cairo_surface_destroy(static_cast<cairo_surface_t*>(data));
}

void DestroyUserData(void* opaque) {
    const std::unique_ptr<UserData> userData(static_cast<UserData*>(opaque));
    userData->destroy(userData->data);
}

}

extern "C" {

int APS5_VABI cairo_format_stride_for_width(int format, int width) {
    return aps5_cairo_format_stride_for_width(static_cast<cairo_format_t>(format), width);
}

CairoSurface* APS5_VABI cairo_image_surface_create(int format, int width, int height) {
    return Guest(aps5_cairo_image_surface_create(static_cast<cairo_format_t>(format), width, height));
}

CairoSurface* APS5_VABI cairo_image_surface_create_for_data(unsigned char* data, int format,
                                                            int width, int height, int stride) {
    return Guest(aps5_cairo_image_surface_create_for_data(data, static_cast<cairo_format_t>(format),
                                                          width, height, stride));
}

unsigned char* APS5_VABI cairo_image_surface_get_data(CairoSurface* surface) {
    return aps5_cairo_image_surface_get_data(Backend(surface));
}

int APS5_VABI cairo_image_surface_get_format(CairoSurface* surface) {
    return aps5_cairo_image_surface_get_format(Backend(surface));
}

int APS5_VABI cairo_image_surface_get_width(CairoSurface* surface) {
    return aps5_cairo_image_surface_get_width(Backend(surface));
}

int APS5_VABI cairo_image_surface_get_height(CairoSurface* surface) {
    return aps5_cairo_image_surface_get_height(Backend(surface));
}

int APS5_VABI cairo_image_surface_get_stride(CairoSurface* surface) {
    return aps5_cairo_image_surface_get_stride(Backend(surface));
}

CairoSurface* APS5_VABI cairo_surface_create_similar(CairoSurface* other, int content,
                                                     int width, int height) {
    if (!other) GuestFault_nid_no_patch(__func__);
    return Guest(aps5_cairo_surface_create_similar(Backend(other), static_cast<cairo_content_t>(content),
                                                   width, height));
}

CairoSurface* APS5_VABI cairo_surface_create_for_rectangle(CairoSurface* target,
                                                           double x, double y,
                                                           double width, double height) {
    if (!target && !(width < 0 || height < 0)) GuestFault_nid_no_patch(__func__);
    return Guest(aps5_cairo_surface_create_for_rectangle(Backend(target), x, y, width, height));
}

CairoSurface* APS5_VABI cairo_surface_reference(CairoSurface* surface) {
    return Guest(aps5_cairo_surface_reference(Backend(surface)));
}

void APS5_VABI cairo_surface_destroy(CairoSurface* surface) {
    aps5_cairo_surface_destroy(Backend(surface));
}

CairoSurface* CairoCreateArgb32Surface_nid_no_patch(int width, int height) {
    return Guest(CreateArgb32(width, height).release());
}

CairoSurface* CairoCopyImageSurface_nid_no_patch(CairoSurface* source, int* width, int* height) {
    auto* input = Backend(source);
    if (!width || !height || !IsImage(input)) return nullptr;
    const int w = aps5_cairo_image_surface_get_width(input);
    const int h = aps5_cairo_image_surface_get_height(input);
    auto image = CreateArgb32(w, h);
    if (!image) return nullptr;
    std::unique_ptr<cairo_t, decltype(&aps5_cairo_destroy)> context(aps5_cairo_create(image.get()), aps5_cairo_destroy);
    if (!context || aps5_cairo_status(context.get()) != CAIRO_STATUS_SUCCESS) return nullptr;
    aps5_cairo_set_source_surface(context.get(), input, 0, 0);
    aps5_cairo_set_operator(context.get(), CAIRO_OPERATOR_SOURCE);
    aps5_cairo_rectangle(context.get(), 0, 0, w, h);
    aps5_cairo_fill(context.get());
    if (aps5_cairo_status(context.get()) != CAIRO_STATUS_SUCCESS) return nullptr;
    context.reset();
    aps5_cairo_surface_flush(image.get());
    if (aps5_cairo_surface_status(image.get()) != CAIRO_STATUS_SUCCESS) return nullptr;
    *width = w;
    *height = h;
    return Guest(image.release());
}

CairoSurface* CairoWrapImageSurface_nid_no_patch(CairoSurface* owner) {
    auto* backing = Backend(owner);
    if (!IsImage(backing)) return nullptr;
    aps5_cairo_surface_flush(backing);
    if (aps5_cairo_surface_status(backing) != CAIRO_STATUS_SUCCESS) return nullptr;
    auto* data = aps5_cairo_image_surface_get_data(backing);
    const int width = aps5_cairo_image_surface_get_width(backing);
    const int height = aps5_cairo_image_surface_get_height(backing);
    if (!data || width <= 0 || height <= 0) return nullptr;
    OwnedSurface wrapper(aps5_cairo_image_surface_create_for_data(data, aps5_cairo_image_surface_get_format(backing),
        width, height, aps5_cairo_image_surface_get_stride(backing)), aps5_cairo_surface_destroy);
    if (!IsImage(wrapper.get())) return nullptr;
    static cairo_user_data_key_t key{};
    OwnedSurface retained(aps5_cairo_surface_reference(backing), aps5_cairo_surface_destroy);
    if (aps5_cairo_surface_set_user_data(wrapper.get(), &key, retained.get(), ReleaseBackingSurface) != CAIRO_STATUS_SUCCESS)
        return nullptr;
    retained.release();
    return Guest(wrapper.release());
}

CairoSurface* CairoSurfaceReference_nid_no_patch(CairoSurface* surface) {
    return Guest(aps5_cairo_surface_reference(Backend(surface)));
}

void CairoSurfaceDestroy_nid_no_patch(CairoSurface* surface) {
    aps5_cairo_surface_destroy(Backend(surface));
}

void APS5_VABI cairo_surface_flush(CairoSurface* surface) {
    aps5_cairo_surface_flush(Backend(surface));
}

int APS5_VABI cairo_surface_get_content(CairoSurface* surface) {
    return aps5_cairo_surface_get_content(Backend(surface));
}

int APS5_VABI cairo_surface_get_type(CairoSurface* surface) {
    return aps5_cairo_surface_get_type(Backend(surface));
}

void APS5_VABI cairo_surface_get_device_scale(CairoSurface* surface, double* x_scale, double* y_scale) {
    aps5_cairo_surface_get_device_scale(Backend(surface), x_scale, y_scale);
}

void APS5_VABI cairo_surface_set_device_scale(CairoSurface* surface, double x_scale, double y_scale) {
    aps5_cairo_surface_set_device_scale(Backend(surface), x_scale, y_scale);
}

void APS5_VABI cairo_surface_mark_dirty_rectangle(CairoSurface* surface, int x, int y, int width, int height) {
    aps5_cairo_surface_mark_dirty_rectangle(Backend(surface), x, y, width, height);
}

int APS5_VABI cairo_surface_set_user_data(CairoSurface* surface, const CairoUserDataKey* key,
                                          void* data, CairoDestroyFunc destroy) {
    const auto* backendKey = reinterpret_cast<const cairo_user_data_key_t*>(key);
    if (!data || !destroy || aps5_cairo_surface_get_reference_count(Backend(surface)) == 0)
        return aps5_cairo_surface_set_user_data(Backend(surface), backendKey, data, nullptr);
    auto userData = std::unique_ptr<UserData>(new (std::nothrow) UserData{data, destroy});
    if (!userData) return CAIRO_STATUS_NO_MEMORY;
    const cairo_status_t status = aps5_cairo_surface_set_user_data(Backend(surface), backendKey,
                                                                   userData.get(), DestroyUserData);
    if (status == CAIRO_STATUS_SUCCESS) userData.release();
    return status;
}

int APS5_VABI cairo_surface_status(CairoSurface* surface) {
    if (!surface) return CAIRO_STATUS_NULL_POINTER;
    return aps5_cairo_surface_status(Backend(surface));
}

}
