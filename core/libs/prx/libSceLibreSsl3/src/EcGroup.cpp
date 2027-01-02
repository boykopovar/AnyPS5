/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a) src/lib/libcrypto/ec/ec_lib.c (ec_lib.c,v 1.67)
 * https://github.com/libressl/openbsd/tree/ce488b78e0bd994780569df718596b9776ff681a */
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
#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libc/include/General.hpp"

#include <stdexcept>

namespace {

bool SameA(const mbedtls_ecp_group& a, const mbedtls_ecp_group& b) {
    const bool aMinusThree = mbedtls_ecp_group_a_is_minus_3(&a);
    const bool bMinusThree = mbedtls_ecp_group_a_is_minus_3(&b);
    if (aMinusThree == bMinusThree) return aMinusThree || mbedtls_mpi_cmp_mpi(&a.A, &b.A) == 0;
    const mbedtls_ecp_group& explicitA = aMinusThree ? b : a;
    mbedtls_mpi minusThree;
    mbedtls_mpi_init(&minusThree);
    if (mbedtls_mpi_sub_int(&minusThree, &explicitA.P, 3) != 0) {
        mbedtls_mpi_free(&minusThree);
        throw std::runtime_error("EC_GROUP_cmp: mbedtls_mpi_sub_int failed");
    }
    const bool same = mbedtls_mpi_cmp_mpi(&minusThree, &explicitA.A) == 0;
    mbedtls_mpi_free(&minusThree);
    return same;
}

} // namespace

extern "C" {

int APS5_VABI EC_GROUP_order_bits_nid_postfix(const EcGroup* group) {
    if (group == nullptr) throw std::invalid_argument("EC_GROUP_order_bits requires a group");
    std::size_t nbits = 0;
    if (!GuestCopyIn_nid_no_patch(&nbits, &group->group.nbits, sizeof(nbits)))
        GuestFault_nid_no_patch("libSceLibreSsl3: unreadable EC_GROUP");
    return static_cast<int>(nbits);
}

int APS5_VABI EC_GROUP_cmp_nid_postfix(const EcGroup* a, const EcGroup* b, void*) {
    if (!a || !b) throw std::invalid_argument("EC_GROUP_cmp requires two groups");
    int nidA = 0;
    int nidB = 0;
    if (!GuestCopyIn_nid_no_patch(&nidA, &a->curve.nid, sizeof(nidA)) ||
        !GuestCopyIn_nid_no_patch(&nidB, &b->curve.nid, sizeof(nidB)) ||
        !GuestReadable_nid_no_patch(a, sizeof(*a)) ||
        !GuestReadable_nid_no_patch(b, sizeof(*b)))
        GuestFault_nid_no_patch("libSceLibreSsl3: unreadable EC_GROUP");
    if (nidA != 0 && nidB != 0 && nidA != nidB) return 1;
    const mbedtls_ecp_group& left = a->group;
    const mbedtls_ecp_group& right = b->group;
    if (mbedtls_mpi_cmp_mpi(&left.P, &right.P) != 0 || !SameA(left, right) || mbedtls_mpi_cmp_mpi(&left.B, &right.B) != 0) return 1;
    if (mbedtls_ecp_point_cmp(&left.G, &right.G) != 0) return 1;
    for (const mbedtls_mpi* number : {&left.N, &right.N, &a->cofactor, &b->cofactor})
        if (mbedtls_mpi_cmp_int(number, 0) == 0) return -1;
    return mbedtls_mpi_cmp_mpi(&left.N, &right.N) != 0 || mbedtls_mpi_cmp_mpi(&a->cofactor, &b->cofactor) != 0 ? 1 : 0;
}

}
