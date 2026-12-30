// Derived from FreeType src/base/ftobjs.c (FreeType 2.4.12, commit cecf93ef90c660a8b0b45e5adbbfb5ea443fb6b9).
// https://github.com/freetype/freetype/blob/cecf93ef90c660a8b0b45e5adbbfb5ea443fb6b9/src/base/ftobjs.c
// Copyright 1996-2013 by David Turner, Robert Wilhelm, and Werner Lemberg.
// This file is part of the FreeType project, and may only be used, modified, and distributed
// under the terms of the FreeType project license, LICENSE.TXT. By continuing to use, modify,
// or distribute this file you indicate that you have read the license and understand and accept it fully.

#include "prx/libSceFreeType/include/Api.hpp"
#include "prx/libSceFreeType/include/GuestObjects.hpp"
#include "prx/libc/include/General.hpp"

#ifndef ANYPS5_FREETYPE_SYSTEM_DEPS
#include <freetype/internal/ftdrv.h>
#include <freetype/internal/ftobjs.h>
#endif

#include <cerrno>
#include <cstddef>
#include <limits>
#include <utility>

using namespace FreeType;

namespace {

GuestFace* ReadGuestFace(GuestFaceRec* face, const char* caller) {
    if (!face) return nullptr;
    void* internal = nullptr;
    if (!GuestCopyIn_nid_no_patch(&internal, &face->internal, sizeof(internal))) GuestFault_nid_no_patch(caller);
    return static_cast<GuestFace*>(internal);
}

int RequestDriverSize(GuestSizeRec* size, std::int64_t width, std::int64_t height, std::uint32_t horiResolution,
                      std::uint32_t vertResolution, const char* caller) {
#ifdef ANYPS5_FREETYPE_SYSTEM_DEPS
    static_cast<void>(size);
    static_cast<void>(width);
    static_cast<void>(height);
    static_cast<void>(horiResolution);
    static_cast<void>(vertResolution);
    NotImplemented_nid_no_patch(caller);
#else
    GuestSizeRec guestSize{};
    if (!size || !GuestCopyIn_nid_no_patch(&guestSize, size, sizeof(guestSize)) || !guestSize.internal) GuestFault_nid_no_patch(caller);
    const auto host = static_cast<FT_Size>(guestSize.internal);
    const auto request = host->face->driver->clazz->request_size;
    if (!request) return 0;
    if (!std::in_range<FT_Long>(width) || !std::in_range<FT_Long>(height)) NotImplemented_nid_no_patch(caller);
    FT_Size_RequestRec hostRequest{FT_SIZE_REQUEST_TYPE_NOMINAL, static_cast<FT_Long>(width), static_cast<FT_Long>(height),
        horiResolution, vertResolution};
    host->internal->autohint_metrics.x_scale = 0;
    const FT_Error error = request(host, &hostRequest);
    auto* owner = static_cast<GuestFace*>(host->face->generic.data);
    SyncSize(*owner);
    SyncSizeRecord_nid_no_patch(*owner, *size, host);
    return error;
#endif
}

}

extern "C" {

int APS5_VABI FreeTypeRequestSize_nid_no_patch(GuestFaceRec* face, const GuestSizeRequestRec* request) {
    GuestFace* owner = ReadGuestFace(face, "FT_Request_Size_nid_postfix");
    if (!owner || !owner->host->size || !request) return FT_Request_Size(owner ? owner->host : nullptr, nullptr);
    GuestSizeRequestRec guestRequest{};
    if (!GuestCopyIn_nid_no_patch(&guestRequest, request, sizeof(guestRequest))) GuestFault_nid_no_patch("FT_Request_Size_nid_postfix");
    if (guestRequest.width < 0 || guestRequest.height < 0 || guestRequest.type >= FT_SIZE_REQUEST_TYPE_MAX) return FT_Err_Invalid_Argument;
    if (guestRequest.width > std::numeric_limits<FT_Long>::max() || guestRequest.height > std::numeric_limits<FT_Long>::max()) {
        NotImplemented_nid_no_patch("FT_Request_Size_nid_postfix");
    }
    FT_Size_RequestRec hostRequest{static_cast<FT_Size_Request_Type>(guestRequest.type), static_cast<FT_Long>(guestRequest.width),
        static_cast<FT_Long>(guestRequest.height), guestRequest.horiResolution, guestRequest.vertResolution};
    const FT_Error error = FT_Request_Size(owner->host, &hostRequest);
    SyncSize(*owner);
    return error;
}

int APS5_VABI FreeTypeStubSetCharSizes_nid_no_patch(GuestSizeRec* size, std::int64_t width, std::int64_t height,
                                                   std::uint32_t horiResolution, std::uint32_t vertResolution) {
    if (!horiResolution) horiResolution = vertResolution;
    if (!vertResolution) vertResolution = horiResolution;
    if (!horiResolution) horiResolution = vertResolution = 72;
    return RequestDriverSize(size, width, height, horiResolution, vertResolution, "ft_stub_set_char_sizes");
}

int APS5_VABI FreeTypeStubSetPixelSizes_nid_no_patch(GuestSizeRec* size, std::uint32_t width, std::uint32_t height) {
    return RequestDriverSize(size, static_cast<std::uint32_t>(width << 6), static_cast<std::uint32_t>(height << 6), 0, 0,
                             "ft_stub_set_pixel_sizes");
}

int APS5_VABI FT_Request_Size_nid_postfix(GuestFaceRec* face, const GuestSizeRequestRec* request) {
    return FreeTypeRequestSize_nid_no_patch(face, request);
}

}
