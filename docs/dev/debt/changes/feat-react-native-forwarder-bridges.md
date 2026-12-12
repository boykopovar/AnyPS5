# libReactNative.Modules.Vsh

## change [Callable exports]

- [Callable exports](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) - 65 callable NIDs match the [public 3.20 catalogue](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libReactNative.Modules.Vsh.c) and the [selected export metadata](https://gist.github.com/kyon-eth/c09d6fdb71ceddd6d272f23ccc02ea4d/c875018fc77e54dcf76c639ceb7a58b0a85cf16b) from two version-labelled images (SHA-256 `ee343a3ad0c3badb1ed2ebff777bcc24cc00fbfedf7797ae37ed51b4d46dcd9e`). The labels are not authenticated. Prototypes and behavior are unverified; the declarations throw through `NotImplemented_nid_no_patch` and implement no runtime functionality, except the exports listed under Forwarded exports. Data exports are not included. Three other functions shared with the WebAppLauncher library need separate provider-resolution analysis.

## add Forwarded exports

- [LoginMgrCreateUser, LoginMgrDestroyUser, LoginMgrSetLoginFlag, LoginMgrSetUserStatus, LoginMgrTerminate](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - direct forwards to the same-named `sceLoginMgrServer*` exports, matching the 3.20 sprx bare jumps; both sides declare parameterless `int`, which are placeholders, not verified ABI contracts. Behaviour is the target's pre-initialization answer. Closes when: signatures read from a title call site or measured on a console.
- [RtcGetCurrentNetworkTickNative, RtcGetCurrentAdNetworkTickNative, RtcGetCurrentDebugNetworkTickNative, NpStateManagerRtcSetTick](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - direct forwards to `sceRtcGetCurrent*Tick` and `sceRtcSetTick`, matching the 3.20 sprx bare jumps; signatures mirror the AnyPS5 Rtc declarations. Closes when: argument widths confirmed from a title call site.
- [RemotePlayGetConnectionStatus](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - replicates the 3.20 sprx wrapper: null status returns `0x80FC0001`, a negative target result passes through, status `1`/`0` is written back with `0` returned, any other value returns `0x80FC0005`. An unwritable status pointer returns `0x80FC0001` as a host-safety fallback mirroring the target's bad-pointer code; console behaviour there is unmeasured. Closes when: measured on a console.
- [ShareInitialize, ShareTerminate, ShareFeaturePermit, ShareFeatureProhibit, ShareGetCurrentStatus](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - forwards matching the 3.20 sprx; initialize loads sysmodule id `0x10F` (name unverified) and on success calls `sceShareInitialize(0x20000, 0x2BC, 0x1FFF)`, returning `-1` when the load fails. Closes when: the module id name and constants confirmed against another firmware or a title.
- [CryptographyEncryptAES128GCM, CryptographyDecryptAES128GCM](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - replicate the 3.20 sprx OpenSSL call sequence through the AnyPS5 LibreSSL exports: init with `EVP_aes_128_gcm`, iv length 12 via control `0x9`, null-output associated-data update, data update, final into `out + written`, then tag get (`0x10`, 16 bytes) on encrypt or tag set (`0x11`, 16 bytes) before final on decrypt; any step failing returns `0`. Control numbers are the `EVP_CTRL_GCM_*` values of the bundled LibreSSL baseline. Encrypt takes `(out, tag, in, inLength, aad, aadLength, key, iv)`, decrypt takes `(out, in, inLength, aad, aadLength, key, iv, tag)`; null checked pointers return `0` without calling. Lengths are `int`, matching the 32-bit register use and the LibreSSL update signatures. Closes when: measured on a console.
- [CryptographyGenerateHmacSha256](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - one-shot `HMAC(EVP_sha256(), key, keyLength, data, dataLength)` into the caller's 32-byte buffer, returning `1` on success as the 3.20 sprx does; null arguments return `0`. Takes `(out, data, dataLength, key, keyLength)`; key/data assignment follows the HMAC call order in the sprx. Closes when: measured on a console.
- [Guest staging in the Cryptography bridges](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - the sprx passes guest buffers straight into OpenSSL, faulting on unmapped memory; here every input is copied to host memory first and outputs are copied back only on success, with any copy failure returning the export's `0` failure value instead of faulting the host. Lengths are validated non-negative first; moduli below the smallest decodable size return `0`. Console behaviour for unmapped pointers is unmeasured. Closes when: measured on a console.
- [CryptographyEncryptAES128CBC, CryptographyDecryptAES128CBC](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - replicate the 3.20 sprx `EVP_aes_128_cbc` sequences with default padding: init, key/iv init, data update, final into `out + written`; any step failing returns `0`. Take `(out, in, inLength, key, iv)`; the four pointers are null checked as in the sprx, lengths are unchecked `int`. The cipher descriptor comes from the LibreSSL export through the same reinterpretation the LibreSSL CBC tests use. Closes when: measured on a console.
- [CryptographyEncryptAES128CBC_HS256, CryptographyDecryptAES128CBC_HS256](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - replicate the 3.20 sprx combined mode: CBC over `(in, inLength)` with the key at `keyMaterial + 16`, then HMAC-SHA256 over `authData[authDataLength]`, the second 16-byte key region, the ciphertext and the big-endian bit length of `authDataLength`, truncated to 16 bytes of tag. Encrypt takes `(out, mac, in, inLength, authData, authDataLength, keyMaterial, iv)` and returns the CBC total; decrypt takes `(out, in, inLength, authData, authDataLength, keyMaterial, hmacKey, tag)`, compares the tag without early exit and decrypts only on match. Null checked pointers mirror the sprx; key/data role assignment follows the call order in the sprx. Closes when: measured on a console.
- [InitializeNetLib, TerminateNetLib, GetLibHttpCtxId, InitializeAsmNetLib, TerminateAsmNetLib, GetAsmLibHttpCtxId](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - replicate the 3.20 sprx net stacks, one per name with pool names `RNPS-PsnUtil` and `RNPS-PsnAsm` read from the sprx: pool create (`0x10000`), SSL init (`0x60000`), HTTP init (`pool, ssl, 0x20000`); initialize returns the HTTP context id, `0` when already initialized, or the first failing call's code after tearing down through the stored ids exactly as the sprx does. Terminate clears the stored ids to `-1`; the context getter returns the stored HTTP id. Closes when: measured on a console.
- [CryptographyEncryptRSA_OAEP_256, CryptographyDecryptRSA_OAEP_256](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - replicate the 3.20 sprx RSA-OAEP-SHA256 bridges: keys are built from the staged `(n, e[, d, p, q, dp, dq, qinv])` parts with the struct layout read from the sprx, padding mode raw (`3`) with manual OAEP encode/decode using the empty label, matching the sprx call sequence (`RSA_size`, raw encrypt/decrypt, MGF1, constant-time 16-byte label-hash compare, `0x01` separator scan). Encrypt takes `(out, in, inLength, keyMaterial)` and returns the modulus size; decrypt takes `(out, in, inLengthIgnored, keyMaterial)` and returns the message length. Guest buffers are staged through host memory and unmapped pointers return `0` instead of faulting; the `+0x50` struct field is never read by the sprx and is ignored. Closes when: measured on a console.
- [NpStateManagerStart, NpStateManagerStop, NpStateManagerRegisterCallback, NpStateManagerUnregisterCallback](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - replicate the 3.20 sprx registry: a mutex-guarded vector of `(callback, userdata)` pairs with one Np-level registration whose id is stored in the shared state. Start registers the internal fan-out callback once; Stop unregisters only with a positive id and an empty user list; Register drops duplicates and returns `0x81700504` for a null callback; Unregister removes the first matching pair; all return `0`. The lazy one-time initialization in the sprx maps to a function-local static. The internal state-snapshot cache the sprx maintains on each event has no reader inside the module and is not replicated. Closes when: measured on a console.
- [CreateWebApiLibCtx, DestroyWebApiLibCtx](../../../core/libs/prx/libReactNative.Modules.Vsh/Export.cpp) (libReactNative.Modules.Vsh) - replicate the 3.20 sprx web-API context: a per-call net stack (pool `SceNpCommerce` `0x10000`, SSL `0x60000`, HTTP/2 `0x80000` with 2 concurrent requests), `sceNpWebApi2IntInitialize` with pool `0x20000` under the name `SceReactNativeModulesVsh`, and a global context list keyed by the returned library id; destroy unlinks by id, terminates the NpWebApi2 context and tears down the net stack. The intrusive-list sentinel bookkeeping and the uninitialized-memory defaults in the sprx error paths map to initialized sentinels; the net stack of a failed initialize stays listed as in the sprx. Closes when: measured on a console.

# libReactNative.Modules.Vsh.WebAppLauncher

## change [Callable exports]

- [Callable exports](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) - 45 callable NIDs match the [public 3.20 catalogue](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libReactNative.Modules.Vsh.WebAppLauncher.c) and the [selected export metadata](https://gist.github.com/kyon-eth/b36a766ab0a33d469711188e09f19e2a/cc181f10ffa02358b56e235c69f5af19cfaf6d89) from two version-labelled images (SHA-256 `14fb80674fe2054933885dc3fa8a8abaad406191cdae915eb1a91b5580cae0a8`). The labels are not authenticated. Prototypes and behavior are unverified; the declarations throw through `NotImplemented_nid_no_patch` and implement no runtime functionality, except the exports listed under Forwarded exports. Three other functions shared with the React Native Vsh library need separate provider-resolution analysis.

## add Forwarded exports

- [CommerceShowPsStoreIcon, CommerceSetPsStoreIconLayout, CommerceHidePsStoreIcon](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - forward to `sceNpCommerce*Show/Hide/Set*`; show and layout normalize the argument first (`2` passes through, `1` stays `1`, anything else becomes `0`), as the 3.20 sprx does. Closes when: argument meaning confirmed from a title call site.
- [DisableSystemMedia, EnableSystemMedia, DisableSystemMusic, EnableSystemMusic, Hide, ErrorDialogClose, OpenClosedCaptionAdvancedSettings, OpenClosedCaptionSettings](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - direct forwards to the same-named system-service, splash-screen and error-dialog exports, matching the 3.20 sprx bare jumps. The caption pair forwards to `sceSystemServiceShowClosedCaptionAdvancedSettings` and `sceSystemServiceShowClosedCaptionSettings` (both 5 bytes in both version-labelled images); those targets themselves throw through `NotImplemented_nid_no_patch`. Closes when: argument widths confirmed from a title call site.
- [SystemServiceParamGetInt, SystemServiceParamGetString, GetClosedCaptionSettings](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - direct forwards; closed-caption settings passes param id `0x64` with the caller's pointer. The id's symbolic name is unverified. Closes when: the param id is named from a system-service source.
- [GetProcessTime](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - stores `sceKernelGetProcessTime()` into the caller's `uint64_t` and returns `0`, as the 3.20 sprx does. The sprx stores without a null check; an unwritable pointer returns `SCE_KERNEL_ERROR_EFAULT` as a host-safety fallback, console behaviour unmeasured. Closes when: measured on a console.
- [NpWebDeleteRequest, NpWebReadData, NpWebAbortRequest](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - direct forwards to `sceNpWebApi2*`, matching the 3.20 sprx bare jumps; signatures mirror the AnyPS5 NpWebApi2 declarations. Closes when: argument widths confirmed from a title call site.
- [SpeechTerminate, SpeechCancel, SpeechClose](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - direct forwards to `sceTextToSpeech2*`, matching the 3.20 sprx bare jumps. Closes when: argument widths confirmed from a title call site.
- [ShareInitialize, ShareTerminate, ShareFeaturePermit, ShareFeatureProhibit, ShareGetCurrentStatus](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - replicate the 3.20 sprx wrappers: initialize loads sysmodule `0x10F` then `sceShareInitialize(0x20000, 0x2BC, 0x1FFF)`; terminate forwards; permit/prohibit forward with the `feature & 2` fast-path flag caching and map failures to `Internal error` / `Unknown error` / `Unsupported feature` message strings with the `0x81960008` result for the permit-only code, exactly as the sprx does. GetCurrentStatus maps the 16-byte result to the status byte (`2` for feature `4`, first nonzero word's low byte for feature `1`). The diagnostic log calls into the media-framework module are not replicated; the `0x10490` setter has no in-module caller. Closes when: measured on a console.
- [GetAccountIdA, GetOnlineId, GetAccountCountryA, GetAccountLanguage2, GetAccountAgeA, GetAccountPsPlusStatus, GetAuthorizationCode](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - replicate the 3.20 sprx account wrappers over a lazily resolved Np user id (`sceUserServiceInitialize` with priority `0x2BC`, then `sceUserServiceGetInitialUser`, cached module-wide): account id and online id forward with `0x11`-capped copy, country copies 3 bytes, language uses a request id with `0x24`-capped copy, age forwards the request id, PS Plus reports the membership byte (skipped for a null out pointer), authorization codes stage a `0x20`-byte `{size, user, group, extra}` struct through `sceNpAuthCreateRequest`/`GetAuthorizationCodeV3`/`DeleteRequest` with a `0x81`-capped copy. The `rsi` slot of the auth struct is passed through opaquely; its role is unverified. Closes when: measured on a console.
- [CommerceDialogInit, CommerceDialogBrowseCategory, CommerceDialogBrowseProduct, CommerceDialogRedeemPromotionCode, CommerceDialogCheckout, CommerceDialogBrowsePsPlus, ErrorDialogInit, ErrorDialogOpen, SystemDialogInit, SystemDialogOpen, RegisterSystemEventCallback, GetNetworkConnectionType](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - replicate the 3.20 sprx dialog wrappers around a shared open-poll-terminate helper: each builds the exact param byte layout from the sprx (size, uid, mode, option, products pointer, product count, pad flag, `0x20000`/`0x80` constants) with the magic computed from the struct address as the console module does; init tolerates only the already-initialized codes. The `unused` leading registers are passed through opaquely. Closes when: measured on a console.
- [NpWebInitialize, NpWebTerminate, NpWebCreateRequest, NpWebSendRequest](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - replicate the 3.20 sprx net stack: pool `WebAppLauncher` `0x4000`, SSL `0x60000`, HTTP/2 `0x80000` flag 1, HTTP `0x80000`, no unwind on failure; `IntInitialize` with pool size 0 as `SceWebAppLauncher`; lazy user fetch shared with the account wrappers; terminate tears down user, library, asm, HTTP/2, HTTP, SSL, pool in order, always 0. `CreateRequest` builds a `{length, pointer}` blob; `SendRequest` uses a zeroed `0x400` error buffer and always writes back `http_status`. Asm create/delete go through the evidenced NpManager signatures; the slot stays `-1` on host until the Asm backend exists. Guest out-pointers are best-effort on host. Closes when: measured on a console.
- [CheckSystemEvents, IsDebuggingSupported](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - replicate the 3.20 sprx: `CheckSystemEvents` takes no arguments and returns nothing; it drains `sceSystemServiceReceiveEvent` while `event_num > 0`, dispatching `AppResume` (`0x10000000`) and `AppLaunch` (`0x10000007`, data at event + 8) to the registered callback, then edge-triggered `SystemUI` / `Background` / `Foreground` notifications with per-flag notified bytes; a null callback still advances the edge state. `IsDebuggingSupported` returns whether dipsw index 6 or 7 is nonzero via `/dev/dipsw` ioctls `0x40048806`/`0x40048807`, fail-open to 1 with the sprx log format. Host status/event structs are zero-initialized rather than left uninitialized as on failure paths in the sprx. Closes when: measured on a console.
- [GetVideoOutputStatus, GetVideoOutputStatusInt](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - signatures take five out-pointers (four `int32_t`, one `uint64_t`) and return `int`, read from the 3.20 sprx register use; bodies still throw: the non-`Int` variant opens `sceVideoOutOpen(255, 0, 0, NULL)` with cached-handle reuse on `RESOURCE_BUSY`, gates on a port-active helper and closes the handle on teardown, but both variants call three libSceVideoOut exports whose NIDs are unnamed in every database (`d7eh3psk1J8`, `v9gmbZSAovI`, `ys239q8VgXY`, present in-tree only as `libSceVideoOutUnknown_*` throwing stubs). Closes when: the three NIDs are named and measured on a console.
- [SoundInitialize, SoundLoad, SoundPlay, SoundTerminate](../../../core/libs/prx/libReactNative.Modules.Vsh.WebAppLauncher/Export.cpp) (libReactNative.Modules.Vsh.WebAppLauncher) - replicate the 3.20 sprx sound engine: sysmodules `0x80000001` internal + `0xb`, AudioOut2 init tolerating `0x80268004`, context `{8, 0, 0, 1, 256, 1}` (QueryMemory failure returns 0 without setting init), 0x200000-byte s16 ring, registry map (miss -3), dir scan (-4 when nothing loads), format map and port `{type 0, 48000 Hz, user, mapped format}`, `WAL-SoundEffects` mixer thread, terminate with no init check. The PCM transform replicates the `0x81c4` jump table (1ch duplicate with overlap guard, 2ch no-op, 6/8ch downmix with `0x3F34FDF4` coefficient and sprx-identical saturation; old image freed, buffer installed). The PortSetAttributes call is omitted (its `0x81a0` value bytes are unread). Host guards: bad paths return -1, a zero-size directory enumerates one block. Closes when: measured on a console.

# libSceNpManager

## add Unknown function info

- [sceNpAsmClientCreateResourceContext, sceNpAsmClientDeleteResourceContext](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - signatures read from the 3.20 libReactNative.Modules.Vsh.WebAppLauncher.sprx call sites: create takes `(params, outCtxId, mallocFn)` where params is `{httpCtxId, malloc, realloc, free, reserved}` (40 bytes), delete takes the context id by value; the third create argument duplicates the struct's malloc entry, its role beyond that is unverified. Bodies are unchanged (NOT_INITIALIZED without an initialized client, otherwise throw); the resource-context backend itself is unimplemented. Closes when: the ASM create/delete exchange is measured on a console.

# libAacs

## remove +0gHTNd4xs4
## remove +3dyyKZMTyw
## remove -lknLNU2NAU
## remove 12CP5PHvlgs
## remove 1CNq2v6hoig
## remove 1aMnfYcnn1I
## remove 1bzdduTshZ4
## remove 23BaEjHuFUA
## remove 3LFB-Ey4DUk
## remove 3OYBQUy9yVI
## remove 3ZqZuNL3qrM
## remove 4zU8rDPa4r4
## remove 54hkTYBIxqs
## remove 6KcHbwBESLA
## remove 6T773MR5QPI
## remove 6XcWJGADJeU
## remove 753FlqNkJlM
## remove 7KCIejRxaB0
## remove 7TaiaYkvLFo
## remove AVRC3P8reF0
## remove B10mYlgLwMM
## remove BFdZY3ocsJo
## remove BO+NBS2KrZc
## remove CJOLmTNwg6g
## remove DWJK8GjbNHo
## remove DdD8hWNsUSc
## remove ESDneLy+ExU
## remove ETDNd-CDbkc
## remove FHWdAzU-rRI
## remove G4zfSFYC1f8
## remove GWA91aXeU1Y
## remove GXLnqJJ85dM
## remove HmdBrUh2Xz4
## remove HuTXuHqMrVE
## remove Iofb1lKwTNA
## remove JXvlGrRcNlg
## remove KG5C7s3p+mM
## remove KLxEGrIPbbo
## remove MCPkB4DYvAM
## remove NOWYNS5AnRg
## remove NSph9LkyLmI
## remove OI1om0rmEYk
## remove OiQkT8AUD5k
## remove Ozlqilsf3Tw
## remove PUDoXp1l-Po
## remove Q3vOGHtSk9Y
## remove RkkCme3dsyo
## remove SJ9GmthhZDk
## remove TK5prfVU4b0
## remove TuTNDTTOXHo
## remove V1THGaJc23o
## remove XUL7r8v2Q3Y
## remove Xokc3inTVbM
## remove YDl9jLvW+SM
## remove Yqt0NzhE-eU
## remove ZCRVIAxld6o
## remove ZEdbi75pkX0
## remove ZUEIg4QZJ+k
## remove a3D2-Eh-DW8
## remove bHqBriHrgXA
## remove c04ksdAcncM
## remove c5xyR+kt8mo
## remove cnGJD38STwQ
## remove dSZ7mcs3MNk
## remove e-yS+nlBtlE
## remove e0UQuzSUkI8
## remove eRXHQokealY
## remove flzhCbf4xnw
## remove gAV79zVGfzI
## remove gPhz2sY+lHM
## remove hct40EnKHyM
## remove i0ZMaUuKzkE
## remove igIuBDqdlZo
## remove j0quzCtmBr4
## remove jdd4KuD7bOg
## remove jpKit8Qv76g
## remove kDxzgCcMty0
## remove kX1hCR9FDo0
## remove kYQis7lBy+U
## remove lq8QnjYyTGQ
## remove mExJcLz6QWE
## remove mR3leJVBYbw
## remove mnf5OTi-urc
## remove moU18PvmqEU
## remove n8SlmGnoGtI
## remove oJobSSDssQw
## remove ptrqNcGG0eM
## remove qKmr8FI7Too
## remove qPi2nzCUYiQ
## remove rMR6nG8LdyQ
## remove raaoezfuSqY
## remove sjNkMwi80Os
## remove sv8IiSJQ0Mo
## remove tPYLJSOXQ8k
## remove uG7mSoxfjL0
## remove uvJDUwXFtw0
## remove uvLxjEqwYKk
## remove vM2spx6P6RU
## remove vcFZSn+m4-o
## remove y5OsRUqNoX4
## remove yFNWXXeNxF0
## remove yUEiOjyQK2w
## remove yZjYlfcfEFE
## remove yaNpz6jnOzE
## remove yrqEHk366AM
## remove z0b7NKDfWpo

## change [Callable exports]

- [Callable exports](../../../core/libs/prx/libAacs/Export.cpp) - 104 entries now follow the 3.20 sprx (libAacs.sprx, firmware 3.20): the 13 named AACS calls, the module lifecycle, both singletons, the CAacsAuthMgr/CAacsLoadMgr special members and 81 anonymous NIDs. Argument validation, state flags, mutexes, shared-memory registration and command blocks match the disassembly; secure-world calls dispatch through the AnyPS5 TEEC imports. The remaining 160 callable entries still throw through `NotImplemented_nid_no_patch`. Data exports still need layout analysis.

## add Callable exports

- [AacsDecrypt, AacsBusDecrypt, AacsSelectKeyFrom, AacsPermissionSet, AacsPermissionCheck, AacsPermissionGetNonce](../../../core/libs/prx/libAacs/Export.cpp) (libAacs) - guest buffers are staged through `GuestCopyIn`/`GuestCopyOut`, returning -1 on an unreadable or unwritable pointer where the sprx faults; console behavior there is unmeasured. Closes when: measured on a console.
- [TA-bound commands](../../../core/libs/prx/libAacs/Export.cpp) (libAacs) - `TEEC_InitializeContext`, `TEEC_OpenSession`, `TEEC_RegisterSharedMemory`, `TEEC_InvokeCommand`, `TEEC_CloseSession` and `TEEC_FinalizeContext` still throw, so every command that reaches the secure trusted application throws at that boundary; the TA UUID `ffe4029e-89e4-5445-9e95-56659b8f55fa`, the `/dev/idata` ioctl `0xC0205364` path and the big-endian field packing for 1, 2 and 4 byte fields were read from the 3.20 sprx. Wider packings and the TA command semantics are unverified. Closes when: measured on a console.
- [Unresolved data exports](../../../core/libs/prx/libAacs/Export.cpp) (libAacs) - the 8 data NIDs stay undeclared: 7 vtable tables (2, 2, 46, 46, 90, 90 and 91 entries at file offsets `0x18000`, `0x18300`, `0x18180`, `0x188c0`, `0x185e0` and `0x18a40` plus prefix), one 4 byte constant `0x04000020` and one 8192 byte buffer. No title import of them is established; host-side equivalents stay internal. Closes when: a title import or ownership analysis settles them.

# libSceTEEClient

## change [libSceTEEClient pending exports]

- [libSceTEEClient pending exports](../../../core/libs/prx/libSceTEEClient/Export.cpp) - 10 named callable exports are listed in the [PS5 3.20 export table](https://github.com/DNNDHH/PS5-3.20_Libs/blob/b2a77c09cd71c01f34c790cfbe98c751a13262ad/libSceTEEClient.c) and were cross-checked against the same module in PS5 firmware 13.60. Four now carry their GlobalPlatform TEE Client API signatures, argument counts verified against the call sites in libAacs.sprx firmware 3.20 (`TEEC_CloseSession`, `TEEC_InvokeCommand`, `TEEC_OpenSession`, `TEEC_ReleaseSharedMemory`); the other six keep the no-parameter convention and all still throw through `NotImplemented_nid_no_patch`.

## add Unknown function info

- [libSceTEEClient TEEC context and memory calls](../../../core/libs/prx/libSceTEEClient/include/InventoryExports.hpp) (libSceTEEClient) - `d-OLk3nvFIA` takes `(name, context)`, `Xn5kfzvPht4` takes `(context, sharedMemory)` and `VaBqpbmaWpc` takes `(context)`, matching the `TEEC_InitializeContext`, `TEEC_RegisterSharedMemory` and `TEEC_FinalizeContext` call shapes in libAacs.sprx firmware 3.20 (context setup before `TEEC_OpenSession`, per-buffer registration, single teardown); the NIDs are absent from the public database so the GP names stay unattributed and every call still throws. Closes when: the NIDs resolve in a symbol source or the calls are measured on a console.
