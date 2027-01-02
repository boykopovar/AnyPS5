/* Derived from LibreSSL 2.5.4 (openbsd 2e2c612066aa993717528a0249c15c51128d61cb): src/lib/libcrypto/x509/x509_lu.c (v 1.23);
 * src/lib/libcrypto/x509/x509_vpm.c (v 1.15); src/lib/libcrypto/x509/by_file.c (v 1.21); src/lib/libcrypto/x509/x509_cmp.c (v 1.27);
 * src/lib/libcrypto/stack/stack.c (v 1.19); src/lib/libcrypto/objects/obj_dat.c (v 1.39) */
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
#include "prx/libSceLibreSsl/libSceLibreSsl.hpp"
#include "prx/libSceLibreSsl/include/Error.hpp"
#include "prx/libSceLibreSsl/include/SslInternal.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libc/include/GuestArena.hpp"
#include "StoreLoad.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <stdexcept>
#include <string>
#include <type_traits>

static_assert(sizeof(LibreSslX509VerifyParamId) == 56);
static_assert(offsetof(LibreSslX509VerifyParamId, hostFlags) == 8);
static_assert(offsetof(LibreSslX509VerifyParamId, peerName) == 16);
static_assert(offsetof(LibreSslX509VerifyParamId, ip) == 40);
static_assert(sizeof(LibreSslX509VerifyParam) == 64);
static_assert(offsetof(LibreSslX509VerifyParam, flags) == 24);
static_assert(offsetof(LibreSslX509VerifyParam, purpose) == 32);
static_assert(offsetof(LibreSslX509VerifyParam, depth) == 40);
static_assert(offsetof(LibreSslX509VerifyParam, policies) == 48);
static_assert(offsetof(LibreSslX509VerifyParam, id) == 56);
static_assert(sizeof(LibreSslX509Store) == 136);
static_assert(offsetof(LibreSslX509Store, objects) == 8);
static_assert(offsetof(LibreSslX509Store, lookupMethods) == 16);
static_assert(offsetof(LibreSslX509Store, param) == 24);
static_assert(offsetof(LibreSslX509Store, callbacks) == 32);
static_assert(offsetof(LibreSslX509Store, exData) == 120);
static_assert(offsetof(LibreSslX509Store, references) == 128);
static_assert(sizeof(LibreSslX509LookupMethod) == 80);
static_assert(offsetof(LibreSslX509LookupMethod, shutdown) == 32);
static_assert(offsetof(LibreSslX509LookupMethod, ctrl) == 40);
static_assert(sizeof(LibreSslX509Lookup) == 32);
static_assert(offsetof(LibreSslX509Lookup, method) == 8);
static_assert(offsetof(LibreSslX509Lookup, methodData) == 16);
static_assert(offsetof(LibreSslX509Lookup, storeContext) == 24);

namespace {

constexpr int MinimumNodes = 4;
constexpr int X509Library = 11;
constexpr int AnyFunction = 0xfff;
constexpr int MallocFailure = 65;
constexpr int CertAlreadyInHashTable = 101;
constexpr std::uint64_t PolicyCheck = 0x80;
constexpr std::uint64_t PolicyMask = 0x80 | 0x100 | 0x200 | 0x400;

using Compare = int (APS5_VABI*)(const void*, const void*);

static_assert(sizeof(LibreSslX509Object) == 16);
static_assert(offsetof(LibreSslX509Object, data) == 8);

struct Stack {
    std::int32_t num;
    char** data;
    std::int32_t sorted;
    std::int32_t numAlloc;
    Compare comp;
};

static_assert(sizeof(Stack) == 32);
static_assert(offsetof(Stack, data) == 8);
static_assert(offsetof(Stack, numAlloc) == 20);
static_assert(offsetof(Stack, comp) == 24);

char** Elements(const Stack* stack, const char* function);
void Sort(Stack* stack, const char* function);

const LibreSslX509* ObjectCertificate(const LibreSslX509Object* object, const char* function) {
    if (!object) throw std::invalid_argument(std::string(function) + ": null store object");
    const auto* certificate = static_cast<const LibreSslX509*>(object->data);
    if (!certificate) throw std::invalid_argument(std::string(function) + ": null object certificate");
    return certificate;
}

const LibreSslX509CertInfo& ObjectCertificateInfo(const LibreSslX509Object* object, const char* function) {
    const auto* info = static_cast<const LibreSslX509CertInfo*>(ObjectCertificate(object, function)->certificateInfo);
    if (!info) throw std::invalid_argument(std::string(function) + ": null object certificate info");
    return *info;
}

const LibreSslX509Crl& ObjectCrl(const LibreSslX509Object* object, const char* function) {
    if (!object) throw std::invalid_argument(std::string(function) + ": null store object");
    const auto* crl = static_cast<const LibreSslX509Crl*>(object->data);
    if (!crl) throw std::invalid_argument(std::string(function) + ": null object CRL");
    return *crl;
}

const LibreSslX509Name& ObjectName(const LibreSslX509Object* object, const char* function) {
    const bool revocationList = object->type == LibreSslX509LookupCrl;
    const char* role = revocationList ? "issuer" : "subject";
    const LibreSslX509Name* name = nullptr;
    if (revocationList) {
        const auto* info = ObjectCrl(object, function).crl;
        if (!info) throw std::invalid_argument(std::string(function) + ": null object CRL info");
        name = static_cast<const LibreSslX509Name*>(info->issuer);
    } else {
        name = static_cast<const LibreSslX509Name*>(ObjectCertificateInfo(object, function).subject);
    }
    if (!name) throw std::invalid_argument(std::string(function) + ": null object " + role + " name");
    if (name->canonEnclen < 0)
        throw std::invalid_argument(std::string(function) + ": negative canonical encoding length");
    if (!name->canonEnc && name->canonEnclen != 0)
        throw std::invalid_argument(std::string(function) + ": " + role + " name without a canonical encoding");
    return *name;
}

int CompareObjectsImpl(const LibreSslX509Object* first, const LibreSslX509Object* second, const char* function) {
    if (first->type != second->type) return first->type < second->type ? -1 : 1;
    if (first->type != LibreSslX509LookupX509 && first->type != LibreSslX509LookupCrl)
        throw std::invalid_argument(std::string(function) + ": unsupported object type");
    const auto& firstSubject = ObjectName(first, function);
    const auto& secondSubject = ObjectName(second, function);
    if (firstSubject.canonEnclen != secondSubject.canonEnclen)
        return firstSubject.canonEnclen < secondSubject.canonEnclen ? -1 : 1;
    if (firstSubject.canonEnclen == 0) return 0;
    return std::memcmp(firstSubject.canonEnc, secondSubject.canonEnc, static_cast<std::size_t>(firstSubject.canonEnclen));
}

bool SameCertificate(const LibreSslX509Object* first, const LibreSslX509Object* second, const char* function) {
    const auto& firstEncoding = ObjectCertificateInfo(first, function).enc;
    const auto& secondEncoding = ObjectCertificateInfo(second, function).enc;
    if (firstEncoding.modified != 0 || secondEncoding.modified != 0)
        throw std::invalid_argument(std::string(function) + ": modified certificate info");
    if (firstEncoding.len < 0) throw std::invalid_argument(std::string(function) + ": negative certificate info length");
    if (firstEncoding.len != secondEncoding.len) return false;
    if (firstEncoding.len == 0) return true;
    if (!firstEncoding.enc || !secondEncoding.enc)
        throw std::invalid_argument(std::string(function) + ": certificate info without an encoding");
    return std::memcmp(firstEncoding.enc, secondEncoding.enc, static_cast<std::size_t>(firstEncoding.len)) == 0;
}

int APS5_VABI CompareObjects(const void* first, const void* second) {
    return CompareObjectsImpl(*static_cast<const LibreSslX509Object* const*>(first),
        *static_cast<const LibreSslX509Object* const*>(second), "X509_STORE object comparison");
}

bool SameObject(const LibreSslX509Object* first, const LibreSslX509Object* second, const char* function) {
    if (first->type == LibreSslX509LookupCrl) {
        return std::memcmp(ObjectCrl(first, function).sha1Hash, ObjectCrl(second, function).sha1Hash,
            sizeof(LibreSslX509Crl::sha1Hash)) == 0;
    }
    return SameCertificate(first, second, function);
}

void Sort(Stack* stack, const char* function) {
    if (stack->sorted) return;
    if (stack->num > 0) {
        char** const elements = Elements(stack, function);
        const Compare compare = stack->comp;
        std::stable_sort(elements, elements + stack->num,
            [compare](char* const& left, char* const& right) { return compare(&left, &right) < 0; });
    }
    stack->sorted = 1;
}

bool FindObject(Stack* stack, const LibreSslX509Object* object) {
    if (!stack || stack->num <= 0) return false;
    if (stack->comp) {
        Sort(stack, __func__);
        char** const elements = Elements(stack, __func__);
        int low = 0;
        int high = stack->num;
        int index = 0;
        int result = 0;
        while (low < high) {
            index = (low + high) / 2;
            const auto* element = reinterpret_cast<const LibreSslX509Object*>(elements[index]);
            result = CompareObjectsImpl(element, object, __func__);
            if (result > 0) high = index;
            else if (result < 0) low = index + 1;
            else break;
        }
        if (result != 0) return false;
        while (index > 0 && CompareObjectsImpl(reinterpret_cast<const LibreSslX509Object*>(elements[index - 1]), object, __func__) == 0)
            --index;
        for (; index < stack->num; ++index) {
            const auto* element = reinterpret_cast<const LibreSslX509Object*>(elements[index]);
            if (CompareObjectsImpl(element, object, __func__) != 0) break;
            if (SameObject(element, object, __func__)) return true;
        }
        return false;
    }
    char** const elements = Elements(stack, __func__);
    for (int index = 0; index < stack->num; ++index) {
        const auto* element = reinterpret_cast<const LibreSslX509Object*>(elements[index]);
        if (CompareObjectsImpl(element, object, __func__) != 0) continue;
        if (SameObject(element, object, __func__)) return true;
    }
    return false;
}

int APS5_VABI LoadFile(LibreSslX509Lookup* lookup, int command, const char* argument, std::int64_t type, char** result) {
    return LibreSsl::ByFileCtrl_nid_no_patch(lookup, command, argument, type, result);
}

LibreSslX509LookupMethod fileLookup{"Load file into cache", nullptr, nullptr, nullptr, nullptr,
    reinterpret_cast<void*>(LoadFile), nullptr, nullptr, nullptr, nullptr};

Stack* NewStack(Compare compare) {
    auto* stack = static_cast<Stack*>(malloc_nid_postfix(sizeof(Stack)));
    if (!stack) return nullptr;
    stack->data = static_cast<char**>(malloc_nid_postfix(sizeof(char*) * MinimumNodes));
    if (!stack->data) {
        free_nid_postfix(stack);
        return nullptr;
    }
    std::fill_n(stack->data, MinimumNodes, nullptr);
    stack->comp = compare;
    stack->numAlloc = MinimumNodes;
    stack->num = 0;
    stack->sorted = 0;
    return stack;
}

void FreeStack(Stack* stack) {
    if (!stack) return;
    free_nid_postfix(stack->data);
    free_nid_postfix(stack);
}

char** Elements(const Stack* stack, const char* function) {
    if (!stack->data) throw std::invalid_argument(std::string(function) + ": null element array");
    return stack->data;
}

bool Push(Stack* stack, void* element, const char* function) {
    if (!stack) return false;
    if (stack->numAlloc <= 0 || stack->num < 0) throw std::invalid_argument(std::string(function) + ": invalid stack size");
    if (stack->numAlloc <= stack->num + 1) {
        auto* grown = static_cast<char**>(realloc_nid_postfix(stack->data, static_cast<std::size_t>(stack->numAlloc) * 2 * sizeof(char*)));
        if (!grown) return false;
        stack->data = grown;
        stack->numAlloc *= 2;
    }
    stack->data[stack->num] = static_cast<char*>(element);
    ++stack->num;
    stack->sorted = 0;
    return true;
}

void FreeObject(LibreSslX509Object* object, void (APS5_VABI* releaseCertificate)(LibreSslX509*)) {
    if (object->type == LibreSslX509LookupX509) releaseCertificate(static_cast<LibreSslX509*>(object->data));
    else if (object->type == LibreSslX509LookupCrl) NotImplemented_nid_no_patch("X509_STORE_free: stored CRLs");
    free_nid_postfix(object);
}

using LookupCallback = int (APS5_VABI*)(LibreSslX509Lookup*);
using LookupFree = void (APS5_VABI*)(LibreSslX509Lookup*);

void FreeLookup(LibreSslX509Lookup* lookup, bool shutdown, const char* function) {
    if (!lookup) {
        if (shutdown) GuestFault_nid_no_patch(function);
        return;
    }
    const auto* method = lookup->method;
    if (shutdown && method && method->shutdown) reinterpret_cast<LookupCallback>(method->shutdown)(lookup);
    if (method && method->free) reinterpret_cast<LookupFree>(method->free)(lookup);
    free_nid_postfix(lookup);
}

bool HoldsElements(const Stack* stack, const char* function) {
    if (!stack || stack->num <= 0) return false;
    char** const elements = Elements(stack, function);
    return std::any_of(elements, elements + stack->num, [](const char* element) { return element != nullptr; });
}

void FreeStrings(Stack* stack, const char* function) {
    if (!stack) return;
    if (stack->num > 0) {
        char** const elements = Elements(stack, function);
        std::for_each(elements, elements + stack->num, [](char* element) { free_nid_postfix(element); });
    }
    FreeStack(stack);
}

LibreSslX509VerifyParam* NewVerifyParam() {
    auto* param = static_cast<LibreSslX509VerifyParam*>(calloc_nid_postfix(1, sizeof(LibreSslX509VerifyParam)));
    if (!param) return nullptr;
    auto* id = static_cast<LibreSslX509VerifyParamId*>(calloc_nid_postfix(1, sizeof(LibreSslX509VerifyParamId)));
    if (!id) {
        free_nid_postfix(param);
        return nullptr;
    }
    param->id = id;
    param->depth = -1;
    return param;
}

void FreeVerifyParam(LibreSslX509VerifyParam* param, const char* function) {
    if (!param) return;
    auto* policies = static_cast<Stack*>(param->policies);
    if (HoldsElements(policies, function)) NotImplemented_nid_no_patch("X509_VERIFY_PARAM policy objects");
    FreeStack(policies);
    auto* id = param->id;
    if (!id) throw std::invalid_argument(std::string(function) + ": missing verify parameter identity");
    FreeStrings(static_cast<Stack*>(id->hosts), function);
    free_nid_postfix(id->peerName);
    free_nid_postfix(id->email);
    free_nid_postfix(id->ip);
    free_nid_postfix(id);
    free_nid_postfix(param);
}

void CopyGuestBytes(void* destination, const void* source, std::size_t size, const char* function) {
    const bool copied = GuestCopyIn_nid_no_patch(destination, source, size);
    if (!copied) throw std::invalid_argument(std::string(function) + ": unreadable guest memory");
}

template <typename T>
T CopyGuestRecord(const T* source, const char* function) {
    T value {};
    CopyGuestBytes(&value, source, sizeof(T), function);
    return value;
}

template <typename T>
void WriteGuestRecord(T* destination, const std::type_identity_t<T>& value, const char* function) {
    const bool copied = GuestCopyOut_nid_no_patch(destination, &value, sizeof(T));
    if (!copied) throw std::invalid_argument(std::string(function) + ": unwritable guest memory");
}

LibreSslX509Lookup* FindLookup(const Stack* guestStack, const LibreSslX509LookupMethod* method, const char* function) {
    if (!guestStack) return nullptr;
    const Stack stack = CopyGuestRecord(guestStack, function);
    if (stack.num <= 0) return nullptr;
    if (!stack.data) throw std::invalid_argument(std::string(function) + ": null element array");
    char* lookups[512];
    for (int first = 0; first < stack.num;) {
        const int count = std::min<int>(std::size(lookups), stack.num - first);
        CopyGuestBytes(lookups, stack.data + first, static_cast<std::size_t>(count) * sizeof(char*), function);
        for (int index = 0; index < count; ++index) {
            auto* lookup = reinterpret_cast<LibreSslX509Lookup*>(lookups[index]);
            if (!lookup) GuestFault_nid_no_patch(function);
            if (CopyGuestRecord(&lookup->method, function) == method) return lookup;
        }
        first += count;
    }
    return nullptr;
}

bool ReadHostName(const char* name, std::size_t length, std::string& host) {
    constexpr std::uintptr_t Page = 4096;
    const bool counted = length != 0;
    auto address = reinterpret_cast<std::uintptr_t>(name);
    char chunk[Page];
    while (!counted || host.size() < length) {
        std::size_t size = Page - address % Page;
        if (counted) size = std::min<std::size_t>(size, length - host.size());
        const bool copied = GuestCopyIn_nid_no_patch(chunk, reinterpret_cast<const void*>(address), size);
        if (!copied) throw std::invalid_argument("X509_VERIFY_PARAM_set1_host: unreadable host name");
        const auto* end = static_cast<const char*>(std::memchr(chunk, '\0', size));
        host.append(chunk, end ? static_cast<std::size_t>(end - chunk) : size);
        if (end) return !counted;
        address += size;
    }
    return true;
}

struct ErrnoGuard {
    int saved = errno;
    ~ErrnoGuard() { errno = saved; }
};

template <typename T>
void AdjustReferences(T* record, std::int32_t delta, const char* function) {
    auto* const references = reinterpret_cast<std::int32_t*>(
        reinterpret_cast<unsigned char*>(record) + offsetof(T, references));
    const ErrnoGuard savedErrno;
    const GuestArena::HostWrite write(references, sizeof(*references));
    if (!write.Open() || !GuestWritable_nid_no_patch(references, sizeof(*references)))
        throw std::invalid_argument(std::string(function) + ": unwritable guest memory");
    std::atomic_ref<std::int32_t>(*references).fetch_add(delta, std::memory_order_relaxed);
}

template <typename T>
int AddObject(LibreSslX509Store* store, int type, T* data, const char* function, bool duplicateAdded = false) {
    if (!store) GuestFault_nid_no_patch(function);
    auto* objects = static_cast<Stack*>(CopyGuestRecord(store, function).objects);
    if (!objects) throw std::invalid_argument(std::string(function) + ": null store objects");
    CopyGuestRecord(data, function);
    auto* object = static_cast<LibreSslX509Object*>(malloc_nid_postfix(sizeof(LibreSslX509Object)));
    if (!object) {
        LibreSslPutError_nid_no_patch(X509Library, AnyFunction, MallocFailure);
        return 0;
    }
    object->type = type;
    object->padding = 0;
    object->data = data;
    try {
        AdjustReferences(data, 1, function);
    } catch (...) {
        free_nid_postfix(object);
        throw;
    }
    bool stored = false;
    bool duplicate = false;
    try {
        if (FindObject(objects, object)) {
            duplicate = true;
            if (!duplicateAdded) LibreSslPutError_nid_no_patch(X509Library, AnyFunction, CertAlreadyInHashTable);
        } else if (Push(objects, object, function)) {
            stored = true;
        } else {
            LibreSslPutError_nid_no_patch(X509Library, AnyFunction, MallocFailure);
        }
    } catch (...) {
        AdjustReferences(data, -1, function);
        free_nid_postfix(object);
        throw;
    }
    if (!stored) {
        AdjustReferences(data, -1, function);
        free_nid_postfix(object);
        return duplicate && duplicateAdded ? 1 : 0;
    }
    return 1;
}

} // namespace

extern "C" {

LibreSslX509VerifyParam* LibreSslNewVerifyParam_nid_no_patch() {
    return NewVerifyParam();
}

void LibreSslFreeVerifyParam_nid_no_patch(LibreSslX509VerifyParam* param, const char* function) {
    FreeVerifyParam(param, function);
}

LibreSslX509Store* APS5_VABI X509_STORE_new_nid_postfix(void) {
    auto* store = static_cast<LibreSslX509Store*>(malloc_nid_postfix(sizeof(LibreSslX509Store)));
    if (!store) return nullptr;
    auto* objects = NewStack(CompareObjects);
    auto* lookupMethods = NewStack(nullptr);
    store->objects = objects;
    store->cache = 1;
    store->lookupMethods = lookupMethods;
    store->param = NewVerifyParam();
    if (!store->param) {
        FreeStack(lookupMethods);
        FreeStack(objects);
        free_nid_postfix(store);
        return nullptr;
    }
    std::fill(std::begin(store->callbacks), std::end(store->callbacks), nullptr);
    store->exData = nullptr;
    store->references = 1;
    return store;
}

void APS5_VABI LibreSslX509StoreFree_nid_no_patch(LibreSslX509Store* store,
    void (APS5_VABI* releaseCertificate)(LibreSslX509*)) {
    if (!store) return;
    constexpr const char* function = "X509_STORE_free_nid_postfix";
    const auto addReferences = [store](std::int32_t delta) {
        auto* const references = &store->references;
        const GuestArena::HostWrite write(references, sizeof(*references));
        if (!write.Open() || !GuestWritable_nid_no_patch(references, sizeof(*references))) GuestFault_nid_no_patch(function);
        return std::atomic_ref<std::int32_t>(*references).fetch_add(delta);
    };
    if (addReferences(-1) - 1 > 0) return;
    const LibreSslX509Store localStore = CopyGuestRecord(store, function);
    auto* objects = static_cast<Stack*>(localStore.objects);
    char** elements = nullptr;
    try {
        if (objects && objects->num > 0) {
            elements = Elements(objects, function);
            for (int index = 0; index < objects->num; ++index) {
                if (!elements[index]) continue;
                const auto object = CopyGuestRecord(reinterpret_cast<const LibreSslX509Object*>(elements[index]), function);
                if (object.type == LibreSslX509LookupCrl)
                    NotImplemented_nid_no_patch("X509_STORE_free: stored CRLs");
                if (object.type != LibreSslX509LookupX509)
                    throw std::invalid_argument(std::string(function) + ": unsupported object type");
            }
        }
    } catch (...) {
        addReferences(1);
        throw;
    }
    auto* lookupMethods = static_cast<Stack*>(localStore.lookupMethods);
    if (lookupMethods && lookupMethods->num > 0) {
        char** const lookups = Elements(lookupMethods, function);
        for (int index = 0; index < lookupMethods->num; ++index)
            FreeLookup(reinterpret_cast<LibreSslX509Lookup*>(lookups[index]), true, function);
    }
    const LibreSslX509Store afterLookups = CopyGuestRecord(store, function);
    FreeStack(lookupMethods);
    if (elements) {
        for (int index = 0; index < objects->num; ++index)
            if (elements[index]) FreeObject(reinterpret_cast<LibreSslX509Object*>(elements[index]), releaseCertificate);
    }
    FreeStack(objects);
    FreeStack(static_cast<Stack*>(afterLookups.exData));
    FreeVerifyParam(afterLookups.param, function);
    free_nid_postfix(store);
}

void APS5_VABI X509_STORE_free_nid_postfix(LibreSslX509Store* store) {
    LibreSslX509StoreFree_nid_no_patch(store, X509_free_nid_postfix);
}

int APS5_VABI X509_STORE_set_flags_nid_postfix(LibreSslX509Store* store, std::uint64_t flags) {
    auto* param = store ? CopyGuestRecord(store, __func__).param : nullptr;
    if (!param) throw std::invalid_argument("X509_STORE_set_flags requires a store and verify parameters");
    auto merged = CopyGuestRecord(&param->flags, __func__) | flags;
    if (flags & PolicyMask) merged |= PolicyCheck;
    WriteGuestRecord(&param->flags, merged, __func__);
    return 1;
}

LibreSslX509LookupMethod* APS5_VABI X509_LOOKUP_file_nid_postfix(void) {
    return &fileLookup;
}

LibreSslX509Lookup* APS5_VABI X509_STORE_add_lookup_nid_postfix(LibreSslX509Store* store, LibreSslX509LookupMethod* method) {
    if (!store) GuestFault_nid_no_patch(__func__);
    auto* lookupMethods = static_cast<Stack*>(CopyGuestRecord(store, __func__).lookupMethods);
    if (auto* existing = FindLookup(lookupMethods, method, __func__)) return existing;
    if (!method) GuestFault_nid_no_patch(__func__);
    const auto guestMethod = CopyGuestRecord(method, __func__);
    auto* lookup = static_cast<LibreSslX509Lookup*>(malloc_nid_postfix(sizeof(LibreSslX509Lookup)));
    if (!lookup) return nullptr;
    lookup->init = 0;
    lookup->skip = 0;
    lookup->method = method;
    lookup->methodData = nullptr;
    lookup->storeContext = nullptr;
    if (guestMethod.newItem && !reinterpret_cast<LookupCallback>(guestMethod.newItem)(lookup)) {
        free_nid_postfix(lookup);
        return nullptr;
    }
    lookup->storeContext = store;
    try {
        if (Push(lookupMethods, lookup, __func__)) return lookup;
    } catch (...) {
        FreeLookup(lookup, false, __func__);
        throw;
    }
    FreeLookup(lookup, false, __func__);
    return nullptr;
}

int APS5_VABI X509_VERIFY_PARAM_set1_host_nid_postfix(LibreSslX509VerifyParam* param, const char* name, std::size_t length) {
    auto* id = param ? CopyGuestRecord(param, __func__).id : nullptr;
    if (!id) throw std::invalid_argument("X509_VERIFY_PARAM_set1_host requires verify parameters");
    std::string host;
    if (name && !ReadHostName(name, length, host)) return 0;
    if (auto* previous = static_cast<Stack*>(CopyGuestRecord(&id->hosts, __func__))) {
        WriteGuestRecord(&id->hosts, nullptr, __func__);
        FreeStrings(previous, __func__);
    }
    if (host.empty()) return 1;
    char* copy = strndup_nid_postfix(host.data(), host.size());
    if (!copy) return 0;
    auto* hosts = NewStack(nullptr);
    if (!hosts) {
        free_nid_postfix(copy);
        return 0;
    }
    if (!Push(hosts, copy, __func__)) {
        free_nid_postfix(copy);
        FreeStack(hosts);
        return 0;
    }
    try {
        WriteGuestRecord(&id->hosts, static_cast<void*>(hosts), __func__);
    } catch (...) {
        FreeStrings(hosts, __func__);
        throw;
    }
    return 1;
}

int APS5_VABI X509_STORE_add_cert_nid_postfix(LibreSslX509Store* store, LibreSslX509* certificate) {
    if (!certificate) return 0;
    return AddObject(store, LibreSslX509LookupX509, certificate, __func__);
}

int APS5_VABI X509_STORE_add_crl_nid_postfix(LibreSslX509Store* store, LibreSslX509Crl* crl) {
    if (!crl) return 0;
    return AddObject(store, LibreSslX509LookupCrl, crl, __func__);
}

int LibreSslX509StoreAddCertificateStrict_nid_no_patch(LibreSslX509Store* store, LibreSslX509* certificate) {
    if (!certificate) return 0;
    return AddObject(store, LibreSslX509LookupX509, certificate, "X509_STORE_add_cert_nid_postfix");
}

int LibreSslX509StoreAddCertificate_nid_no_patch(LibreSslX509Store* store, LibreSslX509* certificate) {
    if (!certificate) return 0;
    return AddObject(store, LibreSslX509LookupX509, certificate, "X509_STORE_add_cert", true);
}

int LibreSslX509StoreAddCrl_nid_no_patch(LibreSslX509Store* store, LibreSslX509Crl* crl) {
    if (!crl) return 0;
    return AddObject(store, LibreSslX509LookupCrl, crl, "X509_STORE_add_crl", true);
}

}
