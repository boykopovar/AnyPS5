#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl3/include/PkeyMethod.hpp"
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
#include <source_location>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

std::unordered_map<void*, std::size_t> allocations;
int failingCalloc = -1;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 HKDF EVP_PKEY_CTX check failed at line %u\n", location.line());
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

constexpr int HkdfType = 1022;
constexpr int ControlDigest = 0x1000 + 3;
constexpr int ControlSalt = 0x1000 + 4;
constexpr int ControlKey = 0x1000 + 5;
constexpr int ControlInfo = 0x1000 + 6;
constexpr int ControlMode = 0x1000 + 7;
constexpr int ModeExtractOnly = 1;
constexpr int ModeExpandOnly = 2;

constexpr std::uint64_t EvpCode(std::uint64_t reason) { return 0x06fff000ULL | reason; }
constexpr std::uint64_t KdfCode(std::uint64_t reason) { return 0x34fff000ULL | reason; }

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

std::vector<unsigned char> Hex(const char* text) {
    std::vector<unsigned char> bytes;
    for (std::size_t i = 0; text[i] && text[i + 1]; i += 2) {
        bytes.push_back(static_cast<unsigned char>(std::stoi(std::string(text + i, 2), nullptr, 16)));
    }
    return bytes;
}

const std::vector<unsigned char> Secret = Hex("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b");
const std::vector<unsigned char> Salt = Hex("000102030405060708090a0b0c");
const std::vector<unsigned char> Info = Hex("f0f1f2f3f4f5f6f7f8f9");
const std::vector<unsigned char> Prk = Hex("077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5");
const std::vector<unsigned char> Okm = Hex("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865");

int Control(LibreSsl3PkeyContext* context, int command, int first, const void* second) {
    return EVP_PKEY_CTX_ctrl_nid_postfix(context, -1, LibreSsl3PkeyOperationDerive, command, first,
        const_cast<void*>(second));
}

void* Sha256() {
    return const_cast<EvpMd*>(EVP_sha256_nid_postfix());
}

LibreSsl3PkeyContext* DeriveContext() {
    auto* context = EVP_PKEY_CTX_new_id_nid_postfix(HkdfType, nullptr);
    Require(context != nullptr);
    Require(context->method == FindNativePkeyMethod_nid_no_patch(HkdfType));
    Require(context->data != nullptr);
    Require(EVP_PKEY_derive_init_nid_postfix(context) == 1);
    Require(context->operation == LibreSsl3PkeyOperationDerive);
    return context;
}

void Release(LibreSsl3PkeyContext* context) {
    EVP_PKEY_CTX_free_nid_postfix(context);
    Require(allocations.empty());
    Require(ERR_get_error_nid_postfix() == 0);
}

void ExtractAndExpand() {
    auto* context = DeriveContext();
    Require(Control(context, ControlDigest, 0, Sha256()) == 1);
    Require(Control(context, ControlSalt, static_cast<int>(Salt.size()), Salt.data()) == 1);
    Require(Control(context, ControlKey, static_cast<int>(Secret.size()), Secret.data()) == 1);
    Require(Control(context, ControlInfo, 4, Info.data()) == 1);
    Require(Control(context, ControlInfo, static_cast<int>(Info.size()) - 4, Info.data() + 4) == 1);
    std::vector<unsigned char> output(Okm.size(), 0);
    std::size_t length = output.size();
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 1);
    Require(length == Okm.size());
    Require(output == Okm);
    Release(context);
}

void ExtractOnly() {
    auto* context = DeriveContext();
    Require(Control(context, ControlMode, ModeExtractOnly, nullptr) == 1);
    Require(Control(context, ControlDigest, 0, Sha256()) == 1);
    Require(Control(context, ControlSalt, static_cast<int>(Salt.size()), Salt.data()) == 1);
    Require(Control(context, ControlKey, static_cast<int>(Secret.size()), Secret.data()) == 1);
    std::size_t length = 0;
    Require(EVP_PKEY_derive_nid_postfix(context, nullptr, &length) == 1);
    Require(length == Prk.size());
    std::vector<unsigned char> output(Prk.size(), 0);
    length = output.size();
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 1);
    Require(length == Prk.size());
    Require(output == Prk);
    Release(context);
}

void ExpandOnly() {
    auto* context = DeriveContext();
    Require(Control(context, ControlMode, ModeExpandOnly, nullptr) == 1);
    Require(Control(context, ControlDigest, 0, Sha256()) == 1);
    Require(Control(context, ControlKey, static_cast<int>(Prk.size()), Prk.data()) == 1);
    Require(Control(context, ControlInfo, static_cast<int>(Info.size()), Info.data()) == 1);
    std::vector<unsigned char> output(Okm.size(), 0);
    std::size_t length = output.size();
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 1);
    Require(output == Okm);
    Release(context);
}

void UnknownModeFails() {
    auto* context = DeriveContext();
    Require(Control(context, ControlMode, 3, nullptr) == 1);
    Require(Control(context, ControlDigest, 0, Sha256()) == 1);
    Require(Control(context, ControlKey, static_cast<int>(Secret.size()), Secret.data()) == 1);
    std::array<unsigned char, 32> output {};
    std::size_t length = output.size();
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 0);
    Require(ERR_get_error_nid_postfix() == 0);
    Release(context);
}

void MissingInputs() {
    auto* context = DeriveContext();
    std::array<unsigned char, 32> output {};
    std::size_t length = output.size();
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 0);
    ExpectError(KdfCode(105));
    Require(Control(context, ControlDigest, 0, Sha256()) == 1);
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 0);
    ExpectError(KdfCode(104));
    Release(context);
}

void DeriveInitClearsState() {
    auto* context = DeriveContext();
    Require(Control(context, ControlDigest, 0, Sha256()) == 1);
    Require(Control(context, ControlSalt, static_cast<int>(Salt.size()), Salt.data()) == 1);
    Require(Control(context, ControlKey, static_cast<int>(Secret.size()), Secret.data()) == 1);
    Require(allocations.size() == 4);
    Require(EVP_PKEY_derive_init_nid_postfix(context) == 1);
    Require(allocations.size() == 2);
    std::array<unsigned char, 32> output {};
    std::size_t length = output.size();
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 0);
    ExpectError(KdfCode(105));
    Release(context);
}

void ControlArguments() {
    auto* context = DeriveContext();
    Require(Control(context, ControlDigest, 0, nullptr) == 0);
    Require(Control(context, ControlSalt, 0, Salt.data()) == 1);
    Require(Control(context, ControlSalt, 4, nullptr) == 1);
    Require(Control(context, ControlSalt, -1, Salt.data()) == 0);
    Require(allocations.size() == 2);
    Require(Control(context, ControlKey, -1, Secret.data()) == 0);
    Require(Control(context, ControlKey, static_cast<int>(Secret.size()), Secret.data()) == 1);
    Require(allocations.size() == 3);
    Require(Control(context, ControlKey, 0, Secret.data()) == 0);
    Require(allocations.size() == 2);
    Require(Control(context, ControlInfo, 0, Info.data()) == 1);
    Require(Control(context, ControlInfo, 4, nullptr) == 1);
    Require(Control(context, ControlInfo, -1, Info.data()) == 0);
    std::vector<unsigned char> info(1024, 0x3c);
    Require(Control(context, ControlInfo, 1024, info.data()) == 1);
    Require(Control(context, ControlInfo, 1, info.data()) == 0);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(Control(context, 0x1000 + 8, 0, nullptr) == -2);
    ExpectError(EvpCode(147));
    Require(Throws([&] { Control(context, ControlKey, 8, reinterpret_cast<void*>(std::uintptr_t {16})); }));
    Release(context);
}

void UnreadableSaltReplacement() {
    auto* context = DeriveContext();
    Require(Control(context, ControlSalt, static_cast<int>(Salt.size()), Salt.data()) == 1);
    Require(allocations.size() == 3);
    Require(Throws([&] { Control(context, ControlSalt, 8, reinterpret_cast<void*>(std::uintptr_t {16})); }));
    Require(allocations.size() == 2);
    Release(context);
}

void ControlBeforeDeriveInit() {
    auto* context = EVP_PKEY_CTX_new_id_nid_postfix(HkdfType, nullptr);
    Require(context != nullptr);
    Require(Control(context, ControlDigest, 0, Sha256()) == -1);
    ExpectError(EvpCode(149));
    Require(EVP_PKEY_derive_init_nid_postfix(context) == 1);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, -1, LibreSsl3PkeyOperationTypeSignature, ControlDigest, 0,
        Sha256()) == -1);
    ExpectError(EvpCode(148));
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, LibreSsl3PkeyRsa, LibreSsl3PkeyOperationDerive, ControlDigest, 0,
        Sha256()) == -1);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(EVP_PKEY_CTX_ctrl_nid_postfix(context, HkdfType, LibreSsl3PkeyOperationDerive, ControlDigest, 0,
        Sha256()) == 1);
    Release(context);
}

void OtherOperationsUnsupported() {
    auto* context = EVP_PKEY_CTX_new_id_nid_postfix(HkdfType, nullptr);
    Require(context != nullptr);
    Require(EVP_PKEY_sign_init_nid_postfix(context) == -2);
    ExpectError(EvpCode(150));
    Require(EVP_PKEY_encrypt_init_nid_postfix(context) == -2);
    ExpectError(EvpCode(150));
    Release(context);
}

void StateAllocationFailure() {
    failingCalloc = 1;
    Require(EVP_PKEY_CTX_new_id_nid_postfix(HkdfType, nullptr) == nullptr);
    Require(failingCalloc == -1);
    ExpectError(KdfCode(65));
    Require(allocations.empty());
}

} // namespace

int main() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate_nid_no_patch), reinterpret_cast<void*>(Free_nid_no_patch),
        reinterpret_cast<void*>(Calloc_nid_no_patch), reinterpret_cast<void*>(Reallocate_nid_no_patch),
        reinterpret_cast<void*>(Align_nid_no_patch), reinterpret_cast<void*>(Realign_nid_no_patch),
        reinterpret_cast<void*>(PosixAlign_nid_no_patch)};
    ApplicationHeapRegister_nid_no_patch(api.data());
    ExtractAndExpand();
    ExtractOnly();
    ExpandOnly();
    UnknownModeFails();
    MissingInputs();
    DeriveInitClearsState();
    ControlArguments();
    UnreadableSaltReplacement();
    ControlBeforeDeriveInit();
    OtherOperationsUnsupported();
    StateAllocationFailure();
    Require(allocations.empty());
    std::puts("LibreSSL3 HKDF EVP_PKEY_CTX checks passed");
    return 0;
}
