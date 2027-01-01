// Derived from LibreSSL 4.0.0 src/lib/libcrypto/kdf/tls1_prf.c: https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/kdf/tls1_prf.c
/*	$OpenBSD: tls1_prf.c,v 1.40 2024/07/10 06:53:27 tb Exp $ */
/*
 * Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL project
 * 2016.
 */
/* ====================================================================
 * Copyright (c) 2015 The OpenSSL Project.  All rights reserved.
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
 *    for use in the OpenSSL Toolkit. (http://www.OpenSSL.org/)"
 *
 * 4. The names "OpenSSL Toolkit" and "OpenSSL Project" must not be used to
 *    endorse or promote products derived from this software without
 *    prior written permission. For written permission, please contact
 *    licensing@OpenSSL.org.
 *
 * 5. Products derived from this software may not be called "OpenSSL"
 *    nor may "OpenSSL" appear in their names without prior written
 *    permission of the OpenSSL Project.
 *
 * 6. Redistributions of any form whatsoever must retain the following
 *    acknowledgment:
 *    "This product includes software developed by the OpenSSL Project
 *    for use in the OpenSSL Toolkit (http://www.OpenSSL.org/)"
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
 * ====================================================================
 *
 * This product includes cryptographic software written by Eric Young
 * (eay@cryptsoft.com).  This product includes software written by Tim
 * Hudson (tjh@cryptsoft.com).
 *
 */
#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {

constexpr int KdfLibrary = 52;
constexpr int AnyFunction = 0xfff;
constexpr int AllocationFailure = 65;
constexpr int ReasonMissingMessageDigest = 105;
constexpr int ReasonMissingSeed = 106;
constexpr int ReasonMissingSecret = 107;

constexpr int ControlDigest = LibreSsl3PkeyControlAlgorithm + 0;
constexpr int ControlSecret = LibreSsl3PkeyControlAlgorithm + 1;
constexpr int ControlSeed = LibreSsl3PkeyControlAlgorithm + 2;

constexpr int Md5Sha1Type = 114;
constexpr std::size_t SeedCapacity = 1024;
constexpr std::size_t MaximumDigestSize = 64;

struct Tls1PrfState {
    const EvpMd* digest;
    unsigned char* secret;
    std::size_t secretLength;
    unsigned char seed[SeedCapacity];
    std::size_t seedLength;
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

void PutKdfError(int reason) {
    LibreSslPutError_nid_no_patch(KdfLibrary, AnyFunction, reason);
}

Tls1PrfState* StateOf(LibreSsl3PkeyContext* context) {
    return static_cast<Tls1PrfState*>(context->data);
}

int APS5_VABI Tls1PrfInitialize(LibreSsl3PkeyContext* context) {
    auto* state = static_cast<Tls1PrfState*>(calloc_nid_postfix(1, sizeof(Tls1PrfState)));
    if (!state) {
        PutKdfError(AllocationFailure);
        return 0;
    }
    context->data = state;
    return 1;
}

void APS5_VABI Tls1PrfClear(LibreSsl3PkeyContext* context) {
    auto* state = StateOf(context);
    if (!state) return;
    FreeZero(state->secret, state->secretLength);
    FreeZero(state, sizeof(*state));
    context->data = nullptr;
}

int APS5_VABI Tls1PrfControl(LibreSsl3PkeyContext* context, int type, int first, void* second) {
    auto* state = StateOf(context);
    switch (type) {
    case ControlDigest:
        state->digest = static_cast<const EvpMd*>(second);
        return 1;
    case ControlSecret:
        if (first < 0) return 0;
        FreeZero(state->secret, state->secretLength);
        state->secret = nullptr;
        state->secretLength = 0;
        Cleanse(state->seed, state->seedLength);
        state->seedLength = 0;
        if (first == 0 || !second) return 0;
        state->secret = static_cast<unsigned char*>(calloc_nid_postfix(1, static_cast<std::size_t>(first)));
        if (!state->secret) return 0;
        if (!GuestCopyIn_nid_no_patch(state->secret, second, static_cast<std::size_t>(first))) {
            FreeZero(state->secret, static_cast<std::size_t>(first));
            state->secret = nullptr;
            GuestFault_nid_no_patch("EVP_PKEY_CTX_ctrl: TLS1-PRF secret");
        }
        state->secretLength = static_cast<std::size_t>(first);
        return 1;
    case ControlSeed:
        if (first == 0 || !second) return 1;
        if (first < 0 || static_cast<std::size_t>(first) > SeedCapacity - state->seedLength) return 0;
        if (!GuestCopyIn_nid_no_patch(state->seed + state->seedLength, second, static_cast<std::size_t>(first)))
            GuestFault_nid_no_patch("EVP_PKEY_CTX_ctrl: TLS1-PRF seed");
        state->seedLength += static_cast<std::size_t>(first);
        return 1;
    default:
        return -2;
    }
}

bool Hmac(const EvpMd* digest, const unsigned char* secret, std::size_t secretLength, const std::vector<unsigned char>& data,
          unsigned char* output, std::size_t& outputLength) {
    std::uint32_t length = 0;
    if (!HMAC_nid_postfix(digest, secret, static_cast<int>(secretLength), data.data(), data.size(), output, &length)) return false;
    outputLength = length;
    return true;
}

bool PHash(const EvpMd* digest, const unsigned char* secret, std::size_t secretLength, const unsigned char* seed,
           std::size_t seedLength, unsigned char* output, std::size_t outputLength) {
    const int chunk = EVP_MD_size_nid_postfix(digest);
    if (chunk < 0) return false;
    unsigned char a[MaximumDigestSize];
    std::size_t aLength = 0;
    std::vector<unsigned char> message(seed, seed + seedLength);
    bool ok = Hmac(digest, secret, secretLength, message, a, aLength);
    while (ok) {
        message.assign(a, a + aLength);
        message.insert(message.end(), seed, seed + seedLength);
        unsigned char block[MaximumDigestSize];
        std::size_t blockLength = 0;
        ok = Hmac(digest, secret, secretLength, message, block, blockLength);
        if (!ok) break;
        if (outputLength > static_cast<std::size_t>(chunk)) {
            std::memcpy(output, block, blockLength);
            output += blockLength;
            outputLength -= blockLength;
            message.assign(a, a + aLength);
            ok = Hmac(digest, secret, secretLength, message, a, aLength);
        } else {
            std::memcpy(output, block, outputLength);
            Cleanse(block, sizeof(block));
            break;
        }
        Cleanse(block, sizeof(block));
    }
    Cleanse(a, sizeof(a));
    Cleanse(message.data(), message.size());
    return ok;
}

int APS5_VABI Tls1PrfDerive(LibreSsl3PkeyContext* context, unsigned char* key, std::size_t* keyLength) {
    auto* state = StateOf(context);
    if (!state->digest) {
        PutKdfError(ReasonMissingMessageDigest);
        return 0;
    }
    if (!state->secret) {
        PutKdfError(ReasonMissingSecret);
        return 0;
    }
    if (state->seedLength == 0) {
        PutKdfError(ReasonMissingSeed);
        return 0;
    }
    std::size_t length = 0;
    if (!keyLength || !GuestCopyIn_nid_no_patch(&length, keyLength, sizeof(length))) GuestFault_nid_no_patch("EVP_PKEY_derive: TLS1-PRF key length");
    if (!key && length > 0) GuestFault_nid_no_patch("EVP_PKEY_derive: TLS1-PRF null key");
    std::vector<unsigned char> output(length);
    std::vector<unsigned char> sha1Output;
    struct OutputWipe {
        std::vector<unsigned char>& first;
        std::vector<unsigned char>& second;
        ~OutputWipe() {
            Cleanse(first.data(), first.size());
            Cleanse(second.data(), second.size());
        }
    } outputWipe {output, sha1Output};
    EvpMd digest{};
    if (!GuestCopyIn_nid_no_patch(&digest, state->digest, sizeof(digest))) GuestFault_nid_no_patch("EVP_PKEY_derive: TLS1-PRF digest");
    bool ok = false;
    if (digest.type != Md5Sha1Type) {
        ok = PHash(state->digest, state->secret, state->secretLength, state->seed, state->seedLength, output.data(), length);
    } else {
        const std::size_t half = state->secretLength - state->secretLength / 2;
        sha1Output.resize(length);
        const auto* md5 = static_cast<const EvpMd*>(EVP_get_digestbyname_nid_postfix("MD5"));
        const auto* sha1 = static_cast<const EvpMd*>(EVP_get_digestbyname_nid_postfix("SHA1"));
        ok = PHash(md5, state->secret, half, state->seed, state->seedLength, output.data(), length) &&
             PHash(sha1, state->secret + state->secretLength - half, half, state->seed, state->seedLength, sha1Output.data(), length);
        for (std::size_t i = 0; ok && i < length; ++i) output[i] ^= sha1Output[i];
    }
    if (ok && length > 0 && !GuestCopyOut_nid_no_patch(key, output.data(), length)) GuestFault_nid_no_patch("EVP_PKEY_derive: TLS1-PRF key");
    return ok ? 1 : 0;
}

const LibreSsl3PkeyMethod Tls1PrfMethod {
    LibreSsl3PkeyTls1Prf,
    0,
    &Tls1PrfInitialize,
    nullptr,
    &Tls1PrfClear,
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
    nullptr,
    &Tls1PrfDerive,
    &Tls1PrfControl,
    nullptr,
    nullptr,
    nullptr,
};

}

const LibreSsl3PkeyMethod* Tls1PrfPkeyMethod_nid_no_patch() {
    return &Tls1PrfMethod;
}
