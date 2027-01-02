/* $OpenBSD: digest.c,v 1.27 2017/01/29 17:49:23 beck Exp $ */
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
 * Copyright (c) 1998-2001 The OpenSSL Project.  All rights reserved.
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
 * ====================================================================
 *
 * This product includes cryptographic software written by Eric Young
 * (eay@cryptsoft.com).  This product includes software written by Tim
 * Hudson (tjh@cryptsoft.com).
 *
 */
/* $OpenBSD: hmac.c,v 1.24 2017/03/03 10:39:07 inoguchi Exp $ */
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

#include "prx/libc/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl/include/Evp.hpp"
#include "prx/libSceLibreSsl/include/PkeyContext.hpp"
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <stdexcept>
#include <string>
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

namespace {
static_assert(sizeof(EvpMd) == 120);
static_assert(offsetof(EvpMd, flags) == 16);
static_assert(offsetof(EvpMd, sign) == 64);
static_assert(offsetof(EvpMd, requiredPkeyType) == 80);
static_assert(offsetof(EvpMd, blockSize) == 100);
static_assert(offsetof(EvpMd, control) == 112);
static_assert(sizeof(EvpMdContext) == 48);
static_assert(offsetof(EvpMdContext, update) == 40);
static_assert(sizeof(HmacContext) == 288);
static_assert(offsetof(HmacContext, keyLength) == 152);
static_assert(offsetof(HmacContext, key) == 156);

constexpr std::uint64_t FlagOneShot = 0x1;
constexpr std::uint64_t FlagCleaned = 0x2;
constexpr std::uint64_t FlagReuse = 0x4;
constexpr std::uint64_t FlagNoInit = 0x100;
constexpr std::size_t MaxDigestSize = 64;
constexpr std::uint64_t PkeyMethodSignature = 0x4;
constexpr std::uint64_t DigestAlgorithmIdAbsent = 0x8;
constexpr std::int32_t PkeyRsa = 6;
constexpr std::int32_t PkeyRsa2 = 19;
constexpr std::int32_t PointerSize = 8;
constexpr int EvpLibrary = 6;
constexpr int AnyFunction = 0xfff;
constexpr int MessageDigestIsNull = 159;
constexpr int MallocFailure = 65;
constexpr int InputNotInitialized = 111;
constexpr int BadBlockLength = 136;
constexpr int BadKeyLength = 137;
constexpr int NoDigestSet = 139;
constexpr int TooLarge = 164;

template <typename T>
void CopyGuestInPreservingErrno(const void* guestAddress, T& hostValue, const char* caller) {
    const bool ok = GuestCopyIn_nid_no_patch(&hostValue, guestAddress, sizeof(T));
    if (!ok) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
}

void RequireGuestWritablePreservingErrno(void* guestAddress, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    bool ok = false;
    {
        const GuestArena::HostWrite write(guestAddress, bytes);
        ok = write.Open() && GuestWritable_nid_no_patch(guestAddress, bytes);
    }
    errno = savedErrno;
    if (!ok) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
}

template <typename T>
void CopyGuestOutPreservingErrno(void* guestAddress, const T& hostValue, const char* caller) {
    const bool ok = GuestCopyOut_nid_no_patch(guestAddress, &hostValue, sizeof(T));
    if (!ok) NotImplementedAt_nid_no_patch(caller, __FILE__, __LINE__);
}

template <typename TData>
TData* DigestData(const EvpMdContext* context, const char* caller) {
    void* data = nullptr;
    CopyGuestInPreservingErrno(reinterpret_cast<const std::byte*>(context) + offsetof(EvpMdContext, mdData), data, caller);
    return static_cast<TData*>(data);
}

int APS5_VABI Md5Init(EvpMdContext* context) {
    return MD5_Init_nid_postfix(DigestData<Md5Context>(context, __func__));
}

int APS5_VABI Md5Update(EvpMdContext* context, const void* data, std::size_t length) {
    return MD5_Update_nid_postfix(DigestData<Md5Context>(context, __func__), data, length);
}

int APS5_VABI Md5Final(EvpMdContext* context, unsigned char* digest) {
    return MD5_Final_nid_postfix(digest, DigestData<Md5Context>(context, __func__));
}

int APS5_VABI Sha256Init(EvpMdContext* context) {
    return SHA256_Init_nid_postfix(DigestData<Sha256Context>(context, __func__));
}

int APS5_VABI Sha256Update(EvpMdContext* context, const void* data, std::size_t length) {
    return SHA256_Update_nid_postfix(DigestData<Sha256Context>(context, __func__), data, length);
}

int APS5_VABI Sha256Final(EvpMdContext* context, unsigned char* digest) {
    return SHA256_Final_nid_postfix(digest, DigestData<Sha256Context>(context, __func__));
}

int APS5_VABI Sha384Init(EvpMdContext* context) {
    return SHA384_Init_nid_postfix(DigestData<Sha512Context>(context, __func__));
}

int APS5_VABI Sha512Init(EvpMdContext* context) {
    return SHA512_Init_nid_postfix(DigestData<Sha512Context>(context, __func__));
}

int APS5_VABI Sha512Update(EvpMdContext* context, const void* data, std::size_t length) {
    return SHA512_Update_nid_postfix(DigestData<Sha512Context>(context, __func__), data, length);
}

int APS5_VABI Sha512Final(EvpMdContext* context, unsigned char* digest) {
    return SHA512_Final_nid_postfix(digest, DigestData<Sha512Context>(context, __func__));
}

constexpr EvpMd Md5 {
    4, 8, 16, 0, Md5Init, Md5Update, Md5Final, nullptr, nullptr, nullptr, nullptr,
    {PkeyRsa, PkeyRsa2, 0, 0, 0}, 64, PointerSize + 92, nullptr,
};

constexpr EvpMd Sha256 {
    672, 668, 32, PkeyMethodSignature | DigestAlgorithmIdAbsent, Sha256Init, Sha256Update, Sha256Final, nullptr, nullptr, nullptr, nullptr,
    {PkeyRsa, PkeyRsa2, 0, 0, 0}, 64, PointerSize + 112, nullptr,
};

constexpr EvpMd Sha384 {
    673, 669, 48, PkeyMethodSignature | DigestAlgorithmIdAbsent, Sha384Init, Sha512Update, Sha512Final, nullptr, nullptr, nullptr, nullptr,
    {PkeyRsa, PkeyRsa2, 0, 0, 0}, 128, PointerSize + 216, nullptr,
};

constexpr EvpMd Sha512 {
    674, 670, 64, PkeyMethodSignature | DigestAlgorithmIdAbsent, Sha512Init, Sha512Update, Sha512Final, nullptr, nullptr, nullptr, nullptr,
    {PkeyRsa, PkeyRsa2, 0, 0, 0}, 128, PointerSize + 216, nullptr,
};

int Fail(int reason) {
    LibreSslPutError_nid_no_patch(EvpLibrary, AnyFunction, reason);
    return 0;
}

template<class TContext> TContext& RequireContext(TContext* context, const char* function) {
    if (!context) GuestFault_nid_no_patch(function);
    return *context;
}

void RequireNoEngineOrKey(const EvpMdContext& context, const char* function) {
    if (context.engine) NotImplemented_nid_no_patch((std::string(function) + ": ENGINE").c_str());
}

void ReleaseData(EvpMdContext& context) {
    if (!context.digest || context.digest->contextSize <= 0 || !context.mdData || (context.flags & FlagReuse)) return;
    std::memset(context.mdData, 0, static_cast<std::size_t>(context.digest->contextSize));
    free_nid_postfix(context.mdData);
    context.mdData = nullptr;
}

template <typename T>
void CopyGuestInFaulting(const void* guestAddress, T& hostValue, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&hostValue, guestAddress, sizeof(T));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
}

template <typename T>
void CopyGuestOutFaulting(void* guestAddress, const T& hostValue, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestCopyOut_nid_no_patch(guestAddress, &hostValue, sizeof(T));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
}

void RequireGuestWritableFaulting(void* guestAddress, std::size_t bytes, const char* caller) {
    const int savedErrno = errno;
    const bool ok = GuestWritable_nid_no_patch(guestAddress, bytes);
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(caller);
}

template <typename TContext, typename TCall>
auto InvokeOnGuestContext(TContext& local, TContext* guest, const char* caller, TCall call) {
    if (!guest) return call(&local);
    CopyGuestOutFaulting(guest, local, caller);
    try {
        if constexpr (std::is_void_v<decltype(call(guest))>) {
            call(guest);
            CopyGuestInFaulting(guest, local, caller);
        } else {
            auto result = call(guest);
            CopyGuestInFaulting(guest, local, caller);
            return result;
        }
    } catch (...) {
        CopyGuestInFaulting(guest, local, caller);
        throw;
    }
}

int CleanupContext(EvpMdContext& context, const char* function, EvpMdContext* guestContext = nullptr) {
    RequireNoEngineOrKey(context, function);
    if (context.digest && context.digest->cleanup && !(context.flags & FlagCleaned))
        InvokeOnGuestContext(context, guestContext, function, [&](EvpMdContext* target) { return context.digest->cleanup(target); });
    ReleaseData(context);
    PkeyContextFree_nid_no_patch(static_cast<PkeyContext*>(context.pkeyContext));
    std::memset(&context, 0, sizeof(context));
    return 1;
}

int DigestInit(EvpMdContext& context, const EvpMd* type, void* engine, const char* function, EvpMdContext* guestContext = nullptr) {
    RequireNoEngineOrKey(context, function);
    if (engine) NotImplemented_nid_no_patch((std::string(function) + ": ENGINE").c_str());
    context.flags &= ~FlagCleaned;
    if (!type) {
        if (!context.digest) return Fail(NoDigestSet);
        throw std::invalid_argument(std::string(function) + ": null digest type for a context that has one");
    }
    if (context.digest != type) {
        ReleaseData(context);
        if (!(context.flags & FlagNoInit) && type->contextSize) {
            if (type->contextSize < 0) throw std::invalid_argument(std::string(function) + ": negative digest context size");
            context.mdData = malloc_nid_postfix(static_cast<std::size_t>(type->contextSize));
            if (!context.mdData) {
                PkeyContextFree_nid_no_patch(static_cast<PkeyContext*>(context.pkeyContext));
                context.pkeyContext = nullptr;
                context.digest = nullptr;
                context.update = nullptr;
                return Fail(MallocFailure);
            }
            context.update = type->update;
        }
        context.digest = type;
    }
    if (context.flags & FlagNoInit) return 1;
    if (!context.digest->init) throw std::invalid_argument(std::string(function) + ": digest without an init function");
    return InvokeOnGuestContext(context, guestContext, function, [&](EvpMdContext* target) { return context.digest->init(target); });
}

int DigestUpdate(EvpMdContext& context, const void* data, std::size_t length, const char* function, EvpMdContext* guestContext = nullptr) {
    if (!context.update) throw std::invalid_argument(std::string(function) + ": context without an update function");
    return InvokeOnGuestContext(context, guestContext, function, [&](EvpMdContext* target) { return context.update(target, data, length); });
}

int DigestFinal(EvpMdContext& context, unsigned char* digest, std::uint32_t* size, const char* function, bool* cleanupAttempted = nullptr, EvpMdContext* guestContext = nullptr) {
    if (!context.digest) throw std::invalid_argument(std::string(function) + ": context without a digest");
    const auto* type = context.digest;
    if (static_cast<std::size_t>(type->mdSize) > MaxDigestSize) return Fail(TooLarge);
    if (!type->finalize) throw std::invalid_argument(std::string(function) + ": digest without a final function");
    const int result = InvokeOnGuestContext(context, guestContext, function, [&](EvpMdContext* target) { return type->finalize(target, digest); });
    if (size) *size = static_cast<std::uint32_t>(type->mdSize);
    if (type->cleanup) {
        if (cleanupAttempted) *cleanupAttempted = true;
        InvokeOnGuestContext(context, guestContext, function, [&](EvpMdContext* target) { return type->cleanup(target); });
        context.flags |= FlagCleaned;
    }
    if (type->contextSize) {
        if (!context.mdData || type->contextSize < 0) throw std::invalid_argument(std::string(function) + ": context without digest data");
        std::memset(context.mdData, 0, static_cast<std::size_t>(type->contextSize));
    }
    return result;
}

int CopyContext(EvpMdContext& to, const EvpMdContext& from, const char* function, EvpMdContext* guestTo = nullptr, EvpMdContext* guestFrom = nullptr) {
    if (!from.digest) return Fail(InputNotInitialized);
    RequireNoEngineOrKey(from, function);
    if (&to == &from) return 1;
    void* reused = nullptr;
    if (from.mdData && to.digest == from.digest && !(to.flags & FlagReuse)) {
        reused = to.mdData;
        to.flags |= FlagReuse;
    }
    CleanupContext(to, function, guestTo);
    std::memcpy(&to, &from, sizeof(to));
    to.mdData = nullptr;
    to.pkeyContext = nullptr;
    to.flags &= ~FlagReuse;
    if (from.mdData && to.digest->contextSize) {
        if (to.digest->contextSize < 0) {
            free_nid_postfix(reused);
            throw std::invalid_argument(std::string(function) + ": negative digest context size");
        }
        const auto size = static_cast<std::size_t>(to.digest->contextSize);
        to.mdData = reused ? reused : malloc_nid_postfix(size);
        if (!to.mdData) {
            to.digest = nullptr;
            to.update = nullptr;
            return Fail(MallocFailure);
        }
        std::memmove(to.mdData, from.mdData, size);
    } else {
        free_nid_postfix(reused);
    }
    to.update = from.update;
    if (from.pkeyContext) {
        to.pkeyContext = PkeyContextDuplicate_nid_no_patch(static_cast<PkeyContext*>(from.pkeyContext));
        if (!to.pkeyContext) {
            CleanupContext(to, function, guestTo);
            return 0;
        }
    }
    if (to.digest->copy) {
        if (!guestTo || !guestFrom) return to.digest->copy(&to, &from);
        CopyGuestOutFaulting(guestTo, to, function);
        CopyGuestOutFaulting(guestFrom, from, function);
        try {
            const int result = to.digest->copy(guestTo, guestFrom);
            CopyGuestInFaulting(guestTo, to, function);
            CopyGuestInFaulting(guestFrom, const_cast<EvpMdContext&>(from), function);
            return result;
        } catch (...) {
            CopyGuestInFaulting(guestTo, to, function);
            CopyGuestInFaulting(guestFrom, const_cast<EvpMdContext&>(from), function);
            throw;
        }
    }
    return 1;
}

void HmacContextInit(HmacContext& context) {
    std::memset(&context.innerContext, 0, sizeof(context.innerContext));
    std::memset(&context.outerContext, 0, sizeof(context.outerContext));
    std::memset(&context.mdContext, 0, sizeof(context.mdContext));
    context.md = nullptr;
}

void HmacContextCleanup(HmacContext& context, const char* function, HmacContext* guestContext = nullptr) {
    CleanupContext(context.innerContext, function, guestContext ? &guestContext->innerContext : nullptr);
    CleanupContext(context.outerContext, function, guestContext ? &guestContext->outerContext : nullptr);
    CleanupContext(context.mdContext, function, guestContext ? &guestContext->mdContext : nullptr);
    std::memset(&context, 0, sizeof(context));
}

std::exception_ptr CleanupLocalDigest(EvpMdContext& context, const char* function) {
    std::exception_ptr failure;
    try {
        RequireNoEngineOrKey(context, function);
        if (context.digest && context.digest->cleanup && !(context.flags & FlagCleaned)) context.digest->cleanup(&context);
    } catch (...) {
        failure = std::current_exception();
    }
    try {
        ReleaseData(context);
    } catch (...) {
        if (!failure) failure = std::current_exception();
    }
    context.mdData = nullptr;
    auto* pkey = static_cast<PkeyContext*>(context.pkeyContext);
    context.pkeyContext = nullptr;
    try {
        PkeyContextFree_nid_no_patch(pkey);
    } catch (...) {
        if (!failure) failure = std::current_exception();
    }
    std::memset(&context, 0, sizeof(context));
    return failure;
}

void CleanupLocalHmac(HmacContext& context, const char* function) {
    auto failure = CleanupLocalDigest(context.innerContext, function);
    const auto outerFailure = CleanupLocalDigest(context.outerContext, function);
    const auto digestFailure = CleanupLocalDigest(context.mdContext, function);
    std::memset(&context, 0, sizeof(context));
    if (!failure) failure = outerFailure;
    if (!failure) failure = digestFailure;
    if (failure) std::rethrow_exception(failure);
}

int HmacInit(HmacContext& context, const void* key, int length, const EvpMd* md, void* engine, const char* function, bool* cleanupAttempted = nullptr, HmacContext* guestContext = nullptr) {
    EvpMdContext* const guestMd = guestContext ? &guestContext->mdContext : nullptr;
    EvpMdContext* const guestInner = guestContext ? &guestContext->innerContext : nullptr;
    EvpMdContext* const guestOuter = guestContext ? &guestContext->outerContext : nullptr;
    if (md && md != context.md && (!key || length < 0)) return 0;
    bool reset = false;
    if (md) {
        reset = true;
        context.md = md;
    } else if (context.md) {
        md = context.md;
    } else {
        return 0;
    }
    if (key) {
        reset = true;
        const int block = md->blockSize;
        if (static_cast<std::size_t>(block) > sizeof(context.key)) return Fail(BadBlockLength);
        if (block < length) {
            if (!DigestInit(context.mdContext, md, engine, function, guestMd)) return 0;
            if (!DigestUpdate(context.mdContext, key, static_cast<std::size_t>(length), function, guestMd)) return 0;
            if (!DigestFinal(context.mdContext, context.key, &context.keyLength, function, cleanupAttempted, guestMd)) return 0;
        } else {
            if (length < 0 || static_cast<std::size_t>(length) > sizeof(context.key)) return Fail(BadKeyLength);
            std::memcpy(context.key, key, static_cast<std::size_t>(length));
            context.keyLength = static_cast<std::uint32_t>(length);
        }
        if (context.keyLength != HmacMaxBlock) std::memset(context.key + context.keyLength, 0, HmacMaxBlock - context.keyLength);
    }
    if (reset) {
        unsigned char pad[HmacMaxBlock];
        const auto block = static_cast<std::size_t>(md->blockSize);
        for (std::size_t i = 0; i < HmacMaxBlock; ++i) pad[i] = 0x36 ^ context.key[i];
        if (!DigestInit(context.innerContext, md, engine, function, guestInner)) return 0;
        if (!DigestUpdate(context.innerContext, pad, block, function, guestInner)) return 0;
        for (std::size_t i = 0; i < HmacMaxBlock; ++i) pad[i] = 0x5c ^ context.key[i];
        if (!DigestInit(context.outerContext, md, engine, function, guestOuter)) return 0;
        if (!DigestUpdate(context.outerContext, pad, block, function, guestOuter)) return 0;
    }
    if (cleanupAttempted) *cleanupAttempted = false;
    return CopyContext(context.mdContext, context.innerContext, function, guestMd, guestInner) ? 1 : 0;
}

int HmacUpdate(HmacContext& context, const unsigned char* data, std::size_t length, const char* function, HmacContext* guestContext = nullptr) {
    if (!context.md) return 0;
    return DigestUpdate(context.mdContext, data, length, function, guestContext ? &guestContext->mdContext : nullptr);
}

int HmacFinal(HmacContext& context, unsigned char* digest, std::uint32_t* length, const char* function, bool* cleanupAttempted = nullptr, HmacContext* guestContext = nullptr) {
    if (!context.md) return 0;
    EvpMdContext* const guestMd = guestContext ? &guestContext->mdContext : nullptr;
    unsigned char inner[MaxDigestSize];
    std::uint32_t innerLength = 0;
    if (!DigestFinal(context.mdContext, inner, &innerLength, function, cleanupAttempted, guestMd)) return 0;
    if (cleanupAttempted) *cleanupAttempted = false;
    if (!CopyContext(context.mdContext, context.outerContext, function, guestMd, guestContext ? &guestContext->outerContext : nullptr)) return 0;
    if (!DigestUpdate(context.mdContext, inner, innerLength, function, guestMd)) return 0;
    if (!DigestFinal(context.mdContext, digest, length, function, cleanupAttempted, guestMd)) return 0;
    return 1;
}
}

template <typename TContext, typename TBody>
auto WithGuestContext(TContext* context, const char* caller, TBody body) {
    if (!context) GuestFault_nid_no_patch(caller);
    TContext local {};
    CopyGuestInFaulting(context, local, caller);
    RequireGuestWritableFaulting(context, sizeof(local), caller);
    const auto writeBack = [&] {
        CopyGuestOutFaulting(context, local, caller);
    };
    if constexpr (std::is_void_v<std::invoke_result_t<TBody, TContext&, const char*>>) {
        try {
            body(local, caller);
        } catch (...) {
            writeBack();
            throw;
        }
        writeBack();
    } else {
        try {
            auto result = body(local, caller);
            writeBack();
            return result;
        } catch (...) {
            writeBack();
            throw;
        }
    }
}

extern "C" int CopyContext_nid_no_patch(EvpMdContext& to, const EvpMdContext& from, const char* function) {
    return CopyContext(to, from, function);
}

extern "C" {

const EvpMd* APS5_VABI EVP_md5_nid_postfix(void) {
    return &Md5;
}

const EvpMd* APS5_VABI EVP_sha256_nid_postfix(void) {
    return &Sha256;
}

const EvpMd* APS5_VABI EVP_sha384_nid_postfix(void) {
    return &Sha384;
}

const EvpMd* APS5_VABI EVP_sha512_nid_postfix(void) {
    return &Sha512;
}

int APS5_VABI EVP_MD_size_nid_postfix(const EvpMd* md) {
    if (!md) {
        LibreSslPutError_nid_no_patch(EvpLibrary, AnyFunction, MessageDigestIsNull);
        return -1;
    }
    std::int32_t size = 0;
    CopyGuestInPreservingErrno(reinterpret_cast<const std::byte*>(md) + offsetof(EvpMd, mdSize), size, __func__);
    return size;
}

void APS5_VABI EVP_MD_CTX_init_nid_postfix(EvpMdContext* context) {
    if (!context) GuestFault_nid_no_patch(__func__);
    const EvpMdContext cleared {};
    CopyGuestOutFaulting(context, cleared, __func__);
}

EvpMdContext* APS5_VABI EVP_MD_CTX_create_nid_postfix(void) {
    return static_cast<EvpMdContext*>(calloc_nid_postfix(1, sizeof(EvpMdContext)));
}

int APS5_VABI EVP_MD_CTX_cleanup_nid_postfix(EvpMdContext* context) {
    return WithGuestContext(context, __func__, [context](EvpMdContext& local, const char* function) {
        return CleanupContext(local, function, context);
    });
}

void APS5_VABI EVP_MD_CTX_destroy_nid_postfix(EvpMdContext* context) {
    if (!context) return;
    EvpMdContext local {};
    CopyGuestInPreservingErrno(context, local, __func__);
    RequireGuestWritablePreservingErrno(context, sizeof(local), __func__);
    CleanupContext(local, __func__);
    CopyGuestOutPreservingErrno(context, local, __func__);
    free_nid_postfix(context);
}

int APS5_VABI EVP_DigestInit_ex_nid_postfix(EvpMdContext* context, const EvpMd* type, void* engine) {
    return WithGuestContext(context, __func__, [&](EvpMdContext& local, const char* function) {
        return DigestInit(local, type, engine, function, context);
    });
}

int APS5_VABI EVP_DigestUpdate_nid_postfix(EvpMdContext* context, const void* data, std::size_t length) {
    if (!context) GuestFault_nid_no_patch(__func__);
    EvpMdContext local {};
    CopyGuestInFaulting(context, local, __func__);
    if (!local.update) throw std::invalid_argument(std::string(__func__) + ": context without an update function");
    return local.update(context, data, length);
}

int APS5_VABI EVP_DigestFinal_ex_nid_postfix(EvpMdContext* context, unsigned char* digest, std::uint32_t* size) {
    return WithGuestContext(context, __func__, [&](EvpMdContext& local, const char* function) {
        return DigestFinal(local, digest, size, function, nullptr, context);
    });
}

int APS5_VABI EVP_Digest_nid_postfix(const void* data, std::size_t length, unsigned char* digest, std::uint32_t* size, const EvpMd* type, void* engine) {
    EvpMdContext context {};
    context.flags = FlagOneShot;
    bool cleanupAttempted = false;
    int result;
    try {
        result = DigestInit(context, type, engine, __func__) && DigestUpdate(context, data, length, __func__) && DigestFinal(context, digest, size, __func__, &cleanupAttempted);
    } catch (...) {
        if (cleanupAttempted) context.flags |= FlagCleaned;
        CleanupLocalDigest(context, __func__);
        throw;
    }
    if (const auto failure = CleanupLocalDigest(context, __func__)) std::rethrow_exception(failure);
    return result;
}

void APS5_VABI HMAC_CTX_init_nid_postfix(HmacContext* context) {
    if (!context) GuestFault_nid_no_patch(__func__);
    const EvpMdContext clearedContext {};
    const EvpMd* const clearedMd = nullptr;
    CopyGuestOutFaulting(&context->md, clearedMd, __func__);
    CopyGuestOutFaulting(&context->mdContext, clearedContext, __func__);
    CopyGuestOutFaulting(&context->innerContext, clearedContext, __func__);
    CopyGuestOutFaulting(&context->outerContext, clearedContext, __func__);
}

void APS5_VABI HMAC_CTX_cleanup_nid_postfix(HmacContext* context) {
    WithGuestContext(context, __func__, [context](HmacContext& local, const char* function) {
        HmacContextCleanup(local, function, context);
    });
}

int APS5_VABI HMAC_Init_ex_nid_postfix(HmacContext* context, const void* key, int length, const EvpMd* md, void* engine) {
    return WithGuestContext(context, __func__, [&](HmacContext& local, const char* function) {
        return HmacInit(local, key, length, md, engine, function, nullptr, context);
    });
}

int APS5_VABI HMAC_Init_nid_postfix(HmacContext* context, const void* key, int length, const EvpMd* md) {
    return WithGuestContext(context, __func__, [&](HmacContext& local, const char* function) {
        if (key && md) HmacContextInit(local);
        return HmacInit(local, key, length, md, nullptr, function, nullptr, context);
    });
}

int APS5_VABI HMAC_Update_nid_postfix(HmacContext* context, const unsigned char* data, std::size_t length) {
    return WithGuestContext(context, __func__, [&](HmacContext& local, const char* function) {
        return HmacUpdate(local, data, length, function, context);
    });
}

int APS5_VABI HMAC_Final_nid_postfix(HmacContext* context, unsigned char* digest, std::uint32_t* length) {
    return WithGuestContext(context, __func__, [&](HmacContext& local, const char* function) {
        return HmacFinal(local, digest, length, function, nullptr, context);
    });
}

unsigned char* APS5_VABI HMAC_nid_postfix(const EvpMd* md, const void* key, int keyLength, const unsigned char* data, std::size_t length, unsigned char* digest, std::uint32_t* digestLength) {
    static unsigned char buffer[MaxDigestSize];
    if (!digest) digest = buffer;
    HmacContext context;
    HmacContextInit(context);
    bool cleanupAttempted = false;
    bool ok;
    try {
        ok = HmacInit(context, key, keyLength, md, nullptr, "HMAC_Init_nid_postfix", &cleanupAttempted) && HmacUpdate(context, data, length, __func__) && HmacFinal(context, digest, digestLength, __func__, &cleanupAttempted);
    } catch (...) {
        if (cleanupAttempted) context.mdContext.flags |= FlagCleaned;
        try {
            CleanupLocalHmac(context, __func__);
        } catch (...) {
        }
        throw;
    }
    CleanupLocalHmac(context, __func__);
    return ok ? digest : nullptr;
}

}
