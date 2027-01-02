// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/CoordinatedGraphics/DrawingAreaProxyCoordinatedGraphics.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/WebProcess/WebPage/CoordinatedGraphics/DrawingAreaCoordinatedGraphics.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/cairo/BackingStoreCairo.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/C/neko/WKPagePrivatePlayStation.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
/*
 * Copyright (C) 2011 Apple Inc. All rights reserved.
 * Copyright (C) 2013 Nokia Corporation and/or its subsidiary(-ies).
 * Copyright (C) 2016-2019 Igalia S.L.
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
/*
 * Copyright (C) 2011 Apple Inc. All rights reserved.
 * Copyright (C) 2013 Nokia Corporation and/or its subsidiary(-ies).
 * Copyright (C) 2019 Igalia S.L.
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
/*
 * Copyright (C) 2011 Apple Inc. All rights reserved.
 * Copyright (C) 2011,2014 Igalia S.L.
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
/*
 * Copyright (C) 2021 Sony Interactive Entertainment Inc.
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

#include "prx/libSceNKWebKit/src/ViewPainting.hpp"

#include "prx/libSceNKWebKit/include/ViewPaintingExports.hpp"
#include "prx/libSceNKWebKit/src/ClientReader.hpp"
#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/FirstError.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/ProgramBuiltBefore.hpp"
#include "prx/libcairo/include/Context.hpp"
#include "prx/libcairo/include/Surface.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <memory>
#include <string>
#include <utility>

namespace NKWebKit {

bool ViewsAreOfSdk5() {
    constexpr std::uint32_t firstSdkVersion = 0x05000000;
    return !ProgramBuiltBefore(firstSdkVersion);
}

DrawingArea::DrawingArea(Host host, ViewSize size, float deviceScale) : host(std::move(host)) {
    view.size = webPage.size = size;
    view.deviceScale = webPage.deviceScale = deviceScale;
}

void DrawingArea::Start() {
    if (is616) toWebPage(&DrawingArea::WebPageSetNeedsDisplay);
}

void DrawingArea::Stop() {
    isStopped = true;
    host.finish(nullptr);
}

void DrawingArea::toWebPage(void (DrawingArea::*step)()) {
    if (!isStopped) host.toWebPage([area = shared_from_this(), step] { (*area.*step)(); });
}

void DrawingArea::SetSize(ViewSize size) {
    if (view.size == size) return;
    view.size = size;
    sizeDidChange();
}

void DrawingArea::SetDeviceScale(float scale) {
    if (view.deviceScale == scale) return;
    view.deviceScale = scale;
    if (!is616) return sizeDidChange();
    host.toWebPage([area = shared_from_this(), scale] { area->webPage.deviceScale = scale; });
}

void DrawingArea::SetVisible(bool isVisible) {
    host.toWebPage([area = shared_from_this(), isVisible] {
        auto& page = area->webPage;
        const bool wasSuspended = std::exchange(page.isSuspended, !isVisible);
        if (!isVisible) page.isTimerActive = false;
        else if (wasSuspended) area->WebPageSetNeedsDisplay();
    });
}

void DrawingArea::sizeDidChange() {
    if (is616) {
        if (!view.isWaiting) sendGeometry();
        return;
    }
    ++view.nextState;
    finishPicture();
    sendBackingStoreState();
}

void DrawingArea::sendBackingStoreState() {
    if (view.isWaiting || (view.size.IsEmpty() && !host.usesFixedLayout())) return;
    view.isWaiting = true;
    host.toWebPage([area = shared_from_this(), state = view.nextState, size = view.size, scale = view.deviceScale] {
        const auto picture = area->webPageUpdateBackingStoreState(size, scale);
        area->host.toView([area, state, picture] { area->didUpdateBackingStoreState(state, picture); });
    });
}

void DrawingArea::didUpdateBackingStoreState(std::uint64_t state, const Picture& picture) {
    view.currentState = state;
    view.isWaiting = false;
    if (view.nextState != state) sendBackingStoreState();
    else view.hasReceivedFirstUpdate = true;
    if (view.store && (!picture || view.store->size != picture->size || view.store->deviceScale != picture->deviceScale)) view.store = nullptr;
    finishPicture();
    incorporate(picture);
}

void DrawingArea::sendGeometry() {
    if (isStopped) return;
    view.lastSentSize = view.size;
    view.isWaiting = true;
    host.toWebPage([area = shared_from_this(), size = view.size] { area->webPageUpdateGeometry(size); });
}

void DrawingArea::didUpdateGeometry() {
    view.isWaiting = false;
    if (view.lastSentSize != view.size) sendGeometry();
}

void DrawingArea::update(const Picture& picture) {
    const bool isOutdated = is616 && view.isWaiting && picture->size != view.lastSentSize;
    FirstError error;
    if (!isOutdated) error.Keep([&] { incorporate(picture); });
    toWebPage(&DrawingArea::webPageDidUpdate);
    error.Throw();
}

void DrawingArea::incorporate(const Picture& picture) {
    if (!picture || isStopped) return;
    view.store = picture;
    finishPicture();
    host.needsDisplay(picture->size);
}

void DrawingArea::finishPicture() {
    if (isStopped) return;
    const bool isPaintable = is616 || view.hasReceivedFirstUpdate || view.currentState == view.nextState;
    host.finish(isPaintable ? view.store : nullptr);
}

void DrawingArea::WebPageSetFrozen(bool isFrozen) {
    if (std::exchange(webPage.isFrozen, isFrozen) && !isFrozen) webPageSchedule();
}

void DrawingArea::WebPageSetNeedsDisplay() {
    if (webPage.size.IsEmpty()) return;
    webPage.isDirty = true;
    webPageSchedule();
}

void DrawingArea::WebPageMayHaveChanged() {
    if (webPage.size.IsEmpty()) return;
    webPage.mayHaveChanged = true;
    webPageSchedule();
}

void DrawingArea::webPageSchedule() {
    if (webPage.isWaiting) {
        webPage.isScheduledWhileWaiting = true;
        return;
    }
    if (webPage.isSuspended || std::exchange(webPage.isTimerActive, true)) return;
    host.toWebPage([area = shared_from_this()] {
        if (std::exchange(area->webPage.isTimerActive, false)) area->webPageDisplay();
    });
}

void DrawingArea::webPageDisplay() {
    if (webPage.isWaiting || webPage.isFrozen || webPage.isSuspended) return;
    const auto picture = webPageTakePicture();
    if (!picture) return;
    webPage.isWaiting = true;
    webPage.isScheduledWhileWaiting = false;
    host.toView([area = shared_from_this(), picture] { area->update(picture); });
}

void DrawingArea::webPageDidUpdate() {
    webPage.isWaiting = false;
    if (std::exchange(webPage.isScheduledWhileWaiting, false)) webPageDisplay();
}

DrawingArea::Picture DrawingArea::webPageTakePicture() {
    if (webPage.size.IsEmpty() || (!webPage.isDirty && !webPage.mayHaveChanged)) return nullptr;
    const auto& last = webPage.lastPicture;
    if (webPage.isDirty || !last || !host.describe(webPage.size, last->deviceScale).ShowsSameAs(*last)) return webPageDraw();
    webPage.mayHaveChanged = false;
    return nullptr;
}

DrawingArea::Picture DrawingArea::webPageDraw() {
    webPage.isDirty = false;
    webPage.mayHaveChanged = false;
    webPage.isTimerActive = false;
    auto picture = std::make_shared<ViewPicture>(host.describe(webPage.size, webPage.deviceScale));
    host.draw(*picture);
    return webPage.lastPicture = std::move(picture);
}

DrawingArea::Picture DrawingArea::webPageUpdateBackingStoreState(ViewSize size, float deviceScale) {
    webPage.size = size;
    webPage.deviceScale = deviceScale;
    webPage.isWaiting = false;
    return size.IsEmpty() ? nullptr : webPageDraw();
}

void DrawingArea::webPageUpdateGeometry(ViewSize size) {
    webPage.size = size;
    webPage.isDirty = !size.IsEmpty();
    const auto picture = webPage.isSuspended ? nullptr : webPageTakePicture();
    host.toView([area = shared_from_this(), picture] {
        FirstError error;
        if (picture) error.Keep([&] { area->update(picture); });
        else area->toWebPage(&DrawingArea::webPageDidUpdate);
        area->didUpdateGeometry();
        error.Throw();
    });
}

}  // namespace NKWebKit

namespace {

using namespace NKWebKit;

constexpr int kArgb32 = 0;
constexpr int kOperatorSource = 1;
constexpr std::size_t kPixelBytes = 4;

int Truncated(double value) {
    constexpr double limit = std::numeric_limits<int>::max();
    return value > -limit - 2.0 && value < limit + 1.0 ? static_cast<int>(value) : std::numeric_limits<int>::min();
}

void RequireWritable(unsigned char* surface, ViewSize size, const ViewRect& rect, float scale, const char* function) {
    const auto rowAt = [&](double y) { return static_cast<std::size_t>(std::clamp(y, 0.0, static_cast<double>(size.height))); };
    const auto [top, bottom] = std::minmax({static_cast<double>(rect.y), static_cast<double>(rect.y) + rect.height});
    const auto first = rowAt(std::floor(top * scale));
    const auto last = rowAt(std::ceil(bottom * scale));
    const std::size_t stride = static_cast<std::size_t>(size.width) * kPixelBytes;
    if (last > first && !GuestWritable_nid_no_patch(surface + first * stride, (last - first) * stride)) GuestFault_nid_no_patch(function);
}

void Paint(const Page& page, unsigned char* surface, SizeValue surfaceSize, RectValue paintRect, float scale, const char* function) {
    const ViewSize size{Truncated(surfaceSize.width), Truncated(surfaceSize.height)};
    const ViewRect rect{Truncated(paintRect.origin.x), Truncated(paintRect.origin.y), Truncated(paintRect.size.width), Truncated(paintRect.size.height)};
    if (!surface || size.IsEmpty()) return;
    const auto picture = page.loader ? page.loader->PictureToPaint() : nullptr;
    if (!picture && page.loader && page.loader->HasFixedLayoutWithoutSize()) NotImplemented_nid_no_patch((std::string(function) + ": a fixed layout is not drawn yet").c_str());
    if (!picture || rect.width == 0 || rect.height == 0) return;
    if (!picture->undrawn.empty()) NotImplemented_nid_no_patch((std::string(function) + ": " + picture->undrawn).c_str());
    if (page.loader->HasUserStyle()) NotImplemented_nid_no_patch((std::string(function) + ": a user style sheet is not drawn yet").c_str());

    const auto pixels = picture->PixelSize();
    if (pixels.IsEmpty()) return;
    const std::unique_ptr<CairoSurface, decltype(&cairo_surface_destroy)> target(cairo_image_surface_create_for_data(surface, kArgb32, size.width, size.height, cairo_format_stride_for_width(kArgb32, size.width)), &cairo_surface_destroy);
    if (cairo_surface_status(target.get()) != 0) return;
    RequireWritable(surface, size, rect, scale, function);
    cairo_surface_set_device_scale(target.get(), scale, scale);
    auto* const bytes = reinterpret_cast<unsigned char*>(const_cast<std::uint32_t*>(picture->pixels.data()));
    const std::unique_ptr<CairoSurface, decltype(&cairo_surface_destroy)> source(cairo_image_surface_create_for_data(bytes, kArgb32, pixels.width, pixels.height, pixels.width * static_cast<int>(kPixelBytes)), &cairo_surface_destroy);
    cairo_surface_set_device_scale(source.get(), picture->deviceScale, picture->deviceScale);
    const std::unique_ptr<CairoContext, decltype(&cairo_destroy)> context(cairo_create(target.get()), &cairo_destroy);
    cairo_set_operator(context.get(), kOperatorSource);
    cairo_set_source_surface(context.get(), source.get(), 0, 0);
    cairo_rectangle(context.get(), rect.x, rect.y, rect.width, rect.height);
    cairo_fill(context.get());
}

WKViewClientV0 ReadViewClient(const WKViewClientBase* client, const char* function) {
    if (ViewsAreOfSdk5()) return ReadClient<WKViewClientV1, WKViewClientV0>(client, function);
    constexpr std::uint32_t firstSdkVersionWithV2 = 0x04000000;
    const WKViewClientV1Before5 read = ProgramBuiltBefore(firstSdkVersionWithV2) ? ReadClient<WKViewClientV1Before5, WKViewClientV0>(client, function)
                                                                               : ReadClient<WKViewClientV2Before5, WKViewClientV0, WKViewClientV1Before5>(client, function);
    const auto require = [&](WKViewUnusedCallback callback, const char* name) {
        if (callback) NotImplemented_nid_no_patch((std::string(function) + ": " + name).c_str());
    };
    require(read.didChangeTitle, "didChangeTitle");
    require(read.didChangeActiveURL, "didChangeActiveURL");
    require(read.didChangeEstimatedProgress, "didChangeEstimatedProgress");
    require(read.didSwapWebProcesses, "didSwapWebProcesses");
    return read;
}

}  // namespace

extern "C" {

void APS5_VABI WKPagePaint(const void* pageRef, unsigned char* surface, SizeValue surfaceSize, RectValue paintRect) {
    const auto* page = Cast<Page>(pageRef, __func__);
    Paint(*page, surface, surfaceSize, paintRect, page->customDeviceScaleFactor.value_or(1.0f), __func__);
}

void APS5_VABI WKViewPaint(const void* viewRef, unsigned char* surface, SizeValue surfaceSize, RectValue paintRect) {
    const auto* view = Cast<View>(viewRef, __func__);
    if (view->page) Paint(static_cast<const Page&>(*view->page), surface, surfaceSize, paintRect, 1.0f, __func__);
}

void APS5_VABI WKViewSetViewClient(const void* viewRef, const WKViewClientBase* client) {
    auto* view = Cast<View>(viewRef, __func__);
    const auto read = ReadViewClient(client, __func__);
    auto* page = static_cast<Page*>(view->page.Get());
    if (page && page->loader) page->loader->ViewClientWillChange(read, __func__);
    view->client = read;
}

}
