/* Derived from LibreSSL 4.0.0 (openbsd ce488b78e0bd994780569df718596b9776ff681a) src/lib/libcrypto/conf/conf_sap.c (conf_sap.c,v 1.17):
 * https://github.com/libressl/openbsd/blob/ce488b78e0bd994780569df718596b9776ff681a/src/lib/libcrypto/conf/conf_sap.c
 */
/* $OpenBSD: conf_sap.c,v 1.17 2024/08/31 09:54:31 tb Exp $ */
/* Written by Stephen Henson (steve@openssl.org) for the OpenSSL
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

#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/include/FileStream.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/Shutdown.hpp"

#include <cstddef>
#include <cstdint>
#include <mutex>

namespace {

constexpr std::uint64_t NoLoadConfig = 0x1;
constexpr std::uint64_t LoadConfig = 0x2;
constexpr std::uint64_t IgnoreMissingFile = 0x10;
constexpr std::uint64_t DefaultSection = 0x20;
constexpr int NoClose = 0;
std::once_flag configured;

int APS5_VABI PrintError(const char* text, std::size_t length, void* bio) {
    return LibreSslBioWrite_nid_no_patch(static_cast<LibreSsl::Bio*>(bio), text, static_cast<int>(length));
}

void LoadConfiguration() {
    OPENSSL_load_builtin_modules_nid_postfix();
    ERR_clear_error_nid_postfix();
    if (CONF_modules_load_file_nid_disambig1_nid_postfix(nullptr, nullptr, DefaultSection | IgnoreMissingFile) > 0) return;
    ERR_load_crypto_strings_nid_postfix();
    if (auto* bio = BIO_new_fp_nid_postfix(&_Stderr_nid_postfix, NoClose)) {
        BIO_printf_nid_postfix(bio, "Auto configuration failed\n");
        ERR_print_errors_cb_nid_postfix(PrintError, bio);
        BIO_free_nid_postfix(bio);
    }
    LibcExit_nid_no_patch(1);
}

}

extern "C" int APS5_VABI CONF_modules_load_file_nid_disambig1_nid_postfix(
    const char* filename, const char* appname, std::uint64_t flags) {
    return LibreSslConfModulesLoadFile_nid_no_patch(
        filename, appname, flags, OBJ_create_nid_disambig1_nid_postfix, OBJ_cleanup_nid_disambig1_nid_postfix);
}

extern "C" int APS5_VABI OPENSSL_init_ssl_nid_postfix(std::uint64_t options, const void*) {
    if (options & NoLoadConfig) std::call_once(configured, [] {});
    if (options & LoadConfig) std::call_once(configured, LoadConfiguration);
    return 1;
}
