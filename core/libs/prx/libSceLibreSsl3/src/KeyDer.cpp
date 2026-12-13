/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a) src/lib/libcrypto/asn1/x_pubkey.c (x_pubkey.c,v 1.37),
 * src/lib/libcrypto/asn1/p8_pkey.c (p8_pkey.c,v 1.25),
 * src/lib/libcrypto/evp/evp_pkey.c (evp_pkey.c,v 1.32),
 * src/lib/libcrypto/asn1/a_pkey.c (a_pkey.c,v 1.8),
 * src/lib/libcrypto/asn1/asn1_item.c (asn1_item.c,v 1.21),
 * src/lib/libcrypto/evp/evp_pbe.c (evp_pbe.c,v 1.50),
 * src/lib/libcrypto/pkcs12/p12_decr.c (p12_decr.c,v 1.26),
 * src/lib/libcrypto/pkcs12/p12_p8d.c (p12_p8d.c,v 1.12),
 * src/lib/libcrypto/pkcs12/p12_p8e.c (p12_p8e.c,v 1.13)
 * and src/lib/libcrypto/asn1/p5_pbev2.c (p5_pbev2.c,v 1.35) */
/* $OpenBSD: p8_pkey.c,v 1.25 2024/07/08 14:48:49 beck Exp $ */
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

/* $OpenBSD: evp_pkey.c,v 1.32 2024/08/31 10:25:38 tb Exp $ */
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

/* $OpenBSD: a_pkey.c,v 1.8 2024/04/09 13:52:41 beck Exp $ */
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

/* $OpenBSD: asn1_item.c,v 1.21 2024/04/09 13:55:02 beck Exp $ */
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
 * Copyright (c) 1998-2003 The OpenSSL Project.  All rights reserved.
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

/* $OpenBSD: x_pubkey.c,v 1.37 2024/07/08 14:48:49 beck Exp $ */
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

/* $OpenBSD: evp_pbe.c,v 1.50 2024/04/09 13:52:41 beck Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 1999.
 */
/* ====================================================================
 * Copyright (c) 1999-2006 The OpenSSL Project.  All rights reserved.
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

/* $OpenBSD: p12_decr.c,v 1.26 2024/03/02 10:15:16 tb Exp $ */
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

/* $OpenBSD: p12_p8d.c,v 1.12 2024/03/02 10:15:16 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2001.
 */
/* ====================================================================
 * Copyright (c) 2001 The OpenSSL Project.  All rights reserved.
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

/* $OpenBSD: p5_pbev2.c,v 1.35 2024/03/26 07:03:10 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 1999-2004.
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

/* $OpenBSD: p12_p8e.c,v 1.13 2024/03/02 10:15:16 tb Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2001.
 */
/* ====================================================================
 * Copyright (c) 2001 The OpenSSL Project.  All rights reserved.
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

#include "prx/libc/include/HostEntropy.hpp"
#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl3/include/PkeyState.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include <mbedtls/aes.h>
#include <mbedtls/des.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace {

constexpr int ErrLibRsa = 4;
constexpr int ErrLibEvp = 6;
constexpr int ErrLibX509 = 11;
constexpr int ErrLibAsn1 = 13;
constexpr int ErrLibEc = 16;
constexpr int AnyFunction = 0xfff;

constexpr int ErrRRsaLib = 4;
constexpr int ErrREcLib = 16;
constexpr int ErrRNestedAsn1Error = 58;
constexpr int ErrRAsn1LengthMismatch = 62;
constexpr int ErrRMallocFailure = 65;
constexpr int ErrRPassedNullParameter = 67;

constexpr int Asn1RBadObjectHeader = 102;
constexpr int Asn1RFieldMissing = 121;
constexpr int Asn1RHeaderTooLong = 123;
constexpr int Asn1RIntegerTooLargeForLong = 128;
constexpr int Asn1RNotEnoughData = 142;
constexpr int Asn1RTooLarge = 223;
constexpr int Asn1RSequenceLengthMismatch = 148;
constexpr int Asn1RSequenceNotConstructed = 149;
constexpr int Asn1RTooLong = 155;
constexpr int Asn1RUnsupportedPublicKeyType = 167;
constexpr int Asn1RWrongTag = 168;

constexpr int EvpRUnsupportedPrivateKeyAlgorithm = 118;
constexpr int EvpRPrivateKeyDecodeError = 145;
constexpr int EvpRPrivateKeyEncodeError = 146;
constexpr int EvpRUnsupportedAlgorithm = 156;

constexpr int X509RUnsupportedAlgorithm = 111;
constexpr int X509RPublicKeyDecodeError = 125;

constexpr int EcRDecodeError = 142;
constexpr int EcRUnknownGroup = 129;

constexpr int Asn1TypeInteger = 2;
constexpr int Asn1TypeNull = 5;
constexpr int Asn1TypeObject = 6;
constexpr int Asn1TypeOctetString = 4;
constexpr int Asn1ObjDynamic = 0x01;
constexpr int Asn1ObjDynamicData = 0x08;

constexpr int RsaType = 6;
constexpr int EcType = 408;
constexpr int EcNamedCurveFlag = 1;
constexpr std::uint32_t EcNoPublicKeyFlag = 2;

constexpr std::array<unsigned char, 9> RsaOid{0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x01, 0x01};
constexpr std::array<unsigned char, 7> EcPublicKeyOid{0x2a, 0x86, 0x48, 0xce, 0x3d, 0x02, 0x01};

struct Tlv {
    unsigned char tag;
    std::span<const unsigned char> content;
};

void PutError(int library, int reason) {
    LibreSslPutError_nid_no_patch(library, AnyFunction, reason);
}

bool ReadTlv(std::span<const unsigned char>& input, Tlv& value) {
    if (input.size() < 2) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return false;
    }
    value.tag = input[0];
    std::size_t offset = 2;
    std::size_t length = input[1];
    if (length & 0x80) {
        std::size_t count = length & 0x7f;
        if (count == 0 || input.size() - offset < count) {
            PutError(ErrLibAsn1, Asn1RBadObjectHeader);
            return false;
        }
        while (count != 0 && input[offset] == 0) {
            ++offset;
            --count;
        }
        if (count > sizeof(std::size_t)) {
            PutError(ErrLibAsn1, Asn1RBadObjectHeader);
            return false;
        }
        length = 0;
        for (; count != 0; --count) length = (length << 8) | input[offset++];
        if (length > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max())) {
            PutError(ErrLibAsn1, Asn1RBadObjectHeader);
            return false;
        }
    }
    if (length > input.size() - offset) {
        PutError(ErrLibAsn1, Asn1RTooLong);
        return false;
    }
    value.content = input.subspan(offset, length);
    input = input.subspan(offset + length);
    return true;
}

bool Next(std::span<const unsigned char>& input, unsigned char tag, Tlv& value) {
    if (!ReadTlv(input, value)) return false;
    if (value.tag != tag) {
        if (tag == 0x30 && (value.tag & 0x1f) == 0x10 && (value.tag & 0x20) == 0) {
            PutError(ErrLibAsn1, Asn1RSequenceNotConstructed);
        } else {
            PutError(ErrLibAsn1, Asn1RWrongTag);
        }
        return false;
    }
    return true;
}

bool ReadOuterSequence(std::span<const unsigned char>& input, std::span<const unsigned char>& content) {
    Tlv value{};
    if (!Next(input, 0x30, value)) return false;
    content = value.content;
    return true;
}

bool ReadExactSequence(std::span<const unsigned char> input, std::span<const unsigned char>& content) {
    Tlv value{};
    if (!Next(input, 0x30, value)) return false;
    if (!input.empty()) {
        PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
        return false;
    }
    content = value.content;
    return true;
}

enum class IntegerKind {
    Asn1Integer,
    Bignum,
    Long,
};

bool PrimitiveTlv(std::span<const unsigned char>& input, unsigned char tag, Tlv& value) {
    if (!Next(input, tag, value)) {
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    return true;
}

bool SequencePrimitiveTlv(std::span<const unsigned char>& body, unsigned char tag, Tlv& value) {
    if (body.empty()) {
        PutError(ErrLibAsn1, Asn1RFieldMissing);
        return false;
    }
    if (!PrimitiveTlv(body, tag, value)) {
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    return true;
}

bool ValidateUnsignedIntegerContent(std::span<const unsigned char> raw,
    std::span<const unsigned char>& content, IntegerKind kind) {
    if (raw.empty()) {
        if (kind == IntegerKind::Long) {
            content = raw;
            return true;
        }
        PutError(ErrLibAsn1, ErrRAsn1LengthMismatch);
        return false;
    }
    if (raw[0] & 0x80) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return false;
    }
    content = raw;
    if (content.size() > 1 && content[0] == 0 && (content[1] & 0x80) == 0) {
        PutError(ErrLibAsn1, ErrRAsn1LengthMismatch);
        return false;
    }
    while (content.size() > 1 && content[0] == 0) content = content.subspan(1);
    if (kind == IntegerKind::Long) {
        if (content.size() > sizeof(std::int64_t)
            || (content.size() == sizeof(std::int64_t) && (content[0] & 0x80))) {
            PutError(ErrLibAsn1, Asn1RTooLarge);
            return false;
        }
        std::uint64_t value = 0;
        for (unsigned char byte : content) value = (value << 8) | byte;
        if (value == 0x7fffffff) {
            PutError(ErrLibAsn1, Asn1RIntegerTooLargeForLong);
            return false;
        }
    }
    return true;
}

bool SequenceInteger(std::span<const unsigned char>& body, std::span<const unsigned char>& content,
    IntegerKind kind) {
    Tlv value{};
    if (!SequencePrimitiveTlv(body, 0x02, value)) return false;
    if (!ValidateUnsignedIntegerContent(value.content, content, kind)) {
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    return true;
}

bool ValidateTlvSequence(std::span<const unsigned char> bytes) {
    while (!bytes.empty()) {
        Tlv item{};
        if (!ReadTlv(bytes, item)) return false;
    }
    return true;
}

void AppendLength(std::vector<unsigned char>& output, std::size_t length) {
    if (length < 128) {
        output.push_back(static_cast<unsigned char>(length));
        return;
    }
    std::array<unsigned char, sizeof(std::size_t)> bytes{};
    std::size_t count = 0;
    while (length) {
        bytes[bytes.size() - ++count] = static_cast<unsigned char>(length);
        length >>= 8;
    }
    output.push_back(static_cast<unsigned char>(0x80 | count));
    output.insert(output.end(), bytes.end() - static_cast<std::ptrdiff_t>(count), bytes.end());
}

std::vector<unsigned char> Wrap(unsigned char tag, std::span<const unsigned char> content) {
    std::vector<unsigned char> output;
    output.reserve(content.size() + 1 + sizeof(std::size_t) + 1);
    output.push_back(tag);
    AppendLength(output, content.size());
    output.insert(output.end(), content.begin(), content.end());
    return output;
}

void Append(std::vector<unsigned char>& output, const std::vector<unsigned char>& value) {
    output.insert(output.end(), value.begin(), value.end());
}

std::vector<unsigned char> EncodeInteger(std::span<const unsigned char> value) {
    while (value.size() > 1 && value.front() == 0) value = value.subspan(1);
    std::vector<unsigned char> content(value.begin(), value.end());
    if (content.empty()) content.push_back(0);
    if (content.front() & 0x80) content.insert(content.begin(), 0);
    return Wrap(0x02, content);
}

std::vector<unsigned char> EncodeSmallInteger(unsigned char value) {
    return Wrap(0x02, std::span<const unsigned char>(&value, 1));
}

bool IsOid(std::span<const unsigned char> value, std::span<const unsigned char> oid) {
    return value.size() == oid.size() && std::equal(value.begin(), value.end(), oid.begin());
}

LibreSsl3Bignum* DecodeBn(std::span<const unsigned char> value) {
    if (value.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return nullptr;
    return reinterpret_cast<LibreSsl3Bignum*>(
        BN_bin2bn_nid_postfix(value.data(), static_cast<int>(value.size()), nullptr));
}

bool EncodeBn(const LibreSsl3Bignum* value, std::vector<unsigned char>& bytes) {
    if (!value) return false;
    const auto* bn = reinterpret_cast<const Bignum*>(value);
    const int length = BN_num_bits_nid_postfix(bn);
    if (length < 0) return false;
    bytes.resize(static_cast<std::size_t>((length + 7) / 8));
    if (!bytes.empty() && BN_bn2bin_nid_postfix(bn, bytes.data()) != static_cast<int>(bytes.size())) return false;
    return true;
}

LibreSsl3EvpPkey* AssignRsaToPkey(std::array<LibreSsl3Bignum*, 8>& components, bool privateKey) {
    auto* pkey = EVP_PKEY_new_nid_disambig1_nid_postfix();
    if (!pkey) {
        for (auto* component : components) BN_clear_free_nid_postfix(component);
        return nullptr;
    }
    auto* rsa = RSA_new_nid_disambig1_nid_postfix();
    if (!rsa) {
        EVP_PKEY_free_nid_disambig1_nid_postfix(pkey);
        for (auto* component : components) BN_clear_free_nid_postfix(component);
        return nullptr;
    }
    if (!EVP_PKEY_assign_nid_postfix(pkey, LibreSsl3PkeyRsa, rsa)) {
        EVP_PKEY_free_nid_disambig1_nid_postfix(pkey);
        for (auto* component : components) BN_clear_free_nid_postfix(component);
        return nullptr;
    }
    pkey->method = FindNativePkeyAsn1Method_nid_no_patch(LibreSsl3PkeyRsa);
    if (!RSA_set0_key_nid_postfix(rsa, components[0], components[1], privateKey ? components[2] : nullptr)) {
        for (auto* component : components) BN_clear_free_nid_postfix(component);
        EVP_PKEY_free_nid_disambig1_nid_postfix(pkey);
        return nullptr;
    }
    components[0] = nullptr;
    components[1] = nullptr;
    if (privateKey) {
        components[2] = nullptr;
        if (!RSA_set0_factors_nid_postfix(rsa, components[3], components[4])) {
            for (std::size_t i = 3; i < 8; ++i) BN_clear_free_nid_postfix(components[i]);
            EVP_PKEY_free_nid_disambig1_nid_postfix(pkey);
            return nullptr;
        }
        components[3] = nullptr;
        components[4] = nullptr;
        if (!RSA_set0_crt_params_nid_postfix(rsa, components[5], components[6], components[7])) {
            for (std::size_t i = 5; i < 8; ++i) BN_clear_free_nid_postfix(components[i]);
            EVP_PKEY_free_nid_disambig1_nid_postfix(pkey);
            return nullptr;
        }
        components[5] = nullptr;
        components[6] = nullptr;
        components[7] = nullptr;
    }
    return pkey;
}

LibreSsl3EvpPkey* DecodeRsaPkey(std::span<const unsigned char>& input, bool privateKey, bool allowTrailing) {
    std::span<const unsigned char> body;
    if (allowTrailing) {
        if (!ReadOuterSequence(input, body)) return nullptr;
    } else {
        if (!ReadExactSequence(input, body)) return nullptr;
        input = {};
    }
    std::array<LibreSsl3Bignum*, 8> components{};
    if (privateKey) {
        std::span<const unsigned char> version;
        if (!SequenceInteger(body, version, IntegerKind::Long)) return nullptr;
    }
    const std::size_t count = privateKey ? 8 : 2;
    for (std::size_t i = 0; i < count; ++i) {
        std::span<const unsigned char> bytes;
        if (!SequenceInteger(body, bytes, IntegerKind::Bignum)) {
            for (auto* component : components) BN_clear_free_nid_postfix(component);
            return nullptr;
        }
        components[i] = DecodeBn(bytes);
        if (!components[i]) {
            for (auto* component : components) BN_clear_free_nid_postfix(component);
            PutError(ErrLibEvp, ErrRMallocFailure);
            return nullptr;
        }
    }
    if (!body.empty()) {
        for (auto* component : components) BN_clear_free_nid_postfix(component);
        PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return nullptr;
    }
    return AssignRsaToPkey(components, privateKey);
}

bool EncodeRsa(const LibreSsl3Rsa* rsa, bool privateKey, std::vector<unsigned char>& out) {
    const void* n = nullptr;
    const void* e = nullptr;
    const void* d = nullptr;
    const void* p = nullptr;
    const void* q = nullptr;
    const void* dmp1 = nullptr;
    const void* dmq1 = nullptr;
    const void* iqmp = nullptr;
    RSA_get0_key_nid_postfix(rsa, &n, &e, &d);
    if (privateKey) {
        RSA_get0_factors_nid_postfix(rsa, &p, &q);
        RSA_get0_crt_params_nid_postfix(rsa, &dmp1, &dmq1, &iqmp);
    }
    std::vector<unsigned char> body;
    if (privateKey) Append(body, EncodeSmallInteger(0));
    std::array<const void*, 8> fields{n, e, d, p, q, dmp1, dmq1, iqmp};
    const std::size_t count = privateKey ? 8 : 2;
    for (std::size_t i = 0; i < count; ++i) {
        std::vector<unsigned char> bytes;
        if (!EncodeBn(static_cast<const LibreSsl3Bignum*>(fields[i]), bytes)) return false;
        Append(body, EncodeInteger(bytes));
    }
    out = Wrap(0x30, body);
    return true;
}

int CurveFromOid(std::span<const unsigned char> oid) {
    const LibreSslAsn1Object object{nullptr, nullptr, 0, static_cast<std::int32_t>(oid.size()), oid.data(), 0};
    const int nid = LibreSsl3::ObjectNid(&object);
    return LibreSsl3::IsNamedCurve(nid) ? nid : 0;
}

void PutCurveError(std::span<const unsigned char> oid) {
    const LibreSslAsn1Object object{nullptr, nullptr, 0, static_cast<std::int32_t>(oid.size()), oid.data(), 0};
    if (LibreSsl3::ObjectNid(&object) > 0) PutError(ErrLibEc, EcRUnknownGroup);
}

std::span<const unsigned char> CurveOid(int nid) {
    const LibreSslAsn1Object* object = LibreSsl3::IsNamedCurve(nid) ? LibreSsl3::ObjectByNid(nid) : nullptr;
    if (!object || object->length <= 0 || !object->data) return {};
    return {object->data, static_cast<std::size_t>(object->length)};
}

constexpr int Asn1RInvalidObjectEncoding = 216;

bool ValidObjectEncoding(std::span<const unsigned char> content) {
    if (content.empty()) return false;
    std::size_t position = 0;
    while (position < content.size()) {
        std::uint64_t arc = 0;
        unsigned char value = 0;
        do {
            if (position == content.size()) return false;
            value = content[position++];
            if (arc == 0 && value == 0x80) return false;
            arc = (arc << 7) | (value & 0x7f);
        } while (value & 0x80);
    }
    return true;
}

bool ParseAlgorithm(std::span<const unsigned char> body, int& type, int& curve) {
    Tlv oid{};
    if (!Next(body, 0x06, oid)) {
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    if (IsOid(oid.content, RsaOid)) {
        type = RsaType;
        curve = 0;
        if (!body.empty()) {
            Tlv parameter{};
            if (!ReadTlv(body, parameter)) {
                PutError(ErrLibAsn1, ErrRNestedAsn1Error);
                return false;
            }
            if (parameter.tag == 0x06) {
                if (!ValidObjectEncoding(parameter.content)) {
                    PutError(ErrLibAsn1, Asn1RInvalidObjectEncoding);
                    PutError(ErrLibAsn1, ErrRNestedAsn1Error);
                    return false;
                }
            } else if (parameter.tag == 0x05) {
                if (!parameter.content.empty()) {
                    PutError(ErrLibAsn1, ErrRNestedAsn1Error);
                    return false;
                }
            } else if (parameter.tag != 0x30) {
                PutError(ErrLibAsn1, Asn1RWrongTag);
                PutError(ErrLibAsn1, ErrRNestedAsn1Error);
                return false;
            }
        }
        if (!body.empty()) {
            PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
            PutError(ErrLibAsn1, ErrRNestedAsn1Error);
            return false;
        }
        return true;
    }
    if (IsOid(oid.content, EcPublicKeyOid)) {
        type = EcType;
        curve = 0;
        if (!body.empty()) {
            Tlv curveOid{};
            if (!Next(body, 0x06, curveOid)) {
                PutError(ErrLibEc, EcRDecodeError);
                return false;
            }
            if (!body.empty()) {
                PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
                PutError(ErrLibAsn1, ErrRNestedAsn1Error);
                return false;
            }
            curve = CurveFromOid(curveOid.content);
            if (curve == 0) {
                PutCurveError(curveOid.content);
                return false;
            }
        }
        if (curve == 0) {
            PutError(ErrLibEc, EcRDecodeError);
            return false;
        }
        return true;
    }
    PutError(ErrLibEvp, EvpRUnsupportedAlgorithm);
    return false;
}

LibreSsl3EvpPkey* DecodeSpki(std::span<const unsigned char>& input) {
    std::span<const unsigned char> remaining = input;
    std::span<const unsigned char> body;
    Tlv algorithm{};
    Tlv bits{};
    if (!ReadOuterSequence(remaining, body)) return nullptr;
    if (!Next(body, 0x30, algorithm)) {
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return nullptr;
    }
    if (!Next(body, 0x03, bits) || !body.empty()) {
        if (!body.empty()) PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return nullptr;
    }
    if (bits.content.empty() || bits.content[0] != 0) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return nullptr;
    }
    int type = 0;
    int curve = 0;
    if (!ParseAlgorithm(algorithm.content, type, curve)) {
        if (type == 0) PutError(ErrLibX509, X509RUnsupportedAlgorithm);
        else PutError(ErrLibX509, X509RPublicKeyDecodeError);
        return nullptr;
    }
    auto keyBits = bits.content.subspan(1);
    if (type == RsaType) {
        auto* key = DecodeRsaPkey(keyBits, false, true);
        if (!key) {
            PutError(ErrLibRsa, ErrRRsaLib);
            PutError(ErrLibX509, X509RPublicKeyDecodeError);
            return nullptr;
        }
        input = remaining;
        return key;
    }
    if (type == EcType) {
        EcKey* ec = EC_KEY_new_by_curve_name_nid_postfix(curve);
        if (!ec) {
            PutError(ErrLibX509, X509RPublicKeyDecodeError);
            return nullptr;
        }
        EC_KEY_set_asn1_flag_nid_postfix(ec, EcNamedCurveFlag);
        const unsigned char* cursor = keyBits.data();
        if (!o2i_ECPublicKey_nid_postfix(&ec, &cursor, static_cast<std::int64_t>(keyBits.size()))
            || cursor != keyBits.data() + keyBits.size()) {
            EC_KEY_free_nid_postfix(ec);
            PutError(ErrLibEc, EcRDecodeError);
            PutError(ErrLibX509, X509RPublicKeyDecodeError);
            return nullptr;
        }
        auto* key = EVP_PKEY_new_nid_disambig1_nid_postfix();
        if (!key || !EVP_PKEY_assign_nid_postfix(key, EcType, ec)) {
            if (key) EVP_PKEY_free_nid_disambig1_nid_postfix(key);
            EC_KEY_free_nid_postfix(ec);
            return nullptr;
        }
        input = remaining;
        return key;
    }
    return nullptr;
}

EcKey* DecodeEcPrivateKey(std::span<const unsigned char>& input, int expectedCurve, bool allowTrailing) {
    std::span<const unsigned char> remaining = input;
    std::span<const unsigned char> body;
    if (allowTrailing) {
        if (!ReadOuterSequence(remaining, body)) return nullptr;
    } else {
        if (!ReadExactSequence(remaining, body)) return nullptr;
        remaining = {};
    }
    std::span<const unsigned char> version;
    Tlv privOctet{};
    if (!SequenceInteger(body, version, IntegerKind::Long) || !SequencePrimitiveTlv(body, 0x04, privOctet)) return nullptr;

    int curve = expectedCurve;
    if (!body.empty() && body[0] == 0xa0) {
        Tlv paramsTlv{};
        Tlv curveOid{};
        if (!Next(body, 0xa0, paramsTlv)) {
            PutError(ErrLibAsn1, ErrRNestedAsn1Error);
            return nullptr;
        }
        std::span<const unsigned char> paramsContent = paramsTlv.content;
        if (!Next(paramsContent, 0x06, curveOid) || !paramsContent.empty()) {
            PutError(ErrLibEc, EcRDecodeError);
            return nullptr;
        }
        const int paramCurve = CurveFromOid(curveOid.content);
        if (paramCurve == 0 || (curve != 0 && paramCurve != curve)) {
            PutError(ErrLibEc, EcRDecodeError);
            return nullptr;
        }
        curve = paramCurve;
    }

    std::span<const unsigned char> pubBits{};
    if (!body.empty() && body[0] == 0xa1) {
        Tlv pubTlv{};
        Tlv bitsTlv{};
        if (!Next(body, 0xa1, pubTlv)) {
            PutError(ErrLibAsn1, ErrRNestedAsn1Error);
            return nullptr;
        }
        std::span<const unsigned char> pubContent = pubTlv.content;
        if (!Next(pubContent, 0x03, bitsTlv) || !pubContent.empty()
            || bitsTlv.content.empty() || bitsTlv.content[0] != 0) {
            PutError(ErrLibEc, EcRDecodeError);
            return nullptr;
        }
        pubBits = bitsTlv.content.subspan(1);
    }
    if (!body.empty()) {
        PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return nullptr;
    }
    if (curve == 0) {
        PutError(ErrLibEc, EcRDecodeError);
        return nullptr;
    }

    EcKey* ec = EC_KEY_new_by_curve_name_nid_postfix(curve);
    if (!ec) return nullptr;
    EC_KEY_set_asn1_flag_nid_postfix(ec, EcNamedCurveFlag);
    if (!EC_KEY_generate_key_nid_postfix(ec)) {
        EC_KEY_free_nid_postfix(ec);
        return nullptr;
    }
    if (privOctet.content.empty()
        || mbedtls_mpi_read_binary(&ec->privateKey->value, privOctet.content.data(), privOctet.content.size()) != 0
        || mbedtls_mpi_cmp_int(&ec->privateKey->value, 0) <= 0
        || mbedtls_mpi_cmp_mpi(&ec->privateKey->value, &ec->group->group.N) >= 0) {
        EC_KEY_free_nid_postfix(ec);
        PutError(ErrLibEc, EcRDecodeError);
        return nullptr;
    }
    if (!pubBits.empty()) {
        const unsigned char* cursor = pubBits.data();
        if (!o2i_ECPublicKey_nid_postfix(&ec, &cursor, static_cast<std::int64_t>(pubBits.size()))
            || cursor != pubBits.data() + pubBits.size()) {
            EC_KEY_free_nid_postfix(ec);
            PutError(ErrLibEc, EcRDecodeError);
            return nullptr;
        }
    } else {
        if (privOctet.content.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
            EC_KEY_free_nid_postfix(ec);
            PutError(ErrLibEc, EcRDecodeError);
            return nullptr;
        }
        Bignum* privBn = BN_bin2bn_nid_postfix(
            privOctet.content.data(), static_cast<int>(privOctet.content.size()), nullptr);
        if (!privBn) {
            EC_KEY_free_nid_postfix(ec);
            return nullptr;
        }
        const int mulOk = EC_POINT_mul_nid_postfix(ec->group, ec->publicKey, privBn, nullptr, nullptr, nullptr);
        BN_clear_free_nid_postfix(reinterpret_cast<LibreSsl3Bignum*>(privBn));
        if (!mulOk) {
            EC_KEY_free_nid_postfix(ec);
            PutError(ErrLibEc, EcRDecodeError);
            return nullptr;
        }
        ec->encodingFlags |= EcNoPublicKeyFlag;
    }
    if (!EC_KEY_check_key_nid_postfix(ec)) {
        EC_KEY_free_nid_postfix(ec);
        PutError(ErrLibEc, EcRDecodeError);
        return nullptr;
    }
    input = remaining;
    return ec;
}

bool EncodeEcPrivateKey(const EcKey* ec, int& curveOut, std::vector<unsigned char>& out) {
    if (!ec || !ec->group) return false;
    curveOut = ec->group->curve.nid;
    if (CurveOid(curveOut).empty()) return false;
    const bool writePublicKey = (ec->encodingFlags & EcNoPublicKeyFlag) == 0;
    if (!ec->privateKey || (writePublicKey && !ec->publicKey)) {
        PutError(ErrLibEc, ErrRPassedNullParameter);
        PutError(ErrLibEc, ErrREcLib);
        return false;
    }
    std::vector<unsigned char> privBytes(mbedtls_mpi_size(&ec->privateKey->value));
    if (mbedtls_mpi_write_binary(&ec->privateKey->value, privBytes.data(), privBytes.size()) != 0) return false;

    std::vector<unsigned char> body;
    Append(body, EncodeSmallInteger(1));
    Append(body, Wrap(0x04, privBytes));

    if (writePublicKey) {
        const std::size_t pubLen = EC_POINT_point2oct_nid_postfix(
            ec->group, ec->publicKey, ec->conversionForm, nullptr, 0, nullptr);
        if (pubLen == 0) return false;
        std::vector<unsigned char> bitString(1 + pubLen);
        bitString[0] = 0;
        if (EC_POINT_point2oct_nid_postfix(
                ec->group, ec->publicKey, ec->conversionForm, bitString.data() + 1, pubLen, nullptr)
            != pubLen)
            return false;
        Append(body, Wrap(0xa1, Wrap(0x03, bitString)));
    }
    out = Wrap(0x30, body);
    return true;
}

Asn1Object_nid_no_patch* CreateOidObject(std::span<const unsigned char> oidBytes, int nid) {
    if (oidBytes.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) return nullptr;
    auto* obj = static_cast<Asn1Object_nid_no_patch*>(calloc_nid_postfix(1, sizeof(Asn1Object_nid_no_patch)));
    if (!obj) {
        PutError(ErrLibAsn1, ErrRMallocFailure);
        return nullptr;
    }
    if (!oidBytes.empty()) {
        auto* data = static_cast<unsigned char*>(malloc_nid_postfix(oidBytes.size()));
        if (!data) {
            free_nid_postfix(obj);
            PutError(ErrLibAsn1, ErrRMallocFailure);
            return nullptr;
        }
        std::memcpy(data, oidBytes.data(), oidBytes.size());
        obj->data = data;
    }
    obj->nid = nid;
    obj->length = static_cast<int>(oidBytes.size());
    obj->flags = Asn1ObjDynamic | Asn1ObjDynamicData;
    return obj;
}

bool ValidSpan(const void* pointer, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!pointer) return false;
    const auto address = reinterpret_cast<std::uintptr_t>(pointer);
    return bytes - 1 <= std::numeric_limits<std::uintptr_t>::max() - address;
}

bool CopyGuestIn(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(source, bytes)) return false;
    const int savedErrno = errno;
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

bool CopyGuestOut(void* destination, const void* source, std::size_t bytes) {
    if (bytes == 0) return true;
    if (!ValidSpan(destination, bytes)) return false;
    const int savedErrno = errno;
    const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
    errno = savedErrno;
    return copied;
}

template<typename T>
void CopyGuestStruct(const T* source, T& destination, const char* message) {
    if (!CopyGuestIn(&destination, source, sizeof(T))) throw std::invalid_argument(message);
}

void CopyGuestBytes(const unsigned char* source, std::size_t bytes, std::vector<unsigned char>& destination, const char* message) {
    destination.clear();
    if (bytes == 0) return;
    if (!ValidSpan(source, bytes)) throw std::invalid_argument(message);
    bool readable = false;
    {
        const int savedErrno = errno;
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(source, bytes);
        readable = GuestReadable_nid_no_patch(source, bytes);
        errno = savedErrno;
    }
    if (!readable) throw std::invalid_argument(message);
    destination.resize(bytes);
    const int savedErrno = errno;
    const bool copied = GuestCopyInUnsynced_nid_no_patch(destination.data(), source, bytes);
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(message);
}

void CopyGuestDerObject(
    const unsigned char* source, std::size_t maxLength, std::vector<unsigned char>& destination, const char* message
) {
    destination.clear();
    if (maxLength < 2) return;
    unsigned char header[2]{};
    if (!CopyGuestIn(header, source, sizeof(header))) throw std::invalid_argument(message);
    destination.assign(header, header + sizeof(header));
    std::size_t offset = 2;
    std::size_t contentLength = header[1];
    if (contentLength & 0x80) {
        const std::size_t count = contentLength & 0x7f;
        if (count == 0 || maxLength - offset < count) return;
        std::array<unsigned char, 127> lengthBytes{};
        if (!CopyGuestIn(lengthBytes.data(), source + offset, count)) throw std::invalid_argument(message);
        destination.insert(destination.end(), lengthBytes.data(), lengthBytes.data() + count);
        offset += count;
        std::size_t index = 0;
        while (index < count && lengthBytes[index] == 0) ++index;
        if (count - index > sizeof(std::size_t)) return;
        contentLength = 0;
        for (; index < count; ++index) contentLength = (contentLength << 8) | lengthBytes[index];
        if (contentLength > static_cast<std::size_t>(std::numeric_limits<std::int64_t>::max())) return;
    }
    if (contentLength > maxLength - offset) return;
    if (contentLength == 0) return;
    const unsigned char* const body = source + offset;
    if (!ValidSpan(body, contentLength)) throw std::invalid_argument(message);
    bool readable = false;
    {
        const int savedErrno = errno;
        GuestArena::GuestArenaPrepareHostRead_nid_no_patch(body, contentLength);
        readable = GuestReadable_nid_no_patch(body, contentLength);
        errno = savedErrno;
    }
    if (!readable) throw std::invalid_argument(message);
    destination.resize(offset + contentLength);
    const int savedErrno = errno;
    const bool copied = GuestCopyInUnsynced_nid_no_patch(destination.data() + offset, body, contentLength);
    errno = savedErrno;
    if (!copied) throw std::invalid_argument(message);
}

bool ReadGuestAsn1StringBytes(const Asn1String* string, std::vector<unsigned char>& out, const char* message) {
    Asn1String local{};
    CopyGuestStruct(string, local, message);
    if (local.length < 0 || (!local.data && local.length > 0)) return false;
    CopyGuestBytes(local.data, static_cast<std::size_t>(local.length), out, message);
    return true;
}

bool ReadGuestOidBytes(const void* objectPointer, std::vector<unsigned char>& out, const char* message) {
    Asn1Object_nid_no_patch local{};
    CopyGuestStruct(static_cast<const Asn1Object_nid_no_patch*>(objectPointer), local, message);
    if (!local.data || local.length <= 0) return false;
    CopyGuestBytes(local.data, static_cast<std::size_t>(local.length), out, message);
    return true;
}

class CheckedWrite {
public:
    bool Open(void* target, std::size_t size) {
        if (!ValidSpan(target, size)) return false;
        const int savedErrno = errno;
        writeGuard.emplace(target, size);
        const bool ok = writeGuard->Open() && GuestWritable_nid_no_patch(target, size);
        errno = savedErrno;
        if (!ok) {
            writeGuard.reset();
            return false;
        }
        destination = target;
        bytes = size;
        return true;
    }

    bool Write(const void* source) const {
        if (!destination) return false;
        const int savedErrno = errno;
        const bool copied = GuestCopyOut_nid_no_patch(destination, source, bytes);
        errno = savedErrno;
        return copied;
    }

private:
    std::optional<GuestArena::HostWrite> writeGuard;
    void* destination = nullptr;
    std::size_t bytes = 0;
};

template<typename T>
void CommitDecodedOutput(
    T** output, T* decoded, void (APS5_VABI* freeValue)(T*),
    const unsigned char** input, const unsigned char* advanced, const char* message
) {
    struct DecodedGuard {
        T* value;
        void (APS5_VABI* release)(T*);
        ~DecodedGuard() {
            if (value) release(value);
        }
    } guard{decoded, freeValue};

    if (!output) {
        if (input && !CopyGuestOut(input, &advanced, sizeof(advanced))) throw std::invalid_argument(message);
        guard.value = nullptr;
        return;
    }
    T* previous = nullptr;
    if (!CopyGuestIn(&previous, output, sizeof(previous))) throw std::invalid_argument(message);
    if (input) {
        const unsigned char* previousInput = nullptr;
        if (!CopyGuestIn(&previousInput, input, sizeof(previousInput))) throw std::invalid_argument(message);
        CheckedWrite outputWrite;
        CheckedWrite inputWrite;
        if (!outputWrite.Open(output, sizeof(decoded)) || !inputWrite.Open(input, sizeof(advanced)))
            throw std::invalid_argument(message);
        if (!inputWrite.Write(&advanced)) throw std::invalid_argument(message);
        if (!outputWrite.Write(&decoded)) {
            inputWrite.Write(&previousInput);
            throw std::invalid_argument(message);
        }
    } else {
        if (!CopyGuestOut(output, &decoded, sizeof(decoded))) throw std::invalid_argument(message);
    }
    guard.value = nullptr;
    if (previous) freeValue(previous);
}

void FreeAlgor(LibreSsl3X509Algor* algor) {
    if (!algor) return;
    LibreSsl3X509Algor local{};
    CopyGuestStruct(algor, local, "PKCS8_PRIV_KEY_INFO_free: unreadable algorithm");
    ASN1_OBJECT_free_nid_postfix(static_cast<Asn1Object_nid_no_patch*>(local.algorithm));
    ASN1_TYPE_free_nid_postfix(reinterpret_cast<Asn1Type*>(local.parameter));
    free_nid_postfix(algor);
}

void FreePkcs8(LibreSsl3Pkcs8PrivKeyInfo* info) {
    if (!info) return;
    LibreSsl3Pkcs8PrivKeyInfo local{};
    CopyGuestStruct(info, local, "PKCS8_PRIV_KEY_INFO_free: unreadable PKCS8_PRIV_KEY_INFO");
    constexpr std::array<unsigned char, sizeof(LibreSsl3Pkcs8PrivKeyInfo)> zeros{};
    if (!CopyGuestOut(info, zeros.data(), zeros.size()))
        throw std::invalid_argument("PKCS8_PRIV_KEY_INFO_free: unwritable PKCS8_PRIV_KEY_INFO");
    ASN1_INTEGER_free_nid_postfix(local.version);
    FreeAlgor(local.algorithm);
    ASN1_OCTET_STRING_free_nid_postfix(local.privateKey);
    ASN1_OCTET_STRING_free_nid_postfix(static_cast<Asn1String*>(local.attributes));
    free_nid_postfix(info);
}

LibreSsl3X509Algor* BuildAlgor(
    std::span<const unsigned char> oidBytes, int oidNid,
    bool hasNullParam, std::span<const unsigned char> paramOidBytes, int paramNid) {
    auto* algor = static_cast<LibreSsl3X509Algor*>(calloc_nid_postfix(1, sizeof(LibreSsl3X509Algor)));
    if (!algor) {
        PutError(ErrLibAsn1, ErrRMallocFailure);
        return nullptr;
    }
    algor->algorithm = CreateOidObject(oidBytes, oidNid);
    if (!algor->algorithm) {
        free_nid_postfix(algor);
        return nullptr;
    }
    if (hasNullParam || !paramOidBytes.empty()) {
        algor->parameter = static_cast<LibreSsl3Asn1Type*>(calloc_nid_postfix(1, sizeof(LibreSsl3Asn1Type)));
        if (!algor->parameter) {
            FreeAlgor(algor);
            PutError(ErrLibAsn1, ErrRMallocFailure);
            return nullptr;
        }
        if (hasNullParam) {
            algor->parameter->type = Asn1TypeNull;
        } else {
            algor->parameter->type = Asn1TypeObject;
            algor->parameter->value = CreateOidObject(paramOidBytes, paramNid);
            if (!algor->parameter->value) {
                FreeAlgor(algor);
                return nullptr;
            }
        }
    }
    return algor;
}

LibreSsl3Pkcs8PrivKeyInfo* NewPkcs8(
    LibreSsl3X509Algor* algor, std::span<const unsigned char> version,
    std::span<const unsigned char> key, std::span<const unsigned char> attributesContent) {
    if (version.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())
        || key.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())
        || attributesContent.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        FreeAlgor(algor);
        return nullptr;
    }
    auto* info = static_cast<LibreSsl3Pkcs8PrivKeyInfo*>(
        calloc_nid_postfix(1, sizeof(LibreSsl3Pkcs8PrivKeyInfo)));
    if (!info) {
        FreeAlgor(algor);
        PutError(ErrLibAsn1, ErrRMallocFailure);
        return nullptr;
    }
    info->algorithm = algor;
    info->version = static_cast<Asn1String*>(calloc_nid_postfix(1, sizeof(Asn1String)));
    info->privateKey = static_cast<Asn1String*>(calloc_nid_postfix(1, sizeof(Asn1String)));
    if (!info->version || !info->privateKey) {
        FreePkcs8(info);
        PutError(ErrLibAsn1, ErrRMallocFailure);
        return nullptr;
    }
    info->version->type = Asn1TypeInteger;
    if (!ASN1_STRING_set_nid_postfix(info->version, version.data(), static_cast<int>(version.size()))) {
        FreePkcs8(info);
        return nullptr;
    }
    info->privateKey->type = Asn1TypeOctetString;
    if (!ASN1_STRING_set_nid_postfix(info->privateKey, key.data(), static_cast<int>(key.size()))) {
        FreePkcs8(info);
        return nullptr;
    }
    if (!attributesContent.empty()) {
        auto* attrs = static_cast<Asn1String*>(calloc_nid_postfix(1, sizeof(Asn1String)));
        if (!attrs) {
            FreePkcs8(info);
            PutError(ErrLibAsn1, ErrRMallocFailure);
            return nullptr;
        }
        attrs->type = 0xa0;
        info->attributes = attrs;
        if (!ASN1_STRING_set_nid_postfix(
                attrs, attributesContent.data(), static_cast<int>(attributesContent.size()))) {
            FreePkcs8(info);
            return nullptr;
        }
    }
    return info;
}

LibreSsl3X509Algor* DecodePkcs8Algor(std::span<const unsigned char> body) {
    Tlv oid{};
    if (!SequencePrimitiveTlv(body, 0x06, oid)) return nullptr;
    int oidNid = 0;
    if (IsOid(oid.content, RsaOid)) oidNid = RsaType;
    else if (IsOid(oid.content, EcPublicKeyOid)) oidNid = EcType;

    bool hasNullParam = false;
    std::span<const unsigned char> paramOidBytes{};
    int paramNid = 0;
    if (!body.empty()) {
        Tlv param{};
        if (!ReadTlv(body, param)) {
            PutError(ErrLibAsn1, ErrRNestedAsn1Error);
            return nullptr;
        }
        if (!body.empty()) {
            PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
            PutError(ErrLibAsn1, ErrRNestedAsn1Error);
            return nullptr;
        }
        if (param.tag == 0x05 && param.content.empty()) {
            hasNullParam = true;
        } else if (param.tag == 0x06) {
            paramOidBytes = param.content;
            paramNid = CurveFromOid(paramOidBytes);
        } else {
            PutError(ErrLibAsn1, Asn1RWrongTag);
            PutError(ErrLibAsn1, ErrRNestedAsn1Error);
            return nullptr;
        }
    }
    return BuildAlgor(oid.content, oidNid, hasNullParam, paramOidBytes, paramNid);
}

constexpr int ErrLibPkcs12 = 35;
constexpr int EvpRBadDecrypt = 100;
constexpr int EvpRUnsupportedCipher = 107;
constexpr int EvpRWrongFinalBlockLength = 109;
constexpr int EvpRDecodeError = 114;
constexpr int EvpRKeygenFailure = 120;
constexpr int EvpRUnknownPbeAlgorithm = 121;
constexpr int EvpRCipherParameterError = 122;
constexpr int EvpRUnsupportedKeylength = 123;
constexpr int EvpRUnsupportedKeyDerivationFunction = 124;
constexpr int EvpRUnsupportedPrf = 125;
constexpr int EvpRUnsupportedSaltType = 126;
constexpr int EvpRUnsupportedNumberOfRounds = 135;
constexpr int Asn1RDataIsWrong = 109;
constexpr int Pkcs12RDecodeError = 101;
constexpr int Pkcs12RAlgorCipherInitError = 115;
constexpr int Pkcs12RCipherFinalError = 116;
constexpr int Pkcs12RPbeCryptError = 117;

constexpr unsigned char Pkcs5Prefix[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05};
constexpr unsigned char Pkcs12PbePrefix[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x0c, 0x01};
constexpr unsigned char HmacPrefix[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x02};
constexpr unsigned char NistAesPrefix[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01};
constexpr unsigned char NistHashPrefix[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x02};
constexpr unsigned char DesEde3CbcOid[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x03, 0x07};
constexpr unsigned char DesCbcOid[] = {0x2b, 0x0e, 0x03, 0x02, 0x07};

bool OidWithSuffix(std::span<const unsigned char> oid, std::span<const unsigned char> prefix, unsigned char& suffix) {
    if (oid.size() != prefix.size() + 1 || !std::equal(prefix.begin(), prefix.end(), oid.begin())) return false;
    suffix = oid.back();
    return true;
}

struct Pkcs8Algorithm {
    std::span<const unsigned char> oid;
    std::optional<Tlv> parameter;
};

bool DecodeAnyAlgorithm(std::span<const unsigned char> body, Pkcs8Algorithm& algorithm) {
    Tlv oid{};
    if (!SequencePrimitiveTlv(body, 0x06, oid)) return false;
    algorithm.oid = oid.content;
    if (!body.empty()) {
        Tlv parameter{};
        if (!ReadTlv(body, parameter)) {
            PutError(ErrLibAsn1, ErrRNestedAsn1Error);
            return false;
        }
        algorithm.parameter = parameter;
    }
    if (!body.empty()) {
        PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    return true;
}

bool SequenceAlgorithm(std::span<const unsigned char>& body, Pkcs8Algorithm& algorithm) {
    Tlv value{};
    if (!SequencePrimitiveTlv(body, 0x30, value)) return false;
    if (!DecodeAnyAlgorithm(value.content, algorithm)) {
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    return true;
}

bool DecodePbe2Parameters(std::span<const unsigned char> input, Pkcs8Algorithm& keyFunction, Pkcs8Algorithm& encryption) {
    std::span<const unsigned char> body;
    if (!ReadOuterSequence(input, body)) return false;
    if (!SequenceAlgorithm(body, keyFunction) || !SequenceAlgorithm(body, encryption)) return false;
    if (!body.empty()) {
        PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    return true;
}

struct Pbkdf2Parameters {
    Tlv salt{};
    std::span<const unsigned char> iterations;
    std::optional<std::span<const unsigned char>> keyLength;
    std::optional<Pkcs8Algorithm> prf;
};

bool SequenceSignedInteger(std::span<const unsigned char>& body, std::span<const unsigned char>& content) {
    Tlv value{};
    if (!SequencePrimitiveTlv(body, 0x02, value)) return false;
    if (value.content.empty() || (value.content.size() > 1 && ((value.content[0] == 0 && (value.content[1] & 0x80) == 0) ||
                                     (value.content[0] == 0xff && (value.content[1] & 0x80) != 0)))) {
        PutError(ErrLibAsn1, ErrRAsn1LengthMismatch);
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    content = value.content;
    return true;
}

bool DecodePbkdf2Parameters(std::span<const unsigned char> input, Pbkdf2Parameters& parameters) {
    std::span<const unsigned char> body;
    if (!ReadOuterSequence(input, body)) return false;
    if (body.empty()) {
        PutError(ErrLibAsn1, Asn1RFieldMissing);
        return false;
    }
    if (!ReadTlv(body, parameters.salt)) {
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    if (parameters.salt.tag != 0x04 && parameters.salt.tag != 0x30) {
        PutError(ErrLibAsn1, Asn1RWrongTag);
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    if (parameters.salt.tag == 0x30) {
        Pkcs8Algorithm other;
        if (!DecodeAnyAlgorithm(parameters.salt.content, other)) {
            PutError(ErrLibAsn1, ErrRNestedAsn1Error);
            return false;
        }
    }
    if (!SequenceSignedInteger(body, parameters.iterations)) return false;
    if (!body.empty() && body[0] == 0x02) {
        std::span<const unsigned char> keyLength;
        if (!SequenceSignedInteger(body, keyLength)) return false;
        parameters.keyLength = keyLength;
    }
    if (!body.empty()) {
        Pkcs8Algorithm prf;
        if (!SequenceAlgorithm(body, prf)) return false;
        parameters.prf = prf;
    }
    if (!body.empty()) {
        PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    return true;
}

std::int64_t IntegerGet(std::span<const unsigned char> content) {
    const bool negative = (content[0] & 0x80) != 0;
    if (content.size() > sizeof(std::int64_t) + (negative ? 0 : 1)) return -1;
    if (content.size() > sizeof(std::int64_t) && content[0] != 0) return -1;
    std::uint64_t magnitude = 0;
    if (negative) {
        std::vector<unsigned char> twos(content.begin(), content.end());
        bool carry = true;
        for (auto it = twos.rbegin(); it != twos.rend(); ++it) {
            *it = static_cast<unsigned char>(~*it);
            if (carry) carry = ++*it == 0;
        }
        for (unsigned char byte : twos) magnitude = (magnitude << 8) | byte;
    } else {
        for (unsigned char byte : content) magnitude = (magnitude << 8) | byte;
    }
    if (magnitude > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) return -1;
    return negative ? -static_cast<std::int64_t>(magnitude) : static_cast<std::int64_t>(magnitude);
}

enum class Pkcs8Cipher { AesCbc, DesCbc, DesEde3Cbc };

struct Pkcs8CipherChoice {
    Pkcs8Cipher kind;
    int keyLength;
    int ivLength;
};

std::optional<Pkcs8CipherChoice> CipherFromOid(std::span<const unsigned char> oid) {
    unsigned char suffix = 0;
    if (OidWithSuffix(oid, NistAesPrefix, suffix)) {
        if (suffix == 0x02) return Pkcs8CipherChoice {Pkcs8Cipher::AesCbc, 16, 16};
        if (suffix == 0x16) return Pkcs8CipherChoice {Pkcs8Cipher::AesCbc, 24, 16};
        if (suffix == 0x2a) return Pkcs8CipherChoice {Pkcs8Cipher::AesCbc, 32, 16};
    }
    if (IsOid(oid, DesEde3CbcOid)) return Pkcs8CipherChoice {Pkcs8Cipher::DesEde3Cbc, 24, 8};
    if (IsOid(oid, DesCbcOid)) return Pkcs8CipherChoice {Pkcs8Cipher::DesCbc, 8, 8};
    NotImplemented_nid_no_patch("PKCS5_v2_PBE_keyivgen: a PBES2 cipher other than AES-CBC, DES-CBC and DES-EDE3-CBC");
}

const EvpMd* PrfDigest(const std::optional<Pkcs8Algorithm>& prf) {
    unsigned char suffix = 0x07;
    if (prf) {
        if (OidWithSuffix(prf->oid, NistHashPrefix, suffix) && suffix >= 0x0d && suffix <= 0x10)
            NotImplemented_nid_no_patch("PKCS5_v2_PBKDF2_keyivgen: an HMAC-SHA3 PRF");
        if (!OidWithSuffix(prf->oid, HmacPrefix, suffix)) return nullptr;
    }
    switch (suffix) {
    case 0x06: return reinterpret_cast<const EvpMd*>(EVP_md5_nid_postfix());
    case 0x07: return reinterpret_cast<const EvpMd*>(EVP_sha1_nid_postfix());
    case 0x08: return reinterpret_cast<const EvpMd*>(EVP_sha224_nid_postfix());
    case 0x09: return reinterpret_cast<const EvpMd*>(EVP_sha256_nid_postfix());
    case 0x0a: return EVP_sha384_nid_postfix();
    case 0x0b: return EVP_sha512_nid_postfix();
    case 0x0c: NotImplemented_nid_no_patch("PKCS5_v2_PBKDF2_keyivgen: an HMAC-SHA512/224 PRF");
    case 0x0d: return EVP_sha512_256_nid_postfix();
    default: return nullptr;
    }
}

bool PbeFailure(int reason) {
    PutError(ErrLibEvp, reason);
    PutError(ErrLibEvp, EvpRKeygenFailure);
    PutError(ErrLibPkcs12, Pkcs12RAlgorCipherInitError);
    PutError(ErrLibPkcs12, Pkcs12RPbeCryptError);
    return false;
}

bool DecryptCbc(const Pkcs8CipherChoice& cipher, const unsigned char* key, unsigned char* iv, std::vector<unsigned char>& data) {
    int status = 0;
    if (cipher.kind == Pkcs8Cipher::AesCbc) {
        mbedtls_aes_context context;
        mbedtls_aes_init(&context);
        status = mbedtls_aes_setkey_dec(&context, key, static_cast<unsigned int>(cipher.keyLength * 8));
        if (status == 0) status = mbedtls_aes_crypt_cbc(&context, MBEDTLS_AES_DECRYPT, data.size(), iv, data.data(), data.data());
        mbedtls_aes_free(&context);
    } else if (cipher.kind == Pkcs8Cipher::DesCbc) {
        mbedtls_des_context context;
        mbedtls_des_init(&context);
        status = mbedtls_des_setkey_dec(&context, key);
        if (status == 0) status = mbedtls_des_crypt_cbc(&context, MBEDTLS_DES_DECRYPT, data.size(), iv, data.data(), data.data());
        mbedtls_des_free(&context);
    } else {
        mbedtls_des3_context context;
        mbedtls_des3_init(&context);
        status = mbedtls_des3_set3key_dec(&context, key);
        if (status == 0) status = mbedtls_des3_crypt_cbc(&context, MBEDTLS_DES_DECRYPT, data.size(), iv, data.data(), data.data());
        mbedtls_des3_free(&context);
    }
    return status == 0;
}

bool EncryptCbc(const Pkcs8CipherChoice& cipher, const unsigned char* key, unsigned char* iv, std::vector<unsigned char>& data) {
    int status = 0;
    if (cipher.kind == Pkcs8Cipher::AesCbc) {
        mbedtls_aes_context context;
        mbedtls_aes_init(&context);
        status = mbedtls_aes_setkey_enc(&context, key, static_cast<unsigned int>(cipher.keyLength * 8));
        if (status == 0) status = mbedtls_aes_crypt_cbc(&context, MBEDTLS_AES_ENCRYPT, data.size(), iv, data.data(), data.data());
        mbedtls_aes_free(&context);
    } else if (cipher.kind == Pkcs8Cipher::DesCbc) {
        mbedtls_des_context context;
        mbedtls_des_init(&context);
        status = mbedtls_des_setkey_enc(&context, key);
        if (status == 0) status = mbedtls_des_crypt_cbc(&context, MBEDTLS_DES_ENCRYPT, data.size(), iv, data.data(), data.data());
        mbedtls_des_free(&context);
    } else {
        mbedtls_des3_context context;
        mbedtls_des3_init(&context);
        status = mbedtls_des3_set3key_enc(&context, key);
        if (status == 0) status = mbedtls_des3_crypt_cbc(&context, MBEDTLS_DES_ENCRYPT, data.size(), iv, data.data(), data.data());
        mbedtls_des3_free(&context);
    }
    return status == 0;
}

struct Pkcs8CipherForNid {
    int nid;
    Pkcs8CipherChoice choice;
    std::span<const unsigned char> oid;
};

constexpr unsigned char Aes128CbcOid[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x02};
constexpr unsigned char Aes192CbcOid[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x16};
constexpr unsigned char Aes256CbcOid[] = {0x60, 0x86, 0x48, 0x01, 0x65, 0x03, 0x04, 0x01, 0x2a};
constexpr unsigned char Pbkdf2Oid[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0c};
constexpr unsigned char Pbes2Oid[] = {0x2a, 0x86, 0x48, 0x86, 0xf7, 0x0d, 0x01, 0x05, 0x0d};
constexpr int Pkcs5SaltLength = 8;
constexpr unsigned char Pkcs5DefaultIterations[] = {0x08, 0x00};

std::optional<Pkcs8CipherForNid> Pbes2CipherForNid(int nid) {
    switch (nid) {
    case 419: return Pkcs8CipherForNid {nid, {Pkcs8Cipher::AesCbc, 16, 16}, Aes128CbcOid};
    case 423: return Pkcs8CipherForNid {nid, {Pkcs8Cipher::AesCbc, 24, 16}, Aes192CbcOid};
    case 427: return Pkcs8CipherForNid {nid, {Pkcs8Cipher::AesCbc, 32, 16}, Aes256CbcOid};
    case 31: return Pkcs8CipherForNid {nid, {Pkcs8Cipher::DesCbc, 8, 8}, DesCbcOid};
    case 44: return Pkcs8CipherForNid {nid, {Pkcs8Cipher::DesEde3Cbc, 24, 8}, DesEde3CbcOid};
    default: return std::nullopt;
    }
}

bool DecryptPbes2(std::span<const unsigned char> parameter, std::optional<unsigned char> parameterTag, const char* password,
    int passwordLength, std::span<const unsigned char> encrypted, std::vector<unsigned char>& plain) {
    if (parameterTag != 0x30) return PbeFailure(EvpRDecodeError);
    Pkcs8Algorithm keyFunction;
    Pkcs8Algorithm encryption;
    if (!DecodePbe2Parameters(parameter, keyFunction, encryption)) return PbeFailure(EvpRDecodeError);
    unsigned char suffix = 0;
    if (!OidWithSuffix(keyFunction.oid, Pkcs5Prefix, suffix) || suffix != 0x0c) return PbeFailure(EvpRUnsupportedKeyDerivationFunction);
    const Pkcs8CipherChoice cipher = *CipherFromOid(encryption.oid);
    std::array<unsigned char, 16> iv {};
    if (encryption.parameter) {
        if (encryption.parameter->tag != 0x04) {
            PutError(ErrLibAsn1, Asn1RDataIsWrong);
            return PbeFailure(EvpRCipherParameterError);
        }
        if (encryption.parameter->content.size() != static_cast<std::size_t>(cipher.ivLength)) return PbeFailure(EvpRCipherParameterError);
        std::copy(encryption.parameter->content.begin(), encryption.parameter->content.end(), iv.begin());
    }
    if (!keyFunction.parameter || keyFunction.parameter->tag != 0x30) return PbeFailure(EvpRDecodeError);
    Pbkdf2Parameters kdf;
    const std::vector<unsigned char> kdfEncoded = Wrap(0x30, keyFunction.parameter->content);
    if (!DecodePbkdf2Parameters(kdfEncoded, kdf)) return PbeFailure(EvpRDecodeError);
    if (kdf.keyLength && IntegerGet(*kdf.keyLength) != cipher.keyLength) return PbeFailure(EvpRUnsupportedKeylength);
    const EvpMd* digest = PrfDigest(kdf.prf);
    if (digest == nullptr) return PbeFailure(EvpRUnsupportedPrf);
    if (kdf.salt.tag != 0x04) return PbeFailure(EvpRUnsupportedSaltType);
    const int iterations = static_cast<int>(IntegerGet(kdf.iterations));
    if (iterations <= 0) return PbeFailure(EvpRUnsupportedNumberOfRounds);
    if (kdf.salt.content.size() > static_cast<std::size_t>(std::numeric_limits<int>::max()))
        NotImplemented_nid_no_patch("PKCS5_v2_PBKDF2_keyivgen: a salt over INT_MAX bytes");
    std::array<unsigned char, 32> key {};
    struct KeyWipe {
        std::array<unsigned char, 32>& key;
        ~KeyWipe() { std::fill(key.begin(), key.end(), static_cast<unsigned char>(0)); }
    } keyWipe {key};
    if (PKCS5_PBKDF2_HMAC_nid_postfix(password, passwordLength, kdf.salt.content.data(), static_cast<int>(kdf.salt.content.size()),
            iterations, digest, cipher.keyLength, key.data()) != 1) {
        PutError(ErrLibEvp, EvpRKeygenFailure);
        PutError(ErrLibPkcs12, Pkcs12RAlgorCipherInitError);
        PutError(ErrLibPkcs12, Pkcs12RPbeCryptError);
        return false;
    }
    const std::size_t block = static_cast<std::size_t>(cipher.ivLength);
    if (encrypted.empty() || encrypted.size() % block != 0) {
        PutError(ErrLibEvp, EvpRWrongFinalBlockLength);
        PutError(ErrLibPkcs12, Pkcs12RCipherFinalError);
        PutError(ErrLibPkcs12, Pkcs12RPbeCryptError);
        return false;
    }
    plain.assign(encrypted.begin(), encrypted.end());
    if (!DecryptCbc(cipher, key.data(), iv.data(), plain)) throw std::runtime_error("PKCS8_decrypt: the cipher failed");
    const std::size_t padding = plain.back();
    bool valid = padding != 0 && padding <= block;
    for (std::size_t index = 1; valid && index <= padding; ++index) valid = plain[plain.size() - index] == padding;
    if (!valid) {
        std::fill(plain.begin(), plain.end(), static_cast<unsigned char>(0));
        PutError(ErrLibEvp, EvpRBadDecrypt);
        PutError(ErrLibPkcs12, Pkcs12RCipherFinalError);
        PutError(ErrLibPkcs12, Pkcs12RPbeCryptError);
        return false;
    }
    plain.resize(plain.size() - padding);
    return true;
}

LibreSsl3Pkcs8PrivKeyInfo* DecodePkcs8(std::span<const unsigned char>& input) {
    std::span<const unsigned char> remaining = input;
    std::span<const unsigned char> body;
    std::span<const unsigned char> version;
    Tlv algorithm{};
    Tlv privateKey{};
    if (!ReadOuterSequence(remaining, body)) return nullptr;
    if (!SequenceInteger(body, version, IntegerKind::Asn1Integer)) return nullptr;
    if (!SequencePrimitiveTlv(body, 0x30, algorithm)) return nullptr;
    auto* algor = DecodePkcs8Algor(algorithm.content);
    if (!algor) {
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return nullptr;
    }
    if (!SequencePrimitiveTlv(body, 0x04, privateKey)) {
        FreeAlgor(algor);
        return nullptr;
    }
    std::span<const unsigned char> attrsContent{};
    if (!body.empty() && body[0] == 0xa0) {
        Tlv attributes{};
        if (!Next(body, 0xa0, attributes) || !ValidateTlvSequence(attributes.content)) {
            FreeAlgor(algor);
            PutError(ErrLibAsn1, ErrRNestedAsn1Error);
            return nullptr;
        }
        attrsContent = attributes.content;
    }
    if (!body.empty()) {
        FreeAlgor(algor);
        PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return nullptr;
    }
    auto* info = NewPkcs8(algor, version, privateKey.content, attrsContent);
    if (!info) return nullptr;
    input = remaining;
    return info;
}

std::vector<unsigned char> EncodePkcs8(const LibreSsl3Pkcs8PrivKeyInfo* info) {
    if (!info) return {};
    LibreSsl3Pkcs8PrivKeyInfo localInfo{};
    CopyGuestStruct(info, localInfo, "i2d_PKCS8_PRIV_KEY_INFO: unreadable PKCS8_PRIV_KEY_INFO");
    if (!localInfo.version || !localInfo.algorithm || !localInfo.privateKey) return {};
    LibreSsl3X509Algor localAlgor{};
    CopyGuestStruct(localInfo.algorithm, localAlgor, "i2d_PKCS8_PRIV_KEY_INFO: unreadable algorithm");
    if (!localAlgor.algorithm) return {};

    std::vector<unsigned char> oidBytes;
    if (!ReadGuestOidBytes(localAlgor.algorithm, oidBytes, "i2d_PKCS8_PRIV_KEY_INFO: unreadable algorithm OID")) return {};
    std::vector<unsigned char> keyBytes;
    if (!ReadGuestAsn1StringBytes(localInfo.privateKey, keyBytes, "i2d_PKCS8_PRIV_KEY_INFO: unreadable private key")) return {};
    Asn1String localVersion{};
    CopyGuestStruct(localInfo.version, localVersion, "i2d_PKCS8_PRIV_KEY_INFO: unreadable version");
    std::vector<unsigned char> verBytes;
    if (localVersion.length > 0) {
        if (!localVersion.data) return {};
        CopyGuestBytes(localVersion.data, static_cast<std::size_t>(localVersion.length), verBytes,
                       "i2d_PKCS8_PRIV_KEY_INFO: unreadable version bytes");
    }

    std::vector<unsigned char> body;
    Append(body, EncodeInteger(verBytes));

    std::vector<unsigned char> algorithm;
    Append(algorithm, Wrap(0x06, oidBytes));
    if (localAlgor.parameter) {
        LibreSsl3Asn1Type localParam{};
        CopyGuestStruct(localAlgor.parameter, localParam, "i2d_PKCS8_PRIV_KEY_INFO: unreadable algorithm parameter");
        if (localParam.type == Asn1TypeNull) {
            Append(algorithm, Wrap(0x05, {}));
        } else if (localParam.type == Asn1TypeObject && localParam.value) {
            std::vector<unsigned char> paramOidBytes;
            if (!ReadGuestOidBytes(localParam.value, paramOidBytes,
                                   "i2d_PKCS8_PRIV_KEY_INFO: unreadable parameter OID"))
                return {};
            Append(algorithm, Wrap(0x06, paramOidBytes));
        } else {
            return {};
        }
    }
    Append(body, Wrap(0x30, algorithm));
    Append(body, Wrap(0x04, keyBytes));
    if (localInfo.attributes) {
        std::vector<unsigned char> attrsBytes;
        if (!ReadGuestAsn1StringBytes(static_cast<const Asn1String*>(localInfo.attributes), attrsBytes,
                                      "i2d_PKCS8_PRIV_KEY_INFO: unreadable attributes"))
            return {};
        Append(body, Wrap(0xa0, attrsBytes));
    }
    return Wrap(0x30, body);
}

bool ReadExactBytesFromBio(
    LibreSsl::Bio* bio, int (APS5_VABI* readFn)(LibreSsl::Bio*, char*, int),
    unsigned char* dst, std::size_t count
) {
    std::size_t total = 0;
    while (total < count) {
        const int want = static_cast<int>(std::min<std::size_t>(
            count - total, static_cast<std::size_t>(std::numeric_limits<int>::max())));
        const int got = readFn(bio, reinterpret_cast<char*>(dst + total), want);
        if (got <= 0) return false;
        total += static_cast<std::size_t>(got);
    }
    return true;
}

bool ReadSingleDerObjectFromBio(LibreSsl::Bio* bio, std::vector<unsigned char>& result) {
    ERR_clear_error_nid_postfix();
    result.clear();
    if (!bio) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return false;
    }
    LibreSsl::Bio localBio{};
    CopyGuestStruct(bio, localBio, "d2i_bio: unreadable BIO");
    if (!localBio.method) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return false;
    }
    LibreSsl::BioMethod localMethod{};
    CopyGuestStruct(localBio.method, localMethod, "d2i_bio: unreadable BIO method");
    if (!localMethod.read) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return false;
    }
    unsigned char tag = 0;
    const int tagRead = localMethod.read(bio, reinterpret_cast<char*>(&tag), 1);
    if (tagRead == 0) {
        PutError(ErrLibAsn1, Asn1RHeaderTooLong);
        return false;
    }
    if (tagRead < 0) {
        PutError(ErrLibAsn1, Asn1RNotEnoughData);
        return false;
    }
    unsigned char lenByte = 0;
    if (localMethod.read(bio, reinterpret_cast<char*>(&lenByte), 1) <= 0) {
        PutError(ErrLibAsn1, Asn1RNotEnoughData);
        return false;
    }
    result.push_back(tag);
    result.push_back(lenByte);

    std::size_t contentLength = lenByte;
    if (lenByte & 0x80) {
        const std::size_t count = lenByte & 0x7f;
        if (count == 0) {
            PutError(ErrLibAsn1, Asn1RBadObjectHeader);
            return false;
        }
        std::array<unsigned char, 6> lenBytes{};
        if (count > lenBytes.size()) {
            PutError(ErrLibAsn1, Asn1RHeaderTooLong);
            return false;
        }
        if (!ReadExactBytesFromBio(bio, localMethod.read, lenBytes.data(), count)) {
            PutError(ErrLibAsn1, Asn1RNotEnoughData);
            return false;
        }
        result.insert(result.end(), lenBytes.begin(), lenBytes.begin() + static_cast<std::ptrdiff_t>(count));
        contentLength = 0;
        for (std::size_t i = 0; i < count; ++i) contentLength = (contentLength << 8) | lenBytes[i];
    }
    const std::size_t headerSize = result.size();
    if (contentLength > static_cast<std::size_t>(std::numeric_limits<int>::max()) - headerSize) {
        PutError(ErrLibAsn1, Asn1RTooLong);
        return false;
    }
    constexpr std::size_t InitialChunkSize = 16 * 1024;
    constexpr std::size_t MaxChunkSize = 1024 * 1024;
    std::size_t offset = headerSize;
    std::size_t remaining = contentLength;
    std::size_t chunkMax = InitialChunkSize;
    while (remaining > 0) {
        std::size_t chunk = std::min(remaining, chunkMax);
        result.resize(offset + chunk);
        remaining -= chunk;
        while (chunk > 0) {
            const int got = localMethod.read(
                bio, reinterpret_cast<char*>(result.data() + offset), static_cast<int>(chunk));
            if (got <= 0 || static_cast<std::size_t>(got) > chunk) {
                result.clear();
                PutError(ErrLibAsn1, Asn1RNotEnoughData);
                return false;
            }
            offset += static_cast<std::size_t>(got);
            chunk -= static_cast<std::size_t>(got);
        }
        chunkMax = std::min(chunkMax * 2, MaxChunkSize);
    }
    return true;
}

void FreePreservingErrno(void* pointer) {
    const int savedErrno = errno;
    free_nid_postfix(pointer);
    errno = savedErrno;
}

}

bool ReadDerObjectFromBio_nid_no_patch(LibreSsl::Bio* bio, std::vector<unsigned char>& result) {
    return ReadSingleDerObjectFromBio(bio, result);
}

LibreSsl3EvpPkey* DecodeTraditionalPrivateKey_nid_no_patch(int type, LibreSsl3EvpPkey** output,
    const unsigned char** input, std::int64_t length) {
    if (!input || length < 0) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return nullptr;
    }
    const unsigned char* cursor = nullptr;
    if (!CopyGuestIn(&cursor, input, sizeof(cursor)))
        throw std::invalid_argument("DecodeTraditionalPrivateKey: unreadable input pointer");
    if (!cursor) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return nullptr;
    }
    std::vector<unsigned char> der;
    CopyGuestDerObject(cursor, static_cast<std::size_t>(length), der,
                       "DecodeTraditionalPrivateKey: unreadable DER buffer");
    LibreSsl3EvpPkey* key = nullptr;
    if (type == RsaType) {
        std::span<const unsigned char> remaining(der);
        key = DecodeRsaPkey(remaining, true, true);
        if (!key) PutError(ErrLibRsa, ErrRRsaLib);
    } else if (type == EcType) {
        std::span<const unsigned char> remaining(der);
        EcKey* ec = DecodeEcPrivateKey(remaining, 0, true);
        if (!ec) PutError(ErrLibEc, ErrREcLib);
        if (ec) {
            key = EVP_PKEY_new_nid_disambig1_nid_postfix();
            if (!key || !EVP_PKEY_assign_nid_postfix(key, EcType, ec)) {
                if (key) EVP_PKEY_free_nid_disambig1_nid_postfix(key);
                EC_KEY_free_nid_postfix(ec);
                key = nullptr;
            }
        }
    }
    if (key) {
        CommitDecodedOutput(output, key, EVP_PKEY_free_nid_disambig1_nid_postfix, nullptr, nullptr,
                            "DecodeTraditionalPrivateKey: unwritable output pointer");
        return key;
    }
    std::span<const unsigned char> pkcs8Remaining(der);
    auto* info = DecodePkcs8(pkcs8Remaining);
    if (!info) return nullptr;
    key = EVP_PKCS82PKEY_nid_postfix(info);
    FreePkcs8(info);
    if (key) {
        CommitDecodedOutput(output, key, EVP_PKEY_free_nid_disambig1_nid_postfix, nullptr, nullptr,
                            "DecodeTraditionalPrivateKey: unwritable output pointer");
    }
    return key;
}

extern "C" {

LibreSsl3EvpPkey* APS5_VABI d2i_PUBKEY_nid_postfix(
    LibreSsl3EvpPkey** output, const unsigned char** input, std::int64_t length) {
    if (!input || length < 0) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return nullptr;
    }
    const unsigned char* cursor = nullptr;
    if (!CopyGuestIn(&cursor, input, sizeof(cursor)))
        throw std::invalid_argument("d2i_PUBKEY: unreadable input pointer");
    if (!cursor) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return nullptr;
    }
    std::vector<unsigned char> der;
    CopyGuestDerObject(cursor, static_cast<std::size_t>(length), der, "d2i_PUBKEY: unreadable DER buffer");
    std::span<const unsigned char> remaining(der);
    auto* key = DecodeSpki(remaining);
    if (!key) return nullptr;
    const unsigned char* advanced = cursor + (der.size() - remaining.size());
    CommitDecodedOutput(output, key, EVP_PKEY_free_nid_disambig1_nid_postfix, input, advanced,
                        "d2i_PUBKEY: unwritable output or input pointer");
    return key;
}

LibreSsl3Rsa* APS5_VABI d2i_RSA_PUBKEY_nid_disambig1_nid_postfix(
    LibreSsl3Rsa** output, const unsigned char** input, std::int64_t length) {
    if (!input) APS5_INVALID_ARG_EX;
    if (length < 0) return nullptr;
    const unsigned char* cursor = nullptr;
    if (!CopyGuestIn(&cursor, input, sizeof(cursor)))
        throw std::invalid_argument("d2i_RSA_PUBKEY: unreadable input pointer");
    auto* key = d2i_PUBKEY_nid_postfix(nullptr, &cursor, length);
    if (!key) return nullptr;
    auto* rsa = EVP_PKEY_get1_RSA_nid_disambig1_nid_postfix(key);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    if (!rsa) return nullptr;
    CommitDecodedOutput(output, rsa, RSA_free_nid_disambig1_nid_postfix, input, cursor,
                        "d2i_RSA_PUBKEY: unwritable output or input pointer");
    return rsa;
}

LibreSsl3Pkcs8PrivKeyInfo* APS5_VABI d2i_PKCS8_PRIV_KEY_INFO_nid_postfix(
    LibreSsl3Pkcs8PrivKeyInfo** output, const unsigned char** input, std::int64_t length) {
    if (!input || length < 0) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return nullptr;
    }
    const unsigned char* cursor = nullptr;
    if (!CopyGuestIn(&cursor, input, sizeof(cursor)))
        throw std::invalid_argument("d2i_PKCS8_PRIV_KEY_INFO: unreadable input pointer");
    if (!cursor) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return nullptr;
    }
    std::vector<unsigned char> der;
    CopyGuestDerObject(cursor, static_cast<std::size_t>(length), der,
                       "d2i_PKCS8_PRIV_KEY_INFO: unreadable DER buffer");
    std::span<const unsigned char> remaining(der);
    auto* info = DecodePkcs8(remaining);
    if (!info) return nullptr;
    const unsigned char* advanced = cursor + (der.size() - remaining.size());
    CommitDecodedOutput(output, info, PKCS8_PRIV_KEY_INFO_free_nid_postfix, input, advanced,
                        "d2i_PKCS8_PRIV_KEY_INFO: unwritable output or input pointer");
    return info;
}

LibreSsl3Pkcs8PrivKeyInfo* APS5_VABI d2i_PKCS8_PRIV_KEY_INFO_bio_nid_postfix(
    LibreSsl::Bio* bio, LibreSsl3Pkcs8PrivKeyInfo** output) {
    std::vector<unsigned char> bytes;
    if (!ReadSingleDerObjectFromBio(bio, bytes)) return nullptr;
    const unsigned char* input = bytes.data();
    return d2i_PKCS8_PRIV_KEY_INFO_nid_postfix(output, &input, static_cast<std::int64_t>(bytes.size()));
}

LibreSsl3EvpPkey* APS5_VABI d2i_PrivateKey_bio_nid_postfix(LibreSsl::Bio* bio, LibreSsl3EvpPkey** output) {
    std::vector<unsigned char> bytes;
    if (!ReadSingleDerObjectFromBio(bio, bytes)) return nullptr;

    std::span<const unsigned char> seqSpan(bytes);
    std::span<const unsigned char> seqBody;
    std::size_t elementCount = 0;
    if (ReadOuterSequence(seqSpan, seqBody)) {
        std::span<const unsigned char> counter = seqBody;
        while (!counter.empty()) {
            Tlv item{};
            if (!ReadTlv(counter, item)) {
                elementCount = 0;
                break;
            }
            ++elementCount;
        }
    }
    ERR_clear_error_nid_postfix();

    auto tryPkcs8 = [&](bool putUnsupportedOnDecodeFail) -> LibreSsl3EvpPkey* {
        std::span<const unsigned char> pkcs8Span(bytes);
        auto* info = DecodePkcs8(pkcs8Span);
        if (!info) {
            if (putUnsupportedOnDecodeFail) PutError(ErrLibAsn1, Asn1RUnsupportedPublicKeyType);
            return nullptr;
        }
        auto* key = EVP_PKCS82PKEY_nid_postfix(info);
        FreePkcs8(info);
        if (!key) return nullptr;
        ERR_clear_error_nid_postfix();
        CommitDecodedOutput(output, key, EVP_PKEY_free_nid_disambig1_nid_postfix, nullptr, nullptr,
                            "d2i_PrivateKey_bio: unwritable output pointer");
        return key;
    };

    if (elementCount == 3) return tryPkcs8(true);

    if (elementCount == 4) {
        std::span<const unsigned char> ecSpan(bytes);
        if (auto* ec = DecodeEcPrivateKey(ecSpan, 0, true)) {
            auto* key = EVP_PKEY_new_nid_disambig1_nid_postfix();
            if (!key || !EVP_PKEY_assign_nid_postfix(key, EcType, ec)) {
                if (key) EVP_PKEY_free_nid_disambig1_nid_postfix(key);
                EC_KEY_free_nid_postfix(ec);
                return nullptr;
            }
            CommitDecodedOutput(output, key, EVP_PKEY_free_nid_disambig1_nid_postfix, nullptr, nullptr,
                                "d2i_PrivateKey_bio: unwritable output pointer");
            return key;
        }
        return tryPkcs8(false);
    }

    std::span<const unsigned char> rsaSpan(bytes);
    if (auto* key = DecodeRsaPkey(rsaSpan, true, true)) {
        CommitDecodedOutput(output, key, EVP_PKEY_free_nid_disambig1_nid_postfix, nullptr, nullptr,
                            "d2i_PrivateKey_bio: unwritable output pointer");
        return key;
    }
    PutError(ErrLibRsa, ErrRRsaLib);
    return tryPkcs8(false);
}

int APS5_VABI i2d_PKCS8_PRIV_KEY_INFO_nid_postfix(
    const LibreSsl3Pkcs8PrivKeyInfo* info, unsigned char** output) {
    if (!info) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return -1;
    }
    const auto encoded = EncodePkcs8(info);
    if (encoded.empty() || encoded.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        PutError(ErrLibAsn1, Asn1RBadObjectHeader);
        return -1;
    }
    if (!output) return static_cast<int>(encoded.size());
    unsigned char* target = nullptr;
    if (!CopyGuestIn(&target, output, sizeof(target)))
        throw std::invalid_argument("i2d_PKCS8_PRIV_KEY_INFO: unreadable output pointer");
    unsigned char* next = nullptr;
    unsigned char* allocated = nullptr;
    if (target) {
        if (!CopyGuestOut(target, encoded.data(), encoded.size()))
            throw std::invalid_argument("i2d_PKCS8_PRIV_KEY_INFO: unwritable output buffer");
        next = target + encoded.size();
    } else {
        allocated = static_cast<unsigned char*>(malloc_nid_postfix(encoded.size()));
        if (!allocated) {
            PutError(ErrLibAsn1, ErrRMallocFailure);
            return -1;
        }
        std::memcpy(allocated, encoded.data(), encoded.size());
        next = allocated;
    }
    if (!CopyGuestOut(output, &next, sizeof(next))) {
        if (allocated) FreePreservingErrno(allocated);
        throw std::invalid_argument("i2d_PKCS8_PRIV_KEY_INFO: unwritable output pointer");
    }
    return static_cast<int>(encoded.size());
}

void APS5_VABI PKCS8_PRIV_KEY_INFO_free_nid_postfix(LibreSsl3Pkcs8PrivKeyInfo* info) {
    FreePkcs8(info);
}

LibreSsl3EvpPkey* APS5_VABI EVP_PKCS82PKEY_nid_postfix(const LibreSsl3Pkcs8PrivKeyInfo* info) {
    if (!info) {
        PutError(ErrLibEvp, EvpRUnsupportedPrivateKeyAlgorithm);
        return nullptr;
    }
    LibreSsl3Pkcs8PrivKeyInfo localInfo{};
    CopyGuestStruct(info, localInfo, "EVP_PKCS82PKEY: unreadable PKCS8_PRIV_KEY_INFO");
    if (!localInfo.algorithm || !localInfo.privateKey) {
        PutError(ErrLibEvp, EvpRUnsupportedPrivateKeyAlgorithm);
        return nullptr;
    }
    LibreSsl3X509Algor localAlgor{};
    CopyGuestStruct(localInfo.algorithm, localAlgor, "EVP_PKCS82PKEY: unreadable algorithm");
    if (!localAlgor.algorithm) {
        PutError(ErrLibEvp, EvpRUnsupportedPrivateKeyAlgorithm);
        return nullptr;
    }
    std::vector<unsigned char> keyVec;
    if (!ReadGuestAsn1StringBytes(localInfo.privateKey, keyVec, "EVP_PKCS82PKEY: unreadable private key")) {
        PutError(ErrLibEvp, EvpRUnsupportedPrivateKeyAlgorithm);
        return nullptr;
    }
    std::vector<unsigned char> oidVec;
    if (!ReadGuestOidBytes(localAlgor.algorithm, oidVec, "EVP_PKCS82PKEY: unreadable algorithm OID")) {
        PutError(ErrLibEvp, EvpRUnsupportedAlgorithm);
        PutError(ErrLibEvp, EvpRUnsupportedPrivateKeyAlgorithm);
        return nullptr;
    }
    std::span<const unsigned char> oidSpan(oidVec);
    std::span<const unsigned char> keyBytes(keyVec);

    if (IsOid(oidSpan, RsaOid)) {
        auto* key = DecodeRsaPkey(keyBytes, true, true);
        if (!key) PutError(ErrLibEvp, EvpRPrivateKeyDecodeError);
        return key;
    }
    if (IsOid(oidSpan, EcPublicKeyOid)) {
        int curve = 0;
        if (localAlgor.parameter) {
            LibreSsl3Asn1Type localParam{};
            CopyGuestStruct(localAlgor.parameter, localParam, "EVP_PKCS82PKEY: unreadable algorithm parameter");
            if (localParam.type == Asn1TypeObject && localParam.value) {
                std::vector<unsigned char> curveOidVec;
                if (ReadGuestOidBytes(localParam.value, curveOidVec, "EVP_PKCS82PKEY: unreadable curve OID")) {
                    curve = CurveFromOid(curveOidVec);
                    if (curve == 0) {
                        PutCurveError(curveOidVec);
                        PutError(ErrLibEvp, EvpRPrivateKeyDecodeError);
                        return nullptr;
                    }
                }
            }
        }
        if (curve == 0) {
            PutError(ErrLibEc, EcRDecodeError);
            PutError(ErrLibEvp, EvpRPrivateKeyDecodeError);
            return nullptr;
        }
        auto* ec = DecodeEcPrivateKey(keyBytes, curve, true);
        if (!ec) {
            PutError(ErrLibEc, EcRDecodeError);
            PutError(ErrLibEvp, EvpRPrivateKeyDecodeError);
            return nullptr;
        }
        auto* key = EVP_PKEY_new_nid_disambig1_nid_postfix();
        if (!key || !EVP_PKEY_assign_nid_postfix(key, EcType, ec)) {
            if (key) EVP_PKEY_free_nid_disambig1_nid_postfix(key);
            EC_KEY_free_nid_postfix(ec);
            return nullptr;
        }
        return key;
    }
    PutError(ErrLibEvp, EvpRUnsupportedAlgorithm);
    PutError(ErrLibEvp, EvpRUnsupportedPrivateKeyAlgorithm);
    return nullptr;
}

LibreSsl3Pkcs8PrivKeyInfo* APS5_VABI EVP_PKEY2PKCS8_nid_postfix(const LibreSsl3EvpPkey* key) {
    if (!key) {
        PutError(ErrLibEvp, EvpRUnsupportedPrivateKeyAlgorithm);
        return nullptr;
    }
    LibreSsl3EvpPkey localKey{};
    CopyGuestStruct(key, localKey, "EVP_PKEY2PKCS8: unreadable EVP_PKEY");
    if (!localKey.key || (!localKey.method && localKey.type != EcType)) {
        PutError(ErrLibEvp, EvpRUnsupportedPrivateKeyAlgorithm);
        return nullptr;
    }
    if (localKey.type == RsaType) {
        std::vector<unsigned char> encoded;
        if (!EncodeRsa(static_cast<const LibreSsl3Rsa*>(localKey.key), true, encoded)) {
            PutError(ErrLibEvp, EvpRPrivateKeyEncodeError);
            return nullptr;
        }
        auto* algor = BuildAlgor(RsaOid, RsaType, true, {}, 0);
        if (!algor) return nullptr;
        constexpr std::array<unsigned char, 1> version{0};
        return NewPkcs8(algor, version, encoded, {});
    }
    if (localKey.type == EcType) {
        int curve = 0;
        std::vector<unsigned char> encoded;
        if (!EncodeEcPrivateKey(static_cast<const EcKey*>(localKey.key), curve, encoded)) {
            PutError(ErrLibEvp, EvpRPrivateKeyEncodeError);
            return nullptr;
        }
        const std::span<const unsigned char> curveOid = CurveOid(curve);
        auto* algor = BuildAlgor(EcPublicKeyOid, EcType, false, curveOid, curve);
        if (!algor) return nullptr;
        constexpr std::array<unsigned char, 1> version{0};
        return NewPkcs8(algor, version, encoded, {});
    }
    PutError(ErrLibEvp, EvpRUnsupportedPrivateKeyAlgorithm);
    return nullptr;
}

}

bool DecodeX509Sig_nid_no_patch(const unsigned char* der, std::size_t length, LibreSsl3EncryptedPkcs8& output) {
    std::span<const unsigned char> remaining(der, length);
    std::span<const unsigned char> body;
    Tlv algorithm{};
    Tlv digest{};
    if (!ReadOuterSequence(remaining, body)) return false;
    if (!SequencePrimitiveTlv(body, 0x30, algorithm)) return false;
    Pkcs8Algorithm decoded;
    if (!DecodeAnyAlgorithm(algorithm.content, decoded)) {
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    if (!SequencePrimitiveTlv(body, 0x04, digest)) return false;
    if (!body.empty()) {
        PutError(ErrLibAsn1, Asn1RSequenceLengthMismatch);
        PutError(ErrLibAsn1, ErrRNestedAsn1Error);
        return false;
    }
    output.algorithm.assign(algorithm.content.begin(), algorithm.content.end());
    output.digest.assign(digest.content.begin(), digest.content.end());
    return true;
}

LibreSsl3Pkcs8PrivKeyInfo* DecryptPkcs8_nid_no_patch(const LibreSsl3EncryptedPkcs8& input, const char* password,
    int passwordLength) {
    Pkcs8Algorithm algorithm;
    if (!DecodeAnyAlgorithm(input.algorithm, algorithm)) throw std::logic_error("PKCS8_decrypt: a decoded algorithm no longer parses");
    unsigned char suffix = 0;
    const bool pkcs5 = OidWithSuffix(algorithm.oid, Pkcs5Prefix, suffix);
    if (!pkcs5 || suffix != 0x0d) {
        if ((pkcs5 && (suffix == 0x01 || suffix == 0x03 || suffix == 0x04 || suffix == 0x06 || suffix == 0x0a || suffix == 0x0b ||
                suffix == 0x0c)) ||
            (OidWithSuffix(algorithm.oid, Pkcs12PbePrefix, suffix) && suffix >= 0x01 && suffix <= 0x06))
            NotImplemented_nid_no_patch("EVP_PBE_CipherInit: a PKCS#5 v1, PKCS#12 or bare PBKDF2 algorithm");
        PutError(ErrLibEvp, EvpRUnknownPbeAlgorithm);
        PutError(ErrLibPkcs12, Pkcs12RAlgorCipherInitError);
        PutError(ErrLibPkcs12, Pkcs12RPbeCryptError);
        return nullptr;
    }
    std::span<const unsigned char> parameter;
    std::optional<unsigned char> parameterTag;
    std::vector<unsigned char> parameterEncoded;
    if (algorithm.parameter) {
        parameterTag = algorithm.parameter->tag;
        parameterEncoded = Wrap(0x30, algorithm.parameter->content);
        parameter = parameterEncoded;
    }
    std::vector<unsigned char> plain;
    struct PlainWipe {
        std::vector<unsigned char>& data;
        ~PlainWipe() { std::fill(data.begin(), data.end(), static_cast<unsigned char>(0)); }
    } plainWipe {plain};
    if (!DecryptPbes2(parameter, parameterTag, password, passwordLength, input.digest, plain)) return nullptr;
    std::span<const unsigned char> remaining(plain);
    auto* info = DecodePkcs8(remaining);
    if (info == nullptr) PutError(ErrLibPkcs12, Pkcs12RDecodeError);
    return info;
}

bool EncryptPkcs8_nid_no_patch(const LibreSsl3Pkcs8PrivKeyInfo* info, int cipherNid, const char* password, int passwordLength,
    std::vector<unsigned char>& output) {
    const auto cipher = Pbes2CipherForNid(cipherNid);
    if (!cipher) NotImplemented_nid_no_patch("PKCS5_pbe2_set: a cipher other than AES-CBC, DES-CBC and DES-EDE3-CBC");
    const int plainLength = i2d_PKCS8_PRIV_KEY_INFO_nid_postfix(info, nullptr);
    if (plainLength <= 0) throw std::logic_error("PKCS8_encrypt: the key info does not encode");
    const std::size_t block = static_cast<std::size_t>(cipher->choice.ivLength);
    const std::size_t padding = block - static_cast<std::size_t>(plainLength) % block;
    std::vector<unsigned char> data(static_cast<std::size_t>(plainLength) + padding, static_cast<unsigned char>(padding));
    struct DataWipe {
        std::vector<unsigned char>& data;
        ~DataWipe() { std::fill(data.begin(), data.end(), static_cast<unsigned char>(0)); }
    } dataWipe {data};
    unsigned char* cursor = data.data();
    if (i2d_PKCS8_PRIV_KEY_INFO_nid_postfix(info, &cursor) != plainLength) throw std::logic_error("PKCS8_encrypt: the key info changed size");
    std::array<unsigned char, Pkcs5SaltLength> salt {};
    std::array<unsigned char, 16> iv {};
    HostEntropy_nid_no_patch(iv.data(), block);
    HostEntropy_nid_no_patch(salt.data(), salt.size());
    std::array<unsigned char, 32> key {};
    struct KeyWipe {
        std::array<unsigned char, 32>& key;
        ~KeyWipe() { std::fill(key.begin(), key.end(), static_cast<unsigned char>(0)); }
    } keyWipe {key};
    if (PKCS5_PBKDF2_HMAC_nid_postfix(password, passwordLength, salt.data(), Pkcs5SaltLength, 2048,
            reinterpret_cast<const EvpMd*>(EVP_sha1_nid_postfix()), cipher->choice.keyLength, key.data()) != 1)
        throw std::runtime_error("PKCS8_encrypt: PBKDF2 failed");
    std::vector<unsigned char> kdfParameters = Wrap(0x04, salt);
    Append(kdfParameters, Wrap(0x02, Pkcs5DefaultIterations));
    std::vector<unsigned char> keyFunction = Wrap(0x06, Pbkdf2Oid);
    Append(keyFunction, Wrap(0x30, kdfParameters));
    std::vector<unsigned char> scheme = Wrap(0x06, cipher->oid);
    Append(scheme, Wrap(0x04, std::span<const unsigned char>(iv.data(), block)));
    std::vector<unsigned char> pbes2Parameters = Wrap(0x30, keyFunction);
    Append(pbes2Parameters, Wrap(0x30, scheme));
    std::vector<unsigned char> algorithm = Wrap(0x06, Pbes2Oid);
    Append(algorithm, Wrap(0x30, pbes2Parameters));
    if (!EncryptCbc(cipher->choice, key.data(), iv.data(), data)) throw std::runtime_error("PKCS8_encrypt: the cipher failed");
    std::vector<unsigned char> body = Wrap(0x30, algorithm);
    Append(body, Wrap(0x04, data));
    output = Wrap(0x30, body);
    return true;
}
