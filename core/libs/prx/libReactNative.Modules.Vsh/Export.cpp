#include "prx/libc/include/general/ExportMacros.hpp"
#include "prx/libReactNative.Modules.Vsh/include/InventoryExports.hpp"
#include "prx/libc/include/General.hpp"
#include "prx/libSceLoginMgrServer/include/Api.hpp"
#include "prx/libSceLibreSsl/include/Api.hpp"
#include "prx/libSceHttp/include/Http.hpp"
#include "prx/libSceHttp2/include/Http2.hpp"
#include "prx/libSceNet/include/Net.hpp"
#include "prx/libSceNpManager/include/Api.hpp"
#include "prx/libSceNpWebApi2/include/Api.hpp"
#include "prx/libSceRemoteplay/include/Api.hpp"
#include "prx/libSceRtc/include/Rtc.hpp"
#include "prx/libSceShare/include/Api.hpp"
#include "prx/libSceSsl/include/Ssl.hpp"
#include "prx/libSceSsl/include/Ssl.hpp"
#include "prx/libSceSysmodule/include/Api.hpp"
#include <cstddef>
#include <cstdint>
#include <list>
#include <mutex>
#include <vector>

namespace {

struct NetState {
    std::mutex mutex;
    bool initialized = false;
    int netPool = 0;
    int sslId = 0;
    int httpId = 0;
};

NetState asmNetState;
NetState netState;

int InitializeNetState_nid_no_patch(NetState& state, const char* poolName) {
    std::lock_guard lock(state.mutex);
    if (state.initialized) return 0;
    const int pool = sceNetPoolCreate(poolName, 0x10000, 0);
    int result = pool;
    if (result >= 0) {
        state.netPool = pool;
        result = sceSslInit_nid_postfix(0x60000);
        if (result >= 0) {
            state.sslId = result;
            result = sceHttpInit_nid_postfix(pool, result, 0x20000);
            if (result >= 0) {
                state.httpId = result;
                state.initialized = true;
            }
        }
    }
    if (!state.initialized) {
        if (state.httpId >= 0) {
            sceHttpTerm_nid_postfix(state.httpId);
            state.httpId = -1;
        }
        if (state.sslId >= 0) {
            sceSslTerm_nid_postfix(state.sslId);
            state.sslId = -1;
        }
        if (state.netPool != 0) {
            sceNetPoolDestroy(state.netPool);
            state.netPool = -1;
        }
    }
    return result;
}

int TerminateNetState_nid_no_patch(NetState& state) {
    std::lock_guard lock(state.mutex);
    if (state.httpId >= 0) {
        sceHttpTerm_nid_postfix(state.httpId);
        state.httpId = -1;
    }
    if (state.sslId >= 0) {
        sceSslTerm_nid_postfix(state.sslId);
        state.sslId = -1;
    }
    if (state.netPool != 0) {
        sceNetPoolDestroy(state.netPool);
        state.netPool = -1;
    }
    state.initialized = false;
    return 0;
}

int NetHttpId_nid_no_patch(NetState& state) {
    std::lock_guard lock(state.mutex);
    return state.httpId;
}

constexpr int RN_NP_STATE_NULL_CALLBACK = static_cast<int>(0x81700504);

struct NpCallbackEntry {
    NpStateCallbackA callback;
    void* userdata;
};

struct NpState {
    std::mutex mutex;
    std::vector<NpCallbackEntry> callbacks;
    int npId = 0;
};

NpState& NpStateInstance_nid_no_patch() {
    static NpState state;
    return state;
}

void APS5_VABI NpStateForward_nid_no_patch(int userId, std::uint32_t state, void* /*unused*/) {
    NpState& current = NpStateInstance_nid_no_patch();
    std::lock_guard lock(current.mutex);
    for (const auto& entry : current.callbacks) entry.callback(userId, state, entry.userdata);
}

struct WebApiNetNode {
    int pool = -1;
    int ssl = -1;
    int http2 = -1;
};

struct WebApiContext {
    int http2Id = -1;
    int libCtxId = -1;
};

std::list<WebApiNetNode>& WebApiNetNodes_nid_no_patch() {
    static std::list<WebApiNetNode> nodes;
    return nodes;
}

std::list<WebApiContext>& WebApiContexts_nid_no_patch() {
    static std::list<WebApiContext> contexts;
    return contexts;
}

int WebApiNetCreate_nid_no_patch() {
    WebApiNetNode node;
    const int pool = sceNetPoolCreate("SceNpCommerce", 0x10000, 0);
    if (pool < 0) return pool;
    node.pool = pool;
    const int ssl = sceSslInit_nid_postfix(0x60000);
    if (ssl < 0) {
        sceNetPoolDestroy(node.pool);
        return ssl;
    }
    node.ssl = ssl;
    const int http2 = sceHttp2Init(pool, ssl, 0x80000, 2);
    if (http2 < 0) {
        if (node.ssl >= 0) sceSslTerm_nid_postfix(node.ssl);
        sceNetPoolDestroy(node.pool);
        return http2;
    }
    node.http2 = http2;
    WebApiNetNodes_nid_no_patch().push_back(node);
    return http2;
}

void WebApiNetDestroy_nid_no_patch(int http2) {
    auto& nodes = WebApiNetNodes_nid_no_patch();
    for (auto it = nodes.begin(); it != nodes.end(); ++it) {
        if (it->http2 != http2) continue;
        if (it->http2 >= 0) sceHttp2Term(it->http2);
        if (it->ssl >= 0) sceSslTerm_nid_postfix(it->ssl);
        if (it->pool != 0) sceNetPoolDestroy(it->pool);
        nodes.erase(it);
        return;
    }
}

}

namespace {

constexpr int RN_REMOTEPLAY_ERROR_INVALID_ARG = static_cast<int>(0x80FC0001);
constexpr int RN_REMOTEPLAY_ERROR_UNEXPECTED_STATUS = static_cast<int>(0x80FC0005);
constexpr int RN_EVP_CTRL_GCM_SET_IVLEN = 0x9;
constexpr int RN_EVP_CTRL_GCM_GET_TAG = 0x10;
constexpr int RN_EVP_CTRL_GCM_SET_TAG = 0x11;
constexpr int RN_GCM_IV_LENGTH = 12;
constexpr int RN_GCM_TAG_LENGTH = 16;
constexpr int RN_RSA_NO_PADDING = 3;
constexpr int RN_RSA_OAEP_OVERHEAD = 66;

bool StageIn_nid_no_patch(std::vector<unsigned char>& staged, const unsigned char* guest, std::size_t size) {
    if (!guest) return false;
    if (size == 0) {
        staged.clear();
        return true;
    }
    try {
        staged.assign(size, 0);
    } catch (const std::exception&) {
        return false;
    }
    return GuestCopyIn_nid_no_patch(staged.data(), guest, size);
}

bool Mgf1Sha256_nid_no_patch(unsigned char* out, int outLength, const unsigned char* seed, int seedLength) {
    Sha256Context context;
    unsigned char digest[32];
    std::uint32_t counter = 0;
    int done = 0;
    while (done < outLength) {
        unsigned char encoded[4];
        encoded[0] = static_cast<unsigned char>(counter >> 24);
        encoded[1] = static_cast<unsigned char>(counter >> 16);
        encoded[2] = static_cast<unsigned char>(counter >> 8);
        encoded[3] = static_cast<unsigned char>(counter);
        if (SHA256_Init_nid_postfix(&context) != 1 ||
            SHA256_Update_nid_postfix(&context, seed, static_cast<std::size_t>(seedLength)) != 1 ||
            SHA256_Update_nid_postfix(&context, encoded, sizeof(encoded)) != 1 ||
            SHA256_Final_nid_postfix(digest, &context) != 1) {
            return false;
        }
        int take = outLength - done;
        if (take > 32) take = 32;
        for (int i = 0; i < take; ++i) out[done + i] = digest[i];
        done += take;
        ++counter;
    }
    return true;
}

bool Hs256Mac_nid_no_patch(unsigned char tag[16], const unsigned char* hmacKey, const unsigned char* partA, int partALength, const unsigned char* partB, const unsigned char* partC, int partCLength) {
    HmacContext context;
    HMAC_CTX_init_nid_postfix(&context);
    unsigned char lengthBytes[8];
    const std::uint64_t bitLength = static_cast<std::uint64_t>(static_cast<std::uint32_t>(partALength)) * 8u;
    for (int i = 0; i < 8; ++i) lengthBytes[i] = static_cast<unsigned char>(bitLength >> ((7 - i) * 8));
    unsigned char digest[32];
    std::uint32_t digestLength = 0;
    const bool ok = HMAC_Init_ex_nid_postfix(&context, hmacKey, 16, EVP_sha256_nid_postfix(), nullptr) == 1 &&
        HMAC_Update_nid_postfix(&context, partA, static_cast<std::size_t>(partALength)) == 1 &&
        HMAC_Update_nid_postfix(&context, partB, 16) == 1 &&
        HMAC_Update_nid_postfix(&context, partC, static_cast<std::size_t>(partCLength)) == 1 &&
        HMAC_Update_nid_postfix(&context, lengthBytes, sizeof(lengthBytes)) == 1 &&
        HMAC_Final_nid_postfix(&context, digest, &digestLength) == 1;
    HMAC_CTX_cleanup_nid_postfix(&context);
    if (!ok) return false;
    for (int i = 0; i < 16; ++i) tag[i] = digest[i];
    return true;
}

bool OaepEncode_nid_no_patch(unsigned char* em, int keyLength, const unsigned char* in, int inLength) {
    static const unsigned char empty = 0;
    if (inLength > keyLength - RN_RSA_OAEP_OVERHEAD) return false;
    const int dbLength = keyLength - 33;
    std::vector<unsigned char> db(static_cast<std::size_t>(dbLength), 0);
    std::vector<unsigned char> seed(32, 0);
    Sha256Context context;
    if (SHA256_Init_nid_postfix(&context) != 1 ||
        SHA256_Update_nid_postfix(&context, &empty, 0) != 1 ||
        SHA256_Final_nid_postfix(db.data(), &context) != 1 ||
        RAND_bytes_nid_postfix(seed.data(), 32) != 1) {
        return false;
    }
    for (int i = 0; i < inLength; ++i) db[dbLength - inLength + i] = in[i];
    db[dbLength - inLength - 1] = 0x01;
    std::vector<unsigned char> masked(static_cast<std::size_t>(dbLength), 0);
    if (!Mgf1Sha256_nid_no_patch(masked.data(), dbLength, seed.data(), 32)) return false;
    for (int i = 0; i < dbLength; ++i) masked[i] ^= db[i];
    unsigned char maskedSeed[32];
    if (!Mgf1Sha256_nid_no_patch(maskedSeed, 32, masked.data(), dbLength)) return false;
    em[0] = 0;
    for (int i = 0; i < 32; ++i) em[1 + i] = static_cast<unsigned char>(seed[i] ^ maskedSeed[i]);
    for (int i = 0; i < dbLength; ++i) em[33 + i] = masked[i];
    return true;
}

int OaepDecode_nid_no_patch(unsigned char* out, const unsigned char* em, int keyLength) {
    static const unsigned char empty = 0;
    if (keyLength < 67) return 0;
    std::vector<unsigned char> seed(32, 0);
    std::vector<unsigned char> db(static_cast<std::size_t>(keyLength - 33), 0);
    if (!Mgf1Sha256_nid_no_patch(seed.data(), 32, em + 33, keyLength - 33)) return 0;
    for (int i = 0; i < 32; ++i) seed[i] ^= em[1 + i];
    if (!Mgf1Sha256_nid_no_patch(db.data(), keyLength - 33, seed.data(), 32)) return 0;
    for (int i = 0; i < keyLength - 33; ++i) db[i] ^= em[33 + i];
    Sha256Context context;
    unsigned char expected[32];
    if (SHA256_Init_nid_postfix(&context) != 1 ||
        SHA256_Update_nid_postfix(&context, &empty, 0) != 1 ||
        SHA256_Final_nid_postfix(expected, &context) != 1) {
        return 0;
    }
    unsigned int difference = 0;
    for (int i = 0; i < 16; ++i) difference |= static_cast<unsigned int>(db[i] ^ expected[i]);
    if (difference != 0) return 0;
    int index = 32;
    const int end = keyLength - 33;
    int found = 0;
    for (; index < end; ++index) {
        const unsigned char byte = db[index];
        if (byte == 0) continue;
        if (byte == 0x01) {
            found = 1;
            ++index;
            break;
        }
        return 0;
    }
    if (!found) return 0;
    const int length = end - index;
    if (length == 0) return 0;
    for (int i = 0; i < length; ++i) out[i] = db[index + i];
    return length;
}

LibreSslRsa* RsaFromParts_nid_no_patch(const std::vector<unsigned char>& n, const std::vector<unsigned char>& e, const std::vector<unsigned char>& d, const std::vector<unsigned char>& p, const std::vector<unsigned char>& q, const std::vector<unsigned char>& dp, const std::vector<unsigned char>& dq, const std::vector<unsigned char>& qinv, bool requirePrivate) {
    LibreSslRsa* rsa = RSA_new_nid_postfix();
    if (!rsa) return nullptr;
    rsa->n = BN_bin2bn_nid_postfix(n.empty() ? nullptr : n.data(), static_cast<int>(n.size()), nullptr);
    rsa->e = BN_bin2bn_nid_postfix(e.empty() ? nullptr : e.data(), static_cast<int>(e.size()), nullptr);
    rsa->d = BN_bin2bn_nid_postfix(d.empty() ? nullptr : d.data(), static_cast<int>(d.size()), nullptr);
    rsa->p = BN_bin2bn_nid_postfix(p.empty() ? nullptr : p.data(), static_cast<int>(p.size()), nullptr);
    rsa->q = BN_bin2bn_nid_postfix(q.empty() ? nullptr : q.data(), static_cast<int>(q.size()), nullptr);
    rsa->dmp1 = BN_bin2bn_nid_postfix(dp.empty() ? nullptr : dp.data(), static_cast<int>(dp.size()), nullptr);
    rsa->dmq1 = BN_bin2bn_nid_postfix(dq.empty() ? nullptr : dq.data(), static_cast<int>(dq.size()), nullptr);
    rsa->iqmp = BN_bin2bn_nid_postfix(qinv.empty() ? nullptr : qinv.data(), static_cast<int>(qinv.size()), nullptr);
    if (!rsa->n || !rsa->e || (requirePrivate && !rsa->d)) {
        RSA_free_nid_postfix(rsa);
        return nullptr;
    }
    return rsa;
}

}

extern "C" {

int APS5_VABI CreateWebApiLibCtx() {
    auto& contexts = WebApiContexts_nid_no_patch();
    WebApiContext fresh;
    fresh.http2Id = WebApiNetCreate_nid_no_patch();
    if (fresh.http2Id < 0) return fresh.http2Id;
    NpWebApi2IntInitializeArgs init{};
    init.lib_http_ctx_id = fresh.http2Id;
    init.pool_size = 0x20000;
    init.name = "SceReactNativeModulesVsh";
    init.struct_size = sizeof(NpWebApi2IntInitializeArgs);
    const int libCtx = sceNpWebApi2IntInitialize(&init);
    if (libCtx < 0) return libCtx;
    fresh.libCtxId = libCtx;
    contexts.push_back(fresh);
    return libCtx;
}

int CbcCrypt_nid_no_patch(unsigned char* out, const unsigned char* in, int inLength, const unsigned char* key, const unsigned char* iv, bool encrypt) {
    LibreSslEvpCipherCtx* ctx = EVP_CIPHER_CTX_new_nid_postfix();
    if (!ctx) return 0;
    const LibreSslEvpCipher* cipher =
        reinterpret_cast<const LibreSslEvpCipher*>(EVP_aes_128_cbc_nid_postfix());
    int length = 0;
    bool ok = encrypt ? EVP_EncryptInit_ex_nid_postfix(ctx, cipher, nullptr, nullptr, nullptr) == 1
                      : EVP_DecryptInit_ex_nid_postfix(ctx, cipher, nullptr, nullptr, nullptr) == 1;
    if (ok) ok = encrypt ? EVP_EncryptInit_ex_nid_postfix(ctx, nullptr, nullptr, key, iv) == 1
                         : EVP_DecryptInit_ex_nid_postfix(ctx, nullptr, nullptr, key, iv) == 1;
    if (ok) ok = encrypt ? EVP_EncryptUpdate_nid_postfix(ctx, out, &length, in, inLength) == 1
                         : EVP_DecryptUpdate_nid_postfix(ctx, out, &length, in, inLength) == 1;
    int total = 0;
    if (ok) {
        total = length;
        ok = encrypt ? EVP_EncryptFinal_ex_nid_postfix(ctx, out + total, &length) == 1
                     : EVP_DecryptFinal_ex_nid_postfix(ctx, out + total, &length) == 1;
        if (ok) total += length;
    }
    EVP_CIPHER_CTX_free_nid_postfix(ctx);
    return ok ? total : 0;
}

int GcmCrypt_nid_no_patch(unsigned char* out, unsigned char* tag, const unsigned char* in, int inLength, const unsigned char* aad, int aadLength, const unsigned char* key, const unsigned char* iv, bool encrypt) {
    LibreSslEvpCipherCtx* ctx = EVP_CIPHER_CTX_new_nid_postfix();
    if (!ctx) return 0;
    int length = 0;
    bool ok = encrypt ? EVP_EncryptInit_ex_nid_postfix(ctx, EVP_aes_128_gcm_nid_postfix(), nullptr, nullptr, nullptr) == 1
                      : EVP_DecryptInit_ex_nid_postfix(ctx, EVP_aes_128_gcm_nid_postfix(), nullptr, nullptr, nullptr) == 1;
    if (ok) ok = EVP_CIPHER_CTX_ctrl_nid_postfix(ctx, RN_EVP_CTRL_GCM_SET_IVLEN, RN_GCM_IV_LENGTH, nullptr) == 1;
    if (ok) ok = encrypt ? EVP_EncryptInit_ex_nid_postfix(ctx, nullptr, nullptr, key, iv) == 1
                         : EVP_DecryptInit_ex_nid_postfix(ctx, nullptr, nullptr, key, iv) == 1;
    if (ok) ok = encrypt ? EVP_EncryptUpdate_nid_postfix(ctx, nullptr, &length, aad, aadLength) == 1
                         : EVP_DecryptUpdate_nid_postfix(ctx, nullptr, &length, aad, aadLength) == 1;
    if (ok) ok = encrypt ? EVP_EncryptUpdate_nid_postfix(ctx, out, &length, in, inLength) == 1
                         : EVP_DecryptUpdate_nid_postfix(ctx, out, &length, in, inLength) == 1;
    int total = 0;
    if (ok) {
        total = length;
        if (encrypt) {
            ok = EVP_EncryptFinal_ex_nid_postfix(ctx, out + total, &length) == 1;
            if (ok) {
                total += length;
                ok = EVP_CIPHER_CTX_ctrl_nid_postfix(ctx, RN_EVP_CTRL_GCM_GET_TAG, RN_GCM_TAG_LENGTH, tag) == 1;
            }
        } else {
            ok = EVP_CIPHER_CTX_ctrl_nid_postfix(ctx, RN_EVP_CTRL_GCM_SET_TAG, RN_GCM_TAG_LENGTH, tag) == 1;
            if (ok) {
                ok = EVP_DecryptFinal_ex_nid_postfix(ctx, out + total, &length) == 1;
                if (ok) total += length;
            }
        }
    }
    EVP_CIPHER_CTX_free_nid_postfix(ctx);
    return ok ? total : 0;
}

int HmacSha256_nid_no_patch(unsigned char* out, const unsigned char* data, int dataLength, const unsigned char* key, int keyLength) {
    std::uint32_t length = 0x20;
    return HMAC_nid_postfix(EVP_sha256_nid_postfix(), key, keyLength, data, static_cast<std::size_t>(dataLength), out, &length) == out ? 1 : 0;
}

int APS5_VABI CryptographyDecryptAES128CBC(unsigned char* out, const unsigned char* in, int inLength, const unsigned char* key, const unsigned char* iv) {
    if (!out || !in || !key || !iv || inLength < 0) return 0;
    std::vector<unsigned char> hostIn, hostKey, hostIv, hostOut(static_cast<std::size_t>(inLength) + 32, 0);
    if (!StageIn_nid_no_patch(hostIn, in, static_cast<std::size_t>(inLength)) ||
        !StageIn_nid_no_patch(hostKey, key, 16) || !StageIn_nid_no_patch(hostIv, iv, 16)) {
        return 0;
    }
    const int total = CbcCrypt_nid_no_patch(hostOut.data(), hostIn.data(), inLength, hostKey.data(), hostIv.data(), false);
    if (total == 0 || !GuestCopyOut_nid_no_patch(out, hostOut.data(), static_cast<std::size_t>(total))) return 0;
    return total;
}

int APS5_VABI CryptographyDecryptAES128CBC_HS256(unsigned char* out, const unsigned char* in, int inLength, const unsigned char* authData, int authDataLength, const unsigned char* keyMaterial, const unsigned char* hmacKey, const unsigned char* tag) {
    if (!out || !in || !authData || !keyMaterial || !hmacKey || !tag || inLength < 0 || authDataLength < 0) return 0;
    std::vector<unsigned char> hostIn, hostAuth, hostKey, hostHmac, hostTag, hostOut;
    if (!StageIn_nid_no_patch(hostIn, in, static_cast<std::size_t>(inLength)) ||
        !StageIn_nid_no_patch(hostAuth, authData, static_cast<std::size_t>(authDataLength)) ||
        !StageIn_nid_no_patch(hostKey, keyMaterial, 32) ||
        !StageIn_nid_no_patch(hostHmac, hmacKey, 16) ||
        !StageIn_nid_no_patch(hostTag, tag, 16)) {
        return 0;
    }
    hostOut.assign(static_cast<std::size_t>(inLength) + 32, 0);
    unsigned char computed[16];
    if (!Hs256Mac_nid_no_patch(computed, hostHmac.data(), hostAuth.data(), authDataLength, hostHmac.data(), hostIn.data(), inLength)) return 0;
    unsigned int difference = 0;
    for (int i = 0; i < 16; ++i) difference |= static_cast<unsigned int>(computed[i] ^ hostTag[i]);
    if (difference != 0) return 0;
    const int total = CbcCrypt_nid_no_patch(hostOut.data(), hostIn.data(), inLength, hostKey.data() + 16, hostHmac.data(), false);
    if (total == 0 || !GuestCopyOut_nid_no_patch(out, hostOut.data(), static_cast<std::size_t>(total))) return 0;
    return total;
}

int APS5_VABI CryptographyDecryptAES128GCM(unsigned char* out, const unsigned char* in, int inLength, const unsigned char* aad, int aadLength, const unsigned char* key, const unsigned char* iv, const unsigned char* tag) {
    if (!out || !in || !aad || !key || !iv || !tag || inLength < 0 || aadLength < 0) return 0;
    std::vector<unsigned char> hostIn, hostAad, hostKey, hostIv, hostTag, hostOut;
    if (!StageIn_nid_no_patch(hostIn, in, static_cast<std::size_t>(inLength)) ||
        !StageIn_nid_no_patch(hostAad, aad, static_cast<std::size_t>(aadLength)) ||
        !StageIn_nid_no_patch(hostKey, key, 16) || !StageIn_nid_no_patch(hostIv, iv, 16) ||
        !StageIn_nid_no_patch(hostTag, tag, 16)) {
        return 0;
    }
    hostOut.assign(static_cast<std::size_t>(inLength) + 32, 0);
    const int total = GcmCrypt_nid_no_patch(hostOut.data(), hostTag.data(), hostIn.data(), inLength, hostAad.data(), aadLength, hostKey.data(), hostIv.data(), false);
    if (total == 0 || !GuestCopyOut_nid_no_patch(out, hostOut.data(), static_cast<std::size_t>(total))) return 0;
    return total;
}

int APS5_VABI CryptographyEncryptAES128CBC(unsigned char* out, const unsigned char* in, int inLength, const unsigned char* key, const unsigned char* iv) {
    if (!out || !in || !key || !iv || inLength < 0) return 0;
    std::vector<unsigned char> hostIn, hostKey, hostIv, hostOut(static_cast<std::size_t>(inLength) + 32, 0);
    if (!StageIn_nid_no_patch(hostIn, in, static_cast<std::size_t>(inLength)) ||
        !StageIn_nid_no_patch(hostKey, key, 16) || !StageIn_nid_no_patch(hostIv, iv, 16)) {
        return 0;
    }
    const int total = CbcCrypt_nid_no_patch(hostOut.data(), hostIn.data(), inLength, hostKey.data(), hostIv.data(), true);
    if (total == 0 || !GuestCopyOut_nid_no_patch(out, hostOut.data(), static_cast<std::size_t>(total))) return 0;
    return total;
}

int APS5_VABI CryptographyEncryptAES128GCM(unsigned char* out, unsigned char* tag, const unsigned char* in, int inLength, const unsigned char* aad, int aadLength, const unsigned char* key, const unsigned char* iv) {
    if (!out || !tag || !in || !aad || !key || !iv || inLength < 0 || aadLength < 0) return 0;
    std::vector<unsigned char> hostIn, hostAad, hostKey, hostIv, hostTag(16, 0), hostOut;
    if (!StageIn_nid_no_patch(hostIn, in, static_cast<std::size_t>(inLength)) ||
        !StageIn_nid_no_patch(hostAad, aad, static_cast<std::size_t>(aadLength)) ||
        !StageIn_nid_no_patch(hostKey, key, 16) || !StageIn_nid_no_patch(hostIv, iv, 16)) {
        return 0;
    }
    hostOut.assign(static_cast<std::size_t>(inLength) + 32, 0);
    const int total = GcmCrypt_nid_no_patch(hostOut.data(), hostTag.data(), hostIn.data(), inLength, hostAad.data(), aadLength, hostKey.data(), hostIv.data(), true);
    if (total == 0) return 0;
    if (!GuestCopyOut_nid_no_patch(tag, hostTag.data(), hostTag.size()) ||
        !GuestCopyOut_nid_no_patch(out, hostOut.data(), static_cast<std::size_t>(total))) {
        return 0;
    }
    return total;
}

int APS5_VABI CryptographyGenerateHmacSha256(unsigned char* out, const unsigned char* data, int dataLength, const unsigned char* key, int keyLength) {
    if (!out || !data || !key || dataLength < 0 || keyLength < 0) return 0;
    std::vector<unsigned char> hostData, hostKey, hostOut(32, 0);
    if (!StageIn_nid_no_patch(hostData, data, static_cast<std::size_t>(dataLength)) ||
        !StageIn_nid_no_patch(hostKey, key, static_cast<std::size_t>(keyLength))) {
        return 0;
    }
    if (HmacSha256_nid_no_patch(hostOut.data(), hostData.data(), dataLength, hostKey.data(), keyLength) != 1) return 0;
    if (!GuestCopyOut_nid_no_patch(out, hostOut.data(), hostOut.size())) return 0;
    return 1;
}

int APS5_VABI DestroyWebApiLibCtx(int context) {
    auto& contexts = WebApiContexts_nid_no_patch();
    for (auto it = contexts.begin(); it != contexts.end(); ++it) {
        if (it->libCtxId != context) continue;
        if (it->libCtxId >= 0) sceNpWebApi2Terminate(it->libCtxId);
        WebApiNetDestroy_nid_no_patch(it->http2Id);
        contexts.erase(it);
        return 0;
    }
    return 0;
}

int APS5_VABI GetLibHttpCtxId() {
    return NetHttpId_nid_no_patch(netState);
}

int APS5_VABI GetPs4AppCategoryForTitleId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI InetStatGetResultNative() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI InetStatGetStateNative() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI InetStatStartTestNative() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI InitializeNetLib() {
    return InitializeNetState_nid_no_patch(netState, "RNPS-PsnUtil");
}

int APS5_VABI LoginMgrCreateUser() {
    return sceLoginMgrServerCreateUser();
}

int APS5_VABI LoginMgrDestroyUser() {
    return sceLoginMgrServerDestroyUser();
}

int APS5_VABI LoginMgrInitialize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI LoginMgrSetLoginFlag() {
    return sceLoginMgrServerSetLoginFlag();
}

int APS5_VABI LoginMgrSetUserStatus() {
    return sceLoginMgrServerSetUserStatus();
}

int APS5_VABI LoginMgrTerminate() {
    return sceLoginMgrServerTerminate();
}

int APS5_VABI NpStateManagerRtcSetTick(RtcDateTime* time, const RtcTick* tick) {
    return sceRtcSetTick(time, tick);
}

int APS5_VABI NpStateManagerStart() {
    NpState& state = NpStateInstance_nid_no_patch();
    std::lock_guard lock(state.mutex);
    if (state.npId == 0) state.npId = sceNpRegisterStateCallbackA(NpStateForward_nid_no_patch, &state.npId);
    return 0;
}

int APS5_VABI NpStateManagerStop() {
    NpState& state = NpStateInstance_nid_no_patch();
    std::lock_guard lock(state.mutex);
    if (state.npId > 0 && state.callbacks.empty()) {
        sceNpUnregisterStateCallbackA(state.npId);
        state.npId = 0;
    }
    return 0;
}

int APS5_VABI NpStateManagerRegisterCallback(NpStateCallbackA callback, void* userdata) {
    if (!callback) return RN_NP_STATE_NULL_CALLBACK;
    NpState& state = NpStateInstance_nid_no_patch();
    std::lock_guard lock(state.mutex);
    for (const auto& entry : state.callbacks) {
        if (entry.callback == callback && entry.userdata == userdata) return 0;
    }
    state.callbacks.push_back(NpCallbackEntry{callback, userdata});
    return 0;
}

int APS5_VABI NpStateManagerUnregisterCallback(NpStateCallbackA callback, void* userdata) {
    NpState& state = NpStateInstance_nid_no_patch();
    std::lock_guard lock(state.mutex);
    for (std::size_t i = 0; i < state.callbacks.size(); ++i) {
        if (state.callbacks[i].callback == callback && state.callbacks[i].userdata == userdata) {
            state.callbacks.erase(state.callbacks.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
    return 0;
}

int APS5_VABI PSNowGetStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowGetStreamingStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowInitialize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowReset() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowSendCommand() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowSetAuthCodes() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowSetSettings() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowTerminate() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayClearConnectHistory() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayConfirmDeviceRegist() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayDisconnect() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayGeneratePinCode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayGetConnectHistory() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayGetConnectUserId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayGetConnectionStatus(int userId, int* status) {
    if (!status) return RN_REMOTEPLAY_ERROR_INVALID_ARG;
    int inner = 0;
    const int result = sceRemoteplayGetConnectionStatus(userId, &inner);
    if (result < 0) return result;
    if (inner == 1) {
        const int connected = 1;
        if (!GuestCopyOut_nid_no_patch(status, &connected, sizeof(connected))) return RN_REMOTEPLAY_ERROR_INVALID_ARG;
        return result;
    }
    if (inner != 0) return RN_REMOTEPLAY_ERROR_UNEXPECTED_STATUS;
    const int disconnected = 0;
    if (!GuestCopyOut_nid_no_patch(status, &disconnected, sizeof(disconnected))) return RN_REMOTEPLAY_ERROR_INVALID_ARG;
    return result;
}

int APS5_VABI RemotePlayGetRemoteplayStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayGetRpMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayIsRemotePlaying() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayNotifyCanWakeup() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayNotifyPinCodeError() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayNotifyUserDelete() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlayProhibitStreaming() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlaySetProhibition() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlaySetProhibitionForVsh() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RemotePlaySetRpMode() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI RtcGetCurrentAdNetworkTickNative(RtcTick* tick) {
    return sceRtcGetCurrentAdNetworkTick(tick);
}

int APS5_VABI RtcGetCurrentDebugNetworkTickNative(RtcTick* tick) {
    return sceRtcGetCurrentDebugNetworkTick(tick);
}

int APS5_VABI RtcGetCurrentNetworkTickNative(RtcTick* tick) {
    return sceRtcGetCurrentNetworkTick(tick);
}

int APS5_VABI TerminateNetLib() {
    return TerminateNetState_nid_no_patch(netState);
}

int APS5_VABI WebBrowserGetEnvelopeData() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientAddEventListener() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientAttachVirtualMicrophone() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientDetachVirtualMicrophone() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientGetClientStatus() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientInitialize() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientRemoveController() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientShowHomeScreen() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientStartMicCapture() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientStopMicCapture() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientTerminateStreaming() {
    NotImplemented_nid_no_patch(__func__);
}

}

extern "C" {

int APS5_VABI CryptographyEncryptAES128CBC_HS256(unsigned char* out, unsigned char* mac, const unsigned char* in, int inLength, const unsigned char* authData, int authDataLength, const unsigned char* keyMaterial, const unsigned char* iv) {
    if (!out || !mac || !in || !authData || !keyMaterial || !iv) return 0;
    const int total = CryptographyEncryptAES128CBC(out, in, inLength, keyMaterial + 16, iv);
    if (total == 0) return 0;
    const int aligned = (total + 15) & ~15;
    if (!Hs256Mac_nid_no_patch(mac, keyMaterial, authData, authDataLength, iv, out, aligned)) return 0;
    return total;
}

int APS5_VABI PSNowRequestClientId() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI InitializeAsmNetLib() {
    return InitializeNetState_nid_no_patch(asmNetState, "RNPS-PsnAsm");
}

int APS5_VABI PSNowSetFeedbackResult() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientShowControlCenter() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI CryptographyDecryptRSA_OAEP_256(unsigned char* out, const unsigned char* in, int inLength, const ReactNativeRsaKeyMaterial* key) {
    if (!out || !in || !key || inLength < 0) return 0;
    ReactNativeRsaKeyMaterial params{};
    if (!GuestCopyIn_nid_no_patch(&params, key, sizeof(params))) return 0;
    if (params.nLength < 0 || params.eLength < 0 || params.dLength < 0 || params.pLength < 0 || params.qLength < 0 ||
        params.dpdqLength < 0 || params.qinvLength < 0) {
        return 0;
    }
    std::vector<unsigned char> n, e, d, p, q, dp, dq, qinv;
    if (!StageIn_nid_no_patch(n, params.n, static_cast<std::size_t>(params.nLength)) ||
        !StageIn_nid_no_patch(e, params.e, static_cast<std::size_t>(params.eLength)) ||
        !StageIn_nid_no_patch(d, params.d, static_cast<std::size_t>(params.dLength)) ||
        !StageIn_nid_no_patch(p, params.p, static_cast<std::size_t>(params.pLength)) ||
        !StageIn_nid_no_patch(q, params.q, static_cast<std::size_t>(params.qLength)) ||
        !StageIn_nid_no_patch(dp, params.dp, static_cast<std::size_t>(params.dpdqLength)) ||
        !StageIn_nid_no_patch(dq, params.dq, static_cast<std::size_t>(params.dpdqLength)) ||
        !StageIn_nid_no_patch(qinv, params.qinv, static_cast<std::size_t>(params.qinvLength))) {
        return 0;
    }
    LibreSslRsa* rsa = RsaFromParts_nid_no_patch(n, e, d, p, q, dp, dq, qinv, true);
    if (!rsa) return 0;
    const int keySize = RSA_size_nid_postfix(rsa);
    int result = 0;
    if (keySize > 0) {
        std::vector<unsigned char> cipher(static_cast<std::size_t>(keySize), 0);
        std::vector<unsigned char> plain(static_cast<std::size_t>(keySize), 0);
        if (StageIn_nid_no_patch(cipher, in, static_cast<std::size_t>(keySize)) &&
            RSA_private_decrypt_nid_postfix(keySize, cipher.data(), plain.data(), rsa, RN_RSA_NO_PADDING) == keySize) {
            std::vector<unsigned char> message(static_cast<std::size_t>(keySize), 0);
            const int length = OaepDecode_nid_no_patch(message.data(), plain.data(), keySize);
            if (length > 0 && GuestCopyOut_nid_no_patch(out, message.data(), static_cast<std::size_t>(length))) result = length;
        }
    }
    RSA_free_nid_postfix(rsa);
    return result;
}

int APS5_VABI CryptographyEncryptRSA_OAEP_256(unsigned char* out, const unsigned char* in, int inLength, const ReactNativeRsaKeyMaterial* key) {
    if (!out || !in || !key || inLength < 0) return 0;
    ReactNativeRsaKeyMaterial params{};
    if (!GuestCopyIn_nid_no_patch(&params, key, sizeof(params))) return 0;
    if (params.nLength < 0 || params.eLength < 0) return 0;
    std::vector<unsigned char> n, e, input;
    if (!StageIn_nid_no_patch(n, params.n, static_cast<std::size_t>(params.nLength)) ||
        !StageIn_nid_no_patch(e, params.e, static_cast<std::size_t>(params.eLength)) ||
        !StageIn_nid_no_patch(input, in, static_cast<std::size_t>(inLength))) {
        return 0;
    }
    const std::vector<unsigned char> empty;
    LibreSslRsa* rsa = RsaFromParts_nid_no_patch(n, e, empty, empty, empty, empty, empty, empty, false);
    if (!rsa) return 0;
    const int keySize = RSA_size_nid_postfix(rsa);
    int result = 0;
    if (keySize > 0 && inLength <= keySize - RN_RSA_OAEP_OVERHEAD) {
        std::vector<unsigned char> encoded(static_cast<std::size_t>(keySize), 0);
        std::vector<unsigned char> cipher(static_cast<std::size_t>(keySize), 0);
        if (OaepEncode_nid_no_patch(encoded.data(), keySize, input.data(), inLength) &&
            RSA_public_encrypt_nid_postfix(keySize, encoded.data(), cipher.data(), rsa, RN_RSA_NO_PADDING) == keySize &&
            GuestCopyOut_nid_no_patch(out, cipher.data(), cipher.size())) {
            result = keySize;
        }
    }
    RSA_free_nid_postfix(rsa);
    return result;
}

int APS5_VABI PSNowCancelRequestGame() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI TerminateAsmNetLib() {
    return TerminateNetState_nid_no_patch(asmNetState);
}

int APS5_VABI sceRemotePlayClientShowQuickMenu() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowTestConnection() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientWaitConnectionAsync() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI libReactNativeModulesVshInventory_bbsP8_minus_e8GZA_nid_no_patch() {
    NotImplemented_nid_no_patch(__func__);
}
APS5_EXPORT("bbsP8-e8GZA", libReactNativeModulesVshInventory_bbsP8_minus_e8GZA_nid_no_patch);

int APS5_VABI PSNowShouldAskFeedback() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI LoginMgrDisablePadKeyRemappingNative() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI PSNowIsEntitledToStream() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI sceRemotePlayClientRemoveEventListener() {
    NotImplemented_nid_no_patch(__func__);
}

int APS5_VABI GetAsmLibHttpCtxId() {
    return NetHttpId_nid_no_patch(asmNetState);
}

int APS5_VABI ShareFeaturePermit(std::uint32_t featureFlags) {
    return sceShareFeaturePermit(featureFlags);
}

int APS5_VABI ShareFeatureProhibit(std::uint32_t featureFlags) {
    return sceShareFeatureProhibit(featureFlags);
}

int APS5_VABI ShareGetCurrentStatus(std::uint32_t featureFlag, ShareCurrentStatus* status) {
    return sceShareGetCurrentStatus(featureFlag, status);
}

int APS5_VABI ShareInitialize() {
    if (sceSysmoduleLoadModule(0x10F) != 0) return -1;
    return sceShareInitialize(0x20000, 0x2BC, 0x1FFF);
}

int APS5_VABI ShareTerminate() {
    return sceShareTerminate();
}

}
