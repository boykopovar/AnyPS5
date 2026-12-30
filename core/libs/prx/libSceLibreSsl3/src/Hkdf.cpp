/* $OpenBSD: hkdf.c,v 1.11 2024/03/25 13:09:13 jsing Exp $ */
/*
 * Copyright (c) 2014, Google Inc.
 *
 * Permission to use, copy, modify, and/or distribute this software for any
 * purpose with or without fee is hereby granted, provided that the above
 * copyright notice and this permission notice appear in all copies.
 *
 * THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
 * WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
 * MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY
 * SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
 * WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION
 * OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN
 * CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
 */
#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <stdexcept>

namespace {

constexpr int CryptoLibrary = 15;
constexpr int AnyFunction = 0xfff;
constexpr int CryptoLibraryReason = 15;
constexpr int TooLargeReason = 164;
constexpr std::size_t MaxDigestSize = 64;

void Cleanse(unsigned char* data, std::size_t size) {
    volatile unsigned char* bytes = data;
    for (std::size_t i = 0; i < size; ++i) bytes[i] = 0;
}

struct ScopedCleanse {
    unsigned char* data;
    std::size_t size;

    ~ScopedCleanse() {
        Cleanse(data, size);
    }
};

std::size_t RequireDigestSize(const EvpMd* digest) {
    const int digestLength = EVP_MD_size_nid_postfix(digest);
    if (digestLength <= 0 || static_cast<std::size_t>(digestLength) > MaxDigestSize) {
        throw std::invalid_argument("HKDF: invalid digest size");
    }
    return static_cast<std::size_t>(digestLength);
}

int Extract(std::uint8_t* prk, std::size_t* prkLength, const EvpMd* digest, const std::uint8_t* secret, std::size_t secretLength, const std::uint8_t* salt, std::size_t saltLength) {
    const unsigned char emptyKey[1] {};
    const void* key = salt;
    int keyLength = static_cast<int>(saltLength);
    if (!key) {
        key = emptyKey;
        keyLength = 0;
    }
    std::uint32_t length = 0;
    if (!HMAC_nid_postfix(digest, key, keyLength, secret, secretLength, prk, &length)) {
        LibreSslPutError_nid_no_patch(CryptoLibrary, AnyFunction, CryptoLibraryReason);
        return 0;
    }
    *prkLength = length;
    return 1;
}

int Expand(std::uint8_t* out, std::size_t outLength, const EvpMd* digest, const std::uint8_t* prk, std::size_t prkLength, const std::uint8_t* info, std::size_t infoLength) {
    if (!out && outLength) APS5_INVALID_ARG_EX;
    const std::size_t digestLength = RequireDigestSize(digest);
    unsigned char block[MaxDigestSize];
    int result = 0;
    bool unwritable = false;
    HmacContext hmac;
    HMAC_CTX_init_nid_postfix(&hmac);
    if (HMAC_Init_ex_nid_postfix(&hmac, prk, static_cast<int>(prkLength), digest, nullptr)) {
        std::size_t remaining = outLength;
        std::uint8_t counter = 0;
        result = 1;
        while (remaining > 0) {
            if (++counter == 0) {
                LibreSslPutError_nid_no_patch(CryptoLibrary, AnyFunction, TooLargeReason);
                result = 0;
                break;
            }
            if (!HMAC_Update_nid_postfix(&hmac, info, infoLength) || !HMAC_Update_nid_postfix(&hmac, &counter, 1) || !HMAC_Final_nid_postfix(&hmac, block, nullptr)) {
                result = 0;
                break;
            }
            const std::size_t count = remaining > digestLength ? digestLength : remaining;
            if (!GuestCopyOut_nid_no_patch(out + (outLength - remaining), block, count)) {
                unwritable = true;
                result = 0;
                break;
            }
            remaining -= count;
            if (remaining > 0 && (!HMAC_Init_ex_nid_postfix(&hmac, nullptr, 0, nullptr, nullptr) || !HMAC_Update_nid_postfix(&hmac, block, digestLength))) {
                result = 0;
                break;
            }
        }
    }
    HMAC_CTX_cleanup_nid_postfix(&hmac);
    Cleanse(block, sizeof(block));
    if (unwritable) GuestFault_nid_no_patch("HKDF");
    return result;
}

}

int HkdfExtract_nid_no_patch(std::uint8_t* prk, std::size_t* prkLength, const EvpMd* digest, const std::uint8_t* secret, std::size_t secretLength, const std::uint8_t* salt, std::size_t saltLength) {
    return Extract(prk, prkLength, digest, secret, secretLength, salt, saltLength);
}

int HkdfExpand_nid_no_patch(std::uint8_t* out, std::size_t outLength, const EvpMd* digest, const std::uint8_t* prk, std::size_t prkLength, const std::uint8_t* info, std::size_t infoLength) {
    return Expand(out, outLength, digest, prk, prkLength, info, infoLength);
}

extern "C" {

int APS5_VABI HKDF_nid_postfix(std::uint8_t* outKey, std::size_t outLength, const EvpMd* digest, const std::uint8_t* secret, std::size_t secretLength, const std::uint8_t* salt, std::size_t saltLength, const std::uint8_t* info, std::size_t infoLength) {
    if (digest) RequireDigestSize(digest);
    std::uint8_t prk[MaxDigestSize] {};
    const ScopedCleanse cleansePrk {prk, sizeof(prk)};
    std::size_t prkLength = 0;
    if (!Extract(prk, &prkLength, digest, secret, secretLength, salt, saltLength)) return 0;
    return Expand(outKey, outLength, digest, prk, prkLength, info, infoLength);
}

}
