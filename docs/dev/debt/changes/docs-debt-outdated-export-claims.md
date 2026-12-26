# libc

## change [std::__sce_v2 ios_base and streams]

- [std::__sce_v2 ios_base and streams](../../../core/libs/prx/libc/src/LocaleSupport.cpp) (libc) - measured from PPSA28416's `libc.prx` (J03848509). The versioned `ios_base` is `0x48` bytes: `_Addstd` writes the 1-based slot at `0x08`; `_Ios_base_dtor` decrements it, calls the `0x38` callbacks, frees the `0x30`/`0x38` node lists, compares the `0x40` locale slot with `&_ZNSt8__sce_v221_sceLibcClassicLocaleE` (`0x18e120` holds `0x198000`), calls `release` on `*0x40`, and `deleteObject` on a non-null return. The console frees the 8-byte slot; here it is not freed because `release` returns nothing and two streams can share one slot. Node layouts come from disassembly. Six streams are zeroed `0x400` storage; the console has `0x68`/`0x70`-byte streams, so copies fault.

# libSceLibreSsl

## change [EVP_cleanup]

- [EVP_cleanup](../../../core/libs/prx/libSceLibreSsl/src/EvpCipherCtx.cpp) (libSceLibreSsl) - nothing is checked on the console. [LibreSSL 2.5.4's names.c](https://github.com/libressl/openbsd/blob/2e2c612066aa993717528a0249c15c51128d61cb/src/lib/libcrypto/evp/names.c) empties the cipher and digest name tables, the PBE table, a deferred `OBJ_cleanup` and the signature-ID tables. Nothing in this module can fill them yet, because `OPENSSL_add_all_algorithms_noconf` adds no cipher or digest, neither do the `oid_section` and `engines` configuration modules, `SSL_library_init` returns 1 without adding a cipher or digest, `PKCS12_PBE_add` is empty as in LibreSSL 2.5.4, and no cipher or digest can be registered under an `OBJ_create` NID to defer `OBJ_cleanup`, so `EVP_cleanup` returns without doing anything; it must clear those tables once one of them fills them. The static cipher descriptors stay valid afterwards, as in LibreSSL

# libSceAudio3d

## change [sceAudio3dPortOpen, sceAudio3dPortPush, sceAudio3dBedWrite2 and sceAudio3dAudioOutOpen in a PS4 process]

- [sceAudio3dPortOpen, sceAudio3dPortPush, sceAudio3dBedWrite2 and sceAudio3dAudioOutOpen in a PS4 process](../../../core/libs/prx/libSceAudio3d/Export.cpp) (libSceAudio3d) - firmware 13.42 stores `sceKernelIsPs4Process` at `sceAudio3dInitialize` and takes a PS4 branch in these calls. Its answers are followed where this project can give them: buffer mode 0 to 2 and 2 or 3 beds are valid, route 1 is rejected on a 2-bed port, and type 3 with `param` bit 17 is 0x80260007. Buffer modes 0 and 1 and 3 beds throw (not modelled), and so do formats 6 and 7, which the firmware rewrites to 2 and 5 for a PS4 SDK up to 0x3FFFFFF and this export does not read the SDK version. For a PS4 SDK of 0x11000000 or later the firmware also advances the AudioOut2 context after a successful open and after a push that leaves the queue empty, unless `sceAudio3dPortOpenEx` was called; neither advance happens here. Routes 1 and 2 play on both outputs
