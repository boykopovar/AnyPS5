#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include FT_OUTLINE_H

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__APPLE__)
#include <mach/mach.h>
#include <mach/mach_vm.h>
#elif defined(__linux__)
#include <fstream>
#endif

using namespace FreeType;

namespace {

using GuestSpanFunction = void (APS5_VABI*)(int, int, const FT_Span*, void*);

struct SpanContext {
    GuestSpanFunction function;
    void* user;
};

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CheckReadable(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes);
}

bool CopyIn(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const ErrnoGuard savedErrno;
    GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
    return GuestReadable_nid_no_patch(source, bytes) && GuestCopyIn_nid_no_patch(destination, source, bytes);
}

bool CopyOut(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes) &&
        GuestCopyOut_nid_no_patch(destination, source, bytes);
}

bool Writable(void* destination, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(destination, bytes);
    return write.Open() && GuestWritable_nid_no_patch(destination, bytes);
}

bool CopyOutAtOffset(void* base, std::size_t offset, const void* source, std::size_t bytes) {
    if (!base) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(base);
    if (offset > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    return CopyOut(reinterpret_cast<void*>(address + offset), source, bytes);
}

bool TryReadLibraryHost(const GuestLibrary* library, FT_Library& host) {
    if (!library) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(library);
    if (address % alignof(GuestLibrary) != 0) return false;
    static const GuestLibrary layoutSample{};
    const auto hostOffset = static_cast<std::size_t>(
        reinterpret_cast<const unsigned char*>(&layoutSample.host) - reinterpret_cast<const unsigned char*>(&layoutSample));
    if (hostOffset > std::numeric_limits<std::uintptr_t>::max() - address) return false;
    return CopyIn(&host, reinterpret_cast<const unsigned char*>(library) + hostOffset, sizeof(host));
}

bool IsExecutableAddress(const void* address) {
    if (!address) return false;
    const ErrnoGuard savedErrno;
#ifdef _WIN32
    MEMORY_BASIC_INFORMATION info{};
    if (VirtualQuery(address, &info, sizeof(info)) != sizeof(info)) return false;
    if (info.State != MEM_COMMIT) return false;
    if ((info.Protect & (PAGE_GUARD | PAGE_NOACCESS)) != 0) return false;
    const DWORD protect = info.Protect & 0xffU;
    return protect == PAGE_EXECUTE || protect == PAGE_EXECUTE_READ ||
        protect == PAGE_EXECUTE_READWRITE || protect == PAGE_EXECUTE_WRITECOPY;
#elif defined(__APPLE__)
    const mach_vm_address_t target = reinterpret_cast<mach_vm_address_t>(address);
    mach_vm_address_t region = target;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t info{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    if (mach_vm_region(mach_task_self(), &region, &size, VM_REGION_BASIC_INFO_64,
            reinterpret_cast<vm_region_info_t>(&info), &count, &object) != KERN_SUCCESS)
        return false;
    if (object != MACH_PORT_NULL) mach_port_deallocate(mach_task_self(), object);
    return target >= region && (target - region) < size && (info.protection & VM_PROT_EXECUTE) != 0;
#elif defined(__linux__)
    const auto target = reinterpret_cast<std::uintptr_t>(address);
    std::ifstream maps("/proc/self/maps");
    std::string line;
    while (std::getline(maps, line)) {
        const auto dash = line.find('-');
        const auto space = line.find(' ');
        if (dash == std::string::npos || space == std::string::npos || space <= dash + 1) continue;
        char* endFirst = nullptr;
        char* endSecond = nullptr;
        const auto start = std::strtoull(line.c_str(), &endFirst, 16);
        const auto end = std::strtoull(line.c_str() + dash + 1, &endSecond, 16);
        if (endFirst != line.c_str() + dash || endSecond != line.c_str() + space) continue;
        if (target < start || target >= end) continue;
        return space + 3 < line.size() && line[space + 3] == 'x';
    }
    return false;
#elif defined(__EMSCRIPTEN__)
    return true;
#else
    NotImplemented_nid_no_patch("FT_Outline_Render::IsExecutableAddress");
#endif
}

void ForwardSpans(int y, int count, const FT_Span* spans, void* user) {
    const auto* context = static_cast<const SpanContext*>(user);
    context->function(y, count, spans, context->user);
}

FT_Pos HostCoordinate(std::int64_t value) {
    if (value < std::numeric_limits<FT_Pos>::min() || value > std::numeric_limits<FT_Pos>::max()) {
        throw std::runtime_error("FT_Outline_Render: a value outside the host FT_Pos range is not implemented");
    }
    return static_cast<FT_Pos>(value);
}

bool ComputeTargetSpan(const GuestBitmap& target, RasterTargetSpan& out) {
    out = {};
    if (!target.buffer) return true;
    const std::int64_t pitch = target.pitch;
    const auto stride = static_cast<std::size_t>(pitch < 0 ? -pitch : pitch);
    if (target.rows != 0 && stride > std::numeric_limits<std::size_t>::max() / target.rows) return false;
    out = {static_cast<unsigned char*>(target.buffer), stride * target.rows};
    return ValidSpan(out.begin, out.bytes);
}

}

namespace FreeType {

RasterTargetSpan RasterTargetSpan_nid_no_patch(const GuestBitmap& target) {
    RasterTargetSpan span{};
    if (!ComputeTargetSpan(target, span)) return {static_cast<unsigned char*>(target.buffer), std::numeric_limits<std::size_t>::max()};
    return span;
}

}

extern "C" {

int APS5_VABI FT_Outline_Render_nid_postfix(GuestLibrary* library, GuestOutline* outline, GuestRasterParams* params) {
    FT_Library host = nullptr;
    if (!TryReadLibraryHost(library, host) || !host) {
        return FT_Outline_Render(nullptr, nullptr, nullptr);
    }
    GuestOutline header{};
    if (!outline || !CopyIn(&header, outline, sizeof(header))) return FT_Outline_Render(host, nullptr, nullptr);
    const std::size_t pointBytes = static_cast<std::size_t>(header.n_points) * sizeof(GuestVector);
    const std::size_t tagBytes = static_cast<std::size_t>(header.n_points);
    const std::size_t contourBytes = static_cast<std::size_t>(header.n_contours) * sizeof(std::uint16_t);
    if ((header.n_points != 0 && (!header.points || !header.tags || !CheckReadable(header.points, pointBytes) || !CheckReadable(header.tags, tagBytes))) ||
        (header.n_contours != 0 && (!header.contours || !CheckReadable(header.contours, contourBytes)))) {
        return FT_Outline_Render(host, nullptr, nullptr);
    }
    std::vector<GuestVector> guestPoints(header.n_points);
    std::vector<unsigned char> tags(header.n_points);
    std::vector<std::uint16_t> contours(header.n_contours);
    if (!CopyIn(guestPoints.data(), header.points, pointBytes) || !CopyIn(tags.data(), header.tags, tagBytes) ||
        !CopyIn(contours.data(), header.contours, contourBytes)) {
        return FT_Outline_Render(host, nullptr, nullptr);
    }
    std::vector<FT_Vector> points;
    points.reserve(guestPoints.size());
    for (const GuestVector& point : guestPoints) points.push_back({HostCoordinate(point.x), HostCoordinate(point.y)});
    FT_Outline native{header.n_contours, header.n_points, points.data(), tags.data(), contours.data(), header.flags};
    GuestRasterParams raster{};
    if (!params || !CopyIn(&raster, params, sizeof(raster))) return FT_Outline_Render(host, &native, nullptr);
    if (raster.blackSpans || raster.bitTest || raster.bitSet) {
        throw std::runtime_error("FT_Outline_Render: black spans and bit callbacks are not implemented");
    }
    if (!Writable(params, sizeof(*params))) return FT_Err_Invalid_Argument;
    const bool direct = (raster.flags & FT_RASTER_FLAG_DIRECT) != 0;
    const bool usesGraySpans = direct && (raster.flags & FT_RASTER_FLAG_AA) != 0 && raster.graySpans != nullptr;
    if (usesGraySpans && !IsExecutableAddress(raster.graySpans)) return FT_Err_Invalid_Argument;
    GuestBitmap guestTarget{};
    FT_Bitmap target{};
    FT_Raster_Params nativeParams{};
    nativeParams.flags = raster.flags;
    RasterTargetSpan written{};
    if (!direct && raster.target) {
        if (!CopyIn(&guestTarget, raster.target, sizeof(guestTarget))) return FT_Err_Invalid_Argument;
        if (!ComputeTargetSpan(guestTarget, written)) return FT_Err_Invalid_Argument;
        target = {guestTarget.rows, guestTarget.width, guestTarget.pitch, guestTarget.buffer, guestTarget.num_grays,
                  guestTarget.pixel_mode, guestTarget.palette_mode, guestTarget.palette};
        nativeParams.target = &target;
    }
    SpanContext context{reinterpret_cast<GuestSpanFunction>(raster.graySpans), raster.user};
    if (usesGraySpans) {
        nativeParams.gray_spans = ForwardSpans;
        nativeParams.user = &context;
    } else {
        nativeParams.user = raster.user;
    }
    if (raster.flags & FT_RASTER_FLAG_CLIP) {
        nativeParams.clip_box = {HostCoordinate(raster.clipBox.xMin), HostCoordinate(raster.clipBox.yMin), HostCoordinate(raster.clipBox.xMax),
                                 HostCoordinate(raster.clipBox.yMax)};
    }
    FT_Error error = 0;
    {
        ErrnoGuard errnoGuard;
        const GuestArena::HostWrite write(written.begin, written.bytes);
        if (written.bytes != 0 && (!write.Open() || !GuestWritable_nid_no_patch(written.begin, written.bytes)))
            return FT_Err_Invalid_Argument;
        errno = errnoGuard.savedErrno;
        error = FT_Outline_Render(host, &native, &nativeParams);
        errnoGuard.savedErrno = errno;
    }
    if (nativeParams.source == &native) {
        const void* source = outline;
        if (!CopyOutAtOffset(params, offsetof(GuestRasterParams, source), &source, sizeof(source))) return FT_Err_Invalid_Argument;
        if (raster.flags & FT_RASTER_FLAG_DIRECT) {
            const GuestBBox clipBox{nativeParams.clip_box.xMin, nativeParams.clip_box.yMin, nativeParams.clip_box.xMax, nativeParams.clip_box.yMax};
            if (!CopyOutAtOffset(params, offsetof(GuestRasterParams, clipBox), &clipBox, sizeof(clipBox))) {
                static_cast<void>(CopyOutAtOffset(params, offsetof(GuestRasterParams, source), &raster.source, sizeof(raster.source)));
                return FT_Err_Invalid_Argument;
            }
        }
    }
    return error;
}

}
