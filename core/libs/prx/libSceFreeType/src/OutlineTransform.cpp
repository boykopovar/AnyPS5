#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libSceFreeType/include/SmallBuffer.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include FT_OUTLINE_H

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>

using namespace FreeType;

namespace {

FT_Pos HostCoordinate(std::int64_t value, const char* function) {
    if (value < std::numeric_limits<FT_Pos>::min() || value > std::numeric_limits<FT_Pos>::max()) {
        throw std::runtime_error(std::string(function) + ": a value outside the host FT_Pos range is not implemented");
    }
    return static_cast<FT_Pos>(value);
}

bool IsGuestWritable(void* address, std::size_t size) {
    if (size == 0) return true;
    const int saved = errno;
    const GuestArena::HostWrite guard(address, size);
    const bool ok = guard.Open() && GuestWritable_nid_no_patch(address, size);
    errno = saved;
    return ok;
}

struct NativeOutline {
    GuestOutline guest{};
    SmallBuffer<FT_Vector, 128> points;
    SmallBuffer<unsigned char, 128> tags;
    SmallBuffer<std::uint16_t, 32> contours;
    FT_Outline outline{};

    bool Read(const GuestOutline* source, const char* function) {
        if (!GuestCopyIn_nid_no_patch(&guest, source, sizeof(guest))) return false;
        const std::size_t pointBytes = std::size_t{guest.n_points} * sizeof(GuestVector);
        const std::size_t tagBytes = guest.tags ? guest.n_points : 0;
        const std::size_t contourBytes = std::size_t{guest.n_contours} * sizeof(std::uint16_t);
        if (!IsGuestWritable(guest.points, pointBytes) || !GuestReadable_nid_no_patch(guest.points, pointBytes) ||
            !GuestReadable_nid_no_patch(guest.tags, tagBytes) || !GuestReadable_nid_no_patch(guest.contours, contourBytes)) return false;
        SmallBuffer<GuestVector, 128> original;
        original.ResizeUninitialized(guest.n_points);
        tags.ResizeUninitialized(tagBytes);
        contours.ResizeUninitialized(guest.n_contours);
        if (!GuestCopyIn_nid_no_patch(original.Data(), guest.points, pointBytes) ||
            !GuestCopyIn_nid_no_patch(tags.Data(), guest.tags, tagBytes) ||
            !GuestCopyIn_nid_no_patch(contours.Data(), guest.contours, contourBytes)) return false;
        points.ResizeUninitialized(original.Size());
        for (std::size_t index = 0; index < original.Size(); ++index) {
            points[index] = {HostCoordinate(original[index].x, function), HostCoordinate(original[index].y, function)};
        }
        outline = {guest.n_contours, guest.n_points, points.Data(), guest.tags ? tags.Data() : nullptr, contours.Data(), guest.flags};
        return true;
    }

    void Points(SmallBuffer<GuestVector, 128>& result) const {
        result.ResizeUninitialized(points.Size());
        for (std::size_t index = 0; index < points.Size(); ++index) result[index] = {points[index].x, points[index].y};
    }

    bool Publish(const SmallBuffer<GuestVector, 128>& result) const {
        return GuestCopyOut_nid_no_patch(guest.points, result.Data(), result.Size() * sizeof(GuestVector));
    }
};

}

extern "C" {

int APS5_VABI FT_Outline_Embolden_nid_postfix(GuestOutline* outline, std::int64_t strength) {
    if (!outline) return FT_Outline_Embolden(nullptr, 0);
    if (strength / 2 == 0) return FT_Err_Ok;
    NativeOutline native;
    if (!native.Read(outline, __func__)) return FT_Outline_Embolden(nullptr, 0);
    const FT_Error error = FT_Outline_Embolden(&native.outline, HostCoordinate(strength, __func__));
    SmallBuffer<GuestVector, 128> result;
    native.Points(result);
    if (!native.Publish(result)) return FT_Outline_Embolden(nullptr, 0);
    return error;
}

int APS5_VABI FT_Outline_EmboldenXY_nid_postfix(GuestOutline* outline, std::int64_t xStrength, std::int64_t yStrength) {
    if (!outline) return FT_Outline_EmboldenXY(nullptr, 0, 0);
    if (xStrength / 2 == 0 && yStrength / 2 == 0) return FT_Err_Ok;
    NativeOutline native;
    if (!native.Read(outline, __func__)) return FT_Outline_EmboldenXY(nullptr, 0, 0);
    const FT_Error error = FT_Outline_EmboldenXY(&native.outline, HostCoordinate(xStrength, __func__), HostCoordinate(yStrength, __func__));
    SmallBuffer<GuestVector, 128> result;
    native.Points(result);
    if (!native.Publish(result)) return FT_Outline_EmboldenXY(nullptr, 0, 0);
    return error;
}

void APS5_VABI FT_Outline_Transform_nid_postfix(const GuestOutline* outline, const GuestMatrix* matrix) {
    if (!outline || !matrix) return;
    NativeOutline native;
    GuestMatrix transform{};
    if (!native.Read(outline, __func__) || !GuestCopyIn_nid_no_patch(&transform, matrix, sizeof(transform))) return;
    const FT_Matrix host{HostCoordinate(transform.xx, __func__), HostCoordinate(transform.xy, __func__), HostCoordinate(transform.yx, __func__),
                         HostCoordinate(transform.yy, __func__)};
    SmallBuffer<GuestVector, 128> result;
    if constexpr (sizeof(FT_Pos) < sizeof(std::int64_t)) {
        const GuestMatrix hostTransform{host.xx, host.xy, host.yx, host.yy};
        result.ResizeUninitialized(native.points.Size());
        for (std::size_t index = 0; index < native.points.Size(); ++index) {
            GuestVector value{native.points[index].x, native.points[index].y};
            FT_Vector_Transform_nid_postfix(&value, &hostTransform);
            result[index] = value;
        }
    } else {
        FT_Outline_Transform(&native.outline, &host);
        native.Points(result);
    }
    native.Publish(result);
}

}
