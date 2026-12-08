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
#include <exception>
#include <initializer_list>
#include <source_location>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace {

std::unordered_map<void*, std::size_t> allocations;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 HMAC EVP_PKEY check failed at line %u\n", static_cast<unsigned>(location.line()));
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

constexpr std::uint64_t EvpCode(std::uint64_t reason) { return 0x06fff000ULL | reason; }

void ExpectErrors(std::initializer_list<std::uint64_t> codes, std::source_location location = std::source_location::current()) {
    for (const auto code : codes) Require(ERR_get_error_nid_postfix() == code, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

template <typename TCall> void GuestFaults(TCall call, std::source_location location = std::source_location::current()) {
    bool faulted = false;
    try {
        call();
    } catch (const std::exception& error) {
        faulted = std::string_view(error.what()).find("faults on") != std::string_view::npos;
    }
    Require(faulted, location);
}

constexpr std::uint64_t NoInitFlag = 0x100;
constexpr std::array<unsigned char, 20> HmacKey {
    0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b,
    0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b, 0x0b,
};
constexpr unsigned char HiThereSha256[] {0xb0, 0x34, 0x4c, 0x61, 0xd8, 0xdb, 0x38, 0x53, 0x5c, 0xa8, 0xaf, 0xce, 0xaf,
    0x0b, 0xf1, 0x2b, 0x88, 0x1d, 0xc2, 0x00, 0xc9, 0x83, 0x3d, 0xa7, 0x26, 0xe9, 0x37, 0x6c, 0x2e, 0x32, 0xcf, 0xf7};
constexpr unsigned char HiThereSha1[] {0xb6, 0x17, 0x31, 0x86, 0x55, 0x05, 0x72, 0x64, 0xe2, 0x8b, 0xc0, 0xb6, 0xfb,
    0x37, 0x8c, 0x8e, 0xf1, 0x46, 0xbe, 0x00};
constexpr unsigned char HiThereMoreSha256[] {0x93, 0xcc, 0xa8, 0x8d, 0xfc, 0xc8, 0xc2, 0x6b, 0x4d, 0xf9, 0x17, 0x33,
    0x3b, 0xb0, 0x50, 0x6b, 0x71, 0x3f, 0xb8, 0xdc, 0xe0, 0xfd, 0x06, 0x1d, 0xe3, 0x79, 0x97, 0xe0, 0xa2, 0x33, 0x0e,
    0x7c};
constexpr unsigned char EmptyKeySha256[] {0xe4, 0x84, 0x11, 0x26, 0x27, 0x15, 0xc8, 0x37, 0x0c, 0xd5, 0xe7, 0xbf, 0x8e,
    0x82, 0xbe, 0xf5, 0x3b, 0xd5, 0x37, 0x12, 0xd0, 0x07, 0xf3, 0x42, 0x93, 0x51, 0x84, 0x3b, 0x77, 0xc7, 0xbb, 0x9b};

void* Pointer(const void* value) { return const_cast<void*>(value); }

const LibreSsl3::DigestMethod* Sha256() {
    return reinterpret_cast<const LibreSsl3::DigestMethod*>(EVP_sha256_nid_postfix());
}

LibreSsl3EvpPkey* NewMacKey(const unsigned char* key, int length) {
    auto* macKey = EVP_PKEY_new_mac_key_nid_postfix(LibreSsl3PkeyHmac, nullptr, key, length);
    Require(macKey != nullptr);
    return macKey;
}

void Update(LibreSsl3::DigestContext* md, std::string_view text) {
    Require(EVP_DigestUpdate_nid_postfix(reinterpret_cast<EvpMdContext*>(md), text.data(), text.size()) == 1);
}

void SignedDigest() {
    auto* key = NewMacKey(HmacKey.data(), HmacKey.size());
    auto* md = EVP_MD_CTX_new_nid_postfix();
    Require(md != nullptr);
    int engineMarker = 0;
    LibreSsl3PkeyContext* pctx = nullptr;
    Require(EVP_DigestSignInit_nid_postfix(md, &pctx, Sha256(), &engineMarker, key) == 1);
    Require(pctx != nullptr && md->keyContext == pctx && md->digest == Sha256());
    Require(pctx->operation == LibreSsl3PkeyOperationSignContext);
    Require((md->flags & NoInitFlag) != 0 && md->data == nullptr);
    Update(md, "Hi There");
    std::size_t length = 0;
    Require(EVP_DigestSignFinal_nid_postfix(md, nullptr, &length) == 1);
    Require(length == sizeof(HiThereSha256));
    std::array<unsigned char, 64> mac {};
    length = 0;
    Require(EVP_DigestSignFinal_nid_postfix(md, mac.data(), &length) == 1);
    Require(length == sizeof(HiThereSha256) && std::memcmp(mac.data(), HiThereSha256, length) == 0);
    mac.fill(0);
    Require(EVP_DigestSignFinal_nid_postfix(md, mac.data(), &length) == 1);
    Require(length == sizeof(HiThereSha256) && std::memcmp(mac.data(), HiThereSha256, length) == 0);
    Update(md, ", again");
    Require(EVP_DigestSignFinal_nid_postfix(md, mac.data(), &length) == 1);
    Require(length == sizeof(HiThereMoreSha256) && std::memcmp(mac.data(), HiThereMoreSha256, length) == 0);
    ExpectErrors({});
    EVP_MD_CTX_free_nid_postfix(md);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
}

void DefaultDigestAndEmptyKey() {
    auto* key = NewMacKey(HmacKey.data(), HmacKey.size());
    auto* md = EVP_MD_CTX_new_nid_postfix();
    Require(EVP_DigestSignInit_nid_postfix(md, nullptr, nullptr, nullptr, key) == 1);
    Require(md->digest == EVP_sha1_nid_postfix());
    Update(md, "Hi There");
    std::array<unsigned char, 64> mac {};
    std::size_t length = mac.size();
    Require(EVP_DigestSignFinal_nid_postfix(md, mac.data(), &length) == 1);
    Require(length == sizeof(HiThereSha1) && std::memcmp(mac.data(), HiThereSha1, length) == 0);
    EVP_MD_CTX_free_nid_postfix(md);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);

    key = NewMacKey(nullptr, 0);
    md = EVP_MD_CTX_new_nid_postfix();
    Require(EVP_DigestSignInit_nid_postfix(md, nullptr, Sha256(), nullptr, key) == 1);
    Update(md, "Hi There");
    length = mac.size();
    Require(EVP_DigestSignFinal_nid_postfix(md, mac.data(), &length) == 1);
    Require(length == sizeof(EmptyKeySha256) && std::memcmp(mac.data(), EmptyKeySha256, length) == 0);
    ExpectErrors({});
    EVP_MD_CTX_free_nid_postfix(md);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
}

void UnsupportedOperations() {
    auto* key = NewMacKey(HmacKey.data(), HmacKey.size());
    auto* md = EVP_MD_CTX_new_nid_postfix();
    int engineMarker = 0;
    bool unsettled = false;
    try {
        EVP_DigestVerifyInit_nid_disambig1_nid_postfix(md, nullptr, Sha256(), &engineMarker, key);
    } catch (const std::exception& error) {
        unsettled = std::string_view(error.what()).find("not implemented") != std::string_view::npos;
    }
    Require(unsettled);
    Require(md->keyContext == nullptr);
    ExpectErrors({});
    LibreSsl3PkeyContext* signing = nullptr;
    Require(EVP_DigestSignInit_nid_postfix(md, &signing, Sha256(), nullptr, key) == 1);
    Require(EVP_DigestVerifyInit_nid_disambig1_nid_postfix(md, nullptr, Sha256(), nullptr, key) == 0);
    ExpectErrors({EvpCode(150)});
    Require(md->keyContext == signing);
    EVP_MD_CTX_free_nid_postfix(md);

    auto* context = EVP_PKEY_CTX_new_nid_postfix(key, nullptr);
    Require(context != nullptr);
    Require(EVP_PKEY_sign_init_nid_postfix(context) == -2);
    ExpectErrors({EvpCode(150)});
    Require(EVP_PKEY_verify_init_nid_postfix(context) == -2);
    ExpectErrors({EvpCode(150)});
    EVP_PKEY_CTX_free_nid_postfix(context);

    context = EVP_PKEY_CTX_new_id_nid_postfix(LibreSsl3PkeyHmac, nullptr);
    Require(context != nullptr && context->key == nullptr);
    Require(context->method == FindNativePkeyMethod_nid_no_patch(LibreSsl3PkeyHmac));
    EVP_PKEY_CTX_free_nid_postfix(context);
    ExpectErrors({});
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
}

void Controls() {
    auto* key = NewMacKey(HmacKey.data(), HmacKey.size());
    auto* md = EVP_MD_CTX_new_nid_postfix();
    LibreSsl3PkeyContext* pctx = nullptr;
    Require(EVP_DigestSignInit_nid_postfix(md, &pctx, Sha256(), nullptr, key) == 1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(pctx, -1, -1, LibreSsl3PkeyControlSetMacKey, 5, nullptr) == 0);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(pctx, -1, -1, LibreSsl3PkeyControlSetMacKey, -2, Pointer("key")) == 0);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(pctx, -1, -1, LibreSsl3PkeyControlSetMacKey, -1, Pointer("key")) == 1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(pctx, -1, -1, LibreSsl3PkeyControlSetMacKey, 0, nullptr) == 1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(pctx, -1, -1, LibreSsl3PkeyControlRsaPadding, 1, nullptr) == -2);
    ExpectErrors({EvpCode(147)});
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(pctx, LibreSsl3PkeyRsa, -1, LibreSsl3PkeyControlMessageDigest, 0,
        Pointer(EVP_sha1_nid_postfix())) == -1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(pctx, -1, LibreSsl3PkeyOperationEncrypt, LibreSsl3PkeyControlMessageDigest,
        0, Pointer(EVP_sha1_nid_postfix())) == -1);
    ExpectErrors({EvpCode(148)});
    Update(md, "Hi There");
    std::array<unsigned char, 64> mac {};
    std::size_t length = mac.size();
    Require(EVP_DigestSignFinal_nid_postfix(md, mac.data(), &length) == 1);
    Require(length == sizeof(HiThereSha256) && std::memcmp(mac.data(), HiThereSha256, length) == 0);
    EVP_MD_CTX_free_nid_postfix(md);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
}

void GuestFaultInputs() {
    auto* md = EVP_MD_CTX_new_nid_postfix();
    std::size_t length = 0;
    GuestFaults([&] { EVP_DigestSignFinal_nid_postfix(md, nullptr, &length); });
    EVP_MD_CTX_free_nid_postfix(md);

    auto* key = NewMacKey(HmacKey.data(), HmacKey.size());
    md = EVP_MD_CTX_new_nid_postfix();
    Require(EVP_DigestSignInit_nid_postfix(md, nullptr, Sha256(), nullptr, key) == 1);
    GuestFaults([&] { EVP_DigestSignFinal_nid_postfix(md, nullptr, nullptr); });
    std::array<unsigned char, 64> mac {};
    GuestFaults([&] { EVP_DigestSignFinal_nid_postfix(md, mac.data(), nullptr); });
    ExpectErrors({});
    EVP_MD_CTX_free_nid_postfix(md);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
}

int APS5_VABI ForeignSignatureContext(LibreSsl3PkeyContext*, unsigned char*, std::size_t*, LibreSsl3::DigestContext*) {
    std::abort();
}

void ForeignContext() {
    LibreSsl3PkeyMethod foreignMethod {};
    foreignMethod.keyType = LibreSsl3PkeyHmac;
    foreignMethod.signatureContext = &ForeignSignatureContext;
    LibreSsl3PkeyContext foreignContext {};
    foreignContext.method = &foreignMethod;
    auto* md = EVP_MD_CTX_new_nid_postfix();
    md->keyContext = &foreignContext;
    md->digest = Sha256();
    std::size_t length = 0;
    bool unsettled = false;
    try {
        EVP_DigestSignFinal_nid_postfix(md, nullptr, &length);
    } catch (const std::exception& error) {
        unsettled = std::string_view(error.what()).find("not implemented") != std::string_view::npos;
    }
    Require(unsettled);
    md->keyContext = nullptr;
    md->digest = nullptr;
    EVP_MD_CTX_free_nid_postfix(md);
    ExpectErrors({});
}

}

int main() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Calloc_nid_no_patch), reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(Align_nid_no_patch), reinterpret_cast<void*>(Realign_nid_no_patch),
        reinterpret_cast<void*>(PosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    SignedDigest();
    DefaultDigestAndEmptyKey();
    UnsupportedOperations();
    Controls();
    GuestFaultInputs();
    ForeignContext();
    Require(allocations.empty());
    std::puts("LibreSSL3 HMAC EVP_PKEY tests passed");
    return 0;
}
