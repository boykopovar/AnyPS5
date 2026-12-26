#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <source_location>
#include <stdexcept>
#include <thread>

namespace {

constexpr int P256Nid = 415;
constexpr int Uncompressed = 4;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL EC_KEY_get0_private_key check failed at line %u\n", location.line());
    std::abort();
}

template<typename TAction>
void RequireInvalidArgument(TAction action, std::source_location location = std::source_location::current()) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    } catch (...) {
    }
    Require(false, location);
}

void RequireMatchesPublicKey(const EcKey* key, const Bignum* privateKey) {
    const EcGroup* group = EC_KEY_get0_group_nid_postfix(key);
    Require(group != nullptr);
    EcPoint* derived = EC_POINT_new_nid_postfix(group);
    Require(derived != nullptr);
    Require(EC_POINT_mul_nid_postfix(group, derived, privateKey, nullptr, nullptr, nullptr) == 1);
    unsigned char derivedEncoding[256];
    unsigned char publicEncoding[256];
    const std::size_t derivedLength = EC_POINT_point2oct_nid_postfix(group, derived, Uncompressed, derivedEncoding, sizeof(derivedEncoding), nullptr);
    const std::size_t publicLength = EC_POINT_point2oct_nid_postfix(group, EC_KEY_get0_public_key_nid_postfix(key), Uncompressed, publicEncoding, sizeof(publicEncoding), nullptr);
    Require(derivedLength > 0 && derivedLength == publicLength);
    Require(std::memcmp(derivedEncoding, publicEncoding, derivedLength) == 0);
    EC_POINT_free_nid_postfix(derived);
}

void* APS5_VABI Allocate(std::size_t size) { return std::malloc(size ? size : 1); }
void APS5_VABI Release(void* pointer) { std::free(pointer); }
void* APS5_VABI Callocate(std::size_t count, std::size_t size) { return std::calloc(count ? count : 1, size ? size : 1); }
void* APS5_VABI Reallocate(void* pointer, std::size_t size) { if (!pointer) return Allocate(size); return std::realloc(pointer, size); }
void* APS5_VABI Align(std::size_t, std::size_t) { throw std::runtime_error("unexpected aligned allocation"); }
void* APS5_VABI Realign(void*, std::size_t) { throw std::runtime_error("unexpected aligned reallocation"); }
int APS5_VABI PosixAlign(void**, std::size_t, std::size_t) { throw std::runtime_error("unexpected posix_memalign"); }

void InitializeHeap() {
    std::array<void*, 10> api{reinterpret_cast<void*>(Allocate), reinterpret_cast<void*>(Release),
        reinterpret_cast<void*>(Callocate), reinterpret_cast<void*>(Reallocate), reinterpret_cast<void*>(Align),
        reinterpret_cast<void*>(Realign), reinterpret_cast<void*>(PosixAlign)};
    ApplicationHeapRegister_nid_no_patch(api.data());
}

void TestKeysWithoutPrivateKey() {
    EcKey* empty = EC_KEY_new_nid_postfix();
    Require(empty != nullptr);
    Require(EC_KEY_get0_private_key_nid_postfix(empty) == nullptr);
    EC_KEY_free_nid_postfix(empty);

    EcKey* named = EC_KEY_new_by_curve_name_nid_postfix(P256Nid);
    Require(named != nullptr);
    Require(EC_KEY_get0_private_key_nid_postfix(named) == nullptr);
    EC_KEY_free_nid_postfix(named);
}

void TestGeneratedKey() {
    EcKey* key = EC_KEY_new_by_curve_name_nid_postfix(P256Nid);
    Require(key != nullptr);
    Require(EC_KEY_generate_key_nid_postfix(key) == 1);
    const Bignum* privateKey = EC_KEY_get0_private_key_nid_postfix(key);
    Require(privateKey != nullptr);
    Require(EC_KEY_get0_private_key_nid_postfix(key) == privateKey);
    const int bits = BN_num_bits_nid_postfix(privateKey);
    Require(bits > 0 && bits <= 256);
    RequireMatchesPublicKey(key, privateKey);

    Require(EC_KEY_generate_key_nid_postfix(key) == 1);
    Require(BN_num_bits_nid_postfix(privateKey) > 0);
    RequireMatchesPublicKey(key, privateKey);
    Require(EC_KEY_get0_private_key_nid_postfix(key) == privateKey);
    EC_KEY_free_nid_postfix(key);
}

void TestConcurrentFirstCall() {
    for (int iteration = 0; iteration < 32; iteration++) {
        EcKey* key = EC_KEY_new_by_curve_name_nid_postfix(P256Nid);
        Require(key != nullptr);
        Require(EC_KEY_generate_key_nid_postfix(key) == 1);
        std::atomic<bool> start{false};
        const Bignum* first = nullptr;
        const Bignum* second = nullptr;
        const auto call = [&](const Bignum*& result) {
            while (!start.load(std::memory_order_acquire)) std::this_thread::yield();
            result = EC_KEY_get0_private_key_nid_postfix(key);
        };
        std::thread one(call, std::ref(first));
        std::thread two(call, std::ref(second));
        start.store(true, std::memory_order_release);
        one.join();
        two.join();
        Require(first != nullptr && first == second);
        RequireMatchesPublicKey(key, first);
        EC_KEY_free_nid_postfix(key);
    }
}

void TestNullKey() {
    RequireInvalidArgument([] { EC_KEY_get0_private_key_nid_postfix(nullptr); });
}

}

int main() {
    InitializeHeap();
    TestKeysWithoutPrivateKey();
    TestGeneratedKey();
    TestConcurrentFirstCall();
    TestNullKey();
    std::puts("LibreSSL EC_KEY_get0_private_key tests passed");
    return 0;
}
