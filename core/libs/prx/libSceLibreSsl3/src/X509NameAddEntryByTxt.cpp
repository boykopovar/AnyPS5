/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a)
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/x509/x509name.c
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/asn1/x_name.c
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/asn1/a_strnid.c
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/asn1/a_mbstr.c
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/asn1/a_utf8.c
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/asn1/a_print.c
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/asn1/a_object.c
 */
/* $OpenBSD: x509name.c,v 1.35 2023/05/29 11:54:50 beck Exp $ */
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

/* $OpenBSD: x_name.c,v 1.44 2024/07/08 14:48:49 beck Exp $ */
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

/* $OpenBSD: a_strnid.c,v 1.31 2024/03/02 08:54:02 tb Exp $ */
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

/* $OpenBSD: a_mbstr.c,v 1.27 2023/07/05 21:23:36 beck Exp $ */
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

/* $OpenBSD: a_utf8.c,v 1.9 2022/11/26 16:08:50 tb Exp $ */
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

/* $OpenBSD: a_print.c,v 1.13 2023/07/05 21:23:36 beck Exp $ */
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

/* $OpenBSD: a_object.c,v 1.55 2024/07/08 14:52:31 beck Exp $ */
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

#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libSceLibreSsl3/include/X509.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

static_assert(sizeof(Asn1String) == 24);
static_assert(offsetof(Asn1String, type) == 4);
static_assert(offsetof(Asn1String, data) == 8);
static_assert(offsetof(Asn1String, flags) == 16);
static_assert(sizeof(Asn1Object_nid_no_patch) == 40);
static_assert(offsetof(Asn1Object_nid_no_patch, nid) == 16);
static_assert(offsetof(Asn1Object_nid_no_patch, length) == 20);
static_assert(offsetof(Asn1Object_nid_no_patch, data) == 24);
static_assert(offsetof(Asn1Object_nid_no_patch, flags) == 32);
static_assert(sizeof(LibreSslX509NameEntry) == 24);
static_assert(offsetof(LibreSslX509NameEntry, object) == 0);
static_assert(offsetof(LibreSslX509NameEntry, value) == 8);
static_assert(offsetof(LibreSslX509NameEntry, set) == 16);
static_assert(sizeof(LibreSslX509Name) == 40);
static_assert(offsetof(LibreSslX509Name, entries) == 0);
static_assert(offsetof(LibreSslX509Name, modified) == 8);
static_assert(offsetof(LibreSslX509Name, bytes) == 16);
static_assert(offsetof(LibreSslX509Name, canonEnc) == 24);
static_assert(offsetof(LibreSslX509Name, canonEnclen) == 32);
static_assert(sizeof(LibreSslStack) == 32);
static_assert(offsetof(LibreSslStack, num) == 0);
static_assert(offsetof(LibreSslStack, data) == 8);
static_assert(offsetof(LibreSslStack, sorted) == 16);
static_assert(offsetof(LibreSslStack, numAlloc) == 20);

namespace {

constexpr int X509Library = 11;
constexpr int Asn1Library = 13;
constexpr int AnyFunction = 0xfff;
constexpr int AllocationFailure = 65;
constexpr int InvalidFieldName = 119;
constexpr int IllegalCharacters = 124;
constexpr int InvalidBmpStringLength = 129;
constexpr int InvalidUniversalStringLength = 133;
constexpr int InvalidUtf8String = 134;
constexpr int MstringWrongTag = 140;
constexpr int StringTooLong = 151;
constexpr int StringTooShort = 152;
constexpr int UnknownFormat = 160;
constexpr int BmpStringWrongLength = 214;
constexpr int UniversalStringWrongLength = 215;

constexpr int Asn1Undefined = -1;
constexpr int Asn1AppChoose = -2;
constexpr int Asn1BitString = 3;
constexpr int Asn1ObjectType = 6;
constexpr int Asn1Utf8String = 12;
constexpr int Asn1NumericString = 18;
constexpr int Asn1PrintableString = 19;
constexpr int Asn1T61String = 20;
constexpr int Asn1Ia5String = 22;
constexpr int Asn1UniversalString = 28;
constexpr int Asn1CharacterString = 29;
constexpr int Asn1BmpString = 30;

constexpr std::int32_t ObjectDynamic = 0x01;
constexpr std::int32_t DynamicData = 0x08;
constexpr std::int64_t StringFlagMstring = 0x040;

constexpr int MbstringFlag = 0x1000;
constexpr int MbstringUtf8 = MbstringFlag;
constexpr int MbstringAsc = MbstringFlag | 1;
constexpr int MbstringBmp = MbstringFlag | 2;
constexpr int MbstringUniversal = MbstringFlag | 4;

constexpr unsigned long BitPrintableString = 0x0002;
constexpr unsigned long BitT61String = 0x0004;
constexpr unsigned long BitIa5String = 0x0010;
constexpr unsigned long BitUniversalString = 0x0100;
constexpr unsigned long BitBmpString = 0x0800;
constexpr unsigned long BitUtf8String = 0x2000;
constexpr unsigned long DirectoryType = BitPrintableString | BitT61String | BitBmpString | BitUtf8String;
constexpr unsigned long Pkcs9Type = DirectoryType | BitIa5String;
constexpr unsigned long GlobalMask = BitUtf8String;
constexpr unsigned long UnicodeMax = 0x10ffff;

enum class Format { Ascii, Bmp, Universal, Utf8 };

enum class DataResult { Ok, Failed, Unsupported };

struct StringType {
    int nid;
    long minimum;
    long maximum;
    unsigned long mask;
    bool keepMask;
};

constexpr StringType StringTypes[] {
    {13, 1, 64, DirectoryType, false},
    {14, 2, 2, BitPrintableString, true},
    {15, 1, 128, DirectoryType, false},
    {16, 1, 128, DirectoryType, false},
    {17, 1, 64, DirectoryType, false},
    {18, 1, 64, DirectoryType, false},
    {48, 1, 128, BitIa5String, true},
    {49, 1, -1, Pkcs9Type, false},
    {54, 1, -1, Pkcs9Type, false},
    {55, 1, -1, DirectoryType, false},
    {99, 1, 32768, DirectoryType, false},
    {100, 1, 32768, DirectoryType, false},
    {101, 1, 32768, DirectoryType, false},
    {105, 1, 64, BitPrintableString, true},
    {156, -1, -1, BitBmpString, true},
    {173, 1, 32768, DirectoryType, false},
    {174, -1, -1, BitPrintableString, true},
    {391, 1, -1, BitIa5String, true},
    {417, -1, -1, BitBmpString, true},
};

void PutAsn1Error(int reason) {
    LibreSslPutError_nid_no_patch(Asn1Library, AnyFunction, reason);
}

void PutX509Error(int reason) {
    LibreSslPutError_nid_no_patch(X509Library, AnyFunction, reason);
}

bool IsSurrogate(unsigned long value) {
    return value >= 0xd800 && value < 0xe000;
}

int Utf8Getc(const unsigned char* text, int length, unsigned long& value) {
    if (length <= 0) return 0;
    const unsigned char* cursor = text;
    unsigned long result;
    int consumed;
    if ((*cursor & 0x80) == 0) {
        result = *cursor++ & 0x7f;
        consumed = 1;
    } else if ((*cursor & 0xe0) == 0xc0) {
        if (*cursor < 0xc2) return -2;
        if (length < 2) return -1;
        if ((cursor[1] & 0xc0) != 0x80) return -3;
        result = static_cast<unsigned long>(*cursor++ & 0x1f) << 6;
        result |= *cursor++ & 0x3f;
        if (result < 0x80) return -4;
        consumed = 2;
    } else if ((*cursor & 0xf0) == 0xe0) {
        if (length < 3) return -1;
        if ((cursor[1] & 0xc0) != 0x80 || (cursor[2] & 0xc0) != 0x80) return -3;
        result = static_cast<unsigned long>(*cursor++ & 0xf) << 12;
        result |= static_cast<unsigned long>(*cursor++ & 0x3f) << 6;
        result |= *cursor++ & 0x3f;
        if (result < 0x800) return -4;
        if (IsSurrogate(result)) return -2;
        consumed = 3;
    } else if ((*cursor & 0xf8) == 0xf0 && *cursor < 0xf5) {
        if (length < 4) return -1;
        if ((cursor[1] & 0xc0) != 0x80 || (cursor[2] & 0xc0) != 0x80 || (cursor[3] & 0xc0) != 0x80) return -3;
        result = static_cast<unsigned long>(*cursor++ & 0x7) << 18;
        result |= static_cast<unsigned long>(*cursor++ & 0x3f) << 12;
        result |= static_cast<unsigned long>(*cursor++ & 0x3f) << 6;
        result |= *cursor++ & 0x3f;
        if (result < 0x10000) return -4;
        if (result > UnicodeMax) return -2;
        consumed = 4;
    } else {
        return -2;
    }
    value = result;
    return consumed;
}

int Utf8Putc(unsigned char* text, int length, unsigned long value) {
    if (value < 0x80) {
        if (text) {
            if (length < 1) return -1;
            text[0] = static_cast<unsigned char>(value);
        }
        return 1;
    }
    if (value < 0x800) {
        if (text) {
            if (length < 2) return -1;
            text[0] = static_cast<unsigned char>(((value >> 6) & 0x1f) | 0xc0);
            text[1] = static_cast<unsigned char>((value & 0x3f) | 0x80);
        }
        return 2;
    }
    if (value < 0x10000) {
        if (IsSurrogate(value)) return -2;
        if (text) {
            if (length < 3) return -1;
            text[0] = static_cast<unsigned char>(((value >> 12) & 0xf) | 0xe0);
            text[1] = static_cast<unsigned char>(((value >> 6) & 0x3f) | 0x80);
            text[2] = static_cast<unsigned char>((value & 0x3f) | 0x80);
        }
        return 3;
    }
    if (value <= UnicodeMax) {
        if (text) {
            if (length < 4) return -1;
            text[0] = static_cast<unsigned char>(((value >> 18) & 0x7) | 0xf0);
            text[1] = static_cast<unsigned char>(((value >> 12) & 0x3f) | 0x80);
            text[2] = static_cast<unsigned char>(((value >> 6) & 0x3f) | 0x80);
            text[3] = static_cast<unsigned char>((value & 0x3f) | 0x80);
        }
        return 4;
    }
    return -2;
}

bool IsPrintable(unsigned long value) {
    if (value > 0x7f) return false;
    const auto character = static_cast<int>(value);
    if (character == 0) return false;
    if (character >= 'a' && character <= 'z') return true;
    if (character >= 'A' && character <= 'Z') return true;
    if (character >= '0' && character <= '9') return true;
    return character == ' ' || std::strchr("'()+,-./:=?", character) != nullptr;
}

template <typename Visitor>
int Traverse(const unsigned char* text, int length, Format format, Visitor&& visit) {
    while (length > 0) {
        unsigned long value = 0;
        switch (format) {
        case Format::Ascii:
            value = *text++;
            --length;
            break;
        case Format::Bmp:
            value = static_cast<unsigned long>(text[0]) << 8;
            value |= text[1];
            text += 2;
            length -= 2;
            if (IsSurrogate(value)) return -1;
            break;
        case Format::Universal:
            value = static_cast<unsigned long>(text[0]) << 24;
            value |= static_cast<unsigned long>(text[1]) << 16;
            value |= static_cast<unsigned long>(text[2]) << 8;
            value |= text[3];
            text += 4;
            length -= 4;
            if (value > UnicodeMax || IsSurrogate(value)) return -1;
            break;
        case Format::Utf8: {
            const int consumed = Utf8Getc(text, length, value);
            if (consumed < 0) return -1;
            text += consumed;
            length -= consumed;
            break;
        }
        }
        if (!visit(value)) return -1;
    }
    return 1;
}

const StringType* FindStringType(int nid) {
    for (const auto& entry : StringTypes) {
        if (entry.nid == nid) return &entry;
    }
    return nullptr;
}

int PrintableType(const unsigned char* bytes, int length) {
    if (length < 0) length = -1;
    if (!bytes) return Asn1PrintableString;
    bool ia5 = false;
    bool t61 = false;
    while (length-- != 0 && *bytes) {
        const int character = *bytes++;
        if (!((character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') ||
              (character >= '0' && character <= '9') || character == ' ' || character == '\'' ||
              character == '(' || character == ')' || character == '+' || character == ',' ||
              character == '-' || character == '.' || character == '/' || character == ':' ||
              character == '=' || character == '?'))
            ia5 = true;
        if (character & 0x80) t61 = true;
    }
    if (t61) return Asn1T61String;
    if (ia5) return Asn1Ia5String;
    return Asn1PrintableString;
}

bool CopyInput(const unsigned char*& bytes, int& length, std::string& copied) {
    constexpr auto function = "X509_NAME_add_entry_by_txt_nid_postfix";
    constexpr int badAddress = 14;
    if (length == 0) return true;
    if (length < 0) {
        const int failure = CopyGuestString_nid_no_patch(reinterpret_cast<const char*>(bytes), std::numeric_limits<std::size_t>::max(), copied);
        if (failure == badAddress) GuestFault_nid_no_patch(function);
        if (failure != 0 || copied.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            PutAsn1Error(AllocationFailure);
            return false;
        }
        length = static_cast<int>(copied.size());
    } else {
        copied.resize(static_cast<std::size_t>(length));
        if (!GuestCopyIn_nid_no_patch(copied.data(), bytes, copied.size())) GuestFault_nid_no_patch(function);
    }
    bytes = reinterpret_cast<const unsigned char*>(copied.data());
    return true;
}

bool SetByNid(Asn1String* value, int nid, const unsigned char* bytes, int len, int type) {
    Format input;
    switch (type) {
    case MbstringAsc:
        input = Format::Ascii;
        break;
    case MbstringBmp:
        input = Format::Bmp;
        break;
    case MbstringUniversal:
        input = Format::Universal;
        break;
    case MbstringUtf8:
        input = Format::Utf8;
        break;
    default:
        PutAsn1Error(UnknownFormat);
        return false;
    }
    std::string copied;
    if (!CopyInput(bytes, len, copied)) return false;
    int characters = 0;
    switch (input) {
    case Format::Bmp:
        if ((len & 1) != 0) {
            PutAsn1Error(InvalidBmpStringLength);
            return false;
        }
        characters = len >> 1;
        break;
    case Format::Universal:
        if ((len & 3) != 0) {
            PutAsn1Error(InvalidUniversalStringLength);
            return false;
        }
        characters = len >> 2;
        break;
    case Format::Utf8:
        if (Traverse(bytes, len, input, [&characters](unsigned long) {
                ++characters;
                return true;
            }) < 0) {
            PutAsn1Error(InvalidUtf8String);
            return false;
        }
        break;
    case Format::Ascii:
        characters = len;
        break;
    }
    unsigned long mask = DirectoryType & GlobalMask;
    long minimum = 0;
    long maximum = 0;
    if (const auto* entry = FindStringType(nid)) {
        minimum = entry->minimum;
        maximum = entry->maximum;
        mask = entry->keepMask ? entry->mask : entry->mask & GlobalMask;
    }
    if (minimum > 0 && characters < minimum) {
        PutAsn1Error(StringTooShort);
        return false;
    }
    if (maximum > 0 && characters > maximum) {
        PutAsn1Error(StringTooLong);
        return false;
    }
    if (mask == 0) mask = DirectoryType;
    if (Traverse(bytes, len, input, [&mask](unsigned long character) {
            if ((mask & BitPrintableString) != 0 && !IsPrintable(character)) mask &= ~BitPrintableString;
            if ((mask & BitIa5String) != 0 && character > 0x7f) mask &= ~BitIa5String;
            if ((mask & BitT61String) != 0 && character > 0xff) mask &= ~BitT61String;
            if ((mask & BitBmpString) != 0 && character > 0xffff) mask &= ~BitBmpString;
            return mask != 0;
        }) < 0) {
        PutAsn1Error(IllegalCharacters);
        return false;
    }
    int outputType;
    Format output;
    if ((mask & BitPrintableString) != 0) {
        outputType = Asn1PrintableString;
        output = Format::Ascii;
    } else if ((mask & BitIa5String) != 0) {
        outputType = Asn1Ia5String;
        output = Format::Ascii;
    } else if ((mask & BitT61String) != 0) {
        outputType = Asn1T61String;
        output = Format::Ascii;
    } else if ((mask & BitBmpString) != 0) {
        outputType = Asn1BmpString;
        output = Format::Bmp;
    } else if ((mask & BitUniversalString) != 0) {
        outputType = Asn1UniversalString;
        output = Format::Universal;
    } else {
        outputType = Asn1Utf8String;
        output = Format::Utf8;
    }
    value->type = outputType;
    if (input == output) return ASN1_STRING_set_nid_postfix(value, bytes, len) != 0;
    std::vector<unsigned char> inputCopy;
    if (len > 0) inputCopy.assign(bytes, bytes + len);
    const unsigned char* stable = inputCopy.empty() ? bytes : inputCopy.data();
    int outputLength = 0;
    if (output == Format::Utf8) {
        if (Traverse(stable, len, input, [&outputLength](unsigned long character) {
                const int size = Utf8Putc(nullptr, 0, character);
                if (size < 0 || outputLength > std::numeric_limits<int>::max() - size) return false;
                outputLength += size;
                return true;
            }) < 0) {
            PutAsn1Error(IllegalCharacters);
            return false;
        }
    } else {
        const std::int64_t width = output == Format::Bmp ? 2 : output == Format::Universal ? 4 : 1;
        const std::int64_t total = static_cast<std::int64_t>(characters) * width;
        if (total > std::numeric_limits<int>::max()) {
            PutAsn1Error(AllocationFailure);
            return false;
        }
        outputLength = static_cast<int>(total);
    }
    auto* data = static_cast<unsigned char*>(malloc_nid_postfix(static_cast<std::size_t>(outputLength) + 1));
    if (!data) {
        PutAsn1Error(AllocationFailure);
        return false;
    }
    value->length = outputLength;
    value->data = data;
    data[outputLength] = 0;
    auto* cursor = data;
    auto* const end = data + outputLength;
    const int converted = Traverse(stable, len, input, [&cursor, end, output](unsigned long character) {
        switch (output) {
        case Format::Ascii:
            *cursor++ = static_cast<unsigned char>(character);
            break;
        case Format::Bmp:
            *cursor++ = static_cast<unsigned char>(character >> 8);
            *cursor++ = static_cast<unsigned char>(character);
            break;
        case Format::Universal:
            *cursor++ = static_cast<unsigned char>(character >> 24);
            *cursor++ = static_cast<unsigned char>(character >> 16);
            *cursor++ = static_cast<unsigned char>(character >> 8);
            *cursor++ = static_cast<unsigned char>(character);
            break;
        case Format::Utf8:
            cursor += Utf8Putc(cursor, static_cast<int>(end - cursor), character);
            break;
        }
        return true;
    });
    if (converted < 0 || cursor != end) {
        free_nid_postfix(data);
        value->data = nullptr;
        value->length = 0;
        PutAsn1Error(IllegalCharacters);
        return false;
    }
    return true;
}

bool AcceptsDataType(int type, int length, int& reason) {
    if (type == Asn1BitString || (type >= 7 && type <= 15) || type == Asn1NumericString ||
        type == Asn1PrintableString || type == Asn1T61String || type == Asn1Ia5String ||
        type == Asn1CharacterString)
        return true;
    if (type == Asn1UniversalString) {
        if ((length & 3) == 0) return true;
        reason = UniversalStringWrongLength;
        return false;
    }
    if (type == Asn1BmpString) {
        if ((length & 1) == 0) return true;
        reason = BmpStringWrongLength;
        return false;
    }
    reason = MstringWrongTag;
    return false;
}

DataResult SetData(Asn1String* value, int type, const unsigned char* bytes, int len) {
    int length = len;
    std::string copied;
    if (!CopyInput(bytes, length, copied)) return DataResult::Failed;
    if (!ASN1_STRING_set_nid_postfix(value, bytes, length)) return DataResult::Failed;
    if (type == Asn1ObjectType) return DataResult::Unsupported;
    if (type == Asn1AppChoose) type = PrintableType(bytes, length);
    int reason = MstringWrongTag;
    if (!AcceptsDataType(type, length, reason)) {
        PutAsn1Error(reason);
        return DataResult::Failed;
    }
    value->type = type;
    return DataResult::Ok;
}

struct ResolvedObject {
    const LibreSslAsn1Object* object = nullptr;
    int nid = 0;
    bool owned = false;
};

void ReleaseObject(const ResolvedObject& resolved) {
    if (!resolved.owned || !resolved.object) return;
    ASN1_OBJECT_free_nid_postfix(const_cast<Asn1Object_nid_no_patch*>(
        reinterpret_cast<const Asn1Object_nid_no_patch*>(resolved.object)));
}

Asn1Object_nid_no_patch* NumericObject(const std::vector<unsigned char>& content) {
    if (content.size() > static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max())) {
        PutAsn1Error(AllocationFailure);
        return nullptr;
    }
    auto* object = static_cast<Asn1Object_nid_no_patch*>(calloc_nid_postfix(1, sizeof(Asn1Object_nid_no_patch)));
    if (!object) {
        PutAsn1Error(AllocationFailure);
        return nullptr;
    }
    unsigned char* data;
    try {
        data = static_cast<unsigned char*>(malloc_nid_postfix(content.size()));
    } catch (...) {
        free_nid_postfix(object);
        throw;
    }
    if (!data) {
        free_nid_postfix(object);
        PutAsn1Error(AllocationFailure);
        return nullptr;
    }
    std::memcpy(data, content.data(), content.size());
    object->nid = 0;
    object->length = static_cast<std::int32_t>(content.size());
    object->data = data;
    object->flags = ObjectDynamic | DynamicData;
    return object;
}

ResolvedObject ResolveField(const char* field) {
    ResolvedObject resolved;
    int nid = OBJ_sn2nid_nid_disambig1_nid_postfix(field);
    if (nid == 0) nid = LibreSsl3::LongNameNid(field);
    if (nid != 0) {
        if (nid >= LibreSsl3::ObjectCount) {
            Asn1Object_nid_no_patch* copy = LibreSsl3::DuplicateRegisteredObject(nid);
            if (!copy) return resolved;
            resolved.object = reinterpret_cast<const LibreSslAsn1Object*>(copy);
            resolved.nid = nid;
            resolved.owned = true;
            return resolved;
        }
        const LibreSslAsn1Object* object = LibreSsl3::ObjectByNid(nid);
        if (!object) return resolved;
        resolved.object = object;
        resolved.nid = LibreSsl3::ObjectNid(object);
        return resolved;
    }
    std::vector<unsigned char> content;
    if (!LibreSsl3::EncodeRegisteredObjectText(field, content) || content.empty()) {
        PutX509Error(InvalidFieldName);
        return resolved;
    }
    auto* numeric = NumericObject(content);
    if (!numeric) return resolved;
    resolved.object = reinterpret_cast<const LibreSslAsn1Object*>(numeric);
    resolved.owned = true;
    try {
        resolved.nid = LibreSsl3::ObjectNid(resolved.object);
    } catch (...) {
        ReleaseObject(resolved);
        throw;
    }
    return resolved;
}

void FreeEntry(LibreSslX509NameEntry* entry) {
    if (!entry) return;
    ASN1_OCTET_STRING_free_nid_postfix(static_cast<Asn1String*>(entry->value));
    ASN1_OBJECT_free_nid_postfix(static_cast<Asn1Object_nid_no_patch*>(entry->object));
    free_nid_postfix(entry);
}

class EntryOwner {
public:
    explicit EntryOwner(LibreSslX509NameEntry* entry) : entry_(entry) {}
    EntryOwner(const EntryOwner&) = delete;
    EntryOwner& operator=(const EntryOwner&) = delete;
    ~EntryOwner() { FreeEntry(entry_); }
    void Release() { entry_ = nullptr; }

private:
    LibreSslX509NameEntry* entry_;
};

LibreSslX509NameEntry* CreateEntry(const ResolvedObject& resolved, int type, const unsigned char* bytes, int len) {
    auto* entry = static_cast<LibreSslX509NameEntry*>(calloc_nid_postfix(1, sizeof(LibreSslX509NameEntry)));
    if (!entry) {
        PutAsn1Error(AllocationFailure);
        return nullptr;
    }
    EntryOwner owner(entry);
    auto* value = static_cast<Asn1String*>(calloc_nid_postfix(1, sizeof(Asn1String)));
    if (!value) {
        PutAsn1Error(AllocationFailure);
        return nullptr;
    }
    value->type = Asn1Undefined;
    value->flags = StringFlagMstring;
    entry->value = value;
    bool success;
    bool unsupported = false;
    if (type > 0 && (type & MbstringFlag) != 0) {
        success = SetByNid(value, resolved.nid, bytes, len, type);
    } else {
        const DataResult result = SetData(value, type, bytes, len);
        success = result == DataResult::Ok;
        unsupported = result == DataResult::Unsupported;
    }
    if (!success || unsupported) {
        if (unsupported) NotImplemented_nid_no_patch(__func__);
        return nullptr;
    }
    entry->object = const_cast<LibreSslAsn1Object*>(resolved.object);
    owner.Release();
    return entry;
}

void ReleaseCanonical(LibreSslX509Name* name) {
    free_nid_postfix(name->canonEnc);
    name->canonEnc = nullptr;
    name->canonEnclen = 0;
}

LibreSslX509NameEntry* EntryAt(LibreSslStack* stack, int index, const char* function) {
    if (!stack->data) throw std::invalid_argument(std::string(function) + ": null entry array");
    auto* entry = reinterpret_cast<LibreSslX509NameEntry*>(stack->data[index]);
    if (!entry) throw std::invalid_argument(std::string(function) + ": null name entry");
    return entry;
}

int Increment(int set, const char* function) {
    if (set == std::numeric_limits<int>::max())
        throw std::overflow_error(std::string(function) + ": entry set number overflows");
    return set + 1;
}

bool InsertEntry(LibreSslStack* stack, LibreSslX509NameEntry* entry, int loc, const char* function) {
    if (stack->numAlloc <= 0 || stack->numAlloc < stack->num)
        throw std::invalid_argument(std::string(function) + ": invalid entry array capacity");
    if (!sk_push_nid_postfix(stack, entry)) return false;
    if (loc < stack->num - 1) {
        if (!stack->data) throw std::invalid_argument(std::string(function) + ": null entry array");
        std::memmove(&stack->data[loc + 1], &stack->data[loc],
                     static_cast<std::size_t>(stack->num - 1 - loc) * sizeof(char*));
        stack->data[loc] = reinterpret_cast<char*>(entry);
    }
    return true;
}

int AddEntry(LibreSslX509Name* name, LibreSslX509NameEntry* entry, int loc, int set, const char* function) {
    LibreSslStack* const stack = name->entries;
    if (!stack) throw std::invalid_argument(std::string(function) + ": null entry stack");
    const int count = stack->num;
    if (count < 0) throw std::invalid_argument(std::string(function) + ": negative entry count");
    if (loc > count) loc = count;
    else if (loc < 0) loc = count;
    bool increment = set == 0;
    if (set == -1) {
        if (loc == 0) {
            set = 0;
            increment = true;
        } else {
            set = EntryAt(stack, loc - 1, function)->set;
        }
    } else if (loc >= count) {
        set = loc != 0 ? Increment(EntryAt(stack, loc - 1, function)->set, function) : 0;
    } else {
        set = EntryAt(stack, loc, function)->set;
    }
    std::vector<std::pair<LibreSslX509NameEntry*, int>> staged;
    if (increment) {
        try {
            staged.reserve(static_cast<std::size_t>(count - loc));
            for (int index = loc; index < count; ++index) {
                LibreSslX509NameEntry* following = EntryAt(stack, index, function);
                staged.emplace_back(following, Increment(following->set, function));
            }
        } catch (const std::bad_alloc&) {
            PutX509Error(AllocationFailure);
            return 0;
        }
    }
    if (!InsertEntry(stack, entry, loc, function)) {
        PutX509Error(AllocationFailure);
        return 0;
    }
    const bool hasEncoding = name->bytes != nullptr;
    const int previousModified = name->modified;
    name->modified = 1;
    if (!hasEncoding) ReleaseCanonical(name);
    entry->set = set;
    for (const auto& [following, value] : staged) following->set = value;
    if (!hasEncoding) return 1;
    const auto rollback = [&] {
        --stack->num;
        if (loc < stack->num) {
            std::memmove(&stack->data[loc], &stack->data[loc + 1],
                         static_cast<std::size_t>(stack->num - loc) * sizeof(char*));
        }
        for (const auto& [following, value] : staged) following->set = value - 1;
        name->modified = previousModified;
    };
    try {
        if (!LibreSsl3ReencodeX509Name_nid_no_patch(name)) {
            rollback();
            PutX509Error(AllocationFailure);
            return 0;
        }
    } catch (...) {
        rollback();
        throw;
    }
    return 1;
}

}

extern "C" {

int APS5_VABI X509_NAME_add_entry_by_txt_nid_postfix(LibreSslX509Name* name, const char* field, int type,
    const unsigned char* bytes, int len, int loc, int set) {
    if (!name) return 0;
    if (!field) throw std::invalid_argument(std::string(__func__) + ": null field name");
    constexpr int outOfMemory = 12;
    std::string copiedField;
    const int failure = CopyGuestString_nid_no_patch(field, std::numeric_limits<std::size_t>::max(), copiedField);
    if (failure == outOfMemory) throw std::bad_alloc();
    if (failure != 0) GuestFault_nid_no_patch(__func__);
    ResolvedObject resolved = ResolveField(copiedField.c_str());
    if (!resolved.object) return 0;
    if (!bytes && len != 0) {
        ReleaseObject(resolved);
        return 0;
    }
    LibreSslX509NameEntry* entry;
    try {
        entry = CreateEntry(resolved, type, bytes, len);
    } catch (...) {
        ReleaseObject(resolved);
        throw;
    }
    if (!entry) {
        ReleaseObject(resolved);
        return 0;
    }
    EntryOwner owner(entry);
    const int result = AddEntry(name, entry, loc, set, __func__);
    if (result) owner.Release();
    return result;
}

}
