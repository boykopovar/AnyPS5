#include "prx/libSceLibreSsl3/include/Api.hpp"
#include "prx/libSceLibreSsl/include/CipherList.hpp"
#include <array>
#include <cstdint>

namespace {

constexpr std::array<std::uint64_t, 22> RemovedSuites{
    0x03000009, 0x03000012, 0x03000013, 0x03000015, 0x0300001A, 0x03000032, 0x03000038, 0x03000040,
    0x03000044, 0x0300006A, 0x03000081, 0x03000083, 0x03000087, 0x030000A2, 0x030000A3, 0x030000BD,
    0x030000C3, 0x0300CC13, 0x0300CC14, 0x0300CC15, 0x0300FF85, 0x0300FF87
};

}

extern "C" int APS5_VABI SSL_CTX_set_cipher_list_nid_disambig1_nid_postfix(LibreSslCtx* ctx, const char* rules) {
    return LibreSslSetCipherList_nid_no_patch(ctx, rules, RemovedSuites.data(), RemovedSuites.size(), __func__);
}
