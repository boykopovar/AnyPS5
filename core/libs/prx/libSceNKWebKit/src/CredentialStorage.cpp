/* Derived from https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/network/CredentialStorage.cpp */
/*
 * Copyright (C) 2009 Apple Inc. All Rights Reserved.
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
 * THIS SOFTWARE IS PROVIDED BY APPLE INC. ``AS IS'' AND ANY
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

#include "prx/libc/include/General.hpp"
#include "prx/libSceNKWebKit/include/CredentialStorageExports.hpp"

#include "prx/libSceNKWebKit/src/NetworkLayout.hpp"
#include "prx/libSceNKWebKit/src/NetworkStorageSessionAbi.hpp"

#include <cerrno>
#include <stdexcept>
#include <type_traits>

using NKWebKit::NetworkAbi::CredentialStorage;
using NKWebKit::NetworkAbi::CredentialStorage616;
using NKWebKit::NetworkAbi::CredentialStorageSdk400;
using NKWebKit::NetworkAbi::LegacyCredentialStorage;

namespace {

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

}

extern "C" {

void APS5_VABI _ZN7WebCore17CredentialStorage16clearCredentialsEv(void* self) {
    if (!self) throw std::invalid_argument("null WebCore::CredentialStorage");
    const char* const caller = __func__;
    NKWebKit::NetworkAbi::WithNetworkLayout<LegacyCredentialStorage, CredentialStorageSdk400, CredentialStorage, CredentialStorage616>([&]<typename Layout>(std::type_identity<Layout>) {
        {
            const ErrnoGuard saved;
            if (!GuestWritable_nid_no_patch(self, sizeof(Layout)))
                GuestFault_nid_no_patch(caller);
        }
        auto& storage = *static_cast<Layout*>(self);
        storage.protectionSpaceToCredential.Destroy();
        storage.originsWithCredentials.Destroy();
        storage.pathToDefaultProtectionSpace.Destroy();
    });
}

void** APS5_VABI _ZN7WebCore17CredentialStorage29originsWithSessionCredentialsEv(void** result) {
    if (!result) throw std::invalid_argument("null WebCore::CredentialStorage result");
    void* const nullResult = nullptr;
    const ErrnoGuard saved;
    if (!GuestCopyOut_nid_no_patch(result, &nullResult, sizeof(nullResult)))
        GuestFault_nid_no_patch(__func__);
    return result;
}

}
