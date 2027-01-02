// Derived from neonmodder123/PS5-WebKit-11.x/Source/WebKit/UIProcess/API/C/neko/WKViewClient.h@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

#pragma once

#include "SceTypes.hpp"

#include <cstdint>

namespace NKWebKit {
struct RectValue;
struct SizeValue;
}

using WKViewUnusedCallback = void (APS5_VABI*)();
using WKViewNeedsDisplayCallback = void (APS5_VABI*)(const void* view, NKWebKit::RectValue rect, const void* clientInfo);
using WKViewEnterAcceleratedCompositingModeCallback = void (APS5_VABI*)(const void* view, std::uint32_t canvasHandle, const void* clientInfo);

struct WKViewClientBase {
    std::int32_t version;
    const void* clientInfo;
};

struct WKViewClientV0 {
    WKViewClientBase base;
    WKViewNeedsDisplayCallback setViewNeedsDisplay;
    WKViewUnusedCallback enterFullScreen;
    WKViewUnusedCallback exitFullScreen;
    WKViewUnusedCallback closeFullScreen;
    WKViewUnusedCallback beganEnterFullScreen;
    WKViewUnusedCallback beganExitFullScreen;
    WKViewUnusedCallback doneWithMouseUpEvent;
    WKViewUnusedCallback doneWithKeyboardEvent;
    WKViewUnusedCallback didChangeEditorState;
    WKViewUnusedCallback didChangeSelectionState;
    WKViewUnusedCallback didChangeCompositionState;
    WKViewUnusedCallback setCursorPosition;
    WKViewUnusedCallback setCursor;
    WKViewEnterAcceleratedCompositingModeCallback enterAcceleratedCompositingMode;
    WKViewUnusedCallback exitAcceleratedCompositingMode;
    WKViewUnusedCallback didChangeContentsVisibility;
};

struct WKViewClientV1 : WKViewClientV0 {
    WKViewUnusedCallback launchOpenGLServerProcess;
};

struct WKViewClientV1Before5 : WKViewClientV0 {
    WKViewUnusedCallback didChangeTitle;
    WKViewUnusedCallback didChangeActiveURL;
    WKViewUnusedCallback didChangeEstimatedProgress;
    WKViewUnusedCallback didChangeWebProcessIsResponsive;
    WKViewUnusedCallback didSwapWebProcesses;
};

struct WKViewClientV2Before5 : WKViewClientV1Before5 {
    WKViewUnusedCallback launchOpenGLServerProcess;
};

extern "C" {

void APS5_VABI WKPagePaint(const void* pageRef, unsigned char* surface, NKWebKit::SizeValue surfaceSize, NKWebKit::RectValue paintRect);
void APS5_VABI WKViewPaint(const void* viewRef, unsigned char* surface, NKWebKit::SizeValue surfaceSize, NKWebKit::RectValue paintRect);
void APS5_VABI WKViewSetViewClient(const void* viewRef, const WKViewClientBase* client);

}
