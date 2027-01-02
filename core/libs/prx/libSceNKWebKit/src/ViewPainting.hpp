// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/CoordinatedGraphics/DrawingAreaProxyCoordinatedGraphics.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/WebProcess/WebPage/CoordinatedGraphics/DrawingAreaCoordinatedGraphics.cpp@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

#pragma once

#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct CairoContext;

namespace NKWebKit {

bool ViewsAreOfSdk5();

struct ViewSize {
    int width{};
    int height{};

    bool IsEmpty() const { return width <= 0 || height <= 0; }
    bool operator==(const ViewSize&) const = default;
};

struct ViewRect {
    int x{};
    int y{};
    int width{};
    int height{};
};

struct ViewPicture {
    ViewSize size;
    float deviceScale{1.0f};
    std::uint32_t color{};
    std::string undrawn;
    std::vector<std::uint32_t> pixels;

    ViewSize PixelSize() const { return {static_cast<int>(static_cast<float>(size.width) * deviceScale), static_cast<int>(static_cast<float>(size.height) * deviceScale)}; }
    bool ShowsSameAs(const ViewPicture& other) const { return size == other.size && deviceScale == other.deviceScale && color == other.color && undrawn == other.undrawn; }
};

class FinishedPicture {
public:
    void Set(std::shared_ptr<const ViewPicture> next) {
        const std::lock_guard lock(mutex);
        picture.swap(next);
    }
    std::shared_ptr<const ViewPicture> Get() const {
        const std::lock_guard lock(mutex);
        return picture;
    }

private:
    mutable std::mutex mutex;
    std::shared_ptr<const ViewPicture> picture;
};

class DrawingArea : public std::enable_shared_from_this<DrawingArea> {
public:
    using Message = std::function<void()>;
    using Picture = std::shared_ptr<const ViewPicture>;

    struct Host {
        std::function<void(Message message)> toWebPage;
        std::function<void(Message message)> toView;
        std::function<ViewPicture(ViewSize size, float deviceScale)> describe;
        std::function<void(ViewPicture& picture)> draw;
        std::function<void(const Picture& picture)> finish;
        std::function<void(ViewSize size)> needsDisplay;
        std::function<bool()> usesFixedLayout;
    };

    DrawingArea(Host host, ViewSize size, float deviceScale);
    DrawingArea(const DrawingArea&) = delete;
    DrawingArea& operator=(const DrawingArea&) = delete;

    void Start();
    void Stop();
    void SetSize(ViewSize size);
    void SetDeviceScale(float scale);
    void SetVisible(bool isVisible);

    void WebPageSetFrozen(bool isFrozen);
    void WebPageSetNeedsDisplay();
    void WebPageMayHaveChanged();

private:
    struct View {
        ViewSize size;
        float deviceScale{};
        ViewSize lastSentSize;
        std::uint64_t currentState{};
        std::uint64_t nextState{};
        bool isWaiting{};
        bool hasReceivedFirstUpdate{};
        Picture store;
    };

    struct WebPage {
        ViewSize size;
        float deviceScale{};
        bool isDirty{};
        bool mayHaveChanged{};
        bool isFrozen{};
        bool isSuspended{};
        bool isWaiting{};
        bool isScheduledWhileWaiting{};
        bool isTimerActive{};
        Picture lastPicture;
    };

    void toWebPage(void (DrawingArea::*step)());
    void sizeDidChange();
    void sendBackingStoreState();
    void didUpdateBackingStoreState(std::uint64_t state, const Picture& picture);
    void sendGeometry();
    void didUpdateGeometry();
    void update(const Picture& picture);
    void incorporate(const Picture& picture);
    void finishPicture();

    void webPageSchedule();
    void webPageDisplay();
    void webPageDidUpdate();
    Picture webPageTakePicture();
    Picture webPageDraw();
    Picture webPageUpdateBackingStoreState(ViewSize size, float deviceScale);
    void webPageUpdateGeometry(ViewSize size);

    Host host;
    View view;
    WebPage webPage;
    bool isStopped{};
    const bool is616 = ProgramWebKitVersion() == WebKitVersion::V616;
};

}  // namespace NKWebKit
