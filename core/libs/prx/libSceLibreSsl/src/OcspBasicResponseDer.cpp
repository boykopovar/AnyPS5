/* Derived from LibreSSL 2.5.4 (openbsd 2e2c612066aa993717528a0249c15c51128d61cb) src/lib/libcrypto/ocsp/ocsp_asn.c (ocsp_asn.c,v 1.9),
 * ocsp/ocsp_cl.c (ocsp_cl.c,v 1.14), asn1/asn_pack.c (asn_pack.c,v 1.16), asn1/tasn_dec.c (tasn_dec.c,v 1.34),
 * asn1/tasn_new.c (tasn_new.c,v 1.17), asn1/tasn_fre.c (tasn_fre.c,v 1.15), asn1/tasn_typ.c (tasn_typ.c,v 1.13),
 * asn1/a_bitstr.c (a_bitstr.c,v 1.24), asn1/a_type.c (a_type.c,v 1.19), asn1/x_algor.c (x_algor.c,v 1.21),
 * asn1/x_exten.c (x_exten.c,v 1.16), asn1/x_name.c (x_name.c,v 1.33), asn1/a_strex.c (a_strex.c,v 1.25),
 * asn1/a_mbstr.c (a_mbstr.c,v 1.23), asn1/a_utf8.c (a_utf8.c,v 1.8), asn1/tasn_utl.c (tasn_utl.c,v 1.12),
 * x509v3/v3_genn.c (v3_genn.c,v 1.12), x509v3/v3_bcons.c (v3_bcons.c,v 1.15), x509v3/v3_akeya.c (v3_akeya.c,v 1.7),
 * x509v3/v3_extku.c (v3_extku.c,v 1.15), x509v3/v3_cpols.c (v3_cpols.c,v 1.25), x509v3/v3_crld.c (v3_crld.c,v 1.21),
 * x509v3/v3_info.c (v3_info.c,v 1.25), x509v3/v3_pku.c (v3_pku.c,v 1.13), x509v3/v3_sxnet.c (v3_sxnet.c,v 1.19),
 * x509v3/v3_pcons.c (v3_pcons.c,v 1.11), x509v3/v3_pmaps.c (v3_pmaps.c,v 1.11), x509v3/v3_ncons.c (v3_ncons.c,v 1.11)
 * and x509v3/v3_pcia.c (v3_pcia.c,v 1.6) */
/* $OpenBSD: ocsp_asn.c,v 1.9 2016/11/04 18:35:30 jsing Exp $ */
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
/* $OpenBSD: ocsp_cl.c,v 1.14 2017/01/29 17:49:23 beck Exp $ */
/* Written by Tom Titchener <Tom_Titchener@groove.net> for the OpenSSL
 * project. */

/* History:
   This file was transfered to Richard Levitte from CertCo by Kathy
   Weinhold in mid-spring 2000 to be included in OpenSSL or released
   as a patch kit. */

/* ====================================================================
 * Copyright (c) 1998-2000 The OpenSSL Project.  All rights reserved.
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
/* $OpenBSD: asn_pack.c,v 1.16 2017/01/29 17:49:22 beck Exp $ */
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
/* $OpenBSD: tasn_dec.c,v 1.34 2017/01/29 17:49:22 beck Exp $ */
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
/* $OpenBSD: tasn_new.c,v 1.17 2017/01/29 17:49:22 beck Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2000.
 */
/* ====================================================================
 * Copyright (c) 2000-2004 The OpenSSL Project.  All rights reserved.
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
/* $OpenBSD: tasn_fre.c,v 1.15 2016/12/30 16:04:34 jsing Exp $ */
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
/* $OpenBSD: tasn_typ.c,v 1.13 2015/07/24 15:09:52 jsing Exp $ */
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
/* $OpenBSD: a_bitstr.c,v 1.24 2017/01/29 17:49:22 beck Exp $ */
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
/* $OpenBSD: a_type.c,v 1.19 2016/05/04 15:00:24 tedu Exp $ */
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
/* $OpenBSD: x_algor.c,v 1.21 2015/07/24 15:09:52 jsing Exp $ */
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
/* $OpenBSD: x_exten.c,v 1.16 2015/07/24 15:09:52 jsing Exp $ */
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
/* $OpenBSD: x_name.c,v 1.33 2017/01/29 17:49:22 beck Exp $ */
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
/* $OpenBSD: a_strex.c,v 1.25 2015/02/07 13:19:15 doug Exp $ */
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
/* $OpenBSD: a_mbstr.c,v 1.23 2017/01/29 17:49:22 beck Exp $ */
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
/* $OpenBSD: a_utf8.c,v 1.8 2014/07/11 08:44:47 jsing Exp $ */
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
/* $OpenBSD: tasn_utl.c,v 1.12 2017/01/29 17:49:22 beck Exp $ */
/* Written by Dr Stephen N Henson (steve@openssl.org) for the OpenSSL
 * project 2000.
 */
/* ====================================================================
 * Copyright (c) 2000-2004 The OpenSSL Project.  All rights reserved.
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
/* $OpenBSD: v3_genn.c,v 1.12 2015/09/26 17:38:41 jsing Exp $ */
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
/* $OpenBSD: v3_bcons.c,v 1.15 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_akeya.c,v 1.7 2015/07/25 16:00:14 jsing Exp $ */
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
/* $OpenBSD: v3_extku.c,v 1.15 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_cpols.c,v 1.25 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_crld.c,v 1.21 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_info.c,v 1.25 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_pku.c,v 1.13 2016/12/30 15:54:49 jsing Exp $ */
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
/* $OpenBSD: v3_sxnet.c,v 1.19 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_pcons.c,v 1.11 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_pmaps.c,v 1.11 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_ncons.c,v 1.11 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_pcia.c,v 1.6 2015/07/25 16:00:14 jsing Exp $ */
/* Contributed to the OpenSSL Project 2004
 * by Richard Levitte (richard@levitte.org)
 */
/* Copyright (c) 2004 Kungliga Tekniska Högskolan
 * (Royal Institute of Technology, Stockholm, Sweden).
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 *
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 *
 * 3. Neither the name of the Institute nor the names of its contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE INSTITUTE AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE INSTITUTE OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Asn1Der.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl/include/ObjectTable.hpp"
#include "prx/libSceLibreSsl/include/OcspResponse.hpp"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

namespace {

using namespace LibreSslDer;

constexpr int NestedAsn1Error = 58;
constexpr int MallocFailure = 65;
constexpr int BooleanIsWrongLength = 106;
constexpr int DecodeError = 110;
constexpr int IllegalNull = 125;
constexpr int IllegalOptionalAny = 126;
constexpr int IllegalTaggedAny = 127;
constexpr int MissingEoc = 137;
constexpr int NoMatchingChoiceType = 143;
constexpr int NullIsWrongLength = 144;
constexpr int SequenceLengthMismatch = 148;
constexpr int SequenceNotConstructed = 149;
constexpr int StringTooShort = 152;
constexpr int TypeNotConstructed = 156;
constexpr int UnexpectedEoc = 159;
constexpr int WrongTag = 168;
constexpr int BmpStringIsWrongLength = 214;
constexpr int UniversalStringIsWrongLength = 215;
constexpr int ExplicitLengthMismatch = 119;
constexpr int ExplicitTagNotConstructed = 120;
constexpr int FieldMissing = 121;
constexpr int BadObjectHeader = 102;
constexpr int MStringNotUniversal = 139;
constexpr int MStringWrongTag = 140;
constexpr int BufferLibrary = 7;
constexpr int OcspLibrary = 39;
constexpr int NotBasicResponse = 104;
constexpr int NoResponseData = 108;
constexpr int BasicResponseNid = 365;

constexpr int Any = -4;
constexpr int Other = -3;
constexpr int Undefined = -1;
constexpr int BooleanType = 1;
constexpr int IntegerType = 2;
constexpr int BitStringType = 3;
constexpr int OctetStringType = 4;
constexpr int NullType = 5;
constexpr int ObjectType = 6;
constexpr int EnumeratedType = 10;
constexpr int Utf8StringType = 12;
constexpr int SequenceType = 16;
constexpr int SetType = 17;
constexpr int UniversalStringType = 28;
constexpr int BmpStringType = 30;
constexpr int IA5StringType = 22;
constexpr int GeneralizedTimeType = 24;
constexpr int BitsLeftFlag = 0x08;
constexpr std::size_t BufferGrowthLimit = 0x5ffffffc;

constexpr unsigned Optional = 0x01;
constexpr unsigned SetOf = 0x02;
constexpr unsigned SequenceOf = 0x04;
constexpr unsigned StackOf = SetOf | SequenceOf;
constexpr unsigned ImplicitTag = 0x08;
constexpr unsigned ExplicitTag = 0x10;
constexpr unsigned TagClass = 0xc0;
constexpr unsigned Context = 0x80;
constexpr unsigned DefinedBy = 0x100;

constexpr int NumericStringBit = 0x0001;
constexpr int PrintableStringBit = 0x0002;
constexpr int T61StringBit = 0x0004;
constexpr int VideotexStringBit = 0x0008;
constexpr int IA5StringBit = 0x0010;
constexpr int GraphicStringBit = 0x0020;
constexpr int VisibleStringBit = 0x0040;
constexpr int GeneralStringBit = 0x0080;
constexpr int UniversalStringBit = 0x0100;
constexpr int OctetStringBit = 0x0200;
constexpr int BitStringBit = 0x0400;
constexpr int BmpStringBit = 0x0800;
constexpr int UnknownBit = 0x1000;
constexpr int Utf8StringBit = 0x2000;
constexpr int UtcTimeBit = 0x4000;
constexpr int GeneralizedTimeBit = 0x8000;
constexpr int SequenceBit = 0x10000;

constexpr int TagBits[31] {
    0, 0, 0, BitStringBit, OctetStringBit, 0, 0, UnknownBit,
    UnknownBit, UnknownBit, UnknownBit, UnknownBit, Utf8StringBit, UnknownBit, UnknownBit, UnknownBit,
    SequenceBit, 0, NumericStringBit, PrintableStringBit, T61StringBit, VideotexStringBit, IA5StringBit, UtcTimeBit,
    GeneralizedTimeBit, GraphicStringBit, VisibleStringBit, GeneralStringBit, UniversalStringBit, UnknownBit, BmpStringBit,
};

constexpr int DirectoryStringMask = PrintableStringBit | T61StringBit | BmpStringBit | UniversalStringBit | Utf8StringBit;
constexpr int DisplayTextMask = IA5StringBit | VisibleStringBit | BmpStringBit | Utf8StringBit;
constexpr int PrintableMask = NumericStringBit | PrintableStringBit | T61StringBit | IA5StringBit | BitStringBit
    | UniversalStringBit | BmpStringBit | Utf8StringBit | SequenceBit | UnknownBit;
constexpr int CanonicalMask = Utf8StringBit | BmpStringBit | UniversalStringBit | PrintableStringBit | T61StringBit
    | IA5StringBit | VisibleStringBit;

enum class Kind { Primitive, MString, Template, Sequence, Choice, Extern };

struct Item;
struct DefinedByTable;

struct Template {
    unsigned flags;
    int tag;
    std::size_t offset;
    const Item* item;
    const DefinedByTable* table = nullptr;
};

struct DefinedByTable {
    std::size_t selector;
    const int* nids;
    const Template* templates;
    int count;
    const Template* fallback;
};

struct Item {
    Kind kind;
    int utype;
    const Template* templates;
    int count;
    std::size_t size;
    const char* name;
};

struct Asn1Type {
    int type;
    void* value;
};

struct CertId {
    void* hashAlgorithm;
    Asn1String* issuerNameHash;
    Asn1String* issuerKeyHash;
    Asn1String* serialNumber;
};

struct Algorithm {
    LibreSslAsn1Object* algorithm;
    Asn1Type* parameter;
};

struct Extension {
    LibreSslAsn1Object* object;
    int critical;
    Asn1String* value;
};

struct OtherName {
    LibreSslAsn1Object* typeId;
    Asn1Type* value;
};

struct EdiPartyName {
    Asn1String* nameAssigner;
    Asn1String* partyName;
};

struct Buffer {
    std::size_t length;
    unsigned char* data;
    std::size_t capacity;
};

static_assert(sizeof(Asn1Type) == 16 && offsetof(Asn1Type, value) == 8);
static_assert(sizeof(CertId) == 32 && offsetof(CertId, serialNumber) == 24);
static_assert(sizeof(Algorithm) == 16 && offsetof(Algorithm, parameter) == 8);
static_assert(sizeof(Extension) == 24 && offsetof(Extension, critical) == 8 && offsetof(Extension, value) == 16);
static_assert(sizeof(LibreSslOcspRevokedInfo) == 16 && sizeof(LibreSslOcspCertStatus) == 16);
static_assert(sizeof(LibreSslOcspSingleResponse) == 40 && sizeof(LibreSslOcspResponseData) == 40);
static_assert(sizeof(LibreSslOcspResponderId) == 16 && sizeof(LibreSslOcspBasicResponse) == 32);
static_assert(sizeof(LibreSslOcspCrlId) == 24 && offsetof(LibreSslOcspCrlId, crlTime) == 16);
static_assert(sizeof(OtherName) == 16 && sizeof(EdiPartyName) == 16);
static_assert(sizeof(Buffer) == 24 && offsetof(Buffer, capacity) == 16);
static_assert(sizeof(LibreSslGeneralName) == 16 && offsetof(LibreSslGeneralName, value) == 8);
static_assert(sizeof(LibreSslX509NameEntry) == 24 && offsetof(LibreSslX509NameEntry, set) == 16);
static_assert(sizeof(LibreSslX509Name) == 40 && offsetof(LibreSslX509Name, canonEnclen) == 32);
static_assert(sizeof(LibreSslBasicConstraints) == 16 && offsetof(LibreSslBasicConstraints, pathLength) == 8);
static_assert(sizeof(LibreSslAuthorityKeyId) == 24 && offsetof(LibreSslAuthorityKeyId, serial) == 16);
static_assert(sizeof(LibreSslNoticeReference) == 16 && sizeof(LibreSslUserNotice) == 16);
static_assert(sizeof(LibreSslPolicyQualifier) == 16 && sizeof(LibreSslPolicyInfo) == 16);
static_assert(sizeof(LibreSslDistributionPointName) == 24 && offsetof(LibreSslDistributionPointName, dpName) == 16);
static_assert(sizeof(LibreSslDistributionPoint) == 32 && offsetof(LibreSslDistributionPoint, reasonFlags) == 24);
static_assert(sizeof(LibreSslIssuingDistributionPoint) == 32 && offsetof(LibreSslIssuingDistributionPoint, onlyCa) == 12);
static_assert(offsetof(LibreSslIssuingDistributionPoint, onlySomeReasons) == 16);
static_assert(offsetof(LibreSslIssuingDistributionPoint, onlyAttributes) == 28);
static_assert(sizeof(LibreSslAccessDescription) == 16 && sizeof(LibreSslPrivateKeyUsagePeriod) == 16);
static_assert(sizeof(LibreSslSxnetId) == 16 && sizeof(LibreSslSxnet) == 16 && sizeof(LibreSslPolicyConstraints) == 16);
static_assert(sizeof(LibreSslPolicyMapping) == 16 && sizeof(LibreSslGeneralSubtree) == 24);
static_assert(sizeof(LibreSslNameConstraints) == 16 && sizeof(LibreSslProxyPolicy) == 16);
static_assert(sizeof(LibreSslProxyCertInfo) == 16 && sizeof(LibreSslServiceLocator) == 16);

extern const Item ObjectItem;
extern const Item OctetStringItem;
extern const Item IA5StringItem;
extern const Item IntegerItem;
extern const Item EnumeratedItem;
extern const Item BitStringItem;
extern const Item GeneralizedTimeItem;
extern const Item NullItem;
extern const Item BooleanItem;
extern const Item AnyItem;
extern const Item NameItem;
extern const Item CertificateItem;
extern const Item AlgorithmItem;
extern const Item ExtensionItem;
extern const Item CertIdItem;
extern const Item RevokedInfoItem;
extern const Item CertStatusItem;
extern const Item SingleResponseItem;
extern const Item ResponderIdItem;
extern const Item ResponseDataItem;
extern const Item BasicResponseItem;
extern const Item CrlIdItem;
extern const Item FalseBooleanItem;
extern const Item SequenceItem;
extern const Item DirectoryStringItem;
extern const Item DisplayTextItem;
extern const Item PrintableItem;
extern const Item NameEntryItem;
extern const Item NameEntriesItem;
extern const Item NameInternalItem;
extern const Item OtherNameItem;
extern const Item EdiPartyNameItem;
extern const Item GeneralNameItem;
extern const Item GeneralNamesItem;
extern const Item BasicConstraintsItem;
extern const Item AuthorityKeyIdItem;
extern const Item ExtendedKeyUsageItem;
extern const Item NoticeReferenceItem;
extern const Item UserNoticeItem;
extern const Item PolicyQualifierItem;
extern const Item PolicyInfoItem;
extern const Item CertificatePoliciesItem;
extern const Item DistributionPointNameItem;
extern const Item DistributionPointItem;
extern const Item CrlDistributionPointsItem;
extern const Item IssuingDistributionPointItem;
extern const Item AccessDescriptionItem;
extern const Item AuthorityInfoAccessItem;
extern const Item PrivateKeyUsagePeriodItem;
extern const Item SxnetIdItem;
extern const Item SxnetItem;
extern const Item PolicyConstraintsItem;
extern const Item PolicyMappingItem;
extern const Item PolicyMappingsItem;
extern const Item GeneralSubtreeItem;
extern const Item NameConstraintsItem;
extern const Item ProxyPolicyItem;
extern const Item ProxyCertInfoItem;
extern const Item ServiceLocatorItem;

constexpr Template AlgorithmTemplates[] {
    {0, 0, offsetof(Algorithm, algorithm), &ObjectItem},
    {Optional, 0, offsetof(Algorithm, parameter), &AnyItem},
};

constexpr Template ExtensionTemplates[] {
    {0, 0, offsetof(Extension, object), &ObjectItem},
    {Optional, 0, offsetof(Extension, critical), &BooleanItem},
    {0, 0, offsetof(Extension, value), &OctetStringItem},
};

constexpr Template CertIdTemplates[] {
    {0, 0, offsetof(CertId, hashAlgorithm), &AlgorithmItem},
    {0, 0, offsetof(CertId, issuerNameHash), &OctetStringItem},
    {0, 0, offsetof(CertId, issuerKeyHash), &OctetStringItem},
    {0, 0, offsetof(CertId, serialNumber), &IntegerItem},
};

constexpr Template RevokedInfoTemplates[] {
    {0, 0, offsetof(LibreSslOcspRevokedInfo, revocationTime), &GeneralizedTimeItem},
    {ExplicitTag | Context | Optional, 0, offsetof(LibreSslOcspRevokedInfo, revocationReason), &EnumeratedItem},
};

constexpr Template CertStatusTemplates[] {
    {ImplicitTag | Context, 0, offsetof(LibreSslOcspCertStatus, value), &NullItem},
    {ImplicitTag | Context, 1, offsetof(LibreSslOcspCertStatus, value), &RevokedInfoItem},
    {ImplicitTag | Context, 2, offsetof(LibreSslOcspCertStatus, value), &NullItem},
};

constexpr Template SingleResponseTemplates[] {
    {0, 0, offsetof(LibreSslOcspSingleResponse, certId), &CertIdItem},
    {0, 0, offsetof(LibreSslOcspSingleResponse, certStatus), &CertStatusItem},
    {0, 0, offsetof(LibreSslOcspSingleResponse, thisUpdate), &GeneralizedTimeItem},
    {ExplicitTag | Context | Optional, 0, offsetof(LibreSslOcspSingleResponse, nextUpdate), &GeneralizedTimeItem},
    {ExplicitTag | Context | SequenceOf | Optional, 1, offsetof(LibreSslOcspSingleResponse, singleExtensions), &ExtensionItem},
};

constexpr Template ResponderIdTemplates[] {
    {ExplicitTag | Context, 1, offsetof(LibreSslOcspResponderId, value), &NameItem},
    {ExplicitTag | Context, 2, offsetof(LibreSslOcspResponderId, value), &OctetStringItem},
};

constexpr Template ResponseDataTemplates[] {
    {ExplicitTag | Context | Optional, 0, offsetof(LibreSslOcspResponseData, version), &IntegerItem},
    {0, 0, offsetof(LibreSslOcspResponseData, responderId), &ResponderIdItem},
    {0, 0, offsetof(LibreSslOcspResponseData, producedAt), &GeneralizedTimeItem},
    {SequenceOf, 0, offsetof(LibreSslOcspResponseData, responses), &SingleResponseItem},
    {ExplicitTag | Context | SequenceOf | Optional, 1, offsetof(LibreSslOcspResponseData, responseExtensions), &ExtensionItem},
};

constexpr Template BasicResponseTemplates[] {
    {0, 0, offsetof(LibreSslOcspBasicResponse, tbsResponseData), &ResponseDataItem},
    {0, 0, offsetof(LibreSslOcspBasicResponse, signatureAlgorithm), &AlgorithmItem},
    {0, 0, offsetof(LibreSslOcspBasicResponse, signature), &BitStringItem},
    {ExplicitTag | Context | SequenceOf | Optional, 0, offsetof(LibreSslOcspBasicResponse, certs), &CertificateItem},
};

constexpr Template CrlIdTemplates[] {
    {ExplicitTag | Context | Optional, 0, offsetof(LibreSslOcspCrlId, crlUrl), &IA5StringItem},
    {ExplicitTag | Context | Optional, 1, offsetof(LibreSslOcspCrlId, crlNum), &IntegerItem},
    {ExplicitTag | Context | Optional, 2, offsetof(LibreSslOcspCrlId, crlTime), &GeneralizedTimeItem},
};

constexpr Template NameEntryTemplates[] {
    {0, 0, offsetof(LibreSslX509NameEntry, object), &ObjectItem},
    {0, 0, offsetof(LibreSslX509NameEntry, value), &PrintableItem},
};

constexpr Template NameEntriesTemplate {SetOf, 0, 0, &NameEntryItem};
constexpr Template NameInternalTemplate {SequenceOf, 0, 0, &NameEntriesItem};

constexpr Template OtherNameTemplates[] {
    {0, 0, offsetof(OtherName, typeId), &ObjectItem},
    {ExplicitTag | Context, 0, offsetof(OtherName, value), &AnyItem},
};

constexpr Template EdiPartyNameTemplates[] {
    {ImplicitTag | Context | Optional, 0, offsetof(EdiPartyName, nameAssigner), &DirectoryStringItem},
    {ImplicitTag | Context | Optional, 1, offsetof(EdiPartyName, partyName), &DirectoryStringItem},
};

constexpr Template GeneralNameTemplates[] {
    {ImplicitTag | Context, 0, offsetof(LibreSslGeneralName, value), &OtherNameItem},
    {ImplicitTag | Context, 1, offsetof(LibreSslGeneralName, value), &IA5StringItem},
    {ImplicitTag | Context, 2, offsetof(LibreSslGeneralName, value), &IA5StringItem},
    {ImplicitTag | Context, 3, offsetof(LibreSslGeneralName, value), &SequenceItem},
    {ExplicitTag | Context, 4, offsetof(LibreSslGeneralName, value), &NameItem},
    {ImplicitTag | Context, 5, offsetof(LibreSslGeneralName, value), &EdiPartyNameItem},
    {ImplicitTag | Context, 6, offsetof(LibreSslGeneralName, value), &IA5StringItem},
    {ImplicitTag | Context, 7, offsetof(LibreSslGeneralName, value), &OctetStringItem},
    {ImplicitTag | Context, 8, offsetof(LibreSslGeneralName, value), &ObjectItem},
};

constexpr Template GeneralNamesTemplate {SequenceOf, 0, 0, &GeneralNameItem};

constexpr Template BasicConstraintsTemplates[] {
    {Optional, 0, offsetof(LibreSslBasicConstraints, ca), &FalseBooleanItem},
    {Optional, 0, offsetof(LibreSslBasicConstraints, pathLength), &IntegerItem},
};

constexpr Template AuthorityKeyIdTemplates[] {
    {ImplicitTag | Context | Optional, 0, offsetof(LibreSslAuthorityKeyId, keyId), &OctetStringItem},
    {ImplicitTag | Context | SequenceOf | Optional, 1, offsetof(LibreSslAuthorityKeyId, issuer), &GeneralNameItem},
    {ImplicitTag | Context | Optional, 2, offsetof(LibreSslAuthorityKeyId, serial), &IntegerItem},
};

constexpr Template ExtendedKeyUsageTemplate {SequenceOf, 0, 0, &ObjectItem};

constexpr Template NoticeReferenceTemplates[] {
    {0, 0, offsetof(LibreSslNoticeReference, organization), &DisplayTextItem},
    {SequenceOf, 0, offsetof(LibreSslNoticeReference, numbers), &IntegerItem},
};

constexpr Template UserNoticeTemplates[] {
    {Optional, 0, offsetof(LibreSslUserNotice, reference), &NoticeReferenceItem},
    {Optional, 0, offsetof(LibreSslUserNotice, explicitText), &DisplayTextItem},
};

constexpr int PolicyQualifierNids[] {164, 165};

constexpr Template PolicyQualifierValues[] {
    {0, 0, offsetof(LibreSslPolicyQualifier, value), &IA5StringItem},
    {0, 0, offsetof(LibreSslPolicyQualifier, value), &UserNoticeItem},
};

constexpr Template PolicyQualifierOther {0, 0, offsetof(LibreSslPolicyQualifier, value), &AnyItem};

constexpr DefinedByTable PolicyQualifierTable {
    offsetof(LibreSslPolicyQualifier, qualifierId), PolicyQualifierNids, PolicyQualifierValues, 2, &PolicyQualifierOther};

constexpr Template PolicyQualifierTemplates[] {
    {0, 0, offsetof(LibreSslPolicyQualifier, qualifierId), &ObjectItem},
    {DefinedBy, -1, offsetof(LibreSslPolicyQualifier, value), nullptr, &PolicyQualifierTable},
};

constexpr Template PolicyInfoTemplates[] {
    {0, 0, offsetof(LibreSslPolicyInfo, policyId), &ObjectItem},
    {SequenceOf | Optional, 0, offsetof(LibreSslPolicyInfo, qualifiers), &PolicyQualifierItem},
};

constexpr Template CertificatePoliciesTemplate {SequenceOf, 0, 0, &PolicyInfoItem};

constexpr Template DistributionPointNameTemplates[] {
    {ImplicitTag | Context | SequenceOf, 0, offsetof(LibreSslDistributionPointName, name), &GeneralNameItem},
    {ImplicitTag | Context | SetOf, 1, offsetof(LibreSslDistributionPointName, name), &NameEntryItem},
};

constexpr Template DistributionPointTemplates[] {
    {ExplicitTag | Context | Optional, 0, offsetof(LibreSslDistributionPoint, name), &DistributionPointNameItem},
    {ImplicitTag | Context | Optional, 1, offsetof(LibreSslDistributionPoint, reasons), &BitStringItem},
    {ImplicitTag | Context | SequenceOf | Optional, 2, offsetof(LibreSslDistributionPoint, crlIssuer), &GeneralNameItem},
};

constexpr Template CrlDistributionPointsTemplate {SequenceOf, 0, 0, &DistributionPointItem};

constexpr Template IssuingDistributionPointTemplates[] {
    {ExplicitTag | Context | Optional, 0, offsetof(LibreSslIssuingDistributionPoint, name), &DistributionPointNameItem},
    {ImplicitTag | Context | Optional, 1, offsetof(LibreSslIssuingDistributionPoint, onlyUser), &FalseBooleanItem},
    {ImplicitTag | Context | Optional, 2, offsetof(LibreSslIssuingDistributionPoint, onlyCa), &FalseBooleanItem},
    {ImplicitTag | Context | Optional, 3, offsetof(LibreSslIssuingDistributionPoint, onlySomeReasons), &BitStringItem},
    {ImplicitTag | Context | Optional, 4, offsetof(LibreSslIssuingDistributionPoint, indirectCrl), &FalseBooleanItem},
    {ImplicitTag | Context | Optional, 5, offsetof(LibreSslIssuingDistributionPoint, onlyAttributes), &FalseBooleanItem},
};

constexpr Template AccessDescriptionTemplates[] {
    {0, 0, offsetof(LibreSslAccessDescription, method), &ObjectItem},
    {0, 0, offsetof(LibreSslAccessDescription, location), &GeneralNameItem},
};

constexpr Template AuthorityInfoAccessTemplate {SequenceOf, 0, 0, &AccessDescriptionItem};

constexpr Template PrivateKeyUsagePeriodTemplates[] {
    {ImplicitTag | Context | Optional, 0, offsetof(LibreSslPrivateKeyUsagePeriod, notBefore), &GeneralizedTimeItem},
    {ImplicitTag | Context | Optional, 1, offsetof(LibreSslPrivateKeyUsagePeriod, notAfter), &GeneralizedTimeItem},
};

constexpr Template SxnetIdTemplates[] {
    {0, 0, offsetof(LibreSslSxnetId, zone), &IntegerItem},
    {0, 0, offsetof(LibreSslSxnetId, user), &OctetStringItem},
};

constexpr Template SxnetTemplates[] {
    {0, 0, offsetof(LibreSslSxnet, version), &IntegerItem},
    {SequenceOf, 0, offsetof(LibreSslSxnet, ids), &SxnetIdItem},
};

constexpr Template PolicyConstraintsTemplates[] {
    {ImplicitTag | Context | Optional, 0, offsetof(LibreSslPolicyConstraints, requireExplicitPolicy), &IntegerItem},
    {ImplicitTag | Context | Optional, 1, offsetof(LibreSslPolicyConstraints, inhibitPolicyMapping), &IntegerItem},
};

constexpr Template PolicyMappingTemplates[] {
    {0, 0, offsetof(LibreSslPolicyMapping, issuerDomainPolicy), &ObjectItem},
    {0, 0, offsetof(LibreSslPolicyMapping, subjectDomainPolicy), &ObjectItem},
};

constexpr Template PolicyMappingsTemplate {SequenceOf, 0, 0, &PolicyMappingItem};

constexpr Template GeneralSubtreeTemplates[] {
    {0, 0, offsetof(LibreSslGeneralSubtree, base), &GeneralNameItem},
    {ImplicitTag | Context | Optional, 0, offsetof(LibreSslGeneralSubtree, minimum), &IntegerItem},
    {ImplicitTag | Context | Optional, 1, offsetof(LibreSslGeneralSubtree, maximum), &IntegerItem},
};

constexpr Template NameConstraintsTemplates[] {
    {ImplicitTag | Context | SequenceOf | Optional, 0, offsetof(LibreSslNameConstraints, permitted), &GeneralSubtreeItem},
    {ImplicitTag | Context | SequenceOf | Optional, 1, offsetof(LibreSslNameConstraints, excluded), &GeneralSubtreeItem},
};

constexpr Template ProxyPolicyTemplates[] {
    {0, 0, offsetof(LibreSslProxyPolicy, language), &ObjectItem},
    {Optional, 0, offsetof(LibreSslProxyPolicy, policy), &OctetStringItem},
};

constexpr Template ProxyCertInfoTemplates[] {
    {Optional, 0, offsetof(LibreSslProxyCertInfo, pathLength), &IntegerItem},
    {0, 0, offsetof(LibreSslProxyCertInfo, policy), &ProxyPolicyItem},
};

constexpr Template ServiceLocatorTemplates[] {
    {0, 0, offsetof(LibreSslServiceLocator, issuer), &NameItem},
    {SequenceOf | Optional, 0, offsetof(LibreSslServiceLocator, locator), &AccessDescriptionItem},
};

template<std::size_t TCount> constexpr int Count(const Template (&)[TCount]) {
    return static_cast<int>(TCount);
}

constexpr Item ObjectItem {Kind::Primitive, ObjectType, nullptr, 0, 0, "ASN1_OBJECT"};
constexpr Item OctetStringItem {Kind::Primitive, OctetStringType, nullptr, 0, 0, "ASN1_OCTET_STRING"};
constexpr Item IA5StringItem {Kind::Primitive, IA5StringType, nullptr, 0, 0, "ASN1_IA5STRING"};
constexpr Item IntegerItem {Kind::Primitive, IntegerType, nullptr, 0, 0, "ASN1_INTEGER"};
constexpr Item EnumeratedItem {Kind::Primitive, EnumeratedType, nullptr, 0, 0, "ASN1_ENUMERATED"};
constexpr Item BitStringItem {Kind::Primitive, BitStringType, nullptr, 0, 0, "ASN1_BIT_STRING"};
constexpr Item GeneralizedTimeItem {Kind::Primitive, GeneralizedTimeType, nullptr, 0, 0, "ASN1_GENERALIZEDTIME"};
constexpr Item NullItem {Kind::Primitive, NullType, nullptr, 0, 0, "ASN1_NULL"};
constexpr Item BooleanItem {Kind::Primitive, BooleanType, nullptr, 0, static_cast<std::size_t>(-1), "ASN1_BOOLEAN"};
constexpr Item AnyItem {Kind::Primitive, Any, nullptr, 0, 0, "ASN1_ANY"};
constexpr Item NameItem {Kind::Extern, 0, nullptr, 0, 0, "X509_NAME"};
constexpr Item CertificateItem {Kind::Extern, 0, nullptr, 0, 0, "X509"};
constexpr Item AlgorithmItem {Kind::Sequence, SequenceType, AlgorithmTemplates, Count(AlgorithmTemplates), sizeof(Algorithm), "X509_ALGOR"};
constexpr Item ExtensionItem {Kind::Sequence, SequenceType, ExtensionTemplates, Count(ExtensionTemplates), sizeof(Extension), "X509_EXTENSION"};
constexpr Item CertIdItem {Kind::Sequence, SequenceType, CertIdTemplates, Count(CertIdTemplates), sizeof(CertId), "OCSP_CERTID"};
constexpr Item RevokedInfoItem {Kind::Sequence, SequenceType, RevokedInfoTemplates, Count(RevokedInfoTemplates), sizeof(LibreSslOcspRevokedInfo), "OCSP_REVOKEDINFO"};
constexpr Item CertStatusItem {Kind::Choice, 0, CertStatusTemplates, Count(CertStatusTemplates), sizeof(LibreSslOcspCertStatus), "OCSP_CERTSTATUS"};
constexpr Item SingleResponseItem {Kind::Sequence, SequenceType, SingleResponseTemplates, Count(SingleResponseTemplates), sizeof(LibreSslOcspSingleResponse), "OCSP_SINGLERESP"};
constexpr Item ResponderIdItem {Kind::Choice, 0, ResponderIdTemplates, Count(ResponderIdTemplates), sizeof(LibreSslOcspResponderId), "OCSP_RESPID"};
constexpr Item ResponseDataItem {Kind::Sequence, SequenceType, ResponseDataTemplates, Count(ResponseDataTemplates), sizeof(LibreSslOcspResponseData), "OCSP_RESPDATA"};
constexpr Item BasicResponseItem {Kind::Sequence, SequenceType, BasicResponseTemplates, Count(BasicResponseTemplates), sizeof(LibreSslOcspBasicResponse), "OCSP_BASICRESP"};
constexpr Item CrlIdItem {Kind::Sequence, SequenceType, CrlIdTemplates, Count(CrlIdTemplates), sizeof(LibreSslOcspCrlId), "OCSP_CRLID"};
constexpr Item FalseBooleanItem {Kind::Primitive, BooleanType, nullptr, 0, 0, "ASN1_FBOOLEAN"};
constexpr Item SequenceItem {Kind::Primitive, SequenceType, nullptr, 0, 0, "ASN1_SEQUENCE"};
constexpr Item DirectoryStringItem {Kind::MString, DirectoryStringMask, nullptr, 0, 0, "DIRECTORYSTRING"};
constexpr Item DisplayTextItem {Kind::MString, DisplayTextMask, nullptr, 0, 0, "DISPLAYTEXT"};
constexpr Item PrintableItem {Kind::MString, PrintableMask, nullptr, 0, 0, "ASN1_PRINTABLE"};
constexpr Item NameEntryItem {Kind::Sequence, SequenceType, NameEntryTemplates, Count(NameEntryTemplates), sizeof(LibreSslX509NameEntry), "X509_NAME_ENTRY"};
constexpr Item NameEntriesItem {Kind::Template, Undefined, &NameEntriesTemplate, 0, 0, "X509_NAME_ENTRIES"};
constexpr Item NameInternalItem {Kind::Template, Undefined, &NameInternalTemplate, 0, 0, "X509_NAME_INTERNAL"};
constexpr Item OtherNameItem {Kind::Sequence, SequenceType, OtherNameTemplates, Count(OtherNameTemplates), sizeof(OtherName), "OTHERNAME"};
constexpr Item EdiPartyNameItem {Kind::Sequence, SequenceType, EdiPartyNameTemplates, Count(EdiPartyNameTemplates), sizeof(EdiPartyName), "EDIPARTYNAME"};
constexpr Item GeneralNameItem {Kind::Choice, 0, GeneralNameTemplates, Count(GeneralNameTemplates), sizeof(LibreSslGeneralName), "GENERAL_NAME"};
constexpr Item GeneralNamesItem {Kind::Template, Undefined, &GeneralNamesTemplate, 0, 0, "GENERAL_NAMES"};
constexpr Item BasicConstraintsItem {Kind::Sequence, SequenceType, BasicConstraintsTemplates, Count(BasicConstraintsTemplates), sizeof(LibreSslBasicConstraints), "BASIC_CONSTRAINTS"};
constexpr Item AuthorityKeyIdItem {Kind::Sequence, SequenceType, AuthorityKeyIdTemplates, Count(AuthorityKeyIdTemplates), sizeof(LibreSslAuthorityKeyId), "AUTHORITY_KEYID"};
constexpr Item ExtendedKeyUsageItem {Kind::Template, Undefined, &ExtendedKeyUsageTemplate, 0, 0, "EXTENDED_KEY_USAGE"};
constexpr Item NoticeReferenceItem {Kind::Sequence, SequenceType, NoticeReferenceTemplates, Count(NoticeReferenceTemplates), sizeof(LibreSslNoticeReference), "NOTICEREF"};
constexpr Item UserNoticeItem {Kind::Sequence, SequenceType, UserNoticeTemplates, Count(UserNoticeTemplates), sizeof(LibreSslUserNotice), "USERNOTICE"};
constexpr Item PolicyQualifierItem {Kind::Sequence, SequenceType, PolicyQualifierTemplates, Count(PolicyQualifierTemplates), sizeof(LibreSslPolicyQualifier), "POLICYQUALINFO"};
constexpr Item PolicyInfoItem {Kind::Sequence, SequenceType, PolicyInfoTemplates, Count(PolicyInfoTemplates), sizeof(LibreSslPolicyInfo), "POLICYINFO"};
constexpr Item CertificatePoliciesItem {Kind::Template, Undefined, &CertificatePoliciesTemplate, 0, 0, "CERTIFICATEPOLICIES"};
constexpr Item DistributionPointNameItem {Kind::Choice, 0, DistributionPointNameTemplates, Count(DistributionPointNameTemplates), sizeof(LibreSslDistributionPointName), "DIST_POINT_NAME"};
constexpr Item DistributionPointItem {Kind::Sequence, SequenceType, DistributionPointTemplates, Count(DistributionPointTemplates), sizeof(LibreSslDistributionPoint), "DIST_POINT"};
constexpr Item CrlDistributionPointsItem {Kind::Template, Undefined, &CrlDistributionPointsTemplate, 0, 0, "CRL_DIST_POINTS"};
constexpr Item IssuingDistributionPointItem {Kind::Sequence, SequenceType, IssuingDistributionPointTemplates, Count(IssuingDistributionPointTemplates), sizeof(LibreSslIssuingDistributionPoint), "ISSUING_DIST_POINT"};
constexpr Item AccessDescriptionItem {Kind::Sequence, SequenceType, AccessDescriptionTemplates, Count(AccessDescriptionTemplates), sizeof(LibreSslAccessDescription), "ACCESS_DESCRIPTION"};
constexpr Item AuthorityInfoAccessItem {Kind::Template, Undefined, &AuthorityInfoAccessTemplate, 0, 0, "AUTHORITY_INFO_ACCESS"};
constexpr Item PrivateKeyUsagePeriodItem {Kind::Sequence, SequenceType, PrivateKeyUsagePeriodTemplates, Count(PrivateKeyUsagePeriodTemplates), sizeof(LibreSslPrivateKeyUsagePeriod), "PKEY_USAGE_PERIOD"};
constexpr Item SxnetIdItem {Kind::Sequence, SequenceType, SxnetIdTemplates, Count(SxnetIdTemplates), sizeof(LibreSslSxnetId), "SXNETID"};
constexpr Item SxnetItem {Kind::Sequence, SequenceType, SxnetTemplates, Count(SxnetTemplates), sizeof(LibreSslSxnet), "SXNET"};
constexpr Item PolicyConstraintsItem {Kind::Sequence, SequenceType, PolicyConstraintsTemplates, Count(PolicyConstraintsTemplates), sizeof(LibreSslPolicyConstraints), "POLICY_CONSTRAINTS"};
constexpr Item PolicyMappingItem {Kind::Sequence, SequenceType, PolicyMappingTemplates, Count(PolicyMappingTemplates), sizeof(LibreSslPolicyMapping), "POLICY_MAPPING"};
constexpr Item PolicyMappingsItem {Kind::Template, Undefined, &PolicyMappingsTemplate, 0, 0, "POLICY_MAPPINGS"};
constexpr Item GeneralSubtreeItem {Kind::Sequence, SequenceType, GeneralSubtreeTemplates, Count(GeneralSubtreeTemplates), sizeof(LibreSslGeneralSubtree), "GENERAL_SUBTREE"};
constexpr Item NameConstraintsItem {Kind::Sequence, SequenceType, NameConstraintsTemplates, Count(NameConstraintsTemplates), sizeof(LibreSslNameConstraints), "NAME_CONSTRAINTS"};
constexpr Item ProxyPolicyItem {Kind::Sequence, SequenceType, ProxyPolicyTemplates, Count(ProxyPolicyTemplates), sizeof(LibreSslProxyPolicy), "PROXY_POLICY"};
constexpr Item ProxyCertInfoItem {Kind::Sequence, SequenceType, ProxyCertInfoTemplates, Count(ProxyCertInfoTemplates), sizeof(LibreSslProxyCertInfo), "PROXY_CERT_INFO_EXTENSION"};
constexpr Item ServiceLocatorItem {Kind::Sequence, SequenceType, ServiceLocatorTemplates, Count(ServiceLocatorTemplates), sizeof(LibreSslServiceLocator), "OCSP_SERVICELOC"};

struct Tagged {
    std::int64_t length;
    int tag;
    int objectClass;
    bool indefinite;
    bool constructed;
};

int Error(int reason) {
    Fail(reason);
    return 0;
}

int CheckTagged(Tagged& header, const unsigned char*& in, std::int64_t available, int expectedTag, int expectedClass, bool optional) {
    const unsigned char* p = in;
    std::int64_t length = 0;
    int tag = 0;
    int objectClass = 0;
    const int result = ReadIdentifier(p, length, tag, objectClass, available);
    if (result & 0x80) return Error(BadObjectHeader);
    if (expectedTag >= 0 && (expectedTag != tag || expectedClass != objectClass)) {
        if (optional) return -1;
        return Error(WrongTag);
    }
    if (result & 1) length = available - (p - in);
    header = {length, tag, objectClass, (result & 1) != 0, (result & 0x20) != 0};
    in = p;
    return 1;
}

void** Field(void** value, const Template& tt) {
    return reinterpret_cast<void**>(static_cast<unsigned char*>(*value) + tt.offset);
}

int& Selector(void** value) {
    return *static_cast<int*>(*value);
}

int StackCount(const LibreSslStack* stack) {
    return stack ? stack->num : -1;
}

void FreeStack(LibreSslStack* stack) {
    if (!stack) return;
    free_nid_postfix(stack->data);
    free_nid_postfix(stack);
}

void ItemFree(void** value, const Item& item);

const Template& Resolve(void** value, const Template& tt) {
    if (!(tt.flags & DefinedBy)) return tt;
    const DefinedByTable& table = *tt.table;
    const auto* selector = *reinterpret_cast<LibreSslAsn1Object**>(static_cast<unsigned char*>(*value) + table.selector);
    const int nid = LibreSslObjectNid_nid_no_patch(selector);
    for (int index = 0; index < table.count; ++index)
        if (table.nids[index] == nid) return table.templates[index];
    return *table.fallback;
}

void TemplateFree(void** value, const Template& tt) {
    if (tt.flags & StackOf) {
        auto* stack = static_cast<LibreSslStack*>(*value);
        for (int index = 0; index < StackCount(stack); ++index) {
            void* element = stack->data[index];
            ItemFree(&element, *tt.item);
        }
        FreeStack(stack);
        *value = nullptr;
        return;
    }
    ItemFree(value, *tt.item);
}

void PrimitiveFree(void** value, const Item& item) {
    if (item.utype != BooleanType && !*value) return;
    switch (item.utype) {
    case ObjectType:
        LibreSslAsn1ObjectFree_nid_no_patch(static_cast<LibreSslAsn1Object*>(*value));
        break;
    case BooleanType:
        *reinterpret_cast<int*>(value) = static_cast<int>(item.size);
        return;
    case NullType:
        break;
    case Any:
        LibreSslAsn1TypeFree_nid_no_patch(*value);
        break;
    default:
        LibreSslAsn1StringFree_nid_no_patch(static_cast<Asn1String*>(*value));
        break;
    }
    *value = nullptr;
}

void ItemFree(void** value, const Item& item) {
    if (!value || (item.kind != Kind::Primitive && !*value)) return;
    switch (item.kind) {
    case Kind::Primitive:
        PrimitiveFree(value, item);
        break;
    case Kind::MString:
        LibreSslAsn1StringFree_nid_no_patch(static_cast<Asn1String*>(*value));
        *value = nullptr;
        break;
    case Kind::Template:
        TemplateFree(value, *item.templates);
        break;
    case Kind::Extern:
        if (&item == &NameItem) LibreSslX509NameFree_nid_no_patch(*value);
        else NotImplemented_nid_no_patch("OCSP_BASICRESP_free: X509_free of an embedded certificate");
        *value = nullptr;
        break;
    case Kind::Choice: {
        const int index = Selector(value);
        if (index >= 0 && index < item.count) TemplateFree(Field(value, item.templates[index]), item.templates[index]);
        free_nid_postfix(*value);
        *value = nullptr;
        break;
    }
    case Kind::Sequence:
        for (int index = item.count - 1; index >= 0; --index) {
            const Template& tt = Resolve(value, item.templates[index]);
            TemplateFree(Field(value, tt), tt);
        }
        free_nid_postfix(*value);
        *value = nullptr;
        break;
    }
}

struct GuestFree {
    void operator()(void* pointer) const { free_nid_postfix(pointer); }
};

struct StackFree {
    void operator()(LibreSslStack* stack) const { FreeStack(stack); }
};

struct NameFree {
    void operator()(LibreSslX509Name* name) const { LibreSslX509NameFree_nid_no_patch(name); }
};

class DecodedItem {
public:
    explicit DecodedItem(const Item& item) : item(item) {}
    ~DecodedItem() { ItemFree(&value, item); }
    DecodedItem(const DecodedItem&) = delete;
    DecodedItem& operator=(const DecodedItem&) = delete;
    void** Slot() { return &value; }
    void* Release() { return std::exchange(value, nullptr); }
private:
    void* value = nullptr;
    const Item& item;
};

bool ItemNew(void** value, const Item& item);

void TemplateClear(void** value, const Template& tt) {
    if (!(tt.flags & StackOf) && tt.item->kind == Kind::Primitive && tt.item->utype == BooleanType)
        *reinterpret_cast<int*>(value) = static_cast<int>(tt.item->size);
    else
        *value = nullptr;
}

bool TemplateNew(void** value, const Template& tt) {
    if (tt.flags & Optional) {
        TemplateClear(value, tt);
        return true;
    }
    if (tt.flags & DefinedBy) {
        *value = nullptr;
        return true;
    }
    if (tt.flags & StackOf) {
        *value = LibreSslStackNew_nid_no_patch();
        return *value || Fail(MallocFailure);
    }
    return ItemNew(value, *tt.item);
}

bool PrimitiveNew(void** value, const Item& item) {
    switch (item.utype) {
    case ObjectType:
        *value = nullptr;
        return true;
    case BooleanType:
        *reinterpret_cast<int*>(value) = static_cast<int>(item.size);
        return true;
    case NullType:
        *value = reinterpret_cast<void*>(std::uintptr_t {1});
        return true;
    case Any: {
        auto* type = static_cast<Asn1Type*>(malloc_nid_postfix(sizeof(Asn1Type)));
        if (type) *type = {Undefined, nullptr};
        *value = type;
        break;
    }
    default:
        *value = NewString(item.utype);
        break;
    }
    return *value != nullptr;
}

bool NameNew(void** value) {
    std::unique_ptr<LibreSslX509Name, GuestFree> name(static_cast<LibreSslX509Name*>(malloc_nid_postfix(sizeof(LibreSslX509Name))));
    std::unique_ptr<LibreSslStack, StackFree> entries(name ? LibreSslStackNew_nid_no_patch() : nullptr);
    if (!entries) return Fail(MallocFailure);
    void* bytes = calloc_nid_postfix(1, sizeof(Buffer));
    if (!bytes) {
        LibreSslPutError_nid_no_patch(BufferLibrary, 0xfff, MallocFailure);
        return Fail(MallocFailure);
    }
    *name = {entries.release(), 1, bytes, nullptr, 0};
    *value = name.release();
    return true;
}

bool ItemNew(void** value, const Item& item) {
    *value = nullptr;
    switch (item.kind) {
    case Kind::Primitive:
        if (!PrimitiveNew(value, item)) return Fail(MallocFailure);
        return true;
    case Kind::MString:
        if (!(*value = NewString(Undefined))) return Fail(MallocFailure);
        return true;
    case Kind::Template:
        return TemplateNew(value, *item.templates) || Fail(MallocFailure);
    case Kind::Extern:
        if (&item == &NameItem) return NameNew(value) || Fail(MallocFailure);
        NotImplemented_nid_no_patch("OCSP_response_get1_basic: new X509");
    case Kind::Choice:
        if (!(*value = calloc_nid_postfix(1, item.size))) return Fail(MallocFailure);
        Selector(value) = -1;
        return true;
    case Kind::Sequence:
        if (!(*value = calloc_nid_postfix(1, item.size))) return Fail(MallocFailure);
        for (int index = 0; index < item.count; ++index)
            if (!TemplateNew(Field(value, item.templates[index]), item.templates[index])) return Fail(MallocFailure);
        return true;
    }
    return false;
}

bool FindEnd(const unsigned char*& in, std::int64_t length) {
    int expected = 1;
    const unsigned char* p = in;
    while (length > 0) {
        if (CheckEoc(p, length)) {
            if (--expected == 0) break;
            length -= 2;
            continue;
        }
        const unsigned char* const start = p;
        Tagged header {};
        if (!CheckTagged(header, p, length, -1, 0, false)) return Fail(NestedAsn1Error);
        if (header.indefinite) ++expected;
        else p += header.length;
        length -= p - start;
    }
    if (expected) return Fail(MissingEoc);
    in = p;
    return true;
}

bool DecodeBitString(Asn1String*& slot, const unsigned char* content, std::int64_t length) {
    if (length < 1) return Fail(StringTooShort);
    const int unused = content[0];
    if (length > 1 && unused >= 32) NotImplemented_nid_no_patch("OCSP_response_get1_basic: BIT STRING with 32 or more unused bits");
    Asn1String* target = slot;
    if (!target) {
        if (!(target = NewString(BitStringType))) return Fail(MallocFailure);
    }
    target->flags &= ~std::int64_t {BitsLeftFlag | 0x07};
    target->flags |= BitsLeftFlag | (unused & 0x07);
    unsigned char* data = nullptr;
    if (length-- > 1) {
        data = static_cast<unsigned char*>(malloc_nid_postfix(static_cast<std::size_t>(length)));
        if (!data) {
            Fail(MallocFailure);
            if (target != slot) LibreSslAsn1StringFree_nid_no_patch(target);
            return false;
        }
        std::memcpy(data, content + 1, static_cast<std::size_t>(length));
        data[length - 1] &= static_cast<unsigned char>(0xff << unused);
    }
    target->length = static_cast<int>(length);
    free_nid_postfix(target->data);
    target->data = data;
    target->type = BitStringType;
    slot = target;
    return true;
}

void TypeSet(Asn1Type* type, int utype) {
    if (type->value) {
        if (type->type == ObjectType) LibreSslAsn1ObjectFree_nid_no_patch(static_cast<LibreSslAsn1Object*>(type->value));
        else if (type->type != BooleanType && type->type != NullType) LibreSslAsn1StringFree_nid_no_patch(static_cast<Asn1String*>(type->value));
    }
    type->type = utype;
    type->value = nullptr;
}

bool ContentToValue(void** value, const unsigned char* content, std::int64_t length, int utype, unsigned char*& collected, const Item& item) {
    Asn1Type* type = nullptr;
    void** outer = nullptr;
    if (item.utype == Any) {
        if (!*value) {
            type = static_cast<Asn1Type*>(malloc_nid_postfix(sizeof(Asn1Type)));
            if (!type) {
                Fail(MallocFailure);
                free_nid_postfix(collected);
                collected = nullptr;
                return false;
            }
            *type = {Undefined, nullptr};
            *value = type;
        } else {
            type = static_cast<Asn1Type*>(*value);
        }
        if (utype != type->type) TypeSet(type, utype);
        outer = value;
        value = &type->value;
    }
    bool decoded = false;
    switch (utype) {
    case ObjectType:
        decoded = DecodeObject(*reinterpret_cast<LibreSslAsn1Object**>(value), content, length);
        break;
    case NullType:
        if (length) {
            Fail(NullIsWrongLength);
        } else {
            *value = reinterpret_cast<void*>(std::uintptr_t {1});
            decoded = true;
        }
        break;
    case BooleanType:
        if (length != 1) {
            Fail(BooleanIsWrongLength);
        } else {
            *reinterpret_cast<int*>(value) = content[0];
            decoded = true;
        }
        break;
    case BitStringType:
        decoded = DecodeBitString(*reinterpret_cast<Asn1String**>(value), content, length);
        break;
    case IntegerType:
    case EnumeratedType:
        decoded = DecodeInteger(*reinterpret_cast<Asn1String**>(value), content, length, utype);
        break;
    default:
        if (utype == BmpStringType && (length & 1)) {
            Fail(BmpStringIsWrongLength);
        } else if (utype == UniversalStringType && (length & 3)) {
            Fail(UniversalStringIsWrongLength);
        } else {
            decoded = DecodeOctetString(*reinterpret_cast<Asn1String**>(value), content, length, collected, utype);
            collected = nullptr;
        }
        break;
    }
    if (type && utype == NullType) type->value = nullptr;
    if (decoded) return true;
    if (type) LibreSslAsn1TypeFree_nid_no_patch(type);
    if (outer) *outer = nullptr;
    return false;
}

bool UsesCollectedBuffer(int utype) {
    switch (utype) {
    case ObjectType:
    case NullType:
    case BooleanType:
    case BitStringType:
    case IntegerType:
    case EnumeratedType:
        return false;
    default:
        return true;
    }
}

int PrimitiveDecode(void** value, const unsigned char*& in, std::int64_t available, const Item& item, int tag, int tagClass, bool optional) {
    if (!value) return Error(IllegalNull);
    int utype = item.utype;
    const unsigned char* p = in;
    if (utype == Any) {
        if (tag >= 0) return Error(IllegalTaggedAny);
        if (optional) return Error(IllegalOptionalAny);
        Tagged header {};
        if (!CheckTagged(header, p, available, -1, 0, false)) return Error(NestedAsn1Error);
        utype = header.objectClass ? Other : header.tag;
        p = in;
    }
    if (tag == -1) {
        tag = utype;
        tagClass = 0;
    }
    Tagged header {};
    const int result = CheckTagged(header, p, available, tag, tagClass, optional);
    if (!result) return Error(NestedAsn1Error);
    if (result == -1) return -1;
    std::vector<unsigned char> buffer;
    unsigned char* collected = nullptr;
    const unsigned char* content = p;
    std::int64_t length = header.length;
    if (utype == SequenceType || utype == SetType || utype == Other) {
        if (utype != Other && !header.constructed) return Error(TypeNotConstructed);
        content = in;
        if (header.indefinite) {
            if (!FindEnd(p, header.length)) return 0;
            length = p - content;
        } else {
            length = p - content + header.length;
            p += header.length;
        }
    } else if (header.constructed) {
        if (!Collect(buffer, p, header.length, header.indefinite, 0)) return 0;
        length = static_cast<std::int64_t>(buffer.size());
        content = buffer.data();
        if (UsesCollectedBuffer(utype)) {
            collected = static_cast<unsigned char*>(malloc_nid_postfix(buffer.size() + 1));
            if (!collected) return Error(MallocFailure);
            if (!buffer.empty()) std::memcpy(collected, buffer.data(), buffer.size());
            collected[buffer.size()] = 0;
            content = collected;
        }
    } else {
        p += header.length;
    }
    if (length > INT_MAX) throw std::length_error("OCSP_response_get1_basic: content longer than INT_MAX bytes");
    const bool decoded = ContentToValue(value, content, length, utype, collected, item);
    free_nid_postfix(collected);
    if (!decoded) return 0;
    in = p;
    return 1;
}

int ItemDecode(void** value, const unsigned char*& in, std::int64_t length, const Item& item, int tag, int tagClass, bool optional);

int TemplateNoExplicit(void** value, const unsigned char*& in, std::int64_t length, const Template& tt, bool optional) {
    const int tagClass = static_cast<int>(tt.flags & TagClass);
    const unsigned char* p = in;
    if (tt.flags & StackOf) {
        const int stackTag = (tt.flags & ImplicitTag) ? tt.tag : ((tt.flags & SetOf) ? SetType : SequenceType);
        const int stackClass = (tt.flags & ImplicitTag) ? tagClass : 0;
        Tagged header {};
        const int result = CheckTagged(header, p, length, stackTag, stackClass, optional);
        if (!result) return Error(NestedAsn1Error);
        if (result == -1) return -1;
        length = header.length;
        bool stackEoc = header.indefinite;
        auto* stack = static_cast<LibreSslStack*>(*value);
        if (!stack) {
            *value = stack = LibreSslStackNew_nid_no_patch();
        } else {
            while (stack->num > 0) {
                void* element = stack->data[--stack->num];
                ItemFree(&element, *tt.item);
            }
        }
        if (!stack) {
            Fail(MallocFailure);
            TemplateFree(value, tt);
            return 0;
        }
        while (length > 0) {
            const unsigned char* const start = p;
            if (CheckEoc(p, length)) {
                if (!stackEoc) {
                    Fail(UnexpectedEoc);
                    TemplateFree(value, tt);
                    return 0;
                }
                length -= p - start;
                stackEoc = false;
                break;
            }
            DecodedItem element(*tt.item);
            if (!ItemDecode(element.Slot(), p, length, *tt.item, -1, 0, false)) {
                Fail(NestedAsn1Error);
                TemplateFree(value, tt);
                return 0;
            }
            length -= p - start;
            if (!LibreSslStackPush_nid_no_patch(stack, *element.Slot())) {
                Fail(MallocFailure);
                TemplateFree(value, tt);
                return 0;
            }
            element.Release();
        }
        if (stackEoc) {
            Fail(MissingEoc);
            TemplateFree(value, tt);
            return 0;
        }
    } else {
        const bool implicit = (tt.flags & ImplicitTag) != 0;
        const int result = ItemDecode(value, p, length, *tt.item, implicit ? tt.tag : -1, implicit ? tagClass : 0, optional);
        if (!result) {
            Fail(NestedAsn1Error);
            TemplateFree(value, tt);
            return 0;
        }
        if (result == -1) return -1;
    }
    in = p;
    return 1;
}

int TemplateDecode(void** value, const unsigned char*& in, std::int64_t available, const Template& tt, bool optional) {
    if (!(tt.flags & ExplicitTag)) return TemplateNoExplicit(value, in, available, tt, optional);
    const unsigned char* p = in;
    Tagged header {};
    const int result = CheckTagged(header, p, available, tt.tag, static_cast<int>(tt.flags & TagClass), optional);
    const unsigned char* const start = p;
    if (!result) return Error(NestedAsn1Error);
    if (result == -1) return -1;
    if (!header.constructed) return Error(ExplicitTagNotConstructed);
    if (!TemplateNoExplicit(value, p, header.length, tt, false)) return Error(NestedAsn1Error);
    const std::int64_t length = header.length - (p - start);
    if (header.indefinite) {
        if (!CheckEoc(p, length)) {
            Fail(MissingEoc);
            TemplateFree(value, tt);
            return 0;
        }
    } else if (length) {
        Fail(ExplicitLengthMismatch);
        TemplateFree(value, tt);
        return 0;
    }
    in = p;
    return 1;
}

int ChoiceDecode(void** value, const unsigned char*& in, std::int64_t length, const Item& item, bool optional) {
    if (*value) {
        const int index = Selector(value);
        if (index >= 0 && index < item.count) {
            TemplateFree(Field(value, item.templates[index]), item.templates[index]);
            Selector(value) = -1;
        }
    } else if (!ItemNew(value, item)) {
        Fail(NestedAsn1Error);
        ItemFree(value, item);
        return 0;
    }
    const unsigned char* p = in;
    int index = 0;
    for (; index < item.count; ++index) {
        const Template& tt = item.templates[index];
        Selector(value) = index;
        const int result = TemplateDecode(Field(value, tt), p, length, tt, true);
        if (result > 0) break;
        Selector(value) = -1;
        if (result == -1) continue;
        Fail(NestedAsn1Error);
        ItemFree(value, item);
        return 0;
    }
    if (index == item.count) {
        if (optional) {
            ItemFree(value, item);
            return -1;
        }
        Fail(NoMatchingChoiceType);
        ItemFree(value, item);
        return 0;
    }
    in = p;
    return 1;
}

int SequenceDecode(void** value, const unsigned char*& in, std::int64_t length, const Item& item, int tag, int tagClass, bool optional) {
    const unsigned char* p = in;
    if (tag == -1) {
        tag = SequenceType;
        tagClass = 0;
    }
    Tagged header {};
    const int result = CheckTagged(header, p, length, tag, tagClass, optional);
    if (!result) {
        Fail(NestedAsn1Error);
        ItemFree(value, item);
        return 0;
    }
    if (result == -1) return -1;
    bool eoc = header.indefinite;
    const bool noLength = eoc;
    length = header.length;
    if (!header.constructed) {
        Fail(SequenceNotConstructed);
        ItemFree(value, item);
        return 0;
    }
    if (!*value && !ItemNew(value, item)) {
        Fail(NestedAsn1Error);
        ItemFree(value, item);
        return 0;
    }
    int index = 0;
    for (; index < item.count; ++index) {
        const Template& tt = Resolve(value, item.templates[index]);
        void** field = Field(value, tt);
        if (!length) break;
        const unsigned char* const start = p;
        if (CheckEoc(p, length)) {
            if (!eoc) {
                Fail(UnexpectedEoc);
                ItemFree(value, item);
                return 0;
            }
            length -= p - start;
            eoc = false;
            break;
        }
        const bool fieldOptional = index != item.count - 1 && (tt.flags & Optional);
        const int decoded = TemplateDecode(field, p, length, tt, fieldOptional);
        if (!decoded) {
            ItemFree(value, item);
            return 0;
        }
        if (decoded == -1) {
            TemplateFree(field, tt);
            continue;
        }
        length -= p - start;
    }
    if ((eoc && !CheckEoc(p, length)) || (!noLength && length)) {
        Fail(eoc ? MissingEoc : SequenceLengthMismatch);
        ItemFree(value, item);
        return 0;
    }
    for (; index < item.count; ++index) {
        const Template& tt = Resolve(value, item.templates[index]);
        if (!(tt.flags & Optional)) {
            Fail(FieldMissing);
            ItemFree(value, item);
            return 0;
        }
        TemplateFree(Field(value, tt), tt);
    }
    in = p;
    return 1;
}

int MStringDecode(void** value, const unsigned char*& in, std::int64_t length, const Item& item, bool optional) {
    const unsigned char* p = in;
    Tagged header {};
    int reason = 0;
    if (!CheckTagged(header, p, length, -1, 0, true)) reason = NestedAsn1Error;
    else if (header.objectClass != 0) reason = MStringNotUniversal;
    else if (header.tag > 30 || !(TagBits[header.tag] & item.utype)) reason = MStringWrongTag;
    if (reason) {
        if (optional && reason != NestedAsn1Error) return -1;
        Fail(reason);
        ItemFree(value, item);
        return 0;
    }
    const Item primitive {Kind::Primitive, header.tag, nullptr, 0, 0, item.name};
    return PrimitiveDecode(value, in, length, primitive, -1, 0, false);
}

bool CacheEncoding(LibreSslX509Name& name, const unsigned char* encoding, std::size_t length) {
    const std::size_t capacity = (length + 3) / 3 * 4;
    auto* data = length > BufferGrowthLimit ? nullptr : static_cast<unsigned char*>(calloc_nid_postfix(capacity, 1));
    if (!data) {
        LibreSslPutError_nid_no_patch(BufferLibrary, 0xfff, MallocFailure);
        return false;
    }
    std::memcpy(data, encoding, length);
    *static_cast<Buffer*>(name.bytes) = {length, data, capacity};
    return true;
}

void AppendElement(std::vector<unsigned char>& out, int tag, bool constructed, const std::vector<unsigned char>& content) {
    const int form = constructed ? 0x20 : 0;
    if (tag < 31) {
        out.push_back(static_cast<unsigned char>(form | tag));
    } else {
        out.push_back(static_cast<unsigned char>(form | 0x1f));
        int shift = 0;
        while (tag >> (shift + 7)) shift += 7;
        for (; shift > 0; shift -= 7) out.push_back(static_cast<unsigned char>(0x80 | ((tag >> shift) & 0x7f)));
        out.push_back(static_cast<unsigned char>(tag & 0x7f));
    }
    const std::uint64_t length = content.size();
    if (length < 0x80) {
        out.push_back(static_cast<unsigned char>(length));
    } else {
        int count = 1;
        while (count < 8 && length >> (count * 8)) ++count;
        out.push_back(static_cast<unsigned char>(0x80 | count));
        while (count-- > 0) out.push_back(static_cast<unsigned char>(length >> (count * 8)));
    }
    out.insert(out.end(), content.begin(), content.end());
}

bool IsSpace(unsigned char character) {
    return character == ' ' || (character >= '\t' && character <= '\r');
}

std::vector<unsigned char> CanonicalText(const unsigned char* text, std::size_t length) {
    while (length && IsSpace(*text)) {
        ++text;
        --length;
    }
    while (length && IsSpace(text[length - 1])) --length;
    std::vector<unsigned char> canonical;
    canonical.reserve(length);
    for (std::size_t index = 0; index < length; ++index) {
        const unsigned char character = text[index];
        if (!IsSpace(character)) canonical.push_back(static_cast<unsigned char>(character >= 'A' && character <= 'Z' ? character | 0x20 : character));
        else if (canonical.back() != ' ') canonical.push_back(' ');
    }
    return canonical;
}

bool AppendCanonicalValue(std::vector<unsigned char>& out, Asn1String& value) {
    if (value.type >= 0 && value.type <= 30 && (TagBits[value.type] & CanonicalMask)) {
        unsigned char* text = nullptr;
        const int length = ASN1_STRING_to_UTF8_nid_postfix(&text, &value);
        if (length < 0) return false;
        const std::unique_ptr<unsigned char, GuestFree> owned(text);
        AppendElement(out, Utf8StringType, false, CanonicalText(text, static_cast<std::size_t>(length)));
        return true;
    }
    std::vector<unsigned char> content;
    if (value.length > 0) content.assign(value.data, value.data + value.length);
    if (value.type == SequenceType) {
        out.insert(out.end(), content.begin(), content.end());
        return true;
    }
    if (value.type == BitStringType) {
        const int unused = content.empty() ? 0 : static_cast<int>(value.flags & 0x07);
        if (!content.empty()) content.back() &= static_cast<unsigned char>(0xff << unused);
        content.insert(content.begin(), static_cast<unsigned char>(unused));
    } else if (value.type == EnumeratedType && (content.empty() || content.front() > 0x7f)) {
        content.insert(content.begin(), 0);
    }
    AppendElement(out, value.type, false, content);
    return true;
}

bool Canonicalize(LibreSslX509Name& name) {
    const int count = name.entries->num;
    if (!count) return true;
    const auto entryAt = [&name](int index) { return reinterpret_cast<const LibreSslX509NameEntry*>(name.entries->data[index]); };
    std::vector<unsigned char> canonical;
    std::vector<std::vector<unsigned char>> members;
    for (int index = 0; index < count; ++index) {
        const auto* entry = entryAt(index);
        const auto* object = static_cast<const LibreSslAsn1Object*>(entry->object);
        std::vector<unsigned char> fields;
        AppendElement(fields, ObjectType, false, {object->data, object->data + object->length});
        if (!AppendCanonicalValue(fields, *static_cast<Asn1String*>(entry->value))) return false;
        AppendElement(members.emplace_back(), SequenceType, true, fields);
        if (index + 1 < count && entryAt(index + 1)->set == entry->set) continue;
        std::sort(members.begin(), members.end());
        std::vector<unsigned char> set;
        for (const auto& member : members) set.insert(set.end(), member.begin(), member.end());
        AppendElement(canonical, SetType, true, set);
        members.clear();
    }
    if (canonical.size() > INT_MAX) throw std::length_error("X509_NAME: canonical encoding longer than INT_MAX bytes");
    name.canonEnc = static_cast<unsigned char*>(malloc_nid_postfix(canonical.size()));
    if (!name.canonEnc) return false;
    std::memcpy(name.canonEnc, canonical.data(), canonical.size());
    name.canonEnclen = static_cast<int>(canonical.size());
    return true;
}

bool MoveEntries(LibreSslX509Name& name, LibreSslStack& sets) {
    for (int set = 0; set < sets.num; ++set) {
        auto* entries = reinterpret_cast<LibreSslStack*>(sets.data[set]);
        for (int index = 0; index < entries->num; ++index) {
            reinterpret_cast<LibreSslX509NameEntry*>(entries->data[index])->set = set;
            if (!LibreSslStackPush_nid_no_patch(name.entries, entries->data[index])) return false;
            entries->data[index] = nullptr;
        }
    }
    return true;
}

int NameDecode(void** value, const unsigned char*& in, std::int64_t length, int tag, int tagClass, bool optional) {
    const unsigned char* p = in;
    DecodedItem internal(NameInternalItem);
    const int result = ItemDecode(internal.Slot(), p, length, NameInternalItem, tag, tagClass, optional);
    if (result <= 0) return result;
    if (*value) {
        LibreSslX509NameFree_nid_no_patch(*value);
        *value = nullptr;
    }
    void* created = nullptr;
    if (!NameNew(&created)) return Error(NestedAsn1Error);
    std::unique_ptr<LibreSslX509Name, NameFree> name(static_cast<LibreSslX509Name*>(created));
    if (!CacheEncoding(*name, in, static_cast<std::size_t>(p - in))) return Error(NestedAsn1Error);
    if (!MoveEntries(*name, *static_cast<LibreSslStack*>(*internal.Slot())) || !Canonicalize(*name)) return Error(NestedAsn1Error);
    name->modified = 0;
    *value = name.release();
    in = p;
    return 1;
}

int ItemDecode(void** value, const unsigned char*& in, std::int64_t length, const Item& item, int tag, int tagClass, bool optional) {
    if (!value) return 0;
    switch (item.kind) {
    case Kind::Primitive:
        return PrimitiveDecode(value, in, length, item, tag, tagClass, optional);
    case Kind::MString:
        return MStringDecode(value, in, length, item, optional);
    case Kind::Template:
        return TemplateDecode(value, in, length, *item.templates, optional);
    case Kind::Extern:
        if (&item == &NameItem) return NameDecode(value, in, length, tag, tagClass, optional);
        NotImplemented_nid_no_patch("OCSP_response_get1_basic: embedded X509 certificate");
    case Kind::Choice:
        return ChoiceDecode(value, in, length, item, optional);
    case Kind::Sequence:
        return SequenceDecode(value, in, length, item, tag, tagClass, optional);
    }
    return 0;
}

const Item& ExtensionValueItem(LibreSslExtensionValue type) {
    switch (type) {
    case LibreSslExtensionValue::GeneralizedTime:
        return GeneralizedTimeItem;
    case LibreSslExtensionValue::Null:
        return NullItem;
    case LibreSslExtensionValue::Object:
        return ObjectItem;
    case LibreSslExtensionValue::CrlId:
        return CrlIdItem;
    case LibreSslExtensionValue::BitString:
        return BitStringItem;
    case LibreSslExtensionValue::OctetString:
        return OctetStringItem;
    case LibreSslExtensionValue::IA5String:
        return IA5StringItem;
    case LibreSslExtensionValue::Integer:
        return IntegerItem;
    case LibreSslExtensionValue::Enumerated:
        return EnumeratedItem;
    case LibreSslExtensionValue::BasicConstraints:
        return BasicConstraintsItem;
    case LibreSslExtensionValue::AuthorityKeyId:
        return AuthorityKeyIdItem;
    case LibreSslExtensionValue::GeneralNames:
        return GeneralNamesItem;
    case LibreSslExtensionValue::ExtendedKeyUsage:
        return ExtendedKeyUsageItem;
    case LibreSslExtensionValue::CertificatePolicies:
        return CertificatePoliciesItem;
    case LibreSslExtensionValue::CrlDistributionPoints:
        return CrlDistributionPointsItem;
    case LibreSslExtensionValue::IssuingDistributionPoint:
        return IssuingDistributionPointItem;
    case LibreSslExtensionValue::AuthorityInfoAccess:
        return AuthorityInfoAccessItem;
    case LibreSslExtensionValue::PrivateKeyUsagePeriod:
        return PrivateKeyUsagePeriodItem;
    case LibreSslExtensionValue::Sxnet:
        return SxnetItem;
    case LibreSslExtensionValue::PolicyConstraints:
        return PolicyConstraintsItem;
    case LibreSslExtensionValue::PolicyMappings:
        return PolicyMappingsItem;
    case LibreSslExtensionValue::NameConstraints:
        return NameConstraintsItem;
    case LibreSslExtensionValue::ProxyCertInfo:
        return ProxyCertInfoItem;
    case LibreSslExtensionValue::ServiceLocator:
        return ServiceLocatorItem;
    }
    throw std::invalid_argument("LibreSslExtensionValue: unknown item");
}

}

namespace {

template <typename T>
T LoadGuest(const T* source, const char* function) {
    T value{};
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&value, source, sizeof(T));
    errno = savedErrno;
    if (!ok) GuestFault_nid_no_patch(function);
    return value;
}

std::vector<unsigned char> LoadGuestBytes(const unsigned char* source, std::size_t size, const char* function) {
    std::vector<unsigned char> bytes;
    unsigned char chunk[4096];
    for (std::size_t done = 0; done < size;) {
        const std::size_t count = std::min(size - done, sizeof(chunk));
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(chunk, source + done, count);
        errno = savedErrno;
        if (!ok) GuestFault_nid_no_patch(function);
        bytes.insert(bytes.end(), chunk, chunk + count);
        done += count;
    }
    return bytes;
}

int GuestObjectNid(const LibreSslAsn1Object* guestObject, const char* function) {
    if (!guestObject) return LibreSslObjectNid_nid_no_patch(nullptr);
    LibreSslAsn1Object object = LoadGuest(guestObject, function);
    if (object.nid != 0 || !object.data || object.length <= 0) return LibreSslObjectNid_nid_no_patch(&object);
    const std::vector<unsigned char> data = LoadGuestBytes(object.data, static_cast<std::size_t>(object.length), function);
    object.data = data.data();
    return LibreSslObjectNid_nid_no_patch(&object);
}

}

void* LibreSslExtensionValueDecode_nid_no_patch(LibreSslExtensionValue type, const unsigned char* data, std::int64_t length) {
    const Item& item = ExtensionValueItem(type);
    const unsigned char* p = data;
    DecodedItem value(item);
    if (ItemDecode(value.Slot(), p, length, item, -1, 0, false) > 0) return value.Release();
    return nullptr;
}

void LibreSslExtensionValueFree_nid_no_patch(LibreSslExtensionValue type, void* value) {
    ItemFree(&value, ExtensionValueItem(type));
}

extern "C" {

LibreSslOcspBasicResponse* APS5_VABI OCSP_response_get1_basic_nid_postfix(LibreSslOcspResponse* response) {
    if (!response) GuestFault_nid_no_patch(__func__);
    const LibreSslOcspResponse fields = LoadGuest(response, __func__);
    const auto* guestBytes = static_cast<const LibreSslOcspResponseBytes*>(fields.responseBytes);
    if (!guestBytes) {
        LibreSslPutError_nid_no_patch(OcspLibrary, 0xfff, NoResponseData);
        return nullptr;
    }
    const LibreSslOcspResponseBytes bytes = LoadGuest(guestBytes, __func__);
    if (GuestObjectNid(bytes.responseType, __func__) != BasicResponseNid) {
        LibreSslPutError_nid_no_patch(OcspLibrary, 0xfff, NotBasicResponse);
        return nullptr;
    }
    if (!bytes.response) GuestFault_nid_no_patch(__func__);
    const Asn1String octets = LoadGuest(bytes.response, __func__);
    if (!octets.data && octets.length) GuestFault_nid_no_patch(__func__);
    const std::vector<unsigned char> data = octets.length > 0 ? LoadGuestBytes(octets.data, static_cast<std::size_t>(octets.length), __func__) : std::vector<unsigned char>{};
    const unsigned char* p = octets.length > 0 ? data.data() : octets.data;
    DecodedItem decoded(BasicResponseItem);
    if (ItemDecode(decoded.Slot(), p, octets.length, BasicResponseItem, -1, 0, false) > 0) return static_cast<LibreSslOcspBasicResponse*>(decoded.Release());
    Fail(DecodeError);
    return nullptr;
}

void APS5_VABI OCSP_BASICRESP_free_nid_postfix(LibreSslOcspBasicResponse* response) {
    void* value = response;
    ItemFree(&value, BasicResponseItem);
}

}
