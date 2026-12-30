#include "prx/libSceLibreSsl3/libSceLibreSsl3.hpp"

extern "C" {

int APS5_VABI EVP_EncryptInit_nid_postfix(LibreSslEvpCipherCtx* context, const LibreSslEvpCipher* cipher, const unsigned char* key, const unsigned char* iv) {
    if (cipher) LibreSslCipherCtxClear_nid_no_patch(context, __func__);
    return EVP_CipherInit_ex_nid_postfix(context, cipher, nullptr, key, iv, 1);
}

}
