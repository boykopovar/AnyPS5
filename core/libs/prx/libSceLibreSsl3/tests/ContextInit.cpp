#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyContext.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <source_location>
#include <string_view>
#include <vector>

namespace {

std::int64_t live = 0;
const void* watched = nullptr;
std::size_t watchedBytes = 0;
bool watchedWiped = false;

void* APS5_VABI Allocate(std::size_t bytes) {
    void* block = std::malloc(bytes ? bytes : 1);
    if (block) ++live;
    return block;
}

void APS5_VABI Release(void* block) {
    if (block) --live;
    if (block && block == watched) {
        const auto* bytes = static_cast<const unsigned char*>(block);
        watchedWiped = std::all_of(bytes, bytes + watchedBytes, [](unsigned char byte) { return byte == 0; });
        watched = nullptr;
    }
    std::free(block);
}

void* APS5_VABI AllocateZeroed(std::size_t count, std::size_t bytes) {
    void* block = std::calloc(count ? count : 1, bytes ? bytes : 1);
    if (block) ++live;
    return block;
}

void* APS5_VABI Reallocate(void* block, std::size_t bytes) {
    void* moved = std::realloc(block, bytes ? bytes : 1);
    if (moved && !block) ++live;
    return moved;
}

void* APS5_VABI Align(std::size_t, std::size_t) { return nullptr; }
void* APS5_VABI Realign(void*, std::size_t, std::size_t) { return nullptr; }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { return 12; }

void InitializeHeap() {
    void* const api[10]{
        reinterpret_cast<void*>(&Allocate), reinterpret_cast<void*>(&Release), reinterpret_cast<void*>(&AllocateZeroed),
        reinterpret_cast<void*>(&Reallocate), reinterpret_cast<void*>(&Align), reinterpret_cast<void*>(&Realign),
        reinterpret_cast<void*>(&PosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(api);
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 context init check failed at line %u\n", location.line());
    std::abort();
}

constexpr std::uint64_t KeepKeyContext = 0x400;
constexpr std::array<unsigned char, 16> Key{};
constexpr std::array<unsigned char, 16> Iv{};
constexpr std::array<unsigned char, 32> AbcSha256{
    0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40, 0xde, 0x5d, 0xae, 0x22, 0x23,
    0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17, 0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};

constexpr std::array<unsigned char, 20> MacKey{
    0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b};
constexpr std::array<unsigned char, 32> HiThereMac{
    0xb0, 0x34, 0x4c, 0x61, 0xd8, 0xdb, 0x38, 0x53, 0x5c, 0xa8, 0xaf, 0xce, 0xaf, 0x0b, 0xf1, 0x2b,
    0x88, 0x1d, 0xc2, 0x00, 0xc9, 0x83, 0x3d, 0xa7, 0x26, 0xe9, 0x37, 0x6c, 0x2e, 0x32, 0xcf, 0xf7};

const LibreSslEvpCipher* Aes128Cbc() {
    return reinterpret_cast<const LibreSslEvpCipher*>(EVP_aes_128_cbc_nid_postfix());
}

std::vector<unsigned char> Encrypt(LibreSslEvpCipherCtx* context, const LibreSslEvpCipher* cipher = Aes128Cbc()) {
    const std::array<unsigned char, 20> plain{'c', 'o', 'n', 't', 'e', 'x', 't', ' ', 'i', 'n', 'i', 't', ' ', 'p', 'l', 'a', 'i', 'n', '0', '1'};
    std::array<unsigned char, 48> out{};
    int first = 0;
    int second = 0;
    Require(EVP_EncryptInit_ex_nid_postfix(context, cipher, nullptr, Key.data(), Iv.data()) == 1);
    Require(EVP_EncryptUpdate_nid_postfix(context, out.data(), &first, plain.data(), static_cast<int>(plain.size())) == 1);
    Require(EVP_EncryptFinal_ex_nid_postfix(context, out.data() + first, &second) == 1);
    return {out.begin(), out.begin() + first + second};
}

void Digest(EvpMdContext* context) {
    std::array<unsigned char, 32> out{};
    std::uint32_t size = 0;
    Require(EVP_DigestInit_ex_nid_postfix(context, EVP_sha256_nid_postfix(), nullptr) == 1);
    Require(EVP_DigestUpdate_nid_postfix(context, "abc", 3) == 1);
    Require(EVP_DigestFinal_ex_nid_postfix(context, out.data(), &size) == 1);
    Require(size == AbcSha256.size() && out == AbcSha256);
}

int cleanupCalls = 0;
int cleanupResult = 1;

int APS5_VABI CountedCleanup(LibreSslEvpCipherCtx* context) {
    ++cleanupCalls;
    watched = context->cipherData;
    watchedWiped = false;
    return cleanupResult;
}

bool CipherResets(LibreSslEvpCipherCtx* context) {
    try {
        return EVP_CIPHER_CTX_init_nid_disambig1_nid_postfix(context) == 1;
    } catch (const std::exception&) {
        return false;
    }
}

bool CipherCleared(const LibreSslEvpCipherCtx* context) {
    const auto* bytes = reinterpret_cast<const unsigned char*>(context);
    return std::all_of(bytes, bytes + sizeof(LibreSslEvpCipherCtx), [](unsigned char byte) { return byte == 0; });
}

LibreSsl3::DigestContext* Native(EvpMdContext* context) {
    return reinterpret_cast<LibreSsl3::DigestContext*>(context);
}

const LibreSsl3::DigestMethod* Sha256() {
    return reinterpret_cast<const LibreSsl3::DigestMethod*>(EVP_sha256_nid_postfix());
}

bool Resets(LibreSsl3::DigestContext* context) {
    try {
        return EVP_MD_CTX_init_nid_disambig1_nid_postfix(context) == 1;
    } catch (const std::exception&) {
        return false;
    }
}

bool Cleared(const LibreSsl3::DigestContext* context) {
    return !context->digest && !context->engine && !context->flags && !context->data && !context->keyContext &&
        !context->update;
}

void SignMac(LibreSsl3::DigestContext* context, LibreSsl3EvpPkey* key) {
    LibreSsl3PkeyContext* keyContext = nullptr;
    Require(EVP_DigestSignInit_nid_postfix(context, &keyContext, Sha256(), nullptr, key) == 1);
    Require(keyContext != nullptr && context->keyContext == keyContext);
    constexpr std::string_view text = "Hi There";
    Require(EVP_DigestUpdate_nid_postfix(reinterpret_cast<EvpMdContext*>(context), text.data(), text.size()) == 1);
    std::array<unsigned char, 64> mac{};
    std::size_t length = mac.size();
    Require(EVP_DigestSignFinal_nid_postfix(context, mac.data(), &length) == 1);
    Require(length == HiThereMac.size() && std::equal(HiThereMac.begin(), HiThereMac.end(), mac.begin()));
}

LibreSsl3EvpPkey* NewRsaKey() {
    LibreSsl3EvpPkey* key = EVP_PKEY_new_nid_disambig1_nid_postfix();
    LibreSsl3Rsa* rsa = RSA_new_nid_disambig1_nid_postfix();
    Require(key != nullptr && rsa != nullptr);
    Require(EVP_PKEY_set1_RSA_nid_disambig1_nid_postfix(key, rsa) == 1);
    RSA_free_nid_disambig1_nid_postfix(rsa);
    return key;
}

void CheckCipherContext() {
    ERR_clear_error_nid_postfix();
    LibreSslEvpCipherCtx* reference = EVP_CIPHER_CTX_new_nid_postfix();
    Require(reference != nullptr);
    const std::vector<unsigned char> expected = Encrypt(reference);
    Require(expected.size() == 32);
    EVP_CIPHER_CTX_free_nid_postfix(reference);

    const std::int64_t before = live;
    LibreSslEvpCipherCtx* context = EVP_CIPHER_CTX_new_nid_postfix();
    Require(context != nullptr);
    const std::int64_t empty = live;
    Require(EVP_CIPHER_CTX_init_nid_disambig1_nid_postfix(context) == 1);
    Require(live == empty);
    Require(Encrypt(context) == expected);
    Require(live > empty);
    Require(EVP_CIPHER_CTX_init_nid_disambig1_nid_postfix(context) == 1);
    Require(live == empty && CipherCleared(context));
    Require(Encrypt(context) == expected);
    Require(EVP_CIPHER_CTX_init_nid_disambig1_nid_postfix(context) == 1);
    Require(live == empty);
    EVP_CIPHER_CTX_free_nid_postfix(context);
    Require(live == before);
    Require(ERR_peek_error_nid_postfix() == 0);
}

void CheckCipherCleanupResult() {
    ERR_clear_error_nid_postfix();
    LibreSslEvpCipherCtx* reference = EVP_CIPHER_CTX_new_nid_postfix();
    Require(reference != nullptr);
    const std::vector<unsigned char> expected = Encrypt(reference);
    EVP_CIPHER_CTX_free_nid_postfix(reference);

    LibreSslEvpCipher copied = *Aes128Cbc();
    copied.cleanup = &CountedCleanup;
    Require(copied.contextSize > 0);
    watchedBytes = static_cast<std::size_t>(copied.contextSize);
    const std::int64_t before = live;
    LibreSslEvpCipherCtx* context = EVP_CIPHER_CTX_new_nid_postfix();
    Require(context != nullptr);
    const std::int64_t empty = live;
    for (const int result : {1, 0, 0}) {
        cleanupResult = result;
        cleanupCalls = 0;
        Require(Encrypt(context, &copied) == expected);
        Require(context->cipher == &copied && context->cipherData != nullptr && live > empty);
        Require(CipherResets(context));
        Require(cleanupCalls == 1);
        Require(watchedWiped);
        Require(live == empty && CipherCleared(context));
    }
    Require(CipherResets(context));
    Require(cleanupCalls == 1 && live == empty);
    Require(CipherResets(nullptr));
    EVP_CIPHER_CTX_free_nid_postfix(context);
    Require(live == before);
    Require(ERR_peek_error_nid_postfix() == 0);
}

void CheckDigestContext() {
    ERR_clear_error_nid_postfix();
    const std::int64_t before = live;
    EvpMdContext* context = EVP_MD_CTX_create_nid_postfix();
    Require(context != nullptr);
    const std::int64_t empty = live;
    Require(EVP_MD_CTX_init_nid_disambig1_nid_postfix(Native(context)) == 1);
    Require(live == empty);
    Require(EVP_DigestInit_ex_nid_postfix(context, EVP_sha256_nid_postfix(), nullptr) == 1);
    Require(live > empty);
    Require(EVP_MD_CTX_init_nid_disambig1_nid_postfix(Native(context)) == 1);
    Require(live == empty && Cleared(Native(context)));
    Digest(context);
    Require(EVP_MD_CTX_init_nid_disambig1_nid_postfix(Native(context)) == 1);
    Require(live == empty);
    Digest(context);
    EVP_MD_CTX_destroy_nid_postfix(context);
    Require(Resets(nullptr));
    Require(live == before);
    Require(ERR_peek_error_nid_postfix() == 0);
}

void CheckSignContext() {
    ERR_clear_error_nid_postfix();
    const std::int64_t before = live;
    LibreSsl3EvpPkey* rsaKey = NewRsaKey();
    LibreSsl3EvpPkey* macKey = EVP_PKEY_new_mac_key_nid_postfix(LibreSsl3PkeyHmac, nullptr, MacKey.data(),
        static_cast<int>(MacKey.size()));
    Require(macKey != nullptr);
    LibreSsl3::DigestContext* context = EVP_MD_CTX_new_nid_postfix();
    Require(context != nullptr);
    const std::int64_t empty = live;

    LibreSsl3PkeyContext* keyContext = nullptr;
    Require(EVP_DigestSignInit_nid_postfix(context, &keyContext, Sha256(), nullptr, rsaKey) == 1);
    Require(keyContext != nullptr && context->keyContext == keyContext && context->data != nullptr);
    Require(live > empty);
    Require(Resets(context));
    Require(live == empty && Cleared(context));
    Require(Resets(context));
    Require(live == empty && Cleared(context));
    SignMac(context, macKey);
    Require(Resets(context));
    Require(live == empty && Cleared(context));
    SignMac(context, macKey);
    Require(Resets(context));
    Require(live == empty);

    keyContext = nullptr;
    Require(EVP_DigestSignInit_nid_postfix(context, &keyContext, Sha256(), nullptr, rsaKey) == 1);
    Require(keyContext != nullptr && context->data != nullptr);
    context->flags |= KeepKeyContext;
    Require(Resets(context));
    Require(Cleared(context));
    Require(live > empty);
    EVP_PKEY_CTX_free_nid_postfix(keyContext);
    Require(live == empty);

    EVP_MD_CTX_free_nid_postfix(context);
    EVP_PKEY_free_nid_disambig1_nid_postfix(macKey);
    EVP_PKEY_free_nid_disambig1_nid_postfix(rsaKey);
    Require(live == before);
    Require(ERR_peek_error_nid_postfix() == 0);
}

}

int main() {
    InitializeHeap();
    CheckCipherContext();
    CheckCipherCleanupResult();
    CheckDigestContext();
    CheckSignContext();
    std::puts("LibreSSL3 context init tests passed");
}
