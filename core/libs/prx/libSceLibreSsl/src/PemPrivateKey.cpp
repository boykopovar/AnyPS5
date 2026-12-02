/* Derived from LibreSSL 2.5.4 (openbsd 2e2c612066aa993717528a0249c15c51128d61cb) src/lib/libcrypto/pem/pem_pkey.c
 * (pem_pkey.c,v 1.22), src/lib/libcrypto/asn1/d2i_pr.c (d2i_pr.c,v 1.15), src/lib/libcrypto/asn1/a_d2i_fp.c
 * (a_d2i_fp.c,v 1.16) and src/lib/libcrypto/evp/evp_pkey.c (evp_pkey.c,v 1.19) */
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
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 1999.
 */
/* ====================================================================
 * Copyright (c) 1999-2005 The OpenSSL Project.  All rights reserved.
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
#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Bio.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/General.hpp"
#include <algorithm>
#include <climits>
#include <cstring>
#include <iterator>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>
#include "PemReadBio.hpp"

namespace {

constexpr int RsaLibrary = 4;
constexpr int EvpLibrary = 6;
constexpr int Asn1Library = 13;
constexpr int BioLibrary = 32;
constexpr int FunctionUnknown = 0xfff;
constexpr int ReasonMallocFailure = 65;
constexpr int ReasonUnsupportedPrivateKeyAlgorithm = 118;
constexpr int BioUninitialized = 120;
constexpr int BioUnsupportedMethod = 121;
constexpr int ReasonHeaderTooLong = 123;
constexpr int ReasonNotEnoughData = 142;
constexpr int ReasonPrivateKeyDecodeError = 145;
constexpr int ReasonTooLong = 155;
constexpr int ReasonUnsupportedAlgorithm = 156;
constexpr int ReasonUnknownPublicKeyType = 163;
constexpr int ReasonUnsupportedPublicKeyType = 167;
constexpr int BioCallbackRead = 0x02;
constexpr int BioCallbackReturn = 0x80;
constexpr int KeyRsa = 6;
constexpr int KeyRsaAlias = 19;
constexpr int KeyDsa = 116;
constexpr int KeyEc = 408;
constexpr int OctetString = 4;
constexpr int Sequence = 16;
constexpr int OtherKeyMethods[] {28, 66, 67, 70, 113, 116, 408, 811, 815, 855, 894, 946, 947};

struct PkeyGuard {
    void* pkey;
    ~PkeyGuard() { EVP_PKEY_free_nid_postfix(pkey); }
    void* Release() {
        void* const result = pkey;
        pkey = nullptr;
        return result;
    }
};

bool IsOtherKeyMethod(int algorithm) {
    return std::find(std::begin(OtherKeyMethods), std::end(OtherKeyMethods), algorithm) != std::end(OtherKeyMethods);
}

void PutError(int library, int reason) {
    LibreSslPutError_nid_no_patch(library, FunctionUnknown, reason, __FILE__, __LINE__);
}

bool DecodeOldRsaKey(void* pkey, const unsigned char** input, long length, const char* function) {
    auto* rsa = LibreSsl::DecodeRsaPrivateKey(input, length, function);
    if (!rsa) {
        PutError(RsaLibrary, RsaLibrary);
        return false;
    }
    EVP_PKEY_set1_RSA_nid_postfix(pkey, rsa);
    RSA_free_nid_postfix(rsa);
    return true;
}

void* Pkcs8ToKey(const LibreSsl::Pkcs8Key& info, const char* function) {
    if (info.keyType != OctetString && info.keyType != Sequence) return nullptr;
    const bool rsa = info.algorithm == KeyRsa || info.algorithm == KeyRsaAlias;
    if (!rsa && IsOtherKeyMethod(info.algorithm))
        NotImplemented_nid_no_patch((std::string(function) + ": a PKCS#8 key of type " + std::to_string(info.algorithm)).c_str());
    PkeyGuard guard{EVP_PKEY_new_nid_postfix()};
    if (!guard.pkey) {
        PutError(EvpLibrary, ReasonMallocFailure);
        return nullptr;
    }
    if (!rsa) {
        PutError(EvpLibrary, ReasonUnsupportedAlgorithm);
        PutError(EvpLibrary, ReasonUnsupportedPrivateKeyAlgorithm);
        return nullptr;
    }
    EVP_PKEY_set1_RSA_nid_postfix(guard.pkey, nullptr);
    const unsigned char* key = info.key;
    if (!DecodeOldRsaKey(guard.pkey, &key, info.keyLength, function)) {
        PutError(EvpLibrary, ReasonPrivateKeyDecodeError);
        return nullptr;
    }
    return guard.Release();
}

void* ReadGuestKeySlot(void** slot, const char* function) {
    void* value = nullptr;
    if (!GuestCopyIn_nid_no_patch(&value, slot, sizeof(value))) NotImplemented_nid_no_patch(function);
    return value;
}

void WriteGuestKeySlot(void** slot, void* value, const char* function) {
    if (!GuestCopyOut_nid_no_patch(slot, &value, sizeof(value))) NotImplemented_nid_no_patch(function);
}

void* DecodeRsaIntoPkey(void* pkey, const unsigned char** input, long length, const char* function, bool& replaced) {
    replaced = false;
    EVP_PKEY_set1_RSA_nid_postfix(pkey, nullptr);
    if (DecodeOldRsaKey(pkey, input, length, function)) return pkey;
    LibreSsl::Pkcs8Key info;
    if (!LibreSsl::DecodePkcs8(input, length, info, function)) return nullptr;
    replaced = true;
    return Pkcs8ToKey(info, function);
}

void* DecodeRsaPrivateKey(void** reuse, const unsigned char** input, long length, const char* function) {
    void* const existing = reuse ? ReadGuestKeySlot(reuse, function) : nullptr;
    PkeyGuard guard{existing ? nullptr : EVP_PKEY_new_nid_postfix()};
    void* const pkey = existing ? existing : guard.pkey;
    if (!pkey) {
        PutError(Asn1Library, EvpLibrary);
        return nullptr;
    }
    bool replaced = false;
    void* const result = DecodeRsaIntoPkey(pkey, input, length, function, replaced);
    if (replaced) {
        PkeyGuard replacement{result};
        if (reuse && !GuestWritable_nid_no_patch(reuse, sizeof(void*))) NotImplemented_nid_no_patch(function);
        if (existing) EVP_PKEY_free_nid_postfix(existing);
        if (reuse) WriteGuestKeySlot(reuse, result, function);
        return replacement.Release();
    }
    if (!result) return nullptr;
    if (reuse) WriteGuestKeySlot(reuse, result, function);
    return existing ? result : guard.Release();
}

int BioReadChunk(LibreSsl::Bio* bio, char* buffer, int size) {
    if (bio == nullptr || bio->method == nullptr || bio->method->read == nullptr) {
        PutError(BioLibrary, BioUnsupportedMethod);
        return -2;
    }
    const auto callback = bio->callback;
    int result = 0;
    if (callback && (result = static_cast<int>(callback(bio, BioCallbackRead, buffer, size, 0, 1))) <= 0) return result;
    if (!bio->initialized) {
        PutError(BioLibrary, BioUninitialized);
        return -2;
    }
    result = bio->method->read(bio, buffer, size);
    if (result > 0) bio->bytesRead += static_cast<std::uint64_t>(result);
    if (callback) result = static_cast<int>(callback(bio, BioCallbackRead | BioCallbackReturn, buffer, size, 0, result));
    return result;
}

bool ReadDerObjectFromBio(LibreSsl::Bio* bio, std::vector<unsigned char>& buffer, std::size_t& derLength, const char* function) {
    constexpr std::size_t Asn1HeaderSize = 8;
    constexpr std::size_t Asn1ChunkInitialSize = 16384;
    ERR_clear_error_nid_postfix();
    std::size_t off = 0;
    std::size_t want = Asn1HeaderSize;
    for (;;) {
        const std::size_t available = buffer.size() - off;
        if (want >= available) {
            want -= available;
            if (want > 0) {
                const std::size_t oldSize = buffer.size();
                buffer.resize(oldSize + want);
                const int count = BioReadChunk(bio, reinterpret_cast<char*>(buffer.data() + oldSize), static_cast<int>(want));
                if (count < 0 && available == 0) {
                    PutError(Asn1Library, ReasonNotEnoughData);
                    return false;
                }
                buffer.resize(oldSize + (count > 0 ? static_cast<std::size_t>(count) : 0));
            }
        }
        const std::size_t currentAvailable = buffer.size() - off;
        if (currentAvailable == 0) {
            PutError(Asn1Library, ReasonHeaderTooLong);
            return false;
        }
        std::size_t headerLength = 0;
        std::int64_t contentLength = 0;
        bool constructed = false;
        bool indefinite = false;
        const LibreSsl::Asn1HeaderStatus status = LibreSsl::ReadAsn1Header(
            buffer.data() + off, static_cast<std::int64_t>(currentAvailable), headerLength, contentLength, constructed, indefinite);
        if (status == LibreSsl::Asn1HeaderStatus::Bad) {
            PutError(Asn1Library, ReasonHeaderTooLong);
            return false;
        }
        if (indefinite) NotImplemented_nid_no_patch((std::string(function) + ": indefinite-length BER").c_str());
        off += headerLength;
        if (contentLength > static_cast<std::int64_t>(buffer.size() - off)) {
            std::size_t remaining = static_cast<std::size_t>(contentLength) - (buffer.size() - off);
            if (remaining > static_cast<std::size_t>(INT_MAX) || buffer.size() + remaining < buffer.size()) {
                PutError(Asn1Library, ReasonTooLong);
                return false;
            }
            std::size_t chunkMax = Asn1ChunkInitialSize;
            while (remaining > 0) {
                std::size_t chunk = std::min(remaining, chunkMax);
                remaining -= chunk;
                while (chunk > 0) {
                    const std::size_t oldSize = buffer.size();
                    buffer.resize(oldSize + chunk);
                    const int count = BioReadChunk(bio, reinterpret_cast<char*>(buffer.data() + oldSize), static_cast<int>(chunk));
                    if (count <= 0) {
                        PutError(Asn1Library, ReasonNotEnoughData);
                        return false;
                    }
                    buffer.resize(oldSize + static_cast<std::size_t>(count));
                    chunk -= static_cast<std::size_t>(count);
                }
                if (chunkMax < static_cast<std::size_t>(INT_MAX) / 2) chunkMax *= 2;
            }
        }
        if (static_cast<std::uint64_t>(off) + static_cast<std::uint64_t>(contentLength) > static_cast<std::uint64_t>(INT_MAX)) {
            PutError(Asn1Library, ReasonTooLong);
            return false;
        }
        off += static_cast<std::size_t>(contentLength);
        break;
    }
    derLength = off;
    return true;
}

}

namespace LibreSsl {

void* DecodePrivateKeyDer(int type, const unsigned char** input, std::int64_t length, const char* function) {
    PkeyGuard guard{EVP_PKEY_new_nid_postfix()};
    if (!guard.pkey) {
        PutError(EvpLibrary, ReasonMallocFailure);
        PutError(Asn1Library, EvpLibrary);
        return nullptr;
    }
    if (type == KeyRsa || type == KeyRsaAlias) {
        if (length > 0 && (!input || !*input)) throw std::invalid_argument(std::string(function) + ": null DER input");
        if (length > std::numeric_limits<long>::max()) NotImplemented_nid_no_patch(function);
        if (length <= 0) {
            PutError(RsaLibrary, RsaLibrary);
            return nullptr;
        }
        if (!GuestReadable_nid_no_patch(*input, static_cast<std::size_t>(length)))
            NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
        bool replaced = false;
        void* const result = DecodeRsaIntoPkey(guard.pkey, input, static_cast<long>(length), function, replaced);
        if (!result) return nullptr;
        return replaced ? result : guard.Release();
    }
    if (IsOtherKeyMethod(type))
        NotImplemented_nid_no_patch((std::string(function) + ": private key DER decoding for type " + std::to_string(type)).c_str());
    PutError(EvpLibrary, ReasonUnsupportedAlgorithm);
    PutError(Asn1Library, ReasonUnknownPublicKeyType);
    return nullptr;
}

void* ReadDerPrivateKeyFromBio(Bio* bio, const char* function) {
    std::vector<unsigned char> buffer;
    std::size_t derLength = 0;
    if (!ReadDerObjectFromBio(bio, buffer, derLength, function)) return nullptr;
    const unsigned char* cursor = buffer.data();
    const long length = static_cast<long>(derLength);
    if (derLength > 0) {
        const int elements = CountTopSequenceElements(cursor, length, function);
        if (elements == 6) return DecodePrivateKeyDer(KeyDsa, &cursor, length, function);
        if (elements == 4) return DecodePrivateKeyDer(KeyEc, &cursor, length, function);
        if (elements == 3) {
            Pkcs8Key info;
            if (!DecodePkcs8(&cursor, length, info, function)) {
                PutError(Asn1Library, ReasonUnsupportedPublicKeyType);
                return nullptr;
            }
            return Pkcs8ToKey(info, function);
        }
    }
    return DecodePrivateKeyDer(KeyRsa, &cursor, length, function);
}

}

extern "C" {

void* APS5_VABI PEM_read_bio_PrivateKey_nid_postfix(LibreSsl::Bio* bio, void** key, LibreSslPemPasswordCallback callback,
                                                     void* userData) {
    static_cast<void>(callback);
    static_cast<void>(userData);
    LibreSsl::PemBuffers record;
    long length = 0;
    if (!LibreSsl::ReadPemBytes(bio, "ANY PRIVATE KEY", record, length, __func__)) return nullptr;
    const char* const name = record.name->data;
    const auto* data = reinterpret_cast<const unsigned char*>(record.data->data);
    void* result = nullptr;
    if (!std::strcmp(name, "PRIVATE KEY")) {
        LibreSsl::Pkcs8Key info;
        if (LibreSsl::DecodePkcs8(&data, length, info, __func__)) {
            result = Pkcs8ToKey(info, __func__);
            if (key) {
                EVP_PKEY_free_nid_postfix(ReadGuestKeySlot(key, __func__));
                WriteGuestKeySlot(key, result, __func__);
            }
        }
    } else if (!std::strcmp(name, "ENCRYPTED PRIVATE KEY")) {
        NotImplemented_nid_no_patch((std::string(__func__) + ": PKCS#8 decryption of ENCRYPTED PRIVATE KEY").c_str());
    } else if (const int prefix = LibreSsl::PemCheckSuffix(name, "PRIVATE KEY"); prefix > 0) {
        const int type = LibreSsl::OldPrivateKeyType(name, prefix);
        if (type == KeyRsa) result = DecodeRsaPrivateKey(key, &data, length, __func__);
        else if (type) NotImplemented_nid_no_patch((std::string(__func__) + ": a traditional " + name + " record").c_str());
    }
    if (!result) LibreSsl::PutPemError(Asn1Library);
    return result;
}

}
