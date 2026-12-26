/* $OpenBSD: rsa_lib.c,v 1.50 2024/03/27 01:22:30 tb Exp $ */
/* Copyright (C) 1995-1998 Eric Young (eay@cryptsoft.com)
 * All rights reserved.
 *
 * This package is an SSL implementation written
 * by Eric Young (eay@cryptsoft.com).
 * The implementation was written so as to conform with Netscapes SSL.
 *
 * This library is free for commercial and non-commercial use as long as
 * the following conditions are aheared to.  The following conditions
 * apply to all code found in this distribution, be it the RC4, RSA,
 * lhash, DES, etc., code; not just the SSL code.  The SSL documentation
 * included with this distribution is covered by the same copyright terms
 * except that the holder is Tim Hudson (tjh@cryptsoft.com).
 *
 * Copyright remains Eric Young's, and as such any Copyright notices in
 * the code are not to be removed.
 * If this package is used in a product, Eric Young should be given attribution
 * as the author of the parts of the library used.
 * This can be in the form of a textual message at program startup or
 * in documentation (online or textual) provided with the package.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *    "This product includes cryptographic software written by
 *     Eric Young (eay@cryptsoft.com)"
 *    The word 'cryptographic' can be left out if the rouines from the library
 *    being used are not cryptographic related :-).
 * 4. If you include any Windows specific code (or a derivative thereof) from
 *    the apps directory (application code) you must include an acknowledgement:
 *    "This product includes software written by Tim Hudson (tjh@cryptsoft.com)"
 *
 * THIS SOFTWARE IS PROVIDED BY ERIC YOUNG ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 * The licence and distribution terms for any publically available version or
 * derivative of this code cannot be changed.  i.e. this code cannot simply be
 * copied and put under another distribution licence
 * [including the GNU Public Licence.]
 */
/* $OpenBSD: p_lib.c,v 1.61 2024/08/22 12:24:24 tb Exp $ */
/* Copyright (C) 1995-1998 Eric Young (eay@cryptsoft.com)
 * All rights reserved.
 *
 * This package is an SSL implementation written
 * by Eric Young (eay@cryptsoft.com).
 * The implementation was written so as to conform with Netscapes SSL.
 *
 * This library is free for commercial and non-commercial use as long as
 * the following conditions are aheared to.  The following conditions
 * apply to all code found in this distribution, be it the RC4, RSA,
 * lhash, DES, etc., code; not just the SSL code.  The SSL documentation
 * included with this distribution is covered by the same copyright terms
 * except that the holder is Tim Hudson (tjh@cryptsoft.com).
 *
 * Copyright remains Eric Young's, and as such any Copyright notices in
 * the code are not to be removed.
 * If this package is used in a product, Eric Young should be given attribution
 * as the author of the parts of the library used.
 * This can be in the form of a textual message at program startup or
 * in documentation (online or textual) provided with the package.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 * 1. Redistributions of source code must retain the copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. All advertising materials mentioning features or use of this software
 *    must display the following acknowledgement:
 *    "This product includes cryptographic software written by
 *     Eric Young (eay@cryptsoft.com)"
 *    The word 'cryptographic' can be left out if the rouines from the library
 *    being used are not cryptographic related :-).
 * 4. If you include any Windows specific code (or a derivative thereof) from
 *    the apps directory (application code) you must include an acknowledgement:
 *    "This product includes software written by Tim Hudson (tjh@cryptsoft.com)"
 *
 * THIS SOFTWARE IS PROVIDED BY ERIC YOUNG ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHOR OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 *
 * The licence and distribution terms for any publically available version or
 * derivative of this code cannot be changed.  i.e. this code cannot simply be
 * copied and put under another distribution licence
 * [including the GNU Public Licence.]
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
 */

#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Key.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libSceLibreSsl3/include/Reference.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libc/include/GuestPtr.hpp"

#include <cerrno>
#include <stdexcept>
#include <utility>

namespace {

using PkeyBitsFunction = int (APS5_VABI *)(const LibreSsl3EvpPkey*);
constexpr std::size_t PkeyBitsOffset = 104;
constexpr int EvpLibrary = 6;
constexpr int AnyFunction = 0xfff;
constexpr int ExpectingAnEcKey = 142;

static_assert(sizeof(PkeyBitsFunction) == 8);
static_assert(offsetof(LibreSsl3EvpPkey, method) == 8);

template <typename T>
bool CopyGuestInPreservingErrno(T& destination, const T* source) {
    return GuestPtr<const T>(source).CopyIn(destination);
}

template <typename T>
bool CopyGuestOutPreservingErrno(T* destination, const T& value) {
    return GuestPtr<T>(destination).CopyOut(value);
}

struct SavedErrno {
    int value = errno;
    ~SavedErrno() { errno = value; }
};

template <typename T>
int RetainGuest(T* object, const char* function) {
    std::int32_t* const references = &object->references;
    std::int32_t current{};
    if (!CopyGuestInPreservingErrno(current, references))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    SavedErrno savedErrno;
    const GuestArena::HostWrite write(references, sizeof(current));
    if (!write.Open() || !GuestWritable_nid_no_patch(references, sizeof(current)))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return Retain_nid_no_patch(*references);
}

template <std::size_t N>
void CopyRsaOutputs(const LibreSsl3Rsa* rsa, const char* function, const char* nullMessage,
    const std::pair<const void**, void* LibreSsl3Rsa::*> (&fields)[N]) {
    bool anyOutput = false;
    for (const auto& entry : fields) {
        if (entry.first != nullptr) {
            anyOutput = true;
            break;
        }
    }
    if (!rsa && anyOutput)
        throw std::invalid_argument(nullMessage);
    if (!anyOutput)
        return;
    LibreSsl3Rsa guestRsa{};
    if (!CopyGuestInPreservingErrno(guestRsa, rsa))
        GuestFault_nid_no_patch(function);
    const void* previous[N]{};
    bool written[N]{};
    for (std::size_t i = 0; i < N; ++i) {
        const void** const out = fields[i].first;
        if (!out)
            continue;
        const bool hadPrior = CopyGuestInPreservingErrno(previous[i], out);
        const void* const memberValue = guestRsa.*(fields[i].second);
        if (!CopyGuestOutPreservingErrno(out, memberValue)) {
            for (std::size_t j = i; j > 0; --j) {
                if (written[j - 1])
                    CopyGuestOutPreservingErrno(fields[j - 1].first, previous[j - 1]);
            }
            GuestFault_nid_no_patch(function);
        }
        written[i] = hadPrior;
    }
}

} // namespace

extern "C" {

int APS5_VABI EVP_PKEY_bits_nid_postfix(const LibreSsl3EvpPkey* key) {
    if (!key)
        return 0;
    LibreSsl3EvpPkey guestKey{};
    if (!CopyGuestInPreservingErrno(guestKey, key))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (!guestKey.method) {
        if (guestKey.type == 408 && guestKey.key) {
            LibreSsl3EcKey ec{};
            if (!CopyGuestInPreservingErrno(ec, static_cast<const LibreSsl3EcKey*>(guestKey.key)))
                NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
            if (!ec.group) return 0;
            const auto* group = static_cast<const EcGroup*>(ec.group);
            if (!GuestReadable_nid_no_patch(group, sizeof(EcGroup)))
                NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
            return EC_GROUP_order_bits_nid_postfix(group);
        }
        return 0;
    }
    PkeyBitsFunction bits{};
    if (!CopyGuestInPreservingErrno(bits, reinterpret_cast<const PkeyBitsFunction*>(static_cast<const unsigned char*>(guestKey.method) + PkeyBitsOffset)))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    return bits ? bits(key) : 0;
}

int APS5_VABI EVP_PKEY_up_ref_nid_postfix(LibreSsl3EvpPkey* key) {
    if (!key)
        throw std::invalid_argument("EVP_PKEY_up_ref requires a key");
    return RetainGuest(key, __func__);
}

LibreSsl3EcKey* APS5_VABI EVP_PKEY_get0_EC_KEY_nid_postfix(LibreSsl3EvpPkey* key) {
    if (!key)
        throw std::invalid_argument("EVP_PKEY_get0_EC_KEY requires a key");
    LibreSsl3EvpPkey guestKey{};
    if (!CopyGuestInPreservingErrno(guestKey, key))
        NotImplementedAt_nid_no_patch(__func__, __FILE__, __LINE__);
    if (guestKey.type != 408) {
        LibreSslPutError_nid_no_patch(EvpLibrary, AnyFunction, ExpectingAnEcKey);
        return nullptr;
    }
    return static_cast<LibreSsl3EcKey*>(guestKey.key);
}

LibreSsl3EcKey* APS5_VABI EVP_PKEY_get1_EC_KEY_nid_disambig1_nid_postfix(LibreSsl3EvpPkey* key) {
    LibreSsl3EcKey* const ecKey = EVP_PKEY_get0_EC_KEY_nid_postfix(key);
    if (!ecKey)
        return nullptr;
    EC_KEY_up_ref_nid_postfix(ecKey);
    return ecKey;
}

int APS5_VABI EC_KEY_up_ref_nid_postfix(LibreSsl3EcKey* key) {
    if (!key)
        throw std::invalid_argument("EC_KEY_up_ref requires a key");
    return RetainGuest(key, __func__);
}

int APS5_VABI RSA_up_ref_nid_postfix(LibreSsl3Rsa* rsa) {
    if (!rsa)
        throw std::invalid_argument("RSA_up_ref requires a key");
    return RetainGuest(rsa, __func__);
}

int APS5_VABI SSL_CTX_up_ref_nid_postfix(LibreSslCtx* ctx) {
    if (!ctx)
        throw std::invalid_argument("SSL_CTX_up_ref requires a context");
    return RetainGuest(ctx, __func__);
}

int APS5_VABI BIO_up_ref_nid_postfix(LibreSsl::Bio* bio) {
    if (!bio)
        throw std::invalid_argument("BIO_up_ref requires a BIO");
    return RetainGuest(bio, __func__);
}

void APS5_VABI RSA_get0_factors_nid_postfix(const LibreSsl3Rsa* rsa, const void** p, const void** q) {
    const std::pair<const void**, void* LibreSsl3Rsa::*> fields[] = {
        {p, &LibreSsl3Rsa::p},
        {q, &LibreSsl3Rsa::q},
    };
    CopyRsaOutputs(rsa, __func__, "RSA_get0_factors requires a key when outputs are requested", fields);
}

void APS5_VABI RSA_get0_crt_params_nid_postfix(const LibreSsl3Rsa* rsa, const void** dmp1, const void** dmq1, const void** iqmp) {
    const std::pair<const void**, void* LibreSsl3Rsa::*> fields[] = {
        {dmp1, &LibreSsl3Rsa::dmp1},
        {dmq1, &LibreSsl3Rsa::dmq1},
        {iqmp, &LibreSsl3Rsa::iqmp},
    };
    CopyRsaOutputs(rsa, __func__, "RSA_get0_crt_params requires a key when outputs are requested", fields);
}

}
