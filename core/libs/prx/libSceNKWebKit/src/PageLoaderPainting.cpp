// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/WebProcess/WebPage/CoordinatedGraphics/DrawingAreaCoordinatedGraphics.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

#include "prx/libSceNKWebKit/src/Configuration.hpp"
#include "prx/libSceNKWebKit/src/PageLoader.hpp"
#include "prx/libSceNKWebKit/src/PagePicture.hpp"
#include "prx/libSceNKWebKit/src/Preferences.hpp"
#include "prx/libc/include/General.hpp"

#include <memory>
#include <string>
#include <utility>

namespace NKWebKit {

namespace {

ViewSize SizeOf(const View* view) {
    if (!view) return {};
    const auto side = [](double length) { return length < 2147483648.0 ? static_cast<int>(length) : 0; };
    return {side(view->size.width), side(view->size.height)};
}

}  // namespace

bool PageLoader::usesCanvas() const {
    const auto& preferences = static_cast<const Preferences&>(*page.preferences);
    return preferences.GetBool(u"AcceleratedCompositingEnabled") && preferences.GetBool(u"ForceCompositingMode");
}

void PageLoader::requireNoCanvas(const WKViewClientV0& client, const char* function) const {
    if (client.enterAcceleratedCompositingMode && usesCanvas())
        NotImplemented_nid_no_patch((std::string(function) + ": enterAcceleratedCompositingMode").c_str());
}

void PageLoader::ViewClientWillChange(const WKViewClientV0& client, const char* function) const {
    if (hasRunningProcess()) requireNoCanvas(client, function);
}

void PageLoader::stopDrawing() {
    if (const auto area = std::exchange(drawingArea, nullptr)) area->Stop();
}

void PageLoader::startDrawing() {
    stopDrawing();
    if (usesCanvas()) return;
    DrawingArea::Host host;
    host.toWebPage = [this](DrawingArea::Message message) { postToWebPage([message = std::move(message)](PageLoader&) { message(); }); };
    host.toView = [this](DrawingArea::Message message) { post([message = std::move(message)](PageLoader&) { message(); }); };
    host.describe = [this](ViewSize size, float deviceScale) { return webPageDescribe(size, deviceScale); };
    host.draw = &DrawPage;
    host.finish = [this](const DrawingArea::Picture& picture) { finishedPicture.Set(picture); };
    host.needsDisplay = [this](ViewSize size) {
        const auto* view = page.view;
        if (view && view->client.setViewNeedsDisplay)
            view->client.setViewNeedsDisplay(view, {{0.0, 0.0}, {static_cast<double>(size.width), static_cast<double>(size.height)}}, view->client.base.clientInfo);
    };
    host.usesFixedLayout = [this] { return page.useFixedLayout; };
    drawingArea = std::make_shared<DrawingArea>(std::move(host), SizeOf(page.view), page.customDeviceScaleFactor.value_or(1.0f));
    drawingArea->Start();
}

void PageLoader::ViewSizeDidChange() {
    if (drawingArea) drawingArea->SetSize(SizeOf(page.view));
}

void PageLoader::ViewVisibilityDidChange() {
    if (drawingArea) drawingArea->SetVisible(page.view->isVisible);
}

void PageLoader::DeviceScaleFactorDidChange() {
    if (drawingArea) drawingArea->SetDeviceScale(page.customDeviceScaleFactor.value_or(1.0f));
}

void PageLoader::DrawingSettingsDidChange() {
    postToWebPage([](PageLoader& loader) { loader.webPageMayHaveChanged(); });
}

void PageLoader::webPageMayHaveChanged() {
    if (drawingArea) drawingArea->WebPageMayHaveChanged();
}

void PageLoader::webPageSetFrozen(bool isFrozen) {
    if (drawingArea) drawingArea->WebPageSetFrozen(isFrozen);
}

const char* PageLoader::undrawnSetting() const {
    const auto& preferences = static_cast<const Preferences&>(*page.preferences);
    const bool isZoomed = page.pageZoomFactor != 1.0 || page.textZoomFactor != 1.0 || webPageScaleFactor != 1.0f || (page.view && page.view->viewScaleFactor != 1.0);
    if (page.useFixedLayout) return "a fixed layout is not drawn yet";
    if (page.paginationMode) return "a page in columns is not drawn yet";
    if (isZoomed) return "a zoomed page is not drawn yet";
    if (!preferences.GetBool(u"AuthorAndUserStylesEnabled")) return "a page with its styles switched off is not drawn yet";
    if (preferences.GetBool(u"SuppressesIncrementalRendering")) return "a page with incremental rendering switched off is not drawn yet";
    if (preferences.GetBool(u"CaretBrowsingEnabled")) return "a page with a caret is not drawn yet";
    if (preferences.GetUInt32(u"VisibleDebugOverlayRegions") || preferences.GetBool(u"ResourceUsageOverlayVisible")) return "a debug overlay is not drawn yet";
    return nullptr;
}

bool PageLoader::HasFixedLayoutWithoutSize() const {
    return ProgramWebKitVersion() == WebKitVersion::V610 && page.useFixedLayout && drawingArea && ShownDocument() && SizeOf(page.view).IsEmpty();
}

ViewPicture PageLoader::webPageDescribe(ViewSize size, float deviceScale) const {
    if (const auto* const undrawn = undrawnSetting()) return {size, deviceScale, 0, undrawn, {}};
    const auto* const document = link->document.get();
    auto style = document && document->content ? StyleOfPage(document->content->Document(), document->files->sheets) : PageStyle{};
    const bool drawsBackground = !page.view || page.view->drawsBackground;
    return DescribePage(std::move(style), size, deviceScale, drawsBackground ? kOpaqueWhite : 0);
}

}  // namespace NKWebKit
