#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Ec.hpp"
#include <cstddef>

namespace {

std::size_t EncodedSize(std::size_t contentLength) {
    std::size_t size = 2 + contentLength;
    if (contentLength > 0x7f)
        for (std::size_t rest = contentLength; rest > 0; rest >>= 8) ++size;
    return size;
}

}

extern "C" int APS5_VABI ECDSA_size_nid_disambig1_nid_postfix(const EcKey* key) {
    if (key == nullptr || key->group == nullptr) return 0;
    const std::size_t integerSize = EncodedSize(mbedtls_mpi_bitlen(&key->group->group.N) / 8 + 1);
    return static_cast<int>(EncodedSize(2 * integerSize));
}
