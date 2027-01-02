/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a)
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_cpols.c */
/* $OpenBSD: x509_cpols.c,v 1.13 2024/07/13 15:08:58 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 1999.
 */
/* ====================================================================
 * Copyright (c) 1999-2004 The OpenSSL Project.  All rights reserved.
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
/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a)
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/ocsp/ocsp_asn.c */
/* $OpenBSD: ocsp_asn.c,v 1.12 2024/07/08 14:53:11 beck Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2000.
 */
/* ====================================================================
 * Copyright (c) 2000 The OpenSSL Project.  All rights reserved.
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
/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a)

 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_pcons.c */
/* $OpenBSD: x509_pcons.c,v 1.6 2024/08/31 10:03:03 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project.
 */
/* ====================================================================
 * Copyright (c) 2003 The OpenSSL Project.  All rights reserved.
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
/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a)
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_pmaps.c */
/* $OpenBSD: x509_pmaps.c,v 1.6 2024/08/31 10:03:03 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project.
 */
/* ====================================================================
 * Copyright (c) 2003 The OpenSSL Project.  All rights reserved.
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
/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a)
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_ncons.c */
/* $OpenBSD: x509_ncons.c,v 1.11 2024/07/13 15:08:58 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project.
 */
/* ====================================================================
 * Copyright (c) 2003 The OpenSSL Project.  All rights reserved.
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
/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a)
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509_asid.c */
/*	$OpenBSD: x509_asid.c,v 1.45 2024/07/13 15:08:58 tb Exp $ */
/*
 * Contributed to the OpenSSL Project by the American Registry for
 * Internet Numbers ("ARIN").
 */
/* ====================================================================
 * Copyright (c) 2006-2018 The OpenSSL Project.  All rights reserved.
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
 */

#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/General.hpp"
#include "X509V3ExtD2iTypes.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using LibreSsl3::Private::AccessDescription;
using LibreSsl3::Private::DistPoint;
using LibreSsl3::Private::DistPointName;
using LibreSsl3::Private::IssuingDistPoint;

constexpr int Asn1Library = 13;
constexpr int AnyFunction = 0xfff;
constexpr int NestedAsn1Error = 58;
constexpr int MallocFailure = 65;
constexpr int BadObjectHeader = 102;
constexpr int InvalidTimeFormat = 132;
constexpr int MissingEoc = 137;
constexpr int StringTooShort = 152;
constexpr int SequenceLengthMismatch = 148;
constexpr int SequenceNotConstructed = 149;
constexpr int TooLong = 155;
constexpr int UnexpectedEoc = 159;
constexpr int WrongTag = 168;
constexpr int NestedAsn1String = 197;
constexpr int InvalidObjectEncoding = 216;
constexpr int InvalidBitStringBitsLeft = 220;
constexpr int TypeNotPrimitive = 231;
constexpr int TypeNotConstructed = 156;
constexpr int NullIsWrongLength = 144;
constexpr int FieldMissing = 121;

constexpr std::uint32_t IntegerTag = 2;
constexpr std::uint32_t BitStringTag = 3;
constexpr std::uint32_t OctetStringTag = 4;
constexpr std::uint32_t NullTag = 5;
constexpr std::uint32_t ObjectTag = 6;
constexpr std::uint32_t EnumeratedTag = 10;
constexpr std::uint32_t SequenceTag = 16;
constexpr std::uint32_t Ia5StringTag = 22;
constexpr std::uint32_t GeneralizedTimeTag = 24;

constexpr std::int32_t BitStringType = 3;
constexpr std::int32_t OctetStringType = 4;
constexpr std::int32_t EnumeratedType = 10;
constexpr std::int32_t Ia5StringType = 22;
constexpr std::int32_t GeneralizedTimeType = 24;
constexpr std::int32_t NegativeType = 0x100;
constexpr std::int64_t BitsLeftFlag = 0x08;
constexpr int ObjectDynamic = 0x01;
constexpr int ObjectDynamicData = 0x08;
constexpr std::uint8_t ContextClass = 2;
constexpr int MaxStringNesting = 5;

enum class Decoder {
    BitString,
    OctetString,
    Integer,
    Enumerated,
    Ia5String,
    BasicConstraints,
    ExtendedKeyUsage,
    UsagePeriod,
    GeneralizedTime,
    Object,
    OcspNonce,
    AuthorityKeyId,
    GeneralNames,
    PrecertSctList,
    CertSctList,
    CrlId,
    PolicyConstraints,
    PolicyMappings,
    NameConstraints,
    IpAddrBlocks,
    AuthorityInfoAccess,
    CrlDistPoints,
    IssuingDistPoint,
    ServiceLocator,
    CertificatePolicies,
    AsIdentifiers,
    Null,
};

struct Method {
    int nid;
    Decoder decoder;
};

constexpr Method Methods[] = {
    {71, Decoder::BitString},
    {72, Decoder::Ia5String},
    {73, Decoder::Ia5String},
    {74, Decoder::Ia5String},
    {75, Decoder::Ia5String},
    {76, Decoder::Ia5String},
    {77, Decoder::Ia5String},
    {78, Decoder::Ia5String},
    {82, Decoder::OctetString},
    {83, Decoder::BitString},
    {84, Decoder::UsagePeriod},
    {85, Decoder::GeneralNames},
    {86, Decoder::GeneralNames},
    {87, Decoder::BasicConstraints},
    {88, Decoder::Integer},
    {89, Decoder::CertificatePolicies},
    {90, Decoder::AuthorityKeyId},
    {103, Decoder::CrlDistPoints},
    {126, Decoder::ExtendedKeyUsage},
    {140, Decoder::Integer},
    {141, Decoder::Enumerated},
    {142, Decoder::GeneralizedTime},
    {177, Decoder::AuthorityInfoAccess},
    {290, Decoder::IpAddrBlocks},
    {291, Decoder::AsIdentifiers},
    {366, Decoder::OcspNonce},
    {367, Decoder::CrlId},
    {368, Decoder::ExtendedKeyUsage},
    {370, Decoder::GeneralizedTime},
    {371, Decoder::ServiceLocator},
    {398, Decoder::AuthorityInfoAccess},
    {401, Decoder::PolicyConstraints},
    {430, Decoder::Object},
    {666, Decoder::NameConstraints},
    {747, Decoder::PolicyMappings},
    {748, Decoder::Integer},
    {770, Decoder::IssuingDistPoint},
    {771, Decoder::GeneralNames},
    {857, Decoder::CrlDistPoints},
    {1018, Decoder::PrecertSctList},
    {1019, Decoder::Null},
    {1021, Decoder::CertSctList},
};

static_assert(sizeof(Methods) / sizeof(Methods[0]) == 42);

void PutError(int reason) {
    LibreSslPutError_nid_no_patch(Asn1Library, AnyFunction, reason);
}

void PutHeaderError(int reason) {
    PutError(reason);
    PutError(NestedAsn1Error);
}

struct Header {
    std::uint32_t tag = 0;
    std::uint8_t tagClass = 0;
    bool constructed = false;
    bool indefinite = false;
    std::size_t length = 0;
};

bool ReadIdentifier(std::span<const unsigned char>& input, Header& header) {
    if (input.empty()) return false;
    const unsigned char identifier = input.front();
    input = input.subspan(1);
    header.tagClass = static_cast<std::uint8_t>(identifier >> 6);
    header.constructed = (identifier & 0x20) != 0;
    header.tag = identifier & 0x1f;
    if (header.tag != 0x1f) return true;
    header.tag = 0;
    for (;;) {
        if (input.empty()) return false;
        const unsigned char byte = input.front();
        input = input.subspan(1);
        if (header.tag > (std::numeric_limits<std::uint32_t>::max() >> 7)) return false;
        header.tag = (header.tag << 7) | (byte & 0x7f);
        if (!(byte & 0x80)) return true;
    }
}

bool ReadLength(std::span<const unsigned char>& input, Header& header) {
    if (input.empty()) return false;
    const unsigned char byte = input.front();
    input = input.subspan(1);
    header.indefinite = byte == 0x80;
    if (byte < 0x80) {
        header.length = byte;
        return true;
    }
    if (header.indefinite) {
        header.length = 0;
        return true;
    }
    const unsigned int count = byte & 0x7f;
    if (count == 0x7f) return false;
    header.length = 0;
    for (unsigned int index = 0; index < count; ++index) {
        if (input.empty()) return false;
        const unsigned char next = input.front();
        input = input.subspan(1);
        if (header.length > (std::numeric_limits<std::size_t>::max() >> 8)) return false;
        header.length = (header.length << 8) | next;
    }
    return true;
}

bool ReadCheckedLength(std::span<const unsigned char>& input, Header& header) {
    if (!ReadLength(input, header) || (header.indefinite && !header.constructed)) {
        PutHeaderError(BadObjectHeader);
        return false;
    }
    if ((!header.indefinite && header.length > input.size()) ||
        header.tag > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        PutHeaderError(TooLong);
        return false;
    }
    return true;
}

bool Collect(std::span<const unsigned char>& input, bool indefinite, int depth, std::vector<unsigned char>& collected) {
    if (depth > MaxStringNesting) {
        PutError(NestedAsn1String);
        return false;
    }
    while (!input.empty()) {
        if (input.size() >= 2 && input[0] == 0 && input[1] == 0) {
            input = input.subspan(2);
            if (indefinite) return true;
            PutError(UnexpectedEoc);
            return false;
        }
        Header header;
        if (!ReadIdentifier(input, header)) {
            PutHeaderError(BadObjectHeader);
            return false;
        }
        if (!ReadCheckedLength(input, header)) return false;
        if (header.constructed) {
            if (!Collect(input, header.indefinite, depth + 1, collected)) return false;
            continue;
        }
        collected.insert(collected.end(), input.begin(), input.begin() + static_cast<std::ptrdiff_t>(header.length));
        input = input.subspan(header.length);
    }
    if (!indefinite) return true;
    PutError(MissingEoc);
    return false;
}

std::optional<std::span<const unsigned char>> Content(std::span<const unsigned char> input, std::uint32_t expectedTag,
                                                      std::vector<unsigned char>* collected = nullptr) {
    std::span<const unsigned char> remaining = input;
    Header header;
    if (!ReadIdentifier(remaining, header)) {
        PutHeaderError(BadObjectHeader);
        return std::nullopt;
    }
    if (header.tagClass != 0 || header.tag != expectedTag) {
        PutHeaderError(WrongTag);
        return std::nullopt;
    }
    if (!ReadCheckedLength(remaining, header)) return std::nullopt;
    if (!header.constructed) return remaining.first(header.length);
    if (!collected) {
        PutError(TypeNotPrimitive);
        return std::nullopt;
    }
    if (!Collect(remaining, header.indefinite, 0, *collected)) return std::nullopt;
    return std::span<const unsigned char>(*collected);
}

Asn1String* NewString(std::int32_t type, std::span<const unsigned char> content) {
    if (content.size() > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) return nullptr;
    auto* value = static_cast<Asn1String*>(malloc_nid_postfix(sizeof(Asn1String)));
    if (!value) {
        PutError(MallocFailure);
        PutError(MallocFailure);
        return nullptr;
    }
    auto* data = static_cast<unsigned char*>(calloc_nid_postfix(content.size() + 1, 1));
    if (!data) {
        free_nid_postfix(value);
        PutError(MallocFailure);
        return nullptr;
    }
    if (!content.empty()) std::memcpy(data, content.data(), content.size());
    *value = {static_cast<std::int32_t>(content.size()), type, data, 0};
    return value;
}

Asn1String* NewBitString(std::span<const unsigned char> content) {
    if (content.empty()) {
        PutError(StringTooShort);
        return nullptr;
    }
    const unsigned int unusedBits = content.front();
    if (unusedBits > 7) {
        PutError(InvalidBitStringBitsLeft);
        return nullptr;
    }
    auto* value = static_cast<Asn1String*>(malloc_nid_postfix(sizeof(Asn1String)));
    if (!value) {
        PutError(MallocFailure);
        PutError(MallocFailure);
        return nullptr;
    }
    const std::size_t length = content.size() - 1;
    unsigned char* data = nullptr;
    if (length != 0) {
        data = static_cast<unsigned char*>(malloc_nid_postfix(length));
        if (!data) {
            free_nid_postfix(value);
            PutError(MallocFailure);
            return nullptr;
        }
        std::memcpy(data, content.data() + 1, length);
        data[length - 1] &= static_cast<unsigned char>(0xffu << unusedBits);
    }
    *value = {static_cast<std::int32_t>(length), BitStringType, data,
              static_cast<std::int64_t>(BitsLeftFlag | unusedBits)};
    return value;
}

void* NewInteger(std::span<const unsigned char> value) {
    if (value.empty()) {
        PutHeaderError(BadObjectHeader);
        return nullptr;
    }
    const unsigned char* cursor = value.data();
    return d2i_ASN1_INTEGER_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(value.size()));
}

void AppendLength(std::vector<unsigned char>& encoded, std::size_t length) {
    if (length < 0x80) {
        encoded.push_back(static_cast<unsigned char>(length));
        return;
    }
    unsigned char bytes[sizeof(std::size_t)];
    unsigned int count = 0;
    for (std::size_t remaining = length; remaining != 0; remaining >>= 8) bytes[count++] = remaining & 0xff;
    encoded.push_back(static_cast<unsigned char>(0x80 | count));
    while (count != 0) encoded.push_back(bytes[--count]);
}

Asn1String* NewImplicitInteger(std::span<const unsigned char> content) {
    std::vector<unsigned char> encoded;
    try {
        encoded.reserve(content.size() + 5);
        encoded.push_back(static_cast<unsigned char>(IntegerTag));
        AppendLength(encoded, content.size());
        encoded.insert(encoded.end(), content.begin(), content.end());
    } catch (const std::bad_alloc&) {
        PutError(MallocFailure);
        return nullptr;
    }
    const unsigned char* cursor = encoded.data();
    return static_cast<Asn1String*>(
        d2i_ASN1_INTEGER_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(encoded.size())));
}

void* NewEnumerated(std::span<const unsigned char> content) {
    auto* value = NewImplicitInteger(content);
    if (!value) return nullptr;
    value->type = static_cast<std::int32_t>((value->type & NegativeType) | EnumeratedType);
    return value;
}

int DigitPair(std::span<const unsigned char> content, std::size_t offset) {
    const unsigned char high = content[offset];
    const unsigned char low = content[offset + 1];
    if (high < '0' || high > '9' || low < '0' || low > '9') return -1;
    return (high - '0') * 10 + (low - '0');
}

int DaysInMonth(int year, int month) {
    constexpr int Days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month != 2) return Days[month - 1];
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return leap ? 29 : 28;
}

bool IsAsn1Time(std::span<const unsigned char> content, bool generalized) {
    const std::size_t expectedSize = generalized ? 15 : 13;
    if (content.size() != expectedSize || content[expectedSize - 1] != 'Z') return false;
    int year = 0;
    std::size_t offset = 0;
    if (generalized) {
        const int yearHigh = DigitPair(content, 0);
        const int yearLow = DigitPair(content, 2);
        if (yearHigh < 0 || yearLow < 0) return false;
        year = yearHigh * 100 + yearLow;
        offset = 4;
    } else {
        const int yearLow = DigitPair(content, 0);
        if (yearLow < 0) return false;
        year = (yearLow < 50 ? 2000 : 1900) + yearLow;
        offset = 2;
    }
    const int month = DigitPair(content, offset);
    const int day = DigitPair(content, offset + 2);
    const int hour = DigitPair(content, offset + 4);
    const int minute = DigitPair(content, offset + 6);
    const int second = DigitPair(content, offset + 8);
    if (month < 1 || month > 12) return false;
    if (day < 1 || day > DaysInMonth(year, month)) return false;
    return hour >= 0 && hour <= 23 && minute >= 0 && minute <= 59 && second >= 0 && second <= 59;
}

void* NewGeneralizedTime(std::span<const unsigned char> content) {
    if (!IsAsn1Time(content, true)) {
        PutError(InvalidTimeFormat);
        return nullptr;
    }
    return NewString(GeneralizedTimeType, content);
}

bool IsObjectEncoding(std::span<const unsigned char> content) {
    if (content.empty()) return false;
    std::size_t index = 0;
    while (index < content.size()) {
        bool first = true;
        for (;;) {
            if (index == content.size()) return false;
            const unsigned char byte = content[index++];
            if (first && byte == 0x80) return false;
            first = false;
            if (!(byte & 0x80)) break;
        }
    }
    return true;
}

void* NewObject(std::span<const unsigned char> content) {
    if (!IsObjectEncoding(content)) {
        PutError(InvalidObjectEncoding);
        return nullptr;
    }
    auto* data = static_cast<unsigned char*>(malloc_nid_postfix(content.size()));
    if (!data) return nullptr;
    std::memcpy(data, content.data(), content.size());
    auto* object = static_cast<Asn1Object_nid_no_patch*>(calloc_nid_postfix(1, sizeof(Asn1Object_nid_no_patch)));
    if (!object) {
        free_nid_postfix(data);
        PutError(MallocFailure);
        return nullptr;
    }
    object->length = static_cast<int>(content.size());
    object->data = data;
    object->flags = ObjectDynamic | ObjectDynamicData;
    return object;
}

void* NewNull(std::span<const unsigned char> value) {
    Header header;
    if (!ReadIdentifier(value, header)) {
        PutHeaderError(BadObjectHeader);
        return nullptr;
    }
    if (header.tagClass != 0 || header.tag != NullTag) {
        PutHeaderError(WrongTag);
        return nullptr;
    }
    if (!ReadLength(value, header) || (header.indefinite && !header.constructed)) {
        PutHeaderError(BadObjectHeader);
        return nullptr;
    }
    if (!header.indefinite && header.length > value.size()) {
        PutHeaderError(TooLong);
        return nullptr;
    }
    if (header.constructed) {
        PutError(TypeNotPrimitive);
        return nullptr;
    }
    if (header.length != 0) {
        PutError(NullIsWrongLength);
        return nullptr;
    }
    return reinterpret_cast<void*>(std::uintptr_t{1});
}

struct AuthorityKeyId {
    Asn1String* keyId;
    LibreSslStack* issuer;
    Asn1String* serial;
};

static_assert(sizeof(AuthorityKeyId) == 24 && offsetof(AuthorityKeyId, serial) == 16);

void FreeAuthorityKeyId(AuthorityKeyId* id) {
    ASN1_OCTET_STRING_free_nid_postfix(id->keyId);
    GENERAL_NAMES_free_nid_postfix(id->issuer);
    ASN1_INTEGER_free_nid_postfix(id->serial);
    free_nid_postfix(id);
}

bool ReadElement(std::span<const unsigned char>& input, Header& header, std::span<const unsigned char>& content) {
    if (!ReadIdentifier(input, header) || !ReadLength(input, header) || (header.indefinite && !header.constructed)) {
        PutHeaderError(BadObjectHeader);
        return false;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("AUTHORITY_KEYID indefinite length");
    if (header.length > input.size()) {
        PutHeaderError(TooLong);
        return false;
    }
    content = input.first(header.length);
    input = input.subspan(header.length);
    return true;
}

LibreSslStack* NewGeneralNames(std::span<const unsigned char> content);

LibreSslStack* DecodeIssuerNames(const Header& field, std::span<const unsigned char> content) {
    if (!field.constructed) {
        PutHeaderError(TypeNotConstructed);
        return nullptr;
    }
    return NewGeneralNames(content);
}

void* NewAuthorityKeyId(std::span<const unsigned char> value) {
    Header header;
    std::span<const unsigned char> body;
    if (!ReadElement(value, header, body)) return nullptr;
    if (header.tagClass != 0 || header.tag != SequenceTag) {
        PutHeaderError(WrongTag);
        return nullptr;
    }
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        return nullptr;
    }
    auto* allocated = static_cast<AuthorityKeyId*>(calloc_nid_postfix(1, sizeof(AuthorityKeyId)));
    if (!allocated) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<AuthorityKeyId, void (*)(AuthorityKeyId*)> id(allocated, FreeAuthorityKeyId);
    std::uint32_t next = 0;
    while (!body.empty()) {
        if (next > 2) {
            PutError(SequenceLengthMismatch);
            return nullptr;
        }
        std::span<const unsigned char> content;
        if (!ReadElement(body, header, content)) return nullptr;
        const bool context = header.tagClass == ContextClass;
        if (context && header.tag == 0 && next == 0) {
            if (header.constructed) NotImplemented_nid_no_patch("AUTHORITY_KEYID constructed keyid");
            id->keyId = NewString(OctetStringType, content);
            if (!id->keyId) return nullptr;
            next = 1;
        } else if (context && header.tag == 1 && next <= 1) {
            id->issuer = DecodeIssuerNames(header, content);
            if (!id->issuer) return nullptr;
            next = 2;
        } else if (context && header.tag == 2) {
            if (header.constructed) {
                PutError(TypeNotPrimitive);
                return nullptr;
            }
            id->serial = NewImplicitInteger(content);
            if (!id->serial) return nullptr;
            next = 3;
        } else {
            PutHeaderError(WrongTag);
            return nullptr;
        }
    }
    return id.release();
}

constexpr int BooleanIsWrongLength = 106;
constexpr int EndOfContentsInDefiniteForm = 159;
constexpr std::uint32_t BooleanTag = 1;

enum class TagCheck {
    Absent,
    Failed,
    Present,
};

TagCheck CheckTag(std::span<const unsigned char>& cursor, std::uint32_t tag, std::uint8_t tagClass, bool optional,
    Header& header) {
    std::span<const unsigned char> input = cursor;
    if (!ReadIdentifier(input, header)) {
        PutError(BadObjectHeader);
        return TagCheck::Failed;
    }
    if (header.tag != tag || header.tagClass != tagClass) {
        if (optional) return TagCheck::Absent;
        PutError(WrongTag);
        return TagCheck::Failed;
    }
    if (!ReadLength(input, header) || (header.indefinite && !header.constructed)) {
        PutError(BadObjectHeader);
        return TagCheck::Failed;
    }
    if (!header.indefinite && header.length > input.size()) {
        PutError(TooLong);
        return TagCheck::Failed;
    }
    cursor = input;
    return TagCheck::Present;
}

bool SequenceBody(std::span<const unsigned char> value, bool sequenceOf, const char* indefiniteForm,
    std::span<const unsigned char>& body) {
    Header header;
    if (CheckTag(value, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutError(NestedAsn1Error);
        return false;
    }
    if (!sequenceOf && !header.constructed) {
        PutError(SequenceNotConstructed);
        return false;
    }
    if (header.indefinite) NotImplemented_nid_no_patch(indefiniteForm);
    body = value.first(header.length);
    return true;
}

bool EndsDefiniteContent(std::span<const unsigned char> body) {
    if (body.size() < 2 || body[0] != 0 || body[1] != 0) return false;
    PutError(EndOfContentsInDefiniteForm);
    return true;
}

constexpr int NoMatchingChoiceType = 143;
constexpr int ExplicitTagNotConstructed = 120;
constexpr int MaxStringNest = 5;
constexpr std::uint32_t OtherNameTag = 0;
constexpr std::uint32_t EmailTag = 1;
constexpr std::uint32_t DnsNameTag = 2;
constexpr std::uint32_t X400Tag = 3;
constexpr std::uint32_t DirectoryNameTag = 4;
constexpr std::uint32_t EdiPartyNameTag = 5;
constexpr std::uint32_t UriTag = 6;
constexpr std::uint32_t IpAddressTag = 7;
constexpr std::uint32_t RegisteredIdTag = 8;

void PutNestedErrors(int count) {
    for (int index = 0; index < count; ++index) PutError(NestedAsn1Error);
}

bool CollectConstructedString(std::span<const unsigned char>& input, bool indefinite, int depth,
    std::vector<unsigned char>& collected) {
    if (depth > MaxStringNest) {
        PutError(NestedAsn1String);
        return false;
    }
    while (!input.empty()) {
        if (input.size() >= 2 && input[0] == 0 && input[1] == 0) {
            if (!indefinite) {
                PutError(EndOfContentsInDefiniteForm);
                return false;
            }
            input = input.subspan(2);
            return true;
        }
        Header header;
        if (!ReadIdentifier(input, header) || !ReadLength(input, header) || (header.indefinite && !header.constructed)) {
            PutHeaderError(BadObjectHeader);
            return false;
        }
        if ((!header.indefinite && header.length > input.size()) ||
            header.tag > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
            PutHeaderError(TooLong);
            return false;
        }
        if (header.constructed) {
            if (!CollectConstructedString(input, header.indefinite, depth + 1, collected)) return false;
            continue;
        }
        const std::span<const unsigned char> chunk = input.first(header.length);
        try {
            collected.insert(collected.end(), chunk.begin(), chunk.end());
        } catch (const std::bad_alloc&) {
            PutError(MallocFailure);
            return false;
        }
        input = input.subspan(header.length);
    }
    if (indefinite) {
        PutError(MissingEoc);
        return false;
    }
    return true;
}

bool DecodeDirectoryName(std::span<const unsigned char> content, LibreSslGeneralName& name) {
    std::span<const unsigned char> body;
    if (!SequenceBody(content, true, "GENERAL_NAME directoryName indefinite length", body)) {
        PutNestedErrors(3);
        return false;
    }
    std::span<const unsigned char> remaining = content;
    name.value = LibreSsl3DecodeX509Name_nid_no_patch(remaining);
    if (!name.value) {
        PutNestedErrors(3);
        return false;
    }
    if (!remaining.empty()) {
        PutError(SequenceLengthMismatch);
        PutNestedErrors(1);
        return false;
    }
    return true;
}

bool DecodeOtherName(std::span<const unsigned char> content, LibreSslGeneralName& name);
bool DecodeEdiPartyName(std::span<const unsigned char> content, LibreSslGeneralName& name);

LibreSslGeneralName* NewGeneralName(std::span<const unsigned char>& input) {
    std::unique_ptr<LibreSslGeneralName, decltype(&GENERAL_NAME_free_nid_postfix)> name(
        static_cast<LibreSslGeneralName*>(calloc_nid_postfix(1, sizeof(LibreSslGeneralName))),
        GENERAL_NAME_free_nid_postfix);
    if (!name) {
        PutError(MallocFailure);
        PutNestedErrors(1);
        return nullptr;
    }
    const std::span<const unsigned char> element = input;
    Header header;
    if (!ReadIdentifier(input, header)) {
        PutError(BadObjectHeader);
        PutNestedErrors(3);
        return nullptr;
    }
    if (header.tagClass != ContextClass || header.tag > RegisteredIdTag) {
        PutError(NoMatchingChoiceType);
        return nullptr;
    }
    const int headerNesting = header.tag == DirectoryNameTag ? 2 : 3;
    if (!ReadLength(input, header) || (header.indefinite && !header.constructed)) {
        PutError(BadObjectHeader);
        PutNestedErrors(headerNesting);
        return nullptr;
    }
    if (!header.indefinite && header.length > input.size()) {
        PutError(TooLong);
        PutNestedErrors(headerNesting);
        return nullptr;
    }
    const std::size_t headerSize = element.size() - input.size();
    name->type = static_cast<int>(header.tag);
    switch (header.tag) {
    case OtherNameTag:
    case EdiPartyNameTag:
        if (!header.constructed) {
            PutError(SequenceNotConstructed);
            PutNestedErrors(2);
            return nullptr;
        }
        if (header.indefinite) NotImplemented_nid_no_patch("GENERAL_NAME indefinite length");
        break;
    case X400Tag:
        if (!header.constructed) {
            PutError(TypeNotConstructed);
            PutNestedErrors(2);
            return nullptr;
        }
        if (header.indefinite) NotImplemented_nid_no_patch("GENERAL_NAME indefinite length");
        break;
    case DirectoryNameTag:
        if (!header.constructed) {
            PutError(ExplicitTagNotConstructed);
            PutNestedErrors(1);
            return nullptr;
        }
        if (header.indefinite) NotImplemented_nid_no_patch("GENERAL_NAME indefinite length");
        break;
    case RegisteredIdTag:
        if (header.constructed) {
            PutError(TypeNotPrimitive);
            PutNestedErrors(2);
            return nullptr;
        }
        break;
    default:
        break;
    }
    if (header.tag == EmailTag || header.tag == DnsNameTag || header.tag == UriTag || header.tag == IpAddressTag) {
        const std::int32_t stringType = header.tag == IpAddressTag ? OctetStringType : Ia5StringType;
        if (header.constructed) {
            std::vector<unsigned char> collected;
            if (CollectConstructedString(input, header.indefinite, 0, collected))
                name->value = NewString(stringType, collected);
        } else {
            name->value = NewString(stringType, input.first(header.length));
            input = input.subspan(header.length);
        }
    } else {
        const std::span<const unsigned char> content = input.first(header.length);
        input = input.subspan(header.length);
        switch (header.tag) {
        case X400Tag:
            name->value = NewString(static_cast<std::int32_t>(SequenceTag), element.first(headerSize + header.length));
            break;
        case OtherNameTag:
        case EdiPartyNameTag:
            if (!(header.tag == OtherNameTag ? DecodeOtherName(content, *name) : DecodeEdiPartyName(content, *name))) {
                PutNestedErrors(2);
                return nullptr;
            }
            return name.release();
        case DirectoryNameTag:
            if (!DecodeDirectoryName(content, *name)) return nullptr;
            return name.release();
        case RegisteredIdTag:
            name->value = NewObject(content);
            break;
        }
    }
    if (!name->value) {
        PutNestedErrors(2);
        return nullptr;
    }
    return name.release();
}

LibreSslStack* NewGeneralNames(std::span<const unsigned char> content) {
    std::unique_ptr<LibreSslStack, decltype(&GENERAL_NAMES_free_nid_postfix)> names(
        sk_new_nid_postfix(nullptr), GENERAL_NAMES_free_nid_postfix);
    if (!names) {
        PutError(MallocFailure);
        return nullptr;
    }
    while (!content.empty()) {
        if (EndsDefiniteContent(content)) return nullptr;
        LibreSslGeneralName* name = NewGeneralName(content);
        if (!name) {
            PutNestedErrors(1);
            return nullptr;
        }
        if (!sk_push_nid_postfix(names.get(), name)) {
            GENERAL_NAME_free_nid_postfix(name);
            PutError(MallocFailure);
            return nullptr;
        }
    }
    return names.release();
}

void* NewGeneralNamesExtension(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, true, "GENERAL_NAMES indefinite length", body)) return nullptr;
    return NewGeneralNames(body);
}

struct BasicConstraintsValue {
    int ca;
    Asn1String* pathLength;
};

static_assert(sizeof(BasicConstraintsValue) == 16 && offsetof(BasicConstraintsValue, pathLength) == 8);

void FreeBasicConstraints(BasicConstraintsValue* constraints) {
    ASN1_INTEGER_free_nid_postfix(constraints->pathLength);
    free_nid_postfix(constraints);
}

void* NewBasicConstraints(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, false, "BASIC_CONSTRAINTS indefinite length", body)) return nullptr;
    auto* allocated = static_cast<BasicConstraintsValue*>(calloc_nid_postfix(1, sizeof(BasicConstraintsValue)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<BasicConstraintsValue, void (*)(BasicConstraintsValue*)> constraints(allocated, FreeBasicConstraints);
    if (body.empty()) return constraints.release();
    Header header;
    switch (CheckTag(body, BooleanTag, 0, true, header)) {
    case TagCheck::Failed:
        PutError(NestedAsn1Error);
        PutError(NestedAsn1Error);
        return nullptr;
    case TagCheck::Present:
        if (header.constructed) {
            PutHeaderError(TypeNotPrimitive);
            return nullptr;
        }
        if (header.length != 1) {
            PutHeaderError(BooleanIsWrongLength);
            return nullptr;
        }
        constraints->ca = body.front();
        body = body.subspan(1);
        break;
    case TagCheck::Absent:
        break;
    }
    if (EndsDefiniteContent(body)) return nullptr;
    if (body.empty()) return constraints.release();
    const unsigned char* cursor = body.data();
    constraints->pathLength = static_cast<Asn1String*>(
        d2i_ASN1_INTEGER_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(body.size())));
    if (!constraints->pathLength) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (cursor != body.data() + body.size()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return constraints.release();
}

void FreeObjectStack(LibreSslStack* objects) {
    for (int index = 0; index < objects->num; ++index)
        ASN1_OBJECT_free_nid_postfix(reinterpret_cast<Asn1Object_nid_no_patch*>(objects->data[index]));
    sk_free_nid_postfix(objects);
}

Asn1Object_nid_no_patch* ReadObject(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, ObjectTag, 0, false, header) != TagCheck::Present) {
        PutError(NestedAsn1Error);
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (header.constructed) {
        PutHeaderError(TypeNotPrimitive);
        return nullptr;
    }
    auto* object = static_cast<Asn1Object_nid_no_patch*>(NewObject(input.first(header.length)));
    if (!object) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    input = input.subspan(header.length);
    return object;
}

void* NewExtendedKeyUsage(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, true, "EXTENDED_KEY_USAGE indefinite length", body)) return nullptr;
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> usages(allocated, FreeObjectStack);
    while (!body.empty()) {
        if (EndsDefiniteContent(body)) return nullptr;
        Asn1Object_nid_no_patch* object = ReadObject(body);
        if (!object) return nullptr;
        if (sk_push_nid_postfix(usages.get(), object) == 0) {
            ASN1_OBJECT_free_nid_postfix(object);
            PutError(MallocFailure);
            return nullptr;
        }
    }
    return usages.release();
}

void FreeAccessDescription(AccessDescription* description) {
    if (!description) return;
    GENERAL_NAME_free_nid_postfix(description->location);
    ASN1_OBJECT_free_nid_postfix(description->method);
    free_nid_postfix(description);
}

void FreeAuthorityInfoAccess(LibreSslStack* info) {
    if (!info) return;
    for (int index = 0; index < info->num; ++index)
        FreeAccessDescription(reinterpret_cast<AccessDescription*>(info->data[index]));
    sk_free_nid_postfix(info);
}

AccessDescription* NewAccessDescription(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("ACCESS_DESCRIPTION indefinite length");
    std::span<const unsigned char> content = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<AccessDescription*>(calloc_nid_postfix(1, sizeof(AccessDescription)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<AccessDescription, void (*)(AccessDescription*)> description(allocated, FreeAccessDescription);
    if (EndsDefiniteContent(content)) return nullptr;
    if (content.empty()) {
        PutError(FieldMissing);
        return nullptr;
    }
    description->method = ReadObject(content);
    if (!description->method) return nullptr;
    if (EndsDefiniteContent(content)) return nullptr;
    if (content.empty()) {
        PutError(FieldMissing);
        return nullptr;
    }
    description->location = NewGeneralName(content);
    if (!description->location) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (!content.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return description.release();
}

void* NewAuthorityInfoAccess(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, true, "AUTHORITY_INFO_ACCESS indefinite length", body)) return nullptr;
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> info(allocated, FreeAuthorityInfoAccess);
    while (!body.empty()) {
        if (EndsDefiniteContent(body)) return nullptr;
        AccessDescription* description = NewAccessDescription(body);
        if (!description) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
        if (sk_push_nid_postfix(info.get(), description) == 0) {
            FreeAccessDescription(description);
            PutError(MallocFailure);
            return nullptr;
        }
    }
    return info.release();
}

struct ServiceLocator {
    LibreSslX509Name* issuer;
    LibreSslStack* locator;
};

static_assert(sizeof(ServiceLocator) == 16 && offsetof(ServiceLocator, locator) == 8);

void FreeServiceLocator(ServiceLocator* locator) {
    if (!locator) return;
    X509_NAME_free_nid_no_patch(locator->issuer);
    FreeAuthorityInfoAccess(locator->locator);
    free_nid_postfix(locator);
}

LibreSslStack* NewAccessDescriptions(std::span<const unsigned char>& input) {
    Header header;
    switch (CheckTag(input, SequenceTag, 0, true, header)) {
    case TagCheck::Absent:
        PutError(SequenceLengthMismatch);
        return nullptr;
    case TagCheck::Failed:
        PutError(NestedAsn1Error);
        return nullptr;
    case TagCheck::Present:
        break;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("OCSP_SERVICELOC locator indefinite length");
    std::span<const unsigned char> body = input.first(header.length);
    input = input.subspan(header.length);
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> descriptions(allocated, FreeAuthorityInfoAccess);
    while (!body.empty()) {
        if (EndsDefiniteContent(body)) return nullptr;
        AccessDescription* description = NewAccessDescription(body);
        if (!description) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
        if (sk_push_nid_postfix(descriptions.get(), description) == 0) {
            FreeAccessDescription(description);
            PutError(MallocFailure);
            return nullptr;
        }
    }
    return descriptions.release();
}

void* NewServiceLocator(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, false, "OCSP_SERVICELOC indefinite length", body)) return nullptr;
    auto* allocated = static_cast<ServiceLocator*>(calloc_nid_postfix(1, sizeof(ServiceLocator)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<ServiceLocator, void (*)(ServiceLocator*)> locator(allocated, FreeServiceLocator);
    if (EndsDefiniteContent(body)) return nullptr;
    if (body.empty()) {
        PutError(FieldMissing);
        return nullptr;
    }
    locator->issuer = LibreSsl3DecodeX509Name_nid_no_patch(body);
    if (!locator->issuer) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (body.empty()) return locator.release();
    if (EndsDefiniteContent(body)) return nullptr;
    locator->locator = NewAccessDescriptions(body);
    if (!locator->locator) return nullptr;
    if (!body.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return locator.release();
}

constexpr int MstringNotUniversal = 139;
constexpr int MstringWrongTag = 140;
constexpr int BmpStringWrongLength = 214;
constexpr int UniversalStringWrongLength = 215;
constexpr int BmpStringType = 30;
constexpr int UniversalStringType = 28;

void FreeNameEntry(LibreSslX509NameEntry* entry) {
    if (!entry) return;
    ASN1_OBJECT_free_nid_postfix(static_cast<Asn1Object_nid_no_patch*>(entry->object));
    ASN1_OCTET_STRING_free_nid_postfix(static_cast<Asn1String*>(entry->value));
    free_nid_postfix(entry);
}

void FreeRelativeName(LibreSslStack* entries) {
    if (!entries) return;
    for (int index = 0; index < entries->num; ++index)
        FreeNameEntry(reinterpret_cast<LibreSslX509NameEntry*>(entries->data[index]));
    sk_free_nid_postfix(entries);
}

void FreeDistPointName(DistPointName* dpn) {
    if (!dpn) return;
    if (dpn->type == 0) GENERAL_NAMES_free_nid_postfix(dpn->name.fullname);
    else if (dpn->type == 1) FreeRelativeName(dpn->name.relativename);
    X509_NAME_free_nid_no_patch(dpn->dpname);
    free_nid_postfix(dpn);
}

void FreeDistPoint(DistPoint* point) {
    if (!point) return;
    FreeDistPointName(point->distpoint);
    ASN1_OCTET_STRING_free_nid_postfix(point->reasons);
    GENERAL_NAMES_free_nid_postfix(point->crlIssuer);
    free_nid_postfix(point);
}

void FreeCrlDistPoints(LibreSslStack* points) {
    if (!points) return;
    for (int index = 0; index < points->num; ++index)
        FreeDistPoint(reinterpret_cast<DistPoint*>(points->data[index]));
    sk_free_nid_postfix(points);
}

bool IsPrintableNameTag(std::uint32_t tag) {
    switch (tag) {
    case 3:
    case 7:
    case 8:
    case 9:
    case 10:
    case 11:
    case 12:
    case 13:
    case 14:
    case 15:
    case 16:
    case 18:
    case 19:
    case 20:
    case 22:
    case 28:
    case 29:
    case 30:
        return true;
    default:
        return false;
    }
}

bool IsMustBePrimitive(std::uint32_t tag) {
    return tag == 9 || tag == 10 || tag == 13 || tag == 14;
}

bool ReadAnyHeader(std::span<const unsigned char>& input, Header& header) {
    if (!ReadIdentifier(input, header) || !ReadLength(input, header) || (header.indefinite && !header.constructed)) {
        PutHeaderError(BadObjectHeader);
        return false;
    }
    if ((!header.indefinite && header.length > input.size()) ||
        header.tag > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        PutHeaderError(TooLong);
        return false;
    }
    return true;
}

Asn1String* ReadNameValue(std::span<const unsigned char>& input) {
    const std::span<const unsigned char> element = input;
    Header header;
    if (!ReadAnyHeader(input, header)) return nullptr;
    if (header.tagClass != 0) {
        PutError(MstringNotUniversal);
        return nullptr;
    }
    if (!IsPrintableNameTag(header.tag)) {
        PutError(MstringWrongTag);
        return nullptr;
    }
    const std::size_t headerSize = static_cast<std::size_t>(input.data() - element.data());
    if (header.tag == SequenceTag) {
        if (!header.constructed) {
            PutError(TypeNotConstructed);
            return nullptr;
        }
        if (header.indefinite) NotImplemented_nid_no_patch("X509_NAME_ENTRY indefinite sequence");
        Asn1String* value = NewString(static_cast<std::int32_t>(SequenceTag), element.first(headerSize + header.length));
        if (!value) return nullptr;
        input = input.subspan(header.length);
        return value;
    }
    if (IsMustBePrimitive(header.tag) && header.constructed) {
        PutError(TypeNotPrimitive);
        return nullptr;
    }
    if (header.constructed) NotImplemented_nid_no_patch("X509_NAME_ENTRY constructed value");
    const std::span<const unsigned char> content = input.first(header.length);
    Asn1String* value = nullptr;
    switch (header.tag) {
    case BitStringTag:
        value = NewBitString(content);
        break;
    case EnumeratedTag:
        value = static_cast<Asn1String*>(NewEnumerated(content));
        break;
    case BmpStringType:
        if (content.size() % 2 != 0) {
            PutError(BmpStringWrongLength);
            return nullptr;
        }
        value = NewString(BmpStringType, content);
        break;
    case UniversalStringType:
        if (content.size() % 4 != 0) {
            PutError(UniversalStringWrongLength);
            return nullptr;
        }
        value = NewString(UniversalStringType, content);
        break;
    default:
        value = NewString(static_cast<std::int32_t>(header.tag), content);
        break;
    }
    if (!value) return nullptr;
    input = input.subspan(header.length);
    return value;
}

LibreSslX509NameEntry* NewNameEntry(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("X509_NAME_ENTRY indefinite length");
    std::span<const unsigned char> content = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<LibreSslX509NameEntry*>(calloc_nid_postfix(1, sizeof(LibreSslX509NameEntry)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<LibreSslX509NameEntry, void (*)(LibreSslX509NameEntry*)> entry(allocated, FreeNameEntry);
    if (EndsDefiniteContent(content)) return nullptr;
    if (content.empty()) {
        PutError(FieldMissing);
        return nullptr;
    }
    entry->object = ReadObject(content);
    if (!entry->object) return nullptr;
    if (EndsDefiniteContent(content)) return nullptr;
    if (content.empty()) {
        PutError(FieldMissing);
        return nullptr;
    }
    entry->value = ReadNameValue(content);
    if (!entry->value) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (!content.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return entry.release();
}

LibreSslStack* NewRelativeName(std::span<const unsigned char> content) {
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> entries(sk_new_nid_postfix(nullptr), FreeRelativeName);
    if (!entries) {
        PutError(MallocFailure);
        return nullptr;
    }
    while (!content.empty()) {
        if (EndsDefiniteContent(content)) return nullptr;
        LibreSslX509NameEntry* entry = NewNameEntry(content);
        if (!entry) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
        if (sk_push_nid_postfix(entries.get(), entry) == 0) {
            FreeNameEntry(entry);
            PutError(MallocFailure);
            return nullptr;
        }
    }
    return entries.release();
}

DistPointName* NewDistPointName(std::span<const unsigned char>& input) {
    auto* allocated = static_cast<DistPointName*>(calloc_nid_postfix(1, sizeof(DistPointName)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    allocated->type = -1;
    std::unique_ptr<DistPointName, void (*)(DistPointName*)> dpn(allocated, FreeDistPointName);
    Header header;
    switch (CheckTag(input, 0, ContextClass, true, header)) {
    case TagCheck::Failed:
        PutNestedErrors(2);
        return nullptr;
    case TagCheck::Present:
        if (header.indefinite) NotImplemented_nid_no_patch("DIST_POINT_NAME fullname indefinite length");
        dpn->type = 0;
        dpn->name.fullname = NewGeneralNames(input.first(header.length));
        if (!dpn->name.fullname) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
        input = input.subspan(header.length);
        return dpn.release();
    case TagCheck::Absent:
        break;
    }
    switch (CheckTag(input, 1, ContextClass, true, header)) {
    case TagCheck::Failed:
        PutNestedErrors(2);
        return nullptr;
    case TagCheck::Present:
        if (header.indefinite) NotImplemented_nid_no_patch("DIST_POINT_NAME relativename indefinite length");
        dpn->type = 1;
        dpn->name.relativename = NewRelativeName(input.first(header.length));
        if (!dpn->name.relativename) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
        input = input.subspan(header.length);
        return dpn.release();
    case TagCheck::Absent:
        break;
    }
    PutError(NoMatchingChoiceType);
    return nullptr;
}

bool ReadDistPointField(std::span<const unsigned char>& content, DistPointName*& distpoint) {
    Header header;
    switch (CheckTag(content, 0, ContextClass, true, header)) {
    case TagCheck::Absent:
        return true;
    case TagCheck::Failed:
        PutError(NestedAsn1Error);
        return false;
    case TagCheck::Present:
        break;
    }
    if (!header.constructed) {
        PutError(ExplicitTagNotConstructed);
        return false;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("DIST_POINT distpoint indefinite length");
    std::span<const unsigned char> inner = content.first(header.length);
    content = content.subspan(header.length);
    distpoint = NewDistPointName(inner);
    if (!distpoint) {
        PutNestedErrors(2);
        return false;
    }
    if (!inner.empty()) {
        PutError(SequenceLengthMismatch);
        return false;
    }
    return true;
}

bool ReadReasons(std::span<const unsigned char>& content, Asn1String*& reasons) {
    Header header;
    switch (CheckTag(content, 1, ContextClass, true, header)) {
    case TagCheck::Absent:
        return true;
    case TagCheck::Failed:
        PutNestedErrors(2);
        return false;
    case TagCheck::Present:
        break;
    }
    if (header.constructed) NotImplemented_nid_no_patch("DIST_POINT constructed reasons");
    reasons = NewBitString(content.first(header.length));
    if (!reasons) {
        PutError(NestedAsn1Error);
        return false;
    }
    content = content.subspan(header.length);
    return true;
}

DistPoint* NewDistPoint(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("DIST_POINT indefinite length");
    std::span<const unsigned char> content = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<DistPoint*>(calloc_nid_postfix(1, sizeof(DistPoint)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<DistPoint, void (*)(DistPoint*)> point(allocated, FreeDistPoint);
    if (!content.empty() && !ReadDistPointField(content, point->distpoint)) return nullptr;
    if (!content.empty() && !ReadReasons(content, point->reasons)) return nullptr;
    if (!content.empty()) {
        if (EndsDefiniteContent(content)) return nullptr;
        Header issuerHeader;
        if (CheckTag(content, 2, ContextClass, false, issuerHeader) != TagCheck::Present) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
        if (issuerHeader.indefinite) NotImplemented_nid_no_patch("DIST_POINT CRLissuer indefinite length");
        point->crlIssuer = NewGeneralNames(content.first(issuerHeader.length));
        if (!point->crlIssuer) return nullptr;
        content = content.subspan(issuerHeader.length);
    }
    if (!content.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return point.release();
}

void* NewCrlDistPoints(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, true, "CRL_DIST_POINTS indefinite length", body)) return nullptr;
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> points(allocated, FreeCrlDistPoints);
    while (!body.empty()) {
        if (EndsDefiniteContent(body)) return nullptr;
        DistPoint* point = NewDistPoint(body);
        if (!point) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
        if (sk_push_nid_postfix(points.get(), point) == 0) {
            FreeDistPoint(point);
            PutError(MallocFailure);
            return nullptr;
        }
    }
    return points.release();
}

bool ReadImplicitBoolean(std::span<const unsigned char>& content, std::uint32_t tag, int& value) {
    if (content.empty()) return true;
    Header header;
    switch (CheckTag(content, tag, ContextClass, true, header)) {
    case TagCheck::Absent:
        return true;
    case TagCheck::Failed:
        PutNestedErrors(2);
        return false;
    case TagCheck::Present:
        break;
    }
    if (header.constructed) {
        PutHeaderError(TypeNotPrimitive);
        return false;
    }
    if (header.length != 1) {
        PutHeaderError(BooleanIsWrongLength);
        return false;
    }
    value = content.front();
    content = content.subspan(1);
    return true;
}

bool ReadImplicitBitString(std::span<const unsigned char>& content, std::uint32_t tag, Asn1String*& value) {
    if (content.empty()) return true;
    Header header;
    switch (CheckTag(content, tag, ContextClass, true, header)) {
    case TagCheck::Absent:
        return true;
    case TagCheck::Failed:
        PutNestedErrors(2);
        return false;
    case TagCheck::Present:
        break;
    }
    if (header.constructed) NotImplemented_nid_no_patch("ISSUING_DIST_POINT constructed onlysomereasons");
    value = NewBitString(content.first(header.length));
    if (!value) {
        PutError(NestedAsn1Error);
        return false;
    }
    content = content.subspan(header.length);
    return true;
}

void* NewIssuingDistPoint(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, false, "ISSUING_DIST_POINT indefinite length", body)) return nullptr;
    auto* allocated = static_cast<IssuingDistPoint*>(calloc_nid_postfix(1, sizeof(IssuingDistPoint)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<IssuingDistPoint, void (*)(void*)> point(allocated, LibreSsl3::Private::FreeIssuingDistPoint);
    if (!body.empty() && EndsDefiniteContent(body)) return nullptr;
    if (!body.empty() && !ReadDistPointField(body, point->distpoint)) return nullptr;
    if (!ReadImplicitBoolean(body, 1, point->onlyuser)) return nullptr;
    if (!ReadImplicitBoolean(body, 2, point->onlyCA)) return nullptr;
    if (!ReadImplicitBitString(body, 3, point->onlysomereasons)) return nullptr;
    if (!ReadImplicitBoolean(body, 4, point->indirectCRL)) return nullptr;
    if (!ReadImplicitBoolean(body, 5, point->onlyattr)) return nullptr;
    if (!body.empty()) {
        if (EndsDefiniteContent(body)) return nullptr;
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return point.release();
}

constexpr int NidIdQtCps = 164;
constexpr int NidIdQtUnotice = 165;
constexpr std::uint32_t RealTag = 9;
constexpr std::uint32_t Utf8StringTag = 12;
constexpr std::uint32_t RelativeObjectTag = 13;
constexpr std::uint32_t TimeTag = 14;
constexpr std::uint32_t SetTag = 17;
constexpr std::uint32_t UtcTimeTag = 23;
constexpr std::uint32_t VisibleStringTag = 26;
constexpr int OtherType = -3;
constexpr int UndefinedType = -1;

struct NoticeRef {
    Asn1String* organization;
    LibreSslStack* noticeNos;
};

static_assert(sizeof(NoticeRef) == 16 && offsetof(NoticeRef, organization) == 0 && offsetof(NoticeRef, noticeNos) == 8);

struct UserNotice {
    NoticeRef* noticeRef;
    Asn1String* expText;
};

static_assert(sizeof(UserNotice) == 16 && offsetof(UserNotice, noticeRef) == 0 && offsetof(UserNotice, expText) == 8);

struct PolicyQualInfo {
    Asn1Object_nid_no_patch* qualId;
    union {
        Asn1String* cpsUri;
        UserNotice* userNotice;
        Asn1Type* other;
    } d;
};

static_assert(sizeof(PolicyQualInfo) == 16 && offsetof(PolicyQualInfo, qualId) == 0 && offsetof(PolicyQualInfo, d) == 8);

struct PolicyInfo {
    Asn1Object_nid_no_patch* policyId;
    LibreSslStack* qualifiers;
};

static_assert(sizeof(PolicyInfo) == 16 && offsetof(PolicyInfo, policyId) == 0 && offsetof(PolicyInfo, qualifiers) == 8);

void FreeNoticeNos(LibreSslStack* noticeNos) {
    if (!noticeNos) return;
    for (int index = 0; index < noticeNos->num; ++index)
        ASN1_INTEGER_free_nid_postfix(reinterpret_cast<Asn1String*>(noticeNos->data[index]));
    sk_free_nid_postfix(noticeNos);
}

void FreeNoticeRef(NoticeRef* noticeRef) {
    if (!noticeRef) return;
    ASN1_OCTET_STRING_free_nid_postfix(noticeRef->organization);
    FreeNoticeNos(noticeRef->noticeNos);
    free_nid_postfix(noticeRef);
}

void FreeUserNotice(UserNotice* userNotice) {
    if (!userNotice) return;
    FreeNoticeRef(userNotice->noticeRef);
    ASN1_OCTET_STRING_free_nid_postfix(userNotice->expText);
    free_nid_postfix(userNotice);
}

void FreePolicyQualInfo(PolicyQualInfo* qual) {
    if (!qual) return;
    if (qual->qualId) {
        if (qual->d.other) {
            const int nid = OBJ_obj2nid_nid_disambig1_nid_postfix(reinterpret_cast<const LibreSslAsn1Object*>(qual->qualId));
            if (nid == NidIdQtCps) {
                ASN1_OCTET_STRING_free_nid_postfix(qual->d.cpsUri);
            } else if (nid == NidIdQtUnotice) {
                FreeUserNotice(qual->d.userNotice);
            } else {
                ASN1_TYPE_free_nid_postfix(qual->d.other);
            }
        }
        ASN1_OBJECT_free_nid_postfix(qual->qualId);
    }
    free_nid_postfix(qual);
}

void FreePolicyQualifiers(LibreSslStack* qualifiers) {
    if (!qualifiers) return;
    for (int index = 0; index < qualifiers->num; ++index)
        FreePolicyQualInfo(reinterpret_cast<PolicyQualInfo*>(qualifiers->data[index]));
    sk_free_nid_postfix(qualifiers);
}

void FreePolicyInfo(PolicyInfo* info) {
    if (!info) return;
    ASN1_OBJECT_free_nid_postfix(info->policyId);
    FreePolicyQualifiers(info->qualifiers);
    free_nid_postfix(info);
}

void FreeCertificatePolicies(LibreSslStack* policies) {
    if (!policies) return;
    for (int index = 0; index < policies->num; ++index)
        FreePolicyInfo(reinterpret_cast<PolicyInfo*>(policies->data[index]));
    sk_free_nid_postfix(policies);
}

bool IsDisplayTextTag(std::uint32_t tag) {
    return tag == Utf8StringTag || tag == Ia5StringTag || tag == VisibleStringTag || tag == BmpStringType;
}

bool IsMustBePrimitiveAny(int type) {
    return type == BooleanTag || type == IntegerTag || type == NullTag || type == ObjectTag ||
        type == RealTag || type == EnumeratedTag || type == RelativeObjectTag || type == TimeTag;
}

bool StringLengthFits(std::int32_t stringType, std::size_t size) {
    if (stringType == BmpStringType && (size & 1) != 0) {
        PutError(BmpStringWrongLength);
        return false;
    }
    if (stringType == UniversalStringType && (size & 3) != 0) {
        PutError(UniversalStringWrongLength);
        return false;
    }
    return true;
}

Asn1String* ReadCollectedString(std::span<const unsigned char>& input, const Header& header, std::int32_t stringType) {
    if (header.constructed) {
        std::vector<unsigned char> collected;
        if (!CollectConstructedString(input, header.indefinite, 0, collected)) return nullptr;
        if (!StringLengthFits(stringType, collected.size())) return nullptr;
        return NewString(stringType, collected);
    }
    const std::span<const unsigned char> content = input.first(header.length);
    input = input.subspan(header.length);
    if (!StringLengthFits(stringType, content.size())) return nullptr;
    return NewString(stringType, content);
}

Asn1String* ReadIa5String(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, Ia5StringTag, 0, false, header) != TagCheck::Present) {
        PutNestedErrors(2);
        return nullptr;
    }
    Asn1String* value = ReadCollectedString(input, header, Ia5StringType);
    if (!value) PutError(NestedAsn1Error);
    return value;
}

Asn1String* ReadDisplayText(std::span<const unsigned char>& input) {
    Header header;
    if (!ReadAnyHeader(input, header)) return nullptr;
    if (header.tagClass != 0) {
        PutError(MstringNotUniversal);
        return nullptr;
    }
    if (!IsDisplayTextTag(header.tag)) {
        PutError(MstringWrongTag);
        return nullptr;
    }
    return ReadCollectedString(input, header, static_cast<std::int32_t>(header.tag));
}

bool SkipConstructedValue(std::span<const unsigned char>& input, std::size_t length, bool indefinite) {
    if (!indefinite) {
        input = input.subspan(length);
        return true;
    }
    std::size_t eocCount = 1;
    while (!input.empty()) {
        if (input.size() >= 2 && input[0] == 0 && input[1] == 0) {
            input = input.subspan(2);
            if (--eocCount == 0) return true;
            continue;
        }
        Header header;
        if (!ReadAnyHeader(input, header)) return false;
        if (header.indefinite) {
            ++eocCount;
            continue;
        }
        input = input.subspan(header.length);
    }
    PutError(MissingEoc);
    return false;
}

Asn1Type* ReadAnyType(std::span<const unsigned char>& input) {
    const std::span<const unsigned char> element = input;
    Header header;
    if (!ReadAnyHeader(input, header)) return nullptr;
    const int type = header.tagClass != 0 ? OtherType : static_cast<int>(header.tag);
    if ((type == static_cast<int>(SequenceTag) || type == static_cast<int>(SetTag)) && !header.constructed) {
        PutError(TypeNotConstructed);
        return nullptr;
    }
    if (IsMustBePrimitiveAny(type) && header.constructed) {
        PutError(TypeNotPrimitive);
        return nullptr;
    }
    auto* allocated = static_cast<Asn1Type*>(calloc_nid_postfix(1, sizeof(Asn1Type)));
    if (!allocated) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<Asn1Type, decltype(&ASN1_TYPE_free_nid_postfix)> any(allocated, ASN1_TYPE_free_nid_postfix);
    any->type = UndefinedType;
    std::vector<unsigned char> collected;
    std::span<const unsigned char> content;
    if (type == static_cast<int>(SequenceTag) || type == static_cast<int>(SetTag) || type == OtherType) {
        if (!SkipConstructedValue(input, header.length, header.indefinite)) return nullptr;
        content = element.first(static_cast<std::size_t>(input.data() - element.data()));
    } else if (header.constructed) {
        if (!CollectConstructedString(input, header.indefinite, 0, collected)) return nullptr;
        content = collected;
    } else {
        content = input.first(header.length);
        input = input.subspan(header.length);
    }
    if (type == static_cast<int>(NullTag)) {
        if (!content.empty()) {
            PutError(NullIsWrongLength);
            return nullptr;
        }
        any->type = static_cast<std::int32_t>(NullTag);
        return any.release();
    }
    if (type == static_cast<int>(BooleanTag)) {
        if (content.size() != 1) {
            PutError(BooleanIsWrongLength);
            return nullptr;
        }
        any->type = static_cast<std::int32_t>(BooleanTag);
        any->value.boolean = content.front();
        return any.release();
    }
    void* decoded = nullptr;
    switch (type) {
    case static_cast<int>(ObjectTag):
        decoded = NewObject(content);
        break;
    case BitStringType:
        decoded = NewBitString(content);
        break;
    case static_cast<int>(IntegerTag):
        decoded = NewImplicitInteger(content);
        break;
    case EnumeratedType:
        decoded = NewEnumerated(content);
        break;
    case BmpStringType:
        if ((content.size() & 1) != 0) {
            PutError(BmpStringWrongLength);
            return nullptr;
        }
        decoded = NewString(BmpStringType, content);
        break;
    case UniversalStringType:
        if ((content.size() & 3) != 0) {
            PutError(UniversalStringWrongLength);
            return nullptr;
        }
        decoded = NewString(UniversalStringType, content);
        break;
    case static_cast<int>(UtcTimeTag):
    case GeneralizedTimeType:
        if (!IsAsn1Time(content, type == GeneralizedTimeType)) {
            PutError(InvalidTimeFormat);
            return nullptr;
        }
        decoded = NewString(type, content);
        break;
    default:
        decoded = NewString(type, content);
        break;
    }
    if (!decoded) return nullptr;
    any->type = type;
    any->value.pointer = decoded;
    return any.release();
}

constexpr std::uint32_t PrintableStringTag = 19;
constexpr std::uint32_t TeletexStringTag = 20;

struct OtherNameValue {
    Asn1Object_nid_no_patch* typeId;
    Asn1Type* value;
};

struct EdiPartyNameValue {
    Asn1String* nameAssigner;
    Asn1String* partyName;
};

static_assert(sizeof(OtherNameValue) == 16 && offsetof(OtherNameValue, value) == 8);
static_assert(sizeof(EdiPartyNameValue) == 16 && offsetof(EdiPartyNameValue, partyName) == 8);

bool IsDirectoryStringTag(std::uint32_t tag) {
    return tag == Utf8StringTag || tag == PrintableStringTag || tag == TeletexStringTag ||
        tag == static_cast<std::uint32_t>(UniversalStringType) || tag == static_cast<std::uint32_t>(BmpStringType);
}

Asn1String* ReadDirectoryString(std::span<const unsigned char>& input) {
    Header header;
    if (!ReadAnyHeader(input, header)) return nullptr;
    if (header.tagClass != 0) {
        PutError(MstringNotUniversal);
        return nullptr;
    }
    if (!IsDirectoryStringTag(header.tag)) {
        PutError(MstringWrongTag);
        return nullptr;
    }
    return ReadCollectedString(input, header, static_cast<std::int32_t>(header.tag));
}

TagCheck ReadExplicitContent(std::span<const unsigned char>& input, std::uint32_t tag, bool optional, const char* indefinite,
    std::span<const unsigned char>& inner) {
    Header header;
    const TagCheck check = CheckTag(input, tag, ContextClass, optional, header);
    if (check == TagCheck::Failed) PutError(NestedAsn1Error);
    if (check != TagCheck::Present) return check;
    if (!header.constructed) {
        PutError(ExplicitTagNotConstructed);
        return TagCheck::Failed;
    }
    if (header.indefinite) NotImplemented_nid_no_patch(indefinite);
    inner = input.first(header.length);
    input = input.subspan(header.length);
    return TagCheck::Present;
}

bool RequireNextField(std::span<const unsigned char> content) {
    if (EndsDefiniteContent(content)) return false;
    if (content.empty()) {
        PutError(FieldMissing);
        return false;
    }
    return true;
}

Asn1String* ReadExplicitDirectoryString(std::span<const unsigned char> inner) {
    Asn1String* value = ReadDirectoryString(inner);
    if (!value) {
        PutNestedErrors(2);
        return nullptr;
    }
    if (!inner.empty()) {
        ASN1_OCTET_STRING_free_nid_postfix(value);
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return value;
}

bool DecodeOtherName(std::span<const unsigned char> content, LibreSslGeneralName& name) {
    auto* other = static_cast<OtherNameValue*>(calloc_nid_postfix(1, sizeof(OtherNameValue)));
    if (!other) {
        PutHeaderError(MallocFailure);
        return false;
    }
    name.value = other;
    if (!RequireNextField(content)) return false;
    other->typeId = ReadObject(content);
    if (!other->typeId || !RequireNextField(content)) return false;
    std::span<const unsigned char> inner;
    if (ReadExplicitContent(content, 0, false, "OTHERNAME value indefinite length", inner) != TagCheck::Present) return false;
    other->value = ReadAnyType(inner);
    if (!other->value) {
        PutNestedErrors(2);
        return false;
    }
    if (!inner.empty() || !content.empty()) {
        PutError(SequenceLengthMismatch);
        return false;
    }
    return true;
}

bool DecodeEdiPartyName(std::span<const unsigned char> content, LibreSslGeneralName& name) {
    auto* edi = static_cast<EdiPartyNameValue*>(calloc_nid_postfix(1, sizeof(EdiPartyNameValue)));
    if (!edi) {
        PutHeaderError(MallocFailure);
        return false;
    }
    name.value = edi;
    if (!RequireNextField(content)) return false;
    std::span<const unsigned char> inner;
    const TagCheck assigner = ReadExplicitContent(content, 0, true, "EDIPARTYNAME nameAssigner indefinite length", inner);
    if (assigner == TagCheck::Failed) return false;
    if (assigner == TagCheck::Present) {
        edi->nameAssigner = ReadExplicitDirectoryString(inner);
        if (!edi->nameAssigner || !RequireNextField(content)) return false;
    }
    if (ReadExplicitContent(content, 1, false, "EDIPARTYNAME partyName indefinite length", inner) != TagCheck::Present)
        return false;
    edi->partyName = ReadExplicitDirectoryString(inner);
    if (!edi->partyName) return false;
    if (!content.empty()) {
        PutError(SequenceLengthMismatch);
        return false;
    }
    return true;
}

LibreSslStack* NewNoticeNos(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("NOTICEREF noticenos indefinite length");
    std::span<const unsigned char> body = input.first(header.length);
    input = input.subspan(header.length);
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> noticeNos(allocated, FreeNoticeNos);
    while (!body.empty()) {
        if (EndsDefiniteContent(body)) return nullptr;
        const unsigned char* cursor = body.data();
        auto* number = static_cast<Asn1String*>(
            d2i_ASN1_INTEGER_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(body.size())));
        if (!number) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
        body = body.subspan(static_cast<std::size_t>(cursor - body.data()));
        if (sk_push_nid_postfix(noticeNos.get(), number) == 0) {
            ASN1_INTEGER_free_nid_postfix(number);
            PutError(MallocFailure);
            return nullptr;
        }
    }
    return noticeNos.release();
}

NoticeRef* NewNoticeRef(std::span<const unsigned char>& input, const Header& header) {
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("NOTICEREF indefinite length");
    std::span<const unsigned char> content = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<NoticeRef*>(calloc_nid_postfix(1, sizeof(NoticeRef)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<NoticeRef, void (*)(NoticeRef*)> ref(allocated, FreeNoticeRef);
    if (EndsDefiniteContent(content)) return nullptr;
    if (content.empty()) {
        PutError(FieldMissing);
        return nullptr;
    }
    ref->organization = ReadDisplayText(content);
    if (!ref->organization) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (EndsDefiniteContent(content)) return nullptr;
    if (content.empty()) {
        PutError(FieldMissing);
        return nullptr;
    }
    ref->noticeNos = NewNoticeNos(content);
    if (!ref->noticeNos) return nullptr;
    if (!content.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return ref.release();
}

UserNotice* NewUserNotice(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("USERNOTICE indefinite length");
    std::span<const unsigned char> content = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<UserNotice*>(calloc_nid_postfix(1, sizeof(UserNotice)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<UserNotice, void (*)(UserNotice*)> notice(allocated, FreeUserNotice);
    if (content.empty()) return notice.release();
    Header refHeader;
    switch (CheckTag(content, SequenceTag, 0, true, refHeader)) {
    case TagCheck::Absent:
        break;
    case TagCheck::Failed:
        PutNestedErrors(2);
        return nullptr;
    case TagCheck::Present:
        notice->noticeRef = NewNoticeRef(content, refHeader);
        if (!notice->noticeRef) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
        break;
    }
    if (content.empty()) return notice.release();
    if (EndsDefiniteContent(content)) return nullptr;
    notice->expText = ReadDisplayText(content);
    if (!notice->expText) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (!content.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return notice.release();
}

PolicyQualInfo* NewPolicyQualInfo(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("POLICYQUALINFO indefinite length");
    std::span<const unsigned char> content = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<PolicyQualInfo*>(calloc_nid_postfix(1, sizeof(PolicyQualInfo)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<PolicyQualInfo, void (*)(PolicyQualInfo*)> qual(allocated, FreePolicyQualInfo);
    if (EndsDefiniteContent(content)) return nullptr;
    if (content.empty()) {
        PutError(FieldMissing);
        return nullptr;
    }
    qual->qualId = ReadObject(content);
    if (!qual->qualId) return nullptr;
    if (EndsDefiniteContent(content)) return nullptr;
    if (content.empty()) {
        PutError(FieldMissing);
        return nullptr;
    }
    const int nid = OBJ_obj2nid_nid_disambig1_nid_postfix(reinterpret_cast<const LibreSslAsn1Object*>(qual->qualId));
    if (nid == NidIdQtCps) {
        qual->d.cpsUri = ReadIa5String(content);
        if (!qual->d.cpsUri) return nullptr;
    } else if (nid == NidIdQtUnotice) {
        qual->d.userNotice = NewUserNotice(content);
        if (!qual->d.userNotice) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
    } else {
        qual->d.other = ReadAnyType(content);
        if (!qual->d.other) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
    }
    if (!content.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return qual.release();
}

LibreSslStack* NewPolicyQualifiers(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("POLICYINFO qualifiers indefinite length");
    std::span<const unsigned char> body = input.first(header.length);
    input = input.subspan(header.length);
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> qualifiers(allocated, FreePolicyQualifiers);
    while (!body.empty()) {
        if (EndsDefiniteContent(body)) return nullptr;
        PolicyQualInfo* qual = NewPolicyQualInfo(body);
        if (!qual) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
        if (sk_push_nid_postfix(qualifiers.get(), qual) == 0) {
            FreePolicyQualInfo(qual);
            PutError(MallocFailure);
            return nullptr;
        }
    }
    return qualifiers.release();
}

PolicyInfo* NewPolicyInfo(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutError(NestedAsn1Error);
        return nullptr;
    }
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("POLICYINFO indefinite length");
    std::span<const unsigned char> content = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<PolicyInfo*>(calloc_nid_postfix(1, sizeof(PolicyInfo)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<PolicyInfo, void (*)(PolicyInfo*)> info(allocated, FreePolicyInfo);
    if (EndsDefiniteContent(content)) return nullptr;
    if (content.empty()) {
        PutError(FieldMissing);
        return nullptr;
    }
    info->policyId = ReadObject(content);
    if (!info->policyId) return nullptr;
    if (content.empty()) return info.release();
    if (EndsDefiniteContent(content)) return nullptr;
    info->qualifiers = NewPolicyQualifiers(content);
    if (!info->qualifiers) return nullptr;
    if (!content.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return info.release();
}

void* NewCertificatePolicies(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, true, "CERTIFICATEPOLICIES indefinite length", body)) return nullptr;
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> policies(allocated, FreeCertificatePolicies);
    while (!body.empty()) {
        if (EndsDefiniteContent(body)) return nullptr;
        PolicyInfo* info = NewPolicyInfo(body);
        if (!info) {
            PutError(NestedAsn1Error);
            return nullptr;
        }
        if (sk_push_nid_postfix(policies.get(), info) == 0) {
            FreePolicyInfo(info);
            PutError(MallocFailure);
            return nullptr;
        }
    }
    return policies.release();
}

struct UsagePeriodValue {
    Asn1String* notBefore;
    Asn1String* notAfter;
};

static_assert(sizeof(UsagePeriodValue) == 16 && offsetof(UsagePeriodValue, notAfter) == 8);

void FreeUsagePeriod(UsagePeriodValue* period) {
    ASN1_OCTET_STRING_free_nid_postfix(period->notBefore);
    ASN1_OCTET_STRING_free_nid_postfix(period->notAfter);
    free_nid_postfix(period);
}

bool ReadUsageTime(std::span<const unsigned char>& body, std::uint32_t tag, bool optional, Asn1String*& time) {
    Header header;
    switch (CheckTag(body, tag, ContextClass, optional, header)) {
    case TagCheck::Absent:
        return true;
    case TagCheck::Failed:
        PutError(NestedAsn1Error);
        PutError(NestedAsn1Error);
        return false;
    case TagCheck::Present:
        break;
    }
    if (header.constructed) NotImplemented_nid_no_patch("PKEY_USAGE_PERIOD constructed time");
    time = static_cast<Asn1String*>(NewGeneralizedTime(body.first(header.length)));
    if (!time) {
        PutError(NestedAsn1Error);
        return false;
    }
    body = body.subspan(header.length);
    return true;
}

void* NewUsagePeriod(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, false, "PKEY_USAGE_PERIOD indefinite length", body)) return nullptr;
    auto* allocated = static_cast<UsagePeriodValue*>(calloc_nid_postfix(1, sizeof(UsagePeriodValue)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<UsagePeriodValue, void (*)(UsagePeriodValue*)> period(allocated, FreeUsagePeriod);
    if (body.empty()) return period.release();
    if (!ReadUsageTime(body, 0, true, period->notBefore)) return nullptr;
    if (EndsDefiniteContent(body)) return nullptr;
    if (body.empty()) return period.release();
    if (!ReadUsageTime(body, 1, false, period->notAfter)) return nullptr;
    if (!body.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return period.release();
}

constexpr int CtLibrary = 51;
constexpr int CtSctInvalid = 104;
constexpr int CtSctListInvalid = 105;
constexpr int CtSctInvalidSignature = 107;
constexpr std::size_t MaxSctSize = 65535;
constexpr std::size_t SctLogIdSize = 32;
constexpr std::int32_t SctVersionV1 = 0;
constexpr std::int32_t SctEntryTypeNotSet = -1;
constexpr std::int32_t SctEntryTypeX509 = 0;
constexpr std::int32_t SctEntryTypePrecert = 1;
constexpr std::int32_t SctSourceX509V3Extension = 2;
constexpr std::int32_t SctSourceOcspStapledResponse = 3;

struct SctValue {
    std::int32_t version;
    unsigned char* sct;
    std::size_t sctLength;
    unsigned char* logId;
    std::size_t logIdLength;
    std::uint64_t timestamp;
    unsigned char* extensions;
    std::size_t extensionsLength;
    unsigned char hashAlgorithm;
    unsigned char signatureAlgorithm;
    unsigned char* signature;
    std::size_t signatureLength;
    std::int32_t entryType;
    std::int32_t source;
    std::int32_t validationStatus;
};

static_assert(sizeof(SctValue) == 104 && offsetof(SctValue, hashAlgorithm) == 64 && offsetof(SctValue, entryType) == 88);

void PutCtError(int reason) {
    LibreSslPutError_nid_no_patch(CtLibrary, AnyFunction, reason);
}

void FreeSct(SctValue* sct) {
    free_nid_postfix(sct->logId);
    free_nid_postfix(sct->extensions);
    free_nid_postfix(sct->signature);
    free_nid_postfix(sct->sct);
    free_nid_postfix(sct);
}

void FreeSctList(LibreSslStack* scts) {
    for (int index = 0; index < scts->num; ++index) FreeSct(reinterpret_cast<SctValue*>(scts->data[index]));
    sk_free_nid_postfix(scts);
}

bool ReadU8(std::span<const unsigned char>& input, unsigned char& value) {
    if (input.empty()) return false;
    value = input.front();
    input = input.subspan(1);
    return true;
}

bool ReadU16Prefixed(std::span<const unsigned char>& input, std::span<const unsigned char>& content) {
    if (input.size() < 2) return false;
    const std::size_t length = (std::size_t{input[0]} << 8) | input[1];
    if (input.size() - 2 < length) return false;
    content = input.subspan(2, length);
    input = input.subspan(2 + length);
    return true;
}

bool Stow(std::span<const unsigned char> bytes, unsigned char*& data, std::size_t& length) {
    data = nullptr;
    length = 0;
    if (bytes.empty()) return true;
    data = static_cast<unsigned char*>(malloc_nid_postfix(bytes.size()));
    if (!data) return false;
    std::memcpy(data, bytes.data(), bytes.size());
    length = bytes.size();
    return true;
}

bool ReadSctSignature(SctValue& sct, std::span<const unsigned char> input) {
    unsigned char hashAlgorithm = 0;
    unsigned char signatureAlgorithm = 0;
    std::span<const unsigned char> signature;
    if (!ReadU8(input, hashAlgorithm) || !ReadU8(input, signatureAlgorithm) || !ReadU16Prefixed(input, signature) ||
        !input.empty() || signature.empty() || hashAlgorithm != 4 || (signatureAlgorithm != 1 && signatureAlgorithm != 3)) {
        PutCtError(CtSctInvalidSignature);
        return false;
    }
    sct.hashAlgorithm = hashAlgorithm;
    sct.signatureAlgorithm = signatureAlgorithm;
    if (!Stow(signature, sct.signature, sct.signatureLength)) {
        PutCtError(MallocFailure);
        return false;
    }
    return true;
}

struct CrlIdValue {
    Asn1String* url;
    Asn1String* number;
    Asn1String* time;
};

static_assert(sizeof(CrlIdValue) == 24 && offsetof(CrlIdValue, time) == 16);

void FreeCrlId(CrlIdValue* id) {
    ASN1_OCTET_STRING_free_nid_postfix(id->url);
    ASN1_INTEGER_free_nid_postfix(id->number);
    ASN1_OCTET_STRING_free_nid_postfix(id->time);
    free_nid_postfix(id);
}

Asn1String* NewCrlIdField(std::uint32_t tag, std::span<const unsigned char> element) {
    std::vector<unsigned char> collected;
    if (tag == 1) return static_cast<Asn1String*>(NewInteger(element));
    const auto content = Content(element, tag == 0 ? Ia5StringTag : GeneralizedTimeTag, &collected);
    if (!content) return nullptr;
    if (tag == 0) return NewString(Ia5StringType, *content);
    return static_cast<Asn1String*>(NewGeneralizedTime(*content));
}

bool ReadCrlIdField(std::span<const unsigned char>& body, std::uint32_t tag, bool optional, Asn1String*& field) {
    Header header;
    switch (CheckTag(body, tag, ContextClass, optional, header)) {
    case TagCheck::Absent:
        return true;
    case TagCheck::Failed:
        PutError(NestedAsn1Error);
        return false;
    case TagCheck::Present:
        break;
    }
    if (!header.constructed) {
        PutError(ExplicitTagNotConstructed);
        return false;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("OCSP_CRLID indefinite explicit tag");
    const std::span<const unsigned char> element = body.first(header.length);
    body = body.subspan(header.length);
    std::span<const unsigned char> rest = element;
    Header inner;
    const bool readable = ReadIdentifier(rest, inner) && ReadLength(rest, inner);
    if (readable && inner.indefinite && inner.constructed) NotImplemented_nid_no_patch("OCSP_CRLID indefinite field");
    field = NewCrlIdField(tag, element);
    if (!field) {
        PutNestedErrors(2);
        return false;
    }
    if (!inner.constructed && rest.size() != inner.length) {
        PutError(SequenceLengthMismatch);
        return false;
    }
    return true;
}

SctValue* NewSct(std::span<const unsigned char> input) {
    auto* allocated = static_cast<SctValue*>(calloc_nid_postfix(1, sizeof(SctValue)));
    if (!allocated) {
        PutCtError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<SctValue, void (*)(SctValue*)> sct(allocated, FreeSct);
    sct->entryType = SctEntryTypeNotSet;
    sct->version = -1;
    if (input.empty()) {
        PutCtError(CtSctInvalid);
        return nullptr;
    }
    sct->version = input.front();
    if (sct->version != SctVersionV1) {
        if (!Stow(input, sct->sct, sct->sctLength)) return nullptr;
        return sct.release();
    }
    input = input.subspan(1);
    std::span<const unsigned char> extensions;
    if (input.size() < SctLogIdSize + 8) {
        PutCtError(CtSctInvalid);
        return nullptr;
    }
    const std::span<const unsigned char> logId = input.first(SctLogIdSize);
    std::uint64_t timestamp = 0;
    for (std::size_t index = 0; index < 8; ++index) timestamp = (timestamp << 8) | input[SctLogIdSize + index];
    input = input.subspan(SctLogIdSize + 8);
    if (!ReadU16Prefixed(input, extensions)) {
        PutCtError(CtSctInvalid);
        return nullptr;
    }
    if (!Stow(logId, sct->logId, sct->logIdLength)) return nullptr;
    sct->timestamp = timestamp;
    if (!Stow(extensions, sct->extensions, sct->extensionsLength)) return nullptr;
    if (!ReadSctSignature(*sct, input)) return nullptr;
    return sct.release();
}

void* NewSctList(std::span<const unsigned char> value, std::int32_t source) {
    std::vector<unsigned char> collected;
    const auto octets = Content(value, OctetStringTag, &collected);
    if (!octets) return nullptr;
    std::span<const unsigned char> input = *octets;
    std::span<const unsigned char> list;
    if (input.size() > MaxSctSize || !ReadU16Prefixed(input, list) || !input.empty()) {
        PutCtError(CtSctListInvalid);
        return nullptr;
    }
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) return nullptr;
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> scts(allocated, FreeSctList);
    while (!list.empty()) {
        std::span<const unsigned char> encoded;
        if (!ReadU16Prefixed(list, encoded)) {
            PutCtError(CtSctListInvalid);
            return nullptr;
        }
        std::unique_ptr<SctValue, void (*)(SctValue*)> sct(NewSct(encoded), FreeSct);
        if (!sct) return nullptr;
        if (sk_push_nid_postfix(scts.get(), sct.get()) == 0) {
            return nullptr;
        }
        sct.release();
    }
    for (int index = 0; index < scts->num; ++index) {
        auto* sct = reinterpret_cast<SctValue*>(scts->data[index]);
        sct->source = source;
        sct->validationStatus = 0;
        sct->entryType = source == SctSourceX509V3Extension ? SctEntryTypePrecert : SctEntryTypeX509;
    }
    return scts.release();
}

void* NewCrlId(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, false, "OCSP_CRLID indefinite length", body)) return nullptr;
    auto* allocated = static_cast<CrlIdValue*>(calloc_nid_postfix(1, sizeof(CrlIdValue)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<CrlIdValue, void (*)(CrlIdValue*)> id(allocated, FreeCrlId);
    Asn1String** const fields[] = {&id->url, &id->number, &id->time};
    for (std::uint32_t tag = 0; tag < 3; ++tag) {
        if (EndsDefiniteContent(body)) return nullptr;
        if (body.empty()) return id.release();
        if (!ReadCrlIdField(body, tag, tag != 2, *fields[tag])) return nullptr;
    }
    if (!body.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return id.release();
}

struct PolicyConstraintsValue {
    Asn1String* requireExplicitPolicy;
    Asn1String* inhibitPolicyMapping;
};

static_assert(sizeof(PolicyConstraintsValue) == 16 && offsetof(PolicyConstraintsValue, inhibitPolicyMapping) == 8);

void FreePolicyConstraints(PolicyConstraintsValue* constraints) {
    ASN1_INTEGER_free_nid_postfix(constraints->requireExplicitPolicy);
    ASN1_INTEGER_free_nid_postfix(constraints->inhibitPolicyMapping);
    free_nid_postfix(constraints);
}

bool ReadPolicyConstraint(std::span<const unsigned char>& body, std::uint32_t tag, bool optional, Asn1String*& value) {
    Header header;
    switch (CheckTag(body, tag, ContextClass, optional, header)) {
    case TagCheck::Absent:
        return true;
    case TagCheck::Failed:
        PutNestedErrors(2);
        return false;
    case TagCheck::Present:
        break;
    }
    if (header.constructed) {
        PutHeaderError(TypeNotPrimitive);
        return false;
    }
    value = NewImplicitInteger(body.first(header.length));
    if (!value) {
        PutError(NestedAsn1Error);
        return false;
    }
    body = body.subspan(header.length);
    return true;
}

void* NewPolicyConstraints(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, false, "POLICY_CONSTRAINTS indefinite length", body)) return nullptr;
    auto* allocated = static_cast<PolicyConstraintsValue*>(calloc_nid_postfix(1, sizeof(PolicyConstraintsValue)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<PolicyConstraintsValue, void (*)(PolicyConstraintsValue*)> constraints(allocated, FreePolicyConstraints);
    if (EndsDefiniteContent(body)) return nullptr;
    if (body.empty()) return constraints.release();
    if (!ReadPolicyConstraint(body, 0, true, constraints->requireExplicitPolicy)) return nullptr;
    if (EndsDefiniteContent(body)) return nullptr;
    if (body.empty()) return constraints.release();
    if (!ReadPolicyConstraint(body, 1, false, constraints->inhibitPolicyMapping)) return nullptr;
    if (!body.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return constraints.release();
}

struct PolicyMappingValue {
    Asn1Object_nid_no_patch* issuerDomainPolicy;
    Asn1Object_nid_no_patch* subjectDomainPolicy;
};

static_assert(sizeof(PolicyMappingValue) == 16 && offsetof(PolicyMappingValue, subjectDomainPolicy) == 8);

void FreePolicyMapping(PolicyMappingValue* mapping) {
    ASN1_OBJECT_free_nid_postfix(mapping->issuerDomainPolicy);
    ASN1_OBJECT_free_nid_postfix(mapping->subjectDomainPolicy);
    free_nid_postfix(mapping);
}

void FreePolicyMappings(LibreSslStack* mappings) {
    for (int index = 0; index < mappings->num; ++index)
        FreePolicyMapping(reinterpret_cast<PolicyMappingValue*>(mappings->data[index]));
    sk_free_nid_postfix(mappings);
}

bool ReadPolicy(std::span<const unsigned char>& body, Asn1Object_nid_no_patch*& policy) {
    if (EndsDefiniteContent(body)) {
        PutNestedErrors(1);
        return false;
    }
    if (body.empty()) {
        PutError(FieldMissing);
        PutNestedErrors(1);
        return false;
    }
    Header header;
    if (CheckTag(body, ObjectTag, 0, false, header) != TagCheck::Present) {
        PutNestedErrors(3);
        return false;
    }
    if (header.constructed) {
        PutError(TypeNotPrimitive);
        PutNestedErrors(2);
        return false;
    }
    policy = static_cast<Asn1Object_nid_no_patch*>(NewObject(body.first(header.length)));
    if (!policy) {
        PutNestedErrors(2);
        return false;
    }
    body = body.subspan(header.length);
    return true;
}

PolicyMappingValue* NewPolicyMapping(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutNestedErrors(2);
        return nullptr;
    }
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        PutNestedErrors(1);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("POLICY_MAPPING indefinite length");
    std::span<const unsigned char> body = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<PolicyMappingValue*>(calloc_nid_postfix(1, sizeof(PolicyMappingValue)));
    if (!allocated) {
        PutError(MallocFailure);
        PutNestedErrors(2);
        return nullptr;
    }
    std::unique_ptr<PolicyMappingValue, void (*)(PolicyMappingValue*)> mapping(allocated, FreePolicyMapping);
    if (!ReadPolicy(body, mapping->issuerDomainPolicy)) return nullptr;
    if (!ReadPolicy(body, mapping->subjectDomainPolicy)) return nullptr;
    if (!body.empty()) {
        PutError(SequenceLengthMismatch);
        PutNestedErrors(1);
        return nullptr;
    }
    return mapping.release();
}

void* NewPolicyMappings(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, true, "POLICY_MAPPINGS indefinite length", body)) return nullptr;
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> mappings(allocated, FreePolicyMappings);
    while (!body.empty()) {
        if (EndsDefiniteContent(body)) return nullptr;
        std::unique_ptr<PolicyMappingValue, void (*)(PolicyMappingValue*)> mapping(NewPolicyMapping(body), FreePolicyMapping);
        if (!mapping) return nullptr;
        if (sk_push_nid_postfix(mappings.get(), mapping.get()) == 0) {
            PutError(MallocFailure);
            return nullptr;
        }
        mapping.release();
    }
    return mappings.release();
}

struct AsRangeValue {
    Asn1String* min;
    Asn1String* max;
};

static_assert(sizeof(AsRangeValue) == 16 && offsetof(AsRangeValue, max) == 8);

struct AsChoiceValue {
    std::int32_t type;
    void* value;
};

static_assert(sizeof(AsChoiceValue) == 16 && offsetof(AsChoiceValue, value) == 8);

struct AsIdentifiersValue {
    AsChoiceValue* asnum;
    AsChoiceValue* rdi;
};

static_assert(sizeof(AsIdentifiersValue) == 16 && offsetof(AsIdentifiersValue, rdi) == 8);

constexpr std::int32_t AsChoiceUnset = -1;
constexpr std::int32_t AsIdOrInherit = 0;
constexpr std::int32_t AsRangeOrList = 1;

void FreeAsRange(AsRangeValue* range) {
    ASN1_INTEGER_free_nid_postfix(range->min);
    ASN1_INTEGER_free_nid_postfix(range->max);
    free_nid_postfix(range);
}

void FreeAsIdOrRange(AsChoiceValue* entry) {
    if (entry->type == AsIdOrInherit) ASN1_INTEGER_free_nid_postfix(static_cast<Asn1String*>(entry->value));
    if (entry->type == AsRangeOrList) FreeAsRange(static_cast<AsRangeValue*>(entry->value));
    free_nid_postfix(entry);
}

void FreeAsIdOrRanges(LibreSslStack* entries) {
    for (int index = 0; index < entries->num; ++index)
        FreeAsIdOrRange(reinterpret_cast<AsChoiceValue*>(entries->data[index]));
    sk_free_nid_postfix(entries);
}

void FreeAsIdentifierChoice(AsChoiceValue* choice) {
    if (!choice) return;
    if (choice->type == AsRangeOrList) FreeAsIdOrRanges(static_cast<LibreSslStack*>(choice->value));
    free_nid_postfix(choice);
}

void FreeAsIdentifiers(AsIdentifiersValue* identifiers) {
    FreeAsIdentifierChoice(identifiers->asnum);
    FreeAsIdentifierChoice(identifiers->rdi);
    free_nid_postfix(identifiers);
}

AsChoiceValue* NewAsChoice(int nesting) {
    auto* choice = static_cast<AsChoiceValue*>(calloc_nid_postfix(1, sizeof(AsChoiceValue)));
    if (!choice) {
        PutError(MallocFailure);
        PutNestedErrors(1 + nesting);
        return nullptr;
    }
    choice->type = AsChoiceUnset;
    return choice;
}

Asn1String* ReadAsInteger(std::span<const unsigned char>& body, const Header& header, int nesting) {
    if (header.constructed) {
        PutError(TypeNotPrimitive);
        PutNestedErrors(1 + nesting);
        return nullptr;
    }
    Asn1String* value = NewImplicitInteger(body.first(header.length));
    if (!value) {
        PutNestedErrors(1 + nesting);
        return nullptr;
    }
    body = body.subspan(header.length);
    return value;
}

AsRangeValue* NewAsRange(std::span<const unsigned char>& input, const Header& header, int nesting) {
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        PutNestedErrors(nesting);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("ASRange indefinite length");
    std::span<const unsigned char> body = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<AsRangeValue*>(calloc_nid_postfix(1, sizeof(AsRangeValue)));
    if (!allocated) {
        PutError(MallocFailure);
        PutNestedErrors(1 + nesting);
        return nullptr;
    }
    std::unique_ptr<AsRangeValue, void (*)(AsRangeValue*)> range(allocated, FreeAsRange);
    Asn1String** const bounds[] = {&range->min, &range->max};
    for (Asn1String** bound : bounds) {
        if (EndsDefiniteContent(body)) {
            PutNestedErrors(nesting);
            return nullptr;
        }
        if (body.empty()) {
            PutError(FieldMissing);
            PutNestedErrors(nesting);
            return nullptr;
        }
        Header field;
        if (CheckTag(body, IntegerTag, 0, false, field) != TagCheck::Present) {
            PutNestedErrors(2 + nesting);
            return nullptr;
        }
        *bound = ReadAsInteger(body, field, nesting);
        if (!*bound) return nullptr;
    }
    if (!body.empty()) {
        PutError(SequenceLengthMismatch);
        PutNestedErrors(nesting);
        return nullptr;
    }
    return range.release();
}

AsChoiceValue* NewAsIdOrRange(std::span<const unsigned char>& input, int nesting) {
    std::unique_ptr<AsChoiceValue, void (*)(AsChoiceValue*)> entry(NewAsChoice(nesting), FreeAsIdOrRange);
    if (!entry) return nullptr;
    Header header;
    switch (CheckTag(input, IntegerTag, 0, true, header)) {
    case TagCheck::Failed:
        PutNestedErrors(3 + nesting);
        return nullptr;
    case TagCheck::Present:
        entry->value = ReadAsInteger(input, header, 1 + nesting);
        if (!entry->value) return nullptr;
        entry->type = AsIdOrInherit;
        return entry.release();
    case TagCheck::Absent:
        break;
    }
    switch (CheckTag(input, SequenceTag, 0, true, header)) {
    case TagCheck::Failed:
        PutNestedErrors(3 + nesting);
        return nullptr;
    case TagCheck::Absent:
        PutError(NoMatchingChoiceType);
        PutNestedErrors(nesting);
        return nullptr;
    case TagCheck::Present:
        break;
    }
    entry->value = NewAsRange(input, header, 2 + nesting);
    if (!entry->value) return nullptr;
    entry->type = AsRangeOrList;
    return entry.release();
}

AsChoiceValue* NewAsIdentifierChoice(std::span<const unsigned char>& input, int nesting) {
    std::unique_ptr<AsChoiceValue, void (*)(AsChoiceValue*)> choice(NewAsChoice(nesting), FreeAsIdentifierChoice);
    if (!choice) return nullptr;
    Header header;
    switch (CheckTag(input, NullTag, 0, true, header)) {
    case TagCheck::Failed:
        PutNestedErrors(3 + nesting);
        return nullptr;
    case TagCheck::Present:
        if (header.constructed) {
            PutError(TypeNotPrimitive);
            PutNestedErrors(2 + nesting);
            return nullptr;
        }
        if (header.length != 0) {
            PutError(NullIsWrongLength);
            PutNestedErrors(2 + nesting);
            return nullptr;
        }
        choice->type = AsIdOrInherit;
        choice->value = reinterpret_cast<void*>(std::uintptr_t{1});
        return choice.release();
    case TagCheck::Absent:
        break;
    }
    switch (CheckTag(input, SequenceTag, 0, true, header)) {
    case TagCheck::Failed:
        PutNestedErrors(2 + nesting);
        return nullptr;
    case TagCheck::Absent:
        PutError(NoMatchingChoiceType);
        PutNestedErrors(nesting);
        return nullptr;
    case TagCheck::Present:
        break;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("ASIdOrRanges indefinite length");
    std::span<const unsigned char> content = input.first(header.length);
    input = input.subspan(header.length);
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        PutNestedErrors(1 + nesting);
        return nullptr;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> entries(allocated, FreeAsIdOrRanges);
    while (!content.empty()) {
        if (EndsDefiniteContent(content)) {
            PutNestedErrors(1 + nesting);
            return nullptr;
        }
        std::unique_ptr<AsChoiceValue, void (*)(AsChoiceValue*)> entry(NewAsIdOrRange(content, 2 + nesting), FreeAsIdOrRange);
        if (!entry) return nullptr;
        if (sk_push_nid_postfix(entries.get(), entry.get()) == 0) {
            PutError(MallocFailure);
            PutNestedErrors(1 + nesting);
            return nullptr;
        }
        entry.release();
    }
    choice->value = entries.release();
    choice->type = AsRangeOrList;
    return choice.release();
}

bool ReadAsIdentifierChoice(std::span<const unsigned char>& body, std::uint32_t tag, bool optional, AsChoiceValue*& choice) {
    Header header;
    switch (CheckTag(body, tag, ContextClass, optional, header)) {
    case TagCheck::Absent:
        return true;
    case TagCheck::Failed:
        PutError(NestedAsn1Error);
        return false;
    case TagCheck::Present:
        break;
    }
    if (!header.constructed) {
        PutError(ExplicitTagNotConstructed);
        return false;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("ASIdentifiers indefinite explicit tag");
    std::span<const unsigned char> element = body.first(header.length);
    body = body.subspan(header.length);
    choice = NewAsIdentifierChoice(element, 2);
    if (!choice) return false;
    if (!element.empty()) {
        PutError(SequenceLengthMismatch);
        return false;
    }
    return true;
}

void* NewAsIdentifiers(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, false, "ASIdentifiers indefinite length", body)) return nullptr;
    auto* allocated = static_cast<AsIdentifiersValue*>(calloc_nid_postfix(1, sizeof(AsIdentifiersValue)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<AsIdentifiersValue, void (*)(AsIdentifiersValue*)> identifiers(allocated, FreeAsIdentifiers);
    AsChoiceValue** const choices[] = {&identifiers->asnum, &identifiers->rdi};
    for (std::uint32_t tag = 0; tag < 2; ++tag) {
        if (EndsDefiniteContent(body)) return nullptr;
        if (body.empty()) return identifiers.release();
        if (!ReadAsIdentifierChoice(body, tag, tag == 0, *choices[tag])) return nullptr;
    }
    if (!body.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return identifiers.release();
}

struct GeneralSubtreeValue {
    LibreSslGeneralName* base;
    Asn1String* minimum;
    Asn1String* maximum;
};

static_assert(sizeof(GeneralSubtreeValue) == 24 && offsetof(GeneralSubtreeValue, maximum) == 16);

struct NameConstraintsValue {
    LibreSslStack* permitted;
    LibreSslStack* excluded;
};

static_assert(sizeof(NameConstraintsValue) == 16 && offsetof(NameConstraintsValue, excluded) == 8);

void FreeGeneralSubtree(GeneralSubtreeValue* subtree) {
    GENERAL_NAME_free_nid_postfix(subtree->base);
    ASN1_INTEGER_free_nid_postfix(subtree->minimum);
    ASN1_INTEGER_free_nid_postfix(subtree->maximum);
    free_nid_postfix(subtree);
}

void FreeGeneralSubtrees(LibreSslStack* subtrees) {
    if (!subtrees) return;
    for (int index = 0; index < subtrees->num; ++index)
        FreeGeneralSubtree(reinterpret_cast<GeneralSubtreeValue*>(subtrees->data[index]));
    sk_free_nid_postfix(subtrees);
}

void FreeNameConstraints(NameConstraintsValue* constraints) {
    FreeGeneralSubtrees(constraints->permitted);
    FreeGeneralSubtrees(constraints->excluded);
    free_nid_postfix(constraints);
}

bool ReadSubtreeBound(std::span<const unsigned char>& body, std::uint32_t tag, bool optional, Asn1String*& bound) {
    Header header;
    switch (CheckTag(body, tag, ContextClass, optional, header)) {
    case TagCheck::Absent:
        return true;
    case TagCheck::Failed:
        PutNestedErrors(3);
        return false;
    case TagCheck::Present:
        break;
    }
    if (header.constructed) {
        PutError(TypeNotPrimitive);
        PutNestedErrors(2);
        return false;
    }
    bound = NewImplicitInteger(body.first(header.length));
    if (!bound) {
        PutNestedErrors(2);
        return false;
    }
    body = body.subspan(header.length);
    return true;
}

GeneralSubtreeValue* NewGeneralSubtree(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutNestedErrors(2);
        return nullptr;
    }
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        PutNestedErrors(1);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("GENERAL_SUBTREE indefinite length");
    std::span<const unsigned char> body = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<GeneralSubtreeValue*>(calloc_nid_postfix(1, sizeof(GeneralSubtreeValue)));
    if (!allocated) {
        PutError(MallocFailure);
        PutNestedErrors(2);
        return nullptr;
    }
    std::unique_ptr<GeneralSubtreeValue, void (*)(GeneralSubtreeValue*)> subtree(allocated, FreeGeneralSubtree);
    if (EndsDefiniteContent(body)) {
        PutNestedErrors(1);
        return nullptr;
    }
    if (body.empty()) {
        PutError(FieldMissing);
        PutNestedErrors(1);
        return nullptr;
    }
    subtree->base = NewGeneralName(body);
    if (!subtree->base) {
        PutNestedErrors(2);
        return nullptr;
    }
    Asn1String** const bounds[] = {&subtree->minimum, &subtree->maximum};
    for (std::uint32_t tag = 0; tag < 2; ++tag) {
        if (EndsDefiniteContent(body)) {
            PutNestedErrors(1);
            return nullptr;
        }
        if (body.empty()) return subtree.release();
        if (!ReadSubtreeBound(body, tag, tag == 0, *bounds[tag])) return nullptr;
    }
    if (!body.empty()) {
        PutError(SequenceLengthMismatch);
        PutNestedErrors(1);
        return nullptr;
    }
    return subtree.release();
}

bool ReadGeneralSubtrees(std::span<const unsigned char>& body, std::uint32_t tag, bool optional, LibreSslStack*& subtrees) {
    Header header;
    switch (CheckTag(body, tag, ContextClass, optional, header)) {
    case TagCheck::Absent:
        return true;
    case TagCheck::Failed:
        PutError(NestedAsn1Error);
        return false;
    case TagCheck::Present:
        break;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("NAME_CONSTRAINTS indefinite subtrees");
    std::span<const unsigned char> content = body.first(header.length);
    body = body.subspan(header.length);
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        return false;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> list(allocated, FreeGeneralSubtrees);
    while (!content.empty()) {
        if (EndsDefiniteContent(content)) return false;
        std::unique_ptr<GeneralSubtreeValue, void (*)(GeneralSubtreeValue*)> subtree(NewGeneralSubtree(content), FreeGeneralSubtree);
        if (!subtree) return false;
        if (sk_push_nid_postfix(list.get(), subtree.get()) == 0) {
            PutError(MallocFailure);
            return false;
        }
        subtree.release();
    }
    subtrees = list.release();
    return true;
}

void* NewNameConstraints(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, false, "NAME_CONSTRAINTS indefinite length", body)) return nullptr;
    auto* allocated = static_cast<NameConstraintsValue*>(calloc_nid_postfix(1, sizeof(NameConstraintsValue)));
    if (!allocated) {
        PutHeaderError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<NameConstraintsValue, void (*)(NameConstraintsValue*)> constraints(allocated, FreeNameConstraints);
    LibreSslStack** const lists[] = {&constraints->permitted, &constraints->excluded};
    for (std::uint32_t tag = 0; tag < 2; ++tag) {
        if (EndsDefiniteContent(body)) return nullptr;
        if (body.empty()) return constraints.release();
        if (!ReadGeneralSubtrees(body, tag, tag == 0, *lists[tag])) return nullptr;
    }
    if (!body.empty()) {
        PutError(SequenceLengthMismatch);
        return nullptr;
    }
    return constraints.release();
}

struct IpRangeValue {
    Asn1String* min;
    Asn1String* max;
};

static_assert(sizeof(IpRangeValue) == 16 && offsetof(IpRangeValue, max) == 8);

struct IpChoiceValue {
    std::int32_t type;
    void* value;
};

static_assert(sizeof(IpChoiceValue) == 16 && offsetof(IpChoiceValue, value) == 8);

struct IpFamilyValue {
    Asn1String* addressFamily;
    IpChoiceValue* choice;
};

static_assert(sizeof(IpFamilyValue) == 16 && offsetof(IpFamilyValue, choice) == 8);

constexpr std::int32_t IpChoiceUnset = -1;
constexpr std::int32_t IpPrefixOrInherit = 0;
constexpr std::int32_t IpRangeOrList = 1;

void FreeIpRange(IpRangeValue* range) {
    ASN1_OCTET_STRING_free_nid_postfix(range->min);
    ASN1_OCTET_STRING_free_nid_postfix(range->max);
    free_nid_postfix(range);
}

void FreeIpAddressOrRange(IpChoiceValue* entry) {
    if (entry->type == IpPrefixOrInherit) ASN1_OCTET_STRING_free_nid_postfix(static_cast<Asn1String*>(entry->value));
    if (entry->type == IpRangeOrList) FreeIpRange(static_cast<IpRangeValue*>(entry->value));
    free_nid_postfix(entry);
}

void FreeIpAddressOrRanges(LibreSslStack* entries) {
    for (int index = 0; index < entries->num; ++index)
        FreeIpAddressOrRange(reinterpret_cast<IpChoiceValue*>(entries->data[index]));
    sk_free_nid_postfix(entries);
}

void FreeIpAddressChoice(IpChoiceValue* choice) {
    if (!choice) return;
    if (choice->type == IpRangeOrList) FreeIpAddressOrRanges(static_cast<LibreSslStack*>(choice->value));
    free_nid_postfix(choice);
}

void FreeIpFamily(IpFamilyValue* family) {
    ASN1_OCTET_STRING_free_nid_postfix(family->addressFamily);
    FreeIpAddressChoice(family->choice);
    free_nid_postfix(family);
}

void FreeIpAddrBlocks(LibreSslStack* families) {
    for (int index = 0; index < families->num; ++index)
        FreeIpFamily(reinterpret_cast<IpFamilyValue*>(families->data[index]));
    sk_free_nid_postfix(families);
}

IpChoiceValue* NewIpChoice(int nesting) {
    auto* choice = static_cast<IpChoiceValue*>(calloc_nid_postfix(1, sizeof(IpChoiceValue)));
    if (!choice) {
        PutError(MallocFailure);
        PutNestedErrors(1 + nesting);
        return nullptr;
    }
    choice->type = IpChoiceUnset;
    return choice;
}

Asn1String* ReadIpString(std::span<const unsigned char>& body, const Header& header, bool bitString, int nesting) {
    std::vector<unsigned char> collected;
    std::span<const unsigned char> content;
    if (header.constructed) {
        if (!CollectConstructedString(body, header.indefinite, 0, collected)) {
            PutNestedErrors(1 + nesting);
            return nullptr;
        }
        content = collected;
    } else {
        content = body.first(header.length);
        body = body.subspan(header.length);
    }
    Asn1String* value = bitString ? NewBitString(content) : NewString(OctetStringType, content);
    if (!value) PutNestedErrors(1 + nesting);
    return value;
}

Asn1String* ReadIpField(std::span<const unsigned char>& body, std::uint32_t tag, bool bitString, int nesting) {
    if (EndsDefiniteContent(body)) {
        PutNestedErrors(nesting);
        return nullptr;
    }
    if (body.empty()) {
        PutError(FieldMissing);
        PutNestedErrors(nesting);
        return nullptr;
    }
    Header header;
    if (CheckTag(body, tag, 0, false, header) != TagCheck::Present) {
        PutNestedErrors(2 + nesting);
        return nullptr;
    }
    return ReadIpString(body, header, bitString, nesting);
}

IpRangeValue* NewIpRange(std::span<const unsigned char>& input, const Header& header, int nesting) {
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        PutNestedErrors(nesting);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("IPAddressRange indefinite length");
    std::span<const unsigned char> body = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<IpRangeValue*>(calloc_nid_postfix(1, sizeof(IpRangeValue)));
    if (!allocated) {
        PutError(MallocFailure);
        PutNestedErrors(1 + nesting);
        return nullptr;
    }
    std::unique_ptr<IpRangeValue, void (*)(IpRangeValue*)> range(allocated, FreeIpRange);
    range->min = ReadIpField(body, BitStringTag, true, nesting);
    if (!range->min) return nullptr;
    range->max = ReadIpField(body, BitStringTag, true, nesting);
    if (!range->max) return nullptr;
    if (!body.empty()) {
        PutError(SequenceLengthMismatch);
        PutNestedErrors(nesting);
        return nullptr;
    }
    return range.release();
}

IpChoiceValue* NewIpAddressOrRange(std::span<const unsigned char>& input, int nesting) {
    std::unique_ptr<IpChoiceValue, void (*)(IpChoiceValue*)> entry(NewIpChoice(nesting), FreeIpAddressOrRange);
    if (!entry) return nullptr;
    Header header;
    switch (CheckTag(input, BitStringTag, 0, true, header)) {
    case TagCheck::Failed:
        PutNestedErrors(3 + nesting);
        return nullptr;
    case TagCheck::Present:
        entry->value = ReadIpString(input, header, true, 1 + nesting);
        if (!entry->value) return nullptr;
        entry->type = IpPrefixOrInherit;
        return entry.release();
    case TagCheck::Absent:
        break;
    }
    switch (CheckTag(input, SequenceTag, 0, true, header)) {
    case TagCheck::Failed:
        PutNestedErrors(3 + nesting);
        return nullptr;
    case TagCheck::Absent:
        PutError(NoMatchingChoiceType);
        PutNestedErrors(nesting);
        return nullptr;
    case TagCheck::Present:
        break;
    }
    entry->value = NewIpRange(input, header, 2 + nesting);
    if (!entry->value) return nullptr;
    entry->type = IpRangeOrList;
    return entry.release();
}

IpChoiceValue* NewIpAddressChoice(std::span<const unsigned char>& input, int nesting) {
    std::unique_ptr<IpChoiceValue, void (*)(IpChoiceValue*)> choice(NewIpChoice(nesting), FreeIpAddressChoice);
    if (!choice) return nullptr;
    Header header;
    switch (CheckTag(input, NullTag, 0, true, header)) {
    case TagCheck::Failed:
        PutNestedErrors(3 + nesting);
        return nullptr;
    case TagCheck::Present:
        if (header.constructed) {
            PutError(TypeNotPrimitive);
            PutNestedErrors(2 + nesting);
            return nullptr;
        }
        if (header.length != 0) {
            PutError(NullIsWrongLength);
            PutNestedErrors(2 + nesting);
            return nullptr;
        }
        choice->type = IpPrefixOrInherit;
        choice->value = reinterpret_cast<void*>(std::uintptr_t{1});
        return choice.release();
    case TagCheck::Absent:
        break;
    }
    switch (CheckTag(input, SequenceTag, 0, true, header)) {
    case TagCheck::Failed:
        PutNestedErrors(2 + nesting);
        return nullptr;
    case TagCheck::Absent:
        PutError(NoMatchingChoiceType);
        PutNestedErrors(nesting);
        return nullptr;
    case TagCheck::Present:
        break;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("IPAddressOrRanges indefinite length");
    std::span<const unsigned char> content = input.first(header.length);
    input = input.subspan(header.length);
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        PutNestedErrors(1 + nesting);
        return nullptr;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> entries(allocated, FreeIpAddressOrRanges);
    while (!content.empty()) {
        if (EndsDefiniteContent(content)) {
            PutNestedErrors(1 + nesting);
            return nullptr;
        }
        std::unique_ptr<IpChoiceValue, void (*)(IpChoiceValue*)> entry(NewIpAddressOrRange(content, 2 + nesting), FreeIpAddressOrRange);
        if (!entry) return nullptr;
        if (sk_push_nid_postfix(entries.get(), entry.get()) == 0) {
            PutError(MallocFailure);
            PutNestedErrors(1 + nesting);
            return nullptr;
        }
        entry.release();
    }
    choice->value = entries.release();
    choice->type = IpRangeOrList;
    return choice.release();
}

IpFamilyValue* NewIpFamily(std::span<const unsigned char>& input) {
    Header header;
    if (CheckTag(input, SequenceTag, 0, false, header) != TagCheck::Present) {
        PutNestedErrors(2);
        return nullptr;
    }
    if (!header.constructed) {
        PutError(SequenceNotConstructed);
        PutNestedErrors(1);
        return nullptr;
    }
    if (header.indefinite) NotImplemented_nid_no_patch("IPAddressFamily indefinite length");
    std::span<const unsigned char> body = input.first(header.length);
    input = input.subspan(header.length);
    auto* allocated = static_cast<IpFamilyValue*>(calloc_nid_postfix(1, sizeof(IpFamilyValue)));
    if (!allocated) {
        PutError(MallocFailure);
        PutNestedErrors(2);
        return nullptr;
    }
    std::unique_ptr<IpFamilyValue, void (*)(IpFamilyValue*)> family(allocated, FreeIpFamily);
    family->addressFamily = ReadIpField(body, OctetStringTag, false, 1);
    if (!family->addressFamily) return nullptr;
    if (EndsDefiniteContent(body)) {
        PutNestedErrors(1);
        return nullptr;
    }
    if (body.empty()) {
        PutError(FieldMissing);
        PutNestedErrors(1);
        return nullptr;
    }
    family->choice = NewIpAddressChoice(body, 2);
    if (!family->choice) return nullptr;
    if (!body.empty()) {
        PutError(SequenceLengthMismatch);
        PutNestedErrors(1);
        return nullptr;
    }
    return family.release();
}

void* NewIpAddrBlocks(std::span<const unsigned char> value) {
    std::span<const unsigned char> body;
    if (!SequenceBody(value, true, "IPAddrBlocks indefinite length", body)) return nullptr;
    LibreSslStack* allocated = sk_new_nid_postfix(nullptr);
    if (!allocated) {
        PutError(MallocFailure);
        return nullptr;
    }
    std::unique_ptr<LibreSslStack, void (*)(LibreSslStack*)> families(allocated, FreeIpAddrBlocks);
    while (!body.empty()) {
        if (EndsDefiniteContent(body)) return nullptr;
        std::unique_ptr<IpFamilyValue, void (*)(IpFamilyValue*)> family(NewIpFamily(body), FreeIpFamily);
        if (!family) return nullptr;
        if (sk_push_nid_postfix(families.get(), family.get()) == 0) {
            PutError(MallocFailure);
            return nullptr;
        }
        family.release();
    }
    return families.release();
}

void* Decode(const LibreSsl3X509Extension& extension, Decoder decoder) {
    const auto* encoded = static_cast<const Asn1String*>(extension.value);
    if (!encoded) throw std::invalid_argument(std::string(__func__) + ": null extension value");
    if (encoded->length < 0) return nullptr;
    if (encoded->length > 0 && !encoded->data)
        throw std::invalid_argument(std::string(__func__) + ": null extension value data");
    const std::span<const unsigned char> value(encoded->data, static_cast<std::size_t>(encoded->length));
    std::vector<unsigned char> collected;
    switch (decoder) {
    case Decoder::OcspNonce:
        return NewString(OctetStringType, value);
    case Decoder::BitString: {
        const auto content = Content(value, BitStringTag, &collected);
        return content ? NewBitString(*content) : nullptr;
    }
    case Decoder::OctetString: {
        const auto content = Content(value, OctetStringTag, &collected);
        return content ? NewString(OctetStringType, *content) : nullptr;
    }
    case Decoder::Integer:
        return NewInteger(value);
    case Decoder::Enumerated: {
        const auto content = Content(value, EnumeratedTag);
        return content ? NewEnumerated(*content) : nullptr;
    }
    case Decoder::Ia5String: {
        const auto content = Content(value, Ia5StringTag, &collected);
        return content ? NewString(Ia5StringType, *content) : nullptr;
    }
    case Decoder::GeneralizedTime: {
        const auto content = Content(value, GeneralizedTimeTag, &collected);
        return content ? NewGeneralizedTime(*content) : nullptr;
    }
    case Decoder::Object: {
        const auto content = Content(value, ObjectTag);
        return content ? NewObject(*content) : nullptr;
    }
    case Decoder::AuthorityKeyId:
        return NewAuthorityKeyId(value);
    case Decoder::GeneralNames:
        return NewGeneralNamesExtension(value);
    case Decoder::PrecertSctList:
        return NewSctList(value, SctSourceX509V3Extension);
    case Decoder::CertSctList:
        return NewSctList(value, SctSourceOcspStapledResponse);
    case Decoder::CrlId:
        return NewCrlId(value);
    case Decoder::PolicyConstraints:
        return NewPolicyConstraints(value);
    case Decoder::PolicyMappings:
        return NewPolicyMappings(value);
    case Decoder::NameConstraints:
        return NewNameConstraints(value);
    case Decoder::IpAddrBlocks:
        return NewIpAddrBlocks(value);
    case Decoder::AuthorityInfoAccess:
        return NewAuthorityInfoAccess(value);
    case Decoder::CrlDistPoints:
        return NewCrlDistPoints(value);
    case Decoder::IssuingDistPoint:
        return NewIssuingDistPoint(value);
    case Decoder::ServiceLocator:
        return NewServiceLocator(value);
    case Decoder::CertificatePolicies:
        return NewCertificatePolicies(value);
    case Decoder::AsIdentifiers:
        return NewAsIdentifiers(value);
    case Decoder::Null:
        return NewNull(value);
    case Decoder::BasicConstraints:
        return NewBasicConstraints(value);
    case Decoder::ExtendedKeyUsage:
        return NewExtendedKeyUsage(value);
    case Decoder::UsagePeriod:
        return NewUsagePeriod(value);
    }
    NotImplemented_nid_no_patch(__func__);
}

}

void LibreSsl3::Private::FreeIssuingDistPoint(void* value) {
    auto* point = static_cast<IssuingDistPoint*>(value);
    if (!point) return;
    FreeDistPointName(point->distpoint);
    ASN1_OCTET_STRING_free_nid_postfix(point->onlysomereasons);
    free_nid_postfix(point);
}

extern "C" void* APS5_VABI X509V3_EXT_d2i_nid_postfix(LibreSsl3X509Extension* extension) {
    if (!extension) throw std::invalid_argument(std::string(__func__) + ": null extension");
    LibreSsl3X509Extension localExtension{};
    int savedErrno = errno;
    const bool copiedExtension = GuestCopyIn_nid_no_patch(&localExtension, extension, sizeof(localExtension));
    errno = savedErrno;
    if (!copiedExtension) GuestFault_nid_no_patch(__func__);
    if (localExtension.object) {
        LibreSslAsn1Object localObject{};
        savedErrno = errno;
        const bool copiedObject = GuestCopyIn_nid_no_patch(&localObject, localExtension.object, sizeof(localObject));
        errno = savedErrno;
        if (!copiedObject) GuestFault_nid_no_patch(__func__);
        if (localObject.length > 0 && !localObject.data)
            throw std::invalid_argument(std::string(__func__) + ": null extension object data");
    }
    const int nid = OBJ_obj2nid_nid_disambig1_nid_postfix(localExtension.object);
    if (nid == 0) return nullptr;
    for (const Method& method : Methods) {
        if (method.nid != nid) continue;
        return Decode(localExtension, method.decoder);
    }
    return nullptr;
}
