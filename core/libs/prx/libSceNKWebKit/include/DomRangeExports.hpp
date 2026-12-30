/*
 * Copyright (C) 2020 Apple Inc. All rights reserved.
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
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/BoundaryPoint.h
// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/dom/SimpleRange.h

#pragma once

#include "SceTypes.hpp"
#include "prx/libSceNKWebKit/src/DomTree.hpp"

#include <cstddef>

namespace NKWebKit::WebCoreAbi {

struct BoundaryPoint {
    Dom::Ref<Node> container;
    unsigned offset{};
};

struct SimpleRange {
    BoundaryPoint start;
    BoundaryPoint end;
};

struct OptionalBoundaryPoint {
    BoundaryPoint value;
    bool hasValue{};
};

static_assert(sizeof(BoundaryPoint) == 16 && offsetof(BoundaryPoint, offset) == 8);
static_assert(sizeof(SimpleRange) == 32 && offsetof(SimpleRange, end) == 16);
static_assert(sizeof(OptionalBoundaryPoint) == 24 && offsetof(OptionalBoundaryPoint, hasValue) == 16);

}

extern "C" {

void APS5_VABI _ZN7WebCore11SimpleRangeC1ERKNS_13BoundaryPointES3_(NKWebKit::WebCoreAbi::SimpleRange* self, const NKWebKit::WebCoreAbi::BoundaryPoint* start, const NKWebKit::WebCoreAbi::BoundaryPoint* end);
void APS5_VABI _ZN7WebCore11SimpleRangeC1EONS_13BoundaryPointES2_(NKWebKit::WebCoreAbi::SimpleRange* self, NKWebKit::WebCoreAbi::BoundaryPoint* start, NKWebKit::WebCoreAbi::BoundaryPoint* end);
void APS5_VABI _ZN7WebCore11SimpleRangeC2ERKNS_13BoundaryPointES3_(NKWebKit::WebCoreAbi::SimpleRange* self, const NKWebKit::WebCoreAbi::BoundaryPoint* start, const NKWebKit::WebCoreAbi::BoundaryPoint* end);
void APS5_VABI _ZN7WebCore11SimpleRangeC2EONS_13BoundaryPointES2_(NKWebKit::WebCoreAbi::SimpleRange* self, NKWebKit::WebCoreAbi::BoundaryPoint* start, NKWebKit::WebCoreAbi::BoundaryPoint* end);

NKWebKit::WebCoreAbi::OptionalBoundaryPoint APS5_VABI _ZN7WebCore27makeBoundaryPointBeforeNodeERNS_4NodeE(NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WebCoreAbi::OptionalBoundaryPoint APS5_VABI _ZN7WebCore26makeBoundaryPointAfterNodeERNS_4NodeE(NKWebKit::WebCoreAbi::Node* node);
NKWebKit::WebCoreAbi::SimpleRange APS5_VABI _ZN7WebCore30makeRangeSelectingNodeContentsERNS_4NodeE(NKWebKit::WebCoreAbi::Node* node);

}
