# libSceNpManager

## remove [sceNpUnregisterPlusEventCallback](

## remove [sceNpNotifyPremiumFeature](

## remove [sceNpSetNpTitleId](

## remove [sceNpRegisterPremiumEventCallback, sceNpUnregisterPremiumEventCallback]

## change [sceNpHasSignedUp, sceNpCheckNpReachability]

- [sceNpHasSignedUp](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - answers as if no PSN account is signed in: it reports false for every user. Tests pin the answer; no console run measured it. shadPS4 (PS4, `src/core/libraries/np/np_manager.cpp`, commit 0614ce324be092791b758d79f93d9f1ca5b10a81) reports true only when a shadNet NPID is configured for the user and `USER_NOT_FOUND` for an unknown one; KytyPS5 (PS5, `src/libs/network.cpp`, commit 5e837a9beac82c031868eaad9348d6a48245fb99) reports false; fpPS4 (PS4, `src/np/ps4_libscenpmanager.pas`, commit 04cefd43e6fddd1ab033e7980cd356d14c964905) reports true.

## change [sceNpRegisterGamePresenceCallback](

- [sceNpRegisterGamePresenceCallback](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - correct as it is: in the 13.60 module (see The 13.60 libSceNpManager module) the export (`0x4f0`) stores the callback and its argument in two globals and returns, with no check, so a null callback is accepted there too. Only the game presence event handler (`0x7e6`) reads them, when the NP service sends a presence event; no NP service runs here, so the callback is never called on either side, and keeping the pair would change nothing a title can observe.

## change [sceNpAsmClientExtAbortRequest, sceNpAsmClientExtCreateRequest

- [sceNpAsmClientExtAbortRequest, sceNpAsmClientExtCreateRequest, sceNpAsmClientExtDeleteRequest, sceNpAsmClientExtGetPlayingTitleNpTitleToken and sceNpAsmClientExtTerminate](../../../core/libs/prx/libSceNpManager/AdditionalExports.cpp) (libSceNpManager) - correct as they are: they return `0x8055CE07`, the answer the 13.60 module (see The 13.60 libSceNpManager module) gives while its AsmClientExt flag (`0x62ed8`) is clear (`0x279e0`, `0x27a10`, `0x27a30`, `0x27a50`, `0x27a70`). Only `sceNpAsmClientExtInitialize` (`0x279b0`) sets that flag, after connecting to the NP service, and it throws here, so the flag is never set. Once it is implemented these must test it: with the flag set they go to that service.

## change [libSceNpManager additional exports]

- [libSceNpManager additional exports](../../../core/libs/prx/libSceNpManager/AdditionalExports.cpp) - 147 callable exports have import-resolution declarations only. Parameter lists, return types and behavior remain unverified. Parameterless `int` declarations are placeholders, not verified ABI prototypes; 133 throw through `NotImplemented_nid_no_patch`, and five `sceNpAsmClientExt` calls answer as the Functional entry below says. `3sU9cWXBN98` and `7d3y0wXbeGY` share `0x3250`, and `vWxlv7-lH78` and `z8eiw8+UfEo` share `0x5030`, in firmware 13.42 and 13.60 `libSceNpManager.sprx`; both bodies are a single `ret` (disassembly, not run on a console), so these four are correct as they are. Their names and signatures are unknown. Unresolved names use literal NID aliases; no runtime functionality or data objects are fabricated. Existing providers and exports supplied by open pull requests are excluded.

## add Functional

- [The 13.60 libSceNpManager module](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - the decisions that cite it come from own disassembly of firmware 13.60 `system/common/lib/libSceNpManager.sprx`, 476,816 bytes, SHA-256 `d86aa3c96bce5fc0bf448c81c39cd5289b9f6ea37c2e36373c4dded613ed8bd6`, with each export found by its NID in the dynamic symbol table; the addresses given are its entry points. The cited exports that begin with its library init check (`0x1c9f0`) answer `0x80550002` before init; this library keeps no such state, so that answer is never given. The module's startup path (`0x1b1d0`) also initializes its own Asm client, which `sceNpSetNpTitleId` uses. No bytes of the module are in the repository; not measured on a console.

- [The non-deleting destructors of NpOnlineId, NpTitleToken, NpAccessToken, NpId and User](../../../core/libs/prx/libSceNpManager/PendingExports.cpp) (libSceNpManager) - correct as they are: in the 13.60 module (see The 13.60 libSceNpManager module) each `D1`/`D2` pair shares one body that is a single `ret` (`0x5600`, `0x3600`, `0x4dd0`, `0x5280`, `0x5cf0`). Only the deleting `D0` destructors free the object.

- [sceNpInGameMessageCheckCallback](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - correct as it is: the 13.60 module (`0x13c0`, see The 13.60 libSceNpManager module) asks the NP service for a pending in-game message event and returns 0 when there is none (`0x80559d1b`); it dispatches to the prepared callbacks only when the service has one. No NP service runs here, so there is never an event and 0 is the module's answer.

- [sceNpCheckNpReachability, sceNpCheckPremium and sceNpGetAccountLanguage2](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - make the 13.60 module's checks (`0x19ba0`, `0x1a0d0`, `0x189f0`, see The 13.60 libSceNpManager module): request id 0, user id -1 or a null pointer gives `INVALID_ARGUMENT`. `sceNpCheckPremium` then reads its 0x38-byte parameter: a size other than 0x38 is `INVALID_SIZE`, and user id -1, features other than 1 or a nonzero byte from 0x18 is `INVALID_ARGUMENT`. Then the request lookup (`0x1d060`): an id of 0 or less is `INVALID_ARGUMENT` and one that is not live `REQUEST_NOT_FOUND`. Past it the module asks the NP state for the user (`sceNpManagerIntGetNpIdSdk`, `sceNpManagerIntCheckNpStateA`), which fails for a signed-out user; here a live request answers `SIGNED_OUT` and writes nothing. An async request gets that from the call, where the module answers 0 and reports later. An unreadable parameter is refused as a host-safety fallback.

- [sceNpRegisterPremiumEventCallback, sceNpUnregisterPremiumEventCallback, sceNpRegisterPlusEventCallback and sceNpUnregisterPlusEventCallback](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - keep the one callback slot the 13.60 module's four exports share (`0x18360`, `0x18470`, `0x184e0`, `0x18580`, slot at `0x62970`, see The 13.60 libSceNpManager module): a null callback gives `INVALID_ARGUMENT`, a filled slot `CALLBACK_ALREADY_REGISTERED` whichever pair filled it, and unregistering an empty slot `CALLBACK_NOT_REGISTERED`. The module also hands its own event handler to the premium event service and calls the callback from it; no such service runs here, so the callback is never called and its argument is not kept.

## add Silent stubs

- [sceNpSetNpTitleId](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - makes the 13.60 module's checks (`0x16690`, Asm client part at `0x2bf20`, see The 13.60 libSceNpManager module): a null title id or secret gives `INVALID_ARGUMENT`; for a title built with SDK 4.50 or later, a title id that is not 12 characters with `_` at index 9 gives `0x8055001E` (an unreadable one is refused as a host-safety fallback). Past them it answers 0. The module also keeps the title id and the 128-byte secret in its Asm client and sends the title id to the NP service, returning its answer; nothing here reads them back (`sceNpIntGetNpTitleId` throws) and no NP service runs. Closes when: an NP service answers the module's requests.

- [sceNpNotifyPremiumFeature](../../../core/libs/prx/libSceNpManager/Export.cpp) (libSceNpManager) - makes the 13.60 module's checks (`0x18090`, see The 13.60 libSceNpManager module): a null parameter gives `INVALID_ARGUMENT`, a size other than 0x38 `INVALID_SIZE`, and user id -1, features other than 1, properties at 0x18 above 3 or a nonzero byte from 0x20 `INVALID_ARGUMENT`; an unreadable parameter is refused as a host-safety fallback. Past them it answers 0. The module hands the notice to its premium event service, which reports the feature use to the NP server; no such service runs here, so nothing is reported. Closes when: an NP service answers the module's requests.
