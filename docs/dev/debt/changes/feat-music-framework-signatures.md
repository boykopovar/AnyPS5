# libSceMusicFrameworkInterface

## remove sceMusicFwSkipNext and sceMusicFwSkipPrevious

## remove [Additional exports]

## change X9GN6gWabWM, sceMusicFwGetVolume2 and sceMusicFwInitialize2

- [all 37 sceMusicFw exports and the X9GN6gWabWM alias](../../../core/libs/prx/libSceMusicFrameworkInterface/Export.cpp) (libSceMusicFrameworkInterface) - argument counts, widths and validation follow the 12.70 `libSceMusicFrameworkInterface.sprx` disassembly (sha256 `6d7f951cf78c979bd12f0902d0001afb60258fc08c48674d8638dd38ff7c72c1`, read from disassembly, not measured on a console): null pointers and message sizes above `0x40000` return `0x81797001` and unknown 32-bit handles return `0x81797003` from a mutex-guarded handle set. Past validation every export throws through `NotImplemented_nid_no_patch`, as the `sceMediaFw` backend it forwards to is unimplemented here. `Initialize`, `Initialize2` and `Finalize` reset the handle set and return 0.

## add Functional

- [sceMusicFwGetLoop, sceMusicFwGetNetworkState, sceMusicFwGetCapability and libSceMusicFrameworkInterfaceUnknown_X9GN6gWabWM_nid_no_patch](../../../core/libs/prx/libSceMusicFrameworkInterface/Export.cpp) (libSceMusicFrameworkInterface) - output sizes are read from the 12.70 disassembly, not measured on a console: the loop and network-state getters copy a 4-byte temporary, the capability getter copies `0x28` bytes, and the `X9GN6gWabWM` wrapper builds a `0x2488`-byte entry through `sceMediaFwGetMediaListEntryInfo`. The layouts behind those bytes are unverified, so the outputs stay `void*` except for the two 4-byte getters.
- [sceMusicFwAddSrc, sceMusicFwRegisterNotifyMessage, sceMusicFwSendMessageAsynchronously and sceMusicFwSendMessageSynchronously](../../../core/libs/prx/libSceMusicFrameworkInterface/Export.cpp) (libSceMusicFrameworkInterface) - only the positions the 12.70 disassembly checks are settled: three null-checked pointers for `AddSrc`; first- and third-pointer null checks for `RegisterNotifyMessage`; and for the two senders a 32-bit message formatted into the payload prefix, a data pointer with a `0x40000`-bounded size, a second bounded size and two trailing pointers for the synchronous form versus one trailing pointer and no second-size check for the asynchronous form. Roles beyond those checks are unverified; the remaining parameters are positional placeholders.
