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
    std::fprintf(stderr, "LibreSSL3 TLS1-PRF EVP_PKEY_CTX check failed at line %u\n", location.line());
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

constexpr int Tls1PrfType = 1055;
constexpr int ControlDigest = 0x1000 + 0;
constexpr int ControlSecret = 0x1000 + 1;
constexpr int ControlSeed = 0x1000 + 2;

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

const std::vector<unsigned char> Secret = Hex("9bbe436ba940f017b17652849a71db35");
const std::string Label = "test label";
const std::vector<unsigned char> Random = Hex("a0ba9f936cda311827a6f796ffd5198c");
const std::vector<unsigned char> Sha256Output = Hex(
    "e3f229ba727be17b8d122620557cd453c2aab21d07c3d495329b52d4e61edb5a6b301791e90d35c9c9a46b4e14baf9af0fa022f7077def17"
    "abfd3797c0564bab4fbc91666e9def9b97fce34f796789baa48082d122ee42c5a72e5a5110fff70187347b66");
const std::vector<unsigned char> Md5Sha1Output = Hex(
    "b2a202a89bc59ac172745f154605e4405487bed2ab10eac9f54cd118ae8b6838bdaf0ff7f1981a4c1b925b99239edeeb2889");

int Control(LibreSsl3PkeyContext* context, int command, int first, const void* second) {
    return EVP_PKEY_CTX_ctrl_nid_postfix(context, -1, LibreSsl3PkeyOperationDerive, command, first,
        const_cast<void*>(second));
}

void* Digest(const char* name) {
    return const_cast<void*>(EVP_get_digestbyname_nid_postfix(name));
}

LibreSsl3PkeyContext* DeriveContext() {
    auto* context = EVP_PKEY_CTX_new_id_nid_postfix(Tls1PrfType, nullptr);
    Require(context != nullptr);
    Require(context->method == FindNativePkeyMethod_nid_no_patch(Tls1PrfType));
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

void SetInputs(LibreSsl3PkeyContext* context, const char* digest, const std::vector<unsigned char>& secret) {
    Require(Control(context, ControlDigest, 0, Digest(digest)) == 1);
    Require(Control(context, ControlSecret, static_cast<int>(secret.size()), secret.data()) == 1);
}

void DerivesTls12Output() {
    for (const std::size_t length : {std::size_t {100}, std::size_t {32}, std::size_t {33}, std::size_t {1}}) {
        auto* context = DeriveContext();
        SetInputs(context, "SHA256", Secret);
        Require(Control(context, ControlSeed, static_cast<int>(Label.size()), Label.data()) == 1);
        Require(Control(context, ControlSeed, static_cast<int>(Random.size()), Random.data()) == 1);
        std::vector<unsigned char> output(length + 1, 0x5a);
        std::size_t written = length;
        Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &written) == 1);
        Require(written == length);
        Require(std::memcmp(output.data(), Sha256Output.data(), length) == 0);
        Require(output[length] == 0x5a);
        Release(context);
    }
}

void DerivesMd5Sha1Output() {
    std::vector<unsigned char> secret;
    for (unsigned char value = 1; value <= 13; ++value) secret.push_back(value);
    std::vector<unsigned char> seed;
    for (unsigned char value = 0x40; value < 0x54; ++value) seed.push_back(value);
    auto* context = DeriveContext();
    SetInputs(context, "MD5-SHA1", secret);
    Require(Control(context, ControlSeed, static_cast<int>(seed.size()), seed.data()) == 1);
    std::vector<unsigned char> output(Md5Sha1Output.size());
    std::size_t written = output.size();
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &written) == 1);
    Require(output == Md5Sha1Output);
    Release(context);
}

void MissingInputs() {
    auto* context = DeriveContext();
    std::array<unsigned char, 32> output {};
    std::size_t length = output.size();
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 0);
    ExpectError(KdfCode(105));
    Require(Control(context, ControlDigest, 0, Digest("SHA256")) == 1);
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 0);
    ExpectError(KdfCode(107));
    Require(Control(context, ControlSecret, static_cast<int>(Secret.size()), Secret.data()) == 1);
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 0);
    ExpectError(KdfCode(106));
    Require(Control(context, ControlSeed, static_cast<int>(Random.size()), Random.data()) == 1);
    Require(Control(context, ControlSecret, static_cast<int>(Secret.size()), Secret.data()) == 1);
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 0);
    ExpectError(KdfCode(106));
    Require(Control(context, ControlDigest, 0, nullptr) == 1);
    Require(EVP_PKEY_derive_nid_postfix(context, output.data(), &length) == 0);
    ExpectError(KdfCode(105));
    Release(context);
}

void ControlArguments() {
    auto* context = DeriveContext();
    Require(Control(context, ControlSecret, -1, Secret.data()) == 0);
    Require(Control(context, ControlSecret, static_cast<int>(Secret.size()), Secret.data()) == 1);
    Require(allocations.size() == 3);
    Require(Control(context, ControlSecret, 0, Secret.data()) == 0);
    Require(allocations.size() == 2);
    Require(Control(context, ControlSecret, 4, nullptr) == 0);
    Require(Control(context, ControlSeed, 0, Random.data()) == 1);
    Require(Control(context, ControlSeed, 4, nullptr) == 1);
    Require(Control(context, ControlSeed, -1, Random.data()) == 0);
    std::vector<unsigned char> seed(1024, 0x3c);
    Require(Control(context, ControlSeed, 1024, seed.data()) == 1);
    Require(Control(context, ControlSeed, 1, seed.data()) == 0);
    Require(ERR_get_error_nid_postfix() == 0);
    Require(Control(context, 0x1000 + 3, 0, nullptr) == -2);
    ExpectError(EvpCode(147));
    Require(Throws([&] { Control(context, ControlSecret, 8, reinterpret_cast<void*>(std::uintptr_t {16})); }));
    Require(Throws([&] { Control(context, ControlSeed, 8, reinterpret_cast<void*>(std::uintptr_t {16})); }));
    Release(context);
}

void InitializationFailure() {
    failingCalloc = 1;
    Require(EVP_PKEY_CTX_new_id_nid_postfix(Tls1PrfType, nullptr) == nullptr);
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
    DerivesTls12Output();
    DerivesMd5Sha1Output();
    MissingInputs();
    ControlArguments();
    InitializationFailure();
    std::puts("LibreSSL3 TLS1-PRF EVP_PKEY_CTX tests passed");
}
