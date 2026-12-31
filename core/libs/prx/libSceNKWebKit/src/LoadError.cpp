// Derived from WebKit/WebKit/Source/WebKit/Shared/WebErrors.cpp@b71d8cc46d0dada06db3311cf4c56933fd561138
/*
 * Copyright (C) 2010-2016 Apple Inc. All rights reserved.
 * Copyright (C) 2017 Igalia S.L.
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

#include "prx/libSceNKWebKit/src/LoadError.hpp"

namespace NKWebKit {

namespace {

constexpr const char16_t* kWebKitErrorDomain = u"WebKitErrorDomain";
constexpr const char16_t* kCurlErrorDomain = u"CurlErrorDomain";
constexpr std::int32_t kErrorProxyNotFound = 5;
constexpr std::int32_t kErrorHostNotFound = 6;
constexpr std::int32_t kErrorCannotShowURL = 101;
constexpr std::int32_t kErrorInterruptedByPolicyChange = 102;
constexpr std::int32_t kErrorCannotUseRestrictedPort = 103;
constexpr std::int32_t kErrorCancelled = 302;
constexpr std::int32_t kErrorCancelledInServerTrustEvaluation = 1024;

}  // namespace

bool LoadError::ShowsPage() const {
    return domain != kWebKitErrorDomain || (code != kErrorInterruptedByPolicyChange && code != kErrorCancelled);
}

bool LoadError::IsRefusedCertificate() const {
    return domain == kCurlErrorDomain && code == kErrorCancelledInServerTrustEvaluation;
}

LoadError CancelledError() {
    return {kWebKitErrorDomain, kErrorCancelled, u"Load request cancelled", true};
}

LoadError InterruptedForPolicyChangeError() {
    return {kWebKitErrorDomain, kErrorInterruptedByPolicyChange, u"Frame load interrupted", true};
}

LoadError CannotShowURLError() {
    return {kWebKitErrorDomain, kErrorCannotShowURL, u"The URL can\u2019t be shown"};
}

LoadError BlockedError() {
    return {kWebKitErrorDomain, kErrorCannotUseRestrictedPort, u"Not allowed to use restricted network port"};
}

LoadError RefusedCertificateError() {
    return {kCurlErrorDomain, kErrorCancelledInServerTrustEvaluation, u"Canceled From ServerTrustEvaluation"};
}

LoadError RefusedSignInError(bool isOfProxy) {
    if (isOfProxy) return {kCurlErrorDomain, kErrorProxyNotFound, u"Could not resolve proxy name"};
    return {kCurlErrorDomain, kErrorHostNotFound, u"Could not resolve hostname"};
}

}  // namespace NKWebKit
