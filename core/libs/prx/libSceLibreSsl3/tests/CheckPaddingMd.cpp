#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl3/include/PkeyState.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <source_location>
#include <stdexcept>
#include <unordered_map>

namespace {

std::unordered_map<void*, std::size_t> allocations;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 check_padding_md check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

void* APS5_VABI Allocate_nid_no_patch(std::size_t size) {
    void* result = std::malloc(size ? size : 1);
    Require(result != nullptr);
    Require(allocations.emplace(result, size).second);
    std::memset(result, 0xa5, size ? size : 1);
    return result;
}

void APS5_VABI Free_nid_no_patch(void* pointer) {
    if (!pointer) return;
    Require(allocations.erase(pointer) == 1);
    std::free(pointer);
}

void* APS5_VABI Calloc_nid_no_patch(std::size_t count, std::size_t size) {
    auto* result = static_cast<unsigned char*>(Allocate_nid_no_patch(count * size));
    std::memset(result, 0, count * size);
    return result;
}

void* APS5_VABI Reallocate_nid_no_patch(void*, std::size_t) { throw std::runtime_error("unexpected reallocation"); }
void* APS5_VABI Align_nid_no_patch(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign_nid_no_patch(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected realigned allocation"); }
int APS5_VABI PosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }

constexpr std::uint64_t RsaCode(std::uint64_t reason) { return 0x04fff000ULL | reason; }
constexpr std::uint64_t EvpCode(std::uint64_t reason) { return 0x06fff000ULL | reason; }

void ExpectErrors(std::initializer_list<std::uint64_t> codes, std::source_location location = std::source_location::current()) {
    for (const auto code : codes) Require(ERR_get_error_nid_postfix() == code, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

void* Pointer(const void* value) { return const_cast<void*>(value); }

LibreSsl3EvpPkey* NewNativeKey(std::int32_t keyType) {
    auto* key = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(key != nullptr);
    key->type = keyType;
    key->method = FindNativePkeyAsn1Method_nid_no_patch(keyType);
    Require(key->method != nullptr);
    key->key = RSA_new_nid_disambig1_nid_postfix();
    Require(key->key != nullptr);
    return key;
}

int GetPadding(LibreSsl3PkeyContext* context) {
    int padding = 0;
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, -1, -1, LibreSsl3PkeyControlGetRsaPadding, 0, &padding) == 1);
    return padding;
}

const LibreSsl3::DigestMethod* GetDigest(LibreSsl3PkeyContext* context) {
    const LibreSsl3::DigestMethod* digest = nullptr;
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, -1, -1, LibreSsl3PkeyControlGetMessageDigest, 0, &digest) == 1);
    return digest;
}

int SetPadding(LibreSsl3PkeyContext* context, int padding) {
    return EVP_PKEY_CTX_ctrl_nid_postfix(context, -1, -1, LibreSsl3PkeyControlRsaPadding, padding, nullptr);
}

int SetDigest(LibreSsl3PkeyContext* context, const void* digest) {
    return EVP_PKEY_CTX_ctrl_nid_postfix(context, -1, -1, LibreSsl3PkeyControlMessageDigest, 0, Pointer(digest));
}

LibreSsl3PkeyContext* NewRsaContext(LibreSsl3EvpPkey* key, bool signOrEncrypt, bool crypt) {
    auto* context = EVP_PKEY_CTX_new_nid_postfix(key, nullptr);
    Require(context != nullptr);
    if (crypt) {
        Require((signOrEncrypt ? EVP_PKEY_encrypt_init_nid_postfix(context)
                               : EVP_PKEY_decrypt_init_nid_postfix(context)) == 1);
    } else {
        Require((signOrEncrypt ? EVP_PKEY_sign_init_nid_postfix(context)
                               : EVP_PKEY_verify_init_nid_postfix(context)) == 1);
    }
    return context;
}

constexpr int AcceptedDigests[] {4, 64, 114, 117, 257, 672, 673, 674, 675, 1029, 1030, 1031, 1032, 1033, 1034};
constexpr int X931AcceptedDigests[] {64, 672, 673, 674};
constexpr int X931RejectedDigests[] {4, 114, 117, 257, 675, 1029, 1030, 1031, 1032, 1033, 1034};
constexpr int RefusedDigests[] {0, 3, 416, 999, 1026, 1028, 1035};

void TestNullDigestAndNoPadding(LibreSsl3EvpPkey* key) {
    const void* const sha256 = EVP_sha256_nid_postfix();

    for (const int padding : {LibreSsl3RsaPaddingPkcs1, LibreSsl3RsaPaddingSslv23, LibreSsl3RsaPaddingX931,
             LibreSsl3RsaPaddingPss}) {
        auto* context = NewRsaContext(key, true, false);
        Require(SetPadding(context, padding) == 1);
        Require(SetDigest(context, sha256) == 1);
        Require(Pointer(GetDigest(context)) == Pointer(sha256));
        Require(SetPadding(context, LibreSsl3RsaPaddingNone) == 0);
        ExpectErrors({RsaCode(141)});
        Require(GetPadding(context) == padding);
        Require(Pointer(GetDigest(context)) == Pointer(sha256));
        Require(SetDigest(context, nullptr) == 1);
        Require(GetDigest(context) == nullptr);
        ExpectErrors({});
        EVP_PKEY_CTX_free_nid_postfix(context);
    }

    auto* crypt = NewRsaContext(key, true, true);
    Require(SetPadding(crypt, LibreSsl3RsaPaddingOaep) == 1);
    Require(SetDigest(crypt, sha256) == 1);
    Require(SetPadding(crypt, LibreSsl3RsaPaddingNone) == 0);
    ExpectErrors({RsaCode(141)});
    Require(GetPadding(crypt) == LibreSsl3RsaPaddingOaep);
    Require(Pointer(GetDigest(crypt)) == Pointer(sha256));
    Require(SetDigest(crypt, nullptr) == 1);
    Require(GetDigest(crypt) == nullptr);
    Require(SetPadding(crypt, LibreSsl3RsaPaddingNone) == 1);
    Require(GetPadding(crypt) == LibreSsl3RsaPaddingNone);
    Require(SetDigest(crypt, nullptr) == 1);
    Require(GetDigest(crypt) == nullptr);
    Require(SetDigest(crypt, sha256) == 0);
    ExpectErrors({RsaCode(141)});
    LibreSsl3::DigestMethod unknown {};
    unknown.type = 999;
    Require(SetDigest(crypt, &unknown) == 0);
    ExpectErrors({RsaCode(141)});
    Require(GetDigest(crypt) == nullptr);
    EVP_PKEY_CTX_free_nid_postfix(crypt);
}

void TestX931PaddingDigests(LibreSsl3EvpPkey* key) {
    const void* const sha384 = EVP_sha384_nid_postfix();

    auto* context = NewRsaContext(key, true, false);
    Require(SetPadding(context, LibreSsl3RsaPaddingX931) == 1);
    for (const int type : X931AcceptedDigests) {
        LibreSsl3::DigestMethod method {};
        method.type = type;
        Require(SetDigest(context, &method) == 1);
        Require(GetDigest(context) == &method);
        ExpectErrors({});
    }
    Require(SetDigest(context, sha384) == 1);
    for (const int type : X931RejectedDigests) {
        LibreSsl3::DigestMethod method {};
        method.type = type;
        Require(SetDigest(context, &method) == 0);
        ExpectErrors({RsaCode(142)});
        Require(Pointer(GetDigest(context)) == Pointer(sha384));
    }
    for (const int type : {0, 999}) {
        LibreSsl3::DigestMethod method {};
        method.type = type;
        Require(SetDigest(context, &method) == 0);
        ExpectErrors({RsaCode(142)});
        Require(Pointer(GetDigest(context)) == Pointer(sha384));
    }
    EVP_PKEY_CTX_free_nid_postfix(context);

    for (const int type : X931AcceptedDigests) {
        LibreSsl3::DigestMethod method {};
        method.type = type;
        auto* verifyContext = NewRsaContext(key, false, false);
        Require(SetDigest(verifyContext, &method) == 1);
        Require(SetPadding(verifyContext, LibreSsl3RsaPaddingX931) == 1);
        Require(GetPadding(verifyContext) == LibreSsl3RsaPaddingX931);
        Require(GetDigest(verifyContext) == &method);
        ExpectErrors({});
        EVP_PKEY_CTX_free_nid_postfix(verifyContext);
    }

    for (const int type : X931RejectedDigests) {
        LibreSsl3::DigestMethod method {};
        method.type = type;
        auto* verifyContext = NewRsaContext(key, false, false);
        Require(SetDigest(verifyContext, &method) == 1);
        Require(SetPadding(verifyContext, LibreSsl3RsaPaddingX931) == 0);
        ExpectErrors({RsaCode(142)});
        Require(GetPadding(verifyContext) == LibreSsl3RsaPaddingPkcs1);
        Require(GetDigest(verifyContext) == &method);
        EVP_PKEY_CTX_free_nid_postfix(verifyContext);
    }
}

void TestAllowedAndRefusedDigests(LibreSsl3EvpPkey* key) {
    const void* const sha256 = EVP_sha256_nid_postfix();
    const void* const sha224 = EVP_sha224_nid_postfix();

    for (const int padding : {LibreSsl3RsaPaddingPkcs1, LibreSsl3RsaPaddingSslv23, LibreSsl3RsaPaddingOaep,
             LibreSsl3RsaPaddingPss}) {
        const bool isCrypt = padding == LibreSsl3RsaPaddingOaep;
        for (const int type : AcceptedDigests) {
            LibreSsl3::DigestMethod method {};
            method.type = type;
            auto* context = NewRsaContext(key, true, isCrypt);
            Require(SetPadding(context, padding) == 1);
            Require(SetDigest(context, &method) == 1);
            Require(GetDigest(context) == &method);
            if (!isCrypt) {
                Require(SetPadding(context, LibreSsl3RsaPaddingPkcs1) == 1);
                Require(SetPadding(context, padding) == 1);
                Require(GetPadding(context) == padding);
            }
            ExpectErrors({});
            EVP_PKEY_CTX_free_nid_postfix(context);
        }
        for (const int type : RefusedDigests) {
            LibreSsl3::DigestMethod method {};
            method.type = type;
            auto* context = NewRsaContext(key, false, isCrypt);
            Require(SetPadding(context, padding) == 1);
            Require(SetDigest(context, sha256) == 1);
            Require(SetDigest(context, &method) == 0);
            ExpectErrors({RsaCode(157)});
            Require(Pointer(GetDigest(context)) == Pointer(sha256));
            EVP_PKEY_CTX_free_nid_postfix(context);
        }
    }

    auto* rsaCtrlContext = NewRsaContext(key, true, false);
    Require(RSA_pkey_ctx_ctrl_nid_postfix(rsaCtrlContext, LibreSsl3PkeyOperationTypeSignature,
        LibreSsl3PkeyControlMessageDigest, 0, Pointer(sha256)) == 1);
    Require(RSA_pkey_ctx_ctrl_nid_postfix(rsaCtrlContext, LibreSsl3PkeyOperationTypeSignature,
        LibreSsl3PkeyControlRsaPadding, LibreSsl3RsaPaddingNone, nullptr) == 0);
    ExpectErrors({RsaCode(141)});
    Require(RSA_pkey_ctx_ctrl_nid_postfix(rsaCtrlContext, LibreSsl3PkeyOperationTypeSignature,
        LibreSsl3PkeyControlMessageDigest, 0, Pointer(sha224)) == 1);
    Require(RSA_pkey_ctx_ctrl_nid_postfix(rsaCtrlContext, LibreSsl3PkeyOperationTypeSignature,
        LibreSsl3PkeyControlRsaPadding, LibreSsl3RsaPaddingX931, nullptr) == 0);
    ExpectErrors({RsaCode(142)});
    LibreSsl3::DigestMethod unknown {};
    unknown.type = 999;
    Require(RSA_pkey_ctx_ctrl_nid_postfix(rsaCtrlContext, LibreSsl3PkeyOperationTypeSignature,
        LibreSsl3PkeyControlMessageDigest, 0, &unknown) == 0);
    ExpectErrors({RsaCode(157)});
    Require(RSA_pkey_ctx_ctrl_nid_postfix(rsaCtrlContext, LibreSsl3PkeyOperationTypeSignature,
        LibreSsl3PkeyControlMessageDigest, 0, nullptr) == 1);
    Require(GetDigest(rsaCtrlContext) == nullptr);
    EVP_PKEY_CTX_free_nid_postfix(rsaCtrlContext);

    auto* pssKey = NewNativeKey(LibreSsl3PkeyRsaPss);
    auto* pssContext = NewRsaContext(pssKey, true, false);
    Require(SetPadding(pssContext, LibreSsl3RsaPaddingNone) == -2);
    ExpectErrors({RsaCode(144), EvpCode(147)});
    Require(SetDigest(pssContext, sha256) == 1);
    Require(SetPadding(pssContext, LibreSsl3RsaPaddingNone) == 0);
    ExpectErrors({RsaCode(141)});
    Require(SetDigest(pssContext, sha224) == 1);
    Require(SetPadding(pssContext, LibreSsl3RsaPaddingX931) == 0);
    ExpectErrors({RsaCode(142)});
    Require(GetPadding(pssContext) == LibreSsl3RsaPaddingPss);
    EVP_PKEY_CTX_free_nid_postfix(pssContext);
    EVP_PKEY_free_nid_disambig1_nid_postfix(pssKey);

    auto* keyless = EVP_PKEY_CTX_new_id_nid_postfix(LibreSsl3PkeyRsa, nullptr);
    Require(keyless != nullptr);
    Require(EVP_PKEY_verify_init_nid_postfix(keyless) == 1);
    Require(SetDigest(keyless, EVP_sha512_256_nid_postfix()) == 1);
    Require(SetDigest(keyless, &unknown) == 0);
    ExpectErrors({RsaCode(157)});
    Require(SetPadding(keyless, LibreSsl3RsaPaddingNone) == 0);
    ExpectErrors({RsaCode(141)});
    Require(SetPadding(keyless, LibreSsl3RsaPaddingX931) == 0);
    ExpectErrors({RsaCode(142)});
    Require(SetDigest(keyless, nullptr) == 1);
    Require(SetPadding(keyless, LibreSsl3RsaPaddingNone) == 1);
    Require(GetPadding(keyless) == LibreSsl3RsaPaddingNone);
    EVP_PKEY_CTX_free_nid_postfix(keyless);
}

}

int main() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Calloc_nid_no_patch), reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(Align_nid_no_patch), reinterpret_cast<void*>(Realign_nid_no_patch),
        reinterpret_cast<void*>(PosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    auto* key = NewNativeKey(LibreSsl3PkeyRsa);
    TestNullDigestAndNoPadding(key);
    TestX931PaddingDigests(key);
    TestAllowedAndRefusedDigests(key);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    Require(allocations.empty());
    std::puts("LibreSSL3 check_padding_md tests passed");
    return 0;
}
