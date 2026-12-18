/* Derived from LibreSSL 2.5.4 (openbsd 2e2c612066aa993717528a0249c15c51128d61cb) src/lib/libcrypto/x509v3/v3_prn.c (v3_prn.c,v 1.19),
 * x509v3/v3_lib.c (v3_lib.c,v 1.17), x509v3/ext_dat.h (ext_dat.h,v 1.13), x509v3/v3_ocsp.c (v3_ocsp.c,v 1.15),
 * asn1/f_string.c (f_string.c,v 1.17), asn1/f_int.c (f_int.c,v 1.18), asn1/asn1_lib.c (asn1_lib.c,v 1.38),
 * bio/b_dump.c (b_dump.c,v 1.21), bio/b_print.c (b_print.c,v 1.25), x509v3/v3_alt.c (v3_alt.c,v 1.27),
 * x509v3/v3_bitst.c (v3_bitst.c,v 1.14), x509v3/v3_skey.c (v3_skey.c,v 1.15), x509v3/v3_akey.c (v3_akey.c,v 1.19),
 * x509v3/v3_bcons.c (v3_bcons.c,v 1.15), x509v3/v3_cpols.c (v3_cpols.c,v 1.25), x509v3/v3_crld.c (v3_crld.c,v 1.21),
 * x509v3/v3_info.c (v3_info.c,v 1.25), x509v3/v3_ia5.c (v3_ia5.c,v 1.17), x509v3/v3_int.c (v3_int.c,v 1.11),
 * x509v3/v3_enum.c (v3_enum.c,v 1.12), x509v3/v3_extku.c (v3_extku.c,v 1.15), x509v3/v3_pku.c (v3_pku.c,v 1.13),
 * x509v3/v3_sxnet.c (v3_sxnet.c,v 1.19), x509v3/v3_pcons.c (v3_pcons.c,v 1.11),
 * x509v3/v3_pmaps.c (v3_pmaps.c,v 1.11), x509v3/v3_ncons.c (v3_ncons.c,v 1.11), x509v3/v3_pci.c (v3_pci.c,v 1.12),
 * x509v3/v3_utl.c (v3_utl.c,v 1.26), asn1/asn1_par.c (asn1_par.c,v 1.25), asn1/a_bitstr.c (a_bitstr.c,v 1.24),
 * asn1/a_int.c (a_int.c,v 1.31), asn1/a_enum.c (a_enum.c,v 1.18) and bn/bn_print.c (bn_print.c,v 1.31) */
/* $OpenBSD: v3_prn.c,v 1.19 2016/12/30 15:54:49 jsing Exp $ */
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
/* X509 v3 extension utilities */
/* $OpenBSD: v3_lib.c,v 1.17 2017/01/29 17:49:23 beck Exp $ */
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
/* X509 v3 extension utilities */
/* $OpenBSD: ext_dat.h,v 1.13 2016/12/21 15:49:29 jsing Exp $ */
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
/* $OpenBSD: v3_ocsp.c,v 1.15 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: f_string.c,v 1.17 2017/01/29 17:49:22 beck Exp $ */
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
/* $OpenBSD: f_int.c,v 1.18 2017/01/29 17:49:22 beck Exp $ */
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
/* $OpenBSD: asn1_lib.c,v 1.38 2017/01/29 17:49:22 beck Exp $ */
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
/* $OpenBSD: b_dump.c,v 1.21 2015/04/23 06:11:19 deraadt Exp $ */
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
/*
 * Stolen from tjh's ssl/ssl_trc.c stuff.
 */
/* $OpenBSD: b_print.c,v 1.25 2014/06/12 15:49:28 deraadt Exp $ */
/* Theo de Raadt places this file in the public domain. */
/* $OpenBSD: v3_alt.c,v 1.27 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_bitst.c,v 1.14 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_skey.c,v 1.15 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_akey.c,v 1.19 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_ia5.c,v 1.17 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_int.c,v 1.11 2016/12/30 15:54:49 jsing Exp $ */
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
/* $OpenBSD: v3_enum.c,v 1.12 2016/12/30 15:54:49 jsing Exp $ */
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
/* $OpenBSD: v3_pci.c,v 1.12 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: v3_utl.c,v 1.26 2017/01/29 17:49:23 beck Exp $ */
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
/* X509 v3 extension utilities */
/* $OpenBSD: asn1_par.c,v 1.25 2015/09/30 19:01:14 jsing Exp $ */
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
/* $OpenBSD: a_int.c,v 1.31 2017/01/29 17:49:22 beck Exp $ */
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
/* $OpenBSD: a_enum.c,v 1.18 2017/01/29 17:49:22 beck Exp $ */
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
/* $OpenBSD: bn_print.c,v 1.31 2017/01/29 17:49:22 beck Exp $ */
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
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Asn1Der.hpp"
#include "prx/libSceLibreSsl/include/Bio.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl/include/ObjectTable.hpp"
#include "prx/libSceLibreSsl/include/OcspResponse.hpp"
#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"

namespace {

constexpr int OcspLibrary = 39;
constexpr int AnyFunction = 0xfff;
constexpr int MallocFailure = 65;
constexpr int BooleanIsWrongLength = 106;
constexpr int HeaderTooLong = 123;
constexpr int TooLong = 155;
constexpr int InvalidObjectEncoding = 216;
constexpr int OctetStringType = 4;
constexpr int NegativeFlag = 0x100;
constexpr int NegativeIntegerType = 0x102;
constexpr int NegativeEnumeratedType = 0x10a;
constexpr int EnumeratedType = 10;
constexpr std::uint64_t UnknownMask = std::uint64_t {0xf} << 16;
constexpr std::uint64_t DefaultUnknown = 0;
constexpr std::uint64_t ErrorUnknown = std::uint64_t {1} << 16;
constexpr std::uint64_t ParseUnknown = std::uint64_t {2} << 16;
constexpr std::uint64_t DumpUnknown = std::uint64_t {3} << 16;
constexpr std::uint64_t NameOneLine = 0x82031f;
constexpr int DumpWidth = 16;
constexpr int MaximumDumpIndent = 128;
constexpr int ParseDumpIndent = 6;
constexpr int CpsQualifier = 164;
constexpr int NoticeQualifier = 165;

constexpr int OtherNameType = 0;
constexpr int EmailType = 1;
constexpr int DnsType = 2;
constexpr int X400Type = 3;
constexpr int DirectoryNameType = 4;
constexpr int EdiPartyType = 5;
constexpr int UriType = 6;
constexpr int IpAddressType = 7;
constexpr int RegisteredIdType = 8;

struct Extension {
    LibreSslAsn1Object* object;
    int critical;
    Asn1String* value;
};

static_assert(sizeof(Extension) == 24 && offsetof(Extension, critical) == 8 && offsetof(Extension, value) == 16);

enum class Method {
    NetscapeCertType,
    Ia5String,
    SubjectKeyId,
    KeyUsage,
    PrivateKeyUsagePeriod,
    GeneralNames,
    BasicConstraints,
    Integer,
    CertificatePolicies,
    AuthorityKeyId,
    CrlDistributionPoints,
    ExtendedKeyUsage,
    CrlReason,
    GeneralizedTime,
    Sxnet,
    InfoAccess,
    Nonce,
    CrlId,
    NoCheck,
    ServiceLocator,
    PolicyConstraints,
    Object,
    ProxyCertInfo,
    NameConstraints,
    PolicyMappings,
    IssuingDistributionPoint,
};

struct StandardExtension {
    int nid;
    Method method;
};

constexpr StandardExtension StandardExtensions[] {
    {71, Method::NetscapeCertType}, {72, Method::Ia5String}, {73, Method::Ia5String}, {74, Method::Ia5String},
    {75, Method::Ia5String}, {76, Method::Ia5String}, {77, Method::Ia5String}, {78, Method::Ia5String},
    {82, Method::SubjectKeyId}, {83, Method::KeyUsage}, {84, Method::PrivateKeyUsagePeriod}, {85, Method::GeneralNames},
    {86, Method::GeneralNames}, {87, Method::BasicConstraints}, {88, Method::Integer}, {89, Method::CertificatePolicies},
    {90, Method::AuthorityKeyId}, {103, Method::CrlDistributionPoints}, {126, Method::ExtendedKeyUsage}, {140, Method::Integer},
    {141, Method::CrlReason}, {142, Method::GeneralizedTime}, {143, Method::Sxnet}, {177, Method::InfoAccess},
    {366, Method::Nonce}, {367, Method::CrlId}, {368, Method::ExtendedKeyUsage}, {369, Method::NoCheck},
    {370, Method::GeneralizedTime}, {371, Method::ServiceLocator}, {398, Method::InfoAccess}, {401, Method::PolicyConstraints},
    {430, Method::Object}, {663, Method::ProxyCertInfo}, {666, Method::NameConstraints}, {747, Method::PolicyMappings},
    {748, Method::Integer}, {770, Method::IssuingDistributionPoint}, {771, Method::GeneralNames}, {857, Method::CrlDistributionPoints},
};

static_assert(std::is_sorted(std::begin(StandardExtensions), std::end(StandardExtensions),
    [](const StandardExtension& left, const StandardExtension& right) { return left.nid < right.nid; }));

constexpr const char* NetscapeCertTypeNames[] {
    "SSL Client", "SSL Server", "S/MIME", "Object Signing", "Unused", "SSL CA", "S/MIME CA", "Object Signing CA",
};

constexpr const char* KeyUsageNames[] {
    "Digital Signature", "Non Repudiation", "Key Encipherment", "Data Encipherment", "Key Agreement",
    "Certificate Sign", "CRL Sign", "Encipher Only", "Decipher Only",
};

constexpr const char* ReasonNames[] {
    "Unused", "Key Compromise", "CA Compromise", "Affiliation Changed", "Superseded",
    "Cessation Of Operation", "Certificate Hold", "Privilege Withdrawn", "AA Compromise",
};

struct ReasonCode {
    std::int64_t code;
    const char* name;
};

constexpr ReasonCode CrlReasons[] {
    {0, "Unspecified"}, {1, "Key Compromise"}, {2, "CA Compromise"}, {3, "Affiliation Changed"}, {4, "Superseded"},
    {5, "Cessation Of Operation"}, {6, "Certificate Hold"}, {8, "Remove From CRL"}, {9, "Privilege Withdrawn"},
    {10, "AA Compromise"},
};

constexpr const char* TagNames[] {
    "EOC", "BOOLEAN", "INTEGER", "BIT STRING", "OCTET STRING", "NULL", "OBJECT", "OBJECT DESCRIPTOR", "EXTERNAL", "REAL",
    "ENUMERATED", "<ASN1 11>", "UTF8STRING", "<ASN1 13>", "<ASN1 14>", "<ASN1 15>", "SEQUENCE", "SET",
    "NUMERICSTRING", "PRINTABLESTRING", "T61STRING", "VIDEOTEXSTRING", "IA5STRING", "UTCTIME", "GENERALIZEDTIME",
    "GRAPHICSTRING", "VISIBLESTRING", "GENERALSTRING", "UNIVERSALSTRING", "<ASN1 29>", "BMPSTRING",
};

const StandardExtension* FindExtension(int nid) {
    if (nid < 0) return nullptr;
    const auto* found = std::lower_bound(std::begin(StandardExtensions), std::end(StandardExtensions), nid,
        [](const StandardExtension& entry, int value) { return entry.nid < value; });
    if (found == std::end(StandardExtensions) || found->nid != nid) return nullptr;
    return found;
}

int Shifted(int indent, int delta) {
    if ((delta > 0 && indent > INT_MAX - delta) || (delta < 0 && indent < INT_MIN - delta))
        throw std::overflow_error("X509V3_EXT_print: the indent overflows int");
    return indent + delta;
}

std::string Padding(int indent) {
    if (indent == INT_MIN) throw std::invalid_argument("X509V3_EXT_print: indent INT_MIN has no field width");
    return std::string(static_cast<std::size_t>(indent < 0 ? -indent : indent), ' ');
}

int Printf(LibreSsl::Bio* out, const std::string& line) {
    if (line.size() > static_cast<std::size_t>(INT_MAX)) return -1;
    LibreSslBioWrite_nid_no_patch(out, line.data(), static_cast<int>(line.size()));
    return static_cast<int>(line.size());
}

int Indented(LibreSsl::Bio* out, int indent, std::string_view text) {
    const std::string padding = Padding(indent);
    if (padding.size() + text.size() > static_cast<std::size_t>(INT_MAX)) return -1;
    return Printf(out, padding + std::string(text));
}

int Write(LibreSsl::Bio* out, std::string_view text) {
    return LibreSslBioWrite_nid_no_patch(out, text.data(), static_cast<int>(text.size()));
}

int Puts(LibreSsl::Bio* out, const std::string& text) {
    return BIO_puts_nid_postfix(out, text.c_str());
}

std::string Format(const char* format, long long value) {
    char field[32];
    std::snprintf(field, sizeof field, format, value);
    return field;
}

std::string Text(const Asn1String* string) {
    if (!string->data) return "(null)";
    const auto* data = reinterpret_cast<const char*>(string->data);
    return std::string(data, strnlen(data, static_cast<std::size_t>(std::max(string->length, 0))));
}

std::string ObjectText(const LibreSslAsn1Object* object, int size) {
    std::vector<char> buffer(static_cast<std::size_t>(size));
    i2t_ASN1_OBJECT_nid_postfix(buffer.data(), size, object);
    return std::string(buffer.data(), strnlen(buffer.data(), buffer.size()));
}

bool BitSet(const Asn1String* bits, int bit) {
    const int byte = bit / 8;
    if (!bits || bits->length < byte + 1 || !bits->data) return false;
    return (bits->data[byte] & (1 << (7 - (bit & 7)))) != 0;
}

std::string HexString(const Asn1String* string) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string text;
    for (int index = 0; index < string->length; ++index) {
        if (index) text += ':';
        text += digits[(string->data[index] >> 4) & 0x0f];
        text += digits[string->data[index] & 0x0f];
    }
    return text;
}

std::string Decimal(const Asn1String* integer, int negativeType) {
    std::vector<unsigned char> number;
    if (integer->length > 0) number.assign(integer->data, integer->data + integer->length);
    std::size_t start = 0;
    while (start < number.size() && number[start] == 0) ++start;
    if (start == number.size()) return "0";
    std::vector<std::uint32_t> groups;
    while (start < number.size()) {
        std::uint64_t remainder = 0;
        for (std::size_t index = start; index < number.size(); ++index) {
            const std::uint64_t current = (remainder << 8) | number[index];
            number[index] = static_cast<unsigned char>(current / 1000000000u);
            remainder = current % 1000000000u;
        }
        groups.push_back(static_cast<std::uint32_t>(remainder));
        while (start < number.size() && number[start] == 0) ++start;
    }
    std::string text = integer->type == negativeType ? "-" : "";
    text += std::to_string(groups.back());
    for (auto group = groups.rbegin() + 1; group != groups.rend(); ++group) {
        const std::string digits = std::to_string(*group);
        text.append(9 - digits.size(), '0');
        text += digits;
    }
    return text;
}

int WriteHex(LibreSsl::Bio* out, const Asn1String& string, int written) {
    static constexpr char digits[] = "0123456789ABCDEF";
    for (int index = 0; index < string.length; ++index) {
        if (index != 0 && index % 35 == 0) {
            if (LibreSslBioWrite_nid_no_patch(out, "\\\n", 2) != 2) return -1;
            written += 2;
        }
        const char pair[2] {digits[(string.data[index] >> 4) & 0x0f], digits[string.data[index] & 0x0f]};
        if (LibreSslBioWrite_nid_no_patch(out, pair, 2) != 2) return -1;
        written += 2;
    }
    return written;
}

int PrintString(LibreSsl::Bio* out, const Asn1String& string) {
    if (string.length == 0) return LibreSslBioWrite_nid_no_patch(out, "0", 1) == 1 ? 1 : -1;
    return WriteHex(out, string, 0);
}

int PrintInteger(LibreSsl::Bio* out, const Asn1String& integer) {
    int written = 0;
    if (integer.type & NegativeFlag) {
        if (LibreSslBioWrite_nid_no_patch(out, "-", 1) != 1) return -1;
        written = 1;
    }
    if (integer.length == 0) return LibreSslBioWrite_nid_no_patch(out, "00", 2) == 2 ? written + 2 : -1;
    return WriteHex(out, integer, written);
}

int Dump(LibreSsl::Bio* out, const unsigned char* data, int length, int indent) {
    int trailing = 0;
    for (; length > 0 && (data[length - 1] == ' ' || data[length - 1] == '\0'); --length) ++trailing;
    indent = std::clamp(indent, 0, MaximumDumpIndent);
    const std::string prefix(static_cast<std::size_t>(indent), ' ');
    const int width = DumpWidth - ((indent - (indent > 6 ? 6 : indent) + 3) / 4);
    if (width == 0) throw std::domain_error("X509V3_EXT_print: BIO_dump_indent divides by a zero dump width");
    int rows = length / width;
    if (rows * width < length) ++rows;
    int result = 0;
    char field[20];
    for (int row = 0; row < rows; ++row) {
        std::string line = prefix;
        std::snprintf(field, sizeof field, "%04x - ", static_cast<unsigned>(row * width));
        line += field;
        for (int column = 0; column < width; ++column) {
            if (row * width + column >= length) {
                line += "   ";
            } else {
                std::snprintf(field, sizeof field, "%02x%c", data[row * width + column], column == 7 ? '-' : ' ');
                line += field;
            }
        }
        line += "  ";
        for (int column = 0; column < width; ++column) {
            if (row * width + column >= length) break;
            const unsigned char character = data[row * width + column];
            line += character >= ' ' && character <= '~' ? static_cast<char>(character) : '.';
        }
        line += "\n";
        result += LibreSslBioWrite_nid_no_patch(out, line.data(), static_cast<int>(line.size()));
    }
    if (trailing > 0) {
        std::snprintf(field, sizeof field, "%04x", static_cast<unsigned>(length + trailing));
        const std::string line = prefix + field + " - <SPACES/NULS>\n";
        result += LibreSslBioWrite_nid_no_patch(out, line.data(), static_cast<int>(line.size()));
    }
    return result;
}

std::vector<unsigned char> IntegerContent(const unsigned char* p, std::int64_t length, bool& negative) {
    negative = false;
    std::vector<unsigned char> magnitude;
    if (!length) return magnitude;
    if (!(p[0] & 0x80)) {
        if (p[0] == 0 && length != 1) {
            ++p;
            --length;
        }
        magnitude.assign(p, p + length);
        return magnitude;
    }
    negative = true;
    if (p[0] == 0xff && length != 1) {
        ++p;
        --length;
    }
    magnitude.assign(static_cast<std::size_t>(length), 0);
    std::int64_t remaining = length;
    std::int64_t index = length - 1;
    while (remaining && !p[index]) {
        --remaining;
        --index;
    }
    if (!remaining) {
        magnitude[0] = 1;
        magnitude.push_back(0);
        return magnitude;
    }
    magnitude[static_cast<std::size_t>(index)] = static_cast<unsigned char>((p[index] ^ 0xff) + 1);
    for (--index; index >= 0; --index) magnitude[static_cast<std::size_t>(index)] = p[index] ^ 0xff;
    return magnitude;
}

class ParseDump {
public:
    ParseDump(LibreSsl::Bio* out, const unsigned char* data, std::int64_t size, bool indented)
        : out_(out), data_(data), size_(size), indented_(indented) {}

    int Parse(std::int64_t& position, std::int64_t length, int depth) {
        std::int64_t p = position;
        const std::int64_t total = p + length;
        std::int64_t start = p - 1;
        const auto finish = [&](int result) {
            position = p;
            return result;
        };
        while (p < total && start < p) {
            start = p;
            std::int64_t contentLength = 0;
            int tag = 0;
            int tagClass = 0;
            const int header = Header(p, contentLength, tag, tagClass, length);
            if (header & 0x80) {
                Write(out_, "Error in encoding\n");
                return finish(0);
            }
            const std::int64_t headerLength = p - start;
            length -= headerLength;
            Printf(out_, Format("%5lld:", start));
            std::string line = Format("d=%-2lld ", depth) + Format("hl=%lld ", headerLength);
            line += header != 0x21 ? Format("l=%4lld ", contentLength) : std::string("l=inf  ");
            Printf(out_, line);
            if (!Info(tag, tagClass, header, indented_ ? depth : 0)) return finish(0);
            if (header & 0x20) {
                const std::int64_t end = p + contentLength;
                if (Write(out_, "\n") <= 0) return finish(0);
                if (header == 0x21 && contentLength == 0) {
                    for (;;) {
                        const int result = Parse(p, total - p, depth + 1);
                        if (result == 0) return finish(0);
                        if (result == 2 || p >= total) break;
                    }
                } else {
                    while (p < end)
                        if (!Parse(p, contentLength, depth + 1)) return finish(0);
                }
            } else if (tagClass != 0) {
                p += contentLength;
                if (Write(out_, "\n") <= 0) return finish(0);
            } else {
                bool newline = false;
                if (!Primitive(p, contentLength, tag, newline)) return finish(0);
                if (!newline && Write(out_, "\n") <= 0) return finish(0);
                p += contentLength;
                if (tag == 0) return finish(2);
            }
            length -= contentLength;
        }
        return finish(1);
    }

private:
    unsigned char At(std::int64_t offset) const {
        if (offset < 0 || offset >= size_)
            throw std::out_of_range("X509V3_EXT_print: ASN1_parse_dump reads past the extension value");
        return data_[offset];
    }

    const unsigned char* Content(std::int64_t offset, std::int64_t length) const {
        if (offset < 0 || offset > size_ || length > size_ - offset)
            throw std::out_of_range("X509V3_EXT_print: ASN1_parse_dump reads past the extension value");
        return data_ + offset;
    }

    bool Length(std::int64_t& position, bool& indefinite, std::int64_t& length, int max) const {
        std::int64_t p = position;
        std::uint64_t value = 0;
        if (max-- < 1) return false;
        if (At(p) == 0x80) {
            indefinite = true;
            ++p;
        } else {
            indefinite = false;
            unsigned count = At(p) & 0x7fu;
            if (At(p++) & 0x80) {
                if (max < static_cast<int>(count)) return false;
                while (count && At(p) == 0) {
                    ++p;
                    --count;
                }
                if (count > sizeof(std::int64_t)) return false;
                while (count-- > 0) value = (value << 8) | At(p++);
            } else {
                value = count;
            }
        }
        if (value > static_cast<std::uint64_t>(INT64_MAX)) return false;
        position = p;
        length = static_cast<std::int64_t>(value);
        return true;
    }

    int Header(std::int64_t& position, std::int64_t& length, int& tag, int& tagClass, std::int64_t limit) const {
        std::int64_t p = position;
        std::int64_t max = limit;
        const auto failed = [] {
            LibreSslDer::Fail(HeaderTooLong);
            return 0x80;
        };
        if (!max) return failed();
        const unsigned char first = At(p);
        int result = first & 0x20;
        tagClass = first & 0xc0;
        if ((first & 0x1f) == 0x1f) {
            ++p;
            if (--max == 0) return failed();
            std::int64_t number = 0;
            while (At(p) & 0x80) {
                number = (number << 7) | (At(p++) & 0x7f);
                if (--max == 0) return failed();
                if (number > (INT_MAX >> 7)) return failed();
            }
            number = (number << 7) | (At(p++) & 0x7f);
            tag = static_cast<int>(number);
            if (--max == 0) return failed();
        } else {
            tag = first & 0x1f;
            ++p;
            if (--max == 0) return failed();
        }
        bool indefinite = false;
        if (!Length(p, indefinite, length, static_cast<int>(max))) return failed();
        if (indefinite && !(result & 0x20)) return failed();
        if (length > limit - (p - position)) {
            LibreSslDer::Fail(TooLong);
            result |= 0x80;
        }
        position = p;
        return result | (indefinite ? 1 : 0);
    }

    bool Info(int tag, int tagClass, int header, int indent) {
        if (LibreSslBioWrite_nid_no_patch(out_, header & 0x20 ? "cons: " : "prim: ", 6) < 6) return false;
        for (int count = std::clamp(indent, 0, 128); count > 0; --count)
            if (BIO_puts_nid_postfix(out_, " ") != 1) break;
        std::string name;
        if ((tagClass & 0xc0) == 0xc0) name = "priv [ " + std::to_string(tag) + " ] ";
        else if ((tagClass & 0x80) == 0x80) name = "cont [ " + std::to_string(tag) + " ]";
        else if ((tagClass & 0x40) == 0x40) name = "appl [ " + std::to_string(tag) + " ]";
        else if (tag > 30) name = "<ASN1 " + std::to_string(tag) + ">";
        else name = TagNames[tag];
        if (name.size() < 18) name.append(18 - name.size(), ' ');
        return Printf(out_, name) > 0;
    }

    bool PrintObject(std::int64_t p, std::int64_t length) {
        bool valid = length > 0;
        const unsigned char* content = nullptr;
        if (valid) {
            content = Content(p, length);
            valid = !(content[length - 1] & 0x80);
            for (std::int64_t index = 0; valid && index < length; ++index)
                if (content[index] == 0x80 && (!index || !(content[index - 1] & 0x80))) valid = false;
        }
        if (!valid) {
            LibreSslDer::Fail(InvalidObjectEncoding);
            return Write(out_, ":BAD OBJECT") > 0;
        }
        if (Write(out_, ":") <= 0) return false;
        const LibreSslAsn1Object object {nullptr, nullptr, 0, static_cast<int>(length), content, 0};
        i2a_ASN1_OBJECT_nid_postfix(out_, &object);
        return true;
    }

    bool PrintInteger(std::int64_t p, std::int64_t length) {
        bool negative = false;
        const std::vector<unsigned char> magnitude = IntegerContent(length ? Content(p, length) : nullptr, length, negative);
        if (Write(out_, ":") <= 0) return false;
        if (negative && Write(out_, "-") <= 0) return false;
        for (const unsigned char byte : magnitude) Printf(out_, Format("%02llX", byte));
        return !magnitude.empty() || Write(out_, "00") > 0;
    }

    bool PrintOctetString(std::int64_t p, std::int64_t length, bool& newline) {
        if (length <= 0) return true;
        const unsigned char* content = Content(p, length);
        bool printable = true;
        for (std::int64_t index = 0; printable && index < length; ++index) {
            const unsigned char character = content[index];
            if ((character < ' ' && character != '\n' && character != '\r' && character != '\t') || character > '~')
                printable = false;
        }
        if (printable) {
            if (Write(out_, ":") <= 0) return false;
            return LibreSslBioWrite_nid_no_patch(out_, content, static_cast<int>(length)) > 0;
        }
        return DumpContent(content, length, newline);
    }

    bool DumpContent(const unsigned char* content, std::int64_t length, bool& newline) {
        if (!newline && Write(out_, "\n") <= 0) return false;
        if (Dump(out_, content, static_cast<int>(length), ParseDumpIndent) <= 0) return false;
        newline = true;
        return true;
    }

    bool Primitive(std::int64_t p, std::int64_t length, int tag, bool& newline) {
        switch (tag) {
        case 19:
        case 20:
        case 22:
        case 26:
        case 18:
        case 12:
        case 23:
        case 24:
            if (Write(out_, ":") <= 0) return false;
            return length <= 0 || LibreSslBioWrite_nid_no_patch(out_, Content(p, length), static_cast<int>(length)) == length;
        case 6:
            return PrintObject(p, length);
        case 1: {
            int value = -1;
            if (length != 1) LibreSslDer::Fail(BooleanIsWrongLength);
            else value = *Content(p, 1);
            if (value < 0 && Write(out_, "Bad boolean\n") <= 0) return false;
            Printf(out_, Format(":%lld", value));
            return true;
        }
        case 30:
            return true;
        case 4:
            return PrintOctetString(p, length, newline);
        case 2:
        case EnumeratedType:
            return PrintInteger(p, length);
        default:
            return length <= 0 || DumpContent(Content(p, length), length, newline);
        }
    }

    LibreSsl::Bio* out_;
    const unsigned char* data_;
    std::int64_t size_;
    bool indented_;
};

template <typename T>
T LoadGuest(const T* source) {
    T value{};
    const int savedErrno = errno;
    const bool ok = GuestCopyIn_nid_no_patch(&value, source, sizeof(T));
    errno = savedErrno;
    if (!ok) NotImplementedAt_nid_no_patch("X509V3_EXT_print", __FILE__, __LINE__);
    return value;
}

std::vector<unsigned char> LoadGuestBytes(const unsigned char* source, std::size_t size) {
    std::vector<unsigned char> bytes;
    unsigned char chunk[4096];
    for (std::size_t done = 0; done < size;) {
        const std::size_t count = std::min(size - done, sizeof(chunk));
        const int savedErrno = errno;
        const bool ok = GuestCopyIn_nid_no_patch(chunk, source + done, count);
        errno = savedErrno;
        if (!ok) NotImplementedAt_nid_no_patch("X509V3_EXT_print", __FILE__, __LINE__);
        bytes.insert(bytes.end(), chunk, chunk + count);
        done += count;
    }
    return bytes;
}

int GuestObjectNid(const LibreSslAsn1Object* guestObject) {
    if (!guestObject) return LibreSslObjectNid_nid_no_patch(nullptr);
    LibreSslAsn1Object object = LoadGuest(guestObject);
    if (object.nid != 0 || !object.data || object.length <= 0) return LibreSslObjectNid_nid_no_patch(&object);
    const std::vector<unsigned char> data = LoadGuestBytes(object.data, static_cast<std::size_t>(object.length));
    object.data = data.data();
    return LibreSslObjectNid_nid_no_patch(&object);
}

struct HostString {
    Asn1String value;
    std::vector<unsigned char> bytes;
};

HostString ExtensionValue(const Extension& extension) {
    if (!extension.value) throw std::invalid_argument("X509V3_EXT_print: null extension value");
    HostString result{LoadGuest(extension.value), {}};
    if (result.value.length < 0) throw std::invalid_argument("X509V3_EXT_print: negative extension value length");
    if (!result.value.data && result.value.length) throw std::invalid_argument("X509V3_EXT_print: null extension value data");
    if (result.value.length > 0) {
        result.bytes = LoadGuestBytes(result.value.data, static_cast<std::size_t>(result.value.length));
        result.value.data = result.bytes.data();
    }
    return result;
}

int PrintUnknown(LibreSsl::Bio* out, const Extension& extension, std::uint64_t flag, int indent, bool supported) {
    switch (flag & UnknownMask) {
    case DefaultUnknown:
        return 0;
    case ErrorUnknown:
        Indented(out, indent, supported ? "<Parse Error>" : "<Not Supported>");
        return 1;
    case ParseUnknown: {
        const HostString value = ExtensionValue(extension);
        ParseDump dump(out, value.value.data, value.value.length, indent != 0);
        std::int64_t position = 0;
        return dump.Parse(position, value.value.length, 0);
    }
    case DumpUnknown: {
        const HostString value = ExtensionValue(extension);
        return Dump(out, value.value.data, value.value.length, indent);
    }
    default:
        return 1;
    }
}

Asn1String* DecodeNonce(const Asn1String& value) {
    Asn1String* nonce = LibreSslDer::NewString(OctetStringType);
    if (nonce) {
        auto* data = static_cast<unsigned char*>(realloc_nid_postfix(nullptr, static_cast<std::size_t>(value.length) + 1));
        if (data) {
            nonce->data = data;
            nonce->length = value.length;
            if (value.data) {
                std::memcpy(data, value.data, static_cast<std::size_t>(value.length));
                data[value.length] = 0;
            }
            return nonce;
        }
        LibreSslDer::Fail(MallocFailure);
        LibreSslAsn1StringFree_nid_no_patch(nonce);
    }
    LibreSslPutError_nid_no_patch(OcspLibrary, AnyFunction, MallocFailure);
    return nullptr;
}

LibreSslExtensionValue ValueType(Method method) {
    switch (method) {
    case Method::NetscapeCertType:
    case Method::KeyUsage:
        return LibreSslExtensionValue::BitString;
    case Method::Ia5String:
        return LibreSslExtensionValue::IA5String;
    case Method::SubjectKeyId:
        return LibreSslExtensionValue::OctetString;
    case Method::PrivateKeyUsagePeriod:
        return LibreSslExtensionValue::PrivateKeyUsagePeriod;
    case Method::GeneralNames:
        return LibreSslExtensionValue::GeneralNames;
    case Method::BasicConstraints:
        return LibreSslExtensionValue::BasicConstraints;
    case Method::Integer:
        return LibreSslExtensionValue::Integer;
    case Method::CertificatePolicies:
        return LibreSslExtensionValue::CertificatePolicies;
    case Method::AuthorityKeyId:
        return LibreSslExtensionValue::AuthorityKeyId;
    case Method::CrlDistributionPoints:
        return LibreSslExtensionValue::CrlDistributionPoints;
    case Method::ExtendedKeyUsage:
        return LibreSslExtensionValue::ExtendedKeyUsage;
    case Method::CrlReason:
        return LibreSslExtensionValue::Enumerated;
    case Method::GeneralizedTime:
        return LibreSslExtensionValue::GeneralizedTime;
    case Method::Sxnet:
        return LibreSslExtensionValue::Sxnet;
    case Method::InfoAccess:
        return LibreSslExtensionValue::AuthorityInfoAccess;
    case Method::CrlId:
        return LibreSslExtensionValue::CrlId;
    case Method::NoCheck:
        return LibreSslExtensionValue::Null;
    case Method::ServiceLocator:
        return LibreSslExtensionValue::ServiceLocator;
    case Method::PolicyConstraints:
        return LibreSslExtensionValue::PolicyConstraints;
    case Method::Object:
        return LibreSslExtensionValue::Object;
    case Method::ProxyCertInfo:
        return LibreSslExtensionValue::ProxyCertInfo;
    case Method::NameConstraints:
        return LibreSslExtensionValue::NameConstraints;
    case Method::PolicyMappings:
        return LibreSslExtensionValue::PolicyMappings;
    case Method::IssuingDistributionPoint:
        return LibreSslExtensionValue::IssuingDistributionPoint;
    case Method::Nonce:
        break;
    }
    throw std::logic_error("X509V3_EXT_print: method without an ASN.1 item");
}

struct Value {
    std::optional<std::string> name;
    std::optional<std::string> value;
};

using Values = std::optional<std::vector<Value>>;

void Add(Values& values, std::optional<std::string> name, std::optional<std::string> value) {
    if (!values) values.emplace();
    values->push_back({std::move(name), std::move(value)});
}

template <typename T>
const T& Element(const LibreSslStack* stack, int index) {
    return *static_cast<const T*>(static_cast<void*>(stack->data[index]));
}

int Count(const LibreSslStack* stack) {
    return stack ? stack->num : -1;
}

void AddGeneralName(Values& values, const LibreSslGeneralName& name) {
    const auto* string = static_cast<const Asn1String*>(name.value);
    switch (name.type) {
    case OtherNameType:
        Add(values, "othername", "<unsupported>");
        break;
    case X400Type:
        Add(values, "X400Name", "<unsupported>");
        break;
    case EdiPartyType:
        Add(values, "EdiPartyName", "<unsupported>");
        break;
    case EmailType:
    case DnsType:
    case UriType: {
        const char* label = name.type == EmailType ? "email" : name.type == DnsType ? "DNS" : "URI";
        if (string->data) Add(values, label, Text(string));
        else Add(values, label, std::nullopt);
        break;
    }
    case DirectoryNameType: {
        char line[256];
        X509_NAME_oneline_nid_postfix(name.value, line, sizeof line);
        Add(values, "DirName", std::string(line, strnlen(line, sizeof line)));
        break;
    }
    case IpAddressType: {
        const unsigned char* p = string->data;
        if (string->length == 4) {
            Add(values, "IP Address", std::to_string(p[0]) + "." + std::to_string(p[1]) + "." + std::to_string(p[2]) + "."
                + std::to_string(p[3]));
        } else if (string->length == 16) {
            std::string text;
            for (int group = 0; group < 8; ++group, p += 2) {
                text += Format("%llX", p[0] << 8 | p[1]);
                if (group != 7) text += ':';
            }
            Add(values, "IP Address", text);
        } else {
            Add(values, "IP Address", "<invalid>");
        }
        break;
    }
    case RegisteredIdType:
        Add(values, "Registered ID", ObjectText(static_cast<const LibreSslAsn1Object*>(name.value), 256));
        break;
    default:
        break;
    }
}

Values GeneralNamesValues(const LibreSslStack* names, Values values) {
    for (int index = 0; index < Count(names); ++index) AddGeneralName(values, Element<LibreSslGeneralName>(names, index));
    if (!values) values.emplace();
    return values;
}

void PrintGeneralName(LibreSsl::Bio* out, const LibreSslGeneralName& name) {
    const auto* string = static_cast<const Asn1String*>(name.value);
    switch (name.type) {
    case OtherNameType:
        Printf(out, "othername:<unsupported>");
        break;
    case X400Type:
        Printf(out, "X400Name:<unsupported>");
        break;
    case EdiPartyType:
        Printf(out, "EdiPartyName:<unsupported>");
        break;
    case EmailType:
        Printf(out, "email:" + Text(string));
        break;
    case DnsType:
        Printf(out, "DNS:" + Text(string));
        break;
    case UriType:
        Printf(out, "URI:" + Text(string));
        break;
    case DirectoryNameType:
        Printf(out, "DirName: ");
        X509_NAME_print_ex_nid_postfix(out, static_cast<const LibreSslX509Name*>(name.value), 0, NameOneLine);
        break;
    case IpAddressType: {
        const unsigned char* p = string->data;
        if (string->length == 4) {
            Printf(out, "IP Address:" + std::to_string(p[0]) + "." + std::to_string(p[1]) + "." + std::to_string(p[2]) + "."
                + std::to_string(p[3]));
        } else if (string->length == 16) {
            Printf(out, "IP Address");
            for (int group = 0; group < 8; ++group, p += 2) Printf(out, Format(":%llX", p[0] << 8 | p[1]));
            Puts(out, "\n");
        } else {
            Printf(out, "IP Address:<invalid>");
        }
        break;
    }
    case RegisteredIdType:
        Printf(out, "Registered ID");
        i2a_ASN1_OBJECT_nid_postfix(out, static_cast<const LibreSslAsn1Object*>(name.value));
        break;
    default:
        break;
    }
}

void PrintValues(LibreSsl::Bio* out, const std::vector<Value>& values, int indent, bool multiline) {
    if (!multiline || values.empty()) {
        Indented(out, indent, "");
        if (values.empty()) Puts(out, "<EMPTY>\n");
    }
    for (std::size_t index = 0; index < values.size(); ++index) {
        if (multiline) Indented(out, indent, "");
        else if (index > 0) Printf(out, ", ");
        const Value& value = values[index];
        if (!value.name) Puts(out, *value.value);
        else if (!value.value) Puts(out, *value.name);
        else Printf(out, *value.name + ":" + *value.value);
        if (multiline) Puts(out, "\n");
    }
}

int PrintList(LibreSsl::Bio* out, const Values& values, int indent, bool multiline) {
    if (!values) return 0;
    PrintValues(out, *values, indent, multiline);
    return 1;
}

int PrintText(LibreSsl::Bio* out, const std::optional<std::string>& text, int indent) {
    if (!text) return 0;
    Indented(out, indent, *text);
    return 1;
}

Values BitValues(const Asn1String* bits, const char* const* names, int count) {
    Values values;
    for (int bit = 0; bit < count; ++bit)
        if (BitSet(bits, bit)) Add(values, names[bit], std::nullopt);
    return values;
}

std::optional<std::string> Ia5Text(const Asn1String* string) {
    if (!string->length) return std::nullopt;
    return Text(string);
}

std::optional<std::string> KeyIdText(const Asn1String* string) {
    if (!string->data || !string->length) return std::nullopt;
    return HexString(string);
}

std::int64_t EnumeratedValue(const Asn1String* value) {
    const bool negative = value->type == NegativeEnumeratedType;
    if (!negative && value->type != EnumeratedType) return -1;
    if (value->length > 8) return -1;
    if (!value->data) return 0;
    std::uint64_t magnitude = 0;
    for (int index = 0; index < value->length; ++index) magnitude = (magnitude << 8) | value->data[index];
    if (magnitude > static_cast<std::uint64_t>(INT64_MAX))
        throw std::invalid_argument("X509V3_EXT_print: ASN1_ENUMERATED_get overflows long");
    return negative ? -static_cast<std::int64_t>(magnitude) : static_cast<std::int64_t>(magnitude);
}

std::optional<std::string> ReasonText(const Asn1String* value) {
    const std::int64_t code = EnumeratedValue(value);
    for (const ReasonCode& reason : CrlReasons)
        if (reason.code == code) return std::string(reason.name);
    return Decimal(value, NegativeEnumeratedType);
}

Values BasicConstraintsValues(const LibreSslBasicConstraints& constraints) {
    Values values;
    Add(values, "CA", constraints.ca ? "TRUE" : "FALSE");
    if (constraints.pathLength) Add(values, "pathlen", Decimal(constraints.pathLength, NegativeIntegerType));
    return values;
}

Values AuthorityKeyIdValues(const LibreSslAuthorityKeyId& keyId) {
    Values values;
    if (keyId.keyId) Add(values, "keyid", KeyIdText(keyId.keyId));
    if (keyId.issuer) values = GeneralNamesValues(keyId.issuer, std::move(values));
    if (keyId.serial) Add(values, "serial", KeyIdText(keyId.serial));
    return values;
}

Values ObjectValues(const LibreSslStack* objects) {
    Values values;
    for (int index = 0; index < Count(objects); ++index)
        Add(values, std::nullopt, ObjectText(&Element<LibreSslAsn1Object>(objects, index), 80));
    return values;
}

Values InfoAccessValues(const LibreSslStack* descriptions) {
    Values values;
    for (int index = 0; index < Count(descriptions); ++index) {
        const auto& description = Element<LibreSslAccessDescription>(descriptions, index);
        AddGeneralName(values, *description.location);
        Value& added = (*values)[static_cast<std::size_t>(index)];
        added.name = ObjectText(description.method, 80) + " - " + *added.name;
    }
    if (!values) values.emplace();
    return values;
}

Values PolicyConstraintsValues(const LibreSslPolicyConstraints& constraints) {
    Values values;
    if (constraints.requireExplicitPolicy)
        Add(values, "Require Explicit Policy", Decimal(constraints.requireExplicitPolicy, NegativeIntegerType));
    if (constraints.inhibitPolicyMapping)
        Add(values, "Inhibit Policy Mapping", Decimal(constraints.inhibitPolicyMapping, NegativeIntegerType));
    return values;
}

Values PolicyMappingValues(const LibreSslStack* mappings) {
    Values values;
    for (int index = 0; index < Count(mappings); ++index) {
        const auto& mapping = Element<LibreSslPolicyMapping>(mappings, index);
        Add(values, ObjectText(mapping.issuerDomainPolicy, 80), ObjectText(mapping.subjectDomainPolicy, 80));
    }
    return values;
}

int PrintUsagePeriod(LibreSsl::Bio* out, const LibreSslPrivateKeyUsagePeriod& period, int indent) {
    Indented(out, indent, "");
    if (period.notBefore) {
        Write(out, "Not Before: ");
        ASN1_TIME_print_nid_postfix(out, period.notBefore);
        if (period.notAfter) Write(out, ", ");
    }
    if (period.notAfter) {
        Write(out, "Not After: ");
        ASN1_TIME_print_nid_postfix(out, period.notAfter);
    }
    return 1;
}

int PrintSxnet(LibreSsl::Bio* out, const LibreSslSxnet& sxnet, int indent) {
    const std::int64_t version = ASN1_INTEGER_get_nid_postfix(sxnet.version);
    if (version == INT64_MAX) throw std::overflow_error("X509V3_EXT_print: the SXNET version plus one overflows long");
    char hex[32];
    std::snprintf(hex, sizeof hex, " (0x%llX)", static_cast<unsigned long long>(version));
    Indented(out, indent, "Version: " + Format("%lld", version + 1) + hex);
    for (int index = 0; index < Count(sxnet.ids); ++index) {
        const auto& id = Element<LibreSslSxnetId>(sxnet.ids, index);
        Printf(out, "\n" + Padding(indent) + "Zone: " + Decimal(id.zone, NegativeIntegerType) + ", User: ");
        ASN1_STRING_print_nid_postfix(out, id.user);
    }
    return 1;
}

void PrintNotice(LibreSsl::Bio* out, const LibreSslUserNotice& notice, int indent) {
    if (notice.reference) {
        const LibreSslNoticeReference& reference = *notice.reference;
        Indented(out, indent, "Organization: " + Text(reference.organization) + "\n");
        Indented(out, indent, std::string("Number") + (Count(reference.numbers) > 1 ? "s" : "") + ": ");
        for (int index = 0; index < Count(reference.numbers); ++index) {
            if (index) Puts(out, ", ");
            Puts(out, Decimal(&Element<Asn1String>(reference.numbers, index), NegativeIntegerType));
        }
        Puts(out, "\n");
    }
    if (notice.explicitText) Indented(out, indent, "Explicit Text: " + Text(notice.explicitText) + "\n");
}

int PrintPolicies(LibreSsl::Bio* out, const LibreSslStack* policies, int indent) {
    for (int index = 0; index < Count(policies); ++index) {
        const auto& policy = Element<LibreSslPolicyInfo>(policies, index);
        Indented(out, indent, "Policy: ");
        i2a_ASN1_OBJECT_nid_postfix(out, policy.policyId);
        Puts(out, "\n");
        if (!policy.qualifiers) continue;
        const int qualifierIndent = Shifted(indent, 2);
        for (int qualifierIndex = 0; qualifierIndex < Count(policy.qualifiers); ++qualifierIndex) {
            const auto& qualifier = Element<LibreSslPolicyQualifier>(policy.qualifiers, qualifierIndex);
            switch (LibreSslObjectNid_nid_no_patch(qualifier.qualifierId)) {
            case CpsQualifier:
                Indented(out, qualifierIndent, "CPS: " + Text(static_cast<const Asn1String*>(qualifier.value)) + "\n");
                break;
            case NoticeQualifier:
                Indented(out, qualifierIndent, "User Notice:\n");
                PrintNotice(out, *static_cast<const LibreSslUserNotice*>(qualifier.value), Shifted(qualifierIndent, 2));
                break;
            default:
                Indented(out, Shifted(qualifierIndent, 2), "Unknown Qualifier: ");
                i2a_ASN1_OBJECT_nid_postfix(out, qualifier.qualifierId);
                Puts(out, "\n");
                break;
            }
        }
    }
    return 1;
}

void PrintNames(LibreSsl::Bio* out, const LibreSslStack* names, int indent) {
    for (int index = 0; index < Count(names); ++index) {
        Indented(out, Shifted(indent, 2), "");
        PrintGeneralName(out, Element<LibreSslGeneralName>(names, index));
        Puts(out, "\n");
    }
}

void PrintDistributionPointName(LibreSsl::Bio* out, const LibreSslDistributionPointName& name, int indent) {
    if (name.type == 0) {
        Indented(out, indent, "Full Name:\n");
        PrintNames(out, name.name, indent);
        return;
    }
    const LibreSslX509Name relative {name.name, 0, nullptr, nullptr, 0};
    Indented(out, indent, "Relative Name:\n" + Padding(Shifted(indent, 2)));
    X509_NAME_print_ex_nid_postfix(out, &relative, 0, NameOneLine);
    Puts(out, "\n");
}

void PrintReasons(LibreSsl::Bio* out, const char* label, const Asn1String* reasons, int indent) {
    Indented(out, indent, std::string(label) + ":\n" + Padding(Shifted(indent, 2)));
    bool first = true;
    for (int bit = 0; bit < static_cast<int>(std::size(ReasonNames)); ++bit) {
        if (!BitSet(reasons, bit)) continue;
        if (!first) Puts(out, ", ");
        first = false;
        Puts(out, ReasonNames[bit]);
    }
    Puts(out, first ? "<EMPTY>\n" : "\n");
}

int PrintDistributionPoints(LibreSsl::Bio* out, const LibreSslStack* points, int indent) {
    for (int index = 0; index < Count(points); ++index) {
        Puts(out, "\n");
        const auto& point = Element<LibreSslDistributionPoint>(points, index);
        if (point.name) PrintDistributionPointName(out, *point.name, indent);
        if (point.reasons) PrintReasons(out, "Reasons", point.reasons, indent);
        if (point.crlIssuer) {
            Indented(out, indent, "CRL Issuer:\n");
            PrintNames(out, point.crlIssuer, indent);
        }
    }
    return 1;
}

int PrintIssuingDistributionPoint(LibreSsl::Bio* out, const LibreSslIssuingDistributionPoint& point, int indent) {
    if (point.name) PrintDistributionPointName(out, *point.name, indent);
    if (point.onlyUser > 0) Indented(out, indent, "Only User Certificates\n");
    if (point.onlyCa > 0) Indented(out, indent, "Only CA Certificates\n");
    if (point.indirectCrl > 0) Indented(out, indent, "Indirect CRL\n");
    if (point.onlySomeReasons) PrintReasons(out, "Only Some Reasons", point.onlySomeReasons, indent);
    if (point.onlyAttributes > 0) Indented(out, indent, "Only Attribute Certificates\n");
    if (!point.name && point.onlyUser <= 0 && point.onlyCa <= 0 && point.indirectCrl <= 0 && !point.onlySomeReasons
        && point.onlyAttributes <= 0)
        Indented(out, indent, "<EMPTY>\n");
    return 1;
}

void PrintConstraintAddress(LibreSsl::Bio* out, const Asn1String& address) {
    const unsigned char* p = address.data;
    Puts(out, "IP:");
    if (address.length == 8) {
        std::string text;
        for (int index = 0; index < 8; ++index) text += std::to_string(p[index]) + (index == 3 ? "/" : index == 7 ? "" : ".");
        Printf(out, text);
    } else if (address.length == 32) {
        for (int group = 0; group < 16; ++group, p += 2) {
            Printf(out, Format("%llX", p[0] << 8 | p[1]));
            if (group == 7) Puts(out, "/");
            else if (group != 15) Puts(out, ":");
        }
    } else {
        Printf(out, "IP Address:<invalid>");
    }
}

void PrintSubtrees(LibreSsl::Bio* out, const LibreSslStack* subtrees, int indent, const char* label) {
    if (Count(subtrees) > 0) Indented(out, indent, std::string(label) + ":\n");
    for (int index = 0; index < Count(subtrees); ++index) {
        const auto& subtree = Element<LibreSslGeneralSubtree>(subtrees, index);
        Indented(out, Shifted(indent, 2), "");
        if (subtree.base->type == IpAddressType) PrintConstraintAddress(out, *static_cast<const Asn1String*>(subtree.base->value));
        else PrintGeneralName(out, *subtree.base);
        Puts(out, "\n");
    }
}

int PrintProxyCertInfo(LibreSsl::Bio* out, const LibreSslProxyCertInfo& info, int indent) {
    Indented(out, indent, "Path Length Constraint: ");
    if (info.pathLength) PrintInteger(out, *info.pathLength);
    else Printf(out, "infinite");
    Puts(out, "\n");
    Indented(out, indent, "Policy Language: ");
    i2a_ASN1_OBJECT_nid_postfix(out, info.policy->language);
    Puts(out, "\n");
    if (info.policy->policy && info.policy->policy->data)
        Indented(out, indent, "Policy Text: " + Text(info.policy->policy) + "\n");
    return 1;
}

int PrintServiceLocator(LibreSsl::Bio* out, const LibreSslServiceLocator& locator, int indent) {
    if (Indented(out, indent, "Issuer: ") <= 0) return 0;
    if (X509_NAME_print_ex_nid_postfix(out, locator.issuer, 0, NameOneLine) <= 0) return 0;
    for (int index = 0; index < Count(locator.locator); ++index) {
        const auto& description = Element<LibreSslAccessDescription>(locator.locator, index);
        if (Printf(out, "\n" + Padding(Shifted(indent, indent))) <= 0) return 0;
        if (i2a_ASN1_OBJECT_nid_postfix(out, description.method) <= 0) return 0;
        if (Puts(out, " - ") <= 0) return 0;
        PrintGeneralName(out, *description.location);
    }
    return 1;
}

int PrintCrlId(LibreSsl::Bio* out, const LibreSslOcspCrlId& crlId, int indent) {
    if (crlId.crlUrl) {
        if (Indented(out, indent, "crlUrl: ") <= 0) return 0;
        if (!ASN1_STRING_print_nid_postfix(out, crlId.crlUrl)) return 0;
        if (LibreSslBioWrite_nid_no_patch(out, "\n", 1) <= 0) return 0;
    }
    if (crlId.crlNum) {
        if (Indented(out, indent, "crlNum: ") <= 0) return 0;
        if (PrintInteger(out, *crlId.crlNum) <= 0) return 0;
        if (LibreSslBioWrite_nid_no_patch(out, "\n", 1) <= 0) return 0;
    }
    if (crlId.crlTime) {
        if (Indented(out, indent, "crlTime: ") <= 0) return 0;
        if (!ASN1_TIME_print_nid_postfix(out, crlId.crlTime)) return 0;
        if (LibreSslBioWrite_nid_no_patch(out, "\n", 1) <= 0) return 0;
    }
    return 1;
}

int PrintValue(LibreSsl::Bio* out, Method method, void* value, int indent) {
    switch (method) {
    case Method::NetscapeCertType:
        return PrintList(out, BitValues(static_cast<Asn1String*>(value), NetscapeCertTypeNames,
            static_cast<int>(std::size(NetscapeCertTypeNames))), indent, false);
    case Method::KeyUsage:
        return PrintList(out, BitValues(static_cast<Asn1String*>(value), KeyUsageNames,
            static_cast<int>(std::size(KeyUsageNames))), indent, false);
    case Method::Ia5String:
        return PrintText(out, Ia5Text(static_cast<Asn1String*>(value)), indent);
    case Method::SubjectKeyId:
        return PrintText(out, KeyIdText(static_cast<Asn1String*>(value)), indent);
    case Method::PrivateKeyUsagePeriod:
        return PrintUsagePeriod(out, *static_cast<LibreSslPrivateKeyUsagePeriod*>(value), indent);
    case Method::GeneralNames:
        return PrintList(out, GeneralNamesValues(static_cast<LibreSslStack*>(value), std::nullopt), indent, false);
    case Method::BasicConstraints:
        return PrintList(out, BasicConstraintsValues(*static_cast<LibreSslBasicConstraints*>(value)), indent, false);
    case Method::Integer:
        return PrintText(out, Decimal(static_cast<Asn1String*>(value), NegativeIntegerType), indent);
    case Method::CertificatePolicies:
        return PrintPolicies(out, static_cast<LibreSslStack*>(value), indent);
    case Method::AuthorityKeyId:
        return PrintList(out, AuthorityKeyIdValues(*static_cast<LibreSslAuthorityKeyId*>(value)), indent, true);
    case Method::CrlDistributionPoints:
        return PrintDistributionPoints(out, static_cast<LibreSslStack*>(value), indent);
    case Method::ExtendedKeyUsage:
        return PrintList(out, ObjectValues(static_cast<LibreSslStack*>(value)), indent, false);
    case Method::CrlReason:
        return PrintText(out, ReasonText(static_cast<Asn1String*>(value)), indent);
    case Method::GeneralizedTime:
        if (Indented(out, indent, "") <= 0) return 0;
        return ASN1_TIME_print_nid_postfix(out, static_cast<Asn1String*>(value)) != 0;
    case Method::Sxnet:
        return PrintSxnet(out, *static_cast<LibreSslSxnet*>(value), indent);
    case Method::InfoAccess:
        return PrintList(out, InfoAccessValues(static_cast<LibreSslStack*>(value)), indent, true);
    case Method::Nonce:
        if (Indented(out, indent, "") <= 0) return 0;
        return PrintString(out, *static_cast<Asn1String*>(value)) > 0;
    case Method::CrlId:
        return PrintCrlId(out, *static_cast<LibreSslOcspCrlId*>(value), indent);
    case Method::NoCheck:
        return 1;
    case Method::ServiceLocator:
        return PrintServiceLocator(out, *static_cast<LibreSslServiceLocator*>(value), indent);
    case Method::PolicyConstraints:
        return PrintList(out, PolicyConstraintsValues(*static_cast<LibreSslPolicyConstraints*>(value)), indent, false);
    case Method::Object:
        if (Indented(out, indent, "") <= 0) return 0;
        return i2a_ASN1_OBJECT_nid_postfix(out, static_cast<LibreSslAsn1Object*>(value)) > 0;
    case Method::ProxyCertInfo:
        return PrintProxyCertInfo(out, *static_cast<LibreSslProxyCertInfo*>(value), indent);
    case Method::NameConstraints: {
        const auto& constraints = *static_cast<LibreSslNameConstraints*>(value);
        PrintSubtrees(out, constraints.permitted, indent, "Permitted");
        PrintSubtrees(out, constraints.excluded, indent, "Excluded");
        return 1;
    }
    case Method::PolicyMappings:
        return PrintList(out, PolicyMappingValues(static_cast<LibreSslStack*>(value)), indent, false);
    case Method::IssuingDistributionPoint:
        return PrintIssuingDistributionPoint(out, *static_cast<LibreSslIssuingDistributionPoint*>(value), indent);
    }
    throw std::logic_error("X509V3_EXT_print: method without a printer");
}

class DecodedValue {
public:
    DecodedValue(Method method, void* value) : method_(method), value_(value) {}

    DecodedValue(const DecodedValue&) = delete;
    DecodedValue& operator=(const DecodedValue&) = delete;

    ~DecodedValue() {
        if (method_ == Method::Nonce) LibreSslAsn1StringFree_nid_no_patch(static_cast<Asn1String*>(value_));
        else LibreSslExtensionValueFree_nid_no_patch(ValueType(method_), value_);
    }

private:
    Method method_;
    void* value_;
};

}

extern "C" {

int APS5_VABI X509V3_EXT_print_nid_postfix(LibreSsl::Bio* out, void* extension, std::uint64_t flag, int indent) {
    if (!extension) throw std::invalid_argument(std::string(__func__) + ": null extension");
    const Extension ext = LoadGuest(static_cast<const Extension*>(extension));
    const int nid = GuestObjectNid(ext.object);
    const StandardExtension* standard = nid == 0 ? nullptr : FindExtension(nid);
    if (!standard) return PrintUnknown(out, ext, flag, indent, false);
    const HostString host = ExtensionValue(ext);
    const Asn1String& value = host.value;
    void* decoded = standard->method == Method::Nonce ? DecodeNonce(value)
        : LibreSslExtensionValueDecode_nid_no_patch(ValueType(standard->method), value.data, value.length);
    if (!decoded) return PrintUnknown(out, ext, flag, indent, true);
    const DecodedValue owner(standard->method, decoded);
    return PrintValue(out, standard->method, decoded, indent);
}

}
