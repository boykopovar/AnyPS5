// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/DNS.cpp
/*
 * Copyright (C) 2009 Apple Inc. All Rights Reserved.
 * Copyright (C) 2012, 2018 Igalia S.L.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE AND ITS CONTRIBUTORS "AS IS" AND ANY
 * EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL APPLE INC. OR
 * CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
 * EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
 * PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
 * PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY
 * OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
 * (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
 * OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceNKWebKit/include/DNSExports.hpp"
#include "prx/libSceNKWebKit/libSceNKWebKit.hpp"
#include "prx/libSceNKWebKit/src/ProgramWebKitVersion.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <utility>

extern "C" {

void APS5_VABI _ZN7WebCore11prefetchDNSERKN3WTF6StringE(const void*) {
}

void APS5_VABI _ZN7WebCore10resolveDNSERKN3WTF6StringEmONS0_17CompletionHandlerIFvONSt12experimental15fundamentals_v38expectedINS0_6VectorINS_9IPAddressELm0ENS0_15CrashOnOverflowELm16ENS0_10FastMallocEEENS_8DNSErrorEEEEEE(
    const NKWebKit::WtfAbi::String* hostname, std::uint64_t, NKWebKit::NetworkAbi::DNSCompletionHandler* completionHandler) {
    if (!hostname) throw std::invalid_argument("null WTF::String");
    if (!completionHandler) throw std::invalid_argument("null WebCore::DNSCompletionHandler");
    const bool isEmpty = !hostname->impl || !hostname->impl->length;
    if (!isEmpty || NKWebKit::ProgramWebKitVersion() != NKWebKit::WebKitVersion::V616) return;
    if (!completionHandler->callable) throw std::invalid_argument("empty WebCore::DNSCompletionHandler");
    const auto destroy = [](NKWebKit::NetworkAbi::DNSCallable* callable) { callable->vtable->deletingDestructor(callable); };
    const std::unique_ptr<NKWebKit::NetworkAbi::DNSCallable, decltype(destroy)> callable(std::exchange(completionHandler->callable, nullptr));
    NKWebKit::NetworkAbi::DNSAddressesOrError result{};
    result.error = NKWebKit::NetworkAbi::DNSError::CannotResolve;
    callable->vtable->call(callable.get(), &result);
}

void APS5_VABI _ZN7WebCore14stopResolveDNSEm(std::uint64_t) {
}

}
