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

int LoadComponent(const Bignum* value, const mbedtls_mpi& order, mbedtls_mpi& out, const char* function) {
    if (!value) throw std::invalid_argument("ECDSA_do_verify requires signature components");
    Bignum local{};
    if (!GuestCopyIn_nid_no_patch(&local, value, sizeof(local))) GuestFault_nid_no_patch(function);
    if (local.top <= 0 || local.neg) return 0;
    if (!local.d) throw std::invalid_argument("ECDSA_do_verify: BIGNUM with words but no storage");
    const std::size_t orderWords = (mbedtls_mpi_size(&order) + sizeof(std::uint64_t) - 1) / sizeof(std::uint64_t);
    if (static_cast<std::size_t>(local.top) > orderWords) return 0;
    const std::size_t bytes = static_cast<std::size_t>(local.top) * sizeof(std::uint64_t);
    std::vector<unsigned char> words(bytes);
    if (!GuestCopyIn_nid_no_patch(words.data(), local.d, bytes)) GuestFault_nid_no_patch(function);
    if (mbedtls_mpi_read_binary_le(&out, words.data(), bytes) != 0)
        return -1;
    return mbedtls_mpi_cmp_int(&out, 0) > 0 && mbedtls_mpi_cmp_mpi(&out, &order) < 0 ? 1 : 0;
}

}

extern "C" {

int APS5_VABI ECDSA_do_verify_nid_postfix(const unsigned char* digest, int digestLength,
                                           const LibreSsl3EcdsaSig* signature, EcKey* key) {
    if (!key) throw std::invalid_argument("ECDSA_do_verify requires a key");
    EcGroup* group = nullptr;
    EcPoint* publicKey = nullptr;
    if (!GuestCopyIn_nid_no_patch(&group, &key->group, sizeof(group)) ||
        !GuestCopyIn_nid_no_patch(&publicKey, &key->publicKey, sizeof(publicKey))) {
        GuestFault_nid_no_patch(__func__);
    }
    if (!group || !publicKey || !signature) return -1;
    LibreSsl3EcdsaSig localSignature{};
    if (!GuestCopyIn_nid_no_patch(&localSignature, signature, sizeof(localSignature))) GuestFault_nid_no_patch(__func__);
    const mbedtls_mpi& order = group->group.N;
    Mpi r;
    Mpi s;
    int loaded = LoadComponent(static_cast<const Bignum*>(localSignature.r), order, r.value, __func__);
    if (loaded <= 0) return loaded;
    loaded = LoadComponent(static_cast<const Bignum*>(localSignature.s), order, s.value, __func__);
    if (loaded <= 0) return loaded;
    if (digestLength < 0) return -1;
    if (!digest && digestLength > 0) throw std::invalid_argument("ECDSA_do_verify requires a digest");
    std::vector<unsigned char> localDigest;
    const unsigned char* digestData = nullptr;
    if (digestLength > 0) {
        localDigest.resize(static_cast<std::size_t>(digestLength));
        if (!GuestCopyIn_nid_no_patch(localDigest.data(), digest, localDigest.size())) GuestFault_nid_no_patch(__func__);
        digestData = localDigest.data();
    }
    const int result = mbedtls_ecdsa_verify(&group->group, digestData, static_cast<std::size_t>(digestLength),
                                            &publicKey->point, &r.value, &s.value);
    if (result == 0) return 1;
    if (result == MBEDTLS_ERR_ECP_VERIFY_FAILED) return 0;
    return -1;
}

}
