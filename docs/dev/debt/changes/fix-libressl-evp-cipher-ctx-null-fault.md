# libSceLibreSsl

## change [EVP_CIPHER_CTX_init, EVP_CIPHER_CTX_new

- [EVP_CIPHER_CTX_init, EVP_CIPHER_CTX_new, EVP_CIPHER_CTX_set_padding](../../../core/libs/prx/libSceLibreSsl/src/EvpCipherCtx.cpp) (libSceLibreSsl) - nothing is checked on the console. The 168-byte `EVP_CIPHER_CTX` layout and the results follow [LibreSSL 2.5.4](https://github.com/libressl/openbsd/tree/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/evp) `evp.h` and `evp_enc.c`, the version in the [firmware 13.40 measurements](https://github.com/boykopovar/AnyPS5/discussions/8981#discussioncomment-19111214), which also measured `EVP_CIPHER_CTX_init` clearing 168 bytes. `EVP_CIPHER_CTX_new` allocates through the guest `calloc` as the module would through libc. A null context, which LibreSSL dereferences, faults

## change [EVP_CIPHER_CTX_cleanup, EVP_CIPHER_CTX_free

- [EVP_CIPHER_CTX_cleanup, EVP_CIPHER_CTX_free, EVP_CIPHER_CTX_ctrl](../../../core/libs/prx/libSceLibreSsl/src/EvpCipherCtx.cpp) (libSceLibreSsl) - nothing is checked on the console. `EVP_CIPHER_CTX_ctrl` failures queue LibreSSL's `EVPerror` reasons (131, 132, 133); a failing `cleanup` callback queues nothing, as in LibreSSL. A context holding an `ENGINE` throws in `EVP_CIPHER_CTX_cleanup` instead of releasing it, because no `ENGINE` function is implemented. Results follow [LibreSSL 2.5.4's evp_enc.c](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/evp/evp_enc.c) with the 88-byte `EVP_CIPHER` of its `evp.h`: the cipher's `cleanup` and `ctrl` are called through the descriptor, a `ctrl` result of -1 becomes 0, and the cipher data and the context are cleared and freed through the guest `free`. A null context, which LibreSSL dereferences, faults, and a negative cipher context size, which it passes to `explicit_bzero`, throws

## change [EVP_CipherInit_ex, EVP_EncryptInit_ex

- [EVP_CipherInit_ex, EVP_EncryptInit_ex, EVP_DecryptInit_ex, EVP_CipherUpdate, EVP_EncryptUpdate, EVP_DecryptUpdate, EVP_CipherFinal_ex, EVP_EncryptFinal_ex, EVP_DecryptFinal_ex](../../../core/libs/prx/libSceLibreSsl/src/EvpCipherCtx.cpp) (libSceLibreSsl) - nothing is checked on the console. A non-null `ENGINE` argument throws, because no `ENGINE` function is implemented. Buffering, padding, IV setup, the custom-cipher path and the error reasons follow [LibreSSL 2.5.4's evp_enc.c](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/evp/evp_enc.c); a wrap-mode cipher without `EVP_CIPHER_CTX_FLAG_WRAP_ALLOW` (a check 2.5.4 lacks) fails silently. The cipher data is zeroed guest memory. A null context, which LibreSSL dereferences, faults. Other inputs LibreSSL dereferences or overruns throw: null lengths and buffers, a cipher without `init` or `do_cipher`, a CTR IV longer than 16 bytes, and a context whose buffered byte count or block mask no longer matches its cipher's block size

# libSceLibreSsl3

## change [EVP_EncryptInit]

- [EVP_EncryptInit](../../../core/libs/prx/libSceLibreSsl3/src/EvpCipherInit.cpp) forwards the four-argument LibreSSL entry point to libSceLibreSsl's `EVP_CipherInit_ex` with encrypt set, so the legacy cipher and context layouts are shared rather than duplicated. A null context faults through the parent's `EVP_CIPHER_CTX_init` or `EVP_CipherInit_ex`, as LibreSSL dereferences it, a null cipher on an uninitialised context returns 0, and the parent's cipher checks and callbacks decide the rest. The PS5 ABI and console behaviour are unverified. Closes when: compared with the console.
