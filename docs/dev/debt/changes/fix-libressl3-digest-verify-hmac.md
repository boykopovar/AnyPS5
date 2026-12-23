# libSceLibreSsl3

## add Functional

- [EVP_DigestVerifyInit](../../../core/libs/prx/libSceLibreSsl3/src/PkeyContext.cpp) (libSceLibreSsl3) - creating a verification context for a native key type without verification (HMAC) now returns 0 after `EVP_PKEY_verify_init` queues `EVP_R_OPERATION_NOT_SUPPORTED_FOR_THIS_KEYTYPE` (150), matching LibreSSL 4.0.0 `m_sigver.c`/`pmeth_fn.c`; this path previously threw. Other native key types and the foreign/custom context throws are unchanged. Not measured on a console.
