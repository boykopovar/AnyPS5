// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebKit/Shared/API/c/cairo/WKImageCairo.cpp
/*
 * Copyright (C) 2010 Apple Inc. All rights reserved.
 * Copyright (C) 2011 Igalia S.L.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. AND ITS CONTRIBUTORS ``AS IS''
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO,
 * THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL APPLE INC. OR ITS CONTRIBUTORS
 * BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF
 * THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/WebKitValueExports.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libcairo/include/Surface.hpp"
#include <cmath>
#include <limits>
#include <stdexcept>
#include <utility>

namespace NKWebKit {

namespace {

bool ReuseImageSurface(unsigned options) {
    constexpr unsigned shareable = 1;
    return !(options & shareable) && ProgramWebKitVersion() == WebKitVersion::V616;
}

}

Image::Image(int width, int height, unsigned options)
    : width(width), height(height), reuseSurface(ReuseImageSurface(options)),
      surface(CairoCreateArgb32Surface_nid_no_patch(width, height)) {}

Image::Image(CairoSurface* source, unsigned options)
    : reuseSurface(ReuseImageSurface(options)),
      surface(CairoCopyImageSurface_nid_no_patch(source, &width, &height)) {}

Image::~Image() {
    if (surface) CairoSurfaceDestroy_nid_no_patch(surface);
}

CairoSurface* Image::CreateSurface() const {
    if (!surface) return nullptr;
    if (reuseSurface) return CairoSurfaceReference_nid_no_patch(surface);
    return CairoWrapImageSurface_nid_no_patch(surface);
}

}

extern "C" {

const void* APS5_VABI WKImageCreate(NKWebKit::SizeValue size, unsigned options) {
    if (!std::isfinite(size.width) || !std::isfinite(size.height)) {
        throw std::invalid_argument("WKImageCreate: size dimensions must be finite");
    }
    if (size.width < std::numeric_limits<int>::min() || size.width > std::numeric_limits<int>::max() ||
        size.height < std::numeric_limits<int>::min() || size.height > std::numeric_limits<int>::max()) {
        throw std::invalid_argument("WKImageCreate: size dimensions out of integer range");
    }
    int width = static_cast<int>(size.width);
    int height = static_cast<int>(size.height);
    auto image = NKWebKit::Make<NKWebKit::Image>(width, height, options);
    return image->HasSurface() ? NKWebKit::ToRef(std::move(image)) : nullptr;
}

CairoSurface* APS5_VABI WKImageCreateCairoSurface(const void* imageRef) {
    return NKWebKit::Cast<NKWebKit::Image>(imageRef, __func__)->CreateSurface();
}

const void* APS5_VABI WKImageCreateFromCairoSurface(CairoSurface* surface, unsigned options) {
    auto image = NKWebKit::Make<NKWebKit::Image>(surface, options);
    return image->HasSurface() ? NKWebKit::ToRef(std::move(image)) : nullptr;
}

NKWebKit::SizeValue APS5_VABI WKImageGetSize(const void* imageRef) {
    const auto* image = NKWebKit::Cast<NKWebKit::Image>(imageRef, __func__);
    return NKWebKit::SizeValue{static_cast<double>(image->width), static_cast<double>(image->height)};
}

}
