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

using namespace FreeType;

namespace {

FT_Pos HostCoordinate(std::int64_t value) {
    if (value < std::numeric_limits<FT_Pos>::min() || value > std::numeric_limits<FT_Pos>::max()) {
        throw std::runtime_error("FT_Outline_Get_Bitmap: an outline coordinate outside the host FT_Pos range is not implemented");
    }
    return static_cast<FT_Pos>(value);
}

bool CopyGuestIn(void* destination, const void* source, std::size_t bytes) {
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool ReadHostLibrary(GuestLibrary* library, FT_Library& host) {
    host = nullptr;
    if (!library) return true;
    // `host` is the first member of GuestLibrary. Copy from the raw guest address so no
    // typed member access is formed on a possibly misaligned or short guest pointer.
    return CopyGuestIn(&host, static_cast<const void*>(library), sizeof(host));
}

}

extern "C" {

int APS5_VABI FreeTypeOutlineGetBitmap_nid_no_patch(GuestLibrary* library, GuestOutline* outline, const GuestBitmap* bitmap) {
    GuestBitmap source{};
    if (!bitmap || !CopyGuestIn(&source, bitmap, sizeof(source))) {
        FT_Library host = nullptr;
        (void)ReadHostLibrary(library, host);
        return FT_Outline_Get_Bitmap(host, nullptr, nullptr);
    }
    const FT_Bitmap target{source.rows, source.width, source.pitch, source.buffer, source.num_grays, source.pixel_mode, source.palette_mode, source.palette};
    FT_Library host = nullptr;
    if (!ReadHostLibrary(library, host)) return FT_Outline_Get_Bitmap(nullptr, nullptr, &target);
    GuestOutline header{};
    if (!outline || !CopyGuestIn(&header, outline, sizeof(header))) return FT_Outline_Get_Bitmap(host, nullptr, &target);
    SmallBuffer<GuestVector, 128> guestPoints;
    guestPoints.ResizeUninitialized(header.n_points);
    SmallBuffer<unsigned char, 128> tags;
    tags.ResizeUninitialized(header.n_points);
    SmallBuffer<std::uint16_t, 32> contours;
    contours.ResizeUninitialized(header.n_contours);
    if (!CopyGuestIn(guestPoints.Data(), header.points, guestPoints.Size() * sizeof(GuestVector)) ||
        !CopyGuestIn(tags.Data(), header.tags, tags.Size()) ||
        !CopyGuestIn(contours.Data(), header.contours, contours.Size() * sizeof(std::uint16_t))) {
        return FT_Outline_Get_Bitmap(host, nullptr, &target);
    }
    SmallBuffer<FT_Vector, 128> points;
    points.ResizeUninitialized(guestPoints.Size());
    for (std::size_t index = 0; index < guestPoints.Size(); ++index) {
        points[index] = {HostCoordinate(guestPoints[index].x), HostCoordinate(guestPoints[index].y)};
    }
    FT_Outline native{header.n_contours, header.n_points, points.Data(), tags.Data(), contours.Data(), header.flags};
    const RasterTargetSpan written = RasterTargetSpan_nid_no_patch(source);
    const int savedErrno = errno;
    GuestArena::HostWrite write(written.begin, written.bytes);
    const bool writable = written.bytes == 0 || (write.Open() && GuestWritable_nid_no_patch(written.begin, written.bytes));
    errno = savedErrno;
    if (!writable) return FT_Err_Invalid_Argument;
    return FT_Outline_Get_Bitmap(host, &native, &target);
}

int APS5_VABI FT_Outline_Get_Bitmap_nid_postfix(GuestLibrary* library, GuestOutline* outline, const GuestBitmap* bitmap) {
    return FreeTypeOutlineGetBitmap_nid_no_patch(library, outline, bitmap);
}

}
