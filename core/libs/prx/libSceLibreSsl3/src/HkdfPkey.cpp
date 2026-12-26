// Derived from LibreSSL 4.0.0 src/lib/libcrypto/kdf/hkdf_evp.c: https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/kdf/hkdf_evp.c
/*	$OpenBSD: hkdf_evp.c,v 1.20 2023/06/26 08:57:17 tb Exp $ */
/* ====================================================================
 * Copyright (c) 2016-2018 The OpenSSL Project.  All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in
 *    the documentation and/or other materials provided with the
 *    distribution.
 *
 * 3. All advertising materials mentioning features or use of this
 *    software must display the following acknowledgment:
 *    "This product includes software developed by the OpenSSL Project
 *    for use in the OpenSSL Toolkit. (http://www.openssl.org/)"
 *
 * 4. The names "OpenSSL Toolkit" and "OpenSSL Project" must not be used to
 *    endorse or promote products derived from this software without
 *    prior written permission. For written permission, please contact
 *    openssl-core@openssl.org.
 *
 * 5. Products derived from this software may not be called "OpenSSL"
 *    nor may "OpenSSL" appear in their names without prior written
 *    permission of the OpenSSL Project.
 *
 * 6. Redistributions of any form whatsoever must retain the following
 *    acknowledgment:
 *    "This product includes software developed by the OpenSSL Project
 *    for use in the OpenSSL Toolkit (http://www.openssl.org/)"
 *
 * THIS SOFTWARE IS PROVIDED BY THE OpenSSL PROJECT ``AS IS'' AND ANY
 * EXPRESSED OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR
 * PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE OpenSSL PROJECT OR
 * ITS CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
 * SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT
 * NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
 * STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED
 * OF THE POSSIBILITY OF SUCH DAMAGE.
 */

#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

constexpr int KdfLibrary = 52;
constexpr int AnyFunction = 0xfff;
constexpr int AllocationFailure = 65;
constexpr int ReasonMissingKey = 104;
constexpr int ReasonMissingMessageDigest = 105;

constexpr int ControlDigest = LibreSsl3PkeyControlAlgorithm + 3;
constexpr int ControlSalt = LibreSsl3PkeyControlAlgorithm + 4;
constexpr int ControlKey = LibreSsl3PkeyControlAlgorithm + 5;
constexpr int ControlInfo = LibreSsl3PkeyControlAlgorithm + 6;
constexpr int ControlMode = LibreSsl3PkeyControlAlgorithm + 7;

constexpr int ModeExtractAndExpand = 0;
constexpr int ModeExtractOnly = 1;
constexpr int ModeExpandOnly = 2;

constexpr std::size_t InfoCapacity = 1024;

struct HkdfState {
    int mode;
    const EvpMd* digest;
    unsigned char* salt;
    std::size_t saltLength;
    unsigned char* key;
    std::size_t keyLength;
    unsigned char info[InfoCapacity];
    std::size_t infoLength;
};

void Cleanse(void* data, std::size_t size) {
    auto* bytes = static_cast<volatile unsigned char*>(data);
    for (std::size_t i = 0; i < size; ++i) bytes[i] = 0;
}

void FreeZero(void* data, std::size_t size) {
    if (!data) return;
    Cleanse(data, size);
    free_nid_postfix(data);
}

HkdfState* StateOf(LibreSsl3PkeyContext* context) {
    return static_cast<HkdfState*>(context->data);
}

unsigned char* CopyFromGuest(const void* source, int length, const char* what) {
    auto* copy = static_cast<unsigned char*>(malloc_nid_postfix(static_cast<std::size_t>(length)));
    if (!copy) return nullptr;
    if (!GuestCopyIn_nid_no_patch(copy, source, static_cast<std::size_t>(length))) {
        free_nid_postfix(copy);
        throw std::invalid_argument(std::string("libSceLibreSsl3 HKDF EVP_PKEY_CTX_ctrl: unreadable ") + what);
    }
    return copy;
}

int APS5_VABI HkdfInitialize(LibreSsl3PkeyContext* context) {
    auto* state = static_cast<HkdfState*>(calloc_nid_postfix(1, sizeof(HkdfState)));
    if (!state) {
        LibreSslPutError_nid_no_patch(KdfLibrary, AnyFunction, AllocationFailure);
        return 0;
    }
    context->data = state;
    return 1;
}

void APS5_VABI HkdfClear(LibreSsl3PkeyContext* context) {
    auto* state = StateOf(context);
    if (!state) return;
    FreeZero(state->salt, state->saltLength);
    FreeZero(state->key, state->keyLength);
    FreeZero(state, sizeof(*state));
    context->data = nullptr;
}

int APS5_VABI HkdfControl(LibreSsl3PkeyContext* context, int type, int first, void* second) {
    auto* state = StateOf(context);
    switch (type) {
    case ControlDigest:
        if (!second) return 0;
        state->digest = static_cast<const EvpMd*>(second);
        return 1;
    case ControlMode:
        state->mode = first;
        return 1;
    case ControlSalt:
        if (first == 0 || !second) return 1;
        if (first < 0) return 0;
        FreeZero(state->salt, state->saltLength);
        state->salt = nullptr;
        state->saltLength = 0;
        state->salt = CopyFromGuest(second, first, "salt");
        if (!state->salt) return 0;
        state->saltLength = static_cast<std::size_t>(first);
        return 1;
    case ControlKey:
        if (first < 0) return 0;
        FreeZero(state->key, state->keyLength);
        state->key = nullptr;
        state->keyLength = 0;
        if (first == 0 || !second) return 0;
        state->key = CopyFromGuest(second, first, "key");
        if (!state->key) return 0;
        state->keyLength = static_cast<std::size_t>(first);
        return 1;
    case ControlInfo:
        if (first == 0 || !second) return 1;
        if (first < 0 || static_cast<std::size_t>(first) > InfoCapacity - state->infoLength) return 0;
        if (!GuestCopyIn_nid_no_patch(state->info + state->infoLength, second, static_cast<std::size_t>(first)))
            throw std::invalid_argument("libSceLibreSsl3 HKDF EVP_PKEY_CTX_ctrl: unreadable info");
        state->infoLength += static_cast<std::size_t>(first);
        return 1;
    default:
        return -2;
    }
}

int APS5_VABI HkdfDeriveInitialize(LibreSsl3PkeyContext* context) {
    auto* state = StateOf(context);
    FreeZero(state->key, state->keyLength);
    FreeZero(state->salt, state->saltLength);
    Cleanse(state, sizeof(*state));
    return 1;
}

int APS5_VABI HkdfDerive(LibreSsl3PkeyContext* context, unsigned char* key, std::size_t* keyLength) {
    auto* state = StateOf(context);
    if (!state->digest) {
        LibreSslPutError_nid_no_patch(KdfLibrary, AnyFunction, ReasonMissingMessageDigest);
        return 0;
    }
    if (!state->key) {
        LibreSslPutError_nid_no_patch(KdfLibrary, AnyFunction, ReasonMissingKey);
        return 0;
    }
    if (!keyLength) throw std::invalid_argument("libSceLibreSsl3 HKDF EVP_PKEY_derive: null key length");
    switch (state->mode) {
    case ModeExtractAndExpand:
        return HKDF_nid_postfix(key, *keyLength, state->digest, state->key, state->keyLength, state->salt,
            state->saltLength, state->info, state->infoLength);
    case ModeExtractOnly:
        if (!key) {
            *keyLength = static_cast<std::size_t>(EVP_MD_size_nid_postfix(state->digest));
            return 1;
        }
        return HkdfExtract_nid_no_patch(key, keyLength, state->digest, state->key, state->keyLength, state->salt,
            state->saltLength);
    case ModeExpandOnly:
        return HkdfExpand_nid_no_patch(key, *keyLength, state->digest, state->key, state->keyLength, state->info,
            state->infoLength);
    default:
        return 0;
    }
}

const LibreSsl3PkeyMethod HkdfMethod {
    LibreSsl3PkeyHkdf,
    0,
    &HkdfInitialize,
    nullptr,
    &HkdfClear,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &HkdfDeriveInitialize,
    &HkdfDerive,
    &HkdfControl,
    nullptr,
    nullptr,
    nullptr,
};

}

const LibreSsl3PkeyMethod* HkdfPkeyMethod_nid_no_patch() {
    return &HkdfMethod;
}
