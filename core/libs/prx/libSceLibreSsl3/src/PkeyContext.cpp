/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a) src/lib/libcrypto/ec/ec_pmeth.c (ec_pmeth.c,v 1.22),
 * src/lib/libcrypto/ec/ec_ameth.c (ec_ameth.c,v 1.69),
 * src/lib/libcrypto/evp/pmeth_fn.c (pmeth_fn.c,v 1.11)
 * and src/lib/libcrypto/hmac/hm_ameth.c (hm_ameth.c,v 1.20) */
/* $OpenBSD: ec_pmeth.c,v 1.22 2024/08/26 22:01:28 op Exp $ */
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

/* $OpenBSD: ec_ameth.c,v 1.69 2024/08/29 16:58:19 tb Exp $ */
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

/* $OpenBSD: rsa_pmeth.c,v 1.41 2024/08/26 22:01:28 op Exp $ */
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

/* $OpenBSD: pmeth_lib.c,v 1.41 2024/07/09 17:02:29 tb Exp $ */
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

/* $OpenBSD: pmeth_fn.c,v 1.11 2024/04/12 09:41:39 tb Exp $ */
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

/* $OpenBSD: m_sigver.c,v 1.27 2024/04/09 13:52:41 beck Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2006.
 */
/* ====================================================================
 * Copyright (c) 2006,2007 The OpenSSL Project.  All rights reserved.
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

/* $OpenBSD: p_sign.c,v 1.22 2024/04/09 13:52:41 beck Exp $ */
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

/* $OpenBSD: p_verify.c,v 1.21 2024/04/09 13:52:41 beck Exp $ */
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
/* $OpenBSD: hm_ameth.c,v 1.20 2024/01/04 17:01:26 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2007.
 */
/* ====================================================================
 * Copyright (c) 2007 The OpenSSL Project.  All rights reserved.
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

#include "prx/libSceLibreSsl3/include/PkeyContext.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl3/include/PkeyState.hpp"
#include "prx/libSceLibreSsl3/include/RsaCrypto.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"

extern "C" int APS5_VABI EVP_MD_CTX_cleanup_nid_postfix(EvpMdContext* context);
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>
#include <optional>
#include <unordered_map>
#include <vector>

namespace {

using LibreSsl3::DigestMethod;

constexpr int EvpLibrary = 6;
constexpr int RsaLibrary = 4;
constexpr int EcLibrary = 16;
constexpr int AnyFunction = 0xfff;
constexpr int AllocationFailure = 65;

constexpr int ReasonCommandNotSupported = 147;
constexpr int ReasonNoOperationSet = 149;
constexpr int ReasonInvalidOperation = 148;
constexpr int ReasonOperationNotSupported = 150;
constexpr int ReasonOperationNotInitialized = 151;
constexpr int ReasonBufferTooSmall = 155;
constexpr int ReasonUnsupportedAlgorithm = 156;
constexpr int ReasonDifferentKeyTypes = 101;
constexpr int ReasonDifferentParameters = 153;
constexpr int ReasonMissingParameters = 103;
constexpr int ReasonNoKeySet = 154;
constexpr int ReasonKeysNotSet = 140;

constexpr int ReasonKeySizeTooSmall = 120;
constexpr int ReasonBadExponentValue = 101;
constexpr int ReasonInvalidPaddingMode = 141;
constexpr int ReasonIllegalPaddingMode = 144;
constexpr int ReasonDigestNotAllowed = 145;
constexpr int ReasonInvalidSaltLength = 146;
constexpr int ReasonKeyTypeOperationNotSupported = 148;
constexpr int ReasonInvalidMaskDigest = 156;
constexpr int ReasonInvalidDigest = 157;
constexpr int ReasonSaltLengthTooSmall = 164;
constexpr int ReasonInvalidDigestLength = 143;
constexpr int ReasonAlgorithmMismatch = 100;
constexpr int ReasonInvalidX931Digest = 142;
constexpr int ReasonInputNotInitialized = 111;
constexpr int ReasonNoDefaultDigest = 158;
constexpr int ReasonInvalidDigestType = 138;
constexpr int EcdsaWithSha1Type = 416;

bool IsLibreSslOnlyPkeyMethod(int keyType);

constexpr int Asn1MethodFlags = 4;
constexpr int DefaultDigestNid = 672;
constexpr int DefaultKeyGenerationBits = 2048;
constexpr int NoSaltLengthLimit = -1;

constexpr std::uint64_t DigestCleanedFlag = 2;
constexpr std::uint64_t DigestReuseFlag = 4;
constexpr std::uint64_t DigestKeepKeyContextFlag = 0x400;
constexpr std::uint64_t DigestNoInitFlag = 0x100;

constexpr int Md4Type = 257;
constexpr int Md5Type = 4;
constexpr int Md5Sha1Type = 114;
constexpr int Ripemd160Type = 117;
constexpr int Sha1Type = 64;
constexpr int Asn1OctetStringType = 4;
constexpr int ReasonMessageDigestIsNull = 159;
constexpr int Sha224Type = 675;
constexpr int Sha256Type = 672;
constexpr int Sha384Type = 673;
constexpr int Sha512Type = 674;
constexpr int Sha512_224Type = 1029;
constexpr int Sha512_256Type = 1030;
constexpr int Sha3_224Type = 1031;
constexpr int Sha3_256Type = 1032;
constexpr int Sha3_384Type = 1033;
constexpr int Sha3_512Type = 1034;

constexpr int MaxDigestSize = 64;

void QueueEvpError(int reason) {
    LibreSslPutError_nid_no_patch(EvpLibrary, AnyFunction, reason);
}

void QueueRsaError(int reason) {
    LibreSslPutError_nid_no_patch(RsaLibrary, AnyFunction, reason);
}

[[noreturn]] void Reject(const std::string& message) {
    throw std::invalid_argument("libSceLibreSsl3 EVP_PKEY_CTX: " + message);
}

const LibreSsl3PkeyMethod* MethodOf(const LibreSsl3PkeyContext* context) {
    return static_cast<const LibreSsl3PkeyMethod*>(context->method);
}

struct ErrnoGuard {
    int savedErrno = errno;
    ~ErrnoGuard() noexcept { errno = savedErrno; }
};

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

void CopyGuestBytes(const unsigned char* source, std::size_t bytes, std::vector<unsigned char>& destination,
    const std::string& message) {
    destination.clear();
    if (bytes == 0) return;
    if (!ValidSpan(source, bytes)) Reject(message);
    {
        const ErrnoGuard savedErrno;
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
        if (!GuestReadable_nid_no_patch(source, bytes)) Reject(message);
    }
    destination.resize(bytes);
    const ErrnoGuard savedErrno;
    if (!GuestCopyInUnsynced_nid_no_patch(destination.data(), source, bytes)) Reject(message);
}

class CheckedWrite {
public:
    bool Open(void* target, std::size_t size) {
        if (!ValidSpan(target, size)) return false;
        const ErrnoGuard savedErrno;
        writeGuard.emplace(target, size);
        if (!writeGuard->Open() || !GuestWritable_nid_no_patch(target, size)) {
            writeGuard.reset();
            return false;
        }
        destination = target;
        bytes = size;
        return true;
    }

    void OpenOrReject(void* target, std::size_t size, const std::string& message) {
        if (!Open(target, size)) Reject(message);
    }

    void WriteAtOrReject(std::size_t offset, const void* source, std::size_t size, const std::string& message) const {
        if (!destination || offset > bytes || size > bytes - offset) Reject(message);
        const ErrnoGuard savedErrno;
        auto* const target = static_cast<std::byte*>(destination) + offset;
        if (!GuestCopyOut_nid_no_patch(target, source, size)) Reject(message);
    }

    void WriteOrReject(const void* source, const std::string& message) const {
        WriteAtOrReject(0, source, bytes, message);
    }

    void Close() {
        writeGuard.reset();
        destination = nullptr;
        bytes = 0;
    }

private:
    std::optional<GuestArena::HostWrite> writeGuard;
    void* destination = nullptr;
    std::size_t bytes = 0;
};

template <typename T>
bool CopyGuestInPreservingErrno(T& destination, const T* source) {
    if (!ValidSpan(source, sizeof(T))) return false;
    const ErrnoGuard savedErrno;
    return GuestCopyIn_nid_no_patch(&destination, source, sizeof(T));
}

template <typename T>
bool CopyGuestOutPreservingErrno(T* destination, const T& value) {
    if (!ValidSpan(destination, sizeof(T))) return false;
    const ErrnoGuard savedErrno;
    return GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
}

template <typename T>
T CopyIn(const T* source, const char* function) {
    T value{};
    if (!CopyGuestInPreservingErrno(value, source))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    return value;
}

LibreSsl3PkeyContext ContextIn(const LibreSsl3PkeyContext* context, const char* function) {
    return context ? CopyIn(context, function) : LibreSsl3PkeyContext{};
}

void SetOperation(LibreSsl3PkeyContext* context, std::int32_t operation, const char* function) {
    if (!CopyGuestOutPreservingErrno(&context->operation, operation))
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
}

LibreSsl3RsaKeyContext* RsaContextData(const LibreSsl3PkeyContext* context) {
    auto* keyContext = static_cast<LibreSsl3RsaKeyContext*>(context->data);
    if (!keyContext) NotImplemented_nid_no_patch("EVP_PKEY_CTX operation without RSA context data");
    return keyContext;
}

LibreSsl3Rsa* RsaKeyOf(const LibreSsl3PkeyContext* context) {
    const auto* key = static_cast<const LibreSsl3EvpPkey*>(context->key);
    auto* rsa = key ? static_cast<LibreSsl3Rsa*>(key->key) : nullptr;
    if (!rsa) NotImplemented_nid_no_patch("EVP_PKEY_CTX operation without a native RSA key");
    return rsa;
}

bool CheckPaddingDigest(const DigestMethod* digest, int padding) {
    if (!digest) return true;
    if (padding == LibreSsl3RsaPaddingNone) {
        QueueRsaError(ReasonInvalidPaddingMode);
        return false;
    }
    if (padding == LibreSsl3RsaPaddingX931) {
        if (LibreSsl3::RsaX931HashId_nid_no_patch(digest->type) != -1) return true;
        QueueRsaError(ReasonInvalidX931Digest);
        return false;
    }
    switch (digest->type) {
    case Md4Type:
    case Md5Type:
    case Md5Sha1Type:
    case Ripemd160Type:
    case Sha1Type:
    case Sha224Type:
    case Sha256Type:
    case Sha384Type:
    case Sha512Type:
    case Sha512_224Type:
    case Sha512_256Type:
    case Sha3_224Type:
    case Sha3_256Type:
    case Sha3_384Type:
    case Sha3_512Type:
        return true;
    default:
        QueueRsaError(ReasonInvalidDigest);
        return false;
    }
}

std::mutex temporaryBufferMutex;
std::unordered_map<const LibreSsl3RsaKeyContext*, std::size_t> temporaryBufferSizes;

bool SetupTemporaryBuffer(LibreSsl3RsaKeyContext* keyContext, const LibreSsl3Rsa* rsa) {
    const int size = LibreSsl3::RsaByteCount_nid_no_patch(rsa);
    if (size <= 0) return false;
    const auto needed = static_cast<std::size_t>(size);
    std::lock_guard lock(temporaryBufferMutex);
    const auto found = temporaryBufferSizes.find(keyContext);
    if (keyContext->temporaryBuffer && found != temporaryBufferSizes.end() && found->second >= needed) return true;
    auto* buffer = static_cast<unsigned char*>(calloc_nid_postfix(1, needed));
    if (!buffer) {
        QueueRsaError(AllocationFailure);
        return false;
    }
    if (keyContext->temporaryBuffer) free_nid_postfix(keyContext->temporaryBuffer);
    keyContext->temporaryBuffer = buffer;
    temporaryBufferSizes[keyContext] = needed;
    return true;
}

void ReleaseTemporaryBuffer(LibreSsl3RsaKeyContext* keyContext) {
    std::lock_guard lock(temporaryBufferMutex);
    temporaryBufferSizes.erase(keyContext);
    if (keyContext->temporaryBuffer) free_nid_postfix(keyContext->temporaryBuffer);
    keyContext->temporaryBuffer = nullptr;
}

std::optional<int> CheckAutomaticLength(LibreSsl3PkeyContext* context, const LibreSsl3PkeyMethod* method,
    const unsigned char* output, std::size_t& outputLength) {
    if ((method->flags & LibreSsl3PkeyMethodFlagAutomaticArgumentLength) == 0) return std::nullopt;
    const auto keySize = static_cast<std::size_t>(EVP_PKEY_size_nid_postfix(static_cast<LibreSsl3EvpPkey*>(context->key)));
    if (!output) {
        outputLength = keySize;
        return 1;
    }
    if (outputLength < keySize) {
        QueueEvpError(ReasonBufferTooSmall);
        return 0;
    }
    return std::nullopt;
}

template<typename TOperation>
int WithOutputLength(std::size_t* outputLength, const char* function, TOperation operation) {
    if (!outputLength) Reject(std::string(function) + " without an output length");
    std::size_t length = 0;
    int saved = errno;
    const bool readable = GuestCopyIn_nid_no_patch(&length, outputLength, sizeof(length));
    errno = saved;
    if (!readable) Reject(std::string(function) + " with an unreadable output length");
    const std::size_t incoming = length;
    const int result = operation(length);
    if (length == incoming) return result;
    saved = errno;
    const bool writable = GuestCopyOut_nid_no_patch(outputLength, &length, sizeof(length));
    errno = saved;
    if (!writable) Reject(std::string(function) + " with an unwritable output length");
    return result;
}

int APS5_VABI RsaSign(LibreSsl3PkeyContext* context, unsigned char* signature, std::size_t* signatureLength,
    const unsigned char* content, std::size_t contentLength) {
    auto* keyContext = RsaContextData(context);
    auto* rsa = RsaKeyOf(context);
    if (keyContext->digest) {
        if (contentLength != static_cast<std::size_t>(keyContext->digest->digestSize)) {
            QueueRsaError(ReasonInvalidDigestLength);
            return -1;
        }
        if (keyContext->padding == LibreSsl3RsaPaddingPkcs1) {
            unsigned int sltmp = 0;
            const int ret = LibreSsl3::RsaSign_nid_no_patch(keyContext->digest->type, content,
                static_cast<unsigned int>(contentLength), signature, &sltmp, rsa);
            if (ret <= 0) return ret;
            *signatureLength = sltmp;
            return 1;
        } else if (keyContext->padding == LibreSsl3RsaPaddingPss) {
            if (!SetupTemporaryBuffer(keyContext, rsa)) return -1;
            const auto* maskDigest = keyContext->maskDigest ? keyContext->maskDigest : keyContext->digest;
            if (!LibreSsl3::RsaPaddingAddPkcs1PssMgf1_nid_no_patch(rsa, keyContext->temporaryBuffer,
                    content, keyContext->digest, maskDigest, keyContext->saltLength))
                return -1;
            const int ret = LibreSsl3::RsaPrivateEncrypt_nid_no_patch(LibreSsl3::RsaByteCount_nid_no_patch(rsa),
                keyContext->temporaryBuffer, signature, rsa, LibreSsl3RsaPaddingNone);
            if (ret < 0) return ret;
            *signatureLength = ret;
            return 1;
        } else if (keyContext->padding == LibreSsl3RsaPaddingX931) {
            const int keySize = EVP_PKEY_size_nid_postfix(static_cast<LibreSsl3EvpPkey*>(context->key));
            if (static_cast<std::size_t>(keySize) < contentLength + 1) {
                QueueRsaError(ReasonKeySizeTooSmall);
                return -1;
            }
            if (!SetupTemporaryBuffer(keyContext, rsa)) {
                QueueRsaError(AllocationFailure);
                return -1;
            }
            std::vector<unsigned char> contentCopy;
            CopyGuestBytes(content, contentLength, contentCopy, "EVP_PKEY_sign unreadable digest");
            CheckedWrite signatureWrite;
            signatureWrite.OpenOrReject(signature, static_cast<std::size_t>(keySize),
                "EVP_PKEY_sign with an unwritable signature buffer");
            if (contentLength) std::memcpy(keyContext->temporaryBuffer, contentCopy.data(), contentLength);
            keyContext->temporaryBuffer[contentLength] =
                static_cast<unsigned char>(LibreSsl3::RsaX931HashId_nid_no_patch(keyContext->digest->type));
            std::vector<unsigned char> signatureBytes(static_cast<std::size_t>(LibreSsl3::RsaByteCount_nid_no_patch(rsa)));
            const int ret = LibreSsl3::RsaPrivateEncrypt_nid_no_patch(static_cast<int>(contentLength + 1),
                keyContext->temporaryBuffer, signatureBytes.data(), rsa, LibreSsl3RsaPaddingX931);
            if (ret < 0) return ret;
            signatureWrite.WriteAtOrReject(0, signatureBytes.data(), static_cast<std::size_t>(ret),
                "EVP_PKEY_sign with an unwritable signature buffer");
            *signatureLength = ret;
            return 1;
        } else {
            return -1;
        }
    } else {
        const int ret = LibreSsl3::RsaPrivateEncrypt_nid_no_patch(static_cast<int>(contentLength), content,
            signature, rsa, keyContext->padding);
        if (ret < 0) return ret;
        *signatureLength = ret;
        return 1;
    }
}

int APS5_VABI PkeyRsaVerify(LibreSsl3PkeyContext* context, const unsigned char* signature, std::size_t signatureLength,
    const unsigned char* content, std::size_t contentLength) {
    auto* keyContext = RsaContextData(context);
    auto* rsa = RsaKeyOf(context);
    const int modulusSize = LibreSsl3::RsaByteCount_nid_no_patch(rsa);
    std::size_t rslen = 0;
    if (keyContext->digest) {
        if (keyContext->padding == LibreSsl3RsaPaddingPkcs1) {
            if (signatureLength > static_cast<std::size_t>(std::numeric_limits<unsigned int>::max())) {
                return LibreSsl3::RsaVerify_nid_no_patch(keyContext->digest->type, nullptr, 0, nullptr, 0, rsa);
            }
            if (contentLength > static_cast<std::size_t>(std::numeric_limits<unsigned int>::max())) {
                Reject("EVP_PKEY_verify digest length exceeds unsigned int range");
            }
            std::vector<unsigned char> signatureCopy;
            std::vector<unsigned char> contentCopy;
            const unsigned char* verifySig = signature;
            const unsigned char* verifyContent = content;
            if (modulusSize > 0 && signatureLength == static_cast<std::size_t>(modulusSize)) {
                CopyGuestBytes(signature, signatureLength, signatureCopy, "EVP_PKEY_verify unreadable signature");
                verifySig = signatureCopy.data();
                if (contentLength > 0) {
                    CopyGuestBytes(content, contentLength, contentCopy, "EVP_PKEY_verify unreadable digest");
                    verifyContent = contentCopy.data();
                }
            }
            return LibreSsl3::RsaVerify_nid_no_patch(keyContext->digest->type, verifyContent,
                static_cast<unsigned int>(contentLength), verifySig, static_cast<unsigned int>(signatureLength), rsa);
        } else if (contentLength != static_cast<std::size_t>(keyContext->digest->digestSize)) {
            QueueRsaError(ReasonInvalidDigestLength);
            return -1;
        } else if (keyContext->padding == LibreSsl3RsaPaddingPss) {
            if (!SetupTemporaryBuffer(keyContext, rsa)) return -1;
            if (signatureLength > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
                return LibreSsl3::RsaPublicDecrypt_nid_no_patch(0, nullptr, keyContext->temporaryBuffer, rsa,
                    LibreSsl3RsaPaddingNone) <= 0 ? 0 : 0;
            }
            std::vector<unsigned char> signatureCopy;
            const unsigned char* decryptSig = signature;
            if (modulusSize > 0 && signatureLength > 0 && signatureLength <= static_cast<std::size_t>(modulusSize)) {
                CopyGuestBytes(signature, signatureLength, signatureCopy, "EVP_PKEY_verify unreadable signature");
                decryptSig = signatureCopy.data();
            }
            std::vector<unsigned char> contentCopy;
            CopyGuestBytes(content, contentLength, contentCopy, "EVP_PKEY_verify unreadable digest");
            const int ret = LibreSsl3::RsaPublicDecrypt_nid_no_patch(static_cast<int>(signatureLength),
                decryptSig, keyContext->temporaryBuffer, rsa, LibreSsl3RsaPaddingNone);
            if (ret <= 0) return 0;
            const auto* maskDigest = keyContext->maskDigest ? keyContext->maskDigest : keyContext->digest;
            const int verified = LibreSsl3::RsaVerifyPkcs1PssMgf1_nid_no_patch(rsa,
                contentCopy.empty() ? content : contentCopy.data(),
                keyContext->digest, maskDigest, keyContext->temporaryBuffer, keyContext->saltLength);
            if (verified <= 0) return 0;
            return 1;
        } else if (keyContext->padding == LibreSsl3RsaPaddingX931) {
            if (!SetupTemporaryBuffer(keyContext, rsa)) return 0;
            const int signatureBytes = static_cast<int>(static_cast<std::uint32_t>(signatureLength));
            std::vector<unsigned char> signatureCopy;
            const unsigned char* decryptSig = signature;
            if (modulusSize > 0 && signatureBytes > 0 && signatureBytes <= modulusSize) {
                CopyGuestBytes(signature, static_cast<std::size_t>(signatureBytes), signatureCopy,
                    "EVP_PKEY_verify unreadable signature");
                decryptSig = signatureCopy.data();
            }
            int ret = LibreSsl3::RsaPublicDecrypt_nid_no_patch(signatureBytes, decryptSig,
                keyContext->temporaryBuffer, rsa, LibreSsl3RsaPaddingX931);
            if (ret < 1) return 0;
            --ret;
            if (keyContext->temporaryBuffer[ret] !=
                static_cast<unsigned char>(LibreSsl3::RsaX931HashId_nid_no_patch(keyContext->digest->type))) {
                QueueRsaError(ReasonAlgorithmMismatch);
                return 0;
            }
            if (ret != keyContext->digest->digestSize) {
                QueueRsaError(ReasonInvalidDigestLength);
                return 0;
            }
            rslen = static_cast<std::size_t>(ret);
        } else {
            return -1;
        }
    } else {
        if (!SetupTemporaryBuffer(keyContext, rsa)) return -1;
        if (signatureLength > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            (void) LibreSsl3::RsaPublicDecrypt_nid_no_patch(0, nullptr, keyContext->temporaryBuffer, rsa,
                keyContext->padding);
            return 0;
        }
        std::vector<unsigned char> signatureCopy;
        const unsigned char* decryptSig = signature;
        if (modulusSize > 0 && signatureLength > 0 && signatureLength <= static_cast<std::size_t>(modulusSize)) {
            CopyGuestBytes(signature, signatureLength, signatureCopy, "EVP_PKEY_verify unreadable signature");
            decryptSig = signatureCopy.data();
        }
        const int ret = LibreSsl3::RsaPublicDecrypt_nid_no_patch(static_cast<int>(signatureLength),
            decryptSig, keyContext->temporaryBuffer, rsa, keyContext->padding);
        if (ret <= 0) return 0;
        rslen = ret;
    }
    if (rslen != contentLength) return 0;
    std::vector<unsigned char> contentCopy;
    CopyGuestBytes(content, rslen, contentCopy, "EVP_PKEY_verify unreadable digest");
    if (CRYPTO_memcmp_nid_postfix(contentCopy.empty() ? content : contentCopy.data(), keyContext->temporaryBuffer, rslen))
        return 0;
    return 1;
}

int APS5_VABI RsaPssInitialize(LibreSsl3PkeyContext* context) {
    if (MethodOf(context)->keyType != LibreSsl3PkeyRsaPss) return 0;
    if (RsaKeyOf(context)->pss) NotImplemented_nid_no_patch("EVP_PKEY_CTX signature with RSA-PSS key restrictions");
    return 1;
}

int APS5_VABI RsaContextInitialize(LibreSsl3PkeyContext* context) {
    auto* keyContext = static_cast<LibreSsl3RsaKeyContext*>(calloc_nid_postfix(1, sizeof(LibreSsl3RsaKeyContext)));
    if (!keyContext) return 0;
    keyContext->keyBits = DefaultKeyGenerationBits;
    keyContext->padding = MethodOf(context)->keyType == LibreSsl3PkeyRsaPss ? LibreSsl3RsaPaddingPss
        : LibreSsl3RsaPaddingPkcs1;
    keyContext->saltLength = LibreSsl3RsaPssSaltLengthAuto;
    keyContext->minimumSaltLength = NoSaltLengthLimit;
    context->data = keyContext;
    context->generationInformation = keyContext->generationTemporary;
    context->generationInformationCount = 2;
    return 1;
}

int APS5_VABI PkeyRsaContextCopy(LibreSsl3PkeyContext* destination, LibreSsl3PkeyContext* source) {
    if (RsaContextInitialize(destination) <= 0) return 0;
    const auto* from = RsaContextData(source);
    auto* to = RsaContextData(destination);
    to->keyBits = from->keyBits;
    if (from->publicExponent) {
        to->publicExponent = LibreSsl3::DuplicateRsaBignum_nid_no_patch(from->publicExponent);
        if (!to->publicExponent) return 0;
    }
    to->padding = from->padding;
    to->digest = from->digest;
    to->maskDigest = from->maskDigest;
    if (from->oaepLabel) {
        to->oaepLabel = static_cast<unsigned char*>(calloc_nid_postfix(1, from->oaepLabelLength));
        if (!to->oaepLabel) return 0;
        std::memcpy(to->oaepLabel, from->oaepLabel, from->oaepLabelLength);
        to->oaepLabelLength = from->oaepLabelLength;
    }
    return 1;
}

void APS5_VABI RsaContextClear(LibreSsl3PkeyContext* context) {
    auto* keyContext = static_cast<LibreSsl3RsaKeyContext*>(context->data);
    if (!keyContext) return;
    if (keyContext->publicExponent) BN_clear_free_nid_postfix(keyContext->publicExponent);
    ReleaseTemporaryBuffer(keyContext);
    if (keyContext->oaepLabel) free_nid_postfix(keyContext->oaepLabel);
    free_nid_postfix(keyContext);
    context->data = nullptr;
}

int APS5_VABI RsaEncryption(LibreSsl3PkeyContext* context, unsigned char* output, std::size_t* outputLength,
    const unsigned char* input, std::size_t inputLength) {
    auto* keyContext = RsaContextData(context);
    auto* rsa = RsaKeyOf(context);
    if (keyContext->padding == LibreSsl3RsaPaddingOaep) {
        const int keyLength = LibreSsl3::RsaByteCount_nid_no_patch(rsa);
        if (!SetupTemporaryBuffer(keyContext, rsa)) return -1;
        if (!LibreSsl3::RsaPaddingAddPkcs1OaepMgf1_nid_no_patch(keyContext->temporaryBuffer, keyLength, input,
                static_cast<int>(inputLength), keyContext->oaepLabel, static_cast<int>(keyContext->oaepLabelLength),
                keyContext->digest, keyContext->maskDigest))
            return -1;
        const int result = LibreSsl3::RsaPublicEncrypt_nid_no_patch(keyLength, keyContext->temporaryBuffer, output, rsa,
            LibreSsl3RsaPaddingNone);
        if (result < 0) return result;
        *outputLength = static_cast<std::size_t>(result);
        return 1;
    }
    const int result = LibreSsl3::RsaPublicEncrypt_nid_no_patch(static_cast<int>(inputLength), input, output, rsa,
        keyContext->padding);
    if (result < 0) return result;
    *outputLength = static_cast<std::size_t>(result);
    return 1;
}

int APS5_VABI RsaDecryption(LibreSsl3PkeyContext* context, unsigned char* output, std::size_t* outputLength,
    const unsigned char* input, std::size_t inputLength) {
    auto* keyContext = RsaContextData(context);
    auto* rsa = RsaKeyOf(context);
    if (keyContext->padding == LibreSsl3RsaPaddingOaep) {
        if (!SetupTemporaryBuffer(keyContext, rsa)) return -1;
        const int decrypted = LibreSsl3::RsaPrivateDecrypt_nid_no_patch(static_cast<int>(inputLength), input,
            keyContext->temporaryBuffer, rsa, LibreSsl3RsaPaddingNone);
        if (decrypted <= 0) return decrypted;
        const int recovered = LibreSsl3::RsaPaddingCheckPkcs1OaepMgf1_nid_no_patch(output, decrypted,
            keyContext->temporaryBuffer, decrypted, decrypted, keyContext->oaepLabel,
            static_cast<int>(keyContext->oaepLabelLength), keyContext->digest, keyContext->maskDigest);
        if (recovered < 0) return recovered;
        *outputLength = static_cast<std::size_t>(recovered);
        return 1;
    }
    const int recovered = LibreSsl3::RsaPrivateDecrypt_nid_no_patch(static_cast<int>(inputLength), input, output, rsa,
        keyContext->padding);
    if (recovered < 0) return recovered;
    *outputLength = static_cast<std::size_t>(recovered);
    return 1;
}

int APS5_VABI PkeyRsaControl(LibreSsl3PkeyContext* context, int type, int first, void* second) {
    auto* keyContext = RsaContextData(context);
    const auto* method = MethodOf(context);
    switch (type) {
    case LibreSsl3PkeyControlRsaPadding:
        if (first >= LibreSsl3RsaPaddingPkcs1 && first <= LibreSsl3RsaPaddingPss) {
            if (!CheckPaddingDigest(keyContext->digest, first)) return 0;
            if (first == LibreSsl3RsaPaddingPss) {
                if ((context->operation & (LibreSsl3PkeyOperationSign | LibreSsl3PkeyOperationVerify)) == 0)
                    goto badPadding;
                if (!keyContext->digest) keyContext->digest = EVP_sha1_nid_postfix();
            } else if (method->keyType == LibreSsl3PkeyRsaPss) {
                goto badPadding;
            }
            if (first == LibreSsl3RsaPaddingOaep) {
                if ((context->operation & LibreSsl3PkeyOperationTypeCrypt) == 0) goto badPadding;
                if (!keyContext->digest) keyContext->digest = EVP_sha1_nid_postfix();
            }
            keyContext->padding = first;
            return 1;
        }
badPadding:
        QueueRsaError(ReasonIllegalPaddingMode);
        return -2;

    case LibreSsl3PkeyControlGetRsaPadding:
        if (!second) Reject("EVP_PKEY_CTX_ctrl get RSA padding without an output");
        *static_cast<int*>(second) = keyContext->padding;
        return 1;

    case LibreSsl3PkeyControlRsaPssSaltLength:
    case LibreSsl3PkeyControlGetRsaPssSaltLength:
        if (keyContext->padding != LibreSsl3RsaPaddingPss) {
            QueueRsaError(ReasonInvalidSaltLength);
            return -2;
        }
        if (type == LibreSsl3PkeyControlGetRsaPssSaltLength) {
            if (!second) Reject("EVP_PKEY_CTX_ctrl get RSA PSS salt length without an output");
            *static_cast<int*>(second) = keyContext->saltLength;
        } else {
            if (first < LibreSsl3RsaPssSaltLengthMaximum) return -2;
            if (keyContext->minimumSaltLength != NoSaltLengthLimit) {
                if (first == LibreSsl3RsaPssSaltLengthAuto &&
                    context->operation == LibreSsl3PkeyOperationVerify) {
                    QueueRsaError(ReasonInvalidSaltLength);
                    return -2;
                }
                const int digestSize = keyContext->digest ? keyContext->digest->digestSize : 0;
                if ((first == LibreSsl3RsaPssSaltLengthDigest && keyContext->minimumSaltLength > digestSize) ||
                    (first >= 0 && first < keyContext->minimumSaltLength)) {
                    QueueRsaError(ReasonSaltLengthTooSmall);
                    return 0;
                }
            }
            keyContext->saltLength = first;
        }
        return 1;

    case LibreSsl3PkeyControlRsaKeyGenerationBits:
        if (first < LibreSsl3RsaMinimumModulusBits) {
            QueueRsaError(ReasonKeySizeTooSmall);
            return -2;
        }
        keyContext->keyBits = first;
        return 1;

    case LibreSsl3PkeyControlRsaKeyGenerationPublicExponent: {
        auto* exponent = static_cast<LibreSsl3Bignum*>(second);
        const bool odd = exponent != nullptr && exponent->top > 0 && exponent->data != nullptr &&
            (exponent->data[0] & 1U) != 0;
        const bool one = exponent != nullptr && exponent->top == 1 && exponent->data != nullptr &&
            exponent->data[0] == 1;
        if (!odd || one) {
            QueueRsaError(ReasonBadExponentValue);
            return -2;
        }
        if (keyContext->publicExponent) BN_clear_free_nid_postfix(keyContext->publicExponent);
        keyContext->publicExponent = exponent;
        return 1;
    }

    case LibreSsl3PkeyControlRsaOaepDigest:
    case LibreSsl3PkeyControlGetRsaOaepDigest:
        if (keyContext->padding != LibreSsl3RsaPaddingOaep) {
            QueueRsaError(ReasonInvalidPaddingMode);
            return -2;
        }
        if (type == LibreSsl3PkeyControlGetRsaOaepDigest) {
            if (!second) Reject("EVP_PKEY_CTX_ctrl get OAEP digest without an output");
            *static_cast<const DigestMethod**>(second) = keyContext->digest;
        } else {
            keyContext->digest = static_cast<const DigestMethod*>(second);
        }
        return 1;

    case LibreSsl3PkeyControlMessageDigest:
        if (!CheckPaddingDigest(static_cast<const DigestMethod*>(second), keyContext->padding)) return 0;
        if (keyContext->minimumSaltLength != NoSaltLengthLimit) {
            const int restricted = keyContext->digest ? keyContext->digest->type : -1;
            const int requested = second ? static_cast<const DigestMethod*>(second)->type : -1;
            if (restricted == requested) return 1;
            QueueRsaError(ReasonDigestNotAllowed);
            return 0;
        }
        keyContext->digest = static_cast<const DigestMethod*>(second);
        return 1;

    case LibreSsl3PkeyControlGetMessageDigest:
        if (!second) Reject("EVP_PKEY_CTX_ctrl get digest without an output");
        *static_cast<const DigestMethod**>(second) = keyContext->digest;
        return 1;

    case LibreSsl3PkeyControlRsaMaskDigest:
    case LibreSsl3PkeyControlGetRsaMaskDigest:
        if (keyContext->padding != LibreSsl3RsaPaddingPss && keyContext->padding != LibreSsl3RsaPaddingOaep) {
            QueueRsaError(ReasonInvalidMaskDigest);
            return -2;
        }
        if (type == LibreSsl3PkeyControlGetRsaMaskDigest) {
            if (!second) Reject("EVP_PKEY_CTX_ctrl get MGF1 digest without an output");
            *static_cast<const DigestMethod**>(second) = keyContext->maskDigest ? keyContext->maskDigest
                : keyContext->digest;
        } else {
            if (keyContext->minimumSaltLength != NoSaltLengthLimit) {
                const int restricted = keyContext->maskDigest ? keyContext->maskDigest->type : -1;
                const int requested = second ? static_cast<const DigestMethod*>(second)->type : -1;
                if (restricted == requested) return 1;
                QueueRsaError(ReasonInvalidMaskDigest);
                return 0;
            }
            keyContext->maskDigest = static_cast<const DigestMethod*>(second);
        }
        return 1;

    case LibreSsl3PkeyControlRsaOaepLabel:
        if (keyContext->padding != LibreSsl3RsaPaddingOaep) {
            QueueRsaError(ReasonInvalidPaddingMode);
            return -2;
        }
        if (keyContext->oaepLabel) free_nid_postfix(keyContext->oaepLabel);
        if (second && first > 0) {
            keyContext->oaepLabel = static_cast<unsigned char*>(second);
            keyContext->oaepLabelLength = static_cast<std::size_t>(first);
        } else {
            keyContext->oaepLabel = nullptr;
            keyContext->oaepLabelLength = 0;
        }
        return 1;

    case LibreSsl3PkeyControlGetRsaOaepLabel:
        if (keyContext->padding != LibreSsl3RsaPaddingOaep) {
            QueueRsaError(ReasonInvalidPaddingMode);
            return -2;
        }
        if (!second) Reject("EVP_PKEY_CTX_ctrl get OAEP label without an output");
        *static_cast<unsigned char**>(second) = keyContext->oaepLabel;
        return static_cast<int>(keyContext->oaepLabelLength);

    case LibreSsl3PkeyControlDigestInit:
    case LibreSsl3PkeyControlPkcs7Sign:
    case LibreSsl3PkeyControlCmsSign:
        return 1;

    case LibreSsl3PkeyControlPkcs7Encrypt:
    case LibreSsl3PkeyControlPkcs7Decrypt:
    case LibreSsl3PkeyControlCmsDecrypt:
    case LibreSsl3PkeyControlCmsEncrypt:
        if (method->keyType != LibreSsl3PkeyRsaPss) return 1;
        QueueRsaError(ReasonKeyTypeOperationNotSupported);
        return -2;

    case LibreSsl3PkeyControlPeerKey:
        QueueRsaError(ReasonKeyTypeOperationNotSupported);
        return -2;

    default:
        return -2;
    }
}

int APS5_VABI RsaKeySize(const LibreSsl3EvpPkey* key) {
    return LibreSsl3::RsaByteCount_nid_no_patch(static_cast<const LibreSsl3Rsa*>(key->key));
}

int APS5_VABI RsaKeyBits(const LibreSsl3EvpPkey* key) {
    return LibreSsl3::RsaBitCount_nid_no_patch(static_cast<const LibreSsl3Rsa*>(key->key));
}

int APS5_VABI RsaKeySecurityBits(const LibreSsl3EvpPkey* key) {
    return LibreSsl3::RsaSecurityBits_nid_no_patch(static_cast<const LibreSsl3Rsa*>(key->key));
}

int APS5_VABI RsaPublicKeyCompare(const LibreSsl3EvpPkey* first, const LibreSsl3EvpPkey* second) {
    return LibreSsl3::RsaPublicCompare_nid_no_patch(static_cast<const LibreSsl3Rsa*>(first->key),
        static_cast<const LibreSsl3Rsa*>(second->key));
}

void APS5_VABI RsaKeyFree(LibreSsl3EvpPkey* key) {
    LibreSsl3::FreeRsa_nid_no_patch(static_cast<LibreSsl3Rsa*>(key->key));
}

int APS5_VABI RsaKeyControl(LibreSsl3EvpPkey* key, int operation, long first, void* second) {
    (void) first;
    if (operation != LibreSsl3Asn1PkeyControlDefaultDigestNid) return -2;
    const auto* rsa = static_cast<const LibreSsl3Rsa*>(key->key);
    if (!rsa) NotImplemented_nid_no_patch("EVP_PKEY_asn1 method control without a native RSA key");
    if (rsa->pss) NotImplemented_nid_no_patch("EVP_PKEY_asn1 method control of a key with PSS restrictions");
    if (!second) Reject("EVP_PKEY_asn1 method control without a digest identifier");
    *static_cast<int*>(second) = DefaultDigestNid;
    return 1;
}

const LibreSsl3PkeyMethod RsaMethod {
    LibreSsl3PkeyRsa,
    LibreSsl3PkeyMethodFlagAutomaticArgumentLength,
    &RsaContextInitialize,
    &PkeyRsaContextCopy,
    &RsaContextClear,
    nullptr,
    nullptr,
    nullptr,
    &RsaSign,
    nullptr,
    &PkeyRsaVerify,
    nullptr,
    nullptr,
    nullptr,
    &RsaEncryption,
    &RsaDecryption,
    nullptr,
    nullptr,
    &PkeyRsaControl,
    nullptr,
    nullptr,
    nullptr,
};

const LibreSsl3PkeyMethod RsaPssMethod {
    LibreSsl3PkeyRsaPss,
    LibreSsl3PkeyMethodFlagAutomaticArgumentLength,
    &RsaContextInitialize,
    &PkeyRsaContextCopy,
    &RsaContextClear,
    nullptr,
    nullptr,
    &RsaPssInitialize,
    &RsaSign,
    &RsaPssInitialize,
    &PkeyRsaVerify,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &PkeyRsaControl,
    nullptr,
    nullptr,
    nullptr,
};

struct EcKeyContext {
    const DigestMethod* digest;
};

EcKeyContext* EnsureEcContextData(LibreSsl3PkeyContext* context) {
    if (context->data) return static_cast<EcKeyContext*>(context->data);
    auto* ecContext = static_cast<EcKeyContext*>(calloc_nid_postfix(1, sizeof(EcKeyContext)));
    if (!ecContext) {
        LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, AllocationFailure);
        return nullptr;
    }
    context->data = ecContext;
    return ecContext;
}

bool IsAllowedEcDigest(int type) {
    switch (type) {
    case Sha1Type:
    case EcdsaWithSha1Type:
    case Sha224Type:
    case Sha256Type:
    case Sha384Type:
    case Sha512Type:
    case Sha3_224Type:
    case Sha3_256Type:
    case Sha3_384Type:
    case Sha3_512Type:
        return true;
    default:
        return false;
    }
}

int APS5_VABI EcContextInitialize(LibreSsl3PkeyContext*) {
    return 1;
}

void APS5_VABI EcContextClear(LibreSsl3PkeyContext* context) {
    if (!context->data) return;
    free_nid_postfix(context->data);
    context->data = nullptr;
}

int APS5_VABI EcContextCopy(LibreSsl3PkeyContext* destination, LibreSsl3PkeyContext* source) {
    if (!source->data) {
        EcContextClear(destination);
        return 1;
    }
    auto* ecContext = EnsureEcContextData(destination);
    if (!ecContext) return 0;
    ecContext->digest = static_cast<const EcKeyContext*>(source->data)->digest;
    return 1;
}

int APS5_VABI EcVerify(LibreSsl3PkeyContext* context, const unsigned char* signature, std::size_t signatureLength,
    const unsigned char* content, std::size_t contentLength) {
    const auto* ecContext = static_cast<const EcKeyContext*>(context->data);
    const int type = ecContext && ecContext->digest ? ecContext->digest->type : Sha1Type;
    const auto* key = static_cast<const LibreSsl3EvpPkey*>(context->key);
    auto* ecKey = key ? static_cast<EcKey*>(key->key) : nullptr;
    if (!ecKey) NotImplemented_nid_no_patch("EVP_PKEY_CTX verify without a native EC key");
    if (signatureLength > static_cast<std::size_t>(std::numeric_limits<int>::max()) ||
        contentLength > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        Reject("EVP_PKEY_verify EC input length exceeds int range");
    }
    std::vector<unsigned char> signatureCopy;
    std::vector<unsigned char> contentCopy;
    CopyGuestBytes(signature, signatureLength, signatureCopy, "EVP_PKEY_verify unreadable EC signature");
    CopyGuestBytes(content, contentLength, contentCopy, "EVP_PKEY_verify unreadable EC digest");
    return ECDSA_verify_nid_postfix(type, contentCopy.empty() ? content : contentCopy.data(),
        static_cast<int>(contentLength), signatureCopy.empty() ? signature : signatureCopy.data(),
        static_cast<int>(signatureLength), ecKey);
}

int APS5_VABI EcControl(LibreSsl3PkeyContext* context, int command, int, void* second) {
    switch (command) {
    case LibreSsl3PkeyControlMessageDigest: {
        const auto* digest = static_cast<const DigestMethod*>(second);
        if (!digest) Reject("EVP_PKEY_CTX_ctrl set EC digest without a digest");
        const auto guestDigest = CopyIn(digest, "EVP_PKEY_CTX_ctrl");
        if (!IsAllowedEcDigest(guestDigest.type)) {
            LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, ReasonInvalidDigestType);
            return 0;
        }
        auto* ecContext = EnsureEcContextData(context);
        if (!ecContext) return 0;
        ecContext->digest = digest;
        return 1;
    }
    case LibreSsl3PkeyControlGetMessageDigest: {
        if (!second) Reject("EVP_PKEY_CTX_ctrl get digest without an output");
        const auto* ecContext = static_cast<const EcKeyContext*>(context->data);
        const DigestMethod* const value = ecContext ? ecContext->digest : nullptr;
        if (!CopyGuestOutPreservingErrno(static_cast<const DigestMethod**>(second), value))
            Reject("EVP_PKEY_CTX_ctrl get digest with an unwritable output");
        return 1;
    }
    case LibreSsl3PkeyControlPeerKey:
    case LibreSsl3PkeyControlDigestInit:
    case LibreSsl3PkeyControlPkcs7Sign:
    case LibreSsl3PkeyControlCmsSign:
        return 1;
    default:
        return -2;
    }
}

struct EcKeyFields {
    EcGroup* group = nullptr;
    EcPoint* publicKey = nullptr;
    EcPrivateKey* privateKey = nullptr;
};

EcKeyFields CopyEcKeyFields(const EcKey* source, const char* function) {
    EcKeyFields fields {};
    if (!CopyGuestInPreservingErrno(fields.group, &source->group) ||
        !CopyGuestInPreservingErrno(fields.publicKey, &source->publicKey) ||
        !CopyGuestInPreservingErrno(fields.privateKey, &source->privateKey)) {
        NotImplementedAt_nid_no_patch(function, __FILE__, __LINE__);
    }
    return fields;
}

int APS5_VABI EcDerive(LibreSsl3PkeyContext* context, unsigned char* output, std::size_t* outputLength) {
    const auto* key = static_cast<const LibreSsl3EvpPkey*>(context->key);
    const auto* peer = static_cast<const LibreSsl3EvpPkey*>(context->peerKey);
    if (!key || !peer) {
        LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, ReasonKeysNotSet);
        return 0;
    }
    const auto guestKey = CopyIn(key, "EVP_PKEY_derive");
    const auto guestPeer = CopyIn(peer, "EVP_PKEY_derive");
    auto* ecKey = static_cast<EcKey*>(guestKey.key);
    auto* peerEcKey = static_cast<EcKey*>(guestPeer.key);
    if (!ecKey || !peerEcKey) {
        LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, ReasonKeysNotSet);
        return 0;
    }
    const auto guestEcKey = CopyEcKeyFields(ecKey, "EVP_PKEY_derive");
    const auto guestPeerEcKey = CopyEcKeyFields(peerEcKey, "EVP_PKEY_derive");
    if (!guestEcKey.group || !guestPeerEcKey.group) {
        LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, ReasonKeysNotSet);
        return 0;
    }
    if (!output) {
        if (!outputLength) return 0;
        CheckedWrite lengthWrite;
        lengthWrite.OpenOrReject(outputLength, sizeof(*outputLength), "EVP_PKEY_derive with an unwritable output length");
        const int degree = EC_GROUP_get_degree_nid_postfix(guestEcKey.group);
        if (degree <= 0) return 0;
        const std::size_t fieldSize = static_cast<std::size_t>((degree + 7) / 8);
        lengthWrite.WriteOrReject(&fieldSize, "EVP_PKEY_derive with an unwritable output length");
        return 1;
    }
    if (!outputLength) return 0;
    std::size_t incomingLength = 0;
    if (!CopyGuestInPreservingErrno(incomingLength, outputLength))
        Reject("EVP_PKEY_derive with an unreadable output length");
    CheckedWrite lengthWrite;
    lengthWrite.OpenOrReject(outputLength, sizeof(*outputLength), "EVP_PKEY_derive with an unwritable output length");
    if (!guestPeerEcKey.publicKey) {
        LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, ReasonKeysNotSet);
        return 0;
    }
    if (!guestEcKey.privateKey) {
        LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, ReasonKeysNotSet);
        return 0;
    }
    const int degree = EC_GROUP_get_degree_nid_postfix(guestEcKey.group);
    if (degree <= 0) return 0;
    const auto fieldSize = static_cast<std::size_t>((degree + 7) / 8);
    std::vector<unsigned char> secret(fieldSize);
    struct SecretWipe {
        std::vector<unsigned char>& data;
        ~SecretWipe() noexcept { std::fill(data.begin(), data.end(), 0); }
    } secretWipe {secret};
    const int result = ECDH_compute_key_nid_postfix(secret.data(), fieldSize, guestPeerEcKey.publicKey, ecKey, nullptr);
    if (result <= 0) return 0;
    const auto copied = std::min(incomingLength, static_cast<std::size_t>(result));
    CheckedWrite outputWrite;
    if (copied > 0) outputWrite.OpenOrReject(output, copied, "EVP_PKEY_derive with an unwritable output buffer");
    if (copied > 0) outputWrite.WriteOrReject(secret.data(), "EVP_PKEY_derive with an unwritable output buffer");
    lengthWrite.WriteOrReject(&copied, "EVP_PKEY_derive with an unwritable output length");
    return 1;
}

const LibreSsl3PkeyMethod EcMethod {
    LibreSsl3PkeyEc,
    0,
    &EcContextInitialize,
    &EcContextCopy,
    &EcContextClear,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &EcVerify,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &EcContextInitialize,
    &EcDerive,
    &EcControl,
    nullptr,
    nullptr,
    nullptr,
};

const LibreSsl3PkeyAsn1Method RsaAsn1Method {
    &RsaAsn1Method,
    LibreSsl3PkeyRsa,
    Asn1MethodFlags,
    "RSA",
    "OpenSSL RSA method",
    nullptr,
    nullptr,
    &RsaPublicKeyCompare,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &RsaKeySize,
    &RsaKeyBits,
    &RsaKeySecurityBits,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &RsaKeyFree,
    &RsaKeyControl,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

const LibreSsl3PkeyAsn1Method RsaPssAsn1Method {
    &RsaPssAsn1Method,
    LibreSsl3PkeyRsaPss,
    Asn1MethodFlags,
    "RSA-PSS",
    "OpenSSL RSA-PSS method",
    nullptr,
    nullptr,
    &RsaPublicKeyCompare,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &RsaKeySize,
    &RsaKeyBits,
    &RsaKeySecurityBits,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &RsaKeyFree,
    &RsaKeyControl,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

int APS5_VABI HmacCompare_nid_no_patch(const LibreSsl3EvpPkey* first, const LibreSsl3EvpPkey* second) {
    const auto* firstOctets = static_cast<const Asn1String*>(first->key);
    const auto* secondOctets = static_cast<const Asn1String*>(second->key);
    return ASN1_OCTET_STRING_cmp_nid_postfix(firstOctets, secondOctets) == 0;
}

int APS5_VABI HmacSize_nid_no_patch(const LibreSsl3EvpPkey*) {
    return MaxDigestSize;
}

void APS5_VABI HmacFree_nid_no_patch(LibreSsl3EvpPkey* key) {
    ASN1_OCTET_STRING_free_nid_postfix(static_cast<Asn1String*>(key->key));
}

int APS5_VABI HmacKeyControl_nid_no_patch(LibreSsl3EvpPkey*, int operation, long, void* second) {
    if (operation != LibreSsl3Asn1PkeyControlDefaultDigestNid) return -2;
    *static_cast<int*>(second) = Sha1Type;
    return 1;
}

const LibreSsl3PkeyAsn1Method HmacAsn1Method {
    &HmacAsn1Method,
    LibreSsl3PkeyHmac,
    0,
    "HMAC",
    "OpenSSL HMAC method",
    nullptr,
    nullptr,
    &HmacCompare_nid_no_patch,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &HmacSize_nid_no_patch,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &HmacFree_nid_no_patch,
    &HmacKeyControl_nid_no_patch,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
};

int DigestInitialize(LibreSsl3::DigestContext* context, const DigestMethod* type) {
    LibreSsl3::DigestContext local = CopyIn(context, "EVP_DigestInit");
    const DigestMethod localType = CopyIn(type, "EVP_DigestInit");
    CheckedWrite contextWrite;
    contextWrite.OpenOrReject(context, sizeof(*context), "EVP_DigestInit with an unwritable digest context");
    local.flags &= ~DigestCleanedFlag;

    if (local.digest != type) {
        if (local.digest) {
            const DigestMethod oldDigest = CopyIn(local.digest, "EVP_DigestInit");
            if (oldDigest.contextSize && local.data && !(local.flags & DigestReuseFlag)) {
                if (oldDigest.contextSize > 0) {
                    const std::vector<unsigned char> zeros(static_cast<std::size_t>(oldDigest.contextSize), 0);
                    const ErrnoGuard savedErrno;
                    if (!GuestCopyOut_nid_no_patch(local.data, zeros.data(), zeros.size()))
                        Reject("EVP_DigestInit with unwritable digest data");
                }
                free_nid_postfix(local.data);
                local.data = nullptr;
            }
        }
        local.digest = type;
        if (!(local.flags & DigestNoInitFlag) && localType.contextSize) {
            local.update = localType.update;
            local.data = calloc_nid_postfix(1, static_cast<std::size_t>(localType.contextSize));
            if (!local.data) {
                EVP_PKEY_CTX_free_nid_postfix(static_cast<LibreSsl3PkeyContext*>(local.keyContext));
                local.keyContext = nullptr;
                contextWrite.WriteOrReject(&local, "EVP_DigestInit with an unwritable digest context");
                QueueEvpError(AllocationFailure);
                return 0;
            }
        }
    }
    contextWrite.WriteOrReject(&local, "EVP_DigestInit with an unwritable digest context");
    contextWrite.Close();
    if (local.keyContext) {
        const int r = EVP_PKEY_CTX_ctrl_nid_postfix(static_cast<LibreSsl3PkeyContext*>(local.keyContext), -1,
            LibreSsl3PkeyOperationTypeSignature, LibreSsl3PkeyControlDigestInit, 0, context);
        if (r <= 0 && r != -2)
            return 0;
    }
    if (local.flags & DigestNoInitFlag) return 1;
    return localType.init(context);
}

const DigestMethod* DefaultDigestForKey(LibreSsl3EvpPkey* pkey, const char* function) {
    if (!pkey) Reject(std::string(function) + " requires a key when digest is null");
    const auto guestKey = CopyIn(pkey, function);
    int nid = 0;
    if (guestKey.method) {
        const auto keyAsn1 = CopyIn(static_cast<const LibreSsl3PkeyAsn1Method*>(guestKey.method), function);
        if (!keyAsn1.keyControl ||
            keyAsn1.keyControl(pkey, LibreSsl3Asn1PkeyControlDefaultDigestNid, 0, &nid) <= 0) {
            QueueEvpError(ReasonNoDefaultDigest);
            return nullptr;
        }
    } else if (guestKey.type == LibreSsl3PkeyEc) {
        nid = Sha1Type;
    } else {
        QueueEvpError(ReasonNoDefaultDigest);
        return nullptr;
    }
    if (nid == Sha256Type) return reinterpret_cast<const DigestMethod*>(EVP_sha256_nid_postfix());
    if (nid == Sha1Type) return reinterpret_cast<const DigestMethod*>(EVP_sha1_nid_postfix());
    NotImplemented_nid_no_patch((std::string(function) + " default digest lookup for non-SHA1/SHA256").c_str());
}

int DoSigVerInitialize(LibreSsl3::DigestContext* ctx, LibreSsl3PkeyContext** pctx,
    const DigestMethod* type, LibreSsl3EvpPkey* pkey, bool verify) {
    const char* const function = verify ? "EVP_DigestVerifyInit" : "EVP_DigestSignInit";
    if (!ctx) Reject(std::string(function) + " requires a digest context");
    const auto guestCtx = CopyIn(ctx, function);
    if (type) (void) CopyIn(type, function);
    CheckedWrite ctxWrite;
    ctxWrite.OpenOrReject(ctx, sizeof(*ctx), std::string(function) + " with an unwritable digest context");
    CheckedWrite pctxWrite;
    if (pctx) pctxWrite.OpenOrReject(pctx, sizeof(*pctx), std::string(function) + " with an unwritable pctx output");

    struct CreatedContextGuard {
        LibreSsl3PkeyContext* created = nullptr;
        ~CreatedContextGuard() {
            if (created) EVP_PKEY_CTX_free_nid_postfix(created);
        }
    } createdGuard;

    LibreSsl3PkeyContext* keyContext = static_cast<LibreSsl3PkeyContext*>(guestCtx.keyContext);
    if (!keyContext) {
        if (verify && pkey) {
            const auto guestKey = CopyIn(pkey, function);
            if (IsLibreSslOnlyPkeyMethod(guestKey.type))
                NotImplemented_nid_no_patch("EVP_DigestVerifyInit for non-RSA/EC key type");
        }
        createdGuard.created = EVP_PKEY_CTX_new_nid_postfix(pkey, nullptr);
        keyContext = createdGuard.created;
    }
    if (!keyContext) return 0;

    const auto guestKeyContext = CopyIn(keyContext, function);
    const auto* method = MethodOf(&guestKeyContext);
    if (!method || FindNativePkeyMethod_nid_no_patch(method->keyType) != method)
        NotImplemented_nid_no_patch((std::string(function) + " with a foreign EVP_PKEY_CTX").c_str());

    const bool hasSigCtxCustom = (method->flags & LibreSsl3PkeyMethodFlagSignatureContextCustom) != 0;
    if (!hasSigCtxCustom && type == nullptr) {
        type = DefaultDigestForKey(pkey, function);
        if (!type) return 0;
    }

    if (verify) {
        if (method->digestVerification)
            NotImplemented_nid_no_patch("EVP_DigestVerifyInit with a digestverify method");
        if (EVP_PKEY_verify_init_nid_postfix(keyContext) <= 0) {
            if (createdGuard.created) {
                void* const rawKeyContext = keyContext;
                ctxWrite.WriteAtOrReject(offsetof(LibreSsl3::DigestContext, keyContext), &rawKeyContext,
                    sizeof(rawKeyContext), std::string(function) + " with an unwritable digest context");
                createdGuard.created = nullptr;
            }
            return 0;
        }
    } else if (method->signatureContextInitialize) {
        if (method->signatureContextInitialize(keyContext, ctx) <= 0) return 0;
        SetOperation(keyContext, LibreSsl3PkeyOperationSignContext, function);
    } else {
        if (method->digestSignature)
            NotImplemented_nid_no_patch("EVP_DigestSignInit with a digestsign method");
        if (EVP_PKEY_sign_init_nid_postfix(keyContext) <= 0) return 0;
    }

    if (EVP_PKEY_CTX_ctrl_nid_postfix(keyContext, -1, LibreSsl3PkeyOperationTypeSignature,
            LibreSsl3PkeyControlMessageDigest, 0,
            static_cast<void*>(const_cast<DigestMethod*>(type))) <= 0)
        return 0;

    if (createdGuard.created) {
        void* const rawKeyContext = keyContext;
        ctxWrite.WriteAtOrReject(offsetof(LibreSsl3::DigestContext, keyContext), &rawKeyContext, sizeof(rawKeyContext),
            std::string(function) + " with an unwritable digest context");
        createdGuard.created = nullptr;
    }
    if (pctx) {
        pctxWrite.WriteOrReject(&keyContext, std::string(function) + " with an unwritable pctx output");
        pctxWrite.Close();
    }
    ctxWrite.Close();

    if (!hasSigCtxCustom && !DigestInitialize(ctx, type)) return 0;
    return 1;
}

int DigestCopy(LibreSsl3::DigestContext* out, const LibreSsl3::DigestContext* in) {
    if (!in) {
        QueueEvpError(ReasonInputNotInitialized);
        return 0;
    }
    const auto guestIn = CopyIn(in, "EVP_MD_CTX_copy_ex");
    if (!guestIn.digest) {
        QueueEvpError(ReasonInputNotInitialized);
        return 0;
    }
    const auto inDigest = CopyIn(guestIn.digest, "EVP_MD_CTX_copy_ex");

    unsigned char* tmp_buf;
    if (out->digest == guestIn.digest) {
        tmp_buf = static_cast<unsigned char*>(out->data);
        out->flags |= DigestReuseFlag;
    } else {
        tmp_buf = nullptr;
    }

    if (out->digest && out->digest->cleanup && !(out->flags & DigestCleanedFlag))
        out->digest->cleanup(out);
    if (out->digest && out->digest->contextSize && out->data && !(out->flags & DigestReuseFlag)) {
        if (out->digest->contextSize > 0) {
            for (int i = 0; i < out->digest->contextSize; ++i)
                static_cast<volatile unsigned char*>(out->data)[i] = 0;
        }
        free_nid_postfix(out->data);
    }

    *out = guestIn;
    out->data = nullptr;
    out->keyContext = nullptr;
    out->flags &= ~DigestKeepKeyContextFlag;

    if (guestIn.data && inDigest.contextSize) {
        const auto contextBytes = static_cast<std::size_t>(inDigest.contextSize);
        if (!ValidSpan(guestIn.data, contextBytes)) Reject("EVP_MD_CTX_copy_ex unreadable digest data");
        bool readable = false;
        {
            const ErrnoGuard savedErrno;
            GuestArena::GuestArenaPrepareHostRead_nid_no_patch(guestIn.data, contextBytes);
            readable = GuestReadable_nid_no_patch(guestIn.data, contextBytes);
        }
        if (!readable) Reject("EVP_MD_CTX_copy_ex unreadable digest data");
        if (tmp_buf) {
            out->data = tmp_buf;
        } else {
            out->data = calloc_nid_postfix(1, contextBytes);
            if (!out->data) {
                QueueEvpError(AllocationFailure);
                return 0;
            }
        }
        const ErrnoGuard savedErrno;
        if (!GuestCopyInUnsynced_nid_no_patch(out->data, guestIn.data, contextBytes)) {
            if (!tmp_buf) {
                free_nid_postfix(out->data);
                out->data = nullptr;
            }
            Reject("EVP_MD_CTX_copy_ex unreadable digest data");
        }
    }

    out->update = guestIn.update;

    if (inDigest.copy) {
        return inDigest.copy(out, &guestIn);
    }

    return 1;
}

int DigestFinal(LibreSsl3::DigestContext* ctx, unsigned char* md, unsigned int* mdlen) {
    if (!ctx->digest) return 0;
    if (!ctx->digest->finalize) return 0;
    const int ret = ctx->digest->finalize(ctx, md);
    if (mdlen) *mdlen = ctx->digest->digestSize;
    if (ctx->digest->cleanup) {
        ctx->digest->cleanup(ctx);
        ctx->flags |= DigestCleanedFlag;
    }
    if (ctx->data && ctx->digest->contextSize) {
        for (int i = 0; i < ctx->digest->contextSize; ++i)
            static_cast<volatile unsigned char*>(ctx->data)[i] = 0;
    }
    return ret;
}

int FinalizeDigestCopy(LibreSsl3::DigestContext* ctx, unsigned char* digest, unsigned int& digestLength,
    int copyFailureReturn) {
    LibreSsl3::DigestContext copy = {};
    if (!DigestCopy(&copy, ctx)) {
        if (copy.data) free_nid_postfix(copy.data);
        return copyFailureReturn;
    }
    const int finalized = DigestFinal(&copy, digest, &digestLength);
    if (copy.data) free_nid_postfix(copy.data);
    return finalized;
}

struct HmacKeyContext {
    const DigestMethod* digest;
    Asn1String key;
    HmacContext hmac;
};

HmacKeyContext* HmacStateOf(const LibreSsl3PkeyContext* context) {
    return static_cast<HmacKeyContext*>(context->data);
}

void SetHmacFlags(HmacContext& hmac, std::uint64_t flags) {
    const auto widened = static_cast<std::uint64_t>(static_cast<std::int64_t>(static_cast<std::int32_t>(flags)));
    hmac.innerContext.flags |= widened;
    hmac.outerContext.flags |= widened;
    hmac.mdContext.flags |= widened;
}

bool CopyHmacDigest(EvpMdContext& destination, const EvpMdContext& source) {
    destination = EvpMdContext{};
    return DigestCopy(reinterpret_cast<LibreSsl3::DigestContext*>(&destination),
        reinterpret_cast<const LibreSsl3::DigestContext*>(&source)) > 0;
}

void WriteSignatureLength(std::size_t* signatureLength, std::size_t value) {
    if (!signatureLength || !CopyGuestOutPreservingErrno(signatureLength, value))
        GuestFault_nid_no_patch("EVP_DigestSignFinal");
}

int APS5_VABI HmacInitialize(LibreSsl3PkeyContext* context) {
    auto* state = static_cast<HmacKeyContext*>(calloc_nid_postfix(1, sizeof(HmacKeyContext)));
    if (!state) return 0;
    state->key.type = Asn1OctetStringType;
    HMAC_CTX_init_nid_postfix(&state->hmac);
    context->data = state;
    context->generationInformationCount = 0;
    return 1;
}

int APS5_VABI HmacCopy(LibreSsl3PkeyContext* destination, LibreSsl3PkeyContext* source) {
    if (!HmacInitialize(destination)) return 0;
    const auto* from = HmacStateOf(source);
    auto* to = HmacStateOf(destination);
    to->digest = from->digest;
    HMAC_CTX_init_nid_postfix(&to->hmac);
    if (!CopyHmacDigest(to->hmac.innerContext, from->hmac.innerContext) ||
        !CopyHmacDigest(to->hmac.outerContext, from->hmac.outerContext) ||
        !CopyHmacDigest(to->hmac.mdContext, from->hmac.mdContext))
        return 0;
    std::memcpy(to->hmac.key, from->hmac.key, sizeof(to->hmac.key));
    to->hmac.keyLength = from->hmac.keyLength;
    to->hmac.md = from->hmac.md;
    if (from->key.data && !ASN1_STRING_set_nid_postfix(&to->key, from->key.data, from->key.length)) return 0;
    return 1;
}

void APS5_VABI HmacClear(LibreSsl3PkeyContext* context) {
    auto* state = HmacStateOf(context);
    if (!state) return;
    HMAC_CTX_cleanup_nid_postfix(&state->hmac);
    if (state->key.data) {
        for (std::int32_t index = 0; index < state->key.length; ++index)
            static_cast<volatile unsigned char*>(state->key.data)[index] = 0;
        free_nid_postfix(state->key.data);
    }
    free_nid_postfix(state);
    context->data = nullptr;
}

int APS5_VABI HmacUpdate(LibreSsl3::DigestContext* digestContext, const void* data, std::size_t count) {
    const auto local = CopyIn(digestContext, "EVP_DigestUpdate");
    if (!local.keyContext) GuestFault_nid_no_patch("EVP_DigestUpdate");
    const auto keyContext = CopyIn(static_cast<const LibreSsl3PkeyContext*>(local.keyContext), "EVP_DigestUpdate");
    auto* state = static_cast<HmacKeyContext*>(keyContext.data);
    if (!state) GuestFault_nid_no_patch("EVP_DigestUpdate");
    return HMAC_Update_nid_postfix(&state->hmac, static_cast<const unsigned char*>(data), count) ? 1 : 0;
}

int APS5_VABI HmacSignatureContextInitialize(LibreSsl3PkeyContext* context, LibreSsl3::DigestContext* digestContext) {
    auto* state = HmacStateOf(context);
    const auto local = CopyIn(digestContext, "EVP_DigestSignInit");
    SetHmacFlags(state->hmac, local.flags & ~DigestNoInitFlag);
    const std::uint64_t flags = local.flags | DigestNoInitFlag;
    int (APS5_VABI* const update)(LibreSsl3::DigestContext*, const void*, std::size_t) = &HmacUpdate;
    if (!CopyGuestOutPreservingErrno(&digestContext->flags, flags) ||
        !CopyGuestOutPreservingErrno(&digestContext->update, update))
        NotImplementedAt_nid_no_patch("EVP_DigestSignInit", __FILE__, __LINE__);
    return 1;
}

int APS5_VABI HmacSignatureContext(LibreSsl3PkeyContext* context, unsigned char* signature, std::size_t* signatureLength,
    LibreSsl3::DigestContext* digestContext) {
    auto* state = HmacStateOf(context);
    const auto local = CopyIn(digestContext, "EVP_DigestSignFinal");
    if (!local.digest) {
        QueueEvpError(ReasonMessageDigestIsNull);
        return 0;
    }
    const int size = CopyIn(local.digest, "EVP_DigestSignFinal").digestSize;
    if (size < 0) return 0;
    WriteSignatureLength(signatureLength, static_cast<std::size_t>(size));
    if (!signature) return 1;
    std::uint32_t length = 0;
    if (!HMAC_Final_nid_postfix(&state->hmac, signature, &length)) return 0;
    WriteSignatureLength(signatureLength, length);
    return 1;
}

int APS5_VABI HmacControl(LibreSsl3PkeyContext* context, int type, int first, void* second) {
    auto* state = HmacStateOf(context);
    switch (type) {
    case LibreSsl3PkeyControlSetMacKey:
        if ((!second && first > 0) || first < -1) return 0;
        return ASN1_STRING_set_nid_postfix(&state->key, second, first) ? 1 : 0;
    case LibreSsl3PkeyControlMessageDigest:
        state->digest = static_cast<const DigestMethod*>(second);
        return 1;
    case LibreSsl3PkeyControlDigestInit: {
        if (!context->key) GuestFault_nid_no_patch("EVP_DigestInit_ex");
        const auto key = CopyIn(static_cast<const LibreSsl3EvpPkey*>(context->key), "EVP_DigestInit_ex");
        if (!key.key) GuestFault_nid_no_patch("EVP_DigestInit_ex");
        const auto octets = CopyIn(static_cast<const Asn1String*>(key.key), "EVP_DigestInit_ex");
        return HMAC_Init_ex_nid_postfix(&state->hmac, octets.data, octets.length,
            reinterpret_cast<const EvpMd*>(state->digest), nullptr) ? 1 : 0;
    }
    default:
        return -2;
    }
}

const LibreSsl3PkeyMethod HmacMethod {
    LibreSsl3PkeyHmac,
    0,
    &HmacInitialize,
    &HmacCopy,
    &HmacClear,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &HmacSignatureContextInitialize,
    &HmacSignatureContext,
    nullptr,
    nullptr,
    nullptr,
    nullptr,
    &HmacControl,
    nullptr,
    nullptr,
    nullptr,
};

LibreSsl3PkeyContext* DuplicatePkeyContext(const LibreSsl3PkeyContext* source) {
    const auto* method = MethodOf(source);
    if (!method || !method->copy) return nullptr;
    auto* duplicate = static_cast<LibreSsl3PkeyContext*>(calloc_nid_postfix(1, sizeof(LibreSsl3PkeyContext)));
    if (!duplicate) {
        QueueEvpError(AllocationFailure);
        return nullptr;
    }
    duplicate->method = method;
    if ((duplicate->key = source->key) != nullptr)
        EVP_PKEY_up_ref_nid_postfix(static_cast<LibreSsl3EvpPkey*>(duplicate->key));
    if ((duplicate->peerKey = source->peerKey) != nullptr)
        EVP_PKEY_up_ref_nid_postfix(static_cast<LibreSsl3EvpPkey*>(duplicate->peerKey));
    duplicate->operation = source->operation;
    if (method->copy(duplicate, const_cast<LibreSsl3PkeyContext*>(source)) <= 0) {
        EVP_PKEY_CTX_free_nid_postfix(duplicate);
        return nullptr;
    }
    return duplicate;
}

int SignContextFinal(LibreSsl3::DigestContext* ctx, LibreSsl3PkeyContext* pctx, unsigned char* sigret,
    std::size_t* siglen) {
    struct CopyGuard {
        LibreSsl3::DigestContext context {};
        ~CopyGuard() {
            if (context.data) free_nid_postfix(context.data);
        }
    } copy;
    if (!DigestCopy(&copy.context, ctx)) return 0;
    struct DuplicateGuard {
        LibreSsl3PkeyContext* context;
        ~DuplicateGuard() {
            EVP_PKEY_CTX_free_nid_postfix(context);
        }
    } duplicate {DuplicatePkeyContext(pctx)};
    if (!duplicate.context) return 0;
    copy.context.keyContext = duplicate.context;
    return MethodOf(duplicate.context)->signatureContext(duplicate.context, sigret, siglen, &copy.context) > 0 ? 1 : 0;
}

} // namespace

const LibreSsl3PkeyMethod* FindNativePkeyMethod_nid_no_patch(std::int32_t keyType) {
    if (keyType == LibreSsl3PkeyRsa) return &RsaMethod;
    if (keyType == LibreSsl3PkeyRsaPss) return &RsaPssMethod;
    if (keyType == LibreSsl3PkeyEc) return &EcMethod;
    if (keyType == LibreSsl3PkeyHkdf) return HkdfPkeyMethod_nid_no_patch();
    if (keyType == LibreSsl3PkeyTls1Prf) return Tls1PrfPkeyMethod_nid_no_patch();
    if (keyType == LibreSsl3PkeyHmac) return &HmacMethod;
    return nullptr;
}

const LibreSsl3PkeyAsn1Method* FindNativePkeyAsn1Method_nid_no_patch(std::int32_t keyType) {
    if (keyType == LibreSsl3PkeyRsa) return &RsaAsn1Method;
    if (keyType == LibreSsl3PkeyRsaPss) return &RsaPssAsn1Method;
    if (keyType == LibreSsl3PkeyHmac) return &HmacAsn1Method;
    return nullptr;
}

bool IsNativePkeyMethod_nid_no_patch(const void* method) {
    return method == &RsaAsn1Method || method == &RsaPssAsn1Method || method == &HmacAsn1Method;
}

namespace {

constexpr std::int32_t PkeyCmac = 894;
constexpr std::int32_t PkeyDh = 28;
constexpr std::int32_t PkeyDsa = 116;
constexpr std::int32_t PkeyEd25519 = 952;
constexpr std::int32_t PkeyX25519 = 950;

bool IsLibreSslOnlyPkeyMethod(int keyType) {
    for (const auto supported : {PkeyCmac, PkeyDh, PkeyDsa, PkeyEd25519, PkeyX25519}) {
        if (keyType == supported) return true;
    }
    return false;
}

LibreSsl3PkeyContext* NewPkeyContext(LibreSsl3EvpPkey* key, const LibreSsl3PkeyMethod* method) {
    auto* context = static_cast<LibreSsl3PkeyContext*>(calloc_nid_postfix(1, sizeof(LibreSsl3PkeyContext)));
    if (!context) {
        QueueEvpError(AllocationFailure);
        return nullptr;
    }
    context->method = method;
    context->operation = LibreSsl3PkeyOperationUndefined;
    if ((context->key = key) != nullptr) EVP_PKEY_up_ref_nid_postfix(key);
    if (method->initialize != nullptr && method->initialize(context) <= 0) {
        EVP_PKEY_CTX_free_nid_postfix(context);
        return nullptr;
    }
    return context;
}

} // namespace

extern "C" {

LibreSsl3PkeyContext* APS5_VABI EVP_PKEY_CTX_new_nid_postfix(LibreSsl3EvpPkey* key, void* engine) {
    (void) engine;
    if (!key) return nullptr;
    const auto guestKey = CopyIn(key, __func__);
    if (!guestKey.method && guestKey.type != LibreSsl3PkeyEc) return nullptr;
    const LibreSsl3PkeyMethod* method = nullptr;
    if (guestKey.type == LibreSsl3PkeyEc) {
        method = &EcMethod;
    } else {
        const auto asn1Method = CopyIn(static_cast<const LibreSsl3PkeyAsn1Method*>(guestKey.method), __func__);
        method = FindNativePkeyMethod_nid_no_patch(asn1Method.keyType);
    }
    if (!method) {
        QueueEvpError(ReasonUnsupportedAlgorithm);
        return nullptr;
    }
    return NewPkeyContext(key, method);
}

LibreSsl3PkeyContext* APS5_VABI EVP_PKEY_CTX_new_id_nid_postfix(int keyType, void* engine) {
    (void) engine;
    if (keyType == -1) return nullptr;
    const auto* method = FindNativePkeyMethod_nid_no_patch(keyType);
    if (!method) {
        if (IsLibreSslOnlyPkeyMethod(keyType)) NotImplemented_nid_no_patch(__func__);
        QueueEvpError(ReasonUnsupportedAlgorithm);
        return nullptr;
    }
    return NewPkeyContext(nullptr, method);
}

int APS5_VABI EVP_PKEY_derive_init_nid_postfix(LibreSsl3PkeyContext* context) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || !method->derivation) {
        QueueEvpError(ReasonOperationNotSupported);
        return -2;
    }
    SetOperation(context, LibreSsl3PkeyOperationDerive, __func__);
    if (!method->derivationInitialize) return 1;
    const int result = method->derivationInitialize(context);
    if (result <= 0) SetOperation(context, LibreSsl3PkeyOperationUndefined, __func__);
    return result;
}

int APS5_VABI EVP_PKEY_derive_set_peer_nid_postfix(LibreSsl3PkeyContext* context, LibreSsl3EvpPkey* peer) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || (!method->derivation && !method->encryption && !method->decryption) ||
        !method->control) {
        QueueEvpError(ReasonOperationNotSupported);
        return -2;
    }
    if (guest.operation != LibreSsl3PkeyOperationDerive &&
        guest.operation != LibreSsl3PkeyOperationEncrypt && guest.operation != LibreSsl3PkeyOperationDecrypt) {
        QueueEvpError(ReasonOperationNotInitialized);
        return -1;
    }
    int result = method->control(context, LibreSsl3PkeyControlPeerKey, 0, peer);
    if (result <= 0) return result;
    const auto current = CopyIn(context, __func__);
    if (!current.key) {
        QueueEvpError(ReasonNoKeySet);
        return -1;
    }
    const auto own = peer ? CopyIn(static_cast<const LibreSsl3EvpPkey*>(current.key), __func__) : LibreSsl3EvpPkey{};
    const auto guestPeer = peer ? CopyIn(peer, __func__) : LibreSsl3EvpPkey{};
    if (!peer || own.type != guestPeer.type) {
        QueueEvpError(ReasonDifferentKeyTypes);
        return -1;
    }
    if (guestPeer.type == LibreSsl3PkeyEc) {
        const auto* ownKey = static_cast<const EcKey*>(own.key);
        const auto* peerKey = static_cast<const EcKey*>(guestPeer.key);
        if (ownKey && peerKey) {
            const auto guestOwnEc = CopyEcKeyFields(ownKey, __func__);
            const auto guestPeerEc = CopyEcKeyFields(peerKey, __func__);
            if (guestOwnEc.group && guestPeerEc.group) {
                const auto guestOwnCurve = CopyIn(&guestOwnEc.group->curve, __func__);
                const auto guestPeerCurve = CopyIn(&guestPeerEc.group->curve, __func__);
                const bool named = guestOwnCurve.nid != 0 && guestPeerCurve.nid != 0;
                if (named ? guestOwnCurve.nid != guestPeerCurve.nid : EC_GROUP_cmp_nid_postfix(guestOwnEc.group, guestPeerEc.group, nullptr) != 0) {
                    QueueEvpError(ReasonDifferentParameters);
                    return -1;
                }
            }
        }
    }
    CheckedWrite peerWrite;
    peerWrite.OpenOrReject(reinterpret_cast<std::byte*>(context) + offsetof(LibreSsl3PkeyContext, peerKey),
        sizeof(void*), "EVP_PKEY_derive_set_peer with an unwritable key context");
    EVP_PKEY_up_ref_nid_postfix(peer);
    struct PeerRefGuard {
        LibreSsl3EvpPkey* key;
        ~PeerRefGuard() {
            if (key) EVP_PKEY_free_nid_disambig1_nid_postfix(key);
        }
    } peerRefGuard {peer};
    void* const peerValue = peer;
    peerWrite.WriteOrReject(&peerValue, "EVP_PKEY_derive_set_peer with an unwritable key context");
    peerRefGuard.key = nullptr;
    peerWrite.Close();
    EVP_PKEY_free_nid_disambig1_nid_postfix(static_cast<LibreSsl3EvpPkey*>(current.peerKey));
    return 1;
}

int APS5_VABI EVP_PKEY_derive_nid_postfix(LibreSsl3PkeyContext* context, unsigned char* key,
    std::size_t* keyLength) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || !method->derivation) {
        QueueEvpError(ReasonOperationNotSupported);
        return -2;
    }
    if (guest.operation != LibreSsl3PkeyOperationDerive) {
        QueueEvpError(ReasonOperationNotInitialized);
        return -1;
    }
    return method->derivation(context, key, keyLength);
}

void APS5_VABI EVP_PKEY_CTX_free_nid_postfix(LibreSsl3PkeyContext* context) {
    if (!context) return;
    const auto guest = CopyIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (method != nullptr && method->clear != nullptr) method->clear(context);
    const auto cleared = CopyIn(context, __func__);
    EVP_PKEY_free_nid_disambig1_nid_postfix(static_cast<LibreSsl3EvpPkey*>(cleared.key));
    EVP_PKEY_free_nid_disambig1_nid_postfix(static_cast<LibreSsl3EvpPkey*>(cleared.peerKey));
    free_nid_postfix(context);
}

int APS5_VABI EVP_MD_CTX_cleanup_nid_no_patch(void* rawContext) {
    if (!rawContext) return EVP_MD_CTX_cleanup_nid_postfix(nullptr);
    auto* context = static_cast<EvpMdContext*>(rawContext);
    EvpMdContext local{};
    if (!GuestCopyIn_nid_no_patch(&local, context, sizeof(local)) || !local.pkeyContext)
        return EVP_MD_CTX_cleanup_nid_postfix(context);
    void* native = local.pkeyContext;
    const auto* method = static_cast<const LibreSsl3PkeyMethod*>(
        static_cast<const LibreSsl3PkeyContext*>(native)->method);
    if (!method || FindNativePkeyMethod_nid_no_patch(method->keyType) != method)
        return EVP_MD_CTX_cleanup_nid_postfix(context);
    void* const nullContext = nullptr;
    const std::uintptr_t field = reinterpret_cast<std::uintptr_t>(context) + offsetof(EvpMdContext, pkeyContext);
    if (!GuestCopyOut_nid_no_patch(reinterpret_cast<void*>(field), &nullContext, sizeof(nullContext))) {
        EVP_PKEY_CTX_free_nid_postfix(static_cast<LibreSsl3PkeyContext*>(native));
        return EVP_MD_CTX_cleanup_nid_postfix(context);
    }
    try {
        const int result = EVP_MD_CTX_cleanup_nid_postfix(context);
        EVP_PKEY_CTX_free_nid_postfix(static_cast<LibreSsl3PkeyContext*>(native));
        return result;
    } catch (...) {
        EVP_PKEY_CTX_free_nid_postfix(static_cast<LibreSsl3PkeyContext*>(native));
        throw;
    }
}

int APS5_VABI EVP_PKEY_CTX_ctrl_nid_postfix(LibreSsl3PkeyContext* context, int keyType, int operationType, int command,
    int first, void* second) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || !method->control) {
        QueueEvpError(ReasonCommandNotSupported);
        return -2;
    }
    if (keyType != -1 && method->keyType != keyType) return -1;
    if (guest.operation == LibreSsl3PkeyOperationUndefined) {
        QueueEvpError(ReasonNoOperationSet);
        return -1;
    }
    if (operationType != -1 && (guest.operation & operationType) == 0) {
        QueueEvpError(ReasonInvalidOperation);
        return -1;
    }
    const int result = method->control(context, command, first, second);
    if (result == -2) QueueEvpError(ReasonCommandNotSupported);
    return result;
}

int APS5_VABI EVP_PKEY_encrypt_init_nid_postfix(LibreSsl3PkeyContext* context) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || !method->encryption) {
        QueueEvpError(ReasonOperationNotSupported);
        return -2;
    }
    SetOperation(context, LibreSsl3PkeyOperationEncrypt, __func__);
    return 1;
}

int APS5_VABI EVP_PKEY_encrypt_nid_postfix(LibreSsl3PkeyContext* context, unsigned char* output,
    std::size_t* outputLength, const unsigned char* input, std::size_t inputLength) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || !method->encryption) {
        QueueEvpError(ReasonOperationNotSupported);
        return -2;
    }
    if (guest.operation != LibreSsl3PkeyOperationEncrypt) {
        QueueEvpError(ReasonOperationNotInitialized);
        return -1;
    }
    return WithOutputLength(outputLength, "EVP_PKEY_encrypt", [&](std::size_t& length) {
        if (const auto result = CheckAutomaticLength(context, method, output, length)) return *result;
        return method->encryption(context, output, &length, input, inputLength);
    });
}

int APS5_VABI EVP_PKEY_decrypt_init_nid_postfix(LibreSsl3PkeyContext* context) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || !method->decryption) {
        QueueEvpError(ReasonOperationNotSupported);
        return -2;
    }
    SetOperation(context, LibreSsl3PkeyOperationDecrypt, __func__);
    return 1;
}

int APS5_VABI EVP_PKEY_decrypt_nid_postfix(LibreSsl3PkeyContext* context, unsigned char* output,
    std::size_t* outputLength, const unsigned char* input, std::size_t inputLength) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || !method->decryption) {
        QueueEvpError(ReasonOperationNotSupported);
        return -2;
    }
    if (guest.operation != LibreSsl3PkeyOperationDecrypt) {
        QueueEvpError(ReasonOperationNotInitialized);
        return -1;
    }
    return WithOutputLength(outputLength, "EVP_PKEY_decrypt", [&](std::size_t& length) {
        if (const auto result = CheckAutomaticLength(context, method, output, length)) return *result;
        return method->decryption(context, output, &length, input, inputLength);
    });
}

int APS5_VABI EVP_PKEY_sign_init_nid_postfix(LibreSsl3PkeyContext* context) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || !method->signature) {
        QueueEvpError(ReasonOperationNotSupported);
        return -2;
    }
    SetOperation(context, LibreSsl3PkeyOperationSign, __func__);
    if (!method->signatureInitialize) return 1;
    const int ret = method->signatureInitialize(context);
    if (ret <= 0) SetOperation(context, LibreSsl3PkeyOperationUndefined, __func__);
    return ret;
}

int APS5_VABI EVP_PKEY_sign_nid_postfix(LibreSsl3PkeyContext* context, unsigned char* signature,
    std::size_t* signatureLength, const unsigned char* content, std::size_t contentLength) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || !method->signature) {
        QueueEvpError(ReasonOperationNotSupported);
        return -2;
    }
    if (guest.operation != LibreSsl3PkeyOperationSign) {
        QueueEvpError(ReasonOperationNotInitialized);
        return -1;
    }
    return WithOutputLength(signatureLength, "EVP_PKEY_sign", [&](std::size_t& length) {
        if (const auto result = CheckAutomaticLength(context, method, signature, length)) return *result;
        return method->signature(context, signature, &length, content, contentLength);
    });
}

int APS5_VABI EVP_PKEY_verify_init_nid_postfix(LibreSsl3PkeyContext* context) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || !method->verification) {
        QueueEvpError(ReasonOperationNotSupported);
        return -2;
    }
    SetOperation(context, LibreSsl3PkeyOperationVerify, __func__);
    if (!method->verificationInitialize) return 1;
    const int ret = method->verificationInitialize(context);
    if (ret <= 0) SetOperation(context, LibreSsl3PkeyOperationUndefined, __func__);
    return ret;
}

int APS5_VABI EVP_PKEY_verify_nid_postfix(LibreSsl3PkeyContext* context, const unsigned char* signature,
    std::size_t signatureLength, const unsigned char* content, std::size_t contentLength) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (!context || !method || !method->verification) {
        QueueEvpError(ReasonOperationNotSupported);
        return -2;
    }
    if (guest.operation != LibreSsl3PkeyOperationVerify) {
        QueueEvpError(ReasonOperationNotInitialized);
        return -1;
    }
    return method->verification(context, signature, signatureLength, content, contentLength);
}

int APS5_VABI RSA_pkey_ctx_ctrl_nid_postfix(LibreSsl3PkeyContext* context, int operationType, int command,
    int first, void* second) {
    const auto guest = ContextIn(context, __func__);
    const auto* method = MethodOf(&guest);
    if (context != nullptr && method != nullptr &&
        method->keyType != LibreSsl3PkeyRsa && method->keyType != LibreSsl3PkeyRsaPss)
        return -1;
    return EVP_PKEY_CTX_ctrl_nid_postfix(context, -1, operationType, command, first, second);
}

int APS5_VABI EVP_DigestSignInit_nid_postfix(LibreSsl3::DigestContext* ctx,
    LibreSsl3PkeyContext** pctx, const LibreSsl3::DigestMethod* type, void* engine,
    LibreSsl3EvpPkey* pkey) {
    (void) engine;
    return DoSigVerInitialize(ctx, pctx, type, pkey, false);
}

int APS5_VABI EVP_DigestSignFinal_nid_postfix(LibreSsl3::DigestContext* ctx,
    unsigned char* sigret, std::size_t* siglen) {
    const auto guest = CopyIn(ctx, __func__);
    auto* pctx = static_cast<LibreSsl3PkeyContext*>(guest.keyContext);
    if (!pctx) GuestFault_nid_no_patch(__func__);
    const auto keyContext = CopyIn(pctx, __func__);
    const auto* method = MethodOf(&keyContext);
    if (method->flags & LibreSsl3PkeyMethodFlagSignatureContextCustom)
        NotImplemented_nid_no_patch("EVP_DigestSignFinal with a custom signature context");
    if (method->signatureContext) {
        if (FindNativePkeyMethod_nid_no_patch(method->keyType) != method)
            NotImplemented_nid_no_patch("EVP_DigestSignFinal with a foreign EVP_PKEY_CTX");
        if (!sigret) return method->signatureContext(pctx, nullptr, siglen, ctx) > 0 ? 1 : 0;
        return SignContextFinal(ctx, pctx, sigret, siglen);
    }
    if (!guest.digest) {
        QueueEvpError(ReasonInputNotInitialized);
        return 0;
    }
    const auto guestDigest = CopyIn(guest.digest, __func__);
    if (sigret == nullptr) {
        const auto size = guestDigest.digestSize;
        if (size < 0) return 0;
        return EVP_PKEY_sign_nid_postfix(pctx, nullptr, siglen, nullptr, static_cast<std::size_t>(size)) > 0;
    }
    unsigned char digest[LibreSsl3MaximumDigestSize] {};
    unsigned int digestLength = 0;
    auto result = 0;
    if (FinalizeDigestCopy(ctx, digest, digestLength, 0) > 0)
        result = EVP_PKEY_sign_nid_postfix(pctx, sigret, siglen, digest, digestLength) > 0;
    for (unsigned int i = 0; i < digestLength; ++i) digest[i] = 0;
    return result;
}

int APS5_VABI EVP_DigestVerifyInit_nid_disambig1_nid_postfix(LibreSsl3::DigestContext* ctx,
    LibreSsl3PkeyContext** pctx, const LibreSsl3::DigestMethod* type, void* engine,
    LibreSsl3EvpPkey* pkey) {
    (void) engine;
    return DoSigVerInitialize(ctx, pctx, type, pkey, true);
}

int APS5_VABI EVP_DigestVerifyFinal_nid_disambig1_nid_postfix(LibreSsl3::DigestContext* ctx,
    const unsigned char* sig, std::size_t siglen) {
    if (!ctx) Reject("EVP_DigestVerifyFinal requires a digest context");
    const auto guest = CopyIn(ctx, __func__);
    auto* pctx = static_cast<LibreSsl3PkeyContext*>(guest.keyContext);
    if (!pctx) NotImplemented_nid_no_patch("EVP_DigestVerifyFinal without an EVP_PKEY_CTX");
    const auto keyContext = CopyIn(pctx, __func__);
    const auto* method = MethodOf(&keyContext);
    if (!method || FindNativePkeyMethod_nid_no_patch(method->keyType) != method)
        NotImplemented_nid_no_patch("EVP_DigestVerifyFinal with a foreign EVP_PKEY_CTX");
    if (method->flags & LibreSsl3PkeyMethodFlagSignatureContextCustom)
        NotImplemented_nid_no_patch("EVP_DigestVerifyFinal with a custom signature context");
    if (method->digestVerification)
        NotImplemented_nid_no_patch("EVP_DigestVerifyFinal with a digestverify method");
    unsigned char digest[LibreSsl3MaximumDigestSize] {};
    unsigned int digestLength = 0;
    const int status = FinalizeDigestCopy(ctx, digest, digestLength, -1);
    int result = status;
    if (status > 0)
        result = EVP_PKEY_verify_nid_postfix(pctx, sig, siglen, digest, digestLength);
    for (unsigned int i = 0; i < digestLength; ++i) digest[i] = 0;
    return result;
}

int APS5_VABI EVP_SignFinal_nid_postfix(LibreSsl3::DigestContext* ctx, unsigned char* sigret,
    unsigned int* siglen, LibreSsl3EvpPkey* pkey) {
    unsigned char digest[LibreSsl3MaximumDigestSize];
    unsigned int digestLength = 0;
    LibreSsl3::DigestContext copy = {};
    LibreSsl3PkeyContext* pkctx = nullptr;
    std::size_t sltmp = 0;
    unsigned int written = 0;
    int ret = 0;

    const unsigned int zero = 0;
    if (!GuestCopyOut_nid_no_patch(siglen, &zero, sizeof(zero))) return 0;
    const LibreSsl3::DigestContext guest = ctx ? CopyIn(ctx, __func__) : LibreSsl3::DigestContext{};

    if (!DigestCopy(&copy, ctx)) goto err;
    if (!DigestFinal(&copy, digest, &digestLength)) goto err;

    sltmp = EVP_PKEY_size_nid_postfix(pkey);

    pkctx = EVP_PKEY_CTX_new_nid_postfix(pkey, nullptr);
    if (!pkctx) goto err;
    if (EVP_PKEY_sign_init_nid_postfix(pkctx) <= 0) goto err;
    if (EVP_PKEY_CTX_ctrl_nid_postfix(pkctx, -1, LibreSsl3PkeyOperationTypeSignature,
            LibreSsl3PkeyControlMessageDigest, 0,
            static_cast<void*>(const_cast<DigestMethod*>(guest.digest))) <= 0)
        goto err;
    if (EVP_PKEY_sign_nid_postfix(pkctx, sigret, &sltmp, digest, digestLength) <= 0) goto err;
    written = static_cast<unsigned int>(sltmp);
    if (!GuestCopyOut_nid_no_patch(siglen, &written, sizeof(written))) goto err;
    ret = 1;

err:
    if (copy.data) free_nid_postfix(copy.data);
    EVP_PKEY_CTX_free_nid_postfix(pkctx);
    return ret;
}

int APS5_VABI EVP_VerifyFinal_nid_postfix(LibreSsl3::DigestContext* ctx,
    const unsigned char* sigbuf, unsigned int siglen, LibreSsl3EvpPkey* pkey) {
    unsigned char digest[LibreSsl3MaximumDigestSize];
    unsigned int digestLength = 0;
    LibreSsl3::DigestContext copy = {};
    LibreSsl3PkeyContext* pkctx = nullptr;
    int ret = 0;
    const LibreSsl3::DigestContext guest = ctx ? CopyIn(ctx, __func__) : LibreSsl3::DigestContext{};

    if (!DigestCopy(&copy, ctx)) goto err;
    if (!DigestFinal(&copy, digest, &digestLength)) goto err;

    ret = -1;
    pkctx = EVP_PKEY_CTX_new_nid_postfix(pkey, nullptr);
    if (!pkctx) goto err;
    if (EVP_PKEY_verify_init_nid_postfix(pkctx) <= 0) goto err;
    if (EVP_PKEY_CTX_ctrl_nid_postfix(pkctx, -1, LibreSsl3PkeyOperationTypeSignature,
            LibreSsl3PkeyControlMessageDigest, 0,
            static_cast<void*>(const_cast<DigestMethod*>(guest.digest))) <= 0)
        goto err;
    ret = EVP_PKEY_verify_nid_postfix(pkctx, sigbuf, siglen, digest, digestLength);

err:
    if (copy.data) free_nid_postfix(copy.data);
    EVP_PKEY_CTX_free_nid_postfix(pkctx);
    return ret;
}

}
