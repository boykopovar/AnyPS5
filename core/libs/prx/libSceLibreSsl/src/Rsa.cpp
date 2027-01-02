/* Derived from LibreSSL 2.5.4 (openbsd 2e2c612066aa993717528a0249c15c51128d61cb) src/lib/libcrypto/rsa/rsa_asn1.c
 * (rsa_asn1.c,v 1.13) */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2000.
 */
/* ====================================================================
 * Copyright (c) 2000-2005 The OpenSSL Project.  All rights reserved.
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
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/ObjectTable.hpp"
#include <algorithm>
#include <atomic>
#include <bit>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <stdexcept>
#include <string>
#include <vector>
#include "mbedtls/bignum.h"
#include "mbedtls/sha1.h"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/HostEntropy.hpp"
#include "PemReadBio.hpp"

struct LibreSslBignum {
    std::uint64_t* d;
    int top;
    int dmax;
    int neg;
    int flags;
};

static_assert(sizeof(LibreSslBignum) == 24);
static_assert(offsetof(LibreSslBignum, top) == 8);
static_assert(sizeof(LibreSslRsaMethod) == 112);
static_assert(offsetof(LibreSslRsaMethod, flags) == 72);
static_assert(sizeof(LibreSslRsa) == 152);
static_assert(offsetof(LibreSslRsa, meth) == 16);
static_assert(offsetof(LibreSslRsa, n) == 32);
static_assert(offsetof(LibreSslRsa, flags) == 108);

namespace {

using RsaCallback = int (APS5_VABI*)(LibreSslRsa* rsa);
using RsaCrypt = int (APS5_VABI*)(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding);
using RsaVerify = int (APS5_VABI*)(int type, const unsigned char* digest, unsigned int digestLength, const unsigned char* signature, unsigned int signatureLength, const LibreSslRsa* rsa);
using RsaSign = int (APS5_VABI*)(int type, const unsigned char* digest, unsigned int digestLength, unsigned char* signature, unsigned int* signatureLength, const LibreSslRsa* rsa);
using Words = std::vector<std::uint64_t>;

constexpr int OperationPublicEncrypt = 0;
constexpr int OperationPublicDecrypt = 1;
constexpr int OperationPrivateEncrypt = 2;
constexpr int OperationPrivateDecrypt = 3;
constexpr int OperationModExp = 4;
constexpr int OperationBignumModExp = 5;
constexpr int OperationInit = 6;
constexpr int OperationFinish = 7;
constexpr int RsaFlagCachePublic = 0x0002;
constexpr int RsaFlagCachePrivate = 0x0004;
constexpr int RsaFlagExternalPrivateKey = 0x0020;
constexpr int RsaFlagSignVerify = 0x0040;
constexpr int RsaFlagNoBlinding = 0x0080;
constexpr int RsaFlagNonFipsAllow = 0x0400;
constexpr int BignumFlagStaticData = 0x02;
constexpr int BignumFlagMalloced = 0x01;
constexpr int PaddingPkcs1 = 1;
constexpr int PaddingSslv23 = 2;
constexpr int PaddingNone = 3;
constexpr int PaddingOaep = 4;
constexpr int PaddingX931 = 5;
constexpr int MaxModulusBits = 16384;
constexpr int SmallModulusBits = 3072;
constexpr int MaxPublicExponentBits = 64;
constexpr int Sha1Bytes = 20;
constexpr int DigestMd5Sha1 = 114;
constexpr unsigned int Md5Sha1Bytes = 36;
constexpr int BlindingDraws = 33;

template<typename TFunction> TFunction Operation(const LibreSslRsaMethod& method, int index) {
    return reinterpret_cast<TFunction>(method.operations[index]);
}

void Wipe(void* data, std::size_t size) {
    auto* bytes = static_cast<volatile unsigned char*>(data);
    for (std::size_t index = 0; index < size; ++index) bytes[index] = 0;
}

void ClearFreeBignum(LibreSslBignum* number) {
    if (!number) return;
    if (number->d && !(number->flags & BignumFlagStaticData)) {
        if (number->dmax < 0) throw std::invalid_argument("BN_clear_free: negative word capacity");
        Wipe(number->d, static_cast<std::size_t>(number->dmax) * sizeof(number->d[0]));
        free_nid_postfix(number->d);
    }
    const bool allocated = number->flags & BignumFlagMalloced;
    Wipe(number, sizeof(LibreSslBignum));
    if (allocated) free_nid_postfix(number);
}

LibreSslBignum* NewBignum(const unsigned char* bytes, std::size_t length) {
    constexpr std::size_t maxWords = INT_MAX / (4 * 64);
    auto* number = static_cast<LibreSslBignum*>(malloc_nid_postfix(sizeof(LibreSslBignum)));
    if (!number) return nullptr;
    *number = {nullptr, 0, 0, 0, BignumFlagMalloced};
    if (!length) return number;
    const std::size_t words = (length - 1) / 8 + 1;
    if (words <= maxWords) number->d = static_cast<std::uint64_t*>(malloc_nid_postfix(words * sizeof(std::uint64_t)));
    if (!number->d) {
        ClearFreeBignum(number);
        return nullptr;
    }
    number->dmax = static_cast<int>(words);
    for (std::size_t word = 0; word < words; ++word) {
        std::uint64_t value = 0;
        for (std::size_t byte = 0; byte < 8; ++byte) {
            const std::size_t position = word * 8 + byte;
            if (position < length) value |= std::uint64_t(bytes[length - 1 - position]) << (8 * byte);
        }
        number->d[word] = value;
    }
    number->top = static_cast<int>(words);
    while (number->top > 0 && !number->d[number->top - 1]) --number->top;
    return number;
}

struct Element {
    int tag;
    int tagClass;
    bool constructed;
    bool indefinite;
    const unsigned char* content;
    long length;
    const unsigned char* end;
};

struct Cursor {
    const unsigned char* data;
    long length;
};

[[noreturn]] void UnsupportedEncoding(const char* function, const char* what) {
    NotImplemented_nid_no_patch((std::string(function) + ": BER " + what).c_str());
}

enum class Header { Read, Bad, TooLong };

Header ReadObjectHeader(const unsigned char* start, std::int64_t available, Element& element) {
    if (available <= 0) return Header::Bad;
    const unsigned char* data = start;
    std::int64_t remaining = available;
    const bool constructed = *data & 0x20;
    const int tagClass = *data & 0xC0;
    int tag = *data & 0x1F;
    if (tag == 0x1F) {
        ++data;
        if (--remaining == 0) return Header::Bad;
        long value = 0;
        while (*data & 0x80) {
            value = value << 7 | (*data++ & 0x7F);
            if (--remaining == 0) return Header::Bad;
            if (value > (INT_MAX >> 7)) return Header::Bad;
        }
        value = value << 7 | (*data++ & 0x7F);
        tag = static_cast<int>(value);
        if (--remaining == 0) return Header::Bad;
    } else {
        ++data;
        if (--remaining == 0) return Header::Bad;
    }
    int lengthBytes = static_cast<int>(remaining);
    if (lengthBytes-- < 1) return Header::Bad;
    bool indefinite = false;
    std::uint64_t length = 0;
    if (*data == 0x80) {
        indefinite = true;
        ++data;
    } else {
        unsigned count = *data & 0x7F;
        if (*data++ & 0x80) {
            if (lengthBytes < static_cast<int>(count)) return Header::Bad;
            while (count && !*data) {
                ++data;
                --count;
            }
            if (count > sizeof(std::uint64_t)) return Header::Bad;
            while (count-- > 0) length = length << 8 | *data++;
        } else {
            length = count;
        }
    }
    if (length > static_cast<std::uint64_t>(INT64_MAX)) return Header::Bad;
    if (indefinite && !constructed) return Header::Bad;
    const long header = data - start;
    if (length > static_cast<std::uint64_t>(available - header)) return Header::TooLong;
    element = {tag, tagClass, constructed, indefinite, data, static_cast<long>(length), data + length};
    return Header::Read;
}

bool ReadHeader(const unsigned char* start, std::int64_t available, Element& element) {
    return ReadObjectHeader(start, available, element) == Header::Read;
}

bool ReadTop(const unsigned char* data, std::int64_t length, int tag, Element& element) {
    return ReadHeader(data, length, element) && element.tag == tag && element.tagClass == 0;
}

enum class Field { Present, Absent, Failed };

Field ReadField(Cursor& cursor, int tag, Element& element) {
    if (!cursor.length) return Field::Absent;
    if (cursor.length >= 2 && !cursor.data[0] && !cursor.data[1]) return Field::Failed;
    if (!ReadHeader(cursor.data, cursor.length, element)) return Field::Failed;
    if (tag >= 0 && (element.tag != tag || element.tagClass != 0)) return Field::Failed;
    return Field::Present;
}

void Advance(Cursor& cursor, const Element& element) {
    cursor.length -= element.end - cursor.data;
    cursor.data = element.end;
}

bool ValidObject(const unsigned char* content, long length) {
    if (length <= 0 || length > INT_MAX || (content[length - 1] & 0x80)) return false;
    for (long index = 0; index < length; ++index)
        if (content[index] == 0x80 && (!index || !(content[index - 1] & 0x80))) return false;
    return true;
}

bool ValidObject(const Element& element) {
    return ValidObject(element.content, element.length);
}

constexpr int Asn1Library = 13;
constexpr int NestedAsn1Error = 58;
constexpr int BadObjectHeader = 102;
constexpr int BooleanIsWrongLength = 106;
constexpr int FieldMissing = 121;
constexpr int HeaderTooLong = 123;
constexpr int MissingEoc = 137;
constexpr int NullIsWrongLength = 144;
constexpr int SequenceLengthMismatch = 148;
constexpr int SequenceNotConstructed = 149;
constexpr int StringTooShort = 152;
constexpr int TooLong = 155;
constexpr int TypeNotConstructed = 156;
constexpr int UnexpectedEoc = 159;
constexpr int WrongTag = 168;
constexpr int NestedAsn1String = 197;
constexpr int BmpStringIsWrongLength = 214;
constexpr int UniversalStringIsWrongLength = 215;
constexpr int InvalidObjectEncoding = 216;

int ContentReason(int tag, const unsigned char* content, long length) {
    switch (tag) {
    case 1: return length == 1 ? 0 : BooleanIsWrongLength;
    case 3: return length >= 1 ? 0 : StringTooShort;
    case 5: return length == 0 ? 0 : NullIsWrongLength;
    case 6: return ValidObject(content, length) ? 0 : InvalidObjectEncoding;
    case 28: return length % 4 == 0 ? 0 : UniversalStringIsWrongLength;
    case 30: return length % 2 == 0 ? 0 : BmpStringIsWrongLength;
    default: return 0;
    }
}

int AnyReason(const Element& element, const char* function) {
    if (element.tagClass != 0) {
        if (element.indefinite) UnsupportedEncoding(function, "indefinite-length parameter");
        return 0;
    }
    if (element.tag == 16 || element.tag == 17) {
        if (!element.constructed) return TypeNotConstructed;
        if (element.indefinite) UnsupportedEncoding(function, "indefinite-length parameter");
        return 0;
    }
    if (element.constructed) UnsupportedEncoding(function, "constructed parameter");
    return ContentReason(element.tag, element.content, element.length);
}

bool ValidAny(const Element& element, const char* function) {
    return !AnyReason(element, function);
}

struct Algorithm {
    const unsigned char* object;
    long objectLength;
    bool parameter;
    bool nullParameter;
};

bool ReadSequence(Cursor& cursor, Element& element, const char* function) {
    if (ReadField(cursor, 16, element) != Field::Present || !element.constructed) return false;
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
    Cursor fields {sequence.content, sequence.length};
    Element object;
    if (!ReadPrimitive(fields, 6, object, function) || !ValidObject(object)) return false;
    algorithm = {object.content, object.length, false, false};
    if (fields.length) {
        Element parameter;
        if (ReadField(fields, -1, parameter) != Field::Present || !ValidAny(parameter, function)) return false;
        Advance(fields, parameter);
        algorithm.parameter = true;
        algorithm.nullParameter = parameter.tagClass == 0 && parameter.tag == 5;
    }
    return !fields.length;
}

bool ValidAttributeValues(const Element& set, const char* function) {
    if (set.indefinite) UnsupportedEncoding(function, "indefinite-length attribute SET");
    Cursor values {set.content, set.length};
    while (values.length) {
        Element value;
        if (ReadField(values, -1, value) != Field::Present || !ValidAny(value, function)) return false;
        Advance(values, value);
    }
    return true;
}

bool ValidAttribute(Cursor& cursor, const char* function) {
    Element sequence;
    if (!ReadSequence(cursor, sequence, function)) return false;
    Advance(cursor, sequence);
    Cursor fields {sequence.content, sequence.length};
    Element object;
    if (ReadField(fields, 6, object) != Field::Present || object.constructed || !ValidObject(object)) return false;
    Advance(fields, object);
    Element values;
    if (ReadField(fields, 17, values) != Field::Present || !ValidAttributeValues(values, function)) return false;
    Advance(fields, values);
    return !fields.length;
}

bool ValidAttributes(const Element& attributes, const char* function) {
    if (attributes.indefinite) UnsupportedEncoding(function, "indefinite-length PKCS#8 attributes");
    Cursor entries {attributes.content, attributes.length};
    while (entries.length)
        if (!ValidAttribute(entries, function)) return false;
    return true;
}

bool Asn1Fail(std::initializer_list<int> reasons) {
    for (const int reason : reasons) LibreSslPutError_nid_no_patch(Asn1Library, 0xfff, reason, __FILE__, __LINE__);
    return false;
}

bool CheckHeader(Cursor& cursor, int tag, Element& element) {
    switch (ReadObjectHeader(cursor.data, cursor.length, element)) {
    case Header::Bad: return Asn1Fail({HeaderTooLong, BadObjectHeader});
    case Header::TooLong: return Asn1Fail({TooLong, BadObjectHeader});
    case Header::Read: break;
    }
    if (tag >= 0 && (element.tag != tag || element.tagClass != 0)) return Asn1Fail({WrongTag});
    return true;
}

bool AtEndOfContents(const Cursor& cursor) {
    return cursor.length >= 2 && !cursor.data[0] && !cursor.data[1];
}

bool SkipEndOfContents(Cursor& cursor) {
    if (!AtEndOfContents(cursor)) return false;
    cursor.data += 2;
    cursor.length -= 2;
    return true;
}

void MoveTo(Cursor& cursor, const unsigned char* position) {
    cursor.length -= position - cursor.data;
    cursor.data = position;
}

Cursor Contents(const Cursor& cursor, const Element& element) {
    if (!element.indefinite) return {element.content, element.length};
    return {element.content, cursor.length - (element.content - cursor.data)};
}

constexpr int MaxStringNesting = 5;
constexpr int OtherType = -3;

bool CollectString(Cursor& cursor, bool indefinite, int depth, std::vector<unsigned char>& output) {
    while (cursor.length > 0) {
        if (SkipEndOfContents(cursor)) {
            if (!indefinite) return Asn1Fail({UnexpectedEoc});
            return true;
        }
        Element element;
        if (!CheckHeader(cursor, -1, element)) return Asn1Fail({NestedAsn1Error});
        Cursor contents = Contents(cursor, element);
        if (element.constructed) {
            if (depth >= MaxStringNesting) return Asn1Fail({NestedAsn1String});
            if (!CollectString(contents, element.indefinite, depth + 1, output)) return false;
        } else {
            output.insert(output.end(), element.content, element.end);
            MoveTo(contents, element.end);
        }
        MoveTo(cursor, contents.data);
    }
    if (indefinite) return Asn1Fail({MissingEoc});
    return true;
}

bool FindEnd(Cursor& cursor) {
    int expected = 1;
    while (cursor.length > 0) {
        if (SkipEndOfContents(cursor)) {
            if (!--expected) return true;
            continue;
        }
        Element element;
        if (!CheckHeader(cursor, -1, element)) return Asn1Fail({NestedAsn1Error});
        if (element.indefinite) ++expected;
        MoveTo(cursor, element.indefinite ? element.content : element.end);
    }
    return Asn1Fail({MissingEoc});
}

Field NextField(Cursor& fields, bool& endOfContents) {
    if (!fields.length) return Field::Absent;
    if (!AtEndOfContents(fields)) return Field::Present;
    if (!endOfContents) {
        Asn1Fail({UnexpectedEoc});
        return Field::Failed;
    }
    SkipEndOfContents(fields);
    endOfContents = false;
    return Field::Absent;
}

bool OpenSequence(Cursor& cursor, Cursor& fields, bool& indefinite) {
    Element sequence;
    if (!CheckHeader(cursor, 16, sequence)) return Asn1Fail({NestedAsn1Error});
    if (!sequence.constructed) return Asn1Fail({SequenceNotConstructed});
    fields = Contents(cursor, sequence);
    indefinite = sequence.indefinite;
    return true;
}

bool CloseSequence(Cursor& cursor, Cursor& fields, bool indefinite, bool endOfContents, bool missing) {
    if (endOfContents && !SkipEndOfContents(fields)) return Asn1Fail({MissingEoc});
    if (!indefinite && fields.length) return Asn1Fail({SequenceLengthMismatch});
    if (missing) return Asn1Fail({FieldMissing});
    MoveTo(cursor, fields.data);
    return true;
}

bool DecodeContents(Cursor& fields, int tag, std::vector<unsigned char>& output) {
    Element element;
    if (!CheckHeader(fields, tag, element)) return Asn1Fail({NestedAsn1Error});
    Cursor contents = Contents(fields, element);
    if (element.constructed) {
        if (!CollectString(contents, element.indefinite, 0, output)) return false;
    } else {
        output.assign(element.content, element.end);
        MoveTo(contents, element.end);
    }
    MoveTo(fields, contents.data);
    return true;
}

struct DigestInfo {
    std::vector<unsigned char> object;
    bool parameter = false;
    bool nullParameter = false;
    std::vector<unsigned char> digest;
};

bool DecodeParameter(Cursor& fields, DigestInfo& info) {
    Element element;
    if (!CheckHeader(fields, -1, element)) return Asn1Fail({NestedAsn1Error});
    const int type = element.tagClass ? OtherType : element.tag;
    Cursor contents = Contents(fields, element);
    if (type == 16 || type == 17 || type == OtherType) {
        if (type != OtherType && !element.constructed) return Asn1Fail({TypeNotConstructed});
        if (!element.indefinite) MoveTo(contents, element.end);
        else if (!FindEnd(contents)) return false;
    } else {
        std::vector<unsigned char> value;
        if (!element.constructed) {
            value.assign(element.content, element.end);
            MoveTo(contents, element.end);
        } else if (!CollectString(contents, element.indefinite, 0, value)) {
            return false;
        }
        if (const int reason = ContentReason(type, value.data(), static_cast<long>(value.size()))) return Asn1Fail({reason});
    }
    MoveTo(fields, contents.data);
    info.parameter = true;
    info.nullParameter = type == 5;
    return true;
}

bool DecodeAlgorithm(Cursor& cursor, DigestInfo& info) {
    Cursor fields;
    bool indefinite = false;
    if (!OpenSequence(cursor, fields, indefinite)) return false;
    bool endOfContents = indefinite;
    Field field = NextField(fields, endOfContents);
    const bool missing = field == Field::Absent;
    if (field == Field::Present) {
        if (!DecodeContents(fields, 6, info.object)) return Asn1Fail({NestedAsn1Error});
        if (!ValidObject(info.object.data(), static_cast<long>(info.object.size()))) return Asn1Fail({InvalidObjectEncoding, NestedAsn1Error});
        field = NextField(fields, endOfContents);
        if (field == Field::Present && !DecodeParameter(fields, info)) return Asn1Fail({NestedAsn1Error});
    }
    if (field == Field::Failed) return false;
    return CloseSequence(cursor, fields, indefinite, endOfContents, missing);
}

bool DecodeDigestInfo(const unsigned char* data, long length, DigestInfo& info, const unsigned char*& end) {
    Cursor cursor {data, length};
    Cursor fields;
    bool indefinite = false;
    if (!OpenSequence(cursor, fields, indefinite)) return false;
    bool endOfContents = indefinite;
    Field field = NextField(fields, endOfContents);
    if (field == Field::Present) {
        if (!DecodeAlgorithm(fields, info)) return Asn1Fail({NestedAsn1Error});
        field = NextField(fields, endOfContents);
        if (field == Field::Present && !DecodeContents(fields, 4, info.digest)) return Asn1Fail({NestedAsn1Error});
    }
    if (field == Field::Failed) return false;
    if (!CloseSequence(cursor, fields, indefinite, endOfContents, field == Field::Absent)) return false;
    end = cursor.data;
    return true;
}

void RejectAddedObject(const Algorithm& algorithm, const char* function) {
    const LibreSslAsn1Object object {nullptr, nullptr, 0, static_cast<int>(algorithm.objectLength), algorithm.object, 0};
    if (LibreSslAddedObjectNid_nid_no_patch(&object)) NotImplemented_nid_no_patch((std::string(function) + ": an object registered by OBJ_create").c_str());
}

template<std::size_t Size> bool SameObject(const Algorithm& algorithm, const unsigned char (&object)[Size]) {
    return algorithm.objectLength == static_cast<long>(Size) && !std::memcmp(algorithm.object, object, Size);
}

constexpr unsigned char RsaEncryptionObject[] {0x2A, 0x86, 0x48, 0x86, 0xF7, 0x0D, 0x01, 0x01, 0x01};
constexpr unsigned char RsaObject[] {0x55, 0x08, 0x01, 0x01};

LibreSslRsa* DecodeRsaPublicKey(const unsigned char* data, long length, const char* function) {
    Element sequence;
    if (!ReadTop(data, length, 16, sequence) || !sequence.constructed) return nullptr;
    if (sequence.indefinite) UnsupportedEncoding(function, "indefinite-length SEQUENCE");
    Cursor fields {sequence.content, sequence.length};
    Element modulus;
    Element exponent;
    if (!ReadPrimitive(fields, 2, modulus, function) || !ReadPrimitive(fields, 2, exponent, function) || fields.length) return nullptr;
    auto* rsa = RSA_new_nid_postfix();
    if (!rsa) return nullptr;
    rsa->n = NewBignum(modulus.content, static_cast<std::size_t>(modulus.length));
    rsa->e = rsa->n ? NewBignum(exponent.content, static_cast<std::size_t>(exponent.length)) : nullptr;
    if (!rsa->e) {
        RSA_free_nid_postfix(rsa);
        return nullptr;
    }
    return rsa;
}

const LibreSslBignum& RequireNumber(const void* number, const char* function, const char* name) {
    if (!number) throw std::invalid_argument(std::string(function) + ": null " + name);
    const auto& value = *static_cast<const LibreSslBignum*>(number);
    if (value.top < 0 || value.top > INT_MAX / 64) throw std::invalid_argument(std::string(function) + ": " + name + " word count " + std::to_string(value.top));
    if (value.top && !value.d) throw std::invalid_argument(std::string(function) + ": null " + name + " words");
    if (value.neg) NotImplemented_nid_no_patch((std::string(function) + ": negative " + name).c_str());
    return value;
}

int Bits(const LibreSslBignum& value) {
    if (!value.top) return 0;
    return (value.top - 1) * 64 + static_cast<int>(std::bit_width(value.d[value.top - 1]));
}

int Compare(const std::uint64_t* left, int leftTop, const std::uint64_t* right, int rightTop) {
    if (leftTop != rightTop) return leftTop - rightTop;
    for (int index = leftTop - 1; index >= 0; --index)
        if (left[index] != right[index]) return left[index] > right[index] ? 1 : -1;
    return 0;
}

Words FromBytes(const unsigned char* bytes, std::size_t length) {
    Words words((length + 7) / 8);
    for (std::size_t position = 0; position < length; ++position) words[position / 8] |= std::uint64_t(bytes[length - 1 - position]) << (8 * (position % 8));
    while (!words.empty() && !words.back()) words.pop_back();
    return words;
}

std::vector<unsigned char> ToBytes(const Words& words) {
    std::size_t length = words.size() * 8;
    if (!words.empty()) length -= static_cast<std::size_t>(std::countl_zero(words.back()) / 8);
    std::vector<unsigned char> bytes(length);
    for (std::size_t position = 0; position < length; ++position) bytes[length - 1 - position] = static_cast<unsigned char>(words[position / 8] >> (8 * (position % 8)));
    return bytes;
}

Words SubtractFromModulus(const LibreSslBignum& modulus, const Words& value) {
    Words difference(modulus.d, modulus.d + modulus.top);
    std::uint64_t borrow = 0;
    for (std::size_t index = 0; index < difference.size(); ++index) {
        const std::uint64_t subtrahend = index < value.size() ? value[index] : 0;
        const std::uint64_t word = difference[index];
        difference[index] = word - subtrahend - borrow;
        borrow = word < subtrahend || (word == subtrahend && borrow) ? 1 : 0;
    }
    while (!difference.empty() && !difference.back()) difference.pop_back();
    return difference;
}

bool ModExp(const Words& base, const LibreSslBignum& exponent, const LibreSslBignum& modulus, Words& result) {
    if (!modulus.top || !(modulus.d[0] & 1)) return false;
    if (!Bits(exponent)) {
        result = modulus.top == 1 && modulus.d[0] == 1 ? Words {} : Words {1};
        return true;
    }
    if (Bits(modulus) > MBEDTLS_MPI_MAX_BITS) NotImplemented_nid_no_patch("BN_mod_exp_mont_ct: a modulus over 8192 bits");
    mbedtls_mpi value, power, mod, output;
    for (auto* number : {&value, &power, &mod, &output}) mbedtls_mpi_init(number);
    int status = mbedtls_mpi_read_binary_le(&value, reinterpret_cast<const unsigned char*>(base.data()), base.size() * 8);
    if (!status) status = mbedtls_mpi_read_binary_le(&power, reinterpret_cast<const unsigned char*>(exponent.d), static_cast<std::size_t>(exponent.top) * 8);
    if (!status) status = mbedtls_mpi_read_binary_le(&mod, reinterpret_cast<const unsigned char*>(modulus.d), static_cast<std::size_t>(modulus.top) * 8);
    if (!status) status = mbedtls_mpi_exp_mod(&output, &value, &power, &mod, nullptr);
    if (!status) {
        result.assign((mbedtls_mpi_size(&output) + 7) / 8, 0);
        status = mbedtls_mpi_write_binary_le(&output, reinterpret_cast<unsigned char*>(result.data()), result.size() * 8);
        while (!result.empty() && !result.back()) result.pop_back();
    }
    for (auto* number : {&value, &power, &mod, &output}) mbedtls_mpi_free(number);
    return !status;
}

void RequireBuffer(const void* buffer, long length, const char* function, const char* name) {
    if (length > 0 && !buffer) throw std::invalid_argument(std::string(function) + ": null " + name);
}

bool Mgf1Sha1(unsigned char* mask, long length, const unsigned char* seed, long seedLength) {
    mbedtls_sha1_context context;
    mbedtls_sha1_init(&context);
    bool done = true;
    for (std::uint32_t counter = 0; done && length > 0; ++counter) {
        const unsigned char count[4] {static_cast<unsigned char>(counter >> 24), static_cast<unsigned char>(counter >> 16), static_cast<unsigned char>(counter >> 8), static_cast<unsigned char>(counter)};
        unsigned char digest[Sha1Bytes];
        done = !mbedtls_sha1_starts(&context) && !mbedtls_sha1_update(&context, seed, static_cast<std::size_t>(seedLength)) &&
            !mbedtls_sha1_update(&context, count, sizeof(count)) && !mbedtls_sha1_finish(&context, digest);
        const long part = length < Sha1Bytes ? length : Sha1Bytes;
        std::memcpy(mask, digest, static_cast<std::size_t>(part));
        mask += part;
        length -= part;
    }
    mbedtls_sha1_free(&context);
    return done;
}

int AddPkcs1Type2(unsigned char* to, int size, const unsigned char* from, int length, const char* function) {
    if (length > size - 11) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 110, __FILE__, __LINE__);
        return 0;
    }
    if (length < 0) throw std::invalid_argument(std::string(function) + ": negative input length");
    RequireBuffer(from, length, function, "input");
    to[0] = 0;
    to[1] = 2;
    unsigned char* padding = to + 2;
    const int random = size - 3 - length;
    HostEntropy_nid_no_patch(padding, static_cast<std::size_t>(random));
    for (int index = 0; index < random; ++index, ++padding)
        while (!*padding) HostEntropy_nid_no_patch(padding, 1);
    *padding++ = 0;
    if (length) std::memcpy(padding, from, static_cast<std::size_t>(length));
    return 1;
}

int AddSslv23(unsigned char* to, int size, const unsigned char* from, int length, const char* function) {
    if (length > size - 11) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 110, __FILE__, __LINE__);
        return 0;
    }
    if (length < 0) throw std::invalid_argument(std::string(function) + ": negative input length");
    RequireBuffer(from, length, function, "input");
    to[0] = 0;
    to[1] = 2;
    unsigned char* padding = to + 2;
    const int random = size - 3 - 8 - length;
    HostEntropy_nid_no_patch(padding, static_cast<std::size_t>(random));
    for (int index = 0; index < random; ++index, ++padding)
        while (!*padding) HostEntropy_nid_no_patch(padding, 1);
    std::memset(padding, 3, 8);
    padding += 8;
    *padding++ = 0;
    if (length) std::memcpy(padding, from, static_cast<std::size_t>(length));
    return 1;
}

int AddOaep(unsigned char* to, int size, const unsigned char* from, int length, const char* function) {
    const int encoded = size - 1;
    if (length > encoded - 2 * Sha1Bytes - 1) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 110, __FILE__, __LINE__);
        return 0;
    }
    if (encoded < 2 * Sha1Bytes + 1) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 120, __FILE__, __LINE__);
        return 0;
    }
    if (length < 0) throw std::invalid_argument(std::string(function) + ": negative input length");
    RequireBuffer(from, length, function, "input");
    to[0] = 0;
    unsigned char* seed = to + 1;
    unsigned char* block = to + Sha1Bytes + 1;
    static constexpr unsigned char empty[1] {};
    if (mbedtls_sha1(empty, 0, block)) return 0;
    std::memset(block + Sha1Bytes, 0, static_cast<std::size_t>(encoded - length - 2 * Sha1Bytes - 1));
    block[encoded - length - Sha1Bytes - 1] = 0x01;
    if (length) std::memcpy(block + encoded - length - Sha1Bytes, from, static_cast<std::size_t>(length));
    HostEntropy_nid_no_patch(seed, Sha1Bytes);
    std::vector<unsigned char> blockMask(static_cast<std::size_t>(encoded - Sha1Bytes));
    if (!Mgf1Sha1(blockMask.data(), encoded - Sha1Bytes, seed, Sha1Bytes)) return 0;
    for (int index = 0; index < encoded - Sha1Bytes; ++index) block[index] ^= blockMask[static_cast<std::size_t>(index)];
    unsigned char seedMask[Sha1Bytes];
    if (!Mgf1Sha1(seedMask, Sha1Bytes, block, encoded - Sha1Bytes)) return 0;
    for (int index = 0; index < Sha1Bytes; ++index) seed[index] ^= seedMask[index];
    return 1;
}

int AddNone(unsigned char* to, int size, const unsigned char* from, int length, const char* function) {
    if (length > size) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 110, __FILE__, __LINE__);
        return 0;
    }
    if (length < size) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 122, __FILE__, __LINE__);
        return 0;
    }
    RequireBuffer(from, length, function, "input");
    std::memcpy(to, from, static_cast<std::size_t>(length));
    return 1;
}

int CheckX931(unsigned char* to, const unsigned char* from, int length, int modulusLength, const char* function) {
    if (modulusLength != length || (from[0] != 0x6A && from[0] != 0x6B)) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 137, __FILE__, __LINE__);
        return -1;
    }
    const unsigned char* data = from + 1;
    int remaining;
    if (from[0] == 0x6B) {
        remaining = length - 3;
        int index = 0;
        for (; index < remaining; ++index) {
            const unsigned char byte = *data++;
            if (byte == 0xBA) break;
            if (byte != 0xBB) {
                LibreSslPutError_nid_no_patch(4, 0xfff, 138, __FILE__, __LINE__);
                return -1;
            }
        }
        if (index == 0) {
            LibreSslPutError_nid_no_patch(4, 0xfff, 138, __FILE__, __LINE__);
            return -1;
        }
        remaining -= index;
    } else {
        remaining = length - 2;
    }
    if (remaining < 0 || data[remaining] != 0xCC) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 139, __FILE__, __LINE__);
        return -1;
    }
    RequireBuffer(to, remaining, function, "output");
    if (remaining) std::memcpy(to, data, static_cast<std::size_t>(remaining));
    return remaining;
}

int CheckPkcs1Type1(unsigned char* to, int size, const unsigned char* from, int length, int modulusLength, const char* function) {
    if (modulusLength != length + 1 || !length || from[0] != 0x01) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 106, __FILE__, __LINE__);
        return -1;
    }
    const unsigned char* data = from + 1;
    int remaining = length - 1;
    int index = 0;
    for (; index < remaining; ++index, ++data) {
        if (*data == 0xFF) continue;
        if (*data) {
            LibreSslPutError_nid_no_patch(4, 0xfff, 102, __FILE__, __LINE__);
            return -1;
        }
        ++data;
        break;
    }
    if (index == remaining) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 113, __FILE__, __LINE__);
        return -1;
    }
    if (index < 8) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 103, __FILE__, __LINE__);
        return -1;
    }
    remaining -= index + 1;
    if (remaining > size) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 109, __FILE__, __LINE__);
        return -1;
    }
    RequireBuffer(to, remaining, function, "output");
    if (remaining) std::memcpy(to, data, static_cast<std::size_t>(remaining));
    return remaining;
}

int CheckNone(unsigned char* to, int size, const unsigned char* from, int length, const char* function) {
    if (length > size) return -1;
    RequireBuffer(to, size, function, "output");
    std::memset(to, 0, static_cast<std::size_t>(size - length));
    if (length) std::memcpy(to + size - length, from, static_cast<std::size_t>(length));
    return size;
}

int APS5_VABI DefaultModExp(void*, const void*, LibreSslRsa*, void*);
int APS5_VABI DefaultBignumModExp(void*, const void*, const void*, const void*, void*, void*);
int ByteCount(const LibreSslBignum* number, const char* function);

bool UsablePublicKey(const LibreSslRsa* rsa, const char* function, const LibreSslBignum*& modulus, const LibreSslBignum*& exponent) {
    if (!rsa) throw std::invalid_argument(std::string(function) + ": null key");
    modulus = &RequireNumber(rsa->n, function, "modulus");
    const int bits = Bits(*modulus);
    if (bits > MaxModulusBits) return false;
    exponent = &RequireNumber(rsa->e, function, "exponent");
    if (Compare(modulus->d, modulus->top, exponent->d, exponent->top) <= 0) return false;
    return bits <= SmallModulusBits || Bits(*exponent) <= MaxPublicExponentBits;
}

bool PublicOperation(const LibreSslRsa& rsa, const Words& value, const LibreSslBignum& exponent, const LibreSslBignum& modulus, Words& result, const char* function) {
    if (!rsa.meth) throw std::invalid_argument(std::string(function) + ": null method");
    if (rsa.meth->operations[OperationBignumModExp] != reinterpret_cast<void*>(DefaultBignumModExp))
        NotImplemented_nid_no_patch((std::string(function) + ": a method with its own bn_mod_exp").c_str());
    return ModExp(value, exponent, modulus, result);
}

int APS5_VABI DefaultPublicEncrypt(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    constexpr const char* function = "RSA_eay_public_encrypt";
    const LibreSslBignum* modulus;
    const LibreSslBignum* exponent;
    if (!UsablePublicKey(rsa, function, modulus, exponent)) {
        LibreSslPutError_nid_no_patch(4, 0xfff, Bits(*modulus) > MaxModulusBits ? 105 : 101, __FILE__, __LINE__);
        return -1;
    }
    const int size = (Bits(*modulus) + 7) / 8;
    std::vector<unsigned char> block(static_cast<std::size_t>(size));
    int padded = 0;
    switch (padding) {
    case PaddingPkcs1:
        padded = AddPkcs1Type2(block.data(), size, from, length, function);
        break;
    case PaddingOaep:
        padded = AddOaep(block.data(), size, from, length, function);
        break;
    case PaddingSslv23:
        padded = AddSslv23(block.data(), size, from, length, function);
        break;
    case PaddingNone:
        padded = AddNone(block.data(), size, from, length, function);
        break;
    default:
        LibreSslPutError_nid_no_patch(4, 0xfff, 118, __FILE__, __LINE__);
        return -1;
    }
    if (padded <= 0) return -1;
    const auto value = FromBytes(block.data(), block.size());
    if (Compare(value.data(), static_cast<int>(value.size()), modulus->d, modulus->top) >= 0) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 132, __FILE__, __LINE__);
        return -1;
    }
    Words result;
    if (!PublicOperation(*rsa, value, *exponent, *modulus, result, function)) return -1;
    const auto bytes = ToBytes(result);
    RequireBuffer(to, size, function, "output");
    std::memset(to, 0, static_cast<std::size_t>(size) - bytes.size());
    std::memcpy(to + size - bytes.size(), bytes.data(), bytes.size());
    return size;
}

int APS5_VABI DefaultPublicDecrypt(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    constexpr const char* function = "RSA_eay_public_decrypt";
    const LibreSslBignum* modulus;
    const LibreSslBignum* exponent;
    if (!UsablePublicKey(rsa, function, modulus, exponent)) {
        LibreSslPutError_nid_no_patch(4, 0xfff, Bits(*modulus) > MaxModulusBits ? 105 : 101, __FILE__, __LINE__);
        return -1;
    }
    const int size = (Bits(*modulus) + 7) / 8;
    if (length > size) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 108, __FILE__, __LINE__);
        return -1;
    }
    if (length < 0) return -1;
    RequireBuffer(from, length, function, "input");
    const auto value = FromBytes(from, static_cast<std::size_t>(length));
    if (Compare(value.data(), static_cast<int>(value.size()), modulus->d, modulus->top) >= 0) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 132, __FILE__, __LINE__);
        return -1;
    }
    Words result;
    if (!PublicOperation(*rsa, value, *exponent, *modulus, result, function)) return -1;
    if (padding == PaddingX931 && ((result.empty() ? 0 : result[0]) & 0xf) != 12) result = SubtractFromModulus(*modulus, result);
    const auto bytes = ToBytes(result);
    switch (padding) {
    case PaddingPkcs1:
        if (const int pkcs1 = CheckPkcs1Type1(to, size, bytes.data(), static_cast<int>(bytes.size()), size, function); pkcs1 >= 0) return pkcs1;
        break;
    case PaddingX931:
        if (const int x931 = CheckX931(to, bytes.data(), static_cast<int>(bytes.size()), size, function); x931 >= 0) return x931;
        break;
    case PaddingNone:
        if (const int none = CheckNone(to, size, bytes.data(), static_cast<int>(bytes.size()), function); none >= 0) return none;
        break;
    default:
        LibreSslPutError_nid_no_patch(4, 0xfff, 118, __FILE__, __LINE__);
        return -1;
    }
    LibreSslPutError_nid_no_patch(4, 0xfff, 114, __FILE__, __LINE__);
    return -1;
}

std::uint64_t DerLengthBytes(std::uint64_t length) {
    std::uint64_t bytes = 1;
    if (length > 127)
        for (; length; length >>= 8) ++bytes;
    return bytes;
}

void AppendDerHeader(std::vector<unsigned char>& output, unsigned char tag, std::uint64_t length) {
    output.push_back(tag);
    if (length <= 127) {
        output.push_back(static_cast<unsigned char>(length));
        return;
    }
    const auto count = DerLengthBytes(length) - 1;
    output.push_back(static_cast<unsigned char>(0x80 | count));
    for (auto index = count; index-- > 0;) output.push_back(static_cast<unsigned char>(length >> (8 * index)));
}

int Asn1ObjectSize(bool indefinite, int length) {
    unsigned int size = static_cast<unsigned int>(length) + 1;
    if (indefinite) return static_cast<int>(size + 3);
    ++size;
    if (length > 127)
        for (int rest = length; rest > 0; rest >>= 8) ++size;
    return static_cast<int>(size);
}

int Asn1Sum(int first, int second) {
    return static_cast<int>(static_cast<unsigned int>(first) + static_cast<unsigned int>(second));
}

int VerifyDigestInfo(int type, const unsigned char* digest, unsigned int digestLength, const unsigned char* data, long length, const char* function) {
    DigestInfo info;
    const unsigned char* end = nullptr;
    if (!DecodeDigestInfo(data, length, info, end)) return 0;
    if (end != data + length) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 104, __FILE__, __LINE__);
        return 0;
    }
    if (info.parameter && !info.nullParameter) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 104, __FILE__, __LINE__);
        return 0;
    }
    const LibreSslAsn1Object object {nullptr, nullptr, 0, static_cast<int>(info.object.size()), info.object.data(), 0};
    if (LibreSslObjectNid_nid_no_patch(&object) != type) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 100, __FILE__, __LINE__);
        return 0;
    }
    if (info.digest.size() != digestLength) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 104, __FILE__, __LINE__);
        return 0;
    }
    RequireBuffer(digest, digestLength, function, "digest");
    if (!digestLength || !std::memcmp(digest, info.digest.data(), digestLength)) return 1;
    LibreSslPutError_nid_no_patch(4, 0xfff, 104, __FILE__, __LINE__);
    return 0;
}

const LibreSslBignum& RequireNormal(const void* number, const char* function, const char* name) {
    const auto& value = RequireNumber(number, function, name);
    if (value.top && !value.d[value.top - 1]) NotImplemented_nid_no_patch((std::string(function) + ": a non-normalised " + name).c_str());
    return value;
}

bool CheckedModExp(const Words& base, const LibreSslBignum& exponent, const LibreSslBignum& modulus, Words& result) {
    if (modulus.top && (modulus.d[0] & 1) && Bits(modulus) <= MBEDTLS_MPI_MAX_BITS && Bits(exponent) > MBEDTLS_MPI_MAX_BITS)
        NotImplemented_nid_no_patch("BN_mod_exp_mont_ct: an exponent over 8192 bits");
    return ModExp(base, exponent, modulus, result);
}

bool MethodModExp(const LibreSslRsa& rsa, const Words& value, const LibreSslBignum& exponent, const LibreSslBignum& modulus, const void* montgomery, Words& result, const char* function) {
    if (!rsa.meth) throw std::invalid_argument(std::string(function) + ": null method");
    if (rsa.meth->operations[OperationBignumModExp] != reinterpret_cast<void*>(DefaultBignumModExp))
        NotImplemented_nid_no_patch((std::string(function) + ": a method with its own bn_mod_exp").c_str());
    if (montgomery) NotImplemented_nid_no_patch((std::string(function) + ": a Montgomery context set by the caller").c_str());
    return CheckedModExp(value, exponent, modulus, result);
}

Words Value(const LibreSslBignum& number) {
    return Words(number.d, number.d + number.top);
}

void CheckSize(int status, const char* function) {
    if (status) NotImplemented_nid_no_patch((std::string(function) + ": a number over the mbedtls size limits").c_str());
}

struct Mpi {
    mbedtls_mpi value;

    Mpi() {
        mbedtls_mpi_init(&value);
    }

    Mpi(const std::uint64_t* words, std::size_t count, const char* function) : Mpi() {
        CheckSize(mbedtls_mpi_read_binary_le(&value, reinterpret_cast<const unsigned char*>(words), count * 8), function);
    }

    Mpi(const Words& words, const char* function) : Mpi(words.data(), words.size(), function) {}

    Mpi(const LibreSslBignum& number, const char* function) : Mpi(number.d, static_cast<std::size_t>(number.top), function) {}

    Mpi(const Mpi&) = delete;
    Mpi& operator=(const Mpi&) = delete;

    ~Mpi() {
        mbedtls_mpi_free(&value);
    }

    Words Get(const char* function) const {
        Words words((mbedtls_mpi_size(&value) + 7) / 8);
        CheckSize(mbedtls_mpi_write_binary_le(&value, reinterpret_cast<unsigned char*>(words.data()), words.size() * 8), function);
        while (!words.empty() && !words.back()) words.pop_back();
        return words;
    }
};

Words Remainder(const Words& value, const LibreSslBignum& modulus, const char* function) {
    Mpi number(value, function), divisor(modulus, function), result;
    CheckSize(mbedtls_mpi_mod_mpi(&result.value, &number.value, &divisor.value), function);
    return result.Get(function);
}

Words MultiplyRemainder(const Words& left, const Words& right, const LibreSslBignum& modulus, const char* function) {
    Mpi first(left, function), second(right, function), divisor(modulus, function), product, result;
    CheckSize(mbedtls_mpi_mul_mpi(&product.value, &first.value, &second.value), function);
    CheckSize(mbedtls_mpi_mod_mpi(&result.value, &product.value, &divisor.value), function);
    return result.Get(function);
}

Words Difference(const Words& larger, const Words& smaller, const char* function) {
    Mpi first(larger, function), second(smaller, function), result;
    CheckSize(mbedtls_mpi_sub_abs(&result.value, &first.value, &second.value), function);
    return result.Get(function);
}

bool Inverse(const Mpi& value, const Mpi& modulus, Words& result, const char* function) {
    Mpi inverse;
    const int status = mbedtls_mpi_inv_mod(&inverse.value, &value.value, &modulus.value);
    if (status == MBEDTLS_ERR_MPI_NOT_ACCEPTABLE) return false;
    CheckSize(status, function);
    result = inverse.Get(function);
    return true;
}

bool MontgomeryContext(const void* cached, const LibreSslBignum& modulus, const char* function) {
    if (cached) NotImplemented_nid_no_patch((std::string(function) + ": a Montgomery context set by the caller").c_str());
    if (!modulus.top) NotImplemented_nid_no_patch((std::string(function) + ": a Montgomery context for a zero modulus").c_str());
    return modulus.d[0] & 1;
}

bool PublicExponent(const LibreSslRsa& rsa, Words& exponent, const char* function) {
    if (!rsa.d || !rsa.p || !rsa.q) return false;
    const auto& privateExponent = RequireNormal(rsa.d, function, "private exponent");
    const auto& p = RequireNormal(rsa.p, function, "p");
    const auto& q = RequireNormal(rsa.q, function, "q");
    Mpi first(p, function), second(q, function), order, number(privateExponent, function);
    CheckSize(p.top ? mbedtls_mpi_sub_int(&first.value, &first.value, 1) : mbedtls_mpi_lset(&first.value, 1), function);
    CheckSize(q.top ? mbedtls_mpi_sub_int(&second.value, &second.value, 1) : mbedtls_mpi_lset(&second.value, 1), function);
    CheckSize(mbedtls_mpi_mul_mpi(&order.value, &first.value, &second.value), function);
    if (!mbedtls_mpi_cmp_int(&order.value, 0)) return false;
    if (!mbedtls_mpi_cmp_int(&order.value, 1)) {
        exponent.clear();
        return true;
    }
    return Inverse(number, order, exponent, function);
}

Words RandomBelow(const LibreSslBignum& modulus) {
    const int bits = Bits(modulus);
    std::vector<unsigned char> bytes(static_cast<std::size_t>((bits + 7) / 8));
    for (;;) {
        HostEntropy_nid_no_patch(bytes.data(), bytes.size());
        if (bits % 8) bytes[0] &= static_cast<unsigned char>((1u << (bits % 8)) - 1);
        auto value = FromBytes(bytes.data(), bytes.size());
        if (Compare(value.data(), static_cast<int>(value.size()), modulus.d, modulus.top) < 0) return value;
    }
}

struct Blinding {
    Words factor;
    Words unblind;
    bool known;
};

bool SetupBlinding(const LibreSslRsa& rsa, const LibreSslBignum& modulus, Blinding& blinding, const char* function) {
    if (rsa.blinding) NotImplemented_nid_no_patch((std::string(function) + ": a blinding set by the caller").c_str());
    Words derived;
    LibreSslBignum derivedNumber {};
    const LibreSslBignum* exponent = &derivedNumber;
    if (rsa.e) {
        exponent = &RequireNormal(rsa.e, function, "exponent");
    } else {
        if (!PublicExponent(rsa, derived, function)) return false;
        derivedNumber = {derived.data(), static_cast<int>(derived.size()), static_cast<int>(derived.size()), 0, 0};
    }
    if (!rsa.meth) throw std::invalid_argument(std::string(function) + ": null method");
    if (modulus.top == 1 && modulus.d[0] == 1) NotImplemented_nid_no_patch((std::string(function) + ": blinding with a modulus of 1").c_str());
    const Mpi divisor(modulus, function);
    Words random;
    bool inverted = false;
    for (int draw = 0; draw < BlindingDraws && !inverted; ++draw) {
        random = RandomBelow(modulus);
        inverted = Inverse(Mpi(random, function), divisor, blinding.unblind, function);
    }
    if (!inverted) return false;
    if (rsa.methodModN) NotImplemented_nid_no_patch((std::string(function) + ": a Montgomery context set by the caller").c_str());
    blinding.known = modulus.d[0] & 1;
    return !blinding.known || CheckedModExp(random, *exponent, modulus, blinding.factor);
}

Words CombineCrt(const Words& high, const Words& low, const LibreSslBignum& coefficient, const LibreSslBignum& p, const LibreSslBignum& q, const char* function) {
    Mpi first(high, function), second(low, function), factor(coefficient, function), primeP(p, function), primeQ(q, function), work, result;
    CheckSize(mbedtls_mpi_sub_mpi(&work.value, &first.value, &second.value), function);
    CheckSize(mbedtls_mpi_mul_mpi(&result.value, &work.value, &factor.value), function);
    CheckSize(mbedtls_mpi_mod_mpi(&work.value, &result.value, &primeP.value), function);
    CheckSize(mbedtls_mpi_mul_mpi(&result.value, &work.value, &primeQ.value), function);
    CheckSize(mbedtls_mpi_add_mpi(&work.value, &result.value, &second.value), function);
    return work.Get(function);
}

bool CrtModExp(const LibreSslRsa& rsa, const LibreSslBignum& modulus, const Words& input, Words& result, const char* function) {
    const auto& p = RequireNormal(rsa.p, function, "p");
    const auto& q = RequireNormal(rsa.q, function, "q");
    if (rsa.flags & RsaFlagCachePrivate) {
        if (!MontgomeryContext(rsa.methodModP, p, function)) return false;
        if (!MontgomeryContext(rsa.methodModQ, q, function)) return false;
    }
    if ((rsa.flags & RsaFlagCachePublic) && !MontgomeryContext(rsa.methodModN, modulus, function)) return false;
    if (!q.top) return false;
    const auto& dmq1 = RequireNormal(rsa.dmq1, function, "dmq1");
    Words low;
    if (!MethodModExp(rsa, Remainder(input, q, function), dmq1, q, rsa.methodModQ, low, function)) return false;
    if (!p.top) return false;
    const auto& dmp1 = RequireNormal(rsa.dmp1, function, "dmp1");
    Words high;
    if (!MethodModExp(rsa, Remainder(input, p, function), dmp1, p, rsa.methodModP, high, function)) return false;
    result = CombineCrt(high, low, RequireNormal(rsa.iqmp, function, "iqmp"), p, q, function);
    if (!rsa.e) return true;
    Words check;
    if (!MethodModExp(rsa, result, RequireNormal(rsa.e, function, "exponent"), modulus, rsa.methodModN, check, function)) return false;
    if (check == input) return true;
    return MethodModExp(rsa, input, RequireNormal(rsa.d, function, "private exponent"), modulus, rsa.methodModN, result, function);
}

bool PrivateOperation(const LibreSslRsa& rsa, const LibreSslBignum& modulus, const Words& input, Words& result, const char* function) {
    const bool blind = !(rsa.flags & RsaFlagNoBlinding);
    Blinding blinding {};
    Words value = input;
    if (blind) {
        if (!SetupBlinding(rsa, modulus, blinding, function)) return false;
        if (blinding.known) value = MultiplyRemainder(value, blinding.factor, modulus, function);
    }
    if ((rsa.flags & RsaFlagExternalPrivateKey) || (rsa.p && rsa.q && rsa.dmp1 && rsa.dmq1 && rsa.iqmp)) {
        if (!rsa.meth) throw std::invalid_argument(std::string(function) + ": null method");
        if (rsa.meth->operations[OperationModExp] != reinterpret_cast<void*>(DefaultModExp))
            NotImplemented_nid_no_patch((std::string(function) + ": a method with its own rsa_mod_exp").c_str());
        if (!CrtModExp(rsa, modulus, value, result, function)) return false;
    } else {
        const auto& exponent = RequireNormal(rsa.d, function, "private exponent");
        if ((rsa.flags & RsaFlagCachePublic) && !MontgomeryContext(rsa.methodModN, modulus, function)) return false;
        if (!MethodModExp(rsa, value, exponent, modulus, rsa.methodModN, result, function)) return false;
    }
    if (!blind) return true;
    if (!blinding.known) NotImplemented_nid_no_patch((std::string(function) + ": blinding with an even modulus").c_str());
    result = MultiplyRemainder(result, blinding.unblind, modulus, function);
    return true;
}

int AddPkcs1Type1(unsigned char* to, int size, const unsigned char* from, int length, const char* function) {
    if (length > size - 11) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 110, __FILE__, __LINE__);
        return 0;
    }
    if (length < 0) throw std::invalid_argument(std::string(function) + ": negative input length");
    RequireBuffer(from, length, function, "input");
    to[0] = 0;
    to[1] = 1;
    std::memset(to + 2, 0xFF, static_cast<std::size_t>(size - 3 - length));
    to[size - length - 1] = 0;
    if (length) std::memcpy(to + size - length, from, static_cast<std::size_t>(length));
    return 1;
}

int AddX931(unsigned char* to, int size, const unsigned char* from, int length, const char* function) {
    const std::int64_t padding = std::int64_t(size) - length - 2;
    if (padding < 0) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 110, __FILE__, __LINE__);
        return -1;
    }
    if (length < 0) throw std::invalid_argument(std::string(function) + ": negative input length");
    RequireBuffer(from, length, function, "input");
    unsigned char* data = to;
    if (!padding) {
        *data++ = 0x6A;
    } else {
        *data++ = 0x6B;
        std::memset(data, 0xBB, static_cast<std::size_t>(padding - 1));
        data += padding - 1;
        *data++ = 0xBA;
    }
    if (length) std::memcpy(data, from, static_cast<std::size_t>(length));
    data[length] = 0xCC;
    return 1;
}

int CopyMessage(unsigned char* to, int size, const unsigned char* from, int length, const char* function) {
    if (length > size) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 109, __FILE__, __LINE__);
        return -1;
    }
    RequireBuffer(to, length, function, "output");
    if (length) std::memcpy(to, from, static_cast<std::size_t>(length));
    return length;
}

int CheckPkcs1Type2(unsigned char* to, int size, const unsigned char* from, int length, int modulusLength, const char* function) {
    if (modulusLength != length + 1 || !length || from[0] != 0x02) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 107, __FILE__, __LINE__);
        return -1;
    }
    const int remaining = length - 1;
    int index = 0;
    while (index < remaining && from[1 + index]) ++index;
    if (index == remaining) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 113, __FILE__, __LINE__);
        return -1;
    }
    if (index < 8) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 103, __FILE__, __LINE__);
        return -1;
    }
    return CopyMessage(to, size, from + 2 + index, remaining - index - 1, function);
}

int CheckSslv23(unsigned char* to, int size, const unsigned char* from, int length, int modulusLength, const char* function) {
    if (length < 10) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 111, __FILE__, __LINE__);
        return -1;
    }
    if (modulusLength != length + 1 || from[0] != 0x02) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 107, __FILE__, __LINE__);
        return -1;
    }
    const int remaining = length - 1;
    int index = 0;
    while (index < remaining && from[1 + index]) ++index;
    if (index == remaining || index < 8) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 113, __FILE__, __LINE__);
        return -1;
    }
    const unsigned char* message = from + 2 + index;
    int marker = -9;
    while (marker < -1 && message[marker] == 0x03) ++marker;
    if (marker == -1) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 115, __FILE__, __LINE__);
        return -1;
    }
    return CopyMessage(to, size, message, remaining - index - 1, function);
}

int CheckOaep(unsigned char* to, int size, const unsigned char* from, int length, int modulusLength, const char* function) {
    const int encoded = modulusLength - 1;
    if (encoded < 2 * Sha1Bytes + 1) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 121, __FILE__, __LINE__);
        return -1;
    }
    int leadingZeros = encoded - length;
    const bool bad = leadingZeros < 0;
    if (bad) {
        leadingZeros = 0;
        length = encoded;
    }
    const int blockLength = encoded - Sha1Bytes;
    std::vector<unsigned char> padded(static_cast<std::size_t>(encoded));
    if (length) std::memcpy(padded.data() + leadingZeros, from, static_cast<std::size_t>(length));
    const unsigned char* maskedBlock = padded.data() + Sha1Bytes;
    unsigned char seed[Sha1Bytes];
    if (!Mgf1Sha1(seed, Sha1Bytes, maskedBlock, blockLength)) return -1;
    for (int index = 0; index < Sha1Bytes; ++index) seed[index] ^= padded[static_cast<std::size_t>(index)];
    std::vector<unsigned char> block(static_cast<std::size_t>(blockLength));
    if (!Mgf1Sha1(block.data(), blockLength, seed, Sha1Bytes)) return -1;
    for (int index = 0; index < blockLength; ++index) block[static_cast<std::size_t>(index)] ^= maskedBlock[index];
    static constexpr unsigned char empty[1] {};
    unsigned char labelHash[Sha1Bytes];
    if (mbedtls_sha1(empty, 0, labelHash)) return -1;
    if (std::memcmp(block.data(), labelHash, Sha1Bytes) || bad) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 121, __FILE__, __LINE__);
        return -1;
    }
    int index = Sha1Bytes;
    while (index < blockLength && !block[static_cast<std::size_t>(index)]) ++index;
    if (index == blockLength || block[static_cast<std::size_t>(index)] != 0x01) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 121, __FILE__, __LINE__);
        return -1;
    }
    return CopyMessage(to, size, block.data() + index + 1, blockLength - index - 1, function);
}

void WriteResult(unsigned char* to, int size, const Words& result, const char* function) {
    const auto bytes = ToBytes(result);
    if (bytes.size() > static_cast<std::size_t>(size)) throw std::invalid_argument(std::string(function) + ": a CRT result longer than the modulus");
    RequireBuffer(to, size, function, "output");
    std::memset(to, 0, static_cast<std::size_t>(size) - bytes.size());
    if (!bytes.empty()) std::memcpy(to + size - bytes.size(), bytes.data(), bytes.size());
}

int APS5_VABI DefaultPrivateEncrypt(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    constexpr const char* function = "RSA_eay_private_encrypt";
    if (!rsa) throw std::invalid_argument(std::string(function) + ": null key");
    const int size = ByteCount(static_cast<const LibreSslBignum*>(rsa->n), function);
    const auto& modulus = RequireNormal(rsa->n, function, "modulus");
    std::vector<unsigned char> block(static_cast<std::size_t>(size));
    int padded = 0;
    switch (padding) {
    case PaddingPkcs1:
        padded = AddPkcs1Type1(block.data(), size, from, length, function);
        break;
    case PaddingX931:
        padded = AddX931(block.data(), size, from, length, function);
        break;
    case PaddingNone:
        padded = AddNone(block.data(), size, from, length, function);
        break;
    default:
        LibreSslPutError_nid_no_patch(4, 0xfff, 118, __FILE__, __LINE__);
        return -1;
    }
    if (padded <= 0) return -1;
    const auto value = FromBytes(block.data(), block.size());
    if (Compare(value.data(), static_cast<int>(value.size()), modulus.d, modulus.top) >= 0) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 132, __FILE__, __LINE__);
        return -1;
    }
    Words result;
    if (!PrivateOperation(*rsa, modulus, value, result, function)) return -1;
    if (padding == PaddingX931) {
        const auto number = Value(modulus);
        if (Compare(result.data(), static_cast<int>(result.size()), modulus.d, modulus.top) > 0) {
            result = Difference(result, number, function);
        } else {
            auto complement = Difference(number, result, function);
            if (Compare(result.data(), static_cast<int>(result.size()), complement.data(), static_cast<int>(complement.size())) > 0) result = std::move(complement);
        }
    }
    WriteResult(to, size, result, function);
    return size;
}

int APS5_VABI DefaultPrivateDecrypt(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    constexpr const char* function = "RSA_eay_private_decrypt";
    if (!rsa) throw std::invalid_argument(std::string(function) + ": null key");
    const int size = ByteCount(static_cast<const LibreSslBignum*>(rsa->n), function);
    const auto& modulus = RequireNormal(rsa->n, function, "modulus");
    if (length > size) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 108, __FILE__, __LINE__);
        return -1;
    }
    if (length < 0) return -1;
    RequireBuffer(from, length, function, "input");
    const auto value = FromBytes(from, static_cast<std::size_t>(length));
    if (Compare(value.data(), static_cast<int>(value.size()), modulus.d, modulus.top) >= 0) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 132, __FILE__, __LINE__);
        return -1;
    }
    Words result;
    if (!PrivateOperation(*rsa, modulus, value, result, function)) return -1;
    const auto bytes = ToBytes(result);
    if (bytes.size() > static_cast<std::size_t>(size)) throw std::invalid_argument(std::string(function) + ": a CRT result longer than the modulus");
    const int count = static_cast<int>(bytes.size());
    int checked = -1;
    switch (padding) {
    case PaddingPkcs1:
        checked = CheckPkcs1Type2(to, size, bytes.data(), count, size, function);
        break;
    case PaddingOaep:
        checked = CheckOaep(to, size, bytes.data(), count, size, function);
        break;
    case PaddingSslv23:
        checked = CheckSslv23(to, size, bytes.data(), count, size, function);
        break;
    case PaddingNone:
        checked = CheckNone(to, size, bytes.data(), count, function);
        break;
    default:
        LibreSslPutError_nid_no_patch(4, 0xfff, 118, __FILE__, __LINE__);
        return -1;
    }
    if (checked < 0) LibreSslPutError_nid_no_patch(4, 0xfff, 114, __FILE__, __LINE__);
    return checked;
}

int APS5_VABI DefaultModExp(void*, const void*, LibreSslRsa*, void*) {
    NotImplemented_nid_no_patch("RSA_eay_mod_exp");
}

int APS5_VABI DefaultBignumModExp(void*, const void*, const void*, const void*, void*, void*) {
    NotImplemented_nid_no_patch("BN_mod_exp_mont_ct");
}

int APS5_VABI DefaultInit(LibreSslRsa* rsa) {
    rsa->flags |= RsaFlagCachePublic | RsaFlagCachePrivate;
    return 1;
}

int APS5_VABI DefaultFinish(LibreSslRsa* rsa) {
    if (rsa->methodModN || rsa->methodModP || rsa->methodModQ) NotImplemented_nid_no_patch("RSA_eay_finish: freeing a Montgomery context");
    return 1;
}

const LibreSslRsaMethod DefaultMethod {
    "Eric Young's PKCS#1 RSA",
    {
        reinterpret_cast<void*>(DefaultPublicEncrypt),
        reinterpret_cast<void*>(DefaultPublicDecrypt),
        reinterpret_cast<void*>(DefaultPrivateEncrypt),
        reinterpret_cast<void*>(DefaultPrivateDecrypt),
        reinterpret_cast<void*>(DefaultModExp),
        reinterpret_cast<void*>(DefaultBignumModExp),
        reinterpret_cast<void*>(DefaultInit),
        reinterpret_cast<void*>(DefaultFinish),
    },
    0,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

template <typename T>
T CopyGuestRecord(const T* source, const char* function, const char* what) {
    T value {};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&value, source, sizeof(T));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(function) + ": unreadable " + what);
    return value;
}

LibreSslRsaMethod CopyGuestMethod(const LibreSslRsa* rsa, const char* function) {
    if (!rsa) GuestFault_nid_no_patch(function);
    const auto* method = CopyGuestRecord(rsa, function, "RSA").meth;
    if (!method) GuestFault_nid_no_patch(function);
    return CopyGuestRecord(method, function, "RSA method");
}

void AppendGuestBytes(std::vector<unsigned char>& destination, const unsigned char* source, std::size_t length, const char* function, const char* what) {
    unsigned char chunk[4096];
    for (std::size_t offset = 0; offset < length;) {
        const std::size_t count = std::min(sizeof(chunk), length - offset);
        const int savedErrno = errno;
        const bool copied = GuestCopyIn_nid_no_patch(chunk, source + offset, count);
        errno = savedErrno;
        if (!copied) throw std::invalid_argument(std::string(function) + ": unreadable " + what);
        destination.insert(destination.end(), chunk, chunk + count);
        offset += count;
    }
}

bool CopyGuestDerObject(const unsigned char* source, std::int64_t available, std::vector<unsigned char>& destination, const char* function) {
    constexpr std::uint64_t MaxPublicKeyDerBytes = 1024 * 1024;
    if (available <= 0) return false;
    std::int64_t remaining = available;
    std::size_t offset = 0;
    const auto readByte = [&]() {
        const unsigned char byte = CopyGuestRecord(source + offset, function, "DER input");
        destination.push_back(byte);
        ++offset;
        return byte;
    };
    const unsigned char first = readByte();
    const bool constructed = (first & 0x20) != 0;
    const int tagClass = first & 0xC0;
    int tag = first & 0x1F;
    if (tagClass != 0 || !constructed) return false;
    if (tag == 0x1F) {
        if (--remaining == 0) return false;
        long value = 0;
        unsigned char byte = readByte();
        while (byte & 0x80) {
            value = value << 7 | (byte & 0x7F);
            if (--remaining == 0) return false;
            if (value > (INT_MAX >> 7)) return false;
            byte = readByte();
        }
        value = value << 7 | (byte & 0x7F);
        tag = static_cast<int>(value);
        if (--remaining == 0) return false;
    } else {
        if (--remaining == 0) return false;
    }
    if (tag != 16) return false;
    int lengthBytes = static_cast<int>(remaining);
    if (lengthBytes-- < 1) return false;
    const unsigned char lengthFirst = readByte();
    if (lengthFirst == 0x80) {
        return true;
    }
    std::uint64_t contentLength = 0;
    if (lengthFirst & 0x80) {
        unsigned count = lengthFirst & 0x7F;
        if (lengthBytes < static_cast<int>(count)) return false;
        unsigned char byte = 0;
        while (count) {
            byte = readByte();
            --count;
            if (byte) {
                contentLength = byte;
                break;
            }
        }
        if (count >= sizeof(std::uint64_t)) return false;
        while (count-- > 0) contentLength = (contentLength << 8) | readByte();
    } else {
        contentLength = lengthFirst;
    }
    if (contentLength > static_cast<std::uint64_t>(INT64_MAX)) return false;
    const auto header = static_cast<std::int64_t>(offset);
    if (contentLength > static_cast<std::uint64_t>(available - header)) return false;
    if (contentLength > MaxPublicKeyDerBytes) NotImplemented_nid_no_patch(function);
    AppendGuestBytes(destination, source + offset, static_cast<std::size_t>(contentLength), function, "DER input");
    return true;
}

int ByteCount(const LibreSslBignum* guestNumber, const char* function) {
    if (!guestNumber) GuestFault_nid_no_patch(function);
    const LibreSslBignum number = CopyGuestRecord(guestNumber, function, "modulus");
    if (number.top == 0) return 0;
    if (number.top < 0) throw std::invalid_argument(std::string(function) + ": negative modulus word count");
    if (!number.d) GuestFault_nid_no_patch(function);
    const std::uint64_t topWord = CopyGuestRecord(number.d + (number.top - 1), function, "modulus words");
    const std::int64_t bits = static_cast<std::int64_t>(number.top - 1) * 64 + std::bit_width(topWord);
    if (bits > INT_MAX - 7) throw std::invalid_argument(std::string(function) + ": modulus bit count overflows int");
    return static_cast<int>((bits + 7) / 8);
}

}

extern "C" {

int LibreSslRsaFlags_nid_no_patch(const LibreSslRsa* rsa) {
    if (!rsa) return 0;
    return CopyGuestMethod(rsa, "RSA_flags_nid_postfix").flags;
}

int APS5_VABI RSA_flags_nid_postfix(const LibreSslRsa* rsa) {
    return LibreSslRsaFlags_nid_no_patch(rsa);
}

int LibreSslRsaSize_nid_no_patch(const LibreSslRsa* rsa) {
    if (!rsa) GuestFault_nid_no_patch("RSA_size_nid_postfix");
    return ByteCount(static_cast<const LibreSslBignum*>(CopyGuestRecord(rsa, "RSA_size_nid_postfix", "RSA").n), "RSA_size_nid_postfix");
}

int APS5_VABI RSA_size_nid_postfix(const LibreSslRsa* rsa) {
    return LibreSslRsaSize_nid_no_patch(rsa);
}

LibreSslRsa* APS5_VABI RSA_new_nid_postfix(void) {
    auto* rsa = static_cast<LibreSslRsa*>(malloc_nid_postfix(sizeof(LibreSslRsa)));
    if (!rsa) return nullptr;
    rsa->meth = &DefaultMethod;
    rsa->engine = nullptr;
    rsa->pad = 0;
    rsa->version = 0;
    rsa->n = rsa->e = rsa->d = rsa->p = rsa->q = rsa->dmp1 = rsa->dmq1 = rsa->iqmp = nullptr;
    rsa->references = 1;
    rsa->methodModN = rsa->methodModP = rsa->methodModQ = nullptr;
    rsa->blinding = rsa->mtBlinding = nullptr;
    rsa->flags = rsa->meth->flags & ~RsaFlagNonFipsAllow;
    rsa->exData = nullptr;
    const auto init = Operation<RsaCallback>(*rsa->meth, OperationInit);
    if (init && !init(rsa)) {
        free_nid_postfix(rsa);
        return nullptr;
    }
    return rsa;
}

void LibreSslRsaFree_nid_no_patch(LibreSslRsa* rsa) {
    if (!rsa) return;
    LibreSslRsa local{};
    int savedErrno = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&local, rsa, sizeof(local));
    const bool writable = readable && GuestWritable_nid_no_patch(reinterpret_cast<std::byte*>(rsa) + offsetof(LibreSslRsa, references), sizeof(local.references));
    errno = savedErrno;
    if (!writable) GuestFault_nid_no_patch("RSA_free_nid_postfix");
    if (std::atomic_ref<int>(rsa->references).fetch_sub(1) - 1 > 0) return;
    savedErrno = errno;
    const bool reloadedBefore = GuestCopyIn_nid_no_patch(&local, rsa, sizeof(local));
    errno = savedErrno;
    if (!reloadedBefore) GuestFault_nid_no_patch("RSA_free_nid_postfix");
    if (!local.meth) GuestFault_nid_no_patch("RSA_free_nid_postfix");
    if (local.engine) NotImplemented_nid_no_patch("RSA_free: releasing an ENGINE");
    if (local.exData) NotImplemented_nid_no_patch("RSA_free: freeing ex_data");
    if (local.blinding || local.mtBlinding) NotImplemented_nid_no_patch("RSA_free: freeing blinding");
    if (const auto finish = Operation<RsaCallback>(*local.meth, OperationFinish)) {
        finish(rsa);
        savedErrno = errno;
        const bool reloadedAfter = GuestCopyIn_nid_no_patch(&local, rsa, sizeof(local));
        errno = savedErrno;
        if (!reloadedAfter) GuestFault_nid_no_patch("RSA_free_nid_postfix");
    }
    for (void* number : {local.n, local.e, local.d, local.p, local.q, local.dmp1, local.dmq1, local.iqmp})
        ClearFreeBignum(static_cast<LibreSslBignum*>(number));
    free_nid_postfix(rsa);
}

void APS5_VABI RSA_free_nid_postfix(LibreSslRsa* rsa) {
    LibreSslRsaFree_nid_no_patch(rsa);
}

int LibreSslRsaPublicEncrypt_nid_no_patch(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    const auto encrypt = Operation<RsaCrypt>(CopyGuestMethod(rsa, "RSA_public_encrypt_nid_postfix"), OperationPublicEncrypt);
    if (!encrypt) GuestFault_nid_no_patch("RSA_public_encrypt_nid_postfix");
    return encrypt(length, from, to, rsa, padding);
}

int APS5_VABI RSA_public_encrypt_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    return LibreSslRsaPublicEncrypt_nid_no_patch(length, from, to, rsa, padding);
}

int LibreSslRsaPublicDecrypt_nid_no_patch(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    const auto decrypt = Operation<RsaCrypt>(CopyGuestMethod(rsa, "RSA_public_decrypt_nid_postfix"), OperationPublicDecrypt);
    if (!decrypt) GuestFault_nid_no_patch("RSA_public_decrypt_nid_postfix");
    return decrypt(length, from, to, rsa, padding);
}

int APS5_VABI RSA_public_decrypt_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    return LibreSslRsaPublicDecrypt_nid_no_patch(length, from, to, rsa, padding);
}

int LibreSslRsaPrivateEncrypt_nid_no_patch(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    const auto encrypt = Operation<RsaCrypt>(CopyGuestMethod(rsa, "RSA_private_encrypt_nid_postfix"), OperationPrivateEncrypt);
    if (!encrypt) GuestFault_nid_no_patch("RSA_private_encrypt_nid_postfix");
    return encrypt(length, from, to, rsa, padding);
}

int APS5_VABI RSA_private_encrypt_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    return LibreSslRsaPrivateEncrypt_nid_no_patch(length, from, to, rsa, padding);
}

int LibreSslRsaPrivateDecrypt_nid_no_patch(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    const auto decrypt = Operation<RsaCrypt>(CopyGuestMethod(rsa, "RSA_private_decrypt_nid_postfix"), OperationPrivateDecrypt);
    if (!decrypt) GuestFault_nid_no_patch("RSA_private_decrypt_nid_postfix");
    return decrypt(length, from, to, rsa, padding);
}

int APS5_VABI RSA_private_decrypt_nid_postfix(int length, const unsigned char* from, unsigned char* to, LibreSslRsa* rsa, int padding) {
    return LibreSslRsaPrivateDecrypt_nid_no_patch(length, from, to, rsa, padding);
}

int LibreSslRsaSign_nid_no_patch(int type, const unsigned char* digest, unsigned int digestLength, unsigned char* signature, unsigned int* signatureLength, LibreSslRsa* rsa) {
    if (!rsa) GuestFault_nid_no_patch("RSA_sign_nid_postfix");
    if (CopyGuestRecord(rsa, "RSA_sign_nid_postfix", "RSA").flags & RsaFlagSignVerify) {
        if (const auto sign = CopyGuestMethod(rsa, "RSA_sign_nid_postfix").sign)
            return reinterpret_cast<RsaSign>(sign)(type, digest, digestLength, signature, signatureLength, rsa);
    }
    const LibreSslAsn1Object* object = nullptr;
    const int digestBytes = static_cast<int>(digestLength);
    int length = Md5Sha1Bytes;
    if (type == DigestMd5Sha1) {
        if (digestLength != Md5Sha1Bytes) {
            LibreSslPutError_nid_no_patch(4, 0xfff, 131);
            return 0;
        }
    } else {
        object = LibreSslObjectByNid_nid_no_patch(type);
        if (!object || !object->length) {
            LibreSslPutError_nid_no_patch(4, 0xfff, object ? 116 : 117);
            return 0;
        }
        int digestSize = 0;
        if (digestBytes == -2) digestSize = Asn1ObjectSize(true, 0);
        else if (digestBytes != -1) digestSize = Asn1ObjectSize(false, digestBytes);
        const int algorithmSize = Asn1ObjectSize(false, Asn1Sum(Asn1ObjectSize(false, object->length), 2));
        length = Asn1ObjectSize(false, Asn1Sum(algorithmSize, digestSize));
    }
    if (length > RSA_size_nid_postfix(rsa) - 11) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 112);
        return 0;
    }
    std::vector<unsigned char> encoded;
    const unsigned char* data = digest;
    if (object) {
        std::vector<unsigned char> algorithm;
        AppendDerHeader(algorithm, 0x06, static_cast<std::uint64_t>(object->length));
        algorithm.insert(algorithm.end(), object->data, object->data + object->length);
        algorithm.push_back(0x05);
        algorithm.push_back(0x00);
        std::vector<unsigned char> content;
        AppendDerHeader(content, 0x30, algorithm.size());
        content.insert(content.end(), algorithm.begin(), algorithm.end());
        if (digestBytes != -1) {
            const std::uint64_t contentLength = content.size() + 1 + DerLengthBytes(digestLength) + digestLength;
            if (digestBytes < 0 || 1 + DerLengthBytes(contentLength) + contentLength > INT_MAX) GuestFault_nid_no_patch("RSA_sign_nid_postfix");
            AppendDerHeader(content, 0x04, digestLength);
            RequireBuffer(digest, digestLength, "RSA_sign_nid_postfix", "digest");
            AppendGuestBytes(content, digest, digestLength, "RSA_sign_nid_postfix", "digest");
        }
        AppendDerHeader(encoded, 0x30, content.size());
        encoded.insert(encoded.end(), content.begin(), content.end());
        data = encoded.data();
    }
    const int result = RSA_private_encrypt_nid_postfix(length, data, signature, rsa, PaddingPkcs1);
    if (result <= 0) return 0;
    if (!signatureLength) GuestFault_nid_no_patch("RSA_sign_nid_postfix");
    const auto written = static_cast<unsigned int>(result);
    const int savedErrno = errno;
    const bool stored = GuestCopyOut_nid_no_patch(signatureLength, &written, sizeof(written));
    errno = savedErrno;
    if (!stored) throw std::invalid_argument("RSA_sign_nid_postfix: unwritable signature length");
    return 1;
}

int APS5_VABI RSA_sign_nid_postfix(int type, const unsigned char* digest, unsigned int digestLength, unsigned char* signature, unsigned int* signatureLength, LibreSslRsa* rsa) {
    return LibreSslRsaSign_nid_no_patch(type, digest, digestLength, signature, signatureLength, rsa);
}

int LibreSslRsaVerify_nid_no_patch(int type, const unsigned char* digest, unsigned int digestLength, const unsigned char* signature, unsigned int signatureLength, LibreSslRsa* rsa) {
    if (!rsa) GuestFault_nid_no_patch("RSA_verify_nid_postfix");
    const LibreSslRsa localRsa = CopyGuestRecord(rsa, "RSA_verify_nid_postfix", "RSA");
    if (localRsa.flags & RsaFlagSignVerify) {
        if (!localRsa.meth) GuestFault_nid_no_patch("RSA_verify_nid_postfix");
        const LibreSslRsaMethod method = CopyGuestRecord(localRsa.meth, "RSA_verify_nid_postfix", "RSA method");
        if (method.verify) return reinterpret_cast<RsaVerify>(method.verify)(type, digest, digestLength, signature, signatureLength, rsa);
    }
    if (signatureLength != static_cast<unsigned int>(RSA_size_nid_postfix(rsa))) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 119, __FILE__, __LINE__);
        return 0;
    }
    if (type == DigestMd5Sha1 && digestLength != Md5Sha1Bytes) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 131, __FILE__, __LINE__);
        return 0;
    }
    std::vector<unsigned char> block(signatureLength);
    const int length = RSA_public_decrypt_nid_postfix(static_cast<int>(signatureLength), signature, block.data(), rsa, PaddingPkcs1);
    if (length <= 0) return 0;
    if (type != DigestMd5Sha1) return VerifyDigestInfo(type, digest, digestLength, block.data(), length, "RSA_verify_nid_postfix");
    if (length != static_cast<int>(Md5Sha1Bytes)) {
        LibreSslPutError_nid_no_patch(4, 0xfff, 104, __FILE__, __LINE__);
        return 0;
    }
    RequireBuffer(digest, Md5Sha1Bytes, "RSA_verify_nid_postfix", "digest");
    if (!std::memcmp(block.data(), digest, Md5Sha1Bytes)) return 1;
    LibreSslPutError_nid_no_patch(4, 0xfff, 104, __FILE__, __LINE__);
    return 0;
}

int APS5_VABI RSA_verify_nid_postfix(int type, const unsigned char* digest, unsigned int digestLength, const unsigned char* signature, unsigned int signatureLength, LibreSslRsa* rsa) {
    return LibreSslRsaVerify_nid_no_patch(type, digest, digestLength, signature, signatureLength, rsa);
}

LibreSslRsa* APS5_VABI d2i_RSA_PUBKEY_nid_postfix(LibreSslRsa** out, const unsigned char** input, std::int64_t length) {
    if (!input) throw std::invalid_argument(std::string(__func__) + ": null input pointer");
    const unsigned char* data = CopyGuestRecord(input, __func__, "input pointer");
    if (length <= 0) return nullptr;
    if (!data) throw std::invalid_argument(std::string(__func__) + ": null input");
    std::vector<unsigned char> der;
    if (!CopyGuestDerObject(data, length, der, __func__)) return nullptr;
    Element publicKey;
    if (!ReadTop(der.data(), static_cast<std::int64_t>(der.size()), 16, publicKey) || !publicKey.constructed) return nullptr;
    if (publicKey.indefinite) UnsupportedEncoding(__func__, "indefinite-length SEQUENCE");
    Cursor fields {publicKey.content, publicKey.length};
    Algorithm algorithm;
    Element bits;
    if (!ReadAlgorithm(fields, algorithm, __func__) || !ReadPrimitive(fields, 3, bits, __func__) || bits.length < 1 || fields.length) return nullptr;
    RejectAddedObject(algorithm, __func__);
    if (!SameObject(algorithm, RsaEncryptionObject) && !SameObject(algorithm, RsaObject)) return nullptr;
    const unsigned unused = bits.content[0];
    std::vector<unsigned char> key(bits.content + 1, bits.content + bits.length);
    if (!key.empty()) {
        if (unused >= 32) UnsupportedEncoding(__func__, "BIT STRING with 32 or more unused bits");
        key.back() &= static_cast<unsigned char>(0xFF << unused);
    }
    auto* rsa = DecodeRsaPublicKey(key.data(), static_cast<long>(key.size()), __func__);
    if (!rsa) return nullptr;
    const unsigned char* next = data + (publicKey.end - der.data());
    LibreSslRsa* previous = nullptr;
    if (out) {
        try {
            previous = CopyGuestRecord(out, __func__, "output pointer");
        } catch (...) {
            RSA_free_nid_postfix(rsa);
            throw;
        }
    }
    const int savedErrno = errno;
    if (out) {
        const bool wroteOut = GuestCopyOut_nid_no_patch(out, &rsa, sizeof(rsa));
        if (!wroteOut) {
            errno = savedErrno;
            RSA_free_nid_postfix(rsa);
            throw std::invalid_argument(std::string(__func__) + ": unwritable output pointer");
        }
        if (!GuestCopyOut_nid_no_patch(input, &next, sizeof(next))) {
            GuestCopyOut_nid_no_patch(out, &previous, sizeof(previous));
            errno = savedErrno;
            RSA_free_nid_postfix(rsa);
            throw std::invalid_argument(std::string(__func__) + ": unwritable input pointer");
        }
        errno = savedErrno;
        if (previous) {
            try {
                RSA_free_nid_postfix(previous);
            } catch (...) {
                const int rollbackErrno = errno;
                GuestCopyOut_nid_no_patch(out, &previous, sizeof(previous));
                GuestCopyOut_nid_no_patch(input, &data, sizeof(data));
                errno = rollbackErrno;
                RSA_free_nid_postfix(rsa);
                throw;
            }
        }
        return rsa;
    }
    const bool wroteInput = GuestCopyOut_nid_no_patch(input, &next, sizeof(next));
    errno = savedErrno;
    if (!wroteInput) {
        RSA_free_nid_postfix(rsa);
        throw std::invalid_argument(std::string(__func__) + ": unwritable input pointer");
    }
    return rsa;
}

}

namespace {

constexpr int PssDigestSalt = -1;
constexpr int PssLongestSalt = -2;
constexpr int PssMaxDigestBytes = 64;
constexpr unsigned char PssTrailer = 0xbc;
constexpr unsigned char PssZeroes[8] {};
constexpr int RsaLibrary = 4;
constexpr int RsaFunction = 0xfff;
constexpr int MallocFailure = 65;
constexpr int BadSignature = 104;
constexpr int DataTooLarge = 109;
constexpr int DataTooLargeForKeySize = 110;
constexpr int FirstOctetInvalid = 133;
constexpr int LastOctetInvalid = 134;
constexpr int SlenRecoveryFailed = 135;
constexpr int SlenCheckFailed = 136;

int Fail(int reason) {
    LibreSslPutError_nid_no_patch(RsaLibrary, RsaFunction, reason);
    return 0;
}

int Mgf1Blocks(EvpMdContext& context, unsigned char* mask, long length, const unsigned char* seed, long seedLength, const EvpMd* digest, int digestLength, const char* function) {
    unsigned char block[PssMaxDigestBytes];
    long done = 0;
    for (long counter = 0; done < length; ++counter) {
        const unsigned char count[4] {static_cast<unsigned char>(counter >> 24), static_cast<unsigned char>(counter >> 16), static_cast<unsigned char>(counter >> 8), static_cast<unsigned char>(counter)};
        if (!EVP_DigestInit_ex_nid_postfix(&context, digest, nullptr) || !EVP_DigestUpdate_nid_postfix(&context, seed, static_cast<std::size_t>(seedLength)) ||
            !EVP_DigestUpdate_nid_postfix(&context, count, sizeof(count)))
            return -1;
        if (done + digestLength <= length) {
            if (!EVP_DigestFinal_ex_nid_postfix(&context, mask + done, nullptr)) return -1;
            if (!digestLength) throw std::invalid_argument(std::string(function) + ": MGF1 with a digest size of 0 never fills the mask");
            done += digestLength;
        } else {
            if (!EVP_DigestFinal_ex_nid_postfix(&context, block, nullptr)) return -1;
            std::memcpy(mask + done, block, static_cast<std::size_t>(length - done));
            done = length;
        }
    }
    return 0;
}

int Mgf1(unsigned char* mask, long length, const unsigned char* seed, long seedLength, const EvpMd* digest, const char* function) {
    EvpMdContext context;
    EVP_MD_CTX_init_nid_postfix(&context);
    const int digestLength = EVP_MD_size_nid_postfix(digest);
    const int result = digestLength < 0 ? -1 : Mgf1Blocks(context, mask, length, seed, seedLength, digest, digestLength, function);
    EVP_MD_CTX_cleanup_nid_postfix(&context);
    return result;
}

void RequireLengthSum(int digestLength, int saltLength, const char* function) {
    if (std::int64_t(digestLength) + saltLength + 2 > INT_MAX) throw std::invalid_argument(std::string(function) + ": hLen + sLen + 2 overflows int");
}

int VerifyPss(EvpMdContext& context, const LibreSslRsa* rsa, const unsigned char* mHash, const EvpMd* hash, const unsigned char* em, int saltLength, const char* function) {
    const int digestLength = EVP_MD_size_nid_postfix(hash);
    if (digestLength < 0) return 0;
    if (saltLength == PssDigestSalt) saltLength = digestLength;
    else if (saltLength < PssLongestSalt) return Fail(SlenCheckFailed);
    int length = RSA_size_nid_postfix(rsa);
    const int topBits = (Bits(*static_cast<const LibreSslBignum*>(rsa->n)) - 1) & 0x7;
    if (!em) throw std::invalid_argument(std::string(function) + ": null EM");
    std::vector<unsigned char> message(static_cast<std::size_t>(std::max(length, 1)));
    if (!GuestCopyIn_nid_no_patch(message.data(), em, 1)) GuestFault_nid_no_patch(function);
    if (message[0] & (0xFF << topBits)) return Fail(FirstOctetInvalid);
    const unsigned char* const source = em;
    em = message.data();
    if (!topBits) {
        ++em;
        --length;
    }
    RequireLengthSum(digestLength, saltLength, function);
    if (length < digestLength + saltLength + 2) return Fail(DataTooLarge);
    if (!length && topBits) throw std::invalid_argument(std::string(function) + ": a 0-bit modulus reads the byte before EM");
    if (!GuestCopyIn_nid_no_patch(message.data(), source, message.size())) GuestFault_nid_no_patch(function);
    if (em[length - 1] != PssTrailer) return Fail(LastOctetInvalid);
    const int maskedLength = length - digestLength - 1;
    if (maskedLength < 0) return Fail(MallocFailure);
    if (!maskedLength) throw std::invalid_argument(std::string(function) + ": an empty masked DB is read past its allocation");
    const unsigned char* digest = em + maskedLength;
    std::vector<unsigned char> block(static_cast<std::size_t>(maskedLength));
    if (Mgf1(block.data(), maskedLength, digest, digestLength, hash, function) < 0) return 0;
    for (std::size_t index = 0; index < block.size(); ++index) block[index] ^= em[index];
    if (topBits) block[0] &= static_cast<unsigned char>(0xFF >> (8 - topBits));
    std::size_t index = 0;
    while (!block[index] && index < block.size() - 1) ++index;
    if (block[index++] != 0x01) return Fail(SlenRecoveryFailed);
    const std::size_t salt = block.size() - index;
    if (saltLength >= 0 && salt != static_cast<std::size_t>(saltLength)) return Fail(SlenCheckFailed);
    if (!EVP_DigestInit_ex_nid_postfix(&context, hash, nullptr) || !EVP_DigestUpdate_nid_postfix(&context, PssZeroes, sizeof(PssZeroes)) ||
        !EVP_DigestUpdate_nid_postfix(&context, mHash, static_cast<std::size_t>(digestLength)))
        return 0;
    if (salt && !EVP_DigestUpdate_nid_postfix(&context, block.data() + index, salt)) return 0;
    unsigned char computed[PssMaxDigestBytes];
    if (!EVP_DigestFinal_ex_nid_postfix(&context, computed, nullptr)) return 0;
    if (std::memcmp(computed, digest, static_cast<std::size_t>(digestLength))) return Fail(BadSignature);
    return 1;
}

int AddPss(EvpMdContext& context, const LibreSslRsa* rsa, unsigned char* em, const unsigned char* mHash, const EvpMd* hash, int saltLength, const char* function) {
    const int digestLength = EVP_MD_size_nid_postfix(hash);
    if (digestLength < 0) return 0;
    if (saltLength == PssDigestSalt) saltLength = digestLength;
    else if (saltLength < PssLongestSalt) return Fail(SlenCheckFailed);
    int length = RSA_size_nid_postfix(rsa);
    const int topBits = (Bits(*static_cast<const LibreSslBignum*>(rsa->n)) - 1) & 0x7;
    if (!topBits) {
        if (!em) throw std::invalid_argument(std::string(function) + ": null EM");
        constexpr unsigned char leading = 0;
        if (!GuestCopyOut_nid_no_patch(em, &leading, sizeof(leading))) GuestFault_nid_no_patch(function);
        ++em;
        --length;
    }
    if (saltLength == PssLongestSalt) {
        const std::int64_t longest = std::int64_t(length) - digestLength - 2;
        if (longest < INT_MIN) throw std::invalid_argument(std::string(function) + ": emLen - hLen - 2 overflows int");
        saltLength = static_cast<int>(longest);
    } else {
        RequireLengthSum(digestLength, saltLength, function);
        if (length < digestLength + saltLength + 2) return Fail(DataTooLargeForKeySize);
    }
    std::vector<unsigned char> salt(static_cast<std::size_t>(saltLength > 0 ? saltLength : 0));
    if (!salt.empty()) HostEntropy_nid_no_patch(salt.data(), salt.size());
    if (!EVP_DigestInit_ex_nid_postfix(&context, hash, nullptr) || !EVP_DigestUpdate_nid_postfix(&context, PssZeroes, sizeof(PssZeroes)) ||
        !EVP_DigestUpdate_nid_postfix(&context, mHash, static_cast<std::size_t>(digestLength)))
        return 0;
    if (saltLength < 0) throw std::invalid_argument(std::string(function) + ": sLen -2 gives a negative salt length for the salt digest update");
    if (!salt.empty() && !EVP_DigestUpdate_nid_postfix(&context, salt.data(), salt.size())) return 0;
    if (!em) throw std::invalid_argument(std::string(function) + ": null EM");
    const int maskedLength = length - digestLength - 1;
    std::vector<unsigned char> message(static_cast<std::size_t>(length));
    unsigned char* digest = message.data() + maskedLength;
    if (!EVP_DigestFinal_ex_nid_postfix(&context, digest, nullptr)) return 0;
    if (Mgf1(message.data(), maskedLength, digest, digestLength, hash, function)) return 0;
    unsigned char* position = message.data() + (length - saltLength - digestLength - 2);
    *position++ ^= 0x01;
    for (unsigned char value : salt) *position++ ^= value;
    if (topBits) message[0] &= static_cast<unsigned char>(0xFF >> (8 - topBits));
    message.back() = PssTrailer;
    if (!GuestCopyOut_nid_no_patch(em, message.data(), message.size())) GuestFault_nid_no_patch(function);
    return 1;
}

}

extern "C" {

int LibreSslRsaPaddingAddPkcs1Pss_nid_no_patch(LibreSslRsa* rsa, unsigned char* em, const unsigned char* mHash, const EvpMd* hash, int saltLength) {
    EvpMdContext context;
    EVP_MD_CTX_init_nid_postfix(&context);
    const int result = AddPss(context, rsa, em, mHash, hash, saltLength, "RSA_padding_add_PKCS1_PSS_nid_postfix");
    EVP_MD_CTX_cleanup_nid_postfix(&context);
    return result;
}

int APS5_VABI RSA_padding_add_PKCS1_PSS_nid_postfix(LibreSslRsa* rsa, unsigned char* em, const unsigned char* mHash, const EvpMd* hash, int saltLength) {
    return LibreSslRsaPaddingAddPkcs1Pss_nid_no_patch(rsa, em, mHash, hash, saltLength);
}

int LibreSslRsaVerifyPkcs1Pss_nid_no_patch(LibreSslRsa* rsa, const unsigned char* mHash, const EvpMd* hash, const unsigned char* em, int saltLength) {
    EvpMdContext context;
    EVP_MD_CTX_init_nid_postfix(&context);
    const int result = VerifyPss(context, rsa, mHash, hash, em, saltLength, "RSA_verify_PKCS1_PSS_nid_postfix");
    EVP_MD_CTX_cleanup_nid_postfix(&context);
    return result;
}

int APS5_VABI RSA_verify_PKCS1_PSS_nid_postfix(LibreSslRsa* rsa, const unsigned char* mHash, const EvpMd* hash, const unsigned char* em, int saltLength) {
    return LibreSslRsaVerifyPkcs1Pss_nid_no_patch(rsa, mHash, hash, em, saltLength);
}

}

namespace {

bool DecodeLong(const Element& element, std::int64_t& result) {
    if (element.length > static_cast<long>(sizeof(std::int64_t))) return false;
    const bool negative = element.length && (element.content[0] & 0x80);
    std::uint64_t value = 0;
    for (long index = 0; index < element.length; ++index)
        value = value << 8 | static_cast<unsigned char>(negative ? element.content[index] ^ 0xFF : element.content[index]);
    result = static_cast<std::int64_t>(negative ? ~value : value);
    return result != 0x7FFFFFFF;
}

}

namespace LibreSsl {

LibreSslRsa* DecodeRsaPrivateKey(const unsigned char** input, long length, const char* function) {
    Element sequence;
    if (!ReadTop(*input, length, 16, sequence) || !sequence.constructed) return nullptr;
    if (sequence.indefinite) UnsupportedEncoding(function, "indefinite-length SEQUENCE");
    auto* rsa = RSA_new_nid_postfix();
    if (!rsa) return nullptr;
    Cursor fields {sequence.content, sequence.length};
    bool decoded = false;
    try {
        Element version;
        decoded = ReadPrimitive(fields, 2, version, function) && DecodeLong(version, rsa->version);
        for (void** number : {&rsa->n, &rsa->e, &rsa->d, &rsa->p, &rsa->q, &rsa->dmp1, &rsa->dmq1, &rsa->iqmp}) {
            Element integer;
            decoded = decoded && ReadPrimitive(fields, 2, integer, function) &&
                      (*number = NewBignum(integer.content, static_cast<std::size_t>(integer.length))) != nullptr;
        }
    } catch (...) {
        RSA_free_nid_postfix(rsa);
        throw;
    }
    if (!decoded || fields.length) {
        RSA_free_nid_postfix(rsa);
        return nullptr;
    }
    *input = sequence.end;
    return rsa;
}

bool DecodePkcs8(const unsigned char** input, long length, Pkcs8Key& key, const char* function) {
    Element sequence;
    if (!ReadTop(*input, length, 16, sequence) || !sequence.constructed) return false;
    if (sequence.indefinite) UnsupportedEncoding(function, "indefinite-length SEQUENCE");
    Cursor fields {sequence.content, sequence.length};
    Element version;
    Algorithm algorithm;
    if (!ReadPrimitive(fields, 2, version, function) || !ReadAlgorithm(fields, algorithm, function)) return false;
    const unsigned char* const start = fields.data;
    Element privateKey;
    if (ReadField(fields, -1, privateKey) != Field::Present || !ValidAny(privateKey, function)) return false;
    Advance(fields, privateKey);
    if (fields.length) {
        Element attributes;
        if (ReadField(fields, -1, attributes) != Field::Present || attributes.tagClass != 0x80 || attributes.tag != 0 ||
            !ValidAttributes(attributes, function))
            return false;
        Advance(fields, attributes);
        if (fields.length) return false;
    }
    const LibreSslAsn1Object object {nullptr, nullptr, 0, static_cast<int>(algorithm.objectLength), algorithm.object, 0};
    key.algorithm = LibreSslObjectNid_nid_no_patch(&object);
    key.keyType = privateKey.tagClass == 0 ? privateKey.tag : -3;
    key.key = key.keyType == 16 ? start : privateKey.content;
    key.keyLength = key.keyType == 16 ? privateKey.end - start : privateKey.length;
    *input = sequence.end;
    return true;
}

}
