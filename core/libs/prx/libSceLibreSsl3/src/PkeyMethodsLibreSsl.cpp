// Derived from LibreSSL 4.0.0 src/lib/libcrypto/dh/dh_pmeth.c, dsa/dsa_pmeth.c, ec/ecx_methods.c and cmac/cm_pmeth.c: https://github.com/libressl/openbsd/tree/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto
/* $OpenBSD: dh_pmeth.c,v 1.17 2024/08/26 22:00:47 op Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2006.
 */
/* ====================================================================
 * Copyright (c) 2006 The OpenSSL Project.  All rights reserved.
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
/* $OpenBSD: dsa_pmeth.c,v 1.20 2024/08/26 22:00:47 op Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2006.
 */
/* ====================================================================
 * Copyright (c) 2006 The OpenSSL Project.  All rights reserved.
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
/*	$OpenBSD: ecx_methods.c,v 1.14 2024/08/28 07:15:04 tb Exp $ */
/*
 * Copyright (c) 2022 Joel Sing <jsing@openbsd.org>
 *
 * Permission to use, copy, modify, and distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
 * ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
 * ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
 * OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
/* $OpenBSD: cm_pmeth.c,v 1.12 2023/12/28 21:56:12 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2010.
 */
/* ====================================================================
 * Copyright (c) 2010 The OpenSSL Project.  All rights reserved.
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
 */
#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cstdint>

namespace {

constexpr int AnyFunction = 0xfff;
constexpr int DsaLibrary = 10;
constexpr int EcLibrary = 16;
constexpr int DsaInvalidDigestType = 106;
constexpr int EvpOperationNotSupportedForThisKeyType = 150;
constexpr int EcInvalidDigestType = 138;

constexpr std::int32_t FlagAutomaticArgumentLength = 2;
constexpr std::int32_t FlagCustomSignatureContext = 4;

constexpr int ControlDhPrimeLength = LibreSsl3PkeyControlAlgorithm + 1;
constexpr int ControlDhGenerator = LibreSsl3PkeyControlAlgorithm + 2;
constexpr int ControlDsaBits = LibreSsl3PkeyControlAlgorithm + 1;
constexpr int ControlDsaQBits = LibreSsl3PkeyControlAlgorithm + 2;
constexpr int ControlDsaMessageDigest = LibreSsl3PkeyControlAlgorithm + 3;

constexpr int Sha1 = 64;
constexpr int DsaWithSha = 66;
constexpr int Dsa = 116;
constexpr int Sha256 = 672;
constexpr int Sha384 = 673;
constexpr int Sha512 = 674;
constexpr int Sha224 = 675;
constexpr int Sha3With224 = 1031;
constexpr int Sha3With256 = 1032;
constexpr int Sha3With384 = 1033;
constexpr int Sha3With512 = 1034;

struct DhContext {
    int primeLength;
    int generator;
    int useDsa;
    int generationTemporary[2];
};

struct DsaContext {
    int bits;
    int qBits;
    const void* parameterDigest;
    int generationTemporary[2];
    const void* digest;
};

int DigestType(const void* digest) {
    EvpMd value{};
    if (!digest || !GuestCopyIn_nid_no_patch(&value, digest, sizeof(value)))
        GuestFault_nid_no_patch("EVP_PKEY_CTX_ctrl: DSA digest that is null or unreadable");
    return value.type;
}

int APS5_VABI DhInitialize(LibreSsl3PkeyContext* context) {
    auto* state = static_cast<DhContext*>(malloc_nid_postfix(sizeof(DhContext)));
    if (!state) return 0;
    state->primeLength = 1024;
    state->generator = 2;
    state->useDsa = 0;
    context->data = state;
    context->generationInformation = state->generationTemporary;
    context->generationInformationCount = 2;
    return 1;
}

int APS5_VABI DhCopy(LibreSsl3PkeyContext* destination, LibreSsl3PkeyContext* source) {
    if (!DhInitialize(destination)) return 0;
    const auto* from = static_cast<const DhContext*>(source->data);
    auto* to = static_cast<DhContext*>(destination->data);
    to->primeLength = from->primeLength;
    to->generator = from->generator;
    to->useDsa = from->useDsa;
    return 1;
}

void APS5_VABI FreeData(LibreSsl3PkeyContext* context) {
    free_nid_postfix(context->data);
}

int APS5_VABI DhControl(LibreSsl3PkeyContext* context, int type, int first, void*) {
    auto* state = static_cast<DhContext*>(context->data);
    switch (type) {
    case ControlDhPrimeLength:
        if (first < 256) return -2;
        state->primeLength = first;
        return 1;
    case ControlDhGenerator:
        state->generator = first;
        return 1;
    case LibreSsl3PkeyControlPeerKey:
        return 1;
    default:
        return -2;
    }
}

int APS5_VABI DsaInitialize(LibreSsl3PkeyContext* context) {
    auto* state = static_cast<DsaContext*>(malloc_nid_postfix(sizeof(DsaContext)));
    if (!state) return 0;
    state->bits = 1024;
    state->qBits = 160;
    state->parameterDigest = nullptr;
    state->digest = nullptr;
    context->data = state;
    context->generationInformation = state->generationTemporary;
    context->generationInformationCount = 2;
    return 1;
}

int APS5_VABI DsaCopy(LibreSsl3PkeyContext* destination, LibreSsl3PkeyContext* source) {
    if (!DsaInitialize(destination)) return 0;
    const auto* from = static_cast<const DsaContext*>(source->data);
    auto* to = static_cast<DsaContext*>(destination->data);
    to->bits = from->bits;
    to->qBits = from->qBits;
    to->parameterDigest = from->parameterDigest;
    to->digest = from->digest;
    return 1;
}

int APS5_VABI DsaControl(LibreSsl3PkeyContext* context, int type, int first, void* second) {
    auto* state = static_cast<DsaContext*>(context->data);
    switch (type) {
    case ControlDsaBits:
        if (first < 256) return -2;
        state->bits = first;
        return 1;
    case ControlDsaQBits:
        if (first != 160 && first != 224 && first && first != 256) return -2;
        state->qBits = first;
        return 1;
    case ControlDsaMessageDigest:
        switch (DigestType(second)) {
        case Sha1:
        case Sha224:
        case Sha256:
            break;
        default:
            LibreSslPutError_nid_no_patch(DsaLibrary, AnyFunction, DsaInvalidDigestType);
            return 0;
        }
        state->digest = second;
        return 1;
    case LibreSsl3PkeyControlMessageDigest:
        switch (DigestType(second)) {
        case Sha1:
        case Dsa:
        case DsaWithSha:
        case Sha224:
        case Sha256:
        case Sha384:
        case Sha512:
        case Sha3With224:
        case Sha3With256:
        case Sha3With384:
        case Sha3With512:
            break;
        default:
            LibreSslPutError_nid_no_patch(DsaLibrary, AnyFunction, DsaInvalidDigestType);
            return 0;
        }
        state->digest = second;
        return 1;
    case LibreSsl3PkeyControlGetMessageDigest:
        if (!second || !GuestCopyOut_nid_no_patch(second, &state->digest, sizeof(state->digest)))
            GuestFault_nid_no_patch("EVP_PKEY_CTX_ctrl: DSA EVP_PKEY_CTRL_GET_MD output");
        return 1;
    case LibreSsl3PkeyControlDigestInit:
    case LibreSsl3PkeyControlPkcs7Sign:
    case LibreSsl3PkeyControlCmsSign:
        return 1;
    case LibreSsl3PkeyControlPeerKey:
        LibreSslPutError_nid_no_patch(DsaLibrary, AnyFunction, EvpOperationNotSupportedForThisKeyType);
        return -2;
    default:
        return -2;
    }
}

int APS5_VABI X25519Control(LibreSsl3PkeyContext*, int type, int, void*) {
    return type == LibreSsl3PkeyControlPeerKey ? 1 : -2;
}

int APS5_VABI Ed25519Control(LibreSsl3PkeyContext*, int type, int, void* second) {
    switch (type) {
    case LibreSsl3PkeyControlMessageDigest:
        if (second) {
            LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, EcInvalidDigestType);
            return 0;
        }
        return 1;
    case LibreSsl3PkeyControlCmsSign:
    case LibreSsl3PkeyControlDigestInit:
        return 1;
    default:
        return -2;
    }
}

int APS5_VABI CmacInitialize(LibreSsl3PkeyContext* context) {
    context->data = CMAC_CTX_new_nid_postfix();
    if (!context->data) return 0;
    context->generationInformationCount = 0;
    return 1;
}

int APS5_VABI CmacCopy(LibreSsl3PkeyContext*, LibreSsl3PkeyContext*) {
    NotImplemented_nid_no_patch("EVP_PKEY_CTX_dup of a CMAC context");
}

void APS5_VABI CmacClear(LibreSsl3PkeyContext* context) {
    CMAC_CTX_free_nid_postfix(static_cast<LibreSslCmac*>(context->data));
}

int APS5_VABI CmacControl(LibreSsl3PkeyContext*, int, int, void*) {
    NotImplemented_nid_no_patch("EVP_PKEY_CTX_ctrl of a CMAC context");
}

int APS5_VABI ParameterGeneration(LibreSsl3PkeyContext*, LibreSsl3EvpPkey*) {
    NotImplemented_nid_no_patch("EVP_PKEY_paramgen of a DH or DSA key");
}

int APS5_VABI KeyGeneration(LibreSsl3PkeyContext*, LibreSsl3EvpPkey*) {
    NotImplemented_nid_no_patch("EVP_PKEY_keygen of a CMAC, DH, DSA, X25519 or Ed25519 key");
}

int APS5_VABI Derivation(LibreSsl3PkeyContext*, unsigned char*, std::size_t*) {
    NotImplemented_nid_no_patch("EVP_PKEY_derive with a DH or X25519 key");
}

int APS5_VABI DsaSignature(LibreSsl3PkeyContext*, unsigned char*, std::size_t*, const unsigned char*, std::size_t) {
    NotImplemented_nid_no_patch("EVP_PKEY_sign with a DSA key");
}

int APS5_VABI DsaVerification(LibreSsl3PkeyContext*, const unsigned char*, std::size_t, const unsigned char*, std::size_t) {
    NotImplemented_nid_no_patch("EVP_PKEY_verify with a DSA key");
}

int APS5_VABI CmacSignatureContextInitialize(LibreSsl3PkeyContext*, LibreSsl3::DigestContext*) {
    NotImplemented_nid_no_patch("EVP_DigestSignInit with a CMAC key");
}

int APS5_VABI CmacSignatureContext(LibreSsl3PkeyContext*, unsigned char*, std::size_t*, LibreSsl3::DigestContext*) {
    NotImplemented_nid_no_patch("EVP_DigestSignFinal with a CMAC key");
}

int APS5_VABI Ed25519DigestSignature(LibreSsl3::DigestContext*, unsigned char*, std::size_t*, const unsigned char*, std::size_t) {
    NotImplemented_nid_no_patch("EVP_DigestSign with an Ed25519 key");
}

int APS5_VABI Ed25519DigestVerification(LibreSsl3::DigestContext*, const unsigned char*, std::size_t, const unsigned char*, std::size_t) {
    NotImplemented_nid_no_patch("EVP_DigestVerify with an Ed25519 key");
}

const LibreSsl3PkeyMethod DhMethod {
    LibreSsl3PkeyDh, FlagAutomaticArgumentLength, &DhInitialize, &DhCopy, &FreeData, &ParameterGeneration, &KeyGeneration,
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &Derivation, &DhControl, nullptr,
    nullptr, nullptr,
};

const LibreSsl3PkeyMethod DsaMethod {
    LibreSsl3PkeyDsa, FlagAutomaticArgumentLength, &DsaInitialize, &DsaCopy, &FreeData, &ParameterGeneration, &KeyGeneration,
    nullptr, &DsaSignature, nullptr, &DsaVerification, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &DsaControl,
    nullptr, nullptr, nullptr,
};

const LibreSsl3PkeyMethod X25519Method {
    LibreSsl3PkeyX25519, 0, nullptr, nullptr, nullptr, nullptr, &KeyGeneration, nullptr, nullptr, nullptr, nullptr, nullptr,
    nullptr, nullptr, nullptr, nullptr, nullptr, &Derivation, &X25519Control, nullptr, nullptr, nullptr,
};

const LibreSsl3PkeyMethod Ed25519Method {
    LibreSsl3PkeyEd25519, FlagCustomSignatureContext, nullptr, nullptr, nullptr, nullptr, &KeyGeneration, nullptr, nullptr, nullptr,
    nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, &Ed25519Control, nullptr, &Ed25519DigestSignature,
    &Ed25519DigestVerification,
};

const LibreSsl3PkeyMethod CmacMethod {
    LibreSsl3PkeyCmac, FlagCustomSignatureContext, &CmacInitialize, &CmacCopy, &CmacClear, nullptr, &KeyGeneration, nullptr, nullptr,
    nullptr, nullptr, nullptr, &CmacSignatureContextInitialize, &CmacSignatureContext, nullptr, nullptr, nullptr, nullptr,
    &CmacControl, nullptr, nullptr, nullptr,
};

}

const LibreSsl3PkeyMethod* LibreSslOnlyPkeyMethod_nid_no_patch(std::int32_t keyType) {
    if (keyType == LibreSsl3PkeyDh) return &DhMethod;
    if (keyType == LibreSsl3PkeyDsa) return &DsaMethod;
    if (keyType == LibreSsl3PkeyX25519) return &X25519Method;
    if (keyType == LibreSsl3PkeyEd25519) return &Ed25519Method;
    if (keyType == LibreSsl3PkeyCmac) return &CmacMethod;
    return nullptr;
}
