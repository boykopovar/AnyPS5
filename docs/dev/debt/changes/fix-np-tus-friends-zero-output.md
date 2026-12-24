# libSceNpTus

## change [sceNpTusGetFriendsVariableAAsync]

- [sceNpTusGetFriendsVariableAAsync](../../../core/libs/prx/libSceNpTus/Export.cpp) (libSceNpTus) - the argument checks and their order follow firmware 13.42's module as run in an emulator, not measured on a console ([report](https://github.com/boykopovar/AnyPS5/pull/10675#issuecomment-6390507411)), as the "A and cross-save friends argument checks" entry lists; an entry of `variableArray` is 0x78 bytes, and a start rank of 0 is accepted. For SDK 5.50 and later the array is zeroed; no entry and no `hits` are written, and the option is accepted where `sceNpTusGetFriendsVariableAsync` refuses every option. The request finishes with `SCE_NP_ERROR_SIGNED_OUT`.

## change [sceNpTusGetFriendsVariableForCrossSaveAsync]

- [sceNpTusGetFriendsVariableForCrossSaveAsync](../../../core/libs/prx/libSceNpTus/Export.cpp) (libSceNpTus) - the argument checks and their order follow firmware 13.42's module as run in an emulator, not measured on a console ([report](https://github.com/boykopovar/AnyPS5/pull/10675#issuecomment-6390507411)), as the "A and cross-save friends argument checks" entry lists; an entry of `variableArray` is 0x78 bytes, and a start rank of 0 is accepted. For SDK 5.50 and later the array is zeroed; no entry and no `hits` are written, and the option is accepted where `sceNpTusGetFriendsVariableAsync` refuses every option. The request finishes with `SCE_NP_ERROR_SIGNED_OUT`.

## change [sceNpTusGetFriendsDataStatusAAsync]

- [sceNpTusGetFriendsDataStatusAAsync](../../../core/libs/prx/libSceNpTus/Export.cpp) (libSceNpTus) - the argument checks and their order follow firmware 13.42's module as run in an emulator, not measured on a console ([report](https://github.com/boykopovar/AnyPS5/pull/10675#issuecomment-6390507411)), as the "A and cross-save friends argument checks" entry lists; an entry of `statusArray` is 0x1F0 or 0x210 bytes, and a start rank of 0 is accepted. For SDK 5.50 and later the array is zeroed; no entry and no `hits` are written, and the option is accepted where `sceNpTusGetFriendsDataStatusAsync` refuses every option. The request finishes with `SCE_NP_ERROR_SIGNED_OUT`.

## change [sceNpTusGetFriendsDataStatusForCrossSaveAsync]

- [sceNpTusGetFriendsDataStatusForCrossSaveAsync](../../../core/libs/prx/libSceNpTus/Export.cpp) (libSceNpTus) - the argument checks and their order follow firmware 13.42's module as run in an emulator, not measured on a console ([report](https://github.com/boykopovar/AnyPS5/pull/10675#issuecomment-6390507411)), as the "A and cross-save friends argument checks" entry lists; an entry of `statusArray` is 0x1F0 or 0x210 bytes, and a start rank of 0 is accepted. For SDK 5.50 and later the array is zeroed; no entry and no `hits` are written, and the option is accepted where `sceNpTusGetFriendsDataStatusAsync` refuses every option. The request finishes with `SCE_NP_ERROR_SIGNED_OUT`.

## change [A and cross-save friends argument checks]

- [A and cross-save friends argument checks](../../../core/libs/prx/libSceNpTus/Export.cpp) (libSceNpTus) - the `A` and `ForCrossSave` friends calls and their `*Async` forms check what [an emulator run of the firmware 13.42 module](https://github.com/boykopovar/AnyPS5/pull/10675#issuecomment-6390507411) found, in its order: a null array, `arrayLen` 0, the option `size`, the sort type, more than 100 friends, an array size other than `arrayLen` times 0x78 (variables) or 0x1F0 or 0x210 (data status), then the slot id. For SDK 5.50 and later the array is zeroed before the slot id check; an unwritable one returns `0x80550704` (host fallback, unmeasured). Not done: the data-status forms' initialised-flag check (`0x80550702`).
