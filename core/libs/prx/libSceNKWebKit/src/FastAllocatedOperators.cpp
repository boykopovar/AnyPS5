// Derived from https://github.com/WebKit/WebKit/blob/c55364d53f971f63a709976f168d932d558b8909/Source/WTF/wtf/MediaTime.h
/*
 * Copyright (C) 2012 Apple Inc. All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1.  Redistributions of source code must retain the above copyright
 *     notice, this list of conditions and the following disclaimer. 
 * 2.  Redistributions in binary form must reproduce the above copyright
 *     notice, this list of conditions and the following disclaimer in the
 *     documentation and/or other materials provided with the distribution. 
 * 3.  Neither the name of Apple Inc. ("Apple") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission. 
 *
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
 * WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
 * DISCLAIMED. IN NO EVENT SHALL APPLE OR ITS CONTRIBUTORS BE LIABLE FOR ANY
 * DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
 * (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
 * ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
 * THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/FastAllocatedExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"

#include <cstddef>
#include <cstdint>
#include <new>
#include <stdexcept>

namespace {

using NKWebKit::MediaAbi::MediaTime;
using NKWebKit::MediaAbi::MediaTimeRange;
using NKWebKit::MediaAbi::NotNullTag;

constexpr MediaTime DefaultTime() {
    return MediaTime(0, MediaTime::DefaultTimeScale, MediaTime::Valid);
}

void ConstructRange(MediaTimeRange* self) {
    if (!self) throw std::invalid_argument("null WTF::MediaTimeRange");
    ::new (static_cast<void*>(self)) MediaTimeRange{DefaultTime(), DefaultTime()};
}

}

extern "C" {

void APS5_VABI _ZN3WTF14MediaTimeRangeC1Ev(MediaTimeRange* self) {
    ConstructRange(self);
}

void APS5_VABI _ZN3WTF14MediaTimeRangeC2Ev(MediaTimeRange* self) {
    ConstructRange(self);
}

void* APS5_VABI _ZN3WTF14MediaTimeRangenwEm(std::size_t size) {
    return _ZN3WTF10fastMallocEm(size);
}

void* APS5_VABI _ZN3WTF14MediaTimeRangenaEm(std::size_t size) {
    return _ZN3WTF10fastMallocEm(size);
}

void* APS5_VABI _ZN3WTF14MediaTimeRangenwEmPv(std::size_t, void* location) {
    return location;
}

void* APS5_VABI _ZN3WTF14MediaTimeRangenaEmPv(std::size_t, void* location) {
    return location;
}

void* APS5_VABI _ZN3WTF14MediaTimeRangenwEm10NotNullTagPv(std::size_t, NotNullTag, void* location) {
    return location;
}

void APS5_VABI _ZN3WTF14MediaTimeRangedlEPv(void* pointer) {
    _ZN3WTF8fastFreeEPv(pointer);
}

void APS5_VABI _ZN3WTF14MediaTimeRangedaEPv(void* pointer) {
    _ZN3WTF8fastFreeEPv(pointer);
}

void* APS5_VABI _ZN9Inspector20InspectorTargetAgentnwEm10NotNullTagPv(std::size_t, NotNullTag, void* location) {
    return location;
}

void* APS5_VABI _ZN7WebCore17NowPlayingManagernwEm10NotNullTagPv(std::size_t, NotNullTag, void* location) {
    return location;
}

void* APS5_VABI _ZN7WebCore18PrewarmInformationnwEm10NotNullTagPv(std::size_t, NotNullTag, void* location) {
    return location;
}

void* APS5_VABI _ZN7WebCore18PrewarmInformationnaEmPv(std::size_t, void* location) {
    return location;
}

void* APS5_VABI _ZN7WebCore21MediaRecorderProvidernwEm10NotNullTagPv(std::size_t, NotNullTag, void* location) {
    return location;
}

}
