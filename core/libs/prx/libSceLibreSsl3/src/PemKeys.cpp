/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a) src/lib/libcrypto/pem/pem_lib.c
 * (pem_lib.c,v 1.56), src/lib/libcrypto/pem/pem_pkey.c (pem_pkey.c,v 1.28),
 * src/lib/libcrypto/pem/pem_all.c (pem_all.c,v 1.21), src/lib/libcrypto/pem/pem_oth.c (pem_oth.c,v 1.9),
 * src/lib/libcrypto/pem/pem_pk8.c (pem_pk8.c,v 1.14) and
 * src/lib/libcrypto/evp/evp_encode.c (evp_encode.c,v 1.3) */
/* $OpenBSD: pem_lib.c,v 1.56 2024-02-18 15:44:10 tb Exp $ */
/* $OpenBSD: pem_pkey.c,v 1.28 2023-11-19 15:46:10 tb Exp $ */
/* $OpenBSD: pem_all.c,v 1.21 2023-07-07 13:40:44 beck Exp $ */
/* $OpenBSD: pem_oth.c,v 1.9 2023-07-07 13:40:44 beck Exp $ */
/* $OpenBSD: pem_pk8.c,v 1.14 2023-07-07 13:40:44 beck Exp $ */
/* $OpenBSD: evp_encode.c,v 1.3 2024-04-09 13:52:41 beck Exp $ */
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
 * OR SERVICES; LOSS OF DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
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
 * Copyright (c) 1998-2002 The OpenSSL Project.  All rights reserved.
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

#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Cipher.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libSceLibreSsl3/include/PkeyState.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Bio.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include "prx/libc/include/HostEntropy.hpp"
#include <algorithm>
#include <array>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>
#include <mbedtls/aes.h>
#include <mbedtls/des.h>
#include <mbedtls/md.h>
#include <mbedtls/pkcs5.h>

namespace {

constexpr int EvpLibrary = 6;
constexpr int BufferLibrary = 7;
constexpr int PemLibrary = 9;
constexpr int Asn1Library = 13;
constexpr int BioLibrary = 32;
constexpr int Pkcs12Library = 35;
constexpr int AnyFunction = 0xfff;

constexpr int ErrRBufLib = 7;
constexpr int ErrRAsn1Lib = 13;
constexpr int ErrRMallocFailure = 65;
constexpr int ErrNameTooLong = 63;

constexpr int PemBadBase64Decode = 100;
constexpr int PemBadDecrypt = 101;
constexpr int PemBadEndLine = 102;
constexpr int PemBadIvChars = 103;
constexpr int PemBadPasswordRead = 104;
constexpr int PemNotDekInfo = 105;
constexpr int PemNotEncrypted = 106;
constexpr int PemNotProcType = 107;
constexpr int PemNoStartLine = 108;
constexpr int PemProblemsGettingPassword = 109;
constexpr int PemReadKey = 111;
constexpr int PemShortHeader = 112;
constexpr int PemUnsupportedEncryption = 114;
constexpr int PemErrorConvertingPrivateKey = 115;

constexpr int Asn1NestedError = 58;
constexpr int Asn1LengthMismatch = 62;
constexpr int Asn1BadObjectHeader = 102;
constexpr int Asn1DataIsWrong = 109;
constexpr int Asn1FieldMissing = 121;
constexpr int Asn1NullWrongLength = 144;
constexpr int Asn1SequenceLengthMismatch = 148;
constexpr int Asn1TooLong = 155;
constexpr int Asn1WrongTag = 168;
constexpr int Asn1InvalidObjectEncoding = 216;
constexpr int Asn1ValueTooLarge = 223;
constexpr int Asn1ValueTooSmall = 224;

constexpr int EvpBadDecrypt = 100;
constexpr int EvpUnsupportedCipher = 107;
constexpr int EvpWrongFinalBlockLength = 109;
constexpr int EvpDecodeError = 114;
constexpr int EvpKeygenFailure = 120;
constexpr int EvpUnknownPbeAlgorithm = 121;
constexpr int EvpCipherParameterError = 122;
constexpr int EvpUnsupportedKeyLength = 123;
constexpr int EvpUnsupportedKeyDerivationFunction = 124;
constexpr int EvpUnsupportedPrf = 125;
constexpr int EvpUnsupportedSaltType = 126;
constexpr int EvpNoCipherSet = 131;
constexpr int EvpUnsupportedNumberOfRounds = 135;
constexpr int EvpUnknownDigest = 161;

constexpr int Pkcs12DecodeError = 101;
constexpr int Pkcs12EncryptError = 103;
constexpr int Pkcs12AlgorCipherInitError = 115;
constexpr int Pkcs12CipherFinalError = 116;
constexpr int Pkcs12PbeCryptError = 117;

constexpr int Asn1Boolean = 1;
constexpr int Asn1Integer = 2;
constexpr int Asn1BitString = 3;
constexpr int Asn1OctetString = 4;
constexpr int Asn1Null = 5;
constexpr int Asn1ObjectIdentifier = 6;
constexpr int Asn1Sequence = 16;
constexpr int Asn1Set = 17;
constexpr int Asn1UniversalString = 28;
constexpr int Asn1BmpString = 30;
constexpr unsigned char Asn1ConstructedSequence = Asn1Sequence | 0x20;
constexpr std::size_t MaxWritePasswordLength = 65536;
constexpr std::size_t GuestPageStep = 4096;

constexpr int PbeMd2DesNid = 9;
constexpr int PbeMd5DesNid = 10;
constexpr int DesCbcNid = 31;
constexpr int DesEde3CbcNid = 44;
constexpr int PbeSha1Rc2_64Nid = 68;
constexpr int Pbkdf2Nid = 69;
constexpr int PbeSha1_128Rc4Nid = 144;
constexpr int PbeSha1_40Rc4Nid = 145;
constexpr int PbeSha1ThreeDesNid = 146;
constexpr int PbeSha1TwoDesNid = 147;
constexpr int PbeSha1_128Rc2Nid = 148;
constexpr int PbeSha1_40Rc2Nid = 149;
constexpr int Pbes2Nid = 161;
constexpr int HmacWithSha1Nid = 163;
constexpr int PbeMd2Rc2Nid = 168;
constexpr int PbeMd5Rc2Nid = 169;
constexpr int PbeSha1DesNid = 170;
constexpr int Aes128CbcNid = 419;
constexpr int Aes192CbcNid = 423;
constexpr int Aes256CbcNid = 427;
constexpr int HmacWithMd5Nid = 797;
constexpr int HmacWithSha224Nid = 798;
constexpr int HmacWithSha256Nid = 799;
constexpr int HmacWithSha384Nid = 800;
constexpr int HmacWithSha512Nid = 801;
constexpr int HmacWithSha512_224Nid = 1027;
constexpr int HmacWithSha512_256Nid = 1028;
constexpr int HmacSha3_224Nid = 1035;
constexpr int HmacSha3_256Nid = 1036;
constexpr int HmacSha3_384Nid = 1037;
constexpr int HmacSha3_512Nid = 1038;
constexpr int DefaultPbkdf2Iterations = 2048;
constexpr std::size_t Pkcs5SaltLength = 8;

constexpr int BioUninitialized = 120;
constexpr int BioUnsupportedMethod = 121;
constexpr int BioCallbackGets = 0x05;
constexpr int BioCallbackReturn = 0x80;

constexpr int RsaType = 6;
constexpr int DsaType = 116;
constexpr int EcType = 408;

constexpr int PemBufferSize = 1024;
constexpr int PemEncodeChunk = PemBufferSize * 5;
constexpr int PemWriteBufferLength = PemBufferSize * 8;
constexpr int EncodeLineBytes = 48;
constexpr int LineCharacterLimit = 254;
constexpr int PemRecordOverhead = 9;

constexpr const char* EncryptedPrivateKeyLabel = "ENCRYPTED PRIVATE KEY";
constexpr const char* Pkcs8InfLabel = "PRIVATE KEY";
constexpr const char* PublicKeyLabel = "PUBLIC KEY";
constexpr const char* AnyPrivateKeyLabel = "ANY PRIVATE KEY";
constexpr const char* PrivateKeySuffix = "PRIVATE KEY";

struct PkeyAmeth {
    const char* pemString;
    int type;
    bool oldPrivDecode;
};

constexpr std::array<PkeyAmeth, 9> PkeyAmeths{{
    {"CMAC", 0, false},
    {"DH", 0, false},
    {"DSA", DsaType, true},
    {"EC", EcType, true},
    {"ED25519", 0, false},
    {"HMAC", 0, false},
    {"RSA", RsaType, true},
    {"RSA-PSS", 0, false},
    {"X25519", 0, false},
}};

constexpr unsigned char Base64Newline = 0xF0;
constexpr unsigned char Base64CarriageReturn = 0xF1;
constexpr unsigned char Base64End = 0xF2;
constexpr unsigned char Base64Whitespace = 0xE0;
constexpr unsigned char Base64Error = 0xFF;

constexpr std::array<unsigned char, 128> AsciiToBinary{
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xE0, 0xF0, 0xFF, 0xFF, 0xF1, 0xFF, 0xFF,
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xE0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x3E, 0xFF, 0xF2, 0xFF, 0x3F,
    0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3A, 0x3B, 0x3C, 0x3D, 0xFF, 0xFF, 0xFF, 0x00, 0xFF, 0xFF,
    0xFF, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E,
    0x0F, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
    0xFF, 0x1A, 0x1B, 0x1C, 0x1D, 0x1E, 0x1F, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25, 0x26, 0x27, 0x28,
    0x29, 0x2A, 0x2B, 0x2C, 0x2D, 0x2E, 0x2F, 0x30, 0x31, 0x32, 0x33, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
};

constexpr const char* BinaryToAscii = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

void PutError(int library, int reason) {
    LibreSslPutError_nid_no_patch(library, AnyFunction, reason);
}

void PutPemError(int reason) {
    PutError(PemLibrary, reason);
}

[[noreturn]] void EncryptedPrivateKeyUnsupported() {
    NotImplemented_nid_no_patch(__func__);
}

[[noreturn]] void OldPrivateKeyDecodeUnsupported() {
    NotImplemented_nid_no_patch(__func__);
}

void ClearBytes(void* data, std::size_t length) {
    auto* const bytes = static_cast<volatile unsigned char*>(data);
    for (std::size_t index = 0; index < length; ++index) bytes[index] = 0;
}

template<typename Container>
struct ClearOnExit {
    Container& bytes;
    ~ClearOnExit() { ClearBytes(bytes.data(), bytes.size()); }
};

template<typename Container>
ClearOnExit(Container&) -> ClearOnExit<Container>;

struct ClearSpanOnExit {
    void* data;
    std::size_t length;
    ~ClearSpanOnExit() { ClearBytes(data, length); }
};

struct MdContextGuard {
    mbedtls_md_context_t context;
    MdContextGuard() { mbedtls_md_init(&context); }
    ~MdContextGuard() { mbedtls_md_free(&context); }
};

enum class CipherKind { Aes, Des3, Des };

struct CipherInfo {
    bool encrypted = false;
    CipherKind kind = CipherKind::Aes;
    std::size_t keyLength = 0;
    std::size_t ivLength = 0;
    std::size_t blockSize = 0;
    std::array<unsigned char, 16> iv{};
};

struct DerivedKey {
    std::array<unsigned char, 32> key{};
    std::array<unsigned char, 16> iv{};
    std::size_t keyLength = 0;
    std::size_t ivLength = 0;
    std::size_t blockSize = 0;
    CipherKind kind = CipherKind::Aes;
};

struct Element {
    int tag = 0;
    int tagClass = 0;
    bool constructed = false;
    bool indefinite = false;
    const unsigned char* content = nullptr;
    long length = 0;
    const unsigned char* end = nullptr;
};

struct Cursor {
    const unsigned char* data = nullptr;
    long length = 0;
};

enum class Field { Present, Absent, Failed };

enum class DecryptResult {
    Success,
    BadDecrypt,
    WrongFinalBlockLength,
    UnknownPbe,
    UnknownDigest,
    NoCipherSet,
    DecodeError,
    NonMinimalDecodeError,
    Pkcs12DecodeError,
    NonMinimalPkcs12DecodeError,
    PbeMissingIteration,
    Pkcs12MissingIteration,
    PbeUnsupportedRounds,
    PbeRoundsTooLarge,
    PbeRoundsTooSmall,
    Pkcs12TooLarge,
    Pkcs12TooSmall,
    UnsupportedKdf,
    UnsupportedCipher,
    UnsupportedPrf,
    UnsupportedSaltType,
    CipherParameterTypeError,
    CipherParameterError,
    KdfParameterWrongTag,
    KdfSequenceLengthMismatch,
    PrfSequenceTooLong,
    PrfAlgorithmTooLong,
    PrfAlgorithmWrongTag,
    PrfMissingOid,
    PrfInvalidOid,
    PrfTrailingData,
    PrfNullLengthError,
    UnsupportedKeyLength,
    UnsupportedKeyLengthTooLarge,
    UnsupportedKeyLengthTooSmall,
};

struct Algorithm {
    const unsigned char* object = nullptr;
    long objectLength = 0;
    bool parameter = false;
    bool nullParameter = false;
    Element parameterElement{};
};

[[noreturn]] void UnsupportedEncoding(const char* function, const char* what) {
    NotImplemented_nid_no_patch((std::string(function) + ": BER " + what).c_str());
}

bool ReadHeader(const unsigned char* start, std::int64_t available, Element& element, bool* tooLong = nullptr) {
    if (tooLong != nullptr) *tooLong = false;
    if (available <= 0) return false;
    const unsigned char* data = start;
    std::int64_t remaining = available;
    const bool constructed = (*data & 0x20) != 0;
    const int tagClass = *data & 0xC0;
    int tag = *data & 0x1F;
    if (tag == 0x1F) {
        ++data;
        if (--remaining == 0) return false;
        long value = 0;
        while (*data & 0x80) {
            value = value << 7 | (*data++ & 0x7F);
            if (--remaining == 0) return false;
            if (value > (INT_MAX >> 7)) return false;
        }
        value = value << 7 | (*data++ & 0x7F);
        tag = static_cast<int>(value);
        if (--remaining == 0) return false;
    } else {
        ++data;
        if (--remaining == 0) return false;
    }
    int lengthBytes = static_cast<int>(remaining);
    if (lengthBytes-- < 1) return false;
    bool indefinite = false;
    unsigned long length = 0;
    if (*data == 0x80) {
        indefinite = true;
        ++data;
    } else {
        unsigned count = *data & 0x7F;
        if (*data++ & 0x80) {
            if (lengthBytes < static_cast<int>(count)) return false;
            while (count && !*data) {
                ++data;
                --count;
            }
            if (count > sizeof(long)) {
                if (tooLong != nullptr) *tooLong = true;
                return false;
            }
            while (count-- > 0) length = length << 8 | *data++;
        } else {
            length = count;
        }
    }
    if (length > static_cast<unsigned long>(LONG_MAX)) {
        if (tooLong != nullptr) *tooLong = true;
        return false;
    }
    if (indefinite && !constructed) return false;
    const long header = static_cast<long>(data - start);
    if (static_cast<long>(length) > available - header) {
        if (tooLong != nullptr) *tooLong = true;
        return false;
    }
    element = {tag, tagClass, constructed, indefinite, data, static_cast<long>(length), data + length};
    return true;
}

Field ReadField(Cursor& cursor, int tag, Element& element) {
    if (!cursor.length) return Field::Absent;
    if (!ReadHeader(cursor.data, cursor.length, element)) return Field::Failed;
    if (tag >= 0 && (element.tag != tag || element.tagClass != 0)) return Field::Failed;
    return Field::Present;
}

void Advance(Cursor& cursor, const Element& element) {
    cursor.length -= static_cast<long>(element.end - cursor.data);
    cursor.data = element.end;
}

bool ValidObject(const Element& element) {
    if (element.length <= 0 || element.length > INT_MAX || (element.content[element.length - 1] & 0x80)) return false;
    for (long index = 0; index < element.length; ++index)
        if (element.content[index] == 0x80 && (!index || !(element.content[index - 1] & 0x80))) return false;
    return true;
}

bool ValidAny(const Element& element, const char* function) {
    if (element.tagClass != 0) {
        if (element.indefinite) UnsupportedEncoding(function, "indefinite-length parameter");
        return true;
    }
    if (element.tag == Asn1Sequence || element.tag == Asn1Set) {
        if (!element.constructed) return false;
        if (element.indefinite) UnsupportedEncoding(function, "indefinite-length parameter");
        return true;
    }
    if (element.constructed) UnsupportedEncoding(function, "constructed parameter");
    switch (element.tag) {
    case Asn1Boolean: return element.length == 1;
    case Asn1BitString: return element.length >= 1;
    case Asn1Null: return element.length == 0;
    case Asn1ObjectIdentifier: return ValidObject(element);
    case Asn1UniversalString: return element.length % 4 == 0;
    case Asn1BmpString: return element.length % 2 == 0;
    default: return true;
    }
}

bool ReadSequence(Cursor& cursor, Element& element, const char* function) {
    if (ReadField(cursor, Asn1Sequence, element) != Field::Present || !element.constructed) return false;
    if (element.indefinite) UnsupportedEncoding(function, "indefinite-length SEQUENCE");
    return true;
}

bool ReadPrimitive(Cursor& cursor, int tag, Element& element, const char* function) {
    if (ReadField(cursor, tag, element) != Field::Present) return false;
    if (element.constructed) UnsupportedEncoding(function, "constructed string");
    Advance(cursor, element);
    return true;
}

bool ReadAlgorithm(Cursor& cursor, Algorithm& algorithm, const char* function) {
    Element sequence;
    if (!ReadSequence(cursor, sequence, function)) return false;
    Advance(cursor, sequence);
    Cursor fields{sequence.content, sequence.length};
    Element object;
    if (!ReadPrimitive(fields, Asn1ObjectIdentifier, object, function) || !ValidObject(object)) return false;
    algorithm = {object.content, object.length, false, false, Element{}};
    if (fields.length) {
        Element parameter;
        if (ReadField(fields, -1, parameter) != Field::Present || !ValidAny(parameter, function)) return false;
        Advance(fields, parameter);
        algorithm.parameter = true;
        algorithm.parameterElement = parameter;
        algorithm.nullParameter = parameter.tagClass == 0 && parameter.tag == Asn1Null;
    }
    return !fields.length;
}

struct IntegerField {
    Field status = Field::Absent;
    bool negative = false;
    bool nonMinimal = false;
    bool tooLarge = false;
    bool tooSmall = false;
    std::uint64_t value = 0;
};

IntegerField ReadIntegerValue(Cursor& cursor) {
    IntegerField field{};
    if (!cursor.length) return field;
    Element integer;
    if (ReadField(cursor, Asn1Integer, integer) != Field::Present || integer.constructed) {
        field.status = Field::Failed;
        return field;
    }
    if (integer.length == 0) {
        field.status = Field::Failed;
        field.nonMinimal = true;
        return field;
    }
    if (integer.length > 1) {
        const unsigned char first = integer.content[0];
        const unsigned char second = integer.content[1];
        if ((first == 0x00 && (second & 0x80) == 0) || (first == 0xff && (second & 0x80) != 0)) {
            field.status = Field::Failed;
            field.nonMinimal = true;
            return field;
        }
    }
    field.negative = (integer.content[0] & 0x80) != 0;
    if (!field.negative) {
        if (integer.length > static_cast<long>(sizeof(std::int64_t))) {
            field.tooLarge = true;
        } else {
            std::uint64_t result = 0;
            for (long index = 0; index < integer.length; ++index)
                result = result * 256 + static_cast<std::uint64_t>(integer.content[index]);
            field.value = result;
        }
    } else if (integer.length > static_cast<long>(sizeof(std::int64_t))) {
        if (integer.length == static_cast<long>(sizeof(std::int64_t)) + 1) {
            bool allZeroTail = true;
            for (long index = 1; index < integer.length; ++index) {
                if (integer.content[index] != 0) {
                    allZeroTail = false;
                    break;
                }
            }
            if (integer.content[0] == 0xff && !allZeroTail) field.tooSmall = true;
            else field.tooLarge = true;
        } else {
            field.tooLarge = true;
        }
    }
    Advance(cursor, integer);
    field.status = Field::Present;
    return field;
}

int AlgorithmNid(const Algorithm& algorithm) {
    const LibreSslAsn1Object object{nullptr, nullptr, 0, static_cast<int>(algorithm.objectLength), algorithm.object, 0};
    return LibreSsl3::ObjectNid(&object);
}

bool SequenceParameter(const Algorithm& algorithm, Cursor& cursor) {
    if (!algorithm.parameter || algorithm.parameterElement.tag != Asn1Sequence || algorithm.parameterElement.tagClass != 0 ||
        !algorithm.parameterElement.constructed || algorithm.parameterElement.indefinite)
        return false;
    cursor = {algorithm.parameterElement.content, algorithm.parameterElement.length};
    return true;
}

bool PrfDigest(int nid, mbedtls_md_type_t& type) {
    switch (nid) {
    case HmacWithMd5Nid: type = MBEDTLS_MD_MD5; return true;
    case HmacWithSha1Nid: type = MBEDTLS_MD_SHA1; return true;
    case HmacWithSha224Nid: type = MBEDTLS_MD_SHA224; return true;
    case HmacWithSha256Nid: type = MBEDTLS_MD_SHA256; return true;
    case HmacWithSha384Nid: type = MBEDTLS_MD_SHA384; return true;
    case HmacWithSha512Nid: type = MBEDTLS_MD_SHA512; return true;
    case HmacWithSha512_224Nid:
    case HmacWithSha512_256Nid:
    case HmacSha3_224Nid:
    case HmacSha3_256Nid:
    case HmacSha3_384Nid:
    case HmacSha3_512Nid:
        EncryptedPrivateKeyUnsupported();
    default: return false;
    }
}

int MdBlockSize(mbedtls_md_type_t type) {
    switch (type) {
    case MBEDTLS_MD_MD5:
    case MBEDTLS_MD_SHA1:
    case MBEDTLS_MD_SHA224:
    case MBEDTLS_MD_SHA256: return 64;
    case MBEDTLS_MD_SHA384:
    case MBEDTLS_MD_SHA512: return 128;
    default: return 0;
    }
}

bool CipherInfoForNid(int nid, CipherKind& kind, std::size_t& keyLength, std::size_t& ivLength) {
    switch (nid) {
    case Aes128CbcNid: kind = CipherKind::Aes; keyLength = 16; ivLength = 16; return true;
    case Aes192CbcNid: kind = CipherKind::Aes; keyLength = 24; ivLength = 16; return true;
    case Aes256CbcNid: kind = CipherKind::Aes; keyLength = 32; ivLength = 16; return true;
    case DesEde3CbcNid: kind = CipherKind::Des3; keyLength = 24; ivLength = 8; return true;
    case DesCbcNid: kind = CipherKind::Des; keyLength = 8; ivLength = 8; return true;
    default: break;
    }
    constexpr std::array<int, 89> UnimplementedCipherNids{
        5, 29, 30, 32, 33, 34, 35, 36, 37, 38, 39, 40, 43, 45, 46, 60, 61, 62, 63, 80,
        91, 92, 93, 94, 97, 98, 108, 109, 110, 111, 166, 418, 420, 421, 422, 424, 425, 426, 428, 429,
        650, 651, 652, 653, 654, 655, 656, 657, 658, 659, 751, 752, 753, 754, 755, 756, 757, 758, 759, 760,
        761, 762, 763, 764, 765, 766, 767, 768, 788, 789, 790, 895, 896, 898, 899, 901, 902, 904, 905, 906,
        913, 914, 937, 967, 973, 974, 975, 976, 979,
    };
    for (int unsupported : UnimplementedCipherNids) {
        if (nid == unsupported) EncryptedPrivateKeyUnsupported();
    }
    return false;
}

bool CipherInfoForName(const std::string& name, CipherInfo& info) {
    if (name == "AES-128-CBC" || name == "AES128") {
        info.kind = CipherKind::Aes;
        info.keyLength = 16;
        info.ivLength = 16;
        info.blockSize = 16;
        return true;
    }
    if (name == "AES-192-CBC" || name == "AES192") {
        info.kind = CipherKind::Aes;
        info.keyLength = 24;
        info.ivLength = 16;
        info.blockSize = 16;
        return true;
    }
    if (name == "AES-256-CBC" || name == "AES256") {
        info.kind = CipherKind::Aes;
        info.keyLength = 32;
        info.ivLength = 16;
        info.blockSize = 16;
        return true;
    }
    if (name == "DES-EDE3-CBC" || name == "DES3") {
        info.kind = CipherKind::Des3;
        info.keyLength = 24;
        info.ivLength = 8;
        info.blockSize = 8;
        return true;
    }
    if (name == "DES-CBC" || name == "DES") {
        info.kind = CipherKind::Des;
        info.keyLength = 8;
        info.ivLength = 8;
        info.blockSize = 8;
        return true;
    }
    constexpr std::array<const char*, 87> UnimplementedNames{{
        "AES-128-CFB", "AES-128-CFB1", "AES-128-CFB8", "AES-128-CTR", "AES-128-ECB", "AES-128-OFB", "AES-128-XTS",
        "AES-192-CFB", "AES-192-CFB1", "AES-192-CFB8", "AES-192-CTR", "AES-192-ECB", "AES-192-OFB",
        "AES-256-CFB", "AES-256-CFB1", "AES-256-CFB8", "AES-256-CTR", "AES-256-ECB", "AES-256-OFB", "AES-256-XTS",
        "BF", "BF-CBC", "BF-CFB", "BF-ECB", "BF-OFB",
        "CAMELLIA-128-CBC", "CAMELLIA-128-CFB", "CAMELLIA-128-CFB1", "CAMELLIA-128-CFB8",
        "CAMELLIA-128-ECB", "CAMELLIA-128-OFB",
        "CAMELLIA-192-CBC", "CAMELLIA-192-CFB", "CAMELLIA-192-CFB1", "CAMELLIA-192-CFB8",
        "CAMELLIA-192-ECB", "CAMELLIA-192-OFB",
        "CAMELLIA-256-CBC", "CAMELLIA-256-CFB", "CAMELLIA-256-CFB1", "CAMELLIA-256-CFB8",
        "CAMELLIA-256-ECB", "CAMELLIA-256-OFB",
        "CAMELLIA128", "CAMELLIA192", "CAMELLIA256",
        "CAST", "CAST5-CBC", "CAST5-CFB", "CAST5-ECB", "CAST5-OFB",
        "DES-CFB", "DES-CFB1", "DES-CFB8", "DES-ECB",
        "DES-EDE", "DES-EDE-CBC", "DES-EDE-CFB", "DES-EDE-OFB",
        "DES-EDE3", "DES-EDE3-CFB", "DES-EDE3-CFB1", "DES-EDE3-CFB8", "DES-EDE3-OFB",
        "DES-OFB", "DESX", "DESX-CBC",
        "IDEA", "IDEA-CBC", "IDEA-CFB", "IDEA-ECB", "IDEA-OFB",
        "RC2", "RC2-40-CBC", "RC2-64-CBC", "RC2-CBC", "RC2-CFB", "RC2-ECB", "RC2-OFB",
        "RC4", "RC4-40",
        "SM4", "SM4-CBC", "SM4-CFB", "SM4-CTR", "SM4-ECB", "SM4-OFB",
    }};
    for (const char* unsupported : UnimplementedNames) {
        if (name == unsupported) EncryptedPrivateKeyUnsupported();
    }
    return false;
}

bool EvpBytesToKeyMd5(const unsigned char* salt, const char* pass, int passlen, std::size_t keyLength,
    unsigned char* key) {
    const auto* info = mbedtls_md_info_from_type(MBEDTLS_MD_MD5);
    if (!info) return false;
    const std::size_t digestLength = mbedtls_md_get_size(info);
    std::array<unsigned char, MBEDTLS_MD_MAX_SIZE> digest{};
    const ClearSpanOnExit clearDigest{digest.data(), digest.size()};
    MdContextGuard context;
    if (mbedtls_md_setup(&context.context, info, 0) != 0) return false;
    std::size_t produced = 0;
    int addDigest = 0;
    while (produced < keyLength) {
        if (mbedtls_md_starts(&context.context) != 0
            || (addDigest++ != 0 && mbedtls_md_update(&context.context, digest.data(), digestLength) != 0)
            || mbedtls_md_update(&context.context, reinterpret_cast<const unsigned char*>(pass),
                   static_cast<std::size_t>(passlen)) != 0
            || (salt != nullptr && mbedtls_md_update(&context.context, salt, Pkcs5SaltLength) != 0)
            || mbedtls_md_finish(&context.context, digest.data()) != 0)
            return false;
        const std::size_t copied = std::min(digestLength, keyLength - produced);
        std::memcpy(key + produced, digest.data(), copied);
        produced += copied;
    }
    return true;
}

bool Pkcs12KeyGenUni(const char* pass, int passlen, const Element& salt, int id, std::uint64_t iterations,
    std::size_t length, unsigned char* out, mbedtls_md_type_t type) {
    const auto* info = mbedtls_md_info_from_type(type);
    if (!info) return false;
    const int blockSize = MdBlockSize(type);
    const std::size_t digestLength = mbedtls_md_get_size(info);
    if (blockSize <= 0 || !digestLength || salt.length < 0 || !iterations || !length) return false;
    std::vector<unsigned char> unicode;
    unicode.reserve((static_cast<std::size_t>(passlen) + 1) * 2);
    for (int index = 0; index < passlen; ++index) {
        unicode.push_back(0);
        unicode.push_back(static_cast<unsigned char>(pass[index]));
    }
    unicode.push_back(0);
    unicode.push_back(0);
    const ClearOnExit unicodeGuard{unicode};
    const std::size_t saltLength = static_cast<std::size_t>(salt.length);
    const std::size_t saltBlocks = static_cast<std::size_t>(blockSize) * ((saltLength + blockSize - 1) / blockSize);
    const std::size_t passLength = unicode.size();
    const std::size_t passBlocks = static_cast<std::size_t>(blockSize) * ((passLength + blockSize - 1) / blockSize);
    std::vector<unsigned char> input(saltBlocks + passBlocks);
    const ClearOnExit inputGuard{input};
    if (saltLength)
        for (std::size_t index = 0; index < saltBlocks; ++index) input[index] = salt.content[index % saltLength];
    for (std::size_t index = 0; index < passBlocks; ++index) input[saltBlocks + index] = unicode[index % passLength];
    std::vector<unsigned char> d(static_cast<std::size_t>(blockSize), static_cast<unsigned char>(id));
    std::vector<unsigned char> digest(digestLength);
    std::vector<unsigned char> block(static_cast<std::size_t>(blockSize));
    std::vector<unsigned char> next(static_cast<std::size_t>(blockSize));
    const ClearOnExit dGuard{d};
    const ClearOnExit digestGuard{digest};
    const ClearOnExit blockGuard{block};
    const ClearOnExit nextGuard{next};
    MdContextGuard contextGuard;
    if (mbedtls_md_setup(&contextGuard.context, info, 0) != 0) return false;
    std::size_t produced = 0;
    while (produced < length) {
        if (mbedtls_md_starts(&contextGuard.context) != 0
            || mbedtls_md_update(&contextGuard.context, d.data(), d.size()) != 0
            || mbedtls_md_update(&contextGuard.context, input.data(), input.size()) != 0
            || mbedtls_md_finish(&contextGuard.context, digest.data()) != 0)
            return false;
        for (std::uint64_t round = 1; round < iterations; ++round) {
            if (mbedtls_md_starts(&contextGuard.context) != 0
                || mbedtls_md_update(&contextGuard.context, digest.data(), digest.size()) != 0
                || mbedtls_md_finish(&contextGuard.context, digest.data()) != 0)
                return false;
        }
        const std::size_t copied = std::min(digestLength, length - produced);
        std::memcpy(out + produced, digest.data(), copied);
        produced += copied;
        if (produced == length) break;
        for (std::size_t index = 0; index < block.size(); ++index) block[index] = digest[index % digestLength];
        std::memcpy(next.data(), block.data(), block.size());
        for (std::size_t index = block.size(); index-- > 0;) {
            if (++next[index] != 0) break;
        }
        for (std::size_t offset = 0; offset < input.size(); offset += block.size()) {
            unsigned carry = 0;
            for (std::size_t index = block.size(); index-- > 0;) {
                const unsigned sum = static_cast<unsigned>(input[offset + index]) + next[index] + carry;
                input[offset + index] = static_cast<unsigned char>(sum);
                carry = sum >> 8;
            }
        }
    }
    return true;
}

bool Pbes1KeyIv(const char* pass, int passlen, const Element& salt, std::uint64_t iterations, mbedtls_md_type_t type,
    unsigned char* key, unsigned char* iv) {
    const auto* info = mbedtls_md_info_from_type(type);
    if (!info) return false;
    const std::size_t digestLength = mbedtls_md_get_size(info);
    if (digestLength < 16 || salt.length < 0 || !iterations) return false;
    std::array<unsigned char, MBEDTLS_MD_MAX_SIZE> digest{};
    const ClearSpanOnExit digestGuard{digest.data(), digest.size()};
    MdContextGuard contextGuard;
    if (mbedtls_md_setup(&contextGuard.context, info, 0) != 0) return false;
    if (mbedtls_md_starts(&contextGuard.context) != 0
        || mbedtls_md_update(&contextGuard.context, reinterpret_cast<const unsigned char*>(pass),
               static_cast<std::size_t>(passlen)) != 0
        || (salt.length && mbedtls_md_update(&contextGuard.context, salt.content, static_cast<std::size_t>(salt.length)) != 0)
        || mbedtls_md_finish(&contextGuard.context, digest.data()) != 0)
        return false;
    for (std::uint64_t round = 1; round < iterations; ++round) {
        if (mbedtls_md_starts(&contextGuard.context) != 0
            || mbedtls_md_update(&contextGuard.context, digest.data(), digestLength) != 0
            || mbedtls_md_finish(&contextGuard.context, digest.data()) != 0)
            return false;
    }
    std::memcpy(key, digest.data(), 8);
    std::memcpy(iv, digest.data() + 8, 8);
    return true;
}

DecryptResult ReadPrfAlgorithm(Cursor& kdfParameters, Algorithm& prf, const char* function) {
    Element sequence{};
    if (ReadField(kdfParameters, -1, sequence) == Field::Failed) return DecryptResult::PrfSequenceTooLong;
    if (sequence.tag != Asn1Sequence || sequence.tagClass != 0 || !sequence.constructed)
        return DecryptResult::KdfParameterWrongTag;
    if (sequence.indefinite) UnsupportedEncoding(function, "indefinite-length SEQUENCE");
    Advance(kdfParameters, sequence);
    Cursor fields{sequence.content, sequence.length};
    if (!fields.length) return DecryptResult::PrfMissingOid;
    Element object{};
    if (!ReadHeader(fields.data, fields.length, object)) return DecryptResult::PrfAlgorithmTooLong;
    if (object.tag != Asn1ObjectIdentifier || object.tagClass != 0) return DecryptResult::PrfAlgorithmWrongTag;
    if (object.constructed) UnsupportedEncoding(function, "constructed string");
    Advance(fields, object);
    if (!ValidObject(object)) return DecryptResult::PrfInvalidOid;
    prf = {object.content, object.length, false, false, Element{}};
    if (fields.length) {
        Element parameter{};
        if (!ReadHeader(fields.data, fields.length, parameter)) return DecryptResult::PrfAlgorithmTooLong;
        if (parameter.tagClass == 0 && parameter.tag == Asn1Null && parameter.length != 0)
            return DecryptResult::PrfNullLengthError;
        if (!ValidAny(parameter, function)) return DecryptResult::DecodeError;
        Advance(fields, parameter);
        prf.parameter = true;
        prf.parameterElement = parameter;
        prf.nullParameter = parameter.tagClass == 0 && parameter.tag == Asn1Null;
    }
    if (fields.length) return DecryptResult::PrfTrailingData;
    return DecryptResult::Success;
}

DecryptResult DerivePbes2(const Algorithm& algorithm, const char* pass, int passlen, DerivedKey& derived) {
    Cursor parameters;
    if (!SequenceParameter(algorithm, parameters)) return DecryptResult::DecodeError;
    Algorithm kdf;
    Algorithm scheme;
    if (!ReadAlgorithm(parameters, kdf, __func__) || !ReadAlgorithm(parameters, scheme, __func__) || parameters.length)
        return DecryptResult::DecodeError;
    if (AlgorithmNid(kdf) != Pbkdf2Nid) return DecryptResult::UnsupportedKdf;
    CipherKind kind;
    std::size_t keyLength = 0;
    std::size_t ivLength = 0;
    if (!CipherInfoForNid(AlgorithmNid(scheme), kind, keyLength, ivLength)) return DecryptResult::UnsupportedCipher;
    if (scheme.parameter) {
        if (scheme.parameterElement.tag != Asn1OctetString || scheme.parameterElement.tagClass != 0)
            return DecryptResult::CipherParameterTypeError;
        if (scheme.parameterElement.constructed) UnsupportedEncoding(__func__, "constructed string");
        if (scheme.parameterElement.length != static_cast<long>(ivLength))
            return DecryptResult::CipherParameterError;
        std::memcpy(derived.iv.data(), scheme.parameterElement.content, ivLength);
    }
    Cursor kdfParameters;
    if (!SequenceParameter(kdf, kdfParameters)) return DecryptResult::DecodeError;
    Element salt;
    if (ReadField(kdfParameters, -1, salt) != Field::Present || !ValidAny(salt, __func__))
        return DecryptResult::DecodeError;
    Advance(kdfParameters, salt);
    const IntegerField iterField = ReadIntegerValue(kdfParameters);
    if (iterField.status != Field::Present)
        return iterField.nonMinimal ? DecryptResult::NonMinimalDecodeError : DecryptResult::DecodeError;
    Element next{};
    const Field nextField = ReadField(kdfParameters, -1, next);
    if (nextField == Field::Failed)
        return kdfParameters.length && *kdfParameters.data == Asn1ConstructedSequence ? DecryptResult::PrfSequenceTooLong
                                                                                      : DecryptResult::DecodeError;
    bool hasDeclaredKeyLength = false;
    IntegerField declaredKeyLengthField{};
    if (nextField == Field::Present && next.tag == Asn1Integer && next.tagClass == 0 && !next.constructed) {
        declaredKeyLengthField = ReadIntegerValue(kdfParameters);
        if (declaredKeyLengthField.status != Field::Present) {
            return declaredKeyLengthField.nonMinimal ? DecryptResult::NonMinimalDecodeError
                                                     : DecryptResult::DecodeError;
        }
        hasDeclaredKeyLength = true;
    }
    bool hasPrf = false;
    Algorithm prf{};
    mbedtls_md_type_t type = MBEDTLS_MD_SHA1;
    if (kdfParameters.length) {
        const DecryptResult prfResult = ReadPrfAlgorithm(kdfParameters, prf, __func__);
        if (prfResult != DecryptResult::Success) return prfResult;
        if (kdfParameters.length) return DecryptResult::KdfSequenceLengthMismatch;
        hasPrf = true;
    }
    if (hasDeclaredKeyLength
        && (declaredKeyLengthField.tooLarge || declaredKeyLengthField.tooSmall || declaredKeyLengthField.negative
            || declaredKeyLengthField.value != keyLength)) {
        if (declaredKeyLengthField.tooLarge) return DecryptResult::UnsupportedKeyLengthTooLarge;
        if (declaredKeyLengthField.tooSmall) return DecryptResult::UnsupportedKeyLengthTooSmall;
        return DecryptResult::UnsupportedKeyLength;
    }
    if (hasPrf && !PrfDigest(AlgorithmNid(prf), type)) return DecryptResult::UnsupportedPrf;
    if (salt.tag != Asn1OctetString || salt.tagClass != 0) return DecryptResult::UnsupportedSaltType;
    if (iterField.tooLarge || iterField.tooSmall || iterField.negative || !iterField.value
        || iterField.value > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
        if (iterField.tooLarge) return DecryptResult::PbeRoundsTooLarge;
        if (iterField.tooSmall) return DecryptResult::PbeRoundsTooSmall;
        return DecryptResult::PbeUnsupportedRounds;
    }
    derived.kind = kind;
    derived.keyLength = keyLength;
    derived.ivLength = ivLength;
    derived.blockSize = kind == CipherKind::Aes ? 16 : 8;
    return mbedtls_pkcs5_pbkdf2_hmac_ext(type, reinterpret_cast<const unsigned char*>(pass),
               static_cast<std::size_t>(passlen), salt.content, static_cast<std::size_t>(salt.length),
               static_cast<unsigned int>(iterField.value), static_cast<std::uint32_t>(keyLength), derived.key.data()) == 0
        ? DecryptResult::Success
        : DecryptResult::BadDecrypt;
}

DecryptResult DerivePbe(const Algorithm& algorithm, const char* pass, int passlen, DerivedKey& derived) {
    const int nid = AlgorithmNid(algorithm);
    if (nid == Pbkdf2Nid) return DecryptResult::NoCipherSet;
    if (nid == PbeMd2DesNid || nid == PbeMd2Rc2Nid) return DecryptResult::UnknownDigest;
    mbedtls_md_type_t type;
    CipherKind kind;
    std::size_t keyLength = 0;
    std::size_t ivLength = 8;
    if (nid == PbeSha1ThreeDesNid) {
        type = MBEDTLS_MD_SHA1;
        kind = CipherKind::Des3;
        keyLength = 24;
    } else if (nid == PbeMd5DesNid || nid == PbeSha1DesNid) {
        type = nid == PbeMd5DesNid ? MBEDTLS_MD_MD5 : MBEDTLS_MD_SHA1;
        kind = CipherKind::Des;
        keyLength = 8;
    } else if (nid == PbeSha1Rc2_64Nid || nid == PbeSha1_128Rc4Nid || nid == PbeSha1_40Rc4Nid
        || nid == PbeSha1TwoDesNid || nid == PbeSha1_128Rc2Nid || nid == PbeSha1_40Rc2Nid || nid == PbeMd5Rc2Nid) {
        EncryptedPrivateKeyUnsupported();
    } else {
        return DecryptResult::UnknownPbe;
    }
    const DecryptResult decodeError =
        kind == CipherKind::Des3 ? DecryptResult::Pkcs12DecodeError : DecryptResult::DecodeError;
    Cursor parameters;
    if (!SequenceParameter(algorithm, parameters)) return decodeError;
    Element salt;
    if (!ReadPrimitive(parameters, Asn1OctetString, salt, __func__)) return decodeError;
    const IntegerField iterField = ReadIntegerValue(parameters);
    if (iterField.status == Field::Absent)
        return kind == CipherKind::Des3 ? DecryptResult::Pkcs12MissingIteration : DecryptResult::PbeMissingIteration;
    if (iterField.status == Field::Failed || parameters.length) {
        if (iterField.nonMinimal)
            return kind == CipherKind::Des3 ? DecryptResult::NonMinimalPkcs12DecodeError : DecryptResult::NonMinimalDecodeError;
        return decodeError;
    }
    if (iterField.tooLarge || iterField.tooSmall || iterField.negative || !iterField.value
        || iterField.value > static_cast<std::uint64_t>(std::numeric_limits<int>::max())) {
        if (iterField.tooLarge)
            return kind == CipherKind::Des3 ? DecryptResult::Pkcs12TooLarge : DecryptResult::PbeRoundsTooLarge;
        if (iterField.tooSmall)
            return kind == CipherKind::Des3 ? DecryptResult::Pkcs12TooSmall : DecryptResult::PbeRoundsTooSmall;
        return kind == CipherKind::Des3 ? DecryptResult::Pkcs12DecodeError : DecryptResult::PbeUnsupportedRounds;
    }
    derived.kind = kind;
    derived.keyLength = keyLength;
    derived.ivLength = ivLength;
    derived.blockSize = 8;
    if (kind == CipherKind::Des3)
        return (Pkcs12KeyGenUni(pass, passlen, salt, 1, iterField.value, keyLength, derived.key.data(), type)
                   && Pkcs12KeyGenUni(pass, passlen, salt, 2, iterField.value, ivLength, derived.iv.data(), type))
            ? DecryptResult::Success
            : DecryptResult::Pkcs12DecodeError;
    return Pbes1KeyIv(pass, passlen, salt, iterField.value, type, derived.key.data(), derived.iv.data())
        ? DecryptResult::Success
        : DecryptResult::DecodeError;
}

DecryptResult DecryptCipher(const DerivedKey& derived, const unsigned char* input, long inputLength,
    std::vector<unsigned char>& output) {
    if (inputLength <= 0 || static_cast<std::size_t>(inputLength) % derived.blockSize != 0)
        return DecryptResult::WrongFinalBlockLength;
    output.assign(static_cast<std::size_t>(inputLength), 0);
    bool decrypted = false;
    if (derived.kind == CipherKind::Aes) {
        std::array<unsigned char, 16> iv{};
        std::memcpy(iv.data(), derived.iv.data(), iv.size());
        const ClearSpanOnExit ivGuard{iv.data(), iv.size()};
        mbedtls_aes_context context;
        mbedtls_aes_init(&context);
        const ClearSpanOnExit contextGuard{&context, sizeof(context)};
        decrypted = mbedtls_aes_setkey_dec(&context, derived.key.data(), static_cast<unsigned>(derived.keyLength * 8)) == 0
            && mbedtls_aes_crypt_cbc(&context, MBEDTLS_AES_DECRYPT, output.size(), iv.data(), input, output.data()) == 0;
        mbedtls_aes_free(&context);
    } else if (derived.kind == CipherKind::Des3) {
        std::array<unsigned char, 8> iv{};
        std::memcpy(iv.data(), derived.iv.data(), iv.size());
        const ClearSpanOnExit ivGuard{iv.data(), iv.size()};
        mbedtls_des3_context context;
        mbedtls_des3_init(&context);
        const ClearSpanOnExit contextGuard{&context, sizeof(context)};
        decrypted = mbedtls_des3_set3key_dec(&context, derived.key.data()) == 0
            && mbedtls_des3_crypt_cbc(&context, MBEDTLS_DES_DECRYPT, output.size(), iv.data(), input, output.data()) == 0;
        mbedtls_des3_free(&context);
    } else {
        std::array<unsigned char, 8> iv{};
        std::memcpy(iv.data(), derived.iv.data(), iv.size());
        const ClearSpanOnExit ivGuard{iv.data(), iv.size()};
        mbedtls_des_context context;
        mbedtls_des_init(&context);
        const ClearSpanOnExit contextGuard{&context, sizeof(context)};
        decrypted = mbedtls_des_setkey_dec(&context, derived.key.data()) == 0
            && mbedtls_des_crypt_cbc(&context, MBEDTLS_DES_DECRYPT, output.size(), iv.data(), input, output.data()) == 0;
        mbedtls_des_free(&context);
    }
    if (!decrypted || output.empty()) {
        ClearBytes(output.data(), output.size());
        return DecryptResult::BadDecrypt;
    }
    const unsigned padding = output.back();
    if (padding < 1 || padding > derived.blockSize || padding > output.size()) {
        ClearBytes(output.data(), output.size());
        return DecryptResult::BadDecrypt;
    }
    for (std::size_t index = 0; index < padding; ++index) {
        if (output[output.size() - 1 - index] != padding) {
            ClearBytes(output.data(), output.size());
            return DecryptResult::BadDecrypt;
        }
    }
    output.resize(output.size() - padding);
    return DecryptResult::Success;
}

DecryptResult DecryptPrivateKey(const Algorithm& algorithm, const Element& encrypted, const char* pass, int passlen,
    std::vector<unsigned char>& output) {
    DerivedKey derived{};
    const ClearSpanOnExit keyGuard{derived.key.data(), derived.key.size()};
    const ClearSpanOnExit ivGuard{derived.iv.data(), derived.iv.size()};
    const int nid = AlgorithmNid(algorithm);
    const DecryptResult result = nid == Pbes2Nid ? DerivePbes2(algorithm, pass, passlen, derived)
                                                 : DerivePbe(algorithm, pass, passlen, derived);
    if (result != DecryptResult::Success) return result;
    return DecryptCipher(derived, encrypted.content, encrypted.length, output);
}

void PushAsn1DecodeError(int reason, int nestedCount, int decodeLibrary, int decodeReason) {
    PutError(Asn1Library, reason);
    for (int count = 0; count < nestedCount; ++count) PutError(Asn1Library, Asn1NestedError);
    PutError(decodeLibrary, decodeReason);
}

void PushPkcs8DecryptFailure(int reason) {
    PutError(EvpLibrary, reason);
    PutError(Pkcs12Library, Pkcs12CipherFinalError);
    PutError(Pkcs12Library, Pkcs12PbeCryptError);
}

void PushAlgorithmFailure(DecryptResult result) {
    switch (result) {
    case DecryptResult::UnknownPbe: PutError(EvpLibrary, EvpUnknownPbeAlgorithm); break;
    case DecryptResult::UnknownDigest: PutError(EvpLibrary, EvpUnknownDigest); break;
    case DecryptResult::NoCipherSet: PutError(EvpLibrary, EvpNoCipherSet); break;
    case DecryptResult::DecodeError: PutError(EvpLibrary, EvpDecodeError); break;
    case DecryptResult::NonMinimalDecodeError:
        PushAsn1DecodeError(Asn1LengthMismatch, 1, EvpLibrary, EvpDecodeError);
        break;
    case DecryptResult::Pkcs12DecodeError: PutError(Pkcs12Library, Pkcs12DecodeError); break;
    case DecryptResult::NonMinimalPkcs12DecodeError:
        PushAsn1DecodeError(Asn1LengthMismatch, 1, Pkcs12Library, Pkcs12DecodeError);
        break;
    case DecryptResult::PbeMissingIteration:
        PushAsn1DecodeError(Asn1FieldMissing, 0, EvpLibrary, EvpDecodeError);
        break;
    case DecryptResult::Pkcs12MissingIteration:
        PushAsn1DecodeError(Asn1FieldMissing, 0, Pkcs12Library, Pkcs12DecodeError);
        break;
    case DecryptResult::PbeUnsupportedRounds: PutError(EvpLibrary, EvpUnsupportedNumberOfRounds); break;
    case DecryptResult::PbeRoundsTooLarge:
        PutError(Asn1Library, Asn1ValueTooLarge);
        PutError(EvpLibrary, EvpUnsupportedNumberOfRounds);
        break;
    case DecryptResult::PbeRoundsTooSmall:
        PutError(Asn1Library, Asn1ValueTooSmall);
        PutError(EvpLibrary, EvpUnsupportedNumberOfRounds);
        break;
    case DecryptResult::Pkcs12TooLarge:
        PutError(Asn1Library, Asn1ValueTooLarge);
        PutError(Pkcs12Library, Pkcs12DecodeError);
        break;
    case DecryptResult::Pkcs12TooSmall:
        PutError(Asn1Library, Asn1ValueTooSmall);
        PutError(Pkcs12Library, Pkcs12DecodeError);
        break;
    case DecryptResult::KdfParameterWrongTag:
        PushAsn1DecodeError(Asn1WrongTag, 2, EvpLibrary, EvpDecodeError);
        break;
    case DecryptResult::KdfSequenceLengthMismatch:
        PushAsn1DecodeError(Asn1SequenceLengthMismatch, 0, EvpLibrary, EvpDecodeError);
        break;
    case DecryptResult::PrfSequenceTooLong:
        PutError(Asn1Library, Asn1TooLong);
        PushAsn1DecodeError(Asn1BadObjectHeader, 2, EvpLibrary, EvpDecodeError);
        break;
    case DecryptResult::PrfAlgorithmTooLong:
        PutError(Asn1Library, Asn1TooLong);
        PushAsn1DecodeError(Asn1BadObjectHeader, 3, EvpLibrary, EvpDecodeError);
        break;
    case DecryptResult::PrfAlgorithmWrongTag:
        PushAsn1DecodeError(Asn1WrongTag, 3, EvpLibrary, EvpDecodeError);
        break;
    case DecryptResult::PrfMissingOid:
        PushAsn1DecodeError(Asn1FieldMissing, 1, EvpLibrary, EvpDecodeError);
        break;
    case DecryptResult::PrfInvalidOid:
        PushAsn1DecodeError(Asn1InvalidObjectEncoding, 2, EvpLibrary, EvpDecodeError);
        break;
    case DecryptResult::PrfTrailingData:
        PushAsn1DecodeError(Asn1SequenceLengthMismatch, 1, EvpLibrary, EvpDecodeError);
        break;
    case DecryptResult::PrfNullLengthError:
        PushAsn1DecodeError(Asn1NullWrongLength, 2, EvpLibrary, EvpDecodeError);
        break;
    case DecryptResult::UnsupportedKdf: PutError(EvpLibrary, EvpUnsupportedKeyDerivationFunction); break;
    case DecryptResult::UnsupportedCipher: PutError(EvpLibrary, EvpUnsupportedCipher); break;
    case DecryptResult::UnsupportedPrf: PutError(EvpLibrary, EvpUnsupportedPrf); break;
    case DecryptResult::UnsupportedSaltType: PutError(EvpLibrary, EvpUnsupportedSaltType); break;
    case DecryptResult::UnsupportedKeyLength: PutError(EvpLibrary, EvpUnsupportedKeyLength); break;
    case DecryptResult::UnsupportedKeyLengthTooLarge:
        PutError(Asn1Library, Asn1ValueTooLarge);
        PutError(EvpLibrary, EvpUnsupportedKeyLength);
        break;
    case DecryptResult::UnsupportedKeyLengthTooSmall:
        PutError(Asn1Library, Asn1ValueTooSmall);
        PutError(EvpLibrary, EvpUnsupportedKeyLength);
        break;
    case DecryptResult::CipherParameterTypeError:
        PutError(Asn1Library, Asn1DataIsWrong);
        PutError(EvpLibrary, EvpCipherParameterError);
        break;
    case DecryptResult::CipherParameterError:
        PutError(EvpLibrary, EvpCipherParameterError);
        break;
    default: break;
    }
    if (result != DecryptResult::UnknownPbe && result != DecryptResult::UnknownDigest)
        PutError(EvpLibrary, EvpKeygenFailure);
    PutError(Pkcs12Library, Pkcs12AlgorCipherInitError);
    PutError(Pkcs12Library, Pkcs12PbeCryptError);
}

bool ReadPassword(LibreSslPemPasswordCallback callback, void* userData, int writeFlag,
    std::array<char, PemBufferSize>& passbuf, int& passlen) {
    passlen = -1;
    if (callback != nullptr) {
        passlen = callback(passbuf.data(), PemBufferSize, writeFlag, userData);
        if (passlen > PemBufferSize) passlen = -1;
    } else if (userData != nullptr) {
        const char* const text = static_cast<const char*>(userData);
        std::string copied;
        const ClearOnExit clearCopied{copied};
        const int error = CopyGuestString_nid_no_patch(text, PemBufferSize, copied);
        if (error == 0) {
            std::memcpy(passbuf.data(), copied.data(), copied.size());
            passlen = static_cast<int>(copied.size());
        } else if (error == ErrNameTooLong) {
            if (!GuestCopyIn_nid_no_patch(passbuf.data(), text, PemBufferSize))
                throw std::invalid_argument("PEM password: unreadable userData");
            passlen = PemBufferSize;
        } else {
            throw std::invalid_argument("PEM password: unreadable userData");
        }
    } else {
        PutPemError(PemProblemsGettingPassword);
    }
    if (passlen <= 0) {
        ClearBytes(passbuf.data(), passbuf.size());
        PutPemError(writeFlag ? PemReadKey : PemBadPasswordRead);
        return false;
    }
    return true;
}

unsigned char BinaryValue(unsigned char character) {
    if (character & 0x80) return Base64Error;
    return AsciiToBinary[character];
}

bool NotBase64(int value) {
    return (value | 0x13) == 0xF3;
}

int DecodeBlock(unsigned char* out, const unsigned char* in, int count) {
    while (BinaryValue(*in) == Base64Whitespace && count > 0) {
        ++in;
        --count;
    }
    while (count > 3 && NotBase64(BinaryValue(in[count - 1])))
        --count;
    if (count % 4 != 0) return -1;
    int total = 0;
    for (int index = 0; index < count; index += 4) {
        const int a = BinaryValue(*in++);
        const int b = BinaryValue(*in++);
        const int c = BinaryValue(*in++);
        const int d = BinaryValue(*in++);
        if ((a & 0x80) || (b & 0x80) || (c & 0x80) || (d & 0x80)) return -1;
        const unsigned long value = static_cast<unsigned long>(a) << 18L
                                    | static_cast<unsigned long>(b) << 12L
                                    | static_cast<unsigned long>(c) << 6L
                                    | static_cast<unsigned long>(d);
        *out++ = static_cast<unsigned char>((value >> 16L) & 0xff);
        *out++ = static_cast<unsigned char>((value >> 8L) & 0xff);
        *out++ = static_cast<unsigned char>(value & 0xff);
        total += 3;
    }
    return total;
}

struct DecodeContext {
    std::array<unsigned char, 80> encodedData{};
    int num = 0;
};

int DecodeUpdate(DecodeContext& context, unsigned char* out, int* outLength, const unsigned char* in, int inLength) {
    int seof = 0;
    int eof = 0;
    int rv = -1;
    int ret = 0;
    int v = 0;
    int n = context.num;
    int decodedLength = 0;
    unsigned char* d = context.encodedData.data();

    if (n > 0 && d[n - 1] == '=') {
        ++eof;
        if (n > 1 && d[n - 2] == '=')
            ++eof;
    }

    if (inLength == 0) {
        rv = 0;
    } else {
        for (int index = 0; index < inLength; ++index) {
            const unsigned char temporary = *in++;
            v = BinaryValue(temporary);
            if (v == Base64Error) {
                rv = -1;
                *outLength = ret;
                context.num = n;
                return rv;
            }

            if (temporary == '=') {
                ++eof;
            } else if (eof > 0 && !NotBase64(v)) {
                rv = -1;
                *outLength = ret;
                context.num = n;
                return rv;
            }

            if (eof > 2) {
                rv = -1;
                *outLength = ret;
                context.num = n;
                return rv;
            }

            if (v == Base64End) {
                seof = 1;
                break;
            }

            if (!NotBase64(v)) {
                if (n >= 64) {
                    rv = -1;
                    *outLength = ret;
                    context.num = n;
                    return rv;
                }
                d[n++] = temporary;
            }

            if (n == 64) {
                decodedLength = DecodeBlock(out, d, n);
                n = 0;
                if (decodedLength < 0 || eof > decodedLength) {
                    rv = -1;
                    *outLength = ret;
                    context.num = n;
                    return rv;
                }
                ret += decodedLength - eof;
                out += decodedLength - eof;
            }
        }

        if (n > 0) {
            if ((n & 3) == 0) {
                decodedLength = DecodeBlock(out, d, n);
                n = 0;
                if (decodedLength < 0 || eof > decodedLength) {
                    rv = -1;
                    *outLength = ret;
                    context.num = n;
                    return rv;
                }
                ret += decodedLength - eof;
            } else if (seof) {
                rv = -1;
                *outLength = ret;
                context.num = n;
                return rv;
            }
        }

        rv = seof || (n == 0 && eof) ? 0 : 1;
    }

    *outLength = ret;
    context.num = n;
    return rv;
}

int DecodeFinal(DecodeContext& context, unsigned char* out, int* outLength) {
    *outLength = 0;
    if (context.num == 0) return 1;
    const int count = DecodeBlock(out, context.encodedData.data(), context.num);
    if (count < 0) return -1;
    context.num = 0;
    *outLength = count;
    return 1;
}

int EncodeBlock(unsigned char* out, const unsigned char* in, int length) {
    int total = 0;
    for (int remaining = length; remaining > 0; remaining -= 3) {
        unsigned long value = 0;
        if (remaining >= 3) {
            value = static_cast<unsigned long>(in[0]) << 16L
                    | (static_cast<unsigned long>(in[1]) << 8L)
                    | static_cast<unsigned long>(in[2]);
            *out++ = BinaryToAscii[(value >> 18L) & 0x3f];
            *out++ = BinaryToAscii[(value >> 12L) & 0x3f];
            *out++ = BinaryToAscii[(value >> 6L) & 0x3f];
            *out++ = BinaryToAscii[value & 0x3f];
        } else {
            value = static_cast<unsigned long>(in[0]) << 16L;
            if (remaining == 2)
                value |= static_cast<unsigned long>(in[1]) << 8L;
            *out++ = BinaryToAscii[(value >> 18L) & 0x3f];
            *out++ = BinaryToAscii[(value >> 12L) & 0x3f];
            *out++ = (remaining == 1) ? '=' : BinaryToAscii[(value >> 6L) & 0x3f];
            *out++ = '=';
        }
        total += 4;
        in += 3;
    }
    *out = '\0';
    return total;
}

struct EncodeContext {
    std::array<unsigned char, EncodeLineBytes> encodedData{};
    int num = 0;
};

int EncodeUpdate(EncodeContext& context, unsigned char* out, int* outLength, const unsigned char* in, int inLength) {
    std::size_t total = 0;

    *outLength = 0;
    if (inLength <= 0) return 0;
    if (EncodeLineBytes - context.num > inLength) {
        std::memcpy(context.encodedData.data() + context.num, in, static_cast<std::size_t>(inLength));
        context.num += inLength;
        return 1;
    }
    int pending = inLength;
    if (context.num != 0) {
        const int fill = EncodeLineBytes - context.num;
        std::memcpy(context.encodedData.data() + context.num, in, static_cast<std::size_t>(fill));
        in += fill;
        pending -= fill;
        const int written = EncodeBlock(out, context.encodedData.data(), EncodeLineBytes);
        context.num = 0;
        out += written;
        *out++ = '\n';
        *out = '\0';
        total = static_cast<std::size_t>(written) + 1;
    }
    while (pending >= EncodeLineBytes && total <= static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        const int written = EncodeBlock(out, in, EncodeLineBytes);
        in += EncodeLineBytes;
        pending -= EncodeLineBytes;
        out += written;
        *out++ = '\n';
        *out = '\0';
        total += static_cast<std::size_t>(written) + 1;
    }
    if (total > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        *outLength = 0;
        return 0;
    }
    if (pending != 0)
        std::memcpy(context.encodedData.data(), in, static_cast<std::size_t>(pending));
    context.num = pending;
    *outLength = static_cast<int>(total);
    return 1;
}

void EncodeFinal(EncodeContext& context, unsigned char* out, int* outLength) {
    std::size_t written = 0;
    if (context.num != 0) {
        written = static_cast<std::size_t>(EncodeBlock(out, context.encodedData.data(), context.num));
        out[written++] = '\n';
        out[written] = '\0';
        context.num = 0;
    }
    *outLength = static_cast<int>(written);
}

int BioGets(LibreSsl::Bio* bio, char* buffer, int size) {
    if (bio == nullptr || bio->method == nullptr || bio->method->gets == nullptr) {
        LibreSslPutError_nid_no_patch(BioLibrary, AnyFunction, BioUnsupportedMethod);
        return -2;
    }
    const auto callback = bio->callback;
    int result = 0;
    if (callback && (result = static_cast<int>(callback(bio, BioCallbackGets, buffer, size, 0, 1))) <= 0)
        return result;
    if (!bio->initialized) {
        LibreSslPutError_nid_no_patch(BioLibrary, AnyFunction, BioUninitialized);
        return -2;
    }
    result = bio->method->gets(bio, buffer, size);
    if (callback)
        result = static_cast<int>(callback(bio, BioCallbackGets | BioCallbackReturn, buffer, size, 0, result));
    return result;
}

int ReadPemLine(LibreSsl::Bio* bio, std::array<char, 256>& line) {
    line[LineCharacterLimit] = '\0';
    int count = BioGets(bio, line.data(), LineCharacterLimit);
    if (count <= 0) return count;
    if (count > LineCharacterLimit)
        throw std::invalid_argument("PEM_read_bio: BIO_gets returned an oversized line");
    while (count >= 0 && line[static_cast<std::size_t>(count)] <= ' ')
        --count;
    line[static_cast<std::size_t>(++count)] = '\n';
    line[static_cast<std::size_t>(++count)] = '\0';
    return count;
}

bool ReadPem(LibreSsl::Bio* bio, std::string& name, std::string& header, std::vector<unsigned char>& data,
    int& length) {
    std::array<char, 256> line{};
    int count = 0;
    for (;;) {
        count = ReadPemLine(bio, line);
        if (count <= 0) {
            PutPemError(PemNoStartLine);
            return false;
        }
        if (std::strncmp(line.data(), "-----BEGIN ", 11) != 0) continue;
        count = static_cast<int>(std::strlen(line.data() + 11));
        if (std::strncmp(line.data() + 11 + count - 6, "-----\n", 6) != 0) continue;
        name.assign(line.data() + 11, static_cast<std::size_t>(count - 6));
        break;
    }

    header.clear();
    bool noHeader = false;
    for (;;) {
        count = ReadPemLine(bio, line);
        if (count <= 0 || line[0] == '\n') break;
        if (std::strncmp(line.data(), "-----END ", 9) == 0) {
            noHeader = true;
            break;
        }
        header.append(line.data(), static_cast<std::size_t>(count));
    }

    ClearBytes(data.data(), data.size());
    data.clear();
    bool end = false;
    if (!noHeader) {
        for (;;) {
            count = ReadPemLine(bio, line);
            if (count <= 0) break;
            if (count != 65) end = true;
            if (std::strncmp(line.data(), "-----END ", 9) == 0 || count > 65) break;
            data.insert(data.end(), line.begin(), line.begin() + count);
            if (end) {
                line[0] = '\0';
                ReadPemLine(bio, line);
                break;
            }
        }
    } else {
        data.assign(header.begin(), header.end());
        ClearBytes(header.data(), header.size());
        header.clear();
    }

    const std::size_t nameLength = name.size();
    if (std::strncmp(line.data(), "-----END ", 9) != 0
        || std::strncmp(name.c_str(), line.data() + 9, nameLength) != 0
        || std::strncmp(line.data() + 9 + nameLength, "-----\n", 6) != 0) {
        PutPemError(PemBadEndLine);
        return false;
    }

    DecodeContext context{};
    if (data.empty()) return false;
    int decoded = static_cast<int>(data.size());
    if (DecodeUpdate(context, data.data(), &decoded, data.data(), decoded) < 0) {
        PutPemError(PemBadBase64Decode);
        return false;
    }
    int finalLength = 0;
    if (DecodeFinal(context, data.data() + decoded, &finalLength) < 0) {
        PutPemError(PemBadBase64Decode);
        return false;
    }
    decoded += finalLength;
    if (decoded == 0) return false;
    length = decoded;
    return true;
}

int PemCheckSuffix(const char* pemString, const char* suffix) {
    const int stringLength = static_cast<int>(std::strlen(pemString));
    const int suffixLength = static_cast<int>(std::strlen(suffix));
    if (suffixLength + 1 >= stringLength) return 0;
    const char* position = pemString + stringLength - suffixLength;
    if (std::strcmp(position, suffix) != 0) return 0;
    --position;
    if (*position != ' ') return 0;
    return static_cast<int>(position - pemString);
}

char AsciiLower(char character) {
    return character >= 'A' && character <= 'Z' ? static_cast<char>(character + ('a' - 'A')) : character;
}

const PkeyAmeth* FindAmethByString(const char* text, int length) {
    if (length < 0) return nullptr;
    const std::size_t count = static_cast<std::size_t>(length);
    for (const PkeyAmeth& ameth : PkeyAmeths) {
        if (std::strlen(ameth.pemString) != count) continue;
        bool equal = true;
        for (std::size_t index = 0; index < count; ++index) {
            if (AsciiLower(ameth.pemString[index]) != AsciiLower(text[index])) {
                equal = false;
                break;
            }
        }
        if (equal) return &ameth;
    }
    return nullptr;
}

bool CheckPem(const std::string& found, const char* wanted) {
    if (found == wanted) return true;
    if (std::strcmp(wanted, AnyPrivateKeyLabel) != 0) return false;
    if (found == EncryptedPrivateKeyLabel || found == Pkcs8InfLabel) return true;
    const int suffixLength = PemCheckSuffix(found.c_str(), PrivateKeySuffix);
    if (suffixLength <= 0) return false;
    const PkeyAmeth* ameth = FindAmethByString(found.c_str(), suffixLength);
    return ameth != nullptr && ameth->oldPrivDecode;
}

bool GetCipherInfo(const std::string& headerText, CipherInfo& info) {
    info = {};
    const char* header = headerText.c_str();
    if (*header == '\0' || *header == '\n') return true;
    if (std::strncmp(header, "Proc-Type: ", 11) != 0) {
        PutPemError(PemNotProcType);
        return false;
    }
    header += 11;
    if (*header != '4') return false;
    ++header;
    if (*header != ',') return false;
    ++header;
    if (std::strncmp(header, "ENCRYPTED", 9) != 0) {
        PutPemError(PemNotEncrypted);
        return false;
    }
    while (*header != '\n' && *header != '\0')
        ++header;
    if (*header == '\0') {
        PutPemError(PemShortHeader);
        return false;
    }
    ++header;
    if (std::strncmp(header, "DEK-Info: ", 10) != 0) {
        PutPemError(PemNotDekInfo);
        return false;
    }
    header += 10;

    const char* const nameStart = header;
    while ((*header >= 'A' && *header <= 'Z') || *header == '-' || (*header >= '0' && *header <= '9'))
        ++header;
    const std::string cipherName(nameStart, header);
    if (*header != '\0') ++header;

    if (!CipherInfoForName(cipherName, info)) {
        PutPemError(PemUnsupportedEncryption);
        return false;
    }

    const std::size_t hexDigits = info.ivLength * 2;
    for (std::size_t index = 0; index < hexDigits; ++index) {
        const char character = header[index];
        unsigned char nibble = 0;
        if (character >= '0' && character <= '9') nibble = static_cast<unsigned char>(character - '0');
        else if (character >= 'A' && character <= 'F') nibble = static_cast<unsigned char>(character - 'A' + 10);
        else if (character >= 'a' && character <= 'f') nibble = static_cast<unsigned char>(character - 'a' + 10);
        else {
            PutPemError(PemBadIvChars);
            return false;
        }
        info.iv[index / 2] |= static_cast<unsigned char>(nibble << ((index & 1) == 0 ? 4 : 0));
    }
    info.encrypted = true;
    return true;
}

bool DecryptPemBody(const CipherInfo& info, std::vector<unsigned char>& data, int& length,
    LibreSslPemPasswordCallback callback, void* userData) {
    if (!info.encrypted) return true;
    std::array<char, PemBufferSize> passbuf{};
    const ClearSpanOnExit passGuard{passbuf.data(), passbuf.size()};
    int passlen = 0;
    if (!ReadPassword(callback, userData, 0, passbuf, passlen)) return false;

    DerivedKey derived{};
    const ClearSpanOnExit keyGuard{derived.key.data(), derived.key.size()};
    const ClearSpanOnExit ivGuard{derived.iv.data(), derived.iv.size()};
    derived.kind = info.kind;
    derived.keyLength = info.keyLength;
    derived.ivLength = info.ivLength;
    derived.blockSize = info.blockSize;
    std::memcpy(derived.iv.data(), info.iv.data(), info.ivLength);
    if (!EvpBytesToKeyMd5(info.iv.data(), passbuf.data(), passlen, info.keyLength, derived.key.data())) {
        PutPemError(PemBadDecrypt);
        return false;
    }

    std::vector<unsigned char> plain;
    const ClearOnExit plainGuard{plain};
    const DecryptResult result = DecryptCipher(derived, data.data(), length, plain);
    if (result != DecryptResult::Success) {
        PutError(EvpLibrary, result == DecryptResult::WrongFinalBlockLength ? EvpWrongFinalBlockLength : EvpBadDecrypt);
        PutPemError(PemBadDecrypt);
        return false;
    }
    ClearBytes(data.data(), data.size());
    data.assign(plain.begin(), plain.end());
    length = static_cast<int>(data.size());
    return true;
}

bool ReadKeyBytes(LibreSsl::Bio* bio, const char* label, std::string& name, std::vector<unsigned char>& data,
    int& length, LibreSslPemPasswordCallback callback, void* userData) {
    std::string header;
    for (;;) {
        if (!ReadPem(bio, name, header, data, length)) return false;
        if (CheckPem(name, label)) break;
        ClearBytes(data.data(), data.size());
    }
    CipherInfo info;
    if (!GetCipherInfo(header, info)) return false;
    return DecryptPemBody(info, data, length, callback, userData);
}

int WriteBytes(LibreSsl::Bio* bio, const char* text, int count) {
    return LibreSslBioWrite_nid_no_patch(bio, text, count);
}

int WritePem(LibreSsl::Bio* bio, const char* name, const char* header, const unsigned char* data, int length) {
    EncodeContext context{};
    const int nameLength = static_cast<int>(std::strlen(name));
    const int headerLength = header == nullptr ? 0 : static_cast<int>(std::strlen(header));
    int reason = ErrRBufLib;
    int total = 0;
    int finalLength = 0;
    bool failed = WriteBytes(bio, "-----BEGIN ", 11) != 11
        || WriteBytes(bio, name, nameLength) != nameLength
        || WriteBytes(bio, "-----\n", 6) != 6;
    if (!failed && headerLength > 0)
        failed = WriteBytes(bio, header, headerLength) != headerLength || WriteBytes(bio, "\n", 1) != 1;

    unsigned char* buffer = nullptr;
    if (!failed) {
        buffer = static_cast<unsigned char*>(malloc_nid_postfix(PemWriteBufferLength));
        if (buffer == nullptr) {
            reason = ErrRMallocFailure;
            failed = true;
        }
    }
    int read = 0;
    int remaining = length;
    while (!failed && remaining > 0) {
        const int chunk = remaining > PemEncodeChunk ? PemEncodeChunk : remaining;
        int written = 0;
        if (!EncodeUpdate(context, buffer, &written, data + read, chunk)) {
            failed = true;
            break;
        }
        if (written != 0 && WriteBytes(bio, reinterpret_cast<const char*>(buffer), written) != written) {
            failed = true;
            break;
        }
        total += written;
        remaining -= chunk;
        read += chunk;
    }
    if (!failed) {
        EncodeFinal(context, buffer, &finalLength);
        if (finalLength > 0
            && WriteBytes(bio, reinterpret_cast<const char*>(buffer), finalLength) != finalLength)
            failed = true;
    }
    if (buffer != nullptr) ClearBytes(buffer, PemWriteBufferLength);
    free_nid_postfix(buffer);
    if (!failed)
        failed = WriteBytes(bio, "-----END ", 9) != 9 || WriteBytes(bio, name, nameLength) != nameLength
            || WriteBytes(bio, "-----\n", 6) != 6;
    if (failed) {
        PutPemError(reason);
        return 0;
    }
    return total + finalLength;
}

struct GuestDerBuffer {
    unsigned char* data = nullptr;
    std::size_t size = 0;

    ~GuestDerBuffer() {
        if (data != nullptr) {
            ClearBytes(data, size);
            free_nid_postfix(data);
        }
    }
};

bool EncodePkcs8Der(const LibreSsl3EvpPkey* key, GuestDerBuffer& encodedData) {
    auto* p8inf = EVP_PKEY2PKCS8_nid_postfix(key);
    if (p8inf == nullptr) {
        PutPemError(PemErrorConvertingPrivateKey);
        return false;
    }
    const int estimated = i2d_PKCS8_PRIV_KEY_INFO_nid_postfix(p8inf, nullptr);
    if (estimated < 0 || static_cast<std::size_t>(estimated) + 20
            > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max())) {
        PutPemError(ErrRAsn1Lib);
        PKCS8_PRIV_KEY_INFO_free_nid_postfix(p8inf);
        return false;
    }
    const std::size_t capacity = static_cast<std::size_t>(estimated) + 20;
    auto* buffer = static_cast<unsigned char*>(malloc_nid_postfix(capacity));
    if (buffer == nullptr) {
        PutPemError(ErrRMallocFailure);
        PKCS8_PRIV_KEY_INFO_free_nid_postfix(p8inf);
        return false;
    }
    encodedData.data = buffer;
    encodedData.size = capacity;
    unsigned char* cursor = buffer;
    const int encoded = i2d_PKCS8_PRIV_KEY_INFO_nid_postfix(p8inf, &cursor);
    PKCS8_PRIV_KEY_INFO_free_nid_postfix(p8inf);
    if (encoded <= 0) {
        PutPemError(ErrRAsn1Lib);
        return false;
    }
    encodedData.size = static_cast<std::size_t>(encoded);
    return true;
}

int WritePkcs8PrivateKey(LibreSsl::Bio* bio, const LibreSsl3EvpPkey* key) {
    GuestDerBuffer data;
    if (!EncodePkcs8Der(key, data)) return 0;
    const int written = WritePem(bio, Pkcs8InfLabel, "", data.data, static_cast<int>(data.size));
    return written > 0 ? 1 : 0;
}

void AppendDerTlv(unsigned char tag, const unsigned char* content, std::size_t length,
    std::vector<unsigned char>& out) {
    out.push_back(tag);
    if (length < 0x80) {
        out.push_back(static_cast<unsigned char>(length));
    } else {
        std::array<unsigned char, sizeof(std::size_t)> bytes{};
        std::size_t count = 0;
        for (std::size_t value = length; value > 0; value >>= 8) bytes[count++] = static_cast<unsigned char>(value);
        out.push_back(static_cast<unsigned char>(0x80 | count));
        while (count-- > 0) out.push_back(bytes[count]);
    }
    out.insert(out.end(), content, content + length);
}

void AppendOidTlv(int nid, std::vector<unsigned char>& out) {
    const LibreSslAsn1Object* object = LibreSsl3::ObjectByNid(nid);
    AppendDerTlv(Asn1ObjectIdentifier, object->data, static_cast<std::size_t>(object->length), out);
}

template<typename T>
bool CopyGuestInPreservingErrno(T& destination, const T* source) {
    return GuestPtr<const T>(source).CopyIn(destination);
}

template<typename T>
bool CopyGuestOutPreservingErrno(T* destination, const T& value) {
    return GuestPtr<T>(destination).CopyOut(value);
}

bool GuestReadableRange(const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    const auto start = reinterpret_cast<std::uintptr_t>(source);
    if (start == 0 || bytes > std::numeric_limits<std::uintptr_t>::max() - start) return false;
    unsigned char probe = 0;
    if (!GuestCopyIn_nid_no_patch(&probe, reinterpret_cast<const void*>(start), 1)) return false;
    const std::uintptr_t end = start + bytes;
    std::uintptr_t page = start & ~(GuestPageStep - 1u);
    while (end - page > GuestPageStep) {
        page += GuestPageStep;
        if (!GuestCopyIn_nid_no_patch(&probe, reinterpret_cast<const void*>(page), 1)) return false;
    }
    return true;
}

int WriteEncryptedPkcs8PrivateKey(LibreSsl::Bio* bio, const LibreSsl3EvpPkey* key, const LibreSsl3EvpCipher* cipher,
    unsigned char* keyString, int keyLength, LibreSslPemPasswordCallback passwordCallback, void* userData) {
    std::int32_t cipherNid = 0;
    if (!CopyGuestInPreservingErrno(cipherNid, &cipher->nid))
        throw std::invalid_argument("PEM_write_bio_PrivateKey: unreadable cipher");
    std::size_t keyBytes = 0;
    if (cipherNid == Aes128CbcNid) keyBytes = 16;
    else if (cipherNid == Aes192CbcNid) keyBytes = 24;
    else if (cipherNid == Aes256CbcNid) keyBytes = 32;
    else EncryptedPrivateKeyUnsupported();

    GuestDerBuffer plainDer;
    if (!EncodePkcs8Der(key, plainDer)) return 0;
    std::vector<unsigned char> plain;
    plain.reserve(plainDer.size + 16);
    plain.assign(plainDer.data, plainDer.data + plainDer.size);
    const ClearOnExit clearPlain{plain};

    std::array<char, PemBufferSize> passbuf{};
    const ClearSpanOnExit clearPass{passbuf.data(), passbuf.size()};
    std::vector<char> longPass;
    const ClearOnExit clearLongPass{longPass};
    const char* passPtr = nullptr;
    int passLen = 0;
    if (keyString != nullptr) {
        if (keyLength == -1) {
            std::string copied;
            const ClearOnExit clearCopied{copied};
            const int error = CopyGuestString_nid_no_patch(
                reinterpret_cast<const char*>(keyString), MaxWritePasswordLength, copied);
            if (error != 0) throw std::invalid_argument("PEM_write_bio_PrivateKey: unreadable password");
            longPass.assign(copied.begin(), copied.end());
            passPtr = longPass.data();
            passLen = static_cast<int>(longPass.size());
        } else if (keyLength < -1) {
            PutError(EvpLibrary, EvpKeygenFailure);
            PutError(Pkcs12Library, Pkcs12AlgorCipherInitError);
            PutError(Pkcs12Library, Pkcs12EncryptError);
            PutError(Pkcs12Library, Pkcs12EncryptError);
            return 0;
        } else {
            const std::size_t byteLength = static_cast<std::size_t>(keyLength);
            if (!GuestReadableRange(keyString, byteLength))
                throw std::invalid_argument("PEM_write_bio_PrivateKey: unreadable password");
            longPass.resize(byteLength);
            if (keyLength > 0 && !GuestCopyIn_nid_no_patch(longPass.data(), keyString, byteLength))
                throw std::invalid_argument("PEM_write_bio_PrivateKey: unreadable password");
            passPtr = longPass.data();
            passLen = keyLength;
        }
    } else {
        if (!ReadPassword(passwordCallback, userData, 1, passbuf, passLen)) return 0;
        passPtr = passbuf.data();
    }

    std::array<unsigned char, Pkcs5SaltLength> salt{};
    std::array<unsigned char, 16> iv{};
    std::array<unsigned char, 32> derivedKey{};
    const ClearSpanOnExit clearSalt{salt.data(), salt.size()};
    const ClearSpanOnExit clearIv{iv.data(), iv.size()};
    const ClearSpanOnExit clearKey{derivedKey.data(), derivedKey.size()};
    HostEntropy_nid_no_patch(salt.data(), salt.size());
    HostEntropy_nid_no_patch(iv.data(), iv.size());
    const unsigned char emptyPass = 0;
    const unsigned char* pbkdf2Pass =
        (passPtr == nullptr || passLen == 0) ? &emptyPass : reinterpret_cast<const unsigned char*>(passPtr);
    if (mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA1, pbkdf2Pass, static_cast<std::size_t>(passLen),
            salt.data(), salt.size(), DefaultPbkdf2Iterations, static_cast<std::uint32_t>(keyBytes),
            derivedKey.data()) != 0)
        return 0;

    const std::size_t pad = 16 - (plain.size() % 16);
    plain.insert(plain.end(), pad, static_cast<unsigned char>(pad));
    std::vector<unsigned char> encrypted(plain.size());
    const ClearOnExit clearEncrypted{encrypted};
    std::array<unsigned char, 16> ivCopy = iv;
    const ClearSpanOnExit clearIvCopy{ivCopy.data(), ivCopy.size()};
    mbedtls_aes_context aesContext;
    mbedtls_aes_init(&aesContext);
    const ClearSpanOnExit clearAes{&aesContext, sizeof(aesContext)};
    const bool ok = mbedtls_aes_setkey_enc(&aesContext, derivedKey.data(), static_cast<unsigned>(keyBytes * 8)) == 0
        && mbedtls_aes_crypt_cbc(&aesContext, MBEDTLS_AES_ENCRYPT, plain.size(), ivCopy.data(), plain.data(),
               encrypted.data()) == 0;
    mbedtls_aes_free(&aesContext);
    if (!ok) return 0;

    std::vector<unsigned char> pbkdf2Param;
    AppendDerTlv(Asn1OctetString, salt.data(), salt.size(), pbkdf2Param);
    constexpr std::array<unsigned char, 2> iterBytes{0x08, 0x00};
    AppendDerTlv(Asn1Integer, iterBytes.data(), iterBytes.size(), pbkdf2Param);

    std::vector<unsigned char> kdfAlg;
    AppendOidTlv(Pbkdf2Nid, kdfAlg);
    AppendDerTlv(Asn1ConstructedSequence, pbkdf2Param.data(), pbkdf2Param.size(), kdfAlg);

    std::vector<unsigned char> encAlg;
    AppendOidTlv(cipherNid, encAlg);
    AppendDerTlv(Asn1OctetString, iv.data(), iv.size(), encAlg);

    std::vector<unsigned char> pbe2Param;
    AppendDerTlv(Asn1ConstructedSequence, kdfAlg.data(), kdfAlg.size(), pbe2Param);
    AppendDerTlv(Asn1ConstructedSequence, encAlg.data(), encAlg.size(), pbe2Param);

    std::vector<unsigned char> pbeAlg;
    AppendOidTlv(Pbes2Nid, pbeAlg);
    AppendDerTlv(Asn1ConstructedSequence, pbe2Param.data(), pbe2Param.size(), pbeAlg);

    std::vector<unsigned char> x509SigBody;
    AppendDerTlv(Asn1ConstructedSequence, pbeAlg.data(), pbeAlg.size(), x509SigBody);
    AppendDerTlv(Asn1OctetString, encrypted.data(), encrypted.size(), x509SigBody);

    std::vector<unsigned char> x509Sig;
    AppendDerTlv(Asn1ConstructedSequence, x509SigBody.data(), x509SigBody.size(), x509Sig);
    const int written = WritePem(bio, EncryptedPrivateKeyLabel, "", x509Sig.data(), static_cast<int>(x509Sig.size()));
    return written > 0 ? 1 : 0;
}

}

extern "C" {

LibreSsl3EvpPkey* APS5_VABI PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(LibreSsl::Bio* bio,
    LibreSsl3EvpPkey** key, LibreSslPemPasswordCallback passwordCallback, void* userData) {
    std::string name;
    std::vector<unsigned char> data;
    const ClearOnExit clearData{data};
    int length = 0;
    if (!ReadKeyBytes(bio, AnyPrivateKeyLabel, name, data, length, passwordCallback, userData)) return nullptr;

    const unsigned char* cursor = data.data();
    LibreSsl3EvpPkey* ret = nullptr;
    int suffixLength = 0;
    if (name == Pkcs8InfLabel) {
        auto* p8inf = d2i_PKCS8_PRIV_KEY_INFO_nid_postfix(nullptr, &cursor, length);
        if (p8inf != nullptr) {
            ret = EVP_PKCS82PKEY_nid_postfix(p8inf);
            if (key != nullptr) {
                EVP_PKEY_free_nid_disambig1_nid_postfix(*key);
                *key = ret;
            }
            PKCS8_PRIV_KEY_INFO_free_nid_postfix(p8inf);
        }
    } else if (name == EncryptedPrivateKeyLabel) {
        Element sequence{};
        bool outerTooLong = false;
        if (!ReadHeader(cursor, length, sequence, &outerTooLong)) {
            PutError(Asn1Library, outerTooLong ? Asn1TooLong : Asn1BadObjectHeader);
            PutError(Asn1Library, Asn1NestedError);
        } else if (sequence.tag != Asn1Sequence || sequence.tagClass != 0 || !sequence.constructed) {
            PutError(Asn1Library, Asn1WrongTag);
            PutError(Asn1Library, Asn1NestedError);
        } else if (sequence.indefinite) {
            UnsupportedEncoding(__func__, "indefinite-length SEQUENCE");
        } else {
            Cursor fields{sequence.content, sequence.length};
            Algorithm algorithm{};
            Element encrypted{};
            bool validSig = true;
            if (!fields.length) {
                PutError(Asn1Library, Asn1FieldMissing);
                validSig = false;
            } else if (!ReadAlgorithm(fields, algorithm, __func__)) {
                Element algHeader{};
                bool algTooLong = false;
                if (!ReadHeader(fields.data, fields.length, algHeader, &algTooLong)) {
                    PutError(Asn1Library, algTooLong ? Asn1TooLong : Asn1BadObjectHeader);
                    PutError(Asn1Library, Asn1NestedError);
                } else if (algHeader.tag != Asn1Sequence || algHeader.tagClass != 0 || !algHeader.constructed) {
                    PutError(Asn1Library, Asn1WrongTag);
                    PutError(Asn1Library, Asn1NestedError);
                    PutError(Asn1Library, Asn1NestedError);
                } else {
                    PutError(Asn1Library, Asn1BadObjectHeader);
                    PutError(Asn1Library, Asn1NestedError);
                }
                validSig = false;
            } else if (!fields.length) {
                PutError(Asn1Library, Asn1FieldMissing);
                validSig = false;
            } else {
                bool digestTooLong = false;
                if (!ReadHeader(fields.data, fields.length, encrypted, &digestTooLong)) {
                    PutError(Asn1Library, digestTooLong ? Asn1TooLong : Asn1BadObjectHeader);
                    PutError(Asn1Library, Asn1NestedError);
                    validSig = false;
                } else if (encrypted.tag != Asn1OctetString || encrypted.tagClass != 0) {
                    PutError(Asn1Library, Asn1WrongTag);
                    PutError(Asn1Library, Asn1NestedError);
                    PutError(Asn1Library, Asn1NestedError);
                    validSig = false;
                } else if (encrypted.constructed) {
                    UnsupportedEncoding(__func__, "constructed string");
                } else {
                    Advance(fields, encrypted);
                    if (fields.length) {
                        PutError(Asn1Library, Asn1SequenceLengthMismatch);
                        validSig = false;
                    }
                }
            }
            if (validSig) {
                std::array<char, PemBufferSize> passbuf{};
                const ClearSpanOnExit passGuard{passbuf.data(), passbuf.size()};
                int passlen = 0;
                if (!ReadPassword(passwordCallback, userData, 0, passbuf, passlen)) return nullptr;
                std::vector<unsigned char> decrypted;
                const ClearOnExit decryptedGuard{decrypted};
                const DecryptResult decryptResult = DecryptPrivateKey(algorithm, encrypted, passbuf.data(), passlen, decrypted);
                ClearBytes(passbuf.data(), passbuf.size());
                if (decryptResult == DecryptResult::Success) {
                    const unsigned char* decryptedCursor = decrypted.data();
                    auto* p8inf = d2i_PKCS8_PRIV_KEY_INFO_nid_postfix(
                        nullptr, &decryptedCursor, static_cast<std::int64_t>(decrypted.size()));
                    if (p8inf == nullptr) {
                        PutError(Pkcs12Library, Pkcs12DecodeError);
                    } else {
                        std::unique_ptr<LibreSsl3EvpPkey, decltype(&EVP_PKEY_free_nid_disambig1_nid_postfix)> decoded(
                            EVP_PKCS82PKEY_nid_postfix(p8inf), EVP_PKEY_free_nid_disambig1_nid_postfix);
                        PKCS8_PRIV_KEY_INFO_free_nid_postfix(p8inf);
                        if (key != nullptr) {
                            LibreSsl3EvpPkey* previous = nullptr;
                            if (!CopyGuestInPreservingErrno(previous, key)
                                || !GuestWritable_nid_no_patch(key, sizeof(previous)))
                                NotImplemented_nid_no_patch(__func__);
                            if (previous != nullptr) EVP_PKEY_free_nid_disambig1_nid_postfix(previous);
                            if (!CopyGuestOutPreservingErrno(key, decoded.get())) NotImplemented_nid_no_patch(__func__);
                        }
                        ret = decoded.release();
                    }
                } else if (decryptResult == DecryptResult::BadDecrypt) {
                    PushPkcs8DecryptFailure(EvpBadDecrypt);
                } else if (decryptResult == DecryptResult::WrongFinalBlockLength) {
                    PushPkcs8DecryptFailure(EvpWrongFinalBlockLength);
                } else {
                    PushAlgorithmFailure(decryptResult);
                }
            }
        }
    } else if ((suffixLength = PemCheckSuffix(name.c_str(), PrivateKeySuffix)) > 0) {
        const PkeyAmeth* ameth = FindAmethByString(name.c_str(), suffixLength);
        if (ameth != nullptr && ameth->oldPrivDecode) {
            if (ameth->type != RsaType && ameth->type != EcType) OldPrivateKeyDecodeUnsupported();
            ret = DecodeTraditionalPrivateKey_nid_no_patch(ameth->type, key, &cursor, length);
        }
    }
    if (ret == nullptr) PutPemError(ErrRAsn1Lib);
    return ret;
}

LibreSsl3Rsa* APS5_VABI PEM_read_RSAPrivateKey_nid_disambig1_nid_postfix(
    FileStream* stream, LibreSsl3Rsa** rsa, LibreSslPemPasswordCallback passwordCallback, void* userData) {
    if (stream == nullptr) throw std::invalid_argument("PEM_read_RSAPrivateKey: null stream");
    std::unique_ptr<LibreSsl::Bio, decltype(&BIO_free_nid_postfix)> bio(
        BIO_new_fp_nid_postfix(stream, 0), BIO_free_nid_postfix);
    if (bio.get() == nullptr) {
        PutPemError(ErrRBufLib);
        return nullptr;
    }
    std::unique_ptr<LibreSsl3EvpPkey, decltype(&EVP_PKEY_free_nid_disambig1_nid_postfix)> key(
        PEM_read_bio_PrivateKey_nid_disambig1_nid_postfix(bio.get(), nullptr, passwordCallback, userData),
        EVP_PKEY_free_nid_disambig1_nid_postfix);
    bio.reset();
    if (key.get() == nullptr) return nullptr;
    std::unique_ptr<LibreSsl3Rsa, decltype(&RSA_free_nid_disambig1_nid_postfix)> decoded(
        EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(key.get()), RSA_free_nid_disambig1_nid_postfix);
    key.reset();
    if (decoded.get() == nullptr) return nullptr;
    if (rsa != nullptr) {
        LibreSsl3Rsa* previous = nullptr;
        if (!CopyGuestInPreservingErrno(previous, rsa) || !GuestWritable_nid_no_patch(rsa, sizeof(previous))) {
            NotImplemented_nid_no_patch(__func__);
        }
        if (previous != nullptr) RSA_free_nid_disambig1_nid_postfix(previous);
        LibreSsl3Rsa* replacement = decoded.get();
        if (!CopyGuestOutPreservingErrno(rsa, replacement)) NotImplemented_nid_no_patch(__func__);
    }
    return decoded.release();
}

LibreSsl3EvpPkey* APS5_VABI PEM_read_bio_PUBKEY_nid_postfix(LibreSsl::Bio* bio, LibreSsl3EvpPkey** key,
    LibreSslPemPasswordCallback passwordCallback, void* userData) {
    std::string name;
    std::vector<unsigned char> data;
    const ClearOnExit clearData{data};
    int length = 0;
    if (!ReadKeyBytes(bio, PublicKeyLabel, name, data, length, passwordCallback, userData)) return nullptr;

    const unsigned char* cursor = data.data();
    LibreSsl3EvpPkey* ret = d2i_PUBKEY_nid_postfix(key, &cursor, length);
    if (ret == nullptr) PutPemError(ErrRAsn1Lib);
    return ret;
}

int APS5_VABI PEM_write_bio_PrivateKey_nid_postfix(LibreSsl::Bio* bio, LibreSsl3EvpPkey* key,
    const LibreSsl3EvpCipher* cipher, unsigned char* keyString, int keyLength,
    LibreSslPemPasswordCallback passwordCallback, void* userData) {
    if (key == nullptr) throw std::invalid_argument("PEM_write_bio_PrivateKey: null key");
    if (cipher == nullptr) return WritePkcs8PrivateKey(bio, key);
    return WriteEncryptedPkcs8PrivateKey(bio, key, cipher, keyString, keyLength, passwordCallback, userData);
}

}
