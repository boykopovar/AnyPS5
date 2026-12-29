#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include "prx/libc/include/General.hpp"
#include "mbedtls/ecdsa.h"
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace {

struct Mpi {
    Mpi() { mbedtls_mpi_init(&value); }

    ~Mpi() { mbedtls_mpi_free(&value); }

    Mpi(const Mpi&) = delete;
    Mpi& operator=(const Mpi&) = delete;

    mbedtls_mpi value;
};

int LoadComponent(const Bignum* value, const mbedtls_mpi& order, mbedtls_mpi& out) {
    if (!value) throw std::invalid_argument("ECDSA_do_verify requires signature components");
    Bignum local{};
    if (!GuestCopyIn_nid_no_patch(&local, value, sizeof(local))) return -1;
    if (local.top <= 0 || local.neg) return 0;
    if (!local.d) throw std::invalid_argument("ECDSA_do_verify: BIGNUM with words but no storage");
    const std::size_t orderWords = (mbedtls_mpi_size(&order) + sizeof(std::uint64_t) - 1) / sizeof(std::uint64_t);
    if (static_cast<std::size_t>(local.top) > orderWords) return 0;
    const std::size_t bytes = static_cast<std::size_t>(local.top) * sizeof(std::uint64_t);
    std::vector<unsigned char> words(bytes);
    if (!GuestCopyIn_nid_no_patch(words.data(), local.d, bytes)) return -1;
    if (mbedtls_mpi_read_binary_le(&out, words.data(), bytes) != 0)
        return -1;
    return mbedtls_mpi_cmp_int(&out, 0) > 0 && mbedtls_mpi_cmp_mpi(&out, &order) < 0 ? 1 : 0;
}

}

extern "C" {

int APS5_VABI ECDSA_do_verify_nid_postfix(const unsigned char* digest, int digestLength,
                                           const LibreSsl3EcdsaSig* signature, EcKey* key) {
    if (!key) throw std::invalid_argument("ECDSA_do_verify requires a key");
    EcKey localKey{};
    if (!GuestCopyIn_nid_no_patch(&localKey, key, sizeof(localKey))) return -1;
    if (!localKey.group || !localKey.publicKey || !signature) return -1;
    LibreSsl3EcdsaSig localSignature{};
    if (!GuestCopyIn_nid_no_patch(&localSignature, signature, sizeof(localSignature))) return -1;
    const mbedtls_mpi& order = localKey.group->group.N;
    Mpi r;
    Mpi s;
    int loaded = LoadComponent(static_cast<const Bignum*>(localSignature.r), order, r.value);
    if (loaded <= 0) return loaded;
    loaded = LoadComponent(static_cast<const Bignum*>(localSignature.s), order, s.value);
    if (loaded <= 0) return loaded;
    if (digestLength < 0) return -1;
    if (!digest && digestLength > 0) throw std::invalid_argument("ECDSA_do_verify requires a digest");
    std::vector<unsigned char> localDigest;
    const unsigned char* digestData = nullptr;
    if (digestLength > 0) {
        localDigest.resize(static_cast<std::size_t>(digestLength));
        if (!GuestCopyIn_nid_no_patch(localDigest.data(), digest, localDigest.size())) return -1;
        digestData = localDigest.data();
    }
    const int result = mbedtls_ecdsa_verify(&localKey.group->group, digestData, static_cast<std::size_t>(digestLength),
                                            &localKey.publicKey->point, &r.value, &s.value);
    if (result == 0) return 1;
    if (result == MBEDTLS_ERR_ECP_VERIFY_FAILED) return 0;
    return -1;
}

}
