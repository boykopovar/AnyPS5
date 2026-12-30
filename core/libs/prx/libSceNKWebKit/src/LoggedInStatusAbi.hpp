// Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/page/LoggedInStatus.h
/*
 * Copyright (C) 2019 Apple Inc. All rights reserved.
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

#include "prx/libSceNKWebKit/src/FastAllocated.hpp"
#include "prx/libSceNKWebKit/src/RegistrableDomainAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfStringAbi.hpp"
#include "prx/libSceNKWebKit/src/WtfTimeTypes.hpp"

#include <cstddef>
#include <cstdint>

namespace NKWebKit::WebCoreAbi {

struct LoggedInStatus : WtfAbi::FastAllocated {
    enum class AuthenticationType : std::uint8_t {
        WebAuthn,
        PasswordManager,
        Unmanaged,
    };

    static constexpr unsigned UsernameMaxLength = 64;

    RegistrableDomain domain;
    WtfAbi::String username;
    std::uint8_t tokenType;
    AuthenticationType authenticationType;
    WTF::WallTime loggedInTime;
    WTF::Seconds timeToLive;
};

static_assert(sizeof(LoggedInStatus) == 40);
static_assert(offsetof(LoggedInStatus, domain) == 0);
static_assert(offsetof(LoggedInStatus, username) == 8);
static_assert(offsetof(LoggedInStatus, tokenType) == 16);
static_assert(offsetof(LoggedInStatus, authenticationType) == 17);
static_assert(offsetof(LoggedInStatus, loggedInTime) == 24);
static_assert(offsetof(LoggedInStatus, timeToLive) == 32);

struct LoggedInStatusException {
    int code;
    WtfAbi::StringImpl* message;
};

struct ExceptionOrLoggedInStatus {
    union {
        LoggedInStatus* status;
        LoggedInStatusException exception;
    };
    bool hasStatus;
};

static_assert(sizeof(ExceptionOrLoggedInStatus) == 24);
static_assert(offsetof(ExceptionOrLoggedInStatus, status) == 0);
static_assert(offsetof(ExceptionOrLoggedInStatus, exception) == 0);
static_assert(offsetof(ExceptionOrLoggedInStatus, hasStatus) == 16);
static_assert(offsetof(LoggedInStatusException, message) == 8);

}  // namespace NKWebKit::WebCoreAbi
