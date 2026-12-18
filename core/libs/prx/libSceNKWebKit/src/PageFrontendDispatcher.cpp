/*
 * Copyright (c) 2014-2016 Apple Inc. All rights reserved.
 * Copyright (c) 2014 University of Washington. All rights reserved.
 *
 * Derived from Source/JavaScriptCore/inspector/protocol/Page.json@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
 * Derived from Source/JavaScriptCore/inspector/scripts/codegen/generate_cpp_frontend_dispatcher_implementation.py@80f77e94c63ee7202eec3d4b5b1a021dd89011ba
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

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/InspectorFrontendRouterExports.hpp"
#include "prx/libSceNKWebKit/include/PageFrontendDispatcherExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/WtfTextAbi.hpp"

#include <cmath>
#include <cstddef>
#include <limits>
#include <stdexcept>
#include <vector>

namespace {

using NKWebKit::InspectorAbi::FrontendRouter;
using NKWebKit::InspectorAbi::PageFrontendDispatcher;
using NKWebKit::WtfAbi::String;
using NKWebKit::WtfAbi::StringBuilder;
using NKWebKit::WtfAbi::StringImpl;

constexpr unsigned MaxFrameIdLength = 0x10000000U;
constexpr std::size_t CopyChunkUnits = 4096U;
constexpr unsigned Is8BitFlag = 4U;

struct LocalStringBuilder {
    StringBuilder value{String(), nullptr, {nullptr}, false, true, 0, true};
    ~LocalStringBuilder() {
        NKWebKit::WtfAbi::Clear(value);
    }
};

FrontendRouter* CheckedRouter(PageFrontendDispatcher* self) {
    if (!self) throw std::invalid_argument("null Inspector::PageFrontendDispatcher");
    PageFrontendDispatcher dispatcher{};
    if (!GuestCopyIn_nid_no_patch(&dispatcher, self, sizeof(dispatcher)))
        throw std::invalid_argument("unreadable Inspector::PageFrontendDispatcher");
    if (!dispatcher.frontendRouter)
        throw std::invalid_argument("null Inspector::FrontendRouter");
    return dispatcher.frontendRouter;
}

template<class Unit>
std::vector<Unit> ReadGuestUnits(const void* data, unsigned length) {
    if (length > std::numeric_limits<std::size_t>::max() / sizeof(Unit))
        throw std::length_error("WTF::String byte length overflow");
    const auto* source = static_cast<const Unit*>(data);
    std::vector<Unit> units;
    Unit chunk[CopyChunkUnits];
    std::size_t done = 0;
    const std::size_t total = length;
    while (done < total) {
        const std::size_t remaining = total - done;
        const std::size_t count = remaining < CopyChunkUnits ? remaining : CopyChunkUnits;
        if (!GuestCopyIn_nid_no_patch(chunk, source + done, count * sizeof(Unit)))
            throw std::invalid_argument("unreadable WTF::String characters");
        units.insert(units.end(), chunk, chunk + count);
        done += count;
    }
    return units;
}

String CopyGuestString(const String* source) {
    if (!source) throw std::invalid_argument("null WTF::String");
    StringImpl* rawImpl = nullptr;
    if (!GuestCopyIn_nid_no_patch(&rawImpl, &source->impl, sizeof(rawImpl)))
        throw std::invalid_argument("unreadable WTF::String");
    if (!rawImpl) return String();
    StringImpl impl{};
    if (!GuestCopyIn_nid_no_patch(&impl, rawImpl, sizeof(impl)))
        throw std::invalid_argument("unreadable WTF::StringImpl");
    if (!impl.length) return String();
    if (!impl.data) throw std::invalid_argument("invalid WTF::String storage");
    if (impl.length > MaxFrameIdLength) throw std::length_error("WTF::String length exceeds JSON limit");
    if (impl.hashAndFlags & Is8BitFlag) {
        const auto characters = ReadGuestUnits<unsigned char>(impl.data, impl.length);
        return _ZN3WTF10StringImpl6createEPKhj(characters.data(), impl.length);
    }
    const auto characters = ReadGuestUnits<char16_t>(impl.data, impl.length);
    return _ZN3WTF10StringImpl6createEPKDsj(characters.data(), impl.length);
}

void AppendNumber(StringBuilder& builder, double number) {
    if (!std::isfinite(number)) {
        NKWebKit::WtfAbi::AppendCString(builder, "null");
        return;
    }
    const auto text = NKWebKit::WtfAbi::NumberToString(number);
    NKWebKit::WtfAbi::AppendCString(builder, text.c_str());
}

void SendEvent(FrontendRouter* router, StringBuilder& builder) {
    const String message = NKWebKit::WtfAbi::ToString(builder);
    _ZNK9Inspector14FrontendRouter9sendEventERKN3WTF6StringE(router, &message);
}

void SendTimestampEvent(PageFrontendDispatcher* self, const char* method, double timestamp) {
    FrontendRouter* router = CheckedRouter(self);
    LocalStringBuilder builder;
    NKWebKit::WtfAbi::AppendCString(builder.value, "{\"method\":\"");
    NKWebKit::WtfAbi::AppendCString(builder.value, method);
    NKWebKit::WtfAbi::AppendCString(builder.value, "\",\"params\":{\"timestamp\":");
    AppendNumber(builder.value, timestamp);
    NKWebKit::WtfAbi::AppendCString(builder.value, "}}");
    SendEvent(router, builder.value);
}

void SendFrameEvent(PageFrontendDispatcher* self, const char* method, const String* frameId) {
    FrontendRouter* router = CheckedRouter(self);
    const String copy = CopyGuestString(frameId);
    LocalStringBuilder builder;
    NKWebKit::WtfAbi::AppendCString(builder.value, "{\"method\":\"");
    NKWebKit::WtfAbi::AppendCString(builder.value, method);
    NKWebKit::WtfAbi::AppendCString(builder.value, "\",\"params\":{\"frameId\":");
    _ZN3WTF13StringBuilder22appendQuotedJSONStringERKNS_6StringE(&builder.value, copy);
    NKWebKit::WtfAbi::AppendCString(builder.value, "}}");
    SendEvent(router, builder.value);
}

}  // namespace

extern "C" {

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher13frameDetachedERKN3WTF6StringE(PageFrontendDispatcher* self, const String* frameId) {
    SendFrameEvent(self, "Page.frameDetached", frameId);
}

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher14loadEventFiredEd(PageFrontendDispatcher* self, double timestamp) {
    SendTimestampEvent(self, "Page.loadEventFired", timestamp);
}

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher19frameStartedLoadingERKN3WTF6StringE(PageFrontendDispatcher* self, const String* frameId) {
    SendFrameEvent(self, "Page.frameStartedLoading", frameId);
}

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher19frameStoppedLoadingERKN3WTF6StringE(PageFrontendDispatcher* self, const String* frameId) {
    SendFrameEvent(self, "Page.frameStoppedLoading", frameId);
}

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher20domContentEventFiredEd(PageFrontendDispatcher* self, double timestamp) {
    SendTimestampEvent(self, "Page.domContentEventFired", timestamp);
}

void APS5_VABI _ZN9Inspector22PageFrontendDispatcher24frameScheduledNavigationERKN3WTF6StringEd(PageFrontendDispatcher* self, const String* frameId, double delay) {
    FrontendRouter* router = CheckedRouter(self);
    const String copy = CopyGuestString(frameId);
    LocalStringBuilder builder;
    NKWebKit::WtfAbi::AppendCString(builder.value, "{\"method\":\"Page.frameScheduledNavigation\",\"params\":{\"frameId\":");
    _ZN3WTF13StringBuilder22appendQuotedJSONStringERKNS_6StringE(&builder.value, copy);
    NKWebKit::WtfAbi::AppendCString(builder.value, ",\"delay\":");
    AppendNumber(builder.value, delay);
    NKWebKit::WtfAbi::AppendCString(builder.value, "}}");
    SendEvent(router, builder.value);
}

}
