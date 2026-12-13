#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
#include "prx/libSceLibreSsl3/include/PkeyState.hpp"
#include "prx/libSceLibreSsl3/include/RsaCrypto.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"

#include <array>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <source_location>
#include <stdexcept>
#include <unordered_map>

namespace {

std::unordered_map<void*, std::size_t> allocations;
int failingCalloc = -1;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 EVP_PKEY_CTX_new_id check failed at line %u\n", location.line());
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
    if (failingCalloc == 0) {
        failingCalloc = -1;
        return nullptr;
    }
    if (failingCalloc > 0) --failingCalloc;
    auto* result = static_cast<unsigned char*>(Allocate_nid_no_patch(count * size));
    std::memset(result, 0, count * size);
    return result;
}

void* APS5_VABI Reallocate_nid_no_patch(void*, std::size_t) { throw std::runtime_error("unexpected reallocation"); }
void* APS5_VABI Align_nid_no_patch(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign_nid_no_patch(void*, std::size_t, std::size_t) { throw std::runtime_error("unexpected realigned allocation"); }
int APS5_VABI PosixAlign_nid_no_patch(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }

constexpr std::uint64_t EvpCode(std::uint64_t reason) { return 0x06fff000ULL | reason; }
constexpr std::uint64_t EcKeysNotSet = 0x10fff08cULL;

void ExpectError(std::uint64_t code) {
    Require(ERR_get_error_nid_postfix() == code);
    Require(ERR_get_error_nid_postfix() == 0);
}

template<class TAction>
bool Throws(TAction action) {
    try {
        action();
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

void* Engine() {
    static std::array<unsigned char, 64> engine {};
    std::memset(engine.data(), 0x5c, engine.size());
    return engine.data();
}

void RequireFreshContext(LibreSsl3PkeyContext* context, std::int32_t keyType, int padding) {
    Require(context != nullptr);
    Require(context->method == FindNativePkeyMethod_nid_no_patch(keyType));
    Require(context->key == nullptr);
    Require(context->peerKey == nullptr);
    Require(context->operation == LibreSsl3PkeyOperationUndefined);
    Require(context->applicationData == nullptr);
    Require(context->generationCallback == nullptr);
    Require(context->data != nullptr);
    auto* keyContext = static_cast<LibreSsl3RsaKeyContext*>(context->data);
    Require(context->generationInformation == static_cast<void*>(keyContext->generationTemporary));
    Require(context->generationInformationCount == 2);
    Require(keyContext->keyBits == 2048);
    Require(keyContext->padding == padding);
    Require(keyContext->saltLength == LibreSsl3RsaPssSaltLengthAuto);
    Require(allocations.size() == 2);
    Require(ERR_get_error_nid_postfix() == 0);
}

void RsaContext() {
    auto* context = EVP_PKEY_CTX_new_id_nid_postfix(LibreSsl3PkeyRsa, nullptr);
    RequireFreshContext(context, LibreSsl3PkeyRsa, LibreSsl3RsaPaddingPkcs1);
    int padding = 0;
    Require(EVP_PKEY_encrypt_init_nid_postfix(context) == 1);
    Require(context->operation == LibreSsl3PkeyOperationEncrypt);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, LibreSsl3PkeyOperationTypeCrypt,
        LibreSsl3PkeyControlGetRsaPadding, 0, &padding) == 1);
    Require(padding == LibreSsl3RsaPaddingPkcs1);
    std::array<unsigned char, 256> output {};
    std::size_t length = output.size();
    const unsigned char input[] {1, 2, 3};
    Require(Throws([&] { EVP_PKEY_encrypt_nid_postfix(context, output.data(), &length, input, sizeof(input)); }));
    EVP_PKEY_CTX_free_nid_postfix(context);
    Require(allocations.empty());
}

void RsaPssContext() {
    auto* context = EVP_PKEY_CTX_new_id_nid_postfix(LibreSsl3PkeyRsaPss, Engine());
    RequireFreshContext(context, LibreSsl3PkeyRsaPss, LibreSsl3RsaPaddingPss);
    Require(Throws([&] { EVP_PKEY_sign_init_nid_postfix(context); }));
    EVP_PKEY_CTX_free_nid_postfix(context);
    Require(allocations.empty());
}

void EcContext() {
    auto* context = EVP_PKEY_CTX_new_id_nid_postfix(LibreSsl3PkeyEc, Engine());
    Require(context != nullptr);
    Require(context->method == FindNativePkeyMethod_nid_no_patch(LibreSsl3PkeyEc));
    Require(context->key == nullptr);
    Require(context->peerKey == nullptr);
    Require(context->operation == LibreSsl3PkeyOperationUndefined);
    Require(context->data == nullptr);
    Require(allocations.size() == 1);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(EVP_PKEY_derive_init_nid_postfix(context) == 1);
    Require(context->operation == LibreSsl3PkeyOperationDerive);
    std::size_t length = 0;
    Require(EVP_PKEY_derive_nid_postfix(context, nullptr, &length) == 0);
    Require(length == 0);
    ExpectError(EcKeysNotSet);
    EVP_PKEY_CTX_free_nid_postfix(context);
    Require(allocations.empty());
}

void EngineIgnored() {
    auto* context = EVP_PKEY_CTX_new_id_nid_postfix(LibreSsl3PkeyRsa, Engine());
    RequireFreshContext(context, LibreSsl3PkeyRsa, LibreSsl3RsaPaddingPkcs1);
    EVP_PKEY_CTX_free_nid_postfix(context);
    Require(allocations.empty());
}

void UndefinedKeyType() {
    Require(EVP_PKEY_CTX_new_id_nid_postfix(-1, nullptr) == nullptr);
    Require(EVP_PKEY_CTX_new_id_nid_postfix(-1, Engine()) == nullptr);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(allocations.empty());
}

void UnsupportedKeyTypes() {
    for (const int keyType : {0, 1, 5, 7, 115, 117, 407, 409, 854, 856, 893, 895, 911, 913, 949, 951, 953, 1021, 1023,
             1054, 1056, -2, INT_MIN, INT_MAX}) {
        Require(EVP_PKEY_CTX_new_id_nid_postfix(keyType, nullptr) == nullptr);
        ExpectError(EvpCode(156));
        Require(allocations.empty());
    }
}

int MethodControl(LibreSsl3PkeyContext* context, int type, int first, const void* second) {
    const auto* method = static_cast<const LibreSsl3PkeyMethod*>(context->method);
    return method->control(context, type, first, const_cast<void*>(second));
}

void LibreSslOnlyContexts() {
    struct Expected {
        int keyType;
        std::int32_t flags;
        bool data;
        std::int32_t generationCount;
    };
    for (const Expected expected : {Expected {LibreSsl3PkeyDh, 2, true, 2}, Expected {LibreSsl3PkeyDsa, 2, true, 2},
             Expected {LibreSsl3PkeyCmac, 4, true, 0}, Expected {LibreSsl3PkeyX25519, 0, false, 0},
             Expected {LibreSsl3PkeyEd25519, 4, false, 0}}) {
        auto* context = EVP_PKEY_CTX_new_id_nid_postfix(expected.keyType, nullptr);
        Require(context != nullptr);
        const auto* method = static_cast<const LibreSsl3PkeyMethod*>(context->method);
        Require(method == LibreSslOnlyPkeyMethod_nid_no_patch(expected.keyType));
        Require(method->keyType == expected.keyType && method->flags == expected.flags);
        Require((context->data != nullptr) == expected.data);
        Require(context->generationInformationCount == expected.generationCount);
        Require(context->key == nullptr && context->operation == 0);
        Require(ERR_get_error_nid_postfix() == 0);
        EVP_PKEY_CTX_free_nid_postfix(context);
        Require(allocations.empty());
    }
}

void LibreSslOnlyControls() {
    const void* sha256 = EVP_get_digestbyname_nid_postfix("SHA256");
    const void* md5 = EVP_get_digestbyname_nid_postfix("MD5");
    auto* dh = EVP_PKEY_CTX_new_id_nid_postfix(LibreSsl3PkeyDh, nullptr);
    Require(MethodControl(dh, 0x1001, 255, nullptr) == -2);
    Require(MethodControl(dh, 0x1001, 2048, nullptr) == 1);
    Require(MethodControl(dh, 0x1002, 5, nullptr) == 1);
    Require(MethodControl(dh, 2, 0, nullptr) == 1);
    Require(MethodControl(dh, 0x1003, 0, nullptr) == -2);
    Require(static_cast<int*>(dh->data)[0] == 2048 && static_cast<int*>(dh->data)[1] == 5);
    EVP_PKEY_CTX_free_nid_postfix(dh);

    auto* dsa = EVP_PKEY_CTX_new_id_nid_postfix(LibreSsl3PkeyDsa, nullptr);
    Require(MethodControl(dsa, 0x1001, 255, nullptr) == -2);
    Require(MethodControl(dsa, 0x1002, 192, nullptr) == -2);
    Require(MethodControl(dsa, 0x1002, 0, nullptr) == 1);
    Require(MethodControl(dsa, 0x1003, 0, md5) == 0);
    ExpectError(0x0afff06aULL);
    Require(MethodControl(dsa, 1, 0, md5) == 0);
    ExpectError(0x0afff06aULL);
    Require(MethodControl(dsa, 1, 0, sha256) == 1);
    const void* digest = nullptr;
    Require(MethodControl(dsa, 13, 0, &digest) == 1 && digest == sha256);
    Require(MethodControl(dsa, 7, 0, nullptr) == 1);
    Require(MethodControl(dsa, 2, 0, nullptr) == -2);
    ExpectError(0x0afff096ULL);
    EVP_PKEY_CTX_free_nid_postfix(dsa);

    auto* x25519 = EVP_PKEY_CTX_new_id_nid_postfix(LibreSsl3PkeyX25519, nullptr);
    Require(MethodControl(x25519, 2, 0, nullptr) == 1);
    Require(MethodControl(x25519, 1, 0, nullptr) == -2);
    EVP_PKEY_CTX_free_nid_postfix(x25519);

    auto* ed25519 = EVP_PKEY_CTX_new_id_nid_postfix(LibreSsl3PkeyEd25519, nullptr);
    Require(MethodControl(ed25519, 1, 0, nullptr) == 1);
    Require(MethodControl(ed25519, 1, 0, sha256) == 0);
    ExpectError(0x10fff08aULL);
    Require(MethodControl(ed25519, 7, 0, nullptr) == 1);
    Require(MethodControl(ed25519, 2, 0, nullptr) == -2);
    EVP_PKEY_CTX_free_nid_postfix(ed25519);
    Require(allocations.empty());
    Require(ERR_get_error_nid_postfix() == 0);
}

void ContextAllocationFailure() {
    failingCalloc = 0;
    Require(EVP_PKEY_CTX_new_id_nid_postfix(LibreSsl3PkeyRsa, nullptr) == nullptr);
    ExpectError(EvpCode(65));
    Require(allocations.empty());
}

void InitializationFailure() {
    for (const int keyType : {LibreSsl3PkeyRsa, LibreSsl3PkeyRsaPss}) {
        failingCalloc = 1;
        Require(EVP_PKEY_CTX_new_id_nid_postfix(keyType, nullptr) == nullptr);
        Require(failingCalloc == -1);
        Require(ERR_get_error_nid_postfix() == 0);
        Require(allocations.empty());
    }
}

} // namespace

int main() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Calloc_nid_no_patch), reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(Align_nid_no_patch), reinterpret_cast<void*>(Realign_nid_no_patch),
        reinterpret_cast<void*>(PosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    RsaContext();
    RsaPssContext();
    EcContext();
    EngineIgnored();
    UndefinedKeyType();
    UnsupportedKeyTypes();
    LibreSslOnlyContexts();
    LibreSslOnlyControls();
    ContextAllocationFailure();
    InitializationFailure();
    Require(allocations.empty());
    std::puts("LibreSSL3 EVP_PKEY_CTX_new_id checks passed");
    return 0;
}
