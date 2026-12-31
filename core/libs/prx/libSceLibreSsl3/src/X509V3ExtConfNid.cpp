/* Derived from LibreSSL 4.0.0 (https://github.com/libressl/openbsd/tree/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509):
 * x509_alt.c,
 * x509_bcons.c,
 * x509_constraints.c,
 * x509_crld.c,
 * x509_info.c,
 * x509_utl.c */
/* $OpenBSD: x509_alt.c,v 1.17 2024/07/13 15:08:58 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project.
 */
/* ====================================================================
 * Copyright (c) 1999-2003 The OpenSSL Project.  All rights reserved.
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
/* $OpenBSD: x509_bcons.c,v 1.6 2024/08/31 10:03:03 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 1999.
 */
/* ====================================================================
 * Copyright (c) 1999 The OpenSSL Project.  All rights reserved.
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
/* $OpenBSD: x509_constraints.c,v 1.32 2023/09/29 15:53:59 beck Exp $ */
/*
 * Copyright (c) 2020 Bob Beck <beck@openbsd.org>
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
/* $OpenBSD: x509_crld.c,v 1.7 2024/07/13 15:08:58 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 1999.
 */
/* ====================================================================
 * Copyright (c) 1999-2008 The OpenSSL Project.  All rights reserved.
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
/* $OpenBSD: x509_info.c,v 1.5 2024/07/13 15:08:58 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 1999.
 */
/* ====================================================================
 * Copyright (c) 1999 The OpenSSL Project.  All rights reserved.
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
/* $OpenBSD: x509_utl.c,v 1.22 2024/08/31 18:38:46 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project.
 */
/* ====================================================================
 * Copyright (c) 1999-2003 The OpenSSL Project.  All rights reserved.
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
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl/include/ObjectTable.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <array>
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

constexpr int Asn1Library = 13;
constexpr int X509V3Library = 34;
constexpr int AnyFunction = 0xfff;

constexpr int MallocFailure = 65;
constexpr int IllegalCharacters = 124;
constexpr int InvalidUtf8String = 134;
constexpr int DepthExceeded = 174;
constexpr int IllegalBitStringFormat = 175;
constexpr int IllegalBoolean = 176;
constexpr int IllegalFormat = 177;
constexpr int IllegalHex = 178;
constexpr int IllegalInteger = 180;
constexpr int IllegalNullValue = 182;
constexpr int IllegalObject = 183;
constexpr int IntegerNotAsciiFormat = 185;
constexpr int InvalidNumber = 187;
constexpr int ListError = 188;
constexpr int MissingValue = 189;
constexpr int NotAsciiFormat = 190;
constexpr int ObjectNotAsciiFormat = 191;
constexpr int SequenceOrSetNeedsConfig = 192;
constexpr int UnknownTag = 194;
constexpr int UnknownFormat = 195;

constexpr int BnDec2BnError = 100;
constexpr int InvalidNullName = 108;
constexpr int InvalidNullValue = 109;
constexpr int ExtensionNameError = 115;
constexpr int ExtensionValueError = 116;
constexpr int ExtensionSettingNotSupported = 103;
constexpr int IllegalHexDigit = 113;
constexpr int InvalidBooleanString = 104;
constexpr int InvalidExtensionString = 105;
constexpr int InvalidObjectIdentifier = 110;
constexpr int OperationNotDefined = 148;
constexpr int OddNumberOfDigits = 112;
constexpr int UnknownBitStringArgument = 111;
constexpr int UnknownExtension = 129;
constexpr int UnknownExtensionName = 130;
constexpr int InvalidName = 106;
constexpr int UnsupportedOption = 117;
constexpr int BadIpAddress = 118;
constexpr int BadObject = 119;
constexpr int MissingConfValue = 124;
constexpr int InvalidSyntax = 143;

constexpr unsigned char ExplicitZeroTag = 0xa0;
constexpr unsigned char Rfc822NameTag = 0x81;
constexpr unsigned char DnsNameTag = 0x82;
constexpr unsigned char UriTag = 0x86;
constexpr unsigned char IpAddressTag = 0x87;
constexpr unsigned char RegisteredIdTag = 0x88;

constexpr std::size_t MaxLocalPart = 64;
constexpr std::size_t MaxDomainPart = 255;

constexpr std::int32_t OctetStringType = 4;

constexpr unsigned char BooleanTag = 0x01;
constexpr unsigned char IntegerTag = 0x02;
constexpr unsigned char BitStringTag = 0x03;
constexpr unsigned char OctetStringTag = 0x04;
constexpr unsigned char NullTag = 0x05;
constexpr unsigned char ObjectTag = 0x06;
constexpr unsigned char EnumeratedTag = 0x0a;
constexpr unsigned char Utf8StringTag = 0x0c;
constexpr unsigned char Ia5StringTag = 0x16;
constexpr unsigned char SequenceTag = 0x30;
constexpr unsigned char SetTag = 0x31;

constexpr std::size_t MaxWraps = 20;

void PutError(int reason) {
    LibreSslPutError_nid_no_patch(X509V3Library, AnyFunction, reason);
}

void PutAsn1Error(int reason) {
    LibreSslPutError_nid_no_patch(Asn1Library, AnyFunction, reason);
}

bool IsSpace(char value) {
    return std::isspace(static_cast<unsigned char>(value)) != 0;
}

int HexDigit(char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    return -1;
}

bool ParseHex(std::string_view text, std::vector<unsigned char>& bytes) {
    std::size_t index = 0;
    while (index < text.size()) {
        const char high = text[index++];
        if (high == ':') continue;
        if (index == text.size()) {
            PutError(OddNumberOfDigits);
            return false;
        }
        const char low = text[index++];
        const int highValue = HexDigit(high);
        const int lowValue = HexDigit(low);
        if (highValue < 0 || lowValue < 0) {
            PutError(IllegalHexDigit);
            return false;
        }
        bytes.push_back(static_cast<unsigned char>((highValue << 4) | lowValue));
    }
    return true;
}

void AppendLength(std::vector<unsigned char>& output, std::size_t length) {
    if (length < 0x80) {
        output.push_back(static_cast<unsigned char>(length));
        return;
    }
    std::array<unsigned char, sizeof(std::size_t)> encoded{};
    std::size_t count = 0;
    for (std::size_t remaining = length; remaining != 0; remaining >>= 8)
        encoded[count++] = static_cast<unsigned char>(remaining & 0xff);
    output.push_back(static_cast<unsigned char>(0x80 | count));
    while (count != 0) output.push_back(encoded[--count]);
}

void AppendTlv(std::vector<unsigned char>& output, unsigned char tag, std::span<const unsigned char> content) {
    output.push_back(tag);
    AppendLength(output, content.size());
    output.insert(output.end(), content.begin(), content.end());
}

bool IsZeroDecimal(std::string_view digits) {
    for (const char digit : digits) {
        if (digit != '0') return false;
    }
    return true;
}

std::string StripZeroes(std::string_view digits) {
    std::size_t index = 0;
    while (index + 1 < digits.size() && digits[index] == '0') ++index;
    if (digits.empty()) return "0";
    return std::string(digits.substr(index));
}

std::string AddDecimal(std::string digits, unsigned int add) {
    std::string normalized = StripZeroes(digits);
    unsigned int carry = add;
    for (std::size_t index = normalized.size(); index != 0 && carry != 0; --index) {
        const unsigned int value = static_cast<unsigned int>(normalized[index - 1] - '0') + carry;
        normalized[index - 1] = static_cast<char>('0' + value % 10);
        carry = value / 10;
    }
    while (carry != 0) {
        normalized.insert(normalized.begin(), static_cast<char>('0' + carry % 10));
        carry /= 10;
    }
    return normalized;
}

bool DecimalAtLeast(std::string_view digits, unsigned int limit) {
    const std::string normalized = StripZeroes(digits);
    const std::string bound = std::to_string(limit);
    if (normalized.size() != bound.size()) return normalized.size() > bound.size();
    return normalized >= bound;
}

std::vector<unsigned char> DecimalBytes(std::string_view digits) {
    std::string normalized = StripZeroes(digits);
    std::vector<unsigned char> reversed;
    while (!IsZeroDecimal(normalized)) {
        unsigned int remainder = 0;
        for (char& digit : normalized) {
            const unsigned int value = remainder * 10 + static_cast<unsigned int>(digit - '0');
            digit = static_cast<char>('0' + value / 256);
            remainder = value % 256;
        }
        reversed.push_back(static_cast<unsigned char>(remainder));
    }
    return std::vector<unsigned char>(reversed.rbegin(), reversed.rend());
}

std::vector<unsigned char> HexBytes(std::string_view digits) {
    std::size_t index = 0;
    while (index < digits.size() && digits[index] == '0') ++index;
    if (index == digits.size()) return {0};
    std::vector<unsigned char> bytes;
    if ((digits.size() - index) % 2 != 0) bytes.push_back(static_cast<unsigned char>(HexDigit(digits[index++])));
    while (index < digits.size()) {
        const int high = HexDigit(digits[index++]);
        const int low = HexDigit(digits[index++]);
        bytes.push_back(static_cast<unsigned char>((high << 4) | low));
    }
    return bytes;
}

std::vector<unsigned char> Base128(std::string digits) {
    std::string normalized = StripZeroes(digits);
    std::vector<unsigned char> reversed;
    while (!IsZeroDecimal(normalized)) {
        unsigned int remainder = 0;
        for (char& digit : normalized) {
            const unsigned int value = remainder * 10 + static_cast<unsigned int>(digit - '0');
            digit = static_cast<char>('0' + value / 128);
            remainder = value % 128;
        }
        reversed.push_back(static_cast<unsigned char>(remainder));
    }
    if (reversed.empty()) reversed.push_back(0);
    std::vector<unsigned char> encoded(reversed.rbegin(), reversed.rend());
    for (std::size_t index = 0; index + 1 < encoded.size(); ++index) encoded[index] |= 0x80;
    return encoded;
}

bool EncodeNumericObject(std::string_view text, std::vector<unsigned char>& content) {
    if (text.size() < 2) return false;
    if (text[0] < '0' || text[0] > '2') return false;
    const int first = text[0] - '0';
    std::size_t index = 1;
    char current = text[index++];
    std::size_t remaining = text.size() - index;
    for (;;) {
        if (remaining == 0) break;
        if (current != '.' && current != ' ') return false;
        std::string arc;
        for (;;) {
            if (remaining == 0) break;
            --remaining;
            current = text[index++];
            if (current == '.' || current == ' ') break;
            if (current < '0' || current > '9') return false;
            arc.push_back(current);
        }
        if (content.empty()) {
            if (first < 2 && DecimalAtLeast(arc, 40)) return false;
            arc = AddDecimal(arc, static_cast<unsigned int>(first * 40));
        }
        const std::vector<unsigned char> encoded = Base128(arc);
        content.insert(content.end(), encoded.begin(), encoded.end());
    }
    return !content.empty();
}

const LibreSslAsn1Object* BuiltInObjectByName(std::string_view text, bool longName) {
    for (int nid = 0; nid < LibreSslObjectCount; ++nid) {
        const LibreSslAsn1Object& object = LibreSslObjects_nid_no_patch[nid];
        if (object.nid == 0) continue;
        const char* candidate = longName ? object.longName : object.shortName;
        if (candidate && text == candidate) return &object;
    }
    for (int nid = LibreSslObjectCount; nid < LibreSsl3::ObjectCount; ++nid) {
        const LibreSslAsn1Object& object = LibreSsl3::ObjectAt(nid);
        if (object.nid == 0) continue;
        const char* candidate = longName ? object.longName : object.shortName;
        if (candidate && text == candidate) return &object;
    }
    return nullptr;
}

bool CopyBuiltInObjectEncoding(const LibreSslAsn1Object* object, std::vector<unsigned char>& content) {
    if (object->length < 0) return false;
    if (object->length > 0 && !object->data) return false;
    if (object->length == 0) {
        content.clear();
        return true;
    }
    content.assign(object->data, object->data + object->length);
    return true;
}

bool EncodeNamedObject(std::string_view text, std::vector<unsigned char>& content) {
    if (LibreSsl3::CopyRegisteredObjectEncoding(text, false, content)) return true;
    if (const LibreSslAsn1Object* object = BuiltInObjectByName(text, false))
        return CopyBuiltInObjectEncoding(object, content);
    if (LibreSsl3::CopyRegisteredObjectEncoding(text, true, content)) return true;
    if (const LibreSslAsn1Object* object = BuiltInObjectByName(text, true))
        return CopyBuiltInObjectEncoding(object, content);
    return false;
}

bool EncodeObject(std::string_view text, std::vector<unsigned char>& content) {
    return !text.empty() && (EncodeNamedObject(text, content) || EncodeNumericObject(text, content));
}

bool EncodeStrictObject(std::string_view text, std::vector<unsigned char>& content) {
    return !text.empty() && (EncodeNamedObject(text, content) || LibreSsl3::EncodeRegisteredObjectText(text, content));
}

bool IsValidUtf8(std::string_view text) {
    std::size_t index = 0;
    while (index < text.size()) {
        const unsigned char byte = static_cast<unsigned char>(text[index]);
        if (byte < 0x80) {
            ++index;
            continue;
        }
        std::size_t length = 0;
        unsigned int code = 0;
        unsigned int minimum = 0;
        if ((byte & 0xe0) == 0xc0) {
            length = 2;
            code = byte & 0x1f;
            minimum = 0x80;
        } else if ((byte & 0xf0) == 0xe0) {
            length = 3;
            code = byte & 0x0f;
            minimum = 0x800;
        } else if ((byte & 0xf8) == 0xf0) {
            length = 4;
            code = byte & 0x07;
            minimum = 0x10000;
        } else {
            return false;
        }
        if (index + length > text.size()) return false;
        for (std::size_t offset = 1; offset < length; ++offset) {
            const unsigned char continuation = static_cast<unsigned char>(text[index + offset]);
            if ((continuation & 0xc0) != 0x80) return false;
            code = (code << 6) | (continuation & 0x3f);
        }
        if (code < minimum || code > 0x10ffff || (code >= 0xd800 && code <= 0xdfff)) return false;
        index += length;
    }
    return true;
}

std::vector<unsigned char> Latin1ToUtf8(std::string_view text) {
    std::vector<unsigned char> output;
    output.reserve(text.size());
    for (const char character : text) {
        const unsigned char byte = static_cast<unsigned char>(character);
        if (byte < 0x80) {
            output.push_back(byte);
        } else {
            output.push_back(static_cast<unsigned char>(0xc0 | (byte >> 6)));
            output.push_back(static_cast<unsigned char>(0x80 | (byte & 0x3f)));
        }
    }
    return output;
}

std::vector<unsigned char> BitStringContent(const std::vector<unsigned char>& bytes) {
    std::size_t length = bytes.size();
    while (length != 0 && bytes[length - 1] == 0) --length;
    unsigned int unused = 0;
    if (length != 0) {
        const unsigned char last = bytes[length - 1];
        while (((last >> unused) & 0x01) == 0 && unused < 7) ++unused;
    }
    std::vector<unsigned char> content;
    content.reserve(length + 1);
    content.push_back(static_cast<unsigned char>(unused));
    content.insert(content.end(), bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(length));
    if (length != 0) content.back() &= static_cast<unsigned char>(0xff << unused);
    return content;
}

bool ParseBitList(std::string_view text, std::vector<unsigned char>& bytes) {
    std::size_t start = 0;
    for (;;) {
        while (start < text.size() && IsSpace(text[start])) ++start;
        const std::size_t comma = text.find(',', start);
        std::size_t end = comma == std::string_view::npos ? text.size() : comma;
        if (start == end) return false;
        while (IsSpace(text[end - 1])) --end;
        std::string_view element = text.substr(start, end - start);
        const bool negative = element.front() == '-';
        if (negative || element.front() == '+') element.remove_prefix(1);
        if (element.empty()) return false;
        unsigned long long bit = 0;
        bool overflow = false;
        for (const char digit : element) {
            if (digit < '0' || digit > '9') return false;
            if (overflow) continue;
            const unsigned long long value = static_cast<unsigned long long>(digit - '0');
            if (bit > (std::numeric_limits<unsigned long long>::max() - value) / 10) {
                overflow = true;
                continue;
            }
            bit = bit * 10 + value;
        }
        constexpr unsigned long long signedMax = static_cast<unsigned long long>(std::numeric_limits<std::int64_t>::max());
        const unsigned long long converted = negative ? 0ULL - bit : bit;
        if (overflow || converted > signedMax) {
            PutAsn1Error(InvalidNumber);
            return false;
        }
        if (converted > static_cast<unsigned long long>(std::numeric_limits<int>::max())) NotImplemented_nid_no_patch(__func__);
        const std::size_t index = static_cast<std::size_t>(converted) / 8;
        if (bytes.size() <= index) bytes.resize(index + 1, 0);
        bytes[index] |= static_cast<unsigned char>(0x80 >> (static_cast<std::size_t>(converted) % 8));
        if (comma == std::string_view::npos) return true;
        start = comma + 1;
    }
}

struct BitName {
    int bit;
    const char* shortName;
    const char* longName;
};

constexpr BitName NsCertTypeNames[] = {
    {0, "client", "SSL Client"},
    {1, "server", "SSL Server"},
    {2, "email", "S/MIME"},
    {3, "objsign", "Object Signing"},
    {4, "reserved", "Unused"},
    {5, "sslCA", "SSL CA"},
    {6, "emailCA", "S/MIME CA"},
    {7, "objCA", "Object Signing CA"},
};

constexpr BitName KeyUsageNames[] = {
    {0, "digitalSignature", "Digital Signature"},
    {1, "nonRepudiation", "Non Repudiation"},
    {2, "keyEncipherment", "Key Encipherment"},
    {3, "dataEncipherment", "Data Encipherment"},
    {4, "keyAgreement", "Key Agreement"},
    {5, "keyCertSign", "Certificate Sign"},
    {6, "cRLSign", "CRL Sign"},
    {7, "encipherOnly", "Encipher Only"},
    {8, "decipherOnly", "Decipher Only"},
};

struct ListEntry {
    std::string name;
    std::optional<std::string> value;
};

bool StripSpaces(std::string_view text, std::string& result) {
    std::size_t begin = 0;
    while (begin < text.size() && IsSpace(text[begin])) ++begin;
    if (begin == text.size()) return false;
    std::size_t last = text.size() - 1;
    while (last != begin && IsSpace(text[last])) --last;
    result.assign(text.substr(begin, last == begin ? std::string_view::npos : last + 1 - begin));
    return true;
}

bool ParseList(std::string_view text, std::vector<ListEntry>& entries) {
    std::size_t limit = 0;
    while (limit < text.size() && text[limit] != '\r' && text[limit] != '\n') ++limit;
    std::string name;
    std::string value;
    bool inValue = false;
    std::size_t start = 0;
    for (std::size_t position = 0; position < limit; ++position) {
        const char current = text[position];
        if (!inValue) {
            if (current != ':' && current != ',') continue;
            if (!StripSpaces(text.substr(start, position - start), name)) {
                PutError(InvalidNullName);
                return false;
            }
            start = position + 1;
            if (current == ':') {
                inValue = true;
            } else {
                entries.push_back({name, std::nullopt});
            }
        } else if (current == ',') {
            if (!StripSpaces(text.substr(start, position - start), value)) {
                PutError(InvalidNullValue);
                return false;
            }
            entries.push_back({name, value});
            name.clear();
            value.clear();
            inValue = false;
            start = position + 1;
        }
    }
    if (inValue) {
        if (!StripSpaces(text.substr(start), value)) {
            PutError(InvalidNullValue);
            return false;
        }
        entries.push_back({name, value});
    } else {
        if (!StripSpaces(text.substr(start), name)) {
            PutError(InvalidNullName);
            return false;
        }
        entries.push_back({name, std::nullopt});
    }
    return true;
}

bool ListValue(void* conf, std::string_view text, std::vector<ListEntry>& entries) {
    if (!text.empty() && text[0] == '@') {
        if (conf) NotImplemented_nid_no_patch(__func__);
        PutError(InvalidExtensionString);
        return false;
    }
    if (!ParseList(text, entries)) {
        PutError(InvalidExtensionString);
        return false;
    }
    return true;
}

bool EncodeBitNames(void* conf, std::string_view text, const BitName* names, std::size_t count,
    std::vector<unsigned char>& der) {
    std::vector<ListEntry> entries;
    if (!ListValue(conf, text, entries)) return false;
    std::vector<int> bits;
    int highest = -1;
    for (const ListEntry& entry : entries) {
        bool found = false;
        for (std::size_t index = 0; index < count; ++index) {
            if (entry.name == names[index].shortName || entry.name == names[index].longName) {
                if (names[index].bit > highest) highest = names[index].bit;
                bits.push_back(names[index].bit);
                found = true;
                break;
            }
        }
        if (!found) {
            PutError(UnknownBitStringArgument);
            return false;
        }
    }
    std::vector<unsigned char> bytes;
    if (highest >= 0) {
        bytes.assign(static_cast<std::size_t>(highest) / 8 + 1, 0);
        for (const int bit : bits)
            bytes[static_cast<std::size_t>(bit) / 8] |= static_cast<unsigned char>(0x80 >> (bit % 8));
    }
    const std::vector<unsigned char> content = BitStringContent(bytes);
    AppendTlv(der, BitStringTag, content);
    return true;
}

bool EncodeExtendedKeyUsage(void* conf, std::string_view text, std::vector<unsigned char>& der) {
    std::vector<ListEntry> entries;
    if (!ListValue(conf, text, entries)) return false;
    std::vector<unsigned char> content;
    for (const ListEntry& entry : entries) {
        const std::string& objectName = entry.value ? *entry.value : entry.name;
        std::vector<unsigned char> object;
        if (!EncodeObject(objectName, object)) {
            PutError(InvalidObjectIdentifier);
            return false;
        }
        AppendTlv(content, ObjectTag, object);
    }
    AppendTlv(der, SequenceTag, content);
    return true;
}

bool ParseIntegerLiteral(std::string_view text, bool& negative, std::vector<unsigned char>& magnitude) {
    if (text.empty()) return false;
    if (text.front() == '-') {
        negative = true;
        text.remove_prefix(1);
    }
    if (text.empty()) return false;
    bool hexadecimal = false;
    if (text.size() >= 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
        hexadecimal = true;
        text.remove_prefix(2);
    }
    if (text.empty()) return false;
    if (text.front() == '-') {
        negative = true;
        text.remove_prefix(1);
        if (text.empty()) NotImplemented_nid_no_patch(__func__);
    }
    for (const char digit : text) {
        if (hexadecimal ? HexDigit(digit) < 0 : (digit < '0' || digit > '9')) return false;
    }
    magnitude = hexadecimal ? HexBytes(text) : DecimalBytes(text);
    if (magnitude.size() == 1 && magnitude[0] == 0) negative = false;
    return true;
}

std::vector<unsigned char> IntegerContent(bool negative, const std::vector<unsigned char>& magnitude) {
    if (magnitude.empty() || (magnitude.size() == 1 && magnitude[0] == 0)) return {0};
    std::vector<unsigned char> content = magnitude;
    if (!negative) {
        if ((content[0] & 0x80) != 0) content.insert(content.begin(), 0);
        return content;
    }
    unsigned int carry = 1;
    for (std::size_t index = content.size(); index != 0; --index) {
        const unsigned int sum =
            static_cast<unsigned int>(static_cast<unsigned char>(~content[index - 1])) + carry;
        content[index - 1] = static_cast<unsigned char>(sum & 0xff);
        carry = sum >> 8;
    }
    if ((content[0] & 0x80) == 0) content.insert(content.begin(), 0xff);
    while (content.size() > 1 && content[0] == 0xff && (content[1] & 0x80) != 0)
        content.erase(content.begin());
    return content;
}

bool IsAscii(char value) {
    return static_cast<unsigned char>(value) < 0x80;
}

bool IsAlphaNumeric(char value) {
    return (value >= '0' && value <= '9') || (value >= 'a' && value <= 'z') || (value >= 'A' && value <= 'Z');
}

bool IsValidDomain(std::string_view domain, bool wildcards) {
    if (domain.size() > MaxDomainPart) return false;
    char previous = 0;
    char current = 0;
    int component = 0;
    for (std::size_t index = 0; index < domain.size(); ++index) {
        previous = current;
        current = domain[index];
        if (!IsAlphaNumeric(current) && current != '-' && current != '.' && current != '_' && current != '*') return false;
        if (!wildcards && current == '*') return false;
        if (current == '-' && (component == 0 || index == domain.size() - 1)) return false;
        if (current == '.' && ((component == 0 && index != 0) || index == domain.size() - 1)) return false;
        if (current == '.') {
            if (previous == '-') return false;
            component = 0;
            continue;
        }
        if (previous == '*') return false;
        if (++component > 63) return false;
    }
    return true;
}

bool IsDottedQuad(std::string_view text) {
    int parts = 0;
    std::size_t index = 0;
    for (;;) {
        unsigned int value = 0;
        const std::size_t start = index;
        while (index < text.size() && text[index] >= '0' && text[index] <= '9') {
            value = value * 10 + static_cast<unsigned int>(text[index++] - '0');
            if (value > 255) return false;
        }
        if (index == start || (index - start > 1 && text[start] == '0')) return false;
        ++parts;
        if (index == text.size()) return parts == 4;
        if (text[index++] != '.' || parts == 4) return false;
    }
}

bool IsValidDnsName(std::string_view name) {
    if (name.empty() || name.front() == '.') return false;
    if (name.size() < 4 && name.front() == '*') return false;
    return IsValidDomain(name, true);
}

bool IsValidHost(std::string_view host, bool permitAddress) {
    if (host.empty() || host.front() == '.') return false;
    if (!permitAddress && IsDottedQuad(host)) return false;
    return IsValidDomain(host, false);
}

bool IsLocalPartCharacter(char value) {
    constexpr std::string_view Punctuation = "!#$%&'*+-/=?^_`{|}~.";
    return IsAlphaNumeric(value) || Punctuation.find(value) != std::string_view::npos;
}

bool IsValidMailbox(std::string_view mailbox) {
    if (mailbox.empty() || mailbox.size() > MaxLocalPart + MaxDomainPart + 1) return false;
    std::string working;
    std::string domain;
    bool hasLocal = false;
    bool accept = false;
    bool quoted = false;
    for (std::size_t index = 0; index < mailbox.size(); ++index) {
        const char current = mailbox[index];
        const char next = index + 1 < mailbox.size() ? mailbox[index + 1] : 0;
        if (!IsAscii(current) || current == '\r' || current == '\n') return false;
        if (index == 0) {
            if (current == '"') quoted = true;
            if (current == '.') return false;
        }
        if (accept) {
            if (working.size() >= MaxDomainPart) return false;
            working.push_back(current);
            accept = false;
            continue;
        }
        if (hasLocal) {
            if (working.size() >= MaxDomainPart) return false;
            working.push_back(current);
            if (index == mailbox.size() - 1) domain = working;
            continue;
        }
        if (working.size() >= MaxLocalPart) break;
        if (quoted) {
            if (current == '\\') {
                accept = true;
                continue;
            }
            if (current == '"' && index != 0) {
                if (next != '@') return false;
                quoted = false;
            }
            if (current == '\t') return false;
            working.push_back(current);
            continue;
        }
        if (current == '@') {
            if (working.empty()) return false;
            hasLocal = true;
            working.clear();
            continue;
        }
        if (current == '\\') {
            if (!IsLocalPartCharacter(next)) return false;
            accept = true;
        }
        if (!IsLocalPartCharacter(current)) return false;
        working.push_back(current);
    }
    return hasLocal && !domain.empty() && IsValidHost(domain, false);
}

bool IsValidUri(std::string_view uri) {
    if (uri.size() < 3) return false;
    std::size_t authority = std::string_view::npos;
    for (std::size_t index = 0; index + 1 < uri.size(); ++index) {
        if (!IsAscii(uri[index])) return false;
        if (uri[index] == '/' && uri[index + 1] == '/') {
            authority = index + 2;
            break;
        }
    }
    if (authority == std::string_view::npos) return true;
    std::size_t host = std::string_view::npos;
    std::size_t length = 0;
    for (std::size_t index = authority; index < uri.size(); ++index) {
        const char current = uri[index];
        if (!IsAscii(current)) return false;
        if (current == '@') {
            length = 0;
            if (host != std::string_view::npos) break;
            host = index + 1;
            continue;
        }
        if (current == ':' || current == '/' || current == '?' || current == '#') break;
        ++length;
    }
    if (length == 0) return false;
    if (host == std::string_view::npos) host = authority;
    return IsValidHost(uri.substr(host, length), true);
}

bool ParseIpv4(const char* text, unsigned char* address) {
    int octets[4]{};
    if (std::sscanf(text, "%d.%d.%d.%d", &octets[0], &octets[1], &octets[2], &octets[3]) != 4) return false;
    for (int index = 0; index < 4; ++index) {
        if (octets[index] < 0 || octets[index] > 255) return false;
        address[index] = static_cast<unsigned char>(octets[index]);
    }
    return true;
}

bool ParseIpv6(const std::string& text, std::array<unsigned char, 16>& address) {
    std::array<unsigned char, 16> groups{};
    std::size_t total = 0;
    std::size_t zeroPosition = std::string::npos;
    int zeroCount = 0;
    std::size_t start = 0;
    for (;;) {
        const std::size_t colon = text.find(':', start);
        const std::size_t end = colon == std::string::npos ? text.size() : colon;
        const std::size_t length = end - start;
        if (total == 16) return false;
        if (length == 0) {
            if (zeroPosition == std::string::npos) zeroPosition = total;
            else if (zeroPosition != total) return false;
            ++zeroCount;
        } else if (length > 4) {
            if (total > 12 || end != text.size() || !ParseIpv4(text.c_str() + start, groups.data() + total)) return false;
            total += 4;
        } else {
            unsigned int value = 0;
            for (std::size_t index = start; index < end; ++index) {
                const int digit = HexDigit(text[index]);
                if (digit < 0) return false;
                value = (value << 4) | static_cast<unsigned int>(digit);
            }
            groups[total++] = static_cast<unsigned char>(value >> 8);
            groups[total++] = static_cast<unsigned char>(value & 0xff);
        }
        if (colon == std::string::npos) break;
        start = colon + 1;
    }
    address = groups;
    if (zeroPosition == std::string::npos) return total == 16;
    if (total == 16 || zeroCount > 3) return false;
    if (zeroCount == 3 && total > 0) return false;
    if (zeroCount == 2 && zeroPosition != 0 && zeroPosition != total) return false;
    if (zeroCount == 1 && (zeroPosition == 0 || zeroPosition == total)) return false;
    address.fill(0);
    std::copy(groups.begin(), groups.begin() + static_cast<std::ptrdiff_t>(zeroPosition), address.begin());
    std::copy(groups.begin() + static_cast<std::ptrdiff_t>(zeroPosition), groups.begin() + static_cast<std::ptrdiff_t>(total),
        address.begin() + static_cast<std::ptrdiff_t>(zeroPosition + 16 - total));
    return true;
}

bool NameMatches(std::string_view name, std::string_view expected) {
    if (name.substr(0, expected.size()) != expected) return false;
    return name.size() == expected.size() || name[expected.size()] == '.';
}

bool EncodeGeneralName(std::string_view name, const std::optional<std::string>& value,
    std::vector<unsigned char>& der) {
    if (!value) {
        PutError(MissingConfValue);
        return false;
    }
    unsigned char tag = 0;
    if (NameMatches(name, "email")) tag = Rfc822NameTag;
    else if (NameMatches(name, "URI")) tag = UriTag;
    else if (NameMatches(name, "DNS")) tag = DnsNameTag;
    else if (NameMatches(name, "RID")) tag = RegisteredIdTag;
    else if (NameMatches(name, "IP")) tag = IpAddressTag;
    else if (NameMatches(name, "dirName") || NameMatches(name, "otherName")) NotImplemented_nid_no_patch(__func__);
    else {
        PutError(UnsupportedOption);
        return false;
    }
    std::vector<unsigned char> content;
    if (tag == RegisteredIdTag) {
        if (!EncodeStrictObject(*value, content)) {
            PutError(BadObject);
            return false;
        }
    } else if (tag == IpAddressTag) {
        if (value->find(':') == std::string::npos) {
            content.resize(4);
            if (!ParseIpv4(value->c_str(), content.data())) {
                PutError(BadIpAddress);
                return false;
            }
        } else {
            std::array<unsigned char, 16> address{};
            if (!ParseIpv6(*value, address)) {
                PutError(BadIpAddress);
                return false;
            }
            content.assign(address.begin(), address.end());
        }
    } else {
        const bool valid = tag == DnsNameTag ? IsValidDnsName(*value)
            : tag == UriTag ? IsValidUri(*value) : IsValidMailbox(*value);
        if (!valid) {
            PutError(BadObject);
            return false;
        }
        content.assign(value->begin(), value->end());
    }
    AppendTlv(der, tag, content);
    return true;
}

bool EncodeAlternativeNames(void* conf, int nid, std::string_view text, std::vector<unsigned char>& der) {
    std::vector<ListEntry> entries;
    if (!ListValue(conf, text, entries)) return false;
    std::vector<unsigned char> content;
    for (const ListEntry& entry : entries) {
        const bool copiesSubject = nid == 85 && NameMatches(entry.name, "email") && entry.value &&
            (*entry.value == "copy" || *entry.value == "move");
        const bool copiesIssuer = nid == 86 && NameMatches(entry.name, "issuer") && entry.value == "copy";
        if (copiesSubject || copiesIssuer) NotImplemented_nid_no_patch(__func__);
        if (!EncodeGeneralName(entry.name, entry.value, content)) return false;
    }
    AppendTlv(der, SequenceTag, content);
    return true;
}

bool EncodeBasicConstraints(void* conf, std::string_view text, std::vector<unsigned char>& der) {
    std::vector<ListEntry> entries;
    if (!ListValue(conf, text, entries)) return false;
    bool authority = false;
    std::optional<std::vector<unsigned char>> pathLength;
    for (const ListEntry& entry : entries) {
        if (entry.name == "CA") {
            const std::string value = entry.value.value_or("");
            if (value == "TRUE" || value == "true" || value == "Y" || value == "y" || value == "YES" || value == "yes") {
                authority = true;
            } else if (value == "FALSE" || value == "false" || value == "N" || value == "n" || value == "NO" || value == "no") {
                authority = false;
            } else {
                PutError(InvalidBooleanString);
                return false;
            }
        } else if (entry.name == "pathlen") {
            if (!entry.value) {
                PutError(InvalidNullValue);
                return false;
            }
            bool negative = false;
            std::vector<unsigned char> magnitude;
            if (!ParseIntegerLiteral(*entry.value, negative, magnitude)) {
                PutError(BnDec2BnError);
                return false;
            }
            pathLength = IntegerContent(negative, magnitude);
        } else {
            PutError(InvalidName);
            return false;
        }
    }
    std::vector<unsigned char> content;
    if (authority) content = {BooleanTag, 0x01, 0xff};
    if (pathLength) AppendTlv(content, IntegerTag, *pathLength);
    AppendTlv(der, SequenceTag, content);
    return true;
}

bool EncodeDistributionPoints(void* conf, std::string_view text, std::vector<unsigned char>& der) {
    std::vector<ListEntry> entries;
    if (!ListValue(conf, text, entries)) return false;
    std::vector<unsigned char> content;
    for (const ListEntry& entry : entries) {
        if (!entry.value) NotImplemented_nid_no_patch(__func__);
        std::vector<unsigned char> name;
        if (!EncodeGeneralName(entry.name, entry.value, name)) return false;
        std::vector<unsigned char> fullName;
        AppendTlv(fullName, ExplicitZeroTag, name);
        std::vector<unsigned char> point;
        AppendTlv(point, ExplicitZeroTag, fullName);
        AppendTlv(content, SequenceTag, point);
    }
    AppendTlv(der, SequenceTag, content);
    return true;
}

bool EncodeAccessDescriptions(void* conf, std::string_view text, std::vector<unsigned char>& der) {
    std::vector<ListEntry> entries;
    if (!ListValue(conf, text, entries)) return false;
    std::vector<unsigned char> content;
    for (const ListEntry& entry : entries) {
        const std::size_t separator = entry.name.find(';');
        if (separator == std::string::npos) {
            PutError(InvalidSyntax);
            return false;
        }
        std::vector<unsigned char> location;
        if (!EncodeGeneralName(std::string_view(entry.name).substr(separator + 1), entry.value, location)) return false;
        std::vector<unsigned char> method;
        if (!EncodeStrictObject(std::string_view(entry.name).substr(0, separator), method)) {
            PutError(BadObject);
            return false;
        }
        std::vector<unsigned char> description;
        AppendTlv(description, ObjectTag, method);
        description.insert(description.end(), location.begin(), location.end());
        AppendTlv(content, SequenceTag, description);
    }
    AppendTlv(der, SequenceTag, content);
    return true;
}

enum class Format {
    Ascii,
    Utf8,
    Hex,
    BitList,
};

enum class SimpleType {
    Boolean,
    Integer,
    Enumerated,
    Null,
    Object,
    OctetString,
    BitString,
    Ia5String,
    Utf8String,
    Sequence,
    Set,
};

struct Wrap {
    unsigned char tag;
    bool pad;
};

struct Asn1Value {
    SimpleType type = SimpleType::Null;
    Format format = Format::Ascii;
    std::string text;
    std::vector<Wrap> wraps;
};

bool LookupSimpleType(std::string_view name, SimpleType& type) {
    if (name == "BOOL" || name == "BOOLEAN") {
        type = SimpleType::Boolean;
    } else if (name == "INT" || name == "INTEGER") {
        type = SimpleType::Integer;
    } else if (name == "ENUM" || name == "ENUMERATED") {
        type = SimpleType::Enumerated;
    } else if (name == "NULL") {
        type = SimpleType::Null;
    } else if (name == "OID" || name == "OBJECT") {
        type = SimpleType::Object;
    } else if (name == "OCT" || name == "OCTETSTRING") {
        type = SimpleType::OctetString;
    } else if (name == "BITSTR" || name == "BITSTRING") {
        type = SimpleType::BitString;
    } else if (name == "IA5" || name == "IA5STRING") {
        type = SimpleType::Ia5String;
    } else if (name == "UTF8" || name == "UTF8String") {
        type = SimpleType::Utf8String;
    } else {
        return false;
    }
    return true;
}

std::optional<Wrap> LookupWrap(std::string_view name) {
    if (name == "SEQWRAP") return Wrap{SequenceTag, false};
    if (name == "SETWRAP") return Wrap{SetTag, false};
    if (name == "BITWRAP") return Wrap{BitStringTag, true};
    if (name == "OCTWRAP") return Wrap{OctetStringTag, false};
    return std::nullopt;
}

void ApplyWraps(const std::vector<Wrap>& wraps, std::vector<unsigned char>& der) {
    for (auto wrap = wraps.rbegin(); wrap != wraps.rend(); ++wrap) {
        std::vector<unsigned char> content;
        content.reserve(der.size() + 1);
        if (wrap->pad) content.push_back(0);
        content.insert(content.end(), der.begin(), der.end());
        der.clear();
        AppendTlv(der, wrap->tag, content);
    }
}

bool IsUnsupportedTag(std::string_view name) {
    constexpr std::string_view Names[] = {
        "UTCTIME", "UTC", "GENERALIZEDTIME", "GENTIME", "UNIVERSALSTRING", "UNIV",
        "BMP", "BMPSTRING", "VISIBLESTRING", "VISIBLE", "PRINTABLESTRING", "PRINTABLE",
        "T61", "T61STRING", "TELETEXSTRING", "GeneralString", "GENSTR", "NUMERIC",
        "NUMERICSTRING", "SEQUENCE", "SEQ", "SET",
    };
    for (const std::string_view candidate : Names) {
        if (candidate == name) return true;
    }
    return false;
}

bool ParseAsn1(std::string_view text, LibreSsl3X509V3Context* ctx, Asn1Value& result) {
    Format format = Format::Ascii;
    std::size_t start = 0;
    for (;;) {
        const std::size_t comma = text.find(',', start);
        const std::size_t end = comma == std::string_view::npos ? text.size() : comma;
        std::size_t begin = start;
        std::size_t trimmed = end;
        while (begin < end && IsSpace(text[begin])) ++begin;
        while (trimmed > begin && IsSpace(text[trimmed - 1])) --trimmed;
        if (begin == trimmed) {
            PutAsn1Error(UnknownTag);
            return false;
        }
        const std::string_view element = text.substr(begin, trimmed - begin);
        const std::size_t colon = element.find(':');
        const std::string_view name = colon == std::string_view::npos ? element : element.substr(0, colon);
        const std::string_view value = colon == std::string_view::npos ? std::string_view() : element.substr(colon + 1);
        const bool missingValue =
            colon == std::string_view::npos && (comma != std::string_view::npos || trimmed != end);
        SimpleType type;
        if (LookupSimpleType(name, type)) {
            if (missingValue) {
                PutAsn1Error(MissingValue);
                return false;
            }
            result.type = type;
            result.format = format;
            result.text.assign(colon == std::string_view::npos ? std::string_view() : text.substr(begin + colon + 1));
            return true;
        }
        if (name == "FORM" || name == "FORMAT") {
            if (colon == std::string_view::npos) {
                PutAsn1Error(IllegalFormat);
                return false;
            }
            if (value.rfind("ASCII", 0) == 0) {
                format = Format::Ascii;
            } else if (value.rfind("UTF8", 0) == 0) {
                format = Format::Utf8;
            } else if (value.rfind("HEX", 0) == 0) {
                format = Format::Hex;
            } else if (value.rfind("BITLIST", 0) == 0) {
                format = Format::BitList;
            } else {
                PutAsn1Error(UnknownFormat);
                return false;
            }
        } else if (name == "IMP" || name == "IMPLICIT" || name == "EXP" || name == "EXPLICIT") {
            if (colon == std::string_view::npos) return false;
            NotImplemented_nid_no_patch(__func__);
        } else if (const std::optional<Wrap> wrap = LookupWrap(name)) {
            if (result.wraps.size() == MaxWraps) {
                PutAsn1Error(DepthExceeded);
                return false;
            }
            result.wraps.push_back(*wrap);
        } else if (IsUnsupportedTag(name)) {
            if (missingValue) {
                PutAsn1Error(MissingValue);
                return false;
            }
            if (name == "SEQ" || name == "SEQUENCE" || name == "SET") {
                if (!ctx) {
                    PutAsn1Error(SequenceOrSetNeedsConfig);
                    return false;
                }
                if (colon != std::string_view::npos) {
                    if (ctx->database) NotImplemented_nid_no_patch(__func__);
                    PutError(OperationNotDefined);
                    return false;
                }
                result.type = name == "SET" ? SimpleType::Set : SimpleType::Sequence;
                result.format = format;
                result.text.clear();
                return true;
            }
            NotImplemented_nid_no_patch(__func__);
        } else {
            PutAsn1Error(UnknownTag);
            return false;
        }
        if (comma == std::string_view::npos) return false;
        start = comma + 1;
    }
}

bool EncodeString(const Asn1Value& value, const std::string_view text, std::vector<unsigned char>& der) {
    switch (value.type) {
    case SimpleType::Boolean: {
        if (value.format != Format::Ascii) {
            PutAsn1Error(NotAsciiFormat);
            return false;
        }
        unsigned char encoded = 0;
        if (text == "TRUE" || text == "true" || text == "Y" || text == "y" || text == "YES" || text == "yes") {
            encoded = 0xff;
        } else if (text == "FALSE" || text == "false" || text == "N" || text == "n" || text == "NO" || text == "no") {
            encoded = 0x00;
        } else {
            PutError(InvalidBooleanString);
            PutAsn1Error(IllegalBoolean);
            return false;
        }
        const std::array<unsigned char, 1> content{encoded};
        AppendTlv(der, BooleanTag, content);
        return true;
    }
    case SimpleType::Integer:
    case SimpleType::Enumerated: {
        if (value.format != Format::Ascii) {
            PutAsn1Error(IntegerNotAsciiFormat);
            return false;
        }
        bool negative = false;
        std::vector<unsigned char> magnitude;
        if (!ParseIntegerLiteral(text, negative, magnitude)) {
            PutError(BnDec2BnError);
            PutAsn1Error(IllegalInteger);
            return false;
        }
        const std::vector<unsigned char> content = IntegerContent(negative, magnitude);
        AppendTlv(der, value.type == SimpleType::Integer ? IntegerTag : EnumeratedTag, content);
        return true;
    }
    case SimpleType::Null: {
        if (!text.empty()) {
            PutAsn1Error(IllegalNullValue);
            return false;
        }
        AppendTlv(der, NullTag, std::span<const unsigned char>());
        return true;
    }
    case SimpleType::Object: {
        if (value.format != Format::Ascii) {
            PutAsn1Error(ObjectNotAsciiFormat);
            return false;
        }
        std::vector<unsigned char> content;
        if (!EncodeObject(text, content)) {
            PutAsn1Error(IllegalObject);
            return false;
        }
        AppendTlv(der, ObjectTag, content);
        return true;
    }
    case SimpleType::OctetString:
    case SimpleType::BitString: {
        std::vector<unsigned char> bytes;
        bool bitList = false;
        if (value.format == Format::Hex) {
            if (!ParseHex(text, bytes)) {
                PutAsn1Error(IllegalHex);
                return false;
            }
        } else if (value.format == Format::Ascii) {
            bytes.assign(text.begin(), text.end());
        } else if (value.format == Format::BitList && value.type == SimpleType::BitString) {
            if (!ParseBitList(text, bytes)) {
                PutAsn1Error(ListError);
                return false;
            }
            bitList = true;
        } else {
            PutAsn1Error(IllegalBitStringFormat);
            return false;
        }
        if (value.type == SimpleType::OctetString) {
            AppendTlv(der, OctetStringTag, bytes);
        } else if (bitList) {
            const std::vector<unsigned char> content = BitStringContent(bytes);
            AppendTlv(der, BitStringTag, content);
        } else {
            bytes.insert(bytes.begin(), 0);
            AppendTlv(der, BitStringTag, bytes);
        }
        return true;
    }
    case SimpleType::Ia5String: {
        if (value.format != Format::Ascii && value.format != Format::Utf8) {
            PutAsn1Error(IllegalFormat);
            return false;
        }
        if (value.format == Format::Utf8 && !IsValidUtf8(text)) {
            PutAsn1Error(InvalidUtf8String);
            PutAsn1Error(MallocFailure);
            return false;
        }
        for (const char character : text) {
            if (static_cast<unsigned char>(character) >= 0x80) {
                PutAsn1Error(IllegalCharacters);
                PutAsn1Error(MallocFailure);
                return false;
            }
        }
        AppendTlv(der, Ia5StringTag, std::span<const unsigned char>(
            reinterpret_cast<const unsigned char*>(text.data()), text.size()));
        return true;
    }
    case SimpleType::Utf8String: {
        if (value.format == Format::Ascii) {
            const std::vector<unsigned char> content = Latin1ToUtf8(text);
            AppendTlv(der, Utf8StringTag, content);
            return true;
        }
        if (value.format != Format::Utf8) {
            PutAsn1Error(IllegalFormat);
            return false;
        }
        if (!IsValidUtf8(text)) {
            PutAsn1Error(InvalidUtf8String);
            PutAsn1Error(MallocFailure);
            return false;
        }
        AppendTlv(der, Utf8StringTag, std::span<const unsigned char>(
            reinterpret_cast<const unsigned char*>(text.data()), text.size()));
        return true;
    }
    case SimpleType::Sequence:
        AppendTlv(der, SequenceTag, std::span<const unsigned char>());
        return true;
    case SimpleType::Set:
        AppendTlv(der, SetTag, std::span<const unsigned char>());
        return true;
    }
    return false;
}

bool ConsumeCritical(std::string_view& text) {
    if (text.size() < 9 || text.substr(0, 9) != "critical,") return false;
    text.remove_prefix(9);
    while (!text.empty() && IsSpace(text.front())) text.remove_prefix(1);
    return true;
}

int ConsumeGeneric(std::string_view& text) {
    int type = 0;
    if (text.size() >= 4 && text.substr(0, 4) == "DER:") {
        text.remove_prefix(4);
        type = 1;
    } else if (text.size() >= 5 && text.substr(0, 5) == "ASN1:") {
        text.remove_prefix(5);
        type = 2;
    } else {
        return 0;
    }
    while (!text.empty() && IsSpace(text.front())) text.remove_prefix(1);
    return type;
}

const LibreSslAsn1Object* NidObject(int nid) {
    if (nid <= 0) return nullptr;
    return LibreSsl3::ObjectByNid(nid);
}

LibreSsl3X509Extension* BuildExtension(int nid, bool critical, const std::vector<unsigned char>& der) {
    if (nid <= 0) return nullptr;
    if (der.size() > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) return nullptr;
    const LibreSslAsn1Object* object = nullptr;
    Asn1Object_nid_no_patch* ownedObject = nullptr;
    if (nid >= LibreSsl3::ObjectCount) {
        ownedObject = LibreSsl3::DuplicateRegisteredObject(nid);
        if (!ownedObject) return nullptr;
        object = reinterpret_cast<const LibreSslAsn1Object*>(ownedObject);
    } else {
        object = NidObject(nid);
        if (!object) return nullptr;
    }
    auto* value = static_cast<Asn1String*>(malloc_nid_postfix(sizeof(Asn1String)));
    if (!value) {
        ASN1_OBJECT_free_nid_postfix(ownedObject);
        return nullptr;
    }
    auto* data = static_cast<unsigned char*>(calloc_nid_postfix(der.size() + 1, 1));
    if (!data) {
        free_nid_postfix(value);
        ASN1_OBJECT_free_nid_postfix(ownedObject);
        return nullptr;
    }
    if (!der.empty()) std::memcpy(data, der.data(), der.size());
    *value = {static_cast<std::int32_t>(der.size()), OctetStringType, data, 0};
    auto* extension =
        static_cast<LibreSsl3X509Extension*>(calloc_nid_postfix(1, sizeof(LibreSsl3X509Extension)));
    if (!extension) {
        ASN1_OCTET_STRING_free_nid_postfix(value);
        ASN1_OBJECT_free_nid_postfix(ownedObject);
        return nullptr;
    }
    extension->object = object;
    extension->critical = critical ? 1 : 0;
    extension->value = value;
    return extension;
}

bool IsStandardExtension(int nid) {
    constexpr std::array<int, 42> Nids = {
        71, 72, 73, 74, 75, 76, 77, 78, 82, 83, 84, 85, 86, 87, 88, 89, 90, 103, 126, 140, 141,
        142, 177, 290, 291, 366, 367, 368, 370, 371, 398, 401, 430, 666, 747, 748, 770, 771, 857,
        1018, 1019, 1021,
    };
    for (const int candidate : Nids) {
        if (candidate == nid) return true;
    }
    return false;
}

LibreSsl3X509Extension* PlainExtension(void* conf, int nid, bool critical, std::string_view text) {
    if (nid == 0) {
        PutError(UnknownExtensionName);
        return nullptr;
    }
    if (!IsStandardExtension(nid)) {
        PutError(UnknownExtension);
        return nullptr;
    }
    std::vector<unsigned char> der;
    switch (nid) {
    case 71:
        if (!EncodeBitNames(conf, text, NsCertTypeNames, std::size(NsCertTypeNames), der)) return nullptr;
        break;
    case 72:
    case 73:
    case 74:
    case 75:
    case 76:
    case 77:
    case 78:
        AppendTlv(der, Ia5StringTag,
            std::span<const unsigned char>(reinterpret_cast<const unsigned char*>(text.data()), text.size()));
        break;
    case 82: {
        if (text == "hash") NotImplemented_nid_no_patch(__func__);
        std::vector<unsigned char> bytes;
        if (!ParseHex(text, bytes)) return nullptr;
        AppendTlv(der, OctetStringTag, bytes);
        break;
    }
    case 83:
        if (!EncodeBitNames(conf, text, KeyUsageNames, std::size(KeyUsageNames), der)) return nullptr;
        break;
    case 85:
    case 86:
        if (!EncodeAlternativeNames(conf, nid, text, der)) return nullptr;
        break;
    case 87:
        if (!EncodeBasicConstraints(conf, text, der)) return nullptr;
        break;
    case 103:
    case 857:
        if (!EncodeDistributionPoints(conf, text, der)) return nullptr;
        break;
    case 177:
    case 398:
        if (!EncodeAccessDescriptions(conf, text, der)) return nullptr;
        break;
    case 126:
        if (!EncodeExtendedKeyUsage(conf, text, der)) return nullptr;
        break;
    case 1018:
    case 1021:
        PutError(ExtensionSettingNotSupported);
        return nullptr;
    case 1019:
        der = {NullTag, 0x00};
        break;
    case 748: {
        bool negative = false;
        std::vector<unsigned char> magnitude;
        if (!ParseIntegerLiteral(text, negative, magnitude)) {
            PutError(BnDec2BnError);
            return nullptr;
        }
        AppendTlv(der, IntegerTag, IntegerContent(negative, magnitude));
        break;
    }
    default:
        NotImplemented_nid_no_patch(__func__);
    }
    return BuildExtension(nid, critical, der);
}

}

extern "C" LibreSsl3X509Extension* APS5_VABI X509V3_EXT_conf_nid_nid_postfix(void* conf,
    LibreSsl3X509V3Context* ctx, int ext_nid, const char* value) {
    if (!value) return nullptr;
    std::string copied;
    const int savedErrno = errno;
    int error = CopyGuestString_nid_no_patch(value, 65536, copied);
    if (error == 63) error = CopyGuestString_nid_no_patch(value, 1u << 20, copied);
    errno = savedErrno;
    if (error != 0) return nullptr;
    std::string_view text(copied);
    const bool critical = ConsumeCritical(text);
    const int generic = ConsumeGeneric(text);
    if (generic == 1) {
        std::vector<unsigned char> der;
        if (!ParseHex(text, der)) {
            PutError(ExtensionValueError);
            return nullptr;
        }
        if (!NidObject(ext_nid)) {
            PutError(ExtensionNameError);
            return nullptr;
        }
        return BuildExtension(ext_nid, critical, der);
    }
    if (generic == 2) {
        Asn1Value parsed;
        std::vector<unsigned char> der;
        if (!ParseAsn1(text, ctx, parsed) || !EncodeString(parsed, parsed.text, der)) {
            PutError(ExtensionValueError);
            return nullptr;
        }
        ApplyWraps(parsed.wraps, der);
        if (!NidObject(ext_nid)) {
            PutError(ExtensionNameError);
            return nullptr;
        }
        return BuildExtension(ext_nid, critical, der);
    }
    return PlainExtension(conf, ext_nid, critical, text);
}
