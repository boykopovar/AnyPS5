#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include "prx/libc/include/general/VabiMacros.hpp"

#include <array>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <source_location>
#include <stdexcept>

namespace {

constexpr int P256Nid = 415;

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL EC_KEY_set_private_key check failed at line %u\n", location.line());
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

Bignum* MakeBignum(const unsigned char* bytes, int length) {
    Bignum* value = BN_bin2bn_nid_postfix(bytes, length, nullptr);
    Require(value != nullptr);
    return value;
}

void RequireBytes(const Bignum* value, const unsigned char* expected, std::size_t length) {
    Require(value != nullptr);
    unsigned char buffer[64];
    const int written = BN_bn2bin_nid_postfix(value, buffer);
    Require(written == static_cast<int>(length));
    Require(length == 0 || std::memcmp(buffer, expected, length) == 0);
}

void TestWithoutGroup() {
    EcKey* key = EC_KEY_new_nid_postfix();
    Require(key != nullptr);
    const unsigned char firstBytes[] = {0x12, 0x34};
    Bignum* first = MakeBignum(firstBytes, sizeof(firstBytes));
    Require(EC_KEY_set_private_key_nid_postfix(key, first) == 1);
    const Bignum* cached = EC_KEY_get0_private_key_nid_postfix(key);
    Require(cached != nullptr && cached != first);
    RequireBytes(cached, firstBytes, sizeof(firstBytes));

    const unsigned char secondBytes[] = {0x05, 0x06, 0x07};
    Bignum* second = MakeBignum(secondBytes, sizeof(secondBytes));
    Require(EC_KEY_set_private_key_nid_postfix(key, second) == 1);
    const Bignum* replaced = EC_KEY_get0_private_key_nid_postfix(key);
    Require(replaced != nullptr);
    RequireBytes(replaced, secondBytes, sizeof(secondBytes));

    EcGroup* group = EC_GROUP_new_by_curve_name_nid_postfix(P256Nid);
    Require(group != nullptr);
    Require(EC_KEY_set_group_nid_postfix(key, group) == 1);
    Require(EC_KEY_get0_private_key_nid_postfix(key) == replaced);
    RequireBytes(replaced, secondBytes, sizeof(secondBytes));
    EC_GROUP_free_nid_postfix(group);
    Require(EC_KEY_generate_key_nid_postfix(key) == 1);
    Require(EC_KEY_get0_private_key_nid_postfix(key) == replaced);
    Require(EC_KEY_check_key_nid_postfix(key) == 1);

    Require(EC_KEY_set_private_key_nid_postfix(key, nullptr) == 0);
    Require(EC_KEY_get0_private_key_nid_postfix(key) == nullptr);
    BN_free_nid_postfix(first);
    BN_free_nid_postfix(second);
    EC_KEY_free_nid_postfix(key);
}

void TestWithGroup() {
    EcKey* key = EC_KEY_new_by_curve_name_nid_postfix(P256Nid);
    Require(key != nullptr);
    Require(EC_KEY_generate_key_nid_postfix(key) == 1);
    const Bignum* generated = EC_KEY_get0_private_key_nid_postfix(key);
    Require(generated != nullptr);
    unsigned char bytes[64];
    const int length = BN_bn2bin_nid_postfix(generated, bytes);
    Require(length > 0);
    Bignum* copy = MakeBignum(bytes, length);
    Require(EC_KEY_set_private_key_nid_postfix(key, copy) == 1);
    const Bignum* after = EC_KEY_get0_private_key_nid_postfix(key);
    Require(after != nullptr);
    RequireBytes(after, bytes, static_cast<std::size_t>(length));
    Require(EC_KEY_check_key_nid_postfix(key) == 1);
    BN_free_nid_postfix(copy);
    EC_KEY_free_nid_postfix(key);
}

void TestSignedAndZero() {
    EcKey* key = EC_KEY_new_nid_postfix();
    Require(key != nullptr);
    const unsigned char magnitude[] = {0x2a};
    Bignum* negative = MakeBignum(magnitude, sizeof(magnitude));
    negative->neg = 1;
    Require(EC_KEY_set_private_key_nid_postfix(key, negative) == 1);
    const Bignum* got = EC_KEY_get0_private_key_nid_postfix(key);
    Require(got != nullptr && got->neg == 1);
    Require(BN_num_bits_nid_postfix(got) == 6);
    RequireBytes(got, magnitude, sizeof(magnitude));

    Bignum* zero = BN_new_nid_postfix();
    Require(zero != nullptr);
    Require(EC_KEY_set_private_key_nid_postfix(key, zero) == 1);
    got = EC_KEY_get0_private_key_nid_postfix(key);
    Require(got != nullptr && got->top == 0);
    RequireBytes(got, nullptr, 0);
    BN_free_nid_postfix(negative);
    BN_free_nid_postfix(zero);
    EC_KEY_free_nid_postfix(key);
}

void TestInvalidPrivateRange() {
    EcKey* key = EC_KEY_new_by_curve_name_nid_postfix(P256Nid);
    Require(key != nullptr);
    Require(EC_KEY_generate_key_nid_postfix(key) == 1);
    Bignum* zero = BN_new_nid_postfix();
    Require(zero != nullptr);
    Require(EC_KEY_set_private_key_nid_postfix(key, zero) == 1);
    Require(EC_KEY_check_key_nid_postfix(key) == 0);
    Bignum* order = nullptr;
    Require(BN_hex2bn_nid_postfix(&order, "FFFFFFFF00000000FFFFFFFFFFFFFFFFBCE6FAADA7179E84F3B9CAC2FC632551") == 64);
    Require(order != nullptr);
    Require(EC_KEY_set_private_key_nid_postfix(key, order) == 1);
    Require(EC_KEY_check_key_nid_postfix(key) == 0);
    BN_free_nid_postfix(zero);
    BN_free_nid_postfix(order);
    EC_KEY_free_nid_postfix(key);
}

void TestNullKey() {
    const unsigned char bytes[] = {0x01};
    Bignum* value = MakeBignum(bytes, sizeof(bytes));
    RequireInvalidArgument([&] { EC_KEY_set_private_key_nid_postfix(nullptr, value); });
    RequireInvalidArgument([&] { EC_KEY_set_private_key_nid_postfix(nullptr, nullptr); });
    BN_free_nid_postfix(value);
}

}

int main() {
    InitializeHeap();
    TestWithoutGroup();
    TestWithGroup();
    TestSignedAndZero();
    TestInvalidPrivateRange();
    TestNullKey();
    std::puts("LibreSSL EC_KEY_set_private_key tests passed");
    return 0;
}
