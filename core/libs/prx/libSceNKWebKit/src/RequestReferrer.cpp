// Derived from WebKit/WebKit/Source/WebCore/page/SecurityPolicy.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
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
 * 3.  Neither the name of Google, Inc. ("Google") nor the names of
 *     its contributors may be used to endorse or promote products derived
 *     from this software without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY GOOGLE AND ITS CONTRIBUTORS "AS IS" AND ANY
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

#include "prx/libSceNKWebKit/src/RequestReferrer.hpp"

#include "prx/libSceNKWebKit/include/SecurityOriginExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityOriginFromStringExports.hpp"
#include "prx/libSceNKWebKit/include/SecurityPolicyExports.hpp"
#include "prx/libSceNKWebKit/src/HttpResponse.hpp"
#include "prx/libSceNKWebKit/src/RequestAddress.hpp"

#include <algorithm>
#include <string>
#include <utility>

namespace NKWebKit {

namespace {

bool IsOfWeb(const WtfAbi::String& referrer) {
    if (!referrer.impl) return false;
    const auto text = Latin1Bytes(WtfAbi::ViewOf(referrer.impl));
    const auto scheme = std::string_view(text).substr(0, text.find(':'));
    return scheme.size() < text.size() && (EqualsIgnoringAsciiCase(scheme, "http") || EqualsIgnoringAsciiCase(scheme, "https"));
}

bool IsCrossOrigin(const WtfAbi::URL& target, const WtfAbi::String& referrer) {
    const auto origin = _ZN7WebCore14SecurityOrigin16createFromStringERKN3WTF6StringE(&referrer);
    return !_ZNK7WebCore14SecurityOrigin10canRequestERKN3WTF3URLE(origin.get(), &target);
}

}  // namespace

std::optional<RequestReferrerPolicy> RequestReferrerPolicyOf(std::string_view header) {
    using enum RequestReferrerPolicy;
    constexpr std::pair<std::string_view, RequestReferrerPolicy> kPolicies[] = {
        {"no-referrer", NoReferrer},
        {"unsafe-url", UnsafeUrl},
        {"origin", Origin},
        {"origin-when-cross-origin", OriginWhenCrossOrigin},
        {"same-origin", SameOrigin},
        {"strict-origin", StrictOrigin},
        {"strict-origin-when-cross-origin", StrictOriginWhenCrossOrigin},
        {"no-referrer-when-downgrade", NoReferrerWhenDowngrade},
    };
    std::optional<RequestReferrerPolicy> last;
    while (!header.empty()) {
        const auto end = std::min(header.find(','), header.size());
        const auto token = StripSpace(header.substr(0, end));
        for (const auto& [name, policy] : kPolicies) {
            if (EqualsIgnoringAsciiCase(token, name)) last = policy;
        }
        header.remove_prefix(std::min(end + 1, header.size()));
    }
    return last;
}

WtfAbi::String ReferrerOfRequest(RequestReferrerPolicy policy, const WtfAbi::URL& target, const WtfAbi::String& referrer) {
    using enum RequestReferrerPolicy;
    if (policy == NoReferrer || !IsOfWeb(referrer)) return {};
    if (policy == UnsafeUrl) return referrer;
    if (policy != Origin && _ZN7WebCore14SecurityPolicy18shouldHideReferrerERKN3WTF3URLERKNS1_6StringE(&target, &referrer)) {
        return policy == OriginWhenCrossOrigin ? WebCoreAbi::SecurityPolicyReferrerToOriginString(referrer) : WtfAbi::String();
    }
    if (policy == Origin || policy == StrictOrigin) return WebCoreAbi::SecurityPolicyReferrerToOriginString(referrer);
    if (policy == NoReferrerWhenDowngrade || !IsCrossOrigin(target, referrer)) return referrer;
    return policy == SameOrigin ? WtfAbi::String() : WebCoreAbi::SecurityPolicyReferrerToOriginString(referrer);
}

}  // namespace NKWebKit
