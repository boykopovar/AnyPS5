#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libc/libc.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <source_location>
#include <stdexcept>

namespace {

std::vector<unsigned char> FromHex(const char* text) {
    const auto nibble = [](char c) {
        return static_cast<unsigned char>(c >= 'a' ? c - 'a' + 10 : c >= 'A' ? c - 'A' + 10 : c - '0');
    };
    std::vector<unsigned char> bytes;
    for (std::size_t index = 0; text[index] != 0; index += 2)
        bytes.push_back(static_cast<unsigned char>((nibble(text[index]) << 4) | nibble(text[index + 1])));
    return bytes;
}

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 X509_set_pubkey check failed at line %u\n", location.line());
    std::abort();
}
struct CertInfo { void* version; void* serial; void* signature; void* issuer; LibreSsl3X509Validity* validity; void* subject; LibreSsl3X509Pubkey* key;
    void* issuerUid; void* subjectUid; const void* extensions; const unsigned char* encoded; std::int64_t encodedLength; std::int32_t modified; std::int32_t padding; };
static_assert(offsetof(CertInfo, key) == 48);
static_assert(offsetof(CertInfo, modified) == offsetof(LibreSsl3X509CertInfo, encModified));
static_assert(sizeof(CertInfo) == sizeof(LibreSsl3X509CertInfo));
void* APS5_VABI Allocate_nid_no_patch(std::size_t size) { return std::malloc(size); }
void APS5_VABI Free_nid_no_patch(void* pointer) { std::free(pointer); }
void* APS5_VABI Callocate_nid_no_patch(std::size_t count, std::size_t size) { return std::calloc(count, size); }
void* APS5_VABI Reallocate_nid_no_patch(void* pointer, std::size_t size) { return std::realloc(pointer, size); }
void* APS5_VABI UnexpectedAlign_nid_no_patch(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI UnexpectedRealign_nid_no_patch(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI UnexpectedPosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }
}

int main() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Callocate_nid_no_patch), reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedAlign_nid_no_patch), reinterpret_cast<void*>(UnexpectedRealign_nid_no_patch),
        reinterpret_cast<void*>(UnexpectedPosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    const auto spki = FromHex(R"HEX(30820122300d06092a864886f70d01010105000382010f003082010a0282010100b059e3d97fed73cbe97f78b51b0601b6c30fb63fe9d9c20853bd9668b9e5d0dd697ed72631eb0e13c8eb6de9881efed8286c2d312aeb28f1a1b10616828185bd352dd78da0173adfb85477df5b3f3529c56c19fd66f99231b5f019dc9bc5311dc0ed2ff3d51d2bdc3c0e3518bf60b38903d0ecd148332d81dc5e6a88823dab5b0c882ba20cb6b4e71eb66651ae759f757c31069cfdb8481680bc20d2dc5c9d2c01a6c41c01a8d4d236479cfbe19f83c17009bd9542c031ae066c6529ca7d71ca31f873701f43725b8d5bd074f436cfcf34e290e8bd4f63f25116360a5dd70a72edf7e0dcfdcf511eccfd8aac467e32f3713ce96546857841c2652850d94962650203010001)HEX");
    const auto decodeKey = [&]() {
        const unsigned char* cursor = spki.data();
        auto* key = d2i_PUBKEY_nid_postfix(nullptr, &cursor, static_cast<std::int64_t>(spki.size()));
        Require(key != nullptr && cursor == spki.data() + spki.size());
        return key;
    };
    auto* firstKey = decodeKey();
    auto* secondKey = decodeKey();
    CertInfo info{};
    LibreSsl3X509 certificate{};
    certificate.certInfo = reinterpret_cast<LibreSsl3X509CertInfo*>(&info);
    Require(info.modified == 0);
    Require(X509_set_pubkey_nid_postfix(&certificate, firstKey) == 1);
    Require(info.modified == 1);
    Require(info.key != nullptr && info.key->pkey == firstKey);
    Require(firstKey->references == 2);
    LibreSsl3X509Pubkey* first = info.key;
    Require(X509_set_pubkey_nid_postfix(&certificate, secondKey) == 1);
    Require(info.key != nullptr && info.key->pkey == secondKey);
    Require(secondKey->references == 2);
    Require(info.key != first);
    Require(firstKey->references == 1);
    info.modified = 0;
    Require(X509_set_pubkey_nid_postfix(&certificate, nullptr) == 0);
    Require(info.modified == 1);
    Require(X509_set_pubkey_nid_postfix(nullptr, firstKey) == 0);
    Require(X509_set_pubkey_nid_postfix(&certificate, secondKey) == 1);
    Require(info.key != nullptr && info.key->pkey == secondKey);
    Require(secondKey->references == 2);
    X509_PUBKEY_free_nid_no_patch(info.key);
    info.key = nullptr;
    Require(secondKey->references == 1);
    certificate.certInfo = nullptr;
    Require(X509_set_pubkey_nid_postfix(&certificate, firstKey) == 0);

    certificate.certInfo = reinterpret_cast<LibreSsl3X509CertInfo*>(&info);
    LibreSsl3EvpPkey unsupported{};
    unsupported.references = 1;
    Require(X509_set_pubkey_nid_postfix(&certificate, secondKey) == 1);
    LibreSsl3X509Pubkey* beforeFailure = info.key;
    Require(X509_set_pubkey_nid_postfix(&certificate, &unsupported) == 0);
    Require(info.key == beforeFailure && info.key->pkey == secondKey && secondKey->references == 2);
    Require(unsupported.references == 1);

    auto* realKey = decodeKey();
    Require(X509_set_pubkey_nid_postfix(&certificate, realKey) == 1);
    Require(info.key != nullptr && info.key->pkey == realKey);
    Require(info.key->algor != nullptr && info.key->algor->algorithm != nullptr);
    const auto* algorithm = static_cast<const LibreSslAsn1Object*>(info.key->algor->algorithm);
    Require(algorithm->length == 9 && std::memcmp(algorithm->data, spki.data() + 8, 9) == 0);
    const auto* parameter = static_cast<const LibreSsl3Asn1Type*>(info.key->algor->parameter);
    Require(parameter != nullptr && parameter->type == 5 && parameter->value == nullptr);
    Require(info.key->publicKey != nullptr && info.key->publicKey->length == 270);
    Require(info.key->publicKey->flags == 8 && info.key->publicKey->data != nullptr);
    Require(std::memcmp(info.key->publicKey->data, spki.data() + 24, 270) == 0);
    X509_PUBKEY_free_nid_no_patch(info.key);
    info.key = nullptr;
    EVP_PKEY_free_nid_disambig1_nid_postfix(realKey);
    EVP_PKEY_free_nid_disambig1_nid_postfix(firstKey);
    EVP_PKEY_free_nid_disambig1_nid_postfix(secondKey);
    std::puts("libSceLibreSsl3 X509_set_pubkey tests passed");
}
