/* Explicit curve square roots follow LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a) src/lib/libcrypto/bn/bn_mod_sqrt.c (bn_mod_sqrt.c,v 1.3)
 * and bn/bn_kron.c (bn_kron.c,v 1.15), and named curve parameters from ec/ec_curve.c (ec_curve.c,v 1.43)
 * https://github.com/libressl/openbsd/tree/ce488b78e0bd994780569df718596b9776ff681a */
/* $OpenBSD: ecp_oct.c,v 1.8 2017/01/29 17:49:23 beck Exp $ */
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
/* $OpenBSD: ec_key.c,v 1.13 2017/01/29 17:49:23 beck Exp $ */
/*
 * Written by Nils Larsch for the OpenSSL project.
 */
/* ====================================================================
 * Copyright (c) 1998-2005 The OpenSSL Project.  All rights reserved.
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
 * Portions originally developed by SUN MICROSYSTEMS, INC., and
 * contributed to the OpenSSL project.
 */
/* $OpenBSD: ecs_ossl.c,v 1.9 2017/01/29 17:49:23 beck Exp $ */
/*
 * Written by Nils Larsch for the OpenSSL project
 */
/* ====================================================================
 * Copyright (c) 1998-2004 The OpenSSL Project.  All rights reserved.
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
 *    openssl-core@OpenSSL.org.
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
/* $OpenBSD: ech_key.c,v 1.7 2017/01/29 17:49:23 beck Exp $ */
/* ====================================================================
 * Copyright 2002 Sun Microsystems, Inc. ALL RIGHTS RESERVED.
 *
 * The Elliptic Curve Public-Key Crypto Library (ECC Code) included
 * herein is developed by SUN MICROSYSTEMS, INC., and is contributed
 * to the OpenSSL project.
 *
 * The ECC Code is licensed pursuant to the OpenSSL open source
 * license provided below.
 *
 * The ECDH software is originally written by Douglas Stebila of
 * Sun Microsystems Laboratories.
 *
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
 *    for use in the OpenSSL Toolkit. (http://www.OpenSSL.org/)"
 *
 * 4. The names "OpenSSL Toolkit" and "OpenSSL Project" must not be used to
 *    endorse or promote products derived from this software without
 *    prior written permission. For written permission, please contact
 *    openssl-core@OpenSSL.org.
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

/*	$OpenBSD: bn_mod_sqrt.c,v 1.3 2023/08/03 18:53:55 tb Exp $ */

/*
 * Copyright (c) 2022 Theo Buehler <tb@openbsd.org>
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
/* $OpenBSD: bn_kron.c,v 1.15 2023/07/08 12:21:58 beck Exp $ */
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
#include "prx/libSceLibreSsl/include/Api.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestWindow.hpp"
#include "prx/libc/include/HostEntropy.hpp"
#include "mbedtls/bignum.h"
#include "mbedtls/ecdh.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/ecp.h"
#include "mbedtls/platform_util.h"

EcGroup::EcGroup(const NamedCurve& named) : curve(named) {
    mbedtls_ecp_group_init(&group);
    mbedtls_mpi_init(&cofactor);
    if (mbedtls_ecp_group_load(&group, named.id) != 0 || mbedtls_mpi_lset(&cofactor, 1) != 0) {
        mbedtls_ecp_group_free(&group);
        mbedtls_mpi_free(&cofactor);
        throw std::runtime_error("EC_GROUP: mbedtls failed to load curve " + std::to_string(named.nid));
    }
}

EcGroup::EcGroup(const NamedCurve& named, const mbedtls_ecp_group& parameters, const mbedtls_mpi& cofactorValue) : curve(named) {
    mbedtls_ecp_group_init(&group);
    mbedtls_mpi_init(&cofactor);
    int result = mbedtls_mpi_copy(&cofactor, &cofactorValue);
    if (result == 0 && named.serial == 0) {
        result = mbedtls_ecp_group_load(&group, named.id);
    } else if (result == 0) {
        result = mbedtls_mpi_copy(&group.P, &parameters.P);
        if (result == 0 && !mbedtls_ecp_group_a_is_minus_3(&parameters)) result = mbedtls_mpi_copy(&group.A, &parameters.A);
        if (result == 0) result = mbedtls_mpi_copy(&group.B, &parameters.B);
        if (result == 0) result = mbedtls_ecp_copy(&group.G, &parameters.G);
        if (result == 0) result = mbedtls_mpi_copy(&group.N, &parameters.N);
        group.pbits = parameters.pbits;
        group.nbits = parameters.nbits;
    }
    if (result != 0) {
        mbedtls_ecp_group_free(&group);
        mbedtls_mpi_free(&cofactor);
        throw std::runtime_error("EC_GROUP: mbedtls failed to copy curve " + std::to_string(named.nid));
    }
}

EcGroup::~EcGroup() {
    mbedtls_ecp_group_free(&group);
    mbedtls_mpi_free(&cofactor);
}

EcGroup* NewEcGroup_nid_no_patch(const NamedCurve& named, const mbedtls_ecp_group& parameters, const mbedtls_mpi& cofactor) {
    return new EcGroup(named, parameters, cofactor);
}

std::uint64_t ExplicitCurveSerial_nid_no_patch(const mbedtls_ecp_group* parameters, const mbedtls_mpi* cofactor) {
    std::vector<unsigned char> key;
    const auto append = [&key](const mbedtls_mpi& number) {
        const std::size_t length = mbedtls_mpi_size(&number);
        for (int shift = 24; shift >= 0; shift -= 8) key.push_back(static_cast<unsigned char>(length >> shift));
        const std::size_t offset = key.size();
        key.resize(offset + length);
        if (mbedtls_mpi_write_binary(&number, key.data() + offset, length) != 0)
            throw std::runtime_error("ExplicitCurveSerial: mbedtls_mpi_write_binary failed");
    };
    for (const mbedtls_mpi* number : {&parameters->P, &parameters->A, &parameters->B, &parameters->G.MBEDTLS_PRIVATE(X), &parameters->G.MBEDTLS_PRIVATE(Y),
             &parameters->G.MBEDTLS_PRIVATE(Z), &parameters->N, cofactor})
        append(*number);
    static std::mutex mutex;
    static std::map<std::vector<unsigned char>, std::uint64_t> serials;
    const std::lock_guard lock(mutex);
    const auto [entry, inserted] = serials.try_emplace(std::move(key), serials.size() + 1);
    return entry->second;
}



EcPoint::EcPoint(const NamedCurve& named) : curve(named) {
    mbedtls_ecp_point_init(&point);
}

EcPoint::~EcPoint() {
    mbedtls_ecp_point_free(&point);
}

EcPrivateKey::EcPrivateKey() : curve{0, MBEDTLS_ECP_DP_NONE, 0} {
    mbedtls_mpi_init(&value);
}

EcPrivateKey::EcPrivateKey(const NamedCurve& named) : curve(named) {
    mbedtls_mpi_init(&value);
}

namespace {
void ClearCachedPrivateKey(Bignum* value) {
    if (value->d && value->dmax > 0) mbedtls_platform_zeroize(value->d, static_cast<std::size_t>(value->dmax) * sizeof(*value->d));
    BN_free_nid_postfix(value);
}

void RefreshCachedPrivateKey(EcPrivateKey& privateKey, const char* function) {
    static_assert(std::endian::native == std::endian::little);
    static_assert(sizeof(mbedtls_mpi_uint) == sizeof(std::uint64_t));
    privateKey.guestValueValid = false;
    const mbedtls_mpi& source = privateKey.value;
    const mbedtls_mpi_uint* limbs = source.MBEDTLS_PRIVATE(p);
    std::size_t top = source.MBEDTLS_PRIVATE(n);
    while (top > 0 && (limbs == nullptr || limbs[top - 1] == 0)) top--;
    Bignum* target = privateKey.guestValue;
    if (top > 0 && (!target->d || static_cast<std::size_t>(target->dmax) < top)) {
        auto* grown = static_cast<std::uint64_t*>(calloc_nid_postfix(top, sizeof(std::uint64_t)));
        if (grown == nullptr) throw std::runtime_error(std::string(function) + ": cannot store the private key");
        if (target->d) {
            if (target->dmax > 0) mbedtls_platform_zeroize(target->d, static_cast<std::size_t>(target->dmax) * sizeof(*target->d));
            free_nid_postfix(target->d);
        }
        target->d = grown;
        target->dmax = static_cast<int>(top);
    } else if (target->d && target->dmax > 0) {
        mbedtls_platform_zeroize(target->d, static_cast<std::size_t>(target->dmax) * sizeof(*target->d));
    }
    target->top = 0;
    target->neg = 0;
    if (top > 0) {
        for (std::size_t i = 0; i < top; i++) target->d[i] = static_cast<std::uint64_t>(limbs[i]);
        target->top = static_cast<int>(top);
        target->neg = source.MBEDTLS_PRIVATE(s) < 0 ? 1 : 0;
    }
    privateKey.guestValueValid = true;
}
}

EcPrivateKey::~EcPrivateKey() {
    mbedtls_mpi_free(&value);
    if (guestValue) ClearCachedPrivateKey(guestValue);
}

EcKey::~EcKey() {
    delete group;
    delete publicKey;
    delete privateKey;
}

namespace {
constexpr NamedCurve NamedCurves[] = {
    {409, MBEDTLS_ECP_DP_SECP192R1},
    {415, MBEDTLS_ECP_DP_SECP256R1},
    {711, MBEDTLS_ECP_DP_SECP192K1},
    {712, MBEDTLS_ECP_DP_SECP224K1},
    {713, MBEDTLS_ECP_DP_SECP224R1},
    {714, MBEDTLS_ECP_DP_SECP256K1},
    {715, MBEDTLS_ECP_DP_SECP384R1},
    {716, MBEDTLS_ECP_DP_SECP521R1},
    {928, MBEDTLS_ECP_DP_BP256R1},
    {932, MBEDTLS_ECP_DP_BP384R1},
    {934, MBEDTLS_ECP_DP_BP512R1},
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

constexpr std::pair<int, int> CurvesMissingFromMbedtls[] = {
    {684, 690}, {693, 696}, {699, 703}, {717, 738}, {743, 744}, {749, 750}, {839, 844}, {943, 944},
};

constexpr int PointConversionCompressed = 2;
constexpr int PointConversionUncompressed = 4;
constexpr int PointConversionHybrid = 6;

constexpr int ErrorLibraryEc = 16;
constexpr int ErrorLibraryBn = 3;
constexpr int ReasonBnLibrary = 3;
constexpr int EcInvalidCompressedPoint = 110;
constexpr int BnNoInverse = 108;
constexpr int BnPIsNotPrime = 112;
constexpr int BnTooManyIterations = 113;
constexpr int ErrorLibraryEcdsa = 42;
constexpr int ErrorLibraryEcdh = 43;
constexpr int ReasonEcLibrary = 16;
constexpr int ReasonMallocFailure = 65;
constexpr int ReasonPassedNullParameter = 67;
constexpr int EcBufferTooSmall = 100;
constexpr int EcInvalidEncoding = 102;
constexpr int EcInvalidForm = 104;
constexpr int EcPointAtInfinity = 106;
constexpr int EcPointIsNotOnCurve = 107;
constexpr int EcInvalidCompressionBit = 109;
constexpr int EcInvalidPrivateKey = 123;
constexpr int EcUnknownGroup = 129;
constexpr int EcdsaBadSignature = 100;
constexpr int EcdsaMissingParameters = 103;
constexpr int EcdhNoPrivateValue = 100;
constexpr int EcdhPointArithmeticFailure = 101;
constexpr int EcdhKdfFailed = 102;
constexpr int EcdhKeyTruncation = 104;

int RejectPoint(int reason) {
    LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, reason, __FILE__, __LINE__);
    return 0;
}

void Check(int result, const char* function) {
    if (result != 0) throw std::runtime_error(std::string(function) + ": mbedtls error " + std::to_string(result));
}

int HostRandom(void*, unsigned char* buffer, std::size_t size) {
    HostEntropy_nid_no_patch(buffer, size);
    return 0;
}

struct Mpi {
    Mpi() {
        mbedtls_mpi_init(&value);
    }

    ~Mpi() {
        mbedtls_mpi_free(&value);
    }

    Mpi(const Mpi&) = delete;
    Mpi& operator=(const Mpi&) = delete;

    mbedtls_mpi value;
};

struct Point {
    Point() {
        mbedtls_ecp_point_init(&value);
    }

    ~Point() {
        mbedtls_ecp_point_free(&value);
    }

    Point(const Point&) = delete;
    Point& operator=(const Point&) = delete;

    mbedtls_ecp_point value;
};

bool NeedsGenericArithmetic(const mbedtls_ecp_group& group, const mbedtls_mpi* cofactor = nullptr) {
    return group.id == MBEDTLS_ECP_DP_NONE &&
        (mbedtls_mpi_get_bit(&group.N, 0) == 0 || group.pbits > MBEDTLS_ECP_MAX_BITS || group.nbits > MBEDTLS_ECP_MAX_BITS ||
            (cofactor && mbedtls_mpi_cmp_int(cofactor, 1) > 0));
}

struct Affine {
    bool infinity = true;
    Mpi x;
    Mpi y;
};

constexpr const char* GenericArithmetic = "EC arithmetic on an explicit curve";

void ToAffine(const mbedtls_ecp_group& group, const mbedtls_ecp_point& point, Affine& result) {
    std::vector<unsigned char> encoded(1 + 2 * mbedtls_mpi_size(&group.P));
    std::size_t written = 0;
    Check(mbedtls_ecp_point_write_binary(&group, &point, MBEDTLS_ECP_PF_UNCOMPRESSED, &written, encoded.data(), encoded.size()), GenericArithmetic);
    result.infinity = written == 1;
    if (result.infinity) return;
    const std::size_t length = mbedtls_mpi_size(&group.P);
    Check(mbedtls_mpi_read_binary(&result.x.value, encoded.data() + 1, length), GenericArithmetic);
    Check(mbedtls_mpi_read_binary(&result.y.value, encoded.data() + 1 + length, length), GenericArithmetic);
}

void FromAffine(const mbedtls_ecp_group& group, const Affine& point, mbedtls_ecp_point& result) {
    if (point.infinity) {
        Check(mbedtls_ecp_set_zero(&result), GenericArithmetic);
        return;
    }
    const std::size_t length = mbedtls_mpi_size(&group.P);
    std::vector<unsigned char> encoded(1 + 2 * length);
    encoded[0] = 0x04;
    Check(mbedtls_mpi_write_binary(&point.x.value, encoded.data() + 1, length), GenericArithmetic);
    Check(mbedtls_mpi_write_binary(&point.y.value, encoded.data() + 1 + length, length), GenericArithmetic);
    Check(mbedtls_ecp_point_read_binary(&group, &result, encoded.data(), encoded.size()), GenericArithmetic);
}

void Copy(Affine& target, const Affine& source) {
    target.infinity = source.infinity;
    Check(mbedtls_mpi_copy(&target.x.value, &source.x.value), GenericArithmetic);
    Check(mbedtls_mpi_copy(&target.y.value, &source.y.value), GenericArithmetic);
}

void FieldMultiply(mbedtls_mpi& result, const mbedtls_mpi& left, const mbedtls_mpi& right, const mbedtls_mpi& p) {
    Check(mbedtls_mpi_mul_mpi(&result, &left, &right), GenericArithmetic);
    Check(mbedtls_mpi_mod_mpi(&result, &result, &p), GenericArithmetic);
}

void Finish(const mbedtls_ecp_group& group, const Affine& point, const mbedtls_mpi& slope, Affine& result) {
    const mbedtls_mpi& p = group.P;
    Mpi x;
    Mpi y;
    FieldMultiply(x.value, slope, slope, p);
    Check(mbedtls_mpi_sub_mpi(&x.value, &x.value, &point.x.value), GenericArithmetic);
    Check(mbedtls_mpi_sub_mpi(&x.value, &x.value, &result.x.value), GenericArithmetic);
    Check(mbedtls_mpi_mod_mpi(&x.value, &x.value, &p), GenericArithmetic);
    Check(mbedtls_mpi_sub_mpi(&y.value, &point.x.value, &x.value), GenericArithmetic);
    FieldMultiply(y.value, y.value, slope, p);
    Check(mbedtls_mpi_sub_mpi(&y.value, &y.value, &point.y.value), GenericArithmetic);
    Check(mbedtls_mpi_mod_mpi(&y.value, &y.value, &p), GenericArithmetic);
    result.infinity = false;
    mbedtls_mpi_swap(&result.x.value, &x.value);
    mbedtls_mpi_swap(&result.y.value, &y.value);
}

void Double(const mbedtls_ecp_group& group, Affine& point) {
    if (point.infinity || mbedtls_mpi_cmp_int(&point.y.value, 0) == 0) {
        point.infinity = true;
        return;
    }
    const mbedtls_mpi& p = group.P;
    Mpi numerator;
    FieldMultiply(numerator.value, point.x.value, point.x.value, p);
    Check(mbedtls_mpi_mul_int(&numerator.value, &numerator.value, 3), GenericArithmetic);
    if (mbedtls_ecp_group_a_is_minus_3(&group)) Check(mbedtls_mpi_sub_int(&numerator.value, &numerator.value, 3), GenericArithmetic);
    else Check(mbedtls_mpi_add_mpi(&numerator.value, &numerator.value, &group.A), GenericArithmetic);
    Mpi denominator;
    Check(mbedtls_mpi_add_mpi(&denominator.value, &point.y.value, &point.y.value), GenericArithmetic);
    Check(mbedtls_mpi_inv_mod(&denominator.value, &denominator.value, &p), GenericArithmetic);
    Mpi slope;
    Check(mbedtls_mpi_mod_mpi(&numerator.value, &numerator.value, &p), GenericArithmetic);
    FieldMultiply(slope.value, numerator.value, denominator.value, p);
    Affine source;
    Copy(source, point);
    Finish(group, source, slope.value, point);
}

void Add(const mbedtls_ecp_group& group, Affine& point, const Affine& other) {
    if (other.infinity) return;
    if (point.infinity) {
        Copy(point, other);
        return;
    }
    const mbedtls_mpi& p = group.P;
    if (mbedtls_mpi_cmp_mpi(&point.x.value, &other.x.value) == 0) {
        Mpi sum;
        Check(mbedtls_mpi_add_mpi(&sum.value, &point.y.value, &other.y.value), GenericArithmetic);
        Check(mbedtls_mpi_mod_mpi(&sum.value, &sum.value, &p), GenericArithmetic);
        if (mbedtls_mpi_cmp_int(&sum.value, 0) == 0) point.infinity = true;
        else Double(group, point);
        return;
    }
    Mpi numerator;
    Mpi denominator;
    Check(mbedtls_mpi_sub_mpi(&numerator.value, &other.y.value, &point.y.value), GenericArithmetic);
    Check(mbedtls_mpi_mod_mpi(&numerator.value, &numerator.value, &p), GenericArithmetic);
    Check(mbedtls_mpi_sub_mpi(&denominator.value, &other.x.value, &point.x.value), GenericArithmetic);
    Check(mbedtls_mpi_mod_mpi(&denominator.value, &denominator.value, &p), GenericArithmetic);
    Check(mbedtls_mpi_inv_mod(&denominator.value, &denominator.value, &p), GenericArithmetic);
    Mpi slope;
    FieldMultiply(slope.value, numerator.value, denominator.value, p);
    Affine source;
    Copy(source, point);
    Copy(point, other);
    Finish(group, source, slope.value, point);
}

void Multiply(const mbedtls_ecp_group& group, Affine& result, const mbedtls_mpi& scalar, const Affine& point) {
    result.infinity = true;
    for (std::size_t bit = mbedtls_mpi_bitlen(&scalar); bit != 0; --bit) {
        Double(group, result);
        if (mbedtls_mpi_get_bit(&scalar, bit - 1)) Add(group, result, point);
    }
}

int GroupMul(mbedtls_ecp_group* group, mbedtls_ecp_point* result, const mbedtls_mpi* scalar, const mbedtls_ecp_point* point,
             int (*random)(void*, unsigned char*, std::size_t), void* state, const mbedtls_mpi* cofactor = nullptr) {
    if (!NeedsGenericArithmetic(*group, cofactor)) return mbedtls_ecp_mul(group, result, scalar, point, random, state);
    Affine base;
    ToAffine(*group, *point, base);
    Affine product;
    Multiply(*group, product, *scalar, base);
    FromAffine(*group, product, *result);
    return 0;
}

int GroupMulAdd(mbedtls_ecp_group* group, mbedtls_ecp_point* result, const mbedtls_mpi* first, const mbedtls_ecp_point* firstPoint,
                const mbedtls_mpi* second, const mbedtls_ecp_point* secondPoint, const mbedtls_mpi* cofactor) {
    if (!NeedsGenericArithmetic(*group, cofactor)) return mbedtls_ecp_muladd(group, result, first, firstPoint, second, secondPoint);
    Affine left;
    Affine right;
    ToAffine(*group, *firstPoint, left);
    ToAffine(*group, *secondPoint, right);
    Affine sum;
    Affine term;
    Multiply(*group, sum, *first, left);
    Multiply(*group, term, *second, right);
    Add(*group, sum, term);
    FromAffine(*group, sum, *result);
    return 0;
}

int GroupGenerateKey(mbedtls_ecp_group* group, mbedtls_mpi* privateKey, mbedtls_ecp_point* publicKey,
                     int (*random)(void*, unsigned char*, std::size_t), void* state) {
    if (!NeedsGenericArithmetic(*group)) return mbedtls_ecp_gen_keypair(group, privateKey, publicKey, random, state);
    if (const int result = mbedtls_mpi_random(privateKey, 1, &group->N, random, state); result != 0) return result;
    return GroupMul(group, publicKey, privateKey, &group->G, random, state);
}

void DigestScalar(const mbedtls_ecp_group& group, mbedtls_mpi& result, const unsigned char* digest, std::size_t length) {
    const std::size_t orderBytes = (group.nbits + 7) / 8;
    const std::size_t used = std::min(length, orderBytes);
    Check(mbedtls_mpi_read_binary(&result, digest, used), GenericArithmetic);
    if (used * 8 > group.nbits) Check(mbedtls_mpi_shift_r(&result, used * 8 - group.nbits), GenericArithmetic);
    if (mbedtls_mpi_cmp_mpi(&result, &group.N) >= 0) Check(mbedtls_mpi_sub_mpi(&result, &result, &group.N), GenericArithmetic);
}

int GroupEcdsaSign(mbedtls_ecp_group* group, mbedtls_mpi* r, mbedtls_mpi* s, const mbedtls_mpi* privateKey, const unsigned char* digest,
                   std::size_t length, int (*random)(void*, unsigned char*, std::size_t), void* state) {
    if (!NeedsGenericArithmetic(*group)) return mbedtls_ecdsa_sign(group, r, s, privateKey, digest, length, random, state);
    Affine generator;
    ToAffine(*group, group->G, generator);
    Mpi message;
    DigestScalar(*group, message.value, digest, length);
    for (int attempt = 0; attempt < 32; ++attempt) {
        Mpi nonce;
        Check(mbedtls_mpi_random(&nonce.value, 1, &group->N, random, state), GenericArithmetic);
        Affine point;
        Multiply(*group, point, nonce.value, generator);
        if (point.infinity) continue;
        Check(mbedtls_mpi_mod_mpi(r, &point.x.value, &group->N), GenericArithmetic);
        if (mbedtls_mpi_cmp_int(r, 0) == 0) continue;
        Mpi inverse;
        if (mbedtls_mpi_inv_mod(&inverse.value, &nonce.value, &group->N) != 0) continue;
        Check(mbedtls_mpi_mul_mpi(s, r, privateKey), GenericArithmetic);
        Check(mbedtls_mpi_add_mpi(s, s, &message.value), GenericArithmetic);
        Check(mbedtls_mpi_mod_mpi(s, s, &group->N), GenericArithmetic);
        Check(mbedtls_mpi_mul_mpi(s, s, &inverse.value), GenericArithmetic);
        Check(mbedtls_mpi_mod_mpi(s, s, &group->N), GenericArithmetic);
        if (mbedtls_mpi_cmp_int(s, 0) != 0) return 0;
    }
    return MBEDTLS_ERR_ECP_RANDOM_FAILED;
}

int GroupComputeShared(mbedtls_ecp_group* group, mbedtls_mpi* shared, const mbedtls_ecp_point* publicKey, const mbedtls_mpi* privateKey,
                       int (*random)(void*, unsigned char*, std::size_t), void* state, const mbedtls_mpi* cofactor) {
    if (!NeedsGenericArithmetic(*group, cofactor)) return mbedtls_ecdh_compute_shared(group, shared, publicKey, privateKey, random, state);
    Affine peer;
    ToAffine(*group, *publicKey, peer);
    Affine product;
    Multiply(*group, product, *privateKey, peer);
    if (product.infinity) return MBEDTLS_ERR_ECP_BAD_INPUT_DATA;
    return mbedtls_mpi_copy(shared, &product.x.value);
}

std::unique_ptr<EcGroup> TableGroup(const TableCurve& curve) {
    mbedtls_ecp_group group;
    mbedtls_ecp_group_init(&group);
    Mpi cofactor;
    int result = mbedtls_mpi_read_string(&group.P, 16, curve.p);
    if (result == 0) result = mbedtls_mpi_read_string(&group.A, 16, curve.a);
    if (result == 0) result = mbedtls_mpi_read_string(&group.B, 16, curve.b);
    if (result == 0) result = mbedtls_mpi_read_string(&group.N, 16, curve.order);
    if (result == 0) result = mbedtls_ecp_set_zero(&group.G);
    if (result == 0) result = mbedtls_mpi_read_string(&group.G.MBEDTLS_PRIVATE(X), 16, curve.x);
    if (result == 0) result = mbedtls_mpi_read_string(&group.G.MBEDTLS_PRIVATE(Y), 16, curve.y);
    if (result == 0) result = mbedtls_mpi_lset(&group.G.MBEDTLS_PRIVATE(Z), 1);
    if (result == 0) result = mbedtls_mpi_lset(&cofactor.value, curve.cofactor);
    group.pbits = mbedtls_mpi_bitlen(&group.P);
    group.nbits = mbedtls_mpi_bitlen(&group.N);
    std::unique_ptr<EcGroup> made;
    if (result == 0) made = std::make_unique<EcGroup>(NamedCurve{curve.nid, MBEDTLS_ECP_DP_NONE, TableCurveSerial | static_cast<std::uint64_t>(curve.nid)}, group, cofactor.value);
    mbedtls_ecp_group_free(&group);
    if (!made) throw std::runtime_error("EC_GROUP: mbedtls failed to load curve " + std::to_string(curve.nid));
    return made;
}

std::unique_ptr<EcGroup> NewGroup(int nid) {
    for (const NamedCurve& curve : NamedCurves) {
        if (curve.nid == nid) return std::make_unique<EcGroup>(curve);
    }
    for (const TableCurve& curve : TableCurves) {
        if (curve.nid == nid) return TableGroup(curve);
    }
    for (const auto& [first, last] : CurvesMissingFromMbedtls) {
        if (nid >= first && nid <= last) NotImplemented_nid_no_patch("EC_GROUP_new_by_curve_name: a LibreSSL curve that mbedtls does not provide");
    }
    if (nid > 0) LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcUnknownGroup, __FILE__, __LINE__);
    return nullptr;
}

int DerLengthSize(int length) {
    int size = 1;
    if (length > 127) {
        for (; length > 0; length >>= 8) ++size;
    }
    return size;
}

void RequireSameCurve(const EcGroup& group, const NamedCurve& curve, const char* what) {
    if (group.curve != curve) NotImplemented_nid_no_patch(what);
}

bool AtInfinity(const mbedtls_ecp_point& point) {
    return mbedtls_ecp_is_zero(const_cast<mbedtls_ecp_point*>(&point)) == 1;
}

bool IsZero(const Mpi& number) {
    return mbedtls_mpi_cmp_int(&number.value, 0) == 0;
}

bool IsOdd(const Mpi& number) {
    return mbedtls_mpi_get_bit(&number.value, 0) == 1;
}

void MultiplyMod(Mpi& result, const Mpi& left, const Mpi& right, const Mpi& modulus) {
    Check(mbedtls_mpi_mul_mpi(&result.value, &left.value, &right.value), "BN_mod_sqrt");
    Check(mbedtls_mpi_mod_mpi(&result.value, &result.value, &modulus.value), "BN_mod_sqrt");
}

bool IsOne(const Mpi& number) {
    return mbedtls_mpi_cmp_int(&number.value, 1) == 0;
}

unsigned LowBits(const Mpi& number, unsigned count) {
    unsigned bits = 0;
    for (unsigned bit = 0; bit < count; ++bit) bits |= static_cast<unsigned>(mbedtls_mpi_get_bit(&number.value, bit)) << bit;
    return bits;
}

int Jacobi(const Mpi& numerator, const Mpi& denominator) {
    Mpi a;
    Mpi n;
    Check(mbedtls_mpi_mod_mpi(&a.value, &numerator.value, &denominator.value), "BN_mod_sqrt");
    Check(mbedtls_mpi_copy(&n.value, &denominator.value), "BN_mod_sqrt");
    int symbol = 1;
    while (!IsZero(a)) {
        const std::size_t twos = mbedtls_mpi_lsb(&a.value);
        Check(mbedtls_mpi_shift_r(&a.value, twos), "BN_mod_sqrt");
        const unsigned nMod8 = LowBits(n, 3);
        if ((twos & 1) != 0 && (nMod8 == 3 || nMod8 == 5)) symbol = -symbol;
        mbedtls_mpi_swap(&a.value, &n.value);
        if (LowBits(a, 2) == 3 && LowBits(n, 2) == 3) symbol = -symbol;
        Check(mbedtls_mpi_mod_mpi(&a.value, &a.value, &n.value), "BN_mod_sqrt");
    }
    return IsOne(n) ? symbol : 0;
}

void PowerMod(Mpi& result, const Mpi& base, const Mpi& exponent, const Mpi& modulus) {
    Check(mbedtls_mpi_exp_mod(&result.value, &base.value, &exponent.value, &modulus.value, nullptr), "BN_mod_sqrt");
}

int RandomBytes(void*, unsigned char* output, std::size_t length) {
    std::random_device device;
    for (std::size_t index = 0; index < length; ++index) output[index] = static_cast<unsigned char>(device());
    return 0;
}

EcRootResult SylowGenerator(Mpi& generator, const Mpi& p, const Mpi& q) {
    Mpi candidate;
    bool found = false;
    for (int value = 2; value < 32 && !found; ++value) {
        Check(mbedtls_mpi_lset(&candidate.value, value), "BN_mod_sqrt");
        const int symbol = Jacobi(candidate, p);
        if (symbol == 0) return EcRootResult::PIsNotPrime;
        found = symbol == -1;
    }
    if (!found) {
        for (int attempt = 0; attempt < 128 && !found; ++attempt) {
            Check(mbedtls_mpi_random(&candidate.value, 32, &p.value, RandomBytes, nullptr), "BN_mod_sqrt");
            const int symbol = Jacobi(candidate, p);
            if (symbol == 0) return EcRootResult::PIsNotPrime;
            found = symbol == -1;
        }
        if (!found) return EcRootResult::TooManyIterations;
    }
    PowerMod(generator, candidate, q, p);
    if (IsZero(generator) || IsOne(generator)) return EcRootResult::PIsNotPrime;
    return EcRootResult::Found;
}

EcRootResult TonelliShanks(Mpi& root, const Mpi& a, const Mpi& p) {
    std::size_t e = 1;
    while (mbedtls_mpi_get_bit(&p.value, e) == 0) ++e;
    Mpi q;
    Check(mbedtls_mpi_copy(&q.value, &p.value), "BN_mod_sqrt");
    Check(mbedtls_mpi_shift_r(&q.value, e), "BN_mod_sqrt");
    Mpi y;
    if (const EcRootResult result = SylowGenerator(y, p, q); result != EcRootResult::Found) return result;
    Mpi k;
    Check(mbedtls_mpi_copy(&k.value, &q.value), "BN_mod_sqrt");
    Check(mbedtls_mpi_shift_r(&k.value, 1), "BN_mod_sqrt");
    Mpi b;
    PowerMod(root, a, k, p);
    MultiplyMod(b, root, root, p);
    MultiplyMod(b, a, b, p);
    MultiplyMod(root, a, root, p);
    for (std::size_t r = e; r >= 1;) {
        if (IsOne(b)) return EcRootResult::Found;
        if (r <= 1 || IsZero(b)) return EcRootResult::PIsNotPrime;
        Mpi square;
        Check(mbedtls_mpi_copy(&square.value, &b.value), "BN_mod_sqrt");
        std::size_t m = 1;
        for (; m < r; ++m) {
            MultiplyMod(square, square, square, p);
            if (IsOne(square)) break;
        }
        if (m >= r) return EcRootResult::PIsNotPrime;
        Mpi exponent;
        Check(mbedtls_mpi_lset(&exponent.value, 0), "BN_mod_sqrt");
        Check(mbedtls_mpi_set_bit(&exponent.value, r - m - 1, 1), "BN_mod_sqrt");
        Mpi t;
        PowerMod(t, y, exponent, p);
        MultiplyMod(root, root, t, p);
        MultiplyMod(y, t, t, p);
        MultiplyMod(b, b, y, p);
        r = m;
    }
    return EcRootResult::NotASquare;
}

EcRootResult SquareRoot(Mpi& root, const Mpi& radicand, const Mpi& p) {
    if (!IsOdd(p) || IsOne(p)) return EcRootResult::PIsNotPrime;
    if (IsZero(radicand) || IsOne(radicand)) {
        Check(mbedtls_mpi_copy(&root.value, &radicand.value), "BN_mod_sqrt");
        return EcRootResult::Found;
    }
    if (Jacobi(radicand, p) <= 0) return EcRootResult::NotASquare;
    const unsigned low = LowBits(p, 3);
    if ((low & 3) == 3) {
        Mpi exponent;
        Check(mbedtls_mpi_add_int(&exponent.value, &p.value, 1), "BN_mod_sqrt");
        Check(mbedtls_mpi_shift_r(&exponent.value, 2), "BN_mod_sqrt");
        PowerMod(root, radicand, exponent, p);
    } else if (low == 5) {
        Mpi exponent;
        Check(mbedtls_mpi_copy(&exponent.value, &p.value), "BN_mod_sqrt");
        Check(mbedtls_mpi_shift_r(&exponent.value, 3), "BN_mod_sqrt");
        Mpi doubled;
        Check(mbedtls_mpi_copy(&doubled.value, &radicand.value), "BN_mod_sqrt");
        Check(mbedtls_mpi_shift_l(&doubled.value, 1), "BN_mod_sqrt");
        Check(mbedtls_mpi_mod_mpi(&doubled.value, &doubled.value, &p.value), "BN_mod_sqrt");
        Mpi b;
        PowerMod(b, doubled, exponent, p);
        Mpi i;
        MultiplyMod(i, b, b, p);
        MultiplyMod(i, doubled, i, p);
        Check(mbedtls_mpi_sub_int(&i.value, &i.value, 1), "BN_mod_sqrt");
        MultiplyMod(root, radicand, b, p);
        MultiplyMod(root, root, i, p);
    } else if (const EcRootResult result = TonelliShanks(root, radicand, p); result != EcRootResult::Found) {
        return result;
    }
    Mpi twice;
    Check(mbedtls_mpi_copy(&twice.value, &root.value), "BN_mod_sqrt");
    Check(mbedtls_mpi_shift_l(&twice.value, 1), "BN_mod_sqrt");
    if (mbedtls_mpi_cmp_abs(&twice.value, &p.value) > 0) Check(mbedtls_mpi_sub_abs(&root.value, &p.value, &root.value), "BN_mod_sqrt");
    Mpi square;
    MultiplyMod(square, root, root, p);
    return mbedtls_mpi_cmp_mpi(&square.value, &radicand.value) == 0 ? EcRootResult::Found : EcRootResult::NotASquare;
}

int ModSqrt(mbedtls_mpi* y, const mbedtls_mpi* a, const mbedtls_mpi* p) {
    if (mbedtls_mpi_cmp_int(a, 0) == 0) {
        Check(mbedtls_mpi_lset(y, 0), __func__);
        return 1;
    }
    Mpi q;
    Mpi halfQ;
    Mpi z;
    Mpi m;
    Mpi c;
    Mpi t;
    Mpi r;
    int e = 0;
    Check(mbedtls_mpi_sub_int(&q.value, p, 1), __func__);
    Check(mbedtls_mpi_copy(&halfQ.value, &q.value), __func__);
    Check(mbedtls_mpi_shift_r(&halfQ.value, 1), __func__);
    Check(mbedtls_mpi_copy(&m.value, &q.value), __func__);
    while (mbedtls_mpi_get_bit(&m.value, 0) == 0) {
        Check(mbedtls_mpi_shift_r(&m.value, 1), __func__);
        ++e;
    }
    if (e == 0) {
        return 0;
    }
    Check(mbedtls_mpi_lset(&z.value, 2), __func__);
    while (true) {
        Mpi legendre;
        Check(mbedtls_mpi_exp_mod(&legendre.value, &z.value, &halfQ.value, p, nullptr), __func__);
        if (mbedtls_mpi_cmp_mpi(&legendre.value, &q.value) == 0) {
            break;
        }
        Check(mbedtls_mpi_add_int(&z.value, &z.value, 1), __func__);
    }
    Check(mbedtls_mpi_exp_mod(&c.value, &z.value, &m.value, p, nullptr), __func__);
    Mpi exp;
    Check(mbedtls_mpi_add_int(&exp.value, &m.value, 1), __func__);
    Check(mbedtls_mpi_shift_r(&exp.value, 1), __func__);
    Check(mbedtls_mpi_exp_mod(&r.value, a, &exp.value, p, nullptr), __func__);
    Check(mbedtls_mpi_exp_mod(&t.value, a, &m.value, p, nullptr), __func__);
    while (mbedtls_mpi_cmp_int(&t.value, 1) != 0) {
        Mpi t2i;
        Check(mbedtls_mpi_copy(&t2i.value, &t.value), __func__);
        int i = 0;
        for (; i < e; ++i) {
            if (mbedtls_mpi_cmp_int(&t2i.value, 1) == 0) {
                break;
            }
            Check(mbedtls_mpi_mul_mpi(&t2i.value, &t2i.value, &t2i.value), __func__);
            Check(mbedtls_mpi_mod_mpi(&t2i.value, &t2i.value, p), __func__);
        }
        if (i == e) {
            return 0;
        }
        Mpi b;
        Check(mbedtls_mpi_copy(&b.value, &c.value), __func__);
        for (int j = 0; j < e - i - 1; ++j) {
            Check(mbedtls_mpi_mul_mpi(&b.value, &b.value, &b.value), __func__);
            Check(mbedtls_mpi_mod_mpi(&b.value, &b.value, p), __func__);
        }
        Check(mbedtls_mpi_mul_mpi(&r.value, &r.value, &b.value), __func__);
        Check(mbedtls_mpi_mod_mpi(&r.value, &r.value, p), __func__);
        Check(mbedtls_mpi_mul_mpi(&c.value, &b.value, &b.value), __func__);
        Check(mbedtls_mpi_mod_mpi(&c.value, &c.value, p), __func__);
        Check(mbedtls_mpi_mul_mpi(&t.value, &t.value, &c.value), __func__);
        Check(mbedtls_mpi_mod_mpi(&t.value, &t.value, p), __func__);
        e = i;
    }
    Check(mbedtls_mpi_mul_mpi(&t.value, &r.value, &r.value), __func__);
    Check(mbedtls_mpi_mod_mpi(&t.value, &t.value, p), __func__);
    if (mbedtls_mpi_cmp_mpi(&t.value, a) != 0) {
        return 0;
    }
    Check(mbedtls_mpi_copy(y, &r.value), __func__);
    return 1;
}

std::size_t FieldSize(const EcGroup& group) {
    return mbedtls_mpi_size(&group.group.P);
}

std::vector<unsigned char> EncodeUncompressed(const EcGroup& group, const mbedtls_ecp_point& point) {
    std::vector<unsigned char> out(1 + 2 * FieldSize(group));
    std::size_t size = 0;
    Check(mbedtls_ecp_point_write_binary(&group.group, &point, MBEDTLS_ECP_PF_UNCOMPRESSED, &size, out.data(), out.size()), "EC point encoding");
    out.resize(size);
    return out;
}

void AppendDerLength(std::vector<unsigned char>& out, std::size_t length) {
    if (length < 128) {
        out.push_back(static_cast<unsigned char>(length));
        return;
    }
    unsigned char bytes[sizeof(length)];
    std::size_t count = 0;
    for (; length > 0; length >>= 8) bytes[count++] = static_cast<unsigned char>(length);
    out.push_back(static_cast<unsigned char>(0x80 | count));
    while (count > 0) out.push_back(bytes[--count]);
}

void AppendDerInteger(std::vector<unsigned char>& out, const mbedtls_mpi& value) {
    const std::size_t size = mbedtls_mpi_bitlen(&value) / 8 + 1;
    out.push_back(0x02);
    AppendDerLength(out, size);
    out.resize(out.size() + size);
    Check(mbedtls_mpi_write_binary(&value, out.data() + out.size() - size, size), "ECDSA signature encoding");
}

std::vector<unsigned char> EncodeSignature(const mbedtls_mpi& r, const mbedtls_mpi& s) {
    std::vector<unsigned char> integers;
    AppendDerInteger(integers, r);
    AppendDerInteger(integers, s);
    std::vector<unsigned char> out{0x30};
    AppendDerLength(out, integers.size());
    out.insert(out.end(), integers.begin(), integers.end());
    return out;
}

struct DerBytes {
    const unsigned char* data = nullptr;
    std::size_t size = 0;
};

std::vector<unsigned char> ReadGuestBytes(const void* source, std::size_t size, const char* message) {
    std::vector<unsigned char> bytes;
    std::array<unsigned char, 4096> chunk;
    const auto address = reinterpret_cast<std::uintptr_t>(source);
    for (std::size_t offset = 0; offset < size;) {
        const std::size_t step = std::min(chunk.size() - (address + offset) % chunk.size(), size - offset);
        GuestCopyInOrThrow(chunk.data(), reinterpret_cast<const void*>(address + offset), step, message);
        bytes.insert(bytes.end(), chunk.begin(), chunk.begin() + static_cast<std::ptrdiff_t>(step));
        offset += step;
    }
    return bytes;
}

constexpr const char* UnreadableSignature = "ECDSA_verify: unreadable signature";

bool ReadDerLength(const unsigned char*& cursor, const unsigned char* end, unsigned char tag, std::size_t& length) {
    if (end - cursor < 2 || cursor[0] != tag) return false;
    length = cursor[1];
    cursor += 2;
    if (length & 0x80) {
        const std::size_t count = length & 0x7f;
        if (count == 0 || count > sizeof(int) || static_cast<std::size_t>(end - cursor) < count || cursor[0] == 0) return false;
        length = 0;
        for (std::size_t i = 0; i < count; ++i) length = (length << 8) | *cursor++;
        if (length < 128) return false;
    }
    return true;
}

bool ReadDerElement(const unsigned char*& cursor, const unsigned char* end, unsigned char tag, DerBytes& content) {
    constexpr std::size_t HeaderSize = 2 + sizeof(int);
    const std::vector<unsigned char> header = ReadGuestBytes(cursor, std::min(static_cast<std::size_t>(end - cursor), HeaderSize), UnreadableSignature);
    const unsigned char* local = header.data();
    std::size_t length = 0;
    if (!ReadDerLength(local, header.data() + header.size(), tag, length)) return false;
    cursor += local - header.data();
    if (static_cast<std::size_t>(end - cursor) < length) return false;
    content = {cursor, length};
    cursor += length;
    return true;
}

bool ReadDerInteger(const unsigned char*& cursor, const unsigned char* end, DerBytes& magnitude) {
    if (!ReadDerElement(cursor, end, 0x02, magnitude) || magnitude.size == 0) return false;
    const std::vector<unsigned char> leading = ReadGuestBytes(magnitude.data, std::min(magnitude.size, std::size_t{2}), UnreadableSignature);
    if (leading[0] & 0x80) return false;
    if (leading[0] == 0) {
        if (leading.size() > 1 && !(leading[1] & 0x80)) return false;
        ++magnitude.data;
        --magnitude.size;
    }
    return true;
}

bool DecodeSignature(const unsigned char* signature, int length, DerBytes& r, DerBytes& s) {
    const unsigned char* cursor = signature;
    const unsigned char* const end = signature + length;
    DerBytes sequence;
    if (!ReadDerElement(cursor, end, 0x30, sequence) || cursor != end) return false;
    const unsigned char* const sequenceEnd = sequence.data + sequence.size;
    return ReadDerInteger(sequence.data, sequenceEnd, r) && ReadDerInteger(sequence.data, sequenceEnd, s) && sequence.data == sequenceEnd;
}

bool ReadInRange(const DerBytes& magnitude, const mbedtls_mpi& order, mbedtls_mpi& out) {
    if (magnitude.size > mbedtls_mpi_size(&order)) return false;
    const std::vector<unsigned char> bytes = ReadGuestBytes(magnitude.data, magnitude.size, UnreadableSignature);
    Check(mbedtls_mpi_read_binary(&out, bytes.data(), bytes.size()), "ECDSA_verify");
    return mbedtls_mpi_cmp_int(&out, 0) > 0 && mbedtls_mpi_cmp_mpi(&out, &order) < 0;
}

void DigestToInteger(const EcGroup& group, const unsigned char* digest, int length, mbedtls_mpi& out) {
    const std::size_t bits = group.group.nbits;
    std::size_t used = static_cast<std::size_t>(length);
    if (8 * used > bits) used = (bits + 7) / 8;
    const std::vector<unsigned char> bytes = ReadGuestBytes(digest, used, "ECDSA_verify: unreadable digest");
    Check(mbedtls_mpi_read_binary(&out, bytes.data(), bytes.size()), "ECDSA_verify");
    if (8 * used > bits) Check(mbedtls_mpi_shift_r(&out, 8 * used - bits), "ECDSA_verify");
}

void RequireUsablePublicKey(const EcGroup& group, const EcPoint& point, const char* what) {
    if (AtInfinity(point.point) || mbedtls_ecp_check_pubkey(&group.group, &point.point) != 0) NotImplemented_nid_no_patch(what);
}

bool ReadMagnitude(const Bignum* scalar, mbedtls_mpi& out, const char* message, const char* what) {
    static_assert(std::endian::native == std::endian::little);
    Bignum number{};
    GuestCopyInOrThrow(&number, scalar, sizeof(number), message);
    const std::size_t size = number.top > 0 ? static_cast<std::size_t>(number.top) * sizeof(*number.d) : 0;
    if (size > std::size_t{MBEDTLS_MPI_MAX_LIMBS} * sizeof(mbedtls_mpi_uint)) Check(MBEDTLS_ERR_MPI_ALLOC_FAILED, what);
    std::vector<unsigned char> bytes = ReadGuestBytes(number.d, size, message);
    const int result = bytes.empty() ? mbedtls_mpi_lset(&out, 0) : mbedtls_mpi_read_binary_le(&out, bytes.data(), bytes.size());
    if (!bytes.empty()) mbedtls_platform_zeroize(bytes.data(), bytes.size());
    Check(result, what);
    return number.neg != 0;
}

void ReadScalar(const Bignum* scalar, const mbedtls_mpi& order, mbedtls_mpi& out) {
    const bool negative = ReadMagnitude(scalar, out, "EC_POINT_mul: unreadable scalar", "EC_POINT_mul");
    Check(mbedtls_mpi_mod_mpi(&out, &out, &order), "EC_POINT_mul");
    if (negative && mbedtls_mpi_cmp_int(&out, 0) != 0) Check(mbedtls_mpi_sub_mpi(&out, &order, &out), "EC_POINT_mul");
}

}

EcRootResult EcModSqrt_nid_no_patch(mbedtls_mpi& root, const mbedtls_mpi& radicand, const mbedtls_mpi& p) {
    Mpi result;
    Mpi value;
    Mpi modulus;
    Check(mbedtls_mpi_copy(&value.value, &radicand), "BN_mod_sqrt");
    Check(mbedtls_mpi_copy(&modulus.value, &p), "BN_mod_sqrt");
    const EcRootResult found = SquareRoot(result, value, modulus);
    if (found == EcRootResult::Found) Check(mbedtls_mpi_copy(&root, &result.value), "BN_mod_sqrt");
    return found;
}

extern "C" {

EcGroup* LibreSslEcGroupNewByCurveName_nid_no_patch(int nid) {
    return NewGroup(nid).release();
}

EcGroup* APS5_VABI EC_GROUP_new_by_curve_name_nid_postfix(int nid) {
    return LibreSslEcGroupNewByCurveName_nid_no_patch(nid);
}

void APS5_VABI EC_GROUP_free_nid_postfix(EcGroup* group) {
    delete group;
}

int APS5_VABI EC_GROUP_get_degree_nid_postfix(const EcGroup* group) {
    if (group == nullptr) APS5_INVALID_ARG_EX;
    return static_cast<int>(group->group.pbits);
}

EcPoint* APS5_VABI EC_POINT_new_nid_postfix(const EcGroup* group) {
    if (group == nullptr) return nullptr;
    return new EcPoint(group->curve);
}

void APS5_VABI EC_POINT_free_nid_postfix(EcPoint* point) {
    delete point;
}

std::size_t APS5_VABI EC_POINT_point2oct_nid_postfix(const EcGroup* group, const EcPoint* point, int form, unsigned char* buffer, std::size_t length, void*) {
    if (group == nullptr || point == nullptr) APS5_INVALID_ARG_EX;
    RequireSameCurve(*group, point->curve, "EC_POINT_point2oct: a point of another curve");
    if (form != PointConversionCompressed && form != PointConversionUncompressed && form != PointConversionHybrid) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcInvalidForm, __FILE__, __LINE__);
        return 0;
    }
    const mbedtls_ecp_point& value = point->point;
    if (AtInfinity(value)) {
        if (buffer != nullptr) {
            if (length < 1) {
                LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcBufferTooSmall, __FILE__, __LINE__);
                return 0;
            }
            const unsigned char infinity = 0;
            GuestCopyOutOrThrow(buffer, &infinity, sizeof(infinity), "EC_POINT_point2oct: unwritable buffer");
        }
        return 1;
    }
    const std::size_t fieldSize = FieldSize(*group);
    const std::size_t size = form == PointConversionCompressed ? 1 + fieldSize : 1 + 2 * fieldSize;
    if (buffer == nullptr) return size;
    if (length < size) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcBufferTooSmall, __FILE__, __LINE__);
        return 0;
    }
    std::vector<unsigned char> encoded = EncodeUncompressed(*group, value);
    encoded[0] = static_cast<unsigned char>(form != PointConversionUncompressed && (encoded.back() & 1) ? form + 1 : form);
    GuestCopyOutOrThrow(buffer, encoded.data(), size, "EC_POINT_point2oct: unwritable buffer");
    return size;
}

int APS5_VABI EC_POINT_oct2point_nid_postfix(const EcGroup* group, EcPoint* point, const unsigned char* source, std::size_t length, void*) {
    if (group == nullptr || point == nullptr) APS5_INVALID_ARG_EX;
    RequireSameCurve(*group, point->curve, "EC_POINT_oct2point: a point of another curve");
    if (length == 0) return RejectPoint(EcBufferTooSmall);
    if (source == nullptr) APS5_INVALID_ARG_EX;
    unsigned char first = 0;
    GuestCopyInOrThrow(&first, source, sizeof(first), "EC_POINT_oct2point: unreadable buffer");
    const int yBit = first & 1;
    const int form = first & ~1;
    if (form != 0 && form != PointConversionCompressed && form != PointConversionUncompressed && form != PointConversionHybrid) return RejectPoint(EcInvalidEncoding);
    if ((form == 0 || form == PointConversionUncompressed) && yBit) return RejectPoint(EcInvalidEncoding);
    if (form == 0) {
        if (length != 1) return RejectPoint(EcInvalidEncoding);
        Check(mbedtls_ecp_set_zero(&point->point), __func__);
        return 1;
    }
    const std::size_t fieldSize = FieldSize(*group);
    if (length != (form == PointConversionCompressed ? 1 + fieldSize : 1 + 2 * fieldSize)) return RejectPoint(EcInvalidEncoding);
    std::vector<unsigned char> encoded(length);
    GuestCopyInOrThrow(encoded.data(), source, encoded.size(), "EC_POINT_oct2point: unreadable buffer");
    encoded[0] = first;
    const mbedtls_ecp_group& curve = group->group;
    Mpi coordinate;
    Check(mbedtls_mpi_read_binary(&coordinate.value, encoded.data() + 1, fieldSize), __func__);
    if (mbedtls_mpi_cmp_mpi(&coordinate.value, &curve.P) >= 0) return RejectPoint(EcInvalidEncoding);
    if (form == PointConversionCompressed) {
        ERR_clear_error_nid_postfix();
        Point decoded;
        if (group->curve.serial == 0 && mbedtls_mpi_get_bit(&curve.P, 1) != 0) {
            Check(mbedtls_ecp_point_read_binary(&curve, &decoded.value, encoded.data(), encoded.size()), __func__);
        } else {
            Mpi rhs;
            Mpi y;
            Check(mbedtls_mpi_lset(&rhs.value, 0), __func__);
            Check(mbedtls_mpi_mul_mpi(&rhs.value, &coordinate.value, &coordinate.value), __func__);
            Check(mbedtls_mpi_mod_mpi(&rhs.value, &rhs.value, &curve.P), __func__);
            Check(mbedtls_mpi_mul_mpi(&rhs.value, &rhs.value, &coordinate.value), __func__);
            Check(mbedtls_mpi_mod_mpi(&rhs.value, &rhs.value, &curve.P), __func__);
            if (mbedtls_ecp_group_a_is_minus_3(&curve) || mbedtls_mpi_cmp_int(&curve.A, 0) != 0) {
                Mpi ax;
                if (mbedtls_ecp_group_a_is_minus_3(&curve)) {
                    Check(mbedtls_mpi_lset(&ax.value, -3), __func__);
                    Check(mbedtls_mpi_mod_mpi(&ax.value, &ax.value, &curve.P), __func__);
                } else {
                    Check(mbedtls_mpi_copy(&ax.value, &curve.A), __func__);
                }
                Check(mbedtls_mpi_mul_mpi(&ax.value, &ax.value, &coordinate.value), __func__);
                Check(mbedtls_mpi_mod_mpi(&ax.value, &ax.value, &curve.P), __func__);
                Check(mbedtls_mpi_add_mpi(&rhs.value, &rhs.value, &ax.value), __func__);
                Check(mbedtls_mpi_mod_mpi(&rhs.value, &rhs.value, &curve.P), __func__);
            }
            Check(mbedtls_mpi_add_mpi(&rhs.value, &rhs.value, &curve.B), __func__);
            Check(mbedtls_mpi_mod_mpi(&rhs.value, &rhs.value, &curve.P), __func__);
            if (group->curve.serial != 0) {
                const EcRootResult root = EcModSqrt_nid_no_patch(y.value, rhs.value, curve.P);
                if (root == EcRootResult::NotASquare) {
                    ERR_clear_error_nid_postfix();
                    LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcInvalidCompressedPoint, __FILE__, __LINE__);
                    return 0;
                }
                if (root != EcRootResult::Found) {
                    LibreSslPutError_nid_no_patch(ErrorLibraryBn, 0xfff, root == EcRootResult::PIsNotPrime ? BnPIsNotPrime : BnTooManyIterations, __FILE__, __LINE__);
                    LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, ReasonBnLibrary, __FILE__, __LINE__);
                    return 0;
                }
            } else if (ModSqrt(&y.value, &rhs.value, &curve.P) != 1) {
                return RejectPoint(EcInvalidCompressedPoint);
            }
            if (mbedtls_mpi_get_bit(&y.value, 0) != yBit) {
                Mpi p;
                Check(mbedtls_mpi_copy(&p.value, &curve.P), __func__);
                if (mbedtls_mpi_cmp_int(&y.value, 0) == 0) {
                    return RejectPoint(Jacobi(coordinate, p) == 1 ? EcInvalidCompressionBit : EcInvalidCompressedPoint);
                }
                Check(mbedtls_mpi_sub_mpi(&y.value, &curve.P, &y.value), __func__);
            }
            std::vector<unsigned char> decodedBytes(1 + 2 * fieldSize);
            decodedBytes[0] = PointConversionUncompressed;
            Check(mbedtls_mpi_write_binary(&coordinate.value, decodedBytes.data() + 1, fieldSize), __func__);
            Check(mbedtls_mpi_write_binary(&y.value, decodedBytes.data() + 1 + fieldSize, fieldSize), __func__);
            Check(mbedtls_ecp_point_read_binary(&curve, &decoded.value, decodedBytes.data(), decodedBytes.size()), __func__);
        }
        if (mbedtls_ecp_check_pubkey(&curve, &decoded.value) != 0) return RejectPoint(EcInvalidCompressedPoint);
        Check(mbedtls_ecp_copy(&point->point, &decoded.value), __func__);
        return 1;
    }
    Check(mbedtls_mpi_read_binary(&coordinate.value, encoded.data() + 1 + fieldSize, fieldSize), __func__);
    if (mbedtls_mpi_cmp_mpi(&coordinate.value, &curve.P) >= 0) return RejectPoint(EcInvalidEncoding);
    if (form == PointConversionHybrid && yBit != (encoded.back() & 1)) return RejectPoint(EcInvalidEncoding);
    encoded[0] = PointConversionUncompressed;
    Check(mbedtls_ecp_point_read_binary(&curve, &point->point, encoded.data(), encoded.size()), __func__);
    return mbedtls_ecp_check_pubkey(&curve, &point->point) == 0 ? 1 : RejectPoint(EcPointIsNotOnCurve);
}

int APS5_VABI EC_POINT_mul_nid_postfix(const EcGroup* group, EcPoint* result, const Bignum* generatorScalar, const EcPoint* point, const Bignum* pointScalar, BignumContext*) {
    if (group == nullptr || result == nullptr) APS5_INVALID_ARG_EX;
    RequireSameCurve(*group, result->curve, "EC_POINT_mul: a result point of another curve");
    EcGroup local(group->curve, group->group, group->cofactor);
    mbedtls_ecp_group& curve = local.group;
    Mpi generatorFactor;
    Mpi pointFactor;
    if (generatorScalar != nullptr) ReadScalar(generatorScalar, curve.N, generatorFactor.value);
    if (point != nullptr && pointScalar != nullptr) {
        RequireSameCurve(*group, point->curve, "EC_POINT_mul: a point of another curve");
        if (!AtInfinity(point->point)) {
            if (mbedtls_ecp_check_pubkey(&curve, &point->point) != 0) NotImplemented_nid_no_patch("EC_POINT_mul: a point off the curve");
            Mpi cardinality;
            Check(mbedtls_mpi_copy(&cardinality.value, &curve.N), __func__);
            if (mbedtls_mpi_cmp_int(&local.cofactor, 1) > 0)
                Check(mbedtls_mpi_mul_mpi(&cardinality.value, &cardinality.value, &local.cofactor), __func__);
            ReadScalar(pointScalar, cardinality.value, pointFactor.value);
        }
    }
    const bool withGenerator = mbedtls_mpi_cmp_int(&generatorFactor.value, 0) != 0;
    const bool withPoint = mbedtls_mpi_cmp_int(&pointFactor.value, 0) != 0;
    Point sum;
    if (withGenerator && withPoint) {
        Check(GroupMulAdd(&curve, &sum.value, &generatorFactor.value, &curve.G, &pointFactor.value, &point->point, &local.cofactor), __func__);
    } else if (withGenerator) {
        Check(GroupMul(&curve, &sum.value, &generatorFactor.value, &curve.G, HostRandom, nullptr), __func__);
    } else if (withPoint) {
        Check(GroupMul(&curve, &sum.value, &pointFactor.value, &point->point, HostRandom, nullptr, &local.cofactor), __func__);
    }
    Check(mbedtls_ecp_copy(&result->point, &sum.value), __func__);
    return 1;
}

EcKey* APS5_VABI EC_KEY_new_nid_postfix(void) {
    return new EcKey;
}

EcKey* LibreSslEcKeyNewByCurveName_nid_no_patch(int nid) {
    std::unique_ptr<EcGroup> group = NewGroup(nid);
    if (!group) return nullptr;
    EcKey* key = new EcKey;
    key->group = group.release();
    return key;
}

EcKey* APS5_VABI EC_KEY_new_by_curve_name_nid_postfix(int nid) {
    return LibreSslEcKeyNewByCurveName_nid_no_patch(nid);
}

void APS5_VABI EC_KEY_free_nid_postfix(EcKey* key) {
    static_assert(std::atomic_ref<std::int32_t>::required_alignment <= alignof(std::int32_t));
    if (!key || std::atomic_ref<std::int32_t>(key->references).fetch_sub(1) > 1) return;
    delete key;
}

const EcGroup* APS5_VABI EC_KEY_get0_group_nid_postfix(const EcKey* key) {
    if (key == nullptr) APS5_INVALID_ARG_EX;
    return key->group;
}

const Bignum* APS5_VABI EC_KEY_get0_private_key_nid_postfix(const EcKey* key) {
    if (key == nullptr) APS5_INVALID_ARG_EX;
    if (key->privateKey == nullptr) return nullptr;
    EcPrivateKey& privateKey = *key->privateKey;
    const std::lock_guard lock(privateKey.mutex);
    if (privateKey.guestValue == nullptr) {
        Bignum* guestValue = BN_new_nid_postfix();
        if (guestValue == nullptr) return nullptr;
        privateKey.guestValue = guestValue;
        try {
            RefreshCachedPrivateKey(privateKey, __func__);
        } catch (...) {
            privateKey.guestValue = nullptr;
            ClearCachedPrivateKey(guestValue);
            throw;
        }
    } else if (!privateKey.guestValueValid) {
        RefreshCachedPrivateKey(privateKey, __func__);
    }
    return privateKey.guestValue;
}

int APS5_VABI EC_KEY_set_private_key_nid_postfix(EcKey* key, const Bignum* privateKey) {
    if (key == nullptr) APS5_INVALID_ARG_EX;
    if (privateKey == nullptr) {
        delete key->privateKey;
        key->privateKey = nullptr;
        return 0;
    }
    std::unique_ptr<EcPrivateKey> replacement = key->group
        ? std::make_unique<EcPrivateKey>(key->group->curve)
        : std::make_unique<EcPrivateKey>();
    const bool negative = ReadMagnitude(privateKey, replacement->value, "EC_KEY_set_private_key: unreadable private key", __func__);
    if (negative && mbedtls_mpi_cmp_int(&replacement->value, 0) != 0)
        replacement->value.MBEDTLS_PRIVATE(s) = -1;
    delete key->privateKey;
    key->privateKey = replacement.release();
    return 1;
}

int APS5_VABI EC_KEY_set_group_nid_postfix(EcKey* key, const EcGroup* group) {
    if (key == nullptr) APS5_INVALID_ARG_EX;
    if (group) {
        if (key->publicKey) RequireSameCurve(*group, key->publicKey->curve, "EC_KEY_set_group: a curve other than the one of the key's public key");
        if (key->privateKey && key->privateKey->curve.nid != 0) RequireSameCurve(*group, key->privateKey->curve, "EC_KEY_set_group: a curve other than the one of the key's private key");
    }
    EcGroup* copy = group ? new EcGroup(group->curve, group->group, group->cofactor) : nullptr;
    if (copy) copy->asn1Flag = group->asn1Flag;
    delete key->group;
    key->group = copy;
    if (copy && key->privateKey && key->privateKey->curve.nid == 0) {
        const std::lock_guard lock(key->privateKey->mutex);
        key->privateKey->curve = copy->curve;
    }
    return copy ? 1 : 0;
}

const EcPoint* APS5_VABI EC_KEY_get0_public_key_nid_postfix(const EcKey* key) {
    if (key == nullptr) APS5_INVALID_ARG_EX;
    return key->publicKey;
}

int APS5_VABI EC_KEY_set_public_key_nid_postfix(EcKey* key, const EcPoint* point) {
    if (key == nullptr) APS5_INVALID_ARG_EX;
    if (point == nullptr || !key->group) {
        if (point != nullptr) LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, ReasonPassedNullParameter, __FILE__, __LINE__);
        delete key->publicKey;
        key->publicKey = nullptr;
        return 0;
    }
    RequireSameCurve(*key->group, point->curve, "EC_KEY_set_public_key: a point of another curve");
    auto copy = std::make_unique<EcPoint>(point->curve);
    Check(mbedtls_ecp_copy(&copy->point, &point->point), __func__);
    delete key->publicKey;
    key->publicKey = copy.release();
    return 1;
}

int APS5_VABI EC_KEY_generate_key_nid_postfix(EcKey* key) {
    if (key == nullptr || !key->group) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, ReasonPassedNullParameter, __FILE__, __LINE__);
        return 0;
    }
    EcGroup& group = *key->group;
    if (key->privateKey && key->privateKey->curve != group.curve) {
        delete key->privateKey;
        key->privateKey = nullptr;
    }
    if (key->publicKey && key->publicKey->curve != group.curve) {
        delete key->publicKey;
        key->publicKey = nullptr;
    }
    if (!key->privateKey) key->privateKey = new EcPrivateKey(group.curve);
    if (!key->publicKey) key->publicKey = new EcPoint(group.curve);
    const std::lock_guard lock(key->privateKey->mutex);
    key->privateKey->guestValueValid = false;
    Check(GroupGenerateKey(&group.group, &key->privateKey->value, &key->publicKey->point, HostRandom, nullptr), __func__);
    if (key->privateKey->guestValue != nullptr) RefreshCachedPrivateKey(*key->privateKey, __func__);
    return 1;
}

int APS5_VABI EC_KEY_check_key_nid_postfix(const EcKey* key) {
    if (key == nullptr || !key->group || !key->publicKey) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, ReasonPassedNullParameter, __FILE__, __LINE__);
        return 0;
    }
    EcGroup& group = *key->group;
    const mbedtls_ecp_point& publicKey = key->publicKey->point;
    if (AtInfinity(publicKey)) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcPointAtInfinity, __FILE__, __LINE__);
        return 0;
    }
    if (mbedtls_ecp_check_pubkey(&group.group, &publicKey) != 0) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcPointIsNotOnCurve, __FILE__, __LINE__);
        return 0;
    }
    if (key->privateKey) {
        const std::lock_guard lock(key->privateKey->mutex);
        if (mbedtls_mpi_cmp_int(&key->privateKey->value, 0) <= 0 || mbedtls_mpi_cmp_mpi(&key->privateKey->value, &group.group.N) >= 0) {
            LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcInvalidPrivateKey, __FILE__, __LINE__);
            return 0;
        }
        Point product;
        Check(GroupMul(&group.group, &product.value, &key->privateKey->value, &group.group.G, HostRandom, nullptr), __func__);
        if (mbedtls_ecp_point_cmp(&product.value, &publicKey) != 0) {
            LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcInvalidPrivateKey, __FILE__, __LINE__);
            return 0;
        }
    }
    return 1;
}

int APS5_VABI ECDSA_size_nid_postfix(const EcKey* key) {
    if (key == nullptr || !key->group) return 0;
    const int orderBytes = static_cast<int>((mbedtls_mpi_bitlen(&key->group->group.N) + 7) / 8);
    const int integerSize = 1 + DerLengthSize(orderBytes + 1) + orderBytes + 1;
    return 1 + DerLengthSize(2 * integerSize) + 2 * integerSize;
}

bool EcdsaSignNumbers_nid_no_patch(const unsigned char* digest, int digestLength, EcKey* key, mbedtls_mpi* r, mbedtls_mpi* s,
    const char* function) {
    if (!key->group || !key->privateKey) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEcdsa, 0xfff, ReasonPassedNullParameter, __FILE__, __LINE__);
        return false;
    }
    if (digestLength < 0 || (digest == nullptr && digestLength > 0)) throw std::invalid_argument(std::string(function) + ": invalid argument");
    const std::vector<unsigned char> message =
        ReadGuestBytes(digest, static_cast<std::size_t>(digestLength), (std::string(function) + ": unreadable digest").c_str());
    Check(GroupEcdsaSign(&key->group->group, r, s, &key->privateKey->value, message.data(), message.size(), HostRandom, nullptr), function);
    return true;
}

int APS5_VABI ECDSA_sign_nid_postfix(int, const unsigned char* digest, int digestLength, unsigned char* signature, unsigned int* signatureLength, EcKey* key) {
    if (key == nullptr || signatureLength == nullptr) APS5_INVALID_ARG_EX;
    Mpi r;
    Mpi s;
    if (!EcdsaSignNumbers_nid_no_patch(digest, digestLength, key, &r.value, &s.value, __func__)) {
        const unsigned int empty = 0;
        if (!GuestCopyOut_nid_no_patch(signatureLength, &empty, sizeof(empty))) throw std::invalid_argument(std::string(__func__) + ": unwritable signature length");
        return 0;
    }
    const std::vector<unsigned char> encoded = EncodeSignature(r.value, s.value);
    if (signature != nullptr && !GuestCopyOut_nid_no_patch(signature, encoded.data(), encoded.size())) throw std::invalid_argument(std::string(__func__) + ": unwritable signature");
    const auto length = static_cast<unsigned int>(encoded.size());
    if (!GuestCopyOut_nid_no_patch(signatureLength, &length, sizeof(length))) throw std::invalid_argument(std::string(__func__) + ": unwritable signature length");
    return 1;
}

int APS5_VABI ECDSA_verify_nid_postfix(int, const unsigned char* digest, int digestLength, const unsigned char* signature, int signatureLength, EcKey* key) {
    if (signatureLength <= 0) return -1;
    if (signature == nullptr) APS5_INVALID_ARG_EX;
    DerBytes encodedR;
    DerBytes encodedS;
    if (!DecodeSignature(signature, signatureLength, encodedR, encodedS)) return -1;
    if (key == nullptr) APS5_INVALID_ARG_EX;
    if (!key->group || !key->publicKey) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEcdsa, 0xfff, EcdsaMissingParameters, __FILE__, __LINE__);
        return -1;
    }
    EcGroup& group = *key->group;
    const mbedtls_mpi& order = group.group.N;
    Mpi r;
    Mpi s;
    if (!ReadInRange(encodedR, order, r.value) || !ReadInRange(encodedS, order, s.value)) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEcdsa, 0xfff, EcdsaBadSignature, __FILE__, __LINE__);
        return 0;
    }
    if (digestLength < 0 || (digest == nullptr && digestLength > 0)) APS5_INVALID_ARG_EX;
    RequireUsablePublicKey(group, *key->publicKey, "ECDSA_verify: a public key at infinity or off the curve");
    Mpi inverse;
    Mpi message;
    Mpi u1;
    Mpi u2;
    if (mbedtls_mpi_inv_mod(&inverse.value, &s.value, &order) != 0) {
        LibreSslPutError_nid_no_patch(ErrorLibraryBn, 0xfff, BnNoInverse, __FILE__, __LINE__);
        LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, ReasonBnLibrary, __FILE__, __LINE__);
        return -1;
    }
    DigestToInteger(group, digest, digestLength, message.value);
    Check(mbedtls_mpi_mul_mpi(&u1.value, &message.value, &inverse.value), __func__);
    Check(mbedtls_mpi_mod_mpi(&u1.value, &u1.value, &order), __func__);
    Check(mbedtls_mpi_mul_mpi(&u2.value, &r.value, &inverse.value), __func__);
    Check(mbedtls_mpi_mod_mpi(&u2.value, &u2.value, &order), __func__);
    Point sum;
    Check(GroupMulAdd(&group.group, &sum.value, &u1.value, &group.group.G, &u2.value, &key->publicKey->point, &group.cofactor), __func__);
    if (AtInfinity(sum.value)) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcPointAtInfinity, __FILE__, __LINE__);
        LibreSslPutError_nid_no_patch(ErrorLibraryEcdsa, 0xfff, ReasonEcLibrary, __FILE__, __LINE__);
        return -1;
    }
    const std::vector<unsigned char> encoded = EncodeUncompressed(group, sum.value);
    Check(mbedtls_mpi_read_binary(&u1.value, encoded.data() + 1, FieldSize(group)), __func__);
    Check(mbedtls_mpi_mod_mpi(&u1.value, &u1.value, &order), __func__);
    return mbedtls_mpi_cmp_mpi(&u1.value, &r.value) == 0 ? 1 : 0;
}

int APS5_VABI ECDH_compute_key_nid_postfix(void* out, std::size_t outLength, const EcPoint* publicKey, EcKey* key, void* (APS5_VABI* kdf)(const void*, std::size_t, void*, std::size_t*)) {
    if (key == nullptr) APS5_INVALID_ARG_EX;
    if (outLength > INT_MAX) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEcdh, 0xfff, ReasonMallocFailure, __FILE__, __LINE__);
        return -1;
    }
    if (!key->privateKey) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEcdh, 0xfff, EcdhNoPrivateValue, __FILE__, __LINE__);
        return -1;
    }
    if (!key->group) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, ReasonPassedNullParameter, __FILE__, __LINE__);
        LibreSslPutError_nid_no_patch(ErrorLibraryEcdh, 0xfff, ReasonMallocFailure, __FILE__, __LINE__);
        return -1;
    }
    EcGroup& group = *key->group;
    if (publicKey == nullptr || AtInfinity(publicKey->point)) {
        if (publicKey == nullptr || publicKey->curve == group.curve) {
            LibreSslPutError_nid_no_patch(ErrorLibraryEc, 0xfff, EcPointAtInfinity, __FILE__, __LINE__);
            LibreSslPutError_nid_no_patch(ErrorLibraryEcdh, 0xfff, EcdhPointArithmeticFailure, __FILE__, __LINE__);
        }
        return -1;
    }
    RequireSameCurve(group, publicKey->curve, "ECDH_compute_key: a public key of another curve");
    RequireUsablePublicKey(group, *publicKey, "ECDH_compute_key: a public key off the curve");
    Mpi shared;
    Check(GroupComputeShared(&group.group, &shared.value, &publicKey->point, &key->privateKey->value, HostRandom, nullptr, &group.cofactor), __func__);
    const std::size_t size = FieldSize(group);
    if (kdf == nullptr && outLength < size) {
        LibreSslPutError_nid_no_patch(ErrorLibraryEcdh, 0xfff, EcdhKeyTruncation, __FILE__, __LINE__);
        return -1;
    }
    std::vector<unsigned char> secret(size);
    Check(mbedtls_mpi_write_binary(&shared.value, secret.data(), size), __func__);
    if (kdf != nullptr) {
        if (kdf(secret.data(), size, out, &outLength) == nullptr) {
            LibreSslPutError_nid_no_patch(ErrorLibraryEcdh, 0xfff, EcdhKdfFailed, __FILE__, __LINE__);
            return -1;
        }
        return static_cast<int>(outLength);
    }
    if (out == nullptr) APS5_INVALID_ARG_EX;
    const std::array<unsigned char, 4096> zeros{};
    for (std::size_t offset = size; offset < outLength;) {
        const std::size_t step = std::min(zeros.size(), outLength - offset);
        GuestCopyOutOrThrow(static_cast<unsigned char*>(out) + offset, zeros.data(), step, "ECDH_compute_key: unwritable output buffer");
        offset += step;
    }
    GuestCopyOutOrThrow(out, secret.data(), size, "ECDH_compute_key: unwritable output buffer");
    return static_cast<int>(size);
}

}
