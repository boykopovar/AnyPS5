// Derived from https://github.com/neonmodder123/PS5-WebKit-11.x/blob/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source/WebCore/rendering/HitTestResult.h
/*
 * Copyright (C) 2006, 2014, 2020 Apple Inc.
 * Copyright (C) 2012 Nokia Corporation and/or its subsidiary(-ies)
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Library General Public
 * License as published by the Free Software Foundation; either
 * version 2 of the License, or (at your option) any later version.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Library General Public License for more details.
 *
 * You should have received a copy of the GNU Library General Public License
 * along with this library; see the file COPYING.LIB.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 * Boston, MA 02110-1301, USA.
 *
*/

#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/HitTestLocationAbi.hpp"

namespace NKWebKit::WebCoreAbi {

struct HitTestResultStorage {
    LegacyHitTestLocation location;
    void* innerNode;
    void* innerNonSharedNode;
    WebCore::LayoutPoint pointInInnerNodeFrame;
    WebCore::LayoutPoint localPoint;
    void* innerURLElement;
    void* scrollbar;
    bool isOverWidget;
    void* listBasedTestResult;
};

static_assert(sizeof(HitTestResultStorage) == 136);
static_assert(offsetof(HitTestResultStorage, innerNode) == 72);
static_assert(offsetof(HitTestResultStorage, innerNonSharedNode) == 80);
static_assert(offsetof(HitTestResultStorage, pointInInnerNodeFrame) == 88);
static_assert(offsetof(HitTestResultStorage, localPoint) == 96);
static_assert(offsetof(HitTestResultStorage, innerURLElement) == 104);
static_assert(offsetof(HitTestResultStorage, scrollbar) == 112);
static_assert(offsetof(HitTestResultStorage, isOverWidget) == 120);
static_assert(offsetof(HitTestResultStorage, listBasedTestResult) == 128);

}  // namespace NKWebKit::WebCoreAbi

extern "C" {

void APS5_VABI _ZN7WebCore13HitTestResultC1Ev(NKWebKit::WebCoreAbi::HitTestResultStorage* self);
void APS5_VABI _ZN7WebCore13HitTestResultC2Ev(NKWebKit::WebCoreAbi::HitTestResultStorage* self);
void APS5_VABI _ZN7WebCore13HitTestResultC1ERKNS_15HitTestLocationE(NKWebKit::WebCoreAbi::HitTestResultStorage* self, const NKWebKit::WebCoreAbi::LegacyHitTestLocation* location);
void APS5_VABI _ZN7WebCore13HitTestResultC2ERKNS_15HitTestLocationE(NKWebKit::WebCoreAbi::HitTestResultStorage* self, const NKWebKit::WebCoreAbi::LegacyHitTestLocation* location);

}
