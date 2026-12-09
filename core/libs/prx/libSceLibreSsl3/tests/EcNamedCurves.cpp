#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libc/include/Api.hpp"
#include "prx/libc/include/ApplicationHeap.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <source_location>
#include <string_view>
#include <vector>

namespace {

constexpr int EcType = 408;

struct CurveVector {
    int nid;
    const char* name;
    const char* oid;
    const char* spki;
    const char* pkcs8;
};

constexpr CurveVector Vectors[] {
    {409, "X9_62_prime192v1", "2a8648ce3d030101", "3049301306072a8648ce3d020106082a8648ce3d03010103320004188da80eb03090f67cbf20eb43a18800f4ff0afd82ff101207192b95ffc8da78631011ed6b24cdd573f977a11e794811", "3058020100301306072a8648ce3d020106082a8648ce3d030101043e303c020101040101a13403320004188da80eb03090f67cbf20eb43a18800f4ff0afd82ff101207192b95ffc8da78631011ed6b24cdd573f977a11e794811"},
    {713, "secp224r1", "2b81040021", "304e301006072a8648ce3d020106052b81040021033a0004b70e0cbd6bb4bf7f321390b94a03c1d356c21122343280d6115c1d21bd376388b5f723fb4c22dfe6cd4375a05a07476444d5819985007e34", "305d020100301006072a8648ce3d020106052b8104002104463044020101040101a13c033a0004b70e0cbd6bb4bf7f321390b94a03c1d356c21122343280d6115c1d21bd376388b5f723fb4c22dfe6cd4375a05a07476444d5819985007e34"},
    {714, "secp256k1", "2b8104000a", "3056301006072a8648ce3d020106052b8104000a0342000479be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798483ada7726a3c4655da4fbfc0e1108a8fd17b448a68554199c47d08ffb10d4b8", "3065020100301006072a8648ce3d020106052b8104000a044e304c020101040101a1440342000479be667ef9dcbbac55a06295ce870b07029bfcdb2dce28d959f2815b16f81798483ada7726a3c4655da4fbfc0e1108a8fd17b448a68554199c47d08ffb10d4b8"},
    {716, "secp521r1", "2b81040023", "30819b301006072a8648ce3d020106052b81040023038186000400c6858e06b70404e9cd9e3ecb662395b4429c648139053fb521f828af606b4d3dbaa14b5e77efe75928fe1dc127a2ffa8de3348b3c1856a429bf97e7e31c2e5bd66011839296a789a3bc0045c8a5fb42c7d1bd998f54449579b446817afbd17273e662c97ee72995ef42640c550b9013fad0761353c7086a272c24088be94769fd16650", "3081ad020100301006072a8648ce3d020106052b81040023048195308192020101040101a18189038186000400c6858e06b70404e9cd9e3ecb662395b4429c648139053fb521f828af606b4d3dbaa14b5e77efe75928fe1dc127a2ffa8de3348b3c1856a429bf97e7e31c2e5bd66011839296a789a3bc0045c8a5fb42c7d1bd998f54449579b446817afbd17273e662c97ee72995ef42640c550b9013fad0761353c7086a272c24088be94769fd16650"},
    {928, "brainpoolP256r1", "2b2403030208010107", "305a301406072a8648ce3d020106092b2403030208010107034200048bd2aeb9cb7e57cb2c4b482ffc81b7afb9de27e1e3bd23c23a4453bd9ace3262547ef835c3dac4fd97f8461a14611dc9c27745132ded8e545c1d54c72f046997", "3069020100301406072a8648ce3d020106092b2403030208010107044e304c020101040101a144034200048bd2aeb9cb7e57cb2c4b482ffc81b7afb9de27e1e3bd23c23a4453bd9ace3262547ef835c3dac4fd97f8461a14611dc9c27745132ded8e545c1d54c72f046997"},
    {934, "brainpoolP512r1", "2b240303020801010d", "30819b301406072a8648ce3d020106092b240303020801010d038182000481aee4bdd82ed9645a21322e9c4c6a9385ed9f70b5d916c1b43b62eef4d0098eff3b1f78e2d0d48d50d1687b93b97d5f7c6d5047406a5e688b352209bcb9f8227dde385d566332ecc0eabfa9cf7822fdf209f70024a57b1aa000c55b881f8111b2dcde494a5f485e5bca4bd88a2763aed1ca2b2fa8f0540678cd1e0f3ad80892", "3081ad020100301406072a8648ce3d020106092b240303020801010d04819130818e020101040101a18185038182000481aee4bdd82ed9645a21322e9c4c6a9385ed9f70b5d916c1b43b62eef4d0098eff3b1f78e2d0d48d50d1687b93b97d5f7c6d5047406a5e688b352209bcb9f8227dde385d566332ecc0eabfa9cf7822fdf209f70024a57b1aa000c55b881f8111b2dcde494a5f485e5bca4bd88a2763aed1ca2b2fa8f0540678cd1e0f3ad80892"},
};

void Require(bool condition, std::source_location location = std::source_location::current()) {
    if (condition) return;
    std::fprintf(stderr, "LibreSSL3 EC named curve check failed at line %u\n", static_cast<unsigned>(location.line()));
    std::abort();
}

std::vector<unsigned char> Hex(std::string_view text) {
    std::vector<unsigned char> bytes;
    for (std::size_t index = 0; index + 1 < text.size(); index += 2) {
        const char pair[3] = {text[index], text[index + 1], '\0'};
        bytes.push_back(static_cast<unsigned char>(std::strtoul(pair, nullptr, 16)));
    }
    return bytes;
}

std::vector<unsigned char> EncodePublic(LibreSsl3EvpPkey* key) {
    const int length = i2d_PUBKEY_nid_postfix(key, nullptr);
    Require(length > 0);
    std::vector<unsigned char> output(static_cast<std::size_t>(length));
    unsigned char* cursor = output.data();
    Require(i2d_PUBKEY_nid_postfix(key, &cursor) == length);
    Require(cursor == output.data() + length);
    return output;
}

void PublicKeys() {
    for (const auto& vector : Vectors) {
        const auto spki = Hex(vector.spki);
        const unsigned char* cursor = spki.data();
        LibreSsl3EvpPkey* key = d2i_PUBKEY_nid_postfix(nullptr, &cursor, static_cast<long>(spki.size()));
        Require(key != nullptr && key->type == EcType);
        Require(cursor == spki.data() + spki.size());
        const auto* ec = static_cast<const EcKey*>(key->key);
        Require(ec != nullptr && ec->group != nullptr && ec->group->curve.nid == vector.nid);
        Require(EncodePublic(key) == spki);
        Require(ERR_get_error_nid_postfix() == 0);
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    }
}

void PrivateKeys() {
    for (const auto& vector : Vectors) {
        const auto pkcs8 = Hex(vector.pkcs8);
        const unsigned char* cursor = pkcs8.data();
        auto* information = d2i_PKCS8_PRIV_KEY_INFO_nid_postfix(nullptr, &cursor, static_cast<long>(pkcs8.size()));
        Require(information != nullptr && cursor == pkcs8.data() + pkcs8.size());
        LibreSsl3EvpPkey* key = EVP_PKCS82PKEY_nid_postfix(information);
        Require(key != nullptr && key->type == EcType);
        PKCS8_PRIV_KEY_INFO_free_nid_postfix(information);
        Require(static_cast<const EcKey*>(key->key)->group->curve.nid == vector.nid);
        Require(EncodePublic(key) == Hex(vector.spki));
        auto* encoded = EVP_PKEY2PKCS8_nid_postfix(key);
        Require(encoded != nullptr);
        const int length = i2d_PKCS8_PRIV_KEY_INFO_nid_postfix(encoded, nullptr);
        Require(length == static_cast<int>(pkcs8.size()));
        std::vector<unsigned char> output(pkcs8.size());
        unsigned char* out = output.data();
        Require(i2d_PKCS8_PRIV_KEY_INFO_nid_postfix(encoded, &out) == length);
        Require(output == pkcs8);
        PKCS8_PRIV_KEY_INFO_free_nid_postfix(encoded);
        Require(ERR_get_error_nid_postfix() == 0);
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    }
}

void GeneratedKeys() {
    for (const auto& vector : Vectors) {
        EcKey* ec = EC_KEY_new_by_curve_name_nid_postfix(vector.nid);
        Require(ec != nullptr);
        Require(EC_KEY_generate_key_nid_postfix(ec) == 1);
        LibreSsl3EvpPkey* key = EVP_PKEY_new_nid_disambig1_nid_postfix();
        Require(key != nullptr && EVP_PKEY_assign_nid_postfix(key, EcType, ec) == 1);
        const auto spki = EncodePublic(key);
        const auto oid = Hex(vector.oid);
        Require(spki.size() > 24 + oid.size());
        Require(std::search(spki.begin(), spki.end(), oid.begin(), oid.end()) != spki.end());
        const unsigned char* cursor = spki.data();
        LibreSsl3EvpPkey* decoded = d2i_PUBKEY_nid_postfix(nullptr, &cursor, static_cast<long>(spki.size()));
        Require(decoded != nullptr && decoded->type == EcType);
        Require(static_cast<const EcKey*>(decoded->key)->group->curve.nid == vector.nid);
        Require(EncodePublic(decoded) == spki);
        EVP_PKEY_free_nid_disambig1_nid_postfix(decoded);
        EVP_PKEY_free_nid_disambig1_nid_postfix(key);
    }
    Require(ERR_get_error_nid_postfix() == 0);
}

constexpr std::uint64_t EcCode(std::uint64_t reason) { return 0x10fff000ULL | reason; }
constexpr std::uint64_t EvpCode(std::uint64_t reason) { return 0x06fff000ULL | reason; }
constexpr std::uint64_t X509Code(std::uint64_t reason) { return 0x0bfff000ULL | reason; }

void ExpectErrors(std::initializer_list<std::uint64_t> codes, std::source_location location = std::source_location::current()) {
    for (const auto code : codes) Require(ERR_get_error_nid_postfix() == code, location);
    Require(ERR_get_error_nid_postfix() == 0, location);
}

void CurvesWithoutGroup() {
    auto spki = Hex(Vectors[2].spki);
    const auto secp256k1 = Hex("2b8104000a");
    auto position = std::search(spki.begin(), spki.end(), secp256k1.begin(), secp256k1.end());
    Require(position != spki.end());
    position[4] = 0x06;
    const unsigned char* cursor = spki.data();
    bool unsettled = false;
    try {
        d2i_PUBKEY_nid_postfix(nullptr, &cursor, static_cast<long>(spki.size()));
    } catch (const std::exception& error) {
        unsettled = std::string_view(error.what()).find("not implemented") != std::string_view::npos;
    }
    Require(unsettled);
    ERR_clear_error_nid_postfix();
    position[4] = 0x01;
    cursor = spki.data();
    Require(d2i_PUBKEY_nid_postfix(nullptr, &cursor, static_cast<long>(spki.size())) == nullptr);
    ExpectErrors({EcCode(129), X509Code(125)});
    position[4] = 0x0b;
    cursor = spki.data();
    Require(d2i_PUBKEY_nid_postfix(nullptr, &cursor, static_cast<long>(spki.size())) == nullptr);
    ExpectErrors({X509Code(125)});
}

void PrivateKeyEncodingFlags() {
    const auto pkcs8 = Hex("301f020100301006072a8648ce3d020106052b8104002304083006020101040101");
    const unsigned char* cursor = pkcs8.data();
    auto* information = d2i_PKCS8_PRIV_KEY_INFO_nid_postfix(nullptr, &cursor, static_cast<long>(pkcs8.size()));
    Require(information != nullptr);
    LibreSsl3EvpPkey* key = EVP_PKCS82PKEY_nid_postfix(information);
    PKCS8_PRIV_KEY_INFO_free_nid_postfix(information);
    Require(key != nullptr);
    Require(EncodePublic(key) == Hex(Vectors[3].spki));
    auto* encoded = EVP_PKEY2PKCS8_nid_postfix(key);
    Require(encoded != nullptr);
    std::vector<unsigned char> output(pkcs8.size());
    unsigned char* out = output.data();
    Require(i2d_PKCS8_PRIV_KEY_INFO_nid_postfix(encoded, &out) == static_cast<int>(pkcs8.size()));
    Require(output == pkcs8);
    PKCS8_PRIV_KEY_INFO_free_nid_postfix(encoded);
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);

    EcKey* ec = EC_KEY_new_by_curve_name_nid_postfix(Vectors[3].nid);
    Require(ec != nullptr && EC_KEY_generate_key_nid_postfix(ec) == 1);
    EC_POINT_free_nid_postfix(ec->publicKey);
    ec->publicKey = nullptr;
    key = EVP_PKEY_new_nid_disambig1_nid_postfix();
    Require(key != nullptr && EVP_PKEY_assign_nid_postfix(key, EcType, ec) == 1);
    Require(EVP_PKEY2PKCS8_nid_postfix(key) == nullptr);
    ExpectErrors({EcCode(67), EcCode(16), EvpCode(146)});
    EVP_PKEY_free_nid_disambig1_nid_postfix(key);
}

void* APS5_VABI HeapAllocate(std::size_t size) { return std::malloc(size == 0 ? 1 : size); }
void APS5_VABI HeapRelease(void* pointer) { std::free(pointer); }
void* APS5_VABI HeapCallocate(std::size_t count, std::size_t size) { return std::calloc(count == 0 ? 1 : count, size == 0 ? 1 : size); }
void* APS5_VABI HeapReallocate(void* pointer, std::size_t size) { return std::realloc(pointer, size == 0 ? 1 : size); }
void* APS5_VABI UnexpectedAlign(std::size_t, std::size_t) { std::abort(); }
void* APS5_VABI UnexpectedRealign(void*, std::size_t, std::size_t) { std::abort(); }
int APS5_VABI UnexpectedPosixAlign(void**, std::size_t, std::size_t) { std::abort(); }

}

int main() {
    std::array<void*, 10> heapApi{
        reinterpret_cast<void*>(HeapAllocate),
        reinterpret_cast<void*>(HeapRelease),
        reinterpret_cast<void*>(HeapCallocate),
        reinterpret_cast<void*>(HeapReallocate),
        reinterpret_cast<void*>(UnexpectedAlign),
        reinterpret_cast<void*>(UnexpectedRealign),
        reinterpret_cast<void*>(UnexpectedPosixAlign),
    };
    ApplicationHeapRegister_nid_no_patch(heapApi.data());
    PublicKeys();
    PrivateKeys();
    GeneratedKeys();
    CurvesWithoutGroup();
    PrivateKeyEncodingFlags();
    std::puts("LibreSSL3 EC named curve key tests passed");
    return 0;
}
