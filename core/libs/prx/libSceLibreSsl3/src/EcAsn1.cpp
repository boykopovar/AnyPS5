/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a) src/lib/libcrypto/ec/ec_asn1.c (ec_asn1.c,v 1.53),
 * ec/ec_lib.c (ec_lib.c,v 1.67), ec/ecp_oct.c (ecp_oct.c,v 1.21), ec/ecp_smpl.c (ecp_smpl.c,v 1.56), asn1/tasn_dec.c (tasn_dec.c,v 1.88),
 * asn1/asn1_lib.c (asn1_lib.c,v 1.54), asn1/asn1_types.c (asn1_types.c,v 1.3), asn1/a_object.c (a_object.c,v 1.55),
 * asn1/a_int.c (a_int.c,v 1.48), asn1/a_bitstr.c (a_bitstr.c,v 1.43), asn1/x_long.c (x_long.c,v 1.21) and ec/ec_curve.c (ec_curve.c,v 1.43)
 * https://github.com/libressl/openbsd/tree/ce488b78e0bd994780569df718596b9776ff681a */
/* $OpenBSD: ec_asn1.c,v 1.53 2024/04/17 23:24:18 tb Exp $ */
/*
 * Written by Nils Larsch for the OpenSSL project.
 */
/* ====================================================================
 * Copyright (c) 2000-2003 The OpenSSL Project.  All rights reserved.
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

/* $OpenBSD: tasn_dec.c,v 1.88 2023/07/28 10:00:10 tb Exp $ */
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

/* $OpenBSD: asn1_lib.c,v 1.54 2022/05/05 19:18:56 jsing Exp $ */
/*
 * Copyright (c) 2021 Joel Sing <jsing@openbsd.org>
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

/* $OpenBSD: ec_lib.c,v 1.67 2024/04/23 10:52:08 tb Exp $ */
/*
 * Originally written by Bodo Moeller for the OpenSSL project.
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
/* ====================================================================
 * Copyright 2002 Sun Microsystems, Inc. ALL RIGHTS RESERVED.
 * Binary polynomial ECC support in OpenSSL originally developed by
 * SUN MICROSYSTEMS, INC., and contributed to the OpenSSL project.
 */

/* $OpenBSD: ecp_oct.c,v 1.21 2023/04/18 18:29:32 tb Exp $ */
/* Includes code written by Lenka Fibikova <fibikova@exp-math.uni-essen.de>
 * for the OpenSSL project.
 * Includes code written by Bodo Moeller for the OpenSSL project.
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
/* ====================================================================
 * Copyright 2002 Sun Microsystems, Inc. ALL RIGHTS RESERVED.
 * Portions of this software developed by SUN MICROSYSTEMS, INC.,
 * and contributed to the OpenSSL project.
 */

/* $OpenBSD: ecp_smpl.c,v 1.56 2023/08/03 18:53:56 tb Exp $ */
/* Includes code written by Lenka Fibikova <fibikova@exp-math.uni-essen.de>
 * for the OpenSSL project.
 * Includes code written by Bodo Moeller for the OpenSSL project.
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
/* ====================================================================
 * Copyright 2002 Sun Microsystems, Inc. ALL RIGHTS RESERVED.
 * Portions of this software developed by SUN MICROSYSTEMS, INC.,
 * and contributed to the OpenSSL project.
 */

/* $OpenBSD: asn1_types.c,v 1.3 2023/07/05 21:23:36 beck Exp $ */
/*
 * Copyright (c) 2021 Joel Sing <jsing@openbsd.org>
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

/* $OpenBSD: a_int.c,v 1.48 2024/07/08 14:52:31 beck Exp $ */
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

/* $OpenBSD: a_bitstr.c,v 1.43 2024/07/08 14:52:31 beck Exp $ */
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

/* $OpenBSD: x_long.c,v 1.21 2024/07/08 16:24:22 beck Exp $ */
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

/* $OpenBSD: ec_curve.c,v 1.43 2024/03/24 06:05:41 tb Exp $ */
/*
 * Written by Nils Larsch for the OpenSSL project.
 */
/* ====================================================================
 * Copyright (c) 1998-2010 The OpenSSL Project.  All rights reserved.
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
/* ====================================================================
 * Copyright 2002 Sun Microsystems, Inc. ALL RIGHTS RESERVED.
 *
 * Portions of the attached software ("Contribution") are developed by
 * SUN MICROSYSTEMS, INC., and are contributed to the OpenSSL project.
 *
 * The Contribution is licensed pursuant to the OpenSSL open source
 * license provided above.
 *
 * The elliptic curve binary polynomial software is originally written by
 * Sheueling Chang Shantz and Douglas Stebila of Sun Microsystems Laboratories.
 *
 */
#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/Objects.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestPtr.hpp"
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr int BnLibrary = 3;
constexpr int Asn1Library = 13;
constexpr int EcLibrary = 16;
constexpr int AnyFunction = 0xfff;
constexpr int BnLibraryFailure = 3;
constexpr int NestedAsn1Error = 58;
constexpr int Asn1LengthMismatch = 62;
constexpr int MallocFailure = 65;
constexpr int PassedNullParameter = 67;
constexpr int BufferTooSmall = 100;
constexpr int BadObjectHeader = 102;
constexpr int InvalidEncoding = 102;
constexpr int BnDivisionByZero = 103;
constexpr int InvalidField = 103;
constexpr int BooleanIsWrongLength = 106;
constexpr int PointIsNotOnCurve = 107;
constexpr int BnNoInverse = 108;
constexpr int BnPIsNotPrime = 112;
constexpr int BnTooManyIterations = 113;
constexpr int InvalidCompressionBit = 109;
constexpr int InvalidCompressedPoint = 110;
constexpr int D2iEcpkParametersFailure = 117;
constexpr int GroupNewByNameFailure = 119;
constexpr int FieldMissing = 121;
constexpr int InvalidGroupOrder = 122;
constexpr int PkParametersToGroupFailure = 127;
constexpr int IntegerTooLargeForLong = 128;
constexpr int UnknownGroup = 129;
constexpr int MissingEoc = 137;
constexpr int FieldTooLarge = 143;
constexpr int NoMatchingChoiceType = 143;
constexpr int NullIsWrongLength = 144;
constexpr int Gf2mNotSupported = 147;
constexpr int SequenceLengthMismatch = 148;
constexpr int SequenceNotConstructed = 149;
constexpr int StringTooShort = 152;
constexpr int TooLong = 155;
constexpr int TypeNotConstructed = 156;
constexpr int UnexpectedEoc = 159;
constexpr int UnknownCofactor = 164;
constexpr int WrongTag = 168;
constexpr int NestedAsn1String = 197;
constexpr int BmpStringIsWrongLength = 214;
constexpr int InvalidTimeFormat = 132;
constexpr int UniversalStringIsWrongLength = 215;
constexpr int InvalidObjectEncoding = 216;
constexpr int InvalidBitStringBitsLeft = 220;
constexpr int Asn1TooLarge = 223;
constexpr int Asn1TooSmall = 224;
constexpr int TypeNotPrimitive = 231;
constexpr int OtherType = -3;
constexpr int BooleanTag = 1;
constexpr int IntegerTag = 2;
constexpr int BitStringTag = 3;
constexpr int OctetStringTag = 4;
constexpr int NullTag = 5;
constexpr int ObjectTag = 6;
constexpr int RealTag = 9;
constexpr int EnumeratedTag = 10;
constexpr int RelativeObjectTag = 13;
constexpr int TimeTag = 14;
constexpr int SequenceTag = 16;
constexpr int SetTag = 17;
constexpr int UtcTimeTag = 23;
constexpr int GeneralizedTimeTag = 24;
constexpr int UniversalStringTag = 28;
constexpr int BmpStringTag = 30;
constexpr int MaxStringNesting = 5;
constexpr std::int64_t LongUndefined = 0x7fffffff;
constexpr std::size_t MaxFieldBits = 661;
constexpr std::int32_t NamedCurveFlag = 1;
constexpr std::int32_t ExplicitCurveFlag = 0;
constexpr unsigned char PrimeField[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x01, 0x01};
constexpr unsigned char CharacteristicTwoField[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x01, 0x02};
constexpr unsigned char OnBasis[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x01, 0x02, 0x03, 0x01};
constexpr unsigned char TpBasis[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x01, 0x02, 0x03, 0x02};
constexpr unsigned char PpBasis[] = {0x2a, 0x86, 0x48, 0xce, 0x3d, 0x01, 0x02, 0x03, 0x03};
constexpr std::pair<int, mbedtls_ecp_group_id> SupportedCurves[] = {
    {409, MBEDTLS_ECP_DP_SECP192R1}, {415, MBEDTLS_ECP_DP_SECP256R1}, {711, MBEDTLS_ECP_DP_SECP192K1}, {712, MBEDTLS_ECP_DP_SECP224K1},
    {713, MBEDTLS_ECP_DP_SECP224R1}, {714, MBEDTLS_ECP_DP_SECP256K1}, {715, MBEDTLS_ECP_DP_SECP384R1}, {716, MBEDTLS_ECP_DP_SECP521R1},
    {928, MBEDTLS_ECP_DP_BP256R1}, {932, MBEDTLS_ECP_DP_BP384R1}, {934, MBEDTLS_ECP_DP_BP512R1},
};

struct TableCurve {
    int nid;
    int cofactor;
    const char* p;
    const char* a;
    const char* b;
    const char* x;
    const char* y;
    const char* order;
};

constexpr TableCurve TableCurves[] = {
    {704, 1,
     "db7c2abf62e35e668076bead208b",
     "db7c2abf62e35e668076bead2088",
     "659ef8ba043916eede8911702b22",
     "09487239995a5ee76b55f9c2f098",
     "a89ce5af8724c0a23e0e0ff77500",
     "db7c2abf62e35e7628dfac6561c5"},
    {705, 4,
     "db7c2abf62e35e668076bead208b",
     "6127c24c05f38a0aaaf65c0ef02c",
     "51def1815db5ed74fcc34c85d709",
     "4ba30ab5e892b4e1649dd0928643",
     "adcd46f5882e3747def36e956e97",
     "36df0aafd8b8d7597ca10520d04b"},
    {706, 1,
     "fffffffdffffffffffffffffffffffff",
     "fffffffdfffffffffffffffffffffffc",
     "e87579c11079f43dd824993c2cee5ed3",
     "161ff7528b899b2d0c28607ca52c5b86",
     "cf5ac8395bafeb13c02da292dded7a83",
     "fffffffe0000000075a30d1b9038a115"},
    {707, 4,
     "fffffffdffffffffffffffffffffffff",
     "d6031998d1b3bbfebf59cc9bbff9aee1",
     "5eeefca380d02919dc2c6558bb6d8a5d",
     "7b6aa5d85e572983e6fb32a7cdebc140",
     "27b6916a894d3aee7106fe805fc34b44",
     "3fffffff7fffffffbe0024720613b5a3"},
    {708, 1,
     "00fffffffffffffffffffffffffffffffeffffac73",
     "000000000000000000000000000000000000000000",
     "000000000000000000000000000000000000000007",
     "003b4c382ce37aa192a4019e763036f4f5dd4d7ebb",
     "00938cf935318fdced6bc28286531733c3f03c4fee",
     "0100000000000000000001b8fa16dfab9aca16b6b3"},
    {709, 1,
     "00ffffffffffffffffffffffffffffffff7fffffff",
     "00ffffffffffffffffffffffffffffffff7ffffffc",
     "001c97befc54bd7a8b65acf89f81d4d4adc565fa45",
     "004a96b5688ef573284664698968c38bb913cbfc82",
     "0023a628553168947d59dcc912042351377ac5fb32",
     "0100000000000000000001f4c8f927aed3ca752257"},
    {710, 1,
     "00fffffffffffffffffffffffffffffffeffffac73",
     "00fffffffffffffffffffffffffffffffeffffac70",
     "00b4e134d3fb59eb8bab57274904664d5af50388ba",
     "0052dcb034293a117e1f4ff11b30f7199d3144ce6d",
     "00feaffef2e331f296e071fa0df9982cfea7d43f2e",
     "0100000000000000000000351ee786a818f3a1a16b"},
    {410, 1,
     "fffffffffffffffffffffffffffffffeffffffffffffffff",
     "fffffffffffffffffffffffffffffffefffffffffffffffc",
     "cc22d6dfb95c6b25e49c0d6364a4e5980c393aa21668d953",
     "eea2bae7e1497842f2de7769cfe9c989c072ad696f48034a",
     "6574d11d69b6ec7a672bb82a083df2f2b0847de970b2de15",
     "fffffffffffffffffffffffe5fb1a724dc80418648d8dd31"},
    {411, 1,
     "fffffffffffffffffffffffffffffffeffffffffffffffff",
     "fffffffffffffffffffffffffffffffefffffffffffffffc",
     "22123dc2395a05caa7423daeccc94760a7d462256bd56916",
     "7d29778100c65a1da1783716588dce2b8b4aee8e228f1896",
     "38a90f22637337334b49dcb66a6dc8f9978aca7648a943b0",
     "ffffffffffffffffffffffff7a62d031c83f4294f640ec13"},
    {412, 1,
     "7fffffffffffffffffffffff7fffffffffff8000000000007fffffffffff",
     "7fffffffffffffffffffffff7fffffffffff8000000000007ffffffffffc",
     "6b016c3bdcf18941d0d654921475ca71a9db2fb27d1d37796185c2942c0a",
     "0ffa963cdca8816ccc33b8642bedf905c3d358573d3f27fbbd3b3cb9aaaf",
     "7debe8e4e90a5dae6e4054ca530ba04654b36818ce226b39fccb7b02f1ae",
     "7fffffffffffffffffffffff7fffff9e5e9a9f5d9071fbd1522688909d0b"},
    {413, 1,
     "7fffffffffffffffffffffff7fffffffffff8000000000007fffffffffff",
     "7fffffffffffffffffffffff7fffffffffff8000000000007ffffffffffc",
     "617fab6832576cbbfed50d99f0249c3fee58b94ba0038c7ae84c8c832f2c",
     "38af09d98727705120c921bb5e9e26296a3cdcf2f35757a0eafd87b830e7",
     "5b0125e4dbea0ec7206da0fc01d9b081329fb555de6ef460237dff8be4ba",
     "7fffffffffffffffffffffff800000cfa7e8594377d414c03821bc582063"},
    {414, 1,
     "7fffffffffffffffffffffff7fffffffffff8000000000007fffffffffff",
     "7fffffffffffffffffffffff7fffffffffff8000000000007ffffffffffc",
     "255705fa2a306654b1f4cb03d6a750a30c250102d4988717d9ba15ab6d3e",
     "6768ae8e18bb92cfcf005c949aa2c6d94853d0e660bbf854b1c9505fe95a",
     "1607e6898f390c06bc1d552bad226f3b6fcfe48b6e818499af18e3ed6cf3",
     "7fffffffffffffffffffffff7fffff975deb41b3a6057c3c432146526551"},
    {739, 1,
     "db7c2abf62e35e668076bead208b",
     "db7c2abf62e35e668076bead2088",
     "659ef8ba043916eede8911702b22",
     "09487239995a5ee76b55f9c2f098",
     "a89ce5af8724c0a23e0e0ff77500",
     "db7c2abf62e35e7628dfac6561c5"},
    {740, 1,
     "00fffffffffffffffffffffffffffffffeffffac73",
     "00fffffffffffffffffffffffffffffffeffffac70",
     "00b4e134d3fb59eb8bab57274904664d5af50388ba",
     "0052dcb034293a117e1f4ff11b30f7199d3144ce6d",
     "00feaffef2e331f296e071fa0df9982cfea7d43f2e",
     "0100000000000000000000351ee786a818f3a1a16b"},
    {741, 1,
     "00fffffffffffffffffffffffffde7",
     "000000000000000000000000000000",
     "000000000000000000000000000003",
     "000000000000000000000000000001",
     "000000000000000000000000000002",
     "0100000000000001ecea551ad837e9"},
    {742, 1,
     "00fffffffffffffffffffffffffffffffffffc808f",
     "000000000000000000000000000000000000000000",
     "000000000000000000000000000000000000000003",
     "000000000000000000000000000000000000000001",
     "000000000000000000000000000000000000000002",
     "0100000000000000000001cdc98ae0e2de574abf33"},
    {745, 1,
     "ffffffffffffffffffffffffffffffff000000000000000000000001",
     "fffffffffffffffffffffffffffffffefffffffffffffffffffffffe",
     "b4050a850c04b3abf54132565044b0b7d7bfd8ba270b39432355ffb4",
     "b70e0cbd6bb4bf7f321390b94a03c1d356c21122343280d6115c1d21",
     "bd376388b5f723fb4c22dfe6cd4375a05a07476444d5819985007e34",
     "ffffffffffffffffffffffffffff16a2e0b8f03e13dd29455c5c2a3d"},
    {922, 1,
     "e95e4a5f737059dc60dfc7ad95b3d8139515620f",
     "340e7be2a280eb74e2be61bada745d97e8f7c300",
     "1e589a8595423412134faa2dbdec95c8d8675e58",
     "bed5af16ea3f6a4f62938c4631eb5af7bdbcdbc3",
     "1667cb477a1a8ec338f94741669c976316da6321",
     "e95e4a5f737059dc60df5991d45029409e60fc09"},
    {923, 1,
     "e95e4a5f737059dc60dfc7ad95b3d8139515620f",
     "e95e4a5f737059dc60dfc7ad95b3d8139515620c",
     "7a556b6dae535b7b51ed2c4d7daa7a0b5c55f380",
     "b199b13b9b34efc1397e64baeb05acc265ff2378",
     "add6718b7c7c1961f0991b842443772152c9e0ad",
     "e95e4a5f737059dc60df5991d45029409e60fc09"},
    {924, 1,
     "c302f41d932a36cda7a3463093d18db78fce476de1a86297",
     "6a91174076b1e0e19c39c031fe8685c1cae040e5c69a28ef",
     "469a28ef7c28cca3dc721d044f4496bcca7ef4146fbf25c9",
     "c0a0647eaab6a48753b033c56cb0f0900a2f5c4853375fd6",
     "14b690866abd5bb88b5f4828c1490002e6773fa2fa299b8f",
     "c302f41d932a36cda7a3462f9e9e916b5be8f1029ac4acc1"},
    {925, 1,
     "c302f41d932a36cda7a3463093d18db78fce476de1a86297",
     "c302f41d932a36cda7a3463093d18db78fce476de1a86294",
     "13d56ffaec78681e68f9deb43b35bec2fb68542e27897b79",
     "3ae9e58c82f63c30282e1fe7bbf43fa72c446af6f4618129",
     "097e2c5667c2223a902ab5ca449d0084b7e5b3de7ccc01c9",
     "c302f41d932a36cda7a3462f9e9e916b5be8f1029ac4acc1"},
    {926, 1,
     "d7c134aa264366862a18302575d1d787b09f075797da89f57ec8c0ff",
     "68a5e62ca9ce6c1c299803a6c1530b514e182ad8b0042a59cad29f43",
     "2580f63ccfe44138870713b1a92369e33e2135d266dbb372386c400b",
     "0d9029ad2c7e5cf4340823b2a87dc68c9e4ce3174c1e6efdee12c07d",
     "58aa56f772c0726f24c6b89e4ecdac24354b9e99caa3f6d3761402cd",
     "d7c134aa264366862a18302575d0fb98d116bc4b6ddebca3a5a7939f"},
    {927, 1,
     "d7c134aa264366862a18302575d1d787b09f075797da89f57ec8c0ff",
     "d7c134aa264366862a18302575d1d787b09f075797da89f57ec8c0fc",
     "4b337d934104cd7bef271bf60ced1ed20da14c08b3bb64f18a60888d",
     "6ab1e344ce25ff3896424e7ffe14762ecb49f8928ac0c76029b4d580",
     "0374e9f5143e568cd23f3f4d7c0d4b1e41c8cc0d1c6abd5f1a46db4c",
     "d7c134aa264366862a18302575d0fb98d116bc4b6ddebca3a5a7939f"},
    {929, 1,
     "a9fb57dba1eea9bc3e660a909d838d726e3bf623d52620282013481d1f6e5377",
     "a9fb57dba1eea9bc3e660a909d838d726e3bf623d52620282013481d1f6e5374",
     "662c61c430d84ea4fe66a7733d0b76b7bf93ebc4af2f49256ae58101fee92b04",
     "a3e8eb3cc1cfe7b7732213b23a656149afa142c47aafbc2b79a191562e1305f4",
     "2d996c823439c56d7f7b22e14644417e69bcb6de39d027001dabe8f35b25c9be",
     "a9fb57dba1eea9bc3e660a909d838d718c397aa3b561a6f7901e0e82974856a7"},
    {930, 1,
     "d35e472036bc4fb7e13c785ed201e065f98fcfa6f6f40def4f92b9ec7893ec28fcd412b1f1b32e27",
     "3ee30b568fbab0f883ccebd46d3f3bb8a2a73513f5eb79da66190eb085ffa9f492f375a97d860eb4",
     "520883949dfdbc42d3ad198640688a6fe13f41349554b49acc31dccd884539816f5eb4ac8fb1f1a6",
     "43bd7e9afb53d8b85289bcc48ee5bfe6f20137d10a087eb6e7871e2a10a599c710af8d0d39e20611",
     "14fdd05545ec1cc8ab4093247f77275e0743ffed117182eaa9c77877aaac6ac7d35245d1692e8ee1",
     "d35e472036bc4fb7e13c785ed201e065f98fcfa5b68f12a32d482ec7ee8658e98691555b44c59311"},
    {931, 1,
     "d35e472036bc4fb7e13c785ed201e065f98fcfa6f6f40def4f92b9ec7893ec28fcd412b1f1b32e27",
     "d35e472036bc4fb7e13c785ed201e065f98fcfa6f6f40def4f92b9ec7893ec28fcd412b1f1b32e24",
     "a7f561e038eb1ed560b3d147db782013064c19f27ed27c6780aaf77fb8a547ceb5b4fef422340353",
     "925be9fb01afc6fb4d3e7d4990010f813408ab106c4f09cb7ee07868cc136fff3357f624a21bed52",
     "63ba3a7a27483ebf6671dbef7abb30ebee084e58a0b077ad42a5a0989d1ee71b1b9bc0455fb0d2c3",
     "d35e472036bc4fb7e13c785ed201e065f98fcfa5b68f12a32d482ec7ee8658e98691555b44c59311"},
    {933, 1,
     "8cb91e82a3386d280f5d6f7e50e641df152f7109ed5456b412b1da197fb71123acd3a729901d1a71874700133107ec53",
     "8cb91e82a3386d280f5d6f7e50e641df152f7109ed5456b412b1da197fb71123acd3a729901d1a71874700133107ec50",
     "7f519eada7bda81bd826dba647910f8c4b9346ed8ccdc64e4b1abd11756dce1d2074aa263b88805ced70355a33b471ee",
     "18de98b02db9a306f2afcd7235f72a819b80ab12ebd653172476fecd462aabffc4ff191b946a5f54d8d0aa2f418808cc",
     "25ab056962d30651a114afd2755ad336747f93475b7a1fca3b88f2b6a208ccfe469408584dc2b2912675bf5b9e582928",
     "8cb91e82a3386d280f5d6f7e50e641df152f7109ed5456b31f166e6cac0425a7cf3ab6af6b7fc3103b883202e9046565"},
    {935, 1,
     "aadd9db8dbe9c48b3fd4e6ae33c9fc07cb308db3b3c9d20ed6639cca703308717d4d9b009bc66842aecda12ae6a380e62881ff2f2d82c68528aa6056583a48f3",
     "aadd9db8dbe9c48b3fd4e6ae33c9fc07cb308db3b3c9d20ed6639cca703308717d4d9b009bc66842aecda12ae6a380e62881ff2f2d82c68528aa6056583a48f0",
     "7cbbbcf9441cfab76e1890e46884eae321f70c0bcb4981527897504bec3e36a62bcdfa2304976540f6450085f2dae145c22553b465763689180ea2571867423e",
     "640ece5c12788717b9c1ba06cbc2a6feba85842458c56dde9db1758d39c0313d82ba51735cdb3ea499aa77a7d6943a64f7a3f25fe26f06b51baa2696fa9035da",
     "5b534bd595f5af0fa2c892376c84ace1bb4e3019b71634c01131159cae03cee9d9932184beef216bd71df2dadf86a627306ecff96dbb8bace198b61e00f8b332",
     "aadd9db8dbe9c48b3fd4e6ae33c9fc07cb308db3b3c9d20ed6639cca70330870553e5c414ca92619418661197fac10471db1d381085ddaddb58796829ca90069"},
    {936, 1,
     "f1fd178c0b3ad58f10126de8ce42435b3961adbcabc8ca6de8fcf353d86e9c03",
     "f1fd178c0b3ad58f10126de8ce42435b3961adbcabc8ca6de8fcf353d86e9c00",
     "ee353fca5428a9300d4aba754a44c00fdfec0c9ae4b1a1803075ed967b7bb73f",
     "b6b3d4c356c139eb31183d4749d423958c27d2dcaf98b70164c97a2dd98f5cff",
     "6142e0f7c8b204911f9271f0f3ecef8c2701c307e8e4c9e183115a1554062cfb",
     "f1fd178c0b3ad58f10126de8ce42435b53dc67e140d2bf941ffdd459c6d655e1"},
};

constexpr std::uint64_t TableCurveSerial = std::uint64_t{1} << 63;

using Bytes = std::span<const unsigned char>;

void PutError(int reason) {
    LibreSslPutError_nid_no_patch(EcLibrary, AnyFunction, reason);
}

void PutAsn1Error(int reason, int nestedErrors) {
    LibreSslPutError_nid_no_patch(Asn1Library, AnyFunction, reason);
    for (int index = 0; index < nestedErrors; ++index) LibreSslPutError_nid_no_patch(Asn1Library, AnyFunction, NestedAsn1Error);
}

void PutAsn1Error(int reason) {
    PutAsn1Error(reason, 0);
}

void PutNested() {
    PutAsn1Error(NestedAsn1Error);
}

struct Header {
    std::uint8_t tagClass = 0;
    bool constructed = false;
    std::uint32_t tag = 0;
    bool indefinite = false;
    std::size_t length = 0;
};

struct Integer {
    bool negative = false;
    std::vector<unsigned char> magnitude;
};

struct ExplicitParameters {
    std::vector<unsigned char> fieldType;
    Integer prime;
    std::vector<unsigned char> a;
    std::vector<unsigned char> b;
    std::vector<unsigned char> base;
    Integer order;
    std::optional<Integer> cofactor;
};

enum class ParametersKind {
    NamedCurve,
    Explicit,
    ImplicitlyCa,
};

struct Parameters {
    ParametersKind kind = ParametersKind::NamedCurve;
    std::vector<unsigned char> object;
    ExplicitParameters explicitParameters;
    std::size_t consumed = 0;
};

struct SequenceField {
    bool optional = false;
    std::function<int(Bytes&, bool)> decode;
};

struct PointDeleter {
    void operator()(EcPoint* point) const {
        EC_POINT_free_nid_postfix(point);
    }
};

struct GroupDeleter {
    void operator()(EcGroup* group) const {
        EC_GROUP_free_nid_postfix(group);
    }
};

struct KeyDeleter {
    void operator()(EcKey* key) const {
        EC_KEY_free_nid_postfix(key);
    }
};

using GroupPointer = std::unique_ptr<EcGroup, GroupDeleter>;

bool Equal(Bytes left, Bytes right) {
    return std::ranges::equal(left, right);
}

bool ReadByte(Bytes& input, unsigned char& byte) {
    if (input.empty()) return false;
    byte = input.front();
    input = input.subspan(1);
    return true;
}

bool ReadIdentifier(Bytes& input, Header& header) {
    unsigned char identifier;
    if (!ReadByte(input, identifier)) return false;
    header.tagClass = identifier >> 6;
    header.constructed = (identifier & 0x20) != 0;
    header.tag = identifier & 0x1f;
    if (header.tag != 0x1f) return true;
    header.tag = 0;
    unsigned char byte;
    do {
        if (!ReadByte(input, byte)) return false;
        if (header.tag > (std::numeric_limits<std::uint32_t>::max() >> 7)) return false;
        header.tag = (header.tag << 7) | (byte & 0x7f);
    } while (byte & 0x80);
    return true;
}

bool ReadLength(Bytes& input, Header& header) {
    unsigned char first;
    if (!ReadByte(input, first)) return false;
    header.indefinite = first == 0x80;
    header.length = first < 0x80 ? first : 0;
    if (first <= 0x80) return true;
    const int count = first & 0x7f;
    if (count == 0x7f) return false;
    for (int index = 0; index < count; ++index) {
        unsigned char byte;
        if (!ReadByte(input, byte)) return false;
        if (header.length > (std::numeric_limits<std::size_t>::max() >> 8)) return false;
        header.length = (header.length << 8) | byte;
    }
    return true;
}

int CheckTag(Bytes& input, Header& header, int expectedTag, bool optional) {
    header = {};
    if (!ReadIdentifier(input, header)) {
        PutAsn1Error(BadObjectHeader);
        return 0;
    }
    if (expectedTag >= 0 && (header.tag != static_cast<std::uint32_t>(expectedTag) || header.tagClass != 0)) {
        if (optional) return -1;
        PutAsn1Error(WrongTag);
        return 0;
    }
    if (!ReadLength(input, header) || (header.indefinite && !header.constructed)) {
        PutAsn1Error(BadObjectHeader);
        return 0;
    }
    if ((!header.indefinite && header.length > input.size()) || header.tag > static_cast<std::uint32_t>(std::numeric_limits<int>::max())) {
        PutAsn1Error(TooLong);
        return 0;
    }
    if (header.indefinite) header.length = input.size();
    return 1;
}

bool CheckEoc(Bytes& input) {
    if (input.size() < 2 || input[0] != 0 || input[1] != 0) return false;
    input = input.subspan(2);
    return true;
}

bool Collect(std::vector<unsigned char>& content, Bytes& input, bool indefinite, int depth) {
    if (depth > MaxStringNesting) {
        PutAsn1Error(NestedAsn1String);
        return false;
    }
    while (!input.empty()) {
        if (CheckEoc(input)) {
            if (indefinite) return true;
            PutAsn1Error(UnexpectedEoc);
            return false;
        }
        Header header;
        if (CheckTag(input, header, -1, false) != 1) {
            PutNested();
            return false;
        }
        if (header.constructed) {
            if (!Collect(content, input, header.indefinite, depth + 1)) return false;
            continue;
        }
        content.insert(content.end(), input.begin(), input.begin() + static_cast<std::ptrdiff_t>(header.length));
        input = input.subspan(header.length);
    }
    if (indefinite) {
        PutAsn1Error(MissingEoc);
        return false;
    }
    return true;
}

bool FindEnd(Bytes& input, std::size_t length, bool indefinite) {
    if (!indefinite) {
        input = input.subspan(length);
        return true;
    }
    std::size_t openEncodings = 1;
    while (!input.empty()) {
        if (CheckEoc(input)) {
            if (--openEncodings == 0) break;
            continue;
        }
        Header header;
        if (CheckTag(input, header, -1, false) != 1) {
            PutNested();
            return false;
        }
        if (header.indefinite) {
            ++openEncodings;
            continue;
        }
        input = input.subspan(header.length);
    }
    if (openEncodings > 0) {
        PutAsn1Error(MissingEoc);
        return false;
    }
    return true;
}

bool MustBePrimitive(int type) {
    switch (type) {
    case BooleanTag:
    case IntegerTag:
    case NullTag:
    case ObjectTag:
    case RealTag:
    case EnumeratedTag:
    case RelativeObjectTag:
    case TimeTag:
        return true;
    default:
        return false;
    }
}

bool MustBeConstructed(int type) {
    return type == SequenceTag || type == SetTag;
}

bool PrimitiveContent(Bytes& input, Bytes object, int type, const Header& header, std::vector<unsigned char>& content) {
    if (MustBeConstructed(type) && !header.constructed) {
        PutAsn1Error(TypeNotConstructed);
        return false;
    }
    if (MustBePrimitive(type) && header.constructed) {
        PutAsn1Error(TypeNotPrimitive);
        return false;
    }
    if (type == SequenceTag || type == SetTag || type == OtherType) {
        if (!FindEnd(object, header.length, header.indefinite)) return false;
        content.assign(input.begin(), input.end() - static_cast<std::ptrdiff_t>(object.size()));
    } else if (header.constructed) {
        content.clear();
        if (!Collect(content, object, header.indefinite, 0)) return false;
    } else {
        content.assign(object.begin(), object.begin() + static_cast<std::ptrdiff_t>(header.length));
        object = object.subspan(header.length);
    }
    input = input.last(object.size());
    return true;
}

int Primitive(Bytes& input, int type, bool optional, std::vector<unsigned char>& content) {
    Bytes object = input;
    Header header;
    const int found = CheckTag(object, header, type, optional);
    if (found == -1) return -1;
    if (found != 1) {
        PutNested();
        return 0;
    }
    return PrimitiveContent(input, object, type, header, content) ? 1 : 0;
}

bool ValidObjectEncoding(Bytes content) {
    if (content.empty()) return false;
    bool arcStart = true;
    for (const unsigned char byte : content) {
        if (arcStart && byte == 0x80) return false;
        arcStart = (byte & 0x80) == 0;
    }
    return arcStart;
}

bool ObjectContent(Bytes content) {
    if (ValidObjectEncoding(content)) return true;
    PutAsn1Error(InvalidObjectEncoding);
    return false;
}

bool NullContent(Bytes content) {
    if (content.empty()) return true;
    PutAsn1Error(NullIsWrongLength);
    return false;
}

bool BitStringContent(Bytes content) {
    if (content.empty()) {
        PutAsn1Error(StringTooShort);
        return false;
    }
    if (content[0] > 7) {
        PutAsn1Error(InvalidBitStringBitsLeft);
        return false;
    }
    return true;
}

bool KeepsTwosPadding(Bytes content) {
    return content.size() > 1 && content[0] == 0xff && std::all_of(content.begin() + 1, content.end(), [](unsigned char byte) { return byte == 0; });
}

bool IntegerContent(Bytes content, Integer& integer) {
    if (content.empty()) {
        PutAsn1Error(Asn1LengthMismatch);
        return false;
    }
    const bool negative = (content[0] >> 7) != 0;
    const unsigned char padding = negative ? 0xff : 0x00;
    if (content.size() > 1 && content[0] == padding && !KeepsTwosPadding(content)) {
        content = content.subspan(1);
        if ((content[0] >> 7) == (padding >> 7)) {
            PutAsn1Error(Asn1LengthMismatch);
            return false;
        }
    }
    integer.negative = negative;
    integer.magnitude.assign(content.begin(), content.end());
    if (negative) {
        bool carry = true;
        for (auto byte = integer.magnitude.rbegin(); byte != integer.magnitude.rend(); ++byte) {
            *byte = static_cast<unsigned char>((*byte ^ 0xff) + (carry ? 1 : 0));
            if (*byte != 0) carry = false;
        }
    }
    return true;
}

bool LongContent(Bytes content) {
    std::int64_t value = 0;
    if (!content.empty()) {
        Integer integer;
        if (!IntegerContent(content, integer)) return false;
        std::uint64_t magnitude = 0;
        for (const unsigned char byte : integer.magnitude) {
            if (magnitude > (std::numeric_limits<std::uint64_t>::max() >> 8)) {
                PutAsn1Error(Asn1TooLarge);
                return false;
            }
            magnitude = (magnitude << 8) | byte;
        }
        if (integer.negative) {
            if (magnitude > (std::uint64_t{1} << 63)) {
                PutAsn1Error(Asn1TooSmall);
                return false;
            }
            value = static_cast<std::int64_t>(std::uint64_t{0} - magnitude);
        } else {
            if (magnitude > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
                PutAsn1Error(Asn1TooLarge);
                return false;
            }
            value = static_cast<std::int64_t>(magnitude);
        }
    }
    if (value == LongUndefined) {
        PutAsn1Error(IntegerTooLargeForLong);
        return false;
    }
    return true;
}

bool TimeDigits(Bytes& content, int& value) {
    if (content.size() < 2 || content[0] < '0' || content[0] > '9' || content[1] < '0' || content[1] > '9') return false;
    value = (content[0] - '0') * 10 + (content[1] - '0');
    content = content.subspan(2);
    return true;
}

bool ValidTime(Bytes content, bool generalized) {
    int year;
    int part;
    if (!TimeDigits(content, part)) return false;
    if (generalized) {
        year = part * 100;
        if (!TimeDigits(content, part)) return false;
        year += part;
    } else {
        year = 1900 + part;
        if (year < 1950) year += 100;
    }
    int month;
    int day;
    int hour;
    int minute;
    int second;
    if (!TimeDigits(content, month) || month < 1 || month > 12) return false;
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    const int days = month == 2 ? (leap ? 29 : 28) : (month == 4 || month == 6 || month == 9 || month == 11) ? 30 : 31;
    if (!TimeDigits(content, day) || day < 1 || day > days) return false;
    if (!TimeDigits(content, hour) || hour > 23) return false;
    if (!TimeDigits(content, minute) || minute > 59) return false;
    if (!TimeDigits(content, second) || second > 59) return false;
    return content.size() == 1 && content[0] == 'Z';
}

bool AnyContent(int type, Bytes content) {
    switch (type) {
    case ObjectTag:
        return ObjectContent(content);
    case NullTag:
        return NullContent(content);
    case BooleanTag:
        if (content.size() == 1) return true;
        PutAsn1Error(BooleanIsWrongLength);
        return false;
    case BitStringTag:
        return BitStringContent(content);
    case IntegerTag:
    case EnumeratedTag: {
        Integer integer;
        return IntegerContent(content, integer);
    }
    case UtcTimeTag:
    case GeneralizedTimeTag:
        if (ValidTime(content, type == GeneralizedTimeTag)) return true;
        PutAsn1Error(InvalidTimeFormat);
        return false;
    case BmpStringTag:
        if ((content.size() & 1) == 0) return true;
        PutAsn1Error(BmpStringIsWrongLength);
        return false;
    case UniversalStringTag:
        if ((content.size() & 3) == 0) return true;
        PutAsn1Error(UniversalStringIsWrongLength);
        return false;
    default:
        return true;
    }
}

int DecodeAny(Bytes& input) {
    Bytes object = input;
    Header header;
    if (CheckTag(object, header, -1, false) != 1) {
        PutNested();
        return 0;
    }
    const int type = header.tagClass == 0 ? static_cast<int>(header.tag) : OtherType;
    std::vector<unsigned char> content;
    if (!PrimitiveContent(input, object, type, header, content)) return 0;
    return AnyContent(type, content) ? 1 : 0;
}

int DecodeLong(Bytes& input, bool optional) {
    std::vector<unsigned char> content;
    const int decoded = Primitive(input, IntegerTag, optional, content);
    if (decoded != 1) return decoded;
    return LongContent(content) ? 1 : 0;
}

int DecodeInteger(Bytes& input, bool optional, Integer& integer) {
    std::vector<unsigned char> content;
    const int decoded = Primitive(input, IntegerTag, optional, content);
    if (decoded != 1) return decoded;
    return IntegerContent(content, integer) ? 1 : 0;
}

int DecodeObject(Bytes& input, bool optional, std::vector<unsigned char>& object) {
    const int decoded = Primitive(input, ObjectTag, optional, object);
    if (decoded != 1) return decoded;
    return ObjectContent(object) ? 1 : 0;
}

int DecodeNull(Bytes& input, bool optional) {
    std::vector<unsigned char> content;
    const int decoded = Primitive(input, NullTag, optional, content);
    if (decoded != 1) return decoded;
    return NullContent(content) ? 1 : 0;
}

int DecodeBitString(Bytes& input, bool optional) {
    std::vector<unsigned char> content;
    const int decoded = Primitive(input, BitStringTag, optional, content);
    if (decoded != 1) return decoded;
    return BitStringContent(content) ? 1 : 0;
}

int DecodeOctetString(Bytes& input, bool optional, std::vector<unsigned char>& content) {
    return Primitive(input, OctetStringTag, optional, content);
}

int DecodeSequence(Bytes& input, bool optional, std::span<const SequenceField> fields) {
    Bytes cursor = input;
    Header header;
    const int found = CheckTag(cursor, header, SequenceTag, optional);
    if (found == -1) return -1;
    if (found != 1) {
        PutNested();
        return 0;
    }
    if (!header.constructed) {
        PutAsn1Error(SequenceNotConstructed);
        return 0;
    }
    Bytes content = header.indefinite ? cursor : cursor.first(header.length);
    bool eocNeeded = header.indefinite;
    std::size_t index = 0;
    for (; index < fields.size(); ++index) {
        if (CheckEoc(content)) {
            if (!header.indefinite) {
                PutAsn1Error(UnexpectedEoc);
                return 0;
            }
            eocNeeded = false;
            break;
        }
        if (content.empty()) break;
        const bool optionalField = fields[index].optional && index + 1 != fields.size();
        const int decoded = fields[index].decode(content, optionalField);
        if (decoded == -1) continue;
        if (decoded != 1) {
            PutNested();
            return 0;
        }
    }
    if (eocNeeded && !CheckEoc(content)) {
        PutAsn1Error(MissingEoc);
        return 0;
    }
    if (!header.indefinite && !content.empty()) {
        PutAsn1Error(SequenceLengthMismatch);
        return 0;
    }
    for (; index < fields.size(); ++index) {
        if (!fields[index].optional) {
            PutAsn1Error(FieldMissing);
            return 0;
        }
    }
    input = cursor.subspan(header.indefinite ? cursor.size() - content.size() : header.length);
    return 1;
}

int DecodePentanomial(Bytes& input, bool optional) {
    const SequenceField fields[] = {
        {false, DecodeLong},
        {false, DecodeLong},
        {false, DecodeLong},
    };
    return DecodeSequence(input, optional, fields);
}

int DecodeCharacteristicTwo(Bytes& input, bool optional) {
    std::vector<unsigned char> basis;
    const SequenceField fields[] = {
        {false, DecodeLong},
        {false, [&](Bytes& in, bool optionalField) { return DecodeObject(in, optionalField, basis); }},
        {false, [&](Bytes& in, bool optionalField) {
             if (Equal(basis, OnBasis)) return DecodeNull(in, optionalField);
             if (Equal(basis, TpBasis)) {
                 Integer polynomial;
                 return DecodeInteger(in, optionalField, polynomial);
             }
             if (Equal(basis, PpBasis)) return DecodePentanomial(in, optionalField);
             return DecodeAny(in);
         }},
    };
    return DecodeSequence(input, optional, fields);
}

int DecodeFieldId(Bytes& input, bool optional, ExplicitParameters& parameters) {
    const SequenceField fields[] = {
        {false, [&](Bytes& in, bool optionalField) { return DecodeObject(in, optionalField, parameters.fieldType); }},
        {false, [&](Bytes& in, bool optionalField) {
             if (Equal(parameters.fieldType, PrimeField)) return DecodeInteger(in, optionalField, parameters.prime);
             if (Equal(parameters.fieldType, CharacteristicTwoField)) return DecodeCharacteristicTwo(in, optionalField);
             return DecodeAny(in);
         }},
    };
    return DecodeSequence(input, optional, fields);
}

int DecodeCurve(Bytes& input, bool optional, ExplicitParameters& parameters) {
    const SequenceField fields[] = {
        {false, [&](Bytes& in, bool optionalField) { return DecodeOctetString(in, optionalField, parameters.a); }},
        {false, [&](Bytes& in, bool optionalField) { return DecodeOctetString(in, optionalField, parameters.b); }},
        {true, DecodeBitString},
    };
    return DecodeSequence(input, optional, fields);
}

int DecodeExplicitParameters(Bytes& input, bool optional, ExplicitParameters& parameters) {
    const SequenceField fields[] = {
        {false, DecodeLong},
        {false, [&](Bytes& in, bool optionalField) { return DecodeFieldId(in, optionalField, parameters); }},
        {false, [&](Bytes& in, bool optionalField) { return DecodeCurve(in, optionalField, parameters); }},
        {false, [&](Bytes& in, bool optionalField) { return DecodeOctetString(in, optionalField, parameters.base); }},
        {false, [&](Bytes& in, bool optionalField) { return DecodeInteger(in, optionalField, parameters.order); }},
        {true, [&](Bytes& in, bool optionalField) {
             Integer cofactor;
             const int decoded = DecodeInteger(in, optionalField, cofactor);
             if (decoded == 1) parameters.cofactor = std::move(cofactor);
             return decoded;
         }},
    };
    return DecodeSequence(input, optional, fields);
}

int Choice(int decoded) {
    if (decoded == 0) PutNested();
    return decoded;
}

std::optional<Parameters> DecodeParameters(Bytes input) {
    Bytes cursor = input;
    Parameters parameters;
    int decoded = Choice(DecodeObject(cursor, true, parameters.object));
    if (decoded == -1) {
        parameters.kind = ParametersKind::Explicit;
        decoded = Choice(DecodeExplicitParameters(cursor, true, parameters.explicitParameters));
    }
    if (decoded == -1) {
        parameters.kind = ParametersKind::ImplicitlyCa;
        decoded = Choice(DecodeNull(cursor, true));
    }
    if (decoded == 0) {
        PutNested();
        return std::nullopt;
    }
    if (decoded == -1) {
        PutAsn1Error(NoMatchingChoiceType);
        return std::nullopt;
    }
    parameters.consumed = input.size() - cursor.size();
    return parameters;
}

EcGroup* NewNamedGroup(int nid);

EcGroup* NamedCurveGroup(Bytes object) {
    const LibreSslAsn1Object decoded{nullptr, nullptr, 0, static_cast<std::int32_t>(object.size()), object.data(), 0};
    const int nid = LibreSsl3::ObjectNid(&decoded);
    if (LibreSsl3::IsNamedCurve(nid)) return NewNamedGroup(nid);
    if (nid > 0) PutError(UnknownGroup);
    return nullptr;
}

class Mpi {
public:
    Mpi() {
        mbedtls_mpi_init(&number);
    }
    ~Mpi() {
        mbedtls_mpi_free(&number);
    }
    Mpi(const Mpi&) = delete;
    Mpi& operator=(const Mpi&) = delete;
    mbedtls_mpi* get() {
        return &number;
    }
    const mbedtls_mpi* get() const {
        return &number;
    }

private:
    mbedtls_mpi number;
};

void Check(int result) {
    if (result != 0) throw std::runtime_error("d2i_ECParameters: mbedtls big number arithmetic failed");
}

void Read(Mpi& number, Bytes bytes) {
    if (bytes.empty()) Check(mbedtls_mpi_lset(number.get(), 0));
    else Check(mbedtls_mpi_read_binary(number.get(), bytes.data(), bytes.size()));
}

bool IsZero(const Mpi& number) {
    return mbedtls_mpi_cmp_int(number.get(), 0) == 0;
}

bool IsOdd(const Mpi& number) {
    return mbedtls_mpi_get_bit(number.get(), 0) == 1;
}

bool LowWordIsZero(const Mpi& number) {
    for (std::size_t bit = 0; bit < 64; ++bit) {
        if (mbedtls_mpi_get_bit(number.get(), bit) == 1) return false;
    }
    return true;
}

void MultiplyMod(Mpi& result, const Mpi& left, const Mpi& right, const Mpi& modulus) {
    Check(mbedtls_mpi_mul_mpi(result.get(), left.get(), right.get()));
    Check(mbedtls_mpi_mod_mpi(result.get(), result.get(), modulus.get()));
}

void CurveRightSide(Mpi& result, const Mpi& x, const Mpi& a, const Mpi& b, const Mpi& p) {
    MultiplyMod(result, x, x, p);
    Check(mbedtls_mpi_add_mpi(result.get(), result.get(), a.get()));
    MultiplyMod(result, result, x, p);
    Check(mbedtls_mpi_add_mpi(result.get(), result.get(), b.get()));
    Check(mbedtls_mpi_mod_mpi(result.get(), result.get(), p.get()));
}


struct BasePoint {
    bool infinity = false;
    Mpi x;
    Mpi y;
};

bool DecodeBasePoint(Bytes base, const Mpi& p, const Mpi& a, const Mpi& b, BasePoint& point) {
    if (base.empty()) {
        PutError(BufferTooSmall);
        return false;
    }
    const unsigned yBit = base[0] & 1u;
    const unsigned form = base[0] & ~1u;
    if ((form != 0 && form != 2 && form != 4 && form != 6) || ((form == 0 || form == 4) && yBit != 0)) {
        PutError(InvalidEncoding);
        return false;
    }
    if (form == 0) {
        if (base.size() != 1) {
            PutError(InvalidEncoding);
            return false;
        }
        point.infinity = true;
        return true;
    }
    const std::size_t fieldLength = mbedtls_mpi_size(p.get());
    if (base.size() != (form == 2 ? 1 + fieldLength : 1 + 2 * fieldLength)) {
        PutError(InvalidEncoding);
        return false;
    }
    Read(point.x, base.subspan(1, fieldLength));
    if (mbedtls_mpi_cmp_mpi(point.x.get(), p.get()) >= 0) {
        PutError(InvalidEncoding);
        return false;
    }
    Mpi rightSide;
    if (form == 2) {
        ERR_clear_error_nid_postfix();
        CurveRightSide(rightSide, point.x, a, b, p);
        switch (EcModSqrt_nid_no_patch(*point.y.get(), *rightSide.get(), *p.get())) {
        case EcRootResult::Found:
            break;
        case EcRootResult::NotASquare:
            ERR_clear_error_nid_postfix();
            PutError(InvalidCompressedPoint);
            return false;
        case EcRootResult::PIsNotPrime:
            LibreSslPutError_nid_no_patch(BnLibrary, AnyFunction, BnPIsNotPrime);
            PutError(BnLibraryFailure);
            return false;
        case EcRootResult::TooManyIterations:
            LibreSslPutError_nid_no_patch(BnLibrary, AnyFunction, BnTooManyIterations);
            PutError(BnLibraryFailure);
            return false;
        }
        if ((IsOdd(point.y) ? 1u : 0u) != yBit) {
            if (IsZero(point.y)) {
                PutError(InvalidCompressionBit);
                return false;
            }
            Check(mbedtls_mpi_sub_mpi(point.y.get(), p.get(), point.y.get()));
        }
        return true;
    }
    Read(point.y, base.subspan(1 + fieldLength, fieldLength));
    if (mbedtls_mpi_cmp_mpi(point.y.get(), p.get()) >= 0 || (form == 6 && (IsOdd(point.y) ? 1u : 0u) != yBit)) {
        PutError(InvalidEncoding);
        return false;
    }
    CurveRightSide(rightSide, point.x, a, b, p);
    Mpi square;
    MultiplyMod(square, point.y, point.y, p);
    if (mbedtls_mpi_cmp_mpi(square.get(), rightSide.get()) != 0) {
        PutError(PointIsNotOnCurve);
        return false;
    }
    return true;
}

std::vector<GroupPointer> CurvesOverPrime(const Mpi& p) {
    std::vector<GroupPointer> curves;
    for (const auto& [nid, id] : SupportedCurves) {
        GroupPointer group(NewNamedGroup(nid));
        if (!group) throw std::runtime_error("d2i_ECParameters: a supported curve could not be loaded");
        if (mbedtls_mpi_cmp_mpi(&group->group.P, p.get()) == 0) curves.push_back(std::move(group));
    }
    return curves;
}

bool SameCurve(const EcGroup& curve, const Mpi& p, const Mpi& a, const Mpi& b, const BasePoint& point, const Mpi& order, const Mpi& cofactor) {
    if (point.infinity || mbedtls_mpi_cmp_int(cofactor.get(), 1) != 0) return false;
    const mbedtls_ecp_group& group = curve.group;
    Mpi curveA;
    if (mbedtls_ecp_group_a_is_minus_3(&group)) Check(mbedtls_mpi_sub_int(curveA.get(), p.get(), 3));
    else Check(mbedtls_mpi_copy(curveA.get(), &group.A));
    if (mbedtls_mpi_cmp_mpi(curveA.get(), a.get()) != 0 || mbedtls_mpi_cmp_mpi(&group.B, b.get()) != 0 || mbedtls_mpi_cmp_mpi(&group.N, order.get()) != 0) return false;
    const std::size_t fieldLength = mbedtls_mpi_size(p.get());
    std::vector<unsigned char> generator(1 + 2 * fieldLength);
    std::size_t written = 0;
    Check(mbedtls_ecp_point_write_binary(&group, &group.G, MBEDTLS_ECP_PF_UNCOMPRESSED, &written, generator.data(), generator.size()));
    std::vector<unsigned char> encoded(1 + 2 * fieldLength);
    encoded[0] = 0x04;
    Check(mbedtls_mpi_write_binary(point.x.get(), encoded.data() + 1, fieldLength));
    Check(mbedtls_mpi_write_binary(point.y.get(), encoded.data() + 1 + fieldLength, fieldLength));
    return written == encoded.size() && generator == encoded;
}

struct GroupParameters {
    GroupParameters() {
        mbedtls_ecp_group_init(&value);
    }

    ~GroupParameters() {
        mbedtls_ecp_group_free(&value);
    }

    GroupParameters(const GroupParameters&) = delete;
    GroupParameters& operator=(const GroupParameters&) = delete;

    mbedtls_ecp_group value;
};

GroupPointer CustomGroup(const Mpi& p, const Mpi& a, const Mpi& b, const BasePoint& point, const Mpi& order, const Mpi& cofactor) {
    GroupParameters parameters;
    mbedtls_ecp_group& group = parameters.value;
    Check(mbedtls_mpi_copy(&group.P, p.get()));
    Check(mbedtls_mpi_copy(&group.A, a.get()));
    Check(mbedtls_mpi_copy(&group.B, b.get()));
    Check(mbedtls_mpi_copy(&group.N, order.get()));
    group.pbits = mbedtls_mpi_bitlen(p.get());
    group.nbits = mbedtls_mpi_bitlen(order.get());
    Check(mbedtls_ecp_set_zero(&group.G));
    if (!point.infinity) {
        const std::size_t fieldLength = mbedtls_mpi_size(p.get());
        std::vector<unsigned char> encoded(1 + 2 * fieldLength);
        encoded[0] = 0x04;
        Check(mbedtls_mpi_write_binary(point.x.get(), encoded.data() + 1, fieldLength));
        Check(mbedtls_mpi_write_binary(point.y.get(), encoded.data() + 1 + fieldLength, fieldLength));
        Check(mbedtls_ecp_point_read_binary(&group, &group.G, encoded.data(), encoded.size()));
    }
    const NamedCurve curve{0, MBEDTLS_ECP_DP_NONE, NewExplicitCurveSerial_nid_no_patch()};
    GroupPointer result(NewEcGroup_nid_no_patch(curve, group, *cofactor.get()));
    result->asn1Flag = ExplicitCurveFlag;
    return result;
}

EcGroup* NewNamedGroup(int nid) {
    for (const auto& [supported, id] : SupportedCurves) {
        if (supported == nid) return NewEcGroup_nid_no_patch(NamedCurve{nid, id});
    }
    for (const TableCurve& curve : TableCurves) {
        if (curve.nid != nid) continue;
        GroupParameters parameters;
        mbedtls_ecp_group& group = parameters.value;
        Check(mbedtls_mpi_read_string(&group.P, 16, curve.p));
        Check(mbedtls_mpi_read_string(&group.A, 16, curve.a));
        Check(mbedtls_mpi_read_string(&group.B, 16, curve.b));
        Check(mbedtls_mpi_read_string(&group.N, 16, curve.order));
        group.pbits = mbedtls_mpi_bitlen(&group.P);
        group.nbits = mbedtls_mpi_bitlen(&group.N);
        Check(mbedtls_ecp_set_zero(&group.G));
        Check(mbedtls_mpi_read_string(&group.G.MBEDTLS_PRIVATE(X), 16, curve.x));
        Check(mbedtls_mpi_read_string(&group.G.MBEDTLS_PRIVATE(Y), 16, curve.y));
        Check(mbedtls_mpi_lset(&group.G.MBEDTLS_PRIVATE(Z), 1));
        Mpi cofactor;
        Check(mbedtls_mpi_lset(cofactor.get(), curve.cofactor));
        return NewEcGroup_nid_no_patch(NamedCurve{nid, MBEDTLS_ECP_DP_NONE, TableCurveSerial | static_cast<std::uint64_t>(nid)}, group, *cofactor.get());
    }
    throw std::logic_error("d2i_ECParameters: a named curve without parameters");
}

GroupPointer ExplicitGroup(const ExplicitParameters& parameters) {
    if (Equal(parameters.fieldType, CharacteristicTwoField)) {
        PutError(Gf2mNotSupported);
        return nullptr;
    }
    if (!Equal(parameters.fieldType, PrimeField)) {
        PutError(InvalidField);
        return nullptr;
    }
    Mpi p;
    Read(p, parameters.prime.magnitude);
    if (parameters.prime.negative || IsZero(p)) {
        PutError(InvalidField);
        return nullptr;
    }
    const std::size_t fieldBits = mbedtls_mpi_bitlen(p.get());
    if (fieldBits > MaxFieldBits) {
        PutError(FieldTooLarge);
        return nullptr;
    }
    if (!IsOdd(p)) {
        LibreSslPutError_nid_no_patch(BnLibrary, AnyFunction, LowWordIsZero(p) ? BnDivisionByZero : BnNoInverse);
        PutError(BnLibraryFailure);
        PutError(EcLibrary);
        return nullptr;
    }
    if (fieldBits <= 2) {
        PutError(InvalidField);
        PutError(EcLibrary);
        return nullptr;
    }
    Mpi a;
    Mpi b;
    Read(a, parameters.a);
    Read(b, parameters.b);
    Check(mbedtls_mpi_mod_mpi(a.get(), a.get(), p.get()));
    Check(mbedtls_mpi_mod_mpi(b.get(), b.get(), p.get()));
    std::vector<GroupPointer> curves = CurvesOverPrime(p);
    BasePoint point;
    if (!DecodeBasePoint(parameters.base, p, a, b, point)) {
        PutError(EcLibrary);
        return nullptr;
    }
    Mpi order;
    Read(order, parameters.order.magnitude);
    const std::size_t orderBits = mbedtls_mpi_bitlen(order.get());
    if (parameters.order.negative || IsZero(order) || orderBits > fieldBits + 1) {
        PutError(InvalidGroupOrder);
        return nullptr;
    }
    if (mbedtls_mpi_cmp_int(order.get(), 1) <= 0) {
        PutError(InvalidGroupOrder);
        PutError(EcLibrary);
        return nullptr;
    }
    Mpi cofactor;
    if (parameters.cofactor) Read(cofactor, parameters.cofactor->magnitude);
    if (parameters.cofactor && !IsZero(cofactor)) {
        if (parameters.cofactor->negative) {
            PutError(UnknownCofactor);
            PutError(EcLibrary);
            return nullptr;
        }
    } else if (orderBits > (fieldBits + 1) / 2 + 3) {
        Mpi numerator;
        Check(mbedtls_mpi_copy(numerator.get(), order.get()));
        Check(mbedtls_mpi_shift_r(numerator.get(), 1));
        Check(mbedtls_mpi_add_int(numerator.get(), numerator.get(), 1));
        Check(mbedtls_mpi_add_mpi(numerator.get(), numerator.get(), p.get()));
        Check(mbedtls_mpi_div_mpi(cofactor.get(), nullptr, numerator.get(), order.get()));
    } else {
        Check(mbedtls_mpi_lset(cofactor.get(), 0));
    }
    if (mbedtls_mpi_bitlen(cofactor.get()) > fieldBits + 1) {
        PutError(InvalidGroupOrder);
        PutError(EcLibrary);
        return nullptr;
    }
    for (GroupPointer& curve : curves) {
        if (!SameCurve(*curve, p, a, b, point, order, cofactor)) continue;
        curve->asn1Flag = ExplicitCurveFlag;
        return std::move(curve);
    }
    return CustomGroup(p, a, b, point, order, cofactor);
}

constexpr std::int64_t MaxEncodedBytes = 4096;

bool RangeFits(const unsigned char* start, std::int64_t length) {
    return length >= 0 && reinterpret_cast<std::uintptr_t>(start) <= std::numeric_limits<std::uintptr_t>::max() - static_cast<std::uintptr_t>(length);
}

std::int64_t EncodedBytes(const unsigned char* in, std::int64_t available) {
    std::int64_t offset = 0;
    std::size_t openEncodings = 0;
    unsigned char byte = 0;
    const auto next = [&] {
        if (offset == available) return false;
        if (!GuestBytes(in + offset).CopyIn(&byte, 1)) APS5_INVALID_ARG_EX;
        ++offset;
        return true;
    };
    do {
        if (!next()) return offset;
        const unsigned char identifier = byte;
        if ((identifier & 0x1f) == 0x1f) {
            do {
                if (!next()) return offset;
            } while (byte & 0x80);
        }
        if (!next()) return offset;
        if (identifier == 0 && byte == 0 && openEncodings > 0) {
            --openEncodings;
            continue;
        }
        if (byte == 0x80) {
            if ((identifier & 0x20) == 0) return offset;
            ++openEncodings;
            continue;
        }
        std::int64_t content = byte;
        if (byte > 0x80) {
            if ((byte & 0x7f) == 0x7f) return offset;
            content = 0;
            for (int count = byte & 0x7f; count > 0; --count) {
                if (!next()) return offset;
                if (content > (MaxEncodedBytes - byte) / 256) return available;
                content = content * 256 + byte;
            }
        }
        if (content >= available - offset) return available;
        offset += content;
    } while (openEncodings > 0);
    return offset;
}

GroupPointer DecodeGroup(const unsigned char*& in, std::int64_t length) {
    std::vector<unsigned char> bytes;
    const bool sized = length >= 0 && length <= std::numeric_limits<std::int32_t>::max();
    if (sized && length > 0) {
        const std::int64_t available = std::min(length, MaxEncodedBytes);
        if (!RangeFits(in, available)) APS5_INVALID_ARG_EX;
        const std::int64_t copied = EncodedBytes(in, available);
        bytes.resize(static_cast<std::size_t>(copied));
        if (!GuestBytes(in).CopyIn(bytes.data(), bytes.size())) APS5_INVALID_ARG_EX;
    }
    const std::optional<Parameters> parameters = sized ? DecodeParameters({bytes.data(), bytes.size()}) : std::nullopt;
    if (!parameters) {
        PutError(D2iEcpkParametersFailure);
        return nullptr;
    }
    in += parameters->consumed;
    GroupPointer group;
    if (parameters->kind == ParametersKind::NamedCurve) {
        group.reset(NamedCurveGroup(parameters->object));
        if (!group) PutError(GroupNewByNameFailure);
        else group->asn1Flag = NamedCurveFlag;
    } else if (parameters->kind == ParametersKind::Explicit) {
        group = ExplicitGroup(parameters->explicitParameters);
        if (!group) PutError(EcLibrary);
    }
    if (!group) PutError(PkParametersToGroupFailure);
    return group;
}

}

extern "C" {

EcKey* APS5_VABI d2i_ECParameters_nid_postfix(EcKey** key, const unsigned char** in, std::int64_t length) {
    const unsigned char* cursor = nullptr;
    if (in == nullptr || !GuestPtr<const unsigned char*>(in).CopyIn(cursor) || cursor == nullptr) {
        PutError(PassedNullParameter);
        return nullptr;
    }
    EcKey* current = nullptr;
    if (!GuestPtr<const unsigned char*>(in).CopyOut(cursor)) APS5_INVALID_ARG_EX;
    if (key != nullptr && (!GuestPtr<EcKey*>(key).CopyIn(current) || !GuestPtr<EcKey*>(key).CopyOut(current))) APS5_INVALID_ARG_EX;
    const unsigned char* const start = cursor;
    std::unique_ptr<EcGroup, GroupDeleter> group = DecodeGroup(cursor, length);
    std::unique_ptr<EcKey, KeyDeleter> created;
    if (group && current == nullptr) {
        created.reset(EC_KEY_new_nid_postfix());
        if (!created) {
            PutError(MallocFailure);
            return nullptr;
        }
    }
    if (!group) {
        if (cursor != start && !GuestPtr<const unsigned char*>(in).CopyOut(cursor)) APS5_INVALID_ARG_EX;
        PutError(EcLibrary);
        return nullptr;
    }
    EcKey* result = created ? created.get() : current;
    if (key != nullptr && !GuestPtr<EcKey*>(key).CopyOut(result)) APS5_INVALID_ARG_EX;
    if (cursor != start && !GuestPtr<const unsigned char*>(in).CopyOut(cursor)) {
        if (key != nullptr && !GuestPtr<EcKey*>(key).CopyOut(current)) {
            created.release();
            throw std::runtime_error("d2i_ECParameters: the key slot could not be restored");
        }
        APS5_INVALID_ARG_EX;
    }
    EC_GROUP_free_nid_postfix(result->group);
    result->group = group.release();
    created.release();
    return result;
}

EcKey* APS5_VABI o2i_ECPublicKey_nid_postfix(EcKey** key, const unsigned char** in, std::int64_t length) {
    EcKey* result = nullptr;
    if (key == nullptr || !GuestPtr<EcKey*>(key).CopyIn(result) || result == nullptr || result->group == nullptr) {
        PutError(PassedNullParameter);
        return nullptr;
    }
    if (in == nullptr) APS5_INVALID_ARG_EX;
    const unsigned char* cursor = nullptr;
    if (!GuestPtr<const unsigned char*>(in).CopyIn(cursor) || !GuestPtr<const unsigned char*>(in).CopyOut(cursor)) APS5_INVALID_ARG_EX;
    std::vector<unsigned char> bytes;
    if (length > 0 && length <= MaxEncodedBytes) {
        if (!RangeFits(cursor, length)) APS5_INVALID_ARG_EX;
        bytes.resize(static_cast<std::size_t>(length));
        if (!GuestBytes(cursor).CopyIn(bytes.data(), bytes.size())) APS5_INVALID_ARG_EX;
    }
    if (bytes.empty()) {
        PutError(EcLibrary);
        return nullptr;
    }
    std::unique_ptr<EcPoint, PointDeleter> decoded(EC_POINT_new_nid_postfix(result->group));
    if (!decoded) {
        PutError(MallocFailure);
        return nullptr;
    }
    if (!EC_POINT_oct2point_nid_postfix(result->group, decoded.get(), bytes.data(), bytes.size(), nullptr)) {
        PutError(EcLibrary);
        return nullptr;
    }
    const unsigned char* const next = cursor + bytes.size();
    if (!GuestPtr<const unsigned char*>(in).CopyOut(next)) APS5_INVALID_ARG_EX;
    if (result->publicKey != nullptr && result->publicKey->curve == result->group->curve) {
        std::swap(result->publicKey->point, decoded->point);
    } else {
        EC_POINT_free_nid_postfix(result->publicKey);
        result->publicKey = decoded.release();
    }
    result->conversionForm = bytes[0] & ~1;
    return result;
}

}
