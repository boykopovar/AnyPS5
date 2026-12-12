/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a) src/lib/libcrypto/evp/p_lib.c (p_lib.c,v 1.61),
 * src/lib/libcrypto/ec/ec_ameth.c (ec_ameth.c,v 1.69),
 * src/lib/libcrypto/evp/pmeth_gn.c (pmeth_gn.c,v 1.21),
 * src/lib/libcrypto/hmac/hm_pmeth.c (hm_pmeth.c,v 1.17),
 * src/lib/libcrypto/dsa/dsa_lib.c (dsa_lib.c,v 1.48),
 * src/lib/libcrypto/dh/dh_lib.c (dh_lib.c,v 1.45),
 * src/lib/libcrypto/ec/ecx_methods.c (ecx_methods.c,v 1.14),
 * src/lib/libcrypto/hmac/hm_ameth.c (hm_ameth.c,v 1.20),
 * src/lib/libcrypto/cmac/cm_ameth.c (cm_ameth.c,v 1.11),
 * and src/lib/libcrypto/crypto_ex_data.c (crypto_ex_data.c,v 1.4) */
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
/* $OpenBSD: pmeth_gn.c,v 1.21 2024/08/31 09:14:21 tb Exp $ */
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
/* $OpenBSD: hm_pmeth.c,v 1.17 2023/12/28 22:00:56 tb Exp $ */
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

/* $OpenBSD: dsa_lib.c,v 1.48 2024/03/27 01:49:31 tb Exp $ */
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
/* $OpenBSD: dh_lib.c,v 1.45 2024/03/27 01:26:30 tb Exp $ */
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
/*	$OpenBSD: ecx_methods.c,v 1.14 2024/08/28 07:15:04 tb Exp $ */
/*
 * Copyright (c) 2022 Joel Sing <jsing@openbsd.org>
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
/* $OpenBSD: cm_ameth.c,v 1.11 2024/01/04 17:01:26 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2010.
 */
/* ====================================================================
 * Copyright (c) 2010 The OpenSSL Project.  All rights reserved.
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
 */
/* $OpenBSD: crypto_ex_data.c,v 1.4 2024/08/03 07:45:26 tb Exp $ */
/*
 * Copyright (c) 2023 Joel Sing <jsing@openbsd.org>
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
#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <string>

namespace {

constexpr int EvpLibrary = 6;
constexpr int AnyFunction = 0xfff;
constexpr int MallocFailure = 65;
constexpr int Asn1OctetString = 4;
constexpr int DifferentKeyTypes = 101;
constexpr int MissingParameters = 103;
constexpr int CommandNotSupported = 147;
constexpr int OperationNotSupported = 150;
constexpr int UnsupportedAlgorithm = 156;
constexpr int NoneType = 0;
constexpr int RsaType = 6;
constexpr int Rsa2Type = 19;
constexpr int EcType = 408;
constexpr int RsaPssType = 912;
constexpr int NoKeyType = -1;
constexpr int DhType = 28;
constexpr int DsaType = 116;
constexpr int CmacType = 894;
constexpr int X25519Type = 950;
constexpr int Ed25519Type = 952;
constexpr int HkdfType = 1022;
constexpr int Tls1PrfType = 1055;

int MacKeyRejection(int type) {
    switch (type) {
    case NoKeyType:
    case CmacType:
        return 0;
    case RsaType:
    case DhType:
    case DsaType:
    case EcType:
    case LibreSsl3PkeyRsaPss:
    case X25519Type:
    case Ed25519Type:
        return CommandNotSupported;
    case HkdfType:
    case Tls1PrfType:
        return OperationNotSupported;
    default:
        return UnsupportedAlgorithm;
    }
}

template<typename TValue>
TValue ReadGuestValue(const TValue* address, const char* function, const char* what) {
    TValue copy{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(&copy, address, sizeof(copy));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(function) + ": " + what);
    return copy;
}

template<typename TValue>
void RequireReadableGuest(const TValue* address, const char* function, const char* what) {
    unsigned char buffer[sizeof(TValue)]{};
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(buffer, address, sizeof(buffer));
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(std::string(function) + ": " + what);
}

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

template<typename TValue>
void RequireWritableGuest(TValue* address, const char* function, const char* what) {
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(address, sizeof(*address));
    errno = savedErrno;
    if (!writable) throw std::invalid_argument(std::string(function) + ": " + what);
}

void ReleasePkeyData(LibreSsl3EvpPkey* key) {
    if (!key->key) return;
    if (key->method) {
        const auto* method = static_cast<const LibreSsl3PkeyAsn1Method*>(key->method);
        if (method->keyFree) method->keyFree(key);
    } else if (key->type == RsaType || key->type == LibreSsl3PkeyRsaPss) {
        RSA_free_nid_disambig1_nid_postfix(static_cast<LibreSsl3Rsa*>(key->key));
    } else if (key->type == EcType) {
        EC_KEY_free_nid_postfix(static_cast<EcKey*>(key->key));
    }
    key->key = nullptr;
}

struct DsaLayout {
    int pad;
    std::int64_t version;
    void* p;
    void* q;
    void* g;
    void* publicKey;
    void* privateKey;
    void* kinv;
    void* r;
    int flags;
    void* montgomery;
    std::int32_t references;
    void* exData;
    const void* method;
};
static_assert(sizeof(DsaLayout) == sizeof(LibreSsl3Dsa));

struct DhLayout {
    int pad;
    int version;
    void* p;
    void* g;
    std::int64_t length;
    void* publicKey;
    void* privateKey;
    int flags;
    void* montgomery;
    void* q;
    void* j;
    void* seed;
    int seedLength;
    void* counter;
    std::int32_t references;
    void* exData;
    const void* method;
};
static_assert(sizeof(DhLayout) == sizeof(LibreSsl3Dh));

struct KeyMethodLayout {
    const char* name;
    void* operations[3];
    int (APS5_VABI* init)(void* key);
    int (APS5_VABI* finish)(void* key);
};

struct ExDataLayout {
    int classIndex;
    void** slots;
    std::size_t slotCount;
};

struct EcxKeyLayout {
    int nid;
    int keyLength;
    unsigned char* privateKey;
    std::size_t privateKeyLength;
    unsigned char* publicKey;
    std::size_t publicKeyLength;
};

void RequireWritableBytes(void* address, std::size_t length, const char* function, const char* what) {
    const int savedErrno = errno;
    const bool writable = GuestWritable_nid_no_patch(address, length);
    errno = savedErrno;
    if (!writable) throw std::invalid_argument(std::string(function) + ": " + what);
}

void FreeZero(void* address, std::size_t length, const char* function, const char* what) {
    if (!address) return;
    if (length) {
        RequireWritableBytes(address, length, function, what);
        auto* bytes = static_cast<volatile unsigned char*>(address);
        for (std::size_t i = 0; i < length; ++i) bytes[i] = 0;
    }
    free_nid_postfix(address);
}

void FreeExData(void* exData, const char* function) {
    if (!exData) return;
    const auto data = ReadGuestValue(static_cast<const ExDataLayout*>(exData), function, "unreadable ex_data");
    if (data.slotCount > SIZE_MAX / sizeof(void*)) throw std::invalid_argument(std::string(function) + ": ex_data slot count overflows");
    FreeZero(data.slots, data.slotCount * sizeof(void*), function, "unwritable ex_data slots");
    FreeZero(exData, sizeof(ExDataLayout), function, "unwritable ex_data");
}

template<typename TLayout>
bool DropReference(TLayout* key, TLayout& copy, const char* function) {
    copy = ReadGuestValue(key, function, "unreadable key payload");
    RequireWritableGuest(key, function, "unwritable key payload");
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(key, sizeof(*key));
    if (!write.Open()) throw std::invalid_argument(std::string(function) + ": unwritable key payload");
    return std::atomic_ref<std::int32_t>(key->references).fetch_sub(1, std::memory_order_acq_rel) - 1 <= 0;
}

template<typename TLayout>
void FinishKey(TLayout* key, const TLayout& copy, const char* function) {
    if (copy.method) {
        const auto method = ReadGuestValue(static_cast<const KeyMethodLayout*>(copy.method), function, "unreadable key method");
        if (method.finish) method.finish(key);
    }
    FreeExData(ReadGuestValue(&key->exData, function, "unreadable ex_data pointer"), function);
}

void FreeBignum(void* number) {
    BN_free_nid_postfix(static_cast<Bignum*>(number));
}

void FreeDsa(DsaLayout* dsa, const char* function) {
    DsaLayout copy{};
    if (!DropReference(dsa, copy, function)) return;
    FinishKey(dsa, copy, function);
    copy = ReadGuestValue(dsa, function, "unreadable DSA");
    for (void* number : {copy.p, copy.q, copy.g, copy.publicKey, copy.privateKey, copy.kinv, copy.r}) FreeBignum(number);
    free_nid_postfix(dsa);
}

void FreeDh(DhLayout* dh, const char* function) {
    DhLayout copy{};
    if (!DropReference(dh, copy, function)) return;
    FinishKey(dh, copy, function);
    copy = ReadGuestValue(dh, function, "unreadable DH");
    FreeBignum(copy.p);
    FreeBignum(copy.g);
    FreeBignum(copy.q);
    FreeBignum(copy.j);
    free_nid_postfix(copy.seed);
    FreeBignum(copy.counter);
    FreeBignum(copy.publicKey);
    FreeBignum(copy.privateKey);
    free_nid_postfix(dh);
}

void FreeEcxKey(EcxKeyLayout* key, const char* function) {
    const auto copy = ReadGuestValue(key, function, "unreadable X25519 or Ed25519 key");
    RequireWritableGuest(key, function, "unwritable X25519 or Ed25519 key");
    FreeZero(copy.privateKey, copy.privateKeyLength, function, "unwritable private key");
    FreeZero(copy.publicKey, copy.publicKeyLength, function, "unwritable public key");
    FreeZero(key, sizeof(*key), function, "unwritable X25519 or Ed25519 key");
}

void FreeHmacKey(Asn1String* octets, const char* function) {
    const auto copy = ReadGuestValue(octets, function, "unreadable HMAC key");
    if (copy.data && copy.length > 0) {
        RequireWritableBytes(copy.data, static_cast<std::size_t>(copy.length), function, "unwritable HMAC key bytes");
        auto* bytes = static_cast<volatile unsigned char*>(static_cast<void*>(copy.data));
        for (int i = 0; i < copy.length; ++i) bytes[i] = 0;
    }
    ASN1_OCTET_STRING_free_nid_postfix(octets);
}

} // namespace

bool PkeyPayloadHasRelease_nid_no_patch(const LibreSsl3EvpPkey& copy, const char* function) {
    if (copy.method) {
        const auto* method = static_cast<const LibreSsl3PkeyAsn1Method*>(copy.method);
        return (IsNativePkeyMethod_nid_no_patch(method) ? method->keyFree
                                                        : ReadGuestValue(method, function, "unreadable key method").keyFree) != nullptr;
    }
    if (!copy.key) return false;
    switch (copy.type) {
    case EcType:
    case RsaType:
    case LibreSsl3PkeyRsaPss:
    case DsaType:
    case DhType:
    case X25519Type:
    case Ed25519Type:
    case CmacType:
    case LibreSsl3PkeyHmac:
        return true;
    default:
        return false;
    }
}

bool ReleasePkeyPayload_nid_no_patch(LibreSsl3EvpPkey* key, const LibreSsl3EvpPkey& copy, const char* function) {
    const bool rsaKey = copy.type == RsaType || copy.type == LibreSsl3PkeyRsaPss;
    if (copy.method) {
        const auto* method = static_cast<const LibreSsl3PkeyAsn1Method*>(copy.method);
        const auto keyFree = IsNativePkeyMethod_nid_no_patch(method) ? method->keyFree
                                                                     : ReadGuestValue(method, function, "unreadable key method").keyFree;
        if (!keyFree) return false;
        keyFree(key);
        return true;
    }
    if (!copy.key) return false;
    if (copy.type == EcType) {
        RequireReadableGuest(static_cast<EcKey*>(copy.key), function, "unreadable EC key");
        RequireWritableGuest(static_cast<EcKey*>(copy.key), function, "unwritable EC key");
        EC_KEY_free_nid_postfix(static_cast<EcKey*>(copy.key));
        return true;
    }
    if (rsaKey) {
        RequireReadableGuest(static_cast<LibreSsl3Rsa*>(copy.key), function, "unreadable RSA key");
        RequireWritableGuest(static_cast<LibreSsl3Rsa*>(copy.key), function, "unwritable RSA key");
        RSA_free_nid_disambig1_nid_postfix(static_cast<LibreSsl3Rsa*>(copy.key));
        return true;
    }
    switch (copy.type) {
    case DsaType:
        FreeDsa(static_cast<DsaLayout*>(copy.key), function);
        return true;
    case DhType:
        FreeDh(static_cast<DhLayout*>(copy.key), function);
        return true;
    case X25519Type:
    case Ed25519Type:
        FreeEcxKey(static_cast<EcxKeyLayout*>(copy.key), function);
        return true;
    case CmacType:
        CMAC_CTX_free_nid_postfix(static_cast<LibreSslCmac*>(copy.key));
        return true;
    case LibreSsl3PkeyHmac:
        FreeHmacKey(static_cast<Asn1String*>(copy.key), function);
        return true;
    default:
        return false;
    }
}

extern "C" {

LibreSsl3EvpPkey* APS5_VABI EVP_PKEY_new_nid_disambig1_nid_postfix(void) {
    auto* key = static_cast<LibreSsl3EvpPkey*>(calloc_nid_postfix(1, sizeof(LibreSsl3EvpPkey)));
    if (!key) {
        LibreSslPutError_nid_no_patch(EvpLibrary, AnyFunction, MallocFailure);
        return nullptr;
    }
    key->references = 1;
    key->saveParameters = 1;
    return key;
}

void APS5_VABI EVP_PKEY_free_nid_disambig1_nid_postfix(LibreSsl3EvpPkey* key) {
    if (!key) return;
    const LibreSsl3EvpPkey copy = ReadGuestValue(key, __func__, "unreadable key");
    {
        const ErrnoGuard savedErrno;
        const GuestArena::HostWrite write(key, sizeof(*key));
        if (!write.Open() || !GuestWritable_nid_no_patch(key, sizeof(*key)))
            throw std::invalid_argument(std::string(__func__) + ": unwritable key");
        auto references = std::atomic_ref<std::int32_t>(key->references);
        if (references.fetch_sub(1, std::memory_order_acq_rel) > 1) return;
        try {
            ReleasePkeyPayload_nid_no_patch(key, copy, __func__);
        } catch (const std::invalid_argument&) {
            references.fetch_add(1, std::memory_order_relaxed);
            throw;
        }
        auto* bytes = reinterpret_cast<volatile unsigned char*>(key);
        for (std::size_t i = 0; i < sizeof(*key); ++i) bytes[i] = 0;
    }
    free_nid_postfix(key);
}

int APS5_VABI EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(LibreSsl3EvpPkey* key, LibreSsl3Rsa* rsa) {
    if (!key) throw std::invalid_argument("EVP_PKEY_set1_RSA requires an EVP_PKEY");
    RequireReadableGuest(key, __func__, "unreadable key");
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(key, sizeof(*key));
    if (!write.Open() || !GuestWritable_nid_no_patch(key, sizeof(*key)))
        throw std::invalid_argument(std::string(__func__) + ": unwritable key");
    ReleasePkeyData(key);
    const auto* method = FindNativePkeyAsn1Method_nid_no_patch(RsaType);
    if (!method) throw std::logic_error("EVP_PKEY_set1_RSA: the native RSA ASN.1 method is missing");
    key->type = RsaType;
    key->method = method;
    key->key = rsa;
    if (!rsa) return 0;
    RSA_up_ref_nid_postfix(rsa);
    return 1;
}

int APS5_VABI EVP_PKEY_copy_parameters_nid_disambig1_nid_postfix(LibreSsl3EvpPkey* to,
    const LibreSsl3EvpPkey* from) {
    if (!to || !from) return 0;
    const LibreSsl3EvpPkey toCopy = ReadGuestValue(to, __func__, "unreadable destination key");
    const LibreSsl3EvpPkey fromCopy = ReadGuestValue(from, __func__, "unreadable source key");
    if (toCopy.type != fromCopy.type) {
        LibreSslPutError_nid_no_patch(EvpLibrary, AnyFunction, DifferentKeyTypes);
        return 0;
    }
    if (toCopy.type == NoneType || toCopy.type == RsaType || toCopy.type == Rsa2Type || toCopy.type == RsaPssType) return 0;
    if (toCopy.type != EcType) NotImplemented_nid_no_patch("EVP_PKEY_copy_parameters for non-EC key types");
    const auto* sourceKey = static_cast<const EcKey*>(fromCopy.key);
    auto* destinationKey = static_cast<EcKey*>(toCopy.key);
    if (!sourceKey) {
        LibreSslPutError_nid_no_patch(EvpLibrary, AnyFunction, MissingParameters);
        return 0;
    }
    RequireReadableGuest(sourceKey, __func__, "unreadable source EC key");
    const EcGroup* sourceGroup = ReadGuestValue(&sourceKey->group, __func__, "unreadable source EC group pointer");
    if (!sourceGroup) {
        LibreSslPutError_nid_no_patch(EvpLibrary, AnyFunction, MissingParameters);
        return 0;
    }
    if (!destinationKey) return 0;
    RequireReadableGuest(sourceGroup, __func__, "unreadable source EC group");
    RequireReadableGuest(destinationKey, __func__, "unreadable destination EC key");
    RequireWritableGuest(destinationKey, __func__, "unwritable destination EC key");
    const EcPoint* destinationPublicKey = ReadGuestValue(&destinationKey->publicKey, __func__, "unreadable destination EC public key pointer");
    if (destinationPublicKey) {
        RequireReadableGuest(destinationPublicKey, __func__, "unreadable destination EC public key");
    }
    const EcPrivateKey* destinationPrivateKey = ReadGuestValue(&destinationKey->privateKey, __func__, "unreadable destination EC private key pointer");
    if (destinationPrivateKey) {
        RequireReadableGuest(destinationPrivateKey, __func__, "unreadable destination EC private key");
    }
    EcGroup* destinationGroup = ReadGuestValue(&destinationKey->group, __func__, "unreadable destination EC group pointer");
    if (destinationGroup) {
        RequireReadableGuest(destinationGroup, __func__, "unreadable destination EC group");
        RequireWritableGuest(destinationGroup, __func__, "unwritable destination EC group");
    }
    return EC_KEY_set_group_nid_postfix(destinationKey, sourceGroup);
}

LibreSsl3EvpPkey* APS5_VABI EVP_PKEY_new_mac_key_nid_postfix(int type, void*, const unsigned char* key, int keyLength) {
    if (type != LibreSsl3PkeyHmac) {
        if (const int reason = MacKeyRejection(type)) LibreSslPutError_nid_no_patch(EvpLibrary, AnyFunction, reason);
        return nullptr;
    }
    if ((!key && keyLength > 0) || keyLength < -1) return nullptr;
    auto* octets = static_cast<Asn1String*>(calloc_nid_postfix(1, sizeof(Asn1String)));
    if (!octets) return nullptr;
    octets->type = Asn1OctetString;
    if (!ASN1_STRING_set_nid_postfix(octets, key, keyLength)) {
        ASN1_OCTET_STRING_free_nid_postfix(octets);
        return nullptr;
    }
    auto* macKey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    if (!macKey) {
        ASN1_OCTET_STRING_free_nid_postfix(octets);
        return nullptr;
    }
    macKey->type = LibreSsl3PkeyHmac;
    macKey->key = octets;
    macKey->method = FindNativePkeyAsn1Method_nid_no_patch(LibreSsl3PkeyHmac);
    return macKey;
}

}
