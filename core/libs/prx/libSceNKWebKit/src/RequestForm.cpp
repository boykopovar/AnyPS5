// Derived from WebKit/WebKit/Source/WebKit/WebProcess/WebCoreSupport/SessionStateConversion.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2014 Apple Inc. All rights reserved.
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

// Derived from WebKit/WebKit/Source/WebKit/NetworkProcess/curl/NetworkDataTaskCurl.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2018 Sony Interactive Entertainment Inc.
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

// Derived from WebKit/WebKit/Source/WebCore/loader/FrameLoader.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2006-2021 Apple Inc. All rights reserved.
 * Copyright (C) 2008 Nokia Corporation and/or its subsidiary(-ies)
 * Copyright (C) 2008, 2009 Torch Mobile Inc. All rights reserved. (http://www.torchmobile.com/)
 * Copyright (C) 2008 Alp Toker <alp@atoker.com>
 * Copyright (C) Research In Motion Limited 2009. All rights reserved.
 * Copyright (C) 2011 Kris Jordan <krisjordan@gmail.com>
 * Copyright (C) 2011 Google Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/RequestForm.hpp"

#include "prx/libSceNKWebKit/include/FormDataExports.hpp"
#include "prx/libSceNKWebKit/include/PublicSuffixExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityOriginExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityOriginFromStringExports.hpp"
#include "prx/libSceNKWebKit/include/WtfExports.hpp"
#include "prx/libSceNKWebKit/src/FormData.hpp"
#include "prx/libSceNKWebKit/src/GuestFile.hpp"
#include "prx/libSceNKWebKit/src/HttpResponse.hpp"
#include "prx/libSceNKWebKit/src/LocalFile.hpp"
#include "prx/libSceNKWebKit/src/LongReferrer.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libSceNKWebKit/src/Types.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <string_view>
#include <utility>

namespace NKWebKit {

namespace {

constexpr const char* kUniqueOrigin = "null";
constexpr std::int64_t kToEndOfFile = -1;
constexpr std::uint32_t kFileElement = 1;

WtfAbi::String StringOf(std::u16string_view text) {
    const auto encoded = EncodeUtf8(std::u16string(text));
    return _ZN3WTF6String8fromUTF8EPKhm(reinterpret_cast<const unsigned char*>(encoded.data()), encoded.size());
}

std::string BytesOf(const WtfAbi::String& text) {
    return text.impl ? Latin1Bytes(WtfAbi::ViewOf(text.impl)) : std::string();
}

std::string BytesOf(const SessionText& text) {
    return BytesOf(StringOf(CharactersOf(text)));
}

std::string HeaderOf(std::string_view name, const std::string& value) {
    return std::string(name) + (value.empty() ? ";" : ": " + value);
}

std::optional<std::string> ReferrerOf(const SessionText& saved) {
    if (std::holds_alternative<std::monostate>(saved)) return std::nullopt;
    const auto text = StringOf(CharactersOf(saved));
    if (!text.impl || text.impl->length <= kMaxReferrerLength) return BytesOf(text);
    const auto origin = OriginOfLongReferrer_nid_no_patch(text);
    return origin ? std::optional(BytesOf(*origin)) : std::nullopt;
}

std::string OriginOf(const SessionText& referrer) {
    const auto text = StringOf(CharactersOf(referrer));
    const auto origin = _ZN7WebCore14SecurityOrigin16createFromStringERKN3WTF6StringE(&text);
    return BytesOf(_ZNK7WebCore14SecurityOrigin8toStringEv(origin.get()));
}

bool HasSameOrigin(const RequestURL& first, const RequestURL& second) {
    return first.scheme == second.scheme && first.host == second.host && first.port == second.port;
}

bool HasSameDomain(const std::string& first, const std::string& second) {
    const auto domainOf = [](const std::string& host) {
        const auto text = StringOf(Latin1Text(host));
        return BytesOf(_ZN7WebCore28topPrivatelyControlledDomainERKN3WTF6StringE(&text));
    };
    const auto domain = domainOf(first);
    return domain.empty() ? first == second : domain == domainOf(second);
}

bool ChangesToGet(std::int32_t statusCode) {
    return statusCode == 301 || statusCode == 302 || statusCode == 303;
}

WtfAbi::String FileToSend(const SessionText& path) {
    const auto text = StringOf(CharactersOf(path));
    const auto name = text.impl ? Text(WtfAbi::ViewOf(text.impl)) : std::string();
    const std::string guestPath = name.c_str();
    const bool isDevice = IsGuestDevice(guestPath), isInside = !isDevice && StaysInGuestFolder(guestPath);
    if (isDevice || (isInside && IsDeviceFile(text))) NotImplemented_nid_no_patch(("NKWebKit page load: a form with the device " + guestPath).c_str());
    return isInside ? text : WtfAbi::String();
}

SessionForm WithJoinedData(const SessionForm& saved) {
    SessionForm form{saved.contentType, {}};
    for (const auto& element : saved.elements) {
        const bool isData = element.kind == SessionFormElement::Kind::Data;
        if (isData && !form.elements.empty() && form.elements.back().kind == element.kind) {
            auto& bytes = form.elements.back().data;
            bytes.insert(bytes.end(), element.data.begin(), element.data.end());
        } else {
            auto& added = form.elements.emplace_back(element);
            if (added.fileLength == kToEndOfFile) added.fileLength.reset();
        }
    }
    return form;
}

}  // namespace

std::vector<std::string> RequestForm::FirstHeaders() const {
    std::vector<std::string> headers;
    if (referrer) headers.push_back(HeaderOf("Referer", *referrer));
    if (data) headers.push_back(HeaderOf("Content-Type", BytesOf(data->contentType)));
    if (origin && !isOriginLast) headers.push_back(HeaderOf("Origin", *origin));
    return headers;
}

std::vector<std::string> RequestForm::LastHeaders() const {
    if (!origin || !isOriginLast) return {};
    return {HeaderOf("Origin", *origin)};
}

void RequestForm::SaveIn(SessionFrame& frame) const {
    frame.referrer = referrer ? SessionText(*referrer) : SessionText();
    frame.form.reset();
    if (!data) return;
    frame.form = *data;
    frame.form->isOfLoad = true;
}

RequestForm FormOfItem(const SessionFrame& frame) {
    RequestForm form;
    form.referrer = ReferrerOf(frame.referrer);
    if (!frame.form) return form;
    form.data = std::make_shared<const SessionForm>(WithJoinedData(*frame.form));
    form.origin = OriginOf(frame.referrer);
    return form;
}

RequestSite SiteOfRequest(bool hasReferrer, const std::string& before, const RequestURL& target, RequestSite siteBefore) {
    if (!hasReferrer) return RequestSite::None;
    const auto last = ParseURL(before);
    const auto lastOrigin = _ZN7WebCore14SecurityOrigin6createERKN3WTF3URLE(&last.url), origin = _ZN7WebCore14SecurityOrigin6createERKN3WTF3URLE(&target.url);
    const bool isSameOrigin = _ZNK7WebCore14SecurityOrigin14isSameOriginAsERKS0_(lastOrigin.get(), origin.get());
    if (isSameOrigin && siteBefore <= RequestSite::SameOrigin) return RequestSite::SameOrigin;
    if (isSameOrigin && siteBefore == RequestSite::SameSite) return RequestSite::SameSite;
    if (siteBefore != RequestSite::CrossSite && IsOfNetwork(last) && last.scheme == target.scheme && HasSameDomain(last.host, target.host)) return RequestSite::SameSite;
    return RequestSite::CrossSite;
}

RequestSite SiteAfterRedirect(const RequestForm& first, const std::string& before, const RequestURL& target, RequestSite siteBefore) {
    const bool losesReferrer = first.referrer && target.scheme != "https" && ParseURL(*first.referrer).scheme == "https";
    return SiteOfRequest(first.referrer && !losesReferrer, before, target, siteBefore);
}

std::string_view NameOf(RequestSite site) {
    constexpr std::string_view kNames[] = {"none", "same-origin", "same-site", "cross-site"};
    return kNames[static_cast<std::size_t>(site)];
}

RequestForm FormAfterRedirect(const RequestForm& first, const RequestForm& previous, std::int32_t statusCode, RequestReferrerPolicy policy, const RequestURL& start, const RequestURL& target) {
    RequestForm form = first;
    if (ChangesToGet(statusCode)) form.data = nullptr;
    if (!HasSameOrigin(start, target)) form.origin.reset();
    if (ProgramWebKitVersion() != WebKitVersion::V610 && previous.IsPost() && !form.IsPost()) form.origin.reset();
    if (form.IsPost() && !form.origin) {
        form.origin = kUniqueOrigin;
        form.isOriginLast = true;
    }
    form.referrer = previous.referrer;
    if (form.referrer) {
        const auto referrer = ReferrerOfRequest(policy, target.url, StringOf(Latin1Text(*form.referrer)));
        if (referrer.impl) form.referrer = BytesOf(referrer);
        else form.referrer.reset();
    }
    return form;
}

std::shared_ptr<const RequestBody> RequestForm::Body() const {
    if (!data) return nullptr;
    const auto formData = _ZN7WebCore8FormData6createEv();
    for (const auto& element : data->elements) {
        if (element.kind == SessionFormElement::Kind::Data) {
            _ZN7WebCore8FormData10appendDataEPKvm(formData.m_ptr, element.data.data(), element.data.size());
        } else if (element.kind == SessionFormElement::Kind::File) {
            AppendFileRange(*formData.m_ptr, FileToSend(element.filePath).impl, element.fileStart, element.fileLength.value_or(kToEndOfFile), element.fileModificationTime);
        }
    }
    RequestBody body;
    for (const auto& element : std::span(formData.m_ptr->elements.buffer, formData.m_ptr->elements.size)) {
        auto& part = body.parts.emplace_back();
        if ((element.index & 0xFF) == kFileElement) part.filePath = Text(WtfAbi::ViewOf(element.storage.file.filename));
        else part.bytes.assign(element.storage.bytes.buffer, element.storage.bytes.buffer + element.storage.bytes.size);
    }
    body.isStream = body.parts.size() > 1 || (ProgramWebKitVersion() == WebKitVersion::V616 && !body.parts.empty());
    if (body.isStream) body.length = _ZNK7WebCore8FormData13lengthInBytesEv(formData.m_ptr);
    return std::make_shared<const RequestBody>(std::move(body));
}

}  // namespace NKWebKit
