/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a) src/lib/libcrypto/ec/ec_asn1.c (ec_asn1.c,v 1.53),
 * ec/ec_lib.c (ec_lib.c,v 1.67), ec/ecp_oct.c (ecp_oct.c,v 1.21), ec/ecp_smpl.c (ecp_smpl.c,v 1.56), asn1/tasn_dec.c (tasn_dec.c,v 1.88),
 * asn1/asn1_lib.c (asn1_lib.c,v 1.54), asn1/asn1_types.c (asn1_types.c,v 1.3), asn1/a_object.c (a_object.c,v 1.55),
 * asn1/a_int.c (a_int.c,v 1.48), asn1/a_bitstr.c (a_bitstr.c,v 1.43) and asn1/x_long.c (x_long.c,v 1.21)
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
    const NamedCurve curve{0, MBEDTLS_ECP_DP_NONE, ExplicitCurveSerial_nid_no_patch(&group, cofactor.get())};
    GroupPointer result(NewEcGroup_nid_no_patch(curve, group, *cofactor.get()));
    result->asn1Flag = ExplicitCurveFlag;
    return result;
}

EcGroup* NewNamedGroup(int nid) {
    return EC_GROUP_new_by_curve_name_nid_postfix(nid);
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
